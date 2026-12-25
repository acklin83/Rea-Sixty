// The Bindings pane of the web settings window.
//
// Here: the three devices drawn after their photos with every control's real
// state, picking a control by click and by a press on the surface, the rows
// under the device and the row at the bottom. In files of their own
// (Model_Bindings.h): a key's editor (Model_Bindings_Editor.cpp); the UF8's
// layer row, the MIDI CC layer, the rows above the editor, the jog wheel's
// page, the menu of a control and dragging one onto another
// (Model_Bindings_Layers.cpp); the soft-key matrices with their menus and
// dialogs and the editors of a soft-key and of a bank
// (Model_Bindings_SoftKeys.cpp).
//
// What a control looks like and what the displays show is SettingsScreen.cpp's,
// through webui/BindingsBackend.h; the drawing is the page's (webui/devices.js).
#include "Model_Bindings.h"

#include "BindingsBackend.h"

#include <cstdio>
#include <string>
#include <vector>

namespace uf8::webui {

namespace {

namespace bw = uf8::bindweb;

const char* const kDeviceNames[3] = {"UF8", "UC1", "UF1"};
const char* const kDeviceIds[3]   = {"uf8", "uc1", "uf1"};

// The open device's drawing: every control's state, and what its displays show.
void writeSurface(Json& o, const bw::Shown& v)
{
    o.kv("dev", kDeviceIds[v.device]);
    o.key("tiles").obj();
    for (const bw::Tile& t : v.tiles) {
        o.key(t.slot.c_str()).obj();
        o.kv("sel", t.sel).kv("bound", t.bound).kv("live", t.live).kv("edit", t.edit).kv("dyn", t.dyn).kv("locked", t.locked);
        o.kv("tint", t.tint).kv("tip", t.tip);
        o.endObj();
    }
    o.endObj();
    o.key("lcd").obj();
    o.key("uf8").arr();
    for (const std::string& s : v.uf8Lcd) o.str(s);
    o.endArr();
    o.key("uf1").obj().key("soft").arr();
    for (const std::string& s : v.uf1Soft) o.str(s);
    o.endArr().kv("bank", v.uf1Bank).kv("small", "TRACK 1").endObj();
    o.key("uc1").obj().kv("seg", "001").key("lines").arr().str("MAIN").str("Track Name").str("Stereo Bus").endArr().endObj();
    o.endObj();
    bindingsSurfaceDrag(o);
}

void describe(Form& f)
{
    // The pane is on screen: a press on a surface picks, and the surface follows
    // the set that is edited. Said once per state, not for a message.
    if (!f.acting()) bw::shownTick();
    const bw::Shown v = bw::shown();

    // The devices this setup has, as tabs.
    std::vector<Form::Option> names;
    std::vector<int>          deviceOf;
    const bool shows[3] = {v.showUf8, v.showUc1, v.showUf1};
    int tab = 0;
    for (int d = 0; d < 3; ++d) {
        if (!shows[d]) continue;
        if (d == v.device) tab = static_cast<int>(names.size());
        names.push_back({kDeviceNames[d]});
        deviceOf.push_back(d);
    }
    f.tabs("device", tab, names, [deviceOf](int i) { bw::setDevice(deviceOf[static_cast<size_t>(i)]); });
    if (f.done()) return;

    f.section("", nullptr, /*wide*/ true);
    // The UF8's layer row first. On a MIDI CC layer its editor stands in place
    // of the drawing and of the rows under it.
    const bool ccLayer = v.device == 0 && bindingsLayerRow(f);
    if (f.done()) return;
    if (ccLayer) {
        bindingsCcLayer(f);
        if (f.done()) return;
    } else {
        // The row has a card of its own, as in the mockup.
        if (v.device == 0) f.section("", nullptr, /*wide*/ true);
        f.custom("surface", "surface", [&v](Json& o) { writeSurface(o, v); },
                 [](const Msg& m) { if (!bindingsSurfaceAct(m.str)) bw::pick(m.str); });
        bindingsTileMenu(f);
        if (f.done()) return;
    }

    if (ccLayer) {
        // Nothing under a CC layer's editor but the row at the bottom.
    } else if (v.device == 0) {
        f.text("Scroll banks:");
        f.sameLine();
        f.radio("scroll", "", v.scrollByOne ? 1 : 0, {"by 8", "by 1"}, [](int i) { bw::setScrollByOne(i == 1); });
        f.toggle("bankfollows", "Bank follows REAPER selection", v.bankFollowsSelection,
                 [](bool on) { bw::setBankFollowsSelection(on); },
                 "Off: selecting a track in REAPER leaves the bank where it is.");
        f.toggle("quicksonly", "Layers switch Quicks only", v.layersQuicksOnly, [](bool on) { bw::setLayersQuicksOnly(on); },
                 "Off: a layer re-binds the whole surface.");
    } else if (v.device == 2) {
        if (v.showUf8)
            f.toggle("sendsfollow", "UF8 sends follow the UF1 Focus Set track", v.uf1SendsFollowHeld,
                     [](bool on) { bw::setUf1SendsFollowHeld(on); });
        f.text("Focus Set scope:");
        f.sameLine();
        f.radio("focusscope", "", v.focusSetScope, {"Both", "UF1 only", "UF8 only"}, [](int i) { bw::setFocusSetScope(i); });
        if (v.showUf8) {
            f.toggle("extender", "UF1 Extender - 9th fader of the UF8 bank", v.uf1Extender, [](bool on) { bw::setUf1Extender(on); });
            if (v.uf1Extender) {
                // Stored 0 left, 1 right, 2 middle; shown left, middle, right. Middle
                // only with a second UF8, or while it is what is set.
                f.text("Side:");
                f.sameLine();
                if (v.middleOffered)
                    f.radio("extside", "", v.uf1ExtenderSide == 0 ? 0 : v.uf1ExtenderSide == 2 ? 1 : 2, {"Left", "Middle", "Right"},
                            [](int i) { bw::setUf1ExtenderSide(i == 0 ? 0 : i == 1 ? 2 : 1); });
                else
                    f.radio("extside", "", v.uf1ExtenderSide == 0 ? 0 : 1, {"Left", "Right"},
                            [](int i) { bw::setUf1ExtenderSide(i == 0 ? 0 : 1); });
            }
        }
    }

    // The rows that switch the surface's view or mode, then the editor for the
    // picked control: a key's, or the jog wheel's page. They stand in the
    // device's drawing, the UF8's soft-key matrix under it (Frank 25.12.2026).
    f.wellBegin();
    bindingsModeRows(f);
    f.wellEnd();
    if (f.done()) return;
    // The soft-key matrix and the editor of a soft-key or of its bank.
    bindingsSoftKeys(f);
    if (f.done()) return;

    // The editor for the picked control.
    f.wellBegin();
    bindingsEditor(f);
    if (f.done()) return;
    bindingsJogEditor(f);
    if (f.done()) return;
    // Nothing picked yet: the editor's place is there all the same, so the
    // drawing does not change with the first click (Frank 25.12.2026).
    if (f.wellEmpty() && !ccLayer && v.device != 1) {
        f.section("", nullptr, /*wide*/ true);
        f.note("Click a key or an encoder to edit its binding.");
    }
    f.wellEnd();

    // The row at the bottom: the UC1's bindings as a file, or the layer's.
    f.section("", nullptr, /*wide*/ true);
    if (v.device == 1) {
        f.button("uc1save", "Save UC1 bindings\xE2\x80\xA6", [] { bw::exportUc1(); });
        f.button("uc1load", "Load UC1 bindings\xE2\x80\xA6", [] { bw::importUc1(); }, /*same*/ true);
    } else {
        char txt[160], save[40], load[40];
        snprintf(txt, sizeof(txt), "Reset every binding of layer %d to the factory defaults?", v.bindLayer + 1);
        snprintf(save, sizeof(save), "Save layer %d to file\xE2\x80\xA6", v.bindLayer + 1);
        snprintf(load, sizeof(load), "Load layer %d from file\xE2\x80\xA6", v.bindLayer + 1);
        f.confirm("layerreset", "Reset this layer to factory defaults", "Reset layer?", txt, "Reset", [] { bw::resetLayer(); });
        f.button("layersave", save, [] { bw::exportLayer(); }, /*same*/ true);
        f.button("layerload", load, [] { bw::importLayer(); }, /*same*/ true);
    }
    if (!v.status.empty()) f.note(v.status);
}

} // namespace

UF8_WEBUI_FORM_MODEL(kBindingsModel, "bindings", describe)

} // namespace uf8::webui
