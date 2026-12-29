#pragma once

#include "DSP.h"
#include <locale>
#include <sstream>
#include <string>

namespace heq {

// Owned by the command thread. Commands may span pipe reads or arrive in
// batches. Publish only fully validated snapshots, coalescing slider updates.
class LiveCommands {
    static constexpr size_t limit = 16384;
    std::string partial;
    bool oversize = false;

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
        if (op == "quit" && end(input)) {
            quit = true;
            return true;
        }
        if (op == "test" && received && end(input)) {
            toggleTest = !toggleTest;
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
    bool toggleTest = false, quit = false;
    unsigned rejected = 0;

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
