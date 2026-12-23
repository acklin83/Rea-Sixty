#pragma once
//
// The soft-keys of the Bindings pane as the web settings window sees them: the
// UF8's "Soft-Key Sets" matrix, the UF1's "Soft-Key Banks" matrix, the menu a
// right click on a bank opens with the dialogs it leads to, and the three
// editors (a UF8 soft-key, a UF8 bank key, a UF1 display soft-key).
//
// As in BindingsBackend.h this is the ImGui pane's own state as plain values and
// one function per thing a widget of it does. Every rule is a function the ImGui
// pane calls too (SettingsScreen.cpp: "the soft-key editors' rules" and "the
// soft-key matrices' rules"); nothing is decided here or on the page.
//
// A soft-key's action is edited with BindingsBackend.h's slot and step
// functions: its Slot carries SlotAddr::store 1 (a UF8 soft-key) or 2 (a UF1
// display soft-key) and where it is.
//
// Main thread only.
//
#include "BindingsBackend.h"

#include <string>
#include <vector>

namespace uf8::bindweb {

// Which of the two surfaces with soft-key banks a bank menu or dialog is about.
constexpr int kBanksUf8 = 0;
constexpr int kBanksUf1 = 1;

// The longest name a set, a bank or a preset takes, in bytes; longer is cut.
constexpr int kBankNameMaxBytes = 63;

// ---- the two sets of a soft-key -------------------------------------------
// Every soft-key and every bank exists twice, as "Plain" and as "Shift". Which
// of the two the pane shows and edits is ONE choice for both matrices, the
// editors and the surface (it shows and fires the set that is edited).
struct ModSets {
    std::vector<std::string> names;
    int                      current = 0;
};

// What the ImGui pane does on every frame it is drawn, for the web window: the
// surface's bank modifier toggles the set that is edited, and a UF1 bank that is
// being renamed shows on the panel. Once per state. `typing`: a field of the
// page has the keyboard (then a modifier belongs to what is typed).
void softKeysTick(bool typing);
void setModSet(int set);

// What rides with the pointer while something is dragged: "Move Set 3", and
// "Copy Set 3" while the copy key is held. Both empty: it cannot be dragged.
struct DragText {
    std::string move, copy;
};

// A bank's name being typed where it stands (a cell, a column's head).
struct Rename {
    bool        on   = false;
    int         set  = 0;    // UF8: the set's number
    int         bank = -1;   // UF8: 0 V-POT, 1-5 Soft 1-5. UF1: the bank, 0-9
    std::string text;        // what was typed so far
    std::string hint;        // shown while it is empty
};

// ---- the UF8's "Soft-Key Sets" matrix --------------------------------------
struct SetCell {
    std::string text;           // the bank's name, or the dash of an empty one
    bool        here = false;   // the bank the surface is on (the editor's)
    bool        drop = false;   // a bank can be dropped on it
    DragText    drag;
};
struct SetRow {
    int         number = 0;     // 1 to 9
    std::string name, hint;     // the name typed for the set; "Set 3"
    DragText    drag;           // its number is the handle (not on SSL's two rows)
    std::vector<SetCell> cells; // six
};
struct SetMatrix {
    bool                     shown = false;   // a UF8 soft-key or bank key is picked
    std::vector<std::string> head;            // "Set", then the six banks
    ModSets                  sets;
    std::vector<SetRow>      rows;
    Rename                   rename;
    bool                     copyKeyIsCmd = false;   // a drop copies with Cmd held (macOS), else with Alt
    std::string              notice;                 // under the matrix, "" = none
};
SetMatrix setMatrix();
void setSetName(int set, const std::string& name);
// A click on a cell: the surface goes to that bank, and the editor with it.
void pickBank(int set, int bank);
// A double click: the cell becomes a field. Enter or leaving the field commits
// (an empty name puts the default back), Escape does not.
void beginBankRename(int set, int bank);
void endBankRename(bool commit, const std::string& text);
// A cell dropped on a cell, a set's number on a set's: the two trade places, or
// with the copy key held the target becomes a copy. `alt`, `cmd`: the keys held
// as it lands.
void dropBankOn(int fromSet, int fromBank, int toSet, int toBank, bool alt, bool cmd);
void dropSetOn(int fromSet, int toSet, bool alt, bool cmd);
// A right click: the surface goes to that bank, and the menu is about it. True:
// there is such a bank (the caller opens the menu).
bool openBankMenu(int set, int bank);

// ---- the UF1's "Soft-Key Banks" matrix -------------------------------------
struct Uf1BankHead {
    std::string text;    // "3", "3 MIX KEYS"
    DragText    drag;    // the head is the bank
};
struct Uf1KeyCell {
    std::string text;
    bool        here = false;   // the picked key of the bank the surface is on
    bool        drop = false;   // a key can be dropped on it
    DragText    drag;
};
struct Uf1Matrix {
    ModSets                  sets;
    std::vector<Uf1BankHead> banks;      // ten
    std::vector<std::string> rowNames;   // "Soft-Key 1" …
    std::vector<std::vector<Uf1KeyCell>> rows;   // four, of ten cells
    Rename                   rename;     // of a bank, in its column's head
    bool                     copyKeyIsCmd = false;
    std::string              notice;
};
// A click on a cell: the surface goes to that bank and the key is picked.
void pickUf1Key(int bank, int slot);
// A double click on a column's head. What is typed shows on a connected UF1.
void beginUf1BankRename(int bank);
void typeUf1BankRename(const std::string& text);
void endUf1BankRename(bool commit, const std::string& text);
void dropUf1BankOn(int fromBank, int toBank, bool alt, bool cmd);
void dropUf1KeyOn(int fromBank, int fromSlot, int toBank, int toSlot, bool alt, bool cmd);
// A right click on a column's head (`slot` -1) or on a cell, which picks that
// key too.
bool openUf1BankMenu(int bank, int slot);

// ---- the menu of a bank, and the dialogs it opens --------------------------
struct BankMenu {
    bool        valid = false;      // a bank was right-clicked
    std::string title;              // "Set 3, Soft 2 (Shift)", "Bank 4"
    bool        canCopy = false;    // "Copy bank", "Cut bank"
    bool        canPaste = false;
    std::string pasteLabel;         // "Paste bank", "Paste bank (Set 3, Soft 2)"
    bool        clipboardBothSets = false;   // the line "The clipboard carries Plain and Shift."
    bool        canClear = false;
    // "Dynamic bank". Not offered: a greyed entry and the line "SSL owns a key
    // on this page."
    bool        dynamicOffered = true;
    std::vector<Choice> kinds;      // value = what menuSetDynamic takes
    int         kind = 0;           // the one in use
    // "Presets". None: the line "No presets saved yet.", and no "Rename preset"
    // and "Delete preset".
    struct Preset {
        std::string name;           // in "Rename preset" and "Delete preset"
        std::string line;           // to recall it: the name, "  (Plain + Shift)" where it carries both sets
    };
    std::vector<Preset> presets;
    std::vector<std::string> factory;       // "Rea-Sixty factory banks", by their lines
    bool        loadSetOffered = false;     // UF8: "Load the full set into Layer 1 / Quick 3"
};
BankMenu bankMenu(int surface);
void menuRename(int surface);               // the bank's name becomes a field, as by a double click
void menuCopy(int surface);
void menuCut(int surface);
void menuPaste(int surface);
void menuSetDynamic(int surface, int kind);

// The dialogs ask before they act: the question, and what its OK button does.
std::string menuClearText(int surface);                    // "Clear bank?"
void        menuClear(int surface);
std::string presetRecallText(int surface, int preset);     // "Recall preset?"
void        presetRecall(int surface, int preset);
std::string presetDeleteText(int surface, int preset);     // "Delete preset?"
void        presetDelete(int surface, int preset);
std::string factoryRecallText(int surface, int bank);      // "Recall factory bank?"
void        factoryRecall(int surface, int bank);
std::string factoryLoadSetText();                          // "Load factory set?"
void        factoryLoadSet();
// A dialog with a name to type: what it says about the name typed so far. Its
// OK button reads `okLabel` and can be pressed while `ok`.
struct NameDialog {
    std::string heading, tip, okLabel;
    bool        ok = false;
};
NameDialog presetSaveDialog(int surface, const std::string& name);                // "Save preset"
void       presetSave(int surface, const std::string& name);
NameDialog presetRenameDialog(int surface, int preset, const std::string& name);  // "Rename preset"
void       presetRename(int surface, int preset, const std::string& name);
// What "Rename preset" starts with: the preset's name.
std::string presetName(int surface, int preset);

// ---- a dynamic bank's settings ---------------------------------------------
// What a bank that computes its keys has to set (drawDynamicBankSettings_, and
// the same under the UF1's matrix). They are GLOBAL: every FX bank shares the
// gestures, every colour bank the colours.
struct GestureRow {
    std::string name;       // "Push", "+Shift", "+Cmd", "+Ctrl", "Long-press"
    std::string blocked;    // not "": this line stands in place of the list
    int         op = 0;     // a place in DynSettings::gestureOps
};
struct DynSettings {
    bool        pageWith = false;            // "Page with" (an FX and a Lanes bank of the UF8)
    std::vector<std::string> pageControls;
    int         pageControl = 0;
    std::string pageTip;                     // a Lanes bank: its gestures
    // Keys of the bank still carry an action under a modifier: this line, and
    // the button "Clear the modifier slots on these 8 keys". "" = none.
    std::string leftoverWarning;
    int         gestures = 0;                // 0 none, 1 the FX keys', 2 the group keys'
    std::string gesturesNote;                // over the FX keys' rows
    std::string gesturesTip, gesturesTipAfter;   // the group keys': on the first and on the last row
    std::vector<GestureRow>  gestureRows;    // five
    std::vector<std::string> gestureOps;
    struct Colour {
        int         rgb = 0;                 // 0xRRGGBB
        std::string name;
    };
    std::vector<Colour> colours;             // a Track Colours bank: eight
    std::string note;                        // a Selection Sets bank: its gestures
    std::string tip;                         // a DynaMount Presets bank: its gestures
};
void setDynPageControl(int control);
void clearLeftoverSlots();
void setFxGesture(int gesture, int op);
void setGroupGesture(int gesture, int op);
void setTrackColour(int index, int rgb);
void setTrackColourName(int index, const std::string& name);

// ---- a soft-key (both slot editors) -----------------------------------------
// What drawUserQuickSlotEditor_ and drawUf1SoftBankSlotEditor_ show of the key
// in the set that is edited. `slot.addr` names it for every function below and
// for BindingsBackend.h's slot and step functions.
struct KeyEdit {
    std::string label;                   // "Label": Plain's is the key's name, Shift has its own
    bool        behaviorOffered = false; // "Behavior"
    std::vector<std::string> behaviors;
    int         behavior = 0;
    Slot        slot;                    // the short press of the set: its chain of steps
    LedLook     ledActive, ledInactive;  // "Active", "Inactive": the key's on Plain, what Shift paints on Shift
    bool        followOffered = false;   // Shift has claimed a colour: "Follow the key"
    bool        showWhenEmpty = false;   // UF1: "Show LED when empty"
    std::vector<int> palette;            // the ten colours, 0xRRGGBB
};
void setSoftKeyLabel(const SlotAddr& at, const std::string& text);
void setSoftKeyBehavior(const SlotAddr& at, int behavior);
void clearSoftKey(const SlotAddr& at);                         // "Clear whole key", once it was confirmed
void setSoftKeyLedColor(const SlotAddr& at, bool active, int palette);
void setSoftKeyLedBrightness(const SlotAddr& at, bool active, int brightness);
void softKeyLedFollowKey(const SlotAddr& at);
void setSoftKeyLedShowWhenEmpty(const SlotAddr& at, bool on);  // UF1 only

// ---- the editor of a UF8 soft-key (Editor::kind 3) ---------------------------
struct SoftKeyEditor {
    bool        shown = false;       // the surface is on a set (a Quick is engaged)
    std::string control;
    // Layer 1, Quick 1 / 2: the SSL plug-in's pages.
    std::string sslHeader;           // "Top Soft-Key 3 — Comp In   (Layer 1, Q1 = SSL CS)", "" = none
    std::string sslNote;             // the line under it, "" = not one of SSL's pages
    bool        endsAtSsl = false;   // Plain is the plug-in's there: nothing more
    std::string header;              // "Editing: Top Soft-Key 3 — Soft 1   (Layer 1, Q3)"
    // The bank is dynamic in the set that is edited.
    bool        dynamic = false;
    std::string dynTitle;            // "This soft-key bank is dynamic: FX (focused track)."
    std::vector<std::string> dynNotes;
    std::vector<Choice> dynKinds;    // "Dynamic bank": value = what setBankDynamic takes
    int         dynKind = 0;         // the set's OWN kind
    DynSettings dyn;
    bool        endsAtDynamic = false;   // the keys are computed: no key to edit
    KeyEdit     key;
};
SoftKeyEditor softKeyEditor();
// "Dynamic bank" of the bank the surface is on, in the set that is edited.
void setBankDynamic(int surface, int kind);

// ---- the editor of a UF8 bank key (Editor::kind 4) ---------------------------
struct BankCellEditor {
    bool        shown = false;
    std::string control;
    std::string sslHeader, sslNote;  // on SSL's pages, "" anywhere else
    std::string header;              // "Editing: soft-key bank Soft 1, Plain   (Layer 1, Quick 3)"
    DynSettings dyn;
    std::string ledHeader;           // "LED colours for soft-key bank Soft 1 on (Layer 1, Quick 3)"
    bool        shiftSet = false;    // the line "Shift set. Inherits Plain until changed."
    LedLook     ledActive, ledInactive;
    bool        followOffered = false;   // Shift has its own: "Follow Plain"
    std::vector<int> palette;
};
BankCellEditor bankCellEditor();
void setBankLedColor(const std::string& control, bool active, int palette);
void setBankLedBrightness(const std::string& control, bool active, int brightness);
void bankLedFollowPlain(const std::string& control);

// ---- the editor of a UF1 display soft-key (Editor::kind 5) --------------------
struct Uf1Editor {
    bool        shown = false;
    std::string control;
    Uf1Matrix   matrix;
    // No UF1 is connected: "On the UF1's time field:" and the bank's name as the
    // ten seven-segment cells will show it. A cell: bit 0 the dot after it, bits
    // 1 to 7 the segments a to g.
    bool             previewShown = false;
    std::vector<int> previewCells;
    // "Dynamic bank".
    std::vector<Choice> dynKinds;    // value = what setBankDynamic takes
    int         dynKind = 0;         // the set's OWN kind
    std::string dynPreview;          // what the closed list reads
    std::string dynTip;              // a Lanes and a DynaMount Presets bank: its gestures
    DynSettings dyn;
    // The key, unless the set is itself a dynamic bank.
    bool        keyShown = false;
    std::string header;              // "Editing: Soft-Key 2  (Bank 1 / 10)"
    KeyEdit     key;
};
Uf1Editor uf1Editor();

} // namespace uf8::bindweb
