# ORC settings in groups (plan, Frank 04.12.2026)

ORC drives the SSL surfaces for TotalMix, the DAW bridge, Hue, DynaMount and OBS.
The settings window was laid out for TotalMix alone; this plan sorts it into groups.

## Decided (Frank 04.12.2026)

- **Groups in the sidebar, no fold-out submenus.** A heading per group, its pages below,
  every page one click away.
- **Without RME the RME group hides:** with "Talk to TotalMix" off only its connection
  page stays, so it can be switched on again.

## Layout

```text
ORC
  General       open at login, sleep, profiles, USB driver
  Surfaces      use the UF1 / UF8 / UC1, V-Pot speed, brightness
RME TotalMix
  Connection    host, ports, status (today the top of General)
  UF1           jog, pot targets, transport, banks
  UF8           Main on change, SEND/PLUG-IN, keys
  UC1           what TotalMix does on the UC1
  Soft Keys     the TotalMix banks
  Colours
  MoreMe
DAW
  Bridge        the three slots (today: the DAW page)
  Keys          the keys per profile (bridge plan, step C)
Studio
  Hue, DynaMount, OBS   (today: UF8 Modes)
```

## What follows from it

- The UF1 and UF8 pages split: device settings to Surfaces, TotalMix settings to the
  RME group. Every field keeps its rme.json key; only where it is shown moves.
- The DAW keys (bridge plan step C) get their own page under DAW, not a mode of Soft Keys.
- The ORC manual (orc/manual/template.html) and tools/orc_manual.py follow the new page
  names; the page names exist in every language of the window.

## Open

- Order against the bridge's step C (the DAW Keys page lives in the new layout).
- Wording of the group headings in the other languages.
