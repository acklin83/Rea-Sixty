// SettingsScreen_MidiCc.cpp: the MIDI CC layer in Settings > Bindings > UF8
// (docs/midi-cc-layer-plan.md, Baustein I, as in Frank's approved mockup of
// 27.10.2026): the layer type, the layer block (outputs, input, follow, default
// channel, presets), the five pages, the grid of controls and the editor of the
// one selected.
//
// ⛔ ONLY CALL SHAPES SettingsScreen.cpp ALREADY USES. ReaImGui tears the window
// down on a call shape it objects to, with no crash report, even when the
// signature is fine ([[reaimgui-new-call-shape-teardown]]).

#include "SettingsScreen.h"

#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

#include "Bindings.h"
#include "MidiCcLayer.h"
#include "reaper_imgui_functions.h"
#include "reaper_plugin_functions.h"
#include "webui/BindingsBackend_Layers.h"

int reasixty_ccInputStatus();   // main.cpp: 0 none, 1 open, 2 not found, 3 busy
int reasixty_ccLivePage();      // main.cpp: the page the UF8 is on

namespace {

namespace bnd = uf8::bindings;
using midicc::Kind;

// What is picked in the editor. One state for both settings windows: the web
// window's part is at the end of this file.
int  s_kind  = static_cast<int>(Kind::Fader);
int  s_index = 0;
int  s_presetSel = -1;
char s_presetName[64] = {0};
// The page the UF8 is on, unless the user clicks another one here.
int  s_page = 0;
int  s_lastLive = -1;

inline void tip_(ImGui_Context* ctx, const char* text)
{
    if (ImGui_IsItemHovered(ctx, nullptr)) ImGui_SetTooltip(ctx, text);
}

const char* kindName_(Kind k)
{
    switch (k) {
        case Kind::Fader:      return "Fader";
        case Kind::VPot:       return "V-Pot";
        case Kind::Push:       return "V-Pot push";
        case Kind::Soft:       return "Soft-key";
        case Kind::SendPlugin: return "Send/plug-in key";
        case Kind::Foot:       return "Foot switch";
    }
    return "";
}

int rgba_(uint32_t rgb, int alpha) { return static_cast<int>((rgb << 8) | uint32_t(alpha)); }

std::vector<std::string> outputNames_()
{
    std::vector<std::string> v;
    const int n = GetNumMIDIOutputs();
    for (int i = 0; i < n; ++i) {
        char nm[256] = {0};
        if (GetMIDIOutputName(i, nm, sizeof(nm)) && *nm) v.push_back(nm);
    }
    return v;
}

std::vector<std::string> inputNames_()
{
    std::vector<std::string> v;
    const int n = GetNumMIDIInputs();
    for (int i = 0; i < n; ++i) {
        char nm[256] = {0};
        // REAPER's own keyboard is not a device the layer can open (probe 27.10.).
        if (GetMIDIInputName(i, nm, sizeof(nm)) && *nm
            && std::string(nm) != "Virtual MIDI Keyboard")
            v.push_back(nm);
    }
    return v;
}

bool hasOutput_(const midicc::Layer& L, const std::string& name)
{
    return std::find(L.outputs.begin(), L.outputs.end(), name) != L.outputs.end();
}

void setOutput_(midicc::Layer& L, const std::string& name, bool on)
{
    auto it = std::find(L.outputs.begin(), L.outputs.end(), name);
    if (on && it == L.outputs.end()) L.outputs.push_back(name);
    if (!on && it != L.outputs.end()) L.outputs.erase(it);
}

// ---- the editor's rules, for both settings windows ---------------------------
// A chosen device that is not plugged in stays chosen, and says so.
bool outputOffline_(const std::string& o, const std::vector<std::string>& outs)
{
    return !o.empty() && std::find(outs.begin(), outs.end(), o) == outs.end();
}
std::string offlineLabel_(const std::string& o) { return o + " (offline)"; }
const char* const kVkbOutputLabel_ = "REAPER (virtual MIDI keyboard)";
const char* const kVkbOutputTip_ =
    "Tracks whose input is the virtual MIDI keyboard receive and record it.";
const char* const kNoInput_ = "(none)";
// How the device answered (only for the layer the UF8 is on). nullptr: nothing
// to say.
const char* inputStatusText_(int layer, const midicc::Layer& L)
{
    if (L.inputDevice.empty() || layer != bnd::ccLayerActiveIndex()) return nullptr;
    const int st = reasixty_ccInputStatus();
    if (st == 2) return "Not connected.";
    if (st == 3) return "Device busy. Disable it as input in REAPER's MIDI preferences.";
    return nullptr;
}
void setDefaultChannel_(midicc::Layer& L, int ch) { L.defaultChannel = std::clamp(ch, 1, 16); }
// "Default": back to the factory CC set.
void resetToFactory_(midicc::Layer& L)
{
    midicc::Layer f = midicc::factoryLayer();
    f.outputs = L.outputs;             // where the MIDI goes is not a CC set
    f.inputDevice = L.inputDevice;
    L = f;
}
// The name "Save as" saves under: what was typed, without the blanks around
// it. Empty = nothing to save under.
std::string presetNameFrom_(const std::string& typed)
{
    std::string nm = typed;
    while (!nm.empty() && nm.back() == ' ') nm.pop_back();
    while (!nm.empty() && nm.front() == ' ') nm.erase(nm.begin());
    return nm;
}
// The preset the list is on, -1 = "(choose)".
int presetSel_(const std::vector<std::string>& names)
{
    if (s_presetSel >= static_cast<int>(names.size())) s_presetSel = -1;
    return s_presetSel;
}
// A page's button, as it reads: " V-POT ", " 1 " ...
std::string pageLabel_(int p) { return std::string(" ") + midicc::pageKey(p) + " "; }
// The shown page: the one the UF8 is on, until another is clicked here.
int shownPage_(int livePage)
{
    if (livePage != s_lastLive) { s_page = livePage; s_lastLive = livePage; }
    s_page = std::clamp(s_page, 0, midicc::kPages - 1);
    return s_page;
}
// The grid's rows, top to bottom, and "Foot" under them.
struct GridRow_ { const char* name; Kind k; };
const GridRow_ kGridRows_[] = {
    {"Soft-key",     Kind::Soft},
    {"V-Pot",        Kind::VPot},
    {"V-Pot push",   Kind::Push},
    {"Send/plug-in", Kind::SendPlugin},
    {"Fader",        Kind::Fader},
    {"Foot",         Kind::Foot},
};
// A cell of the grid: what it reads, whether it is the picked one, and the
// colour it is tinted with (-1 = none).
std::string cellLabel_(Kind k, const midicc::Control& c)
{
    std::string label = midicc::displayName(k, c);
    if (label.empty()) label = "-";
    return label;
}
bool cellSelected_(Kind k, int i) { return s_kind == static_cast<int>(k) && s_index == i; }
int cellTint_(Kind k, const midicc::Control& c)
{
    return (midicc::assigned(c) && midicc::hasColour(k)) ? static_cast<int>(midicc::colourRgb(c)) : -1;
}
void pickCell_(Kind k, int i)
{
    s_kind = static_cast<int>(k);
    s_index = i;
}
// The picked control of a page.
Kind pickedKind_()
{
    const Kind k = static_cast<Kind>(s_kind);
    if (s_index >= midicc::countOf(k)) s_index = 0;
    return k;
}
std::string controlHeader_(Kind k, int page)
{
    char hdr[96];
    snprintf(hdr, sizeof(hdr), "%s %d, page %s", kindName_(k), s_index + 1, midicc::pageKey(page));
    return hdr;
}
void setControlChannel_(midicc::Control& c, int ch) { c.channel = std::clamp(ch, 0, 16); }
const char* numberLabel_(Kind k) { return k == Kind::SendPlugin ? "Program" : "CC number"; }
void setControlNumber_(midicc::Control& c, int n)
{
    c.number = std::clamp(n, -1, 127);
    if (c.number > 31) c.hiRes = false;
}
// 14 bit is a fader's, and only on CC 0 to 31.
bool hiResOffered_(const midicc::Control& c) { return c.number >= 0 && c.number <= 31; }
std::string hiResLabel_(const midicc::Control& c)
{
    char lbl[80];
    snprintf(lbl, sizeof(lbl), "14 bit (CC %d and CC %d)", c.number, c.number + 32);
    return lbl;
}
const char* const kHiResOnlyNote_ = "14 bit: only CC 0 to 31";
const char* behaviourTip_(bool hold) { return hold ? "127 while held, 0 on release." : "0 and 127 in turn."; }
// The name as the field holds it: 8 characters.
std::string nameShown_(const std::string& name)
{
    char buf[16];
    snprintf(buf, 9, "%s", name.c_str());
    return buf;
}
const char* colourTip_(Kind k)
{
    return k == Kind::VPot ? "Shown on SEL and the colour bar while FLIP puts the V-Pot on the fader." : nullptr;
}

// The layer block: where the MIDI goes, where it comes back from, presets.
bool drawLayerBlock_(ImGui_Context* ctx, int layer, midicc::Layer& L)
{
    bool dirty = false;

    ImGui_Text(ctx, "Output");
    ImGui_SameLine(ctx, nullptr, nullptr);
    {
        bool v = hasOutput_(L, "");
        char id[96];
        snprintf(id, sizeof(id), "%s##cc_out_vkb", kVkbOutputLabel_);
        if (ImGui_Checkbox(ctx, id, &v)) {
            setOutput_(L, "", v);
            dirty = true;
        }
        tip_(ctx, kVkbOutputTip_);
    }
    const std::vector<std::string> outs = outputNames_();
    for (size_t i = 0; i < outs.size(); ++i) {
        ImGui_SameLine(ctx, nullptr, nullptr);
        char id[300];
        snprintf(id, sizeof(id), "%s##cc_out_%d", outs[i].c_str(), int(i));
        bool v = hasOutput_(L, outs[i]);
        if (ImGui_Checkbox(ctx, id, &v)) { setOutput_(L, outs[i], v); dirty = true; }
    }
    // A chosen device that is not plugged in stays chosen, and says so.
    for (size_t i = 0; i < L.outputs.size(); ++i) {
        const std::string& o = L.outputs[i];
        if (!outputOffline_(o, outs)) continue;
        ImGui_SameLine(ctx, nullptr, nullptr);
        char id[320];
        snprintf(id, sizeof(id), "%s##cc_out_off_%d", offlineLabel_(o).c_str(), int(i));
        bool v = true;
        if (ImGui_Checkbox(ctx, id, &v) && !v) { setOutput_(L, o, false); dirty = true; break; }
    }

    ImGui_Text(ctx, "Input");
    ImGui_SameLine(ctx, nullptr, nullptr);
    ImGui_SetNextItemWidth(ctx, 260.0);
    {
        const std::string cur = L.inputDevice.empty() ? std::string(kNoInput_) : L.inputDevice;
        if (ImGui_BeginCombo(ctx, "##cc_input", cur.c_str(), nullptr)) {
            bool sel = L.inputDevice.empty();
            char noneId[32];
            snprintf(noneId, sizeof(noneId), "%s##cc_in_none", kNoInput_);
            if (ImGui_Selectable(ctx, noneId, &sel, nullptr, nullptr, nullptr)) {
                L.inputDevice.clear();
                dirty = true;
            }
            const std::vector<std::string> ins = inputNames_();
            for (size_t i = 0; i < ins.size(); ++i) {
                char id[300];
                snprintf(id, sizeof(id), "%s##cc_in_%d", ins[i].c_str(), int(i));
                bool s = (L.inputDevice == ins[i]);
                if (ImGui_Selectable(ctx, id, &s, nullptr, nullptr, nullptr)) {
                    L.inputDevice = ins[i];
                    dirty = true;
                }
            }
            ImGui_EndCombo(ctx);
        }
        tip_(ctx, "Where the hardware reports its controls back. The faders follow it.");
        // How the device answered (only for the layer the UF8 is on).
        if (const char* status = inputStatusText_(layer, L)) {
            ImGui_SameLine(ctx, nullptr, nullptr);
            ImGui_TextDisabled(ctx, status);
        }
    }

    {
        bool v = L.followItems;
        if (ImGui_Checkbox(ctx, "Follow CC in REAPER##cc_follow", &v)) {
            L.followItems = v;
            dirty = true;
        }
        tip_(ctx, "Faders follow the CC lanes of the selected track while REAPER plays.");
    }

    ImGui_Text(ctx, "Default channel");
    ImGui_SameLine(ctx, nullptr, nullptr);
    ImGui_SetNextItemWidth(ctx, 110.0);
    {
        int ch = L.defaultChannel;
        if (ImGui_InputInt(ctx, "##cc_defch", &ch, nullptr, nullptr, nullptr)) {
            setDefaultChannel_(L, ch);
            dirty = true;
        }
    }

    // Presets.
    const std::vector<std::string> names = bnd::ccPresetNames();
    presetSel_(names);
    ImGui_Text(ctx, "CC preset");
    ImGui_SameLine(ctx, nullptr, nullptr);
    ImGui_SetNextItemWidth(ctx, 200.0);
    if (ImGui_BeginCombo(ctx, "##cc_preset",
                         s_presetSel >= 0 ? names[s_presetSel].c_str() : "(choose)", nullptr)) {
        for (size_t i = 0; i < names.size(); ++i) {
            char id[96];
            snprintf(id, sizeof(id), "%s##cc_pre_%d", names[i].c_str(), int(i));
            bool s = (s_presetSel == int(i));
            if (ImGui_Selectable(ctx, id, &s, nullptr, nullptr, nullptr)) s_presetSel = int(i);
        }
        ImGui_EndCombo(ctx);
    }
    if (s_presetSel >= 0) {
        ImGui_SameLine(ctx, nullptr, nullptr);
        if (ImGui_Button(ctx, "Load##cc_pre_load", nullptr, nullptr))
            bnd::loadCcPreset(names[s_presetSel], layer);
        tip_(ctx, "Replaces this layer's CC set with the preset.");
        ImGui_SameLine(ctx, nullptr, nullptr);
        if (ImGui_Button(ctx, "Save##cc_pre_save", nullptr, nullptr))
            bnd::saveCcPreset(names[s_presetSel], layer);
        tip_(ctx, "Overwrites the preset with this layer's CC set.");
    }
    ImGui_SameLine(ctx, nullptr, nullptr);
    if (ImGui_Button(ctx, "Save as##cc_pre_saveas", nullptr, nullptr)) {
        s_presetName[0] = 0;
        ImGui_OpenPopup(ctx, "Save CC preset###cc_pre_modal", nullptr);
    }
    if (s_presetSel >= 0) {
        ImGui_SameLine(ctx, nullptr, nullptr);
        if (ImGui_Button(ctx, "Delete##cc_pre_del", nullptr, nullptr)) {
            bnd::deleteCcPreset(names[s_presetSel]);
            s_presetSel = -1;
        }
    }
    ImGui_SameLine(ctx, nullptr, nullptr);
    if (ImGui_Button(ctx, "Default##cc_pre_default", nullptr, nullptr)) {
        resetToFactory_(L);
        dirty = true;
    }
    tip_(ctx, "Back to the factory CC set. Output and input stay.");

    if (ImGui_BeginPopupModal(ctx, "Save CC preset###cc_pre_modal", nullptr, nullptr)) {
        ImGui_PushItemWidth(ctx, 280);
        ImGui_InputTextWithHint(ctx, "Name##cc_pre_name", "e.g. 'Strings'",
                                s_presetName, static_cast<int>(sizeof(s_presetName)),
                                nullptr, nullptr);
        ImGui_PopItemWidth(ctx);
        const std::string nm = presetNameFrom_(s_presetName);
        if (!nm.empty()) {
            if (ImGui_Button(ctx, "Save##cc_pre_modal_ok", nullptr, nullptr)) {
                if (dirty) bnd::setCcLayer(layer, L);   // save what is on screen
                dirty = false;
                bnd::saveCcPreset(nm, layer);
                ImGui_CloseCurrentPopup(ctx);
            }
        } else {
            ImGui_TextDisabled(ctx, "Save");
        }
        ImGui_SameLine(ctx, nullptr, nullptr);
        if (ImGui_Button(ctx, "Cancel##cc_pre_modal_cancel", nullptr, nullptr))
            ImGui_CloseCurrentPopup(ctx);
        ImGui_EndPopup(ctx);
    }
    return dirty;
}

// One grid cell: the control's name on its colour, outlined when selected.
void drawCell_(ImGui_Context* ctx, const midicc::Control& c, Kind k, int i, int page)
{
    const bool selected = cellSelected_(k, i);
    const int  tint = cellTint_(k, c);
    char id[64];
    snprintf(id, sizeof(id), "%s##cc_cell_%d_%d_%d", cellLabel_(k, c).c_str(), page, int(k), i);
    int pushed = 0;
    if (selected) {
        ImGui_PushStyleColor(ctx, ImGui_Col_Button, 0x4477CCFF);
        ++pushed;
    } else if (tint >= 0) {
        ImGui_PushStyleColor(ctx, ImGui_Col_Button, rgba_(static_cast<uint32_t>(tint), 0x55));
        ++pushed;
    }
    double bw = 74.0, bh = 22.0;
    if (ImGui_Button(ctx, id, &bw, &bh)) pickCell_(k, i);
    if (pushed) ImGui_PopStyleColor(ctx, &pushed);
}

// The editor of the selected control.
bool drawControlEditor_(ImGui_Context* ctx, midicc::Layer& L, int page)
{
    bool dirty = false;
    const Kind k = pickedKind_();
    midicc::Control& c = L.pages[page].at(k, s_index);

    ImGui_Text(ctx, controlHeader_(k, page).c_str());

    ImGui_Text(ctx, "Channel");
    ImGui_SameLine(ctx, nullptr, nullptr);
    ImGui_SetNextItemWidth(ctx, 110.0);
    {
        int ch = c.channel;
        if (ImGui_InputInt(ctx, "##cc_ed_ch", &ch, nullptr, nullptr, nullptr)) {
            setControlChannel_(c, ch);
            dirty = true;
        }
        tip_(ctx, "0 = the layer's default channel.");
    }

    ImGui_Text(ctx, numberLabel_(k));
    ImGui_SameLine(ctx, nullptr, nullptr);
    ImGui_SetNextItemWidth(ctx, 110.0);
    {
        int n = c.number;
        if (ImGui_InputInt(ctx, "##cc_ed_num", &n, nullptr, nullptr, nullptr)) {
            setControlNumber_(c, n);
            dirty = true;
        }
        tip_(ctx, "0 to 127. -1 = this control does nothing.");
    }

    if (k == Kind::Fader) {
        if (hiResOffered_(c)) {
            bool hr = c.hiRes;
            const std::string lbl = hiResLabel_(c) + "##cc_ed_hr";
            if (ImGui_Checkbox(ctx, lbl.c_str(), &hr)) { c.hiRes = hr; dirty = true; }
            tip_(ctx, "16384 steps instead of 128. The receiver has to read the pair.");
        } else {
            ImGui_TextDisabled(ctx, kHiResOnlyNote_);
        }
    }

    if (midicc::isKey(k)) {
        ImGui_Text(ctx, "Behaviour");
        ImGui_SameLine(ctx, nullptr, nullptr);
        ImGui_SetNextItemWidth(ctx, 140.0);
        const bool hold = c.behaviour == midicc::Behaviour::Hold;
        if (ImGui_BeginCombo(ctx, "##cc_ed_beh", hold ? "Hold" : "Toggle", nullptr)) {
            bool sT = !hold, sH = hold;
            if (ImGui_Selectable(ctx, "Toggle##cc_beh_t", &sT, nullptr, nullptr, nullptr)) {
                c.behaviour = midicc::Behaviour::Toggle;
                dirty = true;
            }
            if (ImGui_Selectable(ctx, "Hold##cc_beh_h", &sH, nullptr, nullptr, nullptr)) {
                c.behaviour = midicc::Behaviour::Hold;
                dirty = true;
            }
            ImGui_EndCombo(ctx);
        }
        tip_(ctx, behaviourTip_(hold));
    }

    ImGui_Text(ctx, "Name");
    ImGui_SameLine(ctx, nullptr, nullptr);
    {
        char buf[16];
        snprintf(buf, sizeof(buf), "%s", nameShown_(c.name).c_str());   // the field holds 8
        int flags = 0;
        ImGui_PushItemWidth(ctx, 120);
        if (ImGui_InputText(ctx, "##cc_ed_name", buf, 9, &flags, nullptr)) {
            c.name = buf;
            dirty = true;
        }
        ImGui_PopItemWidth(ctx);
        tip_(ctx, "8 characters, as the UF8 shows them. Empty = the CC number.");
    }

    // Only where the UF8 has a lamp for it (midicc::hasColour).
    if (!midicc::hasColour(k)) return dirty;
    ImGui_Text(ctx, "Colour");
    if (const char* tip = colourTip_(k)) tip_(ctx, tip);
    for (int i = 0; i < midicc::kColourCount; ++i) {
        ImGui_SameLine(ctx, nullptr, nullptr);
        char id[32];
        snprintf(id, sizeof(id), "##cc_col_%d", i);
        int flags = 0;
        double w = (i == c.colour) ? 30.0 : 22.0, h = w;
        if (ImGui_ColorButton(ctx, id, rgba_(midicc::kColours[i], 0xFF), &flags, &w, &h)) {
            c.colour = i;
            dirty = true;
        }
    }
    return dirty;
}

}  // namespace

// A press on a layer key, for the row's "Layer N" buttons.
static void pressLayerKey_(int l)
{
    const bnd::ButtonId b = l == 0 ? bnd::ButtonId::Layer1
                          : l == 1 ? bnd::ButtonId::Layer2 : bnd::ButtonId::Layer3;
    bnd::dispatch(b, /*pressed*/ true);
    bnd::dispatch(b, /*pressed*/ false);
}

// The row above the UF8 schematic: which layer is edited, and what it drives.
// Returns true when the layer is a MIDI CC layer (the caller then draws the CC
// editor instead of the schematic).
bool drawUf8LayerKindRow(ImGui_Context* ctx, int layer)
{
    char hdr[48];
    snprintf(hdr, sizeof(hdr), "Editing: Layer %d", layer + 1);
    ImGui_Text(ctx, hdr);
    ImGui_SameLine(ctx, nullptr, nullptr);
    ImGui_Text(ctx, "   Layer type");
    ImGui_SameLine(ctx, nullptr, nullptr);
    ImGui_SetNextItemWidth(ctx, 140.0);
    const bool cc = bnd::layerKind(layer) == bnd::LayerKind::MidiCc;
    if (ImGui_BeginCombo(ctx, "##uf8_layer_kind", cc ? "MIDI CC" : "REAPER", nullptr)) {
        bool sR = !cc, sC = cc;
        if (ImGui_Selectable(ctx, "REAPER##lk_reaper", &sR, nullptr, nullptr, nullptr))
            bnd::setLayerKind(layer, bnd::LayerKind::Reaper);
        if (ImGui_Selectable(ctx, "MIDI CC##lk_cc", &sC, nullptr, nullptr, nullptr))
            bnd::setLayerKind(layer, bnd::LayerKind::MidiCc);
        ImGui_EndCombo(ctx);
    }
    tip_(ctx, "MIDI CC: faders, V-Pots and keys send MIDI on this layer.");
    if (!cc) return false;
    // On a CC layer the schematic is not drawn, so the layer keys are here.
    for (int l = 0; l < 3; ++l) {
        ImGui_SameLine(ctx, nullptr, nullptr);
        char id[32];
        snprintf(id, sizeof(id), "Layer %d##lk_go_%d", l + 1, l);
        if (ImGui_Button(ctx, id, nullptr, nullptr)) pressLayerKey_(l);
    }
    return bnd::layerKind(layer) == bnd::LayerKind::MidiCc;
}

// The CC layer's editor, in place of the schematic.
void drawUf8MidiCcLayer(ImGui_Context* ctx, int layer, int livePage)
{
    midicc::Layer L = bnd::ccLayer(layer);
    bool dirty = false;

    ImGui_Spacing(ctx);
    dirty |= drawLayerBlock_(ctx, layer, L);
    ImGui_Spacing(ctx);
    ImGui_Separator(ctx);
    ImGui_Spacing(ctx);

    // The page the UF8 is on, unless the user clicks another one here.
    shownPage_(livePage);
    ImGui_Text(ctx, "Page");
    for (int p = 0; p < midicc::kPages; ++p) {
        ImGui_SameLine(ctx, nullptr, nullptr);
        char id[24];
        snprintf(id, sizeof(id), "%s##cc_page_%d", pageLabel_(p).c_str(), p);
        int pushed = 0;
        if (p == s_page) { ImGui_PushStyleColor(ctx, ImGui_Col_Button, 0x4477CCFF); ++pushed; }
        if (ImGui_Button(ctx, id, nullptr, nullptr)) s_page = p;
        if (pushed) ImGui_PopStyleColor(ctx, &pushed);
    }
    ImGui_SameLine(ctx, nullptr, nullptr);
    ImGui_TextDisabled(ctx, "   on the UF8: soft-key bank keys V-POT and 1 to 5, PAGE < >");

    ImGui_Spacing(ctx);
    const midicc::Page& P = L.pages[s_page];
    // Fixed column for the cells, so the rows line up whatever the label width.
    double cellX = 110.0;
    for (const GridRow_& r : kGridRows_) {
        ImGui_Text(ctx, r.name);
        for (int i = 0; i < midicc::countOf(r.k); ++i) {
            if (i == 0) ImGui_SameLine(ctx, &cellX, nullptr);
            else        ImGui_SameLine(ctx, nullptr, nullptr);
            drawCell_(ctx, P.at(r.k, i), r.k, i, s_page);
        }
    }
    ImGui_TextDisabled(ctx,
        "FINE, the channel encoder and its keys, the zoom pad, the automation row, FLIP,\n"
        "the layer keys and 360 work as on Layer 1. SOLO, CUT, SEL, BANK, Quick and the\n"
        "other keys have no function on this layer.");

    ImGui_Spacing(ctx);
    ImGui_Separator(ctx);
    ImGui_Spacing(ctx);
    dirty |= drawControlEditor_(ctx, L, s_page);

    if (dirty) bnd::setCcLayer(layer, L);
}

// ---- for the web settings window (webui/BindingsBackend_Layers.h) -----------
// The layer row and the CC editor above as plain values, and what the page may
// ask for. Every rule is one of the functions the ImGui editor calls ("the
// editor's rules" above); what is picked (control, page, preset) is the same
// state, so the two windows show the same.
namespace uf8::bindweb {

namespace {

// The layer the pane edits, and whether the CC editor is what it shows.
int  editLayer() { return bnd::getQuickLayer(); }
bool onCcLayer() { return bnd::layerKind(editLayer()) == bnd::LayerKind::MidiCc; }

// One change to the edited layer's CC set, stored as the ImGui editor stores
// a frame's changes. Nothing while the layer is not a CC layer.
template <class Fn>
void editCc(Fn&& fn)
{
    if (!onCcLayer()) return;
    const int layer = editLayer();
    midicc::Layer L = bnd::ccLayer(layer);
    if (fn(L, layer)) bnd::setCcLayer(layer, L);
}
// The same for the picked control of the shown page.
template <class Fn>
void editControl(Fn&& fn)
{
    editCc([&](midicc::Layer& L, int) {
        const int  page = shownPage_(reasixty_ccLivePage());
        const Kind k    = pickedKind_();
        return fn(L.pages[static_cast<size_t>(page)].at(k, s_index), k);
    });
}
// The preset the list is on, or "" when none is.
std::string pickedPreset()
{
    const std::vector<std::string> names = bnd::ccPresetNames();
    const int sel = presetSel_(names);
    return sel >= 0 ? names[static_cast<size_t>(sel)] : std::string();
}

} // namespace

LayerRow layerRow()
{
    LayerRow r;
    r.layer = editLayer();
    r.cc    = onCcLayer();
    return r;
}

void setLayerCc(bool cc)
{
    bnd::setLayerKind(editLayer(), cc ? bnd::LayerKind::MidiCc : bnd::LayerKind::Reaper);
}

void pressLayerKey(int layer)
{
    // The buttons are there on a CC layer only: there the drawing with the
    // layer keys is not.
    if (layer < 0 || layer > 2 || !onCcLayer()) return;
    pressLayerKey_(layer);
}

CcEditor ccEditor()
{
    CcEditor e;
    if (!onCcLayer()) return e;
    const int           layer = editLayer();
    const midicc::Layer L     = bnd::ccLayer(layer);

    e.outputs.push_back({kVkbOutputLabel_, "", hasOutput_(L, ""), kVkbOutputTip_});
    const std::vector<std::string> outs = outputNames_();
    for (const std::string& o : outs) e.outputs.push_back({o, o, hasOutput_(L, o), ""});
    for (const std::string& o : L.outputs)
        if (outputOffline_(o, outs)) e.outputs.push_back({offlineLabel_(o), o, true, ""});

    e.inputs.push_back({kNoInput_, ""});
    for (const std::string& in : inputNames_()) e.inputs.push_back({in, in});
    e.input = L.inputDevice;
    if (const char* status = inputStatusText_(layer, L)) e.inputStatus = status;
    e.follow         = L.followItems;
    e.defaultChannel = L.defaultChannel;
    e.presets        = bnd::ccPresetNames();
    e.preset         = presetSel_(e.presets);

    for (int p = 0; p < midicc::kPages; ++p) e.pages.push_back(pageLabel_(p));
    e.page = shownPage_(reasixty_ccLivePage());
    const midicc::Page& P = L.pages[static_cast<size_t>(e.page)];
    for (const GridRow_& r : kGridRows_) {
        CcRow row;
        row.name = r.name;
        row.kind = static_cast<int>(r.k);
        for (int i = 0; i < midicc::countOf(r.k); ++i) {
            const midicc::Control& c = P.at(r.k, i);
            row.cells.push_back({cellLabel_(r.k, c), cellSelected_(r.k, i), cellTint_(r.k, c)});
        }
        e.rows.push_back(row);
    }

    const Kind             k = pickedKind_();
    const midicc::Control& c = P.at(k, s_index);
    e.pickedKind  = static_cast<int>(k);
    e.pickedIndex = s_index;
    e.header      = controlHeader_(k, e.page);
    e.channel     = c.channel;
    e.numberLabel = numberLabel_(k);
    e.number      = c.number;
    if (k == Kind::Fader) {
        e.hiRes     = hiResOffered_(c) ? 1 : 2;
        e.hiResText = hiResOffered_(c) ? hiResLabel_(c) : std::string(kHiResOnlyNote_);
        e.hiResOn   = c.hiRes;
    }
    if (midicc::isKey(k)) {
        e.behaviourShown = true;
        e.behaviour      = c.behaviour == midicc::Behaviour::Hold ? 1 : 0;
        e.behaviourTip   = behaviourTip_(e.behaviour == 1);
    }
    e.name = nameShown_(c.name);
    if (midicc::hasColour(k)) {
        e.colourShown = true;
        if (const char* tip = colourTip_(k)) e.colourTip = tip;
        for (int i = 0; i < midicc::kColourCount; ++i) e.colours.push_back(static_cast<int>(midicc::kColours[i]));
        e.colour = c.colour;
    }
    return e;
}

void ccSetOutput(const std::string& name, bool on)
{
    editCc([&](midicc::Layer& L, int) {
        // Only what the row offers: the virtual keyboard, a device REAPER has,
        // and a stored one that is gone (which can only be unticked).
        const std::vector<std::string> outs = outputNames_();
        const bool present = name.empty() || std::find(outs.begin(), outs.end(), name) != outs.end();
        if (!present && (on || !hasOutput_(L, name))) return false;
        if (hasOutput_(L, name) == on) return false;
        setOutput_(L, name, on);
        return true;
    });
}

void ccSetInput(const std::string& name)
{
    editCc([&](midicc::Layer& L, int) {
        if (!name.empty()) {
            const std::vector<std::string> ins = inputNames_();
            if (std::find(ins.begin(), ins.end(), name) == ins.end()) return false;
        }
        L.inputDevice = name;
        return true;
    });
}

void ccSetFollow(bool on)
{
    editCc([&](midicc::Layer& L, int) { L.followItems = on; return true; });
}

void ccSetDefaultChannel(int channel)
{
    editCc([&](midicc::Layer& L, int) { setDefaultChannel_(L, channel); return true; });
}

void ccPickPreset(int index)
{
    if (!onCcLayer()) return;
    if (index >= 0 && index < static_cast<int>(bnd::ccPresetNames().size())) s_presetSel = index;
}

void ccLoadPreset()
{
    if (!onCcLayer()) return;
    if (const std::string name = pickedPreset(); !name.empty()) bnd::loadCcPreset(name, editLayer());
}

void ccSavePreset()
{
    if (!onCcLayer()) return;
    if (const std::string name = pickedPreset(); !name.empty()) bnd::saveCcPreset(name, editLayer());
}

void ccDeletePreset()
{
    if (!onCcLayer()) return;
    if (const std::string name = pickedPreset(); !name.empty()) {
        bnd::deleteCcPreset(name);
        s_presetSel = -1;
    }
}

void ccDefault()
{
    editCc([&](midicc::Layer& L, int) { resetToFactory_(L); return true; });
}

bool ccPresetNameOk(const std::string& name) { return !presetNameFrom_(pageFieldText(name, kCcPresetMaxBytes)).empty(); }

void ccSavePresetAs(const std::string& name)
{
    if (!onCcLayer()) return;
    // The ImGui field holds 63 bytes.
    const std::string nm = presetNameFrom_(pageFieldText(name, kCcPresetMaxBytes));
    if (!nm.empty()) bnd::saveCcPreset(nm, editLayer());
}

void ccSetPage(int page)
{
    if (!onCcLayer() || page < 0 || page >= midicc::kPages) return;
    shownPage_(reasixty_ccLivePage());   // a page the UF8 moved to since comes first
    s_page = page;
}

void ccPickCell(int kind, int index)
{
    if (!onCcLayer() || kind < 0 || kind >= midicc::kKindCount) return;
    const Kind k = static_cast<Kind>(kind);
    if (index < 0 || index >= midicc::countOf(k)) return;
    pickCell_(k, index);
}

void ccSetChannel(int channel)
{
    editControl([&](midicc::Control& c, Kind) { setControlChannel_(c, channel); return true; });
}

void ccSetNumber(int number)
{
    editControl([&](midicc::Control& c, Kind) { setControlNumber_(c, number); return true; });
}

void ccSetHiRes(bool on)
{
    editControl([&](midicc::Control& c, Kind k) {
        if (k != Kind::Fader || !hiResOffered_(c)) return false;
        c.hiRes = on;
        return true;
    });
}

void ccSetBehaviour(int behaviour)
{
    if (behaviour != 0 && behaviour != 1) return;
    editControl([&](midicc::Control& c, Kind k) {
        if (!midicc::isKey(k)) return false;
        c.behaviour = behaviour == 1 ? midicc::Behaviour::Hold : midicc::Behaviour::Toggle;
        return true;
    });
}

void ccSetName(const std::string& name)
{
    editControl([&](midicc::Control& c, Kind) {
        c.name = pageFieldText(name, kCcNameMaxBytes);
        return true;
    });
}

void ccSetColour(int colour)
{
    if (colour < 0 || colour >= midicc::kColourCount) return;
    editControl([&](midicc::Control& c, Kind k) {
        if (!midicc::hasColour(k)) return false;
        c.colour = colour;
        return true;
    });
}

} // namespace uf8::bindweb
