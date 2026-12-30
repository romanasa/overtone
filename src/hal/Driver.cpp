// HALEQ.driver publishes one output stream. The plug-in never opens another
// audio device. Only the HAL's final mixed output reaches the transport.
#include <CoreAudio/AudioServerPlugIn.h>
#include <CoreFoundation/CFPlugInCOM.h>
#include <dispatch/dispatch.h>
#include <mach/mach_time.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <mutex>
#ifndef HALEQ_TEST_TRANSPORT
#include "Transport.h"
#endif

namespace {
using Driver = AudioServerPlugInDriverRef;
using Address = AudioObjectPropertyAddress;
using Client = AudioServerPlugInClientInfo;
using Cycle = AudioServerPlugInIOCycleInfo;

constexpr AudioObjectID kPlugin = kAudioObjectPlugInObject;
constexpr AudioObjectID kDevice = 2;
constexpr AudioObjectID kStream = 3;
constexpr AudioObjectID kVolume = 4;
constexpr AudioObjectID kMute = 5;
constexpr Float64 kRate = 48000;
// AudioServerPlugIn.h requires at least 10,923 frames between zero timestamps.
// This clock interval is independent of the HAL callback size and audio FIFO.
constexpr UInt32 kPeriod = 16384;
constexpr UInt32 kGainChunk = 512;
constexpr AudioStreamBasicDescription kFormat{
    kRate, kAudioFormatLinearPCM, kAudioFormatFlagsNativeFloatPacked,
    8, 1, 8, 2, 32, 0
};

extern AudioServerPlugInDriverInterface interfaceTable;
AudioServerPlugInDriverInterface* interfacePointer = &interfaceTable;
constexpr Driver driver = &interfacePointer;
std::atomic<ULONG> references{0};
AudioServerPlugInHostRef host = nullptr;
std::mutex lifecycle; // StartIO/StopIO only. Never acquired by the render path.
std::atomic<UInt32> users{0};
std::atomic<bool> active{true};
std::atomic<UInt64> origin{0};
Float64 ticksPerPeriod = 0;
std::atomic<Float32> volume{1.0f};
std::atomic<bool> muted{false};
std::atomic<bool> freshMix{true};
static_assert(std::atomic<UInt64>::is_always_lock_free &&
              std::atomic<Float32>::is_always_lock_free &&
              std::atomic<bool>::is_always_lock_free);

// The HAL's normalized slider controls a quadratic gain curve. The bottom
// endpoint is digital silence. Keep log/pow outside the real-time callback.
constexpr Float32 kFloorDB = -96.0f;
Float32 normalized(Float32 scalar) {
    return scalar <= 0.003981072f ? 0.0f : std::min(scalar, 1.0f);
}
Float32 toDB(Float32 scalar) {
    scalar = normalized(scalar);
    return scalar == 0 ? kFloorDB : 40.0f * std::log10(scalar);
}
Float32 fromDB(Float32 db) {
    return db <= kFloorDB ? 0.0f : std::pow(10.0f, std::min(0.0f, db) / 40.0f);
}

// Only the single WriteMix producer accesses this state. A fresh session
// starts at the selected level, including silence if muted before StartIO.
struct OutputGain {
    Float32 current = 1, target = 1, step = 0;
    UInt32 left = 0;

    void write(const float* input, UInt32 frames) noexcept {
        const float s = volume.load(std::memory_order_relaxed);
        // Linked devices apply their own volume curve once. Mute and zero
        // close the digital path immediately even while Bluetooth catches up.
        const float requested = muted.load(std::memory_order_relaxed) || s == 0 ? 0.0f :
                                TransportHardwareVolume() ? 1.0f : s * s;
        if (freshMix.exchange(false, std::memory_order_relaxed)) {
            current = target = requested;
            left = 0;
        } else if (requested != target) {
            left = 240; // 5 ms at 48 kHz, independent of callback size
            target = requested;
            step = (target - current) / left;
        }
        if (!left && current == 1) {
            TransportWrite(input, frames);
            return;
        }
        // Keep the HAL's buffer untouched. Bound stack use on large callbacks.
        float samples[2 * kGainChunk];
        while (frames) {
            const UInt32 n = std::min(frames, kGainChunk);
            for (UInt32 i = 0; i < n; ++i) {
                if (left) current = --left ? std::clamp(current + step, 0.0f, 1.0f) : target;
                samples[2*i]     = input[2*i] * current;
                samples[2*i + 1] = input[2*i + 1] * current;
            }
            TransportWrite(samples, n);
            input += 2 * n;
            frames -= n;
        }
    }
} outputGain;

ULONG addRef(void* self) {
    if (self != driver) return 0;
    return references.fetch_add(1, std::memory_order_relaxed) + 1;
}

ULONG release(void* self) {
    if (self != driver) return 0;
    auto count = references.load(std::memory_order_relaxed);
    while (count && !references.compare_exchange_weak(count, count - 1)) {}
    // The driver and its interface are static for the lifetime of the bundle.
    return count ? count - 1 : 0;
}

HRESULT queryInterface(void* self, REFIID iid, LPVOID* result) {
    if (!result) return E_POINTER;
    *result = nullptr;
    if (self != driver) return E_NOINTERFACE;
    const auto uuid = CFUUIDCreateFromUUIDBytes(nullptr, iid);
    if (!uuid) return E_NOINTERFACE;
    const bool supported = CFEqual(uuid, IUnknownUUID) ||
                           CFEqual(uuid, kAudioServerPlugInDriverInterfaceUUID);
    CFRelease(uuid);
    if (!supported) return E_NOINTERFACE;
    addRef(self);
    *result = driver;
    return S_OK;
}

// Sound and Audio MIDI Setup read the device name. The UID, model and
// audio format never depend on it. No render code takes this lock.
std::mutex nameLock;
CFStringRef destination = nullptr;
std::atomic<bool> namePending{false};

void notifyDestination(bool availabilityChanged) {
    const Address properties[]{
        {kAudioObjectPropertyName, kAudioObjectPropertyScopeGlobal, 0},
        {kAudioObjectPropertyName, kAudioObjectPropertyScopeOutput, 0},
        {kAudioDevicePropertyDeviceCanBeDefaultSystemDevice, kAudioObjectPropertyScopeGlobal, 0},
        {kAudioDevicePropertyDeviceCanBeDefaultSystemDevice, kAudioObjectPropertyScopeOutput, 0}
    };
    if (host) host->PropertiesChanged(host, kDevice, availabilityChanged ? 4 : 2, properties);
}

void updateDestination(const char* text) {
    CFStringRef next = nullptr;
    if (*text && std::strlen(text) <= 2048) {
        auto source = CFStringCreateWithCString(nullptr, text, kCFStringEncodingUTF8);
        auto value = source ? CFStringCreateMutableCopy(nullptr, 0, source) : nullptr;
        if (source) CFRelease(source);
        if (value) {
            // Device names can be user supplied. Keep a single short line,
            // without splitting a composed character or accepting bidi controls.
            const auto controls = CFCharacterSetGetPredefined(kCFCharacterSetControl);
            for (CFIndex i = CFStringGetLength(value); i > 0; --i) {
                const auto ch = CFStringGetCharacterAtIndex(value, i - 1);
                if (CFCharacterSetIsCharacterMember(controls, ch) || ch == 0x2028 || ch == 0x2029)
                    CFStringReplace(value, CFRangeMake(i - 1, 1), CFSTR(" "));
            }
            CFStringTrimWhitespace(value);
            if (CFStringGetLength(value) > 24) {
                const auto end = CFStringGetRangeOfComposedCharactersAtIndex(value, 23).location;
                CFStringReplace(value, CFRangeMake(end, CFStringGetLength(value) - end), CFSTR("…"));
            }
            if (CFStringGetLength(value)) next = CFStringCreateCopy(nullptr, value);
            CFRelease(value);
        }
    }
    bool availabilityChanged;
    {
        std::lock_guard<std::mutex> lock(nameLock);
        if (!next && !destination) return;
        availabilityChanged = bool(next) != bool(destination);
        if (destination) CFRelease(destination);
        destination = next;
    }
    notifyDestination(availabilityChanged);
}

// Coalesce a slider drag without delaying volume changes themselves.
void scheduleLevelName() {
    {
        std::lock_guard<std::mutex> lock(nameLock);
        if (!destination || namePending.exchange(true)) return;
    }
    dispatch_after_f(dispatch_time(DISPATCH_TIME_NOW, 200 * NSEC_PER_MSEC),
        dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), nullptr, [](void*) {
            namePending.store(false);
            notifyDestination(false);
        });
}

OSStatus initialize(Driver self, AudioServerPlugInHostRef server) {
    if (self != driver || !server) return kAudioHardwareBadObjectError;
    mach_timebase_info_data_t scale{};
    if (mach_timebase_info(&scale) != KERN_SUCCESS || !scale.numer || !scale.denom)
        return kAudioHardwareUnspecifiedError;
    ticksPerPeriod = (1.0e9 * scale.denom / scale.numer) * kPeriod / kRate;
    origin.store(mach_absolute_time());
    host = server;
    TransportInit(updateDestination);
    return noErr;
}

// All queries share one definition of the object graph and data types.
// The HAL can query just the size, including the size of a filtered array.
struct Reply {
    UInt32* size;
    void* data = nullptr;
    UInt32 capacity = 0;
    bool reading = false;

    OSStatus bytes(const void* value, UInt32 amount) const {
        if (reading && amount > capacity) return kAudioHardwareBadPropertySizeError;
        if (reading && amount) {
            if (!data) return kAudioHardwareIllegalOperationError;
            std::memcpy(data, value, amount);
        }
        *size = amount;
        return noErr;
    }

    template<class T> OSStatus value(const T& v) const { return bytes(&v, sizeof(v)); }
    OSStatus number(UInt32 n) const { return value(n); }
    OSStatus empty() const { return bytes(nullptr, 0); }
    OSStatus ids(const AudioObjectID* objects, UInt32 count) const {
        if (reading) count = std::min<UInt32>(count, capacity / sizeof(AudioObjectID));
        return bytes(objects, count * sizeof(AudioObjectID));
    }

    OSStatus string(CFStringRef s) const {
        const OSStatus status = value(s);
        if (reading && status == noErr) CFRetain(s);
        return status;
    }
};

struct ObjectInfo { AudioClassID type, base; AudioObjectID parent; };
constexpr ObjectInfo objects[]{
    {0, 0, 0},
    {kAudioPlugInClassID, kAudioObjectClassID, kAudioObjectUnknown},
    {kAudioDeviceClassID, kAudioObjectClassID, kPlugin},
    {kAudioStreamClassID, kAudioObjectClassID, kDevice},
    {kAudioVolumeControlClassID, kAudioLevelControlClassID, kDevice},
    {kAudioMuteControlClassID, kAudioBooleanControlClassID, kDevice}
};

OSStatus controlProperty(AudioObjectID object, UInt32 selector, Reply reply) {
    switch (selector) {
        case kAudioControlPropertyScope: return reply.number(kAudioObjectPropertyScopeOutput);
        case kAudioControlPropertyElement: return reply.number(0);
    }
    if (object == kMute) {
        if (selector == kAudioBooleanControlPropertyValue) return reply.number(muted.load());
        return kAudioHardwareUnknownPropertyError;
    }
    switch (selector) {
        case kAudioLevelControlPropertyScalarValue: return reply.value(volume.load());
        case kAudioLevelControlPropertyDecibelValue: return reply.value(toDB(volume.load()));
        case kAudioLevelControlPropertyDecibelRange:
            return reply.value(AudioValueRange{kFloorDB, 0});
        case kAudioLevelControlPropertyConvertDecibelsToScalar:
        case kAudioLevelControlPropertyConvertScalarToDecibels: {
            Float32 x = 0;
            if (!reply.reading) return reply.value(x);
            if (!reply.data || reply.capacity < sizeof(x)) return kAudioHardwareBadPropertySizeError;
            std::memcpy(&x, reply.data, sizeof(x));
            if (!std::isfinite(x)) return kAudioHardwareIllegalOperationError;
            return reply.value(selector == kAudioLevelControlPropertyConvertDecibelsToScalar
                               ? fromDB(x) : toDB(x));
        }
    }
    return kAudioHardwareUnknownPropertyError;
}

OSStatus readProperty(Driver self, AudioObjectID object, const Address* address,
                      UInt32 qualifierSize, const void* qualifier, Reply reply) {
    if (self != driver || object < kPlugin || object > kMute)
        return kAudioHardwareBadObjectError;
    if (!address || !reply.size) return kAudioHardwareIllegalOperationError;
    *reply.size = 0;
    const auto selector = address->mSelector;
    const auto scope = address->mScope;
    const bool global = scope == kAudioObjectPropertyScopeGlobal;
    const bool output = scope == kAudioObjectPropertyScopeOutput;
    const bool input = scope == kAudioObjectPropertyScopeInput;
    if (address->mElement != 0 || (!global && !(object == kDevice && (input || output))))
        return kAudioHardwareUnknownPropertyError;

    if (selector == kAudioObjectPropertyOwnedObjects) {
        if (input || (object != kDevice && object != kPlugin)) return reply.empty();
        if (qualifierSize && (!qualifier || qualifierSize % sizeof(AudioClassID)))
            return kAudioHardwareBadPropertySizeError;
        const auto filter = static_cast<const AudioClassID*>(qualifier);
        AudioObjectID children[3]{};
        UInt32 count = 0;
        for (AudioObjectID id = kDevice; id <= kMute; ++id) {
            const auto& child = objects[id];
            if (child.parent != object) continue;
            bool include = !qualifierSize;
            for (UInt32 i = 0; i < qualifierSize / sizeof(AudioClassID); ++i) {
                const auto cls = filter[i];
                if (cls == child.type || cls == child.base || cls == kAudioObjectClassID ||
                    cls == kAudioObjectClassIDWildcard ||
                    (cls == kAudioControlClassID && (id == kVolume || id == kMute))) include = true;
            }
            if (include) children[count++] = id;
        }
        return reply.ids(children, count);
    }

    if (object == kDevice) {
        switch (selector) {
            case kAudioDevicePropertyStreams:
                return input ? reply.empty() : reply.number(kStream);
            case kAudioObjectPropertyControlList: {
                const AudioObjectID controls[]{kVolume, kMute};
                return input ? reply.empty() : reply.ids(controls, 2);
            }
            case kAudioDevicePropertyDeviceCanBeDefaultDevice:
                return reply.number(input ? 0 : 1);
            case kAudioDevicePropertyDeviceCanBeDefaultSystemDevice: {
                // Offer the system-sounds role only while Player has a verified
                // destination. The user and macOS still choose the alert output.
                if (input || !reply.reading) return reply.number(0);
                std::lock_guard<std::mutex> lock(nameLock);
                return reply.number(destination != nullptr);
            }
            case kAudioDevicePropertySafetyOffset:
            case kAudioDevicePropertyLatency:
                return reply.number(0);
            case kAudioDevicePropertyPreferredChannelsForStereo: {
                if (input) return kAudioHardwareUnknownPropertyError;
                const UInt32 channels[]{1, 2};
                return reply.value(channels);
            }
            case kAudioDevicePropertyPreferredChannelLayout: {
                if (input) return kAudioHardwareUnknownPropertyError;
                AudioChannelLayout layout{};
                layout.mChannelLayoutTag = kAudioChannelLayoutTag_Stereo;
                return reply.bytes(&layout, offsetof(AudioChannelLayout, mChannelDescriptions));
            }
        }
    }
    // Output pickers can query device identity and visibility in output scope.
    if (!global && !(object == kDevice && output)) return kAudioHardwareUnknownPropertyError;
    switch (selector) {
        case kAudioObjectPropertyClass:        return reply.number(objects[object].type);
        case kAudioObjectPropertyBaseClass:    return reply.number(objects[object].base);
        case kAudioObjectPropertyOwner:        return reply.number(objects[object].parent);
        case kAudioObjectPropertyManufacturer: return reply.string(CFSTR("Overtone"));
        case kAudioObjectPropertyModelName:
            if (object == kDevice) return reply.string(CFSTR("Overtone"));
            break;
        case kAudioObjectPropertyName:
            if (object == kDevice && reply.reading) {
                std::lock_guard<std::mutex> lock(nameLock);
                if (destination) {
                    auto display = muted.load()
                        ? CFStringCreateWithFormat(nullptr, nullptr, CFSTR("Overtone без звука → %@"), destination)
                        : CFStringCreateWithFormat(nullptr, nullptr, CFSTR("Overtone %.0f%% → %@"),
                                                   double(volume.load()) * 100, destination);
                    if (display) {
                        const auto result = reply.string(display);
                        CFRelease(display);
                        return result;
                    }
                }
            }
            if (object == kVolume) return reply.string(CFSTR("Output Volume"));
            if (object == kMute) return reply.string(CFSTR("Output Mute"));
            return reply.string(object == kStream ? CFSTR("Stereo Output") : CFSTR("Overtone"));
    }

    if (object == kVolume || object == kMute) return controlProperty(object, selector, reply);
    if (object == kPlugin) {
        switch (selector) {
            case kAudioPlugInPropertyBundleID:       return reply.string(CFSTR("local.haleq.driver"));
            case kAudioPlugInPropertyResourceBundle: return reply.string(CFSTR(""));
            case kAudioPlugInPropertyDeviceList:     return reply.number(kDevice);
            case kAudioPlugInPropertyBoxList:
            case kAudioPlugInPropertyClockDeviceList:
                return reply.empty();
            case kAudioPlugInPropertyTranslateUIDToBox:
            case kAudioPlugInPropertyTranslateUIDToClockDevice:
                return reply.number(kAudioObjectUnknown);
            case kAudioPlugInPropertyTranslateUIDToDevice: {
                if (!reply.reading) return reply.number(kAudioObjectUnknown);
                if (!qualifier || qualifierSize != sizeof(CFStringRef))
                    return kAudioHardwareBadPropertySizeError;
                CFStringRef uid = nullptr;
                std::memcpy(&uid, qualifier, sizeof(uid));
                return reply.number(uid && CFEqual(uid, CFSTR("local.haleq.stereo"))
                                    ? kDevice : kAudioObjectUnknown);
            }
        }
    } else if (object == kDevice) {
        switch (selector) {
            case kAudioDevicePropertyDeviceUID:  return reply.string(CFSTR("local.haleq.stereo"));
            case kAudioDevicePropertyModelUID:   return reply.string(CFSTR("local.haleq.model"));
            case kAudioDevicePropertyTransportType: return reply.number(kAudioDeviceTransportTypeVirtual);
            case kAudioDevicePropertyRelatedDevices: return reply.number(kDevice);
            case kAudioDevicePropertyClockDomain:
            case kAudioDevicePropertyIsHidden: return reply.number(0);
            case kAudioDevicePropertyClockIsStable:
            case kAudioDevicePropertyDeviceIsAlive: return reply.number(1);
            case kAudioDevicePropertyClockAlgorithm: return reply.number(kAudioDeviceClockAlgorithmRaw);
            case kAudioDevicePropertyDeviceIsRunning: return reply.number(users.load() > 0);
            case kAudioDevicePropertyZeroTimeStampPeriod: return reply.number(kPeriod);
            case kAudioDevicePropertyNominalSampleRate: return reply.value(kRate);
            case kAudioDevicePropertyAvailableNominalSampleRates:
                return reply.value(AudioValueRange{kRate, kRate});
        }
    } else {
        switch (selector) {
            case kAudioStreamPropertyDirection:
            case kAudioStreamPropertyLatency: return reply.number(0);
            case kAudioStreamPropertyStartingChannel: return reply.number(1);
            case kAudioStreamPropertyTerminalType: return reply.number(kAudioStreamTerminalTypeSpeaker);
            case kAudioStreamPropertyIsActive: return reply.number(active.load());
            case kAudioStreamPropertyPhysicalFormat:
            case kAudioStreamPropertyVirtualFormat:
                return reply.value(kFormat);
            case kAudioStreamPropertyAvailablePhysicalFormats:
            case kAudioStreamPropertyAvailableVirtualFormats:
                return reply.value(AudioStreamRangedDescription{kFormat, {kRate, kRate}});
        }
    }
    return kAudioHardwareUnknownPropertyError;
}

Boolean hasProperty(Driver self, AudioObjectID object, pid_t, const Address* address) {
    UInt32 size;
    return readProperty(self, object, address, 0, nullptr, {&size}) == noErr;
}

OSStatus isSettable(Driver self, AudioObjectID object, pid_t, const Address* address,
                    Boolean* writable) {
    if (!writable) return kAudioHardwareIllegalOperationError;
    UInt32 size;
    const auto status = readProperty(self, object, address, 0, nullptr, {&size});
    *writable = status == noErr && (
        (object == kStream && address->mSelector == kAudioStreamPropertyIsActive) ||
        (object == kMute && address->mSelector == kAudioBooleanControlPropertyValue) ||
        (object == kVolume && (address->mSelector == kAudioLevelControlPropertyScalarValue ||
                               address->mSelector == kAudioLevelControlPropertyDecibelValue)));
    return status;
}

OSStatus propertySize(Driver self, AudioObjectID object, pid_t, const Address* address,
                      UInt32 n, const void* qualifier, UInt32* size) {
    return readProperty(self, object, address, n, qualifier, {size});
}

OSStatus getProperty(Driver self, AudioObjectID object, pid_t, const Address* address,
                     UInt32 n, const void* qualifier, UInt32 capacity, UInt32* size, void* data) {
    return readProperty(self, object, address, n, qualifier, {size, data, capacity, true});
}

OSStatus setProperty(Driver self, AudioObjectID object, pid_t pid, const Address* address,
                     UInt32, const void*, UInt32 size, const void* data) {
    Boolean writable = false;
    const auto status = isSettable(self, object, pid, address, &writable);
    if (status) return status;
    if (!writable) return kAudioHardwareIllegalOperationError;
    if (object == kVolume) {
        Float32 value;
        if (!data || size != sizeof(value)) return kAudioHardwareBadPropertySizeError;
        std::memcpy(&value, data, sizeof(value));
        if (!std::isfinite(value)) return kAudioHardwareIllegalOperationError;
        const auto level = address->mSelector == kAudioLevelControlPropertyScalarValue
                           ? normalized(value) : fromDB(value);
        if (volume.exchange(level) == level || !host) return noErr;
        if (!muted.load()) scheduleLevelName();
        const Address changes[]{
            {kAudioLevelControlPropertyScalarValue, kAudioObjectPropertyScopeGlobal, 0},
            {kAudioLevelControlPropertyDecibelValue, kAudioObjectPropertyScopeGlobal, 0}
        };
        return host->PropertiesChanged(host, kVolume, 2, changes);
    }
    if (!data || size != sizeof(UInt32)) return kAudioHardwareBadPropertySizeError;
    UInt32 flag;
    std::memcpy(&flag, data, sizeof(flag));
    const bool enabled = flag != 0;
    auto& state = object == kMute ? muted : active;
    if (state.exchange(enabled) != enabled && host) {
        if (object == kMute) scheduleLevelName();
        return host->PropertiesChanged(host, object, 1, address);
    }
    return noErr;
}

bool valid(Driver self, AudioObjectID device) {
    return self == driver && device == kDevice;
}

OSStatus start(Driver self, AudioObjectID device, UInt32) {
    if (!valid(self, device)) return kAudioHardwareBadObjectError;
    std::lock_guard<std::mutex> lock(lifecycle);
    if (users.load() == UINT32_MAX) return kAudioHardwareIllegalOperationError;
    if (users.load() == 0) {
        freshMix.store(true);
        TransportReset();
        origin.store(mach_absolute_time());
    }
    ++users;
    return noErr;
}

OSStatus stop(Driver self, AudioObjectID device, UInt32) {
    if (!valid(self, device)) return kAudioHardwareBadObjectError;
    std::lock_guard<std::mutex> lock(lifecycle);
    if (!users.load()) return kAudioHardwareIllegalOperationError;
    --users;
    return noErr;
}

OSStatus timestamp(Driver self, AudioObjectID device, UInt32, Float64* sampleTime,
                   UInt64* hostTime, UInt64* seed) {
    if (!valid(self, device)) return kAudioHardwareBadObjectError;
    if (!sampleTime || !hostTime || !seed || ticksPerPeriod <= 0)
        return kAudioHardwareIllegalOperationError;
    // Recompute from the same anchor to avoid rounding drift. A new anchor
    // identifies a fresh timeline after the final client stopped.
    const UInt64 base = origin.load();
    const UInt64 periods = static_cast<UInt64>((mach_absolute_time() - base) / ticksPerPeriod);
    *sampleTime = static_cast<Float64>(periods) * kPeriod;
    *hostTime = base + static_cast<UInt64>(periods * ticksPerPeriod);
    *seed = base;
    return noErr;
}

OSStatus willDo(Driver self, AudioObjectID device, UInt32, UInt32 operation,
                Boolean* supported, Boolean* inPlace) {
    if (!valid(self, device)) return kAudioHardwareBadObjectError;
    if (!supported || !inPlace) return kAudioHardwareIllegalOperationError;
    *supported = operation == kAudioServerPlugInIOOperationWriteMix;
    *inPlace = true;
    return noErr;
}

OSStatus render(Driver self, AudioObjectID device, AudioObjectID stream, UInt32,
                UInt32 operation, UInt32 frames, const Cycle*, void* data, void*) {
    if (!valid(self, device) || stream != kStream) return kAudioHardwareBadObjectError;
    if (operation != kAudioServerPlugInIOOperationWriteMix)
        return kAudioHardwareUnsupportedOperationError;
    if (frames && !data) return kAudioHardwareIllegalOperationError;
    if (frames && active.load(std::memory_order_relaxed))
        outputGain.write(static_cast<const float*>(data), frames);
    return noErr;
}

OSStatus createDevice(Driver, CFDictionaryRef, const Client*, AudioObjectID*) {
    return kAudioHardwareUnsupportedOperationError;
}
OSStatus destroyDevice(Driver, AudioObjectID) { return kAudioHardwareUnsupportedOperationError; }
OSStatus clientChange(Driver self, AudioObjectID device, const Client*) {
    return valid(self, device) ? noErr : kAudioHardwareBadObjectError;
}
OSStatus configChange(Driver self, AudioObjectID device, UInt64, void*) {
    return valid(self, device) ? noErr : kAudioHardwareBadObjectError;
}
OSStatus cycleBoundary(Driver self, AudioObjectID device, UInt32, UInt32, UInt32, const Cycle*) {
    return valid(self, device) ? noErr : kAudioHardwareBadObjectError;
}

AudioServerPlugInDriverInterface interfaceTable{
    nullptr, queryInterface, addRef, release, initialize,
    createDevice, destroyDevice, clientChange, clientChange, configChange, configChange,
    hasProperty, isSettable, propertySize, getProperty, setProperty,
    start, stop, timestamp, willDo, cycleBoundary, render, cycleBoundary
};
} // namespace

extern "C" __attribute__((visibility("default")))
void* HALEQFactory(CFAllocatorRef, CFUUIDRef type) {
    if (!type || !CFEqual(type, kAudioServerPlugInTypeUUID)) return nullptr;
    addRef(driver);
    return driver;
}
