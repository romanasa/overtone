#pragma once

#include "VolumeLink.h"
#include <cstdint>
#include <string>

namespace heq::audio {
inline constexpr const char *testUID = "local.haleq.stereo";
inline constexpr size_t routeLimit = 2048;

inline bool validSavedRoute(const std::string& saved) {
    return !saved.empty() && saved.size() < routeLimit && saved != testUID &&
           saved.find('\0') == std::string::npos;
}

// Only an explicit stop after a pause warning can bypass the level check.
// With software attenuation even a lower hardware scalar can be louder when
// played directly. Never infer a hardware link from two similar readings.
enum class Handoff { unknown, starting, linked, paused };
struct SessionRoute {
    Handoff handoff = Handoff::unknown;
    uint32_t eq = 0;
    Level before{};
};

inline bool safeDirectLevel(SessionRoute session, Level physical, Level slider) {
    if (!physical.valid() || !slider.valid()) return false;
    if (physical.muted || physical.scalar == 0) return true;
    if (slider.muted || physical.scalar > slider.scalar) return false;
    // A cancellation while selecting Overtone can precede the first
    // volume bind. Limit it to the level observed before switching.
    if (session.handoff == Handoff::starting)
        return session.before.valid() && !session.before.muted && physical.scalar <= session.before.scalar;
    return session.handoff == Handoff::linked;
}

enum class Recovery { unchanged, restored, failed };

// Called on the Player control thread under the per-user journal lock.
// Resolve the UID again after enumeration. The audio server can reuse IDs.
template<class Devices>
Recovery restoreRoute(Devices& devices, const std::string& saved, SessionRoute session) {
    const auto eq = devices.currentID();
    const auto source = devices.identity(eq);
    if (!eq || source.empty()) return Recovery::failed;
    if (source != testUID) return Recovery::unchanged;
    // A replacement HAL object can have a fresh, unmuted slider. Do not
    // trust its readings or a pause confirmation from a previous route.
    if ((session.eq || session.handoff != Handoff::unknown) && session.eq != eq)
        return Recovery::failed;
    if (!validSavedRoute(saved)) return Recovery::failed;
    const auto dest = devices.lookup(saved);
    if (!dest || dest == eq || devices.identity(dest) != saved || !devices.playable(dest))
        return Recovery::failed;
    if (session.handoff != Handoff::paused) {
        Level physical, slider;
        if (!devices.levels(dest, eq, saved, physical, slider) ||
            !safeDirectLevel(session, physical, slider)) return Recovery::failed;
    }
    const auto now = devices.currentID();
    const auto uid = devices.identity(now);
    if (!now || uid.empty()) return Recovery::failed;
    if (uid != testUID) return Recovery::unchanged;
    if (now != eq || !devices.select(dest, saved, eq, source)) return Recovery::failed;
    return devices.currentID() == dest && devices.identity(dest) == saved ?
        Recovery::restored : Recovery::failed;
}
} // namespace heq::audio
