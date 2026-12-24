// The Modes pane of the web settings window: its tabs, and the five whose
// controls the ImGui pane draws inline (SettingsScreen::drawModes): AUTO,
// FX / Cycle, REC, NAV and Nudge. Control for control, with its conditions,
// arranged in cards as in the mockup Frank approved (23.12.2026).
//
// Dynamount is Model_Modes_Dyna.cpp, Hue Model_Modes_Hue.cpp, OBS Model_Modes_Obs.cpp.
//
// The open tab is the one the ImGui pane remembers (ExtState modes_subtab), so
// both windows open Modes where it was left.
#include "Model_Modes.h"

#include "reaper_plugin.h"
#include "reaper_plugin_functions.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>

bool        reasixty_settingsShowsDevice(int mask);
const char* reasixty_sp(const char* uk, const char* us);
void        reasixty_openUrl(const char* url);
// AUTO
bool reasixty_autoHideReadTrim();
void reasixty_setAutoHideReadTrim(bool hide);
bool reasixty_autoFillFromRight();
void reasixty_setAutoFillFromRight(bool fromRight);
int  reasixty_selsetAutoMode();     // -1 = off, 0..5 = REAPER's automation mode
void reasixty_setSelsetAutoMode(int mode);
int  reasixty_focusSetAutoMode();   // the same for the Focus Set
void reasixty_setFocusSetAutoMode(int mode);
// FX / Cycle
int  reasixty_cycleControlMask();
void reasixty_setCycleControlMask(int mask);
int  reasixty_cycleOpenMode();
void reasixty_setCycleOpenMode(int mode);
// REC
bool reasixty_recRmeEnabled();
void reasixty_setRecRmeEnabled(bool on);
bool reasixty_totalReaperPresent();
bool reasixty_openTotalReaperInReaPack();
bool reasixty_recVpotRotateGain();
void reasixty_setRecVpotRotateGain(bool on);
bool reasixty_recVpotShiftInputCh();
void reasixty_setRecVpotShiftInputCh(bool on);
int  reasixty_recVpotPush();
void reasixty_setRecVpotPush(int v);
int  reasixty_recCut();
void reasixty_setRecCut(int v);
int  reasixty_recSolo();
void reasixty_setRecSolo(int v);
bool reasixty_recUc1Enc2RotateGain();
void reasixty_setRecUc1Enc2RotateGain(bool on);
bool reasixty_recUc1Enc2ShiftInputCh();
void reasixty_setRecUc1Enc2ShiftInputCh(bool on);
int  reasixty_recUc1Enc2Push();
void reasixty_setRecUc1Enc2Push(int v);
int  reasixty_recUc1Cut();
void reasixty_setRecUc1Cut(int v);
int  reasixty_recUc1Solo();
void reasixty_setRecUc1Solo(int v);
int  reasixty_recUc1Polarity();
void reasixty_setRecUc1Polarity(int v);
bool reasixty_recUf1RotateGain();
void reasixty_setRecUf1RotateGain(bool on);
bool reasixty_recUf1ShiftInputCh();
void reasixty_setRecUf1ShiftInputCh(bool on);
int  reasixty_recUf1VpotPush();
void reasixty_setRecUf1VpotPush(int v);
int  reasixty_recUf1Cut();
void reasixty_setRecUf1Cut(int v);
int  reasixty_recUf1Solo();
void reasixty_setRecUf1Solo(int v);
// NAV
int  reasixty_navUf8Mode();
void reasixty_setNavUf8Mode(int v);
int  reasixty_navUc1Mode();
void reasixty_setNavUc1Mode(int v);
extern "C" int reasixty_navUf1Mode();
void reasixty_setNavUf1Mode(int v);
extern "C" int reasixty_navUf8Show();
void reasixty_setNavUf8Show(bool on);
extern "C" int reasixty_navUc1Show();
void reasixty_setNavUc1Show(bool on);
extern "C" int reasixty_navUf1Show();
void reasixty_setNavUf1Show(bool on);
extern "C" int reasixty_navUf8Takeover();
void reasixty_setNavUf8Takeover(bool on);
extern "C" int reasixty_navUc1Takeover();
void reasixty_setNavUc1Takeover(bool on);
extern "C" int reasixty_navUf1Takeover();
void reasixty_setNavUf1Takeover(bool on);
int  reasixty_navLowerRow();
void reasixty_setNavLowerRow(int v);
int  reasixty_navColorBar();
void reasixty_setNavColorBar(int v);
extern "C" int reasixty_navUf8Push();
extern "C" int reasixty_navUf8PushShift();
extern "C" int reasixty_navUf8LongPress();
extern "C" int reasixty_navUc1Push();
extern "C" int reasixty_navUc1PushShift();
extern "C" int reasixty_navUc1LongPress();
extern "C" int reasixty_navUf1Push();
extern "C" int reasixty_navUf1PushShift();
extern "C" int reasixty_navUf1LongPress();
void reasixty_setNavUf8Push(int v);
void reasixty_setNavUf8PushShift(int v);
void reasixty_setNavUf8LongPress(int v);
void reasixty_setNavUc1Push(int v);
void reasixty_setNavUc1PushShift(int v);
void reasixty_setNavUc1LongPress(int v);
void reasixty_setNavUf1Push(int v);
void reasixty_setNavUf1PushShift(int v);
void reasixty_setNavUf1LongPress(int v);
int  reasixty_navRegionPress();
void reasixty_setNavRegionPress(int v);
bool reasixty_navAutoFollow();
void reasixty_setNavAutoFollow(bool follow);
// Nudge
int    reasixty_nudgeUnit();
void   reasixty_setNudgeUnit(int v);
double reasixty_nudgeAmount();
void   reasixty_setNudgeAmount(double v);

namespace uf8 {
// SettingsScreen.cpp: every key that fires the builtin, "" = bound nowhere.
std::string settingsBoundKeysText(const char* builtinName);
} // namespace uf8

namespace uf8::webui {

namespace {

// Same bit order as main.cpp's kSeenUf8/Uc1/Uf1 and the search index (SettingsRail.cpp).
constexpr int kDevUf8 = 0b001, kDevUc1 = 0b010, kDevUf1 = 0b100;
bool showsDev(int mask) { return reasixty_settingsShowsDevice(mask); }

// ── The tabs ──────────────────────────────────────────────────────────────────

// The order is the stored index (ExtState modes_subtab). `moved`: its controls
// are in this window.
struct Tab {
    const char* name;
    bool        moved;
};
const Tab kTabs[] = {
    {"AUTO", true}, {"FX / Cycle", true}, {"REC", true}, {"NAV", true},
    {"Nudge", true}, {"Dynamount", true}, {"Hue", true}, {"OBS", true},
};
constexpr int kTabCount = static_cast<int>(sizeof(kTabs) / sizeof(kTabs[0]));

int g_tab = -1;   // -1: not read from the ExtState yet

int currentTab()
{
    if (g_tab < 0) {
        const char* saved = GetExtState ? GetExtState("rea_sixty", "modes_subtab") : nullptr;
        g_tab = (saved && *saved) ? atoi(saved) : 0;
        if (g_tab < 0 || g_tab >= kTabCount || !kTabs[g_tab].moved) g_tab = 0;
    }
    return g_tab;
}

void setTab(int i)
{
    g_tab = i;
    char buf[8];
    snprintf(buf, sizeof(buf), "%d", i);
    if (SetExtState) SetExtState("rea_sixty", "modes_subtab", buf, /*persist*/ true);
}

// ── AUTO ──────────────────────────────────────────────────────────────────────

const std::vector<Form::Option> kAutoModes = {
    {"None"}, {"Trim/Off"}, {"Read"}, {"Touch"}, {"Write"}, {"Latch"}, {"Latch Preview"},
};
// -1 = None, 0..5 = REAPER's automation mode: the list's index is one more.
int autoModeIndex(int mode) { return (mode < 0 || mode > 5) ? 0 : mode + 1; }

void tabAuto(Form& f)
{
    f.columns(2);
    f.section("");
    f.toggle("hideread", "Show only tracks armed for automation writing (hide Trim / Read)", reasixty_autoHideReadTrim(),
             [](bool v) { reasixty_setAutoHideReadTrim(v); });
    f.note("  Active only while AUTO Selection Mode is engaged. Touch / "
           "Write / Latch / Latch-Preview tracks remain visible.");
    f.radio("fill", "", reasixty_autoFillFromRight() ? 1 : 0, {"Fill from left", "Fill from right"},
            [](int v) { reasixty_setAutoFillFromRight(v == 1); });
    f.note("  When fewer visible tracks than the 8 hardware strips, choose "
           "which side they collect on. Project order is preserved either "
           "way. Active only while AUTO Selection Mode is engaged.");

    f.section("");
    // Whenever a Selection Set is recalled, its tracks switch to this mode;
    // when it is deactivated, they go back to Trim/Read.
    f.combo("selsetauto", "Selection-Set Auto-Mode:", autoModeIndex(reasixty_selsetAutoMode()), kAutoModes,
            [](int v) { reasixty_setSelsetAutoMode(v - 1); });
    f.note("  When a Selection Set is recalled, its member tracks are "
           "forced into this REAPER automation mode. Deactivating the set "
           "reverts those tracks to Trim/Read (mode 0). None = disabled.");
    f.combo("focusauto", "Focus-Set Auto-Mode:", autoModeIndex(reasixty_focusSetAutoMode()), kAutoModes,
            [](int v) { reasixty_setFocusSetAutoMode(v - 1); });
    f.note("  Same for the pinned Focus Set. None = leave modes untouched.");
}

// ── FX / Cycle ────────────────────────────────────────────────────────────────

void tabFxCycle(Form& f)
{
    f.columns(2);
    f.section("", nullptr, /*wide*/ true);
    f.text("Active only while SEL Mode is on FX Cycle or Instance Cycle. "
           "Pick which physical controls drive the cycle; the active FX "
           "opens in the chosen view (V-Pot push only).");

    // Bit 0 = V-Pots, 1 = UF8 Channel Encoder, 2 = UC1 Encoder 1, 3 = UC1
    // Encoder 2. A control that is not ticked keeps its own function.
    f.section("Controls (multi-select):");
    const int mask = reasixty_cycleControlMask();
    auto bit = [&](const char* id, const char* label, int b) {
        f.toggle(id, label, (mask & b) != 0, [mask, b](bool on) { reasixty_setCycleControlMask(on ? (mask | b) : (mask & ~b)); });
    };
    bit("ctl_vpots", "UF8 V-Pots (per-strip cycle)", 0x01);
    bit("ctl_uf8enc", "UF8 Channel Encoder", 0x02);
    bit("ctl_uc1enc1", "UC1 Encoder 1 (CHANNEL)", 0x04);
    bit("ctl_uc1enc2", "UC1 Encoder 2 (BC)", 0x08);
    f.note("  V-Pots cycle per-strip (each strip's own track). The three "
           "single encoders cycle the focused track and override their "
           "normal function while SEL Mode is engaged.");

    f.section("V-Pot push opens active FX as:");
    f.radio("open", "", reasixty_cycleOpenMode() == 1 ? 1 : 0, {"Floating window", "FX chain"},
            [](int v) { reasixty_setCycleOpenMode(v); });
}

// ── REC ───────────────────────────────────────────────────────────────────────

// The order is RecRmeAction's in main.cpp (None = 0, Toggle48V = 1, …).
const std::vector<Form::Option> kRecActions = {
    {"None"}, {"Toggle 48V phantom"}, {"Toggle pad"}, {"Toggle phase invert"}, {"Toggle AutoLevel"},
};
const char* const kInputChTip =
    "Changing the input channel is plain REAPER, so this one works in REC and\n"
    "REC + MON even without an RME interface. Preamp gain, 48V, pad and phase\n"
    "need TotalReaper.";

// What a control does: the list, then its name.
void recPicker(Form& f, const char* id, const char* label, int cur, void (*setter)(int))
{
    f.combo(id, "", std::clamp(cur, 0, static_cast<int>(kRecActions.size()) - 1), kRecActions, [setter](int v) { setter(v); });
    f.text(label, 0, /*same*/ true);
}

void tabRec(Form& f)
{
    f.section("", nullptr, /*wide*/ true);
    const bool rmeOn = reasixty_recRmeEnabled();
    f.toggle("rme", "Enable RME / TotalReaper integration", rmeOn, [](bool v) { reasixty_setRecRmeEnabled(v); });
    f.note("  Requires the TotalReaper extension.");
    // TotalReaper ships from the same ReaPack repository as Rea-Sixty; without
    // ReaPack the project page explains the install by hand.
    if (reasixty_totalReaperPresent()) {
        f.note("  TotalReaper detected.");
    } else {
        f.note("  TotalReaper not detected.");
        f.button("getreaper", "Get TotalReaper via ReaPack", [] {
            if (!reasixty_openTotalReaperInReaPack()) reasixty_openUrl("https://github.com/acklin83/TotalReaper");
        });
    }
    if (!rmeOn) return;

    // The per-strip half is the UF8's.
    if (showsDev(kDevUf8)) {
        f.section("");
        f.toggle("gainrot", "V-Pot rotation \xE2\x86\x92 Preamp gain \xC2\xB1" "1 dB", reasixty_recVpotRotateGain(),
                 [](bool v) { reasixty_setRecVpotRotateGain(v); });
        f.toggle("shiftin", "V-Pot rotation + Shift \xE2\x86\x92 Change input channel", reasixty_recVpotShiftInputCh(),
                 [](bool v) { reasixty_setRecVpotShiftInputCh(v); }, kInputChTip);
        recPicker(f, "push", "V-Pot push", reasixty_recVpotPush(), reasixty_setRecVpotPush);
        recPicker(f, "cut", "Cut button", reasixty_recCut(), reasixty_setRecCut);
        recPicker(f, "solo", "Solo button", reasixty_recSolo(), reasixty_setRecSolo);
    }
    // The UC1: the focused track (one strip, no banking).
    if (showsDev(kDevUc1)) {
        f.section("UC1 \xE2\x80\x94 focused track");
        f.toggle("uc1gainrot", "Encoder 2 rotation \xE2\x86\x92 Preamp gain \xC2\xB1" "1 dB", reasixty_recUc1Enc2RotateGain(),
                 [](bool v) { reasixty_setRecUc1Enc2RotateGain(v); });
        f.toggle("uc1shiftin", "Encoder 2 rotation + Shift \xE2\x86\x92 Change input channel", reasixty_recUc1Enc2ShiftInputCh(),
                 [](bool v) { reasixty_setRecUc1Enc2ShiftInputCh(v); }, kInputChTip);
        recPicker(f, "uc1push", "Encoder 2 push", reasixty_recUc1Enc2Push(), reasixty_setRecUc1Enc2Push);
        recPicker(f, "uc1cut", "Cut button", reasixty_recUc1Cut(), reasixty_setRecUc1Cut);
        recPicker(f, "uc1solo", "Solo button", reasixty_recUc1Solo(), reasixty_setRecUc1Solo);
        recPicker(f, "uc1pol", "Polarity button", reasixty_recUc1Polarity(), reasixty_setRecUc1Polarity);
    }
    // The UF1: the channel on its fader. The UC1's three, without Polarity.
    if (showsDev(kDevUf1)) {
        f.section("UF1 \xE2\x80\x94 channel on the fader");
        f.toggle("uf1gainrot", "Above-fader V-Pot rotation \xE2\x86\x92 Preamp gain \xC2\xB1" "1 dB", reasixty_recUf1RotateGain(),
                 [](bool v) { reasixty_setRecUf1RotateGain(v); });
        f.toggle("uf1shiftin", "Above-fader V-Pot rotation + Shift \xE2\x86\x92 Change input channel", reasixty_recUf1ShiftInputCh(),
                 [](bool v) { reasixty_setRecUf1ShiftInputCh(v); }, kInputChTip);
        recPicker(f, "uf1push", "V-Pot push", reasixty_recUf1VpotPush(), reasixty_setRecUf1VpotPush);
        recPicker(f, "uf1cut", "Cut button", reasixty_recUf1Cut(), reasixty_setRecUf1Cut);
        recPicker(f, "uf1solo", "Solo button", reasixty_recUf1Solo(), reasixty_setRecUf1Solo);
    }
}

// ── NAV ───────────────────────────────────────────────────────────────────────

const std::vector<Form::Option> kNavActions = {
    {"Jump + Drill"}, {"Jump only"}, {"Drill only"}, {"Back"}, {"Toggle View"}, {"Add marker at playhead"}, {"Disabled"},
};

void navMirror(Form& f, const char* builtinName, const char* friendly)
{
    const std::string where = uf8::settingsBoundKeysText(builtinName);
    f.bullet(std::string(friendly) + " \xE2\x80\x94 " + (where.empty() ? std::string("(unbound)") : where));
}

// "Shows": the display's switch and its mode in one list. "Off" is the switch,
// the entries after it are the modes, so no stored value changes its meaning.
void navShows(Form& f, const char* id, bool on, int mode, const std::vector<Form::Option>& entries, void (*setShow)(bool),
              void (*setMode)(int))
{
    const int cur = std::clamp(on ? mode + 1 : 0, 0, static_cast<int>(entries.size()) - 1);
    f.combo(id, "", cur, entries, [setShow, setMode](int i) {
        setShow(i != 0);
        if (i != 0) setMode(i - 1);
    });
}

void navAction(Form& f, const char* id, int cur, void (*setter)(int))
{
    f.cell();
    f.combo(id, "", std::clamp(cur, 0, static_cast<int>(kNavActions.size()) - 1), kNavActions, [setter](int v) { setter(v); });
}

void tabNav(Form& f)
{
    f.columns(2);
    f.section("Activation");
    f.text("Nav Mode is toggled via three bindable builtins. Assign any "
           "of these to a hardware button in Settings \xE2\x86\x92 Bindings:");
    navMirror(f, "marker_overlay_toggle", "Nav Mode (Markers & Regions): toggle");
    navMirror(f, "marker_overlay_markers_only_toggle", "Nav Mode: Markers only (no drill)");
    navMirror(f, "marker_overlay_regions_only_toggle", "Nav Mode: Regions only (no drill)");

    // One line per question, one column per surface.
    f.section("Per-surface");
    const int uc1Mode = reasixty_navUc1Mode();
    const int uf8Mode = reasixty_navUf8Mode();
    const int uf1Mode = reasixty_navUf1Mode();
    f.tableBegin({"", "UF8", "UC1", "UF1"});
    f.row();
    f.cell();
    f.text("Shows");
    // The UF8 has no "Mirror": it is the view the other two mirror.
    f.cell();
    navShows(f, "shows_uf8", reasixty_navUf8Show() != 0, uf8Mode, {{"Off"}, {"Regions"}, {"Markers"}}, reasixty_setNavUf8Show,
             reasixty_setNavUf8Mode);
    const std::vector<Form::Option> others = {{"Off"}, {"Mirror UF8"}, {"Regions"}, {"Markers"}, {"Markers in region"}};
    f.cell();
    navShows(f, "shows_uc1", reasixty_navUc1Show() != 0, uc1Mode, others, reasixty_setNavUc1Show, reasixty_setNavUc1Mode);
    f.cell();
    navShows(f, "shows_uf1", reasixty_navUf1Show() != 0, uf1Mode, others, reasixty_setNavUf1Show, reasixty_setNavUf1Mode);
    f.row();
    f.cell();
    f.text("Encoder drives Nav");
    f.cell();
    f.toggle("enc_uf8", "Channel encoder", reasixty_navUf8Takeover() != 0, [](bool v) { reasixty_setNavUf8Takeover(v); });
    f.cell();
    f.toggle("enc_uc1", "Encoder 2", reasixty_navUc1Takeover() != 0, [](bool v) { reasixty_setNavUc1Takeover(v); });
    f.cell();
    f.toggle("enc_uf1", "Channel encoder", reasixty_navUf1Takeover() != 0, [](bool v) { reasixty_setNavUf1Takeover(v); });
    f.tableEnd();

    f.section("UF8 strip display");
    f.text("Lower-row format:");
    f.radio("lowerrow", "", std::clamp(reasixty_navLowerRow(), 0, 2),
            {"Off (V-Pot value)", "Index (R03 / M07)", "Timecode (MM:SS)"}, [](int v) { reasixty_setNavLowerRow(v); });
    f.text(reasixty_sp("Colour-bar source:", "Color-bar source:"));
    {
        // Shown in this order; stored 0 = REAPER's marker colour, 2 = the track's, 1 = grey.
        static const int kStored[3] = {0, 2, 1};
        const int cb = reasixty_navColorBar();
        const int cur = (cb == 2) ? 1 : (cb == 1) ? 2 : 0;
        f.radio("colorbar", "", cur,
                {reasixty_sp("REAPER marker colour", "REAPER marker color"),
                 reasixty_sp("Keep track colour", "Keep track color"),
                 reasixty_sp("Force palette grey", "Force palette gray")},
                [](int v) { reasixty_setNavColorBar(kStored[v]); });
    }

    f.section("Encoder push actions");
    f.tableBegin({"", "UF8", "UC1", "UF1"});
    f.row();
    f.cell();
    f.text("Plain push");
    navAction(f, "push_uf8", reasixty_navUf8Push(), reasixty_setNavUf8Push);
    navAction(f, "push_uc1", reasixty_navUc1Push(), reasixty_setNavUc1Push);
    navAction(f, "push_uf1", reasixty_navUf1Push(), reasixty_setNavUf1Push);
    f.row();
    f.cell();
    f.text("Shift + push");
    navAction(f, "pshift_uf8", reasixty_navUf8PushShift(), reasixty_setNavUf8PushShift);
    navAction(f, "pshift_uc1", reasixty_navUc1PushShift(), reasixty_setNavUc1PushShift);
    navAction(f, "pshift_uf1", reasixty_navUf1PushShift(), reasixty_setNavUf1PushShift);
    f.row();
    f.cell();
    f.text("Long-press");
    navAction(f, "long_uf8", reasixty_navUf8LongPress(), reasixty_setNavUf8LongPress);
    navAction(f, "long_uc1", reasixty_navUc1LongPress(), reasixty_setNavUc1LongPress);
    navAction(f, "long_uf1", reasixty_navUf1LongPress(), reasixty_setNavUf1LongPress);
    f.tableEnd();
    // Names the columns an action does nothing in, or nobody sees why.
    if (uc1Mode != 0 || uf1Mode != 0) {
        const char* who = (uc1Mode != 0 && uf1Mode != 0) ? "UC1 and UF1" : (uc1Mode != 0) ? "UC1" : "UF1";
        f.note(std::string("Drill and Back do nothing on ") + who + ".");
    }

    f.section("Behaviour");
    // Always shown where there is a UF8: "Drill only" plus a surface with a list
    // of its own makes the UF8's soft-key do nothing, and this is the setting
    // that says so.
    if (showsDev(kDevUf8)) {
        f.text("Region press (UF8 top-soft-key):");
        const int rp = std::clamp(reasixty_navRegionPress(), 0, 2);
        f.radio("regionpress", "", rp, {"Jump + Drill", "Jump only", "Drill only"}, [](int v) { reasixty_setNavRegionPress(v); });
        // Only while a list really hangs on the UF8 (Markers in region).
        if (uc1Mode == 3 || uf1Mode == 3) {
            const std::string who = (uc1Mode == 3 && uf1Mode == 3) ? "UC1 and UF1" : (uc1Mode == 3) ? "UC1" : "UF1";
            if (rp == 2) f.warn("  Dead key: Drill only, and " + who + " is scoped to the drill.");
            else         f.note("  " + who + " is scoped to the region, so the drill stands down.");
        }
    }
    f.toggle("autofollow", "Auto-follow playhead / edit cursor", reasixty_navAutoFollow(),
             [](bool v) { reasixty_setNavAutoFollow(v); });
}

// ── Nudge ─────────────────────────────────────────────────────────────────────

void tabNudge(Form& f)
{
    f.columns(2);
    f.section("Playhead nudge step");
    f.text("Step size for the CHANNEL encoder in Nudge mode (encoder_nudge). "
           "One detent = one step.");

    // ApplyNudge's own units (0 ms, 1 s, 2 grid, 16 measures.beats, 17 samples,
    // 18 frames). "Grid" follows the project's grid.
    struct NudgeUnit {
        const char* label;
        int         unit;
    };
    static const NudgeUnit kNudgeUnits[] = {
        {"Milliseconds (ms)", 0}, {"Seconds", 1}, {"Grid", 2}, {"Bars (measures.beats)", 16}, {"Samples", 17}, {"Frames", 18},
    };
    constexpr int kNudgeUnitCount = static_cast<int>(sizeof(kNudgeUnits) / sizeof(kNudgeUnits[0]));
    const int curUnit = reasixty_nudgeUnit();
    int curIdx = 0;
    for (int i = 0; i < kNudgeUnitCount; ++i)
        if (kNudgeUnits[i].unit == curUnit) {
            curIdx = i;
            break;
        }
    std::vector<Form::Option> units;
    for (const NudgeUnit& u : kNudgeUnits) units.push_back({u.label});
    f.combo("unit", "Unit", curIdx, units, [](int v) { reasixty_setNudgeUnit(kNudgeUnits[v].unit); });

    f.text("Amount per detent");
    f.number("amount", "", reasixty_nudgeAmount(), /*as short as it goes*/ -1,
             [](double v) { reasixty_setNudgeAmount(v < 0.0 ? 0.0 : v); }, nullptr, nullptr, 0, /*same*/ true);
    f.text(kNudgeUnits[curIdx].label, 0, /*same*/ true);
}

void describe(Form& f)
{
    std::vector<Form::Option> names;
    for (const Tab& t : kTabs) names.push_back({t.name, !t.moved});
    const int tab = currentTab();
    f.tabs("tab", tab, names, [](int v) { setTab(v); });
    if (f.done()) return;
    switch (tab) {
        case 0: tabAuto(f); break;
        case 1: tabFxCycle(f); break;
        case 2: tabRec(f); break;
        case 3: tabNav(f); break;
        case 4: tabNudge(f); break;
        case 5: modesTabDyna(f); break;
        case 6: modesTabHue(f); break;
        case 7: modesTabObs(f); break;
        default: break;
    }
}

} // namespace

UF8_WEBUI_FORM_MODEL(kModesModel, "modes", describe)

} // namespace uf8::webui
