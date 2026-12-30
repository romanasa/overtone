#import "Views.h"
#include "ProfileSearch.h"
#include "HeadphoneMatch.h"
#include "ProfileDiff.h"
#import <PDFKit/PDFKit.h>
#import "Session.h"
#import "DiagnosticsPanel.h"
#import "../profiles/Import.h"
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#include <cstring>
#include "AgentCLI.h"
#include "Updates.h"
#include <map>
#include <dirent.h>

// Catalog and theme search share normalization. PDF verification stays strict.
static heq::search::Text libraryText(NSString *text,bool deviceModel=false) {
    NSString *folded=[text.lowercaseString stringByFoldingWithOptions:
        NSDiacriticInsensitiveSearch | NSWidthInsensitiveSearch locale:nil];
    NSCharacterSet *letters=NSCharacterSet.alphanumericCharacterSet;
    std::u16string normalized;
    normalized.reserve(folded.length);
    for(NSUInteger i=0;i<folded.length;++i){
        unichar c=[folded characterAtIndex:i];
        // CX 3.00 and CX300 are different products. Keep significant marks
        // for device matching only, never narrow the user's fuzzy search.
        bool significant=deviceModel && (c=='+' || (c=='.' && i && i+1<folded.length &&
            heq::search::digit([folded characterAtIndex:i-1]) && heq::search::digit([folded characterAtIndex:i+1])));
        normalized.push_back(significant || [letters characterIsMember:c] ? c : u' ');
    }
    return heq::search::Text(normalized);
}
static heq::search::Index libraryIndex(NSArray *profiles) {
    heq::search::Index index;
    index.reserve(profiles.count);
    for(NSDictionary *profile in profiles)
        index.push_back({libraryText(nameOf(profile)),libraryText(detail(profile))});
    return index;
}

static void alert(NSString *title,NSString *text) {
    NSAlert *a=[NSAlert new]; a.messageText=title;a.informativeText=text?:@"";
    [a addButtonWithTitle:OT(@"Хорошо")];[a runModal];
}
static BOOL approve(NSString *title,NSString *body,NSString *yes) {
    NSAlert *a=[NSAlert new];a.messageText=title;a.informativeText=body;
    [a addButtonWithTitle:yes];[a addButtonWithTitle:OT(@"Отмена")];
    return [a runModal]==NSAlertFirstButtonReturn;
}
static void web(NSString *link) {
    NSURL *url=[NSURL URLWithString:link];
    if(url.host.length && [url.scheme.lowercaseString isEqual:@"https"])
        [NSWorkspace.sharedWorkspace openURL:url];
}
static void pos(NSView *v,double x,double y,double w,double h) {
    NSRect frame=NSMakeRect(round(x),round(y),MAX(0.,round(w)),MAX(0.,round(h)));
    if(!NSEqualRects(v.frame,frame))v.frame=frame;
}
static BOOL readNumber(NSTextField *f,double lo,double hi,double *out) {
    NSString *s=[[f.stringValue stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet]
        stringByReplacingOccurrencesOfString:@"," withString:@"."];
    s=[s stringByReplacingOccurrencesOfString:@"−" withString:@"-"];
    NSScanner *scan=[NSScanner scannerWithString:s];
    double d=0;
    if(![scan scanDouble:&d] || !scan.isAtEnd || !std::isfinite(d) || d<lo || d>hi) {
        NSBeep(); return NO;
    }
    *out=d;return YES;
}

#import "ThemeBrowser.h"
#import "ProfileStudio.h"
#import "ProfileHistory.h"
#import "Shortcuts.h"

@interface HEQBandRow : HEQPane
@property(strong) NSButton *toggle,*remove;
@property(strong) NSTextField *indexLabel,*freq,*db,*quality;
@property(strong) NSPopUpButton *kind,*channel;
@property(strong) HEQSlider *gain;
- (instancetype)initWithIdx:(NSInteger)i target:(id)target;
- (void)applyColors:(BOOL)selected;
- (void)update:(NSDictionary *)b selected:(BOOL)selected;
@end
@implementation HEQBandRow
- (instancetype)initWithIdx:(NSInteger)i target:(id)t {
    if((self=[super initWithFrame:NSZeroRect])) {
        self.wantsLayer=YES; self.layer.cornerRadius=7;
        _indexLabel=label(self,@(i+1).stringValue,12,muted(),NSFontWeightSemibold);
        SEL edit=@selector(editRow:);
        _toggle=[NSButton checkboxWithTitle:@"" target:t action:edit];[self addSubview:_toggle];
        _kind=popup(self,@[@"Peak",@"Low Shelf",@"High Shelf",@"Low Pass",@"High Pass",@"Notch"],t,edit);
        _freq=field(self,t,edit);_db=field(self,t,edit);_quality=field(self,t,edit);
        _gain=gainSlider(self,t,edit,-24,24);_gain.controlSize=NSControlSizeSmall;
        _channel=popup(self,@[@"L + R",@"L",@"R"],t,edit);
        _remove=button(self,@"",t,@selector(removeBand:),@"xmark");_remove.toolTip=OT(@"Удалить полосу");
        _freq.toolTip=OT(@"Частота от 5 до 22 000 Гц");_db.toolTip=OT(@"Усиление от −24 до +24 дБ");
        _quality.toolTip=OT(@"Добротность от 0,1 до 20");_toggle.toolTip=OT(@"Включить полосу");
        for(NSControl *v in @[_kind,_toggle,_freq,_db,_quality,_gain,_channel,_remove])v.tag=i;
    }return self;
}
- (void)layout {
    [super layout];CGFloat w=self.bounds.size.width;
    pos(_indexLabel,11,11,23,18);pos(_toggle,34,8,23,22);pos(_kind,62,6,110,27);
    pos(_freq,181,7,82,24);pos(_gain,278,9,w-545,20);
    pos(_db,w-255,7,68,24);pos(_quality,w-178,7,60,24);
    pos(_channel,w-108,6,71,27);pos(_remove,w-31,7,24,24);
}
- (void)applyColors:(BOOL)selected {
    self.layer.backgroundColor=rgb(selected?theme.selection:(_toggle.tag%2?theme.alternate:theme.row)).CGColor;
    _indexLabel.textColor=selected?accent():muted();
    _gain.trackFillColor=accent();
    _remove.contentTintColor=muted();
}
- (void)update:(NSDictionary *)b selected:(BOOL)selected {
    [self applyColors:selected];
    self.toolTip=str(b[@"note"]);
    _toggle.state=[b[@"enabled"] boolValue]?NSControlStateValueOn:NSControlStateValueOff;
    [_kind selectItemAtIndex:[b[@"type"] intValue]];
    [_channel selectItemAtIndex:[b[@"channel"] intValue]];
    if(!_freq.currentEditor)_freq.stringValue=num([b[@"hz"] doubleValue]);
    if(!_db.currentEditor)_db.stringValue=num([b[@"db"] doubleValue]);
    if(!_quality.currentEditor)_quality.stringValue=num([b[@"q"] doubleValue]);
    _gain.doubleValue=[b[@"db"] doubleValue];
    _db.enabled=_gain.enabled=(_kind.indexOfSelectedItem<3);
}
@end

@interface HEQStudio : NSObject <NSApplicationDelegate,NSWindowDelegate,NSTableViewDelegate,NSTableViewDataSource,NSSearchFieldDelegate,NSMenuDelegate> {
    NSUserDefaults *preferences;
    std::map<std::string,heq::themes::Theme> themes;
    NSString *themeName;
    BOOL levelPeaking,lowHeadroom,checkingUpdates;
    NSWindow *window;
    HEQThemeBrowser *settingsWindow;
    HEQProfileStudio *profileStudio;
    OTShortcuts *shortcuts;
    HEQPane *root,*sidebar,*main,*rowBox,*meter,*level;
    NSSearchField *search;
    NSSegmentedControl *scope;
    NSTableView *library;
    NSScrollView *catalogScroll,*bandScroll;
    NSImageView *logo;
    NSTextField *brand,*catalogCount,*credit,*title,*sub,*state,*axis,*preLabel,*pre,*safeLabel,*rowTitle,*footer,*empty;
    NSArray<NSTextField *> *headers;
    NSButton *power,*bypass,*test,*openFile,*paste,*info,*save,*exportBtn,*reset,*add,*protect,*link,*removePreset,*undo,*redo,*device,*fresh;
    NSButton *changes;
    HEQSlider *preSlider;
    NSSlider *volume;
    NSTextField *eqLevel;
    NSTextField *noResults,*searchHelp;
    NSButton *mute,*route;
    BOOL isMuted,headphonesSilent,testing,confirmingStop,volumeExplained;
    HEQGraph *graph;
    NSArray *catalog,*matches,*suggestions;
    NSUInteger pinnedProfiles;
    heq::search::Index catalogIndex, favoritesIndex, deviceIndex;
    NSMutableArray *favorites,*back,*forward,*rows;
    NSDictionary *working,*base,*gesture;
    NSMutableDictionary *devices;
    NSString *deviceUID,*requestedUID,*resumeUID,*restartUID;
    NSMutableSet<NSString *> *automaticHeadphones;
    HEQOutput *output;
    enum class Waiting { none, device, stereo } waiting;
    NSInteger selected;
    BOOL loadingDifferentDevice,refreshing,closing,stopping,ready,changedOutput,loading,swapping,autoFollow;
    HEQSession *session;
    HEQDiagnosticsPanel *diagnosticsPanel;
    overtone::diagnostics::History diagnosticHistory;
    NSTimer *poller;
    NSMenuItem *follow;
    NSData *outgoing;
    BOOL pendingSend;
    double correction;
    NSURL *pendingURL;
    NSStatusItem *barItem;
    NSMenuItem *barChoice, *cliChoice;
    dispatch_source_t cliServer;
    NSArray *agentSnapshot;
    NSString *agentRevision;
}
- (NSArray<NSString *> *)availableThemeNames;
- (NSString *)currentThemeName;
- (void)applyThemeNamed:(NSString *)name;
- (void)setStatusItemVisible:(BOOL)visible;
- (void)updateStatusButton;
- (NSDictionary *)agentRequest:(NSDictionary *)q;
- (NSDictionary *)agentAudio:(NSString *)command args:(NSArray<NSString *> *)args apply:(BOOL)apply;
- (NSDictionary *)agentState;
- (BOOL)agentBusy;
@end

@implementation HEQStudio
#include "Welcome.h"
#include "Preferences.h"
#include "ThemeMenu.h"
#include "ProfileStudioActions.h"
#include "ProfileHistoryActions.h"
#include "UpdateMenu.h"
- (void)menu {
    NSMenu *menu=[NSMenu new];
    auto group=^(NSString *caption) {
        NSMenuItem *i=[[NSMenuItem alloc]initWithTitle:caption action:nullptr keyEquivalent:@""];
        [menu addItem:i];i.submenu=[[NSMenu alloc]initWithTitle:caption];return i.submenu;
    };
    NSMenu *app=group(@"Overtone");
    [app addItemWithTitle:OT(@"О программе Overtone") action:@selector(about:) keyEquivalent:@""];
    [app addItemWithTitle:OT(@"Быстрый старт…") action:@selector(quickStart:) keyEquivalent:@""].target=self;
    [app addItemWithTitle:OT(@"Проверить обновления…") action:@selector(checkUpdates:) keyEquivalent:@""].target=self;
    [app addItem:NSMenuItem.separatorItem];
    [app addItemWithTitle:OT(@"Настройки…") action:@selector(showSettings:) keyEquivalent:@","].target=self;
    [app addItem:NSMenuItem.separatorItem];
    barChoice=[app addItemWithTitle:OT(@"Показывать значок в строке меню") action:@selector(toggleStatusItem:) keyEquivalent:@""];
    barChoice.target=self;
    cliChoice=[app addItemWithTitle:OT(@"Разрешить управление через CLI") action:@selector(toggleCLI:) keyEquivalent:@""];
    cliChoice.target=self;
    [app addItem:NSMenuItem.separatorItem];
    [app addItemWithTitle:OT(@"Скрыть Overtone") action:@selector(hide:) keyEquivalent:@"h"];
    [app addItemWithTitle:OT(@"Завершить Overtone") action:@selector(terminate:) keyEquivalent:@"q"];
    NSMenu *file=group(OT(@"Профиль"));
    [file addItemWithTitle:OT(@"Новый профиль") action:@selector(newPreset:) keyEquivalent:@"n"];
    [file addItemWithTitle:OT(@"Импорт файла…") action:@selector(importFile:) keyEquivalent:@"o"];
    [file addItemWithTitle:OT(@"Вставить APO или ссылку Squiglink…") action:@selector(pasteProfile:) keyEquivalent:@"V"];
    [file addItemWithTitle:OT(@"Настроить на слух…") action:@selector(showProfileStudio:) keyEquivalent:@"u"].target=self;
    [file addItemWithTitle:OT(@"История версий…") action:@selector(showVersions:) keyEquivalent:@""].target=self;
    [file addItemWithTitle:OT(@"Что изменилось…") action:@selector(reviewChanges:) keyEquivalent:@""];
    [file addItemWithTitle:OT(@"Сохранить копию…") action:@selector(savePreset:) keyEquivalent:@"s"];
    [file addItemWithTitle:OT(@"Экспорт JSON…") action:@selector(saveJSON:) keyEquivalent:@"e"];
    [file addItemWithTitle:OT(@"Экспорт Equalizer APO…") action:@selector(saveText:) keyEquivalent:@"E"];
    NSMenu *edit=group(OT(@"Правка"));
    [edit addItemWithTitle:OT(@"Отменить") action:@selector(undo:) keyEquivalent:@"z"];
    [edit addItemWithTitle:OT(@"Повторить") action:@selector(redo:) keyEquivalent:@"Z"];
    [edit addItem:NSMenuItem.separatorItem];
    [edit addItemWithTitle:OT(@"Вырезать") action:@selector(cut:) keyEquivalent:@"x"];
    [edit addItemWithTitle:OT(@"Копировать") action:@selector(copy:) keyEquivalent:@"c"];
    [edit addItemWithTitle:OT(@"Вставить") action:@selector(paste:) keyEquivalent:@"v"];
    [edit addItemWithTitle:OT(@"Выбрать всё") action:@selector(selectAll:) keyEquivalent:@"a"];
    [edit addItem:NSMenuItem.separatorItem];
    [edit addItemWithTitle:OT(@"Найти профиль") action:@selector(findProfile:) keyEquivalent:@"f"].target=self;
    [group(OT(@"Вид")) addItemWithTitle:OT(@"Тема") action:nullptr keyEquivalent:@""].submenu=[self themeMenu];
    NSMenu *sound=group(OT(@"Звук"));
    [sound addItemWithTitle:OT(@"Включить или остановить") action:@selector(togglePower:) keyEquivalent:@"r"];
    [sound addItemWithTitle:OT(@"Обход фильтров") action:@selector(toggleBypass:) keyEquivalent:@"b"];
    [sound addItemWithTitle:OT(@"Тестовые сигналы") action:@selector(playTest:) keyEquivalent:@"t"];
    [sound addItem:NSMenuItem.separatorItem];
    [sound addItemWithTitle:OT(@"Выбрать выход…") action:@selector(outputMenu:) keyEquivalent:@"d"];
    follow=[sound addItemWithTitle:OT(@"Продолжать на знакомом выходе") action:@selector(followDevice:) keyEquivalent:@""];
    autoFollow=[preferences boolForKey:@"follow"];follow.state=autoFollow;
    [sound addItemWithTitle:OT(@"Настройки Bluetooth…") action:@selector(bluetoothSettings:) keyEquivalent:@""];
    [sound addItemWithTitle:OT(@"Открыть настройки звука") action:@selector(soundSettings:) keyEquivalent:@""];
    [sound addItemWithTitle:OT(@"Диагностика звука…") action:@selector(showDiagnostics:) keyEquivalent:@""].target=self;
    NSMenu *win=group(OT(@"Окно")); NSApp.windowsMenu=win;
    [win addItemWithTitle:OT(@"Показать Overtone") action:@selector(reopen:) keyEquivalent:@"1"];
    [win addItemWithTitle:OT(@"Свернуть") action:@selector(performMiniaturize:) keyEquivalent:@"m"];
    [win addItemWithTitle:OT(@"Закрыть окно") action:@selector(performClose:) keyEquivalent:@"w"];
    NSApp.mainMenu=menu;
}
- (void)buildWindow {
    NSRect screen=NSScreen.mainScreen.visibleFrame;
    NSRect frame=NSMakeRect(0,0,MIN(1140,NSWidth(screen)-40),MIN(760,NSHeight(screen)-50));
    window=[[NSWindow alloc]initWithContentRect:frame styleMask:NSWindowStyleMaskTitled|NSWindowStyleMaskClosable|
        NSWindowStyleMaskMiniaturizable|NSWindowStyleMaskResizable backing:NSBackingStoreBuffered defer:NO];
    window.delegate=self; window.releasedWhenClosed=NO;window.title=@"Overtone";
    window.contentMinSize=NSMakeSize(964,548);
    window.appearance=[NSAppearance appearanceNamed:theme.dark?NSAppearanceNameDarkAqua:NSAppearanceNameAqua];
    root=pane(nil,theme.background);root.frame=frame;window.contentView=root;
    sidebar=pane(root,theme.sidebar);main=pane(root,theme.background);
    brand=label(sidebar,@"Overtone",22,accent(),NSFontWeightBold);
    catalogCount=label(sidebar,@"",11,muted(),NSFontWeightMedium);catalogCount.alignment=NSTextAlignmentRight;
    scope=[NSSegmentedControl segmentedControlWithLabels:@[OT(@"Каталог"),OT(@"Мои")] trackingMode:NSSegmentSwitchTrackingSelectOne
        target:self action:@selector(filterLibrary:)];
    scope.selectedSegment=0;scope.segmentDistribution=NSSegmentDistributionFillEqually;[sidebar addSubview:scope];
    search=[NSSearchField new];search.delegate=self;search.placeholderString=OT(@"Наушники или модель");
    search.accessibilityLabel=OT(@"Найти профиль");
    search.toolTip=OT(@"Слова можно вводить в любом порядке. Например, «600 senheiser».");
    [sidebar addSubview:search];
    catalogScroll=scroll(sidebar); library=[[NSTableView alloc]initWithFrame:NSMakeRect(0,0,226,260)];
    NSTableColumn *col=[[NSTableColumn alloc]initWithIdentifier:@"Title"];
    col.width=220;[library addTableColumn:col];library.headerView=nil;library.rowHeight=48;
    library.style=NSTableViewStylePlain; library.backgroundColor=NSColor.clearColor;
    library.selectionHighlightStyle=NSTableViewSelectionHighlightStyleRegular;
    library.delegate=self;library.dataSource=self;library.allowsEmptySelection=YES;
    library.columnAutoresizingStyle=NSTableViewUniformColumnAutoresizingStyle;
    library.target=self;library.action=@selector(pick:);catalogScroll.documentView=library;
    noResults=label(sidebar,@"",14,nil,NSFontWeightSemibold);
    searchHelp=label(sidebar,@"",12,muted());
    noResults.alignment=searchHelp.alignment=NSTextAlignmentCenter;
    searchHelp.maximumNumberOfLines=3;searchHelp.lineBreakMode=NSLineBreakByWordWrapping;
    logo=[[NSImageView alloc]init];logo.image=[[NSImage alloc]initWithContentsOfURL:[NSBundle.mainBundle URLForResource:@"OPRA" withExtension:@"png"]];
    logo.imageScaling=NSImageScaleProportionallyUpOrDown;
    logo.wantsLayer=YES;logo.layer.backgroundColor=NSColor.whiteColor.CGColor;logo.layer.cornerRadius=4;
    [sidebar addSubview:logo];
    credit=label(sidebar,@"oratory1990 · CC BY-SA 4.0",11,muted(),NSFontWeightMedium);
    info=button(sidebar,@"",self,@selector(about:),@"info.circle");info.toolTip=OT(@"О каталоге OPRA и лицензиях");
    openFile=button(sidebar,OT(@"Импорт PDF / TXT"),self,@selector(importFile:),@"square.and.arrow.down");
    paste=button(sidebar,@"",self,@selector(pasteProfile:),@"doc.on.clipboard");
    paste.accessibilityLabel=OT(@"Вставить APO или ссылку Squiglink");
    paste.toolTip=OT(@"Вставить текст Equalizer APO или ссылку Squiglink  ⇧⌘V");
    removePreset=button(sidebar,OT(@"Удалить из моих"),self,@selector(deletePreset:),@"trash");
    fresh=button(sidebar,@"",self,@selector(newPreset:),@"plus.circle");fresh.toolTip=OT(@"Чистый профиль");
    route=button(main,OT(@"Выбрать выход"),self,@selector(outputMenu:),@"speaker.wave.2.fill");
    route.bordered=NO;route.alignment=NSTextAlignmentLeft;
    route.font=font(13,NSFontWeightSemibold);route.cell.lineBreakMode=NSLineBreakByTruncatingTail;
    device=button(main,@"",self,@selector(outputMenu:),@"chevron.down");
    device.contentTintColor=accent();device.toolTip=OT(@"Выбрать выход  ⌘D");
    device.accessibilityLabel=OT(@"Выбрать выход");
    state=label(main,@"",12,muted());state.alignment=NSTextAlignmentRight;
    power=button(main,OT(@"Включить"),self,@selector(togglePower:),@"power");power.bezelColor=rgb(theme.start);
    bypass=button(main,OT(@"Обход"),self,@selector(toggleBypass:));bypass.toolTip=OT(@"Сравнить с исходным звуком при том же предусилении  ⌘B");
    test=button(main,OT(@"Тест"),self,@selector(playTest:),@"waveform");
    title=label(main,@"",24,nil,NSFontWeightSemibold);sub=label(main,@"",12,muted());
    link=button(main,@"",self,@selector(sourcePDF:),@"arrow.up.right.square");link.toolTip=OT(@"Открыть исходный PDF в браузере");
    save=button(main,OT(@"Сохранить"),self,@selector(savePreset:),@"bookmark");
    exportBtn=button(main,@"",self,@selector(exportMenu:),@"square.and.arrow.up");exportBtn.toolTip=OT(@"Экспорт JSON или Equalizer APO");
    reset=button(main,@"",self,@selector(reset:),@"arrow.counterclockwise");
    reset.accessibilityLabel=OT(@"Вернуть исходные настройки профиля");
    changes=button(main,OT(@"Что изменилось"),self,@selector(reviewChanges:));
    changes.toolTip=OT(@"Сравнить с исходными настройками без изменения звука");
    changes.font=font(12,NSFontWeightSemibold);
    changes.contentTintColor=accent();
    undo=button(main,@"",self,@selector(undo:),@"arrow.uturn.backward");undo.toolTip=OT(@"Отменить  ⌘Z");
    redo=button(main,@"",self,@selector(redo:),@"arrow.uturn.forward");redo.toolTip=OT(@"Повторить  ⇧⌘Z");
    for(NSButton *b in @[undo,redo,link,exportBtn,info,fresh])b.accessibilityLabel=b.toolTip;
    graph=[[HEQGraph alloc]initWithFrame:NSZeroRect];[main addSubview:graph];
    axis=label(main,@"",11,muted());
    meter=pane(main,theme.meter,3);level=pane(meter,theme.accent,3);
    mute=button(main,@"",self,@selector(muteOutput:),@"speaker.wave.2");
    volume=[NSSlider sliderWithValue:1 minValue:0 maxValue:1 target:self action:@selector(changeVolume:)];
    volume.controlSize=NSControlSizeSmall;volume.trackFillColor=accent();volume.continuous=YES;
    [main addSubview:volume];
    eqLevel=label(main,@"EQ —",12,muted());eqLevel.font=digits(12);eqLevel.alignment=NSTextAlignmentRight;
    volume.accessibilityLabel=OT(@"Громкость Overtone");
    preLabel=label(main,OT(@"Предусиление"),12);pre=field(main,self,@selector(changePre:));
    preSlider=gainSlider(main,self,@selector(changePre:),-40,12);
    protect=[NSButton checkboxWithTitle:OT(@"Автозапас") target:self action:@selector(changeSafety:)];
    protect.toolTip=OT(@"Дополнительное ослабление до расчётного запаса 0,5 дБ при подъёме АЧХ");
    protect.state=[preferences objectForKey:@"safety"]?[preferences boolForKey:@"safety"]:YES;
    [main addSubview:protect];
    safeLabel=label(main,@"",12,accent());safeLabel.alignment=NSTextAlignmentRight;
    add=button(main,OT(@"Полоса"),self,@selector(plus:),@"plus");
    rowTitle=label(main,@"",12,muted(),NSFontWeightSemibold);
    NSMutableArray *hs=[NSMutableArray new];
    for(NSString *s in @[OT(@"Тип"),OT(@"Гц"),OT(@"Усиление"),OT(@"дБ"),@"Q"]) [hs addObject:label(main,s,11,muted())];
    headers=hs;bandScroll=scroll(main);rowBox=pane(nil,theme.background);
    bandScroll.documentView=rowBox;
    empty=label(main,OT(@"Нажмите «+ Полоса» или дважды щёлкните по графику."),13,muted());
    empty.alignment=NSTextAlignmentCenter;footer=label(main,@"",12,muted());
    __weak HEQStudio *weak=self;
    root.onLayout=^{[weak layout];};
    [root registerForDraggedTypes:@[NSPasteboardTypeFileURL]];
    root.onFile=^(NSURL *url){[weak importURL:url];};
    graph.onSelect=^(NSInteger idx){[weak selectBand:idx];};
    graph.onMove=^(NSInteger idx,double hz,double db,BOOL final){[weak moveBand:idx hz:hz db:db final:final];};
    graph.onAdd=^(double hz,double db){[weak insert:hz db:db];};
    [self layout];[window center];if(!testing)[window setFrameAutosaveName:@"HAL EQ Studio"];
}
- (void)layout {
    CGFloat all=NSWidth(root.bounds),h=NSHeight(root.bounds),side=MAX(238,MIN(282,round(all*0.233)));
    CGFloat w=all-side-42,gh=std::clamp((double)(h*0.33),170.,340.),y=112+gh;
    pos(sidebar,0,0,side,h);pos(main,side+21,0,w,h);
    pos(brand,17,14,122,30);pos(catalogCount,143,22,side-162,18);
    pos(scope,14,55,side-28,27);pos(search,16,91,side-32,26);
    BOOL mine=scope.selectedSegment==1;
    pos(catalogScroll,8,127,side-16,h-(mine?229:225));
    CGFloat messageY=NSMidY(catalogScroll.frame)-38;
    pos(noResults,14,messageY,side-28,22);
    pos(searchHelp,20,messageY+29,side-40,54);
    CGFloat cw=MAX(120,NSWidth(catalogScroll.contentView.bounds)-4);
    if(fabs(library.tableColumns.firstObject.width-cw)>.5)library.tableColumns.firstObject.width=cw;
    pos(logo,16,h-87,56,20);pos(credit,78,h-85,side-106,17);
    pos(info,side-31,h-89,23,22);pos(removePreset,13,h-93,side-26,28);
    pos(openFile,12,h-50,side-81,32);pos(paste,side-64,h-47,25,26);pos(fresh,side-35,h-47,24,26);
    pos(route,0,13,w-452,28);pos(device,w-451,14,23,26);
    pos(state,w-422,18,142,21);pos(test,w-277,11,77,32);pos(bypass,w-198,11,81,32);pos(power,w-115,11,115,32);
    pos(title,0,52,w-270,32);pos(sub,1,85,w-(changes.hidden?47:184),18);
    pos(changes,w-175,81,137,26);pos(link,w-31,81,26,23);
    pos(undo,w-257,55,25,26);pos(redo,w-227,55,25,26);pos(reset,w-191,55,25,26);
    pos(save,w-152,52,119,32);pos(exportBtn,w-29,55,26,26);
    CGFloat meterWidth=std::clamp(w-610.,74.,126.);
    pos(graph,0,112,w,gh);pos(axis,3,y+6,w-261-meterWidth,17);
    pos(meter,w-246-meterWidth,y+11,meterWidth,6);
    pos(mute,w-231,y+2,25,24);pos(volume,w-199,y+4,136,20);pos(eqLevel,w-62,y+5,62,18);
    pos(preLabel,1,y+35,100,19);pos(preSlider,103,y+33,w-515,22);pos(pre,w-403,y+31,67,25);
    pos(protect,w-322,y+32,113,23);pos(safeLabel,w-204,y+35,202,19);
    pos(rowTitle,8,y+77,54,18);pos(add,w-93,y+68,93,30);
    pos(bandScroll,0,y+103,w,h-y-138);
    pos(empty,0,y+116,w,23);pos(footer,2,h-26,w-4,19);
    CGFloat rw=MAX(570.,NSWidth(bandScroll.contentView.bounds)-3);
    pos(rowBox,0,0,rw,MAX((CGFloat)(rows.count*40),NSHeight(bandScroll.contentView.bounds)));
    CGFloat x[]={68,186,279,rw-246,rw-169,rw-100};
    for(int i=0;i<5;i++)pos(headers[i],x[i],y+77,MIN(75.,x[i+1]-x[i]-4),16);
    NSUInteger i=0;
    for(HEQBandRow *row in rows)pos(row,0,40*i++,rw,38);
}

// Keep the original profile objects, including variants with identical names.
- (NSInteger)numberOfRowsInTableView:(NSTableView *)t {return matches.count;}
- (CGFloat)tableView:(NSTableView *)table heightOfRow:(NSInteger)row {
    return !row && pinnedProfiles?71:48;
}
- (NSTableRowView *)tableView:(NSTableView *)t rowViewForRow:(NSInteger)i {
    return [HEQCatalogRow new];
}
- (NSView *)tableView:(NSTableView *)t viewForTableColumn:(NSTableColumn *)c row:(NSInteger)i {
    if (i<0 || i>=(NSInteger)matches.count)return nil;
    NSDictionary *p=matches[i];
    BOOL suggested=(NSUInteger)i<pinnedProfiles;
    CGFloat offset=suggested && !i?23:0;
    HEQPane *cell=[[HEQPane alloc]initWithFrame:NSMakeRect(0,0,c.width,48+offset)];
    if(offset){
        auto caption=label(cell,OT(@"Для ваших наушников"),11,accent(),NSFontWeightSemibold);
        pos(caption,7,3,c.width-15,17);
    }
    auto first=label(cell,nameOf(p),13,nil,NSFontWeightMedium);
    auto second=label(cell,detail(p),11,muted());
    first.autoresizingMask=second.autoresizingMask=NSViewWidthSizable;
    // Selection can be cleared by a search, cancellation or a device switch.
    // Mark the actual base profile, including an edited working copy.
    BOOL current=[base isEqual:p];
    if(current){
        auto mark=label(cell,@"✓",14,accent(),NSFontWeightSemibold);
        mark.accessibilityLabel=OT(@"Открытый профиль");
        mark.autoresizingMask=NSViewMinXMargin;
        pos(mark,c.width-23,7+offset,19,18);
    }
    pos(first,7,6+offset,c.width-(current?34:15),18);pos(second,7,26+offset,c.width-15,16);
    if(suggested && (NSUInteger)i+1==pinnedProfiles)
        pos(pane(cell,theme.gridY),7,47+offset,c.width-15,1);
    cell.toolTip=[NSString stringWithFormat:OT(@"%@ · %@\n%@ дБ • %lu пол."),nameOf(p),detail(p),num([p[@"preamp"] doubleValue]),(unsigned long)[p[@"bands"] count]];
    return cell;
}
- (void)tableViewSelectionDidChange:(NSNotification *)n {
    removePreset.enabled=scope.selectedSegment==1 && library.selectedRow>=0;
    if(window.firstResponder==library && NSApp.currentEvent.type==NSEventTypeKeyDown && library.selectedRow>=0)
        [self pick:library];
}
- (void)filterLibrary:(id)sender {
    BOOL mine=scope.selectedSegment==1;
    NSArray *profiles=mine?favorites:catalog;
    const auto query=libraryText(search.stringValue);
    pinnedProfiles=!mine && query.joined.empty()?suggestions.count:0;
    if(pinnedProfiles){
        NSMutableArray *ordered=[suggestions mutableCopy];
        for(NSDictionary *p in profiles)
            if([suggestions indexOfObjectIdenticalTo:p]==NSNotFound)[ordered addObject:p];
        matches=ordered;
    }else if(query.joined.empty()) {
        matches=[profiles copy];
    } else {
        const auto& index=mine?favoritesIndex:catalogIndex;
        NSMutableArray *list=[NSMutableArray new];
        for(size_t i:heq::search::matches(index,query)) [list addObject:profiles[i]];
        matches=list;
    }
    [library deselectAll:nil];[library reloadData];
    [library sizeLastColumnToFit];
    if(matches.count)[library scrollRowToVisible:0];
    removePreset.hidden=!mine;removePreset.enabled=NO;
    noResults.hidden=searchHelp.hidden=matches.count!=0;
    if(!matches.count){
        BOOL emptyShelf=mine && !favorites.count;
        noResults.stringValue=emptyShelf?OT(@"Здесь будут ваши профили"):OT(@"Совпадений нет");
        searchHelp.stringValue=emptyShelf?OT(@"Сохраните копию открытого профиля по ⌘S."):
            mine?OT(@"Проверьте название или выберите «Каталог»."):OT(@"Попробуйте часть названия или номер модели.");
    }
    credit.hidden=logo.hidden=info.hidden=mine;
    catalogCount.stringValue=[NSString stringWithFormat:OT(@"%lu проф."),(unsigned long)matches.count];
    [self layout];
}
- (void)controlTextDidChange:(NSNotification *)n {if(n.object==search)[self filterLibrary:nil];}
- (void)findProfile:(id)sender {
    if(closing || window.attachedSheet || NSApp.modalWindow)return;
    if(!testing)[self reopen:nil];
    [window makeFirstResponder:search];
    [search selectText:nil];
}
- (BOOL)control:(NSControl *)control textView:(NSTextView *)editor doCommandBySelector:(SEL)selector {
    if(control!=search || editor.hasMarkedText)return NO;
    if(selector==@selector(cancelOperation:) && search.stringValue.length){
        search.stringValue=@"";[self filterLibrary:nil];return YES;
    }
    // Typing and clearing never select a different profile. Return uses the
    // same warnings, unsaved-edit check and device guard as a click.
    if(selector!=@selector(insertNewline:))return NO;
    if(libraryText(search.stringValue).joined.empty())return YES;
    if(!matches.count){NSBeep();return YES;}
    [library selectRowIndexes:[NSIndexSet indexSetWithIndex:0] byExtendingSelection:NO];
    [self pick:search];
    return YES;
}
- (void)pick:(id)sender {
    NSInteger i=library.selectedRow;
    if(i<0 || i>=(NSInteger)matches.count)return;
    NSDictionary *p=matches[i];
    if([p isEqual:base])return;
    NSString *pickedFor=deviceUID;
    if(displayWarning(p).length && !approve(nameOf(p),displayWarning(p),OT(@"Применить"))){
        [library deselectAll:nil];return;
    }
    if(pickedFor!=deviceUID || ![self canLeaveProfile]){[library deselectAll:nil];return;}
    [self activate:p];
}
- (void)savePreset:(id)sender {
    [window makeFirstResponder:nil];
    NSDictionary *edited=working;
    NSString *deviceAtOpen=deviceUID;
    NSAlert *a=[NSAlert new];a.messageText=OT(@"Сохранить в «Мои»");
    NSTextField *field=[[NSTextField alloc]initWithFrame:NSMakeRect(0,0,340,25)];
    field.stringValue=nameOf(working);a.accessoryView=field;
    a.window.initialFirstResponder=field;
    [a addButtonWithTitle:OT(@"Сохранить")];[a addButtonWithTitle:OT(@"Отмена")];
    if([a runModal]!=NSAlertFirstButtonReturn)return;
    NSString *name=[field.stringValue stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
    if(!name.length || name.length>256){alert(OT(@"Неверное название"),OT(@"Введите от 1 до 256 символов."));return;}
    NSInteger idx=-1;
    for(NSUInteger i=0;i<favorites.count;i++)if([nameOf(favorites[i]) isEqual:name]){idx=i;break;}
    if(idx>=0 && !approve(OT(@"Обновить ранее сохранённый профиль?"),name,OT(@"Заменить")))return;
    if(edited!=working || deviceAtOpen!=deviceUID){
        alert(OT(@"Профиль изменился"),OT(@"Сохранение отменено. Проверьте выбранный выход и настройки профиля."));return;
    }
    NSMutableDictionary *p=[working mutableCopy];p[@"name"]=name;
    if(idx>=0){[self rememberVersion:favorites[idx]];[favorites removeObjectAtIndex:idx];}
    [self rememberVersion:p];
    [favorites insertObject:[p copy] atIndex:0];[preferences setObject:favorites forKey:@"favorites"];
    favoritesIndex=libraryIndex(favorites);
    scope.selectedSegment=1;search.stringValue=@"";[self filterLibrary:nil];
    [library selectRowIndexes:[NSIndexSet indexSetWithIndex:0] byExtendingSelection:NO];
    [self activate:p];
}
- (void)deletePreset:(id)sender {
    NSInteger i=library.selectedRow;
    if(scope.selectedSegment!=1 || i<0 || i>=(NSInteger)matches.count)return;
    NSDictionary *p=matches[i];
    if(!approve(OT(@"Удалить сохранённую копию?"),nameOf(p),OT(@"Удалить")))return;
    [favorites removeObjectIdenticalTo:p];[preferences setObject:favorites forKey:@"favorites"];
    favoritesIndex=libraryIndex(favorites);
    [self filterLibrary:nil];
}

// Immutable snapshots make undo and reset independent of the mutable controls.
- (NSDictionary *)snapshot {return @{@"base":base,@"working":working};}
- (void)persist {
    if(testing || !deviceUID.length || !working || !base)return;
    devices[deviceUID]=[self snapshot];[preferences setObject:devices forKey:@"devices"];
}
- (void)record:(NSDictionary *)before {
    if(!before || [before isEqual:working])return;
    [self rememberVersion:before];
    [back addObject:before];if(back.count>100)[back removeObjectAtIndex:0];
    [forward removeAllObjects];
}
- (void)refreshRows {
    NSInteger count=[working[@"bands"] count];
    while((NSInteger)rows.count>count){[rows.lastObject removeFromSuperview];[rows removeLastObject];}
    while((NSInteger)rows.count<count) {
        HEQBandRow *r=[[HEQBandRow alloc]initWithIdx:rows.count target:self];[rowBox addSubview:r];[rows addObject:r];
    }
    for(NSInteger i=0;i<count;i++)[rows[i] update:working[@"bands"][i] selected:selected==i];
    empty.hidden=count!=0;add.enabled=count<32;
    rowTitle.stringValue=[NSString stringWithFormat:@"%ld/32",(long)count];
    [self layout];[rowBox setNeedsDisplay:YES];
}
- (void)selectBand:(NSInteger)index {
    selected=index;[graph show:config(working) active:index];[self refreshRows];
    if(index>=0 && index<(NSInteger)rows.count) [rowBox scrollRectToVisible:[rows[index] frame]];
    [self syncAxis];[self hint];
}
- (void)syncAxis {
    NSArray *bands=working[@"bands"];
    BOOL split=NO;
    for(NSDictionary *b in bands)if([b[@"enabled"] boolValue] && [b[@"channel"] intValue])split=YES;
    NSString *legend=split?OT(@"АЧХ без предусиления  ·  L сплошная   R пунктир"):OT(@"АЧХ без предусиления  ·  Гц / дБ");
    if(selected>=0 && selected<(NSInteger)bands.count){
        NSDictionary *b=bands[selected];
        NSString *gain=[b[@"type"] intValue]<3?
            [NSString stringWithFormat:OT(@"  ·  %+.8g дБ"),[b[@"db"] doubleValue]]:@"";
        axis.stringValue=[NSString stringWithFormat:OT(@"Полоса %ld  ·  %@ Гц%@  ·  Q %@"),
            (long)selected+1,num([b[@"hz"] doubleValue]),gain,num([b[@"q"] doubleValue])];
        axis.toolTip=[NSString stringWithFormat:@"%@\n%@",axis.stringValue,legend];
    }else{
        axis.stringValue=axis.toolTip=legend;
    }
}
- (BOOL)needsPauseWarning {
    return session && ready && !session.volumeLinked && !stopping && !changedOutput && !requestedUID && !restartUID;
}
- (void)hint {
    NSString *note=@"";
    if(selected>=0 && selected<(NSInteger)[working[@"bands"] count])note=str(working[@"bands"][selected][@"note"]);
    if(!note.length)note=str(working[@"note"]);
    if(!note.length)note=displayWarning(working);
    if(!note.length)note=OT(@"Перетащите PDF в окно. Дважды щёлкните по графику, чтобы добавить полосу.");
    BOOL warn=[self needsPauseWarning];
    if(headphonesSilent)note=OT(@"На самих наушниках отключён звук или громкость равна нулю. Проверьте их громкость.");
    if(warn)note=OT(@"Громкость меняется только в Overtone. Перед остановкой EQ поставьте музыку на паузу.");
    if(waiting==Waiting::device)note=OT(@"Подключите те же наушники. Для смены выхода нажмите ⌘D.");
    if(waiting==Waiting::stereo)note=OT(@"Для звонка выберите наушники напрямую как выход или микрофон Mac как вход.");
    if(!session && !volumeExplained && output.wireless && [automaticHeadphones containsObject:output.uid])
        note=OT(@"Чтобы возобновить автозапуск с управлением громкостью, один раз нажмите «Включить».");
    if(!session && output.wireless && !output.playable)note=OT(@"Для EQ нужно стерео. Проверьте режим гарнитуры и вход в настройках звука.");
    if(!session && isOvertone(output.uid))
        note=OT(@"Поставьте музыку на паузу. Проверьте громкость и выберите наушники или динамики в настройках звука.");
    if(!loading){
        footer.stringValue=note;
        footer.textColor=warn?rgb(theme.warning):muted();
    }
    footer.toolTip=note;
}
- (void)refresh {
    refreshing=YES;
    EQConfig c=config(working);
    BOOL dirty=![working isEqual:base];
    title.stringValue=[nameOf(working) stringByAppendingString:dirty?@"  •":@""];
    title.toolTip=dirty?OT(@"В профиле есть правки. Нажмите «Что изменилось», чтобы сравнить настройки."):nameOf(working);
    NSMutableArray *bits=[NSMutableArray new];
    if(!dirty)[bits addObject:OT(@"Без изменений")];
    for(NSString *key in @[@"author",@"source",@"details"])if(str(working[key]).length)[bits addObject:working[key]];
    if([working[@"source"] isEqual:@"OPRA"])[bits addObject:@"CC BY-SA 4.0"];
    sub.stringValue=[bits componentsJoinedByString:@"  ·  "];sub.toolTip=sub.stringValue;
    link.hidden=![str(working[@"link"]) hasPrefix:@"https://"];
    undo.enabled=back.count>0;redo.enabled=forward.count>0;reset.enabled=dirty;
    changes.hidden=!dirty;
    reset.toolTip=dirty?OT(@"Вернуть исходные настройки профиля. Отмена сброса — ⌘Z."):OT(@"Уже установлены исходные настройки профиля");
    preSlider.doubleValue=c.preamp;if(!pre.currentEditor)pre.stringValue=num(c.preamp);
    double recommended=heq::studio::cachedPreamp(c);
    correction=protect.state?std::min(c.preamp,std::max(-40.,recommended)):c.preamp;
    lowHeadroom=correction>recommended+0.001;
    safeLabel.textColor=lowHeadroom?rgb(theme.warning):accent();
    safeLabel.stringValue=[NSString stringWithFormat:OT(@"%@ %.2f дБ"),lowHeadroom?OT(@"Мало запаса ·"):OT(@"Итого"),correction];
    safeLabel.toolTip=[NSString stringWithFormat:OT(@"Рекомендуемый предел %.2f дБ. Экспорт сохраняет введённое предусиление."),recommended];
    [self syncAxis];
    [graph show:c active:selected];
    [self refreshRows];[self hint];
    c.preamp=correction;
    outgoing=message(c,!swapping);
    [self checkProfileStudio];
    if(session && !stopping && !pendingSend) {
        pendingSend=YES;
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW,15*NSEC_PER_MSEC),dispatch_get_main_queue(),^{
            self->pendingSend=NO;
            if(!self->stopping && !self->profileStudio.preview)[self->session send:self->outgoing];
        });
    }
    refreshing=NO;
    [NSObject cancelPreviousPerformRequestsWithTarget:self selector:@selector(persist) object:nil];
    [self performSelector:@selector(persist) withObject:nil afterDelay:.3];
}
- (BOOL)validateMenuItem:(NSMenuItem *)item {
    if(item.action==@selector(chooseTheme:))item.state=[item.title isEqual:themeName];
    if(item.action==@selector(undo:))return back.count>0;
    if(item.action==@selector(redo:))return forward.count>0;
    if(item.action==@selector(reviewChanges:))return ![working isEqual:base];
    return YES;
}
- (BOOL)canLeaveProfile {
    if(window.firstResponder!=library)[window makeFirstResponder:nil];
    if([working isEqual:base])return YES;
    NSDictionary *edited=working;
    NSString *deviceAtOpen=deviceUID;
    NSAlert *a=[NSAlert new];
    a.messageText=OT(@"Перейти к другому профилю?");
    a.informativeText=[NSString stringWithFormat:OT(@"Правки в «%@» будут потеряны. Чтобы сохранить копию, останьтесь в профиле и нажмите ⌘S."),nameOf(working)];
    [a addButtonWithTitle:OT(@"Остаться")];
    [a addButtonWithTitle:OT(@"Перейти без сохранения")];
    return [a runModal]==NSAlertSecondButtonReturn && working==edited && deviceUID==deviceAtOpen;
}
// Profile selection is navigation. Undo entries contain only edits to the
// current profile and can never replace its original settings.
- (void)loadProfile:(NSDictionary *)profile workingCopy:(NSDictionary *)edits {
    [graph cancelDrag];
    if(deviceUID && !loadingDifferentDevice)[self rememberVersion:working];
    [self closeProfileStudio:NO];
    base=[profile copy];working=edits?[edits copy]:base;
    [self reloadVisibleProfiles];
    gesture=nil;[back removeAllObjects];[forward removeAllObjects];selected=-1;
    [self refresh];[rowBox scrollPoint:NSZeroPoint];
}
- (void)activate:(NSDictionary *)p {
    if(!validProfile(p)){alert(OT(@"Профиль не загружен"),OT(@"Проверьте значения и число полос."));return;}
    if(window.firstResponder!=library)[window makeFirstResponder:nil];
    [self loadProfile:p workingCopy:nil];
}
- (void)newPreset:(id)sender {
    if(![self canLeaveProfile])return;
    [library deselectAll:nil];[self activate:flat()];
}
- (NSView *)changesTable:(NSArray<NSArray<NSString *> *> *)diff {
    const CGFloat width=612,rowHeight=28;
    CGFloat visible=MIN(diff.count,10U)*rowHeight;
    HEQPane *table=pane(nil,theme.sidebar,8);
    pos(table,0,0,width,32+visible);
    NSScrollView *sc=scroll(table);
    pos(sc,0,32,width,visible);
    HEQPane *body=pane(nil,theme.background);
    pos(body,0,0,width-18,diff.count*rowHeight);
    sc.documentView=body;
    auto drawRow=^(NSView *parent,NSArray<NSString *> *values,BOOL header) {
        for(NSUInteger col=0;col<3;++col) {
            NSColor *color=header?muted():(col==2?accent():nil);
            NSTextField *cell=label(parent,values[col],header?11:12,color,header?NSFontWeightSemibold:NSFontWeightRegular);
            cell.toolTip=values[col];
            pos(cell,10+col*198,header?8:6,188,18);
        }
    };
    drawRow(table,@[OT(@"Параметр"),OT(@"Было"),OT(@"Стало")],YES);
    for(NSUInteger i=0;i<diff.count;++i){
        HEQPane *row=pane(body,i%2?theme.background:theme.row);
        pos(row,0,rowHeight*i,width-18,rowHeight);
        drawRow(row,diff[i],NO);
    }
    return table;
}
- (void)reviewChanges:(id)sender {
    [window makeFirstResponder:nil];
    if([working isEqual:base])return;
    NSDictionary *original=base,*edited=working;
    NSString *deviceAtOpen=deviceUID;
    NSAlert *a=[NSAlert new];
    a.messageText=[NSString stringWithFormat:OT(@"Что изменилось в «%@»"),nameOf(base)];
    a.informativeText=OT(@"Слева исходные значения профиля, справа ваши правки. Сброс можно отменить через ⌘Z.");
    auto diff=profileChanges(base,working);
    if(diff.count)a.accessoryView=[self changesTable:diff];
    else a.informativeText=OT(@"Параметры фильтров и предусиление совпадают с исходными.");
    [a addButtonWithTitle:OT(@"Закрыть")];
    [a addButtonWithTitle:OT(@"Вернуть исходные настройки")];
    if([a runModal]==NSAlertSecondButtonReturn && base==original && working==edited && deviceUID==deviceAtOpen)
        [self reset:nil];
}
- (void)reset:(id)sender {
    [graph cancelDrag];
    [window makeFirstResponder:nil];NSDictionary *prior=working;
    working=base;gesture=nil;[self record:prior];selected=-1;[self refresh];
}
- (void)history:(NSMutableArray *)src other:(NSMutableArray *)dst {
    [window makeFirstResponder:nil];if(!src.count)return;
    [graph cancelDrag];
    [dst addObject:working];working=src.lastObject;[src removeLastObject];
    gesture=nil;selected=-1;[self refresh];
}
- (void)undo:(id)sender {[self history:back other:forward];}
- (void)redo:(id)sender {[self history:forward other:back];}
- (void)change:(NSString *)key value:(id)value continuous:(BOOL)move {
    if(!gesture)gesture=working;
    NSMutableDictionary *next=[working mutableCopy];next[key]=value;
    if(validProfile(next))working=[next copy];
    if(!move){[self record:gesture];gesture=nil;}
    [self refresh];
}
- (void)replace:(NSInteger)i band:(NSDictionary *)b continuous:(BOOL)move {
    NSMutableArray *arr=[working[@"bands"] mutableCopy];
    if(i<0 || i>=(NSInteger)arr.count)return;
    selected=i;arr[i]=[b copy];[self change:@"bands" value:[arr copy] continuous:move];
}
- (void)moveBand:(NSInteger)i hz:(double)hz db:(double)db final:(BOOL)final {
    if(i<0 || i>=(NSInteger)[working[@"bands"] count])return;
    NSMutableDictionary *b=[working[@"bands"][i] mutableCopy];
    if(!final) {
        b[@"hz"]=@(round(10*hz)/10);
        if([b[@"type"] intValue]<3)b[@"db"]=@(round(10*db)/10);
    }
    [self replace:i band:b continuous:!final];
}
- (void)insert:(double)hz db:(double)db {
    [window makeFirstResponder:nil];NSArray *arr=working[@"bands"];if(arr.count>=32){NSBeep();return;}
    selected=arr.count;
    [self change:@"bands" value:[arr arrayByAddingObject:band(0,round(hz),round(db*10)/10,1)] continuous:NO];
    [self selectBand:selected];
}
- (void)plus:(id)sender {[self insert:1000 db:0];}
- (void)removeBand:(NSButton *)sender {
    [window makeFirstResponder:nil];NSMutableArray *arr=[working[@"bands"] mutableCopy];
    if(sender.tag<0 || sender.tag>=(NSInteger)arr.count)return;
    [arr removeObjectAtIndex:sender.tag];selected=-1;[self change:@"bands" value:[arr copy] continuous:NO];
}
- (void)editRow:(NSControl *)sender {
    NSInteger i=sender.tag;
    if(refreshing || i<0 || i>=(NSInteger)rows.count)return;
    HEQBandRow *r=rows[i];
    NSMutableDictionary *b=[working[@"bands"][i] mutableCopy];
    BOOL move=NO;
    if(sender==r.toggle)b[@"enabled"]=@(r.toggle.state==NSControlStateValueOn);
    else if(sender==r.kind){b[@"type"]=@(r.kind.indexOfSelectedItem);if(r.kind.indexOfSelectedItem>=3)b[@"db"]=@0;}
    else if(sender==r.channel)b[@"channel"]=@(r.channel.indexOfSelectedItem);
    else if(sender==r.gain){
        b[@"db"]=@(round(r.gain.doubleValue*10)/10);move=r.gain.trackingGain;
    } else {
        NSString *key=sender==r.freq?@"hz":sender==r.db?@"db":@"q";
        double d=0;
        if(!readNumber((NSTextField *)sender,sender==r.freq?5:(sender==r.db?-24:0.1),
                       sender==r.freq?22000:(sender==r.db?24:20),&d)){
            sender.stringValue=num([b[key] doubleValue]);return;
        }
        b[key]=@(d);
    }
    [self replace:i band:b continuous:move];
}
- (void)changePre:(id)sender {
    if(refreshing)return;
    double d=round(preSlider.doubleValue*10)/10;
    if(sender==pre && !readNumber(pre,-40,12,&d)){pre.stringValue=num([working[@"preamp"] doubleValue]);return;}
    [self change:@"preamp" value:@(d) continuous:sender==preSlider && preSlider.trackingGain];
}
- (void)changeSafety:(id)sender {[preferences setBool:protect.state forKey:@"safety"];[self refresh];}

// Files are staged before any playback settings change.
- (void)importFile:(id)sender {
    NSOpenPanel *picker=[NSOpenPanel openPanel];
    picker.allowedContentTypes=@[UTTypePDF,UTTypePlainText,UTTypeJSON];
    picker.allowsMultipleSelection=NO;picker.canChooseDirectories=NO;
    if([picker runModal]==NSModalResponseOK)[self importURL:picker.URL];
}
- (void)pasteProfile:(id)sender {
    NSString *text=[NSPasteboard.generalPasteboard stringForType:NSPasteboardTypeString];
    if(!text.length){alert(OT(@"Нет текста в буфере"),OT(@"Скопируйте настройки Equalizer APO, таблицу Filter Settings или ссылку из Squiglink через Equalizer → Copy URL."));return;}
    NSError *e=nil;
    NSArray *items=HEQParseText(text,&e);
    if(items.count)[self review:items url:nil];else alert(OT(@"Не удалось прочитать текст"),e.localizedDescription);
}
- (void)importURL:(NSURL *)url {
    if(loading || !url.isFileURL){NSBeep();return;}
    loading=YES;openFile.enabled=NO;footer.stringValue=OT(@"Читаю файл локально…");
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0), ^{
        NSError *e=nil;NSArray *items=HEQImport(url,&e);
        dispatch_async(dispatch_get_main_queue(), ^{
            self->loading=NO;self->openFile.enabled=YES;[self hint];
            if(self->closing)return;
            if(items.count)[self review:items url:url];
            else alert(OT(@"Не удалось импортировать профиль"),e.localizedDescription);
        });
    });
}
- (void)review:(NSArray *)items url:(NSURL *)url {
    NSDictionary *edited=working;
    NSString *deviceAtOpen=deviceUID;
    NSString *routeAtOpen=outputUID(outputID());
    for(id p in items)if(!validProfile(p)){alert(OT(@"Некорректная таблица"),OT(@"Проверьте типы фильтров и диапазоны чисел."));return;}
    BOOL pdf=[url.pathExtension.lowercaseString isEqual:@"pdf"];
    NSInteger index=0;
    NSMutableArray *choices=[items mutableCopy];
    if(items.count>1){
        NSAlert *ask=[NSAlert new];ask.messageText=OT(@"Выберите профиль");
        ask.informativeText=pdf?OT(@"Разные страницы могут содержать альтернативные настройки. Объединяйте их только если это части одного профиля."):OT(@"Будет загружен один профиль.");
        NSPopUpButton *pick=[[NSPopUpButton alloc]initWithFrame:NSMakeRect(0,0,400,30) pullsDown:NO];
        NSMutableArray *all=[NSMutableArray new];double minPre=12;
        for(NSDictionary *p in items) {
            [pick addItemWithTitle:[NSString stringWithFormat:OT(@"%ld. %@  ·  %@ дБ"),(long)pick.numberOfItems+1,nameOf(p),num([p[@"preamp"] doubleValue])]];
            [all addObjectsFromArray:p[@"bands"]];minPre=std::min(minPre,[p[@"preamp"] doubleValue]);
        }
        if(pdf && all.count<=32) {
            NSMutableDictionary *merged=[items.firstObject mutableCopy];
            merged[@"bands"]=[all copy];merged[@"name"]=url.lastPathComponent.stringByDeletingPathExtension;
            merged[@"source"]=url.lastPathComponent;merged[@"preamp"]=@(minPre);
            merged[@"warning"]=OT(@"Объединены все страницы. Выбрано самое низкое предусиление. Сверьте все полосы и итоговый запас.");
            [choices addObject:merged];[pick addItemWithTitle:OT(@"Объединить все страницы")];
        }
        ask.accessoryView=pick;[ask addButtonWithTitle:OT(@"Проверить")];[ask addButtonWithTitle:OT(@"Отмена")];
        if([ask runModal]!=NSAlertFirstButtonReturn)return;
        index=pick.indexOfSelectedItem;
    }
    NSDictionary *p=choices[index];
    NSAlert *a=[NSAlert new];a.messageText=OT(@"Проверьте настройки");
    NSString *comparison=pdf?catalogCheck(p,catalog):@"";
    a.informativeText=comparison.length?comparison:OT(@"До подтверждения текущий звук остаётся без изменений.");
    [a addButtonWithTitle:OT(@"Применить")];[a addButtonWithTitle:OT(@"Отмена")];
    NSRect screen=(window.screen?:NSScreen.mainScreen).visibleFrame;
    CGFloat width=pdf?std::clamp(NSWidth(screen)-190,510.,800.):450.;
    CGFloat height=std::clamp(NSHeight(screen)-260,160.,370.);
    HEQPane *container=pane(nil,theme.background,6);pos(container,0,0,width,height);
    NSScrollView *sc=scroll(container);
    CGFloat leftWidth=pdf?MIN(430.,width*.55):width;
    pos(sc,0,0,leftWidth,height);
    NSTextView *review=[[NSTextView alloc]initWithFrame:NSMakeRect(0,0,leftWidth-18,height)];
    review.editable=NO;review.font=[NSFont monospacedSystemFontOfSize:11 weight:NSFontWeightRegular];
    review.textContainerInset=NSMakeSize(7,8);review.string=summary(p);
    review.autoresizingMask=NSViewWidthSizable;review.textContainer.widthTracksTextView=YES;
    review.verticallyResizable=YES;review.minSize=NSMakeSize(0,height);review.maxSize=NSMakeSize(CGFLOAT_MAX,CGFLOAT_MAX);
    review.textContainer.containerSize=NSMakeSize(leftWidth-32,CGFLOAT_MAX);
    sc.documentView=review;
    if(pdf) {
        PDFView *v=[[PDFView alloc]initWithFrame:NSMakeRect(leftWidth+6,0,width-leftWidth-6,height)];
        [container addSubview:v];v.document=[[PDFDocument alloc]initWithURL:url];
        v.autoScales=YES;v.displayMode=kPDFDisplaySinglePageContinuous;
        if(index<(NSInteger)v.document.pageCount)[v goToPage:[v.document pageAtIndex:index]];
    }
    a.accessoryView=container;
    if([a runModal]!=NSAlertFirstButtonReturn || closing)return;
    if(edited==working && deviceAtOpen==deviceUID){
        if(![self canLeaveProfile])return;
        // The output poller can be paused while either modal dialog runs.
        if([routeAtOpen isEqual:outputUID(outputID())]){
            [library deselectAll:nil];[self activate:p];return;
        }
    }
    alert(OT(@"Импорт отменён"),OT(@"Профиль или выход изменился. Проверьте выбранное устройство и повторите импорт."));
}
- (void)exportMenu:(id)sender {
    NSMenu *m=[NSMenu new];
    [m addItemWithTitle:OT(@"Профиль Overtone (.json)") action:@selector(saveJSON:) keyEquivalent:@""].target=self;
    [m addItemWithTitle:@"Equalizer APO (.txt)" action:@selector(saveText:) keyEquivalent:@""].target=self;
    [m popUpMenuPositioningItem:nil atLocation:NSMakePoint(0,NSHeight(exportBtn.bounds)) inView:exportBtn];
}
- (void)saveJSON:(id)sender {[self export:YES];}
- (void)saveText:(id)sender {[self export:NO];}
- (NSDictionary *)exportSnapshot {
    NSMutableDictionary *p=[working mutableCopy];
    p[@"version"]=@1;
    if([p[@"source"] isEqual:@"OPRA"]){
        p[@"license"]=@"https://creativecommons.org/licenses/by-sa/4.0/";
        p[@"attribution"]=@"oratory1990 via OPRA • https://github.com/opra-project/OPRA • Overtone adaptation, possibly edited";
    }
    return [p copy];
}
- (void)export:(BOOL)json {
    [window makeFirstResponder:nil];
    NSSavePanel *s=[NSSavePanel savePanel];
    s.allowedContentTypes=@[json?UTTypeJSON:UTTypePlainText];
    NSString *n=[nameOf(working) stringByReplacingOccurrencesOfString:@"/" withString:@"-"];
    s.nameFieldStringValue=[n stringByAppendingPathExtension:json?@"json":@"txt"];
    s.message=OT(@"Экспортируется заданное предусиление без дополнительного автозапаса.");
    if([s runModal]!=NSModalResponseOK)return;
    NSDictionary *p=[self exportSnapshot];
    NSError *e=nil;
    NSData *data=json?[NSJSONSerialization dataWithJSONObject:p options:NSJSONWritingPrettyPrinted|NSJSONWritingSortedKeys error:&e]:
        [HEQExportAPO(p,&e) dataUsingEncoding:NSUTF8StringEncoding];
    if(!data || ![data writeToURL:s.URL options:NSDataWritingAtomic error:&e])alert(OT(@"Ошибка экспорта"),e.localizedDescription);
}
- (void)sourcePDF:(id)sender {web(str(working[@"link"]));}
- (void)about:(id)sender {
    NSAlert *a=[NSAlert new];a.messageText=[@"Overtone  ·  " stringByAppendingString:installedVersion()];
    a.informativeText=OT(@"Параметрическая коррекция для macOS. Каталог OPRA объединяет профили наушников, подготовленные сообществом. В приложение включены настройки oratory1990 с адаптацией формата. Каталог и логотип OPRA распространяются по CC BY-SA 4.0.\n\nОбработка и распознавание PDF выполняются на Mac. Для запуска звука нужен установленный драйвер Overtone.");
    [a addButtonWithTitle:OT(@"Закрыть")];[a addButtonWithTitle:@"OPRA"];[a addButtonWithTitle:OT(@"Лицензия")];
    switch([a runModal]) {
        case NSAlertSecondButtonReturn:web(@"https://github.com/opra-project/OPRA");break;
        case NSAlertThirdButtonReturn:web(@"https://creativecommons.org/licenses/by-sa/4.0/");break;
        default: break;
    }
}
- (void)soundSettings:(id)sender {
    [NSWorkspace.sharedWorkspace openURL:[NSURL URLWithString:@"x-apple.systempreferences:com.apple.Sound-Settings.extension"]];
}
- (void)bluetoothSettings:(id)sender {
    [NSWorkspace.sharedWorkspace openURL:[NSURL URLWithString:@"x-apple.systempreferences:com.apple.BluetoothSettings"]];
}
- (NSMenu *)menuForOutputs:(NSArray<HEQOutput *> *)outputs {
    NSMenu *menu=[NSMenu new];menu.autoenablesItems=NO;
    for(BOOL wireless : {YES,NO}) {
        NSUInteger start=menu.numberOfItems;
        for(HEQOutput *out in outputs) {
            if(out.wireless!=wireless)continue;
            if((NSUInteger)menu.numberOfItems==start)
                [menu addItem:[NSMenuItem sectionHeaderWithTitle:wireless?@"Bluetooth":OT(@"Другие выходы")]];
            NSString *format=out.playable?[NSString stringWithFormat:OT(@"%.0f Гц"),out.rate]:OT(@"нужно стерео 44,1–96 кГц");
            NSMenuItem *item=[menu addItemWithTitle:[NSString stringWithFormat:@"%@   ·   %@",out.name,format]
                                              action:@selector(selectOutput:) keyEquivalent:@""];
            item.target=self;item.representedObject=out.uid;
            item.state=[(session?deviceUID:output.uid) isEqual:out.uid]?NSControlStateValueOn:NSControlStateValueOff;
            item.enabled=out.playable && !item.state;
            item.toolTip=out.details;
        }
    }
    if(!menu.numberOfItems)[menu addItem:[NSMenuItem sectionHeaderWithTitle:OT(@"Нет доступных выходов")]];
    [menu addItem:NSMenuItem.separatorItem];
    if(output.wireless && [output.uid isEqual:deviceUID]) {
        if(session) {
            NSMenuItem *restart=[menu addItemWithTitle:OT(@"Перезапустить звук в наушниках…")
                                                action:@selector(restartHeadphones:) keyEquivalent:@""];
            restart.enabled=[self canRestartHeadphones:session];
            restart.representedObject=session;restart.target=self;
            restart.toolTip=OT(@"Если шкала движется, а в наушниках тишина, выключите и снова включите EQ этой командой.");
        }
        BOOL enabled=[automaticHeadphones containsObject:deviceUID];
        BOOL used=enabled || [[preferences arrayForKey:@"usedOutputs"] containsObject:deviceUID];
        NSMenuItem *automatic=[menu addItemWithTitle:OT(@"Включать EQ при выборе этих наушников")
                                              action:@selector(toggleAutomatic:) keyEquivalent:@""];
        automatic.state=enabled;automatic.enabled=used;
        automatic.representedObject=deviceUID;automatic.target=self;
        automatic.toolTip=used?OT(@"Пока Overtone открыт, EQ включится при следующем выборе этих наушников в macOS.")
                              :OT(@"Сначала включите EQ вручную на этих наушниках.");
        [menu addItem:NSMenuItem.separatorItem];
    }
    [menu addItemWithTitle:OT(@"Настройки Bluetooth…") action:@selector(bluetoothSettings:) keyEquivalent:@""].target=self;
    [menu addItemWithTitle:OT(@"Настройки звука…") action:@selector(soundSettings:) keyEquivalent:@""].target=self;
    return menu;
}
- (BOOL)canRestartHeadphones:(HEQSession *)owner {
    return session && owner==session && ready && !closing && !stopping && !requestedUID &&
        !changedOutput && output.wireless && output.playable && [output.uid isEqual:deviceUID];
}
- (void)restartHeadphones:(NSMenuItem *)item {
    HEQSession *owner=item.representedObject;
    if(![self canRestartHeadphones:owner])return;
    [window makeFirstResponder:nil];
    NSString *uid=deviceUID;
    if(!approve(OT(@"Перезапустить звук в наушниках?"),
        OT(@"Поставьте музыку на паузу. На время перезапуска звук пойдёт в наушники напрямую. Без коррекции он может стать громче."),
        OT(@"Перезапустить")))return;
    // Both the menu and the confirmation run a nested event loop.
    if(![self canRestartHeadphones:owner] || ![uid isEqual:deviceUID])return;
    HEQOutput *current=[HEQOutput device:heq::audio::find(uid.UTF8String)];
    if(!current.wireless || !current.playable || ![current.uid isEqual:uid] || !isOvertone(outputUID(outputID()))) {
        alert(OT(@"Выход изменился"),OT(@"Проверьте подключение наушников и выбранный выход."));return;
    }
    restartUID=uid;
    [self togglePower:nil];
}
- (void)toggleAutomatic:(NSMenuItem *)item {
    NSString *uid=item.representedObject;
    if(!item.enabled || !output.wireless || ![deviceUID isEqual:uid])return;
    if([automaticHeadphones containsObject:uid]) {
        [automaticHeadphones removeObject:uid];
        resumeUID=nil;
    } else [automaticHeadphones addObject:uid];
    [preferences setObject:automaticHeadphones.allObjects forKey:@"automaticHeadphones"];
    [self hint];
}
- (void)outputMenu:(id)sender {
    if(!route.enabled)return;
    [self loadDevice];
    NSMenu *menu=[self menuForOutputs:physicalOutputs()];
    [menu popUpMenuPositioningItem:nil atLocation:NSMakePoint(0,NSMaxY(route.frame)+2) inView:main];
}
- (void)selectOutput:(NSMenuItem *)item {
    if(!route.enabled || closing)return;
    [window makeFirstResponder:nil];
    NSString *uid=item.representedObject;
    HEQSession *owner=session;
    NSString *source=session?@(heq::audio::testUID):output.uid;
    if(outputChange(source)==OutputChange::confirm && !approve([NSString stringWithFormat:OT(@"Сменить выход на «%@»?"),item.title.length ? item.title : uid],
        OT(@"Сначала поставьте музыку на паузу и уменьшите громкость нового устройства. До перезапуска EQ звук пойдёт напрямую, даже если в Overtone он выключен."),
        OT(@"Сменить выход")))return;
    if(closing || owner!=session || changedOutput || !route.enabled || !chooseOutput(uid,source)) {
        alert(OT(@"Выход недоступен"),OT(@"Проверьте подключение и стереорежим устройства, затем выберите его ещё раз."));return;
    }
    // Core Audio applies the change asynchronously. Only restart the live
    // session if Player confirms a switch and macOS chose the requested UID.
    resumeUID=nil;requestedUID=uid;
    [self syncSession];
    [self performSelector:@selector(checkSelection:) withObject:uid afterDelay:0.15];
}
- (void)checkSelection:(NSString *)uid {
    if(requestedUID!=uid || closing)return;
    if(!session && [outputUID(outputID()) isEqual:uid]){
        requestedUID=nil;[self loadDevice];[self syncSession];return;
    }
    [self performSelector:@selector(expireSelection:) withObject:uid afterDelay:2.85];
}
- (void)expireSelection:(NSString *)uid {
    if(requestedUID!=uid || closing)return;
    requestedUID=nil;
    [self loadDevice];[self syncSession];
    if(![deviceUID isEqual:uid])alert(OT(@"Не удалось сменить выход"),OT(@"Проверьте выбранное устройство в настройках звука."));
}
- (void)followDevice:(id)sender {
    autoFollow=!autoFollow;follow.state=autoFollow;[preferences setBool:autoFollow forKey:@"follow"];
}
- (void)syncVolumeLabel {
    NSString *value=volume.enabled?[NSString stringWithFormat:@"%.0f%%",100*volume.doubleValue]:@"—";
    eqLevel.stringValue=isMuted?OT(@"Без звука"):[@"EQ " stringByAppendingString:value];
    eqLevel.textColor=isMuted?rgb(theme.warning):muted();
    NSString *hint=volume.enabled?[NSString stringWithFormat:OT(@"Громкость Overtone %@"),value]:OT(@"Громкость Overtone недоступна");
    if(volume.enabled)hint=[hint stringByAppendingString:session.volumeLinked?OT(@" · Связана с устройством"):OT(@" · Только в Overtone")];
    volume.toolTip=eqLevel.toolTip=isMuted?[OT(@"Звук отключён. ") stringByAppendingString:hint]:hint;
}
- (void)syncVolumeFromPoll:(BOOL)poll {
    Float32 scalar=0;UInt32 flag=0;
    auto d=(ready && !stopping && !requestedUID && !testing)?outputID():0;
    BOOL available=virtualControl(d,kAudioDevicePropertyVolumeScalar,scalar) && std::isfinite(scalar) && scalar>=0 && scalar<=1;
    BOOL canMute=virtualControl(d,kAudioDevicePropertyMute,flag);
    BOOL mutedNow=canMute && flag!=0;
    // Keep polling the actual controls. Leave AppKit alone when unchanged.
    if(poll && available==volume.enabled && canMute==mute.enabled && mutedNow==isMuted &&
       (!available || volume.floatValue==scalar))return;
    volume.enabled=available;
    mute.enabled=canMute;
    isMuted=mutedNow;
    volume.doubleValue=volume.enabled?scalar:0.;
    mute.toolTip=isMuted?OT(@"Вернуть звук Overtone"):OT(@"Отключить звук Overtone");
    mute.image=[NSImage imageWithSystemSymbolName:isMuted?@"speaker.slash.fill":@"speaker.wave.2" accessibilityDescription:mute.toolTip];
    mute.contentTintColor=isMuted?rgb(theme.warning):muted();
    [self syncVolumeLabel];
}
- (void)syncVolume {[self syncVolumeFromPoll:NO];}
- (void)changeVolume:(id)sender {
    Float32 scalar=volume.floatValue;
    if(!volume.enabled || !ready || stopping || requestedUID || !virtualControl(outputID(),kAudioDevicePropertyVolumeScalar,scalar,true)){
        NSBeep();[self syncVolume];return;
    }
    [self syncVolumeLabel];
}
- (void)muteOutput:(id)sender {
    UInt32 flag=isMuted?0:1;
    if(!mute.enabled || !ready || stopping || requestedUID || !virtualControl(outputID(),kAudioDevicePropertyMute,flag,true))NSBeep();
    [self syncVolume];
}
- (void)syncSession {
    [self checkProfileStudio];
    if(diagnosticsPanel.owner && ![self canRestartHeadphones:diagnosticsPanel.owner])[diagnosticsPanel invalidateRestart];
    [self syncVolume];
    power.title=session?(stopping?OT(@"Выход…"):OT(@"Остановить")):isOvertone(output.uid)?OT(@"Выход…"):OT(@"Включить");
    power.enabled=!stopping && (session || !requestedUID);
    route.enabled=device.enabled=!stopping && !requestedUID && (!session || ready || waiting!=Waiting::none);
    [self syncRoute];
    power.bezelColor=session?rgb(theme.stop):rgb(theme.start);
    bypass.title=swapping?OT(@"Вернуть"):OT(@"Обход");
    bypass.enabled=session && ready && !stopping && !requestedUID;
    test.enabled=bypass.enabled;
    [self syncStatus:ready && !stopping && !requestedUID && [output headphonesSilenced]];
    if(!ready){level.frame=NSZeroRect;meter.toolTip=OT(@"Выходной уровень");}
}
- (void)syncStatus:(BOOL)silenced {
    headphonesSilent=silenced;
    state.stringValue=stopping?OT(@"Возврат звука…"):!session?OT(@"Редактор"):!ready?OT(@"Запуск…"):swapping?OT(@"Обход фильтров"):OT(@"EQ работает");
    if(!session && isOvertone(output.uid))state.stringValue=OT(@"Нужен выход");
    if(headphonesSilent)state.stringValue=OT(@"Звук отключён");
    if(restartUID)state.stringValue=OT(@"Перезапуск…");
    if(!stopping){
        if(waiting==Waiting::device)state.stringValue=OT(@"Жду наушники");
        if(waiting==Waiting::stereo)state.stringValue=OT(@"Жду стерео");
        if(!session && output.wireless && !output.playable)state.stringValue=OT(@"Нет стерео");
        if(requestedUID)state.stringValue=OT(@"Смена выхода…");
    }
    state.textColor=headphonesSilent?rgb(theme.warning):ready&&!swapping?accent():muted();
    state.toolTip=ready && output.wireless?OT(@"Если шкала движется, а звука нет, нажмите ⌘D → «Перезапустить звук в наушниках…»."):nil;
    [self updateStatusButton];
    [self hint];
}
- (void)showOutput:(HEQOutput *)out {
    output=out;
    // Only reorder an unfiltered catalog. Never select a profile, change the
    // user's query or replace the working copy as a result of recognition.
    NSMutableArray *proposals=[NSMutableArray new];
    if(out.playable && out.uid.length && out.name.length && !isOvertone(out.uid)){
        for(auto i:heq::suggest::headphones(deviceIndex,libraryText(out.name,true)))
            [proposals addObject:catalog[i]];
    }
    if(![suggestions isEqual:proposals]){
        suggestions=[proposals copy];
        if(!scope.selectedSegment && libraryText(search.stringValue).joined.empty())[self filterLibrary:nil];
    }
    route.image=[NSImage imageWithSystemSymbolName:out.wireless?@"headphones":@"speaker.wave.2.fill"
                            accessibilityDescription:nil];
}
- (void)syncRoute {
    NSString *text=output.name.length?output.name:OT(@"Автономный редактор");
    if(isOvertone(output.uid))text=OT(@"Выберите выход");
    if(session && ready && !stopping && !requestedUID && output.name.length && !isOvertone(output.uid)){
        text=[@"Overtone → " stringByAppendingString:text];
        route.title=text;
    } else route.title=output.wireless?[text stringByAppendingString:@"  ·  Bluetooth"]:text;
    route.toolTip=output.name.length?[NSString stringWithFormat:OT(@"%@  ·  %@\nВыбрать выход  ⌘D"),text,output.details]:OT(@"Выбрать выход  ⌘D");
}
- (BOOL)loadDevice {
    if(session || closing)return NO;
    return [self applyOutput:[HEQOutput device:outputID()]];
}
- (BOOL)applyOutput:(HEQOutput *)out {
    BOOL changed=output.deviceID!=out.deviceID || ![output.uid isEqual:out.uid] || ![output.name isEqual:out.name] ||
        output.playable!=out.playable || output.rate!=out.rate || output.wireless!=out.wireless;
    if(changed){[self showOutput:out];[self syncSession];}
    // Core Audio can briefly lose the default UID on wake. Keep the current
    // profile and undo history until we see a different device. Only a cold
    // launch with no output should open the offline workspace.
    if((isOvertone(out.uid) || !out.uid.length) && deviceUID){resumeUID=nil;return NO;}
    NSString *next=out.uid.length && !isOvertone(out.uid)?out.uid:@"offline";
    if([deviceUID isEqual:next])return NO;
    [window makeFirstResponder:nil];
    BOOL initial=!deviceUID;
    [self rememberVersion:working];[self persist];deviceUID=next;
    NSDictionary *saved=devices[next];
    BOOL known=[saved isKindOfClass:NSDictionary.class] && validProfile(saved[@"working"]) && validProfile(saved[@"base"]);
    resumeUID=!initial && known && out.wireless && [automaticHeadphones containsObject:next]?next:nil;
    [library deselectAll:nil];
    loadingDifferentDevice=YES;
    [self loadProfile:known?saved[@"base"]:flat() workingCopy:known?saved[@"working"]:nil];
    loadingDifferentDevice=NO;
    return known && ![next isEqual:@"offline"] &&
        [[preferences arrayForKey:@"usedOutputs"] containsObject:next];
}
// The UI hint follows the first configuration. Old Players ignore it.
// Route, volume and Bluetooth checks keep their normal cadence.
- (BOOL)meterVisible {
    return window.visible && !window.miniaturized && (window.occlusionState & NSWindowOcclusionStateVisible);
}
- (void)syncMeterVisibility {
    if(!ready || !session || stopping || closing || changedOutput)return;
    BOOL visible=[self meterVisible];
    if(session.meterHidden==!visible)return;
    session.meterHidden=!visible;
    [session send:[(visible?@"meter 1\n":@"meter 0\n") dataUsingEncoding:NSUTF8StringEncoding]];
}
- (void)windowDidChangeOcclusionState:(NSNotification *)event {
    if(event.object!=window || !session || closing)return;
    [self syncMeterVisibility];
    if([self meterVisible])[self syncVolume];
}
// A new system default must survive two observations in stereo. Consume
// the request once: an explicit stop or a failed launch cannot re-arm it.
- (void)pollOutput {
    if(closing)return;
    if(session){
        [self syncMeterVisibility];
        if([self meterVisible])[self syncVolumeFromPoll:YES];
        BOOL silenced=ready && !stopping && !requestedUID && [output headphonesSilenced];
        if(silenced!=headphonesSilent)[self syncStatus:silenced];
        return;
    }
    HEQOutput *previous=output;
    [self loadDevice];
    if(!requestedUID && resumeUID && [previous.uid isEqual:resumeUID] && previous.playable &&
       [output.uid isEqual:resumeUID] && output.playable && output.wireless && output.rate==previous.rate)
        [self startSessionFor:resumeUID];
}
- (void)toggleBypass:(id)sender {
    if(!bypass.enabled)return;
    swapping=!swapping;[self syncSession];[self refresh];
}
- (void)playTest:(id)sender {
    if(test.enabled)[session send:[@"test\n" dataUsingEncoding:NSUTF8StringEncoding]];
}
- (void)handle:(NSString *)event {
    if(!session || stopping || closing || changedOutput)return;
    using overtone::diagnostics::Event;
    if([event isEqual:@"VOLUME LINKED"] || [event isEqual:@"VOLUME SOFTWARE"]){
        diagnosticHistory.volumeKnown=true;
        session.volumeLinked=[event isEqual:@"VOLUME LINKED"];
        if(ready)[self syncSession];
        return;
    }
    if([event isEqual:@"WAIT DEVICE"] || [event isEqual:@"WAIT STEREO"]){
        waiting=[event isEqual:@"WAIT DEVICE"]?Waiting::device:Waiting::stereo;
        diagnosticHistory.record(waiting==Waiting::device?Event::waitDevice:Event::waitStereo);
        session.volumeLinked=NO;
        ready=NO;[self syncSession];return;
    }
    if([event isEqual:@"READY"]){
        diagnosticHistory.record(Event::ready);
        if(waiting!=Waiting::none && !testing){
            HEQOutput *restored=[HEQOutput device:heq::audio::find(deviceUID.UTF8String)];
            if([restored.uid isEqual:deviceUID])[self showOutput:restored];
        }
        waiting=Waiting::none;ready=YES;[self syncSession];
        [self syncMeterVisibility];
        if(testing)return;
        // Remember only the names of outputs on which this user ran EQ.
        if(deviceUID.length && output.name.length && [deviceUID isEqual:output.uid]){
            NSMutableDictionary *names=[[preferences dictionaryForKey:@"deviceLabels"] mutableCopy]?:[NSMutableDictionary new];
            names[deviceUID]=@{@"name":output.name,@"wireless":@(output.wireless)};
            [preferences setObject:names forKey:@"deviceLabels"];
        }
        NSArray *used=[preferences arrayForKey:@"usedOutputs"]?:@[];
        if(deviceUID.length && ![used containsObject:deviceUID])
            [preferences setObject:[used arrayByAddingObject:deviceUID] forKey:@"usedOutputs"];
        return;
    }
    if([event isEqual:@"STOP"]){
        diagnosticHistory.record(Event::switched);[diagnosticsPanel invalidateRestart];
        changedOutput=YES;[self checkProfileStudio];return;
    }
    double peak=0;unsigned blocks=0,gaps=0,drops=0;
    if(std::sscanf(event.UTF8String,"METER %lf %u %u %u",&peak,&blocks,&gaps,&drops)==4) {
        if(ready && !requestedUID)diagnosticHistory.meter(blocks,gaps,drops);
        if(![self meterVisible])return;
        double db=20*std::log10(std::max(peak,0.00001));
        [CATransaction begin];[CATransaction setDisableActions:YES];
        levelPeaking=peak>.97;
        level.layer.backgroundColor=levelPeaking?rgb(theme.peak).CGColor:accent().CGColor;
        pos(level,0,0,NSWidth(meter.bounds)*std::clamp((db+60)/60,0.,1.),6);
        [CATransaction commit];
        meter.toolTip=[NSString stringWithFormat:OT(@"Пик %.1f дБ · %u блоков · %u пауз · %u потерь"),db,blocks,gaps,drops];
    }
}
- (void)ended:(int)code text:(NSString *)error {
    diagnosticHistory.ended(code);
    BOOL switched=changedOutput && !stopping && code==0;
    NSString *restart=restartUID;
    BOOL bypassed=swapping;
    restartUID=nil;
    BOOL wasWireless=output.wireless;
    NSString *interrupted=waiting!=Waiting::none?deviceUID:nil;
    NSString *target=requestedUID;
    requestedUID=nil;waiting=Waiting::none;
    BOOL userStop=stopping;
    session=nil;stopping=ready=changedOutput=swapping=NO;
    [self syncSession];
    BOOL failedRecovery=code==7 || (code!=1 && isOvertone(outputUID(outputID())));
    if(failedRecovery) {
        if(approve(OT(@"Проверьте выход звука"),OT(@"Поставьте музыку на паузу. Не удалось подтвердить выход и громкость. Проверьте уровень и выберите наушники или динамики в «Системных настройках → Звук → Выход»."),OT(@"Открыть настройки")))
            [self soundSettings:nil];
    }
    if(closing){[NSApp replyToApplicationShouldTerminate:YES];return;}
    BOOL known=[self loadDevice];
    if(!switched || failedRecovery || (target && ![target isEqual:deviceUID]))resumeUID=nil;
    else if(output.wireless && [output.uid isEqual:deviceUID] && [interrupted isEqual:deviceUID] && [automaticHeadphones containsObject:deviceUID])
        resumeUID=deviceUID;
    if(failedRecovery)return;
    if(restart) {
        // Consume this explicit request once. Never follow a different pair
        // or speakers if macOS changed the route while Player was exiting.
        if(code==0 && output.wireless && output.playable && [restart isEqual:deviceUID])
            [self startSessionFor:restart bypassed:bypassed];
        else alert(OT(@"Перезапуск отменён"),OT(@"Проверьте, что в настройках звука выбраны те же наушники, и включите EQ."));
        return;
    }
    if(code!=0 && !userStop){
        [window makeKeyAndOrderFront:nil];
        // Player is also a standalone command and may be from an earlier
        // installation. Localize by its stable exit code, without parsing logs.
        if(code>=1 && code<=10 && [error containsString:@"ERROR "]){
            NSArray *reason=@[
                OT(@"Закройте второй экземпляр Overtone и проверьте доступ к журналу выхода."),
                OT(@"Не найден стереодрайвер Overtone 48 кГц. Проверьте установку."),
                OT(@"Нет связи с драйвером Overtone. Закройте другие копии Overtone и проверьте службу Bridge и соответствие версий через bash check.sh."),
                OT(@"Не удалось запустить выбранный физический выход."),
                OT(@"Не удалось сохранить выход или переключить его на Overtone."),
                OT(@"Изменился формат или потеряна связь с аудиоустройством."),
                OT(@"Выберите физический выход в Системных настройках → Звук."),
                OT(@"Выберите физический стереовыход с частотой 44,1–96 кГц."),
                OT(@"Не получены корректные параметры эквалайзера."),
                OT(@"Выход сменился при запуске. Проверьте профиль и включите EQ ещё раз.")
            ];
            error=reason[code-1];
        }
        alert(OT(@"Не удалось продолжить обработку"),error.length?error:OT(@"Проверьте, что после установки вы перезагрузили Mac."));
    } else if(switched && output.playable) {
        // macOS can pick the speakers itself when a headset disconnects.
        // Never auto-follow from Bluetooth to speakers, even if previously used.
        BOOL followKnown=autoFollow && known && (!wasWireless || output.wireless);
        if(target?[target isEqual:deviceUID]:followKnown)[self startSessionFor:deviceUID];
    }
}
- (void)startSessionFor:(NSString *)expected {
    [self startSessionFor:expected bypassed:NO];
}
- (void)startSessionFor:(NSString *)expected bypassed:(BOOL)bypassed {
    [self startSessionFor:expected bypassed:bypassed failure:nullptr];
}
// An IPC caller needs a synchronous error, never a modal alert on its queue.
- (void)startSessionFor:(NSString *)expected bypassed:(BOOL)bypassed failure:(NSString **)failure {
    if(session || closing)return;
    // Existing auto-start choices predate hardware volume control. A manual
    // launch must explain the change before those choices take effect again.
    if(!volumeExplained){resumeUID=nil;[self hint];return;}
    [self loadDevice];
    if(expected && (![expected isEqual:deviceUID] || ![expected isEqual:output.uid]))return;
    resumeUID=nil;
    if(![NSFileManager.defaultManager fileExistsAtPath:@"/Library/Audio/Plug-Ins/HAL/HALEQ.driver/Contents/Info.plist"]){
        if(failure){*failure=OT(@"Драйвер Overtone не установлен.");return;}
        alert(OT(@"Драйвер не установлен"),OT(@"Для системной коррекции установите пакет Overtone из GitHub Releases и перезагрузите Mac. Профили и график доступны без драйвера."));return;
    }
    if(output.wireless && !output.playable) {
        if(failure){*failure=OT(@"Наушники не в стереорежиме.");return;}
        if(approve(OT(@"Наушники не в стереорежиме"),OT(@"Для EQ нужен стереовыход 44,1–96 кГц. Завершите звонок или выберите микрофон Mac в настройках приложения для звонков. Затем включите EQ ещё раз."),OT(@"Открыть настройки")))
            [self soundSettings:nil];
        return;
    }
    if(!output.uid.length || ![deviceUID isEqual:output.uid] || [deviceUID isEqual:@"offline"] || isOvertone(output.uid)){
        if(failure){*failure=OT(@"Выберите физический стереовыход.");return;}
        alert(OT(@"Сначала выберите динамики или наушники"),OT(@"В настройках звука выберите физический выход. Overtone переключит его автоматически."));return;
    }
    swapping=bypassed;[self refresh];[self persist];
    __weak HEQStudio *weak=self;
    session=[HEQSession new];
    diagnosticHistory.record(overtone::diagnostics::Event::start);
    session.event=^(NSString *line){[weak handle:line];};
    session.ended=^(int code,NSString *text){[weak ended:code text:text];};
    NSError *e=nil;
    if(![session start:outgoing output:deviceUID error:&e]){
        diagnosticHistory.record(overtone::diagnostics::Event::launchFailed);
        session=nil;
        if(failure)*failure=e.localizedDescription;
        else alert(OT(@"Не удалось запустить плеер"),e.localizedDescription);
    }
    [self syncSession];
}
- (BOOL)confirmStopForQuit:(BOOL)quitting {
    if(confirmingStop)return NO;
    if(![self needsPauseWarning])return YES;
    HEQSession *owner=session;
    confirmingStop=YES;
    BOOL confirmed=!testing && approve(quitting?OT(@"Завершить Overtone?"):OT(@"Остановить эквалайзер?"),
        OT(@"Сначала поставьте музыку на паузу. Overtone регулирует звук только программно. При прямом выводе устройство может зазвучать громче, даже если сейчас звук отключён."),
        quitting?OT(@"Завершить"):OT(@"Остановить"));
    confirmingStop=NO;
    // The route or running Player can change while the dialog is open.
    return confirmed && owner==session && !changedOutput;
}
- (void)stopSession {
    if(stopping)return;
    using overtone::diagnostics::Event;
    diagnosticHistory.record(restartUID?Event::restart:Event::stopping);
    // Only the software-volume or explicit restart prompt authorized
    // a direct handoff. An ordinary quit must still verify the final level.
    BOOL paused=[self needsPauseWarning] || restartUID!=nil;
    stopping=YES;requestedUID=nil;waiting=Waiting::none;
    [self syncSession];[session stopAfterPause:paused];
}
- (void)togglePower:(id)sender {
    if(stopping || closing)return;
    [window makeFirstResponder:nil];
    if(session){
        if([self confirmStopForQuit:NO])[self stopSession];
        return;
    }
    if(requestedUID)return;
    if(isOvertone(output.uid)){
        if(approve(OT(@"Выберите выход звука"),OT(@"Если Overtone уже работает в другом окне, остановите его там. Иначе поставьте музыку на паузу, проверьте громкость и выберите наушники или динамики."),OT(@"Открыть настройки")))
            [self soundSettings:nil];
        return;
    }
    if(!volumeExplained) {
        if(!approve(OT(@"Включить системный эквалайзер?"),
            OT(@"Сначала уменьшите громкость. Если устройство поддерживает управление громкостью, Overtone свяжет с ним системный ползунок. Выбранная громкость сохранится после остановки EQ.\n\nНа остальных устройствах громкость меняется только в Overtone. Перед остановкой появится напоминание поставить музыку на паузу.\n\nЕсли закрыть окно, EQ продолжит работать. Для выхода нажмите «Остановить» или ⌘Q."),
            OT(@"Включить")))return;
        volumeExplained=YES;
        [preferences setBool:YES forKey:@"explainedLinkedVolume"];
    }
    [self startSessionFor:nil];
}
- (void)applicationDidFinishLaunching:(NSNotification *)n {
    if(!testing)preferences=NSUserDefaults.standardUserDefaults;
    volumeExplained=[preferences boolForKey:@"explainedLinkedVolume"];
    favorites=[NSMutableArray new];back=[NSMutableArray new];forward=[NSMutableArray new];rows=[NSMutableArray new];
    base=working=flat();selected=-1;
    for(id p in [preferences arrayForKey:@"favorites"])if(validProfile(p))[favorites addObject:p];
    devices=[[preferences dictionaryForKey:@"devices"] mutableCopy]?:[NSMutableDictionary new];
    automaticHeadphones=[NSMutableSet setWithArray:[preferences stringArrayForKey:@"automaticHeadphones"]?:@[]];
    NSData *data=[NSData dataWithContentsOfURL:[NSBundle.mainBundle URLForResource:@"Catalog" withExtension:@"json"]];
    id items=data?[NSJSONSerialization JSONObjectWithData:data options:0 error:nullptr]:nil;
    NSMutableArray *list=[NSMutableArray arrayWithObjects:flat(),example(),nil];
    if([items isKindOfClass:NSArray.class])for(id p in items)if(validProfile(p))[list addObject:p];
    catalog=list;suggestions=@[];
    catalogIndex=libraryIndex(catalog);
    deviceIndex.reserve(catalog.count);
    for(NSDictionary *p in catalog)deviceIndex.push_back({libraryText(nameOf(p),true),heq::search::Text(u"")});
    favoritesIndex=libraryIndex(favorites);
    [self loadThemes];
    [self menu];[self buildWindow];[self filterLibrary:nil];
    BOOL firstLaunch=!testing && !devices.count && !favorites.count && ![preferences boolForKey:@"seenQuickStart"];
    if(!testing)[self loadDevice];
    [self refresh];[self syncSession];
    if(testing)return;
    if([preferences boolForKey:@"showMenuBarIcon"])[self setStatusItemVisible:YES];
    // Never turn a launch argument into persistent permission to control audio.
    NSDictionary *stored=[preferences persistentDomainForName:NSBundle.mainBundle.bundleIdentifier];
    if([stored[@"hotkeys"] isEqual:@YES])[self configureShortcuts:YES];
    if([stored[@"enableCLI"] isEqual:@YES])[self setCLIEnabled:YES];
    [self reopen:nil];
    __weak HEQStudio *weak=self;
    poller=[NSTimer scheduledTimerWithTimeInterval:1.0 repeats:YES block:^(NSTimer *){
        [weak pollOutput];
    }];
    if(pendingURL){[self importURL:pendingURL];pendingURL=nil;}
    else if(firstLaunch)[self quickStart:nil];
}
#include "StatusItem.h"
#include "AgentServer.h"
#include "AgentAudio.h"
#include "DiagnosticsActions.h"
#include "AgentCommands.h"

- (BOOL)smokeEditorNavigation {
    if(!testing || session || preferences || favorites.count || ![working isEqual:base])return NO;
    NSData *before=outgoing;
    NSMenu *edit=[NSApp.mainMenu itemWithTitle:OT(@"Правка")].submenu;
    NSMenuItem *find=[edit itemWithTitle:OT(@"Найти профиль")];
    if(![find.keyEquivalent isEqual:@"f"] || find.target!=self || find.action!=@selector(findProfile:) ||
       ![NSApp sendAction:find.action to:find.target from:find] ||
       (window.firstResponder!=search && window.firstResponder!=search.currentEditor))return NO;
    [window makeFirstResponder:nil];
    scope.selectedSegment=1;search.stringValue=@"";[self filterLibrary:nil];
    if(noResults.hidden || ![searchHelp.stringValue containsString:@"⌘S"])return NO;
    scope.selectedSegment=0;search.stringValue=@"9999999999999";[self filterLibrary:nil];
    if(noResults.hidden || matches.count || ![self control:search textView:[NSTextView new] doCommandBySelector:@selector(cancelOperation:)] ||
       !noResults.hidden || !matches.count || search.stringValue.length || outgoing!=before)return NO;
    HEQOutput *demo=[HEQOutput new];
    demo.uid=@"synthetic";demo.name=@"WH-1000XM5";demo.rate=44100;demo.wireless=demo.playable=YES;
    [self showOutput:demo];[self syncSession];
    search.stringValue=@"WH-1000XM5";[self filterLibrary:nil];
    if(![nameOf(matches.firstObject) isEqual:@"Sony WH-1000XM5"] || outgoing!=before ||
       ![self control:search textView:[NSTextView new] doCommandBySelector:@selector(insertNewline:)] ||
       ![base isEqual:matches.firstObject] || rows.count!=10 || session)return NO;
    before=outgoing;
    for(NSString *query in @[@"  ",@"-"]){
        search.stringValue=query;[self filterLibrary:nil];
        if(![self control:search textView:[NSTextView new] doCommandBySelector:@selector(insertNewline:)] ||
           library.selectedRow>=0 || before!=outgoing)return NO;
    }
    search.stringValue=@"";[self filterLibrary:nil];
    [root layoutSubtreeIfNeeded];
    const auto first=config(working).bands[0];
    auto click=[&](NSEventType type){
        NSPoint p=[graph convertPoint:NSMakePoint([graph x:first.hz],[graph y:first.db]) toView:nil];
        return [NSEvent mouseEventWithType:type location:p modifierFlags:0 timestamp:0
            windowNumber:window.windowNumber context:nil eventNumber:1 clickCount:1 pressure:1];
    };
    [graph mouseDown:click(NSEventTypeLeftMouseDown)];
    [graph mouseUp:click(NSEventTypeLeftMouseUp)];
    if(![axis.stringValue containsString:@"105"] || ![axis.stringValue containsString:@"Q"] ||
       working!=base || back.count || outgoing!=before || reset.enabled || graph.draggingBand)return NO;
    [root layoutSubtreeIfNeeded];
    if(NSIntersectsRect(axis.frame,meter.frame) || NSIntersectsRect(route.frame,state.frame))return NO;
    if(getenv("OVERTONE_UI_SNAPSHOTS")){
        auto image=[root bitmapImageRepForCachingDisplayInRect:root.bounds];
        if(!image)return NO;
        [root cacheDisplayInRect:root.bounds toBitmapImageRep:image];
        if(![[image representationUsingType:NSBitmapImageFileTypePNG properties:@{}]
                 writeToFile:@"build/Editor.png" atomically:YES])return NO;
    }
    [self showOutput:nil];[self syncSession];[self activate:flat()];
    puts("PASS editor keyboard search, empty states, band selection without profile or audio changes.");
    return YES;
}
- (int)smokeTest {
    // Exercise the packaged resources and the real view objects without a
    // player, a timer, route selection, preference writes or visible windows.
    testing=YES;
    [self applicationDidFinishLaunching:[NSNotification notificationWithName:NSApplicationDidFinishLaunchingNotification object:NSApp]];
    if(catalog.count<1344 || !logo.image || !outgoing.length || session)return 1;
    NSArray *versions=@[@{@"tag_name":@"v1.0.0-rc.2",@"prerelease":@YES,@"draft":@NO},
                        @{@"tag_name":@"v0.9.0",@"prerelease":@NO,@"draft":@NO},
                        @{@"tag_name":@"v9.0.0",@"prerelease":@NO,@"draft":@YES}];
    if(![latestRelease(versions,@"1.0.0-beta.5") isEqual:@"v1.0.0-rc.2"] ||
       ![latestRelease(versions,@"0.8.0") isEqual:@"v0.9.0"] || latestRelease(@[],@"1.0.0"))return 101;
    NSUInteger approximations=0;
    for(NSDictionary *p in catalog){
        if(![p[@"source"] isEqual:@"OPRA"] || !str(p[@"warning"]).length)continue;
        if(![displayWarning(p) containsString:OT(@"дБ")])return 112;
        approximations++;
    }
    if(approximations!=5 || ![displayWarning(@{@"warning":@"My note"}) isEqual:@"My note"])return 113;
    if(![self smokeWelcome])return 110;
    if(![self smokeVersions])return 109;
    if(![self smokeProfileStudio])return 108;
    if(![self smokeAgentCommands])return 50;
    BOOL ipcOK=[self smokeIPC];
    if(![self smokeDiagnostics])return 106;
    if(!smokeShortcuts())return 107;
    if(![self smokeEditorNavigation])return 114;
    search.stringValue=@"HD600";[self filterLibrary:nil];
    if(matches.count!=4)return 2;
    NSArray *exact=matches;
    search.stringValue=@"HD-600 sennhieser";[self filterLibrary:nil];
    if(![matches isEqual:exact] || ![working isEqual:flat()])return 18;
    search.stringValue=@"XM4 SONY WH";[self filterLibrary:nil];
    if(matches.count!=2 || ![nameOf(matches.firstObject) isEqual:@"Sony WH-1000XM4"])return 19;
    search.stringValue=@"Erlkonig";[self filterLibrary:nil];
    if(![nameOf(matches.firstObject) isEqual:@"Vision Ears Erlkönig"])return 20;
    scope.selectedSegment=1;
    favorites=[NSMutableArray arrayWithObjects:flat(),example(),nil];
    favoritesIndex=libraryIndex(favorites);
    search.stringValue=OT(@"ЧАСТОТ высоикх");[self filterLibrary:nil];
    if(matches.count!=1 || matches.firstObject!=favorites.lastObject)return 26;
    search.stringValue=@"";[self filterLibrary:nil];
    if(![matches isEqual:favorites])return 27;
    scope.selectedSegment=0;
    search.stringValue=@"HD600";[self filterLibrary:nil];
    [self activate:matches.firstObject];
    if(rows.count!=[working[@"bands"] count] || !rows.count)return 3;
    [self undo:nil];
    if(![working isEqual:exact.firstObject] || undo.enabled || redo.enabled || reset.enabled || !changes.hidden)return 21;
    [self change:@"preamp" value:@(-7) continuous:NO];
    auto diff=profileChanges(base,working);
    if(diff.count!=1 || ![self changesTable:diff] || !reset.enabled || changes.hidden)return 22;
    if(![self smokeTestThemes])return 57;
    puts("PASS Settings keyboard, theme preview, search, cancel, View and CLI sync, unchanged EQ and history.");
    // A catalog suggestion must never become an edit or a routing action.
    NSDictionary *beforeMatch=working;
    NSData *beforeSound=outgoing;
    NSUInteger history=back.count;
    HEQOutput *sony=[HEQOutput new];sony.uid=@"demo-output";sony.name=@"wH-1000 xM5";
    sony.playable=sony.wireless=YES;
    [self showOutput:sony];
    if(![matches isEqual:exact] || pinnedProfiles || suggestions.count!=1)return 84;
    search.stringValue=@"";[self filterLibrary:nil];
    if(pinnedProfiles!=1 || matches.count!=catalog.count || library.selectedRow>=0 ||
       ![nameOf(matches.firstObject) isEqual:@"Sony WH-1000XM5"] ||
       ![[self agentState][@"suggestions"][0][@"id"] isEqual:matches.firstObject[@"id"]])return 85;
    if(getenv("OVERTONE_UI_SNAPSHOTS")){
        // Only the packaged catalog with the synthetic Sony output, no screen capture.
        [root layoutSubtreeIfNeeded];
        auto image=[sidebar bitmapImageRepForCachingDisplayInRect:sidebar.bounds];
        [sidebar cacheDisplayInRect:sidebar.bounds toBitmapImageRep:image];
        [[image representationUsingType:NSBitmapImageFileTypePNG properties:@{}]
            writeToFile:@"build/Headphones.png" atomically:YES];
    }
    scope.selectedSegment=1;[self filterLibrary:nil];
    sony.name=@"WF-1000XM5";[self showOutput:sony];
    if(pinnedProfiles || ![matches isEqual:favorites] || suggestions.count!=3)return 86;
    scope.selectedSegment=0;[self filterLibrary:nil];
    if(pinnedProfiles!=3 || ![nameOf(matches.firstObject) isEqual:@"Sony WF-1000XM5"])return 87;
    for(NSString *wrong in @[@"WH-1000XM5+",@"CX300"]){
        sony.name=wrong;[self showOutput:sony];
        if(pinnedProfiles || suggestions.count)return 89;
    }
    sony.name=@"CX 3.00";[self showOutput:sony];
    if(!suggestions.count)return 90;
    [self showOutput:nil];
    if(pinnedProfiles || suggestions.count || ![matches isEqual:catalog] || working!=beforeMatch ||
       outgoing!=beforeSound || back.count!=history || session)return 88;
    puts("PASS output suggestions, Sony WH vs WF, search and favorites, unchanged audio and edits.");
    [self reset:nil];[self undo:nil];
    if(!reset.enabled || [working[@"preamp"] doubleValue]!=-7 || ![base isEqual:exact.firstObject])return 23;
    [self redo:nil];
    if(reset.enabled || ![working isEqual:exact.firstObject] || !changes.hidden)return 24;
    [self newPreset:nil];[self insert:3000 db:-9];
    if(rows.count!=1 || !reset.enabled || !undo.enabled)return 4;
    HEQBandRow *r=rows[0];r.quality.stringValue=@"1,25";[self editRow:r.quality];
    if(config(working).bands[0].q!=1.25)return 5;
    [self undo:nil];if(config(working).bands[0].q!=1)return 6;
    [self redo:nil];if(config(working).bands[0].q!=1.25)return 7;
    [self activate:example()];[self plus:nil];[self removeBand:((HEQBandRow *)rows.lastObject).remove];
    if(![working isEqual:example()])return 8;
    [self undo:nil];[self undo:nil];[self undo:nil];
    if(![working isEqual:example()] || ![base isEqual:example()] || undo.enabled || reset.enabled)return 25;
    printf("PASS fuzzy catalog search, profile comparison, scoped undo and reset.\n");
    [root layoutSubtreeIfNeeded];
    NSBitmapImageRep *bitmap=[graph bitmapImageRepForCachingDisplayInRect:graph.bounds];
    if(!bitmap || NSWidth(graph.bounds)<400 || NSHeight(bandScroll.bounds)<50)return 9;
    [graph cacheDisplayInRect:graph.bounds toBitmapImageRep:bitmap];
    // Two identically named outputs, one in headset mode. Exercise the real
    // menu and live event handling without opening any Core Audio device.
    HEQOutput *buds=[HEQOutput new],*other=[HEQOutput new];
    buds.name=other.name=@"Headphones";buds.uid=@"pair-A";other.uid=@"pair-B";
    buds.wireless=other.wireless=YES;buds.playable=YES;buds.rate=44100;other.rate=16000;
    automaticHeadphones=[NSMutableSet setWithObject:buds.uid];
    devices=[@{buds.uid:[self snapshot]} mutableCopy];
    [self applyOutput:buds];
    if(resumeUID || ![route.title containsString:@"Bluetooth"])return 10;
    NSMenu *chooser=[self menuForOutputs:@[buds,other]];
    NSMenuItem *picked=[chooser itemAtIndex:[chooser indexOfItemWithRepresentedObject:buds.uid]];
    NSMenuItem *call=[chooser itemAtIndex:[chooser indexOfItemWithRepresentedObject:other.uid]];
    if(!picked.state || picked.enabled || call.state || call.enabled)return 11;
    [self applyOutput:other];
    if(resumeUID || ![working isEqual:flat()] || ![state.stringValue isEqual:OT(@"Нет стерео")])return 12;
    [self applyOutput:buds];
    if(![resumeUID isEqual:buds.uid] || ![working isEqual:example()])return 13;
    // An old auto-start setting cannot silently opt in to hardware volume.
    [self startSessionFor:resumeUID];
    if(session || resumeUID || ![automaticHeadphones containsObject:buds.uid] ||
       ![footer.stringValue containsString:OT(@"автозапуск")])return 39;
    volumeExplained=YES;
    // As after an explicit Stop, auto-start is enabled but its request is
    // consumed. An unreadable default followed by the same pair is no switch.
    [self change:@"preamp" value:@(-7) continuous:NO];
    NSDictionary *beforeGap=working;
    HEQOutput *unknown=[HEQOutput new];unknown.uid=unknown.name=@"";
    HEQOutput *stale=[HEQOutput new];stale.uid=@(heq::audio::testUID);stale.name=@"Overtone";
    [self applyOutput:stale];
    if(![state.stringValue isEqual:OT(@"Нужен выход")] || ![footer.stringValue containsString:OT(@"паузу")] ||
       !power.enabled || ![power.title isEqual:OT(@"Выход…")] || session || resumeUID)return 94;
    [self applyOutput:unknown];
    if(output.uid.length || ![deviceUID isEqual:buds.uid] || working!=beforeGap || !undo.enabled)return 91;
    [self applyOutput:buds];[self applyOutput:buds];
    if(resumeUID || session || working!=beforeGap || ![automaticHeadphones containsObject:buds.uid])return 92;
    [self undo:nil];
    if(![working isEqual:example()] || !redo.enabled)return 93;
    puts("PASS missing output UID preserves edits, undo and stopped state.");
    [self applyOutput:other];[self applyOutput:buds];
    if(![resumeUID isEqual:buds.uid] || [footer.stringValue containsString:OT(@"автозапуск")])return 40;
    NSMenuItem *automatic=[chooser itemAtIndex:[chooser indexOfItemWithTarget:self andAction:@selector(toggleAutomatic:)]];
    [self toggleAutomatic:automatic];
    if(resumeUID || [automaticHeadphones containsObject:buds.uid])return 14;
    session=[HEQSession new];
    [self handle:@"WAIT DEVICE"];
    if(ready || test.enabled || !route.enabled || !power.enabled || ![state.stringValue isEqual:OT(@"Жду наушники")])return 15;
    auto restartItem=[&]() -> NSMenuItem * {
        NSMenu *menu=[self menuForOutputs:@[buds,other]];
        NSInteger idx=[menu indexOfItemWithTarget:self andAction:@selector(restartHeadphones:)];
        return idx<0?nil:[menu itemAtIndex:idx];
    };
    if(restartItem().enabled)return 26;
    [self handle:@"WAIT STEREO"];
    if(ready || ![state.stringValue isEqual:OT(@"Жду стерео")])return 16;
    [self handle:@"VOLUME LINKED"];
    if(ready || [self needsPauseWarning])return 41;
    [self handle:@"READY"];
    if(!ready || !test.enabled || !bypass.enabled || ![working isEqual:example()])return 17;
    if(!session.volumeLinked || [self needsPauseWarning])return 42;
    if(![route.title isEqual:@"Overtone → Headphones"] || ![route.toolTip containsString:@"Bluetooth"])return 33;
    // Simulate a virtual control without touching the system output.
    [window setContentSize:window.contentMinSize];[self layout];
    volume.enabled=YES;volume.doubleValue=0.75;[self syncVolumeLabel];
    if(![eqLevel.stringValue isEqual:@"EQ 75%"] || NSMaxX(volume.frame)>NSMinX(eqLevel.frame))return 34;
    volume.doubleValue=1;[self syncVolumeLabel];
    if(![eqLevel.stringValue isEqual:@"EQ 100%"] || eqLevel.intrinsicContentSize.width>NSWidth(eqLevel.frame))return 35;
    isMuted=YES;[self syncVolumeLabel];
    if(![eqLevel.stringValue isEqual:OT(@"Без звука")] || ![eqLevel.toolTip containsString:@"100%"])return 36;
    [self syncSession];
    if(volume.enabled || ![eqLevel.stringValue isEqual:@"EQ —"])return 37;
    NSMenuItem *restart=restartItem();
    if(!restart.enabled || restart.representedObject!=session)return 27;
    [self handle:@"METER 0.400 128 0 0"];
    if(![self canRestartHeadphones:restart.representedObject])return 28;
    [self syncStatus:YES];
    if(![state.stringValue isEqual:OT(@"Звук отключён")] || !ready || !restartItem().enabled)return 31;
    [self syncSession];
    if(![state.stringValue isEqual:OT(@"EQ работает")])return 32;
    [self handle:@"VOLUME SOFTWARE"];
    if(![self needsPauseWarning] || ![footer.stringValue containsString:OT(@"на паузу")])return 43;
    restartUID=deviceUID;
    if([self needsPauseWarning])return 44;
    restartUID=nil;
    // The test declines stop prompts without showing a modal dialog.
    [self togglePower:nil];
    if([self applicationShouldTerminate:NSApp]!=NSTerminateCancel || closing || stopping || !ready)return 45;
    [self handle:@"WAIT DEVICE"];
    if([self canRestartHeadphones:restart.representedObject])return 29;
    if([route.title containsString:@"→"] || ![eqLevel.stringValue isEqual:@"EQ —"])return 38;
    if([self needsPauseWarning] || [footer.stringValue containsString:OT(@"на паузу")])return 46;
    session=[HEQSession new];
    [self handle:@"VOLUME SOFTWARE"];
    [self handle:@"READY"];
    if([self canRestartHeadphones:restart.representedObject] || !restartItem().enabled)return 30;
    if(![self needsPauseWarning])return 47;
    [self handle:@"WAIT DEVICE"];[self handle:@"VOLUME LINKED"];[self handle:@"READY"];
    if([self needsPauseWarning] || [footer.stringValue containsString:OT(@"на паузу")])return 48;
    [self togglePower:nil];
    [self handle:@"VOLUME SOFTWARE"];[self handle:@"READY"];
    if(!stopping || ![state.stringValue isEqual:OT(@"Возврат звука…")] || power.enabled ||
       [self needsPauseWarning] || ![self confirmStopForQuit:YES])return 49;
    session=nil;
    NSMenu *quick=[NSMenu new];quick.autoenablesItems=NO;
    [self menuNeedsUpdate:quick];
    if([quick indexOfItemWithTarget:self andAction:@selector(reopen:)]<0 ||
       [quick indexOfItemWithTarget:self andAction:@selector(togglePower:)]<0 || barItem)return 82;
    printf("PASS optional status menu, no system item in test mode.\n");
    printf("PASS volume linking, software fallback, reconnect, stop and upgrade safeguards.\n");
    printf("PASS device route and virtual volume labels, mute and unavailable controls.\n");
    printf("PASS Bluetooth menu, per-device profile, auto-start choice, lost connection, stereo recovery and restart guards.\n");
    if(!ipcOK)return 83;
    printf("PASS AppKit, %lu catalog profiles, editing, undo, graph. Audio inactive.\n",(unsigned long)catalog.count-2);
    return 0;
}
- (void)reopen:(id)sender {[NSApp activate];[window makeKeyAndOrderFront:nil];}
- (BOOL)applicationShouldHandleReopen:(NSApplication *)app hasVisibleWindows:(BOOL)flag {[self reopen:nil];return YES;}
- (BOOL)application:(NSApplication *)app openFile:(NSString *)file {
    NSURL *url=[NSURL fileURLWithPath:file];
    if(!window)pendingURL=url;
    else {[self reopen:nil];[self importURL:url];}
    return YES;
}
- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication *)app {
    if(![self confirmStopForQuit:YES])return NSTerminateCancel;
    [window makeFirstResponder:nil];[self persist];closing=YES;
    if(!session)return NSTerminateNow;
    HEQSession *owner=session;
    [self stopSession];
    // Do not kill a stuck helper, launch another one or steal its route.
    // Resume the event loop so the user can choose a safe output manually.
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 8*NSEC_PER_SEC),dispatch_get_main_queue(),^{
        if(!self->closing || self->session!=owner)return;
        self->closing=NO;
        [NSApp replyToApplicationShouldTerminate:NO];
        if(approve(OT(@"Плеер долго не отвечает"),OT(@"Выход из приложения отменён. Поставьте музыку на паузу, проверьте громкость и выберите физический выход звука."),OT(@"Открыть настройки")))
            [self soundSettings:nil];
    });
    return NSTerminateLater;
}
- (void)applicationWillTerminate:(NSNotification *)notification {
    [shortcuts disable];
    [poller invalidate];
    overtone::ipc::stop(cliServer);cliServer=nil;
}
@end

int main(int argc,const char **argv) {
    @autoreleasepool {
        signal(SIGPIPE,SIG_IGN);
        if(argc>1 && !std::strcmp(argv[1],"--cli"))return overtone::cli::run(argc-2,argv+2);
        if(argc==2 && !std::strcmp(argv[1],"--check-player")){
            NSURL *player=overtone::players::resolve();
            if(!player){fprintf(stderr,"%s\n",overtone::players::mismatch().UTF8String);return 1;}
            printf("PASS Player · %s\n",player.fileSystemRepresentation);
            return 0;
        }
        NSApplication *app=[NSApplication sharedApplication];
        BOOL english=argc==2 && std::strcmp(argv[1],"--smoke-test-en")==0;
        BOOL test=english || (argc==2 && std::strcmp(argv[1],"--smoke-test")==0);
        if(test){
            if(!overtone::language::selectForSmokeTest(english?@"en":@"ru") ||
               ![OT(@"Настройки…") isEqual:(english?@"Settings…":@"Настройки…")])return 111;
            printf("PASS language %s\n",english?"en":"ru");
        }
        [app setActivationPolicy:test?NSApplicationActivationPolicyAccessory:NSApplicationActivationPolicyRegular];
        __attribute__((objc_precise_lifetime)) HEQStudio *studio=[HEQStudio new];
        if(test)return [studio smokeTest];
        app.delegate=studio; [app run];
    }
    return 0;
}
