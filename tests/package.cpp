// Exercise the actual assembled .driver in this process only. Deliberately
// skip Initialize: that method opens a connection to the system XPC service.
#include <CoreAudio/AudioServerPlugIn.h>
#include <CoreFoundation/CFPlugInCOM.h>
#include <cstdio>
#include <cstring>

#define REQUIRE(expr) do { if (!(expr)) { \
    std::fprintf(stderr, "FAIL package (%d): %s\n", __LINE__, #expr); \
    return 1; \
} } while (0)

int main(int argc, char **argv) {
    REQUIRE(argc == 2 && argv[1][0] == '/');
    const auto url = CFURLCreateFromFileSystemRepresentation(
        nullptr, reinterpret_cast<const UInt8 *>(argv[1]), std::strlen(argv[1]), true);
    REQUIRE(url);
    auto plugin = CFPlugInCreate(nullptr, url);
    CFRelease(url);
    REQUIRE(plugin);
    CFPlugInSetLoadOnDemand(plugin, false);
    const auto type = kAudioServerPlugInTypeUUID;
    auto factories = CFPlugInFindFactoriesForPlugInTypeInPlugIn(type, plugin);
    REQUIRE(factories && CFArrayGetCount(factories) == 1);
    auto factory = static_cast<CFUUIDRef>(CFArrayGetValueAtIndex(factories, 0));
    auto ref = static_cast<AudioServerPlugInDriverRef>(CFPlugInInstanceCreate(nullptr, factory, type));
    REQUIRE(ref && *ref);
    const auto& api = **ref;
    void *iface = nullptr;
    REQUIRE(api.QueryInterface(ref, CFUUIDGetUUIDBytes(kAudioServerPlugInDriverInterfaceUUID),
                               &iface) == S_OK && iface == ref);
    api.Release(ref);

    auto read = [&](AudioObjectID object, UInt32 selector, UInt32 scope, auto& result) {
        AudioObjectPropertyAddress property{selector, scope, kAudioObjectPropertyElementMain};
        UInt32 size = 0;
        return api.GetPropertyDataSize(ref, object, 0, &property, 0, nullptr, &size) == noErr &&
               size == sizeof(result) &&
               api.GetPropertyData(ref, object, 0, &property, 0, nullptr,
                                   sizeof(result), &size, &result) == noErr &&
               size == sizeof(result);
    };
    const auto global = kAudioObjectPropertyScopeGlobal;
    AudioObjectID device = 0, stream = 0;
    REQUIRE(read(kAudioObjectPlugInObject, kAudioPlugInPropertyDeviceList, global, device) && device);
    const AudioObjectPropertyAddress inputs{kAudioDevicePropertyStreams, kAudioObjectPropertyScopeInput, 0};
    UInt32 bytes = 1;
    REQUIRE(api.GetPropertyDataSize(ref, device, 0, &inputs, 0, nullptr, &bytes) == noErr && bytes == 0);
    const auto output = kAudioObjectPropertyScopeOutput;
    REQUIRE(read(device, kAudioDevicePropertyStreams, output, stream) && stream);
    UInt32 flag = 0;
    REQUIRE(read(device, kAudioDevicePropertyIsHidden, output, flag) && flag == 0);
    REQUIRE(read(device, kAudioDevicePropertyDeviceCanBeDefaultDevice, output, flag) && flag == 1);
    REQUIRE(read(device, kAudioDevicePropertyDeviceCanBeDefaultSystemDevice, output, flag) && flag == 0);
    REQUIRE(read(stream, kAudioStreamPropertyTerminalType, global, flag) &&
            flag == kAudioStreamTerminalTypeSpeaker);
    AudioStreamBasicDescription fmt{};
    REQUIRE(read(stream, kAudioStreamPropertyVirtualFormat, global, fmt));
    REQUIRE(fmt.mFormatID == kAudioFormatLinearPCM && fmt.mChannelsPerFrame == 2 &&
            fmt.mSampleRate == 48000 && fmt.mFormatFlags == kAudioFormatFlagsNativeFloatPacked);
    UInt32 period = 0;
    REQUIRE(read(device, kAudioDevicePropertyZeroTimeStampPeriod, global, period) && period >= 10923);
    Boolean supported = true, inPlace = false;
    REQUIRE(api.WillDoIOOperation(ref, device, 0, kAudioServerPlugInIOOperationReadInput,
                                  &supported, &inPlace) == noErr && !supported);
    REQUIRE(api.WillDoIOOperation(ref, device, 0, kAudioServerPlugInIOOperationWriteMix,
                                  &supported, &inPlace) == noErr && supported);
    api.Release(ref);
    CFRelease(factories);
    CFRelease(plugin);
    std::printf("PASS CFPlugIn factory, OUT 2, IN 0, 48000 Hz, clock period %u. Audio inactive.\n", period);
}
