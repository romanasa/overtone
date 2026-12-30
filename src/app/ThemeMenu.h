// Included inside HEQStudio. Resolve names only against the catalog assembled
// at startup. Preferences and automation arguments are never file paths.
- (void)loadThemeDirectory:(NSString *)path {
    int fd=open(path.stringByExpandingTildeInPath.fileSystemRepresentation,O_RDONLY|O_CLOEXEC|O_DIRECTORY|O_NOFOLLOW);
    if(fd<0)return;
    DIR *dir=fdopendir(fd);
    if(!dir){close(fd);return;}
    for(unsigned i=0;i<1024 && themes.size()<1024;i++) {
        auto entry=readdir(dir);
        if(!entry)break;
        const char *filename=entry->d_name;
        if(*filename=='.' || themes.count(filename))continue;
        NSString *name=[NSString stringWithUTF8String:filename];
        if(!name.length || name.length>100 ||
           [name rangeOfCharacterFromSet:NSCharacterSet.controlCharacterSet].location!=NSNotFound)continue;
        auto palette=heq::themes::readFile(fd,filename);
        if(palette)themes.emplace(filename,*palette);
    }
    closedir(dir);
}
- (void)loadThemes {
    themes.emplace("Overtone",heq::themes::Theme{});
    for(const auto& p:heq::themes::presets)
        themes.emplace(p.name,heq::themes::derive(p.bg,p.fg,p.accent,p.right,p.red));
    if(!testing) {
        for(NSString *path in @[@"~/.config/overtone/themes",@"~/.config/ghostty/themes",
                               @"~/Library/Application Support/com.mitchellh.ghostty/themes",
                               @"/Applications/Ghostty.app/Contents/Resources/ghostty/themes",
                               @"~/Applications/Ghostty.app/Contents/Resources/ghostty/themes"])
            [self loadThemeDirectory:path];
    }
    NSString *saved=[preferences stringForKey:@"theme"];
    themeName=saved.length && saved.UTF8String && themes.count(saved.UTF8String) &&
              strlen(saved.UTF8String)==[saved lengthOfBytesUsingEncoding:NSUTF8StringEncoding]?saved:@"Overtone";
    theme=themes.at(themeName.UTF8String);
}
- (NSArray<NSString *> *)availableThemeNames {
    NSMutableArray *names=[NSMutableArray new];
    for(auto& pair:themes)[names addObject:[NSString stringWithUTF8String:pair.first.c_str()]];
    return names;
}
- (NSString *)currentThemeName {return themeName;}

- (NSMenu *)themeMenu {
    NSMenu *menu=[[NSMenu alloc]initWithTitle:OT(@"Тема")];
    auto addChoice=^(NSMenu *parent,NSString *name) {
        NSMenuItem *item=[parent addItemWithTitle:name action:@selector(chooseTheme:) keyEquivalent:@""];
        item.target=self;
        item.image=paletteChip(themes.at(name.UTF8String));
    };
    addChoice(menu,@"Overtone");
    NSMutableArray *others=[[self availableThemeNames] mutableCopy];
    [others removeObject:@"Overtone"];
    for(bool dark:{true,false}) {
        [menu addItem:[NSMenuItem sectionHeaderWithTitle:dark?OT(@"Тёмные"):OT(@"Светлые")]];
        for(const auto& p:heq::themes::presets) {
            if(themes.at(p.name).dark!=dark)continue;
            NSString *name=[NSString stringWithUTF8String:p.name];
            addChoice(menu,name);
            [others removeObject:name];
        }
    }
    if(others.count) {
        [menu addItem:NSMenuItem.separatorItem];
        NSMenu *files=[[NSMenu alloc]initWithTitle:OT(@"Из файлов Ghostty")];
        [menu addItemWithTitle:files.title action:nullptr keyEquivalent:@""].submenu=files;
        [others sortUsingSelector:@selector(localizedStandardCompare:)];
        // Installed Ghostty bundles can contain hundreds of files.
        for(NSString *name in others) {
            NSMenu *group=files;
            if(others.count>40) {
                NSString *initial=[name substringWithRange:[name rangeOfComposedCharacterSequenceAtIndex:0]].uppercaseString;
                group=[files itemWithTitle:initial].submenu;
                if(!group) {
                    group=[[NSMenu alloc]initWithTitle:initial];
                    [files addItemWithTitle:initial action:nullptr keyEquivalent:@""].submenu=group;
                }
            }
            addChoice(group,name);
        }
    }
    return menu;
}
- (void)chooseTheme:(NSMenuItem *)item {[self applyThemeNamed:item.title];}

- (void)showSettings:(id)sender {
    if(!settingsWindow) {
        settingsWindow=[[HEQThemeBrowser alloc]initWithPalettes:themes];
        __weak HEQStudio *weak=self;
        settingsWindow.fillSection=^(HEQPane *page,NSInteger section){[weak fillSettings:page section:section];};
        settingsWindow.onApply=^(NSString *name){[weak applyThemeNamed:name];};
    }
    if(!settingsWindow.visible){
        [settingsWindow sync:themeName];
        [settingsWindow selectSection:0];
    }
    settingsWindow.appearance=window.appearance;
    if(!testing){
        [settingsWindow makeKeyAndOrderFront:nil];

    }
}

- (void)applyThemeNamed:(NSString *)name {
    if([themeName isEqual:name] || !name.length || !name.UTF8String)return;
    auto colorSet=themes.find(name.UTF8String);
    if(colorSet==themes.end() || [name lengthOfBytesUsingEncoding:NSUTF8StringEncoding]!=colorSet->first.size())return;
    themeName=[name copy];
    theme=colorSet->second;
    [preferences setObject:themeName forKey:@"theme"];

    // Do not refresh the profile. That path sends DSP settings and may
    // overwrite a field the user is still editing.
    window.appearance=[NSAppearance appearanceNamed:theme.dark?NSAppearanceNameDarkAqua:NSAppearanceNameAqua];
    settingsWindow.appearance=window.appearance;
    [settingsWindow sync:themeName];
    for(HEQPane *v in @[root,main,rowBox])v.layer.backgroundColor=rgb(theme.background).CGColor;
    sidebar.layer.backgroundColor=rgb(theme.sidebar).CGColor;
    meter.layer.backgroundColor=rgb(theme.meter).CGColor;
    level.layer.backgroundColor=rgb(levelPeaking?theme.peak:theme.accent).CGColor;
    graph.layer.backgroundColor=rgb(theme.plot).CGColor;
    graph.needsDisplay=YES;
    brand.textColor=accent();
    title.textColor=preLabel.textColor=noResults.textColor=rgb(theme.foreground);
    searchHelp.textColor=muted();
    for(NSTextField *v in @[catalogCount,credit,sub,axis,rowTitle,empty])v.textColor=muted();
    for(NSTextField *v in headers)v.textColor=muted();
    for(NSButton *b in @[info,paste,fresh,link,undo,redo,reset,exportBtn])b.contentTintColor=muted();
    changes.contentTintColor=device.contentTintColor=accent();
    volume.trackFillColor=preSlider.trackFillColor=accent();
    power.bezelColor=rgb(session?theme.stop:theme.start);
    state.textColor=headphonesSilent?rgb(theme.warning):ready&&!swapping?accent():muted();
    mute.contentTintColor=eqLevel.textColor=isMuted?rgb(theme.warning):muted();
    safeLabel.textColor=lowHeadroom?rgb(theme.warning):accent();
    footer.textColor=[self needsPauseWarning]?rgb(theme.warning):muted();
    for(HEQBandRow *row in rows)[row applyColors:row.toggle.tag==selected];
    [self reloadVisibleProfiles];
}
- (void)reloadVisibleProfiles {
    NSRange range=[library rowsInRect:library.visibleRect];
    if(range.length)[library reloadDataForRowIndexes:[NSIndexSet indexSetWithIndexesInRange:range]
                                      columnIndexes:[NSIndexSet indexSetWithIndex:0]];
    library.needsDisplay=YES;
}

- (BOOL)smokeTestThemes {
    NSDictionary *edited=working;
    NSData *audio=outgoing;
    NSUInteger history=back.count;
    HEQBandRow *first=rows.firstObject;
    NSColor *original=first.gain.trackFillColor;
    NSMenuItem *settings=[[NSApp.mainMenu itemAtIndex:0].submenu itemWithTitle:OT(@"Настройки…")];
    if(![settings.keyEquivalent isEqual:@","] || settings.keyEquivalentModifierMask!=NSEventModifierFlagCommand ||
       ![NSApp sendAction:settings.action to:settings.target from:settings])return NO;
    HEQThemeBrowser *panel=settingsWindow;
    [self showSettings:nil];
    if(!panel || settingsWindow!=panel || panel.visible || ![panel.candidate isEqual:themeName] ||
       ![panel exerciseKeyboard])return NO;
    if(theme.dark || ![themeName isEqual:@"Catppuccin Latte"] ||
       ![panel.candidate isEqual:themeName] || ![panel.appearance.name isEqual:NSAppearanceNameAqua] ||
       ![window.appearance.name isEqual:NSAppearanceNameAqua] ||
       [original isEqual:first.gain.trackFillColor] || ![title.textColor isEqual:rgb(theme.foreground)] ||
       !CGColorEqualToColor(graph.layer.backgroundColor,rgb(theme.plot).CGColor))return NO;
    [self applyThemeNamed:@"../missing"];
    if(![themeName isEqual:@"Catppuccin Latte"])return NO;
    [self agentAudio:@"theme" args:@[@"Nord"] apply:YES];
    if(![panel.candidate isEqual:@"Nord"] || ![panel.appearance.name isEqual:NSAppearanceNameDarkAqua])return NO;
    NSMenu *view=[[NSApp.mainMenu itemWithTitle:OT(@"Вид")].submenu itemWithTitle:OT(@"Тема")].submenu;
    NSMenuItem *originalTheme=[view itemWithTitle:@"Overtone"];
    if(!originalTheme || ![NSApp sendAction:originalTheme.action to:originalTheme.target from:originalTheme])return NO;
    return [panel.candidate isEqual:@"Overtone"] && theme.dark && [first.gain.trackFillColor isEqual:original] &&
           working==edited && audio==outgoing && history==back.count && first==rows.firstObject;
}
