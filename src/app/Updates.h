#pragma once
#import "Localization.h"
#include "ReleaseVersion.h"

static NSString *installedVersion(){
    return [NSBundle.mainBundle objectForInfoDictionaryKey:@"OvertoneVersion"]?:@"?";
}
static NSString *updateInstructions(){
    NSFileManager *files=NSFileManager.defaultManager;
    NSString *driver=@"/Library/Audio/Plug-Ins/HAL/HALEQ.driver/Contents/Info.plist";
    NSDictionary *info=[NSDictionary dictionaryWithContentsOfFile:driver];
    if(![info[@"OvertonePackage"] isEqual:@"local.haleq.pkg"])
        return OT(@"Для установки из Git выполните bash scripts/update.sh из каталога проекта. Сохраните прежнюю версию до проверки звука.");
    for(NSString *dir in @[@"/opt/homebrew/Caskroom/overtone",@"/usr/local/Caskroom/overtone"])
        if([files fileExistsAtPath:dir])
            return OT(@"Если устанавливали через Homebrew, завершите звонки, остановите EQ и закройте Overtone. Выполните brew update && brew upgrade --cask overtone. Core Audio перезапустится, звук ненадолго прервётся.");
    return OT(@"Для обновления из пакета скачайте новый .pkg, сверьте SHA-256 и после установки перезагрузите Mac. Если использовали Homebrew, выполните brew update && brew upgrade --cask overtone. Звук ненадолго прервётся.");
}

static NSString *latestRelease(NSArray *releases,NSString *installed){
    auto local=overtone::releaseVersion(installed.UTF8String?:"");
    if(!local || ![releases isKindOfClass:NSArray.class])return nil;
    std::optional<overtone::ReleaseVersion> newest;
    NSString *choice=nil;
    for(NSDictionary *item in releases) {
        if(![item isKindOfClass:NSDictionary.class] || ![item[@"draft"] isEqual:@NO])continue;
        NSString *tag=item[@"tag_name"];
        if(![tag isKindOfClass:NSString.class] || ![tag hasPrefix:@"v"] || tag.length>64 ||
           [tag lengthOfBytesUsingEncoding:NSUTF8StringEncoding]!=strlen(tag.UTF8String?:""))continue;
        auto v=overtone::releaseVersion(tag.UTF8String?:"");
        if(!v || ((*local)[3]==2 && ((*v)[3]!=2 || ![item[@"prerelease"] isEqual:@NO])))continue;
        if(!newest || *v>*newest){newest=v;choice=tag;}
    }
    return choice;
}
