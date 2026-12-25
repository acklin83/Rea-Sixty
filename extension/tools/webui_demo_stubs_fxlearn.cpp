// Stand-ins for the FX Learn pane's backend (src/webui/FxLearnBackend.h), for
// tools/webui_demo.cpp and the pane test: a small catalog in memory, so what
// the page sets comes back in the next state. In REAPER the same functions are
// SettingsScreen.cpp's.
//
// It starts on a Channel Strip map with a live instance, a parameter list and
// a GR reading. Another start, read once from ExtState rea_sixty / fxl_demo
// whenever it is set (webui_demo: `fxl_demo=welcome`; the pane test sets one
// after the other):
//   welcome   no map yet: the welcome view
//   nolive    a Bus Comp map without an instance, edited from its snapshot
//   cold      a UF8-only map with no instance and no snapshot
//   listen    a UC1 control waits for a parameter: the list's lit state line
//   uf8       the first map with the UF8 view ("Mockup:" on UF8)
//   uf1       the first map with the UF1 view
//   editor    the start again (any other name does the same): the UC1 view
// A dialog is opened by the model itself: ExtState rea_sixty / debug_fxl_dialog
// = new | delete | share | clash | gr | alsetup | alpreview | none.
// So is what the surface views open: ExtState rea_sixty / debug_fxl_surface
// = menu:<slot> | bar:<slot> | fillall | feelname:<slot> | curve:<slot> | unbind
// | listen:<slot> | none (Model_FxLearn_Surface.cpp). For a look:
//   webui_demo 60 mac fxlearn web_wip=1 debug_fxl_surface=menu:cs_26
//   webui_demo 60 mac fxlearn web_wip=1 fxl_demo=uf8 debug_fxl_surface=menu:vpot_3
//   webui_demo 60 mac fxlearn web_wip=1 fxl_demo=uf1 debug_fxl_surface=curve:vp_1
#include "webui/FxLearnBackend.h"
#include "webui/FxLearnBackend_Surface.h"

#include "reaper_plugin.h"
#include "reaper_plugin_functions.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <map>
#include <string>
#include <vector>

namespace uf8::fxlweb {

namespace {

// A step of a push / step cycle.
struct DemoStep {
    int    param = -1;
    double norm = 0;
    bool   on = true;
};
// A control of a surface view: what it is bound to and what its menu sets.
struct DemoCtl {
    int         param = -1;
    bool        inverted = false;
    std::string label;
    double      rangeMin = 0, rangeMax = 1, sens = 1, pushReset = 0.5;
    bool        bipolar = false;
    int         mode = 0;     // a UF8 V-Pot: 0 Value, 1 Toggle, 2 Step cycle
    int         colour = 0;   // 0xRRGGBB, 0 = none
    int         action = 0;   // a UF1 soft-key's fixed action
    std::vector<std::pair<double, double>> curve;
    std::vector<DemoStep> steps;
    std::vector<int>      stepColours;
};

struct DemoMap {
    std::string match, shortLabel;
    int         domain = 1;   // 1 CS, 2 BC, 0 none
    bool        uf8 = false, uf1 = false, isDefault = false;
    std::vector<std::string> params;      // the stored snapshot
    bool        snapshotTaken = false;
    std::vector<std::string> instances;   // labels, "" = none in the project
    // The surface views' controls by where they stand ("L0:cs_9", "F0:B0:vpot_3",
    // "P0:sk_2"; the stand-ins at the end of this file say how they are named).
    std::map<std::string, DemoCtl> ctl;
    std::map<int, int> offFace;           // a UC1 slot without a control on the face -> parameter
    std::string        extName[10];       // EXT FUNCS
    int                extParam[10] = {-1, -1, -1, -1, -1, -1, -1, -1, -1, -1};
    int                eqMode = 0;        // "EQ Graph on the UF1"
    bool               pluginNames = false;
    int         grParam = -1;
    double      grOffset = 0;
    bool        captured[6] = {};
    int         favSlot = -1;
};

const char* const kParams[] = {"Power", "Mute", "Setting", "In Gain", "Virtual Gain", "THD", "Phase", "Out Gain", "Monitoring",
                               "Console Channel", "Stereo Mode", "HPF On/Off", "HPF Frequency", "HPF x3", "LPF On/Off", "LPF Frequency",
                               "LPF /3", "FLT Position", "Dyn On/Off", "LC Ratio", "LC Threshold", "LC Release", "LC Attack", "LC Mix",
                               "LC Link", "LC Highpass", "LC 2nd Thresh Level", "GE Mode",
                               // A name as a plug-in hands it over in Latin-1: its degree sign is not UTF-8.
                               // (demo_utf8_names=1, for the manual's pictures: the name as UTF-8.)
                               "Phase 180\xB0", "MIDI CC 0|1"};
const char* demoParamName(const char* p)
{
    const char* utf8 = GetExtState ? GetExtState("rea_sixty", "demo_utf8_names") : nullptr;
    return utf8 && *utf8 == '1' && std::strcmp(p, "Phase 180\xB0") == 0 ? "Phase 180\xC2\xB0" : p;
}

std::vector<DemoMap> g_maps;
std::vector<std::vector<DemoMap>> g_undo, g_redo;
std::string g_editing;
int         g_mockup = 0;
std::string g_instanceKey;
std::string g_paramFilter;
// The control that listens, by the name its record has ("" = none), and the
// EXT FUNCS slot whose Learn waits (-1 = none).
std::string g_listenSlot;
int         g_extListen = -1;
bool        g_layers[3] = {true, true, true};
std::string g_note;
bool        g_noteOk = false;
std::chrono::steady_clock::time_point g_noteAt;

struct Fx { const char* vendor; const char* name; };
const Fx kInstalled[] = {
    {"FabFilter", "VST3: Pro-C 2 (FabFilter)"},       {"FabFilter", "VST3: Pro-Q 4 (FabFilter)"},
    {"FabFilter", "VST3: Pro-L 2 (FabFilter)"},       {"Other", "JS: Volume Adjustment"},
    {"Plugin Alliance", "VST3: bx_console SSL 4000 G (Plugin Alliance)"},
    {"Plugin Alliance", "VST3: bx_console SSL 9000 J (Plugin Alliance)"},
    {"SSL", "VST3: SSL Native Channel Strip 2 (SSL)"}, {"SSL", "VST3: SSL Native Bus Compressor 2 (SSL)"},
    {"Slate Digital", "VST3: FG-Dynamics (Slate Digital)"},
};
struct {
    std::string filter, match, shortLabel, error;
    int  mode = 1, picked = -1;
    bool uf8 = false;
} g_new;
std::string g_deleteMatch;
struct {
    std::string vendor, author, description, error, status;
    bool cc0 = false;
    int  color = 0;
} g_share;
Clash g_clash;
AutoLearnSetup   g_alSetup;
AutoLearnPreview g_al;

void startSurface();   // with the surface views' stand-ins, at the end of this file

// The catalog as a start names it. "" = the editor on the first map.
void start(const std::string& preset)
{
    g_maps.clear();
    g_undo.clear();
    g_redo.clear();
    g_editing.clear();
    g_instanceKey.clear();
    g_paramFilter.clear();
    g_note.clear();
    g_mockup = 0;
    g_listenSlot.clear();
    g_extListen = -1;
    if (preset == "welcome") return;

    DemoMap a;
    a.match = "bx_console SSL 4000 G";
    a.shortLabel = "bx_4K G";
    a.uf8 = true;
    a.uf1 = true;
    for (const char* p : kParams) a.params.push_back(demoParamName(p));
    a.snapshotTaken = true;
    a.instances = {"Track 1 'Vox Lead' / FX 2  'bx_console SSL 4000 G'", "Track 3 / FX 1  'bx_console SSL 4000 G'"};
    // UC1, Normal layer: a few controls bound, one with a travel and a curve of
    // its own, one inverted, a key with a push cycle; Option layer: one of its own.
    for (const auto& b : std::map<std::string, int>{{"cs_1", 7}, {"cs_7", 12}, {"cs_6", 15}, {"cs_22", 18}, {"cs_26", 19}, {"cs_27", 20}, {"cs_33", 27}})
        a.ctl["L0:" + b.first].param = b.second;
    a.ctl["L0:cs_26"].rangeMin = 0.2;
    a.ctl["L0:cs_26"].rangeMax = 0.8;
    a.ctl["L0:cs_26"].curve = {{0.5, 0.7}};
    a.ctl["L0:cs_27"].inverted = true;
    a.ctl["L0:cs_33"].steps = {{27, 0.0, true}, {27, 1.0, true}, {23, 0.5, true}};
    a.ctl["L1:cs_9"].param = 3;
    a.offFace = {{23, 23}};
    a.extName[0] = "Stereo";
    a.extParam[0] = 10;
    // UF8, fader bank 1: V-Pot bank 1 with three V-Pots, a fader, a CUT.
    a.ctl["F0:B0:vpot_1"].param = 3;
    a.ctl["F0:B0:vpot_2"].param = 4;
    a.ctl["F0:B0:vpot_2"].inverted = true;
    a.ctl["F0:B0:vpot_3"].param = 19;
    a.ctl["F0:B0:vpot_3"].mode = 2;
    a.ctl["F0:B0:vpot_3"].steps = {{19, 0.0, true}, {19, 0.5, false}};
    a.ctl["F0:fader_1"].param = 7;
    a.ctl["F0:cut_2"].param = 1;
    a.ctl["F0:cut_2"].colour = 0xFF0000;
    a.ctl["tsk_1"].label = "INPUT";
    a.ctl["tsk_2"].label = "COMP";
    a.ctl["tsk_2"].colour = 0x00FF00;
    a.ctl["F0:B0:bar_1"].colour = 0x0000FF;
    // UF1, page 1: two soft-keys (one with an LED colour), two V-Pots; page 2: one.
    a.ctl["P0:sk_1"].param = 0;
    a.ctl["P0:sk_2"].param = 1;
    a.ctl["P0:sk_2"].colour = 0xFF0000;
    a.ctl["P0:vp_1"].param = 3;
    a.ctl["P0:vp_2"].param = 7;
    a.ctl["P1:vp_1"].param = 9;
    a.captured[1] = true;
    DemoMap b;
    b.match = "Pro-C 2";
    b.shortLabel = "Pro-C 2";
    b.domain = 2;
    b.uf8 = true;
    b.isDefault = true;
    b.params = {"Bypass", "Threshold", "Ratio", "Attack", "Release", "Knee", "Range", "Mix", "Output Gain", "Gain Reduction"};
    b.ctl["L0:bc_1"].param = 1;
    b.ctl["L0:bc_5"].param = 2;
    b.ctl["F0:B0:vpot_3"].param = 7;
    b.grParam = 9;
    DemoMap c;
    c.match = "Delta Control 16";
    c.shortLabel = "Delta16";
    c.domain = 0;
    c.uf8 = true;
    g_maps = {a, b, c};
    g_editing = preset == "nolive" ? b.match : preset == "cold" ? c.match : a.match;
    if (preset == "listen") g_listenSlot = "L0:cs_9";
    if (preset == "uf8") g_mockup = 1;
    if (preset == "uf1") g_mockup = 2;
    startSurface();
}

// The first use, and a start named since (read once: the name is emptied).
void once()
{
    static bool started = false;
    const char* v = GetExtState ? GetExtState("rea_sixty", "fxl_demo") : "";
    const std::string preset = v ? v : "";
    if (started && preset.empty()) return;
    started = true;
    if (!preset.empty() && SetExtState) SetExtState("rea_sixty", "fxl_demo", "", false);
    start(preset);
}

// A UC1 control's name, and the control a name stands for ("" = none on the
// face): with the surface views' stand-ins.
std::string slotName(const std::string& slot);
std::string slotForName(const std::string& name);

DemoMap* editing()
{
    once();
    for (DemoMap& m : g_maps)
        if (m.match == g_editing) return &m;
    if (g_maps.empty()) return nullptr;
    g_editing = g_maps.front().match;
    return &g_maps.front();
}

// Before a change of the catalog: what Undo goes back to.
void mark()
{
    g_undo.push_back(g_maps);
    g_redo.clear();
}

void say(const std::string& text, bool ok)
{
    g_note = text;
    g_noteOk = ok;
    g_noteAt = std::chrono::steady_clock::now();
}

const char* modeLabel(const DemoMap& m)
{
    if (m.domain == 1) return m.uf8 ? "CS+UF8" : "CS";
    if (m.domain == 2) return m.uf8 ? "BC+UF8" : "BC";
    return m.uf8 ? "UF8" : "\xE2\x80\x94";
}

int modeOf(const DemoMap& m) { return m.domain == 1 ? 1 : m.domain == 2 ? 2 : (!m.uf8 && m.uf1) ? 4 : 3; }

bool has(const std::string& hay, const std::string& needle)
{
    auto lower = [](std::string s) {
        std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return s;
    };
    return lower(hay).find(lower(needle)) != std::string::npos;
}

std::string paramLine(int p, const std::string& name)
{
    char line[200];
    snprintf(line, sizeof(line), "[%4d] %s", p, name.c_str());
    return line;
}

bool isMidi(const std::string& name) { return name.rfind("MIDI ", 0) == 0; }

// What the plug-in reports right now, 0 where there is nothing to read.
double reading(const DemoMap& m) { return m.instances.empty() ? -1.0 : 4.2; }

// A typed text as a field of `bytes` takes it: cut between two characters.
std::string cut(const std::string& s, int bytes)
{
    size_t n = static_cast<size_t>(bytes);
    if (s.size() <= n) return s;
    while (n > 0 && (static_cast<unsigned char>(s[n]) & 0xC0) == 0x80) --n;
    return s.substr(0, n);
}

} // namespace

void shownTick()
{
    once();
    if (!g_note.empty() && std::chrono::steady_clock::now() - g_noteAt > std::chrono::seconds(5)) g_note.clear();
}

Shown shown()
{
    Shown v;
    v.layerOption = g_layers[0];
    v.layerControl = g_layers[1];
    v.layerCtrlOpt = g_layers[2];
    v.canUndo = !g_undo.empty();
    v.canRedo = !g_redo.empty();
    v.note = g_note;
    v.noteOk = g_noteOk;
    const DemoMap* m = editing();
    if (!m) {
        v.welcome = true;
        return v;
    }
    // The surface is on a plug-in that has no map, while the first map is edited.
    if (m == &g_maps.front() && g_maps.size() > 2) v.unmappedFx = "ReaComp";
    v.match = m->match;
    v.isDefault = m->isDefault;
    v.shortLabel = m->shortLabel;
    v.pickerPreview = "  " + m->match + "  [" + modeLabel(*m) + "]";
    v.mode = modeOf(*m);
    v.uf8Layer = m->uf8;
    v.uf1Layer = m->uf1;
    v.hasUc1 = m->domain != 0;
    v.hasUf8 = m->uf8;
    v.hasUf1 = m->uf1;
    const bool have[3] = {v.hasUc1, v.hasUf8, v.hasUf1};
    if (!have[g_mockup]) g_mockup = v.hasUc1 ? 0 : v.hasUf8 ? 1 : v.hasUf1 ? 2 : 0;
    v.mockup = g_mockup;
    v.live = !m->instances.empty();
    v.snapshotTaken = m->snapshotTaken;
    v.snapshotParams = static_cast<int>(m->params.size());
    v.grSet = m->grParam >= 0;
    for (size_t i = 0; i < m->instances.size(); ++i) v.instances.push_back({std::to_string(i), m->instances[i]});
    if (static_cast<size_t>(std::atoi(g_instanceKey.c_str())) >= m->instances.size()) g_instanceKey.clear();
    v.instanceKey = g_instanceKey;
    if (v.live) v.instancePreview = m->instances[g_instanceKey.empty() ? 0 : static_cast<size_t>(std::atoi(g_instanceKey.c_str()))];
    v.insertTarget = "first track";
    return v;
}

void setLayerOption(bool on) { g_layers[0] = on; }
void setLayerControl(bool on) { g_layers[1] = on; }
void setLayerCtrlOpt(bool on) { g_layers[2] = on; }

void undo()
{
    if (g_undo.empty()) return;
    g_redo.push_back(g_maps);
    g_maps = g_undo.back();
    g_undo.pop_back();
}
void redo()
{
    if (g_redo.empty()) return;
    g_undo.push_back(g_maps);
    g_maps = g_redo.back();
    g_redo.pop_back();
}

void exportCatalog() { say("Exported to /Users/demo/user_plugins.json", true); }
void importCatalog() { say("Import failed: no file chosen in the demo", false); }
bool importSharedMap()
{
    once();
    // The demo's file holds a map for the plug-in the editor is on: a clash.
    // Without a map yet it simply goes in.
    if (const DemoMap* m = editing()) {
        g_clash = {m->match, "Dana", "Vocal chain, the comp on the UC1."};
        return true;
    }
    mark();
    DemoMap m;
    m.match = "Imported Map";
    m.shortLabel = "Imported";
    g_maps.push_back(m);
    g_editing = m.match;
    return false;
}

void mapActivePlugin()
{
    mark();
    DemoMap m;
    m.match = "ReaComp";
    m.shortLabel = "ReaComp";
    m.instances = {"Track 2 'Bass' / FX 1  'ReaComp'"};
    // With a live instance the first snapshot is taken at once.
    m.params = {"Thresh", "Ratio", "Attack", "Release", "Pre-comp", "Knee", "Wet", "Dry", "Auto Release On/Off"};
    m.snapshotTaken = true;
    g_maps.push_back(m);
    g_editing = m.match;
}
void toggleDefault()
{
    if (DemoMap* m = editing()) {
        mark();
        m = editing();
        m->isDefault = !m->isDefault;
    }
}
void setShortLabel(const std::string& text)
{
    if (DemoMap* m = editing()) m->shortLabel = cut(text, kShortMaxBytes);
}

MapPicker mapPicker(const std::string& filter)
{
    once();
    MapPicker p;
    p.filtering = !filter.empty();
    std::map<std::string, std::vector<const DemoMap*>> byDev;
    for (const DemoMap& m : g_maps) {
        const std::string dev = m.match == "Pro-C 2" ? "FabFilter" : m.match == "Delta Control 16" ? "SSL" : "Other";
        if (p.filtering && !has(m.match + " " + m.shortLabel + " " + dev, filter)) continue;
        byDev[dev].push_back(&m);
    }
    for (const auto& kv : byDev) {
        MapGroup g;
        g.developer = kv.first;
        for (const DemoMap* m : kv.second) {
            g.maps.push_back({m->match + "  [" + modeLabel(*m) + "]", static_cast<int>(p.matches.size()), m->match == g_editing});
            p.matches.push_back(m->match);
        }
        p.groups.push_back(g);
    }
    if (p.groups.empty()) p.emptyText = p.filtering ? "(no maps match the filter)" : "(no user maps yet)";
    return p;
}
void pickMap(const std::string& match)
{
    for (const DemoMap& m : g_maps)
        if (m.match == match) g_editing = match;
}

void setMode(int mode)
{
    DemoMap* m = editing();
    if (!m || mode == modeOf(*m)) return;
    mark();
    m = editing();
    m->domain = mode == 1 ? 1 : mode == 2 ? 2 : 0;
    if (mode == 4) {
        m->uf8 = false;
        m->uf1 = true;
    } else if (m->domain == 0) {
        m->uf8 = true;
    }
}
void setUf8Layer(bool on)
{
    if (DemoMap* m = editing()) m->uf8 = on;
}
void setUf1Layer(bool on)
{
    if (DemoMap* m = editing()) m->uf1 = on;
}

Favourite favourite()
{
    Favourite f;
    const DemoMap* m = editing();
    if (!m || m->domain == 0) return f;
    f.kind = m->domain;
    f.label = m->domain == 1 ? "CS Favourite:" : "BC Favourite:";
    f.slot = m->favSlot;
    f.preview = f.slot < 0 ? "None" : std::to_string(f.slot + 1);
    for (int i = 0; i < 8; ++i) {
        std::string name = "(empty)";
        for (const DemoMap& o : g_maps)
            if (o.domain == m->domain && o.favSlot == i) name = o.shortLabel;
        if (i == 0 && name == "(empty)" && m->domain == 1) name = "CS 2";
        f.options.push_back(std::to_string(i + 1) + "  \xE2\x80\x94  " + name);
    }
    return f;
}
void setFavourite(int slot)
{
    DemoMap* m = editing();
    if (!m) return;
    // One plug-in, one slot: a slot in use goes to this map.
    for (DemoMap& o : g_maps)
        if (o.domain == m->domain && o.favSlot == slot) o.favSlot = -1;
    m->favSlot = slot;
}

void setMockup(int surface) { g_mockup = surface; }

void snapshotParams()
{
    if (DemoMap* m = editing()) m->snapshotTaken = true;
}
void insertInstance()
{
    if (DemoMap* m = editing()) {
        m->instances = {"Track 1 'Vox Lead' / FX 1  '" + m->match + "'"};
        if (m->params.empty())
            for (const char* p : kParams) m->params.push_back(demoParamName(p));
        m->snapshotTaken = true;
    }
}
void pickInstance(const std::string& key) { g_instanceKey = key; }

GrMeter grMeter()
{
    GrMeter g;
    const DemoMap* m = editing();
    if (!m) return g;
    g.param = m->grParam;
    g.offsetDb = m->grOffset;
    g.preview = m->grParam < 0 ? "Host standard (GainReduction_dB)"
                               : "[" + std::to_string(m->grParam) + "] " + m->params[static_cast<size_t>(m->grParam)];
    if (m->grParam >= 0 && !m->instances.empty()) g.live = "raw -4.20  \xE2\x86\x92  |abs| 4.20 dB";
    return g;
}
std::vector<Choice> grParamChoices()
{
    std::vector<Choice> out;
    const DemoMap* m = editing();
    if (!m) return out;
    for (int p = 0; p < static_cast<int>(m->params.size()); ++p)
        if (!isMidi(m->params[static_cast<size_t>(p)])) out.push_back({paramLine(p, m->params[static_cast<size_t>(p)]), p, p == m->grParam});
    return out;
}
void setGrParam(int param)
{
    DemoMap* m = editing();
    if (m && param < static_cast<int>(m->params.size())) m->grParam = param < 0 ? -1 : param;
}
void setGrOffset(double db)
{
    if (DemoMap* m = editing()) m->grOffset = db;
}

GrCal grCal()
{
    GrCal c;
    const DemoMap* m = editing();
    if (!m) return c;
    c.busComp = m->domain == 2;
    static const double kLeds[] = {3, 6, 10, 14, 20}, kVu[] = {0, 4, 8, 12, 16, 20};
    const double* bp = c.busComp ? kVu : kLeds;
    const int     n  = c.busComp ? 6 : 5;
    const double  now = reading(*m);
    c.reading = now >= 0;
    for (int i = 0; i < n; ++i) {
        GrCalColumn col;
        char buf[240];
        snprintf(buf, sizeof(buf), "%g dB", bp[i]);
        col.head = buf;
        col.captured = m->captured[i];
        snprintf(buf, sizeof(buf), "at %.2f", col.captured ? bp[i] * 0.7 : bp[i]);
        col.at = buf;
        snprintf(buf, sizeof(buf), "Press while the plug-in's own meter shows %g dB.\nIt is reporting %.2f dB right now.", bp[i], now);
        col.setTip = buf;
        c.columns.push_back(col);
    }
    if (c.reading) {
        c.live = "Live:  plug-in -4.20  -> |abs| 4.20  ->  map cal 4.20  ->  on-device 4.20 dB";
        c.liveIsReading = true;
    } else {
        c.live = "Live: insert a matching plug-in to see the reading.";
    }
    return c;
}
void grCalSet(int column)
{
    DemoMap* m = editing();
    if (m && column >= 0 && column < 6 && reading(*m) >= 0) m->captured[column] = true;
}
void grCalForget(int column)
{
    DemoMap* m = editing();
    if (m && column >= 0 && column < 6) m->captured[column] = false;
}
void grCalReset()
{
    if (DemoMap* m = editing())
        for (bool& c : m->captured) c = false;
}

namespace {
// What the control that listens is called in the list's state line.
std::string listenName()
{
    const size_t colon = g_listenSlot.rfind(':');
    const std::string slot = colon == std::string::npos ? g_listenSlot : g_listenSlot.substr(colon + 1);
    if (g_mockup == 0) return slotName(slot);
    return "UF8 " + slot;
}
// Where a parameter is bound on the surface shown: "HF Gain", "V-Pot 1.1.3",
// "UF1 Soft-key p1.3"; " (+)" after the first where there are more.
std::map<int, std::string> boundWhere(const DemoMap& m)
{
    std::map<int, std::string> out;
    for (const auto& kv : m.ctl) {
        const std::string& key = kv.first;
        if (kv.second.param < 0) continue;
        const std::string slot = key.substr(key.rfind(':') + 1);
        const int n = std::atoi(slot.c_str() + slot.rfind('_') + 1);
        std::string where;
        if (g_mockup == 2) {
            if (key[0] != 'P') continue;
            where = std::string("UF1 ") + (slot[0] == 's' ? "Soft-key" : "V-Pot") + " p" + std::to_string(std::atoi(key.c_str() + 1) + 1) + "." + std::to_string(n);
        } else if (key.compare(0, 3, "L0:") == 0) {
            where = slotName(slot);
        } else if (key[0] == 'F' && slot.compare(0, 5, "vpot_") == 0) {
            where = "V-Pot " + std::to_string(key[1] - '0' + 1) + "." + std::to_string(std::atoi(key.c_str() + 4) + 1) + "." + std::to_string(n);
        } else if (key[0] == 'F' && slot.compare(0, 4, "bar_") != 0) {
            where = std::string(slot[0] == 'f' ? "Fader " : slot[1] == 'o' ? "Solo " : slot[0] == 'c' ? "Cut " : "Sel ") + std::to_string(key[1] - '0' + 1) + "."
                  + std::to_string(n);
        } else {
            continue;
        }
        const auto it = out.find(kv.second.param);
        if (it == out.end())                               out[kv.second.param] = where;
        else if (it->second.find('+') == std::string::npos) it->second += " (+)";
    }
    return out;
}
} // namespace

ParamList paramList()
{
    ParamList l;
    const DemoMap* m = editing();
    if (!m) return l;
    l.hasSource = !m->instances.empty() || !m->params.empty();
    l.fromSnapshot = m->instances.empty();
    l.filter = g_paramFilter;
    // Lit while a UC1 or UF8 control listens, not for a UF1 cell or an EXT FUNCS slot.
    l.listening = !g_listenSlot.empty() && g_mockup != 2;
    l.hint = l.listening ? "Listening for: " + listenName() + "\n  - click a parameter below, OR\n  - wiggle the control in the plug-in window"
                         : "Drag a param onto a slot, or click a slot to start listening.";
    const std::map<int, std::string> bound = boundWhere(*m);
    for (int p = 0; p < static_cast<int>(m->params.size()); ++p) {
        const std::string& name = m->params[static_cast<size_t>(p)];
        if (isMidi(name) || (!g_paramFilter.empty() && !has(name, g_paramFilter))) continue;
        ParamRow r;
        r.param = p;
        r.label = "  " + paramLine(p, name);
        const auto it = bound.find(p);
        if (it != bound.end()) r.where = "-> " + it->second;
        r.dragText = "param " + std::to_string(p) + "  " + name;
        l.rows.push_back(r);
    }
    return l;
}
void setParamFilter(const std::string& text) { g_paramFilter = cut(text, 63); }
void clickParam(int param)
{
    DemoMap* m = editing();
    if (!m || g_listenSlot.empty() || g_mockup == 2 || boundWhere(*m).count(param) || param < 0 || param >= static_cast<int>(m->params.size())) return;
    mark();
    editing()->ctl[g_listenSlot].param = param;
    g_listenSlot.clear();
}

void newMapOpen() { g_new = {}; }
NewMap newMap()
{
    NewMap n;
    n.installed = static_cast<int>(sizeof(kInstalled) / sizeof(kInstalled[0]));
    n.filter = g_new.filter;
    n.filtering = !g_new.filter.empty();
    for (int i = 0; i < n.installed; ++i) {
        if (n.filtering && !has(kInstalled[i].name, g_new.filter)) continue;
        if (n.vendors.empty() || n.vendors.back().name != kInstalled[i].vendor) n.vendors.push_back({kInstalled[i].vendor, {}});
        n.vendors.back().plugins.push_back({i, kInstalled[i].name, i == g_new.picked});
    }
    n.match = g_new.match;
    n.shortLabel = g_new.shortLabel;
    n.mode = g_new.mode;
    n.uf8Layer = g_new.uf8;
    n.error = g_new.error;
    for (const DemoMap& m : g_maps)
        if (!g_new.match.empty() && !m.instances.empty() && has(m.match, g_new.match)) n.pluginInProject = true;
    return n;
}
void newMapReload() { g_new.picked = -1; }
void newMapSetFilter(const std::string& text) { g_new.filter = cut(text, 63); }
void newMapPick(int index)
{
    if (index < 0 || index >= static_cast<int>(sizeof(kInstalled) / sizeof(kInstalled[0]))) return;
    g_new.picked = index;
    // The name without "VST3: " and the vendor in brackets.
    std::string m = kInstalled[index].name;
    const size_t colon = m.find(": ");
    if (colon != std::string::npos) m = m.substr(colon + 2);
    const size_t paren = m.rfind(" (");
    if (paren != std::string::npos) m = m.substr(0, paren);
    g_new.match = m;
    g_new.shortLabel = cut(m, kShortMaxBytes);
}
void newMapSetMatch(const std::string& text) { g_new.match = cut(text, kMatchMaxBytes); }
void newMapSetShort(const std::string& text) { g_new.shortLabel = cut(text, kShortMaxBytes); }
void newMapSetMode(int mode)
{
    g_new.mode = mode;
    if (mode == 3) g_new.uf8 = true;
}
void newMapSetUf8Layer(bool on) { g_new.uf8 = on; }
int  newMapCreate(bool alsoAutoLearn)
{
    once();
    g_new.error.clear();
    if (g_new.match.empty()) {
        g_new.error = "Match string is required.";
        return 0;
    }
    if (g_new.shortLabel.empty()) {
        g_new.error = "Display label is required (1..7 ASCII chars).";
        return 0;
    }
    for (const DemoMap& m : g_maps)
        if (m.match == g_new.match) {
            g_new.error = "A user map with that match already exists.";
            return 0;
        }
    mark();
    DemoMap m;
    m.match = g_new.match;
    m.shortLabel = g_new.shortLabel;
    m.domain = g_new.mode == 1 ? 1 : g_new.mode == 2 ? 2 : 0;
    m.uf8 = g_new.mode == 3 || g_new.uf8;
    if (alsoAutoLearn) {
        m.instances = {"Track 1 'Vox Lead' / FX 1  '" + m.match + "'"};
        for (const char* p : kParams) m.params.push_back(demoParamName(p));
        m.snapshotTaken = true;
    }
    g_maps.push_back(m);
    g_editing = m.match;
    if (!alsoAutoLearn) return 1;
    g_alSetup = {g_new.mode, m.uf8, false};
    autoLearnRun();
    return 2;
}

void        deleteAsk() { g_deleteMatch = g_editing; }
std::string deleteMatch() { return g_deleteMatch; }
void        deleteConfirm()
{
    mark();
    g_maps.erase(std::remove_if(g_maps.begin(), g_maps.end(), [](const DemoMap& m) { return m.match == g_deleteMatch; }), g_maps.end());
    g_deleteMatch.clear();
}
void deleteCancel() { g_deleteMatch.clear(); }

void shareOpen()
{
    g_share = {};
    g_share.vendor = "Plugin Alliance";
    g_share.author = "Frank";
}
Share share()
{
    Share s;
    const DemoMap* m = editing();
    if (!m) {
        s.none = true;
        return s;
    }
    s.line = m->match + "   [" + (m->domain ? std::string(m->uf8 ? "uc1+uf8" : m->uf1 ? "uc1+uf1" : "uc1") : std::string("uf8")) + "]";
    s.vendor = g_share.vendor;
    s.author = g_share.author;
    s.description = g_share.description;
    s.cc0 = g_share.cc0;
    s.error = g_share.error;
    s.status = g_share.status;
    s.statusColor = g_share.color;
    return s;
}
void shareSetVendor(const std::string& text) { g_share.vendor = cut(text, kShareFieldMaxBytes); }
void shareSetAuthor(const std::string& text) { g_share.author = cut(text, kShareFieldMaxBytes); }
void shareSetDescription(const std::string& text) { g_share.description = cut(text, kShareDescMaxBytes); }
void shareSetCc0(bool on) { g_share.cc0 = on; }
namespace {
bool shareReady()
{
    if (!g_share.cc0) g_share.error = "Tick the licence box \xE2\x80\x94 a mapping cannot be passed on without one.";
    else if (g_share.author.empty()) g_share.error = "Enter a name so the mapping is attributed.";
    else g_share.error.clear();
    return g_share.error.empty();
}
} // namespace
bool shareSaveFile()
{
    if (!shareReady()) return false;
    say("Shared to /Users/demo/" + g_editing + ".rea60map", false);
    return true;
}
void sharePublish()
{
    if (!shareReady()) return;
    g_share.status = "Published to the exchange.";
    g_share.color = 0x44AA44FF;
}
void shareCancel()
{
    g_share.error.clear();
    g_share.status.clear();
}

Clash clash() { return g_clash; }
void  clashReplace()
{
    mark();
    g_clash = {};
}
void clashKeep() { g_clash = {}; }

void autoLearnOpen()
{
    const DemoMap* m = editing();
    if (!m) return;
    g_alSetup.primary = m->domain == 1 ? 1 : m->domain == 2 ? 2 : 3;
    g_alSetup.vpotBanks = m->uf8;
    g_alSetup.paramFaders = false;
}
AutoLearnSetup autoLearnSetup() { return g_alSetup; }
void           autoLearnSetPrimary(int primary) { g_alSetup.primary = primary; }
void           autoLearnSetVpotBanks(bool on) { g_alSetup.vpotBanks = on; }
void           autoLearnSetParamFaders(bool on) { g_alSetup.paramFaders = on; }

namespace {
AutoLearnRow alRow(const char* name, int param, const char* paramName, int percent)
{
    AutoLearnRow r;
    r.name = name;
    r.param = param;
    r.paramText = param < 0 ? "(unmapped)" : paramName;
    r.accepted = param >= 0;
    r.conf = percent < 0 ? "User" : std::to_string(percent) + "%";
    r.confLevel = percent < 0 ? 0 : percent >= 90 ? 1 : percent >= 70 ? 2 : 3;
    return r;
}
// Which rows share a parameter with another accepted row, and how many
// parameters that is.
void alConflicts()
{
    std::map<int, int> hits;
    for (const AutoLearnRow& r : g_al.rows[kAlSlots])
        if (r.accepted && r.param >= 0) ++hits[r.param];
    g_al.conflicts = 0;
    for (const auto& h : hits)
        if (h.second > 1) ++g_al.conflicts;
    for (AutoLearnRow& r : g_al.rows[kAlSlots]) r.conflict = r.accepted && r.param >= 0 && hits[r.param] > 1;
}
AutoLearnRow* alAt(int table, int row)
{
    if (table < 0 || table > 2 || row < 0 || row >= static_cast<int>(g_al.rows[table].size())) return nullptr;
    return &g_al.rows[table][static_cast<size_t>(row)];
}
} // namespace

void autoLearnRun()
{
    g_al = {};
    g_al.domain = g_alSetup.primary == 1 ? "Channel Strip" : g_alSetup.primary == 2 ? "Bus Comp" : "UF8-only";
    if (g_alSetup.primary != 3) {
        g_al.rows[kAlSlots] = {alRow("Bypass", 0, "Power", 72),          alRow("Fader Level", 7, "Out Gain", 95),
                               alRow("Input Trim", 3, "In Gain", 91),    alRow("LPF", 15, "LPF Frequency", 88),
                               alRow("HPF", 12, "HPF Frequency", 88),    alRow("HF Gain", -1, "", -1),
                               alRow("Comp Ratio", 19, "LC Ratio", 64),  alRow("Comp Thr", 19, "LC Ratio", -1)};
    }
    if (g_alSetup.paramFaders)
        g_al.rows[kAlStrips] = {alRow("Bank 1 - Fader 1", 3, "In Gain", 80), alRow("Bank 1 - Mute 1", 1, "Mute", 93)};
    if (g_alSetup.vpotBanks)
        g_al.rows[kAlVpots] = {alRow("Bank 1 - V-Pot 1", 5, "THD", 70), alRow("FB B \xC2\xB7 Bank 2 - V-Pot 3", 23, "LC Mix", 55)};
    alConflicts();
}
AutoLearnPreview autoLearnPreview() { return g_al; }
std::vector<Choice> autoLearnParamChoices(const std::string& filter)
{
    std::vector<Choice> out;
    const DemoMap* m = editing();
    if (!m) return out;
    for (int p = 0; p < static_cast<int>(m->params.size()); ++p) {
        const std::string& name = m->params[static_cast<size_t>(p)];
        if (isMidi(name) || (!filter.empty() && !has(name, filter))) continue;
        out.push_back({paramLine(p, name), p, false});
    }
    return out;
}
void autoLearnSetAccepted(int table, int row, bool on)
{
    if (AutoLearnRow* r = alAt(table, row)) r->accepted = on;
    alConflicts();
}
void autoLearnSetLabel(int row, const std::string& text)
{
    if (AutoLearnRow* r = alAt(kAlSlots, row)) r->label = cut(text, kSlotLabelMaxBytes);
}
void autoLearnSetParam(int table, int row, int param)
{
    AutoLearnRow* r = alAt(table, row);
    const DemoMap* m = editing();
    if (!r || !m || param >= static_cast<int>(m->params.size())) return;
    r->param = param < 0 ? -1 : param;
    r->paramText = param < 0 ? "(unmapped)" : m->params[static_cast<size_t>(param)];
    r->accepted = param >= 0;
    r->conf = "User";
    r->confLevel = 0;
    alConflicts();
}
void autoLearnToggleLearn(int table, int row)
{
    AutoLearnRow* r = alAt(table, row);
    if (!r) return;
    const bool was = r->listening;
    for (auto& rows : g_al.rows)
        for (AutoLearnRow& o : rows) o.listening = false;
    r->listening = !was;
}
void autoLearnAcceptAll(bool on)
{
    for (auto& rows : g_al.rows)
        for (AutoLearnRow& r : rows) r.accepted = on;
    alConflicts();
}
void autoLearnApply()
{
    DemoMap* m = editing();
    if (!m) return;
    mark();
    m = editing();
    for (const AutoLearnRow& r : g_al.rows[kAlSlots])
        if (r.accepted && r.param >= 0 && !slotForName(r.name).empty()) m->ctl["L0:" + slotForName(r.name)].param = r.param;
    for (const AutoLearnRow& r : g_al.rows[kAlVpots])
        if (r.accepted) m->uf8 = true;
    g_al = {};
}
void autoLearnCancel() { g_al = {}; }

// ---- the surface views (webui/FxLearnBackend_Surface.h) ---------------------------
// A control's binding and what its menu sets live in the demo map under a name
// that carries where the view stands (DemoMap::ctl): "L<layer>:cs_9" for the
// UC1, "F<fader bank>:B<V-Pot bank>:vpot_3" / "F<fader bank>:fader_3" / "tsk_3"
// for the UF8, "P<page>:sk_2" for the UF1. So a layer, a bank and a page each
// show their own, and Undo takes them back with the map.
namespace {

struct Face {
    const char* slot;
    const char* name;
    bool        knob;
};
const Face kCsFace[] = {
    {"cs_6", "LPF", true},        {"cs_7", "HPF", true},         {"cs_8", "HF Type", false},     {"cs_9", "HF Gain", true},
    {"cs_10", "HF Freq", true},   {"cs_11", "HMF Gain", true},   {"cs_12", "HMF Freq", true},    {"cs_13", "HMF Q", true},
    {"cs_14", "EQ Type", false},  {"cs_15", "EQ In", false},     {"cs_16", "LMF Gain", true},    {"cs_17", "LMF Freq", true},
    {"cs_18", "LMF Q", true},     {"cs_19", "LF Freq", true},    {"cs_20", "LF Gain", true},     {"cs_21", "LF Type", false},
    {"cs_4", "Input Trim", true}, {"cs_1", "Fader Level", true}, {"cs_24", "Comp F.Atk", false}, {"cs_25", "Comp Peak", false},
    {"cs_26", "Comp Ratio", true}, {"cs_27", "Comp Thr", true},  {"cs_28", "Comp Rel", true},    {"cs_22", "Dynamics In", false},
    {"cs_29", "Gate Range", true}, {"cs_30", "Gate Thr", true},  {"cs_31", "Gate Rel", true},    {"cs_32", "Gate Hold", true},
    {"cs_33", "Gate/Exp", false}, {"cs_34", "Gate F.Atk", false}, {"cs_5", "Polarity", false},   {"cs_36", "S/C Listen", false},
    {"cs_0", "Bypass", false},
};
const Face kBcFace[] = {
    {"bc_1", "Threshold", true}, {"bc_2", "Makeup", true}, {"bc_3", "Attack", true},  {"bc_4", "Release", true},
    {"bc_5", "Ratio", true},     {"bc_0", "Bypass", false}, {"bc_6", "S/C HPF", true}, {"bc_7", "Mix", true},
};
const int kLedPalette[] = {0xFF0000, 0xFF8000, 0xFFFF00, 0x00FF00, 0x00FFFF, 0x0000FF, 0x8000FF, 0xFF00FF, 0xFF0080, 0xFFFFFF};
const char* const kLayerNames[] = {"Normal", "Option", "Control", "Ctrl+Opt"};
const char* const kUf1Actions[] = {"Plug-in parameter", "SSL Strip Mode", "SSL Strip Mode + GUI", "HQ Mode", "A/B compare"};

int         g_layer = 0, g_faderBank = 0, g_vpotBank = 0, g_page = 0;
bool        g_busy = false;
std::string g_grabKey, g_grabSlot;
bool        g_eqGlobal = true;
bool        g_trackPolarity = true;
std::string g_stepFilter;
int         g_stepParam = -1;
std::string g_stepFor;
struct {
    bool        used = false;
    std::string name;
    DemoCtl     feel;
} g_feel[10];
std::string g_feelName;
int         g_feelPending = -1;
DemoCtl     g_feelPendingCtl;
std::string g_curveKey;

bool starts(const std::string& s, const char* prefix) { return s.rfind(prefix, 0) == 0; }
// "vpot_3": 3, 0 = no number.
int numberOf(const std::string& slot)
{
    const size_t us = slot.rfind('_');
    return us == std::string::npos ? 0 : std::atoi(slot.c_str() + us + 1);
}
const Face* faceOf(const DemoMap& m, const std::string& slot)
{
    if (m.domain == 1)
        for (const Face& f : kCsFace)
            if (slot == f.slot) return &f;
    if (m.domain == 2)
        for (const Face& f : kBcFace)
            if (slot == f.slot) return &f;
    return nullptr;
}
// The slot is a control of the surface shown.
bool onSurface(const DemoMap& m, const std::string& slot)
{
    if (g_mockup == 0) return faceOf(m, slot) != nullptr;
    const int n = numberOf(slot);
    if (g_mockup == 1) {
        if (slot == "bank_left" || slot == "bank_right") return true;
        for (const char* p : {"tsk_", "bar_", "vpot_", "solo_", "cut_", "sel_", "fader_"})
            if (starts(slot, p)) return n >= 1 && n <= 8;
        return false;
    }
    return (starts(slot, "sk_") || starts(slot, "vp_")) && n >= 1 && n <= 4;
}
std::string keyOf(const std::string& slot)
{
    if (g_mockup == 0) return "L" + std::to_string(g_layer) + ":" + slot;
    if (g_mockup == 1) {
        if (starts(slot, "tsk_")) return slot;
        if (starts(slot, "vpot_") || starts(slot, "bar_")) return "F" + std::to_string(g_faderBank) + ":B" + std::to_string(g_vpotBank) + ":" + slot;
        return "F" + std::to_string(g_faderBank) + ":" + slot;
    }
    return "P" + std::to_string(g_page) + ":" + slot;
}
const DemoCtl* ctlAt(const DemoMap& m, const std::string& key)
{
    const auto it = m.ctl.find(key);
    return it == m.ctl.end() ? nullptr : &it->second;
}
DemoCtl ctlOf(const DemoMap& m, const std::string& slot)
{
    const DemoCtl* c = ctlAt(m, keyOf(slot));
    return c ? *c : DemoCtl{};
}
// The control's record to write to, after noting where Undo goes back to.
DemoCtl* edit(const std::string& slot)
{
    DemoMap* m = editing();
    if (!m || !onSurface(*m, slot)) return nullptr;
    mark();
    return &editing()->ctl[keyOf(slot)];
}
std::string paramName(const DemoMap& m, int p)
{
    return (p >= 0 && p < static_cast<int>(m.params.size())) ? m.params[static_cast<size_t>(p)] : "param " + std::to_string(p);
}
bool hasDigit(const std::string& s)
{
    for (const char c : s)
        if (c >= '0' && c <= '9') return true;
    return false;
}
// A parameter the demo takes for a switch with two positions.
bool stepped(const DemoMap& m, int p)
{
    const std::string n = paramName(m, p);
    return p >= 0 && (has(n, "On/Off") || has(n, "Mode") || n == "Power" || n == "Mute" || n == "Phase" || n == "Bypass");
}
std::string valueText(double norm)
{
    char t[32];
    snprintf(t, sizeof(t), "%.2f", norm);
    return t;
}
bool live(const DemoMap& m) { return !m.instances.empty(); }
// The V-Pot under a UF8 soft-key, in the bank shown.
std::string vpotUnder(const std::string& tsk) { return "vpot_" + std::to_string(numberOf(tsk)); }
// What kind of thing a slot is, for a drag: controls of one family swap.
int familyOf(const DemoMap& m, const std::string& slot)
{
    if (g_mockup == 0) {
        const Face* f = faceOf(m, slot);
        return f ? (f->knob ? 0 : 1) : -1;
    }
    if (g_mockup == 1) return starts(slot, "vpot_") ? 0 : -1;
    return starts(slot, "sk_") ? 0 : starts(slot, "vp_") ? 1 : -1;
}
void dragTexts(SurfaceCtl& s, const std::string& what)
{
    s.dragMove = "Move " + what;
    s.dragCopy = "Copy " + what;
}
std::string uf8KindName(const std::string& slot)
{
    return starts(slot, "vpot_") ? "V-Pot" : starts(slot, "fader_") ? "Fader" : starts(slot, "solo_") ? "Solo" : starts(slot, "cut_") ? "Cut" : "Sel";
}
// What a UF1 cell says, and whether it only inherits it.
std::string uf1Text(const DemoMap& m, const std::string& slot, bool* inherited)
{
    *inherited = false;
    const DemoCtl c = ctlOf(m, slot);
    if (!c.label.empty()) return c.label;
    if (c.action > 0) return kUf1Actions[c.action];
    if (c.param >= 0) return paramName(m, c.param);
    // The UF1 fills what is not bound here from the plug-in's map.
    if (m.domain != 0 && g_page == 0 && slot == "vp_3") {
        *inherited = true;
        return "HPF";
    }
    return "\xE2\x80\x94";
}

} // namespace

void setBusy(bool busy) { g_busy = busy; }
bool listening() { return !g_listenSlot.empty() || g_extListen >= 0; }
void cancelListens()
{
    g_listenSlot.clear();
    g_extListen = -1;
}

Surface surface()
{
    Surface out;
    const DemoMap* m = editing();
    if (!m) return out;
    out.device = g_mockup;
    if (g_mockup == 0) {
        if (m->domain == 0) { out.drawn = false; return out; }
        out.part = m->domain == 2 ? "bc" : "cs";
        const Face* face = m->domain == 2 ? kBcFace : kCsFace;
        const int   n    = m->domain == 2 ? static_cast<int>(sizeof(kBcFace) / sizeof(kBcFace[0])) : static_cast<int>(sizeof(kCsFace) / sizeof(kCsFace[0]));
        for (int i = 0; i < n; ++i) {
            const DemoCtl c = ctlOf(*m, face[i].slot);
            const DemoCtl* normal = ctlAt(*m, "L0:" + std::string(face[i].slot));
            SurfaceCtl s;
            s.slot = face[i].slot;
            const bool bound = c.param >= 0;
            s.state = g_listenSlot == keyOf(s.slot) ? kCtlListening
                    : (bound || !c.steps.empty()) ? kCtlBound
                    : (g_layer != 0 && normal && normal->param >= 0) ? kCtlInherited : kCtlUnbound;
            s.tip = bound ? std::string(face[i].name) + "\n  -> param " + std::to_string(c.param) + "  '" + paramName(*m, c.param) + "'"
                          : std::string(face[i].name) + "\n  unmapped \xE2\x80\x94 drag a param here or click to listen";
            s.inverted   = bound && c.inverted;
            s.travel     = bound && face[i].knob && (c.rangeMin != 0 || c.rangeMax != 1 || c.sens != 1 || !c.curve.empty());
            s.travelMin  = c.rangeMin;
            s.travelMax  = c.rangeMax;
            s.curve      = !c.curve.empty();
            s.takesParam = true;
            s.family     = face[i].knob ? 0 : 1;
            s.dragFrom   = bound && s.state != kCtlListening;
            dragTexts(s, face[i].name);
            out.controls.push_back(s);
        }
    } else if (g_mockup == 1) {
        for (int strip = 1; strip <= 8; ++strip) {
            const std::string n = std::to_string(strip);
            SurfaceCtl key;
            key.slot   = "tsk_" + n;
            key.text   = ctlOf(*m, key.slot).label;
            key.active = strip - 1 == g_vpotBank;
            key.dwell  = true;
            key.state  = ctlOf(*m, "vpot_" + n).param >= 0 ? kCtlBound : kCtlUnbound;
            out.controls.push_back(key);
            for (const char* prefix : {"vpot_", "solo_", "cut_", "sel_", "fader_"}) {
                SurfaceCtl s;
                s.slot = prefix + n;
                const DemoCtl c = ctlOf(*m, s.slot);
                const bool bound = c.param >= 0;
                s.state = g_listenSlot == keyOf(s.slot) ? kCtlListening : bound ? kCtlBound : kCtlUnbound;
                const std::string kind = uf8KindName(s.slot);
                s.tip = bound ? kind + " strip " + n + "  Soft-Key " + std::to_string(g_vpotBank + 1) + "\n  -> param " + std::to_string(c.param) + "  '"
                                    + paramName(*m, c.param) + "'"
                              : kind + " strip " + n + "\n  unmapped \xE2\x80\x94 drag a param here or click to listen";
                s.inverted   = bound && c.inverted && (kind == "V-Pot" || kind == "Fader");
                s.takesParam = true;
                if (kind == "V-Pot") {
                    s.family   = 0;
                    s.dragFrom = bound && s.state != kCtlListening;
                    dragTexts(s, "V-Pot " + n);
                }
                out.controls.push_back(s);
            }
            SurfaceCtl bar;
            bar.slot = "bar_" + n;
            const int colour = ctlOf(*m, bar.slot).colour;
            bar.tint = colour ? colour : -1;
            bar.tip  = "Strip " + n + " colour bar (bank " + std::to_string(g_vpotBank + 1)
                     + ")\n  left-click: pick this strip\n  right-click: fill all 8 strips";
            out.controls.push_back(bar);
        }
        for (const char* slot : {"bank_left", "bank_right"}) {
            SurfaceCtl s;
            s.slot  = slot;
            s.state = g_listenSlot == keyOf(slot) ? kCtlListening : kCtlUnbound;
            s.tip   = std::string(s.slot == "bank_left" ? "Bank \xE2\x97\x82 (global)\n  default: bank -8" : "Bank \xE2\x96\xB8 (global)\n  default: bank +8")
                    + " \xE2\x80\x94 drag a param here to override";
            s.takesParam = true;
            out.controls.push_back(s);
        }
    } else {
        for (const char* prefix : {"sk_", "vp_"}) {
            for (int i = 1; i <= 4; ++i) {
                SurfaceCtl s;
                s.slot = prefix + std::to_string(i);
                const DemoCtl c = ctlOf(*m, s.slot);
                bool inherited = false;
                const std::string text = uf1Text(*m, s.slot, &inherited);
                const bool bound = c.param >= 0;
                const bool softKey = starts(s.slot, "sk_");
                s.state = g_listenSlot == keyOf(s.slot) ? kCtlListening : bound ? kCtlBound : inherited ? kCtlInherited : kCtlUnbound;
                s.text  = s.state == kCtlListening ? "\xE2\x97\x8F listening\xE2\x80\xA6" : text;
                const std::string head = std::string(softKey ? "Soft-key " : "V-Pot ") + std::to_string(i) + "  (page " + std::to_string(g_page + 1) + ")\n";
                s.tip = s.state == kCtlListening ? head + "  listening \xE2\x80\x94 touch a parameter to bind it\n  click again to cancel"
                      : bound ? head + "  " + text + "\n  click to re-learn \xC2\xB7 right-click for options"
                      : inherited ? head + "  " + text + "\n  inherited from this plug-in's map \xE2\x80\x94 live on the UF1\n  click to bind something else here"
                      : head + "  unmapped \xE2\x80\x94 click to listen, or drag a parameter here";
                s.tint       = softKey && c.colour && s.state != kCtlListening ? c.colour : -1;
                s.takesParam = true;
                s.family     = softKey ? 0 : 1;
                s.dragFrom   = bound && s.state != kCtlListening;
                dragTexts(s, text);
                out.controls.push_back(s);
            }
        }
    }
    return out;
}

void surfaceClick(const std::string& slot)
{
    const DemoMap* m = editing();
    if (!m || !onSurface(*m, slot)) return;
    if (starts(slot, "tsk_")) { g_vpotBank = numberOf(slot) - 1; return; }
    if (starts(slot, "bar_")) return;
    const std::string key = keyOf(slot);
    g_listenSlot = g_listenSlot == key ? std::string() : key;
    g_extListen = -1;
}
void surfaceDropParam(const std::string& slot, int param)
{
    const DemoMap* m = editing();
    if (!m || !onSurface(*m, slot) || starts(slot, "tsk_") || starts(slot, "bar_")) return;
    if (param < 0 || param >= static_cast<int>(m->params.size())) return;
    // The two bank keys take the drop and keep nothing, as in the extension.
    if (slot == "bank_left" || slot == "bank_right") return;
    DemoCtl* c = edit(slot);
    c->param = param;
    c->inverted = false;
    c->steps.clear();
    if (g_listenSlot == keyOf(slot)) g_listenSlot.clear();
}
void surfaceGrab(const std::string& slot)
{
    g_grabKey.clear();
    g_grabSlot.clear();
    const DemoMap* m = editing();
    if (!m || !onSurface(*m, slot) || familyOf(*m, slot) < 0 || ctlOf(*m, slot).param < 0) return;
    g_grabKey  = keyOf(slot);
    g_grabSlot = slot;
}
void surfaceDropControl(const std::string& to, bool meta, bool alt)
{
    const std::string fromKey = g_grabKey, fromSlot = g_grabSlot;
    g_grabKey.clear();
    g_grabSlot.clear();
    const DemoMap* m = editing();
    if (!m || fromKey.empty() || !onSurface(*m, to)) return;
    if (familyOf(*m, to) < 0 || familyOf(*m, to) != familyOf(*m, fromSlot) || keyOf(to) == fromKey) return;
    const std::string toKey = keyOf(to);
    mark();
    DemoMap* e = editing();
    if (meta || alt) e->ctl[toKey] = e->ctl[fromKey];
    else             std::swap(e->ctl[toKey], e->ctl[fromKey]);
}
void surfaceDwell(const std::string& key)
{
    if (g_grabKey.empty()) return;
    const size_t colon = key.find(':');
    if (colon == std::string::npos) return;
    const std::string what = key.substr(0, colon);
    const int n = std::atoi(key.c_str() + colon + 1);
    if (g_mockup == 0 && what == "layer" && n >= 0 && n < 4) g_layer = n;
    if (g_mockup == 1 && what == "tsk" && n >= 1 && n <= 8) g_vpotBank = n - 1;
    if (g_mockup == 1 && what == "fbank" && n >= 0 && n < 2) g_faderBank = n;
    if (g_mockup == 2 && what == "page" && n >= 0 && n < 16) g_page = n;
}

Uc1Row uc1Row()
{
    Uc1Row r;
    r.layer = g_layer;
    if (g_layer == 1) r.hint = "(hold Option on the keyboard)";
    if (g_layer == 2) r.hint = "(hold Control on the keyboard)";
    if (g_layer == 3) r.hint = "(hold Control+Option on the keyboard)";
    r.unbindAllText = std::string("Empty the UC1 ") + kLayerNames[g_layer] + " layer of this plug-in?";
    if (g_layer == 0) r.unbindAllText += " This empties the Option, Control and Ctrl+Opt layers too.";
    return r;
}
void uc1SetLayer(int layer)
{
    if (layer >= 0 && layer < 4) g_layer = layer;
}
void uc1CopyFromNormal()
{
    DemoMap* m = editing();
    if (!m || g_layer == 0) return;
    mark();
    m = editing();
    std::map<std::string, DemoCtl> add;
    for (const auto& kv : m->ctl)
        if (starts(kv.first, "L0:")) add["L" + std::to_string(g_layer) + kv.first.substr(2)] = kv.second;
    for (const auto& kv : add) m->ctl[kv.first] = kv.second;
}
namespace {
// Takes every record away whose name starts with one of `prefixes`.
void eraseCtl(const std::vector<std::string>& prefixes)
{
    if (!editing()) return;
    mark();
    DemoMap* m = editing();
    for (auto it = m->ctl.begin(); it != m->ctl.end();) {
        bool hit = false;
        for (const std::string& p : prefixes) hit = hit || starts(it->first, p.c_str());
        it = hit ? m->ctl.erase(it) : std::next(it);
    }
    g_listenSlot.clear();
}
} // namespace
void uc1UnbindAll()
{
    if (g_layer == 0) eraseCtl({"L0:", "L1:", "L2:", "L3:"});
    else              eraseCtl({"L" + std::to_string(g_layer) + ":"});
}

std::vector<OffFace> offFace()
{
    std::vector<OffFace> out;
    const DemoMap* m = editing();
    if (!m || g_mockup != 0 || m->domain != 1) return out;
    for (const auto& kv : m->offFace) out.push_back({kv.first, "    Comp Mix  ->  " + paramName(*m, kv.second)});
    return out;
}
void offFaceClear(int linkIdx)
{
    DemoMap* m = editing();
    if (!m || !m->offFace.count(linkIdx)) return;
    mark();
    editing()->offFace.erase(linkIdx);
}

ExtFuncs extFuncs()
{
    ExtFuncs out;
    const DemoMap* m = editing();
    if (!m || g_mockup != 0 || m->domain != 1) return out;
    out.shown = true;
    out.noSnapshot = m->params.empty();
    for (int i = 0; i < 10; ++i) {
        const int p = m->extParam[i];
        out.slots.push_back({g_extListen == i, m->extName[i], p, p < 0 ? "(none)" : paramName(*m, p)});
    }
    return out;
}
std::vector<Choice> extParamChoices(int slot)
{
    std::vector<Choice> out;
    const DemoMap* m = editing();
    if (!m || slot < 0 || slot >= 10) return out;
    for (int p = 0; p < static_cast<int>(m->params.size()); ++p) out.push_back({m->params[static_cast<size_t>(p)], p, p == m->extParam[slot]});
    return out;
}
void extToggleLearn(int slot)
{
    if (slot < 0 || slot >= 10) return;
    g_extListen = g_extListen == slot ? -1 : slot;
    g_listenSlot.clear();
}
void extSetName(int slot, const std::string& text)
{
    if (!editing() || slot < 0 || slot >= 10) return;
    mark();
    editing()->extName[slot] = cut(text, kExtNameMaxBytes);
}
void extSetParam(int slot, int param)
{
    const DemoMap* m = editing();
    if (!m || slot < 0 || slot >= 10 || param >= static_cast<int>(m->params.size())) return;
    mark();
    editing()->extParam[slot] = param < 0 ? -1 : param;
}
void extSendToUf1(int slot)
{
    const DemoMap* m = editing();
    if (!m || slot < 0 || slot >= 10 || m->extParam[slot] < 0) return;
    const int param = m->extParam[slot];
    mark();
    DemoMap* e = editing();
    e->uf1 = true;
    // The next free V-Pot of the UF1 layer.
    for (int pos = 0; pos < 64; ++pos) {
        DemoCtl& c = e->ctl["P" + std::to_string(pos / 4) + ":vp_" + std::to_string(pos % 4 + 1)];
        if (c.param >= 0) continue;
        c.param = param;
        c.label = e->extName[slot];
        break;
    }
}

Uf8Row uf8Row()
{
    Uf8Row r;
    r.faderBank = g_faderBank;
    if (const DemoMap* m = editing()) r.pluginNames = m->pluginNames;
    return r;
}
void uf8SetPluginNames(bool on)
{
    if (DemoMap* m = editing()) m->pluginNames = on;
}
void uf8SetFaderBank(int bank)
{
    if (bank >= 0 && bank < 2) g_faderBank = bank;
}
void uf8UnbindAll() { eraseCtl({"F0:", "F1:"}); }

namespace {
// The pages the UF1 layer has: as far as something is bound.
int uf1PageCount(const DemoMap& m)
{
    int pages = 1;
    for (const auto& kv : m.ctl)
        if (starts(kv.first, "P") && kv.second.param >= 0) pages = std::max(pages, std::atoi(kv.first.c_str() + 1) + 1);
    return std::min(pages, 16);
}
} // namespace
Uf1Row uf1Row()
{
    Uf1Row r;
    const DemoMap* m = editing();
    if (!m) return r;
    const int pages = uf1PageCount(*m), shownPages = std::min(pages + 1, 16);
    if (g_page >= shownPages) g_page = shownPages - 1;
    for (int p = 0; p < shownPages; ++p) {
        const bool spare = p == shownPages - 1 && p >= pages;
        r.pages.push_back({spare ? "+" : "Page " + std::to_string(p + 1), spare});
    }
    r.page     = g_page;
    r.linked   = live(*m);
    r.eqShown  = true;
    r.eqGlobal = g_eqGlobal;
    r.eqMode   = m->eqMode;
    r.eqFollow = g_eqGlobal ? "Follow global (on)" : "Follow global (off)";
    return r;
}
void uf1SetPage(int page)
{
    const DemoMap* m = editing();
    if (m && page >= 0 && page < std::min(uf1PageCount(*m) + 1, 16)) g_page = page;
}
void uf1Fill(int which)
{
    DemoMap* m = editing();
    if (!m) return;
    mark();
    m = editing();
    if (which != 1)
        for (auto it = m->ctl.begin(); it != m->ctl.end();) it = starts(it->first, "P") ? m->ctl.erase(it) : std::next(it);
    // Switches onto the soft-keys, everything else onto the V-Pots.
    int sk = 0, vp = 0;
    auto next = [&](const char* prefix, int& pos) -> DemoCtl* {
        for (; pos < 64; ++pos) {
            DemoCtl& c = m->ctl["P" + std::to_string(pos / 4) + ":" + prefix + std::to_string(pos % 4 + 1)];
            if (c.param < 0) return &c;
        }
        return nullptr;
    };
    for (int p = 0; p < static_cast<int>(m->params.size()) && p < 12; ++p) {
        if (isMidi(m->params[static_cast<size_t>(p)])) continue;
        if (DemoCtl* c = stepped(*m, p) ? next("sk_", sk) : next("vp_", vp)) c->param = p;
    }
}
void uf1UnbindAll() { eraseCtl({"P"}); }
void uf1SetEqGlobal(bool on) { g_eqGlobal = on; }
void uf1SetEqMode(int mode)
{
    if (!editing() || mode < 0 || mode > 2) return;
    mark();
    editing()->eqMode = mode;
}

std::vector<int> ledPalette() { return std::vector<int>(std::begin(kLedPalette), std::end(kLedPalette)); }

namespace {
Travel travelOf(const DemoCtl& c)
{
    Travel t;
    t.rangeMin = c.rangeMin;
    t.rangeMax = c.rangeMax;
    t.note = !c.curve.empty() ? "\xE2\x80\xA2 curve + custom sens" : c.sens != 1 ? "\xE2\x80\xA2 custom sens" : "";
    return t;
}
bool centre(const DemoCtl& c) { return c.bipolar && (c.pushReset < 0.49 || c.pushReset > 0.51); }
bool isBypass(const std::string& slot) { return slot == "cs_0" || slot == "bc_0"; }
} // namespace

Uc1Menu uc1Menu(const std::string& slot)
{
    Uc1Menu m;
    const DemoMap* map = editing();
    const Face* face = (map && g_mockup == 0) ? faceOf(*map, slot) : nullptr;
    if (!face) return m;
    const DemoCtl c = ctlOf(*map, slot);
    m.bound = c.param >= 0;
    m.steps = !isBypass(slot);
    m.has   = m.bound || m.steps;
    if (!m.has) return m;
    m.title = std::string(face->name) + "  ->  " + (m.bound ? paramName(*map, c.param) : !c.steps.empty() ? "push cycle" : "unmapped");
    m.inverted = c.inverted;
    m.trackPolarityRow = slot == "cs_5";
    m.trackPolarity    = m.trackPolarityRow && g_trackPolarity;
    m.knob      = face->knob;
    m.bipolar   = c.bipolar;
    m.travel    = travelOf(c);
    m.pushReset = c.pushReset;
    m.centre    = centre(c);
    m.live      = live(*map);
    m.label     = c.label;
    return m;
}
void uc1SetTrackPolarity(bool on) { g_trackPolarity = on; }
void uc1ApplyFeelToAll(const std::string& slot)
{
    const DemoMap* map = editing();
    if (!map || g_mockup != 0 || !faceOf(*map, slot) || !faceOf(*map, slot)->knob) return;
    const DemoCtl from = ctlOf(*map, slot);
    mark();
    const std::string layer = "L" + std::to_string(g_layer) + ":";
    for (auto& kv : editing()->ctl) {
        if (!starts(kv.first, layer.c_str())) continue;
        kv.second.rangeMin = from.rangeMin;
        kv.second.rangeMax = from.rangeMax;
        kv.second.sens     = from.sens;
        kv.second.curve    = from.curve;
        kv.second.bipolar  = from.bipolar;
    }
}
void uc1SendToUf1(const std::string& slot)
{
    const DemoMap* map = editing();
    if (!map || g_mockup != 0 || !faceOf(*map, slot) || ctlOf(*map, slot).param < 0) return;
    const int param = ctlOf(*map, slot).param;
    mark();
    DemoMap* e = editing();
    e->uf1 = true;
    for (int pos = 0; pos < 64; ++pos) {
        DemoCtl& c = e->ctl["P" + std::to_string(pos / 4) + ":vp_" + std::to_string(pos % 4 + 1)];
        if (c.param >= 0) continue;
        c.param = param;
        break;
    }
}

Uf8KeyMenu uf8KeyMenu(const std::string& slot)
{
    Uf8KeyMenu m;
    const DemoMap* map = editing();
    if (!map || g_mockup != 1 || !starts(slot, "tsk_") || !onSurface(*map, slot)) return m;
    const int n = numberOf(slot);
    const DemoCtl c = ctlOf(*map, slot);
    const DemoCtl v = ctlOf(*map, vpotUnder(slot));
    m.title  = "TopSoftKey " + std::to_string(n) + " \xE2\x80\x94 Bank " + std::to_string(n);
    m.label  = c.label;
    m.colour = c.colour ? c.colour : 0xFFFFFF;
    m.bound  = v.param >= 0;
    m.fillSequential = m.bound && n < 8 && hasDigit(paramName(*map, v.param));
    return m;
}
void uf8KeySetColour(const std::string& slot, int paletteIndex)
{
    if (!starts(slot, "tsk_") || paletteIndex >= 10) return;
    if (DemoCtl* c = edit(slot)) c->colour = paletteIndex < 0 ? 0xFFFFFF : kLedPalette[paletteIndex];
}
void uf8KeyClearVpot(const std::string& slot)
{
    if (!starts(slot, "tsk_")) return;
    if (DemoCtl* c = edit(vpotUnder(slot))) *c = DemoCtl{};
}

Uf8Menu uf8Menu(const std::string& slot)
{
    Uf8Menu m;
    const DemoMap* map = editing();
    if (!map || g_mockup != 1 || !onSurface(*map, slot)) return m;
    m.kind = starts(slot, "fader_") ? 0 : starts(slot, "vpot_") ? 1 : starts(slot, "solo_") ? 3 : starts(slot, "cut_") ? 4 : starts(slot, "sel_") ? 5 : -1;
    const DemoCtl c = ctlOf(*map, slot);
    if (m.kind < 0 || c.param < 0) return m;
    m.has      = true;
    m.title    = "strip " + std::to_string(numberOf(slot)) + "  ->  " + paramName(*map, c.param);
    m.inverted = c.inverted;
    m.travelShown = m.kind == 1;
    m.travel    = travelOf(c);
    m.mode      = c.mode;
    m.bipolar   = c.bipolar;
    m.pushReset = c.pushReset;
    m.centre    = centre(c);
    m.live      = live(*map);
    m.label     = c.label;
    m.colour    = c.colour;
    m.fillSequential = numberOf(slot) < 8 && hasDigit(paramName(*map, c.param));
    return m;
}
void uf8SetMode(const std::string& slot, int mode)
{
    if (!starts(slot, "vpot_") || mode < 0 || mode > 2 || !uf8Menu(slot).has) return;
    DemoCtl* c = edit(slot);
    c->mode = mode;
}
void uf8SetColour(const std::string& slot, int paletteIndex)
{
    const Uf8Menu m = uf8Menu(slot);
    if (!m.has || m.kind < 3 || paletteIndex >= 10) return;
    edit(slot)->colour = paletteIndex < 0 ? 0 : kLedPalette[paletteIndex];
}
void fillSequential(const std::string& slot)
{
    const DemoMap* map = editing();
    if (!map || g_mockup != 1) return;
    const std::string from = starts(slot, "tsk_") ? vpotUnder(slot) : slot;
    const DemoCtl c = ctlOf(*map, from);
    if (c.param < 0) return;
    const size_t us = from.rfind('_');
    mark();
    // The next parameters onto the strips to the right.
    for (int n = numberOf(from) + 1, p = c.param + 1; n <= 8 && p < static_cast<int>(map->params.size()); ++n, ++p)
        editing()->ctl[keyOf(from.substr(0, us + 1) + std::to_string(n))].param = p;
}

int uf8BarColour(const std::string& slot)
{
    const DemoMap* map = editing();
    return (map && g_mockup == 1 && starts(slot, "bar_") && onSurface(*map, slot)) ? ctlOf(*map, slot).colour : 0;
}
void uf8BarSetColour(const std::string& slot, int paletteIndex)
{
    if (g_mockup != 1 || !starts(slot, "bar_") || paletteIndex >= 10) return;
    if (DemoCtl* c = edit(slot)) c->colour = paletteIndex < 0 ? 0 : kLedPalette[paletteIndex];
}
void uf8BarFillAll(int paletteIndex)
{
    if (!editing() || g_mockup != 1 || paletteIndex >= 10) return;
    mark();
    for (int n = 1; n <= 8; ++n) editing()->ctl[keyOf("bar_" + std::to_string(n))].colour = paletteIndex < 0 ? 0 : kLedPalette[paletteIndex];
}

Uf1Menu uf1Menu(const std::string& slot)
{
    Uf1Menu m;
    const DemoMap* map = editing();
    if (!map || g_mockup != 2 || !onSurface(*map, slot)) return m;
    const DemoCtl c = ctlOf(*map, slot);
    bool inherited = false;
    const std::string text = uf1Text(*map, slot, &inherited);
    m.softKey = starts(slot, "sk_");
    m.bound   = c.param >= 0;
    m.header  = std::string(m.softKey ? "Soft-key " : "V-Pot ") + std::to_string(numberOf(slot)) + "  (page " + std::to_string(g_page + 1) + ")"
              + ((m.bound || inherited) ? "   \xE2\x86\x92  " + text : "");
    m.bipolar   = c.bipolar;
    m.pushReset = c.pushReset;
    m.centre    = centre(c);
    m.capture   = live(*map) && m.bound;
    if (m.softKey) {
        for (const char* a : kUf1Actions) m.actions.push_back(a);
        m.action = c.action;
        m.led    = c.colour;
        // Two steps for a switch, with a colour each.
        if (m.bound && stepped(*map, c.param)) {
            m.stepColours = true;
            for (int i = 0; i < 2; ++i) m.stepRows.push_back({i < static_cast<int>(c.stepColours.size()) ? c.stepColours[static_cast<size_t>(i)] : 0, i ? "On" : "Off"});
        }
    }
    m.inverted = c.inverted;
    if (m.bound) {
        if (map->domain == 0) {
            m.sendState = 1;
        } else {
            const Face* face = map->domain == 2 ? kBcFace : kCsFace;
            const int   n    = map->domain == 2 ? static_cast<int>(sizeof(kBcFace) / sizeof(kBcFace[0])) : static_cast<int>(sizeof(kCsFace) / sizeof(kCsFace[0]));
            for (int i = 0; i < n; ++i) {
                const DemoCtl* at = ctlAt(*map, "L" + std::to_string(g_layer) + ":" + face[i].slot);
                m.sendTargets.push_back({numberOf(face[i].slot), std::string(face[i].name) + (at && at->param >= 0 ? "  \xE2\x86\x92 " + paramName(*map, at->param) : "")});
            }
        }
    }
    m.nameCaption = m.softKey ? "Display name (13 chars)" : "Display name (11 chars)";
    m.name        = c.label;
    m.nameClear   = !c.label.empty();
    return m;
}
void uf1Learn(const std::string& slot)
{
    const DemoMap* map = editing();
    if (!map || g_mockup != 2 || !onSurface(*map, slot)) return;
    g_listenSlot = keyOf(slot);
    g_extListen = -1;
}
void uf1SetAction(const std::string& slot, int action)
{
    if (g_mockup != 2 || !starts(slot, "sk_") || action < 0 || action > 4) return;
    if (DemoCtl* c = edit(slot)) c->action = action;
}
void uf1SetLed(const std::string& slot, int paletteIndex)
{
    if (g_mockup != 2 || !starts(slot, "sk_") || paletteIndex >= 10) return;
    if (DemoCtl* c = edit(slot)) c->colour = paletteIndex < 0 ? 0 : kLedPalette[paletteIndex];
}
void uf1SetStepColour(const std::string& slot, int step, int paletteIndex)
{
    if (g_mockup != 2 || !starts(slot, "sk_") || step < 0 || step > 1 || paletteIndex >= 10) return;
    if (DemoCtl* c = edit(slot)) {
        c->stepColours.resize(2, 0);
        c->stepColours[static_cast<size_t>(step)] = paletteIndex < 0 ? 0 : kLedPalette[paletteIndex];
    }
}
void uf1SendToUc1(const std::string& slot, int linkIdx)
{
    const DemoMap* map = editing();
    if (!map || g_mockup != 2 || !onSurface(*map, slot) || ctlOf(*map, slot).param < 0 || map->domain == 0) return;
    const std::string to = std::string(map->domain == 2 ? "bc_" : "cs_") + std::to_string(linkIdx);
    if (!faceOf(*map, to)) return;
    const int param = ctlOf(*map, slot).param;
    mark();
    editing()->ctl["L" + std::to_string(g_layer) + ":" + to].param = param;
}

void toggleInverted(const std::string& slot)
{
    const DemoMap* map = editing();
    if (!map || !onSurface(*map, slot)) return;
    if (g_mockup == 0 ? !uc1Menu(slot).has : ctlOf(*map, slot).param < 0) return;
    DemoCtl* c = edit(slot);
    c->inverted = !c->inverted;
}
namespace {
// A knob the menus' travel, polarity and push reset apply to.
bool isKnob(const std::string& slot)
{
    const DemoMap* map = editing();
    if (!map || !onSurface(*map, slot)) return false;
    if (g_mockup == 0) return faceOf(*map, slot)->knob;
    if (g_mockup == 1) return starts(slot, "vpot_") && ctlOf(*map, slot).param >= 0;
    return starts(slot, "vp_");
}
} // namespace
void setBipolar(const std::string& slot, bool on)
{
    if (isKnob(slot)) edit(slot)->bipolar = on;
}
void setRange(const std::string& slot, bool upper, double v)
{
    if (!isKnob(slot) || g_mockup == 2) return;
    v = std::max(0.0, std::min(1.0, v));
    DemoCtl* c = edit(slot);
    // Min stays at or under Max.
    if (upper) { c->rangeMax = v; c->rangeMin = std::min(c->rangeMin, v); }
    else       { c->rangeMin = v; c->rangeMax = std::max(c->rangeMax, v); }
}
void captureRange(const std::string& slot, bool upper)
{
    const DemoMap* map = editing();
    if (map && live(*map)) setRange(slot, upper, 0.25);
}
void resetRange(const std::string& slot)
{
    if (!isKnob(slot) || g_mockup == 2) return;
    DemoCtl* c = edit(slot);
    c->rangeMin = 0;
    c->rangeMax = 1;
}
void setPushReset(const std::string& slot, double v)
{
    if (isKnob(slot)) edit(slot)->pushReset = std::max(0.0, std::min(1.0, v));
}
void capturePushReset(const std::string& slot)
{
    const DemoMap* map = editing();
    if (map && live(*map)) setPushReset(slot, 0.25);
}
void setLabel(const std::string& slot, const std::string& text)
{
    const DemoMap* map = editing();
    if (!map || !onSurface(*map, slot) || starts(slot, "bar_")) return;
    if (g_mockup == 0 && !uc1Menu(slot).has) return;
    if (g_mockup == 1 && !starts(slot, "tsk_") && !uf8Menu(slot).has) return;
    edit(slot)->label = cut(text, g_mockup == 1 ? kUf8LabelMaxBytes : kCtlLabelMaxBytes);
}
void clearBinding(const std::string& slot)
{
    const DemoMap* map = editing();
    if (!map || !onSurface(*map, slot) || starts(slot, "tsk_") || starts(slot, "bar_")) return;
    if (g_mockup == 0 ? !uc1Menu(slot).has : ctlOf(*map, slot).param < 0) return;
    const std::string key = keyOf(slot);
    mark();
    editing()->ctl.erase(key);
    if (g_listenSlot == key) g_listenSlot.clear();
}

namespace {
// The slot carries a push / step cycle right now.
bool hasSteps(const std::string& slot)
{
    const DemoMap* map = editing();
    if (!map || !onSurface(*map, slot)) return false;
    if (g_mockup == 0) return uc1Menu(slot).steps;
    if (g_mockup == 1) return starts(slot, "vpot_") && uf8Menu(slot).has && ctlOf(*map, slot).mode == 2;
    return starts(slot, "sk_");
}
// "+ Add step" starts anew on another control.
void stepFor(const std::string& slot)
{
    const std::string key = keyOf(slot);
    if (g_stepFor == key) return;
    g_stepFor = key;
    g_stepFilter.clear();
    g_stepParam = -1;
}
} // namespace
Steps steps(const std::string& slot)
{
    Steps out;
    if (!hasSteps(slot)) return out;
    stepFor(slot);
    const DemoMap* map = editing();
    const DemoCtl c = ctlOf(*map, slot);
    for (const DemoStep& s : c.steps) {
        const bool foreign = s.param != c.param;
        out.rows.push_back({foreign ? paramName(*map, s.param) + " = " + valueText(s.norm) : valueText(s.norm), s.on, foreign});
    }
    if (!c.steps.empty()) out.resetLabel = g_mockup == 0 && stepped(*map, c.param) ? "Reset (cycle all)" : "Clear steps";
    out.filter     = g_stepFilter;
    out.addParam   = g_stepParam;
    out.addPreview = g_stepParam < 0 ? "Choose param\xE2\x80\xA6" : paramName(*map, g_stepParam);
    if (g_stepParam >= 0) {
        if (stepped(*map, g_stepParam)) out.addOptions = {"Off", "On"};
        else if (live(*map))            out.addCurrent = "Add current value (" + valueText(0.5) + ")";
    }
    return out;
}
std::vector<Choice> stepAddParams(const std::string& slot)
{
    std::vector<Choice> out;
    if (!hasSteps(slot)) return out;
    stepFor(slot);
    const DemoMap* map = editing();
    for (int p = 0; p < static_cast<int>(map->params.size()); ++p) {
        const std::string& name = map->params[static_cast<size_t>(p)];
        if (isMidi(name) || (!g_stepFilter.empty() && !has(name, g_stepFilter))) continue;
        if (!stepped(*map, p) && !live(*map)) continue;
        out.push_back({name, p, p == g_stepParam});
    }
    return out;
}
void stepSetEnabled(const std::string& slot, int row, bool on)
{
    if (!hasSteps(slot) || row < 0 || row >= static_cast<int>(ctlOf(*editing(), slot).steps.size())) return;
    edit(slot)->steps[static_cast<size_t>(row)].on = on;
}
void stepRemove(const std::string& slot, int row)
{
    if (!hasSteps(slot)) return;
    const DemoCtl c = ctlOf(*editing(), slot);
    if (row < 0 || row >= static_cast<int>(c.steps.size()) || c.steps[static_cast<size_t>(row)].param == c.param) return;
    DemoCtl* e = edit(slot);
    e->steps.erase(e->steps.begin() + row);
}
void stepMove(const std::string& slot, int from, int to)
{
    if (!hasSteps(slot)) return;
    const int n = static_cast<int>(ctlOf(*editing(), slot).steps.size());
    if (from < 0 || to < 0 || from >= n || to >= n || from == to) return;
    DemoCtl* e = edit(slot);
    const DemoStep moved = e->steps[static_cast<size_t>(from)];
    e->steps.erase(e->steps.begin() + from);
    e->steps.insert(e->steps.begin() + std::min(to > from ? to - 1 : to, static_cast<int>(e->steps.size())), moved);
}
void stepReset(const std::string& slot)
{
    if (hasSteps(slot) && !ctlOf(*editing(), slot).steps.empty()) edit(slot)->steps.clear();
}
void stepAddSetFilter(const std::string& slot, const std::string& text)
{
    if (!hasSteps(slot)) return;
    stepFor(slot);
    g_stepFilter = cut(text, kStepFilterMaxBytes);
}
void stepAddPickParam(const std::string& slot, int param)
{
    if (!hasSteps(slot)) return;
    stepFor(slot);
    if (param >= 0 && param < static_cast<int>(editing()->params.size())) g_stepParam = param;
}
void stepAddOption(const std::string& slot, int option)
{
    if (!hasSteps(slot) || g_stepParam < 0 || option < 0 || option > 1 || !stepped(*editing(), g_stepParam)) return;
    edit(slot)->steps.push_back({g_stepParam, static_cast<double>(option), true});
}
void stepAddCurrent(const std::string& slot)
{
    const DemoMap* map = editing();
    if (!hasSteps(slot) || g_stepParam < 0 || stepped(*map, g_stepParam) || !live(*map)) return;
    edit(slot)->steps.push_back({g_stepParam, 0.5, true});
}

std::vector<FeelSlot> feelSlots()
{
    std::vector<FeelSlot> out;
    for (int i = 0; i < 10; ++i) out.push_back({std::to_string(i + 1) + ": " + (g_feel[i].used ? g_feel[i].name : "(empty)"), g_feel[i].used});
    return out;
}
bool feelSave(const std::string& slot, int preset)
{
    if (!isKnob(slot) || preset < 0 || preset >= 10) return false;
    if (g_feel[preset].used) {
        g_feel[preset].feel = ctlOf(*editing(), slot);
        return false;
    }
    g_feelPending    = preset;
    g_feelPendingCtl = ctlOf(*editing(), slot);
    g_feelName.clear();
    return true;
}
void feelApply(const std::string& slot, int preset)
{
    if (!isKnob(slot) || preset < 0 || preset >= 10 || !g_feel[preset].used) return;
    DemoCtl* c = edit(slot);
    const DemoCtl& f = g_feel[preset].feel;
    c->inverted = f.inverted;
    c->rangeMin = f.rangeMin;
    c->rangeMax = f.rangeMax;
    c->sens = f.sens;
    c->curve = f.curve;
    c->bipolar = f.bipolar;
    c->pushReset = f.pushReset;
}
void feelClear(int preset)
{
    if (preset >= 0 && preset < 10) g_feel[preset] = {};
}
void feelReset(const std::string& slot)
{
    if (!isKnob(slot)) return;
    DemoCtl* c = edit(slot);
    const DemoCtl plain;
    c->inverted = plain.inverted;
    c->rangeMin = plain.rangeMin;
    c->rangeMax = plain.rangeMax;
    c->sens = plain.sens;
    c->curve = plain.curve;
    c->bipolar = plain.bipolar;
    c->pushReset = plain.pushReset;
}
std::string feelName() { return g_feelName; }
void feelNameSet(const std::string& text) { g_feelName = cut(text, kFeelNameMaxBytes); }
bool feelNameCommit()
{
    if (g_feelPending < 0 || g_feelName.empty()) return false;
    g_feel[g_feelPending].used = true;
    g_feel[g_feelPending].name = g_feelName;
    g_feel[g_feelPending].feel = g_feelPendingCtl;
    g_feelPending = -1;
    return true;
}

void curveOpen(const std::string& slot)
{
    if (isKnob(slot)) g_curveKey = keyOf(slot);
}
namespace {
// The record the curve editor is on, null once it is gone.
DemoCtl* curveCtl()
{
    DemoMap* m = editing();
    if (!m || g_curveKey.empty()) return nullptr;
    return &m->ctl[g_curveKey];
}
void sortPoints(DemoCtl& c)
{
    std::sort(c.curve.begin(), c.curve.end());
}
double clampTo(double v, double lo, double hi) { return std::max(lo, std::min(hi, v)); }
} // namespace
Curve curve()
{
    Curve out;
    const DemoCtl* c = curveCtl();
    if (!c) return out;
    out.valid = true;
    out.sensitivity = c->sens;
    out.points = c->curve;
    return out;
}
void curveSetSensitivity(double v)
{
    if (DemoCtl* c = curveCtl()) c->sens = clampTo(v, kSensMin, kSensMax);
}
void curveResetSensitivity()
{
    if (DemoCtl* c = curveCtl()) c->sens = 1;
}
void curveAddPoint(double across, double up)
{
    DemoCtl* c = curveCtl();
    if (!c) return;
    c->curve.emplace_back(clampTo(across, 0.01, 0.99), clampTo(up, 0, 1));
    sortPoints(*c);
}
int curveMovePoint(int point, double across, double up)
{
    DemoCtl* c = curveCtl();
    if (!c || point < 0 || point >= static_cast<int>(c->curve.size())) return point;
    const std::pair<double, double> moved{clampTo(across, 0.01, 0.99), clampTo(up, 0, 1)};
    c->curve[static_cast<size_t>(point)] = moved;
    sortPoints(*c);
    for (size_t i = 0; i < c->curve.size(); ++i)
        if (c->curve[i] == moved) return static_cast<int>(i);
    return point;
}
void curveRemovePoint(int point)
{
    DemoCtl* c = curveCtl();
    if (c && point >= 0 && point < static_cast<int>(c->curve.size())) c->curve.erase(c->curve.begin() + point);
}
void curvePreset(int which)
{
    DemoCtl* c = curveCtl();
    if (!c) return;
    if (which == 1)      c->curve = {{0.25, 0.55}, {0.5, 0.8}, {0.75, 0.93}};
    else if (which == 2) c->curve = {{0.25, 0.07}, {0.5, 0.2}, {0.75, 0.45}};
    else                 c->curve.clear();
    if (which == 3) c->sens = 1;
}
void curveClose() { g_curveKey.clear(); }

namespace {
std::string slotName(const std::string& slot)
{
    for (const Face& f : kCsFace)
        if (slot == f.slot) return f.name;
    for (const Face& f : kBcFace)
        if (slot == f.slot) return f.name;
    return slot;
}
std::string slotForName(const std::string& name)
{
    for (const Face& f : kCsFace)
        if (name == f.name) return f.slot;
    for (const Face& f : kBcFace)
        if (name == f.name) return f.slot;
    return {};
}
// A start: every view on its first layer, bank and page, nothing open.
void startSurface()
{
    g_layer = g_faderBank = g_vpotBank = g_page = 0;
    g_grabKey.clear();
    g_grabSlot.clear();
    g_stepFor.clear();
    g_stepFilter.clear();
    g_stepParam = -1;
    for (auto& f : g_feel) f = {};
    g_feel[0].used = true;
    g_feel[0].name = "Smooth";
    g_feelPending = -1;
    g_feelName.clear();
    g_curveKey.clear();
}
} // namespace

} // namespace uf8::fxlweb
