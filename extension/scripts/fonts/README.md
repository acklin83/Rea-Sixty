# Archivo for the companion scripts

`Archivo-Regular.ttf` (weight 400) and `Archivo-SemiBold.ttf` (weight 600) are
static instances of `extension/webui/archivo.woff2` (the variable font the web
settings window uses, Latin subset, 302 glyphs), made with fontTools:

    instancer.instantiateVariableFont(TTFont("archivo.woff2"), {"wght": 400, "wdth": 100})

ReaImGui reads TrueType, not WOFF2, hence the two files. The subset has no
arrows, triangles or bullets: a script that draws such a sign keeps another
font for it.

Licence: SIL Open Font License 1.1, see `OFL-Archivo.txt`.
