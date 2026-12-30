// Included in HEQStudio. A preview never replaces outgoing, so a restart
// always starts with the editor's own settings.
- (BOOL)profileStudioCurrent {
    HEQProfileStudio *p=profileStudio;
    return p && p.owner==session && (!session || ready) && !stopping && !closing &&
        !requestedUID && !restartUID && !changedOutput && p.bypassed==swapping &&
        [p.uid isEqual:deviceUID] && p.source==base && p.edited==working &&
        (testing || [p.systemUID isEqual:outputUID(outputID())]);
}

- (void)closeProfileStudio:(BOOL)restore {
    HEQProfileStudio *p=profileStudio;
    if(!p)return;
    profileStudio=nil;
    p.onListen=nil;p.onFinish=nil;
    // WAIT keeps the same Player alive. Replace the preview there too,
    // before the headphones return. Never write to a replacement session.
    if(restore && p.preview && p.owner==session && !stopping && !changedOutput && p.bypassed==swapping)
        [session send:outgoing];
    if(!testing)[window endSheet:p];
}

- (void)checkProfileStudio {
    if(profileStudio && ![self profileStudioCurrent])[self closeProfileStudio:YES];
}

- (void)finishProfileStudio:(NSDictionary *)result copyName:(NSString *)name {
    if(![self profileStudioCurrent] || !validProfile(result)){
        [self closeProfileStudio:YES];return;
    }
    if(name){
        if(heq::studio::taken(name,favorites)){
            [profileStudio showError:@"Это имя уже есть в «Моих». Введите новое имя для копии."];return;
        }
        NSMutableDictionary *saved=[result mutableCopy];saved[@"name"]=name;
        [self rememberVersion:saved];
        [favorites insertObject:[saved copy] atIndex:0];
        [preferences setObject:favorites forKey:@"favorites"];
        favoritesIndex=libraryIndex(favorites);
        [self closeProfileStudio:YES];
        if(scope.selectedSegment==1)[self filterLibrary:nil];
        return;
    }
    [self closeProfileStudio:NO];
    NSDictionary *prior=working;
    working=result;gesture=nil;selected=-1;
    [self record:prior];[self refresh];
}

- (void)showProfileStudio:(id)sender {
    if(profileStudio || window.attachedSheet || ![window makeFirstResponder:nil] ||
       [self agentBusy] || !validProfile(base) || !validProfile(working)){NSBeep();return;}
    NSString *routeUID=testing?deviceUID:outputUID(outputID());
    if(stopping || requestedUID || restartUID || changedOutput || (session && !ready) ||
       (!testing && (session?!isOvertone(routeUID):![routeUID isEqual:output.uid]))){
        alert(@"Выход меняется",@"Дождитесь подключения или выберите другой выход по ⌘D.");return;
    }
    profileStudio=[[HEQProfileStudio alloc]initWithSource:base edited:working level:correction
        copyName:heq::studio::copyName(working,favorites)];
    profileStudio.owner=session;profileStudio.bypassed=swapping;
    profileStudio.uid=deviceUID;profileStudio.systemUID=routeUID;
    profileStudio.appearance=window.appearance;
    __weak HEQStudio *weak=self;
    profileStudio.onListen=^(NSData *data){
        HEQStudio *host=weak;
        if(![host profileStudioCurrent]){[host closeProfileStudio:YES];return;}
        [host->session send:data];
    };
    profileStudio.onFinish=^(NSDictionary *profile,NSString *name){
        [weak finishProfileStudio:profile copyName:name];
    };
    [profileStudio updateTone:NO];
    if(!testing){
        if(!window.visible)[window makeKeyAndOrderFront:nil];
        [window beginSheet:profileStudio completionHandler:nil];
    }
}

- (BOOL)smokeProfileStudio {
    if(!testing || preferences || session || deviceUID || favorites.count || back.count || forward.count)return NO;
    deviceUID=@"studio-test";
    [self change:@"preamp" value:@(-6) continuous:NO];
    NSDictionary *before=working;
    NSData *packet=outgoing;
    session=[HEQSession new];ready=YES;
    [self showProfileStudio:nil];
    HEQProfileStudio *panel=profileStudio;
    if(![panel exerciseControls] || profileStudio || working!=before || outgoing!=packet ||
       back.count!=1 || favorites.count!=1 || [favorites[0][@"bands"] count]!=1)return NO;
    [self showProfileStudio:nil];
    [profileStudio selectSide:0];
    if(!profileStudio.preview)return NO;
    ready=NO;[self syncSession];
    if(profileStudio || working!=before || back.count!=1)return NO;
    session=nil;
    [self showProfileStudio:nil];
    if(!profileStudio || profileStudio.owner || profileStudio.preview)return NO;
    NSDictionary *edit=heq::studio::variant(working,{0,2});
    [self finishProfileStudio:edit copyName:nil];
    if(working!=edit || back.count!=2)return NO;
    [self undo:nil];
    if(working!=before || forward.count!=1)return NO;
    [self showProfileStudio:nil];
    deviceUID=@"other";[self finishProfileStudio:edit copyName:nil];
    if(profileStudio || working!=before || forward.count!=1)return NO;
    deviceUID=nil;[favorites removeAllObjects];favoritesIndex=libraryIndex(favorites);
    [self activate:flat()];
    return !session && !back.count && !forward.count;
}
