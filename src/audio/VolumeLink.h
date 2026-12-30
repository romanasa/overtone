#pragma once

#include <algorithm>
#include <cmath>

namespace heq::audio {
struct Level {
    float scalar = 0;
    bool muted = false;

    bool valid() const { return std::isfinite(scalar) && scalar >= 0 && scalar <= 1; }
    bool operator==(Level other) const {
        return muted == other.muted && std::abs(scalar - other.scalar) < 0.0001f;
    }
    bool operator!=(Level other) const { return !(*this == other); }
};

// One owner on the Player control thread. The hardware is authoritative
// during setup. Only a subsequent change on the virtual control is a request
// to adjust the hardware. Remember actual readings, including Bluetooth steps.
class VolumeLink {
    Level physical{}, displayed{};
    bool linked = false;

    template<class Controls>
    bool mirror(Controls& io, Level target) {
        return io.mirror(target, displayed) && displayed.valid() && displayed == target;
    }
public:
    bool active() const { return linked; }

    template<class Controls>
    bool bind(Controls& io) {
        const bool reconnect = linked;
        linked = false;
        Level current;
        if (!io.readPhysical(current) || !current.valid()) return false;
        Level target = current;
        if (reconnect) {
            // Re-pairing sometimes restores a much higher Bluetooth level.
            // Carry over attenuation and mute, never a request to raise volume.
            target.scalar = std::min(displayed.scalar, current.scalar);
            target.muted = displayed.muted || current.muted;
            if (target != current && !io.apply(current, target, current)) return false;
            if (!current.valid() || current.scalar > target.scalar + 0.04f ||
                (target.muted && !current.muted && current.scalar > 0)) return false;
            if (target.muted && !current.muted) target.scalar = displayed.scalar;
            else target = current;
        }
        physical = current;
        linked = mirror(io, target);
        return linked;
    }

    template<class Controls>
    bool sync(Controls& io) {
        if (!linked) return false;
        Level actual, request;
        if (!io.readPhysical(actual) || !actual.valid() ||
            !io.readVirtual(request) || !request.valid()) return linked = false;
        const Level observed = request;
        if (actual != physical) {
            // If controls changed on both sides, never undo a concurrent
            // hardware mute or overwrite a quieter setting with a louder one.
            physical = actual;
            if (request == displayed) return linked = mirror(io, actual);
            request.muted = request.muted || actual.muted;
            request.scalar = request.scalar == displayed.scalar ? actual.scalar :
                             std::min(request.scalar, actual.scalar);
            if (request == actual) return linked = mirror(io, actual);
        } else if (request == displayed) return true;
        Level confirmed;
        if (!io.apply(physical, request, confirmed) || !confirmed.valid()) return linked = false;
        physical = confirmed;
        displayed = request;
        // A device with volume but no mute control is silenced at zero.
        // Keep its previous slider value in the UI until explicit unmute.
        if (request.muted && !confirmed.muted && confirmed.scalar == 0) confirmed = request;
        if (confirmed == observed) return true;
        Level latest;
        if (!io.readVirtual(latest) || !latest.valid()) return linked = false;
        if (latest != observed) return true; // Do not overwrite a newer drag event.
        return linked = mirror(io, confirmed);
    }
};
} // namespace heq::audio
