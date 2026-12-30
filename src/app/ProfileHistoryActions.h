// Included in HEQStudio. Use the output associated with the editor, including
// during the interval between a HAL change and the next poll.
- (NSArray *)savedVersions {
    return overtone::versions::entries([preferences dictionaryForKey:@"profileHistory"],deviceUID);
}
- (void)rememberVersion:(NSDictionary *)p {
    if(testing || !deviceUID.length || !validProfile(p))return;
    NSMutableDictionary *all=[[preferences dictionaryForKey:@"profileHistory"] mutableCopy]?:[NSMutableDictionary new];
    NSArray *saved=overtone::versions::entries(all,deviceUID,p);
    if([saved.firstObject[@"profile"] isEqual:[self savedVersions].firstObject[@"profile"]])return;
    all[deviceUID]=saved;
    [preferences setObject:all forKey:@"profileHistory"];
}
- (BOOL)versionMatches:(NSString *)uid edited:(NSDictionary *)edited session:(HEQSession *)owner route:(NSString *)routeUID {
    if(![uid isEqual:deviceUID] || working!=edited || session!=owner || stopping || closing ||
       changedOutput || restartUID || requestedUID || (session && !ready) || [self agentBusy])return NO;
    if(testing)return YES;
    NSString *now=outputUID(outputID());
    return [now isEqual:routeUID] && (session?isOvertone(now):
        ([now isEqual:uid] || ([uid isEqual:@"offline"] && !now.length)));
}
- (void)restoreSettings:(NSDictionary *)p {
    NSDictionary *next=overtone::versions::restore(working,p);
    if(!next || !profileChanges(working,next).count)return;
    NSDictionary *before=working;
    working=next;gesture=nil;selected=-1;
    [self record:before];[self refresh];[self persist];
}
- (void)showVersions:(id)sender {
    if(![window makeFirstResponder:nil] || [self agentBusy])return;
    NSString *uid=deviceUID,*routeUID=outputUID(outputID());
    NSDictionary *edited=working;
    HEQSession *owner=session;
    NSArray *versions=[self savedVersions];
    if(!versions.count){
        alert(OT(@"История версий"),OT(@"Здесь появятся предыдущие настройки для этого выхода после первой правки."));return;
    }
    NSAlert *a=[NSAlert new];
    a.messageText=OT(@"История версий");
    a.informativeText=[NSString stringWithFormat:OT(@"Выход — %@. Выберите версию, чтобы сравнить её с текущими настройками."),output.name?:@"—"];
    NSPopUpButton *list=[[NSPopUpButton alloc]initWithFrame:NSMakeRect(0,0,450,28) pullsDown:NO];
    for(NSDictionary *item in versions){
        NSString *time=[NSDateFormatter localizedStringFromDate:item[@"date"] dateStyle:NSDateFormatterMediumStyle timeStyle:NSDateFormatterMediumStyle];
        NSString *caption=[NSString stringWithFormat:OT(@"%@  ·  %@  ·  %@ дБ"),time,nameOf(item[@"profile"]),num([item[@"profile"][@"preamp"] doubleValue])];
        [list.menu addItemWithTitle:caption action:nullptr keyEquivalent:@""];
    }
    [list selectItemAtIndex:0];a.accessoryView=list;a.window.initialFirstResponder=list;
    [a addButtonWithTitle:OT(@"Сравнить")];[a addButtonWithTitle:OT(@"Отмена")];[a addButtonWithTitle:OT(@"Очистить историю…")];
    auto answer=[a runModal];
    if(answer==NSAlertThirdButtonReturn){
        if(approve(OT(@"Очистить историю для этого выхода?"),OT(@"Сохранённые профили останутся в «Моих»."), OT(@"Очистить")) &&
           [uid isEqual:deviceUID] && [versions isEqual:[self savedVersions]]){
            NSMutableDictionary *all=[[preferences dictionaryForKey:@"profileHistory"] mutableCopy];
            [all removeObjectForKey:uid];[preferences setObject:all forKey:@"profileHistory"];
        }
        return;
    }
    if(answer!=NSAlertFirstButtonReturn || list.indexOfSelectedItem<0)return;
    NSDictionary *p=versions[list.indexOfSelectedItem][@"profile"];
    auto diff=profileChanges(edited,p);
    if(!diff.count){alert(OT(@"История версий"),OT(@"Параметры фильтров и предусиление совпадают с текущими."));return;}
    NSAlert *confirm=[NSAlert new];
    confirm.messageText=[NSString stringWithFormat:OT(@"Применить параметры «%@» к «%@»?"),nameOf(p),nameOf(edited)];
    confirm.informativeText=OT(@"Изменятся полосы и предусиление. Уменьшите громкость перед применением. Для отмены нажмите ⌘Z.");
    confirm.accessoryView=[self changesTable:diff];
    [confirm addButtonWithTitle:OT(@"Отмена")];[confirm addButtonWithTitle:OT(@"Восстановить")];
    if([confirm runModal]!=NSAlertSecondButtonReturn)return;
    if(![self versionMatches:uid edited:edited session:owner route:routeUID]){
        alert(OT(@"Профиль или выход изменился"),OT(@"Откройте историю заново."));return;
    }
    [self restoreSettings:p];
}
- (BOOL)smokeVersions {
    if(!testing || preferences || deviceUID || session)return NO;
    NSDictionary *store=@{@"a":@[@"invalid"]};
    for(int i=0;i<20;i++){
        NSMutableDictionary *p=[flat() mutableCopy];p[@"preamp"]=@(-i);
        store=@{@"a":overtone::versions::entries(store,@"a",p)};
    }
    NSData *data=[NSPropertyListSerialization dataWithPropertyList:store format:NSPropertyListBinaryFormat_v1_0 options:0 error:nullptr];
    NSDictionary *read=[NSPropertyListSerialization propertyListWithData:data options:0 format:nullptr error:nullptr];
    NSArray *saved=overtone::versions::entries(read,@"a");
    if(saved.count!=16 || overtone::versions::entries(read,@"b").count ||
       [saved.firstObject[@"profile"][@"preamp"] intValue]!=-19)return NO;
    deviceUID=@"a";NSDictionary *original=working;
    if([self versionMatches:@"b" edited:working session:nil route:@"a"] ||
       ![self versionMatches:@"a" edited:working session:nil route:@"a"])return NO;
    BOOL muteState=isMuted;
    [self restoreSettings:example()];
    if(![nameOf(working) isEqual:nameOf(original)] || base!=original || back.count!=1 ||
       isMuted!=muteState || profileChanges(working,example()).count)return NO;
    [self undo:nil];deviceUID=nil;[forward removeAllObjects];
    return working==original && !back.count;
}
