#pragma once
//
// The Bindings pane as the web settings window sees it: the state of every
// control of the open device, what the displays show, the rows under the
// device, and what the page may ask for.
//
// The bindings, the rules of what a tile looks like and the editors' state live
// in SettingsScreen.cpp, where the ImGui pane draws from them; this is the same
// state as plain values (the section "for the web settings window" there). The
// pane's model (Model_Bindings.cpp) runs against stand-ins in tools/webui_demo
// and in the pane test.
//
// Main thread only.
//
#include <string>
#include <vector>

namespace uf8::bindweb {

// One control of a device's drawing. `slot` is the name of its BASE ButtonId
// (uf8::bindings::toName): a key that has a binding per encoder mode, per view
// or per jog mode is one slot, and the extension resolves which of its ids the
// surface is on.
struct Tile {
    std::string slot;
    bool        sel = false;      // the control the editor is on
    bool        bound = false;    // it has an action
    bool        live = false;     // the layer / Quick / bank the hardware is on
    bool        edit = false;     // the Quick the editor points at
    bool        dyn = false;      // a dynamic bank (bank keys)
    bool        locked = false;   // not bindable
    int         tint = 0;         // 0, or 0xRRGGBB: the key's LED colour (UF8 soft-keys)
    std::string tip;              // hover text, "" = none
};

struct Shown {
    bool showUf8 = true, showUc1 = true, showUf1 = true;   // which device tabs there are
    int  device = 0;                                       // 0 UF8, 1 UC1, 2 UF1
    int  editLayer = 0;                                    // the layer whose soft-keys are edited, 0-based
    int  bindLayer = 0;                                    // the layer the hardware is on, 0-based
    bool ccLayer = false;                                  // the edited UF8 layer is a MIDI CC layer

    std::vector<Tile>        tiles;     // of the open device
    std::vector<std::string> uf8Lcd;    // the eight scribble strips
    std::vector<std::string> uf1Soft;   // the UF1's four soft-key labels
    std::string              uf1Bank;   // "BANK 1/10"

    // Under the UF8.
    bool scrollByOne = false, bankFollowsSelection = true, layersQuicksOnly = false;
    // Under the UF1.
    bool uf1SendsFollowHeld = false;
    int  focusSetScope = 0;        // 0 both, 1 UF1 only, 2 UF8 only
    bool uf1Extender = false;
    int  uf1ExtenderSide = 1;      // 0 left, 1 right, 2 middle
    bool middleOffered = false;    // a second UF8 is there, or Middle is what is set

    std::string status;            // the last export / import, "" = none
};

// The pane is on screen in the web window: while it is, a press on a surface
// picks that control and the surface follows the set the pane edits. Once per
// state.
void  shownTick();
Shown shown();

void setDevice(int device);
// A click on a control. Layer, Quick and bank keys also switch the hardware, as
// in the ImGui pane.
void pick(const std::string& slot);

void setScrollByOne(bool byOne);
void setBankFollowsSelection(bool on);
void setLayersQuicksOnly(bool on);
void setUf1SendsFollowHeld(bool on);
void setFocusSetScope(int scope);
void setUf1Extender(bool on);
void setUf1ExtenderSide(int side);

void resetLayer();       // the layer the hardware is on, to the factory defaults
void exportLayer();      // each opens the system's file dialog
void importLayer();
void exportUc1();
void importUc1();

// ---- the editor under the device ---------------------------------------------
// What the ImGui pane's drawBindingEditor shows for the selected control, as
// plain values, and one function per thing a widget of it does. Every rule is
// the ImGui editor's own function (SettingsScreen.cpp); nothing is decided here
// or on the page.

// The ranges of the editor's number fields. The ImGui fields clamp to the same.
constexpr int    kWaitMsMax      = 600000;   // "Wait ms after", a key's delay
constexpr int    kMidiChannelMin = 1;
constexpr int    kMidiChannelMax = 16;
constexpr int    kMidiDataMax    = 127;      // "Note / CC ", "Velocity / Value": 0 to this
constexpr double kParamStepMin   = 0.001;    // "Step" of fx_param_inc / fx_param_dec
constexpr double kParamStepMax   = 0.5;
constexpr int    kRepeatMsLo     = 20;       // "Interval" of "Repeat while held"
constexpr int    kRepeatMsHi     = 1000;
// The longest text a field takes, in bytes; longer is cut.
constexpr int    kLabelMaxBytes    = 63;
constexpr int    kActionIdMaxBytes = 127;
constexpr int    kChordMaxBytes    = 63;
constexpr int    kTextParamMaxBytes = 127;

// One line of a list a field picks from.
struct Choice {
    std::string label;
    int         value = 0;
};

// Which slot of what the editor is on. `control` is Editor::control of the
// state the page built its message from: a message for another control than the
// one the editor is on now is dropped (a press on a surface may have moved the
// selection in between).
struct SlotAddr {
    std::string control;
    int store   = 0;   // 0 = the control's binding. Later steps: 1 = a UF8 soft-key slot, 2 = a UF1 bank slot
    int gesture = 0;   // 0 short press, 1 long press, 2 double press
    int mod     = 0;   // 0 no modifier, 1 Shift / Fine, 2 Cmd, 3 Ctrl
    // Where the slot is in the stores a later step adds; -1 for store 0.
    // Store 1: layer, quick, bank (the sub-bank), slot. Store 2: bank, slot.
    int layer = -1, quick = -1, bank = -1, slot = -1;
};

// A colour of the ten the hardware can show, and how bright.
struct LedLook {
    int palette    = -1;         // its place in Editor::palette, -1 = none of the ten
    int rgb        = 0xFFFFFF;   // what is stored, 0xRRGGBB (the swatch shows this)
    int brightness = 0;          // 0 Off, 1 Dim, 2 Bright
};

// One key of a keyboard macro.
struct KeyRow {
    int         delayMs = 0;       // before the key, 0 to kWaitMsMax
    std::string chord;             // "cmd + shift + t"; hint "type or Capture"
    bool        listening = false; // "Listening…" instead of "Capture"
};

struct MidiOut {
    std::string label;             // "(all enabled outputs)", the name, "<name> (offline)"
    std::string name;              // what setMidiDevice takes, "" = all enabled outputs
    bool        current = false;
};

// One step of a slot: the action picker (drawActionPicker). Only the fields of
// its type are filled.
struct Step {
    int type = 0;   // 0 None (disabled), 1 REAPER Action, 2 Keyboard macro, 3 Native Action (Built-in), 4 MIDI Command

    // 1, REAPER Action.
    std::vector<Choice> sections;        // "Section": value = REAPER's section id
    int         section = 0;
    std::string actionId;                // "Action ID", hint "40044  /  _RS123abc"
    bool        browsing = false;        // REAPER's action list is open for this step: the button reads "Cancel Action Pick"
    std::string actionName;              // the resolved name, "" = no line (the ImGui line puts two spaces before it)
    bool        fireAgainOffered = false; // an action is set: "Fire again on inactive" is there
    bool        toggles = false;         // and the line "  Toggle action. Behavior Press keeps it on while held." above it
    bool        fireAgain = false;

    // 2, Keyboard macro. At least one row.
    std::vector<KeyRow> keys;

    // 3, Native Action (Built-in).
    std::string builtin;                 // its internal id, "" = none picked
    std::string builtinName;             // the closed list's text: "<pick one>" or the display name
    // The parameter field the built-in takes:
    // 0 none, 1 "Channel" (list), 2 "Target slot" (list) with "Step" and "Wrap at
    // min/max", 3 "Flip onto V-Pots (default: Faders)" (a tick, param 0 / 1),
    // 4 "SSL function" (list), 5 "Param" (a number).
    int         paramField = 0;
    int         param = 0;
    std::vector<Choice> paramChoices;    // of 1, 2 and 4
    std::string paramPreview;            // the closed list's text of 1, 2 and 4
    bool        stepOffered = false;     // of 2
    double      paramStep = 0;           // kParamStepMin to kParamStepMax, shown "%.3f"
    bool        wrapOffered = false;
    bool        wrap = false;
    bool        textOffered = false;     // "Name", tooltip "Empty = use the number above."
    std::string text;
    bool        scenesOffered = false;   // obs_scene_recall: "Scene" above "Name"
    std::string scenePreview;            // "(by number)" or the name
    std::vector<std::string> scenes;     // what OBS reports; none = the line "OBS is not connected"

    // 4, MIDI Command.
    std::vector<MidiOut> midiOuts;       // "Device"
    std::string midiDevice;              // the closed list's text
    int         midiChannel = 1;         // kMidiChannelMin to kMidiChannelMax
    std::vector<Choice> midiMessages;    // "Message"
    int         midiMessage = 0;
    int         midiData1 = 0;           // "Note / CC ", 0 to kMidiDataMax
    int         midiData2 = 0;           // "Velocity / Value"

    // "Wait ms after": shown under every step but the last.
    int         waitMs = 0;
};

// One slot: a chain of steps (drawSlotPicker), its LED override and, on the
// long press, the repeat.
struct Slot {
    SlotAddr    addr;
    std::string name;            // "(no modifier)", "+ Shift / Fine", "+ Cmd", "+ Ctrl"
    bool        empty = true;    // no action
    std::string summary;         // a modifier slot's folded line: "+ Cmd   (empty)", "+ Cmd   →  Play"
    std::vector<Step> steps;     // with more than one: "Step N" and "Remove" over each
    bool        chain = true;    // "+ Add step" is there (not for SEL's double press: one step)

    bool        ledOverrideOffered = false;   // "LED override"
    bool        overrideActive = false;       // "Override Active"
    LedLook     active;
    bool        overrideInactive = false;     // "Override Inactive"
    LedLook     inactive;

    // Long press only. 0 no repeat block, 1 and 2 the line in repeatNotice
    // ("assign an action first" / "not for an action that toggles"), 3 the tick
    // "Repeat while held" and, ticked, "Interval".
    int         repeatState = 0;
    std::string repeatNotice;
    bool        repeat = false;
    int         repeatMs = 100;  // kRepeatMsLo to kRepeatMsHi, shown "%d ms"
};

struct RingMode {
    int         mode = 0;        // what setRingModeVisible takes
    bool        visible = true;
    std::string name;
};

struct Editor {
    // 0 nothing to edit here, 1 a key's binding (everything below), 2 the jog
    // wheel, 3 a UF8 soft-key, 4 a UF8 bank cell, 5 a UF1 display soft-key.
    // 2 has `control` and `header` only, 3 to 5 `control` only: later steps.
    int         kind = 0;
    std::string control;         // names the control the editor is on (its ButtonId's name)
    std::string header;          // "Editing: Layer 2, Quick 1, FLIP"
    bool        backToJog = false;   // "Back to JOG WHEEL" under the header

    bool        labelShown = false;  // "Label", hint "shown on the surface", tooltip "Empty = follow the assigned action."
    std::string label;

    // The left column. SEL has its own: the notes, then DOUBLE PRESS.
    bool        sel = false;
    std::vector<std::string> selNotes;   // the three lines under SHORT PRESS
    std::string doubleNote;              // the line under DOUBLE PRESS
    bool        doublePress = false;     // "Enable double-press"
    Slot        doubleSlot;              // filled while it is on: one step, no chain
    // Any other control: SHORT PRESS.
    bool        behaviorOffered = false; // "Behavior"
    std::vector<std::string> behaviors;  // its two lines
    int         behavior = 0;
    std::vector<Slot> shortSlots;        // the plain slot, then the modifiers'
    std::string modifierRowsNote;        // not "": it stands in place of the modifier slots (both columns)

    // The right column, LONG PRESS. longNotice 0 = the column, else the line in
    // longNoticeText stands in it: 1 a rotation, 2 the UF8 encoder's push, 3 the
    // key is a modifier.
    int         longNotice = 0;
    std::string longNoticeText;
    bool        longPress = false;       // "Enable long-press (held > 0.5 s)"
    std::vector<Slot> longSlots;         // filled while it is on

    // "LED".
    bool        ledShown = false;
    LedLook     ledActive, ledInactive;
    bool        ledShowWhenEmpty = false;    // "Show LED even when no action is assigned"
    std::vector<int> palette;                // the ten colours, 0xRRGGBB, for every swatch of the editor

    // The encoder's modes under its push: 0 none, 1 the UF1's ring, 2 the UF8's.
    int         ring = 0;
    std::string ringTitle, ringTip;
    std::vector<RingMode> ringModes;         // in ring order: a tick, up, down, the name
};

// What the ImGui pane does on every frame it draws the editor, for the web
// window: the key capture's poll, and the corrections the editor makes while
// it is shown (a repeat on an action that toggles, a long press where there is
// none). Once per state, before editor().
void   editorTick();
Editor editor();

// What the "Built-in" list holds for a step, folded out: the categories in
// their order, each with its actions by name, cut down to the control's device
// and to the search. Only while the list is open.
struct BuiltinEntry {
    std::string id, name, description;   // description "" = no hover text
    bool        current = false;
};
struct BuiltinCategory {
    std::string name;
    std::vector<BuiltinEntry> entries;
    bool        openByDefault = false;   // one of the first three, when nothing is searched
    bool        forcedOpen = false;      // something is searched: every category with a hit
    bool        holdsCurrent = false;    // the step's action is in it: opened when the list opens
};
std::vector<BuiltinCategory> builtinCatalogue(const std::string& search, const SlotAddr& at, int step);

// -- the binding as a whole. `control` is Editor::control.
void setLabel(const std::string& control, const std::string& text);
void setBehavior(const std::string& control, int behavior);        // a place in Editor::behaviors
void setLongPress(const std::string& control, bool on);
void setDoublePress(const std::string& control, bool on);
void setLedColor(const std::string& control, bool active, int palette);
void setLedBrightness(const std::string& control, bool active, int brightness);
void setLedShowWhenEmpty(const std::string& control, bool on);
void clearControl(const std::string& control);                     // "Clear binding (Do nothing)"
void backToJogWheel();
void setRingModeVisible(const std::string& control, int mode, bool on);
void moveRingMode(const std::string& control, int pos, int dir);   // dir -1 up, +1 down

// -- a slot.
void addStep(const SlotAddr& at);
void removeStep(const SlotAddr& at, int step);
void setWaitMs(const SlotAddr& at, int step, int ms);
void setLedOverride(const SlotAddr& at, bool active, bool on);
void setLedOverrideColor(const SlotAddr& at, bool active, int palette);
void setLedOverrideBrightness(const SlotAddr& at, bool active, int brightness);
void resetLedOverride(const SlotAddr& at);                         // "Reset to binding default"
void setRepeat(const SlotAddr& at, bool on);
void setRepeatMs(const SlotAddr& at, int ms);

// -- a step.
void setStepType(const SlotAddr& at, int step, int type);
// REAPER Action.
void setActionSection(const SlotAddr& at, int step, int section);
void setActionId(const SlotAddr& at, int step, const std::string& id);
void browseAction(const SlotAddr& at, int step);                   // "Browse Action..." / "Cancel Action Pick"
void loadReaScript(const SlotAddr& at, int step);                  // opens the system's file dialog
void setFireAgain(const SlotAddr& at, int step, bool on);
// Keyboard macro.
void setKeyDelay(const SlotAddr& at, int step, int row, int ms);
void setKeyChord(const SlotAddr& at, int step, int row, const std::string& chord);
void toggleKeyCapture(const SlotAddr& at, int step, int row);      // "Capture" / "Listening…"
void removeKey(const SlotAddr& at, int step, int row);
void addKey(const SlotAddr& at, int step);
// A key the page saw go down while a row listens, as the browser names it
// (KeyboardEvent.key and .code) with the modifiers it reports. Nothing listening
// or not a key a macro can hold: dropped.
void captureKey(const std::string& domKey, const std::string& domCode, bool ctrl, bool alt, bool shift, bool meta);
// Native Action (Built-in).
void setBuiltin(const SlotAddr& at, int step, const std::string& id);
void setParam(const SlotAddr& at, int step, int value);            // whichever Step::paramField it is
void setParamStep(const SlotAddr& at, int step, double value);
void setParamWrap(const SlotAddr& at, int step, bool on);
void setText(const SlotAddr& at, int step, const std::string& text);
void setObsScene(const SlotAddr& at, int step, const std::string& scene);   // "" = "(by number)"
// MIDI Command.
void setMidiDevice(const SlotAddr& at, int step, const std::string& name);  // "" = all enabled outputs
void setMidiChannel(const SlotAddr& at, int step, int channel);
void setMidiMessage(const SlotAddr& at, int step, int message);
void setMidiData1(const SlotAddr& at, int step, int value);
void setMidiData2(const SlotAddr& at, int step, int value);

} // namespace uf8::bindweb
