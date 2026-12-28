// HALEQ.driver publishes one output stream. The plug-in never opens another
// audio device. Only the HAL's final mixed output reaches the transport.
#include <CoreAudio/AudioServerPlugIn.h>
#include <CoreFoundation/CFPlugInCOM.h>
#include <mach/mach_time.h>
#include <atomic>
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
constexpr Float64 kRate = 48000;
constexpr UInt32 kPeriod = 512;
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
static_assert(std::atomic<UInt64>::is_always_lock_free &&
              std::atomic<bool>::is_always_lock_free);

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

OSStatus initialize(Driver self, AudioServerPlugInHostRef server) {
    if (self != driver || !server) return kAudioHardwareBadObjectError;
    mach_timebase_info_data_t scale{};
    if (mach_timebase_info(&scale) != KERN_SUCCESS || !scale.numer || !scale.denom)
        return kAudioHardwareUnspecifiedError;
    ticksPerPeriod = (1.0e9 * scale.denom / scale.numer) * kPeriod / kRate;
    origin.store(mach_absolute_time());
    host = server;
    TransportInit();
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

    OSStatus string(CFStringRef s) const {
        const OSStatus status = value(s);
        if (reading && status == noErr) CFRetain(s);
        return status;
    }
};

OSStatus readProperty(Driver self, AudioObjectID object, const Address* address,
                      UInt32 qualifierSize, const void* qualifier, Reply reply) {
    if (self != driver || (object != kPlugin && object != kDevice && object != kStream))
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
        if (object == kStream || input) return reply.empty();
        const auto child = object == kPlugin ? kDevice : kStream;
        const auto childClass = object == kPlugin ? kAudioDeviceClassID : kAudioStreamClassID;
        if (!qualifierSize) return reply.number(child);
        if (!qualifier || qualifierSize % sizeof(AudioClassID))
            return kAudioHardwareBadPropertySizeError;
        const auto filter = static_cast<const AudioClassID*>(qualifier);
        for (UInt32 i = 0; i < qualifierSize / sizeof(AudioClassID); ++i) {
            if (filter[i] == childClass || filter[i] == kAudioObjectClassID ||
                filter[i] == kAudioObjectClassIDWildcard)
                return reply.number(child);
        }
        return reply.empty();
    }

    if (object == kDevice) {
        switch (selector) {
            case kAudioDevicePropertyStreams:
                return input ? reply.empty() : reply.number(kStream);
            case kAudioObjectPropertyControlList:
                return reply.empty();
            case kAudioDevicePropertyDeviceCanBeDefaultDevice:
                return reply.number(input ? 0 : 1);
            case kAudioDevicePropertyDeviceCanBeDefaultSystemDevice:
                return reply.number(0);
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
    if (!global) return kAudioHardwareUnknownPropertyError;
    switch (selector) {
        case kAudioObjectPropertyClass:
            return reply.number(object == kPlugin ? kAudioPlugInClassID :
                                object == kDevice ? kAudioDeviceClassID : kAudioStreamClassID);
        case kAudioObjectPropertyBaseClass:    return reply.number(kAudioObjectClassID);
        case kAudioObjectPropertyOwner:
            return reply.number(object == kPlugin ? kAudioObjectUnknown :
                                object == kDevice ? kPlugin : kDevice);
        case kAudioObjectPropertyManufacturer: return reply.string(CFSTR("HAL EQ"));
        case kAudioObjectPropertyName:
            return reply.string(object == kStream ? CFSTR("Stereo Output") : CFSTR("HAL EQ Test"));
    }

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
            case kAudioStreamPropertyTerminalType: return reply.number(kAudioStreamTerminalTypeLine);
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
    *writable = status == noErr && object == kStream &&
                address->mSelector == kAudioStreamPropertyIsActive;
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
    if (!data || size != sizeof(UInt32)) return kAudioHardwareBadPropertySizeError;
    UInt32 flag;
    std::memcpy(&flag, data, sizeof(flag));
    const bool enabled = flag != 0;
    if (active.exchange(enabled) != enabled && host)
        return host->PropertiesChanged(host, kStream, 1, address);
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
        TransportWrite(static_cast<const float*>(data), frames);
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
