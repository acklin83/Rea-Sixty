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

Run from anywhere:  python3 extension/tools/check_webui_labels.py
"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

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
}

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


def main() -> int:
    bad = 0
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
