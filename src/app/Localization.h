#pragma once
#import <Foundation/Foundation.h>

// Russian keys also serve standalone tools and tests without app resources.
// AppKit selects the user's language. Only the headless tests set a bundle.
namespace overtone::language {
inline NSBundle *testBundle;
inline BOOL selectForSmokeTest(NSString *language) {
    NSString *file=[NSBundle.mainBundle pathForResource:language ofType:@"lproj"];
    testBundle=file?[NSBundle bundleWithPath:file]:nil;
    return testBundle!=nil;
}
}
static inline NSString *OT(NSString *key) NS_FORMAT_ARGUMENT(1);
static inline NSString *OT(NSString *key) {
    NSBundle *bundle=overtone::language::testBundle?:NSBundle.mainBundle;
    return [bundle localizedStringForKey:key value:key table:@"Localizable"];
}
