#import "../src/app/Model.h"
#import "../src/app/ProfileDiff.h"
#include "../src/audio/LiveProtocol.h"
#include <cassert>
#include <cstdio>

// Compare the wire result against the original JSON, not just the converted
// EQConfig. Decimal serialization intentionally uses 15 significant digits.
static EQConfig roundTrip(NSDictionary *profile, bool enabled) {
    assert(validProfile(profile));
    const EQConfig source = config(profile);
    assert(validEQ(source));
    NSData *data = message(source, enabled);
    assert(data.length > 1);
    const char *bytes = static_cast<const char *>(data.bytes);
    heq::LiveCommands live;
    assert(live.feed(bytes, data.length - 1));
    assert(!live.received && !live.pending);
    assert(live.feed(bytes + data.length - 1, 1));
    assert(live.received && live.pending && live.enabled == enabled && live.rejected == 0);
    const EQConfig& c = live.config;
    assert(validEQ(c) && c.count == (int)[profile[@"bands"] count]);
    assert(std::abs(c.preamp - [profile[@"preamp"] doubleValue]) < 1e-10);
    for (int i = 0; i < c.count; ++i) {
        NSDictionary *b = profile[@"bands"][i];
        const auto& out = c.bands[i];
        assert(out.type == [b[@"type"] intValue] && out.channel == [b[@"channel"] intValue]);
        assert(out.enabled == bool([b[@"enabled"] boolValue]));
        assert(std::abs(out.hz - [b[@"hz"] doubleValue]) < 1e-8);
        assert(std::abs(out.db - [b[@"db"] doubleValue]) < 1e-10);
        assert(std::abs(out.q - [b[@"q"] doubleValue]) < 1e-10);
        const auto s = heq::dsp::Section::make(out);
        // Jury stability test for z² + a1 z + a2.
        assert(std::abs(s.a2) < 1 && 1+s.a1+s.a2 > 0 && 1-s.a1+s.a2 > 0);
    }
    return c;
}

static void testProfileChanges() {
    NSDictionary *low=band(1,80,3,0.7), *mid=band(0,700,1,1), *high=band(2,6000,-2,2);
    NSDictionary *base=@{@"name":@"Исходный",@"preamp":@(-3),@"bands":@[low,mid,high]};
    NSMutableDictionary *working=[base mutableCopy];
    working[@"name"]=@"Копия";
    assert(profileChanges(base,working).count==0);
    NSMutableDictionary *modified=[band(0,90,-1,1.2) mutableCopy];
    modified[@"channel"]=@2;
    modified[@"enabled"]=@NO;
    working[@"preamp"]=@(-6);
    working[@"bands"]=@[modified,mid,high];
    auto rows=profileChanges(base,working);
    assert(rows.count==7);
    assert(([rows[0] isEqual:@[@"Предусиление",@"-3 дБ",@"-6 дБ"]]));
    assert(([rows[1] isEqual:@[@"№1 · Тип",@"Low Shelf",@"Peak"]]));
    assert(([rows[2] isEqual:@[@"№1 · Частота",@"80 Гц",@"90 Гц"]]));
    assert(([rows[3] isEqual:@[@"№1 · Усиление",@"3 дБ",@"-1 дБ"]]));
    assert(([rows[4] isEqual:@[@"№1 · Добротность",@"0.7",@"1.2"]]));
    assert(([rows[5] isEqual:@[@"№1 · Канал",@"L + R",@"R"]]));
    assert(([rows[6] isEqual:@[@"№1 · Состояние",@"Вкл.",@"Выкл."]]));

    working[@"preamp"]=base[@"preamp"];
    working[@"bands"]=@[low,high];
    rows=profileChanges(base,working);
    assert(rows.count==3 && [rows[0][0] isEqual:@"№2 · Удалена"] && [rows[0][2] isEqual:@"—"]);
    working[@"bands"]=@[low,band(2,6000,4,2)];
    rows=profileChanges(base,working);
    assert(rows.count==4 && [rows[3][0] isEqual:@"№3 → 2 · Усиление"]);
    working[@"bands"]=@[mid,high,band(0,8000,5,2)];
    rows=profileChanges(base,working);
    assert(rows.count==6 && [rows[0][0] isEqual:@"№1 · Удалена"]);
    assert([rows[3][0] isEqual:@"№3 · Добавлена"] && [rows[3][1] isEqual:@"—"]);
    assert(profileChanges(flat(),base).count==10 && profileChanges(base,flat()).count==10);
    assert(profileChanges(base,base).count==0);
}

int main() {
    @autoreleasepool {
        testProfileChanges();
        NSDictionary *preview = @{@"name":@"Demo", @"details":@"Цель — Flat", @"preamp":@0,
            @"bands":@[band(0,1000,-3,1)], @"warning":@"Расчёт Overtone"};
        NSString *review = summary(preview);
        assert([review containsString:@"Demo\nЦель — Flat"] && [review containsString:@"Предусиление 0 дБ"]);
        assert([review containsString:@"Расчёт Overtone"] && [review containsString:@"ON "]);
        assert(roundTrip(flat(), false).count == 0);
        assert(roundTrip(example(), true).count == 1);
        NSMutableDictionary *left = [band(4, 100, 0, 0.7) mutableCopy];
        left[@"channel"] = @1;
        left[@"enabled"] = @NO;
        NSMutableDictionary *right = [band(5, 13000, 0, 20) mutableCopy];
        right[@"channel"] = @2;
        NSDictionary *custom = @{@"name":@"L/R",@"preamp":@(-1.25),@"bands":@[left,right]};
        roundTrip(custom, false);
        left[@"hz"] = @0;
        assert(!validProfile(custom));

        NSData *data = [NSData dataWithContentsOfFile:@"src/app/Resources/Catalog.json"];
        assert(data);
        NSError *error = nil;
        NSArray *catalog = [NSJSONSerialization JSONObjectWithData:data options:0 error:&error];
        assert(!error && [catalog isKindOfClass:NSArray.class] && catalog.count == 1342);
        NSMutableSet *seen = [NSMutableSet set];
        int bands = 0;
        bool checkedHD600 = false;
        for (NSDictionary *profile in catalog) {
            @autoreleasepool {
                NSString *identifier = str(profile[@"id"]);
                assert(identifier.length && ![seen containsObject:identifier]);
                [seen addObject:identifier];
                assert(detail(profile).length && searchKey(nameOf(profile)).length);
                assert([summary(profile) containsString:nameOf(profile)]);
                EQConfig c = roundTrip(profile, true);
                bands += c.count;
                Equalizer eq;
                assert(eq.configure(c));
                const double pre = autoPreamp(c);
                assert(std::isfinite(pre) && pre >= -40 && pre <= 0);
                if ([identifier isEqualToString:@"sennheiser:hd600::oratory1990_harman_target"]) {
                    assert(c.count == 10 && std::abs(pre + 9.76583) < 0.001);
                    assert(std::abs(responseDB(c,105,1) + 9.328545) < 0.001);
                    assert(std::abs(responseDB(c,11000,2) + 8.464717) < 0.001);
                    assert([catalogCheck(profile,catalog) containsString:@"совпадают"]);
                    NSMutableDictionary *altered=[profile mutableCopy];
                    altered[@"preamp"]=@1;
                    assert([catalogCheck(altered,catalog) containsString:@"предусиление"]);
                    // The HD600 and HD 600 entries have identical audio parameters.
                    NSMutableDictionary *alias=[profile mutableCopy];
                    alias[@"name"]=@"Sennheiser HD 600";
                    alias[@"id"]=@"alias";
                    assert([catalogCheck(altered,@[profile,alias]) containsString:@"предусиление"]);
                    // Two different recommendations must never resolve to the first one.
                    NSMutableDictionary *other=[profile mutableCopy];
                    other[@"preamp"]=@(-7);
                    assert(!catalogCheck(altered,@[profile,alias,other]).length);
                    assert(!catalogCheck(altered,@[other,profile,alias]).length);
                    other[@"preamp"]=profile[@"preamp"];
                    other[@"name"]=@"Sennheiser HD 600 Pro";
                    assert(!catalogCheck(altered,@[profile,other]).length);
                    NSMutableArray *bands=[profile[@"bands"] mutableCopy];
                    bands[0]=band(1,105,-5.5,0.71);altered[@"bands"]=[bands copy];
                    assert(!catalogCheck(altered,catalog).length);
                    altered[@"preamp"]=profile[@"preamp"];
                    assert([catalogCheck(altered,catalog) containsString:@"полосу 1"]);
                    other[@"name"]=profile[@"name"];
                    bands[0]=band(0,20,3,1.1);
                    other[@"bands"]=bands;
                    assert(!catalogCheck(altered,@[profile,other]).length);
                    checkedHD600 = true;
                }
            }
        }
        assert(checkedHD600 && bands == 11522);
        std::printf("Catalog round trip: %lu profiles, %d stable bands\n",
                    (unsigned long)seen.count, bands);
    }
}
