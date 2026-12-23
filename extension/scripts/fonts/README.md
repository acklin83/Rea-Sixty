# Archivo for the companion scripts

`Archivo-Regular.ttf` (weight 400) and `Archivo-SemiBold.ttf` (weight 600) are
static instances of `extension/webui/archivo.woff2` (the variable font the web
settings window uses, Latin subset, 302 glyphs), made with fontTools:

    instancer.instantiateVariableFont(TTFont("archivo.woff2"), {"wght": 400, "wdth": 100})

ReaImGui reads TrueType, not WOFF2, hence the two files. The subset has no
arrows or triangles (230 characters: Latin, the dashes, the bullet, the
ellipsis): a script that draws another sign keeps another font for it.

How they reach the screen:

- `extension/CMakeLists.txt` embeds the two files and the licence into the
  extension (target `reasixty_companion_fonts_gen`, like the scripts).
- The extension writes them to `<ResourcePath>/Scripts/rea-sixty/fonts/` when
  it loads and before it starts one of the two scripts
  (`reasixty_deployCompanionFonts` in `src/main.cpp`).
- `rea_sixty_focused_panel_imgui.lua` and `rea_sixty_mode_banner.lua` load them
  from there with `ImGui_CreateFontFromFile`. A font from a file gets no
  stand-in for a character it lacks, so both scripts read the file's character
  map and draw every other character in `'sans-serif'`; without the files they
  draw everything in `'sans-serif'`.
- `extension/tests/companion_scripts_test.lua` (ctest `companion_scripts`) runs
  both scripts against a stand-in for ReaImGui and checks exactly that.

Licence: SIL Open Font License 1.1, see `OFL-Archivo.txt`.
