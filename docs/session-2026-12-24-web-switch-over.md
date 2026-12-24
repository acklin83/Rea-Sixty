# Session 24.12.2026: the web windows are the windows

Stage 7 of the GUI facelift (`.local-docs/gui-facelift/BAUPLAN.md`). Earlier stages:
`session-2026-12-23-web-settings-stage2.md`, `session-2026-12-23-web-settings-stage3.md`,
the HUD switch in `web-hud-switch-over.md`.

## What went in

| Commit | What |
| --- | --- |
| `47aa82e3` | Step 1: the 360 key and the Settings action open the web window. |
| `4b4c03ff` | Step 2: the web Learn-HUD is the HUD, the Lua HUD and its launcher are gone. |
| `7bcf64fa` | Step 3 (merge of 11 commits): the ImGui settings window is out of the build. `MixerWindow`, `ThemeBridge`, `ManualView`, `SettingsScreen_General.cpp`, the vendored ReaImGui header and all draw code removed; `SettingsScreen.cpp` 35,843 to 20,827 lines; the rail and the search index now in `SettingsRail.cpp`, which the demo and the pane test link. |
| `9132b4f3` | After the removal, see below. |
| `12dea331`, `b2b683b7` | `tools/manual_shots.sh`, and a long context menu stays inside the window. |
| `8493c13e`, `5f716100`, `a1e4b2e5` | Manual against the web windows. |
| `8e3a3857` | `docs/screenshots`: 34 pictures, rendered. |

### After the removal (`9132b4f3`)

- **A pane worked behind a lone Learn-HUD.** `buildState` asked the shown pane's model for
  its state on every web tick, also with only the HUD open. Asking is what makes Bindings pin
  the surface to the edited set and take presses as picks, FX Learn follow the plug-in and
  Exchange fetch. Now only while the settings window is open (`Shell::settings`), with a test
  in `test_webui_panes`. Found by reading, by the helper that did the removal; not seen in REAPER.
- **Search scrolls again.** A hit carries the heading it sits under (`group`), the page scrolls
  that card into view. The ImGui window did this in Devices, Appearance and Behaviour; the web
  window had lost it.
- **Dark and Light** (Frank: "Mach mir Dark und light wenn vanilla eh wie Dark aussieht").
  `theme` 1 = Dark is the default, a stored 0 (the former Vanilla) loads as Dark.
- About no longer shows a bundled ReaImGui ABI. The action `REASIXTY_WEB_SETTINGS` from the
  staged move is gone (it was in no release).

## The pictures

`extension/tools/manual_shots.sh` renders every `settings-*.png` and `hud-*.png` of
`docs/screenshots` from `webui_demo`: no REAPER, no window on screen, stand-in data, twice the
pixels. Frank chose stand-in data over his own setup, so nothing needs redacting.
`orc_settings_shot.swift` learned `SHOT_SCALE` and `SHOT_FIT`. Five pictures are new: Sticky Pot,
Modes Hue and OBS, the Learn-HUD as a list and its UF1 tab. `docs/screenshots/README.md` is the index.

Render them again for the release: About and Manual carry the version.

## The website

Branch `website-v1.0-prep` (worktree `~/Documents/dev/rea-sixty-web-v1`), pushed to the remote
`private` only, **not deployed: it goes live with tag v1.0** (Frank). `main` merged, captions and
five new pictures on /manual (the build expects 35), the nine pictures of the old window on Home,
Features and Mappings cut anew (`web/scripts/site-shots.sh`), Install and Legal follow. Looked at
locally, also at phone width.

To ship at v1.0: render the pictures again on `main`, merge `main` into the branch, run
`site-shots.sh`, build, merge the branch into `website`, deploy as in `docs/deploy-exchange.md`.

## Checked, and not

- Mac build, `ctest` 84 of 84, `test_webui_panes`, the six `tools/check_*.py`: after the merge and
  after `9132b4f3`.
- Linux: the removal compiled and linked in the `orc-linux-build` image (helper).
- CI: `8e3a3857` was green on Windows (the first MSVC build of the tree) and red on Linux, by two
  missing includes of mine that only GCC notices (`02dc9559` `<cstring>` in the demo stubs,
  `e9675d08` `<cstdlib>` in `JsonTree.h`, the second found by building in the `orc-linux-build`
  image). `e9675d08`: Windows, Linux, macOS arm64 and ORC Windows green.
- The same tree also built without an error on the StoerPC under Windows (MSVC, `8e3a3857`); the
  DLL lies in its build folder there, not installed, REAPER was running.
- **Not run in REAPER on any machine: everything of stage 7** (the key opening the web window as
  the only window, the HUD key, closing by the close box, the search scroll, the lone-HUD fix,
  the theme default). The StoerPC still runs the build of the morning (`0ba2c888`); a new DLL
  there needs a REAPER restart with Frank's two clicks on the iLok prompts.

## Open

- The manual's in-app pane shows `*italic*` with its asterisks (the ImGui view did too).
- The window's own texts still say "untick to exclude", "Unchecked", "Tick Default" though the
  controls are switches; the manual keeps "tick" at those lists for that reason.
- Linux: the Learn-HUD's tab stays open when the HUD is switched off. Close it from the page?
- `docs/third-party-notices-plan.md`: Archivo and the WebView2 loader are new in the build; the
  WebView2 SDK's redistribution terms are not read yet.
- Orphaned ExtState keys of the old window: `settings_pos_x/y`, `settings_size_w/h`, `web_default`.
- `extension/build-ext`, `build-linux`, `build-nobridge`, `build-orc2` are tracked in git
  (about 17,000 files, from before this work).
- The live site shows the old window until v1.0. ⚠ Do not merge `main` into `website` before
  then: the pictures in `docs/screenshots` are already the new ones, and a deploy of `website`
  would publish them under the old captions. A fix the live site needs before v1.0 goes onto
  `website` directly.
