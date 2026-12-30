#pragma once

#include "DSP.h"
#include <chrono>
#include <cstdint>
#include <locale>
#include <optional>
#include <sstream>
#include <string>

namespace heq {

// poll() takes whole milliseconds. Rounding down often wakes the control
// thread just before the watchdog deadline and forces another 1 ms wait.
inline int watchdogTimeout(std::chrono::steady_clock::duration remaining) noexcept {
    const auto ms = std::chrono::ceil<std::chrono::milliseconds>(remaining).count();
    return ms > 0 ? int(ms) : 1;
}

// Owned by the command thread. Commands may span pipe reads or arrive in
// batches. Publish only fully validated snapshots, coalescing slider updates.
class LiveCommands {
    static constexpr size_t limit = 16384;
    std::string partial;
    bool oversize = false;
    std::optional<bool> testTarget;
    bool meterVisible = true;
    bool sentSilence = false;
    std::chrono::steady_clock::time_point nextMeter{};

    template<class T>
    static bool token(std::istream& input, T& v) {
        if (!(input >> v)) return false;
        // Numeric extraction alone would accept two concatenated numbers.
        const int c = input.peek();
        return c == std::char_traits<char>::eof() || c == ' ' || c == '\t' || c == '\r';
    }
    static bool flag(std::istream& input, bool& result) {
        std::string s;
        if (!token(input, s) || (s != "1" && s != "0")) return false;
        result = s == "1";
        return true;
    }
    static bool end(std::istream& input) {
        std::string extra;
        return !(input >> extra);
    }

    bool command() {
        std::istringstream input(partial);
        input.imbue(std::locale::classic());
        std::string op;
        if (!token(input, op)) return false;
        if ((op == "quit" || (received && op == "quit-paused")) && end(input)) {
            paused = op == "quit-paused";
            quit = true;
            return true;
        }
        // Older players ignore unknown commands after the initial config.
        if (op == "meter" && received) {
            bool visible;
            if (!flag(input, visible) || !end(input)) return false;
            if (visible && !meterVisible) sentSilence = false;
            meterVisible = visible;
            return true;
        }
        if (op == "test" && received) {
            // The window toggles. Automation sets a target, even after the
            // tone ends on its own. Keep wire order within a single read.
            input >> std::ws;
            if (input.eof()) toggleTest = !toggleTest;
            else {
                bool play;
                if (!flag(input, play) || !end(input)) return false;
                testTarget = play;
                toggleTest = false;
            }
            return true;
        }
        EQConfig next{};
        bool on = false;
        if (op != "config" || !flag(input, on) || !token(input, next.preamp) ||
            !token(input, next.count) || next.count < 0 || next.count > 32) return false;
        for (int i = 0; i < next.count; ++i) {
            auto& b = next.bands[i];
            if (!token(input, b.type) || !token(input, b.hz) || !token(input, b.db) ||
                !token(input, b.q) || !flag(input, b.enabled) || !token(input, b.channel))
                return false;
        }
        if (!end(input) || !validEQ(next)) return false;
        config = next;
        enabled = on;
        received = pending = true;
        return true;
    }

public:
    EQConfig config{};
    bool enabled = false, received = false, pending = false;
    bool toggleTest = false, quit = false, paused = false;
    unsigned rejected = 0;

    // Keep diagnostics fresh while the editor is hidden. Only throttle the
    // message, never the route watchdog or volume synchronization.
    bool takeMeterTick(std::chrono::steady_clock::time_point now, uint32_t peak) noexcept {
        // Forward the start of silence once. A steady zero needs only the
        // diagnostic heartbeat, even with the editor open. Resume immediately.
        if ((!meterVisible || (!peak && sentSilence)) && now < nextMeter) return false;
        sentSilence = peak == 0;
        nextMeter = now + std::chrono::milliseconds(500);
        return true;
    }

    bool consumeTestChange(bool playing) {
        const bool desired = testTarget.value_or(playing) != toggleTest;
        testTarget.reset();
        toggleTest = false;
        return desired != playing;
    }

    // Invalid initial configuration prevents activation. An invalid later edit
    // leaves the last accepted snapshot intact.
    bool feed(const char* bytes, size_t size) {
        for (size_t i = 0; i < size && !quit; ++i) {
            if (bytes[i] == '\n') {
                const bool ok = !oversize && command();
                partial.clear();
                oversize = false;
                if (!ok) {
                    ++rejected;
                    if (!received) return false;
                }
            } else if (partial.size() == limit) {
                oversize = true;
            } else {
                partial += bytes[i];
            }
        }
        return true;
    }
};

} // namespace heq
