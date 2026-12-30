#pragma once
#import "Localization.h"
#import "Session.h"
#include <time.h>

namespace overtone::diagnostics {
// Main queue only. Store fixed event codes, never Player output, errors, UIDs,
// names, peak levels or wall-clock times. METER updates one sample in place.
enum class Event { start, launchFailed, waitDevice, waitStereo, ready, switched, stopping, restart,
                   stopped, connectionFailed, recoveryFailed, playerFailed };
inline NSString *code(Event event){
    return @[@"start",@"launchFailed",@"waitDevice",@"waitStereo",@"ready",@"switched",@"stopping",
             @"restart",@"stopped",@"connectionFailed",@"recoveryFailed",@"playerFailed"][NSUInteger(event)];
}
class History {
    NSMutableArray<NSString *> *events=[NSMutableArray array];
    unsigned blocks=0, underruns=0, drops=0;
    uint64_t measured=0;
public:
    static constexpr NSUInteger limit=12;
    bool volumeKnown=false;
    static uint64_t now(){return clock_gettime_nsec_np(CLOCK_MONOTONIC);}
    void record(Event event){
        measured=0;blocks=underruns=drops=0;
        if(event!=Event::ready)volumeKnown=false;
        if(events.count==limit)[events removeObjectAtIndex:0];
        [events addObject:code(event)];
    }
    void ended(int status){
        record(status==0?Event::stopped:status==3?Event::connectionFailed:
               status==7?Event::recoveryFailed:Event::playerFailed);
    }
    void meter(unsigned count,unsigned gaps,unsigned lost,uint64_t time=now()){
        blocks=count;underruns=gaps;drops=lost;measured=time;
    }
    NSArray *recent() const {return [events copy];}
    id counters(uint64_t time=now()) const {
        if(!measured)return NSNull.null;
        return @{@"blocks":@(blocks),@"underruns":@(underruns),@"drops":@(drops),
                 @"recent":@(time>=measured && time-measured<2*NSEC_PER_SEC)};
    }
};

inline id frequency(double rate){
    return std::isfinite(rate) && rate>0?@(rate):(id)NSNull.null;
}
inline id buildNumber(NSString *value){
    // Never echo arbitrary bundle metadata in an exported report.
    if(![value isKindOfClass:NSString.class] || !value.length || value.length>6 ||
       value.integerValue<1 || ![value isEqual:@(value.integerValue).stringValue])return NSNull.null;
    return @(value.integerValue);
}
inline NSString *routeKind(AudioDeviceID device,NSString *expected){
    NSString *uid=outputUID(device);
    if(!uid.length)return @"unknown";
    if(isOvertone(uid))return @"overtone";
    return [uid isEqual:expected]?@"selected":@"other";
}
// Inspect the published properties and the on-disk pairing independently.
// Never negotiate a second Bridge lease, invoke a probe or open an audio unit.
inline NSDictionary *inspect(NSString *expected){
    using namespace heq::audio;
    auto files=NSFileManager.defaultManager;
    NSURL *info=[NSURL fileURLWithPath:@"/Library/Audio/Plug-Ins/HAL/HALEQ.driver/Contents/Info.plist"];
    BOOL manifest=[files fileExistsAtPath:info.path];
    NSDictionary *metadata=[NSDictionary dictionaryWithContentsOfURL:info error:nullptr];
    BOOL service=[files fileExistsAtPath:@"/Library/LaunchDaemons/local.haleq.bridge.plist"] &&
                 [files fileExistsAtPath:@"/Library/Audio/Plug-Ins/HAL/HALEQ.driver/Contents/Helpers/Bridge"];
    auto driver=find(testUID);
    int outputs=channels(driver,kAudioObjectPropertyScopeOutput);
    int inputs=channels(driver,kAudioObjectPropertyScopeInput);
    auto system=outputID();
    auto alerts=get<AudioDeviceID>(systemID,kAudioHardwarePropertyDefaultSystemOutputDevice);
    auto target=expected.length && !isOvertone(expected)?find(expected.UTF8String):0;
    bool verified=physical(target) && [outputUID(target) isEqual:expected];
    UInt32 mute=0;
    return @{
        @"appBuild":buildNumber(NSBundle.mainBundle.infoDictionary[@"CFBundleVersion"]),
        @"driver":@{@"build":buildNumber(metadata[@"CFBundleVersion"]),
                    @"manifestFound":@(manifest),@"deviceFound":@(driver!=0),
                    @"outputs":outputs>=0?@(outputs):(id)NSNull.null,
                    @"inputs":inputs>=0?@(inputs):(id)NSNull.null,
                    @"rateHz":frequency(rateFor(driver))},
        @"playerSignatureMatches":@(manifest && players::resolve()!=nil),
        @"bridgeFilesFound":@(service),
        @"route":@{@"default":routeKind(system,expected),@"alerts":routeKind(alerts,expected),
                   @"target":!verified?@"unknown":isBluetooth(target)?@"bluetooth":@"physical",
                   @"rateHz":verified?frequency(rateFor(target)):NSNull.null,
                   @"overtoneMuted":virtualControl(system,kAudioDevicePropertyMute,mute)?@(mute!=0):(id)NSNull.null}
    };
}

inline NSString *suggestion(NSDictionary *facts){
    NSDictionary *route=facts[@"route"], *driver=facts[@"driver"];
    NSString *player=facts[@"player"];
    if([player isEqual:@"stopped"] && [route[@"default"] isEqual:@"overtone"])
        return OT(@"Поставьте музыку на паузу. Проверьте, не работает ли другая копия Overtone. Проверьте громкость перед выбором физического выхода в macOS.");
    if([player isEqual:@"waitDevice"])return OT(@"Подключите те же наушники. Перед сменой выхода поставьте музыку на паузу.");
    if([player isEqual:@"waitStereo"])return OT(@"Завершите звонок и проверьте, вернулись ли наушники в стереорежим.");
    if([player isEqual:@"starting"] || [player isEqual:@"stopping"] || [player isEqual:@"switching"])
        return OT(@"Дождитесь завершения переключения и обновите отчёт.");
    if([player isEqual:@"ready"] && ![route[@"default"] isEqual:@"overtone"])
        return OT(@"Поставьте музыку на паузу и проверьте выбранный выход в настройках звука macOS.");
    if([route[@"overtoneMuted"] isEqual:@YES] || [facts[@"deviceSilenceDetected"] isEqual:@YES])
        return OT(@"Проверьте громкость и отключение звука в Overtone и на самом устройстве. Перед включением уменьшите громкость.");
    if(![driver[@"manifestFound"] boolValue] || ![facts[@"bridgeFilesFound"] boolValue] || ![facts[@"playerSignatureMatches"] boolValue])
        return OT(@"Возможна неполная установка. Проверьте комплект приложения, драйвера и службы Bridge перед запуском EQ.");
    if(![driver[@"deviceFound"] boolValue] || ![driver[@"outputs"] isEqual:@2] ||
       ![driver[@"inputs"] isEqual:@0] || ![driver[@"rateHz"] isEqual:@48000])
        return OT(@"Не удалось подтвердить формат драйвера. После установки перезагрузите Mac и повторите проверку.");
    if([[facts[@"events"] lastObject] isEqual:@"connectionFailed"])
        return OT(@"При запуске не удалось связаться с Bridge или драйвером. Закройте другие копии Overtone и проверьте установку.");
    if([player isEqual:@"stopped"])return OT(@"Убедитесь, что в macOS выбран физический стереовыход. Перед запуском EQ уменьшите громкость.");
    if(facts[@"counters"]==NSNull.null || ![facts[@"counters"][@"recent"] boolValue])
        return OT(@"Данные Player могли задержаться. Обновите отчёт и проверьте системный выход.");
    return [facts[@"canRequestRestart"] boolValue]?
        OT(@"При тишине проверьте уровень на наушниках. Перед перезапуском поставьте музыку на паузу. Прямой звук может быть громче."):
        OT(@"Проверьте громкость устройства и выбор системного выхода в программе воспроизведения.");
}
}
