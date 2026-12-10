# Session 2026-12-10: Parameter Groups, v0.9.9

Release v0.9.9 "It really tied the groups together" (tag on `6212035c`).

## Built

- `500c4065`: a write reaches only tracks that share an ACTIVE group with the written track (also mute/solo). Only the instance under the leader's Instance cursor broadcasts, onto each member's cursor instance; the cement writes only the written instance.
- `6fe30b82`: REAPER reports member/cement writes through `CSURF_EXT_SETFXPARAM` after the broadcast returns, which made an endless A/B ping-pong. Every group write now goes through `writeNoted_` into an `EchoLedger` and `extendedBody_` drops the echo once. The chase cooldown exempts the leader, so "Track selection follows parameter change" works on grouped tracks. Multi-select temp group applies on top of active groups.
- `cb8499a7`: between different plug-ins (4K E / 4K B) a member takes the value the leader shows (`ParamValueMatch.h`, binary search with the member's own formatter). No leading number or same plug-in: 1:1 position.
- `test_param_groups` covers target rules, cursor rule, echo ledger, parsing and value matching.

## Checked

- The plug-in ID change of v0.9.8 did not cause the group bugs (older code, since May).
- UC1 crash report with many deleted tracks: not reproduced on Windows with 86 tracks.
- CSI moved out of UserPlugins on the StoerPC (`C:\reaper_dumps\removed_csi_20261210`).

## Open

- Instance cycle landing on ch4 while ch3 is selected: not reproduced in code; Frank to recheck on v0.9.9.
- CS FaderLevel fan-out in main.cpp writes members without `writeNoted_`.
- StoerPC still runs a debug DLL; ReaPack update replaces it.
- Tag CI: macos-arm64 was cancelled before it got a runner; arm64 is built and notarised locally.
