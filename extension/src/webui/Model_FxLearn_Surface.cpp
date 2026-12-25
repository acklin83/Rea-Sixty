// The FX Learn pane's surface views: the UC1, UF8 or UF1 of the map the editor
// is on, with its controls to click (they then listen for a parameter), to drop
// a parameter or another control on and to right-click, what stands around the
// drawing, the menus and the dialogs they open.
//
// Control for control what the ImGui views show (drawFxLearnEditor_,
// drawFxLearnSchematic_, drawUc1Control_, drawFxLearnUf8Schematic_,
// drawUf8Control_, drawFxLearnUf8StripBars_, drawFxLearnUf1Schematic_,
// drawFxLearnUf1Cell_, drawPushStepEditor_, drawFeelPresetMenu_,
// drawFeelNamePrompt_, drawFxLearnCurveEditorPopup_), with their conditions,
// through webui/FxLearnBackend_Surface.h. Every text that has a rule of its own
// (a hover text, a menu's title, a line of a list) is built by the function the
// ImGui view calls too and comes with the state.
//
// ⇨ ARRANGEMENT, where it is not the ImGui pane's (the mockup Frank approved,
// 23.12.2026):
//   - The devices are the drawings after the hardware photos (webui/devices.js,
//     its learn mode), the same ones the Bindings pane shows: the whole UC1,
//     the whole UF8, the whole UF1. The ImGui pane paints a schematic of the
//     UC1, the eight strips of the UF8 and, for the UF1, two rows of cells; here
//     the UF1's cells are the four soft-keys and four V-Pots of its drawing,
//     and what a cell says stands in the drawing's large display.
//   - A control's state is how it is drawn, not a coloured outline: bound is
//     bright, unbound pale, one that takes its parameter from elsewhere
//     (inherited) is dashed, the one that listens is marked and pulses. No
//     coloured ring on a knob, V-Pot or fader.
//   - BANK < > of the UF8 drawing are the ImGui pane's two "BANK" buttons under
//     the strips.
//   - The UF8's drawing takes the pane's whole width, with its row above it;
//     the GR calibration and the parameter list stand under it.
//   - The UC1's "Layer:" row stands in a card of its own over the two columns.
//   - "Unbind all?" is a dialog of this page with the same text and buttons.
//   - A slider and its value field are one control (the ImGui menus have a
//     slider and a number field side by side).
//   - "Step cycle" / "Push cycle" lists: a line is dragged by its handle as in
//     the ImGui menu; the list is one control of the page (webui/fxlearn.js).
//   - The hover text the ImGui pane hangs on the last control of the UF1 view
//     ("Click a control to learn it, …") is a mark of its own at the end of it.
//   - "No colour" of a UF1 soft-key's LED and of a step is a button beside the
//     swatch, where the ImGui menu has it as the last line of the swatch's
//     colours.
//   - Two separators that follow each other in the ImGui V-Pot menu are one.
//
// ⇨ ODDITIES OF THE ImGui PANE, KEPT:
//   - The UF8's two bank keys can be clicked (they then listen) and take a
//     dropped parameter, and nothing is ever stored for them, so they never
//     show as bound and never get a menu.
//   - The marks on a bound UC1 control (inverted, travel, curve) are read from
//     the Normal layer on every layer; its menu reads the layer being edited.
//   - A click on a UC1 control ends a UF1 and an EXT FUNCS listen, not a UF8 one.
//   - The UC1's step list has no ceiling on a parameter's options, the UF8's
//     and the UF1's count more than 64 as "not an option list".
#include "Model_FxLearn.h"

#include "FxLearnBackend_Surface.h"

#include "reaper_plugin.h"
#include "reaper_plugin_functions.h"

#include <cstdio>
#include <cstdlib>
#include <functional>
#include <string>
#include <vector>

const char* reasixty_sp(const char* uk, const char* us);

namespace uf8::webui {

namespace {

namespace bw = uf8::fxlweb;

// What the menu at the pointer is (FxlSurfaceUi::menuKind).
enum { kMenuControl = 0, kMenuBarColours = 1 };
// The dialog in front (FxlSurfaceUi::dialog).
enum { kDlgNone = 0, kDlgCurve, kDlgUnbindUc1, kDlgUnbindUf8, kDlgUnbindUf1 };

const char* const kDeviceIds[3] = {"uc1", "uf8", "uf1"};

bool starts(const std::string& s, const char* prefix)
{
    return s.rfind(prefix, 0) == 0;
}

// The ids of the three menus a window can have open (one at a time).
std::string ctxId(const std::string& p) { return p + "ctx"; }
std::string fillAllId(const std::string& p) { return p + "fillall"; }
std::string feelNameId(const std::string& p) { return p + "feelname"; }

// A dialog in front of the pane: its line, and whether it is the open one.
// Form::dialogEnd() follows either way.
bool dialog(Form& f, const FxlSurfaceUi& ui, int which, const std::string& id, const char* title)
{
    const bool open = ui.dialog == which;
    f.custom("dialog", id.c_str(), [&](Json& o) { o.kv("v", open).kv("title", title); }, [](const Msg&) {});
    return open;
}

// The shared kinds under the names this file has always called them by.
using SegOption = FxlSegOption;
void seg(Form& f, const std::string& id, int v, const std::vector<SegOption>& options, const std::function<void(int)>& set)
{
    fxlSeg(f, id, v, options, set);
}
void swatches(Form& f, const std::string& id, int current, const std::function<void(int)>& pick)
{
    fxlSwatches(f, id, current, pick);
}
// Where `rgb` stands among the key colours, -1 = it is none of them.
int paletteIndex(int rgb)
{
    const std::vector<int> colours = bw::ledPalette();
    for (size_t i = 0; i < colours.size(); ++i)
        if ((colours[i] & 0xFFFFFF) == (rgb & 0xFFFFFF)) return static_cast<int>(i);
    return -1;
}

void keys(Form& f, const std::string& id, bool listening, bool enter, const std::function<void(const std::string&)>& got)
{
    fxlKeys(f, id, listening, enter, got);
}

// ── The drawing ──────────────────────────────────────────────────────────────

void writeSurface(Json& o, const bw::Surface& s, const FxlSurfaceLcd* lcd)
{
    o.kv("dev", kDeviceIds[s.device]).kv("part", s.part);
    o.key("tiles").obj();
    for (const bw::SurfaceCtl& c : s.controls) {
        o.key(c.slot.c_str()).obj();
        o.kv("st", c.state).kv("tip", c.tip).kv("t", c.text).kv("inv", c.inverted);
        o.kv("tr", c.travel).kv("lo", c.travelMin).kv("hi", c.travelMax).kv("cv", c.curve);
        o.kv("tint", c.tint).kv("act", c.active).kv("pd", c.takesParam).kv("dw", c.dwell);
        o.endObj();
    }
    o.endObj();
    o.key("drag").obj().kv("copyMod", s.copyWithAlt ? "alt" : "meta").kv("dwell", s.dwellMs).key("tiles").obj();
    for (const bw::SurfaceCtl& c : s.controls) {
        if (c.family < 0) continue;
        o.key(c.slot.c_str()).obj().kv("fam", c.family).kv("from", c.dragFrom).kv("move", c.dragMove).kv("copy", c.dragCopy).endObj();
    }
    o.endObj().endObj();
    // What the UC1's two displays show: what the caller says, or as in the Bindings pane.
    o.key("lcd").obj().key("uc1").obj();
    if (lcd) o.kv("seg", lcd->seg).key("lines").arr().str(lcd->lines[0]).str(lcd->lines[1]).str(lcd->lines[2]).endArr();
    else     o.kv("seg", "001").key("lines").arr().str("MAIN").str("Track Name").str("Stereo Bus").endArr();
    o.endObj().endObj();
}

// A right click on a control: its menu, if it has one right now.
void openMenu(const std::string& p, FxlSurfaceUi& ui, int device, const std::string& slot)
{
    bool has = false;
    if (device == 0)                    has = bw::uc1Menu(slot).has;
    else if (device == 2)               has = !bw::uf1Menu(slot).header.empty();
    else if (starts(slot, "tsk_"))      has = !bw::uf8KeyMenu(slot).title.empty();
    else if (starts(slot, "bar_"))      has = true;
    else                                has = bw::uf8Menu(slot).has;
    if (!has) return;
    ui.menuSlot = slot;
    ui.menuKind = kMenuControl;
    openPopup() = ctxId(p);
}

// What the drawing reports: a click, a right click, a parameter of the list
// dropped on a control, a control picked up and dropped, a drag resting on a
// switch.
void surfaceAct(const std::string& p, FxlSurfaceUi& ui, int device, const std::string& what)
{
    if (starts(what, "ctx:")) {
        openMenu(p, ui, device, what.substr(4));
    } else if (starts(what, "param:")) {
        const size_t colon = what.find(':', 6);
        if (colon != std::string::npos) bw::surfaceDropParam(what.substr(colon + 1), std::atoi(what.c_str() + 6));
    } else if (starts(what, "grab:")) {
        bw::surfaceGrab(what.substr(5));
    } else if (starts(what, "drop:")) {
        const size_t colon = what.find(':', 5);
        if (colon == std::string::npos) return;
        const std::string mods = what.substr(colon + 1);
        bw::surfaceDropControl(what.substr(5, colon - 5), mods.find('m') != std::string::npos, mods.find('a') != std::string::npos);
    } else if (starts(what, "dwell:")) {
        bw::surfaceDwell(what.substr(6));
    } else if (device == 1 && starts(what, "bar_")) {
        // A left click on a colour bar: its colours.
        ui.menuSlot = what;
        ui.menuKind = kMenuBarColours;
        openPopup() = ctxId(p);
    } else {
        bw::surfaceClick(what);
    }
}

void drawing(Form& f, const std::string& p, FxlSurfaceUi& ui, const bw::Surface& s)
{
    const int device = s.device;
    fxlSurfaceDrawing(f, p + "surf", s, [&p, &ui, device](const std::string& what) { surfaceAct(p, ui, device, what); });
}

// "Unbind all", which asks first.
void unbindAllButton(Form& f, const std::string& p, FxlSurfaceUi& ui, int which, const char* hover, bool same)
{
    fxlButton(f, p + "unbindall", "Unbind all", [&ui, which] { ui.dialog = which; }, same, hover);
}

// ── What stands around the drawing ───────────────────────────────────────────

// UC1: "Layer:" with the four layers, "Copy from Normal" and "Unbind all".
void uc1LayerRow(Form& f, const std::string& p, FxlSurfaceUi& ui)
{
    const bw::Uc1Row r = bw::uc1Row();
    f.note("Layer:");
    f.sameLine();
    seg(f, p + "layer", r.layer,
        {{"Normal", "", "layer:0"}, {"Option", "", "layer:1"}, {"Control", "", "layer:2"}, {"Ctrl+Opt", "", "layer:3"}},
        [](int i) { bw::uc1SetLayer(i); });
    if (f.done()) return;
    if (r.layer != 0) {
        f.button((p + "layercopy").c_str(), "Copy from Normal", [] { bw::uc1CopyFromNormal(); }, /*same*/ true);
        f.note(r.hint, 0, /*same*/ true);
    }
    // Empty the open layer in one go.
    unbindAllButton(f, p, ui, kDlgUnbindUc1, "Empty this UC1 layer of the plug-in.", /*same*/ true);
}

// UC1: the bindings on slots the face has no control for.
void offFace(Form& f, const std::string& p)
{
    const std::vector<bw::OffFace> list = bw::offFace();
    if (list.empty()) return;
    f.heading("Also mapped \xE2\x80\x94 off-face (no UC1 knob)");
    f.note("SSL Link slots with no control on the face (Fader, Pan, QA, "
           "Comp Mix, SAT\xE2\x80\xA6). Real bindings \xE2\x80\x94 Clear a stray one here.");
    for (const bw::OffFace& o : list) {
        const int linkIdx = o.linkIdx;
        f.text(o.text);
        f.button((p + "offface" + std::to_string(linkIdx)).c_str(), "Clear", [linkIdx] { bw::offFaceClear(linkIdx); }, /*same*/ true);
    }
}

// UC1, a Channel Strip map: the ten slots of the hidden BACK menu.
void extFuncs(Form& f, const std::string& p)
{
    const bw::ExtFuncs e = bw::extFuncs();
    if (!e.shown) return;
    f.heading("UC1 EXT FUNCS \xE2\x80\x94 hidden BACK-menu (CS mode)");
    // Without a snapshot there is nothing to pick from: the line says why.
    f.custom("note", (p + "extnote").c_str(),
             [&](Json& o) {
                 o.kv("text", "Name + param per slot; empty slots are skipped on the "
                              "surface. Carousel shows up to 11 chars of the name.")
                     .kv("indent", 0).kv("same", false)
                     .kv("tip", e.noSnapshot ? "Insert a matching FX (or build the param snapshot) to assign\nparams." : "");
             },
             [](const Msg&) {});
    const int n = static_cast<int>(e.slots.size());
    auto slot = [&](int i) {
        const bw::ExtFunc& x = e.slots[static_cast<size_t>(i)];
        const std::string k = p + "ext" + std::to_string(i);
        // Learn: click, then move the parameter on the plug-in. Lit while this
        // slot listens; a second click cancels.
        fxlButton(f, k + "learn", x.armed ? "Wiggle" : "Learn", [i] { bw::extToggleLearn(i); }, false,
                  x.armed ? "Move a parameter on the plug-in to bind it here (click to cancel)"
                          : "Click, then move a parameter on the plug-in to bind it here",
                  true, /*lit*/ x.armed);
        f.sameLine();
        f.input((k + "name").c_str(), "", x.name, "Name", [i](const std::string& s) { bw::extSetName(i, s); }, nullptr, 0, false, 100, false,
                bw::kExtNameMaxBytes);
        const std::string pid = k + "param";
        if (f.popup(pid.c_str(), x.preview, "", {}, /*same*/ true, /*field*/ true)) {
            f.choice((pid + ":none").c_str(), "(none)", x.param < 0, [i] {
                bw::extSetParam(i, -1);
                openPopup().clear();
            });
            for (const bw::Choice& c : bw::extParamChoices(i)) {
                const int param = c.value;
                f.choice((pid + ":" + std::to_string(param)).c_str(), c.label, c.current, [i, param] {
                    bw::extSetParam(i, param);
                    openPopup().clear();
                });
            }
        }
        f.popupEnd();
        // EXT FUNCS have no physical control at all, so putting one on a UF1
        // V-Pot is the first time it gets a knob.
        if (x.param >= 0)
            fxlButton(f, k + "uf1", "\xE2\x86\x92UF1", [i] { bw::extSendToUf1(i); }, /*same*/ true,
                      "Put this parameter on the next free "
                      "UF1 V-Pot (creates the UF1 layer if needed)");
    };
    // Two groups side by side: slots 1 to 5 | 6 to 10.
    const int half = (n + 1) / 2;
    f.tableBegin();
    for (int r = 0; r < half; ++r) {
        f.row();
        f.cell();
        slot(r);
        if (f.done()) return;
        f.cell();
        if (r + half < n) slot(r + half);
        if (f.done()) return;
    }
    f.tableEnd();
}

// UF8: "Fader Bank 1" / "Fader Bank 2" and "Unbind all".
void uf8Row(Form& f, const std::string& p, FxlSurfaceUi& ui)
{
    const bw::Uf8Row r = bw::uf8Row();
    std::vector<SegOption> banks;
    for (int fb = 0; fb < r.faderBanks; ++fb) banks.push_back({"Fader Bank " + std::to_string(fb + 1), "", "fbank:" + std::to_string(fb)});
    seg(f, p + "fbank", r.faderBank, banks, [](int i) { bw::uf8SetFaderBank(i); });
    // Empty the whole UF8 layer, like the UF1's Unbind all.
    unbindAllButton(f, p, ui, kDlgUnbindUf8, "Empty the UF8 layer. The layer itself stays on.", /*same*/ true);
    if (f.done()) return;
    f.toggle((p + "plugnames").c_str(), kPluginNamesLabel, r.pluginNames, [](bool on) { bw::uf8SetPluginNames(on); }, kPluginNamesHelp);
}

// UF1: the pages over the drawing.
void uf1Pages(Form& f, const std::string& p, const bw::Uf1Row& r)
{
    std::vector<SegOption> pages;
    for (size_t i = 0; i < r.pages.size(); ++i)
        pages.push_back({r.pages[i].label, r.pages[i].spare ? "New page \xE2\x80\x94 exists once you bind something here" : "",
                         "page:" + std::to_string(i)});
    seg(f, p + "page", r.page, pages, [](int i) { bw::uf1SetPage(i); });
    // The pages are linked: the device shows this plug-in.
    if (r.linked) f.note("\xE2\x86\x94 UF1", 0, /*same*/ true);
}

// UF1: the whole-layer actions, the EQ graph's two settings and the view's help.
void uf1Under(Form& f, const std::string& p, FxlSurfaceUi& ui, const bw::Uf1Row& r)
{
    fxlButton(f, p + "fillrep", "Fill: Replace", [] { bw::uf1Fill(0); }, false,
              "Clear the UF1 layer, then take every parameter the UC1 does NOT\n"
              "carry, in the plug-in's own order: switches onto the soft-keys,\n"
              "everything else onto the V-Pots.");
    fxlButton(f, p + "fillapp", "Fill: Append", [] { bw::uf1Fill(1); }, /*same*/ true,
              "Same, but adds to the end instead of clearing first \xE2\x80\x94 so the UC1\n"
              "mapping the UF1 starts from is kept, and the rest lands after it.");
    fxlButton(f, p + "filluc1", "Fill from UC1", [] { bw::uf1Fill(2); }, /*same*/ true,
              "Mirror the UC1 mapping onto the UF1 \xE2\x80\x94 what the UF1 shows on its\n"
              "own before any UF1 editing, written out as an explicit map.\n"
              "Replaces the UF1 layer.");
    unbindAllButton(f, p, ui, kDlgUnbindUf1, "Empty the UF1 layer. The layer itself stays on.", /*same*/ true);
    if (f.done()) return;
    // Both controls only change what the UF1 DRAWS, so they go with the UF1.
    if (r.eqShown) {
        f.toggle((p + "eqglobal").c_str(), "EQ Graph on learned Channel Strips (global)", r.eqGlobal, [](bool on) { bw::uf1SetEqGlobal(on); },
                 "The default for every learned Channel Strip. Each map can still\n"
                 "override it below; new maps follow this.");
        f.combo((p + "eqmode").c_str(), "EQ Graph on the UF1", r.eqMode, {{r.eqFollow}, {"Always on"}, {"Never"}},
                [](int i) { bw::uf1SetEqMode(i); },
                "Draw our EQ curve on the UF1 for this plug-in. The EQ parameters\n"
                "are read from the UC1 slots you mapped (HF Gain, HMF Freq, \xE2\x80\xA6), so\n"
                "the more of the EQ section is mapped there, the fuller the curve.\n"
                "Follow global uses the switch on the FX Learn page; new maps\n"
                "start there.");
    }
    f.text("", 0, /*same*/ true, 0,
           "Click a control to learn it, or drag a parameter from the\n"
           "list. Leave the UF1 layer off and the UF1 keeps filling itself\n"
           "from the UC1 mapping.");
}

// ── The menus ────────────────────────────────────────────────────────────────

// "Drag ≡ to reorder · untick to exclude:" with the list, its reset button and
// "+ Add step".
void stepList(Form& f, const std::string& k, const std::string& slot)
{
    const bw::Steps s = bw::steps(slot);
    if (!s.rows.empty()) {
        f.note("Drag \xE2\x89\xA1 to reorder \xC2\xB7 untick to exclude:");
        fxlStepRows(f, k + "steps", s.rows, [slot](char what, int a, int b) {
            if (what == 't')      bw::stepSetEnabled(slot, a, b != 0);
            else if (what == 'x') bw::stepRemove(slot, a);
            else if (what == 'm') bw::stepMove(slot, a, b);
        });
        if (f.done()) return;
        if (!s.resetLabel.empty()) f.button((k + "stepreset").c_str(), s.resetLabel.c_str(), [slot] { bw::stepReset(slot); });
        if (f.done()) return;
    }
    // Pick a parameter, then one of its options, or with a live plug-in the
    // value a stepless one has now.
    if (f.subBegin("+ Add step")) {
        f.input((k + "stepfilter").c_str(), "", s.filter, "", [slot](const std::string& t) { bw::stepAddSetFilter(slot, t); }, nullptr, 0, false,
                200, false, bw::kStepFilterMaxBytes);
        // The list's first line is what is picked ("Choose param…" before a pick).
        const std::vector<bw::Choice> params = bw::stepAddParams(slot);
        std::vector<Form::Option> options;
        options.push_back({s.addPreview, /*off*/ true});
        int cur = 0;
        for (size_t i = 0; i < params.size(); ++i) {
            options.push_back({params[i].label});
            if (params[i].current) cur = static_cast<int>(i) + 1;
        }
        f.combo((k + "stepparam").c_str(), "", cur, options, [slot, params](int i) {
            if (i >= 1 && i <= static_cast<int>(params.size())) bw::stepAddPickParam(slot, params[static_cast<size_t>(i - 1)].value);
        });
        if (!f.done() && s.addParam >= 0) {
            if (!s.addOptions.empty()) {
                f.note("Add option:");
                for (size_t i = 0; i < s.addOptions.size(); ++i) {
                    const int option = static_cast<int>(i);
                    f.button((k + "stepopt" + std::to_string(i)).c_str(), s.addOptions[i].c_str(), [slot, option] { bw::stepAddOption(slot, option); },
                             /*same*/ i > 0);
                }
            } else if (!s.addCurrent.empty()) {
                f.note("Set the value in the plug-in, then:");
                f.button((k + "stepcur").c_str(), s.addCurrent.c_str(), [slot] { bw::stepAddCurrent(slot); });
            }
        }
    }
    f.subEnd();
}

// "Save feel to", "Apply feel from", "Clear preset", "Reset feel to default".
void feelMenu(Form& f, const std::string& p, FxlSurfaceUi& ui, const std::string& k, const std::string& slot)
{
    const std::vector<bw::FeelSlot> presets = bw::feelSlots();
    bool anyUsed = false;
    for (const bw::FeelSlot& s : presets) anyUsed = anyUsed || s.used;
    if (f.subBegin("Save feel to")) {
        for (size_t i = 0; i < presets.size(); ++i) {
            const int preset = static_cast<int>(i);
            f.menuItem((k + "feelsave" + std::to_string(i)).c_str(), presets[i].label, [&p, &ui, slot, preset] {
                // A used slot is overwritten in place; an empty one asks for a name.
                if (!bw::feelSave(slot, preset)) return;
                ui.feelSlot = slot;
                openPopup() = feelNameId(p);
            });
        }
    }
    f.subEnd();
    if (f.subBegin("Apply feel from")) {
        if (!anyUsed) f.note("(no presets saved)");
        for (size_t i = 0; i < presets.size(); ++i) {
            if (!presets[i].used) continue;
            const int preset = static_cast<int>(i);
            f.menuItem((k + "feelapply" + std::to_string(i)).c_str(), presets[i].label, [slot, preset] { bw::feelApply(slot, preset); });
        }
    }
    f.subEnd();
    if (anyUsed) {
        if (f.subBegin("Clear preset")) {
            for (size_t i = 0; i < presets.size(); ++i) {
                if (!presets[i].used) continue;
                const int preset = static_cast<int>(i);
                f.menuItem((k + "feelclear" + std::to_string(i)).c_str(), presets[i].label, [preset] { bw::feelClear(preset); });
            }
        }
        f.subEnd();
    }
    // Linear, no curve, 1x, unipolar, push-reset 0.5, not inverted.
    f.menuItem((k + "feelreset").c_str(), "Reset feel to default", [slot] { bw::feelReset(slot); });
}

// "Knob travel:" with Min, Max, their "Set" and "Reset".
void travelTable(Form& f, const std::string& k, const std::string& slot, const bw::Travel& t, bool live)
{
    f.text("Knob travel:");
    f.slider((k + "min").c_str(), "Min:", t.rangeMin, 0.0, 1.0, 3, [slot](double v) { bw::setRange(slot, false, v); });
    if (live) f.button((k + "minset").c_str(), "Set", [slot] { bw::captureRange(slot, false); }, /*same*/ true);
    f.slider((k + "max").c_str(), "Max:", t.rangeMax, 0.0, 1.0, 3, [slot](double v) { bw::setRange(slot, true, v); });
    if (live) f.button((k + "maxset").c_str(), "Set", [slot] { bw::captureRange(slot, true); }, /*same*/ true);
    f.button((k + "rangereset").c_str(), "Reset", [slot] { bw::resetRange(slot); });
    if (!t.note.empty()) f.note(t.note, 0, /*same*/ true);
    // Stepped-param hint: the steps reachable in the current Min..Max window.
    if (!t.reach.empty()) f.note(t.reach);
}

// "Polarity: Unipolar (0 → 1)" / "Polarity: Bipolar (− ◂ 0.5 ▸ +)".
void polarityItems(Form& f, const std::string& k, const std::string& slot, bool bipolar)
{
    f.menuItem((k + "uni").c_str(), "Polarity: Unipolar (0 \xE2\x86\x92 1)", [slot] { bw::setBipolar(slot, false); }, true, /*checked*/ !bipolar);
    f.menuItem((k + "bi").c_str(), "Polarity: Bipolar (\xE2\x88\x92 \xE2\x97\x82 0.5 \xE2\x96\xB8 +)", [slot] { bw::setBipolar(slot, true); }, true,
               /*checked*/ bipolar);
}

// The menu of a UC1 control.
void uc1Menu(Form& f, const std::string& p, FxlSurfaceUi& ui, const std::string& slot)
{
    const bw::Uc1Menu m = bw::uc1Menu(slot);
    if (!m.has) return;
    const std::string k = p + "mn:" + slot + ":";
    f.note(m.title);
    f.separator();
    f.menuItem((k + "inv").c_str(), m.inverted ? "Inverted [on]" : "Inverted [off]", [slot] { bw::toggleInverted(slot); });
    // Ticked: the Polarity key toggles REAPER's per-track phase; unticked: it
    // drives the parameter learned onto this slot, like any other key.
    if (m.trackPolarityRow) f.toggle((k + "trackpol").c_str(), "Reaper Track Polarity", m.trackPolarity, [](bool on) { bw::uc1SetTrackPolarity(on); });
    if (f.done()) return;

    if (m.steps) {
        f.separator();
        // A knob scrubs the list on TURN, a button steps it on PRESS.
        f.text(m.knob ? "Step cycle (turn):" : "Push cycle:");
        stepList(f, k, slot);
        if (f.done()) return;
    }
    if (m.knob) {
        polarityItems(f, k, slot, m.bipolar);
        f.separator();
        travelTable(f, k, slot, m.travel, m.live);
        if (f.done()) return;
        // UC1 knobs have no physical push; a UF8 V-Pot mirroring the slot uses it.
        f.separator();
        f.text("Push reset value (UF8 mirror):");
        f.slider((k + "dn").c_str(), "", m.pushReset, 0.0, 1.0, 3, [slot](double v) { bw::setPushReset(slot, v); });
        if (m.centre) f.button((k + "dncentre").c_str(), "0.5", [slot] { bw::setPushReset(slot, 0.5); }, /*same*/ true);
        if (m.live) f.menuItem((k + "dncapture").c_str(), "Capture current value", [slot] { bw::capturePushReset(slot); });
        if (f.done()) return;
        f.separator();
        f.menuItem((k + "advanced").c_str(), "Advanced\xE2\x80\xA6", [&ui, slot] {
            bw::curveOpen(slot);
            ui.dialog = kDlgCurve;
        });
        if (f.done()) return;
    }

    f.separator();
    f.text("Display label:");
    f.input((k + "label").c_str(), "", m.label, "", [slot](const std::string& t) { bw::setLabel(slot, t); }, nullptr, 0, false, 150, false,
            bw::kCtlLabelMaxBytes);
    if (m.label.empty()) f.note("(default)", 0, /*same*/ true);
    else                 f.button((k + "labelclear").c_str(), "X", [slot] { bw::setLabel(slot, ""); }, /*same*/ true);
    if (f.done()) return;

    if (m.knob) {
        f.separator();
        feelMenu(f, p, ui, k, slot);
        // This mapping's feel onto every other mapping of the map (current layer).
        f.menuItem((k + "feelall").c_str(), "Apply this feel to all mappings", [slot] { bw::uc1ApplyFeelToAll(slot); });
        if (f.done()) return;
    }
    if (m.bound) {
        f.separator();
        f.menuItem((k + "touf1").c_str(), "Send to UF1", [slot] { bw::uc1SendToUf1(slot); });
    }
    f.separator();
    f.menuItem((k + "clear").c_str(), "Clear binding", [slot] { bw::clearBinding(slot); });
    // Enter means done: every field commits as it is typed.
    keys(f, k + "enter", false, /*enter*/ true, [](const std::string& key) {
        if (key == "enter") openPopup().clear();
    });
}

// "Colour", the swatch that folds the ten colours out, and "Default".
void colourRow(Form& f, const std::string& k, int rgb, int shownWhenNone, const std::function<void(int)>& set)
{
    f.text(reasixty_sp("Colour", "Color"));
    f.sameLine();
    f.palette((k + "colour").c_str(), rgb ? paletteIndex(rgb) : -1, bw::ledPalette(), [set](int i) { set(i); }, rgb ? rgb : shownWhenNone);
    f.button((k + "colourdefault").c_str(), "Default", [set] { set(-1); }, /*same*/ true);
}

// The menu of a UF8 soft-key: the label and the colour of its V-Pot bank.
void uf8KeyMenu(Form& f, const std::string& p, const std::string& slot)
{
    const bw::Uf8KeyMenu m = bw::uf8KeyMenu(slot);
    if (m.title.empty()) return;
    const std::string k = p + "mn:" + slot + ":";
    f.note(m.title);
    f.separator();
    f.input((k + "label").c_str(), "Label", m.label, "(bank N label, shown above the strip)", [slot](const std::string& t) { bw::setLabel(slot, t); },
            nullptr, 0, false, 0, false, bw::kUf8LabelMaxBytes);
    f.separator();
    colourRow(f, k, m.colour, 0x404040, [slot](int i) { bw::uf8KeySetColour(slot, i); });
    f.separator();
    if (f.done()) return;
    if (m.bound) {
        if (m.fillSequential) {
            f.menuItem((k + "fillseq").c_str(), "Fill sequential (right)", [slot] { bw::fillSequential(slot); });
            f.separator();
        }
        f.menuItem((k + "clearvpot").c_str(), "Clear V-Pot binding", [slot] { bw::uf8KeyClearVpot(slot); });
    }
}

// The menu of a bound UF8 V-Pot, fader, SOLO, CUT or SEL.
void uf8Menu(Form& f, const std::string& p, FxlSurfaceUi& ui, const std::string& slot)
{
    const bw::Uf8Menu m = bw::uf8Menu(slot);
    if (!m.has) return;
    const std::string k = p + "mn:" + slot + ":";
    const bool vpot = m.kind == 1, fader = m.kind == 0, key = !vpot && !fader;
    f.note(m.title);
    f.separator();
    if (vpot || fader) f.menuItem((k + "inv").c_str(), m.inverted ? "Inverted [on]" : "Inverted [off]", [slot] { bw::toggleInverted(slot); });
    if (vpot && m.travelShown) {
        f.separator();
        travelTable(f, k, slot, m.travel, m.live);
        if (f.done()) return;
        f.menuItem((k + "advanced").c_str(), "Advanced\xE2\x80\xA6", [&ui, slot] {
            bw::curveOpen(slot);
            ui.dialog = kDlgCurve;
        });
        if (f.done()) return;
    }
    if (fader) {
        f.separator();
        f.input((k + "label").c_str(), "Label", m.label, "(auto from param name)", [slot](const std::string& t) { bw::setLabel(slot, t); }, nullptr, 0,
                false, 0, false, bw::kUf8LabelMaxBytes);
    }
    // For plug-ins whose bound parameter reports 1 = inactive.
    if (key) f.menuItem((k + "inv").c_str(), m.inverted ? "Reverse LED [on]" : "Reverse LED [off]", [slot] { bw::toggleInverted(slot); });
    if (f.done()) return;

    if (vpot) {
        f.menuItem((k + "mode0").c_str(), "V-Pot mode: Value", [slot] { bw::uf8SetMode(slot, 0); }, true, m.mode == 0);
        f.menuItem((k + "mode1").c_str(), "V-Pot mode: Toggle", [slot] { bw::uf8SetMode(slot, 1); }, true, m.mode == 1);
        f.menuItem((k + "mode2").c_str(), "V-Pot mode: Step cycle (turn)", [slot] { bw::uf8SetMode(slot, 2); }, true, m.mode == 2);
        if (f.done()) return;
        if (m.mode == 2) {
            f.separator();
            f.text("Step cycle:");
            stepList(f, k, slot);
            if (f.done()) return;
            f.separator();
        }
        if (m.mode == 0) polarityItems(f, k, slot, m.bipolar);
        f.separator();
        f.input((k + "label").c_str(), "Label", m.label, "(auto from param name)", [slot](const std::string& t) { bw::setLabel(slot, t); }, nullptr, 0,
                false, 0, false, bw::kUf8LabelMaxBytes);
        if (m.mode == 0) {
            f.slider((k + "dn").c_str(), "Push reset", m.pushReset, 0.0, 1.0, 3, [slot](double v) { bw::setPushReset(slot, v); });
            if (m.centre) {
                f.button((k + "dncentre").c_str(), "0.5", [slot] { bw::setPushReset(slot, 0.5); }, /*same*/ true);
                f.note(reasixty_sp("Bipolar params usually centre at 0.5.", "Bipolar params usually center at 0.5."));
            }
            if (m.live) f.menuItem((k + "dncapture").c_str(), "Capture current value", [slot] { bw::capturePushReset(slot); });
        }
        if (f.done()) return;
        f.separator();
        feelMenu(f, p, ui, k, slot);
        if (f.done()) return;
    }
    if (key) {
        colourRow(f, k, m.colour, 0x404040, [slot](int i) { bw::uf8SetColour(slot, i); });
        f.separator();
    }
    if (m.fillSequential) {
        f.menuItem((k + "fillseq").c_str(), "Fill sequential (right)", [slot] { bw::fillSequential(slot); });
        f.separator();
    }
    f.menuItem((k + "clear").c_str(), "Clear binding", [slot] { bw::clearBinding(slot); });
}

// A UF8 strip's colour bar. Right click: fill all eight, or clear them.
void uf8BarMenu(Form& f, const std::string& p, FxlSurfaceUi& ui, const std::string& slot)
{
    const std::string k = p + "mn:" + slot + ":";
    f.menuItem((k + "fillall").c_str(), reasixty_sp("Fill all (pick colour)...", "Fill all (pick color)..."), [&p, &ui, slot] {
        ui.menuSlot = slot;
        openPopup() = fillAllId(p);
    });
    f.menuItem((k + "clearall").c_str(), "Clear all", [] { bw::uf8BarFillAll(-1); });
}
// Left click: "Default" and the ten colours, for this strip.
void uf8BarColours(Form& f, const std::string& p, const std::string& slot)
{
    const std::string k = p + "bar:" + slot + ":";
    f.button((k + "default").c_str(), "Default", [slot] {
        bw::uf8BarSetColour(slot, -1);
        openPopup().clear();
    });
    const int rgb = bw::uf8BarColour(slot);
    swatches(f, k + "pick", rgb ? paletteIndex(rgb) : -1, [slot](int i) {
        bw::uf8BarSetColour(slot, i);
        openPopup().clear();
    });
}

// The menu of a UF1 cell, bound or not.
void uf1Menu(Form& f, const std::string& p, FxlSurfaceUi& ui, const std::string& slot)
{
    const bw::Uf1Menu m = bw::uf1Menu(slot);
    if (m.header.empty()) return;
    const std::string k = p + "mn:" + slot + ":";
    f.note(m.header);
    f.separator();
    f.menuItem((k + "learn").c_str(), "Learn\xE2\x80\xA6", [slot] { bw::uf1Learn(slot); });
    if (f.done()) return;
    if (!m.softKey) {
        f.menuItem((k + "bipolar").c_str(), reasixty_sp("Bipolar (centre detent)", "Bipolar (center detent)"),
                   [slot, bip = m.bipolar] { bw::setBipolar(slot, !bip); }, true, /*checked*/ m.bipolar);
        // Range, sensitivity and curve all live in the curve editor.
        f.menuItem((k + "travel").c_str(), "Knob travel\xE2\x80\xA6", [&ui, slot] {
            bw::curveOpen(slot);
            ui.dialog = kDlgCurve;
        });
        if (f.done()) return;
        // The UF1 V-Pot press writes this.
        f.separator();
        f.text("Push reset value:");
        f.slider((k + "dn").c_str(), "", m.pushReset, 0.0, 1.0, 3, [slot](double v) { bw::setPushReset(slot, v); });
        if (m.centre) f.button((k + "dncentre").c_str(), "0.5", [slot] { bw::setPushReset(slot, 0.5); }, /*same*/ true);
        if (m.capture) f.menuItem((k + "dncapture").c_str(), "Capture current value", [slot] { bw::capturePushReset(slot); });
        if (f.done()) return;
        f.separator();
        feelMenu(f, p, ui, k, slot);
        if (f.done()) return;
    } else {
        // A fixed action overrides the parameter binding on this key.
        f.separator();
        f.text("Action:");
        std::vector<Form::Option> actions;
        for (const std::string& a : m.actions) actions.push_back({a});
        f.combo((k + "action").c_str(), "", m.action, actions, [slot](int i) { bw::uf1SetAction(slot, i); },
                m.action != 0 ? "Fires this action \xE2\x80\x94 the parameter below is ignored." : nullptr);
        if (f.done()) return;

        // Per-key LED colour; none = the state-only look every key had before.
        f.separator();
        f.text(reasixty_sp("LED colour", "LED color"));
        f.sameLine();
        f.palette((k + "led").c_str(), m.led ? paletteIndex(m.led) : -1, bw::ledPalette(), [slot](int i) { bw::uf1SetLed(slot, i); },
                  m.led ? m.led : 0x30303C);
        f.button((k + "lednone").c_str(), reasixty_sp("No colour (state only)", "No color (state only)"), [slot] { bw::uf1SetLed(slot, -1); },
                 /*same*/ true);
        if (f.done()) return;

        // One colour per step of a stepped parameter.
        if (m.stepColours) {
            f.separator();
            f.text(reasixty_sp("Step colours", "Step colors"));
            if (!m.stepColoursTooMany.empty()) {
                f.note(m.stepColoursTooMany);
            } else {
                for (size_t i = 0; i < m.stepRows.size(); ++i) {
                    const int         step = static_cast<int>(i);
                    const int         rgb  = m.stepRows[i].colour;
                    const std::string sk   = k + "step" + std::to_string(i);
                    f.palette(sk.c_str(), rgb ? paletteIndex(rgb) : -1, bw::ledPalette(), [slot, step](int c) { bw::uf1SetStepColour(slot, step, c); },
                              rgb ? rgb : 0x30303C);
                    f.text(m.stepRows[i].text, 0, /*same*/ true);
                    f.button((sk + "none").c_str(), reasixty_sp("No colour", "No color"), [slot, step] { bw::uf1SetStepColour(slot, step, -1); },
                             /*same*/ true);
                }
            }
            if (f.done()) return;
        }

        // Soft-keys only: a V-Pot turns, it does not step.
        f.separator();
        f.text("Push cycle:");
        stepList(f, k, slot);
        if (f.done()) return;
    }
    if (m.bound) {
        f.menuItem((k + "invert").c_str(), "Invert", [slot] { bw::toggleInverted(slot); }, true, /*checked*/ m.inverted);
        // The reverse of the UC1 menu's "Send to UF1": the user picks the slot.
        // The parameter is copied; it keeps its UF1 position too.
        if (f.subBegin("Send to UC1")) {
            if (m.sendState == 1) {
                f.note("This map has no UC1 domain");
                f.note("(set one in the mode picker)");
            } else if (m.sendState == 2) {
                f.note("No canonical layout for this domain");
            } else {
                for (const bw::Uf1SendTarget& t : m.sendTargets) {
                    const int linkIdx = t.linkIdx;
                    f.menuItem((k + "touc1:" + std::to_string(linkIdx)).c_str(), t.label, [slot, linkIdx] { bw::uf1SendToUc1(slot, linkIdx); });
                }
            }
        }
        f.subEnd();
        if (f.done()) return;
    }
    f.separator();
    f.note(m.nameCaption);
    f.input((k + "name").c_str(), "", m.name, "", [slot](const std::string& t) { bw::setLabel(slot, t); }, nullptr, 0, false, 150, false,
            bw::kCtlLabelMaxBytes);
    if (m.nameClear) f.button((k + "nameclear").c_str(), "X", [slot] { bw::setLabel(slot, ""); }, /*same*/ true);
    if (m.bound) {
        f.separator();
        f.menuItem((k + "unbind").c_str(), "Unbind", [slot] { bw::clearBinding(slot); });
    }
}

// ── The dialogs ──────────────────────────────────────────────────────────────

// "Curve editor": sensitivity, and for a stepless parameter the knob's travel
// as a curve with points to set, move and remove.
void curveEditor(Form& f, const std::string& p, FxlSurfaceUi& ui)
{
    const bw::Curve c = bw::curve();
    // What it was opened for is gone: it closes.
    if (!c.valid) {
        if (!f.acting()) ui.dialog = kDlgNone;
        return;
    }
    const std::string k = p + "curve:";
    auto close = [&ui] {
        bw::curveClose();
        ui.dialog = kDlgNone;
    };
    if (c.sensitivityShown) {
        f.text(c.stepped ? "Detent speed:" : "Sensitivity:");
        f.number((k + "sens").c_str(), "", c.sensitivity, 2, [](double v) { bw::curveSetSensitivity(v); }, nullptr, "x", 0, /*same*/ true);
        f.button((k + "sens1").c_str(), "1x", [] { bw::curveResetSensitivity(); }, /*same*/ true);
        f.note(c.stepped ? "1.0 = 1 step per 2 detents. Higher = faster. Shift = Fine."
                         : "Encoder speed (0.01\xE2\x80\x93" "4.0). Shift still applies Fine on top.");
    }
    if (f.done()) return;
    // The curve does not map to discrete steps.
    if (c.stepped) {
        f.text(c.steppedText);
        f.button((k + "close").c_str(), "Close", close);
        return;
    }
    f.text("Knob travel curve:");
    fxlCurveCanvas(f, k + "canvas", c, [](char what, int point, double across, double up) {
        if (what == 'a')      bw::curveAddPoint(across, up);
        else if (what == 'm') bw::curveMovePoint(point, across, up);
        else if (what == 'r') bw::curveRemovePoint(point);
    });
    if (f.done()) return;
    f.button((k + "linear").c_str(), "Linear", [] { bw::curvePreset(0); });
    f.button((k + "log").c_str(), "Log", [] { bw::curvePreset(1); }, /*same*/ true);
    f.button((k + "exp").c_str(), "Exp", [] { bw::curvePreset(2); }, /*same*/ true);
    f.button((k + "resetall").c_str(), "Reset all", [] { bw::curvePreset(3); }, /*same*/ true,
             "Click empty canvas: add point. Drag: move. Right-click:\n"
             "remove.");
    f.button((k + "close").c_str(), "Close", close);
}

// "Unbind all?": the text and the two answers.
void unbindAll(Form& f, const std::string& p, FxlSurfaceUi& ui, const std::string& text, const std::function<void()>& go)
{
    f.text(text);
    f.button((p + "unbind_ok").c_str(), "Unbind all", [&ui, go] {
        go();
        ui.dialog = kDlgNone;
    });
    f.button((p + "unbind_cancel").c_str(), "Cancel", [&ui] { ui.dialog = kDlgNone; }, /*same*/ true);
}

// ⇨ FOR LOOKING AT A BUILD FROM OUTSIDE (tools/webui_demo, the pane test): what
// ExtState rea_sixty / debug_fxl_surface names is opened once, as a click would
// open it; it is emptied as it is read.
//   menu:<slot>   a control's menu (a right click)      bar:<slot>    a UF8 colour bar's colours (a click)
//   fillall       the colours of "Fill all"             feelname:<slot>  the name of a feel preset saved from <slot>
//   curve:<slot>  the curve editor                      unbind        "Unbind all?" of the surface shown
//   listen:<slot> a click on a control                  none          everything shut
void debugOpenOnce(const std::string& p, FxlSurfaceUi& ui, int device)
{
    if (!GetExtState || !SetExtState) return;
    const char* v = GetExtState("rea_sixty", "debug_fxl_surface");
    if (!v || !*v) return;
    const std::string want = v;
    SetExtState("rea_sixty", "debug_fxl_surface", "", false);
    if (want == "none") {
        ui = {};
        openPopup().clear();
    } else if (starts(want, "menu:")) {
        openMenu(p, ui, device, want.substr(5));
    } else if (starts(want, "bar:")) {
        surfaceAct(p, ui, device, want.substr(4));
    } else if (want == "fillall") {
        ui.menuSlot = "bar_1";
        openPopup() = fillAllId(p);
    } else if (starts(want, "feelname:")) {
        ui.feelSlot = want.substr(9);
        openPopup() = feelNameId(p);
    } else if (starts(want, "curve:")) {
        bw::curveOpen(want.substr(6));
        ui.dialog = kDlgCurve;
    } else if (want == "unbind") {
        ui.dialog = device == 0 ? kDlgUnbindUc1 : device == 1 ? kDlgUnbindUf8 : kDlgUnbindUf1;
    } else if (starts(want, "listen:")) {
        bw::surfaceClick(want.substr(7));
    }
}

} // namespace

// ── What a second window draws too (Model_FxLearn.h) ─────────────────────────

void fxlSeg(Form& f, const std::string& id, int v, const std::vector<FxlSegOption>& options, const std::function<void(int)>& set)
{
    const int n = static_cast<int>(options.size());
    f.custom("fxlseg", id.c_str(),
             [&](Json& o) {
                 o.kv("v", v).key("options").arr();
                 for (const FxlSegOption& s : options) o.obj().kv("t", s.text).kv("tip", s.tip).kv("dw", s.dwell).endObj();
                 o.endArr();
             },
             [set, n](const Msg& m) {
                 const int i = static_cast<int>(m.num);
                 if (i >= 0 && i < n) set(i);
             });
}

void fxlSwatches(Form& f, const std::string& id, int current, const std::function<void(int)>& pick)
{
    const std::vector<int> colours = bw::ledPalette();
    const int n = static_cast<int>(colours.size());
    f.custom("fxlswatches", id.c_str(),
             [&](Json& o) {
                 o.kv("v", current).key("colors").arr();
                 for (const int c : colours) o.num(c & 0xFFFFFF);
                 o.endArr();
             },
             [pick, n](const Msg& m) {
                 const int i = static_cast<int>(m.num);
                 if (i >= 0 && i < n) pick(i);
             });
}

void fxlKeys(Form& f, const std::string& id, bool listening, bool enter, const std::function<void(const std::string&)>& got)
{
    f.custom("fxlkeys", id.c_str(), [&](Json& o) { o.kv("listen", listening).kv("enter", enter); },
             [got](const Msg& m) { got(m.str); });
}

void fxlSurfaceDrawing(Form& f, const std::string& id, const bw::Surface& s, const std::function<void(const std::string&)>& act,
                       const FxlSurfaceLcd* lcd)
{
    f.custom("fxlsurface", id.c_str(), [&s, lcd](Json& o) { writeSurface(o, s, lcd); }, [act](const Msg& m) { act(m.str); });
}

void fxlStepRows(Form& f, const std::string& id, const std::vector<bw::StepRow>& rows, const std::function<void(char, int, int)>& act)
{
    const int n = static_cast<int>(rows.size());
    f.custom("fxlsteps", id.c_str(),
             [&](Json& o) {
                 o.key("rows").arr();
                 for (const bw::StepRow& r : rows) o.obj().kv("t", r.text).kv("on", r.enabled).kv("x", r.removable).endObj();
                 o.endArr();
             },
             [act, n](const Msg& m) {
                 // "t:<line>:<0|1>" ticks, "x:<line>" removes, "m:<from>:<to>" moves.
                 const std::string& v = m.str;
                 if (v.size() < 3 || v[1] != ':') return;
                 const int    a     = std::atoi(v.c_str() + 2);
                 const size_t colon = v.find(':', 2);
                 const int    b     = colon == std::string::npos ? -1 : std::atoi(v.c_str() + colon + 1);
                 if (a < 0 || a >= n) return;
                 if (v[0] == 't')                           act('t', a, b);
                 else if (v[0] == 'x')                      act('x', a, -1);
                 else if (v[0] == 'm' && b >= 0 && b < n)   act('m', a, b);
             });
}

void fxlCurveCanvas(Form& f, const std::string& id, const bw::Curve& c, const std::function<void(char, int, double, double)>& act)
{
    const int n = static_cast<int>(c.points.size());
    f.custom("fxlcurve", id.c_str(),
             [&](Json& o) {
                 o.kv("lo", c.endLow).kv("hi", c.endHigh).key("pts").arr();
                 for (const auto& pt : c.points) o.arr().num(pt.first).num(pt.second).endArr();
                 o.endArr();
             },
             [act, n](const Msg& m) {
                 // "a:<across>:<up>" adds, "m:<point>:<across>:<up>" moves, "r:<point>" removes.
                 const std::string& v = m.str;
                 if (v.size() < 3 || v[1] != ':') return;
                 std::vector<double> num;
                 for (size_t at = 2; at <= v.size();) {
                     const size_t colon = v.find(':', at);
                     num.push_back(atof(v.substr(at, colon == std::string::npos ? std::string::npos : colon - at).c_str()));
                     if (colon == std::string::npos) break;
                     at = colon + 1;
                 }
                 const int point = num.empty() ? -1 : static_cast<int>(num[0]);
                 if (v[0] == 'a' && num.size() == 2)                                    act('a', -1, num[0], num[1]);
                 else if (v[0] == 'm' && num.size() == 3 && point >= 0 && point < n)   act('m', point, num[1], num[2]);
                 else if (v[0] == 'r' && num.size() == 1 && point >= 0 && point < n)   act('r', point, 0, 0);
             });
}

void fxLearnSurfaceWide(Form& f, int device, const std::string& p, FxlSurfaceUi& ui)
{
    if (device == 0) {
        f.section("", nullptr, /*wide*/ true);
        uc1LayerRow(f, p, ui);
    }
}

void fxLearnSurfaceColumn(Form& f, int device, const std::string& p, FxlSurfaceUi& ui)
{
    if (device == 0) {
        const bw::Surface s = bw::surface();
        if (s.noSchematic) {
            f.note("(no schematic for this domain \xE2\x80\x94 UC1 mockup not applicable)");
        } else if (s.drawn) {
            drawing(f, p, ui, s);
            if (f.done()) return;
        }
        offFace(f, p);
        if (f.done()) return;
        extFuncs(f, p);
    } else if (device == 1) {
        uf8Row(f, p, ui);
        if (f.done()) return;
        const bw::Surface s = bw::surface();
        drawing(f, p, ui, s);
    } else if (device == 2) {
        const bw::Uf1Row r = bw::uf1Row();
        uf1Pages(f, p, r);
        if (f.done()) return;
        const bw::Surface s = bw::surface();
        drawing(f, p, ui, s);
        if (f.done()) return;
        uf1Under(f, p, ui, r);
    }
}

void fxLearnSurfaceFloating(Form& f, int device, const std::string& p, FxlSurfaceUi& ui)
{
    if (!f.acting()) debugOpenOnce(p, ui, device);
    // A menu is this window's while it stands open; its control may have gone
    // (another map, another surface): then it names nothing.
    const std::string slot = ui.menuSlot;

    // The menu at the pointer: a control's own, or a colour bar's colours.
    if (f.menu(ctxId(p).c_str())) {
        if (ui.menuKind == kMenuBarColours)   { if (device == 1) uf8BarColours(f, p, slot); }
        else if (device == 0)                 uc1Menu(f, p, ui, slot);
        else if (device == 2)                 uf1Menu(f, p, ui, slot);
        else if (starts(slot, "tsk_"))        uf8KeyMenu(f, p, slot);
        else if (starts(slot, "bar_"))        uf8BarMenu(f, p, ui, slot);
        else                                  uf8Menu(f, p, ui, slot);
    }
    f.menuEnd();
    if (f.done()) return;

    // "Fill all (pick colour)...": the ten colours, for all eight strips.
    if (f.menu(fillAllId(p).c_str())) {
        swatches(f, p + "fillallpick", -1, [](int i) {
            bw::uf8BarFillAll(i);
            openPopup().clear();
        });
    }
    f.menuEnd();
    if (f.done()) return;

    // The name of a feel preset saved to an empty slot. Enter saves; a click
    // beside it or Esc leaves the slot empty.
    if (f.menu(feelNameId(p).c_str())) {
        f.text("Preset name (Enter to save):");
        f.input((p + "feelnametext").c_str(), "", bw::feelName(), "", [](const std::string& t) { bw::feelNameSet(t); }, nullptr, 0, /*focus*/ true,
                220, false, bw::kFeelNameMaxBytes);
        keys(f, p + "feelnameenter", false, /*enter*/ true, [](const std::string& key) {
            if (key == "enter" && bw::feelNameCommit()) openPopup().clear();
        });
    }
    f.menuEnd();
    if (f.done()) return;

    if (dialog(f, ui, kDlgCurve, p + "dlg_curve", "Curve editor")) curveEditor(f, p, ui);
    f.dialogEnd();
    if (f.done()) return;
    if (dialog(f, ui, kDlgUnbindUc1, p + "dlg_unbind_uc1", "Unbind all?")) unbindAll(f, p, ui, bw::uc1Row().unbindAllText, [] { bw::uc1UnbindAll(); });
    f.dialogEnd();
    if (f.done()) return;
    if (dialog(f, ui, kDlgUnbindUf8, p + "dlg_unbind_uf8", "Unbind all?"))
        unbindAll(f, p, ui, "Empty the UF8 layer of this plug-in, both fader banks?", [] { bw::uf8UnbindAll(); });
    f.dialogEnd();
    if (f.done()) return;
    if (dialog(f, ui, kDlgUnbindUf1, p + "dlg_unbind_uf1", "Unbind all?"))
        unbindAll(f, p, ui, "Empty the UF1 layer of this plug-in, every page?", [] { bw::uf1UnbindAll(); });
    f.dialogEnd();
    if (f.done()) return;

    // ESC ends a listen, and before that shuts the curve editor; a field that
    // has the keyboard holds the modifier tap off.
    keys(f, p + "keys", bw::listening() || ui.dialog == kDlgCurve, false, [&ui](const std::string& key) {
        if (key == "esc") {
            if (ui.dialog == kDlgCurve) {
                bw::curveClose();
                ui.dialog = kDlgNone;
            } else {
                bw::cancelListens();
            }
        } else if (key == "busy:1") {
            bw::setBusy(true);
        } else if (key == "busy:0") {
            bw::setBusy(false);
        }
    });
}

} // namespace uf8::webui
