// Included in HEQStudio. The guide can only show information or focus search.
// Neither path starts the player or changes the selected output.
- (NSAlert *)welcomeForInstallation:(BOOL)installed registered:(BOOL)registered {
    NSAlert *guide=[NSAlert new];
    guide.messageText=OT(@"Первый запуск Overtone");
    NSString *steps=OT(@"1. Подключите наушники и выберите выход по ⌘D.\n\n2. Выберите предложенный профиль или найдите свою модель. Можно начать с ровной АЧХ.\n\n3. Уменьшите громкость. Нажмите ⌘R, чтобы включить EQ. Сравните звучание по ⌘B. Перед остановкой поставьте музыку на паузу и снова нажмите ⌘R.");
    if(!installed)steps=OT(@"Пока доступен редактор. Для системного звука установите Overtone вместе с драйвером и перезагрузите Mac.\n\nВыберите модель в каталоге или откройте файл через ⌘O. Изменения видны на графике.");
    else if(!registered)steps=OT(@"macOS пока не видит выход Overtone. После первой установки перезагрузите Mac. Если вы уже перезагрузились, откройте «Звук → Диагностика звука…».\n\nПрофили и график доступны без подключения к драйверу.");
    guide.informativeText=steps;
    [guide addButtonWithTitle:OT(@"Найти профиль")];
    [guide addButtonWithTitle:OT(@"Закрыть")].keyEquivalent=@"\033";
    return guide;
}
- (void)quickStart:(id)sender {
    if(testing || closing || window.attachedSheet || [self agentBusy])return;
    BOOL installed=[NSFileManager.defaultManager fileExistsAtPath:@"/Library/Audio/Plug-Ins/HAL/HALEQ.driver/Contents/Info.plist"];
    NSAlert *guide=[self welcomeForInstallation:installed registered:installed && heq::audio::find(heq::audio::testUID)];
    [self reopen:nil];
    [guide beginSheetModalForWindow:window completionHandler:^(NSModalResponse answer){
        if(answer==NSAlertFirstButtonReturn && !self->closing){
            self->scope.selectedSegment=0;[self filterLibrary:nil];[self->window makeFirstResponder:self->search];
        }
    }];
    [preferences setBool:YES forKey:@"seenQuickStart"];
}
- (BOOL)smokeWelcome {
    if(!testing || session || preferences)return NO;
    NSAlert *absent=[self welcomeForInstallation:NO registered:NO];
    NSAlert *waitingForHAL=[self welcomeForInstallation:YES registered:NO];
    NSAlert *available=[self welcomeForInstallation:YES registered:YES];
    return absent.buttons.count==2 && [absent.buttons.lastObject.keyEquivalent isEqual:@"\033"] && [absent.informativeText containsString:@"⌘O"] &&
        ![waitingForHAL.informativeText containsString:@"⌘R"] &&
        [available.informativeText containsString:@"⌘D"] && [available.informativeText containsString:@"⌘B"] &&
        [available.informativeText containsString:@"⌘R"] && !session;
}
