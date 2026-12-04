# Session 2026-12-04: eight user jog modes, ORC DAW bridge stages 1 and 2

## Built

- `7cd95b5a`: the UF8 fader comment in `main.cpp` said 16 bit. It is 14 bit, 7 per byte (`docs/protocol-notes.md`).
- `1ecc090d`: **eight user jog modes** instead of four. `User5` to `User8` were appended everywhere the first four
  were listed: the enum, the five nav-cross blocks, the turn ids, the builtins `jog_mode_user5..8`, the REAPER
  actions, the panel table `kJog`, the Settings labels and the manual. Ids are stored by name, and the stored ring
  order loads (`EncoderRing::loadSeq` appends new modes). The new slots start hidden.
- `96acf4e7`: **ORC, the UF8's modes become faces** (DAW bridge, stage 1, no change in behaviour).
  - `orc/Uf8Faces.h/.cpp`: TotalMix, Hue and DynaMount, each one `Uf8Face`.
  - `Uf8Surface` keeps the shared parts and asks one face per pass.
  - `ORC_TRACE` now also writes the UF8's frames (`reaper_uf8_frames.log`).
  - Test: `test_uf8_faces`.
- `6d2625bd`: **ORC DAW bridge, stage 2.**
  - `orc/DawBridge.*`: three DAW slots, the model, the line-based JSON protocol, and one owner per field.
  - `orc/DawServer.*`: loopback TCP with `poll()`. `rme.json` `"daw"`: off by default, port 49910.
  - **The UF8 shows the active slot.**
    - Ground state: the DAW while one is connected, TotalMix otherwise.
    - SHIFT + LAYER 1 steps to the next slot.
    - The builtins `daw_slot_1..3` and `daw_slot_cycle` do the same from any key (category "DAW").
  - A **DAW** page in ORC's settings window.
  - `tools/daw_sim`: a fake DAW to try it against a running ORC.
  - `src/Uf8Sim.h`: the UF8 in software, from m3lotunes' fork (branch `mcu-layer`).
  - Test: `test_daw_bridge` covers slots, owners, the socket, and the face painted into `Uf8Sim`.

## Checked

- ctest 54/54.
- `check_builtin_docs`, `orc_manual --check`, `check_no_select` and `check_about_sections` all pass.
- The settings page script passes `node --check`. The DAW page was rendered with `orc_settings_demo` and looked at.
- The dylib is installed on the Mac Studio. ORC was not started here, because it would take the UF1, the UF8 and
  TotalMix.

## Open

- **DAW face:** soft keys (MCU keys or a client's actions) and plug-in parameters and sends on the V-Pots come with
  stage 3 (MCU). Until then the soft keys are dark in DAW mode and the V-Pots drive pan.
- **ORC:** gets the poll() fix from 30.11 and all of the above with its next build.

## Later the same day: the UC1 in ORC (bridge plan block U-1 and U-2)

- `5dcba839`: ORC opens the UC1 and drives the selected TotalMix channel with it, using the table Frank approved
  (`orc/Uc1Rme.h`).
  - It goes to REAPER with the other surfaces at handover, and sleeps and dims with them.
  - "Use the UC1" setting, a menu-bar line, and the UC1 in the Windows WinUSB list.
  - Rea-Sixty now waits for ORC's receipt before it opens the UC1.
- Fixes and additions from Frank's tests:
  - `5bbe571a`: lamps and rings light, SOLO works (effective submix, Cue on outputs), band 1 moved to LMF.
  - `33cf2651`: winsock2.h for the Windows build.
  - `0ce36b50`: the Output pot is the channel's fader.
  - `fb983e44`: the channel's level on both I/O meters.
  - `8806f3ae`: the colour bar names the submix.
  - `0fecfaa1`: the second encoder's push toggles TotalMix' window.
  - `b3311e88`: FINE + CHANNEL steps the submix.
- Shared with Rea-Sixty instead of copied. Rea-Sixty sends byte for byte what it sent before, pinned in
  `test_uc1_rme`.
  - `src/Uc1Leds.h`: key lamps, rings, I/O meters.
  - `uc1::formatReadout` and `uc1::stepDetents` in `UC1Protocol.h`.
  - `surfsleep::uc1Frames`.
- `orc_manual.py` read the UF8 key ids only from `Uf8Surface.cpp`. After stage 1 moved them to `Uf8Faces.h`,
  20 keys were no longer checked. It now reads both files.
- Open:
  - EQ IN misses presses now and then. The code shows no cause; Frank is to check whether it does the same in
    REAPER.
  - At 15:23 the UC1 left the bus after an OUT timeout and needed a power cycle. A suspect, not proven: the first
    paint burst.
  - The interop-rationale draft is still uncommitted.
