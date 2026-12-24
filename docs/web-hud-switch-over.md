# Making the web Learn-HUD the HUD: what that commit changes

From the build of stage 5 (lines as of `e93964e4`; find the functions by name).
Until then the Lua HUD stays the HUD and the web window opens only with
ExtState `rea_sixty` / `web_wip` = 1.

`extension/src/main.cpp`
- `reasixty_setAssignmentHud`: open and close the web window instead of
  `reasixty_syncAssignmentHudRun()`; every toggle goes through here.
- `reasixty_assignmentHudRunning`: answer `uf8::webui::hudShown()` instead of
  `hud_imgui_running`.
- `reasixty_toggleAssignmentHud`, `reasixty_deployAssignmentHudLua`,
  `assignmentHudLuaPath_`, `reasixty_syncAssignmentHudRun`: delete.
- The auto-start one-shot that calls the sync: drop it. The reconcile after it
  stays and then follows the window's close box.
- The toggle request, the built-in `learn_hud_toggle` and its action: unchanged.
- `hudWebTick_`, `g_hudWebShown`, `hudOpen_()`: the handover goes and the two
  flags become one. Keep the open/close bookkeeping (session count, Touch to
  Learn off, clearing the request keys).
- `hudAlive`: `hudShown()` only.
- The `hud_cmd` ExtState drain goes; `hudRunCommand_` stays.
- The action "Rea-Sixty: Learn-HUD (web, in progress)" goes (descriptor, command
  id, dispatch, registration).
- The lamp reads `g_hudEnabled`; fine once that follows the window.
- `#include "assignment_hud_lua.h"` goes.
- Add `rea_sixty_assignment_hud_imgui.lua` to `kLegacy`, so the old script is
  removed from users' Scripts folder.

Elsewhere
- `extension/src/webui/WebUi.cpp` `toggleHud`: remove the `web_wip` gate;
  `WebUi.h` comment.
- `extension/CMakeLists.txt`: the script's embed rule and its dependency go.
- `extension/scripts/rea_sixty_assignment_hud_imgui.lua`: delete.
- `extension/scripts/rea_sixty_focused_panel_imgui.lua`: the "HUD" button runs
  `_REASIXTY_LEARN_HUD_TOGGLE`; no change.
- `extension/src/Bindings.cpp`: `learn_hud_toggle` (Shift+360 as shipped,
  labels); no change.
- `extension/tools/check_webui_labels.py` (`HUD_LUA`, `hud_lua()`): goes with
  the script.
- `docs/USER-MANUAL.md`: the Learn-HUD chapter (ReaImGui, docking) and its
  pictures.

Not built in the web HUD: docking (a web window cannot be docked), remembering
the window's place and size under Linux (there it is the browser's window).
