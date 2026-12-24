#!/usr/bin/env python3
"""The About page has its sections for every user.

From 27.09. (2488f64) until 30.09.2026 the closing brace of the dev_probes
block sat at the end of the ImGui About pane's draw function instead of right
after the UF1 display probe it was meant to hide. Every Windows and Linux user
lost the WinUSB installer and the udev rule, with their Uninstall buttons, plus
Logs and Acknowledgements. Nobody saw it until users asked in the forum and in
issue #9, because on the developer's machine dev_probes is set.

Until stage 7 of the GUI rebuild (24.12.2026) this found that function, the if
that read dev_probes and the block's matching brace, and failed when a section
heading sat inside the block. The ImGui pane went, and its developer block with
it (last in 4b4c03ff: git show 4b4c03ff:extension/tools/check_about_sections.py).
The web page's About (webui/app.js) has no such gate; what is still checked is
that each of the four sections is a card of that page.

Run from anywhere:  python3 extension/tools/check_about_sections.py
"""
import sys
from pathlib import Path

SRC = Path(__file__).resolve().parent.parent / "webui" / "app.js"

# The headings that belong to everybody.
SECTIONS = [
    "Windows USB driver",
    "Linux udev rule",
    "Logs",
    "Acknowledgements",
]


def main() -> int:
    text = SRC.read_text(encoding="utf-8")
    bad = [s for s in SECTIONS if f"card('{s}'" not in text]
    for s in bad:
        print(f"check_about_sections: no card '{s}' in webui/app.js")
    if "dev_probes" in text:
        print("check_about_sections: webui/app.js reads dev_probes; "
              "this check does not know which cards that hides")
        return 1
    if bad:
        return 1
    print("check_about_sections: the About page has every section")
    return 0


if __name__ == "__main__":
    sys.exit(main())
