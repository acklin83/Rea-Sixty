// macOS scroll wheel under the mouse pointer, for the "Mousewheel" encoder mode.
//
// Why this exists: posting a wheel event system-wide (CGEventPost) needs the
// user to give REAPER control of the whole Mac: Accessibility up to macOS 26,
// "System & App Protection Override" from 27.3. Without it macOS drops the event
// and says nothing, so the encoder looks dead. A window that belongs to REAPER
// does not need that: we build the event and hand it to the view under the
// pointer ourselves. Only a window of another process (a browser, a bridged
// plug-in's own window) still takes the system-wide route.

#import <AppKit/AppKit.h>
#import <ApplicationServices/ApplicationServices.h>
#import <Foundation/Foundation.h>

#include <time.h>

namespace uf8 {

// A vertical wheel event of whole lines, stamped with the current time and the
// modifier keys held. Caller releases. One line per detent and no less: many
// plug-ins gather the delta up to a line, so half a line turned two detents into
// one change.
//
// The unit is LINE, never pixel: a pixel event calls itself a trackpad
// (hasPreciseScrollingDeltas), and then a detent moves less. JUCE turns a knob
// half as far, a web view (our own Settings) scrolls 10 pixels instead of 40.
static CGEventRef newScrollEvent_(int lines)
{
    CGEventRef ev = CGEventCreateScrollWheelEvent(
        nullptr, kCGScrollEventUnitLine, 1, lines);
    if (!ev) return nullptr;
    // An event that never went through the window server carries no time of its
    // own, and JUCE's Slider drops a wheel event whose time equals the last one.
    CGEventSetTimestamp(ev, clock_gettime_nsec_np(CLOCK_UPTIME_RAW));
    // The keyboard's own modifiers, so a plug-in's "hold Cmd for fine" works.
    CGEventSetFlags(ev, CGEventSourceFlagsState(
                            kCGEventSourceStateCombinedSessionState));
    return ev;
}

// Deliver to a window of this process. False = there is none under the pointer.
static bool scrollOwnWindow_(int lines)
{
    const NSPoint mouse = [NSEvent mouseLocation];
    const NSInteger num = [NSWindow windowNumberAtPoint:mouse
                            belowWindowWithWindowNumber:0];
    NSWindow* win = [NSApp windowWithWindowNumber:num];
    if (!win) return false;

    const NSPoint inWin = [win convertPointFromScreen:mouse];
    NSView* content = [win contentView];
    NSView* frame   = [content superview];
    NSView* view = frame
        ? [content hitTest:[frame convertPoint:inWin fromView:nil]] : nil;
    if (!view) return true;   // our window, nothing in it to scroll

    NSArray<NSScreen*>* screens = [NSScreen screens];
    if (screens.count == 0) return true;

    CGEventRef cg = newScrollEvent_(lines);
    if (!cg) return true;
    // +eventWithCGEvent: has no window for this event, so -locationInWindow
    // comes back as the event's location flipped on the primary screen. Set it
    // so that the result IS the point in the target window.
    CGEventSetLocation(cg, CGPointMake(
        inWin.x, NSHeight([[screens objectAtIndex:0] frame]) - inWin.y));
    NSEvent* ev = [NSEvent eventWithCGEvent:cg];
    CFRelease(cg);
    if (ev) [view scrollWheel:ev];
    return true;
}

static void scrollUnderMouse_(int lines)
{
    @autoreleasepool {
        if (scrollOwnWindow_(lines)) return;
        // Another process's window: needs the user's permission, see above.
        CGEventRef ev = newScrollEvent_(lines);
        if (!ev) return;
        CGEventPost(kCGHIDEventTap, ev);
        CFRelease(ev);
    }
}

// Scroll by `lines` (positive = up) whatever is under the mouse pointer.
void macosScrollUnderMouse(int lines)
{
    if (lines == 0) return;
    if ([NSThread isMainThread]) { scrollUnderMouse_(lines); return; }
    dispatch_async(dispatch_get_main_queue(), ^{ scrollUnderMouse_(lines); });
}

} // namespace uf8
