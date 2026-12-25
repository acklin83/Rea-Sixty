#include "WebUiPages.h"

#include "Accent.h"
#include "../JsonTree.h"

#include "reaper_plugin.h"
#include "reaper_plugin_functions.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

// main.cpp: 0 Vanilla, 1 Dark, 2 Light.
int reasixty_theme();
int reasixty_fontScale();
int reasixty_accent();

namespace uf8 {
// SettingsRail.cpp: the rail's table and the search index.
void settingsRailForWeb(void (*row)(const char* label, const char* id, bool separatorBefore, void* user), void* user);
void settingsSearchForWeb(const char* query,
                          void (*hit)(const char* label, const char* second, const char* crumb, const char* paneId,
                                      const char* group, void* user),
                          void* user);
} // namespace uf8

namespace uf8::webui {

// ── Json ──────────────────────────────────────────────────────────────────────

Json& Json::num(double v)
{
    sep();
    char buf[40];
    if (std::isfinite(v) && v == std::floor(v) && std::fabs(v) < 1e15) snprintf(buf, sizeof(buf), "%lld", static_cast<long long>(v));
    else if (std::isfinite(v))                                        snprintf(buf, sizeof(buf), "%.9g", v);
    else                                                              snprintf(buf, sizeof(buf), "0");
    s_ += buf;
    return *this;
}

// How many bytes the UTF-8 character at v[i] has, 0 if what stands there is not
// one (a byte of another encoding, a character cut in half, an overlong form).
static size_t utf8CharLen(const std::string& v, size_t i)
{
    const auto at = [&](size_t k) { return k < v.size() ? static_cast<unsigned char>(v[k]) : 0u; };
    const unsigned c = at(i);
    const auto cont = [&](size_t k) { return (at(k) & 0xC0u) == 0x80u; };
    if (c >= 0xC2 && c <= 0xDF) return cont(i + 1) ? 2 : 0;
    if (c >= 0xE0 && c <= 0xEF) {
        const unsigned b = at(i + 1);
        if (!cont(i + 1) || !cont(i + 2)) return 0;
        if (c == 0xE0 && b < 0xA0) return 0;   // overlong
        if (c == 0xED && b > 0x9F) return 0;   // a surrogate
        return 3;
    }
    if (c >= 0xF0 && c <= 0xF4) {
        const unsigned b = at(i + 1);
        if (!cont(i + 1) || !cont(i + 2) || !cont(i + 3)) return 0;
        if (c == 0xF0 && b < 0x90) return 0;   // overlong
        if (c == 0xF4 && b > 0x8F) return 0;   // beyond U+10FFFF
        return 4;
    }
    return 0;
}

void Json::quote(const std::string& v)
{
    s_ += '"';
    for (size_t i = 0; i < v.size();) {
        const char ch = v[i];
        const auto c = static_cast<unsigned char>(ch);
        if (c >= 0x80) {
            // UTF-8 goes through as it is. ⛔ What is NOT UTF-8 must not: the
            // state is a WebSocket text message, and one wrong byte in it ends
            // the page's connection (a plug-in's parameter name in Latin-1, a
            // name a fixed buffer cut inside a character). It becomes U+FFFD.
            const size_t len = utf8CharLen(v, i);
            if (len) s_.append(v, i, len);
            else     s_ += "\xEF\xBF\xBD";
            i += len ? len : 1;
            continue;
        }
        ++i;
        switch (c) {
            case '"':  s_ += "\\\""; break;
            case '\\': s_ += "\\\\"; break;
            case '\n': s_ += "\\n"; break;
            case '\r': s_ += "\\r"; break;
            case '\t': s_ += "\\t"; break;
            default:
                if (c < 0x20) {
                    char u[8];
                    snprintf(u, sizeof(u), "\\u%04x", c);
                    s_ += u;
                } else {
                    s_ += ch;
                }
        }
    }
    s_ += '"';
}

std::string& openPopup()
{
    static std::string id;
    return id;
}

bool& pageTyping()
{
    static bool on = false;
    return on;
}

namespace {

// ── The panes that have moved ─────────────────────────────────────────────────

const PageModel* const kModels[] = {
    &kDevicesModel,
    &kAppearanceModel,
    &kBehaviourModel,
    &kBindingsModel,
    &kModesModel,
    &kFxLearnModel,
    &kFavouritesModel,
    &kSelectionSetsModel,
    &kStickyPotModel,
    &kParameterGroupsModel,
    &kExchangeModel,
    &kManualModel,
    &kAboutModel,
};

// Panes that are being moved and are not complete yet. Listed only for a
// developer: ExtState rea_sixty / web_wip = 1. None right now: every pane has
// moved.
const PageModel* const kWipModels[] = {
    nullptr,
};

bool wipShown()
{
    if (!GetExtState) return false;
    const char* v = GetExtState("rea_sixty", "web_wip");
    return v && *v == '1';
}

const PageModel* modelFor(const std::string& id)
{
    for (const PageModel* m : kModels)
        if (id == m->id) return m;
    // The Learn-HUD's window: not a pane, so not in the rail, but its page's
    // messages find their model here.
    if (id == kHudModel.id) return &kHudModel;
    if (wipShown())
        for (const PageModel* m : kWipModels)
            if (m && id == m->id) return m;
    return nullptr;
}

// ── State for the page ────────────────────────────────────────────────────────

void railRow(const char* label, const char* id, bool separatorBefore, void* user)
{
    auto& o = *static_cast<Json*>(user);
    o.obj();
    o.kv("label", label);
    o.kv("id", id);
    o.kv("sep", separatorBefore);
    o.kv("built", modelFor(id) != nullptr);
    o.endObj();
}

void searchHit(const char* label, const char* second, const char* crumb, const char* paneId, const char* group, void* user)
{
    auto& o = *static_cast<Json*>(user);
    o.obj();
    o.kv("label", label);
    o.kv("second", second);
    o.kv("crumb", crumb);
    o.kv("pane", paneId);
    o.kv("group", group ? group : "");   // the heading it sits under: the page scrolls there
    o.kv("built", modelFor(paneId) != nullptr);
    o.endObj();
}

// ── Messages of the page ──────────────────────────────────────────────────────

std::string field(wdl_json_element* o, const char* k)
{
    if (!o) return {};
    wdl_json_element* v = o->get_item_by_name(k);
    if (!v) return {};
    const char* s = v->get_string_value(true);
    return s ? std::string(s) : std::string();
}

} // namespace

std::string buildState(const Shell& sh, const char* platform)
{
    Json o;
    o.obj();
    o.kv("t", "state");
    o.key("shell").obj();
    o.kv("platform", platform);
    o.kv("theme", reasixty_theme() == 2 ? "light" : "dark");
    o.kv("font", reasixty_fontScale());   // 0 small, 1 normal, 2 large
    // The accent colour, if one was picked: the page's own yellow needs no word.
    if (const int rgb = reasixty_accent(); rgb >= 0) {
        const Accent a = accentFor(rgb, reasixty_theme() == 2);
        o.key("accent").obj().kv("c", rgb).kv("on", a.on).kv("ink", a.ink).kv("dark", a.inkDark).endObj();
    }
    o.kv("page", sh.page);
    o.kv("query", sh.query);
    o.key("rail").arr();
    uf8::settingsRailForWeb(railRow, &o);
    o.endArr();
    o.key("hits").arr();
    if (!sh.query.empty()) uf8::settingsSearchForWeb(sh.query.c_str(), searchHit, &o);
    o.endArr();
    o.endObj();
    o.key("data");
    const PageModel* m = sh.settings ? modelFor(sh.page) : nullptr;
    if (m) m->state(o);
    else   o.obj().endObj();
    if (sh.hud) {
        o.key("hud");
        kHudModel.state(o);
    }
    o.endObj();
    return o.text();
}

bool paneExists(const std::string& id) { return id != kHudModel.id && modelFor(id) != nullptr; }

void handleMessage(const std::string& text, Shell& sh)
{
    wdl_json_parser p;
    wdl_json_element* root = p.parse(text.c_str(), static_cast<int>(text.size()));
    JsonTreeGuard rootGuard{p, root};
    if (!root || !root->is_object()) return;
    Msg m;
    m.t    = field(root, "t");
    m.page = field(root, "page");
    m.id   = field(root, "id");
    m.str  = field(root, "v");
    m.num  = atof(m.str.c_str());
    m.on   = m.str == "true" || m.str == "1";

    if (m.t == "page") {
        if (m.id != kHudModel.id && modelFor(m.id)) {
            sh.page = m.id;
            openPopup().clear();
        }
    } else if (m.t == "hello") {
        openPopup().clear();   // a page that has just connected shows no list folded out
    } else if (m.t == "focus") {
        sh.textFocus = m.on;
        pageTyping() = m.on;
    } else if (m.t == "search") {
        sh.query = m.str;
    } else if (m.t == "set" || m.t == "act") {
        if (const PageModel* model = modelFor(m.page)) model->act(m);
    }
}

} // namespace uf8::webui
