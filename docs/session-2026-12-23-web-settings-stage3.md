# Web settings, stage 3: Bindings (23.12.2026)

Stage 3 of the GUI rebuild (plan: `.local-docs/gui-facelift/BAUPLAN.md`). The
Bindings pane moves into the web window. It stays behind the WIP gate
(ExtState `rea_sixty` / `web_wip` = 1) until every part of it is there.

## What is built

| Commit | What |
|---|---|
| `6294028b` | State backend (`webui/BindingsBackend.h`, implemented in the web section of `SettingsScreen.cpp`), gated page model, rules shared with the old pane |
| `39aba7eb` | The three devices drawn in the page after their photos (`webui/devices.js`, `devices.css`) |
| `44761b2e` | Key editor backend: the old editor's rules as plain values and setters, extracted, not copied |
| `3cbd226e` | `Form::foldBegin` / `foldEnd` |
| `4acfd1d7` | The key editor in the page (`Model_Bindings_Editor.cpp`): short press, long press, modifier slots, steps with all five kinds, built-in list with search, key capture, LED block, encoder modes |
| `4128bb66` | ExtState `debug_bindings_pick` so the test machine can photograph a control's editor in the old window without a mouse |
| `cdabbdeb` | `Form::menu` (at the pointer, with menus inside), `Form::dialog`, disabled buttons and entries, `Kinds` registry, `softkeys.js` / `softkeys.css` |

## Decisions

- What a step does is picked from a list, not five radio buttons (mockup, approved).
- While a row records a key combination the page hands every key over
  (`Form::keyCapture`) and reports the keyboard as its own.
- A control's id in the page carries the name of the key the editor is on, so a
  late message for a key the editor has left finds nothing.
- The pane test walks every entry of a choice together with the controls that
  entry shows, and every control of a drawing with its editor (21 823 controls
  on the stand-in data).

## Checked

- Mac: full build, `ctest` 83 of 83, `test_webui_panes`, `check_webui_labels`,
  `check_no_std_snprintf`.
- StoerPC, Ubuntu, REAPER 7.65, build `4128bb66`:
  - Old window after the extraction: PLAY, Channel Encoder, SEL, ENC PUSH,
    UC1 Encoder 1 and FLIP photographed, each editor as before.
  - Web window against the real backend: FLIP, SEL, ENC PUSH and Channel
    Encoder show the same bindings as the old window; 340 built-ins in 27
    categories, search for "spill" finds five; "Flip onto V-Pots" switched off
    and on again writes through and comes back; no page errors, no overflow.

## Not checked

- Mac and Windows inside REAPER, any hardware.
- Key capture, "Browse Action...", "Load ReaScript..." against the real backend
  (only against the stand-ins).

## Open in stage 3

In work, each as a whole slice (backend, model, page, stand-ins, test):

- Soft-keys: "Soft-Key Sets" matrix, UF8 slot and bank cell editors, UF1
  "Soft-Key Banks" matrix, bank settings, presets, factory banks, their menus
  and dialogs.
- Layers and the rest: rows "View:", "Encoder mode:", "Jog Mode:", the UF8 layer
  row, the MIDI CC layer editor, the jog wheel editor, the menu on device tiles,
  dragging on the drawings, label checker entries for the key editor.

Then: Bindings out of the WIP gate, check on the StoerPC, stage 4 (FX Learn).

## Seen on the way

- When REAPER is ended with a signal, the web window (Chrome in app mode) stays
  open. To look at in stage 7.
- At 1170 px width the three editor cards are narrow: the built-in field cuts
  its text and the LED rows wrap.

## Stage 6 on the way: panel, banner, ring (same day)

Built by a helper in its own worktree, merged as `a7872cc0` and `036d7fbb`:
new factory colours and spacing after the mockup, Archivo (two TrueType
instances in `extension/scripts/fonts`, embedded, written to
`Scripts/rea-sixty/fonts/`, loaded with `ImGui_CreateFontFromFile`; without the
file the scripts draw in 'sans-serif' as before; signs Archivo lacks are drawn
in 'sans-serif'). A colour the user has set stays; only untouched keys take the
new factory value. The inserts overlay is unchanged (the mockup keeps its
colours). New ctest `companion_scripts` (needs Lua 5.3+ on the build machine;
CI has none, so it does not run there).

Checked on the StoerPC (Ubuntu, REAPER 7.65, build `036d7fbb`) with
`extension/tools/companion_windows_cycle.lua`: the panel as shipped, with every
block on and empty, the banner with one and two changes, the ring. Archivo
loads, the triangles and arrows are signs and not "?", buttons and lists have
the new look. Not checked: Mac and Windows, a panel with colours a user has set
(only by the test), the right-click menus.

## Layers slice merged (`0992dc2f`)

Rows "View:", "Encoder mode:", "Jog Mode:", the UF8 layer row, the MIDI CC layer
editor, the jog wheel's page, the menu on device tiles (Copy / Paste / Reset),
dragging on the drawings, label checker entries for the key editor. Backend in
`webui/BindingsBackend_Layers.h`, model `Model_Bindings_Layers.cpp`; the old
window's rules extracted into shared functions (`SettingsScreen.cpp`,
`SettingsScreen_MidiCc.cpp`).

Checked on the StoerPC (build `0992dc2f`, real backend):
- Old window: jog page, ENC PUSH with its "Encoder mode:" row, NAV up, the CC
  layer editor draw as before.
- Web window: the drawings' controls equal the backend's tiles on all three
  devices (60 / 5 / 43); jog page and mode lists as in the old window; tile menu
  with the right entries greyed (Paste without a copy, Reset on a soft-key,
  Paste on a bank key); a drop READ onto WRITE swaps them and a second one swaps
  back, a drop across families does nothing; MIDI CC on shows the CC editor with
  the same cells as the old window, off brings the drawing back.
- `bindings.json` afterwards differed only by the `midi_cc` block the switch to
  MIDI CC creates; restored from the copy taken before.

Not checked: a drag with a real pointer, Alt as the copy key under Linux,
CC values typed in, presets saved.

## Soft-key slice merged (`5cdaf942`), Bindings out of the gate

"Soft-Key Sets" (UF8) and "Soft-Key Banks" (UF1) with rename in place and
dragging, the editors of a UF8 soft-key, a UF8 bank key and a UF1 display
soft-key, dynamic-bank settings, presets, factory banks, the bank menus with
their submenus and every dialog. Backend `webui/BindingsBackend_SoftKeys.h`,
model `Model_Bindings_SoftKeys.cpp`, page `webui/softkeys.js`.

Merging: both slices had pulled `softKeyDropFor_` out of the old code with the
two modifiers in opposite order. One definition `(cmd, alt)` kept, the other
side's five callers turned round.

Checked on the StoerPC (build `5cdaf942`, real backend):
- Old window: both matrices and the three editors draw as before.
- Web window: the UF8 matrix with the same cells as the old window (sets 8 and 9
  SSL), a free soft-key given a built-in and a label (the drawing's display and
  the matrix cell follow), "Clear whole key?" confirmed, the bank menu with the
  entries of the inventory and the right ones greyed, opened with a real right
  click, its submenu on hover; the UF1 matrix and its menu.
- `bindings.json` and the ExtState restored afterwards.

Then: the UF8 matrix keeps to its card at a narrow window (a long bank name
wraps), and Bindings is in `kModels`: the pane is listed for everyone who opens
the web window. FX Learn stays behind `web_wip` until its surface views are in.

Also merged: FX Learn without its surface views (`fa373c0f`), checked on the
StoerPC against the real backend: welcome view, "+ New" with the 340 installed
plug-ins, a map for ReaComp created, the plug-in inserted, 24 parameters listed
and filtered, the GR dialog, the map deleted again; the old window shows the
same map with the same values. Files and ExtState the test made were removed.

Not checked: Mac and Windows in REAPER, hardware (modifier edge, the UF1 panel
preview while a bank is renamed), a drag with a real pointer, presets saved and
recalled, factory banks loaded, AutoLearn, Share, the light theme of FX Learn.

## Stage 4 complete: FX Learn's surface views (`fb33c507`), FX Learn out of the gate (`c1166233`)

The three devices in learn mode on the drawings of `webui/devices.js`
(`Surface.make(dev, handlers, {mode:'learn'})`; the Bindings drawings are
byte-identical before and after), the rows around them (UC1 "Layer:", off-face
list, EXT FUNCS; UF8 fader banks; UF1 pages, fill buttons, EQ graph switches),
learning by click and by dropping a parameter, every right-click menu, step
lists, feel presets, the curve editor, the three "Unbind all?" dialogs. Backend
`webui/FxLearnBackend_Surface.h`; the old pane's four listen polls, ESC and the
modifier tap are shared functions now and run from `fxlweb::shownTick()` too.

Checked on the StoerPC (build `fb33c507`, real backend): a CS map with UF8 layer
for ReaComp; "Threshold" dropped on V-Pot 1 binds it and the parameter list says
"-> V-Pot 1.1.1"; a click on V-Pot 2 listens ("Listening for UF8 V-Pot strip
2"), ESC ends it; the V-Pot menu and the UC1 knob menu with all entries; "Ratio"
dropped on the UC1's LPF; the old window shows the same two bindings; Undo twice
takes both away; the map deleted, files and ExtState restored.

Decisions to look at:
- Knob travel marks (Min/Max ticks, the curve dot) are drawn in neutral ink
  beside the knob. If they read as LEDs: one CSS block in `devices.css` (`.tk`,
  `.cd`).
- While a control listens, the curve editor is open or a menu that takes Enter
  is open, the page claims the keyboard so ESC and Enter reach it.
- Parameter names are not shown in the UF8 displays of the learn view (the old
  pane does not show them either; the mockup did).

Not checked: learning by moving a parameter on the plug-in (no mouse on the
test machine), hardware following, the UF1 view against the real backend, the
curve editor against the real backend, Mac, Windows.

## Stage 5 started

`fff7e2a5`: the Learn-HUD's window (`window::kHud`), the action "Rea-Sixty:
Learn-HUD (web, in progress)" (nothing without `web_wip=1`), the page's view
`?view=hud`, its state under `"hud"`, `Model_Hud.cpp` empty. Each page says
every two seconds which window it is the page of.

## Installed

Frank's Mac Studio, 24.12.2026 00:35: `reaper_rea-sixty.dylib` of `c1166233`
in UserPlugins (REAPER was not running; SHA-256 equal to the build's).

## What stage 7 waits for

BAUPLAN section 7 lists "WebView2 in REAPER's process" as not measured; stage 0
was never run under Windows. The web window has been seen in REAPER on the Mac
only at stage 1 and under Linux at every stage. Making it the default settings
window before Windows is measured would go against the plan's own gate.

## Stage 5: the Learn-HUD as a web window (`16017204`), behind `web_wip`

The whole HUD in a window of its own: the four tabs, the list and the drawing
view, the parameter drawer, EXT FUNCS, AutoLearn, Touch to Learn, the banners,
every menu and dialog of the script. It reads what `publishHud_` publishes for
the Lua HUD (`webui/HudWire.cpp`) and acts through the script's own commands:
the `hud_cmd` chain is one function now (`hudRunCommand_`, a pure move), which
the Lua bridge and the web HUD both call. One HUD at a time: the window stops
the script, the script starting closes the window. The Lua HUD stays the HUD.

Checked on the StoerPC (build `16017204`, real backend): the action opens the
HUD in its own window; without a mapped plug-in it says "No Channel Strip
plug-in — click a control, then wiggle a parameter to create a map"; with a
track carrying ReaComp and a map it shows the name and "LPF Ratio" (bound in
the settings window before); the drawer lists the 24 parameters with where each
is bound; a parameter picked in the drawer and a click on HPF binds it, with
real clicks; the right-click menu has the script's entries; "Unbind" takes the
binding away again.

The switch prepared for stage 7 (`411199f7`), checked there too: with
`web_default=1` "Open / Close Rea-Sixty Settings" opens the web window and no
ImGui window; with 0 it opens the ImGui window.

Not checked: the UF8 and UF1 tabs and the drawing view against the real
backend, Touch to Learn, AutoLearn, the curve editor, the handover between the
Lua HUD and the window, hardware, Mac, Windows.

The list of what the commit that makes the web HUD the HUD has to change is in
the helper's report, kept in `docs/web-hud-switch-over.md`.

## A second round on the StoerPC (build `16017204`, real backend)

- FX Learn, curve editor: "Advanced…" on a bound UC1 knob opens it; "Log" gives
  three points, a click in the canvas adds one, the sensitivity takes 2, "Reset
  all" empties the curve and puts the sensitivity back to 1, "Close" closes.
- FX Learn, UF1 view: a parameter dropped on V-Pot 1 of page 1 binds it and the
  cell reads its name.
- Bindings, soft-key banks: the factory bank "Brightness" recalled into a bank
  (with its dialog), the bank saved as a preset, cleared, the preset recalled.
- Learn-HUD: the main menu on a real right click; the drawing view with the
  bound knob lit and the track and plug-in in the UC1's display; the HUD's own
  curve editor (Log, a point added, reset, close); the UF8 tab with the device.
- Found and fixed: a double click in the curve's canvas added the same point
  twice (the second click lands before the new point has come back). The page
  now ignores a second add within 400 ms.
- Everything the tests made on the machine was taken away again.

## 24.12.2026: Frank's first round on the Mac, and Windows measured

Frank looked at the web window on his Mac Studio and reported; all fixed
(`b2508c88`, `3b972afe`):
- Cards changed column when Sleep was switched: a pane's deal now holds for as
  long as the window is open (`flow()` in `app.js`, per pane and tab).
- The "?" marks did nothing on a click: their text shows in a bubble on a click
  and while the pointer is on one.
- The settings window fell behind REAPER: floating level and hide-on-deactivate
  on the Mac, owned by REAPER's main window under Windows.
- Foot switches squeezed: room under the row.
- Lists opened downward without room: `placePop` opens them upward; the pane
  keeps its scroll position when its elements are made anew.
- "Where do I see what is assigned to a control in FX Learn?": a control's hover
  text shows at once in the same bubble.
- "Learn-HUD, nothing comes": the web HUD's action was dead without `web_wip`;
  the gate is gone.
- "Fader bank 2 of TRAPS is empty" was no display fault: the stored map has
  nothing there, and TRAPS has eight channels (`kMaxLayers = 8`; its parameter
  snapshot ends at "CH8 …"). "Fill sequential" does run over into fader bank 2
  when the plug-in has the names, checked below.

Windows, StoerPC (Windows 11, REAPER 7.66, WebView2 runtime 159, build
`0ba2c888`), REAPER started in Frank's session by a scheduled task, no mouse and
no keys:
- **WebView2 comes up in REAPER's process.** "Rea-Sixty" (settings) and
  "Rea-Sixty Learn-HUD" each open as a window of ours in front of REAPER's main
  window; the log says so (`rea_sixty_web.log`, "opened as a window of ours").
- All 13 panes load with the machine's real data, no page errors, no overflow;
  the Bindings drawing has its 60 controls. Photographed: About, Bindings UF8,
  FX Learn UF8, the HUD's list view.
- "Fill sequential (right)" with a 16-channel test plug-in (a JSFX with "CH1
  Level" to "CH16 Level", removed again): from fader 1 it binds CH1 to CH8 on
  Fader Bank 1 and CH9 to CH16 on Fader Bank 2, and the parameter list says
  "-> Fader 2.1" to "-> Fader 2.8".
- The test map, the track and the JSFX were removed, `user_plugins.json` put
  back; REAPER left running at Frank's word (the iLok prompts of SSL Meter Pro
  come again on every start and need a click).
- The DLL in the profile is the build `0ba2c888`; the one from 10.12. is beside
  it as `reaper_rea-sixty.dll.bak-before-web-20261224`.

Not measured under Windows: typing into a field of the page (letters, the space
bar, paste) and whether REAPER's shortcuts stay away meanwhile. That needs a
hand on the keyboard there.

Tools: `debug_web_url=1` (ExtState) writes the window's address into
`rea_sixty_web.log`, so a second page can be opened on it through a tunnel.

## Stage 7, first step (`47aa82e3`, 24.12.2026)

Frank typed "a b" into the page's search field under Windows: the space arrives
and REAPER stays put. With that the last open point of the plan's section 7 is
measured on all three platforms.

The web window is the settings window: the 360 key and "Open / Close Rea-Sixty
Settings" open it. The ImGui window is still in the build and comes instead
with ExtState `rea_sixty` / `web_default` = 0. What the ImGui window did and
the web window does now too: it opens on Devices or, with "Reopen on last tab
viewed", on the pane last shown; a field of the page with the keyboard keeps
the surface off its Shift set; under Windows it comes back where it was closed.

Installed on Frank's Mac Studio (REAPER was not running). The StoerPC still
runs the build `0ba2c888`: a new DLL there needs a restart of REAPER, which
brings the iLok prompts of SSL Meter Pro again.

Next: the web HUD becomes the HUD and the Lua HUD goes (in work), then the
ImGui settings window is taken out of the build.
