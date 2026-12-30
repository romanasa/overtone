// macOS only. Use the real CFPlugIn entry point and vtable in this process.
// In-memory output keeps this test independent of XPC, installation and HAL.
#ifdef NDEBUG
#error "Run the driver test with assertions enabled"
#endif
#include <cassert>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <limits>
#include <thread>
#include <vector>
#include "../src/audio/Devices.h"
#include "../src/audio/Ring.h"

#define HALEQ_TEST_TRANSPORT
static heq::Ring sink{};
static unsigned initializations = 0;
static void (*reportRoute)(const char *);
static void TransportInit(void (*callback)(const char *)) noexcept {
    reportRoute = callback;
    ++initializations;
}
static void TransportReset() noexcept { sink.restart(); }
static bool TransportHardwareVolume() noexcept { return sink.hardwareVolume.load() != 0; }
static void TransportWrite(const float* data, uint32_t frames) noexcept {
    sink.write(data, frames);
}
#include "../src/hal/Driver.cpp"

namespace {
unsigned changes = 0, volumeChanges = 0, muteChanges = 0;
std::atomic<unsigned> nameChanges{0}, availabilityChanges{0};
OSStatus changed(AudioServerPlugInHostRef, AudioObjectID object, UInt32 count,
                 const AudioObjectPropertyAddress* keys) {
    if (object == kDevice) {
        assert((count == 2 || count == 4) && keys[0].mSelector == kAudioObjectPropertyName &&
               keys[0].mScope == kAudioObjectPropertyScopeGlobal &&
               keys[1].mSelector == kAudioObjectPropertyName &&
               keys[1].mScope == kAudioObjectPropertyScopeOutput);
        if (count == 4) {
            assert(keys[2].mSelector == kAudioDevicePropertyDeviceCanBeDefaultSystemDevice &&
                   keys[2].mScope == kAudioObjectPropertyScopeGlobal &&
                   keys[3].mSelector == kAudioDevicePropertyDeviceCanBeDefaultSystemDevice &&
                   keys[3].mScope == kAudioObjectPropertyScopeOutput);
            ++availabilityChanges;
        }
        ++nameChanges;
    } else if (object == kVolume) {
        assert(count == 2 && keys[0].mSelector == kAudioLevelControlPropertyScalarValue &&
               keys[1].mSelector == kAudioLevelControlPropertyDecibelValue);
        ++volumeChanges;
    } else if (object == kMute) {
        assert(count == 1 && keys[0].mSelector == kAudioBooleanControlPropertyValue);
        ++muteChanges;
    } else {
        assert(object == kStream && count == 1 && keys[0].mSelector == kAudioStreamPropertyIsActive);
        ++changes;
    }
    return noErr;
}
}

int main() {
    assert(HALEQFactory(nullptr, IUnknownUUID) == nullptr);
    const auto ref = static_cast<AudioServerPlugInDriverRef>(
        HALEQFactory(nullptr, kAudioServerPlugInTypeUUID));
    assert(ref && *ref);
    const auto& api = **ref;
    void* queried = nullptr;
    assert(api.QueryInterface(ref, CFUUIDGetUUIDBytes(kAudioServerPlugInDriverInterfaceUUID),
                              &queried) == S_OK && queried == ref);
    assert(api.Release(ref) == 1);
    AudioServerPlugInHostInterface mockHost{};
    mockHost.PropertiesChanged = changed;
    assert(api.Initialize(ref, &mockHost) == noErr && initializations == 1);

    const auto global = kAudioObjectPropertyScopeGlobal;
    const auto input = kAudioObjectPropertyScopeInput;
    const auto output = kAudioObjectPropertyScopeOutput;
    const auto plugin = kAudioObjectPlugInObject;
    auto get = [&](AudioObjectID id, UInt32 key, UInt32 scope, auto& result) {
        AudioObjectPropertyAddress address{key, scope, 0};
        UInt32 bytes = 0;
        assert(api.HasProperty(ref, id, 0, &address));
        assert(api.GetPropertyDataSize(ref, id, 0, &address, 0, nullptr, &bytes) == noErr);
        assert(bytes == sizeof(result));
        assert(api.GetPropertyData(ref, id, 0, &address, 0, nullptr, sizeof(result),
                                   &bytes, &result) == noErr);
        assert(bytes == sizeof(result));
    };
    AudioObjectID device{}, stream{};
    get(plugin, kAudioPlugInPropertyDeviceList, global, device);
    CFStringRef uid = nullptr;
    get(device, kAudioDevicePropertyDeviceUID, global, uid);
    assert(CFEqual(uid, CFSTR("local.haleq.stereo")));
    const AudioObjectPropertyAddress translate{kAudioPlugInPropertyTranslateUIDToDevice, global, 0};
    UInt32 n = 0;
    AudioObjectID translated{};
    assert(api.GetPropertyData(ref, plugin, 0, &translate, sizeof(uid), &uid, sizeof(translated),
                               &n, &translated) == noErr && translated == device);
    CFRelease(uid);

    AudioObjectPropertyAddress streams{kAudioDevicePropertyStreams, input, 0};
    assert(api.GetPropertyDataSize(ref, device, 0, &streams, 0, nullptr, &n) == noErr && n == 0);
    get(device, kAudioDevicePropertyStreams, output, stream);
    UInt32 flag{};
    get(stream, kAudioStreamPropertyDirection, global, flag);
    assert(flag == 0);
    get(stream, kAudioStreamPropertyTerminalType, global, flag);
    assert(flag == kAudioStreamTerminalTypeSpeaker);
    assert(std::strcmp(heq::audio::terminalName(flag), "speaker") == 0);
    assert(std::strcmp(heq::audio::terminalName(kAudioStreamTerminalTypeLine), "line") == 0);
    assert(std::strcmp(heq::audio::terminalName(0), "?") == 0);
    assert(std::strcmp(heq::audio::overtoneTerminal(kAudioObjectUnknown), "?") == 0);
    auto expectPicker = [&](bool ready, unsigned transitions) {
        for (auto scope : {global, output, input}) {
            get(device, kAudioDevicePropertyDeviceCanBeDefaultDevice, scope, flag);
            assert(flag == (scope != input));
            get(device, kAudioDevicePropertyDeviceCanBeDefaultSystemDevice, scope, flag);
            assert(flag == (ready && scope != input));
            if (scope == input) continue;
            get(device, kAudioDevicePropertyDeviceIsAlive, scope, flag);
            assert(flag == 1);
            get(device, kAudioDevicePropertyIsHidden, scope, flag);
            assert(!flag);
            get(device, kAudioDevicePropertyTransportType, scope, flag);
            assert(flag == kAudioDeviceTransportTypeVirtual);
        }
        assert(availabilityChanges == transitions);
    };
    expectPicker(false, 0);
    auto expectString = [&](UInt32 key, CFStringRef expected) {
        CFStringRef actual = nullptr;
        get(device, key, global, actual);
        assert(actual && CFEqual(actual, expected));
        CFRelease(actual);
    };
    const auto label = kAudioObjectPropertyName;
    expectString(label, CFSTR("Overtone"));
    reportRoute("WH-1000XM5");
    assert(nameChanges == 1);
    expectPicker(true, 1);
    expectString(label, CFSTR("Overtone 100% → WH-1000XM5"));
    CFStringRef outputName = nullptr;
    get(device, label, output, outputName);
    assert(CFEqual(outputName, CFSTR("Overtone 100% → WH-1000XM5")));
    CFRelease(outputName);
    expectString(kAudioObjectPropertyModelName, CFSTR("Overtone"));
    expectString(kAudioDevicePropertyDeviceUID, CFSTR("local.haleq.stereo"));
    for (auto selector : {kAudioStreamPropertyVirtualFormat, kAudioStreamPropertyPhysicalFormat}) {
        AudioStreamBasicDescription format{};
        get(stream, selector, global, format);
        assert(format.mSampleRate == 48000 && format.mFormatID == kAudioFormatLinearPCM);
        assert(format.mFormatFlags == kAudioFormatFlagsNativeFloatPacked);
        assert(format.mChannelsPerFrame == 2 && format.mBytesPerFrame == 8 &&
               format.mFramesPerPacket == 1 && format.mBytesPerPacket == 8);
        AudioObjectPropertyAddress address{selector, global, 0};
        assert(api.GetPropertyData(ref, stream, 0, &address, 0, nullptr, sizeof(flag), &n,
                                   &flag) == kAudioHardwareBadPropertySizeError && n == 0);
    }
    AudioObjectPropertyAddress enable{kAudioStreamPropertyIsActive, global, 0};
    for (UInt32 value : {0u, 1u}) {
        assert(api.SetPropertyData(ref, stream, 0, &enable, 0, nullptr,
                                   sizeof(value), &value) == noErr);
        get(stream, kAudioStreamPropertyIsActive, global, flag);
        assert(flag == value);
    }
    assert(changes == 2);

    AudioObjectID controls[2]{}, children[3]{}, filtered[2]{};
    get(device, kAudioObjectPropertyOwnedObjects, global, children);
    get(device, kAudioObjectPropertyControlList, global, controls);
    assert(children[0] == stream && children[1] == controls[0] && children[2] == controls[1]);
    const AudioObjectPropertyAddress owned{kAudioObjectPropertyOwnedObjects, global, 0};
    const AudioClassID filter = kAudioControlClassID;
    assert(api.GetPropertyData(ref, device, 0, &owned, sizeof(filter), &filter,
           sizeof(filtered), &n, filtered) == noErr && n == sizeof(controls));
    assert(std::memcmp(controls, filtered, n) == 0);
    const AudioObjectPropertyAddress noControls{kAudioObjectPropertyControlList, input, 0};
    assert(api.GetPropertyDataSize(ref, device, 0, &noControls, 0, nullptr, &n) == noErr && n == 0);
    for (auto id : controls) {
        get(id, kAudioControlPropertyScope, global, flag);
        assert(flag == output);
        get(id, kAudioControlPropertyElement, global, flag);
        assert(flag == 0);
        get(id, kAudioObjectPropertyClass, global, flag);
        assert(flag == (id == controls[0] ? UInt32(kAudioVolumeControlClassID) : UInt32(kAudioMuteControlClassID)));
    }
    const auto scalar = kAudioLevelControlPropertyScalarValue;
    const auto decibel = kAudioLevelControlPropertyDecibelValue;
    const auto mute = kAudioBooleanControlPropertyValue;
    auto set = [&](UInt32 selector, auto value) {
        const Address a{selector, global, 0};
        const auto id = selector == mute ? controls[1] : controls[0];
        Boolean writable = false;
        assert(api.IsPropertySettable(ref, id, 0, &a, &writable) == noErr && writable);
        return api.SetPropertyData(ref, id, 0, &a, 0, nullptr, sizeof(value), &value);
    };
    Float32 level{};
    get(controls[0], scalar, global, level);
    assert(level == 1.0f);
    get(controls[1], mute, global, flag);
    assert(!flag);
    assert(set(scalar, std::numeric_limits<float>::quiet_NaN()) != noErr);
    assert(set(scalar, 2.0f) == noErr && !volumeChanges);
    level = 0.5f;
    get(controls[0], kAudioLevelControlPropertyConvertScalarToDecibels, global, level);
    assert(std::abs(level + 12.0412f) < 0.001f);
    get(controls[0], kAudioLevelControlPropertyConvertDecibelsToScalar, global, level);
    assert(std::abs(level - 0.5f) < 0.0001f);

    sink.player.store(1);
    AudioServerPlugInClientInfo first{1, 1, true, nullptr}, second{2, 2, true, nullptr};
    for (auto client : {first, second}) {
        assert(api.AddDeviceClient(ref, device, &client) == noErr);
        assert(api.StartIO(ref, device, client.mClientID) == noErr);
    }
    assert(sink.generation.load() == 1);
    Boolean supported{}, inPlace{};
    const auto mix = kAudioServerPlugInIOOperationWriteMix;
    assert(api.WillDoIOOperation(ref, device, 1, kAudioServerPlugInIOOperationReadInput,
                                 &supported, &inPlace) == noErr && !supported);
    assert(api.WillDoIOOperation(ref, device, 1, mix, &supported, &inPlace) == noErr &&
           supported && inPlace);
    AudioServerPlugInIOCycleInfo cycle{};
    float data[]{0.125f, -0.25f, 0.375f, -0.5f};
    assert(api.BeginIOOperation(ref, device, 1, mix, 2, &cycle) == noErr);
    assert(api.DoIOOperation(ref, device, stream, 1, mix, 2, &cycle, data, nullptr) == noErr);
    assert(api.EndIOOperation(ref, device, 1, mix, 2, &cycle) == noErr);
    assert(sink.written.load() == 2 && std::memcmp(sink.samples, data, sizeof(data)) == 0);

    auto renderConstant = [&](UInt32 count) {
        float stereo[2048];
        assert(count <= 1024);
        for (UInt32 i = 0; i < count; ++i) {
            stereo[2*i] = 1.0f;
            stereo[2*i+1] = -1.0f;
        }
        const auto firstFrame = sink.written.load();
        assert(api.DoIOOperation(ref, device, stream, 1, mix, count, &cycle, stereo, nullptr) == noErr);
        assert(sink.written.load() == firstFrame + count);
        for (UInt32 i = 0; i < count; ++i) {
            const auto sample = sink.samples[firstFrame + i];
            assert(sample.l == -sample.r && sample.l >= 0 && sample.l <= 1);
            assert(stereo[2*i] == 1.0f && stereo[2*i+1] == -1.0f);
        }
        return &sink.samples[firstFrame];
    };
    assert(set(scalar, 0.5f) == noErr && volumeChanges == 1);
    expectString(label, CFSTR("Overtone 50% → WH-1000XM5"));
    auto ramp = renderConstant(64);
    assert(ramp[0].l < 1 && ramp[0].l > 0.99f);
    renderConstant(1024);
    for (unsigned j = 1; j < 240; ++j) assert(ramp[j].l < ramp[j-1].l);
    assert(ramp[239].l == 0.25f && ramp[1087].l == 0.25f);
    assert(set(mute, UInt32(1)) == noErr && muteChanges == 1);
    expectString(label, CFSTR("Overtone без звука → WH-1000XM5"));
    assert(renderConstant(512)[239].l == 0);
    get(controls[0], scalar, global, level);
    assert(level == 0.5f);
    assert(set(decibel, -6.0206f) == noErr && volumeChanges == 2);
    assert(renderConstant(1)->l == 0);
    assert(set(mute, UInt32(0)) == noErr && muteChanges == 2);
    assert(std::abs(renderConstant(300)[299].l - 0.5f) < 0.0001f);
    // The physical device now owns the level. HAL must not attenuate a
    // second time, but digital mute and zero still silence playback.
    sink.hardwareVolume = 1;
    assert(renderConstant(256)[255].l == 1);
    assert(set(scalar, 0.25f) == noErr && renderConstant(256)[255].l == 1);
    assert(set(mute, UInt32(1)) == noErr && renderConstant(256)[255].l == 0);
    assert(set(scalar, 0.0f) == noErr && set(mute, UInt32(0)) == noErr);
    assert(renderConstant(256)[255].l == 0);
    assert(set(decibel, -6.0206f) == noErr && renderConstant(256)[255].l == 1);
    sink.hardwareVolume = 0;
    assert(std::abs(renderConstant(256)[255].l - 0.5f) < 0.0001f);

    Float64 s1{}, s2{};
    UInt64 t1{}, t2{}, seed1{}, seed2{};
    UInt32 period{};
    get(device, kAudioDevicePropertyZeroTimeStampPeriod, global, period);
    assert(period >= 10923 && period == kPeriod);
    assert(api.GetZeroTimeStamp(ref, device, 1, &s1, &t1, &seed1) == noErr);
    std::this_thread::sleep_for(std::chrono::duration<double>(period/48000.0 + 0.02));
    assert(api.GetZeroTimeStamp(ref, device, 2, &s2, &t2, &seed2) == noErr);
    assert(s2 > s1 && t2 > t1 && seed2 == seed1);
    assert(std::fmod(s2 - s1, period) == 0);
    mach_timebase_info_data_t scale{};
    assert(mach_timebase_info(&scale) == KERN_SUCCESS);
    const double ns = double(t2 - t1) * scale.numer / scale.denom;
    assert(std::abs(ns * 48000.0e-9 - (s2 - s1)) < 0.01);
    for (int n = 0; n < 100 && nameChanges < 2; ++n)
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    assert(nameChanges >= 2);
    expectPicker(true, 1);
    reportRoute("");
    expectString(label, CFSTR("Overtone"));
    expectPicker(false, 2);
    reportRoute("  \n ");
    expectPicker(false, 2);
    reportRoute("  АС\nMac  ");
    expectString(label, CFSTR("Overtone 71% → АС Mac"));
    expectPicker(true, 3);
    reportRoute("ABCDEFGHIJKLMNOPQRSTUVWXYZ");
    expectString(label, CFSTR("Overtone 71% → ABCDEFGHIJKLMNOPQRSTUVW…"));
    expectPicker(true, 3);
    reportRoute("");
    expectString(label, CFSTR("Overtone"));
    expectPicker(false, 4);
    std::puts("PASS HAL output visibility, default roles and route transitions");
    std::puts("PASS HAL route, single volume, mute, label notifications and disconnect");

    assert(api.StopIO(ref, device, 1) == noErr);
    get(device, kAudioDevicePropertyDeviceIsRunning, global, flag);
    assert(flag);
    assert(api.StopIO(ref, device, 2) == noErr);
    get(device, kAudioDevicePropertyDeviceIsRunning, global, flag);
    assert(!flag);
    assert(set(mute, UInt32(1)) == noErr);
    assert(api.StartIO(ref, device, 1) == noErr && sink.generation.load() == 2);
    assert(renderConstant(1)->l == 0);
    assert(api.GetZeroTimeStamp(ref, device, 1, &s2, &t2, &seed2) == noErr && seed2 != seed1);
    assert(api.StopIO(ref, device, 1) == noErr);

    // From the real HAL WriteMix callback through the in-memory transport to
    // Renderer at 48 kHz. Keep the buffer target fixed to isolate the FIR.
    assert(set(scalar, 1.0f) == noErr && set(mute, UInt32(0)) == noErr);
    assert(api.StartIO(ref, device, 1) == noErr);
    heq::Renderer neutral;
    neutral.ring = &sink;
    assert(neutral.configure(EQConfig{}));
    constexpr int rate = 48000, frames = 480;
    std::vector<float> direct(3*rate + 2*2048), rendered(3*rate);
    direct[2*frames] = .75f;
    for (int i = 2*frames; i < int(direct.size()/2); ++i)
        for (int f : {41,997,5111,12777,19997})
            direct[2*i] += float(.1*std::sin(6.283185307179586*f*i/rate));
    int sent = 0;
    for (int i = 0; i < int(rendered.size()/2); i += frames) {
        const auto firstFrame = sink.written.load();
        const UInt32 count = neutral.blocks ? 2048 - (firstFrame - sink.read.load()) : 512;
        assert(count && count <= 1024 && size_t(sent + count)*2 <= direct.size());
        float packet[2048];
        std::memcpy(packet, direct.data()+2*sent, count*sizeof(heq::Frame));
        assert(api.DoIOOperation(ref, device, stream, 1, mix, count, &cycle, packet, nullptr) == noErr);
        for (UInt32 j = 0; j < count; ++j)
            assert(!std::memcmp(&sink.samples[(firstFrame+j)%heq::capacity],
                                direct.data()+2*(sent+j), sizeof(heq::Frame)));
        sent += count;
        neutral.render(rendered.data()+2*i, frames);
    }
    assert(neutral.blocks && !neutral.underruns && !sink.drops);
    constexpr int lag = 3*frames;
    assert(rendered[2*(frames+lag)] > .5f);
    double power = 0, peakError = 0;
    for (int i = rate/10; i < rate + rate/10; ++i) {
        const double e = double(rendered[2*(i+lag)]) - direct[2*i];
        assert(rendered[2*(i+lag)+1] == 0);
        power += e*e;
        peakError = std::max(peakError,std::abs(e));
    }
    const double rms = std::sqrt(power/rate);
    assert(rms < 1e-6 && peakError < 1e-5);
    std::printf("PASS HAL WriteMix to Renderer at 48 kHz: exact ring, RMS %.2f dBFS, peak %.2f dBFS\n",
                20*std::log10(rms),20*std::log10(peakError));
    assert(api.StopIO(ref, device, 1) == noErr);
    for (auto client : {first, second})
        assert(api.RemoveDeviceClient(ref, device, &client) == noErr);
    assert(api.Release(ref) == 0);
    std::puts("PASS HAL driver API, output format, mixed frames and clock (in-process test)");
    return 0;
}
