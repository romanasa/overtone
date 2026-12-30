#pragma once
#import "Localization.h"
#include "Model.h"

// Columns are parameter, original value, current value. Compare the saved
// filter settings, independent of the player's current headroom adjustment.
static NSArray<NSArray<NSString *> *> *profileChanges(NSDictionary *base, NSDictionary *working) {
    const EQConfig before=config(base), after=config(working);
    NSMutableArray *rows=[NSMutableArray new];
    auto db=[](double value){return [num(value) stringByAppendingString:OT(@" дБ")];};
    auto hz=[](double value){return [num(value) stringByAppendingString:OT(@" Гц")];};
    if(before.preamp!=after.preamp)
        [rows addObject:@[OT(@"Предусиление"),db(before.preamp),db(after.preamp)]];

    // Deletions shift subsequent row numbers. New bands are always appended,
    // so match the current prefix to an ordered subset of the original bands.
    // Prefer an unchanged pair over two separate one-field edits.
    int score[33][33]={};
    for(int i=before.count-1;i>=0;--i) for(int j=after.count-1;j>=0;--j) {
        const auto &a=before.bands[i], &b=after.bands[j];
        int edits=(a.type!=b.type)+(a.hz!=b.hz)+(a.db!=b.db)+(a.q!=b.q)+
                  (a.enabled!=b.enabled)+(a.channel!=b.channel);
        int pairScore=edits?7-edits:13;
        score[i][j]=std::max(score[i+1][j],pairScore+score[i+1][j+1]);
    }

    NSArray *types=@[@"Peak",@"Low Shelf",@"High Shelf",@"Low Pass",@"High Pass",@"Notch"];
    NSArray *channels=@[@"L + R",@"L",@"R"];
    auto state=[](bool on){return on?OT(@"Вкл."):OT(@"Выкл.");};
    auto addedOrRemoved=[&](int number,const EQBand& band,bool added){
        auto add=[&](NSString *label,NSString *value){
            NSString *key=[NSString stringWithFormat:@"№%d · %@",number,label];
            [rows addObject:@[key,added?@"—":value,added?value:@"—"]];
        };
        add(added?OT(@"Добавлена"):OT(@"Удалена"),
            [NSString stringWithFormat:@"%@ · %@",types[band.type],hz(band.hz)]);
        add(OT(@"Параметры"),[NSString stringWithFormat:@"%@ · Q %@",db(band.db),num(band.q)]);
        add(OT(@"Канал и состояние"),[NSString stringWithFormat:@"%@ · %@",channels[band.channel],state(band.enabled)]);
    };
    int j=0;
    for(int i=0;i<before.count;++i) {
        const auto& a=before.bands[i];
        if(j==after.count || score[i][j]==score[i+1][j]) {
            addedOrRemoved(i+1,a,false);
            continue;
        }
        const auto& b=after.bands[j];
        NSString *number=i==j?[NSString stringWithFormat:@"№%d",i+1]:
            [NSString stringWithFormat:@"№%d → %d",i+1,j+1];
        auto changed=[&](NSString *label,NSString *oldValue,NSString *newValue){
            NSString *key=[NSString stringWithFormat:@"%@ · %@",number,label];
            [rows addObject:@[key,oldValue,newValue]];
        };
        if(a.type!=b.type)changed(OT(@"Тип"),types[a.type],types[b.type]);
        if(a.hz!=b.hz)changed(OT(@"Частота"),hz(a.hz),hz(b.hz));
        if(a.db!=b.db)changed(OT(@"Усиление"),db(a.db),db(b.db));
        if(a.q!=b.q)changed(OT(@"Добротность"),num(a.q),num(b.q));
        if(a.channel!=b.channel)changed(OT(@"Канал"),channels[a.channel],channels[b.channel]);
        if(a.enabled!=b.enabled)changed(OT(@"Состояние"),state(a.enabled),state(b.enabled));
        ++j;
    }
    for(;j<after.count;++j)addedOrRemoved(j+1,after.bands[j],true);
    return rows;
}
