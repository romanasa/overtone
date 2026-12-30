#include "../src/audio/VolumeLink.h"
#include <cassert>
#include <limits>

using namespace heq::audio;

struct Controls {
    Level hardware{0.25f, false}, slider{1.0f, false};
    bool readable = true, writable = true, hasMute = true;
    bool canMirror = true, drag = false, sliderReadable = true;
    int steps = 0, writes = 0;
    bool readPhysical(Level& out) { out = hardware; return readable; }
    bool readVirtual(Level& out) { out = slider; return readable && sliderReadable; }
    bool mirror(Level target, Level& result) {
        if (!canMirror) return false;
        result = slider = target;
        return true;
    }
    bool apply(Level before, Level target, Level& result) {
        if (hardware != before || !writable) return false;
        ++writes;
        if (!hasMute && target.muted) target = {0, false};
        if (steps) target.scalar = std::round(target.scalar * steps) / steps;
        result = hardware = target;
        if (drag) slider.scalar = 0.32f;
        return true;
    }
};

static void reconnectDuringWait() {
    // The system volume keys still control Overtone while the headphones
    // are unavailable. Rebinding must preserve any new attenuation or mute.
    for (Level changed : {Level{0.65f, true}, Level{0.10f, false}, Level{0, false}}) {
        Controls io;
        VolumeLink link;
        io.hardware = {0.65f, false};
        assert(link.bind(io));
        io.slider = changed;
        assert(link.bind(io) && io.hardware == changed && io.slider == changed);
        assert(link.sync(io) && io.writes == 1);
    }

    Controls io;
    VolumeLink link;
    assert(link.bind(io));
    io.hardware.scalar = 0.9f;
    io.slider.scalar = 0.8f;
    assert(link.bind(io) && io.hardware.scalar == 0.25f && io.slider == io.hardware);
    io.hardware = {0.05f, false};
    io.slider = {0.10f, true};
    assert(link.bind(io) && io.hardware.scalar == 0.05f && io.hardware.muted);

    // An emulated mute holds the hardware at zero. Keep the quieter slider
    // setting for an explicit unmute, including after another reconnect.
    io = {};
    io.hasMute = false;
    link = {};
    assert(link.bind(io));
    io.slider = {0.15f, true};
    assert(link.bind(io) && io.hardware.scalar == 0 && io.slider.muted);
    io.slider.scalar = 0.1f;
    assert(link.bind(io) && io.hardware.scalar == 0 && io.slider.muted);
    io.hardware.scalar = 0.9f;
    assert(link.bind(io) && io.hardware.scalar == 0 && io.slider.muted);
    io.slider.muted = false;
    assert(link.sync(io) && io.hardware.scalar == 0.1f);

    // Rounding upward is fine for an explicit key press, never for
    // automatic recovery. Clamp to the next safe step or silence.
    for (float limit : {0.47f, 0.035f}) {
        io = {};
        link = {};
        io.steps = 16;
        io.hardware.scalar = 0.47f;
        assert(link.bind(io));
        io.slider.scalar = limit;
        io.hardware.scalar = 0.9f;
        assert(link.bind(io) && io.hardware.scalar <= limit && io.slider == io.hardware);
        assert(io.writes == 2 && (limit < 0.04f ? io.slider.scalar == 0 : io.slider.scalar > 0));
    }

    // A drag can arrive while Bluetooth confirms the first write.
    io = {};
    link = {};
    io.hardware.scalar = 0.65f;
    assert(link.bind(io));
    io.hardware.scalar = 0.9f;
    io.drag = true;
    assert(link.bind(io) && io.hardware.scalar == 0.32f && io.hardware == io.slider);
    assert(link.sync(io) && io.writes == 2);

    io = {};
    link = {};
    assert(link.bind(io));
    io.hardware.scalar = 0.8f;
    io.slider.muted = true;
    io.sliderReadable = false;
    assert(!VolumeLink::controlsReady(io) && link.active() && !io.writes);
    assert(!link.bind(io) && !link.active() && io.slider.muted && io.writes == 0);

    // The pre-sleep level remains authoritative during transient failures.
    io = {};
    link = {};
    assert(link.bind(io));
    io.hardware.scalar = 0.95f;
    io.readable = false;
    assert(!VolumeLink::controlsReady(io) && link.active() && !io.writes);
    io.readable = true;
    io.slider.scalar = 0.12f;
    assert(VolumeLink::controlsReady(io) && link.active() && !io.writes);
    assert(link.bind(io) && io.hardware.scalar == 0.12f && io.writes == 1);
}

int main() {
    // Sleep while reading the controls: even a valid new level belongs to
    // the next route. Reconnect using the old ceiling, including mute.
    for (bool readable : {true, false}) {
        struct SleepDuringRead : Controls {
            bool sleeping = false;
            bool readPhysical(Level& out) {
                sleeping = true;
                return Controls::readPhysical(out);
            }
        } io;
        VolumeLink link;
        io.hardware = {0.12f, true};
        assert(link.bind(io));
        io.sleeping = false;
        io.readable = readable;
        io.hardware = {0.95f, false};
        assert(link.sync(io, [&] { return io.sleeping; }) && link.active());
        assert(io.slider.scalar == 0.12f && io.slider.muted && !io.writes);
        io.readable = true;
        assert(link.bind(io) && io.hardware.scalar == 0.12f && io.hardware.muted);
    }
    reconnectDuringWait();
    Controls io;
    VolumeLink link;
    // The last virtual setting can belong to a different, louder device.
    assert(link.bind(io) && io.slider == io.hardware && io.writes == 0);
    io.slider.scalar = 0.375f;
    assert(link.sync(io) && io.hardware.scalar == 0.375f && io.writes == 1);
    for (int n = 0; n < 100; ++n) {
        // Stop, return directly to the device and start a new session.
        link = {};
        assert(link.bind(io) && link.sync(io));
        assert(io.hardware.scalar == 0.375f && io.slider == io.hardware && io.writes == 1);
    }

    io.hardware.scalar = 0.125f;
    io.slider.scalar = 0.875f;
    assert(link.sync(io) && io.slider.scalar == 0.125f && io.writes == 1);
    io.slider.muted = true;
    io.hardware.scalar = 0.15f;
    assert(link.sync(io) && io.hardware.muted && io.hardware.scalar == 0.15f);
    assert(io.slider == io.hardware && link.sync(io) && io.hardware.scalar == 0.15f);
    io.hardware = {0.95f, false}; // The same pair came back at a higher level.
    assert(link.bind(io) && io.hardware.muted && io.hardware.scalar == 0.15f);
    io.slider.muted = false;
    assert(link.sync(io) && !io.hardware.muted && io.hardware.scalar == 0.15f);
    io.hardware = {0.05f, true};
    const int writes = io.writes;
    assert(link.bind(io) && io.slider == io.hardware && io.writes == writes);

    // When a hardware mute switch is unavailable, only an explicit unmute
    // can bring the volume back from zero.
    io = {};
    io.hasMute = false;
    link = {};
    assert(link.bind(io));
    io.slider.muted = true;
    assert(link.sync(io) && io.hardware.scalar == 0 && io.slider.muted);
    assert(link.sync(io) && link.bind(io) && io.hardware.scalar == 0 && io.slider.muted);
    io.slider.muted = false;
    assert(link.sync(io) && io.hardware.scalar == 0.25f);
    io.slider.scalar = 0;
    assert(link.sync(io) && io.hardware.scalar == 0 && !io.slider.muted);

    // Bluetooth steps are mirrored, never repeatedly sent back to hardware.
    io.steps = 16;
    io.slider.scalar = 0.47f;
    assert(link.sync(io) && io.hardware.scalar == 0.5f && io.slider == io.hardware);
    int count = io.writes;
    for (int n = 0; n < 10; ++n) assert(link.sync(io) && io.writes == count);
    io.drag = true;
    io.slider.scalar = 0.42f;
    assert(link.sync(io) && io.slider.scalar == 0.32f);
    io.drag = false;
    assert(link.sync(io) && io.hardware.scalar == 0.3125f && io.slider == io.hardware);

    // Denied, invalid or unreadable controls must fall back without a
    // guessed volume or repeated attempts to set a physical level.
    io.writable = false;
    io.slider.scalar = 0.10f;
    assert(!link.sync(io) && !link.active() && io.slider.scalar == 0.10f);
    io = {};
    io.readable = false;
    assert(!link.bind(io) && io.writes == 0);
    io.readable = true;
    io.canMirror = false;
    assert(!link.bind(io) && io.writes == 0);
    io.canMirror = true;
    io.hardware.scalar = std::numeric_limits<float>::quiet_NaN();
    assert(!link.bind(io) && io.writes == 0);
}
