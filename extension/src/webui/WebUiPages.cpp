#include "WebUiPages.h"

#include "../JsonTree.h"

#include "reaper_plugin.h"
#include "reaper_plugin_functions.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

// main.cpp: 0 Vanilla, 1 Dark, 2 Light (SettingsScreen_General.cpp).
int reasixty_theme();
int reasixty_fontScale();

namespace uf8 {
// MixerWindow.cpp: the ImGui window's own two tables, so the web window cannot
// drift from it.
void settingsRailForWeb(void (*row)(const char* label, const char* id, bool separatorBefore, void* user), void* user);
void settingsSearchForWeb(const char* query,
                          void (*hit)(const char* label, const char* second, const char* crumb, const char* paneId,
                                      void* user),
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

void Json::quote(const std::string& v)
{
    s_ += '"';
    for (const char ch : v) {
        const auto c = static_cast<unsigned char>(ch);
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
                    s_ += ch;   // UTF-8 goes through as it is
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
    &kModesModel,
    &kFavouritesModel,
    &kSelectionSetsModel,
    &kStickyPotModel,
    &kParameterGroupsModel,
    &kExchangeModel,
    &kManualModel,
    &kAboutModel,
};

// Panes that are being moved and are not complete yet. Listed only for a
// developer: ExtState rea_sixty / web_wip = 1.
const PageModel* const kWipModels[] = {
    &kBindingsModel,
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
    if (wipShown())
        for (const PageModel* m : kWipModels)
            if (id == m->id) return m;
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

void searchHit(const char* label, const char* second, const char* crumb, const char* paneId, void* user)
{
    auto& o = *static_cast<Json*>(user);
    o.obj();
    o.kv("label", label);
    o.kv("second", second);
    o.kv("crumb", crumb);
    o.kv("pane", paneId);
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
    if (const PageModel* m = modelFor(sh.page)) m->state(o);
    else                                       o.obj().endObj();
    o.endObj();
    return o.text();
}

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
        if (modelFor(m.id)) {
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
