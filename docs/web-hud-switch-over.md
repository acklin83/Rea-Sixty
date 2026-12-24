# The web Learn-HUD is the HUD: what the switch-over changed

Stage 7 of the GUI rebuild, second step, 24.12.2026. Until then the Learn-HUD
existed twice: the Lua companion `extension/scripts/rea_sixty_assignment_hud_imgui.lua`
(ReaImGui, started as a ReaScript) and the web window "Rea-Sixty Learn-HUD",
which had its own action. The web window is the HUD now and the script is gone.
The last commit that has the script is `47aa82e3`:

    git show 47aa82e3:extension/scripts/rea_sixty_assignment_hud_imgui.lua

## One door, one flag

- `reasixty_setAssignmentHud(bool)` (`main.cpp`) opens and closes the window,
  sets `g_hudEnabled`, writes `hud_on` and does what starts and ends with a HUD
  (`hudWebOpened_`: Touch to Learn off, geometry published anew, a new session
  for the page; `hudWebClosed_`: the request keys, `hud_ctx_layer`,
  `hud_touch_learn`, `hud_uf8_tab`, `hud_uf1_tab` cleared).
- Every toggle ends there: the HUD key and Shift+360 (built-in
  `learn_hud_toggle`), the action `_REASIXTY_LEARN_HUD_TOGGLE` (the focused
  panel's "HUD" button runs it), the page's "Close HUD" (`hudweb::close`), and
  the window's close box (`hudWebTick_`).
- `g_hudEnabled` is the one truth "the HUD is on". `g_hudWebShown` and
  `hudOpen_()` are gone; `hudweb::live()` answers from the flag.
- `hudWebTick_` runs once a tick before the HUD key's request is acted on: a HUD
  whose page has gone is turned off through the same door.

## Linux, where the page is in a browser

- A closed tab is noticed when its page stops saying it is there: the HUD goes
  off a few seconds after the tab (`pageThere`, 6 s).
- A HUD just turned on waits up to a minute for its page to show up once (the
  browser has to start).
- The tab cannot be closed from the extension. Turned off by the HUD key or by
  "Close HUD", the HUD is off (lamp, `hud_on`, payloads, Touch to Learn, the
  UF8's Plug-in Mode held by the tab), and the tab that stays behind is no HUD:
  it tells the extension nothing and a click in it does nothing. Turning the HUD
  on again finds the tab and opens no second one.

## What went

- The script, its embed rule in `extension/CMakeLists.txt`, its launcher,
  deploy and sync functions and the auto-start one-shot in `main.cpp`.
- ExtState `hud_imgui_running` (the script's RUN key) and the `hud_cmd` drain
  (the page calls `hudRunCommand_` directly). `hud_imgui_rect`, the script's
  window place, is no longer read or written; an old value stays in users'
  `reaper-extstate.ini`.
- The action "Rea-Sixty: Learn-HUD (web, in progress)" (`REASIXTY_WEB_HUD`).
- The script-against-web comparison in `tools/check_webui_labels.py`; a comment
  there says where the HUD's texts came from.
- The old script file is deleted from users' `Scripts/rea-sixty/` at load
  (`kLegacy`). The REAPER action earlier builds registered for it stays in the
  action list and finds no file.

## Not in the web HUD

Docking (a web window cannot be docked), and under Linux remembering the
window's place and size (there it is the browser's window).
