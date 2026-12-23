// Stand-ins for what the panes of the web settings window call in the extension,
// for tools/webui_demo.cpp and the pane tests. Each keeps its value in memory, so
// a setter's effect shows in the next state. Values start at the extension's
// defaults where a pane's look depends on them.
#define REAPERAPI_IMPLEMENT
#include "reaper_plugin.h"
#include "reaper_plugin_functions.h"

#include <cstring>
#include <map>
#include <string>
#include <vector>

// ── REAPER's ExtState, in memory ──
static std::map<std::string, std::string> g_ext;
static const char* demoGetExtState(const char* section, const char* key)
{
    static std::string out;
    out = g_ext[std::string(section) + "/" + key];
    return out.c_str();
}
static void demoSetExtState(const char* section, const char* key, const char* value, bool)
{
    g_ext[std::string(section) + "/" + key] = value ? value : "";
}
namespace {
struct InstallApi {
    InstallApi() { GetExtState = demoGetExtState; SetExtState = demoSetExtState; }
} g_installApi;
} // namespace

#define DEMO_BOOL(get, set, init) \
    static bool g_##get = init;   \
    bool reasixty_##get() { return g_##get; } \
    void reasixty_##set(bool v) { g_##get = v; }
#define DEMO_INT(get, set, init) \
    static int g_##get = init;   \
    int reasixty_##get() { return g_##get; } \
    void reasixty_##set(int v) { g_##get = v; }
#define DEMO_DOUBLE(get, set, init) \
    static double g_##get = init;   \
    double reasixty_##get() { return g_##get; } \
    void reasixty_##set(double v) { g_##get = v; }

// ── Appearance ──
DEMO_BOOL(insertMarkers, setInsertMarkers, true)
DEMO_BOOL(focusedPanel, setFocusedPanel, true)
DEMO_BOOL(modeBanner, setModeBanner, true)
DEMO_BOOL(uf8BankNameBanner, setUf8BankNameBanner, true)
DEMO_BOOL(uf8BankNameShift, setUf8BankNameShift, false)
bool reasixty_focusedPanelRunning() { return true; }
bool reasixty_modeBannerRunning() { return true; }
bool reasixty_insertsOverlayRunning() { return true; }
DEMO_INT(overlayCsColor, setOverlayCsColor, 0xFFFF00)
DEMO_INT(overlayBcColor, setOverlayBcColor, 0xFF0000)
DEMO_INT(overlaySelColor, setOverlaySelColor, 0x3060FF)
DEMO_DOUBLE(overlayFillAlpha, setOverlayFillAlpha, 0.0)
DEMO_DOUBLE(overlayLineAlpha, setOverlayLineAlpha, 0.9)
DEMO_INT(overlayRowHeight, setOverlayRowHeight, 17)
DEMO_INT(overlayTopPad, setOverlayTopPad, 1)
DEMO_BOOL(selFollowsColor, setSelFollowsColor, true)
DEMO_BOOL(routingNameInColourBar, setRoutingNameInColourBar, true)
DEMO_INT(trackNameMode, setTrackNameMode, 1)
DEMO_INT(theme, setTheme, 1)
DEMO_INT(fontScale, setFontScale, 1)
DEMO_INT(uiSpelling, setUiSpelling, 0)
const char* reasixty_sp(const char* uk, const char* us) { return g_uiSpelling == 1 ? us : uk; }

// ── About ──
DEMO_BOOL(consoleOutput, setConsoleOutput, false)
std::string reasixty_setupExportViaDialog(std::string*) { return "/tmp/rea-sixty-setup.rea60config"; }
bool reasixty_setupImportViaDialog(std::string*) { return true; }
bool reasixty_setupRestoreFactoryDefaults(std::string*) { return true; }
const char* reasixty_reaperVersion() { return "7.86/demo"; }
void reasixty_openUrl(const char*) {}
void reasixty_revealInFinder(const char*) {}
#if defined(_WIN32)
bool reasixty_installWinUsbDriver(std::string*) { return true; }
bool reasixty_uninstallWinUsbDriver(std::string*) { return true; }
int reasixty_winUsbJobState() { return 0; }
std::string reasixty_winUsbJobMessage() { return {}; }
void reasixty_winUsbJobClear() {}
std::string reasixty_winUsbDriverStatus() { return "UF8: not connected\nUC1: not connected\nUF1: not connected"; }
#endif
#if defined(__linux__)
bool reasixty_installLinuxUdevRule(std::string*) { return true; }
bool reasixty_uninstallLinuxUdevRule(std::string*) { return true; }
#endif

// ── The rail and its search (MixerWindow.cpp in the extension) ──
namespace uf8 {
static const char* const kRail[][2] = {
    {"Devices", "devices"}, {"Appearance", "appearance"}, {"Behaviour", "behaviour"}, {"Bindings", "bindings"},
    {"Modes", "modes"}, {"FX Learn", "fxlearn"}, {"Favourites", "favourites"}, {"Selection Sets", "selectionsets"},
    {"Sticky Pot", "stickypot"}, {"Parameter Groups", "parametergroups"}, {"Exchange", "exchange"},
    {"Manual", "manual"}, {"About", "about"},
};
void settingsRailForWeb(void (*row)(const char*, const char*, bool, void*), void* user)
{
    for (const auto& r : kRail) row(r[0], r[1], std::strcmp(r[1], "exchange") == 0, user);
}
void settingsSearchForWeb(const char* query, void (*hit)(const char*, const char*, const char*, const char*, void*), void* user)
{
    if (!query || !*query || std::strcmp(query, "zzz") == 0) return;
    hit("Versions", "About", "About \xE2\x80\xBA Versions", "about", user);
    hit("Theme", "Appearance", "Appearance \xE2\x80\xBA Theme", "appearance", user);
    hit("Sleep", "Devices", "Devices \xE2\x80\xBA Sleep", "devices", user);
}
} // namespace uf8
