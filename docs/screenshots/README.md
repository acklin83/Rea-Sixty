# Screenshots

Pictures of Rea-Sixty's Settings window and Learn-HUD, and of ORC's settings window.

Source for the website (`reasixty.com`): the site references these directly.

**These are published on a public website.** Anything in a picture here is public.

`docs/user-manual.md` deliberately does **not** reference these. It is baked into the
extension as `kUserManual` and shown in the Manual pane, which has no image support, so an
embedded `![](…)` would show as raw markdown in the in-app manual. The website injects
screenshots per chapter at render time instead, which keeps the manual source valid for
all three outputs (in-app, PDF, web).

## Rea-Sixty: rendered, not photographed

Since 24.12.2026 every `settings-*.png` and `hud-*.png` comes out of one script:

```bash
cmake --build extension/build --target webui_demo
extension/tools/manual_shots.sh                 # all of them, into docs/screenshots
extension/tools/manual_shots.sh <dir> <name> …  # some of them, somewhere else
```

It needs macOS (the pictures are drawn by WebKit), no REAPER, no surface, and it opens no
window: `extension/tools/webui_demo` serves the real page with the real pane models on
stand-in data, `extension/tools/orc_settings_shot.swift` draws it in a web view that is
never shown, at twice the pixels as a Retina window has them. A Settings picture is as
wide as the window opens (1287 CSS px) and as tall as its pane; a Learn-HUD picture is the
window as it opens (920 x 720).

**The data is the demo's, not a studio's** (Frank 24.12.2026): devices, serial numbers,
tracks, plug-in maps, bindings and addresses are made up in `extension/tools/webui_demo_stubs*.cpp`.
Nothing in these pictures needs redacting, and nothing in them says what a real setup holds.
Where a picture should show something else, change the stand-in data or the script's line
for it and render again; do not edit a PNG.

Render them again when a pane changes, and for a release: `settings-about.png` and
`settings-manual.png` carry the version.

### On-screen display (Learn-HUD)

| File | Shows |
| --- | --- |
| `hud-channel-strip-list.png` | Channel Strip tab as a list: UC1 control and the parameter on it, by section |
| `hud-channel-strip.png` | Channel Strip tab, drawing of the UC1 with the parameter list open |
| `hud-channel-strip-rightclick-pot.png` | Same, with the menu of the LO-PASS knob (polarity, knob travel, push reset, feel presets) |
| `hud-channel-strip-rightclick-advanced.png` | The curve editor (sensitivity, knob travel curve, Linear / Log / Exp) |
| `hud-bus-comp.png` | Bus Comp tab, the Bus Compressor section lit |
| `hud-uf8.png` | UF8 tab, eight strips |
| `hud-uf8-rightclick-pot.png` | Same, with the menu of V-Pot 2 |
| `hud-uf8-rightclick-softkey.png` | Same, with the menu of V-Pot Bank 2 and its colours |
| `hud-uf1.png` | UF1 tab, the map's pages and the fill buttons |

### Settings window

| File | Shows |
| --- | --- |
| `settings-devices.png` | **Devices**, the whole pane |
| `settings-devices-gr-cal.png` | **Devices**, the UC1 GR calibration card alone |
| `settings-appearance.png` | **Appearance**, the whole pane |
| `settings-behaviour.png` | **Behaviour**, the whole pane |
| `settings-bindings-uf8.png` | **Bindings › UF8**, FLIP picked |
| `settings-bindings-uc1.png` | **Bindings › UC1**, Encoder 1 rotate picked |
| `settings-bindings-uf1.png` | **Bindings › UF1**, PLAY picked |
| `settings-modes-auto.png` | **Modes › AUTO** |
| `settings-modes-fx-cycle.png` | **Modes › FX / Cycle** |
| `settings-modes-rec.png` | **Modes › REC** |
| `settings-modes-nav.png` | **Modes › NAV** |
| `settings-modes-nudge.png` | **Modes › Nudge** |
| `settings-modes-dynamount.png` | **Modes › Dynamount** |
| `settings-modes-hue.png` | **Modes › Hue** |
| `settings-modes-obs.png` | **Modes › OBS** |
| `settings-fx-learn.png` | **FX Learn**, a Channel Strip map on the UC1 drawing |
| `settings-fx-learn-modifier-layers.png` | Same, *Modifier layers* unfolded |
| `settings-favourites.png` | **Favourites** |
| `settings-selection-sets.png` | **Selection Sets** |
| `settings-sticky-pot.png` | **Sticky Pot** |
| `settings-parameter-groups.png` | **Parameter Groups** |
| `settings-exchange.png` | **Exchange**, the listing |
| `settings-manual.png` | **Manual**, the manual in the window |
| `settings-about.png` | **About** |
| `settings-search.png` | The rail's search with `rme` typed (1000 CSS px wide) |

## ORC

`orc-settings-*.png` show ORC's settings window with made-up data, rendered offscreen by
`extension/tools/orc_settings_demo.cpp` on a scratch HOME: no ORC, no TotalMix, no surface. ORC's
manual embeds them (`extension/tools/orc_manual.py`), `/orc` on the website imports two.

The three of the Extensions chapter (`orc-settings-extensions.png`, `orc-settings-discover.png`,
`orc-settings-discover-detail.png`, ORC 2.0) come from the same demo built with `-DORC_EXTENSIONS=ON`:
`extension/tools/orc_settings_demo_ext.py` fills the scratch HOME (Hue and DynaMount as ORC brings
them, OBS removed, the example copied in, Störsender Studio's index from the cache, nothing fetched),
`extension/tools/orc_settings_shot.swift` takes each picture offscreen at 1600 px. The page prints the
scratch HOME as `~`.
