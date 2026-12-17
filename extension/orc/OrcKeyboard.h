#pragma once
//
// Shift on the computer's keyboard, read at the moment of a press. Only for a gesture
// that asks: ORC runs in the background, so a standing mirror as in Rea-Sixty
// would switch the soft keys' Shift lamps with every capital typed anywhere.

#if defined(_WIN32)
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <windows.h>
#elif defined(__APPLE__)
#  include <CoreGraphics/CoreGraphics.h>
#else
// ⇨ LINUX: the X server's modifier mask through libX11 loaded at run time
// (src/linux_keys.cpp). Under Wayland there is none: everything reads not held.
#  include "LinuxKeyMods.h"
#  include <mutex>
#endif

namespace orc {

// Shift, Cmd (the Windows key on Windows), Ctrl and Alt/Option, read now. For
// orc.modifiers(), at the moment a script asks.
struct KeyboardMods { bool shift = false, cmd = false, ctrl = false, alt = false; };
inline KeyboardMods keyboardModifiers()
{
    KeyboardMods m;
#if defined(_WIN32)
    m.shift = (::GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
    m.cmd   = (::GetAsyncKeyState(VK_LWIN) & 0x8000) != 0 || (::GetAsyncKeyState(VK_RWIN) & 0x8000) != 0;
    m.ctrl  = (::GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
    m.alt   = (::GetAsyncKeyState(VK_MENU) & 0x8000) != 0;
#elif !defined(__APPLE__)
    static std::mutex mx;   // one display connection, any thread
    std::lock_guard<std::mutex> lk(mx);
    const linuxkeys::Mods k = linuxkeys::held();
    m.shift = k.shift; m.ctrl = k.ctrl; m.alt = k.alt;
#else
    const CGEventFlags f = CGEventSourceFlagsState(kCGEventSourceStateCombinedSessionState);
    m.shift = (f & kCGEventFlagMaskShift) != 0;
    m.cmd   = (f & kCGEventFlagMaskCommand) != 0;
    m.ctrl  = (f & kCGEventFlagMaskControl) != 0;
    m.alt   = (f & kCGEventFlagMaskAlternate) != 0;
#endif
    return m;
}

inline bool keyboardShiftHeld()
{
#if defined(_WIN32)
    // 0 while an elevated program has the foreground: then Shift does nothing.
    return (::GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
#elif !defined(__APPLE__)
    return keyboardModifiers().shift;
#else
    return (CGEventSourceFlagsState(kCGEventSourceStateCombinedSessionState)
            & kCGEventFlagMaskShift) != 0;
#endif
}

} // namespace orc
