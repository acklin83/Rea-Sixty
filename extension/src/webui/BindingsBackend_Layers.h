#pragma once
//
// The Bindings pane around its key editor, as the web settings window sees it:
// the rows above the editor ("View:", "Encoder mode:", "Jog Mode:"), the UF8's
// layer row, the MIDI CC layer's editor, the jog wheel's page, the menu of a
// control and dragging one control onto another.
//
// As in BindingsBackend.h: the state and the rules live where the ImGui pane
// draws from them (SettingsScreen.cpp, and SettingsScreen_MidiCc.cpp for the
// CC layer), and this is the same as plain values. The pane's model
// (Model_Bindings_Layers.cpp) runs against stand-ins in tools/webui_demo and in
// the pane test (tools/webui_demo_stubs_layers.cpp).
//
// Main thread only.
//
#include "BindingsBackend.h"

#include <string>
#include <vector>

namespace uf8::bindweb {

// ---- the rows above the editor -------------------------------------------------
// Each is there only for the controls it governs, and each switches the
// SURFACE: there is no edit-only view or mode.

// One line of the "Encoder mode:" and "Jog Mode:" lists: a tick (the mode is
// visible on the device) and the mode's name to pick.
struct ModeEntry {
    int         mode = 0;
    std::string name;
    bool        visible = true;
    bool        current = false;   // the mode the surface is in
};

struct ModeRows {
    // Names the control the rows are shown for (its ButtonId's name). Part of
    // the rows' ids on the page: a message written for another control than
    // the one the editor is on now finds nothing.
    std::string         control;

    bool                viewShown = false;   // "View:", for the four keys a UF1 view owns
    std::vector<Choice> views;               // value = what setUf1View takes
    int                 view = 0;

    bool                   encShown = false; // "Encoder mode:", for the UF8's zoom pad and ENC PUSH
    std::string            encTip;           // the tooltip on its label
    std::string            encName;          // the closed list's text
    std::vector<ModeEntry> encModes;         // in ring order

    bool                   jogShown = false; // "Jog Mode:", for the UF1's nav cross and jog wheel
    std::string            jogName;
    std::vector<ModeEntry> jogModes;         // in ring order
};
ModeRows modeRows();
void setUf1View(int view);
void setUf8EncoderMode(int mode);                  // every mode can be picked, a ticked-off one too
void setUf8EncoderModeVisible(int mode, bool on);
void setUf1JogMode(int mode);                      // a ticked-off mode is not picked
void setUf1JogModeVisible(int mode, bool on);

// ---- the UF8's layer row -------------------------------------------------------
struct LayerRow {
    int  layer = 0;    // the layer that is edited, 0-based: "Editing: Layer N"
    bool cc = false;   // it is a MIDI CC layer: its editor stands in place of the drawing
};
LayerRow layerRow();
void setLayerCc(bool cc);        // "Layer type": REAPER / MIDI CC
void pressLayerKey(int layer);   // "Layer 1" to "Layer 3" on a CC layer, where the drawing's keys are not there

// ---- the MIDI CC layer's editor ------------------------------------------------
constexpr int kCcNameMaxBytes   = 8;    // "Name": as many characters as the UF8 shows
constexpr int kCcPresetMaxBytes = 63;   // the name of a CC preset

// One tick of "Output".
struct CcOutput {
    std::string label;      // "REAPER (virtual MIDI keyboard)", the device, "<device> (offline)"
    std::string name;       // what ccSetOutput takes; "" = REAPER's virtual MIDI keyboard
    bool        on = false;
    std::string tip;        // "" = none
};
// One line of "Input".
struct CcInput {
    std::string label;
    std::string name;       // what ccSetInput takes; "" = (none)
};
// One control of the page grid.
struct CcCell {
    std::string label;      // its name on the UF8, "-" = nothing assigned
    bool        selected = false;
    int         tint = -1;  // 0xRRGGBB: assigned and of a kind that has a colour; -1 = none
};
struct CcRow {
    std::string         name;   // "Soft-key" ... "Foot"
    int                 kind = 0;   // what ccPickCell takes
    std::vector<CcCell> cells;
};

struct CcEditor {
    // The layer block.
    std::vector<CcOutput>    outputs;
    std::vector<CcInput>     inputs;        // "(none)", then the devices
    std::string              input;         // what is set, "" = (none); a device that is gone is not in the list
    std::string              inputStatus;   // beside the list, "" = nothing to say
    bool                     follow = true;         // "Follow CC in REAPER"
    int                      defaultChannel = 1;    // 1 to 16
    std::vector<std::string> presets;       // "CC preset"
    int                      preset = -1;   // -1 = "(choose)": no Load, Save, Delete

    // The pages and the grid of the shown one.
    std::vector<std::string> pages;         // " V-POT ", " 1 " ... as the buttons read
    int                      page = 0;
    std::vector<CcRow>       rows;

    // The picked control. Its kind and place name it in its fields' ids on
    // the page, so a message written for another control finds nothing.
    int         pickedKind = 0, pickedIndex = 0;
    std::string header;                     // "Fader 1, page V-POT"
    int         channel = 0;                // 0 to 16
    std::string numberLabel;                // "CC number", "Program" on a Send/plug-in key
    int         number = -1;                // -1 to 127
    int         hiRes = 0;                  // 0 not a fader; 1 the tick in hiResText; 2 the note in hiResText
    std::string hiResText;                  // "14 bit (CC 7 and CC 39)" / "14 bit: only CC 0 to 31"
    bool        hiResOn = false;
    bool        behaviourShown = false;     // keys only: "Behaviour"
    int         behaviour = 0;              // 0 Toggle, 1 Hold
    std::string behaviourTip;
    std::string name;
    bool        colourShown = false;        // kinds with a lamp: "Colour"
    std::string colourTip;                  // on a V-Pot, "" otherwise
    std::vector<int> colours;               // 0xRRGGBB
    int         colour = 0;
};
// The edited layer's CC editor. Only on a CC layer (LayerRow::cc); else empty.
CcEditor ccEditor();

void ccSetOutput(const std::string& name, bool on);
void ccSetInput(const std::string& name);       // "" = (none)
void ccSetFollow(bool on);
void ccSetDefaultChannel(int channel);
void ccPickPreset(int index);
void ccLoadPreset();                            // the picked preset, as the three below
void ccSavePreset();
void ccDeletePreset();
void ccDefault();                               // "Default": the factory CC set; output and input stay
// "Save as": whether the dialog's "Save" can be pressed with this name, and the save.
bool ccPresetNameOk(const std::string& name);
void ccSavePresetAs(const std::string& name);
void ccSetPage(int page);
void ccPickCell(int kind, int index);
void ccSetChannel(int channel);
void ccSetNumber(int number);
void ccSetHiRes(bool on);
void ccSetBehaviour(int behaviour);
void ccSetName(const std::string& name);
void ccSetColour(int colour);                   // a place in CcEditor::colours

// ---- the jog wheel's page ------------------------------------------------------
// What the ImGui editor shows for the jog wheel (Editor::kind 2) under its header.
constexpr int kJogUserNameMaxBytes = 8;   // a user mode's name: the UF1's text width

struct JogModeRow {
    int         mode = 0;
    bool        visible = true;      // "Show"
    std::string name;                // "Mode": a built-in mode's name
    bool        user = false;        // one of the user's own: a field with `userName`, `hint` while empty
    std::string userName, hint;
    int         fader = 0;           // "Fader": a place in JogEditor::faderTargets
};

struct JogEditor {
    bool        shown = false;               // the editor is on the jog wheel; nothing below is filled otherwise
    std::string header;                      // "Editing: JOG"

    std::vector<JogModeRow>  modes;          // in ring order; up and down move a row
    std::vector<std::string> faderTargets;

    double pickSpeed = 0, fineDiv = 0, deadzone = 0;

    // What the mode the surface is in has of its own. Only one of the blocks.
    bool   itemsShown = false;    double itemsStep = 0;
    bool   envelopeShown = false; double envelopeStep = 0;
    bool   fadesShown = false;    double fadeCurveStep = 0;
    bool   fadeFollow = false;    double fadeClosestView = 0;
    bool   fadeXfadeEditor = false;
    bool   lanesShown = false;    double laneLoop = 0;

    // The surface is in one of the user's own modes.
    bool        userShown = false;
    std::string userHeader;           // "Own jog mode 1: User 1"
    bool        userRelative = false; // "One action with direction" (else "Left / right")
    bool        relativeLocked = false;   // "One action with direction" cannot be picked
    std::string relativeNotice;       // the line under the two, "" = none
    int         divider = 1;          // "Detents per step", 1 to dividerMax
    int         dividerMax = 64;
    std::string leftAction, rightAction;  // beside "Turn left..." / "Turn right..." ("Action..." shows rightAction)
    bool        hiddenNote = false;   // the mode is ticked off

    // A built-in mode with a time axis: its name, the unit and the amount.
    bool        unitShown = false;
    std::string unitMode;
    int         unit = 0;             // 0 Seconds, 1 Zoom, 2 Grid
    double      amount = 0;
    int         amountDecimals = 4;
    std::string amountUnit;           // "s", "view", "grid"
};
JogEditor jogEditor();

void moveJogMode(int pos, int dir);                    // dir -1 up, +1 down
void setJogUserName(int mode, const std::string& name);
void setJogFaderTarget(int mode, int target);
void setJogPickSpeed(double v);
void setJogFineDiv(double v);
void setJogDeadzone(double v);
void setJogItemsStep(double v);
void setJogEnvelopeStep(double v);
void setJogFadeCurveStep(double v);
void setJogFadeFollow(bool on);
void setJogFadeClosestView(double v);
void setJogFadeXfadeEditor(bool on);
void setJogLaneLoop(double v);
void setJogUserRelative(bool relative);
void setJogUserDivider(int divider);
void editJogTurn(bool right);                          // "Turn left..." / "Turn right..." / "Action...": the editor goes to that turn
void setJogUnit(int unit);
void setJogAmount(double v);

// ---- the menu of a control -----------------------------------------------------
// A right click on a control of the drawing. `dial`: it was on a dial, not on a
// key (the UF8's encoder dial has no menu, its PUSH key has). False: this
// control has no menu.
bool openTileMenu(const std::string& slot, bool dial);
struct TileMenu {
    bool valid = false;          // a control was right-clicked and is still of the open device
    std::string control;         // names it (its ButtonId's name): part of the entries' ids on the page
    bool pasteEnabled = false;   // "Paste binding"
    bool resetEnabled = false;   // "Reset binding to factory default"
};
TileMenu tileMenu();
void tileMenuCopy();
void tileMenuPaste();
void tileMenuReset();

// ---- dragging one control onto another ------------------------------------------
// A bound key drags onto a key of its family and the two bindings swap; with
// the copy modifier held at the drop the target takes a copy. The UF8's
// soft-keys drag among themselves the same way.
struct DragTile {
    std::string slot;
    int         family = 0;      // tiles of one family take each other's drops
    bool        canStart = false;   // it holds something to drag
    std::string moveText, copyText; // the hint while it is dragged: "Move binding" / "Copy binding"
};
struct DragInfo {
    std::vector<DragTile> tiles;   // of the open device; a tile that is not listed takes no part
    bool copyWithMeta = false;     // the modifier that copies: Cmd (the browser's meta), else Alt
};
DragInfo dragInfo();
// `from` was dropped on `to` with these modifiers held, as the browser reports
// them. Not of one family, or nothing to drag: dropped.
void dropTile(const std::string& from, const std::string& to, bool meta, bool alt);

// ---- for the backend's own files -------------------------------------------------
// What a text field of the page may hold: no control characters, cut to
// `maxBytes` between characters. (Not for the model, and not in the stand-ins.)
std::string pageFieldText(const std::string& text, int maxBytes);

} // namespace uf8::bindweb
