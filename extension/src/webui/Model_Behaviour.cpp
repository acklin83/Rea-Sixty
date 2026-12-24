// The Behaviour pane of the web settings window. Control for control the ImGui
// pane (SettingsScreen::drawBehaviour), in its order and with its conditions.
#include "WebUiForm.h"

#include "../Bindings.h"

#include <cstdio>
#include <string>

bool        reasixty_settingsShowsDevice(int mask);
bool        reasixty_rmeAvailable();
const char* reasixty_sp(const char* uk, const char* us);
bool        reasixty_tcpFollowsSelection();
void        reasixty_setTcpFollowsSelection(bool on);
int         reasixty_visibilityFollow();
void        reasixty_setVisibilityFollow(int v);
bool        reasixty_pinnedSurvivesBanking();
void        reasixty_setPinnedSurvivesBanking(bool v);
bool        reasixty_vcaSpillShowHidden();
void        reasixty_setVcaSpillShowHidden(bool on);
bool        reasixty_touchSelectsChannel();
void        reasixty_setTouchSelectsChannel(bool on);
bool        reasixty_trackSelFollowsParam();
void        reasixty_setTrackSelFollowsParam(bool follow);
bool        reasixty_selModeResetOnStart();
void        reasixty_setSelModeResetOnStart(bool on);
bool        reasixty_uc1ShowMasterAsTrack0();
void        reasixty_setUc1ShowMasterAsTrack0(bool on);
bool        reasixty_masterPinShift();
void        reasixty_setMasterPinShift(bool shift);
bool        reasixty_hideOfflineFx();
void        reasixty_setHideOfflineFx(bool on);
bool        reasixty_wrapPluginCycle();
void        reasixty_setWrapPluginCycle(bool on);
bool        reasixty_stripFollowsFocusedFx();
void        reasixty_setStripFollowsFocusedFx(bool follow);
bool        reasixty_pluginGuiFollowsInstance();
void        reasixty_setPluginGuiFollowsInstance(bool follow);
bool        reasixty_uf1StripKeyWithGui();
void        reasixty_setUf1StripKeyWithGui(bool withGui);
bool        reasixty_uf1StripFollowsUf8();
void        reasixty_setUf1StripFollowsUf8(bool follow);
bool        reasixty_cycleEngagesUf8();
void        reasixty_setCycleEngagesUf8(bool on);
bool        reasixty_pluginGuiPinPos();
void        reasixty_setPluginGuiPinPos(bool on);
void        reasixty_getPluginGuiPin(int* x, int* y);
bool        reasixty_pluginGuiPinCenter();
void        reasixty_setPluginGuiPinCenter(bool on);
bool        reasixty_capturePluginGuiPin();
bool        reasixty_fxChainPinPos();
void        reasixty_setFxChainPinPos(bool on);
void        reasixty_getFxChainPin(int* x, int* y);
bool        reasixty_fxChainPinCenter();
void        reasixty_setFxChainPinCenter(bool on);
bool        reasixty_captureFxChainPin();
bool        reasixty_paramSwitchesSoftKeyBank();
void        reasixty_setParamSwitchesSoftKeyBank(bool on);
bool        reasixty_startupBank(int* layer, int* quick, int* sub);
void        reasixty_setStartupBank(bool on, int layer, int quick, int sub);
int         reasixty_activeQuickFor(int layer);
int         reasixty_activeSubBankFor(int layer);
bool        reasixty_uf1StartupView(int* view);
void        reasixty_setUf1StartupView(bool on, int view);
int         reasixty_uf1StartupViewNow();
bool        reasixty_uf1StartupBank(int* bank);
void        reasixty_setUf1StartupBank(bool on, int bank);
int         reasixty_uf1SoftBank();
void        reasixty_uf1BankDisplayName(int bank, int mod, char* out, int outSz);
bool        reasixty_uf1BankNameFlash();
void        reasixty_setUf1BankNameFlash(bool on);
bool        reasixty_laneSkipComp();
void        reasixty_setLaneSkipComp(bool on);
bool        reasixty_laneBringsBank();
void        reasixty_setLaneBringsBank(bool on);
bool        reasixty_laneScrubPaint();
void        reasixty_setLaneScrubPaint(bool on);
bool        reasixty_lanePlayStroke();
void        reasixty_setLanePlayStroke(bool on);
bool        reasixty_laneSnapPaint();
void        reasixty_setLaneSnapPaint(bool on);
double      reasixty_lanePlayAround();
void        reasixty_setLanePlayAround(double v);
double      reasixty_laneLeadInMs();
void        reasixty_setLaneLeadInMs(double v);
bool        reasixty_altDragSnapBack();
void        reasixty_setAltDragSnapBack(bool on);
bool        reasixty_keyboardShiftModifier();
void        reasixty_setKeyboardShiftModifier(bool on);
bool        reasixty_keyboardCmdModifier();
void        reasixty_setKeyboardCmdModifier(bool on);
bool        reasixty_keyboardCtrlModifier();
void        reasixty_setKeyboardCtrlModifier(bool on);
namespace uf8 {
bool reasixty_bindingsPressPick();
void reasixty_setBindingsPressPick(bool on);
} // namespace uf8

namespace uf8::webui {

namespace {

// Same bit order as main.cpp's kSeenUf8/Uc1/Uf1 and the search index (SettingsRail.cpp).
constexpr int kDevUf8 = 0b001, kDevUc1 = 0b010, kDevUf1 = 0b100;
bool showsDev(int mask) { return reasixty_settingsShowsDevice(mask); }

std::string pinHint(int x, int y, bool center)
{
    char hint[96];
    if (center)             snprintf(hint, sizeof(hint), "  Pin: %s", reasixty_sp("centre", "center"));
    else if (x < 0 || y < 0) snprintf(hint, sizeof(hint), "  Pin: (none captured yet)");
    else                     snprintf(hint, sizeof(hint), "  Pin: %d, %d", x, y);
    return hint;
}

// The bank the hardware is on, as "Engage a fixed soft-key bank" takes it over.
void hardwareBank(int& lv, int& lq, int& ls)
{
    lv = uf8::bindings::getQuickLayer();
    if (lv < 0 || lv > 2) lv = 1;
    lq = reasixty_activeQuickFor(lv);
    ls = reasixty_activeSubBankFor(lv);
    if (lq < 0) lq = (lv == 0) ? 2 : 0;
    if (lv == 0 && lq <= 1) lq = 2;
    if (ls < 0 || ls > 5) ls = 0;
}

void describe(Form& f)
{
    f.section("Tracks");
    if (showsDev(kDevUf8))
        f.toggle("tcpfollow", "TCP follows UF8 selection", reasixty_tcpFollowsSelection(),
                 [](bool v) { reasixty_setTcpFollowsSelection(v); });
    f.radio("visfollow", "Surface mirrors:", reasixty_visibilityFollow(), {"TCP", "MCP"},
            [](int v) { reasixty_setVisibilityFollow(v); },
            "TCP: children of a folder set to hidden leave the surface,\n"
            "children shown small stay.\n"
            "MCP: children of a folder collapsed in the Mixer leave the surface.\n"
            "The Mixer's folder icon is off by default: right-click the Mixer,\n"
            "'Clickable icon for folder tracks to show/hide children'.");
    f.toggle("pinsurvives", "Pinned tracks survive banking", reasixty_pinnedSurvivesBanking(),
             [](bool v) { reasixty_setPinnedSurvivesBanking(v); });
    f.toggle("vcahidden", "VCA spill shows hidden tracks", reasixty_vcaSpillShowHidden(),
             [](bool v) { reasixty_setVcaSpillShowHidden(v); },
             "Long-press SEL on a VCA lead in VCA Mode spills its followers.\n"
             "On: followers hidden in the TCP or Mixer come along.");
    f.toggle("touchsel", "Touch selects channel", reasixty_touchSelectsChannel(),
             [](bool v) { reasixty_setTouchSelectsChannel(v); });
    f.toggle("selfollowsparam", "Track selection follows parameter change", reasixty_trackSelFollowsParam(),
             [](bool v) { reasixty_setTrackSelFollowsParam(v); });
    f.toggle("selreset", "Selection mode resets to Normal on startup", reasixty_selModeResetOnStart(),
             [](bool v) { reasixty_setSelModeResetOnStart(v); });

    f.section("Master track");
    if (showsDev(kDevUc1))
        f.toggle("uc1master", "Show Master as Track 0 on UC1", reasixty_uc1ShowMasterAsTrack0(),
                 [](bool v) { reasixty_setUc1ShowMasterAsTrack0(v); });
    f.combo("pinnedmaster", "Pinned Master", reasixty_masterPinShift() ? 1 : 0, {{"Replace strip"}, {"Shift banking"}},
            [](int v) { reasixty_setMasterPinShift(v == 1); });

    f.section("Plug-ins");
    f.toggle("hideoffline", "Don't show offline FX", reasixty_hideOfflineFx(), [](bool v) { reasixty_setHideOfflineFx(v); });
    f.toggle("wrapcycle", "Wrap Plug-in Cycle", reasixty_wrapPluginCycle(), [](bool v) { reasixty_setWrapPluginCycle(v); });
    f.toggle("stripfollows", "SSL Strip Mode follows focused plug-in window", reasixty_stripFollowsFocusedFx(),
             [](bool v) { reasixty_setStripFollowsFocusedFx(v); });
    f.toggle("guifollows", "Plug-in GUI follows active Instance", reasixty_pluginGuiFollowsInstance(),
             [](bool v) { reasixty_setPluginGuiFollowsInstance(v); });
    if (showsDev(kDevUf1)) {
        f.toggle("uf1keygui", "UF1 PLUG-IN key opens the plug-in GUI", reasixty_uf1StripKeyWithGui(),
                 [](bool v) { reasixty_setUf1StripKeyWithGui(v); });
        f.toggle("uf1followsuf8", "UF1 follows UF8 SSL Strip Mode", reasixty_uf1StripFollowsUf8(),
                 [](bool v) { reasixty_setUf1StripFollowsUf8(v); });
    }
    if (showsDev(kDevUf8))
        f.toggle("engageuf8", "Auto-engage UF8 Plug-in Mode for UF8-mapped plug-ins", reasixty_cycleEngagesUf8(),
                 [](bool v) { reasixty_setCycleEngagesUf8(v); });

    f.toggle("guipin", "Pin plug-in GUI position", reasixty_pluginGuiPinPos(), [](bool v) { reasixty_setPluginGuiPinPos(v); });
    {
        int px = -1, py = -1;
        reasixty_getPluginGuiPin(&px, &py);
        f.text(pinHint(px, py, reasixty_pluginGuiPinCenter()));
        f.button("guipin_capture", "Capture current", [] { reasixty_capturePluginGuiPin(); }, /*same*/ true);
        f.button("guipin_centre", reasixty_sp("Centre on Screen", "Center on Screen"),
                 [] { reasixty_setPluginGuiPinCenter(true); }, /*same*/ true);
    }
    f.toggle("chainpin", "Pin FX-chain GUI position", reasixty_fxChainPinPos(), [](bool v) { reasixty_setFxChainPinPos(v); });
    {
        int cx = -1, cy = -1;
        reasixty_getFxChainPin(&cx, &cy);
        f.text(pinHint(cx, cy, reasixty_fxChainPinCenter()));
        f.button("chainpin_capture", "Capture current", [] { reasixty_captureFxChainPin(); }, /*same*/ true);
        f.button("chainpin_centre", reasixty_sp("Centre on Screen", "Center on Screen"),
                 [] { reasixty_setFxChainPinCenter(true); }, /*same*/ true);
    }

    f.section("Soft-keys");
    f.toggle("paramswitches", "Parameter change switches soft-key bank", reasixty_paramSwitchesSoftKeyBank(),
             [](bool v) { reasixty_setParamSwitchesSoftKeyBank(v); });
    {
        int sbL = 1, sbQ = 0, sbS = 0;
        const bool on = reasixty_startupBank(&sbL, &sbQ, &sbS);
        f.toggle("startupbank", "Engage a fixed soft-key bank at startup", on, [](bool v) {
            if (v) {
                int lv, lq, ls;
                hardwareBank(lv, lq, ls);
                reasixty_setStartupBank(true, lv, lq, ls);
            } else {
                reasixty_setStartupBank(false, 0, 0, 0);
            }
        });
        if (on) {
            // Layer 1 has only Quick 3 of its own: Q1 and Q2 are the SSL pages.
            const auto commit = [](int l, int q, int s) {
                if (l == 0 && q <= 1) q = 2;
                reasixty_setStartupBank(true, l, q, s);
            };
            f.combo("sb_layer", "", sbL, {{"Layer 1"}, {"Layer 2"}, {"Layer 3"}},
                    [=](int v) { commit(v, sbQ, sbS); }, nullptr, 1);
            f.combo("sb_quick", "", sbQ, {{"Q1", sbL == 0}, {"Q2", sbL == 0}, {"Q3"}},
                    [=](int v) { commit(sbL, v, sbS); }, nullptr, 0, /*same*/ true);
            f.combo("sb_sub", "", sbS, {{"V-POT"}, {"Soft 1"}, {"Soft 2"}, {"Soft 3"}, {"Soft 4"}, {"Soft 5"}},
                    [=](int v) { commit(sbL, sbQ, v); }, nullptr, 0, /*same*/ true);
            f.button("sb_current", "Use current hardware bank", [] {
                int lv, lq, ls;
                hardwareBank(lv, lq, ls);
                reasixty_setStartupBank(true, lv, lq, ls);
            }, /*same*/ true, "Ignored while UF8 Plugin Mode is on (it owns the soft-keys).");
        }
    }

    if (showsDev(kDevUf1)) {
        f.section("UF1");
        {
            const int svCount = reasixty_rmeAvailable() ? 5 : 4;
            int sv = 0;
            const bool on = reasixty_uf1StartupView(&sv);
            f.toggle("uf1view", "Start the UF1 in a fixed view", on,
                     [](bool v) { reasixty_setUf1StartupView(v, v ? reasixty_uf1StartupViewNow() : 0); },
                     "Off: comes back up where you left it.");
            if (on) {
                static const char* const kSvName[5] = {"Plug-in", "DAW", "Meter", "Sends", "RME"};
                std::vector<Form::Option> views;
                for (int i = 0; i < svCount; ++i) views.push_back({kSvName[i]});
                f.combo("uf1view_which", "", sv, views, [](int v) { reasixty_setUf1StartupView(true, v); }, nullptr, 1);
            }
        }
        {
            int sb = 0;
            const bool on = reasixty_uf1StartupBank(&sb);
            f.toggle("uf1bank", "Start the UF1 on a fixed soft-key bank", on,
                     [](bool v) { reasixty_setUf1StartupBank(v, v ? reasixty_uf1SoftBank() : 0); },
                     "Off: comes back up on the bank you left it on.");
            if (on) {
                std::vector<Form::Option> banks;
                for (int i = 0; i < uf8::bindings::kUf1SoftBankCount; ++i) {
                    char nm[64] = {0};
                    reasixty_uf1BankDisplayName(i, /*mod*/ 0, nm, sizeof(nm));
                    char row[80];
                    snprintf(row, sizeof(row), "%d  %s", i + 1, nm);
                    banks.push_back({row});
                }
                f.combo("uf1bank_which", "", sb, banks, [](int v) { reasixty_setUf1StartupBank(true, v); }, nullptr, 1);
            }
        }
        f.toggle("uf1bankflash", "Announce the soft-key bank on the time display", reasixty_uf1BankNameFlash(),
                 [](bool v) { reasixty_setUf1BankNameFlash(v); });
    }

    f.section("Fixed lanes");
    f.toggle("laneskip", "Lane steps skip comp lanes", reasixty_laneSkipComp(), [](bool v) { reasixty_setLaneSkipComp(v); },
             "The wheel and the encoder walk the takes and pass over the comp lane.");
    f.toggle("lanebank", "UF8 Lanes mode shows the Lanes bank", reasixty_laneBringsBank(),
             [](bool v) { reasixty_setLaneBringsBank(v); },
             "While the UF8 encoder is in Lanes, the eight soft keys are the lanes\n"
             "of the selected track. Leaving the mode brings your bank back.");
    f.toggle("lanescrub", "Scrub while painting", reasixty_laneScrubPaint(), [](bool v) { reasixty_setLaneScrubPaint(v); },
             "Off: the cursor moves silently while you paint.");
    f.toggle("laneplay", "Play the stroke after painting", reasixty_lanePlayStroke(),
             [](bool v) { reasixty_setLanePlayStroke(v); },
             "REAPER plays the comp around what you painted, stops, and the\n"
             "cursor goes back to where you let go.");
    f.toggle("lanesnap", "Snap cuts to the grid", reasixty_laneSnapPaint(), [](bool v) { reasixty_setLaneSnapPaint(v); },
             "Painting and live comping cut on the nearest grid line.");
    f.number("laneplayaround", "Played before and after the stroke", reasixty_lanePlayAround(), 1,
             [](double v) { reasixty_setLanePlayAround(v); },
             "How much of the comp you hear around what you painted.", "s");
    f.number("laneleadin", "Cut lead-in", reasixty_laneLeadInMs(), 0, [](double v) { reasixty_setLaneLeadInMs(v); },
             "Every cut lands this much earlier, so the start of a word is not clipped.", "ms");

    f.section("Bindings");
    f.toggle("presspick", "Press on a surface selects it in Bindings", uf8::reasixty_bindingsPressPick(),
             [](bool v) { uf8::reasixty_setBindingsPressPick(v); },
             "While the Bindings page is open, pressing a button on a surface selects\n"
             "it there instead of running it. SHIFT and the Settings key still work.");

    f.section("Keyboard");
    f.toggle("altsnap", "Alt/Option + fader drag \xE2\x86\x92 snap back to original on release", reasixty_altDragSnapBack(),
             [](bool v) { reasixty_setAltDragSnapBack(v); });
    f.toggle("kbshift", "Keyboard Shift acts as Shift modifier", reasixty_keyboardShiftModifier(),
             [](bool v) { reasixty_setKeyboardShiftModifier(v); });
    f.toggle("kbcmd", "Keyboard Cmd (\xE2\x8C\x98) acts as Cmd modifier", reasixty_keyboardCmdModifier(),
             [](bool v) { reasixty_setKeyboardCmdModifier(v); });
    f.toggle("kbctrl", "Keyboard Ctrl acts as Ctrl modifier", reasixty_keyboardCtrlModifier(),
             [](bool v) { reasixty_setKeyboardCtrlModifier(v); });
}

} // namespace

UF8_WEBUI_FORM_MODEL(kBehaviourModel, "behaviour", describe)

} // namespace uf8::webui
