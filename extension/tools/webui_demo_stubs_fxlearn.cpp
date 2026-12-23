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
//   editor    the start again (any other name does the same)
// A dialog is opened by the model itself: ExtState rea_sixty / debug_fxl_dialog
// = new | delete | share | clash | gr | alsetup | alpreview | none.
#include "webui/FxLearnBackend.h"

#include "reaper_plugin.h"
#include "reaper_plugin_functions.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

namespace uf8::fxlweb {

namespace {

struct DemoMap {
    std::string match, shortLabel;
    int         domain = 1;   // 1 CS, 2 BC, 0 none
    bool        uf8 = false, uf1 = false, isDefault = false;
    std::vector<std::string> params;      // the stored snapshot
    bool        snapshotTaken = false;
    std::vector<std::string> instances;   // labels, "" = none in the project
    std::map<int, std::string> bound;     // parameter -> where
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
                               "Phase 180\xB0", "MIDI CC 0|1"};

std::vector<DemoMap> g_maps;
std::vector<std::vector<DemoMap>> g_undo, g_redo;
std::string g_editing;
int         g_mockup = 0;
std::string g_instanceKey;
std::string g_paramFilter;
bool        g_listening = false;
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
    g_listening = false;
    if (preset == "welcome") return;

    DemoMap a;
    a.match = "bx_console SSL 4000 G";
    a.shortLabel = "bx_4K G";
    a.uf1 = true;
    for (const char* p : kParams) a.params.push_back(p);
    a.snapshotTaken = true;
    a.instances = {"Track 1 'Vox Lead' / FX 2  'bx_console SSL 4000 G'", "Track 3 / FX 1  'bx_console SSL 4000 G'"};
    a.bound = {{7, "Fader Level"}, {12, "HPF"}, {15, "LPF"}, {18, "Dynamics In (+)"}, {19, "Comp Ratio"}, {20, "Comp Thr"}};
    a.captured[1] = true;
    DemoMap b;
    b.match = "Pro-C 2";
    b.shortLabel = "Pro-C 2";
    b.domain = 2;
    b.uf8 = true;
    b.isDefault = true;
    b.params = {"Bypass", "Threshold", "Ratio", "Attack", "Release", "Knee", "Range", "Mix", "Output Gain", "Gain Reduction"};
    b.bound = {{1, "Threshold"}, {2, "Ratio"}, {7, "V-Pot 1.1.3"}};
    b.grParam = 9;
    DemoMap c;
    c.match = "Delta Control 16";
    c.shortLabel = "Delta16";
    c.domain = 0;
    c.uf8 = true;
    g_maps = {a, b, c};
    g_editing = preset == "nolive" ? b.match : preset == "cold" ? c.match : a.match;
    g_listening = preset == "listen";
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
            for (const char* p : kParams) m->params.push_back(p);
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

ParamList paramList()
{
    ParamList l;
    const DemoMap* m = editing();
    if (!m) return l;
    l.hasSource = !m->instances.empty() || !m->params.empty();
    l.fromSnapshot = m->instances.empty();
    l.filter = g_paramFilter;
    l.listening = g_listening;
    l.hint = g_listening ? "Listening for: HF Gain\n  - click a parameter below, OR\n  - wiggle the control in the plug-in window"
                         : "Drag a param onto a slot, or click a slot to start listening.";
    for (int p = 0; p < static_cast<int>(m->params.size()); ++p) {
        const std::string& name = m->params[static_cast<size_t>(p)];
        if (isMidi(name) || (!g_paramFilter.empty() && !has(name, g_paramFilter))) continue;
        ParamRow r;
        r.param = p;
        r.label = "  " + paramLine(p, name);
        const auto it = m->bound.find(p);
        // The UF1 view marks only what is bound on the UF1: nothing, here.
        if (it != m->bound.end() && g_mockup != 2) r.where = "-> " + it->second;
        r.dragText = "param " + std::to_string(p) + "  " + name;
        l.rows.push_back(r);
    }
    return l;
}
void setParamFilter(const std::string& text) { g_paramFilter = cut(text, 63); }
void clickParam(int param)
{
    DemoMap* m = editing();
    if (!m || !g_listening || m->bound.count(param) || param < 0 || param >= static_cast<int>(m->params.size())) return;
    mark();
    editing()->bound[param] = "HF Gain";
    g_listening = false;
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
        for (const char* p : kParams) m.params.push_back(p);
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
        if (r.accepted && r.param >= 0) m->bound[r.param] = r.name;
    for (const AutoLearnRow& r : g_al.rows[kAlVpots])
        if (r.accepted) m->uf8 = true;
    g_al = {};
}
void autoLearnCancel() { g_al = {}; }

} // namespace uf8::fxlweb
