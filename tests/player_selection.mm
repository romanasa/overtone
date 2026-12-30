#import "../src/app/PlayerSelection.h"
#include <cassert>
#include <cstdio>

using namespace overtone::players;

static void testSelection(NSString *playerHash, NSString *bridgeHash, NSURL *temp) {
    NSURL *build = [NSURL fileURLWithPath:@"build" isDirectory:YES];
    NSURL *player = [build URLByAppendingPathComponent:@"Player"];
    NSURL *bundled = [build URLByAppendingPathComponent:@"Overtone.app/Contents/Helpers/Player"];
    NSURL *bridge = [build URLByAppendingPathComponent:@"HALEQ.driver/Contents/Helpers/Bridge"];
    NSURL *info = [build URLByAppendingPathComponent:@"HALEQ.driver/Contents/Info.plist"];
    NSMutableDictionary *metadata = [[NSDictionary dictionaryWithContentsOfURL:info error:nil] mutableCopy];
    assert([pin(metadata) isEqual:playerHash]);
    assert(![playerHash isEqual:bridgeHash]);

    // Bridge stands in for a signed helper from a different build. Never execute it.
    assert([selectPlayer(metadata, bridge, player) isEqual:player]);
    assert([selectPlayer(metadata, bundled, bridge) isEqual:bundled]);
    assert([selectPlayer(metadata, bundled, player) isEqual:bundled]);
    assert(!selectPlayer(metadata, bridge, nil));
    for (NSString *name in @[@"link", @"unsigned", @"nonexec", @"missing"]) {
        NSURL *invalid = [temp URLByAppendingPathComponent:name];
        assert(!selectPlayer(metadata, invalid, nil));
        assert([selectPlayer(metadata, invalid, player) isEqual:player]);
    }

    assert(!selectPlayer(nil, bundled, player));
    metadata[@"CFBundleIdentifier"] = @"other.driver";
    assert(!pin(metadata));
    metadata[@"CFBundleIdentifier"] = @"local.haleq.driver";
    [metadata removeObjectForKey:@"HALEQPlayerCDHash"];
    assert(!selectPlayer(metadata, bundled, player));
    for (id invalid in @[@1, @"", [playerHash substringToIndex:39],
                         [playerHash stringByAppendingString:@"0"],
                         [[playerHash substringToIndex:39] stringByAppendingString:@"g"]]) {
        metadata[@"HALEQPlayerCDHash"] = invalid;
        assert(!pin(metadata));
    }

#if defined(__arm64__)
    NSString *native = @"HALEQPlayerCDHash_arm64", *other = @"HALEQPlayerCDHash_x86_64";
#else
    NSString *native = @"HALEQPlayerCDHash_x86_64", *other = @"HALEQPlayerCDHash_arm64";
#endif
    // Neither the generic pin nor the other slice can authorize a package helper.
    metadata[@"HALEQPlayerCDHash"] = playerHash;
    metadata[@"OvertonePackage"] = @"other.pkg";
    assert(!pin(metadata));
    metadata[@"OvertonePackage"] = @"local.haleq.pkg";
    metadata[other] = playerHash;
    assert(!selectPlayer(metadata, bundled, player));
    metadata[native] = @"broken";
    assert(!pin(metadata));
    metadata[native] = bridgeHash;
    assert([pin(metadata) isEqual:bridgeHash]);
    assert(!selectPlayer(metadata, bundled, player));
    assert([selectPlayer(metadata, bundled, bridge) isEqual:bridge]);
}

int main(int argc, char **argv) {
    @autoreleasepool {
        if (argc == 2) {
            // A standalone process has no bundled helper. Check the actual installer lifecycle.
            NSString *expected = @(argv[1]);
            if ([expected isEqual:@"--absent"]) assert(!resolve());
            else assert([resolve().path isEqual:expected]);
        } else {
            assert(argc == 4);
            testSelection(@(argv[1]), @(argv[2]), [NSURL fileURLWithPath:@(argv[3]) isDirectory:YES]);
        }
        std::puts("PASS Player selection");
    }
}
