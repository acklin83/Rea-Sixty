#pragma once
//
// The FX Learn pane's surface views as a web window sees them: the UC1, the UF8
// or the UF1 of the map the editor is on with what each control is bound to,
// the rows around the drawing, the menus on the controls and the dialogs they
// open, as plain values, and what the page may ask for.
//
// Every rule is SettingsScreen.cpp's (the section "what FX Learn shows and
// does, for both settings windows"), where the ImGui views draw from the same
// functions; the section "for the web settings window
// (webui/FxLearnBackend.h)" there implements this. The model
// (Model_FxLearn_Surface.cpp) runs against stand-ins in tools/webui_demo and
// in the pane test (tools/webui_demo_stubs_fxlearn.cpp).
//
// A control is named by its SLOT, the name the drawing knows it by
// (webui/devices.js, learn mode):
//   UC1   cs_<link index>, bc_<link index>      a knob or key of the Channel Strip / the Bus Compressor
//   UF8   tsk_1 .. tsk_8                        the soft-key above a strip (it picks the V-Pot bank)
//         bar_1 .. bar_8                        the strip's colour bar, in its display
//         vpot_N  solo_N  cut_N  sel_N  fader_N the strip's learnable controls
//         bank_left  bank_right                 BANK < >
//   UF1   sk_1 .. sk_4, vp_1 .. vp_4            the soft-keys and V-Pots of the page shown
//
// Everything acts on the map the editor is on, on the layer, V-Pot bank, fader
// bank and page it shows. Main thread only.
//
#include "FxLearnBackend.h"

#include <string>
#include <utility>
#include <vector>

namespace uf8::fxlweb {

// The longest text a field takes, in bytes; longer is cut.
constexpr int kCtlLabelMaxBytes  = 63;   // "Display label" (UC1), "Display name" (UF1)
constexpr int kUf8LabelMaxBytes  = 15;   // the "Label" of a UF8 soft-key, V-Pot or fader
constexpr int kExtNameMaxBytes   = 63;   // an EXT FUNCS slot's name
constexpr int kStepFilterMaxBytes = 63;  // the search of "+ Add step"
constexpr int kFeelNameMaxBytes  = 47;   // a feel preset's name
// The curve editor's sensitivity, shown "%.2fx".
constexpr double kSensMin = 0.01;
constexpr double kSensMax = 4.0;

// ---- once per state ---------------------------------------------------------------
// shownTick() (FxLearnBackend.h), while the pane is on screen, also runs what
// the surface views need: the four click-and-turn polls (UC1, EXT FUNCS, UF8,
// UF1), the modifier tap that changes the layer the UC1 view edits (Normal is
// forced for UF8 and UF1), the UF8's fader bank and the UF1's page following
// the hardware.
// A field of the page has the keyboard: a modifier typed there does not change
// the layer.
void setBusy(bool busy);
// A control listens (UC1, UF8, UF1 or an EXT FUNCS slot). ESC ends it.
bool listening();
void cancelListens();

// ---- the drawing ---------------------------------------------------------------------
constexpr int kCtlUnbound = 0, kCtlBound = 1, kCtlInherited = 2, kCtlListening = 3, kCtlMissing = 4;

struct SurfaceCtl {
    std::string slot;
    int         state = kCtlUnbound;   // kCtlInherited: nothing of its own here, it takes what the Normal layer (UC1) or the plug-in's map (UF1) has
                                       // kCtlMissing: the map's layout has no such slot, the control takes nothing
    std::string tip;                   // the hover text
    std::string text;                  // UF8 soft-key: its label (8 characters at most); UF1: what the cell says
    bool        inverted = false;      // the letter "i"
    bool        travel = false;        // a knob with a travel of its own: marks at travelMin and travelMax
    double      travelMin = 0, travelMax = 1;
    bool        curve = false;         // ... and a curve
    int         tint = -1;             // 0xRRGGBB: a key's LED colour, a colour bar's colour; -1 = none
    bool        active = false;        // UF8 soft-key: its V-Pot bank is the one shown
    bool        takesParam = false;    // a parameter of the list can be dropped on it
    int         family = -1;           // controls of one family can be dropped on each other; -1 = takes none
    bool        dragFrom = false;      // it can be picked up
    std::string dragMove, dragCopy;    // what a drag of it says: "Move HF Gain" / "Copy HF Gain"
    bool        dwell = false;         // a control dragged over it and held opens what it stands for (UF8 soft-key: its bank)
};
struct Surface {
    int  device = 0;                   // 0 UC1, 1 UF8, 2 UF1
    bool drawn = true;                 // false: the map's domain has no layout, nothing is drawn
    // UC1, a map that is neither Channel Strip nor Bus Comp: the line
    // "(no schematic for this domain — UC1 mockup not applicable)" instead of a drawing.
    bool noSchematic = false;
    std::string part;                  // UC1: "cs" / "bc", the part that is lit; the other one is dimmed
    std::vector<SurfaceCtl> controls;
    bool copyWithAlt = false;          // the modifier that copies a dragged control: Alt, else Cmd
    int  dwellMs = 450;                // how long a dragged control rests on a switch before it switches
};
Surface surface();
// A click: arms or disarms a learnable control; a UF8 soft-key shows its V-Pot bank.
void surfaceClick(const std::string& slot);
// A parameter of the list dropped on a control.
void surfaceDropParam(const std::string& slot, int param);
// A control is picked up: where from (the layer, the banks, the page) is kept
// until it is dropped, because the view may move on under the drag.
void surfaceGrab(const std::string& slot);
// ... and dropped on another. `meta`, `alt`: the modifiers held at the drop.
void surfaceDropControl(const std::string& to, bool meta, bool alt);
// A dragged control rested on a switch: "layer:<0..3>", "tsk:<1..8>",
// "fbank:<0..1>", "page:<0..>".
void surfaceDwell(const std::string& key);

// ---- the rows around the drawing ---------------------------------------------------------
struct Uc1Row {
    int         layer = 0;             // 0 Normal, 1 Option, 2 Control, 3 Ctrl+Opt
    std::string hint;                  // not on Normal: "(hold Option on the keyboard)"
    std::string unbindAllText;         // what "Unbind all?" asks
};
Uc1Row uc1Row();
void   uc1SetLayer(int layer);
void   uc1CopyFromNormal();
void   uc1UnbindAll();

// "Also mapped — off-face (no UC1 knob)".
struct OffFace {
    int         linkIdx = -1;
    std::string text;                  // "    Comp Mix  ->  LC Mix"
};
std::vector<OffFace> offFace();
void                 offFaceClear(int linkIdx);

// "UC1 EXT FUNCS — hidden BACK-menu (CS mode)": ten slots.
struct ExtFunc {
    bool        armed = false;         // its Learn waits for a wiggle: the button reads "Wiggle"
    std::string name;
    int         param = -1;
    std::string preview;               // "(none)", the parameter's name or "#12"
};
struct ExtFuncs {
    bool shown = false;                // a Channel Strip map
    bool noSnapshot = false;           // nothing to pick from: the line under the heading explains
    std::vector<ExtFunc> slots;
};
ExtFuncs            extFuncs();
std::vector<Choice> extParamChoices(int slot);   // after "(none)": the snapshot's parameters by name, value = the parameter
void                extToggleLearn(int slot);
void                extSetName(int slot, const std::string& text);
void                extSetParam(int slot, int param);   // -1 = "(none)"
void                extSendToUf1(int slot);

struct Uf8Row {
    int faderBank = 0;                 // the hardware's
    int faderBanks = 2;
    bool pluginNames = false;          // names and colours from the plug-in
};
Uf8Row uf8Row();
void   uf8SetFaderBank(int bank);
void   uf8SetPluginNames(bool on);
void   uf8UnbindAll();

struct Uf1Page {
    std::string label;                 // "Page 3", or "+" for the spare one
    bool        spare = false;
};
struct Uf1Row {
    std::vector<Uf1Page> pages;
    int         page = 0;
    bool        linked = false;        // "↔ UF1": the device shows this plug-in
    bool        eqShown = false;       // the UF1 is one of the devices the settings show
    bool        eqGlobal = false;      // "EQ Graph on learned Channel Strips (global)"
    int         eqMode = 0;            // 0 follow, 1 always on, 2 never
    std::string eqFollow;              // "Follow global (on)"
};
Uf1Row uf1Row();
void   uf1SetPage(int page);
void   uf1Fill(int which);             // 0 "Fill: Replace", 1 "Fill: Append", 2 "Fill from UC1"
void   uf1UnbindAll();
void   uf1SetEqGlobal(bool on);
void   uf1SetEqMode(int mode);

// ---- the menus ----------------------------------------------------------------------------
// The ten colours a key can have, 0xRRGGBB, in the hardware's order.
std::vector<int> ledPalette();

// "Knob travel:" in a menu.
struct Travel {
    double      rangeMin = 0, rangeMax = 1;
    std::string note;                  // beside "Reset": "• curve + custom sens", "• custom sens", ""
    std::string reach;                 // "~3 steps reachable in this range", "" = not a stepped parameter
};

// The menu of a UC1 control.
struct Uc1Menu {
    bool        has = false;           // the control has a menu right now
    std::string title;                 // "HF Gain  ->  Output Gain"
    bool        inverted = false;
    bool        trackPolarityRow = false, trackPolarity = false;   // the Ø key: "Reaper Track Polarity"
    bool        steps = false;         // it carries a push / step cycle (every control but the two IN keys)
    bool        knob = false;          // a knob: polarity, travel, push reset, "Advanced…", feel presets
    bool        bipolar = false;
    Travel      travel;
    double      pushReset = 0.5;
    bool        centre = false;        // "0.5" beside the push reset value
    bool        live = false;          // a live instance: "Set", "Capture current value"
    std::string label;                 // "Display label:"
    bool        bound = false;         // it has a parameter on this layer: "Send to UF1"
};
Uc1Menu uc1Menu(const std::string& slot);
void    uc1SetTrackPolarity(bool on);
void    uc1ApplyFeelToAll(const std::string& slot);
void    uc1SendToUf1(const std::string& slot);

// The menu of a UF8 soft-key.
struct Uf8KeyMenu {
    std::string title;                 // "TopSoftKey 3 — Bank 3"
    std::string label;
    int         colour = 0xFFFFFF;     // 0xRRGGBB
    bool        bound = false;         // the V-Pot under it is bound in the bank shown: "Clear V-Pot binding"
    bool        fillSequential = false;
};
Uf8KeyMenu uf8KeyMenu(const std::string& slot);
void       uf8KeySetColour(const std::string& slot, int paletteIndex);   // -1 = "Default" (white)
void       uf8KeyClearVpot(const std::string& slot);

// The menu of a UF8 V-Pot, fader, SOLO, CUT or SEL. It has one while it is bound.
struct Uf8Menu {
    bool        has = false;
    int         kind = 0;              // 0 fader, 1 V-Pot, 3 SOLO, 4 CUT, 5 SEL
    std::string title;                 // "strip 3  ->  Threshold"
    bool        inverted = false;      // V-Pot, fader: "Inverted"; SOLO, CUT, SEL: "Reverse LED"
    // V-Pot
    bool        travelShown = false;
    Travel      travel;
    int         mode = 0;              // 0 Value, 1 Toggle, 2 Step cycle (turn)
    bool        bipolar = false;
    double      pushReset = 0.5;
    bool        centre = false;
    bool        live = false;
    // V-Pot and fader
    std::string label;
    // SOLO, CUT, SEL
    int         colour = 0;            // 0xRRGGBB, 0 = none of its own
    bool        fillSequential = false;
};
Uf8Menu uf8Menu(const std::string& slot);
void    uf8SetMode(const std::string& slot, int mode);
void    uf8SetColour(const std::string& slot, int paletteIndex);   // -1 = "Default" (none of its own)
void    fillSequential(const std::string& slot);                   // a soft-key's (its V-Pot) or a control's

// A UF8 strip's colour bar: the colour it has, 0 = none.
int  uf8BarColour(const std::string& slot);
void uf8BarSetColour(const std::string& slot, int paletteIndex);   // -1 = "Default"
void uf8BarFillAll(int paletteIndex);                              // -1 = "Clear all"

// The menu of a UF1 cell. Every cell has one.
struct Uf1SendTarget {
    int         linkIdx = -1;
    std::string label;                 // "HF Gain  → Output Gain"
};
struct Uf1StepColour {
    int         colour = 0;            // 0xRRGGBB, 0 = none
    std::string text;                  // the step's value
};
struct Uf1Menu {
    bool        softKey = false;
    std::string header;                // "Soft-key 2  (page 1)   →  Mute"
    bool        bound = false;         // bound here: "Invert", "Send to UC1", "Unbind"
    // V-Pot
    bool        bipolar = false;
    double      pushReset = 0.5;
    bool        centre = false;
    bool        capture = false;       // a live instance and a parameter: "Capture current value"
    // soft-key
    std::vector<std::string> actions;  // "Plug-in parameter", "SSL Strip Mode", ...
    int         action = 0;
    int         led = 0;               // 0xRRGGBB, 0 = none
    bool        stepColours = false;   // the parameter has two or more steps
    std::string stepColoursTooMany;    // more steps than colours: this line instead of the rows
    std::vector<Uf1StepColour> stepRows;
    // both
    bool        inverted = false;
    int         sendState = 0;         // 0 the slots, 1 the map has no UC1 domain, 2 its domain has no layout
    std::vector<Uf1SendTarget> sendTargets;
    std::string nameCaption;           // "Display name (13 chars)"
    std::string name;
    bool        nameClear = false;     // "X": there is a name to take away
};
Uf1Menu uf1Menu(const std::string& slot);
void    uf1Learn(const std::string& slot);                         // "Learn…"
void    uf1SetAction(const std::string& slot, int action);
void    uf1SetLed(const std::string& slot, int paletteIndex);      // -1 = "No colour (state only)"
void    uf1SetStepColour(const std::string& slot, int step, int paletteIndex);   // -1 = "No colour"
void    uf1SendToUc1(const std::string& slot, int linkIdx);

// What the menus of several kinds of control share. `slot`: a UC1 control, a
// UF8 V-Pot / fader / key or a UF1 cell; a verb a control has no use for does nothing.
void toggleInverted(const std::string& slot);
void setBipolar(const std::string& slot, bool on);
void setRange(const std::string& slot, bool upper, double v);      // "Min:" / "Max:", snapped to a stepped parameter's steps
void captureRange(const std::string& slot, bool upper);            // "Set": the value the parameter has now
void resetRange(const std::string& slot);
void setPushReset(const std::string& slot, double v);
void capturePushReset(const std::string& slot);                    // "Capture current value"
void setLabel(const std::string& slot, const std::string& text);   // "" takes it away
void clearBinding(const std::string& slot);                        // "Clear binding" / "Unbind"

// ---- a push / step cycle's list (UC1 knob and key, UF8 V-Pot, UF1 soft-key) -------------------
struct StepRow {
    std::string text;                  // "Bell", or "Mix = 50 %" for a step of another parameter
    bool        enabled = true;
    bool        removable = false;
};
struct Steps {
    std::vector<StepRow> rows;
    std::string resetLabel;            // "Reset (cycle all)" / "Clear steps"; "" = nothing is stored
    // "+ Add step"
    std::string filter;
    std::string addPreview;            // "Choose param…" or the parameter picked
    int         addParam = -1;
    std::vector<std::string> addOptions;   // a stepped parameter's values, each a button
    std::string addCurrent;            // a stepless one with a live plug-in: "Add current value (-3.0 dB)"; "" = none
};
Steps               steps(const std::string& slot);
std::vector<Choice> stepAddParams(const std::string& slot);   // what the search leaves; value = the parameter
void                stepSetEnabled(const std::string& slot, int row, bool on);
void                stepRemove(const std::string& slot, int row);
void                stepMove(const std::string& slot, int from, int to);   // the line `from` dropped on the line `to`
void                stepReset(const std::string& slot);
void                stepAddSetFilter(const std::string& slot, const std::string& text);
void                stepAddPickParam(const std::string& slot, int param);
void                stepAddOption(const std::string& slot, int option);
void                stepAddCurrent(const std::string& slot);

// ---- feel presets (UC1 knob, UF8 V-Pot, UF1 V-Pot) ------------------------------------------------
struct FeelSlot {
    std::string label;                 // "3: Smooth" / "3: (empty)"
    bool        used = false;
};
std::vector<FeelSlot> feelSlots();     // ten
// "Save feel to": a used slot is overwritten in place. True: the slot is empty
// and wants a name first (feelName*).
bool        feelSave(const std::string& slot, int preset);
void        feelApply(const std::string& slot, int preset);
void        feelClear(int preset);
void        feelReset(const std::string& slot);   // "Reset feel to default"
std::string feelName();                // what is typed into "Preset name (Enter to save):"
void        feelNameSet(const std::string& text);
bool        feelNameCommit();          // Enter. True: saved (a name was there)

// ---- the curve editor ("Advanced…" / "Knob travel…") --------------------------------------------------
struct Curve {
    bool        valid = false;         // false: what it was opened for is gone, it closes
    bool        sensitivityShown = true;
    double      sensitivity = 1;
    bool        stepped = false;       // "Detent speed:", no curve
    std::string steppedText;           // "Stepped parameter — 5 values (~0.250 per step). …"
    // The curve on its canvas: across 0..1, up 0..1 (bottom = Min, top = Max).
    std::vector<std::pair<double, double>> points;
    double      endLow = 0, endHigh = 1;   // how high the curve starts (at 0 across) and ends (at 1)
};
void  curveOpen(const std::string& slot);   // a UC1 knob, a UF8 V-Pot, a UF1 V-Pot
Curve curve();
void  curveSetSensitivity(double v);
void  curveResetSensitivity();              // "1x"
void  curveAddPoint(double across, double up);
int   curveMovePoint(int point, double across, double up);   // the point's place afterwards
void  curveRemovePoint(int point);
void  curvePreset(int which);               // 0 Linear, 1 Log, 2 Exp, 3 Reset all
void  curveClose();

} // namespace uf8::fxlweb
