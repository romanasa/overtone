#pragma once
#include <atomic>
#include <chrono>
#include <cstdint>
#include <string_view>

namespace heq::audio {
// A Core Audio restart can recycle an ID or assign a new one to Overtone.
// A failed UID read alone cannot establish that the user switched outputs.
enum class DefaultRoute { same, unknown, switched, recreated };

inline DefaultRoute classifyDefault(uint32_t expectedID, std::string_view expectedUID,
                                    uint32_t observedID, std::string_view observedUID) {
    if (!expectedID || expectedUID.empty() || !observedID || observedUID.empty())
        return DefaultRoute::unknown;
    if (observedUID != expectedUID) return DefaultRoute::switched;
    return observedID == expectedID ? DefaultRoute::same : DefaultRoute::recreated;
}

inline bool stereoFormat(int outputChannels, double rate) {
    return outputChannels == 2 && rate >= 44100 && rate <= 96000;
}

// A Bluetooth output can retain its ID and rate and resume its callbacks
// after sleep, even with a reset volume. Both render callbacks and the
// watchdog must notice that before using samples from the old route.
class BluetoothWakeGate {
    static_assert(std::atomic<uint64_t>::is_always_lock_free);
    std::atomic<uint64_t> wakeThreshold{UINT64_MAX};
public:
    static uint64_t slept(uint64_t continuous, uint64_t awake) noexcept {
        return continuous > awake ? continuous - awake : 0;
    }
    void arm(uint64_t elapsedSleep, uint64_t tolerance) noexcept {
        wakeThreshold.store(elapsedSleep + tolerance, std::memory_order_release);
    }
    template<class ReadSleep>
    bool needsProbe(ReadSleep read) const noexcept {
        const auto threshold = wakeThreshold.load(std::memory_order_acquire);
        return threshold != UINT64_MAX && read() >= threshold;
    }
};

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
    template<class CheckControls>
    Probe probe(Time now, uint32_t callbacks, bool running, CheckControls controlsReady) {
        if (now >= deadline) return Probe::failed;
        const bool advanced = running && callbacks > previousCallbacks;
        const bool stable = progressing && advanced;
        previousCallbacks = callbacks;
        progressing = advanced;
        if (!stable) return Probe::wait;
        // Keep the second instance silent while Core Audio republishes
        // previously linked controls. Use the existing probe deadline.
        if (warmed) return controlsReady() ? Probe::play : Probe::wait;
        warmed = true;
        return Probe::reopen;
    }

    Probe probe(Time now, uint32_t callbacks, bool running) {
        return probe(now, callbacks, running, [] { return true; });
    }

    void failed(Time now) {
        candidate = 0;
        nextAttempt = now + std::chrono::seconds(3);
    }
};
} // namespace heq::audio
