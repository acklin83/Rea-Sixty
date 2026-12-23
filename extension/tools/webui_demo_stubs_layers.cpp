// Stand-ins for webui/BindingsBackend_Layers.h, for tools/webui_demo.cpp and the
// pane tests: the UF8's layer row, a MIDI CC layer, the rows above the editor,
// the jog wheel's page, the menu of a control and dragging. Each keeps its
// value in memory, so a setter's effect shows in the next state.
//
// Presets, read once (webui_demo's key=value arguments):
//   bindings_demo_cc=1          the UF8's edited layer is a MIDI CC layer
//   bindings_demo_jog=<mode>    the jog mode the UF1 is in (7 = the first of the user's own)
//   bindings_demo_pick=<slot>   in webui_demo_stubs.cpp: the control picked at the start
#include "reaper_plugin.h"
#include "reaper_plugin_functions.h"

#include "webui/BindingsBackend_Layers.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <vector>

namespace uf8::bindweb {

// webui_demo_stubs.cpp: the picked control and the open device (0 UF8, 1 UC1, 2 UF1).
std::string& demoSelection();
int          demoDevice();
bool         demoOnCcLayer();

namespace {

int presetInt(const char* key, int fallback)
{
    const char* v = GetExtState ? GetExtState("rea_sixty", key) : nullptr;
    return (v && *v) ? std::atoi(v) : fallback;
}
bool startsWith(const std::string& s, const char* prefix) { return s.rfind(prefix, 0) == 0; }
int  clampInt(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
// What a field of the page may hold here: cut to its length.
std::string cut(const std::string& text, int maxBytes) { return text.substr(0, static_cast<size_t>(maxBytes)); }

// ── the surfaces' views and modes ──
struct DemoModes {
    int view = 1;   // DAW
    int encMode = 0;
    std::vector<ModeEntry> enc = {{0, "Channel Select", true, false}, {1, "Nudge", true, false}, {2, "Mousewheel", false, false},
                                  {3, "Instance Cycle", true, false}, {4, "FX Cycle", true, false}, {6, "Markers", true, false},
                                  {7, "Bank by 1", true, false}, {15, "Lanes", true, false}};
    int jogMode = 0;
    // The seven built-in modes, then the user's own under the name typed, else "User N".
    std::vector<JogModeRow> jog;
    double pickSpeed = 4.0, fineDiv = 4.0, deadzone = 0.0;
    double itemsStep = 8.0, envelopeStep = 0.01, fadeCurveStep = 0.05, fadeClosestView = 2.0, laneLoop = 4.0;
    bool   fadeFollow = true, fadeXfadeEditor = false;
    int    unit[7] = {1, 1, 2, 0, 0, 1, 0};
    double amount[7] = {0.02, 0.005, 1.0, 0.05, 0.0, 0.01, 0.0};
    bool   userRelative[8] = {};
    int    userDivider[8] = {1, 1, 1, 1, 1, 1, 1, 1};
};
DemoModes& demoM()
{
    static DemoModes m;
    static bool s_made = false;
    if (!s_made) {
        s_made = true;
        const char* const names[7] = {"Playhead", "Scrub", "Items", "Envelope", "Razor Edit", "Fades", "Lanes"};
        for (int i = 0; i < 15; ++i) {
            JogModeRow r;
            r.mode    = i;
            r.visible = i < 9;
            if (i < 7) r.name = names[i];
            else {
                r.user = true;
                r.hint = "User " + std::to_string(i - 6);
                r.name = r.hint;
            }
            m.jog.push_back(r);
        }
        m.jogMode = clampInt(presetInt("bindings_demo_jog", 0), 0, 14);
    }
    return m;
}
JogModeRow* jogRow(int mode)
{
    for (JogModeRow& r : demoM().jog)
        if (r.mode == mode) return &r;
    return nullptr;
}
std::string jogName(const JogModeRow& r) { return (r.user && !r.userName.empty()) ? r.userName : r.name; }

bool viewRowShown()
{
    const std::string& s = demoSelection();
    return demoDevice() == 2 && (s == "uf1_channel_softkey" || s == "uf1_5_to_8" || s == "uf1_arrow_left" || s == "uf1_arrow_right");
}
bool encRowShown()
{
    const std::string& s = demoSelection();
    return demoDevice() == 0 && !demoOnCcLayer() && (startsWith(s, "zoom_") || s == "channel_push");
}
bool jogRowShown()
{
    const std::string& s = demoSelection();
    return demoDevice() == 2 && (s == "uf1_jog" || startsWith(s, "uf1_nav_"));
}
bool onJogWheel() { return demoDevice() == 2 && demoSelection() == "uf1_jog"; }
int  liveUserSlot() { return (onJogWheel() && demoM().jogMode >= 7) ? demoM().jogMode - 7 : -1; }
bool hasTimeAxis(int mode) { return mode != 4 && mode != 6 && mode < 7; }

// ── a MIDI CC layer ──
struct DemoControl {
    int         channel = 0, number = -1, behaviour = 0, colour = 0;
    bool        hiRes = false;
    std::string name;
};
// Kinds as the extension counts them: 0 fader, 1 V-Pot, 2 V-Pot push, 3 soft-key, 4 send/plug-in key, 5 foot switch.
// ⇨ The three layers are of ONE kind here (in the extension each has its own):
// a walk that presses "Layer 2" stays in the CC editor and goes on through it.
struct DemoCc {
    int  layer = 0;
    bool cc = false;
    std::map<std::string, bool> outputs = {{"", true}, {"IAC Driver Bus 1", false}, {"Old Synth", true}};
    std::string input;
    bool follow = true;
    int  defaultChannel = 1;
    std::vector<std::string> presets = {"Strings", "Drawbars"};
    int  preset = -1;
    int  page = 0, kind = 0, index = 0;
    std::map<int, DemoControl> controls;   // by page * 1000 + kind * 10 + index
};
// The factory set's look: eight faders on CC 1, 11, 7 ... with names, the V-Pots
// on pan, one soft-key on sustain.
void factorySet(std::map<int, DemoControl>& controls)
{
    controls.clear();
    const int   ccs[8]   = {1, 11, 7, 2, 21, 22, 23, 24};
    const char* names[8] = {"Mod", "Expr", "Volume", "Breath", "", "", "", ""};
    for (int i = 0; i < 8; ++i) {
        DemoControl& f = controls[i];
        f.number = ccs[i];
        f.name   = names[i];
        f.colour = i % 8;
        DemoControl& v = controls[10 + i];
        v.number = 10;
        v.name   = "Pan";
        v.colour = 4;
    }
    controls[30].number = 64;
    controls[30].name   = "Sustain";
    controls[30].colour = 3;
}
DemoCc& demoC()
{
    static DemoCc c;
    static bool s_made = false;
    if (!s_made) {
        s_made = true;
        c.cc = presetInt("bindings_demo_cc", 0) != 0;
        factorySet(c.controls);
    }
    return c;
}
const int kCcColours[8] = {0xFF0000, 0xFF8000, 0xFFFF00, 0x00FF00, 0x00FFFF, 0x0000FF, 0xFF00FF, 0xFFFFFF};
int  countOf(int kind) { return kind == 5 ? 2 : 8; }
bool isKey(int kind) { return kind == 2 || kind == 3 || kind == 5; }
bool hasColour(int kind) { return kind != 2 && kind != 5; }
DemoControl& controlAt(int page, int kind, int index) { return demoC().controls[page * 1000 + kind * 10 + index]; }
DemoControl* picked()
{
    DemoCc& c = demoC();
    return demoOnCcLayer() ? &controlAt(c.page, c.kind, c.index) : nullptr;
}
std::string trimmed(std::string s)
{
    while (!s.empty() && s.back() == ' ') s.pop_back();
    while (!s.empty() && s.front() == ' ') s.erase(s.begin());
    return s;
}

// ── the menu and dragging ──
std::string g_menuSlot;
bool        g_clipboard = false;
// The family a control drags in, 0 = none: as the extension's schematics have them.
int familyOf(const std::string& slot)
{
    if (startsWith(slot, "auto_")) return 1;
    if (startsWith(slot, "send_plugin_")) return 2;
    if (slot == "uc1_encoder_1" || slot == "uc1_encoder_2") return 3;
    if (slot == "uc1_magnifier" || slot == "uc1_btn_360" || slot == "uc1_encoder_2_push") return 4;
    if (slot == "uf1_sec_left" || slot == "uf1_sec_right" || slot == "uf1_cycle" || slot == "uf1_click" || slot == "uf1_sec_key_1"
        || slot == "uf1_sec_key_2")
        return 5;
    if (slot == "uf1_rwd" || slot == "uf1_ffw" || slot == "uf1_stop" || slot == "uf1_play" || slot == "uf1_rec") return 6;
    if (slot == "uf1_foot_1" || slot == "uf1_foot_2") return 7;
    if (startsWith(slot, "uf1_nav_")) return 8;
    if (startsWith(slot, "top_soft_")) return 100;
    return 0;
}
int deviceOf(const std::string& slot) { return startsWith(slot, "uc1_") ? 1 : startsWith(slot, "uf1_") ? 2 : 0; }
// What shown() of webui_demo_stubs.cpp draws as bound, among the keys that drag.
bool demoBound(const std::string& slot)
{
    static const char* const kBound[] = {"auto_read", "auto_write", "send_plugin_1", "send_plugin_2", "uc1_btn_360", "uc1_encoder_1",
                                         "uc1_encoder_2", "uc1_encoder_2_push", "uf1_play", "uf1_stop", "uf1_rec", "uf1_rwd", "uf1_ffw",
                                         "uf1_nav_up", "uf1_nav_down", "uf1_nav_left", "uf1_nav_right", "uf1_nav_centre", "uf1_sec_left",
                                         "uf1_sec_right", "top_soft_1", "top_soft_2", "top_soft_3", "top_soft_5", "top_soft_6",
                                         "top_soft_7", "top_soft_8"};
    for (const char* b : kBound)
        if (slot == b) return true;
    return false;
}
const char* const kDragSlots[] = {
    "auto_off", "auto_read", "auto_write", "auto_trim", "auto_latch", "auto_touch", "send_plugin_1", "send_plugin_2", "send_plugin_3",
    "send_plugin_4", "send_plugin_5", "send_plugin_6", "send_plugin_7", "send_plugin_8", "top_soft_1", "top_soft_2", "top_soft_3",
    "top_soft_4", "top_soft_5", "top_soft_6", "top_soft_7", "top_soft_8", "uc1_encoder_1", "uc1_encoder_2", "uc1_magnifier",
    "uc1_btn_360", "uc1_encoder_2_push", "uf1_sec_left", "uf1_sec_right", "uf1_cycle", "uf1_click", "uf1_sec_key_1", "uf1_sec_key_2",
    "uf1_rwd", "uf1_ffw", "uf1_stop", "uf1_play", "uf1_rec", "uf1_foot_1", "uf1_foot_2", "uf1_nav_up", "uf1_nav_left",
    "uf1_nav_centre", "uf1_nav_right", "uf1_nav_down"};

} // namespace

bool demoOnCcLayer() { return demoC().cc; }

// ── the rows above the editor ──
ModeRows modeRows()
{
    DemoModes& m = demoM();
    ModeRows r;
    r.control = demoSelection();
    if (viewRowShown()) {
        r.viewShown = true;
        r.views     = {{"Plugin", 0}, {"DAW", 1}, {"Meter", 2}, {"Sends", 3}};
        r.view      = m.view;
    }
    if (encRowShown()) {
        r.encShown = true;
        r.encTip   = "The zoom pad and ENC PUSH have their own bindings in every encoder mode. Switching here switches the UF8.";
        for (ModeEntry e : m.enc) {
            e.current = e.mode == m.encMode;
            if (e.current) r.encName = e.name;
            r.encModes.push_back(e);
        }
    }
    if (jogRowShown()) {
        r.jogShown = true;
        for (const JogModeRow& j : m.jog) {
            const bool current = j.mode == m.jogMode;
            if (current) r.jogName = jogName(j);
            r.jogModes.push_back({j.mode, jogName(j), j.visible, current});
        }
    }
    return r;
}
void setUf1View(int view) { if (viewRowShown() && view >= 0 && view < 4) demoM().view = view; }
void setUf8EncoderMode(int mode)
{
    if (!encRowShown()) return;
    for (const ModeEntry& e : demoM().enc)
        if (e.mode == mode) demoM().encMode = mode;
}
void setUf8EncoderModeVisible(int mode, bool on)
{
    if (!encRowShown()) return;
    for (ModeEntry& e : demoM().enc)
        if (e.mode == mode) e.visible = on;
}
void setUf1JogMode(int mode)
{
    // A mode that is ticked off is not picked.
    if (JogModeRow* r = jogRowShown() ? jogRow(mode) : nullptr; r && r->visible) demoM().jogMode = mode;
}
void setUf1JogModeVisible(int mode, bool on) { if (JogModeRow* r = jogRowShown() ? jogRow(mode) : nullptr) r->visible = on; }

// ── the UF8's layer row ──
LayerRow layerRow() { return {demoC().layer, demoOnCcLayer()}; }
void setLayerCc(bool cc) { demoC().cc = cc; }
void pressLayerKey(int layer) { if (demoOnCcLayer() && layer >= 0 && layer < 3) demoC().layer = layer; }

// ── the MIDI CC layer's editor ──
CcEditor ccEditor()
{
    DemoCc& c = demoC();
    CcEditor e;
    if (!demoOnCcLayer()) return e;
    e.outputs.push_back({"REAPER (virtual MIDI keyboard)", "", c.outputs[""], "Tracks whose input is the virtual MIDI keyboard receive and record it."});
    e.outputs.push_back({"IAC Driver Bus 1", "IAC Driver Bus 1", c.outputs["IAC Driver Bus 1"], ""});
    // A stored device that is gone: listed while it is ticked.
    if (c.outputs["Old Synth"]) e.outputs.push_back({"Old Synth (offline)", "Old Synth", true, ""});
    e.inputs = {{"(none)", ""}, {"IAC Driver Bus 1", "IAC Driver Bus 1"}, {"Keystation 61", "Keystation 61"}};
    e.input  = c.input;
    if (c.input == "Keystation 61") e.inputStatus = "Not connected.";
    e.follow         = c.follow;
    e.defaultChannel = c.defaultChannel;
    e.presets        = c.presets;
    e.preset         = c.preset;
    e.pages          = {" V-POT ", " 1 ", " 2 ", " 3 ", " 4 ", " 5 "};
    e.page           = c.page;
    static const struct { const char* name; int kind; } kRows[] = {{"Soft-key", 3}, {"V-Pot", 1}, {"V-Pot push", 2},
                                                                   {"Send/plug-in", 4}, {"Fader", 0}, {"Foot", 5}};
    for (const auto& row : kRows) {
        CcRow r;
        r.name = row.name;
        r.kind = row.kind;
        for (int i = 0; i < countOf(row.kind); ++i) {
            const DemoControl& k = controlAt(c.page, row.kind, i);
            CcCell cell;
            cell.label    = k.number < 0 ? "-" : !k.name.empty() ? k.name : "CC " + std::to_string(k.number);
            cell.selected = c.kind == row.kind && c.index == i;
            cell.tint     = (k.number >= 0 && hasColour(row.kind)) ? kCcColours[k.colour] : -1;
            r.cells.push_back(cell);
        }
        e.rows.push_back(r);
    }
    static const char* const kKinds[6] = {"Fader", "V-Pot", "V-Pot push", "Soft-key", "Send/plug-in key", "Foot switch"};
    const DemoControl& k = controlAt(c.page, c.kind, c.index);
    e.pickedKind  = c.kind;
    e.pickedIndex = c.index;
    e.header      = std::string(kKinds[c.kind]) + " " + std::to_string(c.index + 1) + ", page " + trimmed(e.pages[static_cast<size_t>(c.page)]);
    e.channel     = k.channel;
    e.numberLabel = c.kind == 4 ? "Program" : "CC number";
    e.number      = k.number;
    if (c.kind == 0) {
        const bool offered = k.number >= 0 && k.number <= 31;
        e.hiRes     = offered ? 1 : 2;
        e.hiResText = offered ? "14 bit (CC " + std::to_string(k.number) + " and CC " + std::to_string(k.number + 32) + ")"
                              : "14 bit: only CC 0 to 31";
        e.hiResOn   = k.hiRes;
    }
    if (isKey(c.kind)) {
        e.behaviourShown = true;
        e.behaviour      = k.behaviour;
        e.behaviourTip   = k.behaviour == 1 ? "127 while held, 0 on release." : "0 and 127 in turn.";
    }
    e.name = k.name;
    if (hasColour(c.kind)) {
        e.colourShown = true;
        if (c.kind == 1) e.colourTip = "Shown on SEL and the colour bar while FLIP puts the V-Pot on the fader.";
        e.colours.assign(kCcColours, kCcColours + 8);
        e.colour = k.colour;
    }
    return e;
}
void ccSetOutput(const std::string& name, bool on)
{
    if (demoOnCcLayer() && demoC().outputs.count(name)) demoC().outputs[name] = on;
}
void ccSetInput(const std::string& name)
{
    if (demoOnCcLayer() && (name.empty() || name == "IAC Driver Bus 1" || name == "Keystation 61")) demoC().input = name;
}
void ccSetFollow(bool on) { if (demoOnCcLayer()) demoC().follow = on; }
void ccSetDefaultChannel(int channel) { if (demoOnCcLayer()) demoC().defaultChannel = clampInt(channel, 1, 16); }
void ccPickPreset(int index)
{
    if (demoOnCcLayer() && index >= 0 && index < static_cast<int>(demoC().presets.size())) demoC().preset = index;
}
void ccLoadPreset() {}
void ccSavePreset() {}
void ccDeletePreset()
{
    DemoCc& c = demoC();
    if (!demoOnCcLayer() || c.preset < 0) return;
    c.presets.erase(c.presets.begin() + c.preset);
    c.preset = -1;
}
void ccDefault() { if (demoOnCcLayer()) factorySet(demoC().controls); }
bool ccPresetNameOk(const std::string& name) { return !trimmed(name).empty(); }
void ccSavePresetAs(const std::string& name)
{
    DemoCc& c = demoC();
    const std::string nm = trimmed(cut(name, kCcPresetMaxBytes));
    if (!demoOnCcLayer() || nm.empty()) return;
    if (std::find(c.presets.begin(), c.presets.end(), nm) == c.presets.end()) c.presets.push_back(nm);
}
void ccSetPage(int page) { if (demoOnCcLayer() && page >= 0 && page < 6) demoC().page = page; }
void ccPickCell(int kind, int index)
{
    if (!demoOnCcLayer() || kind < 0 || kind > 5 || index < 0 || index >= countOf(kind)) return;
    demoC().kind  = kind;
    demoC().index = index;
}
void ccSetChannel(int channel) { if (DemoControl* k = picked()) k->channel = clampInt(channel, 0, 16); }
void ccSetNumber(int number)
{
    if (DemoControl* k = picked()) {
        k->number = clampInt(number, -1, 127);
        if (k->number > 31) k->hiRes = false;
    }
}
void ccSetHiRes(bool on) { if (DemoControl* k = picked(); k && demoC().kind == 0 && k->number >= 0 && k->number <= 31) k->hiRes = on; }
void ccSetBehaviour(int behaviour) { if (DemoControl* k = picked(); k && isKey(demoC().kind) && (behaviour == 0 || behaviour == 1)) k->behaviour = behaviour; }
void ccSetName(const std::string& name) { if (DemoControl* k = picked()) k->name = cut(name, kCcNameMaxBytes); }
void ccSetColour(int colour) { if (DemoControl* k = picked(); k && hasColour(demoC().kind) && colour >= 0 && colour < 8) k->colour = colour; }

// ── the jog wheel's page ──
JogEditor jogEditor()
{
    DemoModes& m = demoM();
    JogEditor e;
    if (!onJogWheel()) return e;
    e.shown        = true;
    e.header       = "Editing: JOG";
    e.modes        = m.jog;
    e.faderTargets = {"Track", "Item volume", "Take volume", "Last touched parameter"};
    e.pickSpeed    = m.pickSpeed;
    e.fineDiv      = m.fineDiv;
    e.deadzone     = m.deadzone;
    const int live = m.jogMode;
    e.itemsShown    = live == 2;
    e.itemsStep     = m.itemsStep;
    e.envelopeShown = live == 3;
    e.envelopeStep  = m.envelopeStep;
    e.fadesShown      = live == 5;
    e.fadeCurveStep   = m.fadeCurveStep;
    e.fadeFollow      = m.fadeFollow;
    e.fadeClosestView = m.fadeClosestView;
    e.fadeXfadeEditor = m.fadeXfadeEditor;
    e.lanesShown = live == 6;
    e.laneLoop   = m.laneLoop;
    if (const int slot = liveUserSlot(); slot >= 0) {
        const JogModeRow* r = jogRow(live);
        e.userShown    = true;
        e.userHeader   = "Own jog mode " + std::to_string(slot + 1) + ": " + (r ? jogName(*r) : std::string());
        e.userRelative = m.userRelative[slot];
        e.divider      = m.userDivider[slot];
        e.leftAction   = "(no action)";
        e.rightAction  = slot == 0 ? "View: Scroll horizontally (MIDI CC relative/mousewheel)" : "(no action)";
        e.hiddenNote   = r && !r->visible;
    }
    if (hasTimeAxis(live)) {
        const JogModeRow* r = jogRow(live);
        e.unitShown = true;
        e.unitMode  = r ? r->name : std::string();
        e.unit      = m.unit[live];
        e.amount    = m.amount[live];
        e.amountDecimals = e.unit == 2 ? 2 : 4;
        e.amountUnit     = e.unit == 0 ? "s" : e.unit == 2 ? "grid" : "view";
    }
    return e;
}
void moveJogMode(int pos, int dir)
{
    std::vector<JogModeRow>& jog = demoM().jog;
    const int to = pos + dir;
    if (!onJogWheel() || (dir != -1 && dir != 1) || pos < 0 || to < 0 || pos >= static_cast<int>(jog.size())
        || to >= static_cast<int>(jog.size()))
        return;
    std::swap(jog[static_cast<size_t>(pos)], jog[static_cast<size_t>(to)]);
}
void setJogUserName(int mode, const std::string& name)
{
    if (JogModeRow* r = onJogWheel() ? jogRow(mode) : nullptr; r && r->user) r->userName = cut(name, kJogUserNameMaxBytes);
}
void setJogFaderTarget(int mode, int target)
{
    if (JogModeRow* r = onJogWheel() ? jogRow(mode) : nullptr; r && target >= 0 && target < 4) r->fader = target;
}
void setJogPickSpeed(double v) { if (onJogWheel()) demoM().pickSpeed = v; }
void setJogFineDiv(double v) { if (onJogWheel()) demoM().fineDiv = v; }
void setJogDeadzone(double v) { if (onJogWheel()) demoM().deadzone = v; }
void setJogItemsStep(double v) { if (onJogWheel() && demoM().jogMode == 2) demoM().itemsStep = v; }
void setJogEnvelopeStep(double v) { if (onJogWheel() && demoM().jogMode == 3) demoM().envelopeStep = v; }
void setJogFadeCurveStep(double v) { if (onJogWheel() && demoM().jogMode == 5) demoM().fadeCurveStep = v; }
void setJogFadeFollow(bool on) { if (onJogWheel() && demoM().jogMode == 5) demoM().fadeFollow = on; }
void setJogFadeClosestView(double v) { if (onJogWheel() && demoM().jogMode == 5 && demoM().fadeFollow) demoM().fadeClosestView = v; }
void setJogFadeXfadeEditor(bool on) { if (onJogWheel() && demoM().jogMode == 5) demoM().fadeXfadeEditor = on; }
void setJogLaneLoop(double v) { if (onJogWheel() && demoM().jogMode == 6) demoM().laneLoop = v; }
void setJogUserRelative(bool relative) { if (const int slot = liveUserSlot(); slot >= 0) demoM().userRelative[slot] = relative; }
void setJogUserDivider(int divider) { if (const int slot = liveUserSlot(); slot >= 0) demoM().userDivider[slot] = clampInt(divider, 1, 64); }
void editJogTurn(bool right)
{
    const int slot = liveUserSlot();
    if (slot < 0 || (!right && demoM().userRelative[slot])) return;
    demoSelection() = "uf1_jog_user" + std::to_string(slot + 1) + (right ? "_right" : "_left");
}
void setJogUnit(int unit)
{
    if (onJogWheel() && hasTimeAxis(demoM().jogMode) && unit >= 0 && unit <= 2) demoM().unit[demoM().jogMode] = unit;
}
void setJogAmount(double v) { if (onJogWheel() && hasTimeAxis(demoM().jogMode)) demoM().amount[demoM().jogMode] = v; }

// ── the menu of a control ──
bool openTileMenu(const std::string& slot, bool dial)
{
    g_menuSlot.clear();
    if (slot.empty() || slot == "uf1_jog" || slot == "uf1_scrub" || slot == "uf1_mode_fixed") return false;
    if (deviceOf(slot) != demoDevice() || (dial && deviceOf(slot) != 2)) return false;
    g_menuSlot = slot;
    return true;
}
TileMenu tileMenu()
{
    TileMenu m;
    if (g_menuSlot.empty() || deviceOf(g_menuSlot) != demoDevice()) return m;
    m.valid        = true;
    m.control      = g_menuSlot;
    m.pasteEnabled = g_clipboard && g_menuSlot != "vpot_bank" && !startsWith(g_menuSlot, "softkey_bank_");
    m.resetEnabled = !startsWith(g_menuSlot, "top_soft_") && !startsWith(g_menuSlot, "uf1_display_soft_");
    return m;
}
void tileMenuCopy() { if (tileMenu().valid) g_clipboard = true; }
void tileMenuPaste() {}
void tileMenuReset() {}

// ── dragging one control onto another ──
DragInfo dragInfo()
{
    DragInfo d;
    d.copyWithMeta = true;
    if (demoDevice() == 0 && demoOnCcLayer()) return d;
    for (const char* slot : kDragSlots) {
        if (deviceOf(slot) != demoDevice()) continue;
        DragTile t;
        t.slot     = slot;
        t.family   = familyOf(slot);
        t.canStart = demoBound(slot);
        const std::string what = t.family == 100 ? "Soft-Key " + std::string(slot).substr(9) : "binding";
        t.moveText = "Move " + what;
        t.copyText = "Copy " + what;
        d.tiles.push_back(t);
    }
    return d;
}
void dropTile(const std::string& from, const std::string& to, bool, bool)
{
    // The stand-in keeps no bindings to swap: the drop lands, and the target is picked.
    if (from == to || !familyOf(from) || familyOf(from) != familyOf(to) || !demoBound(from)) return;
    if (deviceOf(from) != demoDevice() || deviceOf(to) != demoDevice()) return;
    demoSelection() = to;
}

} // namespace uf8::bindweb
