#pragma once
#import "Localization.h"
#import <Foundation/Foundation.h>
#import <Security/Security.h>
#include <sys/stat.h>
#include <unistd.h>

namespace overtone::players {
inline NSString *mismatch(){return OT(@"Не найден плеер с подписью, которую ожидает установленный драйвер. Выход не изменён. Откройте установленную копию Overtone или обновите приложение и драйвер вместе.");}
// Bridge is compiled for the Player shipped with its driver. Two revisions
// with identical bundle versions can still have different code signatures.
inline NSString *pin(NSDictionary *metadata) {
    if(![metadata[@"CFBundleIdentifier"] isEqual:@"local.haleq.driver"])return nil;
    NSString *key=@"HALEQPlayerCDHash";
    if(metadata[@"OvertonePackage"]){
        if(![metadata[@"OvertonePackage"] isEqual:@"local.haleq.pkg"])return nil;
#if defined(__arm64__)
        key=@"HALEQPlayerCDHash_arm64";
#elif defined(__x86_64__)
        key=@"HALEQPlayerCDHash_x86_64";
#else
        return nil;
#endif
    }
    NSString *value=metadata[key];
    if(![value isKindOfClass:NSString.class] || value.length!=40)return nil;
    NSCharacterSet *hex=[NSCharacterSet characterSetWithCharactersInString:@"0123456789abcdefABCDEF"];
    return [value rangeOfCharacterFromSet:hex.invertedSet].location==NSNotFound?value:nil;
}

inline bool matches(NSURL *url,SecRequirementRef requirement) {
    struct stat st{};
    if(!url.isFileURL || lstat(url.fileSystemRepresentation,&st) || !S_ISREG(st.st_mode) ||
       access(url.fileSystemRepresentation,X_OK))return false;
    SecStaticCodeRef code=nullptr;
    if(SecStaticCodeCreateWithPath((__bridge CFURLRef)url,kSecCSDefaultFlags,&code)!=errSecSuccess)return false;
    // Validate the native slice. A universal Player has a different pin for each CPU.
    OSStatus status=SecStaticCodeCheckValidity(code,kSecCSStrictValidate,requirement);
    CFRelease(code);
    return status==errSecSuccess;
}

inline NSURL *selectPlayer(NSDictionary *metadata,NSURL *bundled,NSURL *installed) {
    NSString *hash=pin(metadata);
    if(!hash)return nil;
    NSString *rule=[NSString stringWithFormat:@"cdhash H\"%@\"",hash];
    SecRequirementRef requirement=nullptr;
    if(SecRequirementCreateWithString((__bridge CFStringRef)rule,kSecCSDefaultFlags,&requirement)!=errSecSuccess)return nil;
    NSURL *selected=nil;
    if(matches(bundled,requirement))selected=bundled;
    else if(matches(installed,requirement))selected=installed;
    CFRelease(requirement);
    return selected;
}

inline NSURL *resolve(NSString *__autoreleasing *selectedPin=nullptr) {
    NSURL *info=[NSURL fileURLWithPath:@"/Library/Audio/Plug-Ins/HAL/HALEQ.driver/Contents/Info.plist"];
    // Only the system installation can supply a pin. Never take an executable
    // path from the plist, a preference, a command line argument or a profile.
    struct stat st{};
    if(lstat(info.fileSystemRepresentation,&st) || !S_ISREG(st.st_mode) || st.st_uid || (st.st_mode&022))return nil;
    NSDictionary *metadata=[NSDictionary dictionaryWithContentsOfURL:info error:nullptr];
    NSURL *bundled=[NSBundle.mainBundle.bundleURL URLByAppendingPathComponent:@"Contents/Helpers/Player"];
    NSString *apps=metadata[@"OvertonePackage"]?@"/Applications":[NSHomeDirectory() stringByAppendingPathComponent:@"Applications"];
    NSURL *installed=[NSURL fileURLWithPath:[apps stringByAppendingPathComponent:@"Overtone.app/Contents/Helpers/Player"]];
    NSURL *player=selectPlayer(metadata,bundled,installed);
    if(player && selectedPin)*selectedPin=pin(metadata);
    return player;
}
}
