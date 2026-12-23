# Session 2026-12-23: web settings window, stage 2 (the simple panes)

Continues `session-2026-12-23-web-window-stage0.md`. Plan: `.local-docs/gui-facelift/BAUPLAN.md`.

## What moved

| Pane | Commit | Notes |
|---|---|---|
| Devices | `8a3e7e8f` | surfaces on top, brightness as five named steps (mockup) |
| Selection Sets, Sticky Pot, Parameter Groups | `af9d7911` | the three panes that are a table |
| Favourites | `6d3d5416` | libraries with a search list per slot |
| Modes: AUTO, FX / Cycle, REC, NAV, Nudge | `c7739cfe` | tabs in the page's heading |
| Modes: OBS | `1581ba9f` | first tab behind a manager |
| Modes: Dynamount | `41b92953` | palette colours, weighted cards |
| Modes: Hue | `d82162e8` | Modes is complete |
| Manual | `c7112e8b` | not a form: chapters and a body of runs |
| Exchange | `9c788f8c` | the exchange's state stays in `ExchangeView.cpp`, the pane asks through `ExchangeTypes.h` |

Appearance, Behaviour and About moved in the session before. **Stage 2 is complete:** eleven of the thirteen panes are in the web window. Bindings and FX Learn are stages 3 and 4; their rail entries are listed and cannot be opened.

The old ImGui window is untouched in what it shows and stays the default. The web window is still the action "Rea-Sixty: Settings (web, in progress)".

## Decisions

- **The arrangement follows the approved mockup, the content follows the code.** Where the mockup orders differently from the ImGui pane, the model's header says so.
- **A rule both windows need lives in one place.** Moving a pane, a lambda of the old pane that carries a rule is pulled out, not copied: `FavouriteNames` (what a favourite is called, which plug-ins a slot can hold), `SearchMatch.h` (the search fields' token rule), `settingsBoundKeysText` (which keys fire a builtin), `lightMenuLabel` in `HueManager.h` (how a lamp reads in a list), `ManualModel` (the manual's parser and its search). This touched `drawFavourites`, `drawModes` (NAV's three lines), `drawHueTab_` (the target list's labels), `ManualView.cpp` (it keeps only the drawing), `ExchangeView.cpp` (its types, the UF8 grid's assembly, the search's beat, the sort and the install clash became functions the web pane calls too) and the search helpers in `SettingsScreen.cpp`; they draw what they drew, but they have not been looked at in REAPER since.
- **A manager is asked through plain values** (`ModesBackends.h`, `Backend_Obs.cpp`, `Backend_Dyna.cpp`), so a pane's model runs without the manager's threads in `webui_demo` and in the pane test.
- **A password or token is never sent to the page** (OBS's password, the exchange's device token). The page learns that one is set and sends a new one. Reason: under Linux the page's address with its token is on the browser's command line. The ImGui field shows the stored password as dots and edits it in place; the web field replaces it. `test_webui_panes` holds every pane to this.
- **A list that folds out is open when the extension says so** (`openPopup()`), one at a time, and its entries are only described while it is open. The 128 groups of a Selection Set would otherwise be asked of REAPER thirty times a second.
- **A field keeps its text and cursor when the page rebuilds its elements**, so a search field can narrow the list under it.
- **A list whose first entry takes the choice away** shows its hint there while nothing is chosen and "(none)" once something is, so a field never shows a choice that was not made (the pane test found the first version showing another entry than the one picked).

## Tests

- `test_webui_panes` (ctest `webui_panes`): every pane that is a list of controls, clicked through without REAPER, tab by tab. Ids unique per pane, state readable after every message, and what is set comes back as set. New panes are covered without touching the test.
- `tools/check_webui_labels.py`: every text of an old pane (or tab function) must be in its web page.
- Looked at in WebKit (`orc_settings_shot.swift` against `webui_demo`) and clicked through in the browser pane: Devices, the three table panes, Favourites (search list, bank list), Modes tabs.

## Looked at in REAPER (Linux, test machine, REAPER 7.65, build `73372467`)

Built natively on the Ubuntu test machine and installed there. No surface was connected.

- **The web window** opens as a Chrome window in front of REAPER and shows the real state. Every moved pane and all eight Modes tabs came up with no script error and nothing running out of the page.
- **What is set reaches REAPER's own store** (read back from `reaper-extstate.ini`, then put back): the LED brightness step, sleep and its minutes, the notch zone (3.5 % shown is `0.0350` stored), "Reopen on last tab viewed", and the Modes tab, which the web window reads from and writes to the ImGui window's `modes_subtab`.
- **Real data:** Favourites lists the built-in strips (32C, CS 2, 4K G, 4K E, 4K B, Link) and its search narrows them; Modes › NAV names both keys a toggle is bound to; the Manual has its 32 chapters and its search finds "udev" in two; Exchange loads the index from api.reasixty.com, opens a plug-in and a map with its nine sections.
- **The ImGui window after the shared rules were pulled out:** Favourites, Modes › NAV, Manual and the Exchange index draw as before, and NAV names the same keys as the web window.
- After REAPER ended, none of its ports was still held (the socket fix of the session before).

How: `extension/tools/settings_window_cycle.lua` given to REAPER on its command line opens the ImGui window on one pane after the other, for a screenshot each; the web page was driven from here through an SSH tunnel to the port of REAPER's page server. ⚠ Under Linux `reaper -nonewinst script.lua` started a second instance instead of running the script in the first.

## Not looked at

- In the ImGui window, what needs a click: an opened slot list in Favourites, the Manual's search, Exchange's sorting, search, UF8 grid and install, and Hue's target list with lamps (no bridge there).
- Hardware: no surface was connected, so brightness, Identify and the calibration tests moved nothing.
- macOS and Windows inside REAPER. The panes compile there (CI green); the page in WKWebView and WebView2 with these panes has not been seen.
- In the web window, nothing that changes something outside the settings was pressed: no install from the exchange, no linking, no Hue pairing, no reset.

## Open

- Stage 3, Bindings: the three surfaces after their photos, the editor, soft-key sets, UF1 banks, the MIDI CC layer, the jog editor, the context menus, drag to swap and copy, the picker with every builtin.
- Stage 1 leftovers still open: window position under Windows, ORC's `SettingsServer` on the shared server core, Archivo's OFL text in the release's licence notes.
