#pragma once
#import <Foundation/Foundation.h>

// Returns editable snapshots. Import never changes the live audio configuration.
// A multi-page document may contain alternatives, or sections of a single EQ.
NSArray<NSDictionary *> *HEQImport(NSURL *url, NSError **error);
NSArray<NSDictionary *> *HEQParseText(NSString *text, NSError **error);
NSString *HEQExportAPO(NSDictionary *profile, NSError **error);
