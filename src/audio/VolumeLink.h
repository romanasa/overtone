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

    // The Bluetooth audio stream can be running before its volume controls
    // reappear. Only a read-only check is retryable. Once bind starts a
    // hardware write, a failed confirmation must still end the session.
    template<class Controls>
    static bool controlsReady(Controls& io) {
        Level physical, slider;
        return io.readPhysical(physical) && physical.valid() &&
               io.readVirtual(slider) && slider.valid();
    }

    template<class Controls>
    bool bind(Controls& io) {
        const bool reconnect = linked;
        linked = false;
        Level current;
        if (!io.readPhysical(current) || !current.valid()) return false;
        if (!reconnect) {
            physical = current;
            return linked = mirror(io, current);
        }

        // System volume keys still work on Overtone while waiting for
        // Bluetooth. Respect reductions made on either side of the link.
        Level request;
        if (!io.readVirtual(request) || !request.valid()) return false;
        for (int attempt = 0; attempt < 2; ++attempt) {
            const float slider = std::min(displayed.scalar, request.scalar);
            Level target{std::min(slider, current.scalar), displayed.muted || request.muted || current.muted};
            // On devices without a mute control our previous mute set the
            // hardware to zero. Preserve the slider for explicit unmute.
            const bool silenced = displayed.muted && !physical.muted && physical.scalar == 0;
            const float resume = silenced && current.scalar == 0 ? slider : target.scalar;
            if (target != current && !io.apply(current, target, current)) return false;
            // Bluetooth may round to a louder step. While the probe is
            // silent, try one quieter value within the readback tolerance.
            if (current.valid() && current.scalar > target.scalar) {
                Level lower{std::max(0.0f, target.scalar - 0.04f), target.muted};
                if (!io.apply(current, lower, current)) return false;
            }
            if (!current.valid() || current.scalar > target.scalar ||
                (target.muted && !current.muted && current.scalar > 0)) return false;
            physical = current;
            displayed = target.muted && !current.muted ? Level{resume, true} : current;

            // A Bluetooth write can take several ticks. Retry once if a
            // newer key event arrived before mirroring the confirmation.
            Level latest;
            if (!io.readVirtual(latest) || !latest.valid()) return false;
            if (latest == request) return linked = mirror(io, displayed);
            request = latest;
        }
        return false;
    }

    template<class Controls>
    bool sync(Controls& io) {
        return sync(io, [] { return false; });
    }

    // Device queries can span sleep. Never adopt a wake-time hardware reset
    // as a user edit or drop the last verified link on an interrupted read.
    template<class Controls, class Interrupted>
    bool sync(Controls& io, Interrupted interrupted) {
        if (!linked) return false;
        Level actual, request;
        const bool valid = io.readPhysical(actual) && actual.valid() &&
                           io.readVirtual(request) && request.valid();
        if (interrupted()) return true;
        if (!valid) return linked = false;
        auto next = *this;
        const bool ok = next.reconcile(io, actual, request);
        if (interrupted()) return true;
        *this = next;
        return ok;
    }

private:
    template<class Controls>
    bool reconcile(Controls& io, Level actual, Level request) {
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
