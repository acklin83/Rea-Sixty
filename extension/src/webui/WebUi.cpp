#include "WebUi.h"

#include "LocalPageServer.h"
#include "WebUiModel.h"
#include "WebUiWindow.h"

#include "../JsonTree.h"
#include "../LogPath.h"

#include "reaper_plugin.h"
#include "reaper_plugin_functions.h"

// The page, embedded like the companion scripts (cmake/embed_factory_bundle.cmake).
#include "webui_app_css.h"         // uf8::setup_bundle::kWebUiAppCss{Bytes,Size}
#include "webui_app_js.h"          // …kWebUiAppJs…
#include "webui_archivo_woff2.h"   // …kWebUiArchivoWoff2…
#include "webui_index_html.h"      // …kWebUiIndexHtml…

#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <mutex>
#include <string>

// main.cpp: 0 Vanilla, 1 Dark, 2 Light (SettingsScreen_General.cpp).
int reasixty_theme();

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

namespace {

// ── The panes that have moved ─────────────────────────────────────────────────

const PageModel* const kModels[] = {
    &kAboutModel,
};

const PageModel* modelFor(const std::string& id)
{
    for (const PageModel* m : kModels)
        if (id == m->id) return m;
    return nullptr;
}

// ── State of the shell (main thread) ──────────────────────────────────────────

LocalPageServer g_server;
std::string     g_url;
std::string     g_page  = "about";   // the pane the page shows
std::string     g_query;             // the rail's search field
bool            g_timerOn = false;
bool            g_hooksOn = false;
bool            g_textFocus = false; // a field of the page has the keyboard
bool            g_browser = false;   // Linux: the page is in a browser, not in a window of ours
std::chrono::steady_clock::time_point g_lastPage;
std::mutex      g_logMx;

void tick();

// ── The keyboard (measured in stage 0, WebSpike.h) ────────────────────────────
// REAPER takes a key bound to an action, the space bar first of all, before an
// accelerator hook is asked. It asks once hwnd_info says "this is a text field".
// So both are needed, and both only while a field of the page really has the
// keyboard: without one, REAPER's shortcuts stay alive with our window in front.

int accelProc(MSG*, accelerator_register_t*)
{
    return (g_textFocus && window::isKey()) ? -1 : 0;   // -1: pass the key on to the window
}
accelerator_register_t g_accel{accelProc, TRUE, nullptr};

int hwndInfoProc(HWND, INT_PTR infoType)
{
    if (!g_textFocus || !window::isKey()) return 0;     // not a window of mine
    return (infoType == 0 || infoType == 1) ? 1 : 0;    // a text field; skip the global hotkey
}

void hooks(bool on)
{
    if (!plugin_register || on == g_hooksOn) return;
    g_hooksOn = on;
    if (on) {
        plugin_register("accelerator", &g_accel);
        plugin_register("hwnd_info", reinterpret_cast<void*>(hwndInfoProc));
    } else {
        plugin_register("-accelerator", &g_accel);
        plugin_register("-hwnd_info", reinterpret_cast<void*>(hwndInfoProc));
    }
}

void timer(bool on)
{
    if (!plugin_register || on == g_timerOn) return;
    g_timerOn = on;
    plugin_register(on ? "timer" : "-timer", reinterpret_cast<void*>(tick));
}

// ── The page's files ──────────────────────────────────────────────────────────

bool serve(const std::string& name, Asset& a)
{
    namespace b = uf8::setup_bundle;
    // A name from this list and nothing else: the path comes from the network.
    if (name.empty() || name == "index.html") { a = {"text/html; charset=utf-8", b::kWebUiIndexHtmlBytes, b::kWebUiIndexHtmlSize}; return true; }
    if (name == "app.css")       { a = {"text/css; charset=utf-8", b::kWebUiAppCssBytes, b::kWebUiAppCssSize}; return true; }
    if (name == "app.js")        { a = {"text/javascript; charset=utf-8", b::kWebUiAppJsBytes, b::kWebUiAppJsSize}; return true; }
    if (name == "archivo.woff2") { a = {"font/woff2", b::kWebUiArchivoWoff2Bytes, b::kWebUiArchivoWoff2Size}; return true; }
    return false;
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

std::string buildState()
{
    Json o;
    o.obj();
    o.kv("t", "state");
    o.key("shell").obj();
    o.kv("platform", window::platName());
    o.kv("theme", reasixty_theme() == 2 ? "light" : "dark");
    o.kv("page", g_page);
    o.kv("query", g_query);
    o.key("rail").arr();
    uf8::settingsRailForWeb(railRow, &o);
    o.endArr();
    o.key("hits").arr();
    if (!g_query.empty()) uf8::settingsSearchForWeb(g_query.c_str(), searchHit, &o);
    o.endArr();
    o.endObj();
    o.key("data");
    if (const PageModel* m = modelFor(g_page)) m->state(o);
    else                                       o.obj().endObj();
    o.endObj();
    return o.text();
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

void handle(const std::string& text)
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
        if (modelFor(m.id)) g_page = m.id;
    } else if (m.t == "focus") {
        g_textFocus = m.on;
    } else if (m.t == "search") {
        g_query = m.str;
    } else if (m.t == "set" || m.t == "act") {
        if (const PageModel* model = modelFor(m.page)) model->act(m);
    }
}

void stopAll()
{
    g_textFocus = false;
    g_browser = false;
    hooks(false);
    timer(false);
    g_server.stop();
    g_url.clear();
}

void tick()
{
    for (const std::string& msg : g_server.takeMessages()) handle(msg);
    if (!g_server.running()) return;
    g_server.publish(buildState());

    // In a browser nobody tells us the tab closed: nothing listens once no page
    // has been connected for a minute.
    if (g_browser) {
        const auto now = std::chrono::steady_clock::now();
        if (g_server.pageConnected()) g_lastPage = now;
        else if (now - g_lastPage > std::chrono::seconds(60)) stopAll();
    }
}

} // namespace

// ── The platform's half calls these ───────────────────────────────────────────

namespace window {

void logLine(const char* fmt, ...)
{
    char line[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    const std::string path = uf8::logPath("rea_sixty_web.log");
    std::lock_guard<std::mutex> lk(g_logMx);
    if (FILE* f = fopen(path.c_str(), "a")) {
        char stamp[32] = "";
        const time_t now = time(nullptr);
        if (const tm* t = localtime(&now)) strftime(stamp, sizeof(stamp), "%Y-%m-%d %H:%M:%S", t);
        fprintf(f, "%s  %s\n", stamp, line);
        fclose(f);
    }
}

void closed(int)
{
    g_textFocus = false;
    for (int i = 0; i < kWindows; ++i)
        if (visible(i)) return;
    stopAll();
}

} // namespace window

// ── The action ────────────────────────────────────────────────────────────────

void toggleSettings()
{
    if (window::visible(window::kSettings)) {
        window::close(window::kSettings);
        return;
    }
    // In a browser the page cannot be closed from here: with it open, a second
    // press does nothing (as ORC's 360 key under Linux).
    if (g_browser && g_server.running() && g_server.pageConnected()) return;
    if (!g_server.running()) {
        g_url = g_server.start(serve, [](const std::string& line) { window::logLine("%s", line.c_str()); });
        if (g_url.empty()) {
            window::logLine("web settings: no server, the window stays closed");
            return;
        }
    }
    g_query.clear();
    g_textFocus = false;
    // The page has its state the moment it connects.
    g_server.publish(buildState());
    // The theme rides in the address, so the first thing drawn has its colour.
    const std::string url = g_url + (reasixty_theme() == 2 ? "?theme=light" : "?theme=dark");
    const bool own = window::open(window::kSettings, url, "Rea-Sixty", 1240, 860);
    g_browser = !own;
    g_lastPage = std::chrono::steady_clock::now();
    timer(true);
    hooks(own);
}

void shutdown()
{
    for (int i = 0; i < window::kWindows; ++i)
        if (window::visible(i)) window::close(i);
    stopAll();
}

} // namespace uf8::webui
