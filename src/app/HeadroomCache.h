#pragma once
#include "../audio/DSP.h"
#include <algorithm>
#include <array>
#include <cstdint>

namespace heq::studio {
// Both the graph (before preamp) and auto headroom depend on the same bands.
inline bool sameBands(const EQConfig& a,const EQConfig& b) noexcept {
    if(a.count!=b.count || a.count<0 || a.count>32)return false;
    for(int i=0;i<a.count;i++){
        const auto& x=a.bands[i];
        const auto& y=b.bands[i];
        if(x.type!=y.type || x.hz!=y.hz || x.db!=y.db || x.q!=y.q ||
           x.enabled!=y.enabled || x.channel!=y.channel)return false;
    }
    return true;
}
// Editor, comparison and CLI share recent filter curves on the AppKit thread.
// autoPreamp evaluates Plan::db without preamp. Each caller still applies the
// current gain, safety setting and any listening constraints independently.
inline double cachedPreamp(const EQConfig& c) noexcept {
    if(!validEQ(c) || !c.count)return autoPreamp(c);
    struct Entry {
        EQConfig curve{};
        double limit=0;
        std::uint64_t lastUse=0;
    };
    static thread_local std::array<Entry,4> entries{};
    static thread_local std::uint64_t sequence=0;
    auto *oldest=&entries.front();
    for(auto& entry:entries){
        if(sameBands(entry.curve,c)){
            entry.lastUse=++sequence;
            return entry.limit;
        }
        if(entry.lastUse<oldest->lastUse)oldest=&entry;
    }
    oldest->limit=autoPreamp(c);
    oldest->curve=c;
    oldest->lastUse=++sequence;
    return oldest->limit;
}
} // namespace heq::studio
