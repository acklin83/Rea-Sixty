# 2026-12-25: names and colours from the plug-in (UF8 Plug-in Mode)

Frank: show the TRAPS channel names and colours on the UF8, switchable. Decided: both repos, the user's own
label / colour wins, off by default, per map.

## What other plug-ins offer
- VST3 `ParameterInfo` and CLAP `clap_param_info` have a name, no colour (read on 2026-12-25). The host can be told
  that names changed (`kParamTitlesChanged`, `CLAP_PARAM_RESCAN_INFO`; JUCE does it in `updateParameterInfo`).
- So names can come from any plug-in, colours only by agreement.

## The agreement (`src/PluginStripInfo.h`, TRAPS `src/util/SurfaceInfo.h`)
A parameter named `Control Surface Info`; its text at value i / 255 describes parameter i: `<name> #RRGGBB`, else
nothing. A parameter belongs to its instance, so no FX GUID has to be matched. Both ends have a test on the same strings;
TRAPS' `SurfaceInfoText` asks the real plug-in through a VST3 host.

## In Rea-Sixty
- `UserPluginMap::usePluginNames`, key `usePluginNames`, written only when on (old files unchanged).
- `livePluginInfo_` asks twice a second; `uf8PmName_` is the name order: own label, map-wide name, channel name (strip
  cell only), live parameter name. `uf8PmStripInfo_` feeds the colour bar after the user's strip colour.
- A strip without a fader, blank until now, shows the channel name when its V-Pot or keys belong to one.
- Switch in FX Learn (UF8) and in the Learn-HUD; `hud_uf8_state` gained a field before the short name.

## Not tested
In REAPER and on the surface. Whether REAPER hands the text through unchanged is the one open assumption.

## v1.0 prepared (25.12., evening)

- Pictures rendered again on main (nine changed), release notes in `dist/RELEASE-NOTES-v1.0.0.md`,
  website branch `website-v1.0-prep` brought up to main. Nothing tagged, nothing deployed.
- The About card's ReaImGui line was checked and is right: the focused-track panel and the mode
  banner are the two scripts that still call it.
- The release notes do not name TRAPS (not on sale yet), the manual does.
- Left for the day of the tag, in this order: codename into `extension/version-names.tsv` and the
  title of the notes, the manual's two version strings, README (Status and feature list), tag,
  build, then `manual_shots.sh` again (About and Manual carry the version), merge main into
  `website-v1.0-prep`, `site-shots.sh`, build, merge into `website`, deploy.
