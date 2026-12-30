// Included in HEQStudio. The opt-in and all model changes stay on the main queue.
- (void)setCLIEnabled:(BOOL)enabled {
    if(enabled && !cliServer) {
        __weak HEQStudio *weak=self;
        cliServer=overtone::ipc::serve(^NSDictionary *(NSDictionary *q){
            HEQStudio *studio=weak;
            return studio && studio->cliServer && !studio->closing?[studio agentRequest:q]:nil;
        });
        if(!cliServer)alert(OT(@"CLI недоступен"),OT(@"Не удалось открыть локальный канал. Перезапустите приложение."));
    } else if(!enabled && cliServer) {
        overtone::ipc::stop(cliServer);cliServer=nil;
        agentSnapshot=nil;
    }
    cliChoice.state=cliServer?NSControlStateValueOn:NSControlStateValueOff;
}
- (void)toggleCLI:(id)sender {
    if(!cliServer && !approve(OT(@"Разрешить управление через CLI?"),
        OT(@"Локальные программы вашей учётной записи смогут читать профили, менять звук, громкость и выход. Отключить доступ можно здесь же."),OT(@"Разрешить")))return;
    [self setCLIEnabled:!cliServer];
    [preferences setBool:cliServer!=nil forKey:@"enableCLI"];
}
- (BOOL)smokeIPC {
    using namespace overtone::ipc;
    // A separate endpoint per process. No access to another running editor.
    NSString *demo=@"https://squig.link/?eqModel=Demo&eqTarget=Flat&eqFilters=djI7MCwwLDEwMDAsMSwtMzsxLDEsMTA1LDAuNzA3LDUuNTswLDAsMCwwLDA";
    NSDictionary *imported=HEQParseText(demo,nullptr).firstObject;
    if(!imported)return NO;
    auto server=serve(^NSDictionary *(NSDictionary *q){return [self agentRequest:q];});
    if(!server)return NO;
    __block BOOL done=NO, passed=NO;
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{
        NSDictionary *status=request(getpid(),@{@"command":@"status",@"args":@[],@"apply":@NO});
        NSDictionary *plan=request(getpid(),@{@"command":@"import",@"args":@[],@"apply":@NO,@"data":imported});
        NSDictionary *expired=request(getpid(),@{@"command":@"import",@"args":@[],@"apply":@YES,
            @"revision":status[@"revision"]?:@"",@"data":imported},milliseconds()-1);
        NSDictionary *bad=request(getpid(),@{@"command":@"reset",@"args":@[],@"apply":@YES,@"revision":@"stale"});
        dispatch_async(dispatch_get_main_queue(),^{
            passed=[status[@"ok"] boolValue] && status[@"result"][@"profile"] &&
                   [plan[@"ok"] boolValue] && [plan[@"revision"] isEqual:status[@"revision"]] &&
                   [plan[@"result"][@"profile"] isEqual:imported] && [self->working isEqual:flat()] &&
                   [expired[@"error"] isEqual:OT(@"Срок команды истёк. Повторите предпросмотр.")] &&
                   ![bad[@"ok"] boolValue] && bad[@"error"];
            done=YES;
        });
    });
    auto end=std::chrono::steady_clock::now()+std::chrono::seconds(9);
    while(!done && std::chrono::steady_clock::now()<end)
        [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.01]];
    stop(server);
    if(passed)puts("PASS CLI local socket, editor status and stale revision");
    return passed;
}
