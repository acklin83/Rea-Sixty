# Session 2026-12-14: ORC extensions, stage 5 (marketplace)

Plan: `.local-docs/orc-extensions-plan.md`, section 16 (private). Mockup: `.local-docs/orc-marketplace-mockup/`.

## Decisions (Frank)

- S1: other sources are GitHub repositories only.
- S2: the list of programs an extension may copy a part into starts empty; a program only with Frank's yes; never REAPER.
- S3: `acklin83/orc-extensions` created private, public with ORC 2.0.
- S4: install, update and remove restart ORC (like the profile import). On/off follows the same rule.

## Built

| Commit | Piece |
|---|---|
| `bf9b808d` | M2 `.orcext` package (`orc/ExtPackage`, zlib from WDL), `tools/orcext` pack/check |
| `1540376c` | M4 install/update/remove from a file, staged in `.pending`, applied at start (`orc/ExtInstall`) |
| `1bb9d48a` | M8 double-click (Mac Info.plist, Windows installer behind `ORC_EXTENSIONS`), drop on the window in pieces |
| orc-extensions `8d9df54` | M1 index, removed list, `scripts/check_index.py`, workflow (`pull_request_target`) |
| `f7fdcab4` | M3/M7/M9 sources, Discover, updates, menu line (`orc/ExtIndex`, `orc/ExtMarket`) |
| `be68d069` | M5 rights of Hue/DynaMount/OBS kept after an update from Störsender's index |
| `c6813364` | M6 companion mechanism, refused while the program list is empty |
| `f3ccb3a2` | M10 extensions in a profile, without address and secret fields |

Tests: `test_ext_package`, `test_ext_install`, `test_ext_market`, `test_orc_settings` extended. 72/72 on the Mac.
Index check: 10 unit tests, one test pull request (comment and label worked), closed.

## Open for stage 7 (ORC 2.0)

- Windows workflow: copy `orc/extensions` into the stage and pass `/DORC_EXTENSIONS=1` to makensis.
- Fill the index with Hue, DynaMount and OBS (minOrc 2.0.0, packages as releases in orc-extensions).
- Make orc-extensions public.

## Not seen

Double-click in Finder/Explorer, a drop in ORC's real window, a download from real GitHub releases (the index repo
is private), the Windows installer's file type. The pages were looked at in the browser pane with sample data.
