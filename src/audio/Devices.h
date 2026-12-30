#pragma once

#include <CoreAudio/CoreAudio.h>
#include <CoreFoundation/CoreFoundation.h>
#include <cstdint>
#include <string>
#include <vector>
#include "Bluetooth.h"

// Core Audio queries for the menu and player. Never called from the render callback.
namespace heq::audio {
inline constexpr auto systemID = kAudioObjectSystemObject;
inline constexpr auto outputKey = kAudioHardwarePropertyDefaultOutputDevice;
inline constexpr const char *testUID = "local.haleq.stereo";

inline AudioObjectPropertyAddress prop(UInt32 key, UInt32 scope = kAudioObjectPropertyScopeGlobal) {
    return {key, scope, kAudioObjectPropertyElementMain};
}
template <typename T>
T get(AudioObjectID obj, UInt32 key) {
    T value{};
    UInt32 size = sizeof(T);
    auto addr = prop(key);
    if (!obj || AudioObjectGetPropertyData(obj, &addr, 0, nullptr, &size, &value) ||
        size != sizeof(T)) return T{};
    return value;
}
inline std::string stringFor(AudioObjectID id, UInt32 key) {
    auto s = get<CFStringRef>(id, key);
    if (!s) return {};
    char text[2048] = {};
    bool ok = CFStringGetCString(s, text, sizeof(text), kCFStringEncodingUTF8);
    CFRelease(s);
    return ok ? std::string(text) : std::string();
}
inline std::string uid(AudioDeviceID d) { return stringFor(d, kAudioDevicePropertyDeviceUID); }
inline std::string name(AudioDeviceID d) { return stringFor(d, kAudioObjectPropertyName); }
inline AudioDeviceID current() { return get<AudioDeviceID>(systemID, outputKey); }
inline Float64 rateFor(AudioDeviceID d) { return get<Float64>(d, kAudioDevicePropertyNominalSampleRate); }

inline const char *terminalName(UInt32 type) {
    switch (type) {
        case kAudioStreamTerminalTypeLine: return "line";
        case kAudioStreamTerminalTypeSpeaker: return "speaker";
        default: return "?";
    }
}

// Overtone publishes one output stream. Its terminal identifies the loaded
// HAL's behavior even while Player is idle or the on-disk bundle has changed.
inline const char *overtoneTerminal(AudioDeviceID device) {
    const auto streams = prop(kAudioDevicePropertyStreams, kAudioObjectPropertyScopeOutput);
    AudioStreamID stream = kAudioObjectUnknown;
    UInt32 size = 0;
    if (!device || AudioObjectGetPropertyDataSize(device, &streams, 0, nullptr, &size) ||
        size != sizeof(stream) ||
        AudioObjectGetPropertyData(device, &streams, 0, nullptr, &size, &stream) ||
        size != sizeof(stream) || !stream) return "?";
    return terminalName(get<UInt32>(stream, kAudioStreamPropertyTerminalType));
}

inline std::vector<AudioDeviceID> devices() {
    auto addr = prop(kAudioHardwarePropertyDevices);
    UInt32 size = 0;
    if (AudioObjectGetPropertyDataSize(systemID, &addr, 0, nullptr, &size) || !size ||
        size % sizeof(AudioDeviceID)) return {};
    std::vector<AudioDeviceID> result(size / sizeof(AudioDeviceID));
    if (AudioObjectGetPropertyData(systemID, &addr, 0, nullptr, &size, result.data())) return {};
    result.resize(size / sizeof(AudioDeviceID));
    return result;
}
inline AudioDeviceID find(const std::string &u) {
    if (!u.empty()) for (auto id : devices()) if (uid(id) == u) return id;
    return 0;
}
inline int channels(AudioDeviceID d, UInt32 scope) {
    auto addr = prop(kAudioDevicePropertyStreamConfiguration, scope);
    UInt32 size = 0;
    if (!d || AudioObjectGetPropertyDataSize(d, &addr, 0, nullptr, &size)) return -1;
    if (!size) return 0;
    std::vector<uint8_t> memory(size);
    auto list = reinterpret_cast<AudioBufferList *>(memory.data());
    if (AudioObjectGetPropertyData(d, &addr, 0, nullptr, &size, list) ||
        size < offsetof(AudioBufferList, mBuffers) ||
        list->mNumberBuffers > (size - offsetof(AudioBufferList, mBuffers)) / sizeof(AudioBuffer)) return -1;
    int count = 0;
    for (UInt32 i = 0; i < list->mNumberBuffers; ++i) count += list->mBuffers[i].mNumberChannels;
    return count;
}

inline bool isBluetooth(AudioDeviceID d) {
    const auto type = get<UInt32>(d, kAudioDevicePropertyTransportType);
    return type == kAudioDeviceTransportTypeBluetooth ||
           type == kAudioDeviceTransportTypeBluetoothLE;
}

inline bool physical(AudioDeviceID d) {
    const auto type = get<UInt32>(d, kAudioDevicePropertyTransportType);
    return type && type != kAudioDeviceTransportTypeVirtual &&
           type != kAudioDeviceTransportTypeAggregate;
}

inline bool playable(AudioDeviceID d, double rate) {
    return physical(d) && get<UInt32>(d, kAudioDevicePropertyDeviceIsAlive) &&
           stereoFormat(channels(d, kAudioObjectPropertyScopeOutput), rate);
}
} // namespace heq::audio
