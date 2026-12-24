#pragma once
//
// The mapping exchange as the settings window sees it: what the server's
// answers are kept as, the two rules of showing them that are not the
// server's, and what a window may ask the exchange to do.
//
// The state, the requests and their answers live in ExchangeView.cpp (async,
// polled, so REAPER never waits on the network). The web window's pane
// (src/webui/Model_Exchange.cpp) asks through the functions at the end, so it
// runs without the network in tools/webui_demo and in the pane test. (The
// ImGui pane drew from the same state in ExchangeView.cpp; last in 4b4c03ff.)
//
#include <string>
#include <utility>
#include <vector>

namespace uf8::exchange {

// ---- the index and one plug-in's maps --------------------------------------
struct PluginRow {
    std::string slug, name, vendor, surfaces;
    int mapCount = 0, bestCoverage = 0, bestParamCoverage = -1;
};

struct MapRow {
    int id = 0;
    std::string author, surfaces, domain, description;
    int covN = 0, covD = 0, covPct = 0, works = 0;
    int paramN = -1, paramD = -1, paramPct = 0;   // paramD < 0 = not available
};

// ---- one map's detail: the control -> parameter mappings --------------------
struct CtrlCell { std::string control, param; bool bound = false; };
struct Section  { std::string name; int total = 0, hit = 0; std::vector<CtrlCell> cells; };
struct Uf8Vpot  { int faderBank = 0, vpotBank = 0, strip = 0; std::string label, param, mode; };
struct Uf8Strip { int faderBank = 0, strip = 0; std::string kind, param; };
struct ModBind  { std::string layer, control, param; };
struct ExtFunc  { std::string name, param; };   // UC1 EXT FUNCS (hidden BACK-menu)
// One bound UF1 plugin-mode position. kind is "vpot" or "softkey"; page/idx
// are derived server-side from the flat pos (4 per page, both streams).
struct Uf1Slot  { int pos = 0, page = 0, idx = 0; bool inverted = false;
                  std::string kind, label, param; };
struct MapDetail {
    int id = 0;
    std::string pluginName, vendor, surfaces, domain, author, description, licence;
    int covN = 0, covD = 0, covPct = 0;
    int paramN = -1, paramD = -1, paramPct = 0;   // paramD < 0 = not available
    bool isUf8 = false;
    int uf8Vpots = 0, uf8VpotSlots = 0, uf8Strips = 0, uf8StripSlots = 0;
    std::vector<Section> sections;
    std::vector<Uf8Vpot>  uf8VpotBindings;
    std::vector<Uf8Strip> uf8StripBindings;
    std::vector<std::pair<int, std::string>> alsoMapped;              // linkIdx, param
    std::vector<ModBind> modLayers;
    std::vector<ExtFunc> extFuncs;                                    // UC1 EXT FUNCS
    // The explicit UF1 layer. Carried for EVERY domain — a UC1+UF1 map keeps
    // its CS/BC domain, so gating this the way uf8 is gated would hide the
    // half the author meant to share. Empty = the map has no UF1 layer.
    std::vector<Uf1Slot> uf1Slots;
    // "Works for me" — the count everyone sees, and whether THIS account is
    // one of them. -1 means the server could not say because we sent no token,
    // which is NOT the same as "no": showing an un-pressed button to someone
    // with no credential would invite a click that can only fail.
    int works = 0;
    int worksMine = -1;
};

// How a UF8 V-Pot binding acts, as the detail names it.
inline const char* vpotModeTag(const std::string& m)
{
    if (m == "Toggle")    return "toggle";
    if (m == "StepCycle") return "step";
    return "turn";
}

// ⇨ THE UF8 AS A GRID. The UF8 is 8 channel strips side by side, shown one
// fader bank at a time (like the hardware's BANK button): strips are COLUMNS,
// the strip controls (Fader / Solo / Mute / Sel) the first rows, then one row
// per V-Pot bank that carries a binding. `has` says which fader banks carry
// anything at all.
struct Uf8Grid {
    const Uf8Strip* strip[2][8][4] = {};   // [fader bank][strip][0 fader, 1 solo, 2 cut, 3 sel]
    const Uf8Vpot*  vpot[2][8][8]  = {};   // [fader bank][V-Pot bank][strip]
    bool            has[2]         = {false, false};
};
inline Uf8Grid uf8Grid(const MapDetail& d)
{
    static const char* const kKinds[4] = {"fader", "solo", "cut", "sel"};
    Uf8Grid g;
    for (const auto& s : d.uf8StripBindings) {
        int ki = -1;
        for (int k = 0; k < 4; ++k)
            if (s.kind == kKinds[k]) { ki = k; break; }
        if (ki >= 0 && s.faderBank >= 0 && s.faderBank < 2 && s.strip >= 0 && s.strip < 8) g.strip[s.faderBank][s.strip][ki] = &s;
    }
    for (const auto& v : d.uf8VpotBindings)
        if (v.faderBank >= 0 && v.faderBank < 2 && v.vpotBank >= 0 && v.vpotBank < 8 && v.strip >= 0 && v.strip < 8)
            g.vpot[v.faderBank][v.vpotBank][v.strip] = &v;
    for (int fb = 0; fb < 2; ++fb)
        for (int s = 0; s < 8; ++s) {
            for (int k = 0; k < 4; ++k)
                if (g.strip[fb][s][k]) g.has[fb] = true;
            for (int vb = 0; vb < 8; ++vb)
                if (g.vpot[fb][vb][s]) g.has[fb] = true;
        }
    return g;
}

// ---- what a window shows and may ask for (the web settings window) ----------
// Main thread only. The lists are the exchange's own, valid until the next call.
struct Shown {
    bool        showSettings = false;
    std::string apiUrl;
    bool        hasToken = false;   // ⛔ the token itself never leaves the extension
    bool        linking = false;
    std::string linkUserCode;       // the short code a human types; the device code stays inside
    bool        linkCanReopen = false;
    std::string linkStatus;
    int         linkColor = 0;      // 0xRRGGBBAA as the ImGui pane colours it, 0 = plain
    bool        healthBusy = false;
    std::string healthResult;
    int         healthColor = 0;

    int         view = 0;           // 0 the index, 1 one plug-in's maps, 2 one map
    std::string search, sort;
    bool        sortAsc = true;
    bool        listBusy = false;
    std::string listError;
    const std::vector<PluginRow>* plugins = nullptr;

    std::string pluginSlug, pluginName, pluginVendor, pluginError;
    bool        pluginBusy = false;
    const std::vector<MapRow>* maps = nullptr;

    const MapDetail* map = nullptr;
    std::string mapError;
    bool        mapBusy = false;
    int         uf8FaderSel = 0;
    bool        downloading = false;
    std::string installStatus;
    int         installColor = 0;
    bool        pendingClash = false;   // the user has a map of their own for this plug-in
    bool        worksBusy = false;
    std::string worksStatus;
    int         worksColor = 0;
    std::string worksVersion;
};

// Collects what the requests brought since the last call and starts what is
// due (the first list, a search a beat after the last key). Once per state.
void  pump();
Shown shown();

void toggleSettings();
void setApiUrl(const std::string& url);
void setToken(const std::string& token);
void linkStart();
void linkReopen();
void linkCancel();
void testConnection();
void setSearch(const std::string& text);
void refresh();
void sortBy(const std::string& key);   // "name", "vendor", "maps", "coverage"; again = the other way
void choosePlugin(const std::string& slug);
void chooseMap(int mapId);
void back();
void install();
void resolveInstallClash(bool replaceMine);
void worksToggle();
void setWorksVersion(const std::string& version);
void setUf8FaderBank(int fb);

} // namespace uf8::exchange
