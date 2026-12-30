#pragma once
#import "Localization.h"
// Included after the editor's AppKit helpers. Only the host owns Player,
// working, the library, and undo. The sheet edits its own snapshots.
#import "ProfileStudioCore.h"

// A disconnected Player substitute for the packaged smoke test.
@interface HEQPreviewRecorder : HEQSession
@property(strong) NSMutableArray<NSData *> *packets;
@end
@implementation HEQPreviewRecorder
- (void)send:(NSData *)data {
    if(!_packets)_packets=[NSMutableArray new];
    [_packets addObject:data];
}
@end

@interface HEQProfileStudio : NSPanel {
    NSDictionary *seed,*proposal;
    heq::studio::Tone tone;
    std::optional<heq::studio::Pair> pair;
    heq::studio::Blind trial;
    double initialLevel;
    NSArray<NSSlider *> *sliders;
    NSArray<NSTextField *> *values;
    NSTextField *feedback,*levels,*score,*nameField;
    NSButton *original,*clear,*match,*guessA,*guessB,*apply,*save;
    NSSegmentedControl *listen;
}
@property(strong,readonly) NSDictionary *source,*edited;
@property(strong,readonly) NSData *preview;
@property(strong) HEQSession *owner;
@property(copy) NSString *uid,*systemUID;
@property BOOL bypassed;
@property(copy) void (^onListen)(NSData *);
@property(copy) void (^onFinish)(NSDictionary *,NSString *);
- (instancetype)initWithSource:(NSDictionary *)base edited:(NSDictionary *)working
                         level:(double)level copyName:(NSString *)name;
- (void)showError:(NSString *)reason;
- (BOOL)updateTone:(BOOL)audition;
- (BOOL)exerciseControls;
@end

@implementation HEQProfileStudio
- (instancetype)initWithSource:(NSDictionary *)base edited:(NSDictionary *)working
                         level:(double)level copyName:(NSString *)name {
    NSRect bounds=NSMakeRect(0,0,590,476);
    self=[super initWithContentRect:bounds styleMask:NSWindowStyleMaskTitled backing:NSBackingStoreBuffered defer:NO];
    if(!self)return nil;
    _source=base;_edited=seed=working;initialLevel=level;
    self.releasedWhenClosed=NO;self.hidesOnDeactivate=NO;
    self.title=OT(@"Настроить на слух");
    HEQPane *view=pane(nil,theme.background);view.frame=bounds;self.contentView=view;
    pos(label(view,self.title,19,nil,NSFontWeightSemibold),22,14,264,27);
    NSTextField *caption=label(view,[NSString stringWithFormat:@"%@  ·  %@",nameOf(base),detail(base)],12,muted());
    pos(caption,23,45,544,18);caption.toolTip=caption.stringValue;
    original=button(view,OT(@"Вернуть B к A"),self,@selector(resetTone:));
    original.toolTip=OT(@"Взять исходные параметры профиля вместо правок в B");
    clear=button(view,OT(@"Сбросить тон"),self,@selector(resetTone:));
    clear.toolTip=OT(@"Обнулить только пять регуляторов в этом окне");
    pos(original,293,13,137,30);pos(clear,432,13,138,30);

    NSArray *names=@[OT(@"Суббас"),OT(@"Бас"),OT(@"Середина"),OT(@"Высокие"),OT(@"Воздух")];
    NSMutableArray *controls=[NSMutableArray new], *readings=[NSMutableArray new];
    for(size_t i=0;i<heq::studio::ranges.size();i++){
        CGFloat y=74+30*i;
        auto band=heq::studio::ranges[i];
        pos(label(view,names[i],13,nil,NSFontWeightMedium),23,y+2,90,19);
        NSString *hz=[NSString stringWithFormat:OT(@"%g Гц"),band.hz];
        pos(label(view,hz,11,muted()),114,y+3,66,18);
        NSSlider *s=[NSSlider sliderWithValue:0 minValue:-6 maxValue:6 target:self action:@selector(adjustTone:)];
        s.tag=i;s.numberOfTickMarks=25;s.allowsTickMarkValuesOnly=YES;s.continuous=YES;
        s.trackFillColor=accent();s.accessibilityLabel=[NSString stringWithFormat:OT(@"%@, %@, дБ"),names[i],hz];
        s.toolTip=[NSString stringWithFormat:@"%@ · %@ · Q %g",band.type==0?@"Peak":band.type==1?@"Low Shelf":@"High Shelf",hz,band.q];
        [view addSubview:s];pos(s,179,y,310,25);[controls addObject:s];
        NSTextField *v=label(view,@"",13);v.font=digits(13);v.alignment=NSTextAlignmentRight;
        pos(v,490,y+2,76,20);[readings addObject:v];
    }
    sliders=[controls copy];values=[readings copy];self.initialFirstResponder=sliders.firstObject;
    feedback=label(view,@"",12,muted());pos(feedback,23,226,544,18);
    listen=[NSSegmentedControl segmentedControlWithLabels:@[OT(@"1   A · Исходный"),OT(@"2   B · Мой тон"),OT(@"3   X · Вслепую")]
        trackingMode:NSSegmentSwitchTrackingSelectOne target:self action:@selector(choose:)];
    listen.segmentDistribution=NSSegmentDistributionFillEqually;listen.selectedSegment=-1;
    listen.toolTip=OT(@"Нажмите 1, 2 или 3 для прослушивания. В каждом раунде X случайно повторяет A или B.");
    [view addSubview:listen];pos(listen,20,254,401,29);
    guessA=button(view,@"X = A",self,@selector(answer:));
    guessB=button(view,@"X = B",self,@selector(answer:));
    pos(guessA,427,253,71,30);pos(guessB,499,253,71,30);
    score=label(view,@"",12,muted());pos(score,23,286,544,19);
    match=[NSButton checkboxWithTitle:OT(@"Выровнять громкость (оценка)") target:self action:@selector(balance:)];
    match.state=NSControlStateValueOn;[view addSubview:match];pos(match,20,311,270,24);
    levels=label(view,@"",12);levels.font=digits(12);levels.alignment=NSTextAlignmentRight;
    pos(levels,292,314,274,19);
    pos(label(view,OT(@"Выравнивание действует только здесь. На слух громкость может различаться."),12,muted()),23,339,544,18);
    pos(label(view,OT(@"Имя копии"),12),23,379,86,20);
    nameField=[[NSTextField alloc]initWithFrame:NSMakeRect(109,375,304,26)];
    nameField.stringValue=name;nameField.accessibilityLabel=OT(@"Имя копии");
    nameField.target=self;nameField.action=@selector(finishName:);
    [view addSubview:nameField];
    save=button(view,OT(@"Сохранить в «Мои»"),self,@selector(finish:));pos(save,418,373,152,30);
    save.toolTip=OT(@"Сохранить B в новом профиле и вернуться к прежнему звуку");
    pos(label(view,OT(@"После сравнения уровень может измениться."),12,muted()),23,431,300,20);
    NSButton *cancel=button(view,OT(@"Отмена"),self,@selector(finish:));cancel.keyEquivalent=@"\033";
    apply=button(view,OT(@"Применить B"),self,@selector(finish:));apply.bezelColor=accent();
    apply.toolTip=OT(@"Перенести B в редактор. Отменить правку можно по ⌘Z.");
    pos(cancel,330,425,103,32);pos(apply,435,425,135,32);
    return self;
}

- (void)showError:(NSString *)reason {
    feedback.stringValue=reason;feedback.toolTip=reason;feedback.textColor=rgb(theme.warning);
}

- (void)selectSide:(NSInteger)side {
    if(!pair || !listen.enabled || side<0 || side>2 || ![listen isEnabledForSegment:side]){NSBeep();return;}
    listen.selectedSegment=side;
    if(side==2){
        side=trial.listen(arc4random_uniform(2));
        guessA.enabled=guessB.enabled=YES;
        score.stringValue=[NSString stringWithFormat:OT(@"Угадайте, что звучит под X. Верно %u из %u."),trial.correct,trial.answered];
    }
    _preview=message(side==0?pair->a:pair->b,YES);
    if(_onListen)_onListen(_preview);
}
- (void)choose:(id)sender {[self selectSide:listen.selectedSegment];}
- (void)answer:(NSButton *)sender {
    int reveal=trial.x;
    if(!trial.guess(sender==guessA?0:1))return;
    if(listen.selectedSegment==2)listen.selectedSegment=reveal;
    guessA.enabled=guessB.enabled=NO;
    score.stringValue=[NSString stringWithFormat:OT(@"X был %@. Верно %u из %u. Нажмите 3 для нового раунда."),
                       reveal==0?@"A":@"B",trial.correct,trial.answered];
}

- (BOOL)updateTone:(BOOL)audition {
    using namespace heq::studio;
    bool equalize=match.state==NSControlStateValueOn;
    NSDictionary *next=variant(seed,tone);
    auto listening=next?compare(config(_source),config(next),initialLevel,equalize):std::nullopt;
    // An invalid gesture must not restore the possibly louder editor level
    // mid-drag or interrupt an existing trial.
    if((!next && tone!=Tone{}) || (_preview && !listening)){
        [self showError:OT(@"Предел −40 дБ. Уменьшите усиление или отключите выравнивание.")];
        return NO;
    }
    trial={};guessA.enabled=guessB.enabled=NO;
    // An unsafe starting profile can still be inspected and attenuated.
    // Never offer a save, apply or preview until it fits the preamp range.
    proposal=next?:seed;pair=listening;
    bool full=[proposal[@"bands"] count]==32;
    for(size_t i=0;i<tone.size();++i){
        sliders[i].doubleValue=tone[i];sliders[i].enabled=!full || tone[i]!=0;
        values[i].stringValue=[NSString stringWithFormat:OT(@"%+.1f дБ"),tone[i]];
        values[i].textColor=tone[i]?accent():muted();
    }
    clear.enabled=tone!=Tone{};
    original.enabled=clear.enabled || ![seed isEqual:_source];
    save.enabled=next!=nil;
    apply.enabled=save.enabled && ![proposal isEqual:_edited];
    feedback.textColor=muted();feedback.toolTip=nil;
    feedback.stringValue=[NSString stringWithFormat:OT(@"Вариант B   ·   %lu из 32 полос   ·   Предусиление %.2f дБ"),
        (unsigned long)[proposal[@"bands"] count],[proposal[@"preamp"] doubleValue]];
    if(full)[self showError:OT(@"Заняты все 32 полосы. Обнулите один регулятор или уберите полосу в редакторе.")];
    if(!save.enabled)[self showError:OT(@"Не хватает запаса даже при −40 дБ. Уменьшите усиление.")];
    levels.stringValue=pair?[NSString stringWithFormat:OT(@"A  %.2f дБ     B  %.2f дБ"),pair->a.preamp,pair->b.preamp]:@"";
    listen.enabled=pair.has_value() && _owner && !_bypassed;
    bool different=pair && !sameCorrection(audible(pair->a),audible(pair->b));
    [listen setEnabled:listen.enabled && different forSegment:2];
    score.stringValue=(!_owner || _bypassed)?OT(@"Для прослушивания включите EQ и выйдите из обхода фильтров."):
        !pair?(equalize?OT(@"Предел −40 дБ. Отключите выравнивание или уменьшите усиление."):OT(@"Предел −40 дБ. Уменьшите усиление.")):
        different?OT(@"Слушайте A и B. Нажмите 3 и угадайте вариант X."):OT(@"Варианты совпадают. Измените тон B для слепого сравнения.");
    if(audition && listen.enabled)[self selectSide:1];else listen.selectedSegment=-1;
    return YES;
}
- (void)adjustTone:(NSSlider *)sender {
    double gain=round(sender.doubleValue*2)/2;
    double old=tone[sender.tag];
    if(old==gain)return;
    tone[sender.tag]=gain;
    if(![self updateTone:YES])sender.doubleValue=tone[sender.tag]=old;
}
- (void)resetTone:(NSButton *)sender {
    NSDictionary *before=seed;auto previous=tone;
    if(sender==original)seed=_source;
    tone={};
    if(![self updateTone:YES]){seed=before;tone=previous;}
}
- (void)balance:(id)sender {
    NSInteger side=listen.selectedSegment;
    if(![self updateTone:NO])match.state=match.state?NSControlStateValueOff:NSControlStateValueOn;
    else if(_preview)[self selectSide:side==0?0:1];
}
- (void)finishName:(id)sender {[self makeFirstResponder:nil];}
- (void)finish:(NSButton *)sender {
    if((sender==apply || sender==save) && !sender.enabled)return;
    NSString *name=nil;
    if(sender==save){
        name=[nameField.stringValue stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
        if(!name.length || name.length>256){
            [self showError:OT(@"Введите от 1 до 256 символов в имени копии.")];
            [nameField selectText:nil];return;
        }
    }
    if(_onFinish)_onFinish(sender==apply || sender==save?proposal:nil,name);
}
- (void)cancelOperation:(id)sender {[self finish:nil];}
- (void)performClose:(id)sender {[self finish:nil];}
- (void)sendEvent:(NSEvent *)event {
    if(event.type==NSEventTypeKeyDown && !nameField.currentEditor &&
       !(event.modifierFlags&(NSEventModifierFlagCommand|NSEventModifierFlagOption|NSEventModifierFlagControl))){
        NSString *key=event.charactersIgnoringModifiers.lowercaseString;
        NSUInteger i=key.length==1?[@[@"1",@"2",@"3",@"a",@"b",@"x"] indexOfObject:key]:NSNotFound;
        if(i!=NSNotFound){if(!event.isARepeat)[self selectSide:i%3];return;}
    }
    [super sendEvent:event];
}

// The packaged smoke test uses a hidden sheet and a disconnected HEQSession.
- (BOOL)exerciseControls {
    if(self.visible || _preview || !listen.enabled || !save.enabled)return NO;
    auto press=[&](NSString *key){
        [self sendEvent:[NSEvent keyEventWithType:NSEventTypeKeyDown location:NSZeroPoint modifierFlags:0
            timestamp:0 windowNumber:self.windowNumber context:nil characters:key
            charactersIgnoringModifiers:key isARepeat:NO keyCode:0]];
    };
    NSSlider *bass=sliders[1];bass.doubleValue=2;[self adjustTone:bass];
    NSData *b=_preview;
    press(@"1");NSData *a=_preview;
    if(!a.length || !b.length || [a isEqual:b])return NO;
    press(@"3");NSData *x=_preview;
    if(!guessB.enabled || (![x isEqual:a] && ![x isEqual:b]))return NO;
    press(@"2");if(![_preview isEqual:b])return NO;
    press(@"3");if(![_preview isEqual:x])return NO;
    [self answer:[x isEqual:b]?guessB:guessA];
    if(trial.correct!=1 || trial.answered!=1 || guessA.enabled)return NO;
    [self resetTone:clear];
    if(trial.answered || proposal!=_edited || clear.enabled)return NO;
    [self resetTone:original];
    if(proposal!=_source || [listen isEnabledForSegment:2])return NO;
    bass.doubleValue=-2;[self adjustTone:bass];
    [self finish:save];
    return YES;
}
@end
