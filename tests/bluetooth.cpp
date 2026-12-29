#include "../src/audio/Bluetooth.h"
#include <cassert>
#include <limits>

int main() {
    using namespace heq::audio;
    using namespace std::chrono_literals;
    using State = BluetoothReconnect::State;
    using Time = std::chrono::steady_clock::time_point;

    assert(stereoFormat(2, 44100) && stereoFormat(2, 48000) && stereoFormat(2, 96000));
    assert(!stereoFormat(1, 48000) && !stereoFormat(-1, 48000) && !stereoFormat(6, 48000));
    assert(!stereoFormat(2, 32000) && !stereoFormat(2, 192000));
    assert(!stereoFormat(2, std::numeric_limits<double>::quiet_NaN()));

    BluetoothReconnect reconnect;
    auto observe = [&](std::chrono::milliseconds time, uint32_t id = 11, double rate = 48000,
                       int channels = 2, const char* uid = "buds", bool bluetooth = true,
                       bool alive = true) {
        return reconnect.observe(Time{} + time, "buds", id, uid, bluetooth, alive, channels, rate);
    };

    // Device IDs can be recycled. A new headset, a dead device or a wired
    // route must never inherit the suspended profile.
    assert(observe(0ms, 0) == State::device);
    assert(observe(1s, 11, 48000, 2, "other") == State::device);
    assert(observe(2s, 11, 48000, 2, "buds", false) == State::device);
    assert(observe(3s, 11, 48000, 2, "buds", true, false) == State::device);
    assert(observe(4s) == State::device);
    assert(observe(4499ms) == State::device);
    assert(observe(4500ms) == State::ready);

    // A call changes channels or rate. Reconnect to the same UID even if
    // Core Audio assigned a different ID, but wait for both fields to settle.
    assert(observe(5s, 11, 16000, 1) == State::stereo);
    assert(observe(6s, 11, 24000) == State::stereo);
    assert(observe(7s) == State::device);
    assert(observe(7500ms, 12) == State::device);
    assert(observe(8s, 12, 44100) == State::device);
    assert(observe(8500ms, 12, 44100) == State::ready);

    // Identity / format are checked again during the silent AUHAL startup.
    assert(observe(9s, 12, 44100, 2, "other") == State::device);
    assert(observe(10s, 12, 44100) == State::device);
    assert(observe(10500ms, 12, 44100) == State::ready);
    reconnect.failed(Time{} + 11s);
    assert(observe(12s) == State::device);
    assert(observe(13999ms) == State::device);
    assert(observe(14s) == State::ready);
}
