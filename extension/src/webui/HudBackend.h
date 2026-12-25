#pragma once
//
// The Learn-HUD as a web window sees the extension: what a HUD is shown, as
// plain values, and what its page may ask for.
//
// ⇨ THE WIRE IS THE LUA COMPANION'S. Until stage 7 of the GUI rebuild
// (24.12.2026) the HUD was a ReaImGui script,
// scripts/rea_sixty_assignment_hud_imgui.lua (last in commit 47aa82e3); "the
// script" in these files is that one. The window took its place on its wire:
// publishHud_ (main.cpp) resolves the plug-in in play ONCE per tick (the
// unmapped plug-in under the cursor wins, see hud-boot-target-must-win) and
// publishes what the HUD shows as ExtState payloads, and the HUD acts through
// commands (hudRunCommand_, main.cpp), whose handlers resolve the target again
// the same way, bind, unbind and republish. So nothing about learning is
// decided here or in the model:
//   - what is shown is read back from those payloads (HudWire.cpp), the way the
//     script read them;
//   - what the page does is a command in the script's words (command()).
//
// Three parts:
//   - main.cpp ("the Learn-HUD's web window"): the window's opening and closing,
//     the commands, the parameters of the plug-in the drawer lists, the track
//     the UC1's displays fall back to;
//   - SettingsScreen.cpp ("for the Learn-HUD's web window"): the drawing's name
//     of a UC1 control, and the curve editor's rules run on a HUD control;
//   - HudWire.cpp: the payloads, parsed. No REAPER in it but GetExtState, so
//     tools/webui_demo and the pane test run it as it is; the first two parts
//     have stand-ins there (tools/webui_demo_stubs_hud.cpp).
//
// Main thread only.
//
#include "FxLearnBackend_Surface.h"

#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace uf8::hudweb {

// ---- the payloads (HudWire.cpp) --------------------------------------------------
// Each reads the ExtState of section rea_sixty named beside it.

// "hud_state": the UC1's two plug-ins and the modifier layer held.
struct State {
    bool        csPresent = false, bcPresent = false;
    char        focusDom = 'n';        // 'c' Channel Strip, 'b' Bus Comp, 'n' neither: where the surface's focus is
    int         layer = 0;             // 0 Normal, 1 Option, 2 Control, 3 Control+Option
    std::string csShort, bcShort;
};
State state();

// "hud_geom_uc1": the UC1's learnable controls, in the extension's order.
struct Uc1Control {
    int         idx = 0;
    bool        knob = false;
    char        dom = 'c';             // 'c' Channel Strip, 'b' Bus Comp
    std::string label;                 // the slot's name: "HF Gain"
    std::string section;               // "EQ"
};
const std::vector<Uc1Control>& uc1Controls();

// "hud_assign": what each bound UC1 control drives, on the layer held.
struct Assign {
    std::string name;
    bool        inv = false;
};
std::map<int, Assign> uc1Assign();

// "hud_detail", "hud_uf8_detail", "hud_uf1_detail": a bound knob's tuning, by
// control, by strip, by position.
struct Detail {
    int    pol = 0;                    // 1 = bipolar
    double rmin = 0, rmax = 1, sens = 1, dn = 0.5;
    bool   stepped = false;
    int    nsteps = 0;
    int    mode = 0;                   // UF8 V-Pot: 0 Value, 1 Toggle, 2 Step cycle
    std::vector<std::pair<double, double>> curve;
};
std::map<int, Detail> uc1Detail();
std::map<int, Detail> uf8Detail();
std::map<int, Detail> uf1Detail();

// "hud_learn", "hud_uf8_learn", "hud_uf1_learn", "hud_ext_learn": what listens.
struct Learn {
    int idx = -1;                      // the UC1 control, -1 = none
    int layer = 0;                     // the layer the bind will land on, latched when it was armed
};
Learn uc1Learn();
int   uf8Learn();                      // kind * 8 + strip, -1 = none
int   uf1Learn();                      // position | (soft-keys << 8), -1 = none
int   extLearn();                      // the EXT FUNCS slot, -1 = none

// "hud_boot": the surface points at a plug-in that has no map.
struct Boot {
    bool        active = false;
    std::string name;
};
Boot boot();

// "hud_lcd": the UC1's 7-segment field and the three lines of its display.
struct Lcd {
    bool        has = false;           // false: nothing is published
    std::string seg, line1, line2, line3;
};
Lcd lcd();

// "hud_short": the short name of the user's map per tab, "" where there is none.
struct Shorts {
    std::string cs, bc, uf8, uf1;
};
Shorts shorts();

// "hud_cs_fav", "hud_bc_fav": the eight favourites.
struct FavSlot {
    bool        used = false;
    std::string label;
};
struct Fav {
    int         cur = -1;              // the slot the plug-in in play sits in
    bool        has = false;           // there is a plug-in in play to assign
    std::string source;                // the favourite set of the focused track, "" = the base one
    FavSlot     slots[8];
};
Fav fav(bool busComp);

// "hud_feel": the ten feel presets.
struct FeelPreset {
    bool        used = false;
    std::string name;
};
std::vector<FeelPreset> feel();

// "hud_pushbtns": the UC1 controls that can carry a push cycle.
std::set<int> pushButtons();

// "hud_push", "hud_uf8_push", "hud_uf1_push": the step list a menu asked for
// (askPush) and the parameters a step can be added from.
struct PushStep {
    int         param = -1;
    double      norm = 0;
    bool        enabled = true, foreign = false;
    std::string label;
};
struct PushOption {
    double      norm = 0;
    std::string label;
};
struct PushParam {
    int         param = -1;
    std::string name;
    std::vector<PushOption> options;
};
struct Push {
    int key = -1;                      // the control, strip or position it is for
    std::vector<PushStep>  steps;
    std::vector<PushParam> params;
};
// `device`: 0 UC1, 1 UF8, 2 UF1. nullptr: nothing is published ("Loading…").
const Push* push(int device);

// "hud_uf8_state", "hud_uf8_assign", "hud_uf8_banks", "hud_uf8_stripcols".
struct Uf8State {
    bool        present = false;       // the focused track has a UF8 map
    bool        boot = false;          // none, and an unmapped plug-in is under the cursor
    bool        focus = false;         // the cursor is on the UF8 plug-in: the HUD follows to this tab
    int         faderBank = 0, vpotBank = 0;
    bool        pluginNames = false;   // names and colours from the plug-in
    std::string shortName;
};
Uf8State uf8State();
struct Uf8Cell {
    std::string name;
    bool        inv = false;
    int         mode = 0;
};
// By kind * 8 + strip: kind 0 V-Pot, 1 Fader, 2 Solo, 3 Cut, 4 Sel.
std::map<int, Uf8Cell> uf8Assign();
struct Uf8Bank {
    std::string label;
    int         colour = -1;           // 0xRRGGBB, -1 = nothing is published
};
std::vector<Uf8Bank> uf8Banks();       // eight
std::vector<int>     uf8StripColours();   // eight, 0 = none

// "hud_uf1_assign": the plug-in the UF1 shows.
struct Uf1Cell {
    int         param = -1;
    bool        inv = false;
    int         led = 0;               // 0xRRGGBB, 0 = none
    bool        inherited = false;     // driven from the plug-in's own map, not bound here
    std::string label;
};
struct Uf1 {
    bool        has = false;           // false: the UF1 shows no plug-in, the tab is not there
    int         pages = 1, page = 0;
    bool        mapped = true, isBc = false, factory = false;
    int         eqMode = 0;            // 0 follow the global switch, 1 on, 2 off
    bool        eqOn = false;          // what that comes to right now
    bool        linked = false;        // the device shows this plug-in's pages: the tab follows its page
    std::string name;
    std::map<int, Uf1Cell> vpots, softKeys;   // by position, four to a page
};
Uf1 uf1();

// "hud_uf1_uc1slots": the UC1 slots "Send to UC1" offers (askUc1Slots).
struct Uc1Slot {
    int         linkIdx = -1;
    int         param = -1;
    std::string name, bound;
};
struct Uc1Slots {
    bool has = false;                  // false: nothing is published ("Loading…")
    bool noDomain = false;             // the map has no UC1 domain
    std::vector<Uc1Slot> slots;
};
Uc1Slots uf1Uc1Slots();

// "hud_usedby": where a parameter is bound already, by parameter. `scope`: 'c'
// the Channel Strip's plug-in, 'b' the Bus Comp's, '8' the UF8 tab's.
std::map<int, std::string> usedBy(char scope);

// "hud_extfuncs": the ten EXT FUNCS slots of the Channel Strip's map.
struct ExtFunc {
    int         slot = 0;
    int         param = -1;
    std::string name, paramName;
};
std::vector<ExtFunc> extFuncs();       // empty: nothing to show

// "hud_al": AutoLearn's proposals for the tab asked for (askAutoLearn).
struct AlRow {
    std::string key;                   // the row as it was published: what a tick is kept by
    char        kind = 'c';            // 'c' a UC1 slot, '8' a V-Pot, 's' a strip control, 'u' matched nothing
    std::string spec;                  // what "alapply" takes for it
    std::string param, target;
    int         conf = 0;              // per cent
};
std::vector<AlRow> autoLearn();

// "hud_hint": a line the extension wants shown once. Read and emptied.
std::string takeHint();

// ---- what the window tells the extension (HudWire.cpp) ---------------------------
// The script's own ExtState keys, written where the script wrote them.
// The tab the HUD is on: "cs", "bc", "uf8", "uf1". The UF8 tab holds the UF8 in
// Plug-in Mode while its plug-in resolves (uf8-plugin-mode-ownership); on the
// UF1 tab Touch to Learn is the UF1's alone.
void tellTab(const std::string& tab);
// The tab AutoLearn's proposals are wanted for, "" = none (the matcher rests).
void askAutoLearn(const std::string& tab);
// The control, strip or position whose step list a menu shows, -1 = none.
void askPush(int device, int key);
// The layer "Send to UC1" lists the slots of, -1 = none.
void askUc1Slots(int layer);
// The layer the open UC1 menu was opened on, -1 = none: the extension keeps
// publishing that layer's tuning while the modifier is let go.
void holdLayer(int layer);

// ---- the window and the extension (main.cpp) -------------------------------------
// The HUD is on (main.cpp, g_hudEnabled). Only then the page tells the
// extension anything (its tab, what a menu asks for), takes the hint line and
// has a click acted on (Model_Hud.cpp, describe): under Linux a page stays
// behind in the browser when the HUD is turned off, and that page is no HUD.
bool live();
// How often the window has been opened. What it remembers between two states
// (its tab, the parameter picked, the filter) starts anew with each opening, as
// the script's did with each start.
int  session();
// One command of the HUD in the script's words ("learn;12", "uf8bind;0;3;17"),
// acted on at once.
void command(const std::string& cmd);
// "Close HUD": turns the HUD off as the HUD key does.
void close();

// The plug-in a tab's drawer lists, with its parameters in its own order.
struct Param {
    int         index = 0;
    std::string name;                  // "Param 12" where it has none
};
struct Params {
    bool        has = false;           // false: "No editable plug-in on the focused track"
    int         gen = 0;               // another number when the list is another
    std::string fxName;                // the instance's rename, else REAPER's name of the plug-in
    std::vector<Param> rows;
};
const Params& params(const std::string& tab);
// What the UC1's displays show while nothing is published for them: the track
// last touched.
Lcd lcdFallback();

// ---- the UC1's drawing and the curve editor (SettingsScreen.cpp) -----------------
// The drawing's name of UC1 control `idx` (webui/devices.js, learn mode):
// "cs_12", "bc_3". "" = there is no such control.
std::string uc1Slot(int idx);

// The curve editor on a HUD control. The rules are FX Learn's
// (SettingsScreen.cpp, "the curve editor"); what they set goes out as the
// HUD's commands ("curve;…", "uf8curve;…", "uf1curve;…", and "…field;…;3;" for
// the sensitivity).
struct CurveTarget {
    int device = 0;                    // 0 UC1, 1 UF8, 2 UF1
    int a = -1;                        // the control, the strip, the position
    int b = 0;                         // UC1: the layer. UF1: 1 = the soft-key row
};
// The curve on its canvas, bottom = Min and top = Max.
fxlweb::Curve curveShape(const Detail& d);
void curveAddPoint(const CurveTarget& t, const Detail& d, double across, double up);
void curveMovePoint(const CurveTarget& t, const Detail& d, int point, double across, double up);
void curveRemovePoint(const CurveTarget& t, const Detail& d, int point);
void curvePreset(const CurveTarget& t, const Detail& d, int which);   // 0 Linear, 1 Log, 2 Exp, 3 Reset all
void curveSetSensitivity(const CurveTarget& t, double v);

} // namespace uf8::hudweb
