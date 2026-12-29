#pragma once
#import <Foundation/Foundation.h>
#import <CoreAudio/CoreAudio.h>
#include <signal.h>

static NSString *deviceText(AudioDeviceID dev,UInt32 property) {
    CFStringRef value=nullptr;UInt32 size=sizeof value;
    AudioObjectPropertyAddress addr={property,kAudioObjectPropertyScopeGlobal,0};
    if (!dev || AudioObjectGetPropertyData(dev,&addr,0,nullptr,&size,&value) || !value)return @"";
    return CFBridgingRelease(value);
}
static AudioDeviceID outputID() {
    AudioDeviceID d=0;UInt32 size=sizeof d;
    AudioObjectPropertyAddress a={kAudioHardwarePropertyDefaultOutputDevice,kAudioObjectPropertyScopeGlobal,0};
    return AudioObjectGetPropertyData(kAudioObjectSystemObject,&a,0,nullptr,&size,&d)?0:d;
}
// Only ever change the virtual output. The physical device keeps its own
// volume and mute state, including when the user switches routes mid-edit.
template<class T>
static bool virtualControl(AudioDeviceID device,UInt32 selector,T& value,bool write=false) {
    if(!device || ![deviceText(device,kAudioDevicePropertyDeviceUID) isEqual:@"local.haleq.stereo"])return false;
    AudioObjectPropertyAddress a={selector,kAudioObjectPropertyScopeOutput,kAudioObjectPropertyElementMain};
    UInt32 size=sizeof value;
    if(!AudioObjectHasProperty(device,&a))return false;
    if(write)return !AudioObjectSetPropertyData(device,&a,0,nullptr,size,&value);
    return !AudioObjectGetPropertyData(device,&a,0,nullptr,&size,&value) && size==sizeof value;
}
static NSURL *helperURL() {
    return [NSBundle.mainBundle.bundleURL URLByAppendingPathComponent:@"Contents/Helpers/Player"];
}

// The player owns all device changes. Closing its stdin is also a stop request,
// including when the UI dies. Keep pipe I/O off the main thread.
@interface HEQSession : NSObject
@property(strong) NSTask *task;
@property(strong) NSFileHandle *input;
@property(strong) dispatch_queue_t writes;
@property(copy) void (^event)(NSString *);
@property(copy) void (^ended)(int,NSString *);
- (BOOL)start:(NSData *)data output:(NSString *)uid error:(NSError **)error;
- (void)send:(NSData *)data;
- (void)stop;
@end
@implementation HEQSession
- (BOOL)start:(NSData *)data output:(NSString *)uid error:(NSError **)error {
    _writes=dispatch_queue_create("local.haleq.writes",DISPATCH_QUEUE_SERIAL);
    NSPipe *to=[NSPipe pipe],*from=[NSPipe pipe];
    _task=[NSTask new];_task.executableURL=helperURL();_task.arguments=@[@"live"];
    NSMutableDictionary *environment=[NSProcessInfo.processInfo.environment mutableCopy];
    environment[@"HALEQ_EXPECTED_UID"]=uid;
    _task.environment=environment;
    _task.standardInput=to;_task.standardOutput=from;_task.standardError=from;
    _input=to.fileHandleForWriting;
    if(![_task launchAndReturnError:error])return NO;
    [self send:data];
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0), ^{
        NSMutableData *pending=[NSMutableData new];
        NSMutableString *errors=[NSMutableString new];
        NSFileHandle *h=from.fileHandleForReading;
        for(;;) @autoreleasepool {
            NSData *chunk=h.availableData;
            if(!chunk.length) break;
            [pending appendData:chunk];
            while(pending.length) {
                const char *bytes=(const char *)pending.bytes;
                auto lf=(const char *)memchr(bytes,'\n',pending.length);
                if(!lf)break;
                size_t len=size_t(lf-bytes);
                NSString *line=[[NSString alloc] initWithBytes:bytes length:len encoding:NSUTF8StringEncoding];
                [pending replaceBytesInRange:NSMakeRange(0,len+1) withBytes:nullptr length:0];
                if(!line.length)continue;
                if([line hasPrefix:@"METER "] || [line isEqual:@"READY"] || [line isEqual:@"STOP"]) {
                    dispatch_async(dispatch_get_main_queue(), ^{ if(self.event)self.event(line); });
                } else if(errors.length<4096) [errors appendFormat:@"%@\n",line];
            }
            if(pending.length>8192)[pending setLength:0];
        }
        [self.task waitUntilExit];
        int rc=self.task.terminationStatus;
        if(self.task.terminationReason==NSTaskTerminationReasonUncaughtSignal) {
            NSTask *repair=[NSTask new];repair.executableURL=helperURL();repair.arguments=@[@"recover"];
            if([repair launchAndReturnError:nullptr]){
                [repair waitUntilExit];
                if(repair.terminationStatus!=0)rc=7;
            } else rc=7;
            [errors appendString:@"Плеер завершился аварийно. Проверьте системный выход."];
        }
        dispatch_async(dispatch_get_main_queue(), ^{ if(self.ended)self.ended(rc,errors); });
    });
    return YES;
}
- (void)send:(NSData *)data {
    if(_input && data.length) {
        NSFileHandle *file=_input;
        dispatch_async(_writes, ^{ [file writeData:data error:nullptr]; });
    }
}
- (void)stop {
    if(!_input)return;
    [self send:[@"quit\n" dataUsingEncoding:NSUTF8StringEncoding]];
    NSFileHandle *file=_input;_input=nil;
    dispatch_async(_writes, ^{[file closeAndReturnError:nullptr];});
}
@end
