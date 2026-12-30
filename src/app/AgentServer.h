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
    if(!imported){fputs("FAIL IPC test fixture\n",stderr);return NO;}
    auto server=serve(^NSDictionary *(NSDictionary *q){return [self agentRequest:q];});
    if(!server){fprintf(stderr,"FAIL IPC listener (%d)\n",errno);return NO;}
    // The real CLI runs while AppKit is processing events. Let pending
    // startup notifications settle before measuring short request deadlines.
    [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.05]];
    __block BOOL done=NO, passed=NO;
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{
        NSDictionary *status=request(getpid(),@{@"command":@"status",@"args":@[],@"apply":@NO});
        NSDictionary *plan=request(getpid(),@{@"command":@"import",@"args":@[],@"apply":@NO,@"data":imported});
        NSDictionary *expired=request(getpid(),@{@"command":@"import",@"args":@[],@"apply":@YES,
            @"revision":status[@"revision"]?:@"",@"data":imported},milliseconds()-1);
        NSDictionary *bad=request(getpid(),@{@"command":@"reset",@"args":@[],@"apply":@YES,@"revision":@"stale"});
        dispatch_async(dispatch_get_main_queue(),^{
            // Never print a profile or an identifier to the CI log.
            auto check=[](bool condition,const char *stage,NSDictionary *r){
                if(!condition)fprintf(stderr,"FAIL IPC %s: %s\n",stage,[str(r[@"error"]) UTF8String]);
                return condition;
            };
            passed=check([status[@"ok"] boolValue] && status[@"result"][@"profile"],"status",status) &&
                check([plan[@"ok"] boolValue],"import preview",plan) &&
                check([plan[@"revision"] isEqual:status[@"revision"]],"preview revision",plan) &&
                check([plan[@"result"][@"profile"] isEqual:imported],"import round trip",plan) &&
                check([self->working isEqual:flat()],"preview changed editor",nil) &&
                check([expired[@"error"] isEqual:OT(@"Срок команды истёк. Повторите предпросмотр.")],"expired request",expired) &&
                check(![bad[@"ok"] boolValue] && bad[@"error"],"stale revision",bad);
            done=YES;
        });
    });
    auto end=std::chrono::steady_clock::now()+std::chrono::seconds(9);
    while(!done && std::chrono::steady_clock::now()<end)
        [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.01]];
    stop(server);
    if(!done)fputs("FAIL IPC main queue timeout\n",stderr);
    if(passed)puts("PASS CLI local socket, editor status and stale revision");
    return passed;
}
