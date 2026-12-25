// Stand-ins for what the Learn-HUD's page asks the extension (src/webui/
// HudBackend.h), for tools/webui_demo and the pane test: a HUD's extension made
// of a few tables. It publishes the payloads publishHud_ publishes, in their
// wire form, so the page's own reader (src/webui/HudWire.cpp) runs as it does
// in REAPER; and it takes the script's commands and changes its tables by
// them, so what the page sets comes back in the next state.
//
// It starts with a Channel Strip and a Bus Comp mapped, a UF8 map and a UF1
// layer. Another start, read once from ExtState rea_sixty / hud_demo whenever
// it is set:
//   unmapped   the surface points at a plug-in without a map ("Map Pro-Q 4 …")
//   noplugin   no plug-in on the focused track at all
//   listen     a control listens on each device
//   factory    the UF1 shows a factory strip (SSL's own pages, not editable)
//   option     the Option layer is held
//
// What the page shows where is the HUD's own setting, under the script's own
// keys, so webui_demo takes them as they are:
//   webui_demo 60 mac hud hud_imgui_view=mockup hud_imgui_params=1
//   webui_demo 60 mac hud debug_hud=tab:uf8 hud_imgui_al=1
//   webui_demo 60 mac hud hud_demo=unmapped hud_imgui_ext=1 hud_touch_learn=1
// and what it opens once (a menu, a dialog) is debug_hud (Model_Hud.cpp):
//   webui_demo 60 mac hud hud_imgui_view=mockup debug_hud=menu:uc1:28
//   webui_demo 60 mac hud debug_hud=curve:uc1:28
#include "webui/HudBackend.h"

#include "reaper_plugin.h"
#include "reaper_plugin_functions.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <vector>

namespace uf8::hudweb {

namespace {

// The UC1's controls in the extension's order (kUc1Controls): the drawing's
// slot, the slot's name and its section. tools/check_webui_labels.py holds the
// slots to the extension's table.
struct Face {
    int         idx;
    bool        knob;
    char        dom;
    const char* slot;
    const char* label;
    const char* section;
};
const Face kHudFace[] = {
    {0, true, 'c', "cs_6", "LPF", "Filter"},
    {1, true, 'c', "cs_7", "HPF", "Filter"},
    {2, false, 'c', "cs_8", "HF Type", "EQ"},
    {3, true, 'c', "cs_9", "HF Gain", "EQ"},
    {4, true, 'c', "cs_10", "HF Freq", "EQ"},
    {5, true, 'c', "cs_11", "HMF Gain", "EQ"},
    {6, true, 'c', "cs_12", "HMF Freq", "EQ"},
    {7, true, 'c', "cs_13", "HMF Q", "EQ"},
    {8, false, 'c', "cs_14", "EQ Type", "EQ"},
    {9, false, 'c', "cs_15", "EQ In", "EQ"},
    {10, true, 'c', "cs_16", "LMF Gain", "EQ"},
    {11, true, 'c', "cs_17", "LMF Freq", "EQ"},
    {12, true, 'c', "cs_18", "LMF Q", "EQ"},
    {13, true, 'c', "cs_19", "LF Freq", "EQ"},
    {14, true, 'c', "cs_20", "LF Gain", "EQ"},
    {15, false, 'c', "cs_21", "LF Type", "EQ"},
    {16, true, 'c', "cs_4", "Input Trim", "I/O & Channel"},
    {17, true, 'c', "cs_1", "Fader Level", "I/O & Channel"},
    {18, true, 'b', "bc_1", "Threshold", "Bus Comp"},
    {19, true, 'b', "bc_2", "Makeup", "Bus Comp"},
    {20, true, 'b', "bc_3", "Attack", "Bus Comp"},
    {21, true, 'b', "bc_4", "Release", "Bus Comp"},
    {22, true, 'b', "bc_5", "Ratio", "Bus Comp"},
    {23, false, 'b', "bc_0", "Bypass", "Bus Comp"},
    {24, true, 'b', "bc_6", "S/C HPF", "Bus Comp"},
    {25, true, 'b', "bc_7", "Mix", "Bus Comp"},
    {26, false, 'c', "cs_24", "Comp F.Atk", "Dynamics"},
    {27, false, 'c', "cs_25", "Comp Peak", "Dynamics"},
    {28, true, 'c', "cs_26", "Comp Ratio", "Dynamics"},
    {29, true, 'c', "cs_27", "Comp Thr", "Dynamics"},
    {30, true, 'c', "cs_28", "Comp Rel", "Dynamics"},
    {31, false, 'c', "cs_22", "Dynamics In", "Dynamics"},
    {32, true, 'c', "cs_29", "Gate Range", "Gate"},
    {33, true, 'c', "cs_30", "Gate Thr", "Gate"},
    {34, true, 'c', "cs_31", "Gate Rel", "Gate"},
    {35, true, 'c', "cs_32", "Gate Hold", "Gate"},
    {36, false, 'c', "cs_33", "Gate/Exp", "Gate"},
    {37, false, 'c', "cs_34", "Gate F.Atk", "Gate"},
    {38, false, 'c', "cs_5", "Polarity", "I/O & Channel"},
    {39, false, 'c', "cs_36", "S/C Listen", "I/O & Channel"},
    {40, false, 'c', "cs_0", "Bypass", "I/O & Channel"},
};
constexpr int kFaceCount = static_cast<int>(sizeof(kHudFace) / sizeof(kHudFace[0]));

// The plug-in's parameters, in its own order.
const char* const kParamNames[] = {
    "Power", "Mute", "Setting", "In Gain", "Virtual Gain", "THD", "Phase", "Out Gain", "Monitoring", "Console Channel",
    "Stereo Mode", "HPF On/Off", "HPF Frequency", "HPF x3", "LPF On/Off", "LPF Frequency", "LPF /3", "FLT Position", "Dyn On/Off",
    "Comp Ratio", "Comp Threshold", "Comp Release", "Comp Fast Attack", "Gate Range", "Gate Threshold", "Gate Release", "EQ On/Off",
    "HF Gain", "HF Frequency", "HF Bell",
};
constexpr int kParamCount = static_cast<int>(sizeof(kParamNames) / sizeof(kParamNames[0]));
std::string paramName(int p)
{
    return (p >= 0 && p < kParamCount) ? kParamNames[p] : "Param " + std::to_string(p);
}

// What one control is bound to, with its tuning and its step list.
struct Ctl {
    int         param = -1;
    bool        inv = false;
    std::string label;                 // the display name; "" = the parameter's
    Detail      det;
    std::vector<PushStep> steps;
    int         led = 0;               // UF1 soft-key
    int         special = 0;           // UF1 soft-key: a fixed action
    bool bound() const { return param >= 0 || special != 0; }
    std::string shown() const { return label.empty() ? paramName(param) : label; }
};
struct Ext {
    int         param = -1;
    std::string name;
};

struct Fake {
    bool seeded = false;
    bool unmapped = false, noPlugin = false, uf1Factory = false;
    int  layer = 0;
    std::map<int, Ctl> uc1;            // by control
    int  uc1Learn = -1;
    Ctl  uf8[5][8];                    // by kind and strip, of the banks shown
    std::string bankLabel[8];
    int  bankColour[8] = {0x0000FF, 0xFF0000, 0xFFFF00, 0xFFFFFF, 0xFFFFFF, 0xFFFFFF, 0xFFFFFF, 0xFFFFFF};
    int  stripColour[8] = {0x0000FF, 0x0000FF, 0, 0, 0, 0, 0, 0};
    int  faderBank = 0, vpotBank = 0, uf8Learn = -1;
    bool pluginNames = false;
    std::map<int, Ctl> softKeys, vpots;   // the UF1's, by position
    int  uf1Page = 0, uf1Learn = -1, uf1EqMode = 0;
    Ext  ext[10];
    int  extLearn = -1;
    FeelPreset feel[10];
    std::string shortCs = "bx_4K G", shortBc = "TownH", shortUf8 = "Delta16", shortUf1 = "bx_4K G";
    int  favCs = -1, favBc = 1;
    std::string favBcLabel = "TownH";
};
Fake g;

Ctl bound(int param, bool inv = false)
{
    Ctl c;
    c.param = param;
    c.inv   = inv;
    return c;
}

void seed(const std::string& preset)
{
    g = Fake{};
    g.seeded     = true;
    g.unmapped   = preset == "unmapped";
    g.noPlugin   = preset == "noplugin";
    g.uf1Factory = preset == "factory";
    g.layer      = preset == "option" ? 1 : 0;
    g.feel[2]    = {true, "Smooth"};
    if (g.unmapped || g.noPlugin) return;
    // A Channel Strip with most of its face bound, one knob inverted, one with
    // a travel and a curve of its own, one stepped.
    const int csBound[][2] = {{0, 15}, {1, 12}, {3, 27}, {4, 28}, {16, 3}, {17, 7}, {28, 19}, {29, 20}, {30, 21}, {32, 23}, {33, 24},
                              {34, 25}, {2, 29}, {9, 26}, {26, 22}, {31, 18}, {40, 0}};
    for (const auto& b : csBound) g.uc1[b[0]] = bound(b[1]);
    g.uc1[29].inv = true;
    g.uc1[28].det.rmin = 0.2;
    g.uc1[28].det.rmax = 0.85;
    g.uc1[28].det.sens = 1.5;
    g.uc1[28].det.curve = {{0.25, 0.45}, {0.6, 0.7}};
    g.uc1[30].det.stepped = true;
    g.uc1[30].det.nsteps  = 5;
    g.uc1[3].det.pol = 1;
    g.uc1[26].steps = {{22, 0.0, true, false, "Off"}, {22, 1.0, true, false, "On"}, {16, 0.5, true, true, "LPF /3 = 50 %"}};
    // A Bus Comp, a few knobs.
    g.uc1[18] = bound(20);
    g.uc1[19] = bound(7);
    g.uc1[22] = bound(19);
    g.uc1[23] = bound(0);
    // The UF8: the V-Pots, a few keys and faders.
    for (int s = 0; s < 8; ++s) g.uf8[0][s] = bound(3 + s);
    g.uf8[0][2].det.mode = 2;
    g.uf8[0][2].steps = {{5, 0.0, true, false, "Clean"}, {5, 0.5, false, false, "Warm"}, {5, 1.0, true, true, "Hot"}};
    g.uf8[0][1].det.rmin = 0.1;
    g.uf8[0][1].det.curve = {{0.5, 0.3}};
    for (int s = 0; s < 4; ++s) g.uf8[1][s] = bound(19 + s);
    g.uf8[2][0] = bound(1);
    g.uf8[3][0] = bound(1, true);
    g.uf8[4][1] = bound(8);
    g.bankLabel[0] = "Gain";
    g.bankLabel[1] = "Dyn";
    // The UF1: two pages, a soft-key with an LED colour, a V-Pot that is inverted.
    g.softKeys[0] = bound(18);
    g.softKeys[0].led = 0x00FF00;
    g.softKeys[1] = bound(26);
    g.softKeys[3].special = 3;
    g.softKeys[3].label   = "Strip Mode";
    g.vpots[0] = bound(3);
    g.vpots[1] = bound(7, true);
    g.vpots[2] = bound(15);
    g.vpots[2].det.curve = {{0.4, 0.2}};
    g.vpots[4] = bound(19);
    g.ext[0] = {9, "Console"};
    g.ext[3] = {5, ""};
    if (preset == "listen") {
        g.uc1Learn = 5;
        g.uf8Learn = 0 * 8 + 3;
        g.uf1Learn = 2;
        g.extLearn = 1;
    }
}

std::string ext(const char* key)
{
    const char* v = GetExtState ? GetExtState("rea_sixty", key) : nullptr;
    return v ? std::string(v) : std::string();
}
void put(const char* key, const std::string& value)
{
    if (SetExtState) SetExtState("rea_sixty", key, value.c_str(), false);
}

std::string detailTail(const Detail& d, bool withMode)
{
    char buf[160];
    snprintf(buf, sizeof(buf), "%d;%.4f;%.4f;%.3f;%.4f;%d;%d;", d.pol, d.rmin, d.rmax, d.sens, d.dn, d.stepped ? 1 : 0, d.nsteps);
    std::string out = buf;
    if (withMode) out += std::to_string(d.mode) + ";";
    for (size_t i = 0; i < d.curve.size(); ++i) {
        snprintf(buf, sizeof(buf), "%s%.4f:%.4f", i ? "," : "", d.curve[i].first, d.curve[i].second);
        out += buf;
    }
    return out;
}

// A step list as the extension publishes it: the key, the steps, and the
// parameters a step can be added from with their options.
std::string pushPayload(int key, const Ctl& c)
{
    std::string out = std::to_string(key) + "\n";
    char buf[200];
    for (const PushStep& s : c.steps) {
        snprintf(buf, sizeof(buf), "S;%d;%.6f;%d;%d;%s\n", s.param, s.norm, s.enabled ? 1 : 0, s.foreign ? 1 : 0, s.label.c_str());
        out += buf;
    }
    out += "P;16;LPF /3;0.000000~Off|1.000000~On\n";
    out += "P;17;FLT Position;0.000000~Pre|0.500000~Post|1.000000~Side Chain\n";
    return out;
}

std::string favPayload(int cur, bool has, const std::string& label)
{
    std::string out = std::to_string(cur) + ";" + (has ? "1" : "0") + ";\n";
    for (int i = 0; i < 8; ++i) out += std::to_string(i) + ";" + (i == cur && cur >= 0 ? "1;" + label : std::string("0;")) + "\n";
    return out;
}

// Everything a HUD is shown, written where publishHud_ writes it.
void publish()
{
    const bool mapped = !g.unmapped && !g.noPlugin;
    char buf[400];
    // The geometry, once.
    if (ext("hud_geom_uc1").empty()) {
        std::string geom = "UC1;860;660\n";
        for (const Face& c : kHudFace) {
            snprintf(buf, sizeof(buf), "%d;%d;100.0;100.0;%.1f;34.0;18.0;%c;%s;%s;0;%s\n", c.idx, c.knob ? 0 : 2, c.knob ? 20.0 : 0.0, c.dom, c.label,
                     c.section, c.label);
            geom += buf;
        }
        put("hud_geom_uc1", geom);
    }
    snprintf(buf, sizeof(buf), "UC1;%d;%d;%c;%d;%s;%s", mapped ? 1 : 0, mapped ? 1 : 0, mapped ? 'c' : 'n', g.layer, mapped ? "bx_4K G" : "",
             mapped ? "TownH" : "");
    put("hud_state", buf);
    std::string assign, detail;
    // On a modifier layer only what is bound on that layer shows: here, nothing.
    if (g.layer == 0) {
        for (const auto& kv : g.uc1) {
            const Ctl& c = kv.second;
            if (c.param < 0) continue;
            assign += std::to_string(kv.first) + ";" + ((kv.first == 23 || kv.first == 40) ? std::string("In / Bypass") : c.shown()) + ";" + (c.inv ? "1" : "0") + "\n";
            if (kHudFace[kv.first].knob) detail += std::to_string(kv.first) + ";" + detailTail(c.det, false) + "\n";
        }
    }
    put("hud_assign", assign);
    put("hud_detail", detail);
    put("hud_learn", g.uc1Learn >= 0 ? std::to_string(g.uc1Learn) + ";" + std::to_string(g.layer) : std::string());
    put("hud_boot", g.unmapped ? "1;1;2;Pro-Q 4" : "0;");
    put("hud_lcd", g.noPlugin ? "" : g.unmapped ? "001;TRACK;Vox Lead;Pro-Q 4" : "001;TRACK;Vox Lead;bx_4K G");
    put("hud_target", mapped ? "1;2;1;3" : "-1;-1;-1;-1");
    put("hud_short", mapped ? g.shortCs + ";" + g.shortBc + ";" + g.shortUf8 + ";" + g.shortUf1 : std::string(";;;"));
    put("hud_cs_fav", favPayload(g.favCs, mapped, "bx_4K G"));
    put("hud_bc_fav", favPayload(g.favBc, mapped, g.favBcLabel));
    std::string feel;
    for (int i = 0; i < 10; ++i) feel += std::to_string(i) + ";" + (g.feel[i].used ? "1;" : "0;") + g.feel[i].name + "\n";
    put("hud_feel", feel);
    // Every key but the two IN keys can carry a push cycle.
    std::string pushBtns;
    for (const Face& c : kHudFace)
        if (!c.knob && c.idx != 23 && c.idx != 40) pushBtns += (pushBtns.empty() ? "" : ",") + std::to_string(c.idx);
    put("hud_pushbtns", pushBtns);
    const std::string pushReq = ext("hud_push_req");
    put("hud_push", !pushReq.empty() && mapped ? pushPayload(std::atoi(pushReq.c_str()), g.uc1[std::atoi(pushReq.c_str())]) : std::string());

    // The UF8.
    snprintf(buf, sizeof(buf), "UF8;%d;%d;%d;%d;0;%d;%s", mapped ? 1 : 0, g.faderBank, g.vpotBank, g.unmapped ? 1 : 0,
             mapped && g.pluginNames ? 1 : 0,
             mapped ? g.shortUf8.c_str() : g.unmapped ? "Pro-Q 4" : "");
    put("hud_uf8_state", buf);
    put("hud_uf8_target", mapped || g.unmapped ? "1;2" : "-1;-1");
    std::string u8, u8Detail, banks, bars;
    for (int s = 0; s < 8 && mapped; ++s) {
        for (int kind = 0; kind < 5; ++kind) {
            const Ctl& c = g.uf8[kind][s];
            if (c.param < 0) continue;
            u8 += std::to_string(s) + ";" + std::to_string(kind) + ";" + c.shown() + ";" + (c.inv ? "1" : "0") + ";" + (c.det.mode == 1 ? "1" : "0") + "\n";
            if (kind == 0) u8Detail += std::to_string(s) + ";" + detailTail(c.det, true) + "\n";
        }
    }
    for (int b = 0; b < 8 && mapped; ++b) {
        snprintf(buf, sizeof(buf), "%s%s;%06X", b ? ";" : "", g.bankLabel[b].c_str(), g.bankColour[b] & 0xFFFFFF);
        banks += buf;
        snprintf(buf, sizeof(buf), "%s%06X", b ? ";" : "", g.stripColour[b] & 0xFFFFFF);
        bars += buf;
    }
    put("hud_uf8_assign", u8);
    put("hud_uf8_detail", u8Detail);
    put("hud_uf8_banks", banks);
    put("hud_uf8_stripcols", bars);
    put("hud_uf8_learn", g.uf8Learn >= 0 ? std::to_string(g.uf8Learn) : std::string());
    const std::string u8Req = ext("hud_uf8_push_req");
    put("hud_uf8_push", !u8Req.empty() && mapped ? pushPayload(std::atoi(u8Req.c_str()), g.uf8[0][std::atoi(u8Req.c_str()) & 7]) : std::string());

    // The UF1: its header, what is bound here, and on a factory strip what the
    // strip's own pages hold.
    std::string u1, u1Detail;
    if (!g.noPlugin) {
        int last = -1;
        for (const auto& m : {&g.softKeys, &g.vpots})
            for (const auto& kv : *m)
                if (kv.second.bound()) last = std::max(last, kv.first);
        const int pages = g.uf1Factory ? 2 : std::max(1, last / 4 + 1);
        snprintf(buf, sizeof(buf), "P;%d;%d;%d;0;%d;%d;1;%s", pages, std::min(g.uf1Page, pages - 1), (mapped && !g.uf1Factory) ? 1 : 0, g.uf1Factory ? 1 : 0,
                 g.uf1EqMode * 2 + (g.uf1EqMode == 1 ? 1 : 0), g.unmapped ? "Pro-Q 4" : g.uf1Factory ? "SSL Native Channel Strip 2" : "bx_console SSL 4000 G");
        u1 = buf;
        for (int sk = 0; sk <= 1 && mapped; ++sk) {
            for (const auto& kv : sk ? g.softKeys : g.vpots) {
                const Ctl& c = kv.second;
                if (!c.bound()) continue;
                snprintf(buf, sizeof(buf), "\n%d;%d;%d;%d;%d;%d;%s", kv.first, sk, c.param, c.inv ? 1 : 0, c.led, g.uf1Factory ? 1 : 0,
                         c.special && c.label.empty() ? "Strip Mode" : c.shown().c_str());
                u1 += buf;
                if (!sk && c.param >= 0 && !g.uf1Factory) u1Detail += std::to_string(kv.first) + ";0;" + detailTail(c.det, false) + "\n";
            }
        }
    }
    put("hud_uf1_assign", u1);
    put("hud_uf1_detail", u1Detail);
    put("hud_uf1_target", g.noPlugin ? "-1;-1" : "1;2");
    put("hud_uf1_learn", g.uf1Learn >= 0 ? std::to_string(g.uf1Learn) : std::string());
    const std::string u1Req = ext("hud_uf1_push_req");
    put("hud_uf1_push", !u1Req.empty() && mapped ? pushPayload(std::atoi(u1Req.c_str()), g.softKeys[std::atoi(u1Req.c_str())]) : std::string());
    std::string slots;
    if (!ext("hud_uf1_uc1_req").empty() && mapped) {
        for (const Face& c : kHudFace) {
            if (c.dom != 'c' || c.idx > 4) continue;
            const auto at = g.uc1.find(c.idx);
            const int  p  = at != g.uc1.end() ? at->second.param : -1;
            slots += std::string(c.slot + 3) + ";" + std::to_string(p) + ";" + c.label + ";" + (p >= 0 ? paramName(p) : std::string()) + "\n";
        }
    }
    put("hud_uf1_uc1slots", slots);

    // Where a parameter is bound, the EXT FUNCS, AutoLearn's proposals.
    std::string used, extFuncs, al;
    for (const auto& kv : g.uc1) {
        if (kv.second.param < 0 || !mapped) continue;
        used += (used.empty() ? "" : ";") + std::string(1, kHudFace[kv.first].dom) + "\t" + std::to_string(kv.second.param) + "\t" + kHudFace[kv.first].label;
    }
    for (int s = 0; s < 8 && mapped; ++s) {
        if (g.uf8[0][s].param >= 0) used += ";8\t" + std::to_string(g.uf8[0][s].param) + "\tV-Pot 1.1." + std::to_string(s + 1);
        if (g.uf8[1][s].param >= 0) used += ";8\t" + std::to_string(g.uf8[1][s].param) + "\tFader 1." + std::to_string(s + 1) + (s == 0 ? " (+)" : "");
    }
    put("hud_usedby", used);
    for (int i = 0; i < 10 && mapped; ++i)
        extFuncs += (i ? ";" : "") + std::to_string(i) + "\t" + std::to_string(g.ext[i].param) + "\t" + g.ext[i].name + "\t"
                  + (g.ext[i].param >= 0 ? paramName(g.ext[i].param) : std::string());
    put("hud_extfuncs", extFuncs);
    put("hud_ext_learn", g.extLearn >= 0 ? std::to_string(g.extLearn) : std::string());
    const std::string alReq = ext("hud_al_req");
    if (!alReq.empty() && !g.noPlugin) {
        if (alReq == "uf8") al = "8\t0\t1\t0\t12\tHPF Frequency\t91;8\t0\t1\t1\t15\tLPF Frequency\t78;s\t0\t0\t4\t7\tOut Gain\t64;s\t2\t0\t1\t1\tMute\t95";
        else                al = "c\t11\t28\tHF Frequency\tHMF Gain\t93;c\t12\t12\tHPF Frequency\tHMF Freq\t76;c\t13\t21\tComp Release\tHMF Q\t58";
        al += ";u\t5\tTHD;u\t8\tMonitoring;u\t10\tStereo Mode";
    }
    put("hud_al", al);
}

// The control a command names, made if it is not there.
std::vector<std::string> fields(const std::string& s, size_t most)
{
    std::vector<std::string> out;
    size_t at = 0;
    for (;;) {
        const size_t next = (out.size() + 1 == most) ? std::string::npos : s.find(';', at);
        out.push_back(s.substr(at, next == std::string::npos ? std::string::npos : next - at));
        if (next == std::string::npos) return out;
        at = next + 1;
    }
}
std::vector<std::pair<double, double>> curveOf(const std::string& csv)
{
    std::vector<std::pair<double, double>> out;
    for (size_t at = 0; at < csv.size();) {
        const size_t comma = csv.find(',', at);
        const std::string pt = csv.substr(at, comma == std::string::npos ? std::string::npos : comma - at);
        const size_t colon = pt.find(':');
        if (colon != std::string::npos) out.emplace_back(atof(pt.c_str()), atof(pt.c_str() + colon + 1));
        if (comma == std::string::npos) break;
        at = comma + 1;
    }
    std::sort(out.begin(), out.end());
    return out;
}

// One tuning field of a knob (SettingsScreen.cpp, hudSetField_).
void setField(Ctl& c, int which, double v)
{
    switch (which) {
        case 0: c.det.pol = v != 0.0 ? 1 : 0; break;
        case 1: c.det.rmin = v; break;
        case 2: c.det.rmax = v; break;
        case 3: c.det.sens = std::min(4.0, std::max(0.01, v)); break;
        case 4: c.det.dn = v; break;
        case 5: c.det.rmin = 0.25; break;   // "the value the parameter has now"
        case 6: c.det.rmax = 0.75; break;
        case 7: c.det.dn = 0.5; break;
        case 8: c.det.rmin = 0.0; c.det.rmax = 1.0; break;
        case 9: { const bool st = c.det.stepped; const int ns = c.det.nsteps, mode = c.det.mode; c.det = Detail{}; c.det.stepped = st; c.det.nsteps = ns; c.det.mode = mode; c.inv = false; } break;
        default: break;
    }
}
// "toggle;<i>", "move;<i>;<dir>", "remove;<i>", "reset", "add;<param>;<norm>" on a step list.
void pushEdit(Ctl& c, const std::string& verb, const std::vector<std::string>& a)
{
    const int i = a.empty() ? -1 : std::atoi(a[0].c_str());
    const int n = static_cast<int>(c.steps.size());
    if (verb == "toggle" && i >= 0 && i < n) {
        c.steps[static_cast<size_t>(i)].enabled = !c.steps[static_cast<size_t>(i)].enabled;
    } else if (verb == "move" && a.size() > 1 && i >= 0 && i < n) {
        const int to = i + std::atoi(a[1].c_str());
        if (to >= 0 && to < n) std::swap(c.steps[static_cast<size_t>(i)], c.steps[static_cast<size_t>(to)]);
    } else if (verb == "remove" && i >= 0 && i < n) {
        c.steps.erase(c.steps.begin() + i);
    } else if (verb == "reset") {
        c.steps.clear();
    } else if (verb == "add" && a.size() > 1) {
        c.steps.push_back({i, atof(a[1].c_str()), true, true, paramName(i) + " = " + a[1]});
    }
}
void feelSave(int slot, const std::string& name)
{
    if (slot >= 0 && slot < 10) g.feel[slot] = {true, name};
}

void run(const std::string& s)
{
    const size_t semi = s.find(';');
    const std::string verb = s.substr(0, semi);
    const std::string rest = semi == std::string::npos ? std::string() : s.substr(semi + 1);
    const std::vector<std::string> a = fields(rest, 0);
    auto n = [&](size_t i) { return i < a.size() ? std::atoi(a[i].c_str()) : -1; };
    auto text = [&](size_t from) { return from < a.size() ? fields(rest, from + 1).back() : std::string(); };
    const bool mapped = !g.noPlugin;
    auto uc1 = [&](int idx) -> Ctl* { return (idx >= 0 && idx < kFaceCount) ? &g.uc1[idx] : nullptr; };
    auto uf8 = [&](int kind, int strip) -> Ctl* { return (kind >= 0 && kind < 5 && strip >= 0 && strip < 8) ? &g.uf8[kind][strip] : nullptr; };
    auto uf1 = [&](int pos, int sk) -> Ctl* { return pos >= 0 ? &(sk ? g.softKeys : g.vpots)[pos] : nullptr; };

    // ── the UC1 ──
    if (verb == "learn")            { g.uc1Learn = n(0); }
    else if (verb == "cancel")      { g.uc1Learn = -1; }
    else if (verb == "bind")        { if (Ctl* c = uc1(n(0)); c && mapped) { *c = bound(n(1)); g.unmapped = false; g.uc1Learn = -1; } }
    else if (verb == "unbind")      { if (n(0) >= 0) g.uc1.erase(n(0)); }
    else if (verb == "invert")      { if (Ctl* c = uc1(n(0))) c->inv = !c->inv; }
    else if (verb == "rename")      { if (Ctl* c = uc1(n(0))) c->label = text(2); }
    else if (verb == "field")       { if (Ctl* c = uc1(n(0))) setField(*c, n(2), a.size() > 3 ? atof(a[3].c_str()) : 0.0); }
    else if (verb == "curve")       { if (Ctl* c = uc1(n(0))) c->det.curve = curveOf(text(2)); }
    else if (verb == "feelsave")    { feelSave(n(2), text(3)); }
    else if (verb == "feelapply")   { if (Ctl* c = uc1(n(0))) c->det.sens = 1.25; }
    else if (verb == "feelclear")   { if (n(0) >= 0 && n(0) < 10) g.feel[n(0)] = {}; }
    else if (verb.rfind("push", 0) == 0) {
        if (Ctl* c = uc1(n(0))) pushEdit(*c, verb.substr(4), std::vector<std::string>(a.begin() + std::min<size_t>(2, a.size()), a.end()));
    }
    else if (verb == "csfav")       { g.favCs = n(0); }
    else if (verb == "bcfav")       { g.favBc = n(0); g.favBcLabel = "TownH"; }
    else if (verb == "setshort" && !a.empty()) {
        const std::string name = text(1);
        (a[0] == "b" ? g.shortBc : a[0] == "u" ? g.shortUf8 : a[0] == "1" ? g.shortUf1 : g.shortCs) = name;
    }
    else if (verb == "extfunc")     { if (n(0) >= 0 && n(0) < 10) { g.ext[n(0)].param = n(1); g.extLearn = -1; } }
    else if (verb == "extlearn")    { g.extLearn = n(0); }
    else if (verb == "extfuncname") { if (n(0) >= 0 && n(0) < 10) g.ext[n(0)].name = text(1); }
    else if (verb == "alapply") {
        // "c:<link>:<param>,…": the Channel Strip's slots by their link index.
        const std::string spec = text(1);
        for (size_t at = 0; at < spec.size();) {
            const size_t comma = spec.find(',', at);
            const std::string one = spec.substr(at, comma == std::string::npos ? std::string::npos : comma - at);
            int link = -1, param = -1;
            if (std::sscanf(one.c_str(), "c:%d:%d", &link, &param) == 2)
                for (const Face& c : kHudFace)
                    if (c.dom == 'c' && std::atoi(c.slot + 3) == link) g.uc1[c.idx] = bound(param);
            if (comma == std::string::npos) break;
            at = comma + 1;
        }
    }
    // ── the UF8 ──
    else if (verb == "uf8learn")    { g.uf8Learn = n(0) * 8 + n(1); }
    else if (verb == "uf8cancel")   { g.uf8Learn = -1; }
    else if (verb == "uf8bind")     { if (Ctl* c = uf8(n(0), n(1)); c && mapped) { *c = bound(n(2)); g.unmapped = false; g.uf8Learn = -1; } }
    else if (verb == "uf8unbind")   { if (Ctl* c = uf8(n(0), n(1))) *c = Ctl{}; }
    else if (verb == "uf8invert")   { if (Ctl* c = uf8(n(0), n(1))) c->inv = !c->inv; }
    else if (verb == "uf8fill")     { for (int s = n(1) + 1, p = 0; s < 8 && n(0) >= 0 && n(0) < 5; ++s, ++p) g.uf8[n(0)][s] = bound(g.uf8[n(0)][n(1) & 7].param + 1 + p); }
    else if (verb == "uf8vmode")    { if (Ctl* c = uf8(0, n(0))) c->det.mode = n(1); }
    else if (verb == "uf8field")    { if (Ctl* c = uf8(0, n(0))) setField(*c, n(1), a.size() > 2 ? atof(a[2].c_str()) : 0.0); }
    else if (verb == "uf8curve")    { if (Ctl* c = uf8(0, n(0))) c->det.curve = curveOf(text(1)); }
    else if (verb == "uf8feelsave") { feelSave(n(1), text(2)); }
    else if (verb == "uf8feelapply") { if (Ctl* c = uf8(0, n(0))) c->det.sens = 1.25; }
    else if (verb == "uf8bank")     { if (n(0) >= 0 && n(0) < 8) g.vpotBank = n(0); }
    else if (verb == "uf8bankname") { if (n(0) >= 0 && n(0) < 8) g.bankLabel[n(0)] = text(1); }
    else if (verb == "uf8bankcolour") { if (n(0) >= 0 && n(0) < 8 && a.size() > 1) g.bankColour[n(0)] = static_cast<int>(std::strtol(a[1].c_str(), nullptr, 16)); }
    else if (verb == "uf8stripcol") { if (n(0) >= 0 && n(0) < 8 && a.size() > 1) g.stripColour[n(0)] = static_cast<int>(std::strtol(a[1].c_str(), nullptr, 16)); }
    else if (verb == "uf8plugnames") { g.pluginNames = n(0) != 0; }
    else if (verb == "uf8stripcolfill") { for (int& c : g.stripColour) c = a.empty() ? 0 : static_cast<int>(std::strtol(a[0].c_str(), nullptr, 16)); }
    else if (verb.rfind("uf8push", 0) == 0) {
        if (Ctl* c = uf8(0, n(0))) pushEdit(*c, verb.substr(7), std::vector<std::string>(a.begin() + std::min<size_t>(1, a.size()), a.end()));
    }
    // ── the UF1 ──
    else if (verb == "uf1learn")    { g.uf1Learn = n(0) | (n(1) ? 0x100 : 0); }
    else if (verb == "uf1cancel")   { g.uf1Learn = -1; }
    else if (verb == "uf1bind")     { if (Ctl* c = uf1(n(0), n(1)); c && mapped && !g.uf1Factory) { *c = bound(n(2)); g.unmapped = false; g.uf1Learn = -1; } }
    else if (verb == "uf1unbind")   { if (n(0) >= 0 && !g.uf1Factory) (n(1) ? g.softKeys : g.vpots).erase(n(0)); }
    else if (verb == "uf1invert")   { if (Ctl* c = uf1(n(0), n(1))) c->inv = !c->inv; }
    else if (verb == "uf1rename")   { if (Ctl* c = uf1(n(0), n(1)); c && c->param >= 0) c->label = text(2); }
    else if (verb == "uf1field")    { if (Ctl* c = uf1(n(0), n(1))) setField(*c, n(2), a.size() > 3 ? atof(a[3].c_str()) : 0.0); }
    else if (verb == "uf1curve")    { if (Ctl* c = uf1(n(0), n(1))) c->det.curve = curveOf(text(2)); }
    else if (verb == "uf1feelsave") { feelSave(n(2), text(3)); }
    else if (verb == "uf1feelapply") { if (Ctl* c = uf1(n(0), n(1))) c->det.sens = 1.25; }
    else if (verb == "uf1ledcol")   { if (Ctl* c = uf1(n(0), 1); c && a.size() > 1) c->led = static_cast<int>(std::strtol(a[1].c_str(), nullptr, 16)); }
    else if (verb == "uf1special")  { if (Ctl* c = uf1(n(0), 1)) { c->special = n(1); c->label = n(1) ? "Strip Mode" : std::string(); } }
    else if (verb == "uf1eqgraph")  { g.uf1EqMode = n(0); }
    else if (verb == "uf1page")     { g.uf1Page = n(0); }
    else if (verb == "uf1fill") {
        if (n(0) == 3) { g.softKeys.clear(); g.vpots.clear(); }
        else for (int i = 0; i < 4; ++i) g.vpots[(n(0) == 0 ? 4 : 0) + i] = bound(8 + i);
    }
    else if (verb == "uf1touc1") {
        const Ctl* from = uf1(n(0), n(1));
        for (const Face& c : kHudFace)
            if (from && c.dom == 'c' && std::atoi(c.slot + 3) == n(2)) g.uc1[c.idx] = bound(from->param);
    }
    else if (verb.rfind("uf1push", 0) == 0) {
        if (Ctl* c = uf1(n(0), 1)) pushEdit(*c, verb.substr(7), std::vector<std::string>(a.begin() + std::min<size_t>(1, a.size()), a.end()));
    }
}

// Before every state and every message: another start if one is asked for, and
// the payloads as the tables stand (what a menu asked for in the last state is
// answered in this one, a tick later, as in REAPER).
void tick()
{
    const std::string preset = ext("hud_demo");
    if (!g.seeded || !preset.empty()) {
        seed(preset);
        if (!preset.empty()) put("hud_demo", "");
    }
    publish();
}

} // namespace

// The HUD is on. Off with ExtState rea_sixty / hud_demo_off = 1: the page a
// browser kept after the HUD was turned off (the pane test asks it for a click).
bool live() { return ext("hud_demo_off") != "1"; }

int session()
{
    tick();
    return 1;
}

void command(const std::string& cmd)
{
    tick();
    run(cmd);
    publish();
}

void close() {}

const Params& params(const std::string& domain)
{
    static Params list;
    list.has = !g.noPlugin;
    list.gen = 1;
    list.rows.clear();
    if (!list.has) return list;
    list.fxName = g.unmapped       ? "VST3: Pro-Q 4 (FabFilter)"
                : domain == "bc"  ? "VST3: bx_townhouse Buss Compressor (Plugin Alliance)"
                : domain == "uf8" ? "VST3: SSL Delta Control 16 (SSL)"
                                  : "VST3: bx_console SSL 4000 G (Plugin Alliance)";
    for (int p = 0; p < kParamCount; ++p) list.rows.push_back({p, kParamNames[p]});
    return list;
}

Lcd lcdFallback()
{
    Lcd l;
    l.has   = true;
    l.seg   = "--";
    l.line1 = "TRACK";
    l.line2 = "(no track)";
    return l;
}

std::string uc1Slot(int idx)
{
    return (idx >= 0 && idx < kFaceCount) ? kHudFace[idx].slot : "";
}

// ── The curve editor: FX Learn's rules in short, sent as the HUD's commands ──

namespace {

std::string curveHead(const CurveTarget& t)
{
    return t.device == 2 ? "uf1curve;" + std::to_string(t.a) + ";" + std::to_string(t.b) + ";"
         : t.device == 1 ? "uf8curve;" + std::to_string(t.a) + ";"
                         : "curve;" + std::to_string(t.a) + ";" + std::to_string(t.b) + ";";
}
void sendCurve(const CurveTarget& t, std::vector<std::pair<double, double>> pts)
{
    std::sort(pts.begin(), pts.end());
    std::string csv;
    char one[48];
    for (size_t i = 0; i < pts.size(); ++i) {
        snprintf(one, sizeof(one), "%s%.4f:%.4f", i ? "," : "", pts[i].first, pts[i].second);
        csv += one;
    }
    command(curveHead(t) + csv);
}
std::pair<double, double> pointAt(const Detail& d, double across, double up)
{
    across = std::min(0.99, std::max(0.01, across));
    up     = std::min(1.0, std::max(0.0, up));
    return {across, d.rmin + up * (d.rmax - d.rmin)};
}

} // namespace

fxlweb::Curve curveShape(const Detail& d)
{
    fxlweb::Curve out;
    out.valid       = true;
    out.sensitivity = d.sens;
    out.stepped     = d.stepped;
    const double span = d.rmax - d.rmin;
    auto norm = [&](double v) { return span > 1e-6 ? (v - d.rmin) / span : 0.5; };
    for (const auto& pt : d.curve) out.points.emplace_back(pt.first, norm(pt.second));
    out.endLow  = norm(d.rmin);
    out.endHigh = norm(d.rmax);
    return out;
}
void curveAddPoint(const CurveTarget& t, const Detail& d, double across, double up)
{
    auto pts = d.curve;
    pts.push_back(pointAt(d, across, up));
    sendCurve(t, pts);
}
void curveMovePoint(const CurveTarget& t, const Detail& d, int point, double across, double up)
{
    auto pts = d.curve;
    if (point < 0 || point >= static_cast<int>(pts.size())) return;
    pts[static_cast<size_t>(point)] = pointAt(d, across, up);
    sendCurve(t, pts);
}
void curveRemovePoint(const CurveTarget& t, const Detail& d, int point)
{
    auto pts = d.curve;
    if (point < 0 || point >= static_cast<int>(pts.size())) return;
    pts.erase(pts.begin() + point);
    sendCurve(t, pts);
}
void curvePreset(const CurveTarget& t, const Detail& d, int which)
{
    const double a = d.rmin, b = d.rmax;
    std::vector<std::pair<double, double>> pts;
    if (which == 1)      pts = {{0.25, a + (b - a) * 0.55}, {0.5, a + (b - a) * 0.80}, {0.75, a + (b - a) * 0.93}};
    else if (which == 2) pts = {{0.25, a + (b - a) * 0.07}, {0.5, a + (b - a) * 0.20}, {0.75, a + (b - a) * 0.45}};
    sendCurve(t, pts);
    if (which == 3) curveSetSensitivity(t, 1.0);
}
void curveSetSensitivity(const CurveTarget& t, double v)
{
    char cmd[96];
    if (t.device == 2)      snprintf(cmd, sizeof(cmd), "uf1field;%d;%d;3;%.6f", t.a, t.b, v);
    else if (t.device == 1) snprintf(cmd, sizeof(cmd), "uf8field;%d;3;%.6f", t.a, v);
    else                    snprintf(cmd, sizeof(cmd), "field;%d;%d;3;%.6f", t.a, t.b, v);
    command(cmd);
}

} // namespace uf8::hudweb
