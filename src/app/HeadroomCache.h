#pragma once
#include "../audio/DSP.h"
#include <algorithm>
#include <array>
#include <cstdint>

namespace heq::studio {
// Editor, comparison and CLI share recent filter curves on the AppKit thread.
// autoPreamp evaluates Plan::db without preamp. Each caller still applies the
// current gain, safety setting and any listening constraints independently.
inline double cachedPreamp(const EQConfig& c) noexcept {
    if(!validEQ(c) || !c.count)return autoPreamp(c);
    struct Entry {
        EQBand bands[32]{};
        int count=0;
        double limit=0;
        std::uint64_t lastUse=0;

        bool matches(const EQConfig& other) const noexcept {
            if(count!=other.count)return false;
            for(int i=0;i<count;++i){
                const auto& a=bands[i];
                const auto& b=other.bands[i];
                if(a.type!=b.type || a.hz!=b.hz || a.db!=b.db || a.q!=b.q ||
                   a.enabled!=b.enabled || a.channel!=b.channel)return false;
            }
            return true;
        }
    };
    static thread_local std::array<Entry,4> entries{};
    static thread_local std::uint64_t sequence=0;
    auto *oldest=&entries.front();
    for(auto& entry:entries){
        if(entry.matches(c)){
            entry.lastUse=++sequence;
            return entry.limit;
        }
        if(entry.lastUse<oldest->lastUse)oldest=&entry;
    }
    oldest->limit=autoPreamp(c);
    oldest->count=c.count;
    std::copy_n(c.bands,c.count,oldest->bands);
    oldest->lastUse=++sequence;
    return oldest->limit;
}
} // namespace heq::studio
