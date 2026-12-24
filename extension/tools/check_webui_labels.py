#!/usr/bin/env python3
"""Every text of a settings pane must be in its web page, word for word.

The settings move from the ImGui window to a web window pane by pane
(src/webui, webui/). While both exist, a label that is in the old pane and not
in the new page is a control the move forgot, and that is the one mistake this
move must not make. This reads the string literals of the pane's draw function
and looks for each in the page's script and its model.

Only what the user reads is compared: ids after "##" are dropped, format
strings are cut at their first placeholder, and the developer-only block of
About (behind rea_sixty/dev_probes) is left out, because the web page does not
have it.

The Learn-HUD moved the same way, from a Lua companion script to a web window,
and has finished moving: the script is gone, so its texts are no longer
compared (see "The Learn-HUD" below for where they came from).

Run from anywhere:  python3 extension/tools/check_webui_labels.py
"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

# The files of the Bindings pane's web page.
BINDINGS_PAGE = ["webui/app.js", "webui/devices.js", "src/webui/Model_Bindings.cpp",
                 "src/webui/Model_Bindings_Editor.cpp", "src/webui/Model_Bindings_Layers.cpp"]
FXLEARN_PAGE = ["webui/app.js", "webui/fxlearn.js", "webui/devices.js", "src/webui/Model_FxLearn.cpp", "src/webui/Model_FxLearn_Dialogs.cpp",
                "src/webui/Model_FxLearn_Surface.cpp"]
# The web page's files for the Bindings pane's soft-keys: their own model, the
# key editor's (a slot, a swatch with Off / Dim / Bright) and the page's scripts.
SOFTKEYS = ["webui/app.js", "webui/softkeys.js", "src/webui/Model_Bindings_SoftKeys.cpp",
            "src/webui/Model_Bindings_Editor.cpp"]

# pane: (source file, function, files of the web page, literals that are not text)
PANES = {
    "about": (
        "src/SettingsScreen.cpp", "void SettingsScreen::drawAbout",
        ["webui/app.js", "src/webui/Model_About.cpp"],
        {"rea_sixty", "dev_probes", "0", "reaper_uf8_frames.log", "reaper_uf8_colors.log"},
    ),
    "appearance": (
        "src/SettingsScreen_General.cpp", "void SettingsScreen::drawAppearance",
        ["webui/app.js", "src/webui/Model_Appearance.cpp"],
        # "Vanilla": the web window has Dark and Light only (Frank 23.12.2026).
        {"rea_sixty", "settings_reopen_last_tab", "Vanilla"},
    ),
    "devices": (
        "src/SettingsScreen_General.cpp", "void SettingsScreen::drawDevices",
        ["webui/app.js", "src/webui/Model_Devices.cpp"],
        # The four names of a table's columns (never shown) and a number format.
        {"tick", "test", "input", "suffix", "%+.2f"},
    ),
    # A pane's own title heads the web page from the rail's table, so it is not
    # in the pane's files; a table's name, its columns' names and a line's id
    # are never shown.
    # The pane's inline tabs (AUTO, FX / Cycle, REC, NAV, Nudge) and the names of
    # all eight. Dynamount, Hue and OBS are functions of their own and are added
    # here when they move.
    "modes": (
        "src/SettingsScreen.cpp", "void SettingsScreen::drawModes",
        ["webui/app.js", "src/webui/Model_Modes.cpp"],
        {"Modes", "modes_subtabs", "nav_per_surface", "nav_push_actions", "label", "uf8", "uc1", "uf1"},
    ),
    "modes_import": (
        "src/SettingsScreen.cpp", "static void drawImportFromOrc_",
        ["webui/app.js", "src/webui/Model_Modes_Obs.cpp"],
        set(),
    ),
    "modes_dyna": (
        "src/SettingsScreen.cpp", "static void drawDynaMountTab_",
        ["webui/app.js", "src/webui/Model_Modes_Dyna.cpp", "src/webui/Backend_Dyna.cpp"],
        # The id of the old pane's colour popup, never shown.
        {"dm_pal_"},
    ),
    "modes_hue": (
        "src/SettingsScreen.cpp", "static void drawHueTab_",
        ["webui/app.js", "src/webui/Model_Modes_Hue.cpp", "src/webui/Backend_Hue.cpp"],
        # hue_config is loaded at start (ModeSettings) and saved by the timer, not by a pane; the
        # id of the old pane's colour popup is never shown.
        {"hue_config", "hue_pal_"},
    ),
    "modes_obs": (
        "src/SettingsScreen.cpp", "static void drawObsTab_",
        ["webui/app.js", "src/webui/Model_Modes_Obs.cpp"],
        set(),
    ),
    # The Exchange pane's five draw functions. Ids after "##" and the ExtState's
    # names are never shown.
    "exchange": (
        "src/ExchangeView.cpp", "void ExchangeView::draw",
        ["webui/app.js", "src/webui/Model_Exchange.cpp"],
        set(),
    ),
    "exchange_settings": (
        "src/ExchangeView.cpp", "void drawSettings",
        ["webui/app.js", "src/webui/Model_Exchange.cpp"],
        # What the exchange itself says when a link is cancelled (linkCancel in
        # ExchangeView.cpp); the page shows it as the link's status.
        {"Cancelled."},
    ),
    "exchange_list": (
        "src/ExchangeView.cpp", "void drawList",
        ["webui/app.js", "src/webui/Model_Exchange.cpp"],
        set(),
    ),
    "exchange_plugin": (
        "src/ExchangeView.cpp", "void drawPlugin",
        ["webui/app.js", "src/webui/Model_Exchange.cpp"],
        set(),
    ),
    "exchange_uf8": (
        "src/ExchangeView.cpp", "void drawUf8Grids",
        ["webui/app.js", "src/webui/Model_Exchange.cpp", "src/ExchangeTypes.h"],
        set(),
    ),
    "exchange_map": (
        "src/ExchangeView.cpp", "void drawMap",
        ["webui/app.js", "src/webui/Model_Exchange.cpp"],
        set(),
    ),
    "manual": (
        "src/ManualView.cpp", "void ManualView::draw",
        ["webui/app.js", "src/webui/Model_Manual.cpp"],
        set(),
    ),
    "favourites": (
        "src/SettingsScreen.cpp", "void SettingsScreen::drawFavourites",
        ["webui/app.js", "src/webui/Model_Favourites.cpp"],
        {"Favourites"},
    ),
    "selectionsets": (
        "src/SettingsScreen.cpp", "void SettingsScreen::drawSelectionSets",
        ["webui/app.js", "src/webui/Model_SelectionSets.cpp"],
        {"Selection Sets", "selset_tbl", "selset_row_", "slot", "global", "type", "name", "colour", "mid", "save", "clear"},
    ),
    "stickypot": (
        "src/SettingsScreen.cpp", "void SettingsScreen::drawStickyPot",
        ["webui/app.js", "src/webui/Model_StickyPot.cpp"],
        {"Sticky Pot", "sticky_tbl", "sticky_row_", "track", "param", "value", "second", "ratio", "unlink", "clear"},
    ),
    "parametergroups": (
        "src/SettingsScreen.cpp", "void SettingsScreen::drawParameterGroups",
        ["webui/app.js", "src/webui/Model_ParameterGroups.cpp"],
        {"Parameter Groups", "pg_tbl", "param_group_row_", "slot", "active", "name", "colour", "mid", "add", "clear"},
    ),
    "behaviour": (
        "src/SettingsScreen_General.cpp", "void SettingsScreen::drawBehaviour",
        ["webui/app.js", "src/webui/Model_Behaviour.cpp"],
        set(),
    ),
    # ── Bindings: the parts that have moved. The pane's own function
    # (drawBindings) is added when its last part has; until then each part is
    # held to the function that draws it. A text the ImGui pane and the web
    # window both take from one constant or function (the notices of a column,
    # a row's status) is in neither list: it cannot differ.
    # A key's editor: the header, the columns, the LED block, "Clear binding",
    # and the jog wheel's page.
    "bindings_editor": (
        "src/SettingsScreen.cpp", "void drawBindingEditor", BINDINGS_PAGE,
        # Ids of the old editor's rows, columns and popups, never shown.
        {"jogmode_", "lp_col_disabled", "sp_col_sel", "dp_pl", "palette_"},
    ),
    "bindings_slot": (
        "src/SettingsScreen.cpp", "bool drawSlotPicker", BINDINGS_PAGE,
        # The id of the old editor's colour popup, never shown.
        {"palette_"},
    ),
    "bindings_action": (
        "src/SettingsScreen.cpp", "bool drawActionPicker", BINDINGS_PAGE,
        # The ids of the five radios and a built-in's internal name, never
        # shown. "Display label" with its hint is only drawn for a UF8 soft-key
        # whose caller hands the picker a label (controlHasDisplayLabel_): a
        # key's editor never does, so the web key editor has no such field.
        {"rd_none", "rd_reaper", "rd_kbd", "rd_native", "rd_midi", "obs_scene_recall",
         "Display label", "shown on the UF8 LCD"},
    ),
    "bindings_chord": (
        "src/SettingsScreen.cpp", "static bool drawKeyboardChordField", BINDINGS_PAGE,
        set(),
    ),
    "bindings_ring": (
        "src/SettingsScreen.cpp", "static void drawEncoderRingEditor_", BINDINGS_PAGE,
        # The id of a row, never shown.
        {"encmode_"},
    ),
    # "View:", "Encoder mode:", "Jog Mode:" above the editor.
    "bindings_rows": (
        "src/SettingsScreen.cpp", "static void drawEditorModeRows_", BINDINGS_PAGE,
        set(),
    ),
    # The menu of a control of the drawings.
    "bindings_menu": (
        "src/SettingsScreen.cpp", "void renderBindingContextMenu_", BINDINGS_PAGE,
        set(),
    ),
    # The UF8's layer row and the MIDI CC layer's editor.
    "bindings_layer_row": (
        "src/SettingsScreen_MidiCc.cpp", "bool drawUf8LayerKindRow", BINDINGS_PAGE,
        set(),
    ),
    "bindings_cc_layer": (
        "src/SettingsScreen_MidiCc.cpp", "bool drawLayerBlock_", BINDINGS_PAGE,
        set(),
    ),
    "bindings_cc_grid": (
        "src/SettingsScreen_MidiCc.cpp", "void drawUf8MidiCcLayer", BINDINGS_PAGE,
        set(),
    ),
    "bindings_cc_control": (
        "src/SettingsScreen_MidiCc.cpp", "bool drawControlEditor_", BINDINGS_PAGE,
        set(),
    ),
    # FX Learn: the pane with its dialogs, the editor, and the two buttons Undo
    # and Redo. A text with a rule of its own (a list's lines, the state line,
    # the GR readout) is built by a function both windows call
    # (SettingsScreen.cpp, "what FX Learn shows and does, for both settings
    # windows") and reaches the page through webui/FxLearnBackend.h, so it is
    # in neither draw function any more.
    "fxlearn": (
        "src/SettingsScreen.cpp", "void SettingsScreen::drawFxLearn",
        FXLEARN_PAGE,
        # The id of the old dialog's list box, never shown.
        {"fxl_picker_list"},
    ),
    "fxlearn_editor": (
        "src/SettingsScreen.cpp", "void drawFxLearnEditor_(ImGui_Context* ctx)\n",
        FXLEARN_PAGE,
        # Ids of the old pane's boxes and of what is dragged, and a number format.
        {"%+.2f", "ucl", "FXL_UCCELL", "fxl_slots", "fxl_params", "fxl_param_rows", "FXL_PARAM"},
    ),
    "fxlearn_undo": (
        "src/SettingsScreen.cpp", "void drawFxLearnUndoButtons_",
        FXLEARN_PAGE,
        set(),
    ),
    # The Bindings pane's soft-keys: the two matrices, the menu of a bank with
    # its dialogs, and the editors of a soft-key and of its bank. Left out are
    # the names of ImGui popups, of drag payloads and of id scopes, never shown.
    # What these functions say through a function of "the soft-key editors'
    # rules" / "the soft-key matrices' rules" (SettingsScreen.cpp) is said by
    # the same function in the web page, so it is in neither list.
    "bindings_set_matrix": (
        "src/SettingsScreen.cpp", "static void drawSoftKeySetMatrix_",
        SOFTKEYS, {"SK_SET", "SK_BANK"},
    ),
    "bindings_set_menu": (
        "src/SettingsScreen.cpp", "static void renderBankMatrixContextMenu_",
        SOFTKEYS, set(),
    ),
    "bindings_set_dialogs": (
        "src/SettingsScreen.cpp", "static void renderBankMatrixModals_",
        SOFTKEYS, set(),
    ),
    "bindings_uf1_matrix": (
        "src/SettingsScreen.cpp", "static void drawUf1BankMatrix_",
        SOFTKEYS, {"SK_UF1BANK", "SK_UF1KEY"},
    ),
    "bindings_uf1_menu": (
        "src/SettingsScreen.cpp", "static void renderUf1BankMatrixContextMenu_",
        SOFTKEYS, set(),
    ),
    "bindings_uf1_dialogs": (
        "src/SettingsScreen.cpp", "static void renderUf1BankMatrixModals_",
        SOFTKEYS, set(),
    ),
    "bindings_uf1_bank": (
        "src/SettingsScreen.cpp", "static uf8::bindings::DynamicBankKind drawUf1BankSettings_",
        SOFTKEYS, set(),
    ),
    "bindings_softkey": (
        "src/SettingsScreen.cpp", "void drawUserQuickSlotEditor_",
        SOFTKEYS, {"uqslot_inline", "uqled_palette_", "act_", "inact_"},
    ),
    "bindings_uf1_softkey": (
        "src/SettingsScreen.cpp", "void drawUf1SoftBankSlotEditor_",
        SOFTKEYS, {"uf1sb_", "uf1sbled_pal_", "act_", "ina_"},
    ),
    "bindings_bank_cell": (
        "src/SettingsScreen.cpp", "void drawSubBankCellEditor_",
        SOFTKEYS, {"sbov_palette_", "act_L", "inact_L"},
    ),
    # The definition, not the declaration above the slot editor.
    "bindings_dynamic_bank": (
        "src/SettingsScreen.cpp", "static void drawDynamicBankSettings_(ImGui_Context* ctx, int layer, int quick,",
        SOFTKEYS, set(),
    ),
    "bindings_fx_gestures": (
        "src/SettingsScreen.cpp", "static void drawFxBankGestures_",
        SOFTKEYS, set(),
    ),
    "bindings_group_gestures": (
        "src/SettingsScreen.cpp", "static void drawParamGroupBankGestures_",
        SOFTKEYS, set(),
    ),
    "bindings_track_colours": (
        "src/SettingsScreen.cpp", "void drawTrackColourPalette_",
        SOFTKEYS, set(),
    ),
    # FX Learn's surface views: the functions that draw a control with its menu,
    # the rows around a device and the dialogs the menus open. The faces
    # themselves (drawUc1Face_, drawUf8Face_) are not held to the page: there
    # the page shows the drawings after the hardware photos (webui/devices.js),
    # with the hardware's own legends.
    "fxlearn_uc1_schematic": (
        "src/SettingsScreen.cpp", "void drawFxLearnSchematic_", FXLEARN_PAGE,
        set(),
    ),
    "fxlearn_uc1_control": (
        "src/SettingsScreen.cpp", "void drawUc1Control_", FXLEARN_PAGE,
        # Ids of the old view's controls, popups and of what is dragged.
        {"fxl_ctx_", "FXL_UCCELL", "FXL_PARAM", "FXL_PSORD", "control", "uc1k_"},
    ),
    "fxlearn_uf8_schematic": (
        "src/SettingsScreen.cpp", "void drawFxLearnUf8Schematic_", FXLEARN_PAGE,
        # "Fader Bank %d" is cut at its number: the page writes "Fader Bank " and the number.
        {"u8f", "FXL_U8CELL"},
    ),
    "fxlearn_uf8_control": (
        "src/SettingsScreen.cpp", "void drawUf8Control_", FXLEARN_PAGE,
        {"u8b", "FXL_U8CELL", "FXL_PARAM", "fxl_uf8_tsk_ctx_", "fxl_uf8_tskpal_", "fxl_uf8_ctx_", "fxl_uf8_pal_", "uf8sc", "uf8v_", "V-Pot"},
    ),
    "fxlearn_uf8_bars": (
        "src/SettingsScreen.cpp", "void drawFxLearnUf8StripBars_", FXLEARN_PAGE,
        {"fxl_uf8_stripbar_pal_", "fxl_uf8_stripbar_ctx_", "fxl_uf8_stripbar_fillpal_"},
    ),
    "fxlearn_uf1_schematic": (
        "src/SettingsScreen.cpp", "void drawFxLearnUf1Schematic_", FXLEARN_PAGE,
        # "Soft-keys" and "V-Pots" head the old view's two rows of cells. The
        # page shows the UF1 itself: the cells are its four soft-keys and four
        # V-Pots, which need no heading.
        {"u1p", "FXL_U1CELL", "Soft-keys", "V-Pots"},
    ),
    "fxlearn_uf1_cell": (
        "src/SettingsScreen.cpp", "void drawFxLearnUf1Cell_", FXLEARN_PAGE,
        {"FXL_U1CELL", "FXL_PARAM", "uf1ctx_", "uf1ledpal_", "uf1steppal_", "uf1pc", "uf1_"},
    ),
    "fxlearn_steps": (
        "src/SettingsScreen.cpp", "void drawPushStepEditor_", FXLEARN_PAGE,
        set(),
    ),
    "fxlearn_feel": (
        "src/SettingsScreen.cpp", "void drawFeelPresetMenu_(", FXLEARN_PAGE,
        set(),
    ),
    "fxlearn_feel_name": (
        "src/SettingsScreen.cpp", "void drawFeelNamePrompt_", FXLEARN_PAGE,
        set(),
    ),
    "fxlearn_curve": (
        "src/SettingsScreen.cpp", "void drawFxLearnCurveEditorPopup_", FXLEARN_PAGE,
        set(),
    ),
}

# ── The Learn-HUD ──
# Its web window (webui/hud.js, src/webui/Model_Hud.cpp, Model_Hud_Menus.cpp,
# HudWire.cpp) took its texts from the Lua companion that was the HUD before,
# scripts/rea_sixty_assignment_hud_imgui.lua. Until stage 7 of the GUI rebuild
# (24.12.2026) this checker read every text of that script and looked for it in
# the window's files; on its last run, against commit 47aa82e3 (the last one
# that has the script), 255 texts were compared and 21 of them left out with a
# reason (the script's own schematic lettering, its ReaImGui message, patterns).
# The script went with the switch-over and the comparison with it. To see the
# texts' source or the comparison:
#   git show 47aa82e3:extension/scripts/rea_sixty_assignment_hud_imgui.lua
#   git show 47aa82e3:extension/tools/check_webui_labels.py   (hud_lua, HUD_SKIP)
# What still guards the HUD here is learn_slots below: its stand-ins' table of
# UC1 controls against the extension's.

LITERAL = re.compile(r'"((?:[^"\\\n]|\\.)*)"')


def function_body(src: str, signature: str) -> str:
    start = src.index(signature)
    end = src.index("\n}\n", start)
    return src[start:end]


def without_dev_probes(body: str) -> str:
    """Cuts the block that only a developer sees (About)."""
    m = re.search(r'if \(const char\* dp = GetExtState\("rea_sixty", "dev_probes"\);', body)
    if not m:
        return body
    end = body.find("dev_probes ends HERE", m.start())
    if end < 0:
        sys.exit("check_webui_labels: the dev_probes block has no end marker any more")
    return body[:m.start()] + body[body.index("\n", end):]


def unescape(s: str) -> str:
    """A C++ literal as the text it stands for (\\xNN bytes are UTF-8)."""
    out, i = bytearray(), 0
    while i < len(s):
        m = re.match(r"\\x([0-9A-Fa-f]{2})", s[i:])
        if m:
            out.append(int(m.group(1), 16))
            i += 4
        elif s.startswith('\\"', i):
            out += b'"'
            i += 2
        elif s.startswith("\\n", i):
            out += b"\n"
            i += 2
        elif s.startswith("\\\\", i):
            out += b"\\"
            i += 2
        else:
            out += s[i].encode("utf-8")
            i += 1
    return out.decode("utf-8", "replace")


def literals(body: str):
    """The texts of the pane: adjacent literals joined, as the compiler joins them."""
    body = re.sub(r"//[^\n]*", "", body)
    out, pos = [], 0
    while True:
        m = LITERAL.search(body, pos)
        if not m:
            break
        text, pos = m.group(1), m.end()
        while True:
            n = re.compile(r'\s*"((?:[^"\\\n]|\\.)*)"').match(body, pos)
            if not n:
                break
            text += n.group(1)
            pos = n.end()
        out.append(unescape(text))
    return out


def page_text(path: Path) -> str:
    """What a file of the web page says: a script as it is, a C++ model by its literals."""
    text = path.read_text(encoding="utf-8")
    if path.suffix == ".cpp":
        return " ".join(" ".join(lit.split()) for lit in literals(text))
    return " ".join(text.split())


def readable(text: str) -> str:
    text = text.split("##")[0]              # ImGui ids are never shown
    text = re.split(r"%[-0-9.]*[a-zA-Z]", text)[0]   # up to the first placeholder
    return " ".join(text.split())


def learn_slots() -> int:
    """FX Learn's UC1: the controls of the extension's table, of the page's
    drawing and of the demo's stand-ins must be the same, knob for knob.

    A control is named cs_<link index> or bc_<link index> in all three
    (src/webui/FxLearnBackend_Surface.h). One that the drawing lacks could never
    be learned in the web window; one that only the drawing has takes no click.
    """
    src = (ROOT / "src/SettingsScreen.cpp").read_text(encoding="utf-8", errors="replace")
    start = src.index("constexpr Uc1Control kUc1Controls[] = {")
    table = re.sub(r"//[^\n]*", "", src[start:src.index("\n};", start)])
    ext = {}
    for kind, link, dom in re.findall(r"\{\s*Uc1Control::(\w+),\s*(\d+),\s*uf8::Domain::(\w+)", table):
        ext[("bc_" if dom == "BusComp" else "cs_") + link] = kind == "Knob"
    js = (ROOT / "webui/devices.js").read_text(encoding="utf-8")
    full = js[js.index("function uc1Full("):js.index("const DEV = {")]
    page = {}
    for call, slot in re.findall(r"\b(kn|ky)\(\d+, \d+, '((?:cs|bc)_\d+)'", full):
        page[slot] = call == "kn"
    stubs = (ROOT / "tools/webui_demo_stubs_fxlearn.cpp").read_text(encoding="utf-8")
    demo = {slot: knob == "true" for slot, knob in re.findall(r'\{"((?:cs|bc)_\d+)", "[^"]*", (true|false)\}', stubs)}
    bad = 0
    # The Learn-HUD names a control by its place in kUc1Controls: its stand-ins'
    # table (kHudFace) must have the same control in the same place.
    hud = re.findall(r"\{(\d+), (true|false), '[cb]', \"((?:cs|bc)_\d+)\"", (ROOT / "tools/webui_demo_stubs_hud.cpp").read_text(encoding="utf-8"))
    order = list(ext.items())
    if len(hud) != len(order):
        print(f"  learn slots: kHudFace has {len(hud)} controls, kUc1Controls {len(order)}")
        bad += 1
    for (idx, knob, slot), (want, want_knob) in zip(hud, order):
        if slot != want or (knob == "true") != want_knob or int(idx) != order.index((want, want_knob)):
            print(f"  learn slots: kHudFace has {slot} at {idx}, kUc1Controls has {want} there")
            bad += 1
    for name, other in (("the page's drawing (webui/devices.js, uc1Full)", page), ("the demo's stand-ins (kCsFace, kBcFace)", demo)):
        for slot in sorted(set(ext) | set(other)):
            if slot not in other:
                print(f"  learn slots: {slot} is in kUc1Controls, not in {name}")
            elif slot not in ext:
                print(f"  learn slots: {slot} is in {name}, not in kUc1Controls")
            elif ext[slot] != other[slot]:
                print(f"  learn slots: {slot} is a {'knob' if ext[slot] else 'key'} in kUc1Controls, not in {name}")
            else:
                continue
            bad += 1
    print(f"check_webui_labels: learn slots: {len(ext)} UC1 controls compared")
    return bad


def main() -> int:
    bad = learn_slots()
    for pane, (src_file, signature, page_files, skip) in PANES.items():
        src = (ROOT / src_file).read_text(encoding="utf-8", errors="replace")
        body = without_dev_probes(function_body(src, signature))
        page = " ".join(page_text(ROOT / f) for f in page_files)
        seen = set()
        for lit in literals(body):
            text = readable(lit)
            if len(text) < 3 or text in skip or text in seen:
                continue
            seen.add(text)
            if text not in page:
                print(f"  {pane}: in the old pane, not in the web page: {text!r}")
                bad += 1
        print(f"check_webui_labels: {pane}: {len(seen)} texts compared")
    if bad:
        print(f"check_webui_labels: {bad} text(s) missing from the web page")
        return 1
    print("check_webui_labels: every text of the moved panes is in its web page")
    return 0


if __name__ == "__main__":
    sys.exit(main())
