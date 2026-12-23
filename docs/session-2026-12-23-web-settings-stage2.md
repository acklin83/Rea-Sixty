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

Appearance, Behaviour and About moved in the session before. Open in stage 2: **Modes › Hue, Exchange, Manual**. Hue's tab is listed in the web window and cannot be opened (`kTabs[].moved` in `Model_Modes.cpp`).

The old ImGui window is untouched in what it shows and stays the default. The web window is still the action "Rea-Sixty: Settings (web, in progress)".

## Decisions

- **The arrangement follows the approved mockup, the content follows the code.** Where the mockup orders differently from the ImGui pane, the model's header says so.
- **A rule both windows need lives in one place.** Moving a pane, a lambda of the old pane that carries a rule is pulled out, not copied: `FavouriteNames` (what a favourite is called, which plug-ins a slot can hold), `SearchMatch.h` (the search fields' token rule), `settingsBoundKeysText` (which keys fire a builtin). This touched `drawFavourites`, `drawModes` (NAV's three lines) and the search helpers in `SettingsScreen.cpp`; they draw what they drew, but they have not been looked at in REAPER since.
- **A manager is asked through plain values** (`ModesBackends.h`, `Backend_Obs.cpp`, `Backend_Dyna.cpp`), so a pane's model runs without the manager's threads in `webui_demo` and in the pane test.
- **A password is never sent to the page.** The page learns that one is set and sends a new one. Reason: under Linux the page's address with its token is on the browser's command line. The ImGui field shows the stored password as dots and edits it in place; the web field replaces it. `test_webui_panes` holds every pane to this.
- **A list that folds out is open when the extension says so** (`openPopup()`), one at a time, and its entries are only described while it is open. The 128 groups of a Selection Set would otherwise be asked of REAPER thirty times a second.
- **A field keeps its text and cursor when the page rebuilds its elements**, so a search field can narrow the list under it.

## Tests

- `test_webui_panes` (ctest `webui_panes`): every pane that is a list of controls, clicked through without REAPER, tab by tab. Ids unique per pane, state readable after every message, and what is set comes back as set. New panes are covered without touching the test.
- `tools/check_webui_labels.py`: every text of an old pane (or tab function) must be in its web page.
- Looked at in WebKit (`orc_settings_shot.swift` against `webui_demo`) and clicked through in the browser pane: Devices, the three table panes, Favourites (search list, bank list), Modes tabs.

## Not looked at

- Nothing of this session was seen inside REAPER, on any platform. The demo runs the real models against stand-ins.
- Windows: the panes compile there (CI `windows-x64` green for `6d3d5416`); the page in WebView2 has not been seen.

## Open

- Modes › Hue (`drawHueTab_`, about 800 lines), Exchange (`ExchangeView.cpp`), Manual (`ManualView.cpp`).
- Stage 1 leftovers still open: window position under Windows, ORC's `SettingsServer` on the shared server core, Archivo's OFL text in the release's licence notes.
