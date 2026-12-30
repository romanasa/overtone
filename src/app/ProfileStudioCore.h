#pragma once
#include "HeadroomCache.h"
#include <array>
#include <optional>

namespace heq::studio {
// Ordinary stereo bands, appended after the user's filters. A zero control
// consumes no slot. Always build from the same snapshot during a gesture.
constexpr std::array<EQBand,5> ranges={{
    {1,55,0,.707,true,0}, {0,140,0,.85,true,0}, {0,900,0,.65,true,0},
    {0,4200,0,.85,true,0}, {2,11000,0,.707,true,0}
}};
using Tone=std::array<double,ranges.size()>;

inline std::optional<EQConfig> withTone(EQConfig c,const Tone& gains) {
    if(!validEQ(c))return {};
    for(size_t i=0;i<ranges.size();i++){
        if(!gains[i])continue;
        if(!std::isfinite(gains[i]) || std::abs(gains[i])>6 || c.count>=32)return {};
        auto b=ranges[i];b.db=gains[i];
        c.bands[c.count++]=b;
    }
    return c;
}

// Save and apply use B's own headroom, including after a reset to an
// original with positive gain. Listening compensation stays in compare().
inline std::optional<EQConfig> variant(const EQConfig& seed,const Tone& tone) {
    auto next=withTone(seed,tone);
    if(!next)return {};
    next->preamp=std::min(next->preamp,cachedPreamp(*next));
    if(next->preamp < -40)return {};
    return next;
}

// Neutral or disabled rows alone cannot make an ABX trial meaningful.
inline EQConfig audible(const EQConfig& c) {
    EQConfig result{};result.preamp=c.preamp;
    for(int i=0;i<c.count;i++){
        auto b=c.bands[i];
        if(!b.enabled || (b.type<3 && b.db==0))continue;
        if(b.type>=3)b.db=0;
        result.bands[result.count++]=b;
    }
    return result;
}

// Equal energy per octave. Average the two channels in linear power before
// converting to dB. This estimates the level of pink noise, not perception.
inline double pinkDB(const EQConfig& c) {
    const heq::dsp::Plan plan(c);
    constexpr int points=512;
    double power=0;
    for(int i=0;i<points;i++){
        const double hz=20*std::pow(1000.,(i+.5)/points);
        for(int channel:{1,2})power+=std::pow(10.,plan.db(hz,channel,false)/10);
    }
    return 10*std::log10(power/(2*points));
}

struct Pair { EQConfig a,b; };
inline std::optional<Pair> compare(EQConfig a,EQConfig b,double current,bool match) {
    if(!validEQ(a) || !validEQ(b) || !std::isfinite(current))return {};
    // Always honor both headroom estimates, even with editor safety off.
    double common=std::min({0.,current,a.preamp,b.preamp,cachedPreamp(a),cachedPreamp(b)});
    if(common < -40)return {};
    a.preamp=b.preamp=common;
    if(match){
        double delta=pinkDB(a)-pinkDB(b);
        if(!std::isfinite(delta) || common-std::abs(delta)<-40)return {};
        if(delta>0)a.preamp-=delta;else b.preamp+=delta;
    }
    return Pair{a,b};
}

struct Blind {
    int x=-1;
    unsigned correct=0, answered=0;
    int listen(int side) {
        if(x<0)x=side;
        return x;
    }
    bool guess(int side) {
        if(x<0)return false;
        ++answered;
        if(x==side)++correct;
        x=-1;
        return true;
    }
};
} // namespace heq::studio

#ifdef __OBJC__
#import "Localization.h"
#import "Model.h"

namespace heq::studio {
inline NSDictionary *variant(NSDictionary *seed,const Tone& tone) {
    if(!validProfile(seed))return nil;
    const auto next=variant(config(seed),tone);
    if(!next)return nil;
    NSArray *source=seed[@"bands"];
    if(int(source.count)==next->count && [seed[@"preamp"] doubleValue]==next->preamp)return seed;
    NSMutableArray *bands=[source mutableCopy];
    for(int i=int(source.count);i<next->count;++i){
        const auto& b=next->bands[i];
        [bands addObject:band(b.type,b.hz,b.db,b.q)];
    }
    NSMutableDictionary *profile=[seed mutableCopy];
    profile[@"bands"]=[bands copy];
    profile[@"preamp"]=@(next->preamp);
    return validProfile(profile)?[profile copy]:nil;
}

inline bool taken(NSString *name,NSArray *favorites) {
    for(NSDictionary *item in favorites)if([nameOf(item) isEqual:name])return true;
    return false;
}

inline NSString *copyName(NSDictionary *p,NSArray *favorites) {
    NSString *root=nameOf(p);
    if(root.length>220)root=[root substringToIndex:[root rangeOfComposedCharacterSequenceAtIndex:220].location];
    NSString *proposed=[root stringByAppendingString:OT(@" · Мой тон")];
    if(!taken(proposed,favorites))return proposed;
    for(int i=2;;i++){
        NSString *name=[proposed stringByAppendingFormat:@" %d",i];
        if(!taken(name,favorites))return name;
    }
}
} // namespace heq::studio
#endif
