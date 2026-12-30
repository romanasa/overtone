#include "../src/audio/VolumeLink.h"
#include <cassert>
#include <limits>

using namespace heq::audio;

struct Controls {
    Level hardware{0.25f, false}, slider{1.0f, false};
    bool readable = true, writable = true, hasMute = true;
    bool canMirror = true, drag = false;
    int steps = 0, writes = 0;
    bool readPhysical(Level& out) { out = hardware; return readable; }
    bool readVirtual(Level& out) { out = slider; return readable; }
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

int main() {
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
