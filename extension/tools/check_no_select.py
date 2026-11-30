#!/usr/bin/env python3
"""No select() and no fd_set in the code that runs inside REAPER or ORC.

An fd_set is a bitmap indexed by the fd NUMBER. On macOS FD_SET() with an fd
>= FD_SETSIZE (1024) does not fail, it faults the process
(__darwin_check_fd_set_overflow, EXC_GUARD). Inside REAPER the fd number is
process-wide, so a big project pushes it past 1024 without any help from us.

It killed REAPER on 17.08.2026 from the SSL 360 receiver. That was fixed with
poll(), and the rule was written down. OBS Mode (WsClient) and DynaMount were
built afterwards with select() all the same, and crashed REAPER on 26.11. and
30.11.2026. A rule in a note did not hold, so this script does.

Use poll() (WSAPoll on Windows), as SslCoreImpersonator.cpp, StreamDeckBridge.cpp,
WsClient.cpp and DynaMountClient.cpp do.

Looks for ::select(, FD_SET(, fd_set and <sys/select.h> outside // comments.
A bare select( is not matched, because RmeInput has a function of that name.

Run from anywhere:  python3 extension/tools/check_no_select.py
"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DIRS = [ROOT / "src", ROOT / "orc"]
EXTS = {".cpp", ".cc", ".c", ".h", ".hpp", ".mm"}

PATTERN = re.compile(
    r"(?<![\w:])::select\s*\("     # the system call, not rmei::select
    r"|\bFD_SET\s*\("
    r"|\bfd_set\b"
    r"|<sys/select\.h>"
)


def strip_comment(line: str) -> str:
    # Good enough for this check: our code has no "//" inside strings on the
    # lines that matter, and block comments here are written with //.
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
        print("select()/fd_set found. Use poll() (WSAPoll on Windows), see the")
        print("docstring of extension/tools/check_no_select.py for why:")
        for h in hits:
            print("  " + h)
        return 1
    print("No select() or fd_set in extension/src and extension/orc.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
