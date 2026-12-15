# Session 2026-12-15: ORC DAW bridge, Windows MIDI, HUI, UF1, daw_check

Frank: ORC 2.0 comes out once the DAW bridge is done, with all four open parts (Windows MIDI ports, HUI,
the UF1 as a DAW surface, a checker for foreign clients). Before that, a draft for the fork authors
(`.local-docs/fork-authors-message.md`, Frank sends it) and a dev build of ORC 2.0 in /Applications for his
device test (extensions and bridge on, `extension/build-orc2`).

## Built

- `2f5faa8c` The protocol page no longer promised MIDI ports on Windows.
- `a07fd517` **Windows MIDI ports**: one Windows MIDI Services virtual device per DAW slot, named like the
  Mac port ("ORC DAW 1"), Windows 11 25H2 and later. `orc/DawUmp.h` turns MIDI 1.0 bytes into UMP and back
  (`test_daw_ump`). Microsoft's `Windows.Devices.Midi2` 0.99.107-preview.15 and C++/WinRT 3.0.260520.1,
  pinned by checksum; the DLL and .pri beside ORC.exe, in the installer with `ORC_DAW_BRIDGE`; notices.
- `34d65f2f` `daw_midi_probe` (measurement M11), its own CI artifact.
- `95a4d4c7` ORC never hangs on a stuck MIDI service: 8 s to open, 3 s to close, then it gives up and says
  why on the DAW page.
- `5862bc28` **HUI**: `src/HuiLayer.h` from theageman's description (2010), checked against Cakewalk's SDK
  (MIT); `orc/DawHui` as McuClient is for MCU; `orc/DawClient.h`, the ports pick by dialect.
- `cda6801f` **Profiles carry their dialect** (Frank: chosen with the profile). Pro Tools and HUI profiles
  from SSL's UF8 guide p. 26-37; keys SSL names without a HUI address stay empty (Frank).
- `f6d51b48` **The DAW on the UF1**: `ext::Uf1Source`, `orc/DawUf1`, laid out as Rea-Sixty's UF1 DAW view;
  without TotalMix it shows by itself, with TotalMix through a `daw_slot_*` key on the UF1 or "Show on UF1".
- `9035a742` **daw_check**: runs the bridge's own server and model, FAIL/WARN per check, protocol page
  section 9; its test runs daw_sim against it.
- `640d1be2` test_ext_moved waited for a server-side counter (a slow runner read it too early).

## Found

- The StoerPC (Windows 11 25H2, build 26200.8875, last update KB5101650 of 17.07.2026) has Microsoft's
  virtual-device fault (microsoft/MIDI #1047, #1236, #1348): taking a virtual device down hangs, then the
  MIDI service answers nobody. The probe made the device ("MIDI ports open: ORC DAW 1") before it hung.
  Frank runs Windows Update there; then the probe again.
- Pro Tools 26.4.1 is on the Mac Studio, so HUI can be tried with Pro Tools on the Mac.

## Open

- Device tests by Frank: the ORC 2.0 dev build (extensions), Logic over MCU, Pro Tools over HUI, the UF1 in
  DAW mode; the StoerPC after Windows Update.
- Then ORC 2.0 (extensions plan, section 18): release switches, index repo public, docs, release. The dead
  C++ code of Hue, DynaMount and OBS leaves ORC after Frank's test.

## Evening: Windows MIDI teardown, the stalling meters

- `ae3c18c7` Windows: a MIDI port is never taken down while ORC runs (Microsoft's teardown hang is still
  there after Windows Update, its fix sits behind a gate rolled out machine by machine). Two probe runs in a
  row on the StoerPC: ending the process leaves the MIDI service running.
- Frank: meters on UF8, UF1 and UC1 stopped for about 1.5 s every 3 s in TotalMix mode. Measured with five
  test builds: TotalMix sends a remote no level meters while it answers that remote's /sendall, and ORC asked
  one every 3 s since 3a902ac5 (to learn which channels the layout hides; TotalMix says nothing when one is
  hidden). `3fd0221f`: the rounds run on MoreMe's remote (7003/7004), which now always runs, and hand their
  names to the surfaces' link. Frank: meters run through. Rea-Sixty asks the same way, left for now.
- `c62c2b2d` A channel shown again in TotalMix came back only with a name, and TotalMix sends only its colour:
  named in the second remote's round, it is back at once, and the surfaces' link asks one round for its values.
- `c96f1c47` Rea-Sixty's TotalMix mode stalled the same way. ORC writes each round's names to
  `rme-rounds.json`; Rea-Sixty reads it once a second and asks no rounds itself while it is fresh. Frank: the
  meters run through in REAPER too. Reaches customers with the next Rea-Sixty and ORC releases together.
- `ba19148c` Section 10 of the bridge page: Mackie Control and HUI. Issue acklin83/Rea-Sixty#14 tells the fork
  authors (Frank posted it).
- CI green for `c96f1c47` on every system.
