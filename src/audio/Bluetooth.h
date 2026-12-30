#pragma once
#include <chrono>
#include <cstdint>
#include <string_view>

namespace heq::audio {
inline bool stereoFormat(int outputChannels, double rate) {
    return outputChannels == 2 && rate >= 44100 && rate <= 96000;
}

// Core Audio can reuse an object ID or change the rate several times during
// pairing / headset mode transitions. Require one stable stereo endpoint.
class BluetoothReconnect {
    using Time = std::chrono::steady_clock::time_point;
    uint32_t candidate = 0;
    double rate = 0;
    Time stableSince{}, nextAttempt{}, deadline{};
    uint32_t previousCallbacks = 0;
    bool progressing = false, warmed = false;

public:
    enum class State { device, stereo, ready };
    enum class Probe { wait, reopen, play, failed };

    State observe(Time now, std::string_view expected, uint32_t id, std::string_view uid,
                  bool bluetooth, bool alive, int outputChannels, double sampleRate) {
        if (!id || expected.empty() || expected != uid || !bluetooth || !alive) {
            candidate = 0;
            return State::device;
        }
        if (!stereoFormat(outputChannels, sampleRate)) {
            candidate = 0;
            return State::stereo;
        }
        if (candidate != id || rate != sampleRate) {
            candidate = id;
            rate = sampleRate;
            stableSince = now;
            warmed = false;
        }
        return now - stableSince >= std::chrono::milliseconds(500) && now >= nextAttempt
            ? State::ready : State::device;
    }

    void started(Time now) {
        deadline = now + std::chrono::milliseconds(2500);
        previousCallbacks = 0;
        progressing = false;
    }

    // The first AUHAL can start while macOS is still bringing up the
    // Bluetooth transport. Use it only to warm up the device. Require two
    // consecutive watchdog intervals of progress on each instance.
    Probe probe(Time now, uint32_t callbacks, bool running) {
        if (now >= deadline) return Probe::failed;
        const bool advanced = running && callbacks > previousCallbacks;
        const bool stable = progressing && advanced;
        previousCallbacks = callbacks;
        progressing = advanced;
        if (!stable) return Probe::wait;
        if (warmed) return Probe::play;
        warmed = true;
        return Probe::reopen;
    }

    void failed(Time now) {
        candidate = 0;
        nextAttempt = now + std::chrono::seconds(3);
    }
};
} // namespace heq::audio
