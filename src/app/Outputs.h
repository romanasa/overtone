#pragma once
#import <AppKit/AppKit.h>
#include "../audio/Devices.h"

// Keep UIDs in menu items. Core Audio can reuse an AudioDeviceID while the
// menu is open, and two pairs of headphones can have the same display name.
static NSString *outputUID(AudioDeviceID device) {
    return @(heq::audio::uid(device).c_str());
}
static AudioDeviceID outputID() { return heq::audio::current(); }
static bool isOvertone(NSString *uid) { return [uid isEqual:@(heq::audio::testUID)]; }

@interface HEQOutput : NSObject
@property(copy) NSString *uid, *name;
@property BOOL wireless, playable;
@property double rate;
+ (instancetype)device:(AudioDeviceID)device;
- (NSString *)details;
@end

@implementation HEQOutput
+ (instancetype)device:(AudioDeviceID)device {
    HEQOutput *out=[HEQOutput new];
    out.uid=outputUID(device);
    out.name=@(heq::audio::name(device).c_str());
    out.wireless=heq::audio::isBluetooth(device);
    out.rate=heq::audio::rateFor(device);
    out.playable=heq::audio::playable(device,out.rate);
    return out;
}
- (NSString *)details {
    NSString *format=_playable?[NSString stringWithFormat:@"стерео · %.0f Гц",_rate]:@"нужно стерео 44,1–96 кГц";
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

// The only physical route change requested by AppKit is an explicit click.
// A wireless reconnect is handled by Player without changing the default.
static bool chooseOutput(NSString *uid,NSString *expectedDefault) {
    if(!uid.length || !expectedDefault || isOvertone(uid))return false;
    auto d=heq::audio::find(uid.UTF8String);
    if(!d || !heq::audio::playable(d,heq::audio::rateFor(d)) || ![outputUID(d) isEqual:uid] ||
       ![outputUID(outputID()) isEqual:expectedDefault])return false;
    auto addr=heq::audio::prop(heq::audio::outputKey);
    return AudioObjectSetPropertyData(heq::audio::systemID,&addr,0,nullptr,sizeof(d),&d)==noErr;
}
