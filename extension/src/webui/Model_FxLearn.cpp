// The FX Learn pane of the web settings window.
//
// ⇨ IN PROGRESS (BAUPLAN stage 4), only listed for a developer (WebUiPages.cpp,
// ExtState web_wip). Here: the welcome view, the rows above the surface (the
// banners, the header row, the mode row, favourite, mockup, undo, snapshot, the
// insert button or the instance list), the parameter list and the GR
// calibration. The dialogs are in Model_FxLearn_Dialogs.cpp, the surface views
// with their menus in Model_FxLearn_Surface.cpp.
//
// Control for control what SettingsScreen::drawFxLearn and drawFxLearnEditor_
// show, with their conditions, through webui/FxLearnBackend.h.
//
// ⇨ ARRANGEMENT, where it is not the ImGui pane's:
//   - The top rows stand in one card, the surface and the GR calibration in a
//     card beside the parameter list (the mockup's two columns).
//   - "GR meter" is a dialog with a Close button, not a popup that a click
//     beside it closes: it holds a list that folds out.
//   - The lists whose closed text is not one of their lines (the map picker,
//     the favourite, the instance) fold out under a field.
//   - "Mockup:" with Undo and Redo stands in the row under the mode row, after
//     the favourite, as in the ImGui pane; not in the page's heading as in the
//     mockup, which takes tabs only.
//   - A text the ImGui pane writes in a colour of its own (the banners, the
//     lines about the snapshot, the state line while a control listens, the GR
//     readout) is in the accent's tone here.
//
// A control's id carries the name of the map the editor is on, so a message
// for a map the editor has left (the surface moved on to another plug-in)
// finds nothing.
#include "Model_FxLearn.h"

#include "FxLearnBackend.h"

#include "reaper_plugin.h"
#include "reaper_plugin_functions.h"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace uf8::webui {

namespace bw = uf8::fxlweb;

FxlDialog& fxLearnDialog()
{
    static FxlDialog open = FxlDialog::None;
    return open;
}

void fxlButton(Form& f, const std::string& id, const std::string& label, const std::function<void()>& press, bool same,
               const std::string& hover, bool enabled, bool lit)
{
    if (same) f.sameLine();
    f.custom("fxlbtn", id.c_str(),
             [&](Json& o) { o.kv("label", label).kv("hover", hover).kv("off", !enabled).kv("lit", lit); },
             [&](const Msg&) { if (enabled) press(); });
}

namespace {

// The search text of the map picker, emptied when the list opens.
std::string g_mapSearch;
bool        g_mapSearchOpen = false;

// One of a few, side by side, where which ones there are is not fixed.
void radioOf(Form& f, const std::string& id, int v, const std::vector<std::string>& options, const std::function<void(int)>& set)
{
    f.custom("radio", id.c_str(),
             [&](Json& o) {
                 o.kv("label", "").kv("tip", "").kv("indent", 0).kv("v", v).key("options").arr();
                 for (const std::string& s : options) o.str(s);
                 o.endArr();
             },
             [&](const Msg& m) {
                 const int i = static_cast<int>(m.num);
                 if (i >= 0 && i < static_cast<int>(options.size())) set(i);
             });
}

void undoRedo(Form& f, const bw::Shown& v, bool same)
{
    fxlButton(f, "undo", "Undo", [] { bw::undo(); }, same, "Undo the last change in FX Learn.", v.canUndo);
    fxlButton(f, "redo", "Redo", [] { bw::redo(); }, /*same*/ true, "Redo what Undo took back.", v.canRedo);
}

void saveNote(Form& f, const bw::Shown& v)
{
    if (!v.note.empty()) f.toned(v.note, v.noteOk ? 1 : 2);
}

// "Import map…": the file's map goes in, or the user is asked first.
void importSharedMap()
{
    if (bw::importSharedMap()) fxLearnDialog() = FxlDialog::Clash;
}

void modifierLayers(Form& f, const bw::Shown& v)
{
    f.section("", nullptr, /*wide*/ true);
    f.foldBegin("modlayers", "Modifier layers");
    f.toggle("layer_option", "Hold Option for the FX-Learn Option layer", v.layerOption, [](bool on) { bw::setLayerOption(on); });
    f.toggle("layer_control", "Hold Control for the FX-Learn Control layer", v.layerControl, [](bool on) { bw::setLayerControl(on); });
    f.toggle("layer_ctrlopt", "Hold Control+Option for the combined FX-Learn layer", v.layerCtrlOpt,
             [](bool on) { bw::setLayerCtrlOpt(on); });
    f.foldEnd();
}

void welcome(Form& f, const bw::Shown& v)
{
    f.section("FX Learn \xE2\x80\x94 User Plug-in Maps", nullptr, /*wide*/ true);
    f.text("No user plug-in maps yet. Teach a third-party plug-in to "
           "behave as a virtual Channel Strip or Bus Comp Instance. "
           "Tick **Default** ( * ) on a map to make it the first-choice "
           "plug-in for SSL Strip Mode.");
    f.button("new", "+ New", [] {
        bw::newMapOpen();
        fxLearnDialog() = FxlDialog::NewMap;
    });
    f.button("import", "Import\xE2\x80\xA6", [] { bw::importCatalog(); }, /*same*/ true);
    // No map of the user's yet, so the file's map cannot clash with one.
    f.button("importmap", "Import map\xE2\x80\xA6", [] { importSharedMap(); }, /*same*/ true);
    // Also here: deleting the last map lands on this view.
    if (v.canUndo) undoRedo(f, v, /*same*/ true);
    saveNote(f, v);
}

// The banner over the editor: the plug-in the surface is on, where the editor
// shows another map.
void banners(Form& f, const bw::Shown& v)
{
    if (!v.factoryFx.empty()) f.toned("Active plug-in: " + v.factoryFx + "  \xE2\x80\x94  factory map, not editable", 3);
    if (!v.unmappedFx.empty()) {
        f.toned("Active plug-in: " + v.unmappedFx + "  \xE2\x80\x94  no map yet", 3);
        f.button("mapactive", "Map this plug-in", [] { bw::mapActivePlugin(); }, /*same*/ true);
    }
}

void mapPicker(Form& f, const bw::Shown& v, const std::string& k)
{
    const std::string pid = k + "maps";
    const bool        open = f.popup(pid.c_str(), v.pickerPreview, "", {}, /*same*/ true, /*field*/ true);
    // The search starts empty each time the list opens.
    if (!f.acting()) {
        if (open && !g_mapSearchOpen) g_mapSearch.clear();
        g_mapSearchOpen = open;
    }
    if (open) {
        f.input("mapsearch", "", g_mapSearch, "Search maps\xE2\x80\xA6", [](const std::string& s) { g_mapSearch = s; }, nullptr, 0,
                /*focus*/ true);
        const bw::MapPicker p = bw::mapPicker(g_mapSearch);
        if (p.groups.empty()) f.note(p.emptyText);
        for (const bw::MapGroup& g : p.groups) {
            f.foldBegin((pid + ":d:" + g.developer).c_str(), g.developer, /*open*/ true, /*force*/ p.filtering);
            for (const bw::Choice& c : g.maps) {
                const std::string match = p.matches[static_cast<size_t>(c.value)];
                f.choice((pid + ":" + match).c_str(), c.label, c.current, [match] {
                    bw::pickMap(match);
                    openPopup().clear();
                });
            }
            f.foldEnd();
        }
    }
    f.popupEnd();
}

// The header row: Default, the short label, the map picker and the catalog's
// buttons.
void headerRow(Form& f, const bw::Shown& v, const std::string& k)
{
    fxlButton(f, k + "default", v.isDefault ? "*" : "-", [] { bw::toggleDefault(); }, false,
              "Default \xE2\x80\x94 this map wins over the built-in "
              "SSL CS / 4K / BC in SSL Strip Mode");
    f.sameLine();
    f.input((k + "short").c_str(), "", v.shortLabel, "Short", [](const std::string& s) { bw::setShortLabel(s); }, nullptr, 0, false, 128);
    mapPicker(f, v, k);
    f.button("new", "+ New", [] {
        bw::newMapOpen();
        fxLearnDialog() = FxlDialog::NewMap;
    }, /*same*/ true);
    f.button((k + "delete").c_str(), "Delete", [] {
        bw::deleteAsk();
        fxLearnDialog() = FxlDialog::Delete;
    }, /*same*/ true);
    f.button("export", "Export", [] { bw::exportCatalog(); }, /*same*/ true);
    f.button("import", "Import", [] { bw::importCatalog(); }, /*same*/ true);
    fxlButton(f, k + "share", "Share\xE2\x80\xA6", [] {
        bw::shareOpen();
        fxLearnDialog() = FxlDialog::Share;
    }, /*same*/ true,
              "Write this ONE mapping to a .rea60map file you can pass on.\n"
              "Plug-in maps are pure data \xE2\x80\x94 no actions, no keyboard macros.");
    fxlButton(f, "importmap", "Import map\xE2\x80\xA6", [] { importSharedMap(); }, /*same*/ true,
              "Load a single .rea60map into the catalog.\n"
              "Your other maps are left alone.");
    saveNote(f, v);
}

// "CS Favourite:" / "BC Favourite:" for a map that is one of the two. Says
// whether it named anything: what follows then shares its line.
bool favourite(Form& f, const std::string& k)
{
    const bw::Favourite fav = bw::favourite();
    if (fav.kind == 0) return false;
    f.text(fav.label);
    const std::string pid = k + "fav";
    if (f.popup(pid.c_str(), fav.preview, "", {}, /*same*/ true, /*field*/ true)) {
        f.choice((pid + ":none").c_str(), "None", fav.slot < 0, [] {
            bw::setFavourite(-1);
            openPopup().clear();
        });
        for (int i = 0; i < static_cast<int>(fav.options.size()); ++i)
            f.choice((pid + ":" + std::to_string(i)).c_str(), fav.options[static_cast<size_t>(i)], fav.slot == i, [i] {
                bw::setFavourite(i);
                openPopup().clear();
            });
    }
    f.popupEnd();
    return true;
}

// The mode row, and the row with the favourite, the mockup, undo and what the
// instance offers.
void modeRows(Form& f, const bw::Shown& v, const std::string& k)
{
    f.text("Mode:");
    f.sameLine();
    f.radio((k + "mode").c_str(), "", v.mode - 1, {"CS", "BC", "UF8 only", "UF1 only"}, [](int i) { bw::setMode(i + 1); });
    if (f.done()) return;
    if (v.mode == 3) f.note("UF8 layer: on (required)", 0, /*same*/ true);
    else             f.toggle((k + "uf8layer").c_str(), "UF8 layer", v.uf8Layer, [](bool on) { bw::setUf8Layer(on); }, nullptr, 0, /*same*/ true);
    if (v.mode == 4)
        f.note("UF1 layer: on (required)", 0, /*same*/ true);
    else
        f.toggle((k + "uf1layer").c_str(), "UF1 layer", v.uf1Layer, [](bool on) { bw::setUf1Layer(on); },
                 "Own UF1 mapping for this plug-in, started from the layout the\n"
                 "UF1 already shows. Off: the UF1 fills itself from the UC1 mapping.",
                 0, /*same*/ true);
    if (f.done()) return;
    const bool afterFavourite = favourite(f, k);
    if (f.done()) return;

    f.note("Mockup:", 0, /*same*/ afterFavourite);
    // Only the surfaces this map has.
    std::vector<std::string> names;
    std::vector<int>         surfaceOf;
    int cur = 0;
    const bool        has[3]  = {v.hasUc1, v.hasUf8, v.hasUf1};
    const char* const name[3] = {"UC1", "UF8", "UF1"};
    for (int s = 0; s < 3; ++s) {
        if (!has[s]) continue;
        if (s == v.mockup) cur = static_cast<int>(names.size());
        names.push_back(name[s]);
        surfaceOf.push_back(s);
    }
    f.sameLine();
    radioOf(f, k + "mockup", cur, names, [surfaceOf](int i) { bw::setMockup(surfaceOf[static_cast<size_t>(i)]); });
    undoRedo(f, v, /*same*/ true);
    if (f.done()) return;

    // With a live instance: the snapshot, AutoLearn and the GR meter on this
    // row. Without one and with a stored snapshot: a line that says so, and the
    // last two under it.
    auto autoLearnAndGr = [&](bool same) {
        f.button((k + "autolearn").c_str(), "AutoLearn\xE2\x80\xA6", [] {
            bw::autoLearnOpen();
            fxLearnDialog() = FxlDialog::AutoLearnSetup;
        }, same);
        f.button((k + "gr").c_str(), v.grSet ? "GR \xE2\x9C\x93" : "GR", [] { fxLearnDialog() = FxlDialog::GrMeter; }, /*same*/ true);
    };
    if (v.live) {
        f.button((k + "snapshot").c_str(), "Snapshot params", [] { bw::snapshotParams(); }, /*same*/ true);
        if (v.snapshotTaken) {
            char info[64];
            snprintf(info, sizeof(info), "(%d params stored)", v.snapshotParams);
            f.note(info, 0, /*same*/ true);
        }
        if (v.snapshotParams > 0) autoLearnAndGr(/*same*/ true);
    } else if (v.snapshotParams > 0) {
        char banner[200];
        snprintf(banner, sizeof(banner),
                 "No live FX \xE2\x80\x94 editing from stored snapshot (%d params). "
                 "Listen / wiggle requires inserting the plug-in.",
                 v.snapshotParams);
        f.toned(banner, 3);
        autoLearnAndGr(/*same*/ false);
    }
}

// No instance in the project: the button that inserts one. Else the list of
// the instances there are.
void instanceRow(Form& f, const bw::Shown& v, const std::string& k)
{
    if (v.instances.empty()) {
        if (v.snapshotParams == 0)
            f.warn("No FX matching that name found on any track. Insert one "
                   "to see its parameter list.");
        else
            f.note("Snapshot active \xE2\x80\x94 insert a live instance to listen / "
                   "wiggle:");
        if (!v.insertTarget.empty()) {
            const std::string label = "Insert '" + v.match + "' on " + v.insertTarget;
            f.button((k + "insert").c_str(), label.c_str(), [] { bw::insertInstance(); });
        }
        return;
    }
    f.text("  Instance:");
    const std::string pid = k + "instance";
    if (f.popup(pid.c_str(), v.instancePreview, "", {}, /*same*/ true, /*field*/ true)) {
        f.choice((pid + ":auto").c_str(), "Auto (first match)", v.instanceKey.empty(), [] {
            bw::pickInstance("");
            openPopup().clear();
        });
        for (const bw::Instance& e : v.instances) {
            const std::string key = e.key;
            f.choice((pid + ":" + key).c_str(), e.label, key == v.instanceKey, [key] {
                bw::pickInstance(key);
                openPopup().clear();
            });
        }
    }
    f.popupEnd();
}

// "GR Cal" / "VU Cal": a column per tick of the meter.
void grCal(Form& f, const std::string& k)
{
    const bw::GrCal c = bw::grCal();
    f.heading(c.busComp ? "VU Cal \xE2\x80\x94 BC mechanical needle ticks" : "GR Cal \xE2\x80\x94 DYN LEDs + UF8 GR row segments");
    f.note("Drive a sine into the plug-in, set its threshold so the "
           "plug-in's own meter reads a column's dB, then press Set on "
           "that column.");
    f.note("One column is enough to start: the others follow the same "
           "proportion. Set a higher one to refine that end.");
    const int n = static_cast<int>(c.columns.size());
    f.tableBegin();
    f.row(/*head*/ true);
    for (const bw::GrCalColumn& col : c.columns) {
        f.cell();
        f.text(col.head);
    }
    // The capture buttons; without a reading there is nothing to take.
    f.row();
    for (int i = 0; i < n; ++i) {
        const bw::GrCalColumn& col = c.columns[static_cast<size_t>(i)];
        f.cell();
        if (c.reading)
            fxlButton(f, k + "grset" + std::to_string(i), col.captured ? "Set again" : "Set", [i] { bw::grCalSet(i); }, false, col.setTip);
        else
            f.note("Set");
    }
    // Where the column sits now, measured or following the others.
    f.row();
    for (const bw::GrCalColumn& col : c.columns) {
        f.cell();
        f.note(col.at);
    }
    f.row();
    for (int i = 0; i < n; ++i) {
        f.cell();
        if (c.columns[static_cast<size_t>(i)].captured)
            fxlButton(f, k + "grforget" + std::to_string(i), "forget", [i] { bw::grCalForget(i); }, false,
                      "Forget this measurement. The column then "
                      "follows the other captures again.");
        else
            f.note("from others");
    }
    f.tableEnd();
    f.button((k + "grreset").c_str(), "Reset", [] { bw::grCalReset(); });
    if (c.liveIsReading) f.toned(c.live, 3);
    else                 f.note(c.live);
}

// The parameter list: a fixed head, and the rows drawn by webui/fxlearn.js.
void paramList(Form& f, const std::string& k)
{
    const bw::ParamList p = bw::paramList();
    if (!p.hasSource) {
        f.note("Insert a matching FX to list its params.");
        return;
    }
    if (p.fromSnapshot) {
        f.toned("Param list from stored snapshot \xE2\x80\x94 drag to bind.", 3);
        f.toned("Wiggle listen needs a live FX.", 3);
    }
    if (p.listening) f.toned(p.hint, 3);
    else             f.note(p.hint);
    f.text("Filter:");
    f.sameLine();
    f.input((k + "paramfilter").c_str(), "", p.filter, "type to filter...", [](const std::string& s) { bw::setParamFilter(s); });
    f.custom("fxlparams", (k + "params").c_str(),
             [&](Json& o) {
                 o.key("rows").arr();
                 for (const bw::ParamRow& r : p.rows)
                     o.obj().kv("p", r.param).kv("t", r.label).kv("w", r.where).kv("d", r.dragText).endObj();
                 o.endArr();
                 o.kv("more", p.overflow);
             },
             [](const Msg& m) { bw::clickParam(static_cast<int>(m.num)); });
}

// ⇨ FOR LOOKING AT A BUILD FROM OUTSIDE (tools/webui_demo, the pane test, a
// script on the test machine): a dialog named in ExtState rea_sixty /
// debug_fxl_dialog (new, delete, share, clash, gr, alsetup, alpreview) is
// opened once, exactly as its button opens it; "none" closes the one that is
// open. Not a setting: it is emptied as it is read.
void debugOpenOnce()
{
    if (!GetExtState || !SetExtState) return;
    const char* v = GetExtState("rea_sixty", "debug_fxl_dialog");
    if (!v || !*v) return;
    const std::string want = v;
    SetExtState("rea_sixty", "debug_fxl_dialog", "", false);
    if (want == "none") {
        fxLearnDialog() = FxlDialog::None;
    } else if (want == "new") {
        bw::newMapOpen();
        fxLearnDialog() = FxlDialog::NewMap;
    } else if (want == "delete") {
        bw::deleteAsk();
        fxLearnDialog() = FxlDialog::Delete;
    } else if (want == "share") {
        bw::shareOpen();
        fxLearnDialog() = FxlDialog::Share;
    } else if (want == "clash") {
        importSharedMap();
    } else if (want == "gr") {
        fxLearnDialog() = FxlDialog::GrMeter;
    } else if (want == "alsetup") {
        bw::autoLearnOpen();
        fxLearnDialog() = FxlDialog::AutoLearnSetup;
    } else if (want == "alpreview") {
        bw::autoLearnOpen();
        bw::autoLearnRun();
        fxLearnDialog() = FxlDialog::AutoLearnPreview;
    }
}

void describe(Form& f)
{
    // What the ImGui pane does as it draws, once per state and not for a message.
    if (!f.acting()) {
        bw::shownTick();
        debugOpenOnce();
    }
    const bw::Shown v = bw::shown();

    modifierLayers(f, v);
    if (f.done()) return;

    if (v.welcome) {
        welcome(f, v);
        if (f.done()) return;
        fxLearnDialogs(f, "");
        return;
    }

    const std::string k = "m:" + v.match + ":";
    f.section("", nullptr, /*wide*/ true);
    banners(f, v);
    headerRow(f, v, k);
    if (f.done()) return;
    modeRows(f, v, k);
    if (f.done()) return;
    instanceRow(f, v, k);
    if (f.done()) return;

    if (v.noTopology) {
        f.note("No canonical slot topology available for this domain.");
    } else {
        // The settings window's own state of the surface views.
        static FxlSurfaceUi surfaceUi;
        fxLearnSurfaceWide(f, v.mockup, k, surfaceUi);
        if (f.done()) return;
        // The surface with the GR calibration under it, and the parameter list
        // beside them. The UF8's eight strips take a little more of the width.
        const bool strips = v.mockup == 1;
        f.section("", nullptr, false, /*weight*/ strips ? 2 : 5);
        fxLearnSurfaceColumn(f, v.mockup, k, surfaceUi);
        if (f.done()) return;
        grCal(f, k);
        if (f.done()) return;
        f.section("", nullptr, false, /*weight*/ strips ? 1 : 3);
        paramList(f, k);
        if (f.done()) return;
        fxLearnSurfaceFloating(f, v.mockup, k, surfaceUi);
        if (f.done()) return;
    }

    fxLearnDialogs(f, v.match);
}

} // namespace

UF8_WEBUI_FORM_MODEL(kFxLearnModel, "fxlearn", describe)

} // namespace uf8::webui
