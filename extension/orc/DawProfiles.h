#pragma once
//
// ⇨ DAW PROFILES (ORC DAW Bridge plan, block E1). A profile is data, not code per
// DAW: what the settings page calls it, which program it is (so ORC knows when it
// quits, Frank 04.12.2026: MCU has no goodbye), and later the soft keys and
// global keys from SSL's UF8 User Guide.

#include <string>

namespace orc::daw {

struct Profile {
    std::string name;   // on the settings page and the UF8's scribble
    std::string app;    // the DAW's bundle identifier on the Mac, "" = not watched
};

// Logic Pro: the bundle identifier read from /Applications/Logic Pro.app on the
// Mac Studio, 04.12.2026.
inline Profile logicProfile() { return { "Logic", "com.apple.logic10" }; }

} // namespace orc::daw
