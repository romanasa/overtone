#include "../src/app/ProfileStudioCore.h"
#include <cassert>
#include <cstdio>
#include <limits>

using namespace heq::studio;

static void headroomCache() {
    // The overlapping boosts make every band field affect the maximum.
    EQConfig original={-5,2,{{0,1000,5,.8,true,1},{0,1250,4,.6,true,1}}};
    const double expected=autoPreamp(original);
    assert(expected<-5 && cachedPreamp(original)==expected);
    for(double gain:{-40.,-7.,0.,12.}){
        auto c=original;c.preamp=gain;
        assert(sameBands(c,original));
        assert(autoPreamp(c)==expected && cachedPreamp(c)==expected);
        assert(variant(c,{})->preamp==std::min(gain,expected));
    }
    auto checkChange=[&](auto edit){
        auto c=original;
        edit(c.bands[1]);
        assert(!sameBands(c,original));
        double changed=autoPreamp(c);
        assert(changed!=expected && cachedPreamp(c)==changed);
        assert(cachedPreamp(original)==expected);
    };
    checkChange([](EQBand& b){b.type=2;});
    checkChange([](EQBand& b){b.hz=1400;});
    checkChange([](EQBand& b){b.db=4.000001;});
    checkChange([](EQBand& b){b.q=1.5;});
    checkChange([](EQBand& b){b.enabled=false;});
    checkChange([](EQBand& b){b.channel=2;});
    for(int count:{1,0,2,-1,33}){
        auto c=original;c.count=count;
        assert(sameBands(original,c)==(count==original.count));
        assert(cachedPreamp(c)==autoPreamp(c));
    }
    // Validate before looking up a curve, including the ignored gain.
    auto invalid=original;invalid.preamp=std::numeric_limits<double>::quiet_NaN();
    assert(cachedPreamp(invalid)==autoPreamp(invalid) && cachedPreamp(original)==expected);
    auto full=original;
    while(full.count<32)full.bands[full.count++]={0,1000,0,1,true,1};
    for(int db=1;db<=8;++db){
        full.bands[31].db=db;
        assert(cachedPreamp(full)==autoPreamp(full));
    }
    assert(cachedPreamp(original)==expected);
}

static void tones() {
    EQConfig entry={-3,2,{{0,750,3,1,true,1},{5,1500,0,1,false,2}}};
    assert(withTone(entry,{})->count==2);
    assert(audible(entry).count==1);
    auto all=withTone(entry,{1,-2,3,4,-5});
    assert(all && validEQ(*all) && all->count==7);
    assert(all->bands[0].channel==1 && !all->bands[1].enabled && all->bands[1].channel==2);
    assert(all->bands[2].type==1 && all->bands[6].type==2);
    for(size_t i=0;i<ranges.size();++i){
        Tone t{};t[i]=-6;
        auto isolated=withTone(entry,t);
        assert(isolated && isolated->count==3 && isolated->bands[2].hz==ranges[i].hz);
        assert(isolated->bands[2].channel==0 && isolated->bands[2].enabled);
        for(int channel:{1,2}){
            double hz=ranges[i].hz;
            double delta=responseDB(*isolated,hz,channel)-responseDB(entry,hz,channel);
            assert(std::abs(delta+(ranges[i].type?3:6))<1e-7);
        }
    }
    assert(!withTone(entry,{6.5}));
    assert(!withTone(entry,{std::numeric_limits<double>::quiet_NaN()}));
    while(entry.count<31)entry.bands[entry.count++]={0,1200,0,1,false,0};
    auto last=withTone(entry,{0,0,0,0,1});
    assert(last && last->count==32 && withTone(*last,{}));
    last->bands[3].enabled=true;
    assert(audible(*last).count==2);
    assert(!withTone(*last,{1}) && !withTone(entry,{1,1}));
}

static void levels() {
    EQConfig boosted{};
    boosted.preamp=12;
    auto reset=variant(boosted,{});
    assert(reset && reset->preamp==0 && boosted.preamp==12);
    boosted.bands[boosted.count++]={0,120,6,1,true,1};
    reset=variant(boosted,{});
    assert(reset && reset->preamp==autoPreamp(boosted) && reset->preamp<-6);
    boosted.preamp=-12;
    assert(variant(boosted,{})->preamp==-12);
    EQConfig a{},b=*withTone(a,{3,0,0,5,0});
    b.bands[1].channel=2;
    auto common=compare(a,b,-2,false);
    assert(common && common->a.preamp==common->b.preamp && common->b.preamp<=autoPreamp(b));
    auto pair=compare(a,b,-2,true);
    assert(pair && pair->a.preamp==common->a.preamp && pair->b.preamp<common->b.preamp);
    assert(std::abs(pair->a.preamp+pinkDB(a)-pair->b.preamp-pinkDB(b))<1e-8);
    auto reverse=compare(b,a,-12,true);
    assert(reverse && reverse->b.preamp==-12 && reverse->a.preamp < -12);
    assert(!compare(a,b,-40,true) && compare(a,b,-40,false));
    a.preamp=12;b.preamp=7;
    assert(compare(a,b,7,false)->a.preamp<=0);
    for(int i=0;i<2;++i)a.bands[a.count++]={0,150,24,1,true,1};
    assert(autoPreamp(a)<-40 && !compare(a,b,0,false) && !variant(a,{}));
    a.count=33;
    assert(!compare(a,b,0,true) && !withTone(a,{}));
}

static void blind() {
    Blind t;
    assert(!t.guess(1));
    assert(t.listen(0)==0 && t.listen(1)==0);
    assert(t.guess(0) && !t.guess(0) && t.answered==1 && t.correct==1);
    assert(t.listen(1)==1 && t.guess(0) && t.answered==2 && t.correct==1);
    t={};
    assert(t.x==-1 && !t.correct && !t.answered);
}

#ifdef __OBJC__
#include "../src/audio/LiveProtocol.h"
static void snapshots() {
    NSMutableDictionary *boosted=[flat() mutableCopy];
    boosted[@"preamp"]=@12;
    NSDictionary *reset=variant(boosted,{});
    assert(validProfile(reset) && [reset[@"preamp"] isEqual:@0] && [boosted[@"preamp"] isEqual:@12]);
    assert(variant(reset,{})==reset);
    boosted[@"bands"]=@[band(0,150,24,1),band(0,150,24,1)];
    assert(!variant(boosted,{}));
    NSData *data=[NSData dataWithContentsOfFile:@"src/app/Resources/Catalog.json"];
    NSArray *items=[NSJSONSerialization JSONObjectWithData:data options:0 error:nullptr];
    NSDictionary *source=nil;
    for(NSDictionary *p in items)
        if([p[@"id"] isEqual:@"sennheiser:hd600::oratory1990_harman_target"])source=p;
    assert(validProfile(source) && [catalogCheck(source,items) length]);
    NSDictionary *b=variant(source,{1,2,-1,.5,3});
    assert(validProfile(b) && [b[@"bands"] count]==15 && [source[@"bands"] count]==10);
    NSDictionary *neutral=variant(source,{});
    assert(validProfile(neutral) && [neutral[@"bands"] isEqual:source[@"bands"]]);
    assert(config(neutral).preamp==std::min(config(source).preamp,autoPreamp(config(source))));
    assert([b[@"preamp"] doubleValue]<=autoPreamp(config(b)));
    for(NSString *key in source)
        if(![key isEqual:@"bands"] && ![key isEqual:@"preamp"])assert([source[key] isEqual:b[key]]);
    for(NSUInteger i=0;i<10;++i)assert([source[@"bands"][i] isEqual:b[@"bands"][i]]);
    NSString *first=copyName(b,@[]);
    NSDictionary *other=@{@"name":first};
    assert(![copyName(b,@[other]) isEqual:first]);
    assert([summary(b) containsString:nameOf(source)] && variant(flat(),{}) && variant(example(),{}));
    auto listening=compare(config(source),config(b),-12,true);
    assert(listening);
    heq::LiveCommands commands;
    for(auto c:{listening->a,listening->b,config(source)}){
        NSData *wire=message(c,true);
        assert(commands.feed(static_cast<const char *>(wire.bytes),wire.length));
        assert(!commands.rejected && commands.enabled && commands.config.count==c.count);
        assert(std::abs(commands.config.preamp-c.preamp)<1e-10);
    }
}
#endif

int main() {
    headroomCache();
    tones();
    levels();
    blind();
#ifdef __OBJC__
    @autoreleasepool { snapshots(); }
#endif
    puts("PASS headroom cache, independent tone controls, A/B headroom, approximate level matching and blind trials");
}
