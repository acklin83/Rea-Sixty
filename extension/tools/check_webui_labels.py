#!/usr/bin/env python3
"""FX Learn's UC1 controls must be the same in the extension's table, in the
page's drawing and in the demo's stand-ins, knob for knob.

This file used to hold a second, much larger check: every text of an old
settings pane had to be in its web page, word for word. The settings moved from
the ReaImGui window to a web window pane by pane (src/webui, webui/), and while
both existed, a label that was in the old pane and not in the new page was a
control the move had forgot. It read the string literals of each pane's draw
function and looked for each in the page's script and its model. The old window
went with stage 7 of the GUI rebuild (24.12.2026) and that comparison with it:
its last run, against commit 4b4c03ff (the last one that has the ImGui window),
compared 1207 texts of 59 draw functions and found every one. To see the old
panes' texts or the comparison:
  git show 4b4c03ff:extension/src/SettingsScreen.cpp       (the draw… functions)
  git show 4b4c03ff:extension/src/SettingsScreen_General.cpp
  git show 4b4c03ff:extension/src/ExchangeView.cpp
  git show 4b4c03ff:extension/src/ManualView.cpp
  git show 4b4c03ff:extension/tools/check_webui_labels.py   (PANES)

The Learn-HUD moved the same way, from a Lua companion script to a web window:
  git show 47aa82e3:extension/scripts/rea_sixty_assignment_hud_imgui.lua
  git show 47aa82e3:extension/tools/check_webui_labels.py   (hud_lua, HUD_SKIP)

Run from anywhere:  python3 extension/tools/check_webui_labels.py
"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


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


def container_units() -> int:
    """WebKit gives cqw and cqh without the page's zoom (Font Size Small, Large):
    whoever uses one multiplies it by --cq, which app.js measures."""
    bad = 0
    for css in sorted((ROOT / "webui").glob("*.css")):
        for n, line in enumerate(css.read_text(encoding="utf-8").splitlines(), 1):
            for m in re.finditer(r"\d+cq(?:w|h|i|b|min|max)", line):
                if not line[m.end():].startswith("*var(--cq"):
                    print(f"  {css.name}:{n}: {m.group(0)} without *var(--cq,1)")
                    bad += 1
    return bad


def main() -> int:
    bad = learn_slots() + container_units()
    if bad:
        print(f"check_webui_labels: {bad} control(s) differ")
        return 1
    print("check_webui_labels: the UC1's controls are the same in all three")
    return 0


if __name__ == "__main__":
    sys.exit(main())
