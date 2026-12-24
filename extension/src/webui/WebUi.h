#pragma once
//
// Rea-Sixty's settings as a web window (.local-docs/gui-facelift/BAUPLAN.md,
// stage 1): the shell. One local server (LocalPageServer), one window per page
// set (WebUiWindow), the page embedded in the extension (extension/webui), and
// one model per pane (WebUiModel.h).
//
// ⇨ THE WEB WINDOW IS THE SETTINGS WINDOW since stage 7 (main.cpp, where
// g_mixerToggleRequest is acted on, says how the ImGui window still comes), and
// the Learn-HUD's web window is the Learn-HUD (main.cpp,
// reasixty_setAssignmentHud).
//
namespace uf8::webui {

// Main thread. Opens the web settings window, or closes it when it is open.
void toggleSettings();
// Main thread. The same for the Learn-HUD's window (Model_Hud.cpp). Only
// reasixty_setAssignmentHud (main.cpp) calls it: the HUD's flag, the HUD key's
// lamp and what the extension publishes go with the window there.
void toggleHud();
// The web settings window is open (in a browser: its page is there). Any thread:
// it is a copy the main thread keeps, for the 360 key's LED.
bool settingsOpen();
// Main thread. The Learn-HUD's page is there: in its window, or under Linux in
// a browser (true until a few seconds after its tab was closed). The HUD is
// turned off when its page has gone (main.cpp, hudWebTick_).
bool hudShown();
// Main thread. Closes the Learn-HUD's window. false: its page is in a browser,
// which cannot be closed from here.
bool closeHud();
// A field of one of the web windows has the keyboard. Any thread.
bool hasKeyboard();
// REAPER is unloading the extension.
void shutdown();

} // namespace uf8::webui
