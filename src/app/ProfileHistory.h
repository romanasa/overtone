#pragma once
#import "Model.h"

// Keep only filter parameters. External URLs, notes, volume and routing state
// do not belong in recoverable checkpoints.
namespace overtone::versions {
static NSDictionary *parameters(NSDictionary *p){
    if(!validProfile(p))return nil;
    NSMutableArray *bands=[NSMutableArray new];
    for(NSDictionary *b in p[@"bands"])
        [bands addObject:[b dictionaryWithValuesForKeys:@[@"type",@"hz",@"db",@"q",@"enabled",@"channel"]]];
    NSString *name=nameOf(p);
    if(name.length>256)name=[name substringWithRange:[name rangeOfComposedCharacterSequencesForRange:NSMakeRange(0,255)]];
    return @{@"name":name,@"preamp":p[@"preamp"],@"bands":[bands copy]};
}
static NSArray *entries(id stored,NSString *uid,NSDictionary *add=nil){
    if(!uid.length)return @[];
    NSMutableArray *items=[NSMutableArray new];
    NSDictionary *next=parameters(add);
    if(next)[items addObject:@{@"date":NSDate.date,@"profile":next}];
    if([stored isKindOfClass:NSDictionary.class] && [stored[uid] isKindOfClass:NSArray.class]){
        for(id item in stored[uid]){
            if(![item isKindOfClass:NSDictionary.class] || ![item[@"date"] isKindOfClass:NSDate.class])continue;
            NSDictionary *p=parameters(item[@"profile"]);
            if(!p || [p isEqual:next])continue;
            [items addObject:@{@"date":item[@"date"],@"profile":p}];
            if(items.count==16)break;
        }
    }
    return items;
}
static NSDictionary *restore(NSDictionary *edited,NSDictionary *saved){
    NSDictionary *p=parameters(saved);
    if(!p || !validProfile(edited))return nil;
    NSMutableDictionary *result=[edited mutableCopy];
    result[@"preamp"]=p[@"preamp"];result[@"bands"]=p[@"bands"];
    return [result copy];
}
}
