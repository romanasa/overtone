#pragma once
#import "Localization.h"
#include "AgentIPC.h"

namespace overtone::cli {
inline int print(NSDictionary *reply){
    NSData *bytes=ipc::encode(reply);
    if(!bytes || fwrite(bytes.bytes,1,bytes.length,stdout)!=bytes.length || puts("")<0)return 2;
    return [reply[@"ok"] boolValue]?0:1;
}
inline int run(int argc,const char **argv){
    using ipc::failure;
    if(!argc || !strcmp(argv[0],"--help") || !strcmp(argv[0],"help")){
        puts(R"(Overtone CLI v1   •   JSON / UTF-8
overtone COMMAND [ARGS] [--apply --if REVISION]
Read       status | doctor | outputs | search QUERY | show [ID] | diff | export [json|apo] | themes
Profiles   select ID | new | save NAME | delete ID | reset | undo | redo
Import     import [FILE] [--page N]  (stdin: Squiglink link, APO or JSON)
Edit       edit  (JSON stdin, e.g. {"preamp":-5,"bands":[{"n":1,"db":-2}]})
Audio      output UID | volume 0..100 | restart
Switches   eq | bypass | test | mute | safety | follow | automatic | menubar   on|off
Interface  theme NAME
Changes default to a preview. Repeat with --apply --if REVISION from the preview.
Enable CLI in the Overtone menu. Run as the same user, without sudo.)");
        return 0;
    }
    NSString *cmd=[NSString stringWithUTF8String:argv[0]];
    if(!cmd.length)return print(failure(OT(@"Требуется имя команды.")));
    BOOL apply=NO, literal=NO;
    NSString *revision=nil;
    NSUInteger page=0;
    NSMutableArray *args=[NSMutableArray array];
    for(int i=1;i<argc;i++){
        NSString *a=[NSString stringWithUTF8String:argv[i]];
        if(!a)return print(failure(OT(@"Ожидается UTF-8.")));
        if(!literal && [a isEqual:@"--"]){literal=YES;continue;}
        if(!literal && [a isEqual:@"--apply"] && !apply){apply=YES;continue;}
        if(!literal && [a isEqual:@"--if"] && !revision && i+1<argc){
            revision=[NSString stringWithUTF8String:argv[++i]];continue;
        }
        if(!literal && [a isEqual:@"--page"] && !page && i+1<argc && [cmd isEqual:@"import"]){
            NSString *value=[NSString stringWithUTF8String:argv[++i]];
            page=value.integerValue;
            if(!page || ![value isEqual:@(page).stringValue])return print(failure(OT(@"Нужен номер страницы от 1.")));
            continue;
        }
        if(!literal && [a hasPrefix:@"--"])return print(failure(OT(@"Проверьте параметры через --help.")));
        [args addObject:a];
    }
    if(apply!=bool(revision.length))return print(failure(OT(@"Для применения укажите --apply --if REVISION из предпросмотра.")));
    NSMutableDictionary *query=[@{@"command":cmd,@"args":args,@"apply":@(apply)} mutableCopy];
    if(revision)query[@"revision"]=revision;
    if([cmd isEqual:@"edit"] || [cmd isEqual:@"import"]){
        BOOL edit=[cmd isEqual:@"edit"];
        if(args.count>(edit?0u:1u))return print(failure(OT(@"edit принимает JSON из stdin, import — один файл или stdin.")));
        NSError *err=nil;
        NSArray *items=nil;
        if(args.count){
            NSString *path=args.firstObject;
            if([path containsString:@"://"])return print(failure(OT(@"Передайте ссылку через stdin.")));
            items=HEQImport([NSURL fileURLWithPath:path.stringByExpandingTildeInPath],&err);
            [args removeAllObjects];
        }else{
            if(isatty(STDIN_FILENO))return print(failure(OT(@"Передайте данные через stdin, например pbpaste | overtone import.")));
            NSData *data=ipc::readAll(STDIN_FILENO);
            if(!data.length)return print(failure(OT(@"Нужны входные данные размером до 2 МиБ.")));
            if(edit){
                id patch=[NSJSONSerialization JSONObjectWithData:data options:0 error:nullptr];
                if(![patch isKindOfClass:NSDictionary.class])return print(failure(OT(@"Нужен JSON-объект для edit.")));
                query[@"data"]=patch;
            }else{
                items=HEQParseText([[NSString alloc]initWithData:data encoding:NSUTF8StringEncoding],&err);
            }
        }
        if(!edit){
            if(!items.count)return print(failure(err.localizedDescription?:OT(@"Не удалось прочитать профиль.")));
            if((!page && items.count>1) || page>items.count)
                return print(failure([NSString stringWithFormat:OT(@"Выберите --page от 1 до %lu."),(unsigned long)items.count]));
            query[@"data"]=items[page?page-1:0];
        }
    }
    NSArray<NSRunningApplication *> *apps=[NSRunningApplication runningApplicationsWithBundleIdentifier:@"local.haleq.app"];
    apps=[apps filteredArrayUsingPredicate:[NSPredicate predicateWithBlock:^BOOL(id value,NSDictionary *){
        NSRunningApplication *app=value;return app.processIdentifier!=getpid() && !app.terminated;
    }]];
    if(apps.count!=1)return print(failure(OT(@"Откройте ровно одну копию Overtone и разрешите управление через CLI.")));
    return print(ipc::request(apps.firstObject.processIdentifier,query));
}
}
