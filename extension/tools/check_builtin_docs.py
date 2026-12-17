#!/usr/bin/env python3
"""Every registered builtin must have a description AND a soft-key label.

Two tables, two failure modes. builtinDescription() feeds the picker's tooltip
and its search, so a builtin without one can be bound and not looked up.
builtinShortLabel() feeds the Label field when an action is assigned, so a
builtin without one ships a nameless key — the label stays blank and the
scribble says nothing about what the key does.

The picker shows that line as a tooltip and searches it, so a builtin without
one is an action the user can bind and cannot look up. This walks main.cpp's
registrations, resolves each name against Bindings.cpp's doc table the same way
builtinDescription() does (exact first, then prefixes in order), and exits
non-zero on a gap.

Run from anywhere:  python3 extension/tools/check_builtin_docs.py
"""
import re
import sys
from pathlib import Path

SRC = Path(__file__).resolve().parent.parent / "src"


def registered_names(main_cpp: str) -> set:
    """Names passed to registerBuiltin, including the ones built in loops."""
    # registerBuiltin plus the small helpers that register on its behalf --
    # selection modes, UF1 views and the FX-param pair never call it directly.
    names = set()
    for fn in ("registerBuiltin", "registerSelectionModeToggle",
               "regUf1View", "registerFxParamStep", "regRmeCr", "regDurec", "regRmeRow",
               "regMediaKey"):
        names.update(re.findall(fn + r'\(\s*"([a-z0-9_]+)"', main_cpp))

    # Loop-built families: snprintf(buf, ..., "name_%d", i) then
    # registerBuiltin(buf, ...). Expand the printf pattern over its real range
    # rather than guessing -- the ranges are literal in the source.
    for fmt, lo, hi in [
        (r'"switch_cs_%d"', 1, 8), (r'"copy_cs_%d"', 1, 8),
        (r'"switch_bc_%d"', 1, 8), (r'"copy_bc_%d"', 1, 8),
        (r'"switch_fav_%d"', 1, 8), (r'"copy_fav_%d"', 1, 8),
        (r'"send_all_%d"', 1, 8), (r'"recv_all_%d"', 1, 8),
        # softkey_bank_N is 1..9, one per (layer, Quick) — the 0..5 here was the
        # RANGE OF A DIFFERENT LOOP (the bank selectors' param), so the checker
        # was asking about a softkey_bank_0 that does not exist and never asked
        # about 6 to 9 (found 2026-09-02 while filling the label table).
        (r'"softkey_bank_%d"', 1, 9), (r'"ssl_bank_%d"', 1, 5),
        (r'"param_group_add_%d"', 1, 8), (r'"param_group_clear_%d"', 1, 8),
        (r'"param_group_toggle_%d"', 1, 8),
    ]:
        if re.search(fmt, main_cpp):
            stem = fmt.strip('"').replace('%d', '')
            names.update(f"{stem}{i}" for i in range(lo, hi + 1))
        else:
            print(f"  ! pattern {fmt} no longer in main.cpp -- update this script")
    return names


def label_table(bindings_cpp: str):
    """{name: label} from kBuiltinLabels, the soft-key default names."""
    blk = bindings_cpp[bindings_cpp.index("static const BuiltinLabel kBuiltinLabels[]"):
                       bindings_cpp.index("const char* builtinShortLabel")]
    return dict(re.findall(r'\{\s*"([a-z0-9_]+)"\s*,\s*"([^"]*)"\s*\}', blk))


def doc_tables(bindings_cpp: str):
    """(exact set, ordered prefix list) as builtinDescription resolves them."""
    def entries(marker: str, end: str):
        blk = bindings_cpp[bindings_cpp.index(marker):bindings_cpp.index(end)]
        return re.findall(r'\{\s*"([a-z0-9_]+)"\s*,', blk)
    exact = entries("static const BuiltinDoc kBuiltinDocs[]",
                    "static const BuiltinDoc kBuiltinDocPrefixes[]")
    # ⚠ END AT THE LABEL TABLE, NOT AT builtinDescription. kBuiltinLabels was
    # added between them on 2026-09-02, and reading to the function swallowed all
    # 321 labels as prefix entries — after which every builtin "resolved" and
    # this check reported success on anything. Found because softkey_set_engage
    # has no description and was passing (Frank: the picker tooltip for
    # "Soft-Key Set 1" talks about banks).
    pref = entries("static const BuiltinDoc kBuiltinDocPrefixes[]",
                   "// Default soft-key label per builtin")
    return set(exact), pref


def category_rules(bindings_cpp: str):
    """[(exact names, prefixes, category)] in the order builtinCategory() tests
    them, plus the category order the picker walks (builtinCategoryOrder).

    ⛔ A BUILTIN WITHOUT A CATEGORY IS INVISIBLE. The picker drops every name
    whose category is empty (SettingsScreen.cpp, `if (!cat || !*cat) continue`),
    and so does any category that is missing from builtinCategoryOrder. The four
    rme_* control-room keys went in on 2026-09-21 with description and label and
    no category, so they could be bound only by the factory bank and never be
    picked (Frank: "das darf ja gar nie passieren")."""
    fn = bindings_cpp[bindings_cpp.index("const char* builtinCategory(const std::string& n)"):]
    fn = fn[:fn.index("\n}\n")]
    rules = []
    for cond, cat in re.findall(r'if\s*\((.*?)\)\s*return\s+"([^"]*)";', fn, re.S):
        exact = set(re.findall(r'n\s*==\s*"([^"]+)"', cond))
        pref  = re.findall(r'n\.rfind\("([^"]+)",\s*0\)\s*==\s*0', cond)
        rules.append((exact, pref, cat))
    order_blk = bindings_cpp[bindings_cpp.index(
        "const std::vector<const char*>& builtinCategoryOrder()"):]
    order_blk = order_blk[:order_blk.index("};")]
    order = re.findall(r'"([^"]+)"', order_blk)
    return rules, order


def category_of(name: str, rules):
    """The category builtinCategory() returns, or None when no rule matches at
    all. An explicit `return "";` is a builtin hidden ON PURPOSE and comes back
    as "" -- that one is not a gap."""
    for exact, pref, cat in rules:
        if name in exact or any(name.startswith(p) for p in pref):
            return cat
    return None


def main() -> int:
    # ⇨ main.cpp AND the files that register on its behalf. RmeBuiltins.cpp
    # moved out of main.cpp on 2026-09-25 so ORC registers the same six; left
    # unread here, its names would have counted as stale doc entries.
    # Bindings.cpp too since 2026-09-27: mod_shift / mod_cmd / mod_ctrl
    # (registerModifierBuiltins), so ORC registers the same three.
    # orc/DawBuiltins.cpp since 2026-12-17: the daw_slot builtins, out of DawBridge.cpp.
    # ModeBuiltins.cpp since 2026-10-29: the Hue, DynaMount and OBS actions,
    # registered by both programs.
    bindings = (SRC / "Bindings.cpp").read_text()
    # orc/OrcMedia.h since 2026-11-15: the media keys, which only ORC registers.
    main_cpp = "\n".join((SRC / f).read_text()
                         for f in ("main.cpp", "RmeBuiltins.cpp", "ModeBuiltins.cpp",
                                   "../orc/OrcMedia.h", "../orc/DawBridge.cpp",
                                   "../orc/DawBuiltins.cpp")) + "\n" + bindings

    names = registered_names(main_cpp)
    exact, prefixes = doc_tables(bindings)
    labels = label_table(bindings)

    missing = [n for n in sorted(names)
               if n not in exact and not any(n.startswith(p) for p in prefixes)]

    # A doc entry for something that is not registered any more is dead weight
    # and usually means a builtin was renamed without its line following.
    stale = [n for n in sorted(exact) if n not in names]

    # ⇨ THE LABEL IS A HARD CAP, NOT A SUGGESTION. Twelve characters is what the
    # surface shows; a longer one arrives cut mid-word, which is worse than the
    # blank it replaced.
    # Internal sentinels (leading "__") never reach the picker — builtinNames()
    # filters them — so they need no label either.
    no_label   = [n for n in sorted(names)
                  if n not in labels and not n.startswith("__")]
    long_label = sorted((n, l) for n, l in labels.items() if len(l) > 12)
    rules, order = category_rules(bindings)
    no_cat = [n for n in sorted(names)
              if not n.startswith("__")
              and category_of(n, rules) != ""
              and category_of(n, rules) not in order]
    stale_lbl  = [n for n in sorted(labels) if n not in names]

    # ⇨ A CATEGORY THE PICKER SKIPS HIDES WHAT ONLY REA-SIXTY REGISTERS.
    # Rea-Sixty's picker leaves whole categories out (RME: those are ORC's to
    # bind, SettingsScreen.cpp `if (std::strcmp(cat, "RME") == 0) continue;`).
    # A builtin that main.cpp registers and ORC does not, put into such a
    # category, can then be bound nowhere but the Stream Deck. uf1_rme shipped
    # that way in v0.6.5 and this check passed it (forum 2026-10-14).
    skipped = set(re.findall(r'strcmp\(cat, "([^"]+)"\) == 0\) continue;',
                             (SRC / "SettingsScreen.cpp").read_text()))
    rs_only = registered_names((SRC / "main.cpp").read_text())
    hidden = [n for n in sorted(rs_only)
              if not n.startswith("__") and category_of(n, rules) in skipped]

    print(f"registered builtins : {len(names)}")
    print(f"soft-key labels     : {len(labels)}")
    print(f"documented (exact)  : {len(exact)}")
    print(f"documented (prefix) : {len(prefixes)}")
    if missing:
        print(f"\nMISSING a description ({len(missing)}):")
        for n in missing:
            print(f"  {n}")
    if stale:
        print(f"\nSTALE doc entries, no longer registered ({len(stale)}):")
        for n in stale:
            print(f"  {n}")
    if no_label:
        print(f"\nMISSING a soft-key label ({len(no_label)}):")
        for n in no_label:
            print(f"  {n}")
    if long_label:
        print(f"\nLABEL OVER 12 CHARACTERS ({len(long_label)}):")
        for n, l in long_label:
            print(f"  {n}  ->  {l!r} ({len(l)})")
    if stale_lbl:
        print(f"\nSTALE label entries, no longer registered ({len(stale_lbl)}):")
        for n in stale_lbl:
            print(f"  {n}")
    if no_cat:
        print(f"\nNOT IN THE PICKER, no category or one missing from "
              f"builtinCategoryOrder ({len(no_cat)}):")
        for n in no_cat:
            print(f"  {n}  ->  {category_of(n, rules)!r}")
    if hidden:
        print(f"\nHIDDEN IN REA-SIXTY'S PICKER, registered by main.cpp only and "
              f"in a category the picker skips ({len(hidden)}):")
        for n in hidden:
            print(f"  {n}  ->  {category_of(n, rules)!r}")
    bad = bool(missing or stale or no_label or long_label or stale_lbl or no_cat
               or hidden)
    if not bad:
        print("\nevery registered builtin has a description, a label \u226412 chars "
              "and a category the picker shows")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
