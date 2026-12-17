# Session 2026-12-17: ORC 2.0, everything open for authors, Linux, a way in for agents

Frank: "Ich möchte eigentlich nur, dass orc alle Möglichkeiten (soweit mit der daw möglich) offen lässt um den
devs die volle Freiheit zu geben." Then: "orc für Linux ist ein Muss. Rme kann bei Linux vorerst weg bleiben."
and a way in for agents. All of it before ORC 2.0. Plan: `.local-docs/orc-extensions-plan.md`, section 19.

## Done (main)

- `a0391761` `5bfe5d7a` `8d586f58` `fcd983d0`: what a face can show. UF8: unit cell, bipolar ring, L/R meters, both
  GR rows, SEL/SOLO/CUT colours, CHANNEL / V-POT / PAGE / BANK lamps in colour, strip keys pressed and let go.
  UF1: GR, L/R level, SEL colour, dB unit, centre mark, the header's other cells, the EQ screen (Layout 3, up to
  16 bands through `Uf1EqCurve`). UC1: bus needle, comp and gate ladders, dimmed rings, bypass swing, the params
  and list screens. `orc.modifiers()`.
- The UC1 GR ladders' bytes moved from Rea-Sixty's `UC1Surface` into `Uc1Leds.h`, one copy for both.
- `44314dec` `58acdd51` `edc667a9` `1ff606dd`: overlays on the UF8, UF1 and UC1, a cell at a time over TotalMix,
  the DAW or a face; one map per pass for picture and input. Their order on Extensions › Installed.
- `0572494e`: `orc.daw` (a `daw` permission) and the bridge's `"ev":"ext"` lines both ways.
- `fd968c90`: `orc.run`.
- `5e54238f` `702fb134`: `ext_sim` with a DAW in software and overlays everywhere; the Sticky Pot example.
- The bridge is plain data now: `DawBuiltins.cpp` holds the slot builtins.

## Decisions

- F4: DAW profile keys stay DAW commands only (Frank: "streichen"); the overlay covers the purpose.
- The agents' way in lives in `acklin83/ORC` (Frank), synced at the release by `extension/tools/orc-sync-public.sh`.
- Linux: settings in the browser, a tarball, tests on the StoerPC (Ubuntu).

## Open

- UF1 meter screens (Layout 4) for extensions: last before stage 7.
- Linux: the build and the tests in the container, the tarball, Frank's test on the StoerPC.
- Stage 7: tool assets (`orcext`, `ext_sim`) on the release, the sync into `acklin83/ORC`, `reasixty.com/llms.txt`.
