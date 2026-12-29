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
    Time stableSince{}, nextAttempt{};

public:
    enum class State { device, stereo, ready };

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
        }
        return now - stableSince >= std::chrono::milliseconds(500) && now >= nextAttempt
            ? State::ready : State::device;
    }

    void failed(Time now) {
        candidate = 0;
        nextAttempt = now + std::chrono::seconds(3);
    }
};
} // namespace heq::audio
