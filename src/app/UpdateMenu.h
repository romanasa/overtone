// Only after a click. No persistent cookies, client identifier, profile or
// device data. Even a successful check never installs or executes a file.
- (void)checkUpdates:(id)sender {
    if(testing || checkingUpdates || closing)return;
    checkingUpdates=YES;
    NSURLSessionConfiguration *cfg=NSURLSessionConfiguration.ephemeralSessionConfiguration;
    cfg.timeoutIntervalForResource=15;
    cfg.HTTPShouldSetCookies=NO;
    cfg.URLCredentialStorage=nil;
    NSURLSession *client=[NSURLSession sessionWithConfiguration:cfg];
    NSURL *url=[NSURL URLWithString:@"https://api.github.com/repos/romanasa/overtone/releases?per_page=30"];
    [[client dataTaskWithURL:url completionHandler:^(NSData *data,NSURLResponse *response,NSError *error){
        NSString *tag=nil;
        if(!error && [response isKindOfClass:NSHTTPURLResponse.class] &&
           ((NSHTTPURLResponse *)response).statusCode==200 && data.length && data.length<2*1024*1024)
            tag=latestRelease([NSJSONSerialization JSONObjectWithData:data options:0 error:nullptr],installedVersion());
        dispatch_async(dispatch_get_main_queue(),^{
            self->checkingUpdates=NO;
            if(self->closing)return;
            BOOL newer=tag && overtone::releaseVersion(tag.UTF8String)>overtone::releaseVersion(installedVersion().UTF8String);
            NSString *message=!tag?OT(@"Не удалось проверить обновления"):newer?OT(@"Доступно обновление"):OT(@"Новых выпусков нет");
            NSString *detail=tag?[NSString stringWithFormat:OT(@"Установлено %@. Последний выпуск %@."),installedVersion(),tag]:
                OT(@"Проверьте подключение к сети или откройте список выпусков вручную.");
            if(newer)detail=[detail stringByAppendingFormat:@"\n\n%@",updateInstructions()];
            if(approve(message,detail,OT(@"Открыть выпуски")))web(@"https://github.com/romanasa/overtone/releases");
        });
    }] resume];
    [client finishTasksAndInvalidate];
}
