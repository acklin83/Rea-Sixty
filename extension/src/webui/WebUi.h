#pragma once
//
// Rea-Sixty's settings as a web window (.local-docs/gui-facelift/BAUPLAN.md,
// stage 1): the shell. One local server (LocalPageServer), one window per page
// set (WebUiWindow), the page embedded in the extension (extension/webui), and
// one model per pane (WebUiModel.h).
//
// ⇨ HIDDEN FOR NOW. It runs from its own action, "Rea-Sixty: Settings (web,
// in progress)", and the ImGui window stays the settings window until every
// pane has moved.
//
namespace uf8::webui {

// Main thread. Opens the web settings window, or closes it when it is open.
void toggleSettings();
// Main thread. The same for the Learn-HUD's window (Model_Hud.cpp), from its own
// action; the Lua HUD stays what the HUD key opens until the switch-over.
void toggleHud();
// The web settings window is open (in a browser: its page is there). Any thread:
// it is a copy the main thread keeps, for the 360 key's LED.
bool settingsOpen();
// Main thread. The Learn-HUD's page is there: in its window, or under Linux in
// a browser. The extension keeps the HUD's data up while it is (main.cpp,
// hudWebTick_).
bool hudShown();
// Main thread. Closes the Learn-HUD's window. false: its page is in a browser,
// which cannot be closed from here.
bool closeHud();
// A field of one of the web windows has the keyboard. Any thread.
bool hasKeyboard();
// REAPER is unloading the extension.
void shutdown();

} // namespace uf8::webui
