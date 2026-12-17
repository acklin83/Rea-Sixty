#!/usr/bin/env python3
"""Check ORC's public docs for extension authors against the code.

  python3 extension/tools/check_ext_docs.py

extension/orc/docs/extensions-api.md must name every orc.* call, object method,
event and manifest field the code has, and none it does not have.
extension/orc/docs/extensions.md may only name orc.* calls that exist.
extension/orc/docs/daw-bridge-protocol.md must name every "ev" the bridge reads
or writes and every field a client can own, and none other.
extension/orc/agent/AGENTS.md (an AI agent's entry, plan section 19, A5) may only
name orc.* calls that exist, and its limits must be the code's.

Plan .local-docs/orc-extensions-plan.md section 17 (stage 6, D2/D3). Exit code 1
with a list when something is off.
"""
import hashlib
import json
import re
import sys
from pathlib import Path

EXT = Path(__file__).resolve().parent.parent
ORC = EXT / "orc"
DOCS = ORC / "docs"

problems = []


def read(p):
    return p.read_text(encoding="utf-8")


# ── what the code has ───────────────────────────────────────────────────────

def api_from_code():
    """orc.* names, from the fn/sub/close calls that build the orc table."""
    src = read(ORC / "ExtRuntime.cpp")
    start = src.index('lua_createtable(L_, 0, 24);   // orc')
    end = src.index('lua_setglobal(L_, "orc");', start)
    tail = src[start:end]
    names, stack = set(), []
    for kind, name in re.findall(r'\b(fn|sub|close)\("([A-Za-z0-9_]+)"', tail):
        if kind == "sub":
            stack.append(name)
        elif kind == "close":
            if stack and stack[-1] == name:
                stack.pop()
        else:
            names.add("orc." + ".".join(stack + [name]))
    # orc.extension.* and orc.version: plain values, set with lua_setfield.
    ext = tail[tail.index('// orc.extension'):]
    for f in re.findall(r'lua_setfield\(L_, -2, "([a-z]+)"\);', ext[:ext.index('close("extension")')]):
        names.add("orc.extension." + f)
    after = ext[ext.index('close("extension")'):]
    if re.search(r'lua_setfield\(L_, -2, "version"\)', after):
        names.add("orc.version")
    names.discard("orc.")
    return names


def methods_from_code():
    """Object methods, from the comments over their C functions."""
    src = read(ORC / "ExtRuntime.cpp")
    out = set()
    for line in src.splitlines():
        if not line.strip().startswith("//"):
            continue
        for obj, meth in re.findall(r'\b(face|conn|ws|sock):([a-z]+)[({]', line):
            out.add(f"{obj}:{meth}")
    return out


def events_from_code():
    src = read(ORC / "ExtRuntime.cpp")
    ev = re.search(r'kEvents\[\] = \{([^}]*)\}', src).group(1)
    peer = re.search(r'kPeerEvents\[\] = \{([^}]*)\}', src).group(1)
    return set(re.findall(r'"([A-Za-z]+)"', ev)), set(re.findall(r'"([A-Za-z]+)"', peer))


def manifest_from_code():
    src = read(ORC / "ExtManifest.cpp")
    words = set(re.findall(r'"([A-Za-z]+)"', src))
    return words - {"true", "false", "null", "lan", "uf8", "uf1", "uc1"}


def bridge_from_code():
    src = read(ORC / "DawBridge.cpp")
    evs = set(re.findall(r'\bev == "([a-z]+)"', src))
    evs |= set(re.findall(r'\\"ev\\":\\"([a-z]+)\\"', src))
    fields = re.search(r'kFieldNames\[\] = \{([^}]*)\}', src).group(1)
    return evs, set(re.findall(r'"([a-z]+)"', fields))


# ── the checks ──────────────────────────────────────────────────────────────

def known_prefixes(names):
    out = set(names)
    for n in names:
        parts = n.split(".")
        for i in range(2, len(parts)):
            out.add(".".join(parts[:i]))
    return out


def check_reference(api, methods, events, peer_events, manifest):
    path = DOCS / "extensions-api.md"
    if not path.is_file():
        problems.append(f"missing: {path.relative_to(EXT.parent)}")
        return
    text = read(path)
    named = set(re.findall(r'`(orc(?:\.[A-Za-z0-9_]+)+)', text))
    for n in sorted(api - named):
        problems.append(f"extensions-api.md: no entry for {n}")
    for n in sorted(named - known_prefixes(api)):
        problems.append(f"extensions-api.md: {n} is not in the code")
    named_m = set(re.findall(r'`(face|conn|ws|sock):([a-z]+)', text))
    named_m = {f"{o}:{m}" for o, m in named_m}
    for n in sorted(methods - named_m):
        problems.append(f"extensions-api.md: no entry for {n}")
    for n in sorted(named_m - methods):
        problems.append(f"extensions-api.md: {n} is not in the code")
    ev_named = set(re.findall(r'orc\.on\("([A-Za-z]+)"', text))
    for n in sorted(events - ev_named):
        problems.append(f'extensions-api.md: no entry for orc.on("{n}")')
    for n in sorted(ev_named - events):
        problems.append(f'extensions-api.md: orc.on("{n}") is not in the code')
    peer_named = set(re.findall(r'orc\.peer\.on\("([A-Za-z]+)"', text))
    for n in sorted(peer_events - peer_named):
        problems.append(f'extensions-api.md: no entry for orc.peer.on("{n}")')
    for n in sorted(peer_named - peer_events):
        problems.append(f'extensions-api.md: orc.peer.on("{n}") is not in the code')
    # The manifest table: rows "| `key` |" in the section "## Manifest".
    sec = text.split("## Manifest", 1)
    if len(sec) < 2:
        problems.append("extensions-api.md: no section ## Manifest")
    else:
        body = sec[1].split("\n## ", 1)[0]
        rows = set(re.findall(r'^\| `([A-Za-z]+)`', body, re.M))
        for k in sorted(manifest - rows):
            problems.append(f"extensions-api.md: manifest field {k} missing")
        for k in sorted(rows - manifest):
            problems.append(f"extensions-api.md: manifest field {k} is not in the code")


def check_guide(api):
    path = DOCS / "extensions.md"
    if not path.is_file():
        problems.append(f"missing: {path.relative_to(EXT.parent)}")
        return
    text = read(path)
    ok = known_prefixes(api)
    for n in sorted(set(re.findall(r'\b(orc(?:\.[A-Za-z0-9_]+)+)', text))):
        if n not in ok:
            problems.append(f"extensions.md: {n} is not in the code")


def check_bridge(evs, fields):
    path = DOCS / "daw-bridge-protocol.md"
    if not path.is_file():
        problems.append(f"missing: {path.relative_to(EXT.parent)}")
        return
    text = read(path)
    named = set(re.findall(r'"ev":"([a-z]+)"', text))
    for n in sorted(evs - named):
        problems.append(f'daw-bridge-protocol.md: no "ev":"{n}"')
    for n in sorted(named - evs):
        problems.append(f'daw-bridge-protocol.md: "ev":"{n}" is not in the code')
    sec = text.split("## 3. Owning fields", 1)
    if len(sec) < 2:
        problems.append("daw-bridge-protocol.md: no section 3. Owning fields")
        return
    body = sec[1].split("\n## ", 1)[0]
    rows = set(re.findall(r'^\| `([a-z]+)`', body, re.M))
    for n in sorted(fields - rows):
        problems.append(f"daw-bridge-protocol.md: field {n} missing in section 3")
    for n in sorted(rows - fields):
        problems.append(f"daw-bridge-protocol.md: field {n} is not in the code")


def check_agents(api):
    path = ORC / "agent" / "AGENTS.md"
    if not path.is_file():
        problems.append(f"missing: {path.relative_to(EXT.parent)}")
        return
    text = read(path)
    ok = known_prefixes(api)
    for n in sorted(set(re.findall(r'\b(orc(?:\.[A-Za-z0-9_]+)+)', text))):
        if n not in ok:
            problems.append(f"AGENTS.md: {n} is not in the code")
    # The limits, as the runtime has them.
    h = read(ORC / "ExtRuntime.h")
    c = read(ORC / "ExtRuntime.cpp")
    def num(pattern, src):
        m = re.search(pattern, src)
        return int(m.group(1)) if m else None
    want = {
        "callback": (num(r"int\s+callMs\s*=\s*(\d+)", h), r"one callback or timer (\d+) ms"),
        "main chunk": (num(r"int\s+loadMs\s*=\s*(\d+)", h), r"the main chunk (\d+) ms"),
        "memory": (num(r"memBytes\s*=\s*(\d+)u << 20", h), r"memory (\d+) MB"),
        "file": (num(r"kMaxFileBytes\s*=\s*(\d+)u << 20", c), r"one `\.luau` file (\d+) MB"),
        "text": (num(r"kMaxText\s*=\s*(\d+)", c), r"surface or\s+the page (\d+) bytes"),
    }
    for what, (code, pat) in want.items():
        m = re.search(pat, text, re.S)
        if code is None:
            problems.append(f"check_ext_docs: could not read the {what} limit from the code")
        elif not m:
            problems.append(f"AGENTS.md: no {what} limit")
        elif int(m.group(1)) != code:
            problems.append(f"AGENTS.md: the {what} limit says {m.group(1)}, the code has {code}")



def bundled_hash(folder):
    """The code of one bundled extension as ORC compares it (ExtHost.cpp
    codeFiles): every file but data/ and dot files, by relative path."""
    h = hashlib.sha256()
    files = []
    for f in sorted(folder.rglob("*")):
        rel = f.relative_to(folder)
        if not f.is_file() or rel.parts[0] == "data" or rel.parts[0].startswith("."):
            continue
        files.append(rel.as_posix())
    for rel in files:
        h.update(rel.encode() + b"\0" + (folder / rel).read_bytes() + b"\0")
    return h.hexdigest()


def check_bundled():
    """⛔ A bundled extension that changes keeps its version only at a price:
    ORC copies its package over the user's copy only for a NEWER version
    (Host::installBundled_), and runs the user's copy as ORC's own only while
    every file matches (matchesBundled_). Changed files under an old version
    leave the old copy in place, no longer ORC's: it waits for the user's Allow,
    and Hue and DynaMount were gone from their layers (17.12.2026).
    orc/extensions-bundled.lock pins id, version and content; a new version
    goes there with its new content."""
    lock_path = ORC / "extensions-bundled.lock"
    lock = {}
    if lock_path.is_file():
        for line in read(lock_path).splitlines():
            if line.strip() and not line.startswith("#"):
                i, v, h = line.split()
                lock[i] = (v, h)
    for folder in sorted((ORC / "extensions").iterdir()):
        if not folder.is_dir():
            continue
        m = json.loads(read(folder / "extension.json"))
        ver, have = m.get("version", ""), bundled_hash(folder)
        if folder.name not in lock:
            problems.append(f"extensions-bundled.lock: no line for {folder.name} ({ver} {have})")
            continue
        lv, lh = lock[folder.name]
        if lv == ver and lh != have:
            problems.append(f"{folder.name}: changed, still version {ver}. Raise the version in its "
                            f"extension.json, then: {folder.name} <new version> {have}")
        elif lv != ver:
            problems.append(f"extensions-bundled.lock: {folder.name} is {ver} now: {folder.name} {ver} {have}")

def main():
    api = api_from_code()
    if len(api) < 40:
        problems.append(f"check_ext_docs: read only {len(api)} orc.* names, the parser lost its way")
    events, peer_events = events_from_code()
    check_reference(api, methods_from_code(), events, peer_events, manifest_from_code())
    check_guide(api)
    check_bridge(*bridge_from_code())
    check_agents(api)
    check_bundled()
    if problems:
        print("check_ext_docs: the docs for extension authors do not match the code:")
        for p in problems:
            print("  " + p)
        sys.exit(1)
    print(f"check_ext_docs: ok ({len(api)} orc.* names, bridge and manifest)")


if __name__ == "__main__":
    main()
