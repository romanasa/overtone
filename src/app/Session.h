#pragma once
#import "Localization.h"
#import <Foundation/Foundation.h>
#import "Outputs.h"
#import "PlayerSelection.h"
#include <signal.h>

// AppKit only writes to Overtone. Player owns the link to the physical output.
template<class T>
static bool virtualControl(AudioDeviceID device,UInt32 selector,T& value,bool write=false) {
    if(!device || !isOvertone(outputUID(device)))return false;
    AudioObjectPropertyAddress a={selector,kAudioObjectPropertyScopeOutput,kAudioObjectPropertyElementMain};
    UInt32 size=sizeof value;
    if(!AudioObjectHasProperty(device,&a))return false;
    if(write)return !AudioObjectSetPropertyData(device,&a,0,nullptr,size,&value);
    return !AudioObjectGetPropertyData(device,&a,0,nullptr,&size,&value) && size==sizeof value;
}

// The player owns the virtual route. Closing its stdin is also a stop request,
// including when the UI dies. Keep pipe I/O off the main thread.
@interface HEQSession : NSObject
@property(strong) NSTask *task;
@property(strong) NSFileHandle *input;
@property(strong) dispatch_queue_t writes;
@property BOOL volumeLinked;
@property BOOL meterHidden;
@property BOOL testActive;
@property BOOL supportsTestControl;
@property(copy) void (^event)(NSString *);
@property(copy) void (^ended)(int,NSString *);
- (BOOL)start:(NSData *)data output:(NSString *)uid error:(NSError **)error;
- (void)send:(NSData *)data;
- (void)stopAfterPause:(BOOL)paused;
@end
@implementation HEQSession
- (BOOL)start:(NSData *)data output:(NSString *)uid error:(NSError **)error {
    NSString *sessionPin=nil;
    NSURL *player=overtone::players::resolve(&sessionPin);
    if(!player){
        if(error)*error=[NSError errorWithDomain:@"local.haleq.app" code:3 userInfo:@{
            NSLocalizedDescriptionKey:overtone::players::mismatch()}];
        return NO;
    }
    _writes=dispatch_queue_create("local.haleq.writes",DISPATCH_QUEUE_SERIAL);
    NSPipe *to=[NSPipe pipe],*from=[NSPipe pipe];
    _task=[NSTask new];_task.executableURL=player;_task.arguments=@[@"live"];
    NSMutableDictionary *environment=[NSProcessInfo.processInfo.environment mutableCopy];
    environment[@"HALEQ_EXPECTED_UID"]=uid;
    const auto originalEQ=heq::audio::find(heq::audio::testUID);
    _task.environment=environment;
    _task.standardInput=to;_task.standardOutput=from;_task.standardError=from;
    _input=to.fileHandleForWriting;
    if(![_task launchAndReturnError:error])return NO;
    [self send:data];
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0), ^{
        NSMutableData *pending=[NSMutableData new];
        NSMutableString *errors=[NSMutableString new];
        NSFileHandle *h=from.fileHandleForReading;
        // Track the pipe in order, independently of pending AppKit updates.
        BOOL linked=NO,ready=NO;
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
                if([line isEqual:@"VOLUME LINKED"])linked=YES;
                if([line isEqual:@"VOLUME SOFTWARE"])linked=NO;
                if([line isEqual:@"WAIT DEVICE"] || [line isEqual:@"WAIT STEREO"])linked=ready=NO;
                if([line isEqual:@"READY"])ready=YES;
                if([line isEqual:@"TEST ON"] || [line isEqual:@"TEST OFF"]) {
                    dispatch_async(dispatch_get_main_queue(), ^{
                        self.supportsTestControl=YES;
                        self.testActive=[line isEqual:@"TEST ON"];
                    });
                } else if([line hasPrefix:@"METER "] || [line isEqual:@"READY"] || [line isEqual:@"STOP"] ||
                   [line isEqual:@"VOLUME LINKED"] || [line isEqual:@"VOLUME SOFTWARE"] ||
                   [line isEqual:@"WAIT DEVICE"] || [line isEqual:@"WAIT STEREO"]) {
                    dispatch_async(dispatch_get_main_queue(), ^{ if(self.event)self.event(line); });
                } else if(errors.length<4096) [errors appendFormat:@"%@\n",line];
            }
            if(pending.length>8192)[pending setLength:0];
        }
        [self.task waitUntilExit];
        int rc=self.task.terminationStatus;
        if(self.task.terminationReason==NSTaskTerminationReasonUncaughtSignal) {
            // The editor may have been rebuilt while playing. Revalidate the
            // helper and allow the same signed player at its installed path.
            NSString *currentPin=nil;
            NSURL *recovery=overtone::players::resolve(&currentPin);
            // Older helpers lack the level check. Never fall back to their
            // unconditional recovery after a signal.
            NSTask *repair=[NSTask new];repair.executableURL=recovery;repair.arguments=@[@"recover-linked"];
            environment[@"HALEQ_EXPECTED_EQ_ID"]=@(originalEQ).stringValue;
            repair.environment=environment;
            if(ready && linked && originalEQ && recovery && [currentPin isEqual:sessionPin] && [repair launchAndReturnError:nullptr]){
                [repair waitUntilExit];
                if(repair.terminationStatus!=0)rc=7;
            } else rc=7;
            [errors appendString:OT(@"Плеер завершился аварийно. Проверьте системный выход.")];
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
- (void)stopAfterPause:(BOOL)paused {
    if(!_input)return;
    // A beta Player ignores the extension and consumes the plain quit.
    NSString *command=paused?@"quit-paused\nquit\n":@"quit\n";
    [self send:[command dataUsingEncoding:NSUTF8StringEncoding]];
    NSFileHandle *file=_input;_input=nil;
    dispatch_async(_writes, ^{[file closeAndReturnError:nullptr];});
}
@end
