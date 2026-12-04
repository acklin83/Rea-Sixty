#!/usr/bin/env python3
"""No std::snprintf and no std::vsnprintf in our code: plain snprintf.

WDL's wdlcstring.h (pulled in by WDL/jsonparse.h, the JSON parser behind
JsonTree.h) does `#define snprintf WDL_snprintf` and the same for vsnprintf,
under _WIN32 && _MSC_VER only. Every std::snprintf written after that include
expands to std::WDL_snprintf, which does not exist: C2039, on Windows only. The
Mac and Linux builds and every ctest stay green, so only the Windows CI says so.

It happened four times: 21 errors on 20.07.2026 (566ceea), HueClient on
27.08.2026 (9196172), the MIDI CC layer on 27.10.2026, the ORC DAW bridge on
04.12.2026. The rule had been in the notes since the first time. A rule in a
note did not hold, so this script does (Frank 04.12.2026: "Ok").

Plain snprintf is the same C library call wherever the macro is absent, and
WDL's own where it is present, which is what that file already gets.

Looks for std::snprintf and std::vsnprintf outside // comments in src, orc,
tests and tools.

Run from anywhere:  python3 extension/tools/check_no_std_snprintf.py
"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DIRS = [ROOT / "src", ROOT / "orc", ROOT / "tests", ROOT / "tools"]
EXTS = {".cpp", ".cc", ".c", ".h", ".hpp", ".mm"}

PATTERN = re.compile(r"\bstd\s*::\s*v?snprintf\b")


def strip_comment(line: str) -> str:
    i = line.find("//")
    return line if i < 0 else line[:i]


def main() -> int:
    hits = []
    for d in DIRS:
        if not d.is_dir():
            continue
        for p in sorted(d.rglob("*")):
            if p.suffix not in EXTS or not p.is_file():
                continue
            for n, line in enumerate(p.read_text(errors="replace").splitlines(), 1):
                if PATTERN.search(strip_comment(line)):
                    hits.append(f"{p.relative_to(ROOT.parent)}:{n}: {line.strip()}")
    if hits:
        print("std::snprintf / std::vsnprintf found. Write plain snprintf, see the")
        print("docstring of extension/tools/check_no_std_snprintf.py for why:")
        for h in hits:
            print("  " + h)
        return 1
    print("No std::snprintf or std::vsnprintf in extension/src, orc, tests and tools.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
