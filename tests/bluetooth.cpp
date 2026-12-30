#include "../src/audio/Bluetooth.h"
#include <cassert>
#include <limits>

int main() {
    using namespace heq::audio;
    using namespace std::chrono_literals;
    using State = BluetoothReconnect::State;
    using Probe = BluetoothReconnect::Probe;
    using Time = std::chrono::steady_clock::time_point;

    // Built-in and non-live routes never arm the gate or query clocks.
    BluetoothWakeGate gate;
    uint64_t awake = 15'000'000'000, continuous = 80'000'000'000;
    int reads = 0;
    auto sleepTime = [&] {
        ++reads;
        return BluetoothWakeGate::slept(continuous, awake);
    };
    assert(!gate.needsProbe(sleepTime) && !reads);
    gate.arm(sleepTime(), 250'000'000);
    // A slow watchdog tick without sleep must not trigger a reconnect.
    awake += 9'000'000'000;
    continuous += 9'000'000'000;
    assert(!gate.needsProbe(sleepTime));
    assert(BluetoothWakeGate::slept(3, 4) == 0);
    continuous += 249'999'999;
    assert(!gate.needsProbe(sleepTime));
    ++continuous;
    // Detect wake even if the callbacks continue before the control
    // thread runs. Neither callback may consume the check for the other.
    assert(gate.needsProbe(sleepTime));
    assert(gate.needsProbe(sleepTime));
    gate.arm(sleepTime(), 250'000'000);
    assert(!gate.needsProbe(sleepTime));
    continuous += 3'600'000'000'000;
    assert(gate.needsProbe(sleepTime));

    // The virtual default must still be the object Player opened. Missing
    // identity during wake is distinct from a confirmed switch to speakers.
    assert(classifyDefault(10, "eq", 10, "eq") == DefaultRoute::same);
    assert(classifyDefault(10, "eq", 0, "") == DefaultRoute::unknown);
    assert(classifyDefault(10, "eq", 0, "eq") == DefaultRoute::unknown);
    assert(classifyDefault(10, "eq", 10, "") == DefaultRoute::unknown);
    assert(classifyDefault(10, "eq", 20, "") == DefaultRoute::unknown);
    assert(classifyDefault(10, "eq", 10, "speakers") == DefaultRoute::switched);
    assert(classifyDefault(10, "eq", 20, "speakers") == DefaultRoute::switched);
    assert(classifyDefault(10, "eq", 20, "eq") == DefaultRoute::recreated);
    assert(classifyDefault(0, "eq", 10, "eq") == DefaultRoute::unknown);
    assert(classifyDefault(10, "", 10, "eq") == DefaultRoute::unknown);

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

    // A burst of callbacks (even a large one) followed by a stall must
    // never make the warm-up instance responsible for playing music.
    reconnect.started(Time{} + 14s);
    assert(reconnect.probe(Time{} + 14250ms, 90, true) == Probe::wait);
    assert(reconnect.probe(Time{} + 14500ms, 90, true) == Probe::wait);
    assert(reconnect.probe(Time{} + 14750ms, 91, true) == Probe::wait);
    assert(reconnect.probe(Time{} + 15s, 115, true) == Probe::reopen);

    // A new unit must independently establish sustained I/O. A stopped
    // physical output overrides even continuously advancing callbacks.
    assert(observe(15250ms) == State::ready);
    reconnect.started(Time{} + 15250ms);
    assert(reconnect.probe(Time{} + 15500ms, 20, true) == Probe::wait);
    assert(reconnect.probe(Time{} + 15750ms, 40, false) == Probe::wait);
    assert(reconnect.probe(Time{} + 16s, 60, true) == Probe::wait);
    assert(reconnect.probe(Time{} + 16250ms, 80, true) == Probe::play);

    // If the profile changes between the two opens, start over. A failed
    // playback probe also invalidates the warm-up, including for the same ID.
    assert(observe(17s, 12) == State::device);
    assert(observe(17500ms, 12) == State::ready);
    reconnect.started(Time{} + 17500ms);
    assert(reconnect.probe(Time{} + 17750ms, 2, true) == Probe::wait);
    assert(reconnect.probe(Time{} + 18s, 4, true) == Probe::reopen);
    assert(observe(18250ms, 12, 44100) == State::device);
    assert(observe(18750ms, 12, 44100) == State::ready);
    reconnect.started(Time{} + 18750ms);
    assert(reconnect.probe(Time{} + 19s, 2, true) == Probe::wait);
    assert(reconnect.probe(Time{} + 19250ms, 4, true) == Probe::reopen);
    reconnect.started(Time{} + 19500ms);
    assert(reconnect.probe(Time{} + 20s, 0, true) == Probe::wait);
    assert(reconnect.probe(Time{} + 22s, 0, true) == Probe::failed);
    reconnect.failed(Time{} + 22s);
    assert(observe(23s, 12, 44100) == State::device);
    assert(observe(25s, 12, 44100) == State::ready);
    reconnect.started(Time{} + 25s);
    assert(reconnect.probe(Time{} + 25250ms, 2, true) == Probe::wait);
    assert(reconnect.probe(Time{} + 25500ms, 4, true) == Probe::reopen);

    // Same ID, same rate after sleep. Invalidating the warm-up on wake
    // forces a new stabilization window before either unit is trusted.
    assert(observe(25750ms, 0) == State::device);
    assert(observe(26s, 12, 44100) == State::device);
    assert(observe(26500ms, 12, 44100) == State::ready);
    int checks = 0;
    auto controls = [&] { return ++checks == 3; };
    reconnect.started(Time{} + 26500ms);
    assert(reconnect.probe(Time{} + 26750ms, 2, true, controls) == Probe::wait);
    assert(reconnect.probe(Time{} + 27s, 4, true, controls) == Probe::reopen);
    assert(checks == 0);
    reconnect.started(Time{} + 27250ms);
    assert(reconnect.probe(Time{} + 27500ms, 2, true, controls) == Probe::wait);
    assert(checks == 0);
    // Audio callbacks can precede publication of Bluetooth volume controls.
    assert(reconnect.probe(Time{} + 27750ms, 4, true, controls) == Probe::wait);
    assert(reconnect.probe(Time{} + 28s, 6, true, controls) == Probe::wait);
    assert(reconnect.probe(Time{} + 28250ms, 8, true, controls) == Probe::play);
    reconnect.started(Time{} + 30s);
    assert(reconnect.probe(Time{} + 30250ms, 2, true, controls) == Probe::wait);
    assert(reconnect.probe(Time{} + 30500ms, 4, true, controls) == Probe::wait);
    assert(reconnect.probe(Time{} + 32500ms, 50, true, controls) == Probe::failed);
}
