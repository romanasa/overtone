#pragma once
#include "Devices.h"
#include "VolumeLink.h"
#include <AudioToolbox/AudioHardwareService.h>
#include <unistd.h>

namespace heq::audio {
// Access the main output only. VirtualMainVolume preserves the balance on
// devices with separate channel controls. Never set L and R independently.
class VolumeControls {
    struct Endpoint {
        AudioDeviceID id = 0;
        UInt32 volume = kAudioDevicePropertyVolumeScalar;
        bool hasMute = true;

        bool writable(UInt32 key) const {
            auto addr = prop(key, kAudioObjectPropertyScopeOutput);
            Boolean allowed = false;
            return AudioObjectHasProperty(id, &addr) &&
                   AudioObjectIsPropertySettable(id, &addr, &allowed) == noErr && allowed;
        }
        template<class T>
        bool read(UInt32 key, T& value) const {
            auto addr = prop(key, kAudioObjectPropertyScopeOutput);
            UInt32 size = sizeof(value);
            return AudioObjectGetPropertyData(id, &addr, 0, nullptr, &size, &value) == noErr &&
                   size == sizeof(value);
        }
        bool read(Level& out) const {
            UInt32 flag = 0;
            if (!read(volume, out.scalar) || (hasMute && !read(kAudioDevicePropertyMute, flag)))
                return false;
            out.muted = flag != 0;
            return out.valid();
        }
        template<class T>
        bool set(UInt32 key, T value) const {
            auto addr = prop(key, kAudioObjectPropertyScopeOutput);
            return AudioObjectSetPropertyData(id, &addr, 0, nullptr, sizeof(value), &value) == noErr;
        }
    };
    Endpoint device, control;
    std::string expected;
    bool (*interrupted)() = nullptr;

    bool ownsRoute() const {
        return current() == control.id && uid(control.id) == testUID &&
               !expected.empty() && uid(device.id) == expected && physical(device.id) &&
               get<UInt32>(device.id, kAudioDevicePropertyDeviceIsAlive) &&
               (!interrupted || !interrupted());
    }

    bool write(const Endpoint& to, Level before, Level target, Level& result) const {
        if (!target.valid() || !ownsRoute()) return false;
        if (!to.hasMute && target.muted) target = {0, false};
        if (target.muted && !before.muted && !to.set(kAudioDevicePropertyMute, UInt32(1))) return false;
        if (target.scalar != before.scalar && (!ownsRoute() || !to.set(to.volume, target.scalar))) return false;
        // Core Audio setters are asynchronous. Do not unmute until the new
        // level is confirmed, especially when the old device level was high.
        for (int i = 0; i < 16; ++i) {
            if (i) usleep(5000);
            if (!to.read(result)) return false;
            const bool exact = std::abs(result.scalar - target.scalar) < 0.0001f;
            const bool stepped = to.id == device.id && target.scalar > 0 &&
                std::abs(result.scalar - target.scalar) <= 0.04f &&
                (result.scalar != before.scalar || i >= 8);
            if (!exact && !stepped) continue;
            if (result.muted == target.muted) return ownsRoute();
            if (!target.muted && before.muted) {
                if (!ownsRoute() || !to.set(kAudioDevicePropertyMute, UInt32(0))) return false;
                before.muted = false;
            }
        }
        return false;
    }
    bool prepareDevice(AudioDeviceID dest) {
        device = Endpoint{dest};
        if (!device.writable(device.volume)) {
            device.volume = kAudioHardwareServiceDeviceProperty_VirtualMainVolume;
            if (!device.writable(device.volume)) return false;
        }
        auto addr = prop(kAudioDevicePropertyMute, kAudioObjectPropertyScopeOutput);
        device.hasMute = AudioObjectHasProperty(dest, &addr);
        return !device.hasMute || device.writable(kAudioDevicePropertyMute);
    }

public:
    explicit VolumeControls(bool (*pause)() = nullptr) : interrupted(pause) {}
    bool beforeSwitch(AudioDeviceID dest, const std::string& original, Level& value) {
        return prepareDevice(dest) && readPhysical(value) && current() == dest && uid(dest) == original;
    }
    bool prepare(AudioDeviceID dest, AudioDeviceID eq, const std::string& original) {
        expected = original;
        control = Endpoint{eq};
        return prepareDevice(dest) && ownsRoute() && control.writable(control.volume) &&
               control.writable(kAudioDevicePropertyMute);
    }
    bool readPhysical(Level& value) const { return device.read(value); }
    bool readVirtual(Level& value) const { return control.read(value); }
    bool mirror(Level target, Level& result) const {
        Level before;
        return readVirtual(before) && write(control, before, target, result);
    }
    bool apply(Level expectedLevel, Level target, Level& result) const {
        Level currentLevel;
        return readPhysical(currentLevel) && currentLevel == expectedLevel &&
               write(device, currentLevel, target, result);
    }
};
} // namespace heq::audio
