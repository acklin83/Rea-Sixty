# Session 2026-12-14: forum list (28 points, mostly UF1)

Frank went through every point and decided each one. Built: 16. Left as they are: 2, 4, 6, 9, 10, 12, 14, 16, 17, 21, 25, 27.

## Built

| # | What | Commit |
|---|---|---|
| docs | FLIP row in the UF1 chapter (described the removed "last pot onto the fader"), long SEL is quiet in REC | `c2d464ea` |
| 5 | In-app manual: a contents click scrolls to the block's top, not the separator under the heading | `841677fb` |
| 19 | UF1 label caches keyed on the FX GUID; a strip-type change on the latch track re-latches the layout | `7d3e7951` |
| 28 | No placeholders on the soft-keys of a track with no plug-in (one writer: the soft-key block) | `f3e73f17` |
| 20 | Modes sub-tab restore target follows clicks (same fix as the Bindings device tab) | `a09232fe` |
| 24 | Page counter written as text, "10/16" instead of a clamped 9; test in test_orc_paint | `26765de0` |
| 1 | Mapped parameters in the FX Learn list are dim but draggable, every surface | `be8bf1dc` |
| 18 | Shift = Fine on the Plugin-view pots with "Shift activates Fine mode"; FINE CTRL shows it | `b743cf6e` |
| 11 | DAW view: Shift + turn pans, Shift + push centres; pan touch slots 9..12 for the DAW pots | `7ae1f2a7` |
| 26 | Confirm dialog for Clear whole key, Clear bank (UF8, UF1), Reset layer, Unbind all | `a84b7aac` |
| 8 | Sends view arrows: page groups without FLIP, pick the fader send with FLIP (`>` marks it) | `a7a9b98d` |
| 3 | Pre-receive (I_SENDMODE 8, REAPER 7.78+, not on hardware outputs) and a colour per send mode | `f7c112b8` |
| 15 | Builtin `track_polarity_toggle` with state | `4e42d191` |
| 13 | Builtin `ripple_cycle` (action 1155, level from `projripedit`), third state red on UF1 DAW soft-keys | `623b8945` |
| 13 | Step colours on FX Learn UF1 soft-key slots (`stepRgb`, up to 8), round-trip test | `84f7f994` |
| 22 | FX Learn: drag a mapped control onto another of its kind, swap or copy, dwell on page/bank/layer buttons | `82aa4612` |
| 23 | Bindings schematics: drag a key onto another of its family, swap or copy | `f195b15e` |
| build | `/bigobj` for reaper_uf8 (MSVC C1128 on main.cpp) | `04e861dc` |

## Decisions and facts worth keeping

- `I_SENDMODE = 8` is pre-receive since REAPER 7.78 (whatsnew 7.78, reascripthelp v7.86). The SDK in vendor/ predates it.
- Ripple: only "Options: Cycle ripple editing mode" = 1155 is confirmed (Frank's reaper-menu.ini). The three "Set ripple" ids are not. `projripedit` 1 = one track, 2 = all tracks is the usual reading, not checked against REAPER.
- UF8 has no transport keys, so its #23 families are the automation row and the SEND/PLUGIN grid.
- The FLIP fader in Sends view takes `ftr` (fader side), the pots `tr`; that follows the panel-halves rule and stays.

## Open

- #7 (send order from REAPER's mixer order): built in `13ca6457` after Frank's probe run on REAPER 7.86. From 7.77 `buildSendLayoutFromUiOrder_` reads the mixer list (index + 0x10000000; GetTrackSendInfo_Value accepts it too, measured) and matches each row to (category, index) by destination and settings; the old reconstruction is the fallback. The reconstruction was already right in the measured case; it fails with two sends to the same track carrying different slot hints. Receives measured afterwards (`250bae77`): a receive's I_SLOT_HINT is the row of the matching send in the source track's send list, so the receive view showed the receive from track 1 on page 3. Receives now follow API order without gaps, which is the routing window's order; the UF8 receive route uses the same layout.

## Release v0.10.0 "Swap Fiction"

- Tag `v0.10.0` on `e2c68890` (notes, README, manual version, codename in the same commit).
- Frank's check round after the build: drag in FX Learn only on the second press (UC1/UF8 pads armed on press), settings window closed on a click on a mapped parameter row (drag source after an ID-less item), ripple red missing on UF8 soft-keys. Fixed in `2c5d29cd` and `319d8274` before the tag. `projripedit` measured: 0 off, 1 one track, 2 all tracks.
- CI: macOS runners queued for over an hour; with Frank's OK five queued `main` Build runs were cancelled. The Intel job spent 34 min in Homebrew. macos-arm64 of the tag run was cancelled without a runner; arm64 built and notarised locally.
- GitHub release with 15 assets plus the Stream Deck plugin, ReaPack 0.10.0 live with all 12 sources, reasixty.com deployed (manual reads v0.10.0).

## 15.12.: v0.10.1 "The Good, the Bad and the Grouped"

- `3a7ff021` Selection Set Group slot takes several REAPER groups (Frank's FR).
- `d77c90b5` UC1 EQ/Dyn knob inserts CS Favourite 1 on a track without a channel strip (setting, off by default).
- `4373b9ac` Crash fix from the dna598 Windows dump: the UC1 I/O meter called `Track_GetPeakInfo` on a deleted focus track. `UC1Surface::dropDeletedFocus()` now runs every tick in every mode, `focusedTrack()` returns nullptr for a deleted track. dna598 has not confirmed yet; keep `dist/uc1-debug-88336f4b` and the dump until he does.
- Released: GitHub (15 assets + Stream Deck plugin), ReaPack (12 sources, all 200), reasixty.com manual v0.10.1.
