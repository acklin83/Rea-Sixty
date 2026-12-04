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

std::vector<std::pair<std::string, std::string>> runningApps()
{
    std::vector<std::pair<std::string, std::string>> v;
    @autoreleasepool {
        for (NSRunningApplication* a in NSWorkspace.sharedWorkspace.runningApplications) {
            if (a.activationPolicy != NSApplicationActivationPolicyRegular || !a.bundleIdentifier) continue;
            v.emplace_back(a.bundleIdentifier.UTF8String ?: "", a.localizedName.UTF8String ?: "");
        }
    }
    return v;
}

} // namespace orc::daw
