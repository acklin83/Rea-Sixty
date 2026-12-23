#pragma once
//
// Stage 0 of the web-window plan: a test window that measures itself.
//
// Before a single settings page moves to a web view, this answers what nobody
// has measured: does a web view come up inside REAPER's process, and do the keys
// typed into one of its fields reach the field, or does REAPER take them for its
// own shortcuts. The page has three fields, one per answer the keyboard hook can
// give REAPER, and it scores them itself. Everything it finds goes into
// rea_sixty_web_stage0.log (LogPath.h), so there is nothing to tick off by hand.
//
// ⛔ Only registered with ExtState rea_sixty/web_stage0 set: no customer sees
// the action. Nothing here touches the settings window.
//
#include <string>

namespace uf8::webspike {

// Main thread. The action: open the test window, or close it when it is open.
void toggle();
// Main thread, every timer tick: the transport watch.
void tick();
// REAPER is unloading the extension.
void shutdown();

// ── The platform's half (WebSpike_mac.mm, WebSpike_win.cpp, WebSpike_linux.cpp) ──
// Opens the window on `html`. false: there is no web view here; the log says why.
bool platOpen(const std::string& html);
void platClose();
bool platVisible();
// Our window has the keyboard.
bool platIsKey();
// Runs `js` in the page.
void platEval(const std::string& js);
// One word for the log and the page: "mac", "windows", "linux".
const char* platName();

// ── From the platform's half ──
// A message of the page: `kind`, then what it carries.
void fromPage(const std::string& kind, const std::string& text);
// The window went away (close box, or platClose).
void windowClosed();
// Field E of round 2: the window hands plain keys to its field before the menu.
bool windowTakesKeys();
void logLine(const char* fmt, ...);

} // namespace uf8::webspike
