# Session 2026-12-04: Rea-Sixty v0.9.6 and ORC 1.8.3 released

## Decisions (Frank)
- ORC version 1.8.3 (build 19), not 1.8.5.
- The DAW bridge stays hidden until ORC 2.0: `orc::daw::kShipped = false` in `extension/orc/DawBridge.h` (`a5be9632`). No server, no `daw_slot_*` builtins in ORC or the manual dump, no DAW settings page. Code, tests and `daw_sim` unchanged; ORC 2.0 sets it to true.
- UC1 ships as it is, no known issue (EQ IN sometimes missing a push, one bus drop at ORC start on 04.12. 15:23).
- Codename v0.9.6: "Eight Mile High Club" (Frank).

## Released
- Rea-Sixty v0.9.6, tag on `46d0ab3f`: https://github.com/acklin83/Rea-Sixty/releases/tag/v0.9.6, 16 assets, ReaPack 0.9.6 (`reaper-scripts` `b3dbab4`), codename in all four binaries.
- ORC 1.8.3 (build 19) from the same commit: https://github.com/acklin83/ORC/releases/tag/v1.8.3, DMG + app notarised, Windows installer from CI run 47357613072. Manual and README in acklin83/ORC `2a73ea8`.
- /Applications/ORC.app replaced from the DMG with ORC quit; login item stayed on /Applications, enabled.
- Website: `website` merged main, ORC page names the UC1, button 1.8.3 (`24b43bbe`, private). Deploy by Frank.

## Notes
- `orc-release.sh` deletes `dist/orc-<version>/` at the start: write ORC's RELEASE-NOTES.md after it ran, not before.
- Two superseded `main` CI runs cancelled to free the runners for the tag run.

## Open
- Website deploy (Frank).
- Forum posts (texts given to Frank).
- Next: DAW bridge M2 (Logic on `mcu_port_probe`), then stage 3.
