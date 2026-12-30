// Standalone AppKit benchmark, linked only into a disposable test bundle.
// Reuse the real editor and its synthetic-test mode without opening Player.
#import <AppKit/AppKit.h>
#import <mach/mach.h>
#include <sys/resource.h>
#include <chrono>
#include <cmath>
#include <cstdio>
#define main overtoneEditorEntry
#import "App.mm"
#undef main

namespace {
using Clock=std::chrono::steady_clock;
struct Cost {
    double cpu,footprint,rss;
    uint64_t wakeups;
    Clock::time_point time;
};
Cost cost() {
    task_power_info_data_t power{};
    task_vm_info_data_t memory{};
    mach_msg_type_number_t np=TASK_POWER_INFO_COUNT,nm=TASK_VM_INFO_COUNT;
    rusage r{};
    if(getrusage(RUSAGE_SELF,&r) ||
       task_info(mach_task_self(),TASK_VM_INFO,(task_info_t)&memory,&nm)!=KERN_SUCCESS ||
       task_info(mach_task_self(),TASK_POWER_INFO,(task_info_t)&power,&np)!=KERN_SUCCESS)std::abort();
    double cpu=r.ru_utime.tv_sec+r.ru_stime.tv_sec+
               (r.ru_utime.tv_usec+r.ru_stime.tv_usec)*1e-6;
    return {cpu,memory.phys_footprint/1048576.,memory.resident_size/1048576.,
            power.task_interrupt_wakeups,Clock::now()};
}
void spin(double seconds){
    auto end=Clock::now()+std::chrono::duration<double>(seconds);
    while(Clock::now()<end)@autoreleasepool {
        auto deadline=[NSDate dateWithTimeIntervalSinceNow:std::chrono::duration<double>(end-Clock::now()).count()];
        NSEvent *event=[NSApp nextEventMatchingMask:NSEventMaskAny untilDate:deadline
                                            inMode:NSDefaultRunLoopMode dequeue:YES];
        if(event)[NSApp sendEvent:event];
    }
}
void report(const char *stage,Cost start,unsigned packets,unsigned redraws){
    Cost end=cost();
    double elapsed=std::chrono::duration<double>(end.time-start.time).count();
    printf("APP %-17s %5.2fs CPU %6.2f%%  footprint %6.1f MiB  RSS %6.1f MiB  wakeups/s %5.2f  meter %u  updates %u\n",
           stage,elapsed,100*(end.cpu-start.cpu)/elapsed,end.footprint,end.rss,
           (end.wakeups-start.wakeups)/elapsed,packets,redraws);
    fflush(stdout);
}
}

// Follow the optional presentation hint as the installed player would.
// Deliberately keep the real DSP benchmark in a separate process.
@interface PerfPlayer : HEQSession
@property BOOL reduced;
@end
@implementation PerfPlayer
- (void)send:(NSData *)data {
    NSString *line=[[NSString alloc]initWithData:data encoding:NSUTF8StringEncoding];
    if([line isEqual:@"meter 0\n"])_reduced=YES;
    if([line isEqual:@"meter 1\n"])_reduced=NO;
}
@end

@interface PerfEditor : HEQStudio
- (int)measure;
@end
@implementation PerfEditor
- (int)measure {
    auto start=cost();
    @autoreleasepool {
        testing=YES;
        [self applicationDidFinishLaunching:[NSNotification notificationWithName:NSApplicationDidFinishLaunchingNotification object:NSApp]];
        if(catalog.count<1344 || preferences || session)return 1;
        [self loadDevice];
        for(NSDictionary *p in catalog)if([nameOf(p) isEqual:@"Sony WH-1000XM5"]){
            [self activate:p];break;
        }
        if([working[@"bands"] count]!=10)return 2;
        [NSApp activate];[window orderFrontRegardless];
        [window displayIfNeeded];
        report("open",start,0,0);
    }
    poller=[NSTimer scheduledTimerWithTimeInterval:1 repeats:YES block:^(NSTimer *){[self pollOutput];}];
    spin(1.0);
    // Idle polling reads the default output. The synthetic
    // session never starts a process, opens a device or writes preferences.
    for(int phase=0;phase<4;phase++) {
        if(phase==2){
            [window orderFrontRegardless];
            session=[PerfPlayer new];[self handle:@"READY"];
        }
        if(phase%2==1)[window orderOut:nil];
        spin(0.8);
        BOOL fast=session && ![(PerfPlayer *)session reduced];
        __block unsigned packets=0,paints=0;
        NSTimer *meterTimer=nil;
        if(session)meterTimer=[NSTimer scheduledTimerWithTimeInterval:fast?.05:.5 repeats:YES block:^(NSTimer *){
            ++packets;
            NSString *before=self->meter.toolTip;
            [self handle:[NSString stringWithFormat:@"METER 0.%03u %u 0 0",(packets*337)%1000,packets*10]];
            if(![before isEqual:self->meter.toolTip])++paints;
        }];
        auto begin=cost();
        spin(6.);
        [meterTimer invalidate];
        const char *stages[]={"idle-visible","idle-hidden","meter-visible","meter-hidden"};
        report(stages[phase],begin,packets,paints);
        // Separate transient effects of the first window presentation from
        // sustained idle activity. Do not hide or reconfigure the window.
        if(phase==0){
            auto warm=cost();
            spin(15.);
            report("idle-visible-warm",warm,0,0);
        }
        if(session && packets<8)return 3;
        if(phase==2 && (!fast || paints<8)){
            if(window.occlusionState & NSWindowOcclusionStateVisible)return 6;
            puts("Visible sample unavailable: window occluded on this host.");
        }
        if(phase==3 && [self respondsToSelector:NSSelectorFromString(@"syncMeterVisibility")] && (fast || paints))return 7;
    }
    [window orderFrontRegardless];spin(1.1);
    if((window.occlusionState & NSWindowOcclusionStateVisible) && [(PerfPlayer *)session reduced])return 8;
    [poller invalidate];poller=nil;ready=NO;session=nil;[self syncSession];
    [window orderOut:nil];
    // A scripted sequence of read-only CLI calls against the 10-band profile.
    auto query=cost();
    for(int i=0;i<500;i++)@autoreleasepool{
        if(![self agentRequest:@{@"command":@"status",@"args":@[],@"apply":@NO}][@"ok"])return 4;
    }
    printf("APP 500 local status calls: %.2f ms CPU\n",1000*(cost().cpu-query.cpu));
    return preferences || session?5:0;
}
@end
int main(){
    @autoreleasepool {
        [NSApplication.sharedApplication setActivationPolicy:NSApplicationActivationPolicyAccessory];
        __attribute__((objc_precise_lifetime)) PerfEditor *editor=[PerfEditor new];
        return [editor measure];
    }
}
