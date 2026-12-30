#pragma once
#import <Carbon/Carbon.h>
#import <ServiceManagement/ServiceManagement.h>

// Register just two system shortcuts. No event tap, keyboard monitor or
// Accessibility permission. Failure of either registration rolls back both.
// Reserve both keys exclusively. A second conflict must release the first.
template<class Reserve,class Cancel>
static bool reserveShortcuts(Reserve reserve,Cancel cancel){
    if(!reserve(kVK_ANSI_O,1,kEventHotKeyExclusive))return false;
    if(reserve(kVK_ANSI_B,2,kEventHotKeyExclusive))return true;
    cancel();return false;
}

@interface OTShortcuts : NSObject {
    EventHotKeyRef show, bypass;
    EventHandlerRef handler;
}
@property(copy) void (^onPress)(BOOL bypass);
- (BOOL)enable;
- (void)disable;
@end

static OSStatus shortcutEvent(EventHandlerCallRef,EventRef event,void *context) {
    EventHotKeyID idKey{};
    if(GetEventParameter(event,kEventParamDirectObject,typeEventHotKeyID,nullptr,
                         sizeof(idKey),nullptr,&idKey)!=noErr || idKey.signature!=0x4f544551 ||
       (idKey.id!=1 && idKey.id!=2))return eventNotHandledErr;
    OTShortcuts *owner=(__bridge OTShortcuts *)context;
    if(owner.onPress)owner.onPress(idKey.id==2);
    return noErr;
}
@implementation OTShortcuts
- (void)disable {
    if(show)UnregisterEventHotKey(show);
    if(bypass)UnregisterEventHotKey(bypass);
    if(handler)RemoveEventHandler(handler);
    show=bypass=nullptr;handler=nullptr;
}
- (void)dealloc {[self disable];}
- (BOOL)enable {
    if(handler)return YES;
    EventTypeSpec key{kEventClassKeyboard,kEventHotKeyPressed};
    const auto target=GetApplicationEventTarget();
    const auto modifiers=cmdKey|optionKey|controlKey;
    if(InstallEventHandler(target,shortcutEvent,1,&key,(__bridge void *)self,&handler)!=noErr ||
       !reserveShortcuts([&](UInt32 code,UInt32 number,OptionBits flags){
           return RegisterEventHotKey(code,modifiers,{0x4f544551,number},target,flags,
                                      number==1?&show:&bypass)==noErr;
       },[&]{[self disable];})) {
        [self disable];return NO;
    }
    return YES;
}
@end


static bool smokeShortcuts(){
    int mask=0;
    auto reserve=[&](UInt32 key,UInt32 number,OptionBits flags){
        if(flags!=kEventHotKeyExclusive)return false;
        if(key==kVK_ANSI_O && number==1){mask=1;return true;}
        if(key==kVK_ANSI_B && number==2)mask|=2;
        return false;
    };
    int released=0;
    return !reserveShortcuts(reserve,[&]{released=mask;mask=0;}) && released==3 && !mask;
}
