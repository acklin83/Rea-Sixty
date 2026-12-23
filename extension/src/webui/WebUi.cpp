#include "WebUi.h"

#include "LocalPageServer.h"
#include "WebUiPages.h"
#include "WebUiWindow.h"

#include "../LogPath.h"

#include "reaper_plugin.h"
#include "reaper_plugin_functions.h"

// The page, embedded like the companion scripts (cmake/embed_factory_bundle.cmake).
#include "webui_app_css.h"         // uf8::setup_bundle::kWebUiAppCss{Bytes,Size}
#include "webui_app_js.h"          // …kWebUiAppJs…
#include "webui_archivo_woff2.h"
#include "webui_devices_css.h"
#include "webui_devices_js.h"   // …kWebUiArchivoWoff2…
#include "webui_softkeys_css.h"
#include "webui_softkeys_js.h"
#include "webui_fxlearn_css.h"
#include "webui_fxlearn_js.h"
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

// main.cpp: 0 Vanilla, 1 Dark, 2 Light.
int reasixty_theme();

namespace uf8::webui {

namespace {

// ── State of the shell (main thread) ──────────────────────────────────────────

LocalPageServer g_server;
std::string     g_url;
Shell           g_shell;             // the pane shown, the search text, the keyboard
bool            g_timerOn = false;
bool            g_hooksOn = false;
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
    return (g_shell.textFocus && window::isKey()) ? -1 : 0;   // -1: pass the key on to the window
}
accelerator_register_t g_accel{accelProc, TRUE, nullptr};

int hwndInfoProc(HWND, INT_PTR infoType)
{
    if (!g_shell.textFocus || !window::isKey()) return 0;     // not a window of mine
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
    if (name == "devices.css")   { a = {"text/css; charset=utf-8", b::kWebUiDevicesCssBytes, b::kWebUiDevicesCssSize}; return true; }
    if (name == "devices.js")    { a = {"text/javascript; charset=utf-8", b::kWebUiDevicesJsBytes, b::kWebUiDevicesJsSize}; return true; }
    if (name == "softkeys.css")  { a = {"text/css; charset=utf-8", b::kWebUiSoftkeysCssBytes, b::kWebUiSoftkeysCssSize}; return true; }
    if (name == "softkeys.js")   { a = {"text/javascript; charset=utf-8", b::kWebUiSoftkeysJsBytes, b::kWebUiSoftkeysJsSize}; return true; }
    if (name == "fxlearn.css")   { a = {"text/css; charset=utf-8", b::kWebUiFxlearnCssBytes, b::kWebUiFxlearnCssSize}; return true; }
    if (name == "fxlearn.js")    { a = {"text/javascript; charset=utf-8", b::kWebUiFxlearnJsBytes, b::kWebUiFxlearnJsSize}; return true; }
    if (name == "archivo.woff2") { a = {"font/woff2", b::kWebUiArchivoWoff2Bytes, b::kWebUiArchivoWoff2Size}; return true; }
    return false;
}

void stopAll()
{
    g_shell.textFocus = false;
    g_browser = false;
    hooks(false);
    timer(false);
    g_server.stop();
    g_url.clear();
}

void tick()
{
    for (const std::string& msg : g_server.takeMessages()) handleMessage(msg, g_shell);
    if (!g_server.running()) return;
    g_server.publish(buildState(g_shell, window::platName()));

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
    g_shell.textFocus = false;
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
    g_shell.query.clear();
    g_shell.textFocus = false;
    // The page has its state the moment it connects.
    g_server.publish(buildState(g_shell, window::platName()));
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
