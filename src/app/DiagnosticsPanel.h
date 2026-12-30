#pragma once
#import "Localization.h"
#import "Diagnostics.h"

// The panel displays a single snapshot. Copy exactly what the listener can
// review, even if the session changes before they press Copy.
@interface HEQDiagnosticsPanel : NSPanel {
    NSTextView *report;
    NSTextField *notice;
    NSButton *restart;
}
@property(weak) HEQSession *owner;
- (instancetype)initWithTarget:(id)target refresh:(SEL)refreshAction restart:(SEL)restartAction;
- (void)displayFacts:(NSDictionary *)facts owner:(HEQSession *)owner;
- (void)invalidateRestart;
- (NSString *)reportText;
@end

@implementation HEQDiagnosticsPanel
- (instancetype)initWithTarget:(id)target refresh:(SEL)refreshAction restart:(SEL)restartAction {
    self=[super initWithContentRect:NSMakeRect(0,0,664,504)
        styleMask:NSWindowStyleMaskTitled|NSWindowStyleMaskClosable backing:NSBackingStoreBuffered defer:NO];
    if(!self)return nil;
    self.title=OT(@"Диагностика звука");self.releasedWhenClosed=NO;
    NSScrollView *scroll=[NSTextView scrollableTextView];
    scroll.frame=NSMakeRect(16,76,632,412);
    scroll.borderType=NSBezelBorder;
    report=(NSTextView *)scroll.documentView;
    report.editable=NO;report.selectable=YES;report.textContainerInset=NSMakeSize(10,8);
    [report setAccessibilityLabel:OT(@"Обезличенный отчёт")];
    notice=[NSTextField labelWithString:@""];
    notice.font=[NSFont systemFontOfSize:12];notice.textColor=NSColor.secondaryLabelColor;
    notice.frame=NSMakeRect(17,49,630,19);
    NSButton *refresh=[NSButton buttonWithTitle:OT(@"Обновить") target:target action:refreshAction];
    refresh.frame=NSMakeRect(10,10,120,32);
    NSButton *copy=[NSButton buttonWithTitle:OT(@"Скопировать отчёт") target:self action:@selector(copyReport:)];
    copy.frame=NSMakeRect(445,10,209,32);
    restart=[NSButton buttonWithTitle:OT(@"Перезапустить звук…") target:target action:restartAction];
    restart.frame=NSMakeRect(230,10,215,32);
    restart.toolTip=OT(@"Для работающих Bluetooth-наушников. Перед перезапуском появится предупреждение.");
    for(NSView *view in @[scroll,notice,refresh,copy,restart])[self.contentView addSubview:view];
    self.initialFirstResponder=report;
    [self center];return self;
}
- (void)invalidateRestart {
    self.owner=nil;restart.enabled=NO;
}
- (void)displayFacts:(NSDictionary *)facts owner:(HEQSession *)owner {
    self.owner=[facts[@"canRequestRestart"] boolValue]?owner:nil;
    restart.enabled=self.owner!=nil;
    notice.stringValue=OT(@"Снимок без имён, идентификаторов устройств, профилей и аудио.");
    NSMutableAttributedString *text=[NSMutableAttributedString new];
    auto line=[&](NSString *value,bool heading=false){
        NSMutableParagraphStyle *style=[NSMutableParagraphStyle new];
        style.paragraphSpacing=4;style.paragraphSpacingBefore=heading && text.length?6:0;
        [text appendAttributedString:[[NSAttributedString alloc]initWithString:[value stringByAppendingString:@"\n"]
            attributes:@{NSFontAttributeName:heading?[NSFont boldSystemFontOfSize:14]:[NSFont systemFontOfSize:13],
                         NSForegroundColorAttributeName:NSColor.labelColor,NSParagraphStyleAttributeName:style}]];
    };
    auto yes=[](id value){return value==NSNull.null?@"—":[value boolValue]?OT(@"да"):OT(@"нет");};
    auto number=[](id value){return value==NSNull.null?@"—":[value stringValue];};
    NSDictionary *labels=@{
        @"start":OT(@"запуск"),@"starting":OT(@"запускается"),@"launchFailed":OT(@"ошибка запуска"),
        @"waitDevice":OT(@"ожидание наушников"),@"waitStereo":OT(@"ожидание стерео"),@"ready":OT(@"готов"),
        @"switched":OT(@"выход изменился"),@"switching":OT(@"смена выхода"),@"stopping":OT(@"остановка"),
        @"restart":OT(@"перезапуск"),@"stopped":OT(@"остановлен"),@"connectionFailed":OT(@"ошибка связи с Bridge или HAL"),
        @"recoveryFailed":OT(@"возврат выхода не подтверждён"),@"playerFailed":OT(@"ошибка Player"),
        @"unknown":OT(@"неизвестно"),@"overtone":@"Overtone",@"selected":OT(@"выбранное устройство"),
        @"other":OT(@"другой выход"),@"bluetooth":@"Bluetooth",@"physical":OT(@"физический выход")
    };
    NSDictionary *driver=facts[@"driver"], *route=facts[@"route"], *counts=facts[@"counters"];
    line(OT(@"Что проверить"),true);
    line(facts[@"suggestion"]);
    line(OT(@"Слышимость в наушниках можно проверить только на слух."));
    line(OT(@"Состояние при проверке"),true);
    line([NSString stringWithFormat:OT(@"Сборка Overtone — %@   ·   сборка драйвера на диске — %@"),
          number(facts[@"appBuild"]),number(driver[@"build"])]);
    line([NSString stringWithFormat:OT(@"Драйвер   ·   файл установки найден — %@   ·   виден в Core Audio — %@"),
          yes(driver[@"manifestFound"]),yes(driver[@"deviceFound"])]);
    line([NSString stringWithFormat:OT(@"Формат HAL   ·   выходы %@   ·   входы %@   ·   %@ Гц"),
          number(driver[@"outputs"]),number(driver[@"inputs"]),number(driver[@"rateHz"])]);
    line([NSString stringWithFormat:OT(@"Player   ·   %@   ·   найдена подходящая подпись — %@"),
          labels[facts[@"player"]],yes(facts[@"playerSignatureMatches"])]);
    line([NSString stringWithFormat:OT(@"Bridge   ·   файлы найдены — %@   ·   %@"),yes(facts[@"bridgeFilesFound"]),
          [facts[@"bridge"] isEqual:@"confirmedAtReady"]?OT(@"связь была при готовности Player"):OT(@"связь не проверена")]);
    line([NSString stringWithFormat:OT(@"Выход macOS   ·   %@   ·   оповещения — %@"),labels[route[@"default"]],labels[route[@"alerts"]]]);
    line([NSString stringWithFormat:OT(@"Устройство   ·   %@   ·   %@ Гц   ·   mute Overtone — %@"),
          labels[route[@"target"]],number(route[@"rateHz"]),yes(route[@"overtoneMuted"])]);
    line([NSString stringWithFormat:OT(@"Громкость связана — %@   ·   обнаружены mute или нулевой уровень Bluetooth — %@"),
          yes(facts[@"volumeLinked"]),yes(facts[@"deviceSilenceDetected"])]);
    if((id)counts==NSNull.null)line(OT(@"Счётчики Player пока недоступны."));
    else line([NSString stringWithFormat:OT(@"%@   ·   блоки %@   ·   опустошения %@   ·   потери %@"),
               [counts[@"recent"] boolValue]?@"Player":OT(@"Устаревшие данные Player"),
               counts[@"blocks"],counts[@"underruns"],counts[@"drops"]]);
    line(OT(@"События с запуска приложения"),true);
    NSMutableArray *events=[NSMutableArray array];
    for(NSString *key in facts[@"events"])[events addObject:labels[key]];
    line(events.count?[events componentsJoinedByString:@" → "]:OT(@"Событий пока нет."));
    [report.textStorage setAttributedString:text];
    [report scrollRangeToVisible:NSMakeRange(0,0)];
}
- (NSString *)reportText {return report.string;}
- (void)copyReport:(id)sender {
    NSPasteboard *pasteboard=NSPasteboard.generalPasteboard;
    [pasteboard clearContents];
    notice.stringValue=[pasteboard setString:self.reportText forType:NSPasteboardTypeString]?
        OT(@"Отчёт скопирован."):OT(@"Не удалось скопировать отчёт.");
}
- (void)cancelOperation:(id)sender {[self close];}
@end
