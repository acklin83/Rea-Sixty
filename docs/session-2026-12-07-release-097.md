# Session 2026-12-07: UF8 Plug-in Mode bank fix, Rea-Sixty v0.9.7

## Fix
- Bug report via Frank: in UF8 Plug-in Mode, V-Pot banks 7 and 8 showed their mapped parameter but turn and push drove bank 6.
- Cause: the V-Pot turn and push handlers in `drainInputQueue` (main.cpp) clamped `g_softKeyBank` to 0..5; every other reader clamps to `uf8::kUserUf8BankCount - 1`. The turn path also kept per-bank state in `[kUf8MaxStrips][6]` arrays (`bank % 6`, `bank & 7`).
- Commit `4a56fc8f`: both clamps to `kUserUf8BankCount - 1`, arrays sized `kUserUf8VpotBankCount`.

## CI
- main was red since the 04.12 ORC DAW bridge commits (`daw_bridge` on ORC Windows). Side session fixed it in `ac2b24bb` (`DawProfileStore` used `std::rename`, which fails on Windows over an existing file; now `orc_files::replaceFile`).

## Release v0.9.7 "The Faithful Eight"
- Rea-Sixty only, ORC stays at 1.8.3 (Frank). Settings groups `06c57a41` ship with the next ORC build.
- Tag CI 47789548411 green. Mac arm64 local + notarised, Intel from CI + notarised, Linux/Win from CI. Codename in all four binaries.
- GitHub release with 15 ReaPack assets + Stream Deck plugin. ReaPack 0.9.7, 12 sources 200. Website deployed, manual says v0.9.7, 8 routes 200.

## Open
- Nothing from this session.
