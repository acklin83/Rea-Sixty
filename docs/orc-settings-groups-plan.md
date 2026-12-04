# ORC settings in groups (plan, Frank 04.12.2026)

ORC drives the SSL surfaces for TotalMix, the DAW bridge, Hue, DynaMount and OBS.
The settings window was laid out for TotalMix alone; this plan sorts it into groups.

## Decided (Frank 04.12.2026)

- **Groups in the sidebar, no fold-out submenus.** A heading per group, its pages below,
  every page one click away.
- **Without RME the RME group hides:** with "Talk to TotalMix" off only its connection
  page stays, so it can be switched on again.

## Layout (built 04.12.2026)

```text
ORC
  General       open at login, profiles
  Surfaces      use the UF1 / UF8 / UC1, sleep, USB driver (Windows)
  Keys          UF1 transport keys, UF8 keys (QUICK, NAV ... AUTO)
RME TotalMix
  Connection    host, ports, status (was the top of General)
  UF1           jog, pot step, V-Pot speed, pot banks
  UF8           Main on change, V-Pot speed, SEND/PLUG-IN
  Soft Keys     the TotalMix banks
  Colours
  MoreMe
DAW             (only in a build with ORC_DAW_BRIDGE)
  Bridge        the three slots
Studio
  Hue · DynaMount · OBS   (was UF8 Modes; Import from REAPER on each)
```

Changed against the first draft while building:
- Keys is its own page under ORC: its actions are not only TotalMix (sleep, brightness, media keys).
- V-Pot speed stays with TotalMix: it scales only TotalMix's pots (Uf8Faces.cpp TotalMixFace, RmeInput.cpp).
- No RME UC1 page: the UC1 has nothing to set for TotalMix yet; Use the UC1 is on Surfaces.
- The settings window has no translations (the languages are MoreMe's), so nothing to translate.
- Page ids kept where they were (general, uf1, uf8, soft, colours, moreme, daw); 'moreme' is opened by
  name from the menu (OrcApp.mm).
- Manual: settings chapter and every link to a page follow; the two screenshots of the window renewed
  from the demo built without the bridge.

## Open

- The bridge's step C adds "DAW > Keys" (the keys per profile).
