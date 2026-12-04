// Whether a program runs, by its bundle identifier (DawMidi.h, appRunning).
#import <AppKit/AppKit.h>

#include "DawMidi.h"

namespace orc::daw {

bool appRunning(const std::string& bundleId)
{
    if (bundleId.empty()) return true;
    @autoreleasepool {
        NSString* s = [NSString stringWithUTF8String:bundleId.c_str()];
        return s && [NSRunningApplication runningApplicationsWithBundleIdentifier:s].count > 0;
    }
}

} // namespace orc::daw
