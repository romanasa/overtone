#pragma once
#import "Localization.h"
#import <AppKit/AppKit.h>
#include "../audio/Devices.h"

// Keep UIDs in menu items. Core Audio can reuse an AudioDeviceID while the
// menu is open, and two pairs of headphones can have the same display name.
static NSString *outputUID(AudioDeviceID device) {
    return @(heq::audio::uid(device).c_str());
}
static AudioDeviceID outputID() { return heq::audio::current(); }
static bool isOvertone(NSString *uid) { return [uid isEqual:@(heq::audio::testUID)]; }

// Read-only. Unsupported or temporarily unreadable controls are unknown,
// not evidence of silence. Never write the headset's volume or mute state.
static bool silentElement(AudioDeviceID device, UInt32 element) {
    auto read=[&](UInt32 key,auto& value) {
        AudioObjectPropertyAddress addr={key,kAudioObjectPropertyScopeOutput,element};
        UInt32 size=sizeof(value);
        return AudioObjectHasProperty(device,&addr) &&
            AudioObjectGetPropertyData(device,&addr,0,nullptr,&size,&value)==noErr && size==sizeof(value);
    };
    UInt32 mute=0;
    Float32 volume=0;
    return (read(kAudioDevicePropertyMute,mute) && mute!=0) ||
           (read(kAudioDevicePropertyVolumeScalar,volume) && volume==0);
}

@interface HEQOutput : NSObject
@property(copy) NSString *uid, *name;
@property AudioDeviceID deviceID;
@property BOOL wireless, playable;
@property double rate;
+ (instancetype)device:(AudioDeviceID)device;
- (NSString *)details;
- (BOOL)headphonesSilenced;
@end

@implementation HEQOutput
+ (instancetype)device:(AudioDeviceID)device {
    HEQOutput *out=[HEQOutput new];
    out.deviceID=device;
    out.uid=outputUID(device);
    out.name=@(heq::audio::name(device).c_str());
    out.wireless=heq::audio::isBluetooth(device);
    out.rate=heq::audio::rateFor(device);
    out.playable=heq::audio::playable(device,out.rate);
    return out;
}
- (BOOL)headphonesSilenced {
    if(!_wireless || !_deviceID || ![outputUID(_deviceID) isEqual:_uid])return NO;
    return silentElement(_deviceID,kAudioObjectPropertyElementMain) ||
           (silentElement(_deviceID,1) && silentElement(_deviceID,2));
}
- (NSString *)details {
    NSString *format=_playable?[NSString stringWithFormat:OT(@"стерео · %.0f Гц"),_rate]:OT(@"нужно стерео 44,1–96 кГц");
    return _wireless?[@"Bluetooth · " stringByAppendingString:format]:format;
}
@end

static NSArray<HEQOutput *> *physicalOutputs() {
    NSMutableArray *list=[NSMutableArray new];
    for(auto d:heq::audio::devices()) {
        if(!heq::audio::physical(d) || heq::audio::channels(d,kAudioObjectPropertyScopeOutput)<=0)continue;
        HEQOutput *out=[HEQOutput device:d];
        if(out.uid.length && out.name.length && !isOvertone(out.uid))[list addObject:out];
    }
    return list;
}

// Menu and CLI use the same gate, including when a previous session died
// and Overtone is still the system default.
enum class OutputChange { unavailable, confirm, direct };
static OutputChange outputChange(NSString *source) {
    if(!source.length)return OutputChange::unavailable;
    return isOvertone(source)?OutputChange::confirm:OutputChange::direct;
}

// The only physical route change requested by AppKit is an explicit click.
// A wireless reconnect is handled by Player without changing the default.
static bool chooseOutput(NSString *uid,NSString *expectedDefault) {
    if(!uid.length || outputChange(expectedDefault)==OutputChange::unavailable || isOvertone(uid))return false;
    auto d=heq::audio::find(uid.UTF8String);
    if(!d || !heq::audio::playable(d,heq::audio::rateFor(d)) || ![outputUID(d) isEqual:uid] ||
       ![outputUID(outputID()) isEqual:expectedDefault])return false;
    auto addr=heq::audio::prop(heq::audio::outputKey);
    return AudioObjectSetPropertyData(heq::audio::systemID,&addr,0,nullptr,sizeof(d),&d)==noErr;
}
