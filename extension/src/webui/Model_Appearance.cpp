// The Appearance pane of the web settings window. Control for control the ImGui
// pane (SettingsScreen::drawAppearance), in its order and with its conditions.
//
// ⇨ Two themes, Dark and Light (Frank 23. and 24.12.2026). The ImGui window's
// third, Vanilla (stored as 0), loads as Dark: main.cpp, where "theme" is read.
#include "Accent.h"
#include "WebUiForm.h"

#include "reaper_plugin.h"
#include "reaper_plugin_functions.h"

#include <cstdlib>

bool        reasixty_insertMarkers();
void        reasixty_setInsertMarkers(bool on);
bool        reasixty_focusedPanel();
void        reasixty_setFocusedPanel(bool on);
bool        reasixty_focusedPanelRunning();
bool        reasixty_modeBanner();
void        reasixty_setModeBanner(bool on);
bool        reasixty_modeBannerRunning();
bool        reasixty_uf8BankNameBanner();
void        reasixty_setUf8BankNameBanner(bool on);
bool        reasixty_uf8BankNameShift();
void        reasixty_setUf8BankNameShift(bool on);
bool        reasixty_insertsOverlayRunning();
int         reasixty_overlayCsColor();
void        reasixty_setOverlayCsColor(int rgb);
int         reasixty_overlayBcColor();
void        reasixty_setOverlayBcColor(int rgb);
int         reasixty_overlaySelColor();
void        reasixty_setOverlaySelColor(int rgb);
double      reasixty_overlayFillAlpha();
void        reasixty_setOverlayFillAlpha(double a);
double      reasixty_overlayLineAlpha();
void        reasixty_setOverlayLineAlpha(double a);
int         reasixty_overlayRowHeight();
void        reasixty_setOverlayRowHeight(int px);
int         reasixty_overlayTopPad();
void        reasixty_setOverlayTopPad(int px);
bool        reasixty_selFollowsColor();
void        reasixty_setSelFollowsColor(bool follow);
bool        reasixty_routingNameInColourBar();
void        reasixty_setRoutingNameInColourBar(bool on);
int         reasixty_trackNameMode();
void        reasixty_setTrackNameMode(int mode);
int         reasixty_theme();
void        reasixty_setTheme(int t);
int         reasixty_accent();          // 0xRRGGBB, -1 = the yellow
void        reasixty_setAccent(int rgb);
int         reasixty_fontScale();
void        reasixty_setFontScale(int s);
int         reasixty_uiSpelling();
void        reasixty_setUiSpelling(int v);
const char* reasixty_sp(const char* uk, const char* us);

namespace uf8::webui {

namespace {

void describe(Form& f)
{
    f.section("On-screen");
    const bool insMark = reasixty_insertMarkers();
    f.toggle("ins", "Show MCP Inserts overlay", insMark, [](bool v) { reasixty_setInsertMarkers(v); });
    const bool fpanel = reasixty_focusedPanel();
    f.toggle("fpanel", "Show focused-track panel", fpanel, [](bool v) { reasixty_setFocusedPanel(v); });
    if (fpanel)
        f.note(reasixty_focusedPanelRunning() ? "  Panel companion running" : "  Panel companion starting\xE2\x80\xA6");
    const bool mbanner = reasixty_modeBanner();
    f.toggle("mbanner", "Show mode-change banner", mbanner, [](bool v) { reasixty_setModeBanner(v); });
    if (mbanner) {
        f.note(reasixty_modeBannerRunning() ? "  Banner companion running" : "  Banner companion starting\xE2\x80\xA6");
        f.toggle("ubn", "Show UF8 soft-key bank names", reasixty_uf8BankNameBanner(),
                 [](bool v) { reasixty_setUf8BankNameBanner(v); },
                 "Flash the bank's name when the UF8 switches soft-key bank.\n"
                 "Name the banks in Bindings, on the bank you want to name.",
                 1);
        f.toggle("ubs", "Bank names follow Shift", reasixty_uf8BankNameShift(),
                 [](bool v) { reasixty_setUf8BankNameShift(v); },
                 "Holding Shift announces that bank's Shift set. Off keeps the\n"
                 "Plain name however long you hold.\n"
                 "Banner only: the panel's bank menu always shows the set you are in.",
                 1);
    }
    if (insMark) f.note(reasixty_insertsOverlayRunning() ? "Companion running" : "Companion starting\xE2\x80\xA6");

    // CS / BC colours: shared by the MCP overlay and the frameless panel.
    if (insMark || fpanel) {
        f.color("cscol", reasixty_sp("CS colour", "CS color"), reasixty_overlayCsColor(),
                [](int v) { reasixty_setOverlayCsColor(v); });
        f.color("bccol", reasixty_sp("BC colour", "BC color"), reasixty_overlayBcColor(),
                [](int v) { reasixty_setOverlayBcColor(v); });
        if (insMark)
            f.color("selcol", reasixty_sp("Selected FX colour", "Selected FX color"), reasixty_overlaySelColor(),
                    [](int v) { reasixty_setOverlaySelColor(v); });
    }
    // Fill / border opacity and row geometry apply to the MCP overlay only.
    if (insMark) {
        f.slider("fill", "Fill opacity", reasixty_overlayFillAlpha(), 0.0, 1.0, 2,
                 [](double v) { reasixty_setOverlayFillAlpha(v); });
        f.slider("line", "Border opacity", reasixty_overlayLineAlpha(), 0.0, 1.0, 2,
                 [](double v) { reasixty_setOverlayLineAlpha(v); });
        f.slider("rowh", "Inserts row height", reasixty_overlayRowHeight(), 8, 48, 0,
                 [](double v) { reasixty_setOverlayRowHeight(static_cast<int>(v)); });
        f.slider("toppad", "Inserts top offset", reasixty_overlayTopPad(), -20, 40, 0,
                 [](double v) { reasixty_setOverlayTopPad(static_cast<int>(v)); });
    }

    f.section("Surface display");
    f.toggle("selfollow", reasixty_sp("SEL LED follows REAPER track colour", "SEL LED follows REAPER track color"),
             reasixty_selFollowsColor(), [](bool v) { reasixty_setSelFollowsColor(v); });
    f.toggle("routename",
             reasixty_sp("Colour bar names the send / receive source track",
                         "Color bar names the send / receive source track"),
             reasixty_routingNameInColourBar(), [](bool v) { reasixty_setRoutingNameInColourBar(v); });
    {
        int mode = reasixty_trackNameMode();
        if (mode < 0 || mode > 1) mode = 0;
        f.combo("namemode", "Long track-name handling", mode, {{"Truncate"}, {"Smart abbreviate"}},
                [](int v) { reasixty_setTrackNameMode(v); });
    }

    f.section("Theme");
    f.radio("theme", "", reasixty_theme() == 2 ? 1 : 0, {"Dark", "Light"}, [](int v) { reasixty_setTheme(v == 1 ? 2 : 1); });
    // The accent of the settings window and the Learn-HUD (Frank 25.12.2026).
    const int accent = reasixty_accent();
    f.color("accent", reasixty_sp("Accent colour", "Accent color"), accent < 0 ? kAccentDefault : accent,
            [](int v) { reasixty_setAccent(v == kAccentDefault ? -1 : v); });
    if (accent >= 0) f.button("accentreset", "Reset", [] { reasixty_setAccent(-1); }, /*same*/ true);

    f.section("Font Size");
    f.radio("font", "", reasixty_fontScale(), {"Small", "Normal", "Large"}, [](int v) { reasixty_setFontScale(v); });

    f.section("Spelling");
    f.radio("spelling", "", reasixty_uiSpelling(), {"British (Colour, Grey)", "American (Color, Gray)"},
            [](int v) { reasixty_setUiSpelling(v); });

    f.section("Settings window");
    bool reopenLast = false;
    if (GetExtState) {
        if (const char* v = GetExtState("rea_sixty", "settings_reopen_last_tab"); v && *v) reopenLast = atoi(v) != 0;
    }
    f.toggle("reopen", "Reopen on last tab viewed", reopenLast, [](bool v) {
        if (SetExtState) SetExtState("rea_sixty", "settings_reopen_last_tab", v ? "1" : "0", /*persist*/ true);
    });
}

} // namespace

UF8_WEBUI_FORM_MODEL(kAppearanceModel, "appearance", describe)

} // namespace uf8::webui
