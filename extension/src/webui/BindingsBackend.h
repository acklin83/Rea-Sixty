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

} // namespace uf8::bindweb
