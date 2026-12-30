// Included in HEQStudio. Both readers build a fresh allowlisted snapshot.
// Never copy agentState, whose profile, device and route fields are private.
- (NSDictionary *)diagnosticFacts {
    using namespace overtone::diagnostics;
    NSDictionary *probe=testing?@{
        @"appBuild":@7,@"driver":@{@"build":@6,@"manifestFound":@YES,@"deviceFound":@YES,
                                    @"outputs":@2,@"inputs":@0,@"rateHz":@48000},
        @"bridgeFilesFound":@YES,@"playerSignatureMatches":@YES,
        @"route":@{@"default":session?@"overtone":@"unknown",@"alerts":@"other",
                   @"target":output.wireless?@"bluetooth":@"unknown",@"rateHz":frequency(output.rate),
                   @"overtoneMuted":NSNull.null}
    }:inspect(session?deviceUID:output.uid);
    NSString *player=stopping?@"stopping":requestedUID || changedOutput?@"switching":!session?@"stopped":
        waiting==Waiting::device?@"waitDevice":waiting==Waiting::stereo?@"waitStereo":ready?@"ready":@"starting";
    BOOL active=[player isEqual:@"ready"];
    BOOL canRestart=active && [self canRestartHeadphones:session] &&
        [probe[@"route"][@"default"] isEqual:@"overtone"] && [probe[@"route"][@"target"] isEqual:@"bluetooth"];
    NSMutableDictionary *facts=[probe mutableCopy];
    [facts addEntriesFromDictionary:@{
        @"player":player,@"bridge":active?@"confirmedAtReady":@"unverified",
        @"volumeLinked":active && diagnosticHistory.volumeKnown?@(session.volumeLinked):(id)NSNull.null,
        @"deviceSilenceDetected":active && output.wireless?@(headphonesSilent):(id)NSNull.null,
        @"audibility":@"unknown",@"canRequestRestart":@(canRestart),
        @"counters":active?diagnosticHistory.counters():NSNull.null,@"events":diagnosticHistory.recent()
    }];
    facts[@"suggestion"]=suggestion(facts);
    return [facts copy];
}
- (void)refreshDiagnostics:(id)sender {
    [diagnosticsPanel displayFacts:[self diagnosticFacts] owner:session];
}
- (void)showDiagnostics:(id)sender {
    if(!diagnosticsPanel)diagnosticsPanel=[[HEQDiagnosticsPanel alloc]initWithTarget:self
        refresh:@selector(refreshDiagnostics:) restart:@selector(requestDiagnosticRestart:)];
    diagnosticsPanel.appearance=window.appearance;
    [self refreshDiagnostics:nil];
    if(!testing)[diagnosticsPanel makeKeyAndOrderFront:nil];
}
- (void)requestDiagnosticRestart:(id)sender {
    HEQSession *owner=diagnosticsPanel.owner;
    if(!testing && [self canRestartHeadphones:owner] && isOvertone(outputUID(outputID()))){
        NSMenuItem *item=[NSMenuItem new];item.representedObject=owner;
        [self restartHeadphones:item];
    }
    [self refreshDiagnostics:nil];
}

// Offline. Use the real AppKit controls and JSON handler without opening a
// window, changing the user's pasteboard, starting a player or querying HAL.
- (BOOL)smokeDiagnostics {
    using namespace overtone::diagnostics;
    if(!testing || session || output || deviceUID)return NO;
    if(![buildNumber(@"7") isEqual:@7] || buildNumber(@"7-private")!=NSNull.null ||
       buildNumber(nil)!=NSNull.null || buildNumber(@"9999999")!=NSNull.null)return NO;
    History log;
    for(NSUInteger i=0;i<=History::limit;i++)log.record(i?Event::ready:Event::start);
    if(log.recent().count!=History::limit || [log.recent() containsObject:@"start"])return NO;
    log.meter(12,3,1,1);
    if(![log.counters(2)[@"recent"] boolValue] || [log.counters(2*NSEC_PER_SEC+1)[@"recent"] boolValue])return NO;
    for(int result:{0,3,7,8}){
        log.meter(1,1,1);log.ended(result);
        if(log.counters()!=NSNull.null)return NO;
    }
    auto doctor=[&](NSArray *args=@[],BOOL apply=NO){
        return [self agentRequest:@{@"command":@"doctor",@"args":args,@"apply":@(apply),@"revision":agentRevision}];
    };
    NSData *before=outgoing;
    NSDictionary *idle=doctor();
    if(![idle[@"result"][@"player"] isEqual:@"stopped"] || idle[@"result"][@"counters"]!=NSNull.null ||
       ![idle[@"result"][@"bridge"] isEqual:@"unverified"] || ![idle[@"revision"] isEqual:doctor()[@"revision"]] ||
       !doctor(@[@"restart"])[@"error"] || !doctor(@[],YES)[@"error"])return NO;
    output=[HEQOutput new];output.uid=deviceUID=@"private-device";output.name=@"private-name";
    output.wireless=output.playable=YES;output.rate=48000;
    session=[HEQSession new];
    diagnosticHistory.record(Event::start);
    [self handle:@"VOLUME LINKED"];[self handle:@"READY"];
    NSString *previousTip=meter.toolTip;
    NSRect previousFrame=level.frame;
    [self handle:@"METER 0.235 120 3 5"];
    if(!session.meterHidden || !NSEqualRects(previousFrame,level.frame) || ![str(meter.toolTip) isEqual:str(previousTip)])return NO;
    [self showDiagnostics:nil];
    NSDictionary *facts=doctor()[@"result"];
    NSString *json=[[NSString alloc]initWithData:overtone::ipc::encode(facts) encoding:NSUTF8StringEncoding];
    if(!json.length || [json containsString:@"private-"] || [diagnosticsPanel.reportText containsString:@"private-"] ||
       ![diagnosticsPanel.reportText containsString:@"120"] || facts[@"profile"] || facts[@"systemUID"] ||
       diagnosticsPanel.owner!=session || ![facts[@"bridge"] isEqual:@"confirmedAtReady"] ||
       ![facts[@"audibility"] isEqual:@"unknown"] || ![facts[@"volumeLinked"] isEqual:@YES] ||
       ![facts[@"counters"][@"blocks"] isEqual:@120] || ![facts[@"counters"][@"underruns"] isEqual:@3] ||
       ![facts[@"counters"][@"drops"] isEqual:@5])return NO;
    [self handle:@"WAIT DEVICE"];
    if(diagnosticsPanel.owner || doctor()[@"result"][@"counters"]!=NSNull.null)return NO;
    [self handle:@"WAIT STEREO"];[self handle:@"READY"];
    facts=doctor()[@"result"];
    if(facts[@"counters"]!=NSNull.null || facts[@"volumeLinked"]!=NSNull.null || diagnosticsPanel.owner)return NO;
    [self handle:@"METER 0.100 124 3 5"];[self handle:@"STOP"];
    if(doctor()[@"result"][@"counters"]!=NSNull.null || stopping || restartUID || before!=outgoing)return NO;
    session=nil;output=nil;deviceUID=nil;ready=changedOutput=NO;
    diagnosticHistory.ended(0);[self syncSession];[self agentState];
    puts("PASS doctor read-only JSON, anonymized AppKit report, bounded events and session transitions.");
    return YES;
}
