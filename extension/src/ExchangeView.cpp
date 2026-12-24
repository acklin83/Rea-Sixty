// The mapping exchange (api.reasixty.com) from inside REAPER: browse plug-in
// maps, download and install, and upload your own. Talks to the API through
// reasixty::http (async, polled once per tick of the pane so REAPER never
// blocks on the network). Base URL and the device token persist to ExtState.
// What the pane shows and does is in ExchangeTypes.h; the web settings
// window's pane (webui/Model_Exchange.cpp) is its face. (The ImGui pane that
// was drawn from here, ExchangeView::draw, went with the ImGui settings
// window; last in 4b4c03ff.)
#include "ExchangeTypes.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

// REAPER host API — GetExtState / SetExtState for the persisted settings.
#include "reaper_plugin_functions.h"

#include "HttpClient.h"
#include "UserPluginCatalog.h"
#include "WDL/jsonparse.h"
#include "JsonTree.h"

// jsonparse.h drags in wdlcstring.h, which on MSVC does `#define snprintf
// WDL_snprintf` to paper over pre-2015 MSVC's non-terminating _snprintf. Every
// `std::snprintf` below that point then macro-expands to `std::WDL_snprintf`,
// which does not exist — the Windows build died on 21 of them. We build with
// MSVC 2022, whose std::snprintf is conforming, so drop the shim in this TU.
// No other file hits this: it is the only one that includes jsonparse.h.
#ifdef snprintf
#undef snprintf
#endif

// Defined in main.cpp. Declared here rather than in a header for the same
// reason ManualView.cpp and SettingsScreen.cpp do it: one free function, no
// header worth creating for it.
void reasixty_openUrl(const char* url);

namespace uf8 {
namespace {

namespace up = uf8::user_plugins;
namespace http = reasixty::http;

// The types the answers are kept as, and the rules of showing them that the web
// window shares (ExchangeTypes.h).
using exchange::CtrlCell;
using exchange::ExtFunc;
using exchange::MapDetail;
using exchange::MapRow;
using exchange::ModBind;
using exchange::PluginRow;
using exchange::Section;
using exchange::Uf1Slot;
using exchange::Uf8Strip;
using exchange::Uf8Vpot;

constexpr const char* kExtSection  = "rea_sixty";
constexpr const char* kKeyApiUrl   = "exchange_api_url";
constexpr const char* kKeyApiToken = "exchange_token";
// Production exchange. Shipped users never touch the URL field — it must point
// at the live server, not a dev loopback nobody is running. For local testing,
// set exchange_api_url to http://127.0.0.1:8010 in Settings → Exchange.
constexpr const char* kDefaultApiUrl = "https://api.reasixty.com";

char g_apiUrl[512] = {0};
char g_token[256]  = {0};
char g_search[128] = {0};
bool g_loaded      = false;
bool g_showSettings = false;

// Live search: refetch a short beat after the last keystroke, not on Enter.
bool g_searchDirty = false;
std::chrono::steady_clock::time_point g_searchDirtyAt;

// Sort, driven by the index table's clickable headers.
std::string g_sort = "name";
bool        g_sortAsc = true;
bool        g_sortPending = false;   // a header changed the sort; refetch when free

// ---- connection test ------------------------------------------------------
uint64_t    g_healthReq = 0;
std::string g_healthResult;
int         g_healthColor = 0;

// ---- browse ---------------------------------------------------------------
enum class View { List, Plugin, Map };
View g_view = View::List;

std::vector<PluginRow> g_plugins;
uint64_t    g_listReq = 0;
std::string g_listError;
bool        g_listedOnce = false;

std::string g_pluginSlug, g_pluginName, g_pluginVendor;
std::vector<MapRow> g_maps;
uint64_t    g_pluginReq = 0;
std::string g_pluginError;

// ---- one map's detail (screen 3): the control -> parameter mappings --------
MapDetail   g_mapDetail;
uint64_t    g_mapReq = 0;
std::string g_mapError;
int         g_uf8FaderSel = 0;   // which fader bank the UF8 view shows

// ---- install --------------------------------------------------------------
uint64_t    g_dlReq = 0;
int         g_dlMapId = 0;
std::string g_installStatus;
int         g_installColor = 0;
up::MapShare g_pendingInstall;     // downloaded, awaiting a replace-confirm
bool        g_pendingClash = false;
std::string g_pendingClashWith;   // the user's own map that install would replace

// ---- "works for me" -------------------------------------------------------
// The only write the browse surface performs. It needs the upload token: the
// API accepts a session cookie OR a bearer token, and an ImGui window has no
// cookies.
uint64_t    g_worksReq = 0;
bool        g_worksUndo = false;          // which way the in-flight call goes
std::string g_worksStatus;
int         g_worksColor = 0;
char        g_worksVersion[64] = {0};     // plug-in version being confirmed

// ---- linking this machine -------------------------------------------------
// The extension cannot run a browser, so it cannot sign in. It asks the server
// for a grant, shows a short code, and collects the token itself once a human
// has approved it somewhere they ARE signed in. Nothing is copied by hand and
// no credential is ever mailed.
uint64_t    g_linkStartReq = 0;
uint64_t    g_linkPollReq  = 0;
std::string g_linkDeviceCode;             // secret; never shown on screen
std::string g_linkUserCode;               // short; the whole point of showing it
std::string g_linkUrl;
std::string g_linkStatus;
int         g_linkColor = 0;
std::chrono::steady_clock::time_point g_linkNextPoll;
std::chrono::steady_clock::time_point g_linkExpires;
bool        g_linking = false;

void loadOnce() {
    if (g_loaded) return;
    g_loaded = true;
    const char* url = GetExtState(kExtSection, kKeyApiUrl);
    snprintf(g_apiUrl, sizeof(g_apiUrl), "%s", (url && *url) ? url : kDefaultApiUrl);
    const char* tok = GetExtState(kExtSection, kKeyApiToken);
    snprintf(g_token, sizeof(g_token), "%s", tok ? tok : "");
}

std::string baseUrl() {
    std::string s = g_apiUrl;
    while (!s.empty() && s.back() == '/') s.pop_back();
    return s;
}

// --- tiny JSON readers over wdl_json ---------------------------------------
std::string jstr(wdl_json_element* o, const char* k) {
    if (!o) return "";
    auto* v = o->get_item_by_name(k);
    if (!v) return "";
    const char* s = v->get_string_value(true);
    if (!s) return "";
    // A JSON null arrives as the UNQUOTED literal "null" (m_value_string=false),
    // NOT as an absent field or an empty string — wdl_json has no is_null(). Left
    // as "null" it defeats every `.empty()`/`jint` guard downstream: atoi("null")
    // is 0, so a null bestParamCoverage rendered as "0%" on the plug-in index
    // instead of "—" (Frank's UF8-only "delta 16" map, 2026-07-21). A genuine
    // quoted "null" string keeps m_value_string=true and is preserved.
    if (!v->m_value_string && std::strcmp(s, "null") == 0) return "";
    return std::string(s);
}
int jint(wdl_json_element* o, const char* k) {
    std::string s = jstr(o, k);
    return s.empty() ? 0 : std::atoi(s.c_str());
}
bool jbool(wdl_json_element* o, const char* k) {
    return jstr(o, k) == "true";
}
std::string jarrjoin(wdl_json_element* o, const char* k, const char* sep) {
    auto* a = o ? o->get_item_by_name(k) : nullptr;
    if (!a || !a->is_array() || !a->m_array) return "";
    std::string out;
    for (int i = 0; i < a->m_array->GetSize(); ++i) {
        auto* e = a->enum_item(i);
        const char* s = e ? e->get_string_value(true) : nullptr;
        if (!s) continue;
        if (!out.empty()) out += sep;
        out += s;
    }
    return out;
}

// URL-encode the few characters a plug-in search or slug can carry.
std::string urlEncode(const std::string& in) {
    static const char* hex = "0123456789ABCDEF";
    std::string out;
    for (unsigned char c : in) {
        if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') out += (char)c;
        else { out += '%'; out += hex[c >> 4]; out += hex[c & 0xF]; }
    }
    return out;
}

// ---- fetch starters -------------------------------------------------------
void fetchList() {
    if (g_listReq) return;
    g_listError.clear();
    std::string url = baseUrl() + "/v1/plugins?pageSize=200";
    if (g_search[0]) url += "&search=" + urlEncode(g_search);
    url += "&sort=" + g_sort + "&dir=" + (g_sortAsc ? "asc" : "desc");
    g_listReq = http::begin("GET", url);
    if (!g_listReq) g_listError = "Bad server URL.";
    g_listedOnce = true;
}

void openPlugin(const std::string& slug) {
    if (g_pluginReq) return;
    g_pluginSlug = slug;
    g_pluginName.clear();
    g_maps.clear();
    g_pluginError.clear();
    g_installStatus.clear();
    g_view = View::Plugin;
    g_pluginReq = http::begin("GET", baseUrl() + "/v1/plugins/" + urlEncode(slug));
    if (!g_pluginReq) g_pluginError = "Bad server URL.";
}

void openMap(int mapId) {
    if (g_mapReq) return;
    g_mapDetail = MapDetail{};
    g_worksStatus.clear();
    g_worksColor = 0;
    g_mapError.clear();
    g_installStatus.clear();
    g_pendingClash = false;
    g_pendingClashWith.clear();
    g_uf8FaderSel = 0;               // start on fader bank 1 for each map
    g_view = View::Map;
    g_mapReq = http::begin("GET", baseUrl() + "/v1/maps/" + std::to_string(mapId));
    if (!g_mapReq) g_mapError = "Bad server URL.";
}

void startInstall(int mapId) {
    if (g_dlReq) return;
    g_installStatus.clear();
    g_installColor = 0;
    g_pendingClash = false;
    g_pendingClashWith.clear();
    g_dlMapId = mapId;
    g_dlReq = http::begin("GET", baseUrl() + "/v1/maps/" + std::to_string(mapId) + "/download");
    if (!g_dlReq) { g_installStatus = "Bad server URL."; g_installColor = 0xCC4444FF; }
}

// Actually apply a downloaded map to the catalog.
// Confirm (or withdraw) "this mapping works for me". `undo` sends DELETE.
//
// The version is optional and is the entire point of the feature: with a
// handful of votes a star average is noise, while "worked on 2.1.4" is what
// actually helps the next person. It is typed rather than detected — REAPER
// exposes no plug-in version string, and inventing one would be worse than
// leaving it blank.
// Ask the server for a grant. The reply carries a short code for the human and
// a long one for us; only the short one ever appears on screen.
void startLink() {
    if (g_linkStartReq || g_linkPollReq) return;
    g_linkStatus.clear();
    g_linkColor = 0;
    g_linkUserCode.clear();
    g_linkDeviceCode.clear();
    g_linkUrl.clear();

    const std::vector<std::string> headers = { "Content-Type: application/json" };
    g_linkStartReq = http::begin("POST", baseUrl() + "/auth/device/start",
                                 headers, "{\"label\":\"REAPER\"}");
    if (!g_linkStartReq) {
        g_linkStatus = "Bad server URL.";
        g_linkColor = 0xCC4444FF;
        return;
    }
    g_linking = true;
    g_linkStatus = "Asking the server…";
}

void stopLink(const std::string& msg, int color) {
    if (g_linkPollReq)  { http::cancel(g_linkPollReq);  g_linkPollReq = 0; }
    if (g_linkStartReq) { http::cancel(g_linkStartReq); g_linkStartReq = 0; }
    g_linking = false;
    g_linkDeviceCode.clear();
    g_linkUserCode.clear();
    g_linkUrl.clear();
    g_linkStatus = msg;
    g_linkColor = color;
}

void pumpLinkStart() {
    if (!g_linkStartReq) return;
    http::Response r;
    if (!http::poll(g_linkStartReq, r)) return;
    g_linkStartReq = 0;

    if (!r.error.empty()) { stopLink("Could not reach the server: " + r.error, 0xCC4444FF); return; }
    if (r.status != 200)  { stopLink("Server returned HTTP " + std::to_string(r.status), 0xCC4444FF); return; }

    wdl_json_parser p;
    wdl_json_element* root = p.parse(r.body.c_str(), (int)r.body.size());
    JsonTreeGuard rootGuard{p, root};
    if (!root || !root->is_object()) { stopLink("Bad response from server.", 0xCC4444FF); return; }

    g_linkDeviceCode = jstr(root, "deviceCode");
    g_linkUserCode   = jstr(root, "userCode");
    g_linkUrl        = jstr(root, "verificationUriComplete");
    const int ttl    = jint(root, "expiresIn");
    if (g_linkDeviceCode.empty() || g_linkUserCode.empty()) {
        stopLink("Bad response from server.", 0xCC4444FF);
        return;
    }

    const auto nowT = std::chrono::steady_clock::now();
    g_linkExpires  = nowT + std::chrono::seconds(ttl > 0 ? ttl : 600);
    g_linkNextPoll = nowT;                 // first poll immediately
    g_linkStatus   = "Waiting for you to approve it in the browser…";
    g_linkColor    = 0;

    if (!g_linkUrl.empty()) reasixty_openUrl(g_linkUrl.c_str());
}

// Poll on a timer rather than every frame: the UI runs at REAPER's timer rate,
// and hammering the endpoint would be both rude and rate-limited.
void pumpLink() {
    pumpLinkStart();
    if (!g_linking || g_linkDeviceCode.empty()) return;

    const auto nowT = std::chrono::steady_clock::now();
    if (nowT >= g_linkExpires) {
        stopLink("That code expired. Start again.", 0xCC4444FF);
        return;
    }

    if (!g_linkPollReq) {
        if (nowT < g_linkNextPoll) return;
        const std::vector<std::string> headers = { "Content-Type: application/json" };
        g_linkPollReq = http::begin("POST", baseUrl() + "/auth/device/poll", headers,
                                    "{\"deviceCode\":\"" + g_linkDeviceCode + "\"}");
        g_linkNextPoll = nowT + std::chrono::seconds(2);
        return;
    }

    http::Response r;
    if (!http::poll(g_linkPollReq, r)) return;
    g_linkPollReq = 0;

    if (!r.error.empty()) return;          // transient; the next tick retries

    wdl_json_parser p;
    wdl_json_element* root = p.parse(r.body.c_str(), (int)r.body.size());
    JsonTreeGuard rootGuard{p, root};
    const std::string state = (root && root->is_object()) ? jstr(root, "status") : "";

    if (state == "pending") return;
    if (state == "denied")  { stopLink("Refused in the browser.", 0xCC4444FF); return; }
    if (state == "expired") { stopLink("That code expired. Start again.", 0xCC4444FF); return; }
    if (state != "ok") {
        stopLink("Linking failed (HTTP " + std::to_string(r.status) + ").", 0xCC4444FF);
        return;
    }

    const std::string token = jstr(root, "token");
    if (token.empty()) { stopLink("The server sent no token.", 0xCC4444FF); return; }

    snprintf(g_token, sizeof(g_token), "%s", token.c_str());
    SetExtState(kExtSection, kKeyApiToken, g_token, true);

    const std::string who = jstr(root, "displayName");
    stopLink(who.empty() ? "Linked. You can upload now."
                         : "Linked as " + who + ". You can upload now.", 0);
}

void toggleWorks(int mapId, bool undo) {
    if (g_worksReq) return;
    g_worksStatus.clear();
    g_worksColor = 0;

    if (!g_token[0]) {
        g_worksStatus = "Paste your device token under \"Server settings\" first.";
        g_worksColor = 0xCC4444FF;
        return;
    }

    const std::vector<std::string> headers = {
        std::string("Authorization: Bearer ") + g_token,
        "Content-Type: application/json",
    };
    const std::string url = baseUrl() + "/v1/maps/" + std::to_string(mapId) + "/works";

    std::string body;
    if (!undo) {
        // Hand-built rather than pulled in a JSON writer for one field. The
        // version is user text, so the quotes and backslashes it may contain
        // have to be escaped or the request is malformed.
        std::string v;
        for (const char* c = g_worksVersion; *c; ++c) {
            if (*c == '"' || *c == '\\') v += '\\';
            if ((unsigned char)*c >= 0x20) v += *c;
        }
        body = "{\"pluginVersion\":\"" + v + "\"}";
    }

    g_worksUndo = undo;
    g_worksReq = http::begin(undo ? "DELETE" : "POST", url, headers, body);
    if (!g_worksReq) {
        g_worksStatus = "Bad server URL.";
        g_worksColor = 0xCC4444FF;
    }
}

// `replacing` is the match string of the user's own map this install was
// confirmed to replace — empty when there was nothing to replace. ⛔ upsert
// alone is not enough: it keys on the INCOMING match, and a map that clashes by
// overlap is spelled differently by definition, so the one being replaced would
// simply stay next to it and, being broader, could keep winning the lookup
// (Frank 2026-09-16). "Replace mine" has to mean gone.
void applyInstall(up::MapShare&& share, const std::string& replacing = {}) {
    if (uf8::lookupBuiltinByKey(share.map.pluginKey)) {
        g_installStatus = "Can't install \"" + share.map.match + "\": it is a built-in mapping.";
        g_installColor = 0xCC4444FF;
        return;
    }
    if (!replacing.empty()) up::removeByMatch(replacing);
    // The map's name is the editor's key: a different plug-in that happens to
    // carry the same name (VST3 and CLAP of one product) must not be replaced.
    share.map.match = up::uniqueMatch(share.map.match);
    const std::string match = share.map.match;
    up::upsert(std::move(share.map));
    switch (up::save()) {
        case up::SaveResult::Ok:
            g_installStatus = "Installed \"" + match + "\".";
            g_installColor = 0x44AA44FF;
            break;
        case up::SaveResult::IoError:
            g_installStatus = "Installed in memory, but the catalog file could not be written.";
            g_installColor = 0xCC8844FF;
            break;
    }
}

// ---- per-frame pumps ------------------------------------------------------
void pumpHealth() {
    if (!g_healthReq) return;
    http::Response r;
    if (!http::poll(g_healthReq, r)) return;
    g_healthReq = 0;
    if (!r.error.empty())      { g_healthResult = "Could not reach the server: " + r.error; g_healthColor = 0xCC4444FF; }
    else if (r.status == 200)  { g_healthResult = "Connected — server is up.";               g_healthColor = 0x44AA44FF; }
    else                       { g_healthResult = "Server answered with HTTP " + std::to_string(r.status); g_healthColor = 0xCC8844FF; }
}

void pumpList() {
    if (!g_listReq) return;
    http::Response r;
    if (!http::poll(g_listReq, r)) return;
    g_listReq = 0;
    if (!r.error.empty()) { g_listError = "Could not reach the server: " + r.error; return; }
    if (r.status != 200)  { g_listError = "Server returned HTTP " + std::to_string(r.status); return; }
    wdl_json_parser p;
    wdl_json_element* root = p.parse(r.body.c_str(), (int)r.body.size());
    JsonTreeGuard rootGuard{p, root};
    if (!root || !root->is_object()) { g_listError = "Bad response from server."; return; }
    auto* rows = root->get_item_by_name("rows");
    g_plugins.clear();
    if (rows && rows->is_array() && rows->m_array) {
        for (int i = 0; i < rows->m_array->GetSize(); ++i) {
            wdl_json_element* o = rows->enum_item(i);
            if (!o || !o->is_object()) continue;
            PluginRow pr;
            pr.slug     = jstr(o, "slug");
            pr.name     = jstr(o, "name");
            pr.vendor   = jstr(o, "vendor");
            pr.surfaces = jarrjoin(o, "surfaces", "+");
            pr.mapCount = jint(o, "mapCount");
            pr.bestCoverage = jint(o, "bestCoverage");
            // null when no map carries a functional param count (pre-v3).
            pr.bestParamCoverage = jstr(o, "bestParamCoverage").empty()
                                 ? -1 : jint(o, "bestParamCoverage");
            g_plugins.push_back(std::move(pr));
        }
    }
}

void pumpPlugin() {
    if (!g_pluginReq) return;
    http::Response r;
    if (!http::poll(g_pluginReq, r)) return;
    g_pluginReq = 0;
    if (!r.error.empty()) { g_pluginError = "Could not reach the server: " + r.error; return; }
    if (r.status != 200)  { g_pluginError = "Server returned HTTP " + std::to_string(r.status); return; }
    wdl_json_parser p;
    wdl_json_element* root = p.parse(r.body.c_str(), (int)r.body.size());
    JsonTreeGuard rootGuard{p, root};
    if (!root || !root->is_object()) { g_pluginError = "Bad response from server."; return; }
    g_pluginName   = jstr(root, "name");
    g_pluginVendor = jstr(root, "vendor");
    g_maps.clear();
    auto* maps = root->get_item_by_name("maps");
    if (maps && maps->is_array() && maps->m_array) {
        for (int i = 0; i < maps->m_array->GetSize(); ++i) {
            wdl_json_element* o = maps->enum_item(i);
            if (!o || !o->is_object()) continue;
            MapRow mr;
            mr.id          = jint(o, "id");
            mr.author      = jstr(o, "author");
            mr.surfaces    = jstr(o, "surfaces");
            mr.domain      = jstr(o, "domain");
            mr.description = jstr(o, "description");
            auto* cov = o->get_item_by_name("coverage");
            mr.covN   = jint(cov, "n");
            mr.covD   = jint(cov, "d");
            mr.covPct = jint(cov, "pct");
            if (auto* pc = o->get_item_by_name("paramCoverage"); pc && pc->is_object()) {
                mr.paramN = jint(pc, "n"); mr.paramD = jint(pc, "d"); mr.paramPct = jint(pc, "pct");
            }
            mr.works  = jint(o, "works");
            g_maps.push_back(std::move(mr));
        }
    }
}

void pumpMap() {
    if (!g_mapReq) return;
    http::Response r;
    if (!http::poll(g_mapReq, r)) return;
    g_mapReq = 0;
    if (!r.error.empty()) { g_mapError = "Could not reach the server: " + r.error; return; }
    if (r.status != 200)  { g_mapError = "Server returned HTTP " + std::to_string(r.status); return; }
    wdl_json_parser p;
    wdl_json_element* root = p.parse(r.body.c_str(), (int)r.body.size());
    JsonTreeGuard rootGuard{p, root};
    if (!root || !root->is_object()) { g_mapError = "Bad response from server."; return; }

    MapDetail d;
    d.id       = jint(root, "id");
    if (auto* pl = root->get_item_by_name("plugin")) d.pluginName = jstr(pl, "name");
    d.vendor   = jstr(root, "vendor");
    d.surfaces = jstr(root, "surfaces");
    d.domain   = jstr(root, "domain");
    d.author   = jstr(root, "author");
    d.description = jstr(root, "description");
    d.licence  = jstr(root, "licence");
    if (auto* cov = root->get_item_by_name("coverage")) {
        d.covN = jint(cov, "n"); d.covD = jint(cov, "d"); d.covPct = jint(cov, "pct");
    }
    if (auto* pc = root->get_item_by_name("paramCoverage"); pc && pc->is_object()) {
        d.paramN = jint(pc, "n"); d.paramD = jint(pc, "d"); d.paramPct = jint(pc, "pct");
    }
    d.works = jint(root, "works");
    // worksMine is a TRISTATE and the JSON carries it as true / false / null.
    // wdl_json has no is_null(): m_value holds the raw token, so a JSON null
    // reads back as the literal string "null". Matching on the three spellings
    // is the whole check — jbool() alone would fold null into false and offer
    // an un-pressed button to someone with no token, i.e. a guaranteed 401.
    const std::string wm = jstr(root, "worksMine");
    if      (wm == "true")  d.worksMine = 1;
    else if (wm == "false") d.worksMine = 0;
    else                    d.worksMine = -1;   // "null", or the field is absent
    if (auto* u = root->get_item_by_name("uf8"); u && u->is_object()) {
        d.isUf8 = true;
        d.uf8Vpots = jint(u, "vpots"); d.uf8VpotSlots = jint(u, "vpotSlots");
        d.uf8Strips = jint(u, "strips"); d.uf8StripSlots = jint(u, "stripSlots");
        if (auto* vb = u->get_item_by_name("vpotBindings"); vb && vb->is_array() && vb->m_array) {
            for (int i = 0; i < vb->m_array->GetSize(); ++i) {
                wdl_json_element* o = vb->enum_item(i);
                if (!o || !o->is_object()) continue;
                Uf8Vpot v;
                v.faderBank = jint(o, "faderBank"); v.vpotBank = jint(o, "vpotBank");
                v.strip = jint(o, "strip"); v.label = jstr(o, "label"); v.param = jstr(o, "param");
                v.mode = jstr(o, "mode");
                d.uf8VpotBindings.push_back(std::move(v));
            }
        }
        if (auto* sb = u->get_item_by_name("stripBindings"); sb && sb->is_array() && sb->m_array) {
            for (int i = 0; i < sb->m_array->GetSize(); ++i) {
                wdl_json_element* o = sb->enum_item(i);
                if (!o || !o->is_object()) continue;
                Uf8Strip s;
                s.faderBank = jint(o, "faderBank"); s.strip = jint(o, "strip");
                s.kind = jstr(o, "kind"); s.param = jstr(o, "param");
                d.uf8StripBindings.push_back(std::move(s));
            }
        }
    }
    if (auto* u1 = root->get_item_by_name("uf1"); u1 && u1->is_array() && u1->m_array) {
        for (int i = 0; i < u1->m_array->GetSize(); ++i) {
            wdl_json_element* o = u1->enum_item(i);
            if (!o || !o->is_object()) continue;
            Uf1Slot u;
            u.kind  = jstr(o, "kind");
            u.pos   = jint(o, "pos");
            u.page  = jint(o, "page");
            u.idx   = jint(o, "idx");
            u.label = jstr(o, "label");
            u.param = jstr(o, "param");
            u.inverted = jstr(o, "inverted") == "true";
            d.uf1Slots.push_back(std::move(u));
        }
    }
    if (auto* secs = root->get_item_by_name("sections"); secs && secs->is_array() && secs->m_array) {
        for (int i = 0; i < secs->m_array->GetSize(); ++i) {
            wdl_json_element* so = secs->enum_item(i);
            if (!so || !so->is_object()) continue;
            Section s;
            s.name  = jstr(so, "name");
            s.total = jint(so, "total");
            s.hit   = jint(so, "hit");
            if (auto* cells = so->get_item_by_name("cells"); cells && cells->is_array() && cells->m_array) {
                for (int j = 0; j < cells->m_array->GetSize(); ++j) {
                    wdl_json_element* co = cells->enum_item(j);
                    if (!co || !co->is_object()) continue;
                    CtrlCell c;
                    c.control = jstr(co, "name");
                    c.param   = jstr(co, "param");
                    c.bound   = jbool(co, "bound");
                    s.cells.push_back(std::move(c));
                }
            }
            d.sections.push_back(std::move(s));
        }
    }
    if (auto* am = root->get_item_by_name("alsoMapped"); am && am->is_array() && am->m_array) {
        for (int i = 0; i < am->m_array->GetSize(); ++i) {
            wdl_json_element* o = am->enum_item(i);
            if (!o || !o->is_object()) continue;
            d.alsoMapped.emplace_back(jint(o, "linkIdx"), jstr(o, "param"));
        }
    }
    if (auto* ml = root->get_item_by_name("modifierLayers"); ml && ml->is_array() && ml->m_array) {
        for (int i = 0; i < ml->m_array->GetSize(); ++i) {
            wdl_json_element* o = ml->enum_item(i);
            if (!o || !o->is_object()) continue;
            ModBind mb;
            mb.layer = jstr(o, "layer");
            mb.control = jstr(o, "control");
            mb.param = jstr(o, "param");
            d.modLayers.push_back(std::move(mb));
        }
    }
    if (auto* ef = root->get_item_by_name("extFuncs"); ef && ef->is_array() && ef->m_array) {
        for (int i = 0; i < ef->m_array->GetSize(); ++i) {
            wdl_json_element* o = ef->enum_item(i);
            if (!o || !o->is_object()) continue;
            d.extFuncs.push_back({ jstr(o, "name"), jstr(o, "param") });
        }
    }
    g_mapDetail = std::move(d);
}

void pumpWorks() {
    if (!g_worksReq) return;
    http::Response r;
    if (!http::poll(g_worksReq, r)) return;
    g_worksReq = 0;

    if (!r.error.empty()) {
        g_worksStatus = "Could not reach the server: " + r.error;
        g_worksColor = 0xCC4444FF;
        return;
    }
    if (r.status == 401) {
        g_worksStatus = "That device token was refused. Check it under \"Server settings\".";
        g_worksColor = 0xCC4444FF;
        return;
    }
    if (r.status == 403) {
        g_worksStatus = "This account cannot post.";
        g_worksColor = 0xCC4444FF;
        return;
    }
    if (r.status != 200) {
        g_worksStatus = "Server returned HTTP " + std::to_string(r.status);
        g_worksColor = 0xCC4444FF;
        return;
    }

    // The reply carries the fresh count, so the screen updates without
    // refetching the whole map.
    wdl_json_parser p;
    wdl_json_element* root = p.parse(r.body.c_str(), (int)r.body.size());
    JsonTreeGuard rootGuard{p, root};
    if (root && root->is_object()) g_mapDetail.works = jint(root, "worksCount");
    g_mapDetail.worksMine = g_worksUndo ? 0 : 1;

    g_worksStatus = g_worksUndo ? "Withdrawn." : "Thanks — noted.";
    g_worksColor = 0;
}

void pumpDownload() {
    if (!g_dlReq) return;
    http::Response r;
    if (!http::poll(g_dlReq, r)) return;
    g_dlReq = 0;
    if (!r.error.empty()) { g_installStatus = "Download failed: " + r.error; g_installColor = 0xCC4444FF; return; }
    if (r.status != 200)  { g_installStatus = "Download failed: HTTP " + std::to_string(r.status); g_installColor = 0xCC4444FF; return; }

    up::MapShare share;
    std::string err;
    if (!up::importMapFromString(r.body, share, &err)) {
        g_installStatus = "Not a valid mapping: " + err;
        g_installColor = 0xCC4444FF;
        return;
    }
    // Replacing an existing user map wholesale is the user's call.
    // ⛔ TWO MAPS CLASH WHEN THEY DRIVE THE SAME PLUG-IN: the same plug-in key
    // (Frank 2026-12-09). A file from before keys carries none; it clashes with
    // a map whose old name rule overlaps its name, the rule it will be adopted
    // by, so "Replace mine" still means gone (Frank 2026-09-16: "sagt, er hätte
    // sie geladen, ist aber noch die alte drauf").
    std::string clashWith;  // also the map "Replace mine" has to remove
    for (const auto& m : up::get().maps) {
        if (!share.map.pluginKey.empty()) {
            if (m.pluginKey == share.map.pluginKey) { clashWith = m.match; break; }
            continue;
        }
        const std::string& in = share.map.legacyMatch.empty() ? share.map.match
                                                              : share.map.legacyMatch;
        const std::string& mine = !m.originalName.empty() ? m.originalName
                                : !m.legacyMatch.empty()  ? m.legacyMatch : m.match;
        if (in.empty() || mine.empty()) continue;
        if (mine.find(in) != std::string::npos || in.find(mine) != std::string::npos) {
            clashWith = m.match;
            break;
        }
    }
    if (!clashWith.empty()) {
        g_pendingInstall = std::move(share);
        g_pendingClash = true;
        g_pendingClashWith = clashWith;
        g_installStatus = "You already have a mapping for \"" + clashWith + "\".";
        g_installColor = 0xCC8844FF;
    } else {
        applyInstall(std::move(share));
    }
}

// Everything the requests brought since the last frame. Both windows.
void pumpAll() {
    loadOnce();
    pumpHealth();
    pumpList();
    pumpPlugin();
    pumpMap();
    pumpDownload();
    pumpWorks();
    pumpLink();
}

// Live search: refetch a short beat after the last keystroke; and a header
// click that changed the sort refetches as soon as no request is in flight.
void pumpSearch() {
    if (g_searchDirty && !g_listReq) {
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - g_searchDirtyAt).count();
        if (ms >= 180) { g_searchDirty = false; fetchList(); }
    }
    if (g_sortPending && !g_listReq) { g_sortPending = false; fetchList(); }
}

void startHealth() {
    g_healthResult.clear();
    g_healthReq = http::begin("GET", baseUrl() + "/health");
    if (!g_healthReq) { g_healthResult = "Bad server URL."; g_healthColor = 0xCC4444FF; }
}

// The user has a map of their own for the plug-in being installed: replace it
// (no undo) or keep it.
void resolveClash(bool replace) {
    g_pendingClash = false;
    if (replace) applyInstall(std::move(g_pendingInstall), g_pendingClashWith);
    else         g_installStatus.clear();
    g_pendingInstall = up::MapShare();
    g_pendingClashWith.clear();
}

// A header of the index: the same again turns the order, another starts ascending.
void sortByKey(const std::string& key) {
    if (g_sort == key) g_sortAsc = !g_sortAsc;
    else { g_sort = key; g_sortAsc = true; }
    g_sortPending = true;
}

} // namespace

// ---- for the web settings window (ExchangeTypes.h) --------------------------
// The same state, the same requests. What the ImGui pane did inside its draw
// functions, as functions.
namespace exchange {

void pump()
{
    pumpAll();
    if (!g_listedOnce && !g_listReq) fetchList();
    pumpSearch();
}

Shown shown()
{
    Shown v;
    v.showSettings  = g_showSettings;
    v.apiUrl        = g_apiUrl;
    v.hasToken      = g_token[0] != 0;
    v.linking       = g_linking;
    v.linkUserCode  = g_linkUserCode;
    v.linkCanReopen = !g_linkUrl.empty();
    v.linkStatus    = g_linkStatus;
    v.linkColor     = g_linkColor;
    v.healthBusy    = g_healthReq != 0;
    v.healthResult  = g_healthResult;
    v.healthColor   = g_healthColor;

    v.view      = (g_view == View::List) ? 0 : (g_view == View::Plugin) ? 1 : 2;
    v.search    = g_search;
    v.sort      = g_sort;
    v.sortAsc   = g_sortAsc;
    v.listBusy  = g_listReq != 0;
    v.listError = g_listError;
    v.plugins   = &g_plugins;

    v.pluginSlug   = g_pluginSlug;
    v.pluginName   = g_pluginName;
    v.pluginVendor = g_pluginVendor;
    v.pluginError  = g_pluginError;
    v.pluginBusy   = g_pluginReq != 0;
    v.maps         = &g_maps;

    v.map           = &g_mapDetail;
    v.mapError      = g_mapError;
    v.mapBusy       = g_mapReq != 0;
    v.uf8FaderSel   = g_uf8FaderSel;
    v.downloading   = g_dlReq != 0;
    v.installStatus = g_installStatus;
    v.installColor  = g_installColor;
    v.pendingClash  = g_pendingClash;
    v.worksBusy     = g_worksReq != 0;
    v.worksStatus   = g_worksStatus;
    v.worksColor    = g_worksColor;
    v.worksVersion  = g_worksVersion;
    return v;
}

void toggleSettings() { g_showSettings = !g_showSettings; }

void setApiUrl(const std::string& url)
{
    snprintf(g_apiUrl, sizeof(g_apiUrl), "%s", url.c_str());
    SetExtState(kExtSection, kKeyApiUrl, g_apiUrl, true);
}

void setToken(const std::string& token)
{
    snprintf(g_token, sizeof(g_token), "%s", token.c_str());
    SetExtState(kExtSection, kKeyApiToken, g_token, true);
}

void linkStart() { if (!g_linking) startLink(); }
void linkReopen() { if (g_linking && !g_linkUrl.empty()) reasixty_openUrl(g_linkUrl.c_str()); }
void linkCancel() { if (g_linking) stopLink("Cancelled.", 0); }
void testConnection() { if (!g_healthReq) startHealth(); }

void setSearch(const std::string& text)
{
    snprintf(g_search, sizeof(g_search), "%s", text.c_str());
    g_searchDirty   = true;
    g_searchDirtyAt = std::chrono::steady_clock::now();
}

void refresh() { if (!g_listReq) fetchList(); }

void sortBy(const std::string& key)
{
    for (const char* k : {"name", "vendor", "maps", "coverage"})
        if (key == k) { sortByKey(key); return; }
}

void choosePlugin(const std::string& slug)
{
    // Only a plug-in the index lists: the page names a line, it supplies nothing.
    for (const PluginRow& p : g_plugins)
        if (p.slug == slug) { openPlugin(slug); return; }
}

void chooseMap(int mapId)
{
    for (const MapRow& m : g_maps)
        if (m.id == mapId) { openMap(mapId); return; }
}

void back()
{
    if (g_view == View::Map) g_view = View::Plugin;
    else                     g_view = View::List;
}

void install() { if (g_view == View::Map && !g_dlReq && !g_pendingClash) startInstall(g_mapDetail.id); }
void resolveInstallClash(bool replaceMine) { if (g_pendingClash) resolveClash(replaceMine); }

void worksToggle()
{
    if (g_view != View::Map || g_worksReq) return;
    toggleWorks(g_mapDetail.id, /*undo*/ g_mapDetail.worksMine == 1);
}

void setWorksVersion(const std::string& version) { snprintf(g_worksVersion, sizeof(g_worksVersion), "%s", version.c_str()); }
void setUf8FaderBank(int fb) { if (fb == 0 || fb == 1) g_uf8FaderSel = fb; }

} // namespace exchange

} // namespace uf8
