# Session 2026-12-09: plug-in maps by ID, v0.9.8 "Can I See Some ID, McLovin?"

## Trigger
Forum #643 (dna598): FX Learn on Waves SSL EV2 → "Save refused: a match collides with a built-in plug-in map".
Cause: maps matched plug-ins by name substring; `save()` refused the whole catalog when any map overlapped a built-in.

## Built
- Plug-in key from REAPER per instance (`pluginKeyFrom` / `fxPluginKey`): VST3 class id, AU au_ids, CLAP/JS fx_ident.
  Formats read live on the Mac Studio (diagnostic build, removed again).
- Built-in maps carry VST3 keys only. SSL AUs number their parameters differently (Frank saw wrong mappings on the AU 4K E).
- Learned maps carry `plugin_key`; older maps go to ONE plug-in on first sight (captured factory name > exact name > substring), never copied.
- All name-based lookup APIs removed; UF8/UC1/UF1/HUD/FX Learn/favourites/parameter groups/exchange/panel Lua by key.
- Save never refuses. FX Learn and Learn-HUD show an instance's rename (mr.cello #638 point 1).
- Exchange server: `plugins.plugin_key`, deployed (backup `20261209T140137Z` first).
- Tests: `test_plugin_key` (ctest), `server/test/plugin-key.test.js`.

## Release
v0.9.8 tagged on `b25159eb`. First Linux CI red: the new test included `<random>` after SWELL's min/max macros (fixed `8b0755f4`).
GitHub release with 16 assets, ReaPack index 0.9.8, reasixty.com redeployed (manual v0.9.8).

## Open
- `fx_ident` never observed on Windows, VST2, LV2 (rule: text after the last `<`).
- Crash with UC1 when deleting many tracks (forum #642): not investigated yet, waiting for dna598's answers.
- Forum replies to dna598 / mr.cello not posted by me.
