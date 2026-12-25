// Stand-ins for the soft-keys of the Bindings pane (webui/BindingsBackend_SoftKeys.h),
// for tools/webui_demo.cpp and the pane test: nine sets of six banks for a UF8
// and ten banks for a UF1, kept in memory, with a few names, keys and presets
// to look at. A setter's effect shows in the next state; nothing reaches a
// surface. A soft-key's action is edited by webui_demo_stubs.cpp's slot and
// step functions, which find its slot here (demoSoftSlot).
//
// The pane opens on a UF8 soft-key (a UF1 one on the UF1's tab), so its matrix
// and an editor are there to look at. On webui_demo's command line:
//   debug_bindings_pick=<tab>:<name>   another control to open on
//   debug_bindings_set=1               the Shift set
//   debug_bindings_open=<id>           a menu or a dialog open from the start:
//                                      skmenu, u1menu, skd:save, u1d:recall, …
#include "reaper_plugin.h"
#include "reaper_plugin_functions.h"

#include "webui/BindingsBackend_SoftKeys.h"
#include "webui/WebUiModel.h"

#include <cstdio>
#include <cstdlib>
#include <map>
#include <utility>
#include <string>
#include <vector>

namespace uf8::bindweb {

// What webui_demo_stubs.cpp and this file have of each other.
Step               demoNewStep();                 // a step that does nothing, with its lists
const std::string& demoCaptureRow();              // the macro row that listens: "control|gesture|mod|step|row"
Slot*              demoSoftSlot(const SlotAddr& at);
void               demoSoftCaptured(const std::string& row, const std::string& chord);

namespace {

const std::vector<int> kPalette = {0xFF0000, 0xFF8000, 0xFFFF00, 0x00FF00, 0x00FFFF, 0x0000FF, 0x8000FF, 0xFF00FF, 0xFF0080, 0xFFFFFF};
const char* const kBankNames[6] = {"V-POT", "Soft 1", "Soft 2", "Soft 3", "Soft 4", "Soft 5"};
const char* const kSetNames[2]  = {"Plain", "Shift"};

// The kinds of dynamic bank, in the order the menus list them.
constexpr int kKindCount = 14;
constexpr int kFx = 1, kGroups = 2, kColours = 3, kDyna = 8, kSnapshots = 10, kLayouts = 11, kSelSets = 12, kLanes = 13;
const char* const kKindLabel[kKindCount] = {
    "Off (static slots)", "FX (focused track)", "Parameter Groups", "Track Colours", "CS / BC Favourites", "CS Favourites",
    "BC Favourites", "Hue Scenes", "DynaMount Presets", "OBS Scenes", "TotalMix Snapshots", "TotalMix Layouts", "Selection Sets", "Lanes",
};
const char* const kKindUf8Cell[kKindCount] = {"", "FX", "Groups", "Colours", "Favourites", "CS Favourites", "BC Favourites", "Hue",
                                              "DynaMount", "OBS", "Snapshots", "Layouts", "Sel Sets", "Lanes"};
const char* const kKindUf1Head[kKindCount] = {"", "EFFECTS", "GROUPS", "COLOURS", "FAVS", "CS FAVS", "BC FAVS", "HUE",
                                              "DYNA", "OBS", "SNAPSHOTS", "LAYOUTS", "SETS", "LANES"};
const char* const kKindUf1Cell[kKindCount] = {"", "FX", "GROUPS", "COLOURS", "FAVS", "CS FAVS", "BC FAVS", "HUE",
                                              "DYNA", "OBS", "SNAPSHOTS", "LAYOUTS", "SETS", "LANES"};
// The slot editor's own order of them.
const int kSlotEditorKinds[kKindCount] = {0, 1, 2, 3, 4, 7, 8, 5, 6, 9, 10, 11, 12, 13};
const char* const kLaneGestures =
    "Key N is lane N of the selected track. Push plays the lane alone.\n"
    "Shift: the lane joins the lanes that play, or leaves them.\n"
    "Cmd: Comp here from this lane. On a track without lanes, key 1 turns them on.";
const char* const kDynaGestures =
    "Push drives the stands to the preset. Hold: store where they are now into "
    "an empty slot. Shift: store over. Ctrl: clear the slot.";
const char* const kSelsetGestures =
    "Push recalls the set (press again to switch it off). Hold: store the "
    "REAPER selection into an empty slot. Shift: store over. Cmd: select "
    "the set's tracks. Ctrl: clear the slot.";

struct DemoKey {
    std::string label[2];
    Slot        slot[2];
    LedLook     act = {9, 0xFFFFFF, 2}, ina = {9, 0xFFFFFF, 1};   // the key's
    LedLook     shiftAct, shiftIna;                               // Shift's own, once it has claimed one
    bool        shiftOwn = false;
    int         behavior = 0;
    bool        showWhenEmpty = false;
};
struct DemoBank {
    std::string name[2];
    int         kind[2] = {0, 0};
    std::map<int, DemoKey> keys;
    LedLook     act[2] = {{9, 0xFFFFFF, 2}, {9, 0xFFFFFF, 2}}, ina[2] = {{9, 0xFFFFFF, 1}, {9, 0xFFFFFF, 1}};
    bool        shiftLedOwn = false;
};
struct DemoPreset {
    std::string name;
    bool        both = false;   // saved with a Shift bank
};
struct Demo {
    int         mod = 0;
    int         set = 1, bank = 1;    // the UF8 bank the surface is on
    int         u1bank = 0;           // the UF1's
    std::string setName[10];
    DemoBank    uf8[10][6];           // by the set's number, 1 to 9
    DemoBank    uf1[10];
    int         pageCtrl = 1;
    int         fxOp[5] = {1, 2, 3, 0, 4}, pgOp[5] = {1, 2, 0, 0, 0};
    int         colour[8] = {0xFF0000, 0xFF8000, 0xFFFF00, 0x00FF00, 0x00FFFF, 0x0000FF, 0xFF00FF, 0xFF0080};
    std::string colourName[8] = {"Drums", "Bass", "", "Guitars", "", "Keys", "Vox", ""};
    // A name being typed, and what the menu is about.
    int         renSet = 0, renBank = -1, renMod = -1;
    std::string renText;
    int         u1Ren = -1, u1RenMod = -1;
    std::string u1RenText;
    int         menuSet = 0, menuBank = -1;
    bool        menuFilled = false;
    int         u1Menu = -1, u1MenuMod = 0;
    bool        u1MenuFilled = false;
    // Per surface: the clipboard and the presets.
    bool        clipFull[2] = {false, false}, clipBoth[2] = {false, false};
    std::string clipLabel[2];
    DemoBank    clip[2];
    std::vector<DemoPreset> presets[2];
};

bool slotHasAction(const Slot& s) { return s.steps.size() > 1 || (!s.steps.empty() && s.steps.front().type != 0); }
Slot emptySlot()
{
    Slot s;
    s.steps = {demoNewStep()};
    return s;
}
DemoKey& keyOf(DemoBank& b, int slot)
{
    auto it = b.keys.find(slot);
    if (it != b.keys.end()) return it->second;
    DemoKey k;
    k.slot[0] = emptySlot();
    k.slot[1] = emptySlot();
    return b.keys.emplace(slot, k).first->second;
}
void bindKey(DemoBank& b, int slot, const char* label, const char* builtin, const char* builtinName)
{
    DemoKey& k = keyOf(b, slot);
    k.label[0] = label;
    Step& st = k.slot[0].steps.front();
    st.type        = 3;
    st.builtin     = builtin;
    st.builtinName = builtinName;
    k.slot[0].empty = false;
}

Demo& demo()
{
    static Demo d;
    static bool s_seeded = false;
    if (s_seeded) return d;
    s_seeded = true;
    d.setName[1] = "Mix";
    d.setName[2] = "Edit";
    // Set 1: a named bank, the keys the UF8's displays show, and a dynamic one.
    d.uf8[1][0].name[0] = "Transport";
    bindKey(d.uf8[1][0], 0, "Play", "bank_left", "Bank left");
    DemoBank& soft1 = d.uf8[1][1];
    const char* const labels[8] = {"Undo", "Record", "Save", "", "Click", "Loop", "Markers", "Render"};
    for (int i = 0; i < 8; ++i)
        if (*labels[i]) bindKey(soft1, i, labels[i], "flip_toggle", "Flip faders and V-Pots");
    keyOf(soft1, 1).act = {0, 0xFF0000, 2};
    keyOf(soft1, 4).act = {5, 0x0000FF, 2};
    d.uf8[1][4].kind[0] = kFx;
    d.uf8[2][2].name[0] = "Mix keys";
    bindKey(d.uf8[2][2], 0, "Solo clr", "bank_right", "Bank right");
    // The UF1: two keys on bank 1, a named bank, a dynamic one.
    bindKey(d.uf1[0], 1, "Undo", "flip_toggle", "Flip faders and V-Pots");
    bindKey(d.uf1[0], 3, "Save", "bank_left", "Bank left");
    d.uf1[2].name[0] = "MIX KEYS";
    bindKey(d.uf1[2], 0, "Mute clr", "bank_right", "Bank right");
    d.uf1[4].kind[0] = kFx;
    d.presets[kBanksUf8] = {{"Drum compression", false}, {"Vocal chain", true}};
    d.presets[kBanksUf1] = {{"Mix keys", false}};
    return d;
}

// ---- where the pane is ----
// The picked control and what it is: a UF8 soft-key, a UF8 bank key, a UF1 soft-key.
struct Where {
    int         kind = 0;
    std::string control;
    int         slot = -1;   // the key of a soft-key
    int         cell = -1;   // the bank of a bank key
};
int numberAfter(const std::string& s, const char* prefix)
{
    const size_t n = std::string(prefix).size();
    return s.compare(0, n, prefix) == 0 ? std::atoi(s.c_str() + n) : 0;
}
Where where()
{
    const Editor e = editor();
    Where w;
    // A tab edits its own device's controls only.
    const int device = shown().device;
    if ((e.kind == 3 || e.kind == 4) && device != 0) return w;
    if (e.kind == 5 && device != 2) return w;
    w.kind    = e.kind;
    w.control = e.control;
    if (e.kind == 3)      w.slot = numberAfter(e.control, "top_soft_") - 1;
    else if (e.kind == 4) w.cell = e.control == "vpot_bank" ? 0 : numberAfter(e.control, "softkey_bank_");
    else if (e.kind == 5) w.slot = numberAfter(e.control, "uf1_display_soft_") - 1;
    return w;
}
void setToLayerQuick(int set, int& layer, int& quick)
{
    // Set 1 = Layer 1 Quick 3; 2-4 = Layer 2; 5-7 = Layer 3; 8 and 9 = SSL's two on Layer 1.
    if (set == 1)      { layer = 0; quick = 2; }
    else if (set <= 4) { layer = 1; quick = set - 2; }
    else if (set <= 7) { layer = 2; quick = set - 5; }
    else               { layer = 0; quick = set - 8; }
}
// A page the SSL plug-in fills: all six of the channel strip's, two of the bus compressor's.
bool sslFills(int set, int bank) { return set == 8 || (set == 9 && bank < 2); }
// Which keys of such a page carry a parameter of the plug-in.
bool sslKey(int set, int bank, int slot) { return sslFills(set, bank) && slot < 5; }

int effectiveKind(const DemoBank& b, int mod) { return b.kind[mod] ? b.kind[mod] : b.kind[0]; }
bool setHasContent(const DemoBank& b, int mod)
{
    if (!b.name[mod].empty() || b.kind[mod] != 0) return true;
    for (const auto& [slot, key] : b.keys)
        if (slotHasAction(key.slot[mod]) || !key.label[mod].empty()) return true;
    return false;
}
bool uf1Filled(const DemoBank& b, int mod) { return setHasContent(b, mod) || (mod == 0 && setHasContent(b, 1)); }
void clearSet(DemoBank& b, int mod)
{
    b.name[mod].clear();
    b.kind[mod] = 0;
    for (auto& [slot, key] : b.keys) {
        key.slot[mod] = emptySlot();
        key.label[mod].clear();
    }
}

std::string uf8Here(int set, int bank, int mod)
{
    char b[96];
    snprintf(b, sizeof(b), "Set %d, %s%s", set, kBankNames[bank], mod == 0 ? "" : " (Shift)");
    return b;
}
std::string uf1Here(int bank, int mod)
{
    char b[64];
    snprintf(b, sizeof(b), "Bank %d%s", bank + 1, mod == 0 ? "" : " (Shift)");
    return b;
}
DragText dragOf(const std::string& what) { return {"Move " + what, "Copy " + what}; }
ModSets sets()
{
    ModSets v;
    v.names   = {kSetNames[0], kSetNames[1]};
    v.current = demo().mod;
    return v;
}
std::string kindLabel(int kind, int mod) { return (kind == 0 && mod != 0) ? "Off (take Plain's bank)" : kKindLabel[kind]; }
// The TotalMix kinds only while one is what is set (no ORC here).
bool kindOffered(int kind, int cur) { return (kind != kSnapshots && kind != kLayouts) || kind == cur; }

// ---- a dynamic bank's settings ----
void kindSettings(DynSettings& v, int kind, bool setOwns, bool shiftOwn)
{
    Demo& d = demo();
    static const char* const kGesture[5] = {"Push", "+Shift", "+Cmd", "+Ctrl", "Long-press"};
    auto rows = [&](const int* op) {
        for (int g = 0; g < 5; ++g) {
            GestureRow r;
            r.name = kGesture[g];
            r.op   = op[g];
            if (setOwns && g >= 1 && g <= 3)
                r.blocked = std::string(kGesture[g]) + "   not on this bank: the modifier already got you to this bank";
            else if (shiftOwn && g == 1)
                r.blocked = std::string(kGesture[g]) + "   not on this bank: this bank's Shift set is a bank of its own";
            v.gestureRows.push_back(r);
        }
    };
    if (kind == kFx) {
        v.gestures     = 1;
        v.gesturesNote = "FX-key gestures (global \xE2\x80\x94 applies to every FX bank):";
        v.gestureOps   = {"(nothing)", "Focus FX (surface follows)", "Float/close FX window", "Bypass toggle", "FX solo (bypass others)",
                          "Offline toggle", "Delete FX", "Move FX up", "Move FX down"};
        rows(d.fxOp);
    } else if (kind == kGroups) {
        v.gestures         = 2;
        v.gesturesTip      = "Group-key gestures (global). The keys are the eight groups; a\nlit key means the focused track is in that one.";
        v.gesturesTipAfter = "Join / leave applies to every selected track. Names,\nmembership and the on/off flag are in Settings, Parameter\nGroups.";
        v.gestureOps       = {"(nothing)", "Join / leave the group", "Group on / off"};
        rows(d.pgOp);
    } else if (kind == kColours) {
        for (int i = 0; i < 8; ++i) v.colours.push_back({d.colour[i], d.colourName[i]});
    } else if (kind == kSelSets) {
        v.note = kSelsetGestures;
    }
}
int leftoverKeys(const DemoBank& b, int mod)
{
    if (effectiveKind(b, mod) == 0) return 0;
    int n = 0;
    for (const auto& [slot, key] : b.keys)
        if (slotHasAction(key.slot[1])) ++n;
    return n;
}
DynSettings uf8Settings(const DemoBank& b, int mod)
{
    Demo& d = demo();
    DynSettings v;
    const int kind = b.kind[mod];
    if (kind == kFx || kind == kLanes) {
        v.pageWith     = true;
        v.pageControls = {"(no paging \xE2\x80\x94 stays on 1-8)", "UF8 encoder", "UC1 Encoder 1", "UC1 Encoder 2",
                          "UF8 Bank \xE2\x97\x84 \xE2\x96\xBA"};
        v.pageControl  = d.pageCtrl;
        if (kind == kLanes) v.pageTip = kLaneGestures;
    }
    if (const int n = leftoverKeys(b, mod); n > 0) {
        char msg[220];
        snprintf(msg, sizeof(msg),
                 "%d of the 8 keys still carry a stored action under a held modifier. Those win over the computed key, label and "
                 "press both, so holding Shift here shows the old bank, not this one.", n);
        v.leftoverWarning = msg;
    }
    kindSettings(v, kind, mod != 0 && b.kind[mod] != 0, mod == 0 && b.kind[1] != 0);
    if (kind == kDyna) v.tip = kDynaGestures;
    return v;
}

// ---- a soft-key ----
SlotAddr uf8Addr(const Where& w)
{
    Demo& d = demo();
    SlotAddr at;
    at.control = w.control;
    at.store   = 1;
    at.mod     = d.mod;
    setToLayerQuick(d.set, at.layer, at.quick);
    at.bank = d.bank;
    at.slot = w.slot;
    return at;
}
SlotAddr uf1Addr(const Where& w)
{
    SlotAddr at;
    at.control = w.control;
    at.store   = 2;
    at.mod     = demo().mod;
    at.bank    = demo().u1bank;
    at.slot    = w.slot;
    return at;
}
bool sameAddr(const SlotAddr& a, const SlotAddr& b)
{
    return a.control == b.control && a.store == b.store && a.gesture == b.gesture && a.mod == b.mod && a.layer == b.layer
        && a.quick == b.quick && a.bank == b.bank && a.slot == b.slot;
}
// The key editor is there for the UF8 soft-key that is picked: not on a key the
// plug-in fixes, not over a bank that computes its keys.
bool uf8KeyShown(const Where& w)
{
    Demo& d = demo();
    if (w.kind != 3 || w.slot < 0 || w.slot > 7) return false;
    if (d.mod == 0 && sslKey(d.set, d.bank, w.slot)) return false;
    const DemoBank& b = d.uf8[d.set][d.bank];
    return !(effectiveKind(b, d.mod) != 0 && (d.mod == 0 || b.kind[d.mod] != 0));
}
bool uf1KeyShown(const Where& w)
{
    Demo& d = demo();
    return w.kind == 5 && w.slot >= 0 && w.slot < 4 && d.uf1[d.u1bank].kind[d.mod] == 0;
}
// The key a slot's address names, if the pane shows its editor right now.
DemoKey* keyAt(const SlotAddr& at)
{
    Demo& d = demo();
    const Where w = where();
    if (at.store == 1 && uf8KeyShown(w) && sameAddr(at, uf8Addr(w))) return &keyOf(d.uf8[d.set][d.bank], w.slot);
    if (at.store == 2 && uf1KeyShown(w) && sameAddr(at, uf1Addr(w))) return &keyOf(d.uf1[d.u1bank], w.slot);
    return nullptr;
}
std::string captureRow(const SlotAddr& at, size_t step, size_t row)
{
    return at.control + "|" + std::to_string(at.gesture) + "|" + std::to_string(at.mod) + "|" + std::to_string(step) + "|"
         + std::to_string(row);
}
KeyEdit keyView(DemoKey& k, const SlotAddr& at)
{
    Demo& d = demo();
    KeyEdit v;
    v.label     = k.label[d.mod];
    v.behaviors = {"Toggle (each press switches)", "Press (on while held)"};
    v.behavior  = k.behavior;
    // The choice is there for an action that can be held: here, any built-in.
    v.behaviorOffered = !k.slot[0].steps.empty() && k.slot[0].steps.front().type == 3;
    v.slot      = k.slot[d.mod];
    v.slot.addr = at;
    v.slot.name.clear();
    v.slot.summary.clear();
    for (size_t i = 0; i < v.slot.steps.size(); ++i)
        for (size_t r = 0; r < v.slot.steps[i].keys.size(); ++r)
            v.slot.steps[i].keys[r].listening = demoCaptureRow() == captureRow(at, i, r);
    const bool own = d.mod != 0 && k.shiftOwn;
    v.ledActive     = own ? k.shiftAct : k.act;
    v.ledInactive   = own ? k.shiftIna : k.ina;
    v.followOffered = own;
    v.showWhenEmpty = k.showWhenEmpty;
    v.palette       = kPalette;
    return v;
}
// The LED rows of the set that is edited: Shift claims its own with its first change.
LedLook* ledOf(DemoKey& k, bool active)
{
    if (demo().mod == 0) return active ? &k.act : &k.ina;
    if (!k.shiftOwn) {
        k.shiftOwn = true;
        k.shiftAct = k.act;
        k.shiftIna = k.ina;
    }
    return active ? &k.shiftAct : &k.shiftIna;
}

DemoBank* menuBank(int surface)
{
    Demo& d = demo();
    if (surface == kBanksUf8) return d.menuBank >= 0 ? &d.uf8[d.menuSet][d.menuBank] : nullptr;
    if (surface == kBanksUf1) return d.u1Menu >= 0 ? &d.uf1[d.u1Menu] : nullptr;
    return nullptr;
}
int menuMod(int surface) { return surface == kBanksUf8 ? demo().mod : demo().u1MenuMod; }
std::string menuHere(int surface)
{
    Demo& d = demo();
    return surface == kBanksUf8 ? uf8Here(d.menuSet, d.menuBank, d.mod) : uf1Here(d.u1Menu, d.u1MenuMod);
}
int keysOf(int surface) { return surface == kBanksUf8 ? 8 : 4; }
bool presetOk(int surface, int preset)
{
    return menuBank(surface) && preset >= 0 && preset < static_cast<int>(demo().presets[surface].size());
}
const char* const kFactoryUf8[5] = {"Encoder Modes  (Plain + Shift)", "Focus Set & Selsets  (Plain + Shift)", "Plug-in Ops",
                                    "Learn / Master", "Brightness"};
const char* const kFactoryUf1[6] = {"Jog Modes  (Plain + Shift)", "Plug-in Ops  (Plain + Shift)", "Focus Set  (Plain + Shift)",
                                    "Sticky Pot", "OBS", "Brightness  (Plain + Shift)"};
int factoryCount(int surface) { return surface == kBanksUf8 ? 5 : 6; }
std::string factoryLine(int surface, int i) { return surface == kBanksUf8 ? kFactoryUf8[i] : kFactoryUf1[i]; }
std::string factoryName(int surface, int i)
{
    const std::string line = factoryLine(surface, i);
    return line.substr(0, line.find("  ("));
}
// What a recall puts on a bank here: one key that says where it came from.
void fillFrom(DemoBank& b, int mod, const std::string& what)
{
    clearSet(b, mod);
    bindKey(b, 0, "", "flip_toggle", "Flip faders and V-Pots");
    keyOf(b, 0).label[mod] = what.substr(0, 12);
    if (mod != 0) {
        keyOf(b, 0).slot[1] = keyOf(b, 0).slot[0];
        keyOf(b, 0).slot[0] = emptySlot();
        keyOf(b, 0).label[0].clear();
    }
}
std::string trimmed(std::string t)
{
    while (!t.empty() && t.back() == ' ') t.pop_back();
    while (!t.empty() && t.front() == ' ') t.erase(t.begin());
    return t;
}
int findPreset(int surface, const std::string& name)
{
    const std::vector<DemoPreset>& list = demo().presets[surface];
    for (size_t i = 0; i < list.size(); ++i)
        if (list[i].name == name) return static_cast<int>(i);
    return -1;
}

// The pane opens on a soft-key, or on what the command line names.
void openOnce()
{
    static bool s_done = false;
    static std::string s_open;
    static int s_ticks = 0;
    // A page that connects folds every list up, so what is to be open from the
    // start is opened again for the first states.
    if (!s_open.empty() && s_ticks++ < 60) uf8::webui::openPopup() = s_open;
    if (s_done) return;
    s_done = true;
    auto ext = [](const char* key) {
        const char* v = GetExtState ? GetExtState("rea_sixty", key) : nullptr;
        return std::string(v ? v : "");
    };
    const std::string want = ext("debug_bindings_pick");
    const size_t colon = want.find(':');
    if (colon != std::string::npos) {
        setDevice(std::atoi(want.c_str()));
        pick(want.substr(colon + 1));   // "0:" opens with nothing picked
    } else {
        pick(shown().device == 2 ? "uf1_display_soft_2" : "top_soft_3");
    }
    if (ext("debug_bindings_set") == "1") demo().mod = 1;
    s_open = ext("debug_bindings_open");
    if (!s_open.empty()) {
        // The menus and dialogs are about a bank: the one the pane opens on.
        openBankMenu(demo().set, demo().bank);
        openUf1BankMenu(demo().u1bank, -1);
    }
}

} // namespace

// ---- for webui_demo_stubs.cpp ----
Slot* demoSoftSlot(const SlotAddr& at)
{
    DemoKey* k = keyAt(at);
    if (!k || at.gesture != 0) return nullptr;
    Slot& s = k->slot[at.mod];
    s.addr = at;
    return &s;
}
void demoSoftCaptured(const std::string& row, const std::string& chord)
{
    const Where w = where();
    if (w.kind != 3 && w.kind != 5) return;
    const SlotAddr at = w.kind == 3 ? uf8Addr(w) : uf1Addr(w);
    DemoKey* k = keyAt(at);
    if (!k) return;
    Slot& s = k->slot[at.mod];
    for (size_t i = 0; i < s.steps.size(); ++i)
        for (size_t r = 0; r < s.steps[i].keys.size(); ++r)
            if (row == captureRow(at, i, r)) s.steps[i].keys[r].chord = chord;
}

// ---- the two sets ----
void softKeysTick(bool) { openOnce(); }
void setModSet(int set) { if (set == 0 || set == 1) demo().mod = set; }

// ---- the UF8's matrix ----
SetMatrix setMatrix()
{
    Demo& d = demo();
    SetMatrix v;
    const Where w = where();
    if (w.kind != 3 && w.kind != 4) return v;
    v.shown = true;
    v.sets  = sets();
    v.copyKeyIsCmd = true;
    v.head = {"Set"};
    for (const char* b : kBankNames) v.head.push_back(b);
    for (int set = 1; set <= 9; ++set) {
        SetRow row;
        row.number = set;
        row.name   = d.setName[set];
        row.hint   = "Set " + std::to_string(set);
        if (set < 8) row.drag = dragOf(row.hint);
        for (int bank = 0; bank < 6; ++bank) {
            const DemoBank& b = d.uf8[set][bank];
            const int  kind   = effectiveKind(b, d.mod);
            const bool ssl    = sslFills(set, bank);
            const bool filled = ssl || setHasContent(b, d.mod) || (d.mod == 0 && kind != 0);
            SetCell c;
            c.text = !filled ? "\xE2\x80\x94"
                   : !b.name[d.mod].empty() ? b.name[d.mod]
                   : kind != 0 ? kKindUf8Cell[kind]
                   : ssl ? std::string(set == 8 ? "SSL CS Bank " : "SSL BC Bank ") + std::to_string(bank + 1)
                   : kBankNames[bank];
            c.here = (set == d.set && bank == d.bank);
            c.drop = !ssl;
            if (!ssl && filled) c.drag = dragOf(uf8Here(set, bank, d.mod));
            row.cells.push_back(c);
        }
        v.rows.push_back(row);
    }
    if (d.renBank >= 0 && d.renMod == d.mod) {
        v.rename.on   = true;
        v.rename.set  = d.renSet;
        v.rename.bank = d.renBank;
        v.rename.text = d.renText;
        v.rename.hint = "name this bank";
    }
    const DemoBank& here = d.uf8[d.set][d.bank];
    if (d.mod != 0 && effectiveKind(here, d.mod) != 0)
        v.notice = here.kind[d.mod] != 0
            ? "This set is a dynamic bank of its own. Its 8 keys come from the focused track and the slots below are idle."
            : "This bank is dynamic on Plain and this set takes it. A key you assign in this set fires instead of that key's FX "
              "gesture; one you leave empty keeps the gesture. Give the set a bank of its own in the slot editor below.";
    return v;
}
void setSetName(int set, const std::string& name) { if (set >= 1 && set <= 9) demo().setName[set] = name.substr(0, kBankNameMaxBytes); }
void pickBank(int set, int bank)
{
    if (set < 1 || set > 9 || bank < 0 || bank > 5) return;
    demo().set  = set;
    demo().bank = bank;
}
void beginBankRename(int set, int bank)
{
    Demo& d = demo();
    if (set < 1 || set > 9 || bank < 0 || bank > 5) return;
    d.renSet  = set;
    d.renBank = bank;
    d.renMod  = d.mod;
    d.renText = d.uf8[set][bank].name[d.mod];
}
void endBankRename(bool commit, const std::string& text)
{
    Demo& d = demo();
    if (d.renBank < 0) return;
    if (commit && d.renMod == d.mod) d.uf8[d.renSet][d.renBank].name[d.mod] = text.substr(0, kBankNameMaxBytes);
    d.renBank = -1;
}
void dropBankOn(int fromSet, int fromBank, int toSet, int toBank, bool, bool cmd)
{
    Demo& d = demo();
    if (fromSet < 1 || fromSet > 9 || toSet < 1 || toSet > 9 || fromBank < 0 || fromBank > 5 || toBank < 0 || toBank > 5) return;
    if (sslFills(fromSet, fromBank) || sslFills(toSet, toBank) || (fromSet == toSet && fromBank == toBank)) return;
    if (cmd) d.uf8[toSet][toBank] = d.uf8[fromSet][fromBank];
    else     std::swap(d.uf8[toSet][toBank], d.uf8[fromSet][fromBank]);
    pickBank(toSet, toBank);
}
void dropSetOn(int fromSet, int toSet, bool, bool cmd)
{
    Demo& d = demo();
    if (fromSet < 1 || fromSet > 7 || toSet < 1 || toSet > 7 || fromSet == toSet) return;
    for (int bank = 0; bank < 6; ++bank) {
        if (cmd) d.uf8[toSet][bank] = d.uf8[fromSet][bank];
        else     std::swap(d.uf8[toSet][bank], d.uf8[fromSet][bank]);
    }
    if (cmd) d.setName[toSet] = d.setName[fromSet];
    else     std::swap(d.setName[toSet], d.setName[fromSet]);
}
bool openBankMenu(int set, int bank)
{
    Demo& d = demo();
    if (set < 1 || set > 9 || bank < 0 || bank > 5) return false;
    pickBank(set, bank);
    d.menuSet    = set;
    d.menuBank   = bank;
    d.menuFilled = sslFills(set, bank) || setHasContent(d.uf8[set][bank], d.mod);
    return true;
}

// ---- the UF1's matrix ----
void pickUf1Key(int bank, int slot)
{
    if (bank < 0 || bank > 9 || slot < 0 || slot > 3) return;
    demo().u1bank = bank;
    pick("uf1_display_soft_" + std::to_string(slot + 1));
}
void beginUf1BankRename(int bank)
{
    Demo& d = demo();
    if (bank < 0 || bank > 9) return;
    d.u1bank    = bank;
    d.u1Ren     = bank;
    d.u1RenMod  = d.mod;
    d.u1RenText = d.uf1[bank].name[d.mod];
}
void typeUf1BankRename(const std::string& text) { if (demo().u1Ren >= 0) demo().u1RenText = text.substr(0, kBankNameMaxBytes); }
void endUf1BankRename(bool commit, const std::string& text)
{
    Demo& d = demo();
    if (d.u1Ren < 0) return;
    if (commit && d.u1RenMod == d.mod) d.uf1[d.u1Ren].name[d.mod] = text.substr(0, kBankNameMaxBytes);
    d.u1Ren = -1;
}
void dropUf1BankOn(int fromBank, int toBank, bool, bool cmd)
{
    Demo& d = demo();
    if (fromBank < 0 || fromBank > 9 || toBank < 0 || toBank > 9 || fromBank == toBank) return;
    if (cmd) d.uf1[toBank] = d.uf1[fromBank];
    else     std::swap(d.uf1[toBank], d.uf1[fromBank]);
    d.u1bank = toBank;
}
void dropUf1KeyOn(int fromBank, int fromSlot, int toBank, int toSlot, bool, bool cmd)
{
    Demo& d = demo();
    if (fromBank < 0 || fromBank > 9 || toBank < 0 || toBank > 9 || fromSlot < 0 || fromSlot > 3 || toSlot < 0 || toSlot > 3) return;
    if (fromBank == toBank && fromSlot == toSlot) return;
    DemoKey& from = keyOf(d.uf1[fromBank], fromSlot);
    DemoKey& to   = keyOf(d.uf1[toBank], toSlot);
    if (cmd) to = from;
    else     std::swap(to, from);
    pickUf1Key(toBank, toSlot);
}
bool openUf1BankMenu(int bank, int slot)
{
    Demo& d = demo();
    if (bank < 0 || bank > 9 || slot < -1 || slot > 3) return false;
    d.u1bank = bank;
    if (slot >= 0) pick("uf1_display_soft_" + std::to_string(slot + 1));
    d.u1Menu       = bank;
    d.u1MenuMod    = d.mod;
    d.u1MenuFilled = uf1Filled(d.uf1[bank], d.mod);
    return true;
}

// ---- the menu of a bank ----
BankMenu bankMenu(int surface)
{
    Demo& d = demo();
    BankMenu m;
    const DemoBank* b = menuBank(surface);
    if (!b) return m;
    const int mod = menuMod(surface);
    m.valid   = true;
    m.title   = menuHere(surface);
    m.canCopy = m.canClear = surface == kBanksUf8 ? d.menuFilled : d.u1MenuFilled;
    m.canPaste          = d.clipFull[surface];
    m.pasteLabel        = d.clipFull[surface] ? "Paste bank (" + d.clipLabel[surface] + ")" : "Paste bank";
    m.clipboardBothSets = d.clipFull[surface] && d.clipBoth[surface];
    m.dynamicOffered    = !(surface == kBanksUf8 && sslFills(d.menuSet, d.menuBank));
    m.kind = b->kind[mod];
    if (m.dynamicOffered)
        for (int k = 0; k < kKindCount; ++k)
            if (kindOffered(k, m.kind)) m.kinds.push_back({kindLabel(k, mod), k});
    for (const DemoPreset& p : d.presets[surface]) m.presets.push_back({p.name, p.name + (p.both ? "  (Plain + Shift)" : "")});
    for (int i = 0; i < factoryCount(surface); ++i) m.factory.push_back(factoryLine(surface, i));
    m.loadSetOffered = surface == kBanksUf8;
    return m;
}
void menuRename(int surface)
{
    Demo& d = demo();
    if (!menuBank(surface)) return;
    if (surface == kBanksUf8) {
        beginBankRename(d.menuSet, d.menuBank);
    } else {
        d.u1Ren     = d.u1Menu;
        d.u1RenMod  = d.u1MenuMod;
        d.u1RenText = d.uf1[d.u1Menu].name[d.u1MenuMod];
    }
}
void menuCopy(int surface)
{
    Demo& d = demo();
    const DemoBank* b = menuBank(surface);
    if (!b) return;
    const int mod = menuMod(surface);
    d.clip[surface]      = *b;
    d.clipFull[surface]  = true;
    d.clipBoth[surface]  = mod == 0 && setHasContent(*b, 1);
    d.clipLabel[surface] = menuHere(surface);
}
void menuCut(int surface)
{
    DemoBank* b = menuBank(surface);
    if (!b) return;
    menuCopy(surface);
    clearSet(*b, menuMod(surface));
    if (demo().clipBoth[surface]) clearSet(*b, 1);
}
void menuPaste(int surface)
{
    Demo& d = demo();
    DemoBank* b = menuBank(surface);
    if (!b || !d.clipFull[surface]) return;
    *b = d.clip[surface];
}
void menuSetDynamic(int surface, int kind)
{
    DemoBank* b = menuBank(surface);
    if (!b || kind < 0 || kind >= kKindCount) return;
    b->kind[menuMod(surface)] = kind;
}

std::string menuClearText(int surface)
{
    if (!menuBank(surface)) return {};
    return (surface == kBanksUf8 ? "Clear the 8 slots of " : "Clear the 4 keys of ") + menuHere(surface) + "?";
}
void menuClear(int surface) { if (DemoBank* b = menuBank(surface)) clearSet(*b, menuMod(surface)); }
std::string presetName(int surface, int preset) { return presetOk(surface, preset) ? demo().presets[surface][static_cast<size_t>(preset)].name : std::string(); }
std::string presetRecallText(int surface, int preset)
{
    if (!presetOk(surface, preset)) return {};
    const DemoPreset& p = demo().presets[surface][static_cast<size_t>(preset)];
    if (p.both)
        return "Overwrite BOTH sets of " + menuHere(surface) + " with preset '" + p.name
             + "'? It was saved with a Shift bank, so Plain and Shift are both replaced.";
    return "Overwrite the " + std::to_string(keysOf(surface)) + " slots of " + menuHere(surface) + " with preset '" + p.name + "'?";
}
void presetRecall(int surface, int preset)
{
    if (presetOk(surface, preset)) fillFrom(*menuBank(surface), menuMod(surface), demo().presets[surface][static_cast<size_t>(preset)].name);
}
std::string presetDeleteText(int surface, int preset)
{
    return presetOk(surface, preset) ? "Delete preset '" + presetName(surface, preset) + "'? This cannot be undone." : std::string();
}
void presetDelete(int surface, int preset)
{
    if (presetOk(surface, preset)) demo().presets[surface].erase(demo().presets[surface].begin() + preset);
}
std::string factoryRecallText(int surface, int bank)
{
    if (!menuBank(surface) || bank < 0 || bank >= factoryCount(surface)) return {};
    const bool spills = factoryLine(surface, bank).find("(Plain + Shift)") != std::string::npos;
    const std::string name = factoryName(surface, bank), here = menuHere(surface);
    if (surface == kBanksUf8)
        return spills ? "Factory bank '" + name + "' has more than eight entries, so it fills BOTH sets of " + here
                            + ": Plain and Shift, 16 slots. Overwrite them?"
                      : "Overwrite the 8 slots of " + here + " with factory bank '" + name + "'?";
    return spills ? "Overwrite BOTH sets of " + here + " with the factory bank '" + name
                        + "'? It has more than four keys, so Plain and Shift are both replaced."
                  : "Overwrite " + here + " with the factory bank '" + name + "'? Its Shift set is cleared: a curated bank is the whole bank.";
}
void factoryRecall(int surface, int bank)
{
    if (!menuBank(surface) || bank < 0 || bank >= factoryCount(surface)) return;
    fillFrom(*menuBank(surface), menuMod(surface), factoryName(surface, bank));
}
std::string factoryLoadSetText()
{
    if (!menuBank(kBanksUf8)) return {};
    return "Overwrite Layer 1 / Quick 3? Banks with more than eight entries fill both sets, Plain and Shift, so this touches more "
           "than the 48 slots of one set.";
}
void factoryLoadSet()
{
    if (!menuBank(kBanksUf8)) return;
    for (int bank = 0; bank < 5; ++bank) fillFrom(demo().uf8[1][bank], demo().mod, factoryName(kBanksUf8, bank));
}
NameDialog presetSaveDialog(int surface, const std::string& name)
{
    NameDialog v;
    const DemoBank* b = menuBank(surface);
    if (!b) return v;
    const std::string nm = trimmed(name), here = menuHere(surface);
    v.heading = (menuMod(surface) == 0 && setHasContent(*b, 1))
        ? "Save " + here + " as a preset, Plain and Shift"
        : "Save the " + std::to_string(keysOf(surface)) + " slots of " + here + " as a preset";
    const int existing = nm.empty() ? -1 : findPreset(surface, nm);
    v.ok      = !nm.empty();
    v.tip     = nm.empty() ? "Enter a name." : existing >= 0 ? "A preset with that name exists \xE2\x80\x94 Save will overwrite it." : "New preset.";
    v.okLabel = existing >= 0 ? "Save (overwrite)" : "Save";
    return v;
}
void presetSave(int surface, const std::string& name)
{
    const DemoBank* b = menuBank(surface);
    const std::string nm = trimmed(name);
    if (!b || nm.empty()) return;
    const bool both = menuMod(surface) == 0 && setHasContent(*b, 1);
    const int existing = findPreset(surface, nm);
    if (existing >= 0) demo().presets[surface][static_cast<size_t>(existing)].both = both;
    else               demo().presets[surface].push_back({nm, both});
}
NameDialog presetRenameDialog(int surface, int preset, const std::string& name)
{
    NameDialog v;
    if (!presetOk(surface, preset)) return v;
    const std::string nm = trimmed(name);
    const int dup = nm.empty() ? -1 : findPreset(surface, nm);
    v.ok      = !nm.empty() && (dup < 0 || dup == preset);
    v.tip     = nm.empty() ? "Enter a name." : v.ok ? "Rename it." : "Another preset already has that name.";
    v.okLabel = "Rename";
    return v;
}
void presetRename(int surface, int preset, const std::string& name)
{
    if (presetRenameDialog(surface, preset, name).ok) demo().presets[surface][static_cast<size_t>(preset)].name = trimmed(name);
}

// ---- a dynamic bank's settings ----
void setDynPageControl(int control) { if (control >= 0 && control <= 4) demo().pageCtrl = control; }
void clearLeftoverSlots()
{
    Demo& d = demo();
    const Where w = where();
    if (w.kind != 3 && w.kind != 4) return;
    for (auto& [slot, key] : d.uf8[d.set][w.kind == 4 ? w.cell : d.bank].keys) key.slot[1] = emptySlot();
}
void setFxGesture(int gesture, int op) { if (gesture >= 0 && gesture < 5 && op >= 0 && op < 9) demo().fxOp[gesture] = op; }
void setGroupGesture(int gesture, int op) { if (gesture >= 0 && gesture < 5 && op >= 0 && op < 3) demo().pgOp[gesture] = op; }
void setTrackColour(int index, int rgb) { if (index >= 0 && index < 8) demo().colour[index] = rgb & 0xFFFFFF; }
void setTrackColourName(int index, const std::string& name) { if (index >= 0 && index < 8) demo().colourName[index] = name.substr(0, kBankNameMaxBytes); }

// ---- a soft-key ----
void setSoftKeyLabel(const SlotAddr& at, const std::string& text) { if (DemoKey* k = keyAt(at)) k->label[at.mod] = text.substr(0, kLabelMaxBytes); }
void setSoftKeyBehavior(const SlotAddr& at, int behavior) { if (DemoKey* k = keyAt(at); k && (behavior == 0 || behavior == 1)) k->behavior = behavior; }
void clearSoftKey(const SlotAddr& at)
{
    if (DemoKey* k = keyAt(at)) {
        *k = DemoKey{};
        k->slot[0] = emptySlot();
        k->slot[1] = emptySlot();
    }
}
void setSoftKeyLedColor(const SlotAddr& at, bool active, int palette)
{
    DemoKey* k = keyAt(at);
    if (!k || palette < 0 || palette >= static_cast<int>(kPalette.size())) return;
    LedLook* l = ledOf(*k, active);
    l->palette = palette;
    l->rgb     = kPalette[static_cast<size_t>(palette)];
}
void setSoftKeyLedBrightness(const SlotAddr& at, bool active, int brightness)
{
    if (DemoKey* k = keyAt(at); k && brightness >= 0 && brightness <= 2) ledOf(*k, active)->brightness = brightness;
}
void softKeyLedFollowKey(const SlotAddr& at) { if (DemoKey* k = keyAt(at)) k->shiftOwn = false; }
void setSoftKeyLedShowWhenEmpty(const SlotAddr& at, bool on) { if (DemoKey* k = keyAt(at); k && at.store == 2) k->showWhenEmpty = on; }

// ---- the editor of a UF8 soft-key ----
SoftKeyEditor softKeyEditor()
{
    Demo& d = demo();
    SoftKeyEditor e;
    const Where w = where();
    if (w.kind != 3 || w.slot < 0 || w.slot > 7) return e;
    e.control = w.control;
    e.shown   = true;
    DemoBank& b = d.uf8[d.set][d.bank];
    int layer = 0, quick = 0;
    setToLayerQuick(d.set, layer, quick);
    char line[200];
    if (d.set >= 8) {
        if (sslKey(d.set, d.bank, w.slot)) {
            static const char* const kStock[5] = {"Comp In", "EQ In", "Dyn Pre", "HF Bell", "LF Bell"};
            snprintf(line, sizeof(line), "Top Soft-Key %d \xE2\x80\x94 %s   (Layer 1, %s)", w.slot + 1, kStock[w.slot],
                     d.set == 8 ? "Q1 = SSL CS" : "Q2 = SSL BC");
            e.sslHeader = line;
            e.endsAtSsl = d.mod == 0;
            e.sslNote   = d.mod == 0
                ? "Plain is fixed by the SSL plug-in on this page. Switch the Modifier above to Shift and this key is yours: the "
                  "plug-in keeps the unmodified press, your action fires with FINE held."
                : "The plug-in owns the unmodified press on this key. This set is yours.";
            if (e.endsAtSsl) return e;
        } else {
            e.sslNote = "Free SSL slot \xE2\x80\x94 unused by the plug-in on this page. Assign any action; it fires when this Top "
                        "Soft-Key is pressed in this CS/BC page.";
        }
    }
    snprintf(line, sizeof(line), "Editing: Top Soft-Key %d \xE2\x80\x94 %s   (Layer %d, Q%d)", w.slot + 1, kBankNames[d.bank], layer + 1,
             quick + 1);
    e.header = line;
    if (const int kind = effectiveKind(b, d.mod); kind != 0) {
        const bool own = b.kind[d.mod] != 0;
        e.dynamic  = true;
        e.dynTitle = std::string("This soft-key bank is dynamic: ") + kKindLabel[kind] + ".";
        if (d.mod == 0) {
            e.dynNotes.push_back("All 8 keys come from the focused track, so this slot never fires. Its assignment is kept for when "
                                 "you switch back.");
            if (kind == kFx)
                e.dynNotes.push_back("Shift / Cmd / Ctrl / long-press run the FX-key gestures instead. They are set on the bank cell.");
            if (kind == kSelSets) e.dynNotes.push_back(kSelsetGestures);
        } else if (own) {
            e.dynNotes.push_back("This set has a bank of its own, so its 8 keys come from the focused track too and this slot never fires.");
        } else {
            e.dynNotes.push_back("Inherited from Plain. What you assign in this set fires instead of this key's FX gesture; leave it "
                                 "empty and the gesture runs as before.");
        }
        for (const int k : kSlotEditorKinds)
            if (kindOffered(k, b.kind[d.mod])) e.dynKinds.push_back({kindLabel(k, d.mod), k});
        e.dynKind       = b.kind[d.mod];
        e.dyn           = uf8Settings(b, d.mod);
        e.endsAtDynamic = d.mod == 0 || own;
        if (e.endsAtDynamic) return e;
    }
    e.key = keyView(keyOf(b, w.slot), uf8Addr(w));
    return e;
}
void setBankDynamic(int surface, int kind)
{
    Demo& d = demo();
    if (kind < 0 || kind >= kKindCount) return;
    const Where w = where();
    if (surface == kBanksUf8 && w.kind == 3)      d.uf8[d.set][d.bank].kind[d.mod] = kind;
    else if (surface == kBanksUf1 && w.kind == 5) d.uf1[d.u1bank].kind[d.mod] = kind;
}

// ---- the editor of a UF8 bank key ----
BankCellEditor bankCellEditor()
{
    Demo& d = demo();
    BankCellEditor e;
    const Where w = where();
    if (w.kind != 4 || w.cell < 0 || w.cell > 5) return e;
    e.control = w.control;
    e.shown   = true;
    const DemoBank& b = d.uf8[d.set][w.cell];
    int layer = 0, quick = 0;
    setToLayerQuick(d.set, layer, quick);
    char line[200];
    if (d.set >= 8) {
        snprintf(line, sizeof(line), "%s   (Layer 1, %s)", kBankNames[w.cell], d.set == 8 ? "Q1 = SSL CS" : "Q2 = SSL BC");
        e.sslHeader = line;
        e.sslNote   = sslFills(d.set, w.cell)
            ? "5 of 8 keys carry an SSL parameter and stay plug-in-driven on Plain. The other 3 are yours, and the Shift set is "
              "yours on all of them."
            : "SSL leaves this whole page empty, so all eight keys are yours, dynamic banks included.";
    }
    snprintf(line, sizeof(line), "Editing: soft-key bank %s, %s   (Layer %d, Quick %d)", kBankNames[w.cell], kSetNames[d.mod], layer + 1,
             quick + 1);
    e.header = line;
    e.dyn    = uf8Settings(b, d.mod);
    snprintf(line, sizeof(line), "LED colours for soft-key bank %s on (Layer %d, Quick %d)", kBankNames[w.cell], layer + 1, quick + 1);
    e.ledHeader = line;
    e.shiftSet  = d.mod != 0;
    const int from  = (d.mod != 0 && b.shiftLedOwn) ? 1 : 0;
    e.ledActive     = b.act[from];
    e.ledInactive   = b.ina[from];
    e.followOffered = d.mod != 0 && b.shiftLedOwn;
    e.palette       = kPalette;
    return e;
}
namespace {
// The bank key's LED for the set that is edited: Shift's own from its first change.
LedLook* bankLed(const std::string& control, bool active)
{
    Demo& d = demo();
    const Where w = where();
    if (w.kind != 4 || w.control != control || w.cell < 0 || w.cell > 5) return nullptr;
    DemoBank& b = d.uf8[d.set][w.cell];
    if (d.mod != 0 && !b.shiftLedOwn) {
        b.shiftLedOwn = true;
        b.act[1] = b.act[0];
        b.ina[1] = b.ina[0];
    }
    return active ? &b.act[d.mod] : &b.ina[d.mod];
}
} // namespace
void setBankLedColor(const std::string& control, bool active, int palette)
{
    if (palette < 0 || palette >= static_cast<int>(kPalette.size())) return;
    if (LedLook* l = bankLed(control, active)) {
        l->palette = palette;
        l->rgb     = kPalette[static_cast<size_t>(palette)];
    }
}
void setBankLedBrightness(const std::string& control, bool active, int brightness)
{
    if (brightness < 0 || brightness > 2) return;
    if (LedLook* l = bankLed(control, active)) l->brightness = brightness;
}
void bankLedFollowPlain(const std::string& control)
{
    Demo& d = demo();
    const Where w = where();
    if (w.kind == 4 && w.control == control && w.cell >= 0 && w.cell <= 5) d.uf8[d.set][w.cell].shiftLedOwn = false;
}

// ---- the editor of a UF1 display soft-key ----
Uf1Editor uf1Editor()
{
    Demo& d = demo();
    Uf1Editor e;
    const Where w = where();
    if (w.kind != 5 || w.slot < 0 || w.slot > 3) return e;
    e.control = w.control;
    e.shown   = true;
    const int mod = d.mod;

    Uf1Matrix& m = e.matrix;
    m.sets = sets();
    m.copyKeyIsCmd = true;
    for (int bank = 0; bank < 10; ++bank) {
        const DemoBank& b = d.uf1[bank];
        const int kind = effectiveKind(b, mod);
        Uf1BankHead head;
        head.text = std::to_string(bank + 1);
        if (!b.name[mod].empty()) head.text += " " + b.name[mod];
        else if (kind != 0)       head.text += std::string(" ") + kKindUf1Head[kind];
        if (uf1Filled(b, mod)) head.drag = dragOf(uf1Here(bank, mod));
        m.banks.push_back(head);
    }
    for (int slot = 0; slot < 4; ++slot) {
        m.rowNames.push_back("Soft-Key " + std::to_string(slot + 1));
        std::vector<Uf1KeyCell> row;
        for (int bank = 0; bank < 10; ++bank) {
            DemoBank& b = d.uf1[bank];
            const int kind = effectiveKind(b, mod);
            Uf1KeyCell c;
            c.here = (bank == d.u1bank && slot == w.slot);
            c.drop = kind == 0;
            if (kind != 0) {
                c.text = kKindUf1Cell[kind];
            } else if (const auto it = b.keys.find(slot); it != b.keys.end()) {
                const DemoKey& k = it->second;
                c.text = !k.label[mod].empty() ? k.label[mod] : slotHasAction(k.slot[mod]) ? k.slot[mod].steps.front().builtinName : "";
                if (slotHasAction(k.slot[mod]) || !k.label[mod].empty())
                    c.drag = dragOf(uf1Here(bank, mod) + ", Soft-Key " + std::to_string(slot + 1));
            }
            c.text = c.text.substr(0, 12);
            if (c.text.empty()) c.text = "\xE2\x80\x94";
            row.push_back(c);
        }
        m.rows.push_back(row);
    }
    if (d.u1Ren >= 0 && d.u1RenMod == mod) {
        m.rename.on   = true;
        m.rename.bank = d.u1Ren;
        m.rename.text = d.u1RenText;
        m.rename.hint = "SOFT " + std::to_string(d.u1Ren + 1);
    }
    DemoBank& here = d.uf1[d.u1bank];
    if (mod != 0 && effectiveKind(here, mod) != 0)
        m.notice = here.kind[mod] != 0
            ? "This set is a dynamic bank of its own. Its 4 keys come from the focused track and the slots below are idle."
            : "This bank is dynamic on Plain and this set takes it. A key you assign in this set fires instead of that key's FX "
              "gesture; one you leave empty keeps the gesture.";

    // No UF1 here: "SOFT" and the bank's number on the time field, as seven
    // segments spell them (bit 0 the dot, bits 1 to 7 the segments a to g).
    e.previewShown = true;
    static const int kDigit[10] = {0x7E, 0x0C, 0xB6, 0x9E, 0xCC, 0xDA, 0xFA, 0x0E, 0xFE, 0xDE};
    e.previewCells = {0xDA, 0x7E, 0xE2, 0xF0, 0, 0, 0, 0, 0, 0};
    if (d.u1bank + 1 >= 10) e.previewCells[5] = kDigit[1];
    e.previewCells[d.u1bank + 1 >= 10 ? 6 : 5] = kDigit[(d.u1bank + 1) % 10];

    const int kind = here.kind[mod];
    for (int k = 0; k < kKindCount; ++k)
        if (kindOffered(k, kind)) e.dynKinds.push_back({kindLabel(k, mod), k});
    e.dynKind    = kind;
    e.dynPreview = kind == 4 ? "CS / BC Favourites (follows focus)" : kindLabel(kind, mod);
    if (kind == kLanes) e.dynTip = kLaneGestures;
    if (kind == kDyna)  e.dynTip = kDynaGestures;
    kindSettings(e.dyn, kind, mod != 0 && kind != 0, mod == 0 && here.kind[1] != 0);

    e.keyShown = uf1KeyShown(w);
    if (e.keyShown) {
        char line[120];
        snprintf(line, sizeof(line), "Editing: Soft-Key %d  (Bank %d / %d)", w.slot + 1, d.u1bank + 1, 10);
        e.header = line;
        e.key    = keyView(keyOf(here, w.slot), uf1Addr(w));
    }
    return e;
}

} // namespace uf8::bindweb
