// Stand-ins for what the panes of the web settings window call in the extension,
// for tools/webui_demo.cpp and the pane tests. Each keeps its value in memory, so
// a setter's effect shows in the next state. Values start at the extension's
// defaults where a pane's look depends on them.
#define REAPERAPI_IMPLEMENT
#include "reaper_plugin.h"
#include "reaper_plugin_functions.h"

#include "FavouriteNames.h"
#include "ExchangeTypes.h"
#include "ParameterGroups.h"
#include "webui/BindingsBackend.h"
#include "webui/ModesBackends.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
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
// Two tracks are selected (the Favourites pane assigns sets to them).
static const char* const kDemoSelected[] = {"Vox Lead", "Vox Dbl"};
static int         demoCountSelectedTracks(ReaProject*) { return 2; }
static MediaTrack* demoGetSelectedTrack(ReaProject*, int i)
{
    return (i >= 0 && i < 2) ? reinterpret_cast<MediaTrack*>(const_cast<char*>(kDemoSelected[i])) : nullptr;
}
static bool demoGetTrackName(MediaTrack* t, char* buf, int sz)
{
    snprintf(buf, static_cast<size_t>(sz), "%s", reinterpret_cast<const char*>(t));
    return true;
}
// A project without tracks and without named track groups.
static int         demoCountTracks(ReaProject*) { return 0; }
static MediaTrack* demoGetTrack(ReaProject*, int) { return nullptr; }
static bool        demoProjectInfoString(ReaProject*, const char* desc, char* value, bool isSet)
{
    if (isSet || !value) return false;
    // Two groups carry a name, so the list of a Selection Set shows both forms.
    if (std::strcmp(desc, "TRACK_GROUP_NAME:1") == 0) std::strcpy(value, "Drums");
    if (std::strcmp(desc, "TRACK_GROUP_NAME:3") == 0) std::strcpy(value, "Vocals");
    return true;
}
namespace {
struct InstallApi {
    InstallApi()
    {
        GetExtState = demoGetExtState;
        SetExtState = demoSetExtState;
        CountTracks = demoCountTracks;
        GetTrack    = demoGetTrack;
        GetSetProjectInfo_String = demoProjectInfoString;
        CountSelectedTracks = demoCountSelectedTracks;
        GetSelectedTrack    = demoGetSelectedTrack;
        GetTrackName        = demoGetTrackName;
    }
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

// ── Behaviour ──
bool reasixty_settingsShowsDevice(int) { return true; }
bool reasixty_rmeAvailable() { return true; }
DEMO_BOOL(tcpFollowsSelection, setTcpFollowsSelection, true)
DEMO_INT(visibilityFollow, setVisibilityFollow, 0)
DEMO_BOOL(pinnedSurvivesBanking, setPinnedSurvivesBanking, false)
DEMO_BOOL(vcaSpillShowHidden, setVcaSpillShowHidden, false)
DEMO_BOOL(touchSelectsChannel, setTouchSelectsChannel, false)
DEMO_BOOL(trackSelFollowsParam, setTrackSelFollowsParam, false)
DEMO_BOOL(selModeResetOnStart, setSelModeResetOnStart, true)
DEMO_BOOL(uc1ShowMasterAsTrack0, setUc1ShowMasterAsTrack0, false)
DEMO_BOOL(masterPinShift, setMasterPinShift, false)
DEMO_BOOL(hideOfflineFx, setHideOfflineFx, false)
DEMO_BOOL(wrapPluginCycle, setWrapPluginCycle, true)
DEMO_BOOL(stripFollowsFocusedFx, setStripFollowsFocusedFx, false)
DEMO_BOOL(pluginGuiFollowsInstance, setPluginGuiFollowsInstance, false)
DEMO_BOOL(uf1StripKeyWithGui, setUf1StripKeyWithGui, false)
DEMO_BOOL(uf1StripFollowsUf8, setUf1StripFollowsUf8, true)
DEMO_BOOL(cycleEngagesUf8, setCycleEngagesUf8, false)
DEMO_BOOL(pluginGuiPinPos, setPluginGuiPinPos, false)
DEMO_BOOL(pluginGuiPinCenter, setPluginGuiPinCenter, false)
static int g_pinX = -1, g_pinY = -1;
void reasixty_getPluginGuiPin(int* x, int* y) { *x = g_pinX; *y = g_pinY; }
bool reasixty_capturePluginGuiPin() { g_pinX = 120; g_pinY = 80; g_pluginGuiPinCenter = false; return true; }
DEMO_BOOL(fxChainPinPos, setFxChainPinPos, false)
DEMO_BOOL(fxChainPinCenter, setFxChainPinCenter, false)
static int g_chainX = -1, g_chainY = -1;
void reasixty_getFxChainPin(int* x, int* y) { *x = g_chainX; *y = g_chainY; }
bool reasixty_captureFxChainPin() { g_chainX = 300; g_chainY = 200; g_fxChainPinCenter = false; return true; }
DEMO_BOOL(paramSwitchesSoftKeyBank, setParamSwitchesSoftKeyBank, false)
static bool g_sbOn = false;
static int  g_sbL = 1, g_sbQ = 0, g_sbS = 0;
bool reasixty_startupBank(int* l, int* q, int* s) { *l = g_sbL; *q = g_sbQ; *s = g_sbS; return g_sbOn; }
void reasixty_setStartupBank(bool on, int l, int q, int s) { g_sbOn = on; if (on) { g_sbL = l; g_sbQ = q; g_sbS = s; } }
int reasixty_activeQuickFor(int) { return 2; }
int reasixty_activeSubBankFor(int) { return 0; }
static bool g_svOn = false;
static int  g_sv = 0;
bool reasixty_uf1StartupView(int* v) { *v = g_sv; return g_svOn; }
void reasixty_setUf1StartupView(bool on, int v) { g_svOn = on; g_sv = v; }
int reasixty_uf1StartupViewNow() { return 1; }
static bool g_ubOn = false;
static int  g_ub = 0;
bool reasixty_uf1StartupBank(int* b) { *b = g_ub; return g_ubOn; }
void reasixty_setUf1StartupBank(bool on, int b) { g_ubOn = on; g_ub = b; }
int reasixty_uf1SoftBank() { return 0; }
void reasixty_uf1BankDisplayName(int bank, int, char* out, int outSz) { snprintf(out, static_cast<size_t>(outSz), "SOFT %d", bank + 1); }
DEMO_BOOL(uf1BankNameFlash, setUf1BankNameFlash, true)
DEMO_BOOL(laneSkipComp, setLaneSkipComp, true)
DEMO_BOOL(laneBringsBank, setLaneBringsBank, true)
DEMO_BOOL(laneScrubPaint, setLaneScrubPaint, false)
DEMO_BOOL(lanePlayStroke, setLanePlayStroke, false)
DEMO_BOOL(laneSnapPaint, setLaneSnapPaint, false)
DEMO_DOUBLE(lanePlayAround, setLanePlayAround, 2.0)
DEMO_DOUBLE(laneLeadInMs, setLaneLeadInMs, 0.0)
DEMO_BOOL(altDragSnapBack, setAltDragSnapBack, true)
DEMO_BOOL(keyboardShiftModifier, setKeyboardShiftModifier, true)
DEMO_BOOL(keyboardCmdModifier, setKeyboardCmdModifier, true)
DEMO_BOOL(keyboardCtrlModifier, setKeyboardCtrlModifier, true)
namespace uf8 {
static bool g_pressPick = true;
bool reasixty_bindingsPressPick() { return g_pressPick; }
void reasixty_setBindingsPressPick(bool on) { g_pressPick = on; }
namespace bindings {
int getQuickLayer() { return 0; }
} // namespace bindings
} // namespace uf8

// ── Devices ──
// Two UF8s and a UC1 here, the UF1 known and unplugged: every line of the pane shows.
bool reasixty_uf8Connected() { return true; }
bool reasixty_uc1Connected() { return true; }
bool reasixty_uf1Connected() { return false; }
bool reasixty_uf8RightConnected() { return true; }
const char* reasixty_uf8Serial() { return "UF8-000001"; }
const char* reasixty_uf8RightSerial() { return "UF8-000002"; }
const char* reasixty_uc1Serial() { return "UC1-000001"; }
const char* reasixty_uf1Serial() { return ""; }
DEMO_BOOL(uf8SecondUnit, setUf8SecondUnit, true)
void reasixty_identifyUf8Unit(int) {}
void reasixty_swapUf8Units() {}
void reasixty_identifyUc1() {}
DEMO_BOOL(uf1TakeFromOrc, setUf1TakeFromOrc, true)
static int g_seenMask = 0b111;
int reasixty_devicesSeenMask() { return g_seenMask; }
DEMO_BOOL(showAbsentDeviceSettings, setShowAbsentDeviceSettings, false)
void reasixty_forgetAbsentDevices() { g_seenMask = 0b011; }
DEMO_INT(brightnessLevel, setBrightnessLevel, 4)
DEMO_INT(scribbleBrightnessLevel, setScribbleBrightnessLevel, 4)
DEMO_BOOL(sleepEnabled, setSleepEnabled, true)
DEMO_INT(sleepMinutes, setSleepMinutes, 15)
DEMO_BOOL(grAnyFx, setGrAnyFx, true)
DEMO_BOOL(grCombineUf8, setGrCombineUf8, false)
DEMO_BOOL(grCombineUc1, setGrCombineUc1, false)
DEMO_INT(uf1BcGrLeds, setUf1BcGrLeds, 8)
DEMO_INT(uf1BcGrSteps, setUf1BcGrSteps, 4)
static double g_meterFall[3] = {26.5, 26.5, 26.5};
double reasixty_meterFall(int id) { return (id >= 0 && id < 3) ? g_meterFall[id] : 0.0; }
void reasixty_setMeterFall(int id, double v) { if (id >= 0 && id < 3) g_meterFall[id] = v; }
void reasixty_copyMeter(int from, int to) { reasixty_setMeterFall(to, reasixty_meterFall(from)); }
DEMO_BOOL(shiftFineMode, setShiftFineMode, false)
DEMO_BOOL(jsfxGridFine, setJsfxGridFine, true)
DEMO_DOUBLE(knobSpeedUf8, setKnobSpeedUf8, 1.0)
DEMO_DOUBLE(fineFactorUf8, setFineFactorUf8, 0.25)
DEMO_DOUBLE(knobSpeedUc1, setKnobSpeedUc1, 1.0)
DEMO_DOUBLE(fineFactorUc1, setFineFactorUc1, 0.25)
DEMO_DOUBLE(knobSpeedUf1, setKnobSpeedUf1, 1.0)
DEMO_DOUBLE(fineFactorUf1, setFineFactorUf1, 0.25)
DEMO_DOUBLE(notchZone, setNotchZone, 0.02)
DEMO_DOUBLE(notchFineStep, setNotchFineStep, 0.5)
DEMO_DOUBLE(notchHold, setNotchHold, 0.01)
static const double kCalTicks[2][6] = {{0, 4, 8, 12, 16, 20}, {3, 6, 10, 14, 20, 0}};
static double g_cal[2][6] = {};
static int    g_calTest = -1;
int reasixty_uc1CalCount(int section) { return section == 0 ? 6 : 5; }
double reasixty_uc1CalTickDb(int section, int idx) { return kCalTicks[section][idx]; }
double reasixty_uc1CalGet(int section, int idx) { return g_cal[section][idx]; }
void reasixty_uc1CalSet(int section, int idx, double v) { g_cal[section][idx] = v; }
void reasixty_uc1CalResetSection(int section) { for (double& v : g_cal[section]) v = 0.0; }
int reasixty_uc1CalActiveTest() { return g_calTest; }
void reasixty_uc1SetCalActiveTest(int enc) { g_calTest = enc; }

// ── Selection Sets (slots 1..8) ──
// Slots 1 and 2 follow REAPER's groups, the rest are snapshots.
static bool             g_ssGlobal[9] = {};
static int              g_ssType[9]   = {0, 1, 1, 0, 0, 0, 0, 0, 0};
static std::string      g_ssName[9]   = {"", "Drums", "", "", "", "", "", "", ""};
static std::vector<int> g_ssGroups[9] = {{}, {1, 3}, {}, {}, {}, {}, {}, {}, {}};
static int              g_ssTracks[9] = {0, 0, 0, 4, 0, 0, 0, 0, 0};
static uint32_t         g_ssColour[8] = {0xFFFFFF, 0xFFFFFF, 0xFFFFFF, 0xFFFFFF, 0xFFFFFF, 0xFFFFFF, 0xFFFFFF, 0xFFFFFF};
int reasixty_selsetActive() { return 3; }
bool reasixty_selsetGlobal(int slot) { return g_ssGlobal[slot]; }
void reasixty_setSelsetGlobal(int slot, bool global) { g_ssGlobal[slot] = global; }
int reasixty_selsetType(int slot) { return g_ssType[slot]; }
void reasixty_setSelsetType(int slot, int type) { g_ssType[slot] = type; }
const char* reasixty_selsetName(int slot) { return g_ssName[slot].c_str(); }
void reasixty_setSelsetName(int slot, const char* name) { g_ssName[slot] = name ? name : ""; }
const std::vector<int>& reasixty_selsetGroups(int slot) { return g_ssGroups[slot]; }
void reasixty_setSelsetGroupOn(int slot, int group, bool on)
{
    std::vector<int>& g = g_ssGroups[slot];
    g.erase(std::remove(g.begin(), g.end(), group), g.end());
    if (on) g.push_back(group);
    std::sort(g.begin(), g.end());
}
int reasixty_selsetTrackCount(int slot) { return g_ssTracks[slot]; }
void reasixty_selsetSaveCurrent(int slot) { g_ssTracks[slot] = 2; }
void reasixty_selsetClear(int slot) { g_ssTracks[slot] = 0; }
uint32_t reasixty_selsetColour(int i) { return g_ssColour[i]; }
void reasixty_setSelsetColour(int i, uint32_t rgb) { g_ssColour[i] = rgb; }

// ── Sticky Pot ──
// Two pins: one with a second parameter, one without.
namespace {
struct DemoPin {
    std::string guid, track, fx, param, value, macro;
    double      ratio;
};
std::vector<DemoPin> g_pins = {
    {"{11111111-0000-0000-0000-000000000001}", "Vox Lead", "UADx 1176 Rev A", "Input", "24.0", "Output", -1.0},
    {"{11111111-0000-0000-0000-000000000002}", "Bass DI", "ReaComp", "Thresh", "-18.0 dB", "", 1.0},
};
std::string g_pinArmed;
DemoPin* demoPin(const char* guid)
{
    for (DemoPin& p : g_pins)
        if (guid && p.guid == guid) return &p;
    return nullptr;
}
} // namespace
int reasixty_stickyList(std::vector<std::string>& guids, std::vector<std::string>& trackNames,
                        std::vector<std::string>& fxNames, std::vector<std::string>& paramNames,
                        std::vector<std::string>& values, std::vector<std::string>& macroNames, std::vector<double>& ratios)
{
    for (const DemoPin& p : g_pins) {
        guids.push_back(p.guid);
        trackNames.push_back(p.track);
        fxNames.push_back(p.fx);
        paramNames.push_back(p.param);
        values.push_back(p.value);
        macroNames.push_back(p.macro);
        ratios.push_back(p.ratio);
    }
    return static_cast<int>(g_pins.size());
}
DEMO_BOOL(stickyActive, setStickyActive, true)
void reasixty_stickyClearByGuid(const char* guid)
{
    g_pins.erase(std::remove_if(g_pins.begin(), g_pins.end(), [&](const DemoPin& p) { return guid && p.guid == guid; }),
                 g_pins.end());
}
void reasixty_stickyClearMacroByGuid(const char* guid) { if (DemoPin* p = demoPin(guid)) p->macro.clear(); }
void reasixty_stickySetRatioByGuid(const char* guid, double ratio) { if (DemoPin* p = demoPin(guid)) p->ratio = ratio; }
void reasixty_stickyArmSecond(const char* guid) { g_pinArmed = guid ? guid : ""; }
bool reasixty_stickyArmedSecond(std::string& guidOut) { guidOut = g_pinArmed; return !g_pinArmed.empty(); }
bool reasixty_stickyArmedPairAny() { return false; }

// ── Parameter Groups ──
static uint32_t g_pgColour[8] = {0xFFFFFF, 0xFFFFFF, 0xFFFFFF, 0xFFFFFF, 0xFFFFFF, 0xFFFFFF, 0xFFFFFF, 0xFFFFFF};
uint32_t reasixty_paramGroupColour(int i) { return g_pgColour[i]; }
void reasixty_setParamGroupColour(int i, uint32_t rgb) { g_pgColour[i] = rgb; }
namespace uf8::param_groups {
State& state()
{
    static State st;
    return st;
}
uint8_t getMaskForTrack(MediaTrack*) { return 0; }
void addSelectedToGroup(int) {}
void removeSelectedFromAllGroups() {}
void clearGroupMembership(int) {}
void toggleGroupActive(int slot) { state().slots[static_cast<size_t>(slot)].active = !state().slots[static_cast<size_t>(slot)].active; }
void setGroupName(int slot, const char* name) { state().slots[static_cast<size_t>(slot)].name = name ? name : ""; }
bool multiSelectAsTempGroup() { return state().multiSelectAsTempGroup; }
void setMultiSelectAsTempGroup(bool on) { state().multiSelectAsTempGroup = on; }
} // namespace uf8::param_groups

// ── Favourites ──
DEMO_BOOL(csFavOwnSettings, setCsFavOwnSettings, false)
DEMO_BOOL(bcFavOwnSettings, setBcFavOwnSettings, true)
DEMO_BOOL(uc1AutoInsertCsFav, setUc1AutoInsertCsFav, false)
DEMO_BOOL(csCopyEq, setCsCopyEq, true)
DEMO_BOOL(csCopyDyn, setCsCopyDyn, true)
DEMO_BOOL(csCopyGate, setCsCopyGate, true)
DEMO_BOOL(csCopyFader, setCsCopyFader, true)
DEMO_BOOL(csFavRememberNonCopied, setCsFavRememberNonCopied, false)
DEMO_BOOL(favCopyMappedOnly, setFavCopyMappedOnly, false)
DEMO_BOOL(favMultiUnify, setFavMultiUnify, true)
DEMO_BOOL(favProjectBank, setFavProjectBank, false)
namespace {
struct DemoSet {
    std::string name;
    std::string slots[8];
};
// [0] Channel Strip, [1] Bus Compressor. The base bank, then the named sets.
std::string          g_favBase[2][8] = {{"VST3: SSL Native Channel Strip 2 (SSL)", "VST3: SSL 4K E (SSL)"}, {"VST3: SSL Native Bus Compressor 2 (SSL)"}};
std::vector<DemoSet> g_favSets[2]    = {{{"Drums", {"VST3: SSL 4K E (SSL)"}}}, {}};
std::map<std::string, std::string> g_trackSet[2];   // track name → set name
int g_favDangling = 1;
std::vector<DemoSet>& demoLib(bool cs) { return g_favSets[cs ? 0 : 1]; }
bool demoBase(bool cs, int slot, std::string& add, std::string& label)
{
    add = label = (slot >= 0 && slot < 8) ? g_favBase[cs ? 0 : 1][slot] : std::string();
    return !add.empty();
}
} // namespace
int reasixty_pruneDanglingFavourites(bool apply)
{
    const int n = g_favDangling;
    if (apply) g_favDangling = 0;
    return n;
}
bool baseCsFav(int slot, std::string& add, std::string& label) { return demoBase(true, slot, add, label); }
bool baseBcFav(int slot, std::string& add, std::string& label) { return demoBase(false, slot, add, label); }
void favSetCsFav(int slot, const char* add, const char*) { g_favBase[0][slot] = add ? add : ""; }
void favSetBcFav(int slot, const char* add, const char*) { g_favBase[1][slot] = add ? add : ""; }
int reasixty_favSetCount(bool cs) { return static_cast<int>(demoLib(cs).size()); }
bool reasixty_favSetName(bool cs, int idx, std::string& out)
{
    if (idx < 0 || idx >= reasixty_favSetCount(cs)) return false;
    out = demoLib(cs)[static_cast<size_t>(idx)].name;
    return true;
}
int reasixty_favSetCreate(bool cs, const char* name)
{
    demoLib(cs).push_back({name ? name : "", {}});
    return reasixty_favSetCount(cs) - 1;
}
void reasixty_favSetRename(bool cs, int idx, const char* name)
{
    if (idx >= 0 && idx < reasixty_favSetCount(cs)) demoLib(cs)[static_cast<size_t>(idx)].name = name ? name : "";
}
void reasixty_favSetDelete(bool cs, int idx)
{
    if (idx >= 0 && idx < reasixty_favSetCount(cs)) demoLib(cs).erase(demoLib(cs).begin() + idx);
}
int reasixty_favSetDuplicate(bool cs, int idx)
{
    if (idx < 0 || idx >= reasixty_favSetCount(cs)) return idx;
    DemoSet copy = demoLib(cs)[static_cast<size_t>(idx)];
    copy.name += " copy";
    demoLib(cs).push_back(copy);
    return reasixty_favSetCount(cs) - 1;
}
bool reasixty_favSetGet(bool cs, int setIdx, int slot, std::string& add, std::string& label)
{
    add.clear();
    label.clear();
    if (setIdx < 0 || setIdx >= reasixty_favSetCount(cs) || slot < 0 || slot >= 8) return false;
    add = label = demoLib(cs)[static_cast<size_t>(setIdx)].slots[slot];
    return !add.empty();
}
void reasixty_favSetSet(bool cs, int setIdx, int slot, const char* add, const char*)
{
    if (setIdx < 0 || setIdx >= reasixty_favSetCount(cs) || slot < 0 || slot >= 8) return;
    demoLib(cs)[static_cast<size_t>(setIdx)].slots[slot] = add ? add : "";
}
bool reasixty_trackAssignedSet(bool cs, MediaTrack* tr, std::string& setName)
{
    setName = g_trackSet[cs ? 0 : 1][reinterpret_cast<const char*>(tr)];
    return !setName.empty();
}
void reasixty_assignTrackSet(bool cs, MediaTrack* tr, const char* setName)
{
    g_trackSet[cs ? 0 : 1][reinterpret_cast<const char*>(tr)] = setName ? setName : "";
}
// What a favourite is called and what a slot can hold: a fixed handful here.
namespace uf8 {
struct FavouriteNames::Data {};
namespace {
const std::pair<const char*, const char*> kDemoCs[] = {
    {"VST3: SSL Native Channel Strip 2 (SSL)", "CS 2"}, {"VST3: SSL 4K E (SSL)", "4K E"}, {"VST3: SSL 4K B (SSL)", "4K B"},
    {"VST3: SSL 4K G (SSL)", "4K G"}, {"VST3: bx_console SSL 4000 G (Plugin Alliance)", "bx G"},
};
const std::pair<const char*, const char*> kDemoBc[] = {
    {"VST3: SSL Native Bus Compressor 2 (SSL)", "BC 2"}, {"VST3: SSL G3 MultiBusComp (SSL)", "G3"},
};
} // namespace
FavouriteNames::FavouriteNames() : d_(std::make_shared<Data>()) {}
std::string FavouriteNames::display(const std::string& add, const std::string& label) const
{
    for (const auto& e : kDemoCs)
        if (add == e.first) return e.second;
    for (const auto& e : kDemoBc)
        if (add == e.first) return e.second;
    return label.empty() ? add : label;
}
void FavouriteNames::pool(bool cs, Pool& out) const
{
    if (cs) for (const auto& e : kDemoCs) out.push_back({e.first, e.second});
    else    for (const auto& e : kDemoBc) out.push_back({e.first, e.second});
}
} // namespace uf8

// ── Modes ──
void reasixty_openUrl(const char*);
DEMO_BOOL(autoHideReadTrim, setAutoHideReadTrim, false)
DEMO_BOOL(autoFillFromRight, setAutoFillFromRight, false)
DEMO_INT(selsetAutoMode, setSelsetAutoMode, -1)
DEMO_INT(focusSetAutoMode, setFocusSetAutoMode, -1)
DEMO_INT(cycleControlMask, setCycleControlMask, 0x01)
DEMO_INT(cycleOpenMode, setCycleOpenMode, 0)
DEMO_BOOL(recRmeEnabled, setRecRmeEnabled, true)
// demo_totalreaper=1: as on a machine that has TotalReaper (the manual's pictures).
bool reasixty_totalReaperPresent()
{
    const char* v = demoGetExtState("rea_sixty", "demo_totalreaper");
    return v && *v == '1';
}
bool reasixty_openTotalReaperInReaPack() { return false; }
DEMO_BOOL(recVpotRotateGain, setRecVpotRotateGain, false)
DEMO_BOOL(recVpotShiftInputCh, setRecVpotShiftInputCh, false)
DEMO_INT(recVpotPush, setRecVpotPush, 0)
DEMO_INT(recCut, setRecCut, 0)
DEMO_INT(recSolo, setRecSolo, 0)
DEMO_BOOL(recUc1Enc2RotateGain, setRecUc1Enc2RotateGain, false)
DEMO_BOOL(recUc1Enc2ShiftInputCh, setRecUc1Enc2ShiftInputCh, false)
DEMO_INT(recUc1Enc2Push, setRecUc1Enc2Push, 1)
DEMO_INT(recUc1Cut, setRecUc1Cut, 2)
DEMO_INT(recUc1Solo, setRecUc1Solo, 0)
DEMO_INT(recUc1Polarity, setRecUc1Polarity, 3)
DEMO_BOOL(recUf1RotateGain, setRecUf1RotateGain, true)
DEMO_BOOL(recUf1ShiftInputCh, setRecUf1ShiftInputCh, true)
DEMO_INT(recUf1VpotPush, setRecUf1VpotPush, 1)
DEMO_INT(recUf1Cut, setRecUf1Cut, 2)
DEMO_INT(recUf1Solo, setRecUf1Solo, 3)
// Nav: some getters are C functions in the extension (the companion reads them).
#define DEMO_NAV_INT(get, set, init) \
    static int g_##get = init;       \
    extern "C" int reasixty_##get() { return g_##get; } \
    void reasixty_##set(int v) { g_##get = v; }
#define DEMO_NAV_FLAG(get, set, init) \
    static int g_##get = init;        \
    extern "C" int reasixty_##get() { return g_##get; } \
    void reasixty_##set(bool on) { g_##get = on ? 1 : 0; }
DEMO_INT(navUf8Mode, setNavUf8Mode, 0)
DEMO_INT(navUc1Mode, setNavUc1Mode, 0)
DEMO_NAV_INT(navUf1Mode, setNavUf1Mode, 3)
DEMO_NAV_FLAG(navUf8Show, setNavUf8Show, 1)
DEMO_NAV_FLAG(navUc1Show, setNavUc1Show, 1)
DEMO_NAV_FLAG(navUf1Show, setNavUf1Show, 1)
DEMO_NAV_FLAG(navUf8Takeover, setNavUf8Takeover, 0)
DEMO_NAV_FLAG(navUc1Takeover, setNavUc1Takeover, 1)
DEMO_NAV_FLAG(navUf1Takeover, setNavUf1Takeover, 0)
DEMO_INT(navLowerRow, setNavLowerRow, 0)
DEMO_INT(navColorBar, setNavColorBar, 0)
DEMO_NAV_INT(navUf8Push, setNavUf8Push, 0)
DEMO_NAV_INT(navUf8PushShift, setNavUf8PushShift, 2)
DEMO_NAV_INT(navUf8LongPress, setNavUf8LongPress, 3)
DEMO_NAV_INT(navUc1Push, setNavUc1Push, 0)
DEMO_NAV_INT(navUc1PushShift, setNavUc1PushShift, 2)
DEMO_NAV_INT(navUc1LongPress, setNavUc1LongPress, 3)
DEMO_NAV_INT(navUf1Push, setNavUf1Push, 0)
DEMO_NAV_INT(navUf1PushShift, setNavUf1PushShift, 2)
DEMO_NAV_INT(navUf1LongPress, setNavUf1LongPress, 3)
DEMO_INT(navRegionPress, setNavRegionPress, 2)
DEMO_BOOL(navAutoFollow, setNavAutoFollow, false)
DEMO_INT(nudgeUnit, setNudgeUnit, 2)
DEMO_DOUBLE(nudgeAmount, setNudgeAmount, 1.0)
namespace uf8 {
// One toggle sits on two keys, one on none: both forms of the line show.
std::string settingsBoundKeysText(const char* builtin)
{
    if (std::strcmp(builtin, "marker_overlay_toggle") == 0) return "Layer 1 SOFT KEY 3; Layer 2 NAV + Shift (long press)";
    return {};
}
} // namespace uf8

// ── Modes › OBS ──
std::string reasixty_orcModesDir() { return "/demo/orc/modes"; }
int reasixty_importModesFromOrc() { return 12; }
namespace uf8::webui::obs {
static View g_obs = {true, "127.0.0.1", 4455, "", 2, "connected, OBS 31.0", {"Wide", "Close", "Desk"}, "Close"};
View view() { return g_obs; }
void setEnabled(bool on) { g_obs.enabled = on; }
void setHost(const std::string& host) { g_obs.host = host; }
void setPort(int port) { g_obs.port = port; }
void setPassword(const std::string& password) { g_obs.password = password; }
void refreshScenes() {}
} // namespace uf8::webui::obs

// ── Modes › Dynamount ──
namespace uf8::webui {
std::vector<int> surfacePalette()
{
    return {0xFF2020, 0xFF8A1C, 0xF5F01A, 0x1FE01F, 0x20F0F0, 0x2030FF, 0x8A20FF, 0xFF20E0, 0xFF2080, 0xFFFFFF};
}
} // namespace uf8::webui
namespace uf8::webui::dyna {
static View demoView()
{
    View v;
    v.mounts.resize(8);
    v.presets.resize(8);
    v.mounts[0] = {true, "Kick In", "192.168.1.50", 0, "v2"};
    v.mounts[1] = {true, "OH L", "192.168.1.51", 5, "offline"};
    for (size_t i = 2; i < 8; ++i) v.mounts[i].status = "--";
    v.presets[0] = {"Rock", 2};
    return v;
}
static View g_dyna = demoView();
View view() { return g_dyna; }
void setFillRight(bool right) { g_dyna.fillRight = right; }
void setMount(int idx, bool enabled, const std::string& name, const std::string& ip, int color)
{
    Mount& m = g_dyna.mounts[static_cast<size_t>(idx)];
    m.enabled = enabled;
    m.name    = name;
    m.ip      = ip;
    m.color   = color;
    m.status  = enabled ? "offline" : "--";
}
void detect(int) {}
void home(int) {}
void setPresetName(int slot, const std::string& name) { g_dyna.presets[static_cast<size_t>(slot)].name = name; }
void recallPreset(int) {}
void storePreset(int slot) { g_dyna.presets[static_cast<size_t>(slot)].stands = 2; }
void clearPreset(int slot) { g_dyna.presets[static_cast<size_t>(slot)] = {}; }
} // namespace uf8::webui::dyna

// ── Modes › Hue ──
// A bridge with three lamps in two rooms and a zone, and four scenes.
namespace uf8::webui::hue {
static View demoHue()
{
    View v;
    v.link     = 2;
    v.status   = "Online, 3 lights, 4 scenes";
    v.bridgeId = "001788fffe123456";
    v.bridgeIp = "192.168.1.20";
    v.found    = {"192.168.1.20", "192.168.1.21"};
    v.targets  = {{"L:l1", "Studio > Spot links"}, {"L:l2", "Studio > Spot rechts"}, {"L:l3", "Lounge > Stehlampe"},
                  {"G:g1", "Room > Studio"}, {"G:g2", "Room > Lounge"}, {"G:g3", "Zone > Regie"}};
    v.groups   = {{"r1", "Studio"}, {"r2", "Lounge"}, {"r3", "Regie"}};
    v.scenes   = {{"s1", "Studio > Aufnahme"}, {"s2", "Studio > Mix"}, {"s3", "Lounge > Entspannen"}, {"s4", "Regie > Hell"}};
    v.slots.resize(8);
    v.slots[0] = {true, "Spot L", "L:l1", "Spot links", 1, 2, true, "on 80% 2700 K"};
    v.slots[1] = {true, "Studio", "G:g1", "Studio", 2, 5, false, "on 60%"};
    v.sceneSlots.resize(8);
    v.sceneSlots[0] = {"s1", "Studio > Aufnahme", "REC", 0xE02020};
    v.markers.prefix = "hue:";
    v.markers.cues   = {{"1.1.00", "hue:Aufnahme", "Studio > Aufnahme"}, {"17.1.00", "hue:Pause", ""}};
    return v;
}
static View g_hue = demoHue();
static std::string labelOf(const std::vector<Entry>& list, const std::string& key)
{
    for (const Entry& e : list)
        if (e.key == key) return e.label;
    return {};
}
View view() { return g_hue; }
void findBridge() {}
void pair() { g_hue.pairing = true; }
void cancelPairing() { g_hue.pairing = false; }
void refresh() {}
void forget() { g_hue.link = 0; g_hue.status.clear(); g_hue.bridgeId.clear(); g_hue.bridgeIp.clear(); }
void setBridgeIp(const std::string& ip) { g_hue.bridgeIp = ip; }
void setFillRight(bool right) { g_hue.fillRight = right; }
void setSlotEnabled(int i, bool on) { g_hue.slots[static_cast<size_t>(i)].enabled = on; }
void setSlotLabel(int i, const std::string& label) { g_hue.slots[static_cast<size_t>(i)].label = label; }
void setSlotTarget(int i, const std::string& key)
{
    Slot& s = g_hue.slots[static_cast<size_t>(i)];
    s.target     = key;
    s.targetName = labelOf(g_hue.targets, key);
    s.kind       = key.empty() ? 0 : (key[0] == 'G' ? 2 : 1);
}
void setSlotColour(int i, int colour) { g_hue.slots[static_cast<size_t>(i)].colour = colour; }
void setSlotRecLight(int i, bool on) { g_hue.slots[static_cast<size_t>(i)].recLight = on; }
void setControls(const Controls& c) { g_hue.controls = c; }
void setSceneSlotScene(int i, const std::string& id)
{
    SceneSlot& s = g_hue.sceneSlots[static_cast<size_t>(i)];
    if (id.empty()) { s = {}; return; }
    s.scene   = id;
    s.preview = labelOf(g_hue.scenes, id);
}
void setSceneSlotLabel(int i, const std::string& label) { g_hue.sceneSlots[static_cast<size_t>(i)].label = label; }
void setSceneSlotRgb(int i, int rgb) { g_hue.sceneSlots[static_cast<size_t>(i)].rgb = rgb; }
void setRecLight(const RecLight& r) { g_hue.rec = r; }
void toggleRecTest() {}
void setMarkers(bool enabled, const std::string& prefix, int durationMs)
{
    g_hue.markers.enabled    = enabled;
    g_hue.markers.prefix     = prefix;
    g_hue.markers.durationMs = durationMs;
}
} // namespace uf8::webui::hue

// ── Exchange ──
// A server that answers at once: six plug-ins, and for each the same two maps,
// one for the UC1 with sections and one for the UF8 with both fader banks.
namespace uf8::exchange {
namespace {
struct DemoExchange {
    Shown                  v;
    std::vector<PluginRow> plugins = {
        {"bx-console-ssl-4000-g", "bx_console SSL 4000 G", "Plugin Alliance", "uc1", 2, 59, 59},
        {"spl-iron", "SPL IRON", "Plugin Alliance", "uc1", 1, 18, 18},
        {"ssl-delta-control-16", "SSL Delta Control 16", "SSL", "uf8", 1, 100, 100},
        {"ssl-delta-control-mix-bus", "SSL Delta Control Mix Bus", "SSL", "uf8", 1, 64, 64},
        {"the-analog-molecule-deluxe", "The Analog Molecule Deluxe", "DocShadrach", "uc1", 1, 53, -1},
        {"uadx-1176-rev-a", "UADx 1176 Rev A Compressor", "Universal Audio", "uc1", 1, 64, 64},
    };
    std::vector<MapRow> maps;
    MapDetail           uc1, uf8;
    bool                tokenSet = false;
    DemoExchange()
    {
        MapRow a;
        a.id = 11; a.author = "drummerboy"; a.surfaces = "uc1"; a.description = "EQ and dynamics, both filters."; a.works = 3;
        a.paramN = 38; a.paramD = 64;
        MapRow b;
        b.id = 12; b.surfaces = "uf8"; b.works = 0;
        maps = {a, b};

        uc1.id = 11; uc1.pluginName = "bx_console SSL 4000 G"; uc1.vendor = "Plugin Alliance"; uc1.surfaces = "uc1";
        uc1.author = "drummerboy"; uc1.licence = "CC0"; uc1.description = "EQ and dynamics, both filters.";
        uc1.paramN = 38; uc1.paramD = 64; uc1.works = 3; uc1.worksMine = 0;
        uc1.sections = {
            {"EQ", 4, 3, {{"HF Gain", "EQ HF Gain", true}, {"HF Freq", "EQ HF Freq", true}, {"HF Bell", "", true}, {"HMF Q", "", false}}},
            {"Dynamics", 3, 2, {{"Threshold", "Comp Threshold", true}, {"Ratio", "Comp Ratio", true}, {"Release", "", false}}},
            {"Filters", 2, 2, {{"HPF", "HP Freq", true}, {"LPF", "LP Freq", true}}},
        };
        uc1.uf1Slots = {{0, 0, 0, false, "vpot", "", "EQ HF Gain"}, {1, 0, 1, true, "softkey", "EQ IN", ""}, {4, 1, 0, false, "vpot", "", "Comp Threshold"}};
        uc1.alsoMapped = {{41, "Output Gain"}, {42, ""}};
        uc1.modLayers  = {{"option", "HF Gain", "EQ HF Q"}, {"ctrlOption", "Threshold", ""}};
        uc1.extFuncs   = {{"THD", "THD Amount"}, {"", "Stereo Mode"}};

        uf8.id = 12; uf8.pluginName = "bx_console SSL 4000 G"; uf8.vendor = "Plugin Alliance"; uf8.surfaces = "uf8"; uf8.isUf8 = true;
        uf8.worksMine = -1;
        uf8.uf8StripBindings = {{0, 0, "fader", "Output Gain"}, {0, 0, "solo", ""}, {1, 2, "cut", "EQ In"}};
        uf8.uf8VpotBindings  = {{0, 0, 0, "HF", "EQ HF Gain", "Turn"}, {0, 0, 1, "", "EQ HF Freq", "StepCycle"}, {0, 2, 3, "", "", "Toggle"},
                                {1, 0, 2, "", "Comp Ratio", "Turn"}};
        v.apiUrl = "https://api.reasixty.com";
        v.sort   = "name";
    }
};
DemoExchange& demo()
{
    static DemoExchange d;
    return d;
}
} // namespace
void pump() {}
Shown shown()
{
    DemoExchange& d = demo();
    d.v.plugins  = &d.plugins;
    d.v.maps     = &d.maps;
    if (!d.v.map) d.v.map = &d.uc1;
    d.v.hasToken = d.tokenSet;
    return d.v;
}
void toggleSettings() { demo().v.showSettings = !demo().v.showSettings; }
void setApiUrl(const std::string& url) { demo().v.apiUrl = url; }
void setToken(const std::string& token) { demo().tokenSet = !token.empty(); }
void linkStart() { demo().v.linking = true; demo().v.linkUserCode = "WXYZ-1234"; demo().v.linkCanReopen = true; }
void linkReopen() {}
void linkCancel() { demo().v.linking = false; demo().v.linkStatus = "Cancelled."; }
void testConnection() { demo().v.healthResult = "Connected \xE2\x80\x94 server is up."; demo().v.healthColor = 0x44AA44FF; }
void setSearch(const std::string& text) { demo().v.search = text; }
void refresh() {}
void sortBy(const std::string& key)
{
    Shown& v = demo().v;
    if (v.sort == key) v.sortAsc = !v.sortAsc;
    else { v.sort = key; v.sortAsc = true; }
}
void choosePlugin(const std::string& slug)
{
    DemoExchange& d = demo();
    for (const PluginRow& p : d.plugins)
        if (p.slug == slug) { d.v.view = 1; d.v.pluginSlug = slug; d.v.pluginName = p.name; d.v.pluginVendor = p.vendor; }
}
void chooseMap(int mapId)
{
    DemoExchange& d = demo();
    d.v.view = 2;
    d.v.map  = (mapId == 12) ? &d.uf8 : &d.uc1;
    d.v.installStatus.clear();
}
void back() { demo().v.view = demo().v.view == 2 ? 1 : 0; }
void install() { demo().v.pendingClash = true; demo().v.installStatus = "You have your own map for this plug-in."; demo().v.installColor = 0xCC8844FF; }
void resolveInstallClash(bool replaceMine)
{
    Shown& v = demo().v;
    v.pendingClash  = false;
    v.installStatus = replaceMine ? "Installed." : "";
    v.installColor  = replaceMine ? 0x44AA44FF : 0;
}
void worksToggle()
{
    DemoExchange& d = demo();
    d.uc1.worksMine = d.uc1.worksMine == 1 ? 0 : 1;
    d.uc1.works += d.uc1.worksMine == 1 ? 1 : -1;
}
void setWorksVersion(const std::string& version) { demo().v.worksVersion = version; }
void setUf8FaderBank(int fb) { demo().v.uf8FaderSel = fb; }
} // namespace uf8::exchange

// ── Bindings ──
// A UF8 with a few keys bound, a soft-key bank with labels and one coloured key;
// a UC1 and a UF1 alike. A pick selects; nothing is dispatched.
namespace uf8::bindweb {
namespace {
struct DemoBindings {
    Shown       v;
    std::string sel = "flip";
};
DemoBindings& demoB()
{
    static DemoBindings d;
    return d;
}
Tile demoTile(const char* slot, bool bound, const char* tip = "")
{
    Tile t;
    t.slot  = slot;
    t.bound = bound;
    t.tip   = tip;
    t.sel   = demoB().sel == slot;
    return t;
}
} // namespace
// For webui_demo_stubs_layers.cpp, which stands in for the parts around the key
// editor: the picked control and the open device are this file's.
std::string& demoSelection() { return demoB().sel; }
int          demoDevice() { return demoB().v.device; }
bool         demoOnCcLayer();   // there: the edited UF8 layer is a MIDI CC layer
void shownTick() {}
Shown shown()
{
    DemoBindings& d = demoB();
    // The device to open with, as the extension remembers it (webui_demo's bindings_device_tab=2),
    // and the control picked at the start (bindings_demo_pick=uf1_jog).
    static bool s_read = false;
    if (!s_read) {
        s_read = true;
        const char* tab = demoGetExtState("rea_sixty", "bindings_device_tab");
        if (tab && *tab >= '0' && *tab <= '2') d.v.device = *tab - '0';
        const char* pick = demoGetExtState("rea_sixty", "bindings_demo_pick");
        if (pick && *pick) d.sel = pick;
    }
    Shown v = d.v;
    v.ccLayer = demoOnCcLayer();
    v.tiles.clear();
    if (v.device == 0) {
        const char* const bound[] = {"flip", "pan", "fine", "btn_360", "nav", "nudge", "auto_read", "auto_write", "bank_left", "bank_right",
                                     "page_left", "page_right", "send_plugin_1", "send_plugin_2", "channel_encoder", "channel_push"};
        for (const char* b : bound) v.tiles.push_back(demoTile(b, true, "FLIP\n  Plain: Flip faders and V-Pots\n  +Shift: REAPER: Toggle mixer"));
        const char* const empty[] = {"plugin_btn", "channel", "auto_off", "auto_trim", "auto_latch", "auto_touch", "foot_1", "foot_2",
                                     "uf8_select", "selection_norm", "selection_rec", "selection_auto", "focus", "zoom_up",
                                     "zoom_down", "zoom_left", "zoom_right", "zoom_center", "send_plugin_3", "send_plugin_4",
                                     "send_plugin_5", "send_plugin_6", "send_plugin_7", "send_plugin_8"};
        for (const char* e : empty) v.tiles.push_back(demoTile(e, false));
        for (int i = 1; i <= 3; ++i) {
            Tile l = demoTile(("layer_" + std::to_string(i)).c_str(), false);
            l.live = (i == 1);
            v.tiles.push_back(l);
            Tile q = demoTile(("quick_" + std::to_string(i)).c_str(), false);
            q.live = (i == 3);
            q.edit = (i == 3);
            v.tiles.push_back(q);
        }
        const char* const banks[] = {"vpot_bank", "softkey_bank_1", "softkey_bank_2", "softkey_bank_3", "softkey_bank_4", "softkey_bank_5"};
        for (int i = 0; i < 6; ++i) {
            Tile t = demoTile(banks[i], false);
            t.live = (i == 1);
            t.dyn  = (i == 4);
            v.tiles.push_back(t);
        }
        for (int i = 1; i <= 8; ++i) {
            Tile t = demoTile(("top_soft_" + std::to_string(i)).c_str(), false);
            if (i == 2) t.tint = 0xFF2020;
            if (i == 5) t.tint = 0x2030FF;
            v.tiles.push_back(t);
        }
        v.uf8Lcd = {"Undo", "Record", "Save", "", "Click", "Loop", "Markers", "Render"};
    } else if (v.device == 1) {
        for (const char* k : {"uc1_btn_360", "uc1_magnifier", "uc1_encoder_1", "uc1_encoder_2", "uc1_encoder_2_push"})
            v.tiles.push_back(demoTile(k, std::string(k) != "uc1_magnifier", "UC1 Encoder 1\n  Plain: Channel Select"));
    } else {
        const char* const bound[] = {"uf1_play", "uf1_stop", "uf1_rec", "uf1_rwd", "uf1_ffw", "uf1_flip", "uf1_master", "uf1_sel",
                                     "uf1_channel_push", "uf1_channel_encoder", "uf1_bank_left", "uf1_bank_right", "uf1_btn_360",
                                     "uf1_vpot_1_push", "uf1_nav_up", "uf1_nav_down", "uf1_nav_left", "uf1_nav_right", "uf1_nav_centre",
                                     "uf1_shift", "uf1_sec_left", "uf1_sec_right"};
        for (const char* b : bound) v.tiles.push_back(demoTile(b, true, "PLAY\n  Plain: Play"));
        const char* const empty[] = {"uf1_channel_softkey", "uf1_5_to_8", "uf1_arrow_left", "uf1_arrow_right", "uf1_foot_1",
                                     "uf1_foot_2", "uf1_cycle", "uf1_click", "uf1_sec_key_1", "uf1_sec_key_2", "uf1_vpot_above_push",
                                     "uf1_vpot_2_push", "uf1_vpot_3_push", "uf1_vpot_4_push", "uf1_display_soft_1",
                                     "uf1_display_soft_2", "uf1_display_soft_3", "uf1_display_soft_4", "uf1_jog"};
        for (const char* e : empty) v.tiles.push_back(demoTile(e, false));
        Tile m; m.slot = "uf1_mode_fixed"; m.locked = true; m.tip = "MODE picks the UF1 view: hold it and press a display soft-key.\nNot bindable.";
        v.tiles.push_back(m);
        Tile sc; sc.slot = "uf1_scrub"; sc.locked = true; sc.tip = "SCRUB picks the Jog Mode: hold it and turn the jog wheel.\nNot bindable.";
        v.tiles.push_back(sc);
        v.uf1Soft = {"SOFT 1", "Undo", "SOFT 3", "Save"};
        v.uf1Bank = "BANK 1/10";
    }
    return v;
}
void setDevice(int device) { demoB().v.device = device; }
void pick(const std::string& slot) { demoB().sel = slot; }
void setScrollByOne(bool byOne) { demoB().v.scrollByOne = byOne; }
void setBankFollowsSelection(bool on) { demoB().v.bankFollowsSelection = on; }
void setLayersQuicksOnly(bool on) { demoB().v.layersQuicksOnly = on; }
void setUf1SendsFollowHeld(bool on) { demoB().v.uf1SendsFollowHeld = on; }
void setFocusSetScope(int scope) { demoB().v.focusSetScope = scope; }
void setUf1Extender(bool on) { demoB().v.uf1Extender = on; }
void setUf1ExtenderSide(int side) { demoB().v.uf1ExtenderSide = side; }
void resetLayer() { demoB().v.status = "Layer reset."; }
void exportLayer() { demoB().v.status = "Layer exported."; }
void importLayer() { demoB().v.status = "Layer imported."; }
void exportUc1() { demoB().v.status = "UC1 bindings exported."; }
void importUc1() { demoB().v.status = "UC1 bindings imported."; }
} // namespace uf8::bindweb

// ── Bindings: the key editor ──
// One binding per picked control, kept in memory as the editor's own view of it.
// A control named *encoder* has no long press, uf8_select is SEL, *push shows
// the encoder's modes; every other is a normal key.
namespace uf8::bindweb {
// A soft-key's slot (SlotAddr::store 1 and 2) is kept by webui_demo_stubs_softkeys.cpp,
// and edited by the slot and step functions below like any other.
Slot* demoSoftSlot(const SlotAddr& at);
void  demoSoftCaptured(const std::string& row, const std::string& chord);
namespace {
const std::vector<int> kDemoPalette = {0xFF0000, 0xFF8000, 0xFFFF00, 0x00FF00, 0x00FFFF, 0x0000FF, 0x8000FF, 0xFF00FF, 0xFF0080, 0xFFFFFF};
const char* const kDemoSlotNames[4] = {"(no modifier)", "+ Shift / Fine", "+ Cmd", "+ Ctrl"};
std::map<std::string, Editor> g_editors;
std::string g_capture;   // "control|gesture|mod|step|row" of the row that listens

Step demoStep(int type = 0)
{
    Step st;
    st.type = type;
    st.sections     = {{"Main", 0}, {"MIDI Editor", 32060}, {"MIDI Event List", 32061}, {"Crossfade Editor", 32065}};
    st.keys         = {KeyRow{}};
    st.builtinName  = "<pick one>";
    st.midiOuts     = {{"(all enabled outputs)", "", true}, {"IAC Driver Bus 1", "IAC Driver Bus 1", false}};
    st.midiDevice   = "(all enabled outputs)";
    st.midiMessages = {{"Note On", 0}, {"Note Off", 1}, {"Control Change", 2}, {"Program Change", 3}};
    return st;
}
Slot demoSlot(const std::string& control, int gesture, int mod)
{
    Slot s;
    s.addr.control = control;
    s.addr.gesture = gesture;
    s.addr.mod     = mod;
    s.name  = kDemoSlotNames[mod];
    s.steps = {demoStep()};
    return s;
}
void refresh(Slot& s)
{
    const Step& first = s.steps.front();
    s.empty = s.steps.size() == 1 && first.type == 0;
    const std::string what = first.type == 3 ? first.builtinName : first.type == 1 ? first.actionId : first.type == 0 ? "" : "…";
    s.summary = s.name + (s.empty ? "   (empty)" : "   \xE2\x86\x92  " + what);
    s.ledOverrideOffered = s.addr.store == 0 && (s.addr.gesture == 1 || s.addr.mod != 0 || s.steps.size() > 1);
    if (s.addr.gesture == 1) {
        s.repeatState  = s.empty ? 1 : 3;
        s.repeatNotice = s.empty ? "Repeat while held: assign an action first." : "";
        if (s.empty) s.repeat = false;
    }
}
Editor& demoEditor(const std::string& control)
{
    auto it = g_editors.find(control);
    if (it != g_editors.end()) return it->second;
    Editor e;
    e.kind    = control == "uf1_jog" ? 2 : control.rfind("top_soft_", 0) == 0 ? 3
              : (control == "vpot_bank" || control.rfind("softkey_bank_", 0) == 0) ? 4
              : control.rfind("uf1_display_soft_", 0) == 0 ? 5 : 1;
    e.control = control;
    e.header  = "Editing: Layer 1, Quick 3, " + control;
    e.palette = kDemoPalette;
    e.behaviors = {"Toggle (each press switches)", "Press (on while held)"};
    e.sel = control == "uf8_select" || control == "uf1_sel";
    if (e.sel) {
        e.selNotes   = {"Selects the track (built-in).", "Shift + SEL extends the selection.", "In REC / REC + MON it arms the track."};
        e.doubleNote = "2nd tap < 0.4 s, on top of the select";
        e.doubleSlot = demoSlot(control, 2, 0);
        e.doubleSlot.chain = false;
    }
    for (int m = 0; m < 4; ++m) {
        e.shortSlots.push_back(demoSlot(control, 0, m));
        e.longSlots.push_back(demoSlot(control, 1, m));
    }
    // A user jog mode's turn: a rotation, and the way back to the wheel's page.
    e.backToJog = control.rfind("uf1_jog_user", 0) == 0;
    if (control.find("encoder") != std::string::npos || e.backToJog) {
        e.longNotice     = 1;
        e.longNoticeText = "Long-press doesn't apply to encoder rotation.";
    } else {
        e.ledShown    = !e.sel && control.rfind("uc1_", 0) != 0;
        e.ledActive   = {9, 0xFFFFFF, 2};
        e.ledInactive = {9, 0xFFFFFF, 1};
    }
    if (control.find("channel_push") != std::string::npos) {
        e.ring      = control.rfind("uf1_", 0) == 0 ? 1 : 2;
        e.ringTitle = e.ring == 2 ? "Channel encoder modes (UF8)" : "Channel encoder modes";
        e.ringTip   = "Order + visibility of the modes the channel encoder cycles (hold ENC PUSH + turn).";
        e.ringModes = {{0, true, "Channel Select"}, {1, true, "Nudge"}, {2, false, "Mousewheel"}, {3, true, "Markers"}};
    }
    // What the picked key does out of the box here: one built-in on the plain press.
    if (e.kind == 1 && !e.sel) {
        Step& st = e.shortSlots[0].steps[0];
        st.type        = 3;
        st.builtin     = "flip_toggle";
        st.builtinName = "Flip faders and V-Pots";
    }
    for (Slot& s : e.shortSlots) refresh(s);
    for (Slot& s : e.longSlots) refresh(s);
    return g_editors.emplace(control, e).first->second;
}
// No editor on a MIDI CC layer of the UF8: its own stands in the pane.
Editor* current() { return (demoB().sel.empty() || (demoB().v.device == 0 && demoOnCcLayer())) ? nullptr : &demoEditor(demoB().sel); }
Slot* slotAt(const SlotAddr& at)
{
    if (at.store != 0) return demoSoftSlot(at);
    Editor* e = current();
    if (!e || e->control != at.control || at.store != 0 || at.mod < 0 || at.mod > 3) return nullptr;
    if (at.gesture == 0 && !e->sel) return &e->shortSlots[static_cast<size_t>(at.mod)];
    if (at.gesture == 1 && e->longNotice == 0 && e->longPress) return &e->longSlots[static_cast<size_t>(at.mod)];
    if (at.gesture == 2 && e->sel && e->doublePress && at.mod == 0) return &e->doubleSlot;
    return nullptr;
}
Step* stepAt(const SlotAddr& at, int step, int type = -1)
{
    Slot* s = slotAt(at);
    if (!s || step < 0 || step >= static_cast<int>(s->steps.size())) return nullptr;
    Step* st = &s->steps[static_cast<size_t>(step)];
    return (type >= 0 && st->type != type) ? nullptr : st;
}
void touched(const SlotAddr& at) { if (Slot* s = slotAt(at)) refresh(*s); }
Editor* on(const std::string& control)
{
    Editor* e = current();
    return (e && e->control == control && e->kind == 1) ? e : nullptr;
}
int clampInt(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
const std::pair<const char*, const char*> kDemoBuiltins[][3] = {
    {{"Selection Modes", ""}, {"selection_mode_norm", "Selection Mode: Select"}, {"selection_mode_rec", "Selection Mode: Rec Arm"}},
    {{"Bank / Page", ""}, {"bank_left", "Bank left"}, {"bank_right", "Bank right"}},
    {{"Tracks", ""}, {"flip_toggle", "Flip faders and V-Pots"}, {"master_pin_toggle", "Pin the master"}},
    {{"FX Param", ""}, {"fx_param_inc", "FX parameter up"}, {"fx_param_dec", "FX parameter down"}},
};
} // namespace

// For webui_demo_stubs_softkeys.cpp: a step that does nothing, and the macro
// row that listens.
Step demoNewStep() { return demoStep(); }
const std::string& demoCaptureRow() { return g_capture; }

void editorTick() {}
Editor editor()
{
    Editor* e = current();
    if (!e) return {};
    Editor v = *e;
    // What the editor does not show is not in its view.
    if (!v.longPress || v.longNotice != 0) v.longSlots.clear();
    if (v.sel) v.shortSlots.clear();
    for (Slot* s : {&v.doubleSlot})
        (void)s;
    auto mark = [&](std::vector<Slot>& list) {
        for (Slot& s : list)
            for (size_t i = 0; i < s.steps.size(); ++i)
                for (size_t r = 0; r < s.steps[i].keys.size(); ++r)
                    s.steps[i].keys[r].listening = g_capture == v.control + "|" + std::to_string(s.addr.gesture) + "|"
                                                               + std::to_string(s.addr.mod) + "|" + std::to_string(i) + "|" + std::to_string(r);
    };
    mark(v.shortSlots);
    mark(v.longSlots);
    return v;
}

std::vector<BuiltinCategory> builtinCatalogue(const std::string& search, const SlotAddr& at, int step)
{
    std::vector<BuiltinCategory> out;
    const Step* st = stepAt(at, step);
    for (const auto& row : kDemoBuiltins) {
        BuiltinCategory c;
        c.name = row[0].first;
        for (int k = 1; k < 3; ++k) {
            const std::string name = row[k].second;
            if (!search.empty() && name.find(search) == std::string::npos) continue;
            BuiltinEntry e{row[k].first, name, "What " + name + " does.", st && st->builtin == row[k].first};
            c.holdsCurrent = c.holdsCurrent || e.current;
            c.entries.push_back(e);
        }
        if (c.entries.empty()) continue;
        c.openByDefault = out.size() < 3 && search.empty();
        c.forcedOpen    = !search.empty();
        out.push_back(c);
    }
    return out;
}

void setLabel(const std::string& control, const std::string& text) { if (Editor* e = on(control)) e->label = text; }
void setBehavior(const std::string& control, int behavior) { if (Editor* e = on(control); e && (behavior == 0 || behavior == 1)) e->behavior = behavior; }
void setLongPress(const std::string& control, bool onOff)
{
    if (Editor* e = on(control); e && e->longNotice == 0) {
        e->longPress = onOff;
        for (Slot& s : e->longSlots) refresh(s);
    }
}
void setDoublePress(const std::string& control, bool onOff) { if (Editor* e = on(control); e && e->sel) e->doublePress = onOff; }
void setLedColor(const std::string& control, bool active, int palette)
{
    if (Editor* e = on(control); e && e->ledShown && palette >= 0 && palette < 10) {
        LedLook& l = active ? e->ledActive : e->ledInactive;
        l.palette = palette;
        l.rgb     = kDemoPalette[static_cast<size_t>(palette)];
    }
}
void setLedBrightness(const std::string& control, bool active, int brightness)
{
    if (Editor* e = on(control); e && e->ledShown && brightness >= 0 && brightness <= 2) (active ? e->ledActive : e->ledInactive).brightness = brightness;
}
void setLedShowWhenEmpty(const std::string& control, bool onOff) { if (Editor* e = on(control); e && e->ledShown) e->ledShowWhenEmpty = onOff; }
void clearControl(const std::string& control)
{
    if (on(control)) {
        g_editors.erase(control);
        Editor& e = demoEditor(control);
        e.shortSlots[0].steps[0] = demoStep();
        refresh(e.shortSlots[0]);
    }
}
void backToJogWheel() { demoB().sel = "uf1_jog"; }
void setRingModeVisible(const std::string& control, int mode, bool onOff)
{
    if (Editor* e = on(control))
        for (RingMode& m : e->ringModes)
            if (m.mode == mode) m.visible = onOff;
}
void moveRingMode(const std::string& control, int pos, int dir)
{
    Editor* e = on(control);
    if (!e || (dir != -1 && dir != 1)) return;
    const int to = pos + dir, n = static_cast<int>(e->ringModes.size());
    if (pos < 0 || pos >= n || to < 0 || to >= n) return;
    std::swap(e->ringModes[static_cast<size_t>(pos)], e->ringModes[static_cast<size_t>(to)]);
}

void addStep(const SlotAddr& at) { if (Slot* s = slotAt(at); s && s->chain) { s->steps.push_back(demoStep()); refresh(*s); } }
void removeStep(const SlotAddr& at, int step)
{
    Slot* s = slotAt(at);
    if (!s || s->steps.size() < 2 || step < 0 || step >= static_cast<int>(s->steps.size())) return;
    s->steps.erase(s->steps.begin() + step);
    refresh(*s);
}
void setWaitMs(const SlotAddr& at, int step, int ms) { if (Step* st = stepAt(at, step)) st->waitMs = clampInt(ms, 0, kWaitMsMax); }
void setLedOverride(const SlotAddr& at, bool active, bool onOff)
{
    if (Slot* s = slotAt(at); s && s->ledOverrideOffered) (active ? s->overrideActive : s->overrideInactive) = onOff;
}
void setLedOverrideColor(const SlotAddr& at, bool active, int palette)
{
    Slot* s = slotAt(at);
    if (!s || palette < 0 || palette >= 10 || !(active ? s->overrideActive : s->overrideInactive)) return;
    LedLook& l = active ? s->active : s->inactive;
    l.palette = palette;
    l.rgb     = kDemoPalette[static_cast<size_t>(palette)];
}
void setLedOverrideBrightness(const SlotAddr& at, bool active, int brightness)
{
    Slot* s = slotAt(at);
    if (!s || brightness < 0 || brightness > 2 || !(active ? s->overrideActive : s->overrideInactive)) return;
    (active ? s->active : s->inactive).brightness = brightness;
}
void resetLedOverride(const SlotAddr& at)
{
    if (Slot* s = slotAt(at)) {
        s->overrideActive = s->overrideInactive = false;
        s->active = s->inactive = LedLook{};
    }
}
void setRepeat(const SlotAddr& at, bool onOff) { if (Slot* s = slotAt(at); s && s->repeatState == 3) s->repeat = onOff; }
void setRepeatMs(const SlotAddr& at, int ms) { if (Slot* s = slotAt(at); s && s->repeat) s->repeatMs = clampInt(ms, kRepeatMsLo, kRepeatMsHi); }

void setStepType(const SlotAddr& at, int step, int type)
{
    Step* st = stepAt(at, step);
    if (!st || type < 0 || type > 4) return;
    const int wait = st->waitMs;
    *st = demoStep(type);
    st->waitMs = wait;
    touched(at);
}
void setActionSection(const SlotAddr& at, int step, int section)
{
    if (Step* st = stepAt(at, step, 1)) {
        st->section = section;
        st->actionId.clear();
        st->actionName.clear();
        st->fireAgainOffered = false;
    }
}
void setActionId(const SlotAddr& at, int step, const std::string& id)
{
    if (Step* st = stepAt(at, step, 1)) {
        st->actionId         = id.substr(0, kActionIdMaxBytes);
        st->actionName       = st->actionId == "40044" ? "Transport: Play/stop" : "";
        st->fireAgainOffered = !st->actionId.empty();
        touched(at);
    }
}
void browseAction(const SlotAddr& at, int step) { if (Step* st = stepAt(at, step, 1)) st->browsing = !st->browsing; }
void loadReaScript(const SlotAddr& at, int step) { setActionId(at, step, "_RS7d3c_demo"); }
void setFireAgain(const SlotAddr& at, int step, bool onOff) { if (Step* st = stepAt(at, step, 1); st && st->fireAgainOffered) st->fireAgain = onOff; }
void setKeyDelay(const SlotAddr& at, int step, int row, int ms)
{
    if (Step* st = stepAt(at, step, 2); st && row >= 0 && row < static_cast<int>(st->keys.size())) st->keys[static_cast<size_t>(row)].delayMs = clampInt(ms, 0, kWaitMsMax);
}
void setKeyChord(const SlotAddr& at, int step, int row, const std::string& chord)
{
    if (Step* st = stepAt(at, step, 2); st && row >= 0 && row < static_cast<int>(st->keys.size())) st->keys[static_cast<size_t>(row)].chord = chord.substr(0, kChordMaxBytes);
}
void toggleKeyCapture(const SlotAddr& at, int step, int row)
{
    if (!stepAt(at, step, 2)) return;
    const std::string me = at.control + "|" + std::to_string(at.gesture) + "|" + std::to_string(at.mod) + "|" + std::to_string(step) + "|" + std::to_string(row);
    g_capture = (g_capture == me) ? std::string() : me;
}
void removeKey(const SlotAddr& at, int step, int row)
{
    Step* st = stepAt(at, step, 2);
    if (!st || row < 0 || row >= static_cast<int>(st->keys.size())) return;
    st->keys.erase(st->keys.begin() + row);
    if (st->keys.empty()) st->keys.push_back(KeyRow{});
}
void addKey(const SlotAddr& at, int step) { if (Step* st = stepAt(at, step, 2)) st->keys.push_back(KeyRow{}); }
void captureKey(const std::string& domKey, const std::string&, bool ctrl, bool alt, bool shift, bool meta)
{
    if (g_capture.empty() || domKey.empty()) return;
    // The row that listens takes the combination and stops listening.
    for (auto& [control, e] : g_editors)
        for (std::vector<Slot>* list : {&e.shortSlots, &e.longSlots})
            for (Slot& s : *list)
                for (size_t i = 0; i < s.steps.size(); ++i)
                    for (size_t r = 0; r < s.steps[i].keys.size(); ++r)
                        if (g_capture == control + "|" + std::to_string(s.addr.gesture) + "|" + std::to_string(s.addr.mod) + "|" + std::to_string(i) + "|" + std::to_string(r))
                            s.steps[i].keys[r].chord = std::string(ctrl ? "ctrl + " : "") + (alt ? "alt + " : "") + (shift ? "shift + " : "") + (meta ? "cmd + " : "") + domKey;
    demoSoftCaptured(g_capture, std::string(ctrl ? "ctrl + " : "") + (alt ? "alt + " : "") + (shift ? "shift + " : "") + (meta ? "cmd + " : "") + domKey);
    g_capture.clear();
}
void setBuiltin(const SlotAddr& at, int step, const std::string& id)
{
    Step* st = stepAt(at, step, 3);
    if (!st) return;
    for (const auto& row : kDemoBuiltins)
        for (int k = 1; k < 3; ++k)
            if (id == row[k].first) {
                st->builtin     = id;
                st->builtinName = row[k].second;
                const bool fx = id.rfind("fx_param_", 0) == 0;
                st->paramField   = fx ? 2 : (id.rfind("bank_", 0) == 0 ? 5 : 0);
                st->paramChoices = fx ? std::vector<Choice>{{"1  Threshold", 1}, {"2  Ratio", 2}} : std::vector<Choice>{};
                st->paramPreview = "(unset)";
                st->param        = 0;
                st->stepOffered = st->wrapOffered = fx;
                st->paramStep   = 0.05;
                touched(at);
            }
}
void setParam(const SlotAddr& at, int step, int value) { if (Step* st = stepAt(at, step, 3); st && st->paramField != 0) st->param = value; }
void setParamStep(const SlotAddr& at, int step, double value)
{
    if (Step* st = stepAt(at, step, 3); st && st->stepOffered) st->paramStep = value < kParamStepMin ? kParamStepMin : value > kParamStepMax ? kParamStepMax : value;
}
void setParamWrap(const SlotAddr& at, int step, bool onOff) { if (Step* st = stepAt(at, step, 3); st && st->wrapOffered) st->wrap = onOff; }
void setText(const SlotAddr& at, int step, const std::string& text) { if (Step* st = stepAt(at, step, 3); st && st->textOffered) st->text = text; }
void setObsScene(const SlotAddr& at, int step, const std::string& scene) { if (Step* st = stepAt(at, step, 3); st && st->scenesOffered) st->scenePreview = scene.empty() ? "(by number)" : scene; }
void setMidiDevice(const SlotAddr& at, int step, const std::string& name)
{
    if (Step* st = stepAt(at, step, 4))
        for (MidiOut& o : st->midiOuts) o.current = (o.name == name);
}
void setMidiChannel(const SlotAddr& at, int step, int channel) { if (Step* st = stepAt(at, step, 4)) st->midiChannel = clampInt(channel, kMidiChannelMin, kMidiChannelMax); }
void setMidiMessage(const SlotAddr& at, int step, int message) { if (Step* st = stepAt(at, step, 4); st && message >= 0 && message <= 3) st->midiMessage = message; }
void setMidiData1(const SlotAddr& at, int step, int value) { if (Step* st = stepAt(at, step, 4)) st->midiData1 = clampInt(value, 0, kMidiDataMax); }
void setMidiData2(const SlotAddr& at, int step, int value) { if (Step* st = stepAt(at, step, 4)) st->midiData2 = clampInt(value, 0, kMidiDataMax); }
} // namespace uf8::bindweb
