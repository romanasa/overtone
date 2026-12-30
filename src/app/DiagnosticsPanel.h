#pragma once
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
    self.title=@"Диагностика звука";self.releasedWhenClosed=NO;
    NSScrollView *scroll=[NSTextView scrollableTextView];
    scroll.frame=NSMakeRect(16,76,632,412);
    scroll.borderType=NSBezelBorder;
    report=(NSTextView *)scroll.documentView;
    report.editable=NO;report.selectable=YES;report.textContainerInset=NSMakeSize(10,8);
    [report setAccessibilityLabel:@"Обезличенный отчёт"];
    notice=[NSTextField labelWithString:@""];
    notice.font=[NSFont systemFontOfSize:12];notice.textColor=NSColor.secondaryLabelColor;
    notice.frame=NSMakeRect(17,49,630,19);
    NSButton *refresh=[NSButton buttonWithTitle:@"Обновить" target:target action:refreshAction];
    refresh.frame=NSMakeRect(10,10,120,32);
    NSButton *copy=[NSButton buttonWithTitle:@"Скопировать отчёт" target:self action:@selector(copyReport:)];
    copy.frame=NSMakeRect(445,10,209,32);
    restart=[NSButton buttonWithTitle:@"Перезапустить звук…" target:target action:restartAction];
    restart.frame=NSMakeRect(230,10,215,32);
    restart.toolTip=@"Для работающих Bluetooth-наушников. Перед перезапуском появится предупреждение.";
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
    notice.stringValue=@"Снимок без имён, идентификаторов устройств, профилей и аудио.";
    NSMutableAttributedString *text=[NSMutableAttributedString new];
    auto line=[&](NSString *value,bool heading=false){
        NSMutableParagraphStyle *style=[NSMutableParagraphStyle new];
        style.paragraphSpacing=4;style.paragraphSpacingBefore=heading && text.length?6:0;
        [text appendAttributedString:[[NSAttributedString alloc]initWithString:[value stringByAppendingString:@"\n"]
            attributes:@{NSFontAttributeName:heading?[NSFont boldSystemFontOfSize:14]:[NSFont systemFontOfSize:13],
                         NSForegroundColorAttributeName:NSColor.labelColor,NSParagraphStyleAttributeName:style}]];
    };
    auto yes=[](id value){return value==NSNull.null?@"—":[value boolValue]?@"да":@"нет";};
    auto number=[](id value){return value==NSNull.null?@"—":[value stringValue];};
    NSDictionary *labels=@{
        @"start":@"запуск",@"starting":@"запускается",@"launchFailed":@"ошибка запуска",
        @"waitDevice":@"ожидание наушников",@"waitStereo":@"ожидание стерео",@"ready":@"готов",
        @"switched":@"выход изменился",@"switching":@"смена выхода",@"stopping":@"остановка",
        @"restart":@"перезапуск",@"stopped":@"остановлен",@"connectionFailed":@"ошибка связи с Bridge или HAL",
        @"recoveryFailed":@"возврат выхода не подтверждён",@"playerFailed":@"ошибка Player",
        @"unknown":@"неизвестно",@"overtone":@"Overtone",@"selected":@"выбранное устройство",
        @"other":@"другой выход",@"bluetooth":@"Bluetooth",@"physical":@"физический выход"
    };
    NSDictionary *driver=facts[@"driver"], *route=facts[@"route"], *counts=facts[@"counters"];
    line(@"Что проверить",true);
    line(facts[@"suggestion"]);
    line(@"Слышимость в наушниках можно проверить только на слух.");
    line(@"Состояние при проверке",true);
    line([NSString stringWithFormat:@"Сборка Overtone — %@   ·   сборка драйвера на диске — %@",
          number(facts[@"appBuild"]),number(driver[@"build"])]);
    line([NSString stringWithFormat:@"Драйвер   ·   файл установки найден — %@   ·   виден в Core Audio — %@",
          yes(driver[@"manifestFound"]),yes(driver[@"deviceFound"])]);
    line([NSString stringWithFormat:@"Формат HAL   ·   выходы %@   ·   входы %@   ·   %@ Гц",
          number(driver[@"outputs"]),number(driver[@"inputs"]),number(driver[@"rateHz"])]);
    line([NSString stringWithFormat:@"Player   ·   %@   ·   найдена подходящая подпись — %@",
          labels[facts[@"player"]],yes(facts[@"playerSignatureMatches"])]);
    line([NSString stringWithFormat:@"Bridge   ·   файлы найдены — %@   ·   %@",yes(facts[@"bridgeFilesFound"]),
          [facts[@"bridge"] isEqual:@"confirmedAtReady"]?@"связь была при готовности Player":@"связь не проверена"]);
    line([NSString stringWithFormat:@"Выход macOS   ·   %@   ·   оповещения — %@",labels[route[@"default"]],labels[route[@"alerts"]]]);
    line([NSString stringWithFormat:@"Устройство   ·   %@   ·   %@ Гц   ·   mute Overtone — %@",
          labels[route[@"target"]],number(route[@"rateHz"]),yes(route[@"overtoneMuted"])]);
    line([NSString stringWithFormat:@"Громкость связана — %@   ·   обнаружены mute или нулевой уровень Bluetooth — %@",
          yes(facts[@"volumeLinked"]),yes(facts[@"deviceSilenceDetected"])]);
    if((id)counts==NSNull.null)line(@"Счётчики Player пока недоступны.");
    else line([NSString stringWithFormat:@"%@   ·   блоки %@   ·   опустошения %@   ·   потери %@",
               [counts[@"recent"] boolValue]?@"Player":@"Устаревшие данные Player",
               counts[@"blocks"],counts[@"underruns"],counts[@"drops"]]);
    line(@"События с запуска приложения",true);
    NSMutableArray *events=[NSMutableArray array];
    for(NSString *key in facts[@"events"])[events addObject:labels[key]];
    line(events.count?[events componentsJoinedByString:@" → "]:@"Событий пока нет.");
    [report.textStorage setAttributedString:text];
    [report scrollRangeToVisible:NSMakeRange(0,0)];
}
- (NSString *)reportText {return report.string;}
- (void)copyReport:(id)sender {
    NSPasteboard *pasteboard=NSPasteboard.generalPasteboard;
    [pasteboard clearContents];
    notice.stringValue=[pasteboard setString:self.reportText forType:NSPasteboardTypeString]?
        @"Отчёт скопирован.":@"Не удалось скопировать отчёт.";
}
- (void)cancelOperation:(id)sender {[self close];}
@end
