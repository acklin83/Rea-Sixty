// The Learn-HUD as a web window of its own (.local-docs/gui-facelift/BAUPLAN.md,
// stage 5): it takes the place of the companion script
// scripts/rea_sixty_assignment_hud_imgui.lua.
//
// ⇨ IN PROGRESS: the window, its action and its place in the state are here;
// what the HUD shows is not yet. Until it is, the action "Rea-Sixty: Learn-HUD
// (web, in progress)" only opens the window for a developer (ExtState
// rea_sixty / web_wip = 1), and the Lua HUD stays the HUD.
//
// The HUD is not a pane of the settings window: it is not in the rail, and its
// state rides beside the shown pane's under "hud" while its window is open
// (WebUiPages.cpp, buildState). A message of its page names the page "hud".
#include "WebUiForm.h"
#include "WebUiModel.h"

namespace uf8::webui {

namespace {

void describe(Form&) {}

} // namespace

UF8_WEBUI_FORM_MODEL(kHudModel, "hud", describe)

} // namespace uf8::webui
