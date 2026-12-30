// Included in HEQStudio. Rebuild the menu on open, never on every meter update.
- (void)updateStatusButton {
    if(!barItem)return;
    BOOL filtering=ready && !swapping && !stopping && waiting==Waiting::none;
    NSImage *image=[NSImage imageWithSystemSymbolName:filtering?@"waveform.circle.fill":@"waveform.circle"
                          accessibilityDescription:@"Overtone"];
    [image setTemplate:YES];
    barItem.button.image=image;
    barItem.button.toolTip=[NSString stringWithFormat:@"Overtone · %@\n%@",
        state.stringValue,output.name.length?output.name:OT(@"Автономный редактор")];
}
- (void)setStatusItemVisible:(BOOL)visible {
    [preferences setBool:visible forKey:@"showMenuBarIcon"];
    barChoice.state=visible?NSControlStateValueOn:NSControlStateValueOff;
    if(testing)return;
    if(visible && !barItem) {
        barItem=[NSStatusBar.systemStatusBar statusItemWithLength:NSSquareStatusItemLength];
        NSMenu *menu=[NSMenu new];menu.delegate=self;menu.autoenablesItems=NO;
        barItem.menu=menu;
        [self updateStatusButton];
    } else if(!visible && barItem) {
        [NSStatusBar.systemStatusBar removeStatusItem:barItem];
        barItem=nil;
    }
}
- (void)toggleStatusItem:(id)sender {
    [self setStatusItemVisible:barChoice.state!=NSControlStateValueOn];
}
- (void)menuNeedsUpdate:(NSMenu *)menu {
    [menu removeAllItems];
    auto appendItem=^(NSString *text,SEL action,BOOL enabled) {
        NSMenuItem *i=[menu addItemWithTitle:text action:action keyEquivalent:@""];
        i.target=self;i.enabled=enabled;
    };
    [menu addItem:[NSMenuItem sectionHeaderWithTitle:output.name.length?output.name:@"Overtone"]];
    appendItem(state.stringValue,nullptr,NO);
    appendItem(nameOf(working),nullptr,NO);
    [menu addItem:NSMenuItem.separatorItem];
    appendItem(OT(@"Открыть Overtone"),@selector(reopen:),YES);
    appendItem(power.title,@selector(togglePower:),power.enabled);
    appendItem(swapping?OT(@"Вернуть фильтры"):OT(@"Обойти фильтры"),@selector(toggleBypass:),bypass.enabled);
    NSMenuItem *devicesItem=[menu addItemWithTitle:OT(@"Выход") action:nullptr keyEquivalent:@""];
    devicesItem.enabled=route.enabled;
    if(!testing && route.enabled)devicesItem.submenu=[self menuForOutputs:physicalOutputs()];
    [menu addItem:NSMenuItem.separatorItem];
    appendItem(OT(@"Скрыть значок"),@selector(toggleStatusItem:),YES);
    [menu addItemWithTitle:OT(@"Завершить Overtone") action:@selector(terminate:) keyEquivalent:@""].target=NSApp;
}
