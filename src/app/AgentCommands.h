// Included in HEQStudio. Requests run on the main thread, next to the editor.
// A preview and its commit both validate the complete prospective profile.
- (BOOL)agentBusy {
    if(closing || loading || confirmingStop || gesture || refreshing || NSApp.modalWindow ||
       graph.draggingBand || preSlider.trackingGain ||
       window.attachedSheet || pre.currentEditor)return YES;
    for(HEQBandRow *r in rows)
        if(r.gain.trackingGain || r.freq.currentEditor || r.db.currentEditor || r.quality.currentEditor)return YES;
    return NO;
}

- (NSDictionary *)agentOutput:(HEQOutput *)out {
    NSString *uid=str(out.uid);
    return @{@"uid":uid,@"name":str(out.name),@"rate":@(std::isfinite(out.rate)?out.rate:0),
             @"wireless":@(out.wireless),@"playable":@(out.playable),@"selected":@([uid isEqual:deviceUID]),
             @"automatic":@([automaticHeadphones containsObject:uid])};
}

- (NSDictionary *)agentLevels:(NSDictionary *)profile {
    EQConfig c=config(profile);
    double recommended=heq::studio::cachedPreamp(c);
    double effective=protect.state?std::min(c.preamp,std::max(-40.,recommended)):c.preamp;
    NSMutableArray *warnings=[NSMutableArray new];
    if(displayWarning(profile).length)[warnings addObject:displayWarning(profile)];
    if(effective>recommended+0.001)[warnings addObject:OT(@"Мало запаса по уровню. Уменьшите предусиление.")];
    if([self needsPauseWarning])[warnings addObject:OT(@"Громкость меняется только в Overtone. Перед остановкой поставьте музыку на паузу.")];
    if(headphonesSilent)[warnings addObject:OT(@"Звук отключён на самом устройстве.")];
    return @{@"profile":profile,@"safety":@(protect.state==NSControlStateValueOn),
             @"recommendedPreamp":@(recommended),@"effectivePreamp":@(effective),@"warnings":warnings};
}

- (NSDictionary *)agentState {
    // Read current controls without setting UI values during a preview.
    auto current=testing?0:outputID();
    NSString *routeUID=testing?str(deviceUID):outputUID(current);
    auto d=ready && !stopping && !requestedUID?current:0;
    Float32 scalar=volume.floatValue;
    UInt32 flag=isMuted;
    BOOL canSetVolume=testing?volume.enabled:virtualControl(d,kAudioDevicePropertyVolumeScalar,scalar)
        && std::isfinite(scalar) && scalar>=0 && scalar<=1;
    BOOL canMute=testing?mute.enabled:virtualControl(d,kAudioDevicePropertyMute,flag);
    NSMutableDictionary *status=[[self agentLevels:working] mutableCopy];
    NSMutableArray *suggested=[NSMutableArray new];
    for(NSDictionary *p in suggestions)
        [suggested addObject:@{@"id":p[@"id"],@"name":nameOf(p),@"details":detail(p)}];
    [status addEntriesFromDictionary:@{
        @"state":state.stringValue,@"running":@(session!=nil),@"ready":@(ready),@"stopping":@(stopping),
        @"waiting":waiting==Waiting::device?@"device":waiting==Waiting::stereo?@"stereo":@"none",
        @"bypass":@(swapping),@"testSupported":@(session.supportsTestControl),
        @"testActive":session && !session.supportsTestControl?(id)NSNull.null:@(ready && !stopping && session.testActive),
        @"output":[self agentOutput:output],@"suggestions":suggested,@"systemUID":routeUID,@"requestedUID":str(requestedUID),
        @"volume":canSetVolume?@(round(100*scalar)):(id)NSNull.null,
        @"muted":canMute?@(flag!=0):(id)NSNull.null,@"volumeLinked":@(session.volumeLinked),
        @"headphonesSilent":@(headphonesSilent),@"follow":@(autoFollow),
        @"menuBar":@(testing?barChoice.state==NSControlStateValueOn:[preferences boolForKey:@"showMenuBarIcon"]),
        @"theme":[self currentThemeName],
        @"dirty":@(![working isEqual:base]),@"undo":@(back.count>0),@"redo":@(forward.count>0)
    }];
    // Copy mutable collections. Two edits can have the same visible undo
    // availability but different undo targets. Do not round volume for this test.
    NSArray *snapshot=@[status,base,[back copy],[forward copy],[favorites copy],[automaticHeadphones copy],
        str(deviceUID),str(resumeUID),str(restartUID),@(canSetVolume?scalar:0),@(volumeExplained),@(changedOutput),
        [NSValue valueWithPointer:(__bridge void *)session]];
    if(![snapshot isEqual:agentSnapshot]){
        agentSnapshot=snapshot;
        agentRevision=NSUUID.UUID.UUIDString;
    }
    return status;
}

- (NSString *)agentID:(NSDictionary *)profile saved:(BOOL)saved {
    if(saved)return [@"saved:" stringByAppendingString:nameOf(profile)];
    return profile[@"id"] ?: (profile==catalog.firstObject?@"builtin:flat":@"builtin:example");
}

- (NSDictionary *)agentProfile:(NSString *)identifier {
    BOOL saved=[identifier hasPrefix:@"saved:"];
    for(NSDictionary *p in saved?favorites:catalog)
        if([[self agentID:p saved:saved] isEqual:identifier])return p;
    return nil;
}

- (NSArray *)agentSearch:(NSString *)text {
    const auto query=libraryText(text);
    std::vector<std::pair<int,size_t>> ranked;
    for(size_t i=0;i<favorites.count+catalog.count;++i){
        const auto& item=i<favorites.count?favoritesIndex[i]:catalogIndex[i-favorites.count];
        int score=heq::search::score(query,item);
        if(score>=0)ranked.emplace_back(score,i);
    }
    std::sort(ranked.begin(),ranked.end());
    NSMutableArray *results=[NSMutableArray new];
    for(auto match:ranked){
        size_t i=match.second;
        BOOL saved=i<favorites.count;
        NSDictionary *p=saved?favorites[i]:catalog[i-favorites.count];
        [results addObject:@{@"id":[self agentID:p saved:saved],@"name":nameOf(p),@"details":detail(p),
            @"source":str(p[@"source"]),@"bands":@([p[@"bands"] count]),@"preamp":p[@"preamp"]}];
        if(results.count==20)break;
    }
    return results;
}

// n and remove refer to the original 1-based band numbers. Claim each at most
// once, apply removals together, then append. No editor mutation on failure.
- (NSDictionary *)agentEdit:(NSDictionary *)patch {
    if(![patch isKindOfClass:NSDictionary.class])return nil;
    auto number=[](id v){return hasNumber(v) && CFGetTypeID((__bridge CFTypeRef)v)!=CFBooleanGetTypeID();};
    for(NSString *key in patch){
        if([key isEqual:@"preamp"]){if(!number(patch[key]))return nil;}
        else if(![@[@"bands",@"add",@"remove"] containsObject:key] ||
                ![patch[key] isKindOfClass:NSArray.class] || [patch[key] count]>32)return nil;
    }
    NSMutableArray *bands=[working[@"bands"] mutableCopy];
    NSMutableIndexSet *used=[NSMutableIndexSet indexSet];
    auto claim=[&](id n){
        if(!number(n) || [n doubleValue]!=[n intValue] || [n intValue]<1 ||
           [n unsignedIntegerValue]>bands.count || [used containsIndex:[n unsignedIntegerValue]-1])return false;
        [used addIndex:[n unsignedIntegerValue]-1];
        return true;
    };
    for(id n in patch[@"remove"])if(!claim(n))return nil;
    NSIndexSet *removed=[used copy];
    for(NSString *key in @[@"bands",@"add"]){
        BOOL adding=[key isEqual:@"add"];
        for(NSDictionary *item in patch[key]){
            if(![item isKindOfClass:NSDictionary.class])return nil;
            if(adding){
                if(item[@"n"] || !item[@"hz"] || !item[@"db"] || !item[@"q"])return nil;
            }else if(!claim(item[@"n"]) || item.count==1)return nil;
            NSUInteger i=adding?bands.count:[item[@"n"] unsignedIntegerValue]-1;
            NSMutableDictionary *b=adding?[@{@"type":@0,@"enabled":@YES,@"channel":@0} mutableCopy]:[bands[i] mutableCopy];
            for(NSString *field in item){
                if([field isEqual:@"n"])continue;
                id v=item[field];
                if([field isEqual:@"enabled"]){
                    if(!hasNumber(v) || number(v))return nil;
                }else if(![@[@"hz",@"q",@"db",@"type",@"channel"] containsObject:field] || !number(v))return nil;
                b[field]=v;
            }
            if([b[@"type"] intValue]>=3){
                if([item[@"db"] doubleValue]!=0)return nil;
                if(item[@"type"])b[@"db"]=@0;
            }
            if(adding)[bands addObject:[b copy]];else bands[i]=[b copy];
        }
    }
    [bands removeObjectsAtIndexes:removed];
    NSMutableDictionary *p=[working mutableCopy];
    p[@"bands"]=[bands copy];
    if(patch[@"preamp"])p[@"preamp"]=patch[@"preamp"];
    return validProfile(p) && ![p isEqual:working]?[p copy]:nil;
}

- (NSDictionary *)agentRequest:(NSDictionary *)q {
    if(!NSThread.isMainThread)return @{@"ok":@NO,@"error":OT(@"Ожидается главный поток.")};
    NSDictionary *status=[self agentState];
    auto error=^(NSString *why){return @{@"ok":@NO,@"error":why,@"revision":agentRevision};};
    if(![q isKindOfClass:NSDictionary.class])return error(OT(@"Ожидается объект команды."));
    NSString *cmd=str(q[@"command"]);
    NSArray<NSString *> *args=q[@"args"];
    id flag=q[@"apply"],data=q[@"data"];
    if(!cmd.length || ![args isKindOfClass:NSArray.class] || !hasNumber(flag) ||
       CFGetTypeID((__bridge CFTypeRef)flag)!=CFBooleanGetTypeID())return error(OT(@"Неверный формат команды."));
    for(id arg in args)if(![arg isKindOfClass:NSString.class])return error(OT(@"Ожидаются строковые аргументы."));
    BOOL apply=[flag boolValue];
    BOOL read=[@[@"status",@"doctor",@"outputs",@"search",@"show",@"diff",@"export",@"themes"] containsObject:cmd];
    if(read && apply)return error(OT(@"Эта команда только читает данные."));
    if((data!=nil)!=([cmd isEqual:@"import"] || [cmd isEqual:@"edit"]))return error(OT(@"Проверьте данные команды."));
    if(!read && [self agentBusy])return error(OT(@"Редактор занят. Завершите правку или закройте диалог."));
    if(apply && q[@"deadline"] && !overtone::ipc::currentDeadline(q))return error(OT(@"Срок команды истёк. Повторите предпросмотр."));
    if(apply && ![agentRevision isEqual:q[@"revision"]])return error(OT(@"Нужна актуальная revision. Повторите предварительный просмотр."));
    auto ok=^(id result){
        if(apply){agentSnapshot=nil;[self agentState];}
        return @{@"ok":@YES,@"result":result,@"revision":agentRevision};
    };
    NSString *arg=args.firstObject;
    NSString *usage=OT(@"Проверьте число и значения аргументов команды.");
    if([cmd isEqual:@"status"])return args.count?error(usage):ok(status);
    if([cmd isEqual:@"doctor"])return args.count?error(usage):ok([self diagnosticFacts]);
    if([cmd isEqual:@"diff"])return args.count?error(usage):ok(profileChanges(base,working));
    if([cmd isEqual:@"outputs"]){
        if(args.count)return error(usage);
        NSMutableArray *list=[NSMutableArray new];
        if(!testing)for(HEQOutput *out in physicalOutputs())[list addObject:[self agentOutput:out]];
        return ok(list);
    }
    if([cmd isEqual:@"search"])return args.count==1 && arg.length<=256?ok([self agentSearch:arg]):error(usage);
    if([cmd isEqual:@"show"]){
        if(args.count>1)return error(usage);
        NSDictionary *p=arg?[self agentProfile:arg]:working;
        return p?ok(p):error(OT(@"Неизвестный идентификатор профиля."));
    }
    if([cmd isEqual:@"export"]){
        if(args.count>1)return error(usage);
        if([arg isEqual:@"apo"]){
            NSError *e=nil;
            NSString *text=HEQExportAPO([self exportSnapshot],&e);
            return text?ok(text):error(e.localizedDescription);
        }
        if(arg && ![arg isEqual:@"json"])return error(usage);
        return ok([self exportSnapshot]);
    }
    BOOL saving=[cmd isEqual:@"save"],remove=[cmd isEqual:@"delete"],select=[cmd isEqual:@"select"];
    BOOL navigation=select || [cmd isEqual:@"new"] || [cmd isEqual:@"import"];
    if(!saving && !remove && !navigation && ![@[@"edit",@"reset",@"undo",@"redo"] containsObject:cmd]){
        NSDictionary *audio=[self agentAudio:cmd args:args apply:apply];
        return audio[@"result"]?ok(audio[@"result"]):error(audio[@"error"]?:OT(@"Неизвестная команда."));
    }
    if(args.count!=(saving || remove || select?1u:0u))return error(usage);
    if(stopping || changedOutput || requestedUID || restartUID || resumeUID ||
       (session && !ready && waiting==Waiting::none) ||
       (!testing && (session?!isOvertone(status[@"systemUID"]):![status[@"systemUID"] isEqual:str(output.uid)])))
        return error(OT(@"Меняется выход. Проверьте status перед повторной попыткой."));
    if(navigation && ![working isEqual:base])return error(OT(@"Есть правки. Сначала сохраните профиль (save) или сбросьте их (reset)."));

    NSDictionary *next=nil,*deleted=nil;
    if(saving){
        NSString *name=[arg stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
        if(!name.length || name.length>256 || [name rangeOfCharacterFromSet:NSCharacterSet.controlCharacterSet].length)
            return error(OT(@"Укажите название от 1 до 256 символов."));
        for(NSDictionary *p in favorites)if([nameOf(p) isEqual:name])return error(OT(@"Имя уже занято. Укажите другое название."));
        NSMutableDictionary *p=[working mutableCopy];p[@"name"]=name;next=[p copy];
    }else if(remove){
        if(![arg hasPrefix:@"saved:"] || !(deleted=[self agentProfile:arg]))return error(OT(@"Можно удалить только сохранённую копию по её ID."));
        next=working;
    }else if(select)next=[self agentProfile:arg];
    else if([cmd isEqual:@"new"])next=flat();
    else if([cmd isEqual:@"import"]){
        // Treat the transport as untrusted. Reparse through the JSON importer
        // so metadata and Boolean/number types get the same checks as a file.
        if(!validProfile(data) || ![NSJSONSerialization isValidJSONObject:data])return error(OT(@"Неверный профиль."));
        NSError *e=nil;
        NSData *json=[NSJSONSerialization dataWithJSONObject:data options:0 error:&e];
        NSString *text=[[NSString alloc]initWithData:json encoding:NSUTF8StringEncoding];
        next=HEQParseText(text,&e).firstObject;
        if(!next)return error(e.localizedDescription);
    }else if([cmd isEqual:@"edit"]){
        next=[self agentEdit:data];
        if(!next)return error(OT(@"Проверьте поля, диапазоны и номера полос с 1. Нужна хотя бы одна правка."));
    }else if([cmd isEqual:@"reset"])next=[working isEqual:base]?nil:base;
    else if([cmd isEqual:@"undo"])next=back.lastObject;
    else if([cmd isEqual:@"redo"])next=forward.lastObject;
    if(!validProfile(next))return error(OT(@"Профиль или действие недоступно."));

    NSMutableDictionary *result=[[self agentLevels:next] mutableCopy];
    result[@"applied"]=@(apply);
    result[@"changes"]=profileChanges(working,next);
    if(remove)result[@"deleted"]=deleted;
    if(saving)result[@"id"]=[self agentID:next saved:YES];
    if(!apply)return ok(result);

    if(saving || remove){
        if(saving){[self rememberVersion:next];[favorites insertObject:next atIndex:0];}else [favorites removeObjectIdenticalTo:deleted];
        if(!testing)[preferences setObject:favorites forKey:@"favorites"];
        favoritesIndex=libraryIndex(favorites);
        [self filterLibrary:nil];
    }
    if(navigation || saving){
        [library deselectAll:nil];
        [self loadProfile:next workingCopy:nil];
    }else if([cmd isEqual:@"undo"])[self undo:nil];
    else if([cmd isEqual:@"redo"])[self redo:nil];
    else if(!remove){
        // One undo step for the complete transaction.
        NSDictionary *old=working;
        working=next;
        [self record:old];selected=-1;[self refresh];
    }
    return ok(result);
}

// Exercise the same gate and editor history as real clients. No Player,
// hardware queries, real preferences, modal confirmations or open windows.
- (BOOL)smokeAgentCommands {
    if(!testing || session || favorites.count || ![working isEqual:flat()])return NO;
    auto request=[&](NSString *cmd,NSArray *args=@[],id data=nil,NSString *revision=nil){
        NSMutableDictionary *q=[@{@"command":cmd,@"args":args,@"apply":@(revision!=nil)} mutableCopy];
        q[@"data"]=data;q[@"revision"]=revision;
        return [self agentRequest:q];
    };
    NSDictionary *initial=request(@"status");
    NSString *token=initial[@"revision"];
    NSData *unchanged=outgoing;
    if(!token.length || ![initial[@"result"][@"profile"] isEqual:working] ||
       ![NSJSONSerialization isValidJSONObject:initial] || ![token isEqual:request(@"status")[@"revision"]])return NO;
    NSArray *found=request(@"search",@[@"HD600"])[@"result"];
    if(found.count!=4 || [request(@"search",@[@""])[@"result"] count]!=20)return NO;
    NSString *identifier=found[0][@"id"];
    NSDictionary *ref=request(@"show",@[identifier])[@"result"];
    if(!validProfile(ref) || request(@"select",@[@"HD600"])[@"result"] || request(@"delete",@[identifier])[@"result"])return NO;
    if(request(@"new",@[],nil,@"stale")[@"result"] || request(@"status",@[],nil,token)[@"result"])return NO;
    loading=YES;
    if(!request(@"select",@[identifier],nil,token)[@"error"])return NO;
    loading=NO;
    preSlider.trackingGain=YES;
    if(!request(@"select",@[identifier],nil,token)[@"error"])return NO;
    preSlider.trackingGain=NO;

    NSDictionary *batch=@{@"preamp":@(-6),@"add":@[@{@"hz":@100,@"db":@4,@"q":@1},@{@"hz":@900,@"db":@0,@"q":@1}]};
    NSDictionary *plan=request(@"edit",@[],batch);
    if([plan[@"result"][@"profile"][@"bands"] count]!=2 || [plan[@"result"][@"applied"] boolValue] ||
       ![token isEqual:plan[@"revision"]] || ![working isEqual:flat()] || back.count || outgoing!=unchanged)return NO;
    NSDictionary *applied=request(@"edit",@[],batch,token);
    if(![applied[@"result"][@"applied"] boolValue] || ![working isEqual:plan[@"result"][@"profile"]] ||
       back.count!=1 || [token isEqual:applied[@"revision"]] || request(@"reset",@[],nil,token)[@"result"])return NO;
    token=applied[@"revision"];
    if(![token isEqual:request(@"status")[@"revision"]] || ![request(@"diff")[@"result"] count] ||
       request(@"select",@[identifier],nil,token)[@"result"] || request(@"new",@[],nil,token)[@"result"])return NO;
    for(id bad in @[@{@"preamp":@YES},@{@"preamp":@13},@{@"bands":@[@{@"n":@1,@"enabled":@1}]},
                    @{@"bands":@[@{@"n":@1,@"db":@3},@{@"n":@2,@"q":@0}]},@{@"bands":@[@{@"n":@0,@"db":@1}]},
                    @{@"bands":@[@{@"n":@1,@"db":@3}],@"remove":@[@1]},@{@"remove":@[@2,@2]},@{@"add":@[NSNull.null]},
                    @{@"extra":@1},@{@"remove":@"1"}])
        if(!request(@"edit",@[],bad,token)[@"error"])return NO;
    if(![token isEqual:request(@"status")[@"revision"]] || back.count!=1)return NO;
    NSDictionary *patch=@{@"bands":@[@{@"n":@2,@"db":@(-3),@"enabled":@NO,@"channel":@1}],@"remove":@[@1]};
    if(!request(@"edit",@[],patch,token)[@"result"] || [working[@"bands"] count]!=1 ||
       [working[@"bands"][0][@"enabled"] boolValue] || [working[@"bands"][0][@"hz"] intValue]!=900 || back.count!=2)return NO;
    if(!request(@"undo",@[],nil,agentRevision)[@"result"] || ![working isEqual:plan[@"result"][@"profile"]])return NO;
    if(!request(@"redo",@[],nil,agentRevision)[@"result"] || [working[@"bands"] count]!=1)return NO;
    if(!request(@"reset",@[],nil,agentRevision)[@"result"] || ![working isEqual:base] ||
       !request(@"undo",@[],nil,agentRevision)[@"result"] || [working[@"bands"] count]!=1)return NO;

    NSDictionary *saved=request(@"save",@[@"Synthetic"],nil,agentRevision)[@"result"];
    if(favorites.count!=1 || ![working isEqual:base] || back.count || !saved[@"id"] ||
       request(@"save",@[@"Synthetic"],nil,agentRevision)[@"result"])return NO;
    if(!request(@"select",@[identifier],nil,agentRevision)[@"result"] || ![working isEqual:ref] ||
       ![request(@"export")[@"result"][@"license"] length] || ![request(@"export",@[@"apo"])[@"result"] length])return NO;
    if(!request(@"select",@[saved[@"id"]],nil,agentRevision)[@"result"] ||
       !request(@"delete",@[saved[@"id"]],nil,agentRevision)[@"result"] || favorites.count)return NO;
    NSMutableDictionary *badProfile=[example() mutableCopy];badProfile[@"note"]=@42;
    if(request(@"import",@[],badProfile,agentRevision)[@"result"] ||
       !request(@"import",@[],example(),agentRevision)[@"result"] || ![working isEqual:example()])return NO;
    token=agentRevision;
    NSString *priorUID=deviceUID;
    deviceUID=@"simulated-switch";
    if(!request(@"new",@[],nil,token)[@"error"] || ![working isEqual:example()])return NO;
    deviceUID=priorUID;
    token=request(@"new")[@"revision"];
    if(!request(@"new",@[],nil,token)[@"result"] || ![working isEqual:flat()] || session || back.count || forward.count)return NO;
    printf("PASS agent previews, revision guards, profile selection, atomic edits, history and saved copies.\n");
    return [self smokeAgentAudio];
}
