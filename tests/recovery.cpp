#include "../src/audio/RouteRecovery.h"
#include <cassert>
#include <limits>

using namespace heq::audio;

namespace {
struct Routes {
    uint32_t current = 1, found = 2;
    std::string source = testUID, headset = "pair-A";
    bool available = true, readable = true, succeeds = true;
    bool manual = false, restart = false, recycled = false;
    Level device{.2f, false}, slider{.2f, false};
    int writes = 0;

    uint32_t currentID() const { return current; }
    std::string identity(uint32_t id) const {
        if (id == 1 || id == 4) return source;
        if (id == 2) return headset;
        return id == 3 ? "speakers" : "";
    }
    uint32_t lookup(const std::string& s) const { return s == "pair-A" ? found : 0; }
    bool playable(uint32_t id) const { return available && id == 2; }
    bool levels(uint32_t id, uint32_t eq, const std::string& saved, Level& hw, Level& virt) {
        assert(id == 2 && eq == 1 && saved == "pair-A");
        if (manual) current = 3;
        if (restart) current = 4;
        hw = device;
        virt = slider;
        return readable;
    }
    bool select(uint32_t dest, const std::string& target, uint32_t from, const std::string& uid) {
        assert(dest == 2 && current == from && from == 1 && uid == testUID && target == headset);
        ++writes;
        if (!succeeds) return false;
        current = dest;
        if (recycled) headset = "pair-B";
        return true;
    }
};

void refuse(Routes r, Handoff mode = Handoff::linked, const std::string& uid = "pair-A") {
    assert(restoreRoute(r, uid, {mode, 1}) == Recovery::failed && r.writes == 0);
}
void accept(Routes r, Handoff mode = Handoff::linked) {
    assert(restoreRoute(r, "pair-A", {mode, 1}) == Recovery::restored && r.current == 2 && r.writes == 1);
}
}

int main() {
    // Stop, UI crash and signal recovery of a linked pair all require a
    // confirmed device level. A pending volume key must not leak through.
    accept({});
    for (Level before : {Level{.2f, false}, Level{.2f, true}, Level{.1f, false}}) {
        Routes startup;
        SessionRoute starting{Handoff::starting, 1, before};
        const bool ok = !before.muted && before.scalar >= startup.device.scalar;
        assert(restoreRoute(startup, "pair-A", starting) == (ok ? Recovery::restored : Recovery::failed));
        assert(startup.writes == int(ok));
        startup = {};
        startup.slider.muted = true;
        assert(restoreRoute(startup, "pair-A", starting) == Recovery::failed && !startup.writes);
    }
    for (Level pending : {Level{.2f, true}, Level{0, false}, Level{.1f, false}}) {
        Routes r;
        r.slider = pending;
        refuse(r);
        r.device = pending;
        accept(r);
    }
    Routes r;
    r.slider = {.1f, true};
    r.device = {0, false}; // No mute control.
    accept(r);
    r = {};
    r.device = {.1f, false};
    refuse(r, Handoff::unknown); // WAIT, EOF with software gain, failed sync.
    r.readable = false;
    refuse(r);
    accept(r, Handoff::paused);
    r.available = false;
    refuse(r, Handoff::paused);

    r = {};
    r.slider.scalar = std::numeric_limits<float>::quiet_NaN();
    refuse(r);
    r = {};
    refuse(r, Handoff::linked, "");
    refuse(r, Handoff::linked, testUID);
    refuse(r, Handoff::linked, std::string("pair-A\0extra", 12));
    refuse(r, Handoff::linked, std::string(routeLimit, 'x'));
    assert(validSavedRoute(std::string(routeLimit - 1, 'x')));
    assert(!validSavedRoute(std::string(routeLimit, 'x')));
    r.current = 0;
    refuse(r);
    r.current = 1;
    r.source.clear();
    refuse(r);
    r = {};
    r.found = 0;
    refuse(r);
    r = {};
    r.headset = "pair-B";
    refuse(r);
    r = {};
    r.available = false;
    refuse(r);
    r = {};
    r.current = 4; // Replacement Overtone already present when recovery begins.
    r.slider = {1, false};
    refuse(r);
    refuse(r, Handoff::paused);
    r = {};
    r.restart = true;
    refuse(r);

    r = {};
    r.manual = true;
    assert(restoreRoute(r, "pair-A", {Handoff::linked, 1}) == Recovery::unchanged);
    assert(r.current == 3 && r.writes == 0);
    assert(restoreRoute(r, "pair-A", {Handoff::paused, 1}) == Recovery::unchanged && r.writes == 0);
    for (bool recycled : {false, true}) {
        r = {};
        r.succeeds = r.recycled = recycled;
        assert(restoreRoute(r, "pair-A", {Handoff::linked, 1}) == Recovery::failed && r.writes == 1);
    }
}
