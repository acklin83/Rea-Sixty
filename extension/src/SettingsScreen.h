#pragma once
//
// SettingsScreen — what Rea-Sixty's settings decide and do, behind the web
// settings window (src/webui). The panes' models call into SettingsScreen.cpp
// through the façades in webui/*Backend*.h; this header holds the one function
// that has no façade of its own.
//
// (Until stage 7 of the GUI rebuild, 24.12.2026, this header exposed the draw
// functions of the ReaImGui settings window, one per pane. The last commit
// with them is 4b4c03ff.)
//
// Persistence goes through ExtState `rea_sixty` (per-project) + JSON config
// (global) per docs/bindings.md §"Config File".
//

#include <string>

namespace uf8 {

// Every key that fires the named builtin, as the Modes pane names them
// ("Layer 1 SOFT KEY 3 + Shift (long press); …"); "" = bound nowhere.
std::string settingsBoundKeysText(const char* builtinName);

} // namespace uf8
