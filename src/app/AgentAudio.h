// Included in HEQStudio. Leave the IPC handler before running a modal alert.
// The menu actions also check their session and route after confirmation.
- (void)agentConfirmAudio:(void (^)(void))action {
    HEQSession *owner=session;
    dispatch_source_t server=cliServer;
    NSArray *snapshot=agentSnapshot;
    [NSTimer scheduledTimerWithTimeInterval:0 repeats:NO block:^(NSTimer *) {
        if(!server || self->cliServer!=server || [self agentBusy] || self->session!=owner)return;
        [self agentState];
        if(![snapshot isEqual:self->agentSnapshot] || !isOvertone(outputUID(outputID())))return;
        [self reopen:nil];
        action();
    }];
}

- (BOOL)agentVolumeValid:(NSString *)value {
    NSCharacterSet *digits=[NSCharacterSet characterSetWithCharactersInString:@"0123456789"];
    return value.length && value.length<=3 && [value rangeOfCharacterFromSet:digits.invertedSet].location==NSNotFound &&
           value.integerValue<=100;
}

- (NSDictionary *)agentAudio:(NSString *)command args:(NSArray<NSString *> *)args apply:(BOOL)apply {
    auto fail=[](NSString *reason){return @{@"error":reason};};
    BOOL restart=[command isEqual:@"restart"], list=[command isEqual:@"themes"];
    BOOL select=[command isEqual:@"output"], levelCommand=[command isEqual:@"volume"], themeCommand=[command isEqual:@"theme"];
    BOOL flag=[@[@"eq",@"bypass",@"test",@"mute",@"safety",@"follow",@"automatic",@"menubar"] containsObject:command];
    if(!flag && !restart && !list && !select && !levelCommand && !themeCommand)return nil;
    if(args.count!=((list || restart)?0u:1u))return fail(OT(@"Проверьте число аргументов команды."));
    if(list)return @{@"result":[self availableThemeNames]};

    NSString *target=restart?str(deviceUID):args.firstObject;
    BOOL on=[target isEqual:@"on"];
    if(flag && !on && ![target isEqual:@"off"])return fail(OT(@"Укажите on или off."));
    if(levelCommand && ![self agentVolumeValid:target])return fail(OT(@"Укажите целое число от 0 до 100 процентов."));
    auto result=[&](NSString *outcome,NSString *warning=@""){
        return @{@"result":@{@"state":apply?outcome:@"planned",@"target":target,@"warning":warning,
                             @"confirmationRequired":@([outcome isEqual:@"confirmationRequired"])}};
    };
    if(themeCommand){
        if(![[self availableThemeNames] containsObject:target])return fail(OT(@"Укажите имя из списка themes."));
        if([[self currentThemeName] isEqual:target])return result(@"unchanged");
        if(apply)[self applyThemeNamed:target];
        return result(@"applied");
    }
    if([command isEqual:@"menubar"]){
        BOOL visible=testing?barChoice.state==NSControlStateValueOn:[preferences boolForKey:@"showMenuBarIcon"];
        if(visible==on)return result(@"unchanged");
        if(apply)[self setStatusItemVisible:on];
        return result(@"applied");
    }
    if(stopping || requestedUID || restartUID || changedOutput || closing || confirmingStop)
        return fail(OT(@"Выход меняется. Дождитесь завершения и снова проверьте status."));
    if([command isEqual:@"follow"]){
        if(autoFollow==on)return result(@"unchanged");
        if(apply)[self followDevice:nil];
        return result(@"applied",on?OT(@"При смене выхода EQ сможет продолжить работу на знакомом устройстве."):@"");
    }
    if([command isEqual:@"safety"]){
        if((protect.state==NSControlStateValueOn)==on)return result(@"unchanged");
        if(apply){protect.state=on;[self changeSafety:nil];}
        return result(session?@"requested":@"applied",on?@"":OT(@"Без автозапаса звук может стать громче. Проверьте предусиление."));
    }
    if([command isEqual:@"automatic"]){
        if(!output.wireless || ![output.uid isEqual:deviceUID])return fail(OT(@"Выберите Bluetooth-наушники."));
        if(!testing && !(session?isOvertone(outputUID(outputID())):[deviceUID isEqual:outputUID(outputID())]))
            return fail(OT(@"Системный выход изменился. Снова проверьте status."));
        if([automaticHeadphones containsObject:deviceUID]==on)return result(@"unchanged");
        NSMenu *menu=[self menuForOutputs:@[]];
        NSInteger index=[menu indexOfItemWithTarget:self andAction:@selector(toggleAutomatic:)];
        NSMenuItem *item=index<0?nil:[menu itemAtIndex:index];
        if(!item.enabled)return fail(OT(@"Сначала включите EQ вручную на этих наушниках."));
        if(apply)[self toggleAutomatic:item];
        return result(@"applied",on?OT(@"При следующем выборе этих наушников EQ запустится автоматически."):@"");
    }

    if([command isEqual:@"test"] && ready && session && !session.supportsTestControl)
        return fail(OT(@"Плеер не подтвердил поддержку теста через CLI. Используйте кнопку «Тест» в окне Overtone."));

    // A smoke-test window may change local settings, never a system device.
    if(testing && (apply || ![command isEqual:@"eq"] || on))return fail(OT(@"В режиме проверки системный звук недоступен."));
    if([command isEqual:@"eq"] && !on){
        if(!session){
            if(!resumeUID)return result(@"unchanged");
            if(apply)resumeUID=nil;
            return result(@"applied");
        }
        // Stop stays available during startup and while waiting for Bluetooth.
        if([self needsPauseWarning]){
            if(apply)[self agentConfirmAudio:^{[self togglePower:nil];}];
            return result(@"confirmationRequired",OT(@"Поставьте музыку на паузу и подтвердите остановку в окне. Прямой звук может стать громче."));
        }
        if(apply)[self togglePower:nil];
        return result(@"requested",OT(@"После остановки проверьте системный выход и громкость."));
    }
    auto current=outputID();
    NSString *systemUID=outputUID(current);
    if(outputChange(systemUID)==OutputChange::unavailable || !(session?isOvertone(systemUID):[systemUID isEqual:output.uid]))
        return fail(OT(@"Системный выход изменился. Снова проверьте status."));
    if(select){
        if(!route.enabled)return fail(OT(@"Сейчас нельзя сменить выход. Проверьте status."));
        if(!target.length || !target.UTF8String || isOvertone(target))return fail(OT(@"Укажите UID физического выхода."));
        HEQOutput *next=[HEQOutput device:heq::audio::find(target.UTF8String)];
        if(!next.playable || ![next.uid isEqual:target])
            return fail(OT(@"Укажите UID доступного физического стереовыхода 44,1–96 кГц."));
        if([(session?deviceUID:output.uid) isEqual:target])return result(@"unchanged");
        NSMenuItem *item=[NSMenuItem new];
        item.title=next.name;
        item.representedObject=next.uid;
        if(outputChange(systemUID)==OutputChange::confirm){
            if(apply)[self agentConfirmAudio:^{[self selectOutput:item];}];
            return result(@"confirmationRequired",OT(@"Поставьте музыку на паузу, уменьшите громкость нового устройства и подтвердите смену выхода в окне."));
        }
        if(apply){
            [self selectOutput:item];
            if(![requestedUID isEqual:target])return fail(OT(@"Сменить выход не удалось. Проверьте status."));
        }
        return result(@"requested",OT(@"Сменится системный выход. Поставьте музыку на паузу и уменьшите громкость нового устройства."));
    }
    if([command isEqual:@"eq"] && !session){
        if(!volumeExplained)return fail(OT(@"Для первого запуска уменьшите громкость и нажмите «Включить» в окне Overtone."));
        if(![deviceUID isEqual:systemUID] || ![HEQOutput device:current].playable)
            return fail(OT(@"Выберите физический стереовыход 44,1–96 кГц."));
        if(![NSFileManager.defaultManager fileExistsAtPath:@"/Library/Audio/Plug-Ins/HAL/HALEQ.driver/Contents/Info.plist"])
            return fail(OT(@"Для системной коррекции установите драйвер Overtone и перезагрузите Mac."));
        if(apply){
            NSString *failure=nil;
            [self startSessionFor:deviceUID bypassed:NO failure:&failure];
            if(!session)return fail(failure?:OT(@"Плеер не запустился. Проверьте выход в окне Overtone."));
        }else if(!overtone::players::resolve())return fail(overtone::players::mismatch());
        return result(@"requested",OT(@"Уменьшите громкость. Overtone станет системным выходом."));
    }
    if(!session || !ready || waiting!=Waiting::none)
        return fail(OT(@"Для этой команды дождитесь работающего EQ. Проверьте status."));
    if([command isEqual:@"eq"])return result(@"unchanged");
    if(restart){
        if(![self canRestartHeadphones:session])return fail(OT(@"Перезапуск доступен для работающих Bluetooth-наушников."));
        NSMenuItem *item=[NSMenuItem new];
        item.representedObject=session;
        if(apply)[self agentConfirmAudio:^{[self restartHeadphones:item];}];
        return result(@"confirmationRequired",OT(@"Поставьте музыку на паузу и подтвердите перезапуск в окне. Звук временно пойдёт напрямую."));
    }
    if([command isEqual:@"bypass"]){
        if(swapping==on)return result(@"unchanged");
        if(apply)[self toggleBypass:nil];
        return result(@"requested",OT(@"При переключении фильтров громкость может измениться."));
    }
    if([command isEqual:@"test"]){
        // Never infer a toggle from a delayed event or the tone's duration.
        if(apply)[session send:[(on?@"test 1\n":@"test 0\n") dataUsingEncoding:NSUTF8StringEncoding]];
        return result(@"requested",on?OT(@"Уменьшите громкость. Тестовые сигналы звучат до 8 секунд."):@"");
    }

    // Set an explicit value on the virtual device only. A hardware key or a
    // route change can make the editor's last displayed mute flag obsolete.
    if(levelCommand){
        Float32 before=0, desired=Float32(target.integerValue)/100;
        if(!virtualControl(current,kAudioDevicePropertyVolumeScalar,before) || !std::isfinite(before) || before<0 || before>1)
            return fail(OT(@"Регулятор громкости Overtone недоступен."));
        if(before==desired)return result(@"unchanged");
        if(apply && (outputID()!=current || !virtualControl(current,kAudioDevicePropertyVolumeScalar,desired,true)))
            return fail(OT(@"Не удалось изменить громкость Overtone."));
        if(apply)[self syncVolume];
        return result(@"requested",session.volumeLinked?OT(@"Изменится громкость физического устройства."):OT(@"Громкость изменится только в Overtone."));
    }
    if(![command isEqual:@"mute"])return nil;
    UInt32 before=0, desired=on?1:0;
    if(!virtualControl(current,kAudioDevicePropertyMute,before))return fail(OT(@"Отключение звука Overtone недоступно."));
    if((before!=0)==on)return result(@"unchanged");
    if(apply && (outputID()!=current || !virtualControl(current,kAudioDevicePropertyMute,desired,true)))
        return fail(OT(@"Не удалось изменить состояние звука Overtone."));
    if(apply)[self syncVolume];
    return result(@"requested",on?@"":OT(@"Перед включением звука проверьте громкость."));
}

- (BOOL)smokeAgentAudio {
    if(!testing || preferences || session || output || deviceUID)return NO;
    if(outputChange(@"")!=OutputChange::unavailable || outputChange(nil)!=OutputChange::unavailable ||
       outputChange(@(heq::audio::testUID))!=OutputChange::confirm || outputChange(@"pair-A")!=OutputChange::direct)return NO;
    auto request=[&](NSString *cmd,NSArray *args,BOOL apply=NO){
        return [self agentRequest:@{@"command":cmd,@"args":args,@"apply":@(apply),@"revision":agentRevision}];
    };
    NSString *token=agentRevision;
    NSData *sent=outgoing;
    if(![self agentVolumeValid:@"0"] || ![self agentVolumeValid:@"100"])return NO;
    for(NSString *bad in @[@"-1",@"101",@"1.5",@"NaN",@"",@"+1",@"10%"])
        if([self agentVolumeValid:bad] || !request(@"volume",@[bad])[@"error"])return NO;
    for(NSString *cmd in @[@"eq",@"mute",@"test",@"bypass",@"follow",@"automatic",@"menubar",@"safety"])
        if(!request(cmd,@[@"toggle"])[@"error"] || !request(cmd,@[])[@"error"])return NO;
    if(!request(@"restart",@[@"on"])[@"error"] || !request(@"output",@[@"unknown"])[@"error"] ||
       !request(@"automatic",@[@"on"])[@"error"] || !request(@"theme",@[@"../missing"])[@"error"])return NO;
    NSArray *names=request(@"themes",@[])[@"result"];
    if(![names containsObject:@"Overtone"] || ![names containsObject:@"Catppuccin Latte"])return NO;
    NSDictionary *plan=request(@"safety",@[@"off"])[@"result"];
    if(![plan[@"state"] isEqual:@"planned"] || ![plan[@"warning"] length] || !protect.state ||
       ![token isEqual:agentRevision] || outgoing!=sent)return NO;
    auto set=[&](NSString *cmd,NSString *value,NSString *expected=@"applied"){
        return [request(cmd,@[value],YES)[@"result"][@"state"] isEqual:expected];
    };
    if(!set(@"safety",@"off") || protect.state || !set(@"safety",@"on") || !protect.state ||
       !set(@"follow",@"on") || !set(@"follow",@"on",@"unchanged") || !autoFollow ||
       !set(@"follow",@"off") || autoFollow || !set(@"menubar",@"on") || !barChoice.state ||
       !set(@"menubar",@"off") || barChoice.state || barItem || !set(@"theme",@"Catppuccin Latte") ||
       ![[self currentThemeName] isEqual:@"Catppuccin Latte"] || !set(@"theme",@"Overtone"))return NO;

    output=[HEQOutput new];output.wireless=YES;
    output.uid=deviceUID=resumeUID=@"simulated-pair";
    [automaticHeadphones addObject:deviceUID];
    if(!request(@"automatic",@[@"off"])[@"result"] || !resumeUID ||
       !set(@"automatic",@"off") || resumeUID || [automaticHeadphones containsObject:deviceUID] ||
       !request(@"automatic",@[@"on"])[@"error"])return NO;
    output=nil;deviceUID=nil;[self hint];

    // The same stop preview must require confirmation for software volume
    // and stay available without a dialog during a Bluetooth interruption.
    session=[HEQSession new];ready=YES;
    NSDictionary *legacy=request(@"status",@[])[@"result"];
    if([legacy[@"testSupported"] boolValue] || legacy[@"testActive"]!=NSNull.null ||
       ![request(@"test",@[@"off"],YES)[@"error"] isEqual:OT(@"Плеер не подтвердил поддержку теста через CLI. Используйте кнопку «Тест» в окне Overtone.")])return NO;
    session.supportsTestControl=YES;
    NSDictionary *modern=request(@"status",@[])[@"result"];
    if(![modern[@"testSupported"] boolValue] || ![modern[@"testActive"] isEqual:@NO])return NO;
    plan=request(@"eq",@[@"off"])[@"result"];
    if(![plan[@"confirmationRequired"] boolValue] || stopping)return NO;
    ready=NO;waiting=Waiting::device;
    plan=request(@"eq",@[@"off"])[@"result"];
    if(!plan || [plan[@"confirmationRequired"] boolValue] || stopping)return NO;
    session=nil;waiting=Waiting::none;
    [self agentState];
    printf("PASS agent audio previews, legacy test controls, stop safeguards, settings and themes. Audio inactive.\n");
    return YES;
}
