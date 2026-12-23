#pragma once
//
// The FX Learn pane as the web settings window sees it: the map the editor is
// on, the rows above the surface, the parameter list, the GR calibration and
// the pane's dialogs, as plain values, and what the page may ask for.
//
// The catalog, the editor's state and every rule live in SettingsScreen.cpp,
// where the ImGui pane draws from them; this is the same state through the
// same functions (the section "for the web settings window
// (webui/FxLearnBackend.h)" there). The pane's model (Model_FxLearn*.cpp) runs
// against stand-ins in tools/webui_demo and in the pane test
// (tools/webui_demo_stubs_fxlearn.cpp).
//
// ⇨ NOT HERE: the surface views (the UC1 / UF8 / UF1 drawings with their
// "Layer:" row, pages, EXT FUNCS), the menus on their controls and dragging a
// parameter onto a control. They come with a later step; the model leaves
// fxLearnSurface() for them (Model_FxLearn.h), and the parameter list already
// says what a row's drag would carry (ParamRow::dragText).
//
// Main thread only.
//
#include <string>
#include <vector>

namespace uf8::fxlweb {

// The longest text a field takes, in bytes; longer is cut. The ImGui fields
// take the same.
constexpr int kShortMaxBytes    = 12;    // a map's short label, and "Display label" of a new map
constexpr int kSlotLabelMaxBytes = 12;   // a row's label in the AutoLearn preview
constexpr int kMatchMaxBytes    = 127;   // "Match" of a new map
constexpr int kShareFieldMaxBytes = 127; // "Vendor", "Your name"
constexpr int kShareDescMaxBytes = 511;  // "Description (optional)"
// "Offset (dB)" of the GR meter, shown "%+.2f".
constexpr double kGrOffsetMin = -24.0;
constexpr double kGrOffsetMax = 24.0;

// One line of a list a field picks from.
struct Choice {
    std::string label;
    int         value = 0;
    bool        current = false;
};

// ---- the pane as it stands -----------------------------------------------------

// An instance of the map's plug-in in the project.
struct Instance {
    std::string key;     // what pickInstance takes
    std::string label;   // "Track 3 'Vox' / FX 2  'Pro-C 2'"
};

struct Shown {
    // "Modifier layers", in both views.
    bool layerOption = true, layerControl = true, layerCtrlOpt = true;

    // The catalog holds no map of the user's: the welcome view. Of what is
    // below only canUndo / canRedo and the note are filled then.
    bool welcome = false;

    bool        canUndo = false, canRedo = false;
    // The line under the buttons (an export's path, a failure). It goes by
    // itself after five seconds. `noteOk`: it reports a success.
    std::string note;
    bool        noteOk = false;

    // The plug-in the surface is on, where it is not the map the editor shows:
    // its name. At most one of the two.
    std::string factoryFx;    // it has a built-in map: "… factory map, not editable"
    std::string unmappedFx;   // it has no map: "… no map yet", with "Map this plug-in"

    // The map the editor is on. `match` names it in every message's id.
    std::string match;
    bool        isDefault = false;
    std::string shortLabel;      // at most kShortMaxBytes
    std::string pickerPreview;   // "  <match>  [<mode>]"
    int         mode = 1;        // 1 CS, 2 BC, 3 UF8 only, 4 UF1 only
    bool        uf8Layer = false, uf1Layer = false;

    // Which surfaces the map has, and the one shown ("Mockup:"): 0 UC1, 1 UF8, 2 UF1.
    bool hasUc1 = false, hasUf8 = false, hasUf1 = false;
    int  mockup = 0;

    // The instance the editor reads from.
    bool live = false;              // there is one
    bool snapshotTaken = false;     // "(<n> params stored)" is shown
    int  snapshotParams = 0;        // how many the stored snapshot holds, 0 = none
    bool grSet = false;             // a GR parameter is set: the button reads "GR ✓"
    std::vector<Instance> instances;   // none: the insert button instead
    std::string instanceKey;        // the one picked, "" = "Auto (first match)"
    std::string instancePreview;    // the closed list's text
    std::string insertTarget;       // "selected track", "first track", "master track"; "" = nowhere to insert

    // The map's domain has no layout to draw: this line stands in place of
    // everything under the top rows.
    bool noTopology = false;
};

// Once per state, while the pane is on screen in the web window: what the
// ImGui pane does as it draws (follow the plug-in the surface is on, restore
// the last map, take a first snapshot, collect an upload's answer, smooth the
// GR reading, the AutoLearn preview's wiggle).
void  shownTick();
Shown shown();

void setLayerOption(bool on);
void setLayerControl(bool on);
void setLayerCtrlOpt(bool on);

void undo();
void redo();

// ---- the welcome view and the header row -----------------------------------------
// Each of the three file actions opens the system's file dialog.
void exportCatalog();           // "Export": the whole catalog
void importCatalog();           // "Import" / "Import…": the whole catalog
// "Import map…": one .rea60map. True: the user has a map for that plug-in
// already, and the dialog "Mapping already exists" is to be shown (clash()).
bool importSharedMap();

void mapActivePlugin();         // "Map this plug-in"
void toggleDefault();
void setShortLabel(const std::string& text);

// The map picker: the maps by developer, both sorted. `filter`: every word of
// it must be in a map's name, short label or developer.
struct MapGroup {
    std::string         developer;   // "Other" where none is known
    std::vector<Choice> maps;        // label "<match>  [<mode>]"; value = its place in `matches`
};
struct MapPicker {
    std::vector<MapGroup>    groups;
    std::vector<std::string> matches;   // what pickMap takes
    bool                     filtering = false;   // a filter is on: every developer stands open
    std::string              emptyText;           // no group: "(no maps match the filter)" / "(no user maps yet)"
};
MapPicker mapPicker(const std::string& filter);
void      pickMap(const std::string& match);

void setMode(int mode);          // 1 CS, 2 BC, 3 UF8 only, 4 UF1 only; none of them loses a binding
void setUf8Layer(bool on);
void setUf1Layer(bool on);

// "CS Favourite:" / "BC Favourite:". kind 0: the map is neither, no list.
struct Favourite {
    int                      kind = 0;    // 1 CS, 2 BC
    std::string              label;       // "CS Favourite:" in the spelling the user chose
    std::string              preview;     // "None" or "3"
    int                      slot = -1;   // 0..7, -1 = none
    std::vector<std::string> options;     // eight: "1  —  <plug-in>" / "1  —  (empty)"
};
Favourite favourite();
void      setFavourite(int slot);   // -1 = None

void setMockup(int surface);        // 0 UC1, 1 UF8, 2 UF1

void snapshotParams();              // "Snapshot params"
void insertInstance();              // "Insert '<match>' on <target>"
void pickInstance(const std::string& key);   // "" = "Auto (first match)"

// ---- "GR meter parameter" ---------------------------------------------------------
struct GrMeter {
    std::string preview;        // "Host standard (GainReduction_dB)" or "[12] Gain Reduction"
    int         param = -1;     // -1 = the host's standard
    double      offsetDb = 0;   // kGrOffsetMin to kGrOffsetMax
    std::string live;           // "raw -3.20  →  |abs| 3.20 dB"; "" = nothing to read
};
GrMeter             grMeter();
// The list's lines after "Host standard (GainReduction_dB)": "[  12] <name>".
std::vector<Choice> grParamChoices();
void                setGrParam(int param);   // -1 = the host's standard
void                setGrOffset(double db);

// ---- "GR Cal" / "VU Cal" ------------------------------------------------------------
struct GrCalColumn {
    std::string head;             // "3 dB"
    bool        captured = false; // measured here: "Set again" and "forget"
    std::string at;               // "at 4.40"
    std::string setTip;           // the Set button's hover text, with the reading right now
};
struct GrCal {
    bool        busComp = false;  // "VU Cal — BC mechanical needle ticks", six columns
    bool        reading = false;  // there is a reading: "Set" is a button
    std::vector<GrCalColumn> columns;
    std::string live;             // the line under the table
    bool        liveIsReading = false;   // it shows numbers (the ImGui pane colours it)
};
GrCal grCal();
void  grCalSet(int column);       // takes the reading right now for that column
void  grCalForget(int column);
void  grCalReset();

// ---- the parameter list ---------------------------------------------------------------
struct ParamRow {
    int         param = -1;
    std::string label;      // "  [  12] Output Gain"
    std::string where;      // "-> HF Gain", "" = bound nowhere on the shown surface
    std::string dragText;   // what a drag of it shows: "param 12  Output Gain". Every row can be dragged.
};
struct ParamList {
    bool        hasSource = false;      // a live instance or a stored snapshot; else one line only
    bool        fromSnapshot = false;   // no live instance: the two lines about the snapshot
    std::string hint;                   // the state line (three lines while a control listens)
    bool        listening = false;      // a UC1 or UF8 control listens: `hint` is lit, and a click on a free row binds
    std::string filter;
    std::vector<ParamRow> rows;         // at most 1024
    std::string overflow;               // "(showing first 1024 of 1300 parameters — use the filter)", "" = all shown
};
ParamList paramList();
void      setParamFilter(const std::string& text);
// A click on a row. Binds only while a UC1 or UF8 control listens, and only a
// row that is bound nowhere yet.
void      clickParam(int param);

// ---- "New User Plug-in Map" --------------------------------------------------------------
struct InstalledFx {
    int         index = 0;     // what newPick takes
    std::string name;          // "VST3: Pro-Q 4 (FabFilter)"
    bool        current = false;
};
struct NewMapVendor {
    std::string              name;
    std::vector<InstalledFx> plugins;
};
struct NewMap {
    int         installed = 0;           // "(<n> installed)"
    std::string filter;
    bool        filtering = false;       // every vendor stands open, vendors without a hit are gone
    std::vector<NewMapVendor> vendors;
    std::string match;                   // at most kMatchMaxBytes
    std::string shortLabel;              // at most kShortMaxBytes
    int         mode = 1;                // 1 Channel Strip, 2 Bus Comp, 3 UF8 only
    bool        uf8Layer = false;        // "Enable UF8 strip layer"; not offered in mode 3
    std::string error;
    bool        pluginInProject = false; // "Create + AutoLearn", else "Insert + AutoLearn"
};
void   newMapOpen();                     // empties the form, reads the installed plug-ins once
NewMap newMap();
void   newMapReload();
void   newMapSetFilter(const std::string& text);
void   newMapPick(int index);            // fills "Match" and "Display label" from the plug-in's name
void   newMapSetMatch(const std::string& text);
void   newMapSetShort(const std::string& text);
void   newMapSetMode(int mode);
void   newMapSetUf8Layer(bool on);
// 0: not created, NewMap::error says why and the dialog stays. 1: created, the
// editor is on the new map. 2: created and AutoLearn has its proposals
// (`alsoAutoLearn`): the preview is to be shown.
int    newMapCreate(bool alsoAutoLearn);

// ---- "Delete learned FX" --------------------------------------------------------------------
void        deleteAsk();          // stages the map the editor is on
std::string deleteMatch();        // "match: <this>"
void        deleteConfirm();
void        deleteCancel();

// ---- "Share Plug-in Mapping" ---------------------------------------------------------------
// ⛔ Publishing uses the device token of the Exchange pane. It never leaves the
// extension: the page only learns what the upload answered.
struct Share {
    bool        none = false;     // no map to share: "No mapping selected." and "Close"
    std::string line;             // "<match>   [uc1+uf8]"
    std::string vendor, author, description;
    bool        cc0 = false;
    std::string error;
    bool        uploading = false;   // the button reads "Publishing…" and does nothing
    std::string status;           // what the upload answered, "" = none yet
    int         statusColor = 0;  // 0xRRGGBBAA as the ImGui pane colours it
};
void  shareOpen();                // fills vendor and author for the map the editor is on
Share share();
void  shareSetVendor(const std::string& text);
void  shareSetAuthor(const std::string& text);
void  shareSetDescription(const std::string& text);
void  shareSetCc0(bool on);
bool  shareSaveFile();            // opens the system's file dialog. True: written, the dialog closes
void  sharePublish();
void  shareCancel();

// ---- "Mapping already exists" -------------------------------------------------------------
struct Clash {
    std::string match, author, description;   // the last two may be empty
};
Clash clash();
void  clashReplace();
void  clashKeep();

// ---- AutoLearn ---------------------------------------------------------------------------------
struct AutoLearnSetup {
    int  primary = 1;             // 1 Channel Strip slots (CS), 2 Bus Comp slots (BC), 3 UF8-only
    bool vpotBanks = false;       // "Suggest UF8 V-Pot banks"
    bool paramFaders = false;     // "Suggest UF8 faders, one per param"
};
void           autoLearnOpen();   // "AutoLearn…": the setup's answers as the map suggests them
AutoLearnSetup autoLearnSetup();
void           autoLearnSetPrimary(int primary);
void           autoLearnSetVpotBanks(bool on);
void           autoLearnSetParamFaders(bool on);
void           autoLearnRun();    // builds the proposals: the preview is to be shown

// The preview's three tables.
constexpr int kAlSlots = 0, kAlStrips = 1, kAlVpots = 2;
struct AutoLearnRow {
    bool        accepted = false;
    std::string name;             // the SSL slot's name (shown as the label field's hint), or the position
    std::string label;            // kAlSlots only: the display label typed, at most kSlotLabelMaxBytes
    int         param = -1;
    std::string paramText;        // "(unmapped)" or the parameter's name
    std::string conf;             // "User" or "87%"
    int         confLevel = 0;    // 0 the user's pick, 1 90 % and up, 2 70 % and up, 3 below
    bool        listening = false;   // its Learn waits for a wiggle: the button reads "wiggle…"
    bool        conflict = false; // another accepted row has the same parameter
};
struct AutoLearnPreview {
    std::string domain;           // "Channel Strip", "Bus Comp", "UF8-only"
    int         conflicts = 0;    // parameters that two accepted slot rows share
    std::vector<AutoLearnRow> rows[3];
};
AutoLearnPreview    autoLearnPreview();
// A row's parameter list after "(unmapped)": "[  12] <name>"; `filter` as the map picker's.
std::vector<Choice> autoLearnParamChoices(const std::string& filter);
void                autoLearnSetAccepted(int table, int row, bool on);
void                autoLearnSetLabel(int row, const std::string& text);
void                autoLearnSetParam(int table, int row, int param);   // -1 = "(unmapped)"
void                autoLearnToggleLearn(int table, int row);
void                autoLearnAcceptAll(bool on);   // "All" / "None"
void                autoLearnApply();
void                autoLearnCancel();

} // namespace uf8::fxlweb
