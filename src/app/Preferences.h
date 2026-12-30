// HEQStudio owns the same settings used by the menus, CLI and preferences.
// Opening the window never registers login items or touches a system route.
- (void)configureShortcuts:(BOOL)enabled {
    if(testing)return;
    if(!enabled){[shortcuts disable];shortcuts=nil;return;}
    shortcuts=[OTShortcuts new];
    __weak HEQStudio *weak=self;
    shortcuts.onPress=^(BOOL bypassRequested){
        HEQStudio *studio=weak;
        if(!studio || studio->closing || NSApp.modalWindow || studio->window.attachedSheet)return;
        if(!bypassRequested)[studio reopen:nil];
        else if(studio->bypass.enabled && !studio->confirmingStop)[studio toggleBypass:nil];
    };
    if(![shortcuts enable]){
        shortcuts=nil;
        [preferences setBool:NO forKey:@"hotkeys"];
        alert(OT(@"Сочетание недоступно"),OT(@"Проверьте сочетания клавиш других приложений. Обе команды отключены."));
    }
}
- (void)togglePreference:(NSButton *)button {
    if(testing || closing)return;
    BOOL on=button.state==NSControlStateValueOn;
    switch(button.tag) {
        case 1:{
            SMAppService *login=SMAppService.mainAppService;
            NSError *err=nil;
            BOOL done=on?[login registerAndReturnError:&err]:[login unregisterAndReturnError:&err];
            if(on && login.status==SMAppServiceStatusRequiresApproval) {
                if(approve(OT(@"Нужно разрешение macOS"),OT(@"Проверьте Overtone в разделе «Объекты входа» системных настроек."),OT(@"Открыть настройки")))
                    [SMAppService openSystemSettingsLoginItems];
            } else if(!done)alert(OT(@"Не удалось изменить запуск при входе"),err.localizedDescription);
            break;
        }
        case 2: [self setStatusItemVisible:on];break;
        case 3: if(autoFollow!=on)[self followDevice:nil];break;
        case 4: if((cliServer!=nil)!=on)[self toggleCLI:nil];break;
        case 5: [self configureShortcuts:on];[preferences setBool:shortcuts!=nil forKey:@"hotkeys"];break;
    }
    [settingsWindow reloadOptions];
}
- (void)changeAutomatic:(NSButton *)button {
    NSString *uid=button.identifier;
    if(testing || !uid.length || !button.enabled || closing)return;
    if(button.state==NSControlStateValueOn) {
        if(![[preferences arrayForKey:@"usedOutputs"] containsObject:uid])return;
        [automaticHeadphones addObject:uid];
    } else {
        [automaticHeadphones removeObject:uid];
        if([resumeUID isEqual:uid])resumeUID=nil;
    }
    [preferences setObject:automaticHeadphones.allObjects forKey:@"automaticHeadphones"];
    [self hint];
}

- (void)fillSettings:(HEQPane *)page section:(NSInteger)section {
    for(NSView *v in page.subviews.copy)[v removeFromSuperview];
    page.layer.backgroundColor=rgb(theme.background).CGColor;
    if(section==0){
        auto group=^(NSString *caption,CGFloat y){
            auto name=label(page,caption,12,muted(),NSFontWeightSemibold);
            pos(name,30,y,540,18);
        };
        auto option=^(NSView *card,NSInteger tag,CGFloat y,NSString *caption,BOOL active){
            NSButton *b=[NSButton checkboxWithTitle:caption target:self action:@selector(togglePreference:)];
            b.tag=tag;b.state=active;b.font=font(13,NSFontWeightMedium);
            [card addSubview:b];pos(b,14,y,530,23);
            return b;
        };
        SMAppServiceStatus login=testing?SMAppServiceStatusNotRegistered:SMAppService.mainAppService.status;
        group(OT(@"Запуск и звук"),12);
        auto first=pane(page,theme.sidebar,12);pos(first,24,36,576,109);
        auto start=option(first,1,8,OT(@"Открывать Overtone при входе в macOS"),
            login==SMAppServiceStatusEnabled || login==SMAppServiceStatusRequiresApproval);
        if(login==SMAppServiceStatusRequiresApproval) {
            start.title=OT(@"Открывать при входе · требуется разрешение");
            pos(start,14,8,370,23);
            auto system=button(first,OT(@"Объекты входа…"),self,@selector(loginSettings:));
            pos(system,390,5,170,30);
        }
        option(first,2,41,OT(@"Показывать значок в строке меню"),barChoice.state==NSControlStateValueOn);
        option(first,3,74,OT(@"Продолжать коррекцию на знакомом выходе"),autoFollow);
        group(OT(@"Управление"),158);
        auto second=pane(page,theme.sidebar,12);pos(second,24,182,576,132);
        option(second,4,9,OT(@"Разрешить управление через CLI"),cliServer!=nil);
        auto consent=label(second,OT(@"Доступ к устройствам и профилям для локальных программ."),12,muted());
        pos(consent,36,32,520,19);
        option(second,5,69,OT(@"Глобальные сочетания клавиш"),shortcuts!=nil);
        auto keys=label(second,OT(@"⌃⌥⌘O  Открыть редактор        ⌃⌥⌘B  Обход фильтров"),12,muted());
        pos(keys,36,93,520,20);
        auto build=label(page, [@"Overtone  " stringByAppendingString:installedVersion()],12,muted());
        pos(build,30,344,180,22);
        auto help=button(page,OT(@"Диагностика…"),self,@selector(showDiagnostics:));pos(help,224,337,153,34);
        auto update=button(page,OT(@"Проверить обновления…"),self,@selector(checkUpdates:));pos(update,379,337,222,34);
        return;
    }

    NSArray *available=testing?(output?@[output]:@[]):physicalOutputs();
    NSMutableDictionary<NSString *,HEQOutput *> *connected=[NSMutableDictionary new];
    NSMutableOrderedSet *uids=[NSMutableOrderedSet orderedSet];
    if(deviceUID.length && ![deviceUID isEqual:@"offline"])[uids addObject:deviceUID];
    for(HEQOutput *out in available){
        if(!out.uid.length)continue;
        [uids addObject:out.uid];connected[out.uid]=out;
    }
    NSDictionary *known=[preferences dictionaryForKey:@"deviceLabels"]?:@{};
    [uids addObjectsFromArray:[known.allKeys sortedArrayUsingSelector:@selector(compare:)]];
    [uids addObjectsFromArray:[automaticHeadphones.allObjects sortedArrayUsingSelector:@selector(compare:)]];
    auto intro=label(page,OT(@"Автозапуск EQ срабатывает при выборе знакомых Bluetooth-наушников."),12,muted());
    pos(intro,24,12,580,24);
    auto container=scroll(page);pos(container,16,48,592,282);
    auto list=pane(nil,theme.background);pos(list,0,0,568,MAX(275.,uids.count*78.));
    container.documentView=list;
    if(!uids.count)pos(label(list,OT(@"Подключите наушники или выберите выход в macOS."),13,muted()),8,18,545,25);
    NSUInteger index=0;
    for(NSString *uid in uids){
        HEQOutput *out=connected[uid];
        NSDictionary *record=[known[uid] isKindOfClass:NSDictionary.class]?known[uid]:nil;
        NSString *name=out.name.length?out.name:str(record[@"name"]);
        BOOL current=[uid isEqual:deviceUID];
        NSString *detail=out?(current?OT(@"Выбран"):OT(@"Подключён")):OT(@"Не подключён");
        auto card=pane(list,theme.sidebar,10);pos(card,6,78*index++,556,70);
        NSString *caption=name.length?name:OT(@"Аудиовыход");
        auto heading=label(card,caption,14,current?accent():nil,NSFontWeightSemibold);
        heading.toolTip=caption;pos(heading,16,10,336,22);
        NSDictionary *settings=[devices[uid] isKindOfClass:NSDictionary.class]?devices[uid]:nil;
        NSDictionary *saved=current?working:settings[@"working"];
        NSString *profile=validProfile(saved)?nameOf(saved):OT(@"Профиль не выбран");
        auto subline=label(card,[NSString stringWithFormat:@"%@  ·  %@",detail,profile],12,muted());
        subline.toolTip=subline.stringValue;pos(subline,16,37,354,20);
        if([automaticHeadphones containsObject:uid] || (out?out.wireless:[record[@"wireless"] boolValue])){
            NSButton *automatic=[NSButton checkboxWithTitle:OT(@"Автозапуск EQ") target:self action:@selector(changeAutomatic:)];
            automatic.identifier=uid;
            automatic.state=[automaticHeadphones containsObject:uid];
            automatic.enabled=automatic.state || [[preferences arrayForKey:@"usedOutputs"] containsObject:uid];
            if(!automatic.enabled)automatic.toolTip=OT(@"Сначала один раз включите EQ вручную.");
            [card addSubview:automatic];pos(automatic,380,22,170,25);
        }
    }
    auto note=label(page,OT(@"Для смены системного выхода нажмите ⌘D в редакторе."),12,muted());
    pos(note,24,349,400,22);
    auto reload=button(page,OT(@"Обновить"),self,@selector(refreshOptions:));pos(reload,463,343,134,31);
}
- (void)refreshOptions:(id)sender {[settingsWindow reloadOptions];}
- (void)loginSettings:(id)sender {if(!testing)[SMAppService openSystemSettingsLoginItems];}
