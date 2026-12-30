#pragma once
#import "Localization.h"
#import <AppKit/AppKit.h>
#include "../audio/DSP.h"
#include <sstream>
#include <iomanip>
#include <locale>
#include <cmath>

static NSString *num(double v) { return [NSString stringWithFormat:@"%.8g",v]; }
static NSString *nameOf(NSDictionary *p) { return [p[@"name"] isKindOfClass:NSString.class]?p[@"name"]:OT(@"Без названия"); }
static NSString *str(id s) { return [s isKindOfClass:NSString.class]?s:@""; }
// Localize the generated OPRA note at presentation time. Preserve the
// underlying record and any free text supplied with an imported profile.
static NSString *displayWarning(NSDictionary *p){
    NSString *warning=str(p[@"warning"]);
    if([p[@"source"] isEqual:@"OPRA"] && [warning isEqual:@"В OPRA задана крутизна 12 дБ/окт. Используется приближение Q ≈ 0,707. Сверьте с PDF."])
        return OT(@"В OPRA задана крутизна 12 дБ/окт. Используется приближение Q ≈ 0,707. Сверьте с PDF.");
    return warning;
}
static NSDictionary *band(int type,double hz,double db,double q) {
    return @{@"type":@(type),@"hz":@(hz),@"db":@(db),@"q":@(q),@"enabled":@YES,@"channel":@0};
}
static NSDictionary *flat() {
    return @{@"name":OT(@"Без коррекции"),@"preamp":@0,@"bands":@[],@"source":@"Overtone"};
}
static NSDictionary *example() {
    return @{@"name":OT(@"Тест высоких частот"),@"preamp":@(-6.02),@"bands":@[band(2,1000,-18,0.70710678)],@"source":@"Overtone"};
}
static bool hasNumber(id value) {
    return [value isKindOfClass:NSNumber.class] && std::isfinite([value doubleValue]);
}
static bool validProfile(id p) {
    if (![p isKindOfClass:NSDictionary.class] || !str(p[@"name"]).length ||
        !hasNumber(p[@"preamp"]) || ![p[@"bands"] isKindOfClass:NSArray.class] ||
        [p[@"bands"] count]>32 || [p[@"preamp"] doubleValue]<-40 || [p[@"preamp"] doubleValue]>12) return false;
    for (id b in p[@"bands"]) {
        if (![b isKindOfClass:NSDictionary.class]) return false;
        for (NSString *k in @[@"type",@"hz",@"db",@"q",@"enabled",@"channel"]) if (!hasNumber(b[k])) return false;
        for (NSString *k in @[@"type",@"channel",@"enabled"]) if ([b[k] doubleValue]!=[b[k] intValue]) return false;
        if ([b[@"type"] intValue]<0 || [b[@"type"] intValue]>5 ||
            [b[@"channel"] intValue]<0 || [b[@"channel"] intValue]>2 ||
            [b[@"enabled"] intValue]<0 || [b[@"enabled"] intValue]>1 ||
            [b[@"hz"] doubleValue]<5 || [b[@"hz"] doubleValue]>22000 ||
            std::abs([b[@"db"] doubleValue])>24 ||
            [b[@"q"] doubleValue]<0.1 || [b[@"q"] doubleValue]>20) return false;
    }
    return true;
}
static EQConfig config(NSDictionary *p) {
    EQConfig c{};
    if (!validProfile(p)) return c;
    c.preamp = [p[@"preamp"] doubleValue];
    for (NSDictionary *b in p[@"bands"]) {
        c.bands[c.count++] = {[b[@"type"] intValue],[b[@"hz"] doubleValue],[b[@"db"] doubleValue],
             [b[@"q"] doubleValue],(bool)[b[@"enabled"] boolValue],[b[@"channel"] intValue]};
    }
    return c;
}
static NSData *message(const EQConfig& c, bool enabled) {
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << std::setprecision(15) << "config " << int(enabled) << ' ' << c.preamp << ' ' << c.count;
    for (int i=0;i<c.count;++i) {
        const auto &b=c.bands[i];
        stream << ' ' << b.type << ' ' << b.hz << ' ' << b.db << ' ' << b.q << ' ' << int(b.enabled) << ' ' << b.channel;
    }
    stream << '\n';
    auto s=stream.str();
    return [NSData dataWithBytes:s.data() length:s.size()];
}
static NSString *searchKey(NSString *s) {
    return [[s.lowercaseString componentsSeparatedByCharactersInSet:
        NSCharacterSet.alphanumericCharacterSet.invertedSet] componentsJoinedByString:@""];
}
static NSString *detail(NSDictionary *p) {
    if (str(p[@"details"]).length) return p[@"details"];
    return [NSString stringWithFormat:OT(@"%@  ·  %lu пол."),str(p[@"source"]).length?str(p[@"source"]):OT(@"Свой профиль"),
            (unsigned long)[p[@"bands"] count]];
}
static NSString *summary(NSDictionary *p) {
    NSMutableString *s=[NSMutableString stringWithString:nameOf(p)];
    if(str(p[@"details"]).length)[s appendFormat:@"\n%@",p[@"details"]];
    [s appendFormat:OT(@"\nПредусиление %@ дБ\n%@\n"),num([p[@"preamp"] doubleValue]),displayWarning(p)];
    int i=0;
    for (NSDictionary *b in p[@"bands"]) {
        NSString *kind=@[@"Peak",@"Low shelf",@"High shelf",@"Low pass",@"High pass",@"Notch"][[b[@"type"] intValue]];
        [s appendFormat:OT(@"\n%2d  %@  %-10s  %7g Гц   %+6g дБ   Q %g  %@\n"),++i,
         [b[@"enabled"] boolValue]?@"ON ":@"OFF",kind.UTF8String,[b[@"hz"] doubleValue],
         [b[@"db"] doubleValue],[b[@"q"] doubleValue],@[@"L+R",@"L",@"R"][[b[@"channel"] intValue]]];
        if (str(b[@"note"]).length) [s appendFormat:@"     %@\n", b[@"note"]];
    }
    if (str(p[@"note"]).length) [s appendFormat:@"\n%@",p[@"note"]];
    return s;
}

// OPRA may list the same correction under different IDs and spellings.
// Compare audio parameters exactly, ignoring annotations and record metadata.
static bool sameCorrection(const EQConfig& a,const EQConfig& b) {
    if(a.preamp!=b.preamp || a.count!=b.count)return false;
    for(int i=0;i<a.count;++i){
        const auto& x=a.bands[i];
        const auto& y=b.bands[i];
        if(x.type!=y.type || x.hz!=y.hz || x.db!=y.db || x.q!=y.q ||
           x.enabled!=y.enabled || x.channel!=y.channel)return false;
    }
    return true;
}

// Cross-check the parsed numbers without substituting an OPRA version.
// Match the model as well, so generic presets for unrelated products cannot
// serve as evidence that the correct document was recognized.
static NSString *catalogCheck(NSDictionary *profile,NSArray *catalog) {
    NSString *key=searchKey(nameOf(profile));
    EQConfig c=config(profile);
    if(key.length<4 || !c.count)return @"";
    NSInteger best=3,winners=0;
    NSString *match=nil,*difference=nil,*bestModel=nil;
    EQConfig bestCorrection{};
    for(NSDictionary *ref in catalog){
        if(![ref[@"source"] isEqual:@"OPRA"] || [ref[@"bands"] count]!=NSUInteger(c.count))continue;
        NSString *model=searchKey(nameOf(ref));
        if(model.length<4 || !([key containsString:model] || [model containsString:key]))continue;
        EQConfig r=config(ref);
        if(r.count!=c.count)continue;
        auto different=[](double a,double b){return std::abs(a-b)>0.000001;};
        NSInteger changes=different(c.preamp,r.preamp)?1:0;
        NSString *reason=changes?[NSString stringWithFormat:OT(@"В каталоге предусиление %@ дБ."),num(r.preamp)]:nil;
        for(int i=0;i<c.count && changes<2;++i){
            auto a=c.bands[i],b=r.bands[i];
            if(a.type==b.type && !different(a.hz,b.hz) && !different(a.db,b.db) &&
               !different(a.q,b.q) && a.channel==b.channel && a.enabled==b.enabled)continue;
            ++changes;
            reason=[NSString stringWithFormat:OT(@"Сверьте полосу %d. В каталоге %@, %@ Гц, %@ дБ, Q %@."),
                i+1,@[@"Peak",@"Low Shelf",@"High Shelf",@"Low Pass",@"High Pass",@"Notch"][b.type],
                num(b.hz),num(b.db),num(b.q)];
        }
        if(changes>1 || changes>best)continue;
        if(changes<best){
            best=changes;winners=0;difference=reason;
            bestModel=model;bestCorrection=r;
            match=[NSString stringWithFormat:@"%@ · %@",nameOf(ref),detail(ref)];
        } else if([bestModel isEqualToString:model] && sameCorrection(bestCorrection,r))continue;
        ++winners;
    }
    if(best==0){
        if(winners>1)return OT(@"Полосы и предусиление совпадают с несколькими вариантами в OPRA.");
        return [NSString stringWithFormat:OT(@"Полосы и предусиление совпадают с OPRA · %@."),match];
    }
    if(best==1 && winners==1 && c.count>=4)
        return [NSString stringWithFormat:OT(@"Есть отличие от OPRA · %@. %@"),match,difference];
    return @"";
}
