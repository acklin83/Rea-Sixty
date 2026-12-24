#pragma once
//
// The panes of the web settings window, without a socket, a window or REAPER's
// API: which pane has moved, the state the page is sent, and what a message of
// the page does. WebUi.cpp runs this inside REAPER; tools/webui_demo.cpp runs
// the same code with stand-ins for the extension's functions, so a pane can be
// looked at and clicked through without REAPER.
//
// ⛔ MAIN THREAD ONLY inside REAPER (WebUiModel.h).
//
#include "WebUiModel.h"

#include <string>

namespace uf8::webui {

// What the shell remembers between two messages.
struct Shell {
    std::string page  = "about";   // the pane the page shows
    std::string query;             // the rail's search field
    bool        textFocus = false; // a field of the page has the keyboard
    bool        hud = false;       // the Learn-HUD's window is open: its state rides along
    // The settings window is open. Without it the shown pane's model is not
    // asked for its state: asking is what makes a pane work (Bindings pins the
    // surface to the set being edited and takes presses as picks, FX Learn
    // follows the focused plug-in, Exchange fetches), and none of that may go
    // on behind a Learn-HUD that is open alone.
    bool        settings = true;
};

// The whole state for the page: the shell (rail, search hits, theme) and the
// shown pane's data, and under "hud" the Learn-HUD's while its window is open
// (every page gets the whole state and takes its part). `platform`: "mac",
// "windows", "linux".
std::string buildState(const Shell& sh, const char* platform);
// One message of the page.
void handleMessage(const std::string& text, Shell& sh);
// A pane of this id exists (a rail id of the settings window).
bool paneExists(const std::string& id);

} // namespace uf8::webui
