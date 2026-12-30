#pragma once
#import "Localization.h"
// Included after the editor's AppKit and search helpers. A preview has its
// own palette and a fixed example so it never sends a configuration to Player.
static NSImage *paletteChip(heq::themes::Theme colors) {
    return [NSImage imageWithSize:NSMakeSize(32,18) flipped:NO drawingHandler:^BOOL(NSRect rect){
        [rgb(colors.background) setFill];
        [[NSBezierPath bezierPathWithRoundedRect:rect xRadius:4 yRadius:4] fill];
        int x=5;
        for(auto color:{colors.accent,colors.right,colors.foreground}) {
            [rgb(color) setFill];
            [[NSBezierPath bezierPathWithRoundedRect:NSMakeRect(x,4,6,10) xRadius:1.5 yRadius:1.5] fill];
            x+=8;
        }
        return YES;
    }];
}

@interface HEQThemePlot : NSView
@property heq::themes::Theme palette;
@end
@implementation HEQThemePlot
- (BOOL)isFlipped {return YES;}
- (void)drawRect:(NSRect)dirty {
    const auto &p=_palette;
    [NSGraphicsContext saveGraphicsState];
    [[NSBezierPath bezierPathWithRoundedRect:self.bounds xRadius:12 yRadius:12] addClip];
    [rgb(p.plot) setFill];NSRectFill(self.bounds);
    CGFloat w=NSWidth(self.bounds),h=NSHeight(self.bounds),mid=(h-19)/2;
    auto x=[&](double hz){return 18+(w-36)*std::log10(hz/20)/3;};
    auto y=[&](double db){return mid-db*(mid-16)/6;};
    NSDictionary *style=@{NSFontAttributeName:digits(10),NSForegroundColorAttributeName:rgb(p.muted)};
    for(double hz:{20.,50.,100.,200.,500.,1000.,2000.,5000.,10000.,20000.}){
        [rgb(p.grid) setFill];NSRectFill(NSMakeRect(x(hz),14,0.6,h-42));
        if(hz==20 || hz==100 || hz==1000 || hz==10000){
            NSString *s=hz>=1000?[NSString stringWithFormat:@"%dk",int(hz/1000)]:@(int(hz)).stringValue;
            [s drawAtPoint:NSMakePoint(x(hz)-[s sizeWithAttributes:style].width/2,h-22) withAttributes:style];
        }
    }
    for(int db:{-6,-3,0,3,6}){
        [rgb(db?p.gridY:p.zero) setFill];NSRectFill(NSMakeRect(0,y(db),w,db?.6:1));
    }
    const EQConfig sample={0,5,{{1,95,3.4,.76,true,0},{0,310,-2.8,.88,true,0},
        {0,1900,4.2,1.12,true,0},{0,5200,-3.2,1.9,true,0},{2,9100,2.2,.8,true,0}}};
    const EQResponse curve(sample);
    NSBezierPath *line=[NSBezierPath bezierPath];
    for(int i=0;i<=320;i++){
        CGFloat px=w*i/320.;
        double hz=20*std::pow(1000.,(px-18)/(w-36));
        NSPoint pt=NSMakePoint(px,y(curve.db(hz,1)));
        if(i)[line lineToPoint:pt];else [line moveToPoint:pt];
    }
    NSBezierPath *fill=[line copy];
    [fill lineToPoint:NSMakePoint(w,mid)];[fill lineToPoint:NSMakePoint(0,mid)];[fill closePath];
    [[rgb(p.accent) colorWithAlphaComponent:.12] setFill];[fill fill];
    [rgb(p.accent) setStroke];line.lineWidth=2.25;[line stroke];
    for(int i=0;i<sample.count;i++){
        auto hz=sample.bands[i].hz;
        NSBezierPath *node=[NSBezierPath bezierPathWithOvalInRect:NSMakeRect(x(hz)-4,y(curve.db(hz,1))-4,8,8)];
        [rgb(i==2?p.accent:p.plot) setFill];[node fill];
        node.lineWidth=2;[node stroke];
    }
    [NSGraphicsContext restoreGraphicsState];
}
@end

// Separate window and table delegate: keyboard navigation must never invoke
// the profile library's selection action, even if the library still has focus.
@interface HEQThemeBrowser : NSWindow <NSTableViewDelegate,NSTableViewDataSource,NSSearchFieldDelegate> {
    std::map<std::string,heq::themes::Theme> palettes;
    NSArray<NSString *> *names;
    heq::search::Index index;
    std::vector<size_t> results;
    NSSearchField *query;
    NSTableView *list;
    NSTextField *headline,*details,*noResults;
    HEQPane *preview;
    HEQThemePlot *plot;
    NSArray<HEQPane *> *samples;
    NSButton *apply;
    NSString *current;
    BOOL rebuilding;
    HEQPane *themePage,*optionsPage;
    NSSegmentedControl *sections;
}
@property(copy) void (^fillSection)(HEQPane *,NSInteger);
- (void)reloadOptions;
- (void)selectSection:(NSInteger)pageIndex;
@property(copy) void (^onApply)(NSString *);
- (instancetype)initWithPalettes:(const std::map<std::string,heq::themes::Theme>&)source;
- (void)sync:(NSString *)name;
- (NSString *)candidate;
- (void)focusSearch;
- (BOOL)exerciseKeyboard;
@end

@implementation HEQThemeBrowser
- (instancetype)initWithPalettes:(const std::map<std::string,heq::themes::Theme>&)source {
    self=[super initWithContentRect:NSMakeRect(0,0,624,446)
        styleMask:NSWindowStyleMaskTitled|NSWindowStyleMaskClosable backing:NSBackingStoreBuffered defer:NO];
    if(!self)return nil;
    self.title=OT(@"Настройки");self.releasedWhenClosed=NO;
    palettes=source;
    NSMutableArray *ordered=[NSMutableArray arrayWithObject:@"Overtone"];
    for(const auto& preset:heq::themes::presets)[ordered addObject:@(preset.name)];
    NSMutableArray *extra=[NSMutableArray array];
    for(auto& pair:palettes){
        NSString *name=@(pair.first.c_str());
        if(![ordered containsObject:name])[extra addObject:name];
    }
    [extra sortUsingSelector:@selector(localizedStandardCompare:)];
    names=[ordered arrayByAddingObjectsFromArray:extra];
    for(NSString *name in names)index.push_back({libraryText(name),libraryText(@"")});

    HEQPane *canvas=pane(nil,theme.sidebar);
    canvas.frame=self.contentView.bounds;
    self.contentView=canvas;
    sections=[NSSegmentedControl segmentedControlWithLabels:@[OT(@"Основные"),OT(@"Устройства"),OT(@"Тема")]
        trackingMode:NSSegmentSwitchTrackingSelectOne target:self action:@selector(sectionChanged:)];
    sections.segmentDistribution=NSSegmentDistributionFillEqually;
    [canvas addSubview:sections];pos(sections,95,12,434,28);
    sections.toolTip=OT(@"⌘1  Основные     ⌘2  Устройства     ⌘3  Тема");
    optionsPage=pane(canvas,theme.background);pos(optionsPage,0,54,624,392);
    HEQPane *body=themePage=pane(canvas,theme.sidebar);pos(body,0,54,624,392);
    sections.selectedSegment=2;optionsPage.hidden=YES;
    query=[[NSSearchField alloc]initWithFrame:NSMakeRect(15,15,216,26)];
    query.placeholderString=OT(@"Поиск темы");query.delegate=self;
    [query setAccessibilityLabel:OT(@"Поиск темы")];[body addSubview:query];
    NSScrollView *scroller=scroll(body);
    pos(scroller,8,52,230,330);
    list=[[NSTableView alloc]initWithFrame:scroller.bounds];
    list.headerView=nil;list.style=NSTableViewStylePlain;
    list.backgroundColor=NSColor.clearColor;list.intercellSpacing=NSZeroSize;list.rowHeight=33;
    list.allowsMultipleSelection=NO;list.allowsTypeSelect=NO;
    NSTableColumn *column=[[NSTableColumn alloc]initWithIdentifier:@"theme"];column.width=230;
    [list addTableColumn:column];list.columnAutoresizingStyle=NSTableViewUniformColumnAutoresizingStyle;
    list.delegate=self;list.dataSource=self;
    list.target=self;list.doubleAction=@selector(commitChoice:);
    [list setAccessibilityLabel:OT(@"Темы оформления")];
    scroller.documentView=list;
    noResults=label(body,OT(@"Темы не найдены"),13,NSColor.secondaryLabelColor);
    noResults.alignment=NSTextAlignmentCenter;pos(noResults,12,150,222,22);
    NSBox *divider=[NSBox new];divider.boxType=NSBoxSeparator;
    [body addSubview:divider];pos(divider,246,0,1,392);

    preview=pane(body,theme.background,14);pos(preview,267,18,337,304);
    headline=label(preview,@"",21,nil,NSFontWeightSemibold);pos(headline,18,16,301,28);
    details=label(preview,@"",12);pos(details,19,46,299,18);
    plot=[[HEQThemePlot alloc]initWithFrame:NSMakeRect(16,78,305,166)];
    [plot setAccessibilityElement:YES];[plot setAccessibilityRole:NSAccessibilityImageRole];
    [plot setAccessibilityLabel:OT(@"Пример графика эквалайзера")];[preview addSubview:plot];
    NSMutableArray *chips=[NSMutableArray new];
    for(int i=0;i<6;i++){
        auto chip=pane(preview,0,5);pos(chip,17+i*51,260,47,26);[chips addObject:chip];
    }
    samples=chips;
    auto hint=label(body,OT(@"↑ ↓   Сравнить"),12,NSColor.secondaryLabelColor);
    pos(hint,270,344,115,23);
    auto cancel=[NSButton buttonWithTitle:OT(@"Отмена") target:self action:@selector(performClose:)];
    [body addSubview:cancel];pos(cancel,392,340,97,32);
    apply=[NSButton buttonWithTitle:OT(@"Выбрать") target:self action:@selector(commitChoice:)];
    apply.keyEquivalent=@"\r";[body addSubview:apply];pos(apply,490,340,118,32);
    self.initialFirstResponder=query;query.nextKeyView=list;list.nextKeyView=cancel;
    cancel.nextKeyView=apply;apply.nextKeyView=query;
    [self center];
    return self;
}
- (NSInteger)numberOfRowsInTableView:(NSTableView *)table {return results.size();}
- (NSTableRowView *)tableView:(NSTableView *)table rowViewForRow:(NSInteger)row {
    return [HEQCatalogRow new];
}
- (NSString *)candidate {
    NSInteger row=list.selectedRow;
    return row>=0 && size_t(row)<results.size()?names[results[row]]:nil;
}
- (NSView *)tableView:(NSTableView *)table viewForTableColumn:(NSTableColumn *)column row:(NSInteger)row {
    if(row<0 || size_t(row)>=results.size())return nil;
    NSString *name=names[results[row]];
    BOOL active=[name isEqual:current];
    NSTableCellView *cell=[[NSTableCellView alloc]initWithFrame:NSMakeRect(0,0,column.width,33)];
    auto icon=[NSImageView imageViewWithImage:paletteChip(palettes.at(name.UTF8String))];
    [cell addSubview:icon];cell.imageView=icon;pos(icon,9,7,32,18);
    cell.textField=label(cell,name,13,NSColor.labelColor,active?NSFontWeightSemibold:NSFontWeightRegular);
    cell.textField.autoresizingMask=NSViewWidthSizable;pos(cell.textField,50,8,column.width-78,18);
    if(active){
        NSImageView *check=[NSImageView imageViewWithImage:[NSImage imageWithSystemSymbolName:@"checkmark" accessibilityDescription:OT(@"Текущая тема")]];
        check.autoresizingMask=NSViewMinXMargin;[cell addSubview:check];pos(check,column.width-22,9,15,15);
    }
    cell.toolTip=name;
    return cell;
}
- (void)updatePreview {
    NSString *choice=[self candidate];
    apply.enabled=choice!=nil;noResults.hidden=!results.empty();
    apply.title=[choice isEqual:current]?OT(@"Готово"):OT(@"Выбрать");
    NSString *name=choice?:current;
    if(!name)return;
    const auto &p=palettes.at(name.UTF8String);
    preview.layer.backgroundColor=rgb(p.background).CGColor;
    headline.stringValue=name;headline.toolTip=name;headline.textColor=rgb(p.foreground);
    details.stringValue=[NSString stringWithFormat:@"%@   ·   %@",p.dark?OT(@"Тёмная"):OT(@"Светлая"),
        [names indexOfObject:name]<=std::size(heq::themes::presets)?OT(@"Встроенная"):@"Ghostty"];
    details.textColor=rgb(p.muted);
    plot.palette=p;plot.needsDisplay=YES;
    NSUInteger n=0;
    for(auto color:{p.accent,p.right,p.warning,p.muted,p.foreground,p.selection})
        samples[n++].layer.backgroundColor=rgb(color).CGColor;
}
- (void)tableViewSelectionDidChange:(NSNotification *)notification {
    if(!rebuilding)[self updatePreview];
}
- (void)filter {
    rebuilding=YES;
    results=heq::search::matches(index,libraryText(query.stringValue));
    [list reloadData];
    [list deselectAll:nil];
    if(!results.empty()){
        auto row=query.stringValue.length?results.begin():std::find(results.begin(),results.end(),[names indexOfObject:current]);
        NSUInteger selected=row==results.end()?0:row-results.begin();
        [list selectRowIndexes:[NSIndexSet indexSetWithIndex:selected] byExtendingSelection:NO];
        [list scrollRowToVisible:selected];
    }
    rebuilding=NO;
    [self updatePreview];
}
- (void)reloadOptions {
    if(!optionsPage.hidden && self.fillSection){
        NSInteger focused=[self.firstResponder isKindOfClass:NSButton.class]?[(NSButton *)self.firstResponder tag]:0;
        self.fillSection(optionsPage,sections.selectedSegment);
        [self recalculateKeyViewLoop];
        if(focused>0 && sections.selectedSegment==0){
            NSView *replacement=[optionsPage viewWithTag:focused];
            if(replacement)[self makeFirstResponder:replacement];
        }
    }
}
- (void)selectSection:(NSInteger)pageIndex {
    sections.selectedSegment=pageIndex;
    [self makeFirstResponder:sections];
    themePage.hidden=pageIndex!=2;optionsPage.hidden=pageIndex==2;
    self.initialFirstResponder=pageIndex==2?(NSView *)query:sections;
    if(pageIndex==2)[self focusSearch];else [self reloadOptions];
}
- (void)sectionChanged:(id)sender {[self selectSection:sections.selectedSegment];}
- (void)becomeKeyWindow {
    [super becomeKeyWindow];[self reloadOptions];
}
- (void)sync:(NSString *)name {
    themePage.layer.backgroundColor=rgb(theme.sidebar).CGColor;
    [self reloadOptions];
    self.contentView.layer.backgroundColor=rgb(theme.sidebar).CGColor;
    current=[name copy];query.stringValue=@"";
    [self filter];
}
- (void)focusSearch {[self makeFirstResponder:query];[query selectText:nil];}
- (void)controlTextDidChange:(NSNotification *)note {[self filter];}
- (void)close {
    [self sync:current];
    [super close];
}
- (void)commitChoice:(id)sender {
    NSString *choice=[self candidate];
    if(!choice || (sender==list && list.clickedRow<0))return;
    if(self.onApply)self.onApply(choice);
    [self close];
}
- (BOOL)handleBrowserKey:(NSEvent *)event {
    NSText *editor=query.currentEditor;
    if([editor isKindOfClass:NSTextView.class] && [(NSTextView *)editor hasMarkedText])return NO;
    NSString *chars=event.charactersIgnoringModifiers;
    if(chars.length!=1)return NO;
    auto flags=event.modifierFlags & (NSEventModifierFlagCommand|NSEventModifierFlagControl|NSEventModifierFlagOption|NSEventModifierFlagShift);
    if(flags==NSEventModifierFlagCommand){
        if([chars.lowercaseString isEqual:@"f"]){[self selectSection:2];return YES;}
        unichar k=[chars characterAtIndex:0];
        if(k>='1' && k<='3'){[self selectSection:k-'1'];return YES;}
    }
    if(themePage.hidden){
        if(!flags && [chars characterAtIndex:0]==0x1b){[self close];return YES;}
        return NO;
    }
    if(flags)return NO;
    switch([chars characterAtIndex:0]){
        case NSUpArrowFunctionKey: case NSDownArrowFunctionKey: {
            if(results.empty())return YES;
            NSInteger next=list.selectedRow+([chars characterAtIndex:0]==NSUpArrowFunctionKey?-1:1);
            next=std::clamp<NSInteger>(next,0,results.size()-1);
            [list selectRowIndexes:[NSIndexSet indexSetWithIndex:next] byExtendingSelection:NO];
            [list scrollRowToVisible:next];return YES;
        }
        case NSCarriageReturnCharacter: case NSEnterCharacter:
            [self commitChoice:nil];return YES;
        case 0x1b:[self close];return YES;
    }
    return NO;
}
- (BOOL)performKeyEquivalent:(NSEvent *)event {
    if(event.type==NSEventTypeKeyDown && (event.modifierFlags & NSEventModifierFlagCommand) &&
       [self handleBrowserKey:event])return YES;
    return [super performKeyEquivalent:event];
}
- (void)sendEvent:(NSEvent *)event {
    if(event.type==NSEventTypeKeyDown && [self handleBrowserKey:event])return;
    [super sendEvent:event];
}
// Exercise the actual window's event handler without showing a window or
// posting events to the session. Do not read installed themes in test mode.
- (BOOL)exerciseKeyboard {
    auto key=[&](unichar code,NSEventModifierFlags modifiers=0){
        NSString *s=[NSString stringWithCharacters:&code length:1];
        NSEvent *event=[NSEvent keyEventWithType:NSEventTypeKeyDown location:NSZeroPoint
            modifierFlags:modifiers timestamp:0 windowNumber:self.windowNumber context:nil
            characters:s charactersIgnoringModifiers:s isARepeat:NO keyCode:0];
        if(modifiers)[self performKeyEquivalent:event];else [self sendEvent:event];
    };
    if(sections.selectedSegment!=0 || !optionsPage.subviews.count)return NO;
    if(getenv("OVERTONE_UI_SNAPSHOTS")){
        [self.contentView layoutSubtreeIfNeeded];
        auto image=[self.contentView bitmapImageRepForCachingDisplayInRect:self.contentView.bounds];
        if(!image)return NO;
        [self.contentView cacheDisplayInRect:self.contentView.bounds toBitmapImageRep:image];
        [[image representationUsingType:NSBitmapImageFileTypePNG properties:@{}]
            writeToFile:@"build/General.png" atomically:YES];
    }
    key('2',NSEventModifierFlagCommand);
    if(sections.selectedSegment!=1 || !optionsPage.subviews.count || !themePage.hidden)return NO;
    key('1',NSEventModifierFlagCommand);
    if(sections.selectedSegment!=0)return NO;
    key('3',NSEventModifierFlagCommand);
    if(!optionsPage.hidden || themePage.hidden)return NO;
    if(self.initialFirstResponder!=query || ![current isEqual:@"Overtone"])return NO;
    [self makeFirstResponder:list];
    key('f',NSEventModifierFlagCommand);
    if(self.firstResponder!=query && self.firstResponder!=query.currentEditor)return NO;
    key(NSDownArrowFunctionKey);
    if(![self.candidate isEqual:@"Catppuccin Mocha"] || ![current isEqual:@"Overtone"])return NO;
    [self.contentView layoutSubtreeIfNeeded];
    auto bitmap=[self.contentView bitmapImageRepForCachingDisplayInRect:self.contentView.bounds];
    if(!bitmap || bitmap.pixelsWide<624)return NO;
    [self.contentView cacheDisplayInRect:self.contentView.bounds toBitmapImageRep:bitmap];
    // This hidden test window contains built-in palettes only. Never capture
    // the screen, the editor, installed theme names or the user's profile.
    if(getenv("OVERTONE_UI_SNAPSHOTS"))
        [[bitmap representationUsingType:NSBitmapImageFileTypePNG properties:@{}]
            writeToFile:@"build/ThemeBrowser.png" atomically:YES];
    key(NSUpArrowFunctionKey);key(NSUpArrowFunctionKey);
    if(![self.candidate isEqual:@"Overtone"])return NO;
    query.stringValue=@"missing 548901";[self filter];
    key(NSDownArrowFunctionKey);key(NSCarriageReturnCharacter);
    if(self.candidate || apply.enabled || noResults.hidden)return NO;
    query.stringValue=@"Latte";
    [NSNotificationCenter.defaultCenter postNotificationName:NSControlTextDidChangeNotification object:query];
    if(![self.candidate isEqual:@"Catppuccin Latte"] || plot.palette.dark || !apply.enabled)return NO;
    key(0x1b);
    if(![current isEqual:@"Overtone"] || query.stringValue.length || ![self.candidate isEqual:current])return NO;
    query.stringValue=@"catppuccin";[self filter];
    key(NSDownArrowFunctionKey);
    if(![self.candidate isEqual:@"Catppuccin Latte"] || ![current isEqual:@"Overtone"])return NO;
    key(NSCarriageReturnCharacter);
    return [current isEqual:@"Catppuccin Latte"];
}
@end
