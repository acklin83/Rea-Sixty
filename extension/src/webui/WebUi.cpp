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
#include "webui_hud_css.h"
#include "webui_hud_js.h"
#include "webui_index_html.h"      // …kWebUiIndexHtml…

#include <atomic>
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
// When each window's page last said it is there (it says so every two seconds).
// In a browser this is all we know of a page: nobody tells us a tab closed.
std::chrono::steady_clock::time_point g_seen[window::kWindows];
const char* const kViews[window::kWindows] = {"settings", "hud"};
std::atomic<bool> g_settingsOpen{false};   // settingsOpen(), kept by the main thread
std::atomic<bool> g_typing{false};         // hasKeyboard(), kept by the main thread
std::string       g_lastPage_;             // the pane last written to settings_last_tab
bool pageThere(int id)
{
    return g_seen[id].time_since_epoch().count() != 0
        && std::chrono::steady_clock::now() - g_seen[id] < std::chrono::seconds(6);
}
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
    if (name == "hud.css")       { a = {"text/css; charset=utf-8", b::kWebUiHudCssBytes, b::kWebUiHudCssSize}; return true; }
    if (name == "hud.js")        { a = {"text/javascript; charset=utf-8", b::kWebUiHudJsBytes, b::kWebUiHudJsSize}; return true; }
    if (name == "archivo.woff2") { a = {"font/woff2", b::kWebUiArchivoWoff2Bytes, b::kWebUiArchivoWoff2Size}; return true; }
    return false;
}

void stopAll()
{
    g_shell.textFocus = false;
    g_shell.hud = false;
    g_settingsOpen.store(false);
    g_typing.store(false);
    for (auto& t : g_seen) t = {};
    g_browser = false;
    hooks(false);
    timer(false);
    g_server.stop();
    g_url.clear();
}

void tick()
{
    for (const std::string& msg : g_server.takeMessages()) {
        // A page's sign of life, with the window it is the page of.
        if (msg.find("\"t\":\"alive\"") != std::string::npos) {
            for (int i = 0; i < window::kWindows; ++i)
                if (msg.find(std::string("\"view\":\"") + kViews[i] + "\"") != std::string::npos)
                    g_seen[i] = std::chrono::steady_clock::now();
            continue;
        }
        handleMessage(msg, g_shell);
    }
    if (!g_server.running()) return;
    // The HUD's state rides along while its page is there (a window of ours, or
    // under Linux a browser's).
    g_shell.hud = window::visible(window::kHud) || (g_browser && pageThere(window::kHud));
    g_settingsOpen.store(window::visible(window::kSettings) || (g_browser && pageThere(window::kSettings)));
    g_shell.settings = g_settingsOpen.load();
    // A field of the page has the keyboard and the window is in front: a key
    // typed there is the page's and must not walk the surface onto its Shift
    // set (main.cpp's keyboard-modifier mirror asks through
    // reasixty_settingsHasKeyboardFocus).
    g_typing.store(g_shell.textFocus && window::isKey());
    // The pane shown, for "Reopen on last tab viewed".
    if (g_shell.page != g_lastPage_ && g_settingsOpen.load()) {
        g_lastPage_ = g_shell.page;
        if (SetExtState) SetExtState("rea_sixty", "settings_last_tab", g_lastPage_.c_str(), /*persist*/ true);
    }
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

void* ownerWindow() { return GetMainHwnd ? static_cast<void*>(GetMainHwnd()) : nullptr; }

void savePlace(int id, int x, int y, int width, int height)
{
    if (!SetExtState || id < 0 || id >= kWindows) return;
    char key[32], val[64];
    snprintf(key, sizeof(key), "web_window_%d", id);
    snprintf(val, sizeof(val), "%d,%d,%d,%d", x, y, width, height);
    SetExtState("rea_sixty", key, val, /*persist*/ true);
}
bool loadPlace(int id, int& x, int& y, int& width, int& height)
{
    if (!GetExtState || id < 0 || id >= kWindows) return false;
    char key[32];
    snprintf(key, sizeof(key), "web_window_%d", id);
    const char* v = GetExtState("rea_sixty", key);
    int a = 0, b = 0, c = 0, d = 0;
    if (!v || sscanf(v, "%d,%d,%d,%d", &a, &b, &c, &d) != 4 || c < 200 || d < 150) return false;
    x = a; y = b; width = c; height = d;
    return true;
}

void closed(int id)
{
    g_shell.textFocus = false;
    if (id == kSettings) g_settingsOpen.store(false);
    for (int i = 0; i < kWindows; ++i)
        if (visible(i)) return;
    stopAll();
}

} // namespace window

// ── The action ────────────────────────────────────────────────────────────────

namespace {

// Opens window `id` on its view of the page, or closes it when it is open.
void toggleWindow(int id, const char* title, int width, int height)
{
    if (window::visible(id)) {
        window::close(id);
        return;
    }
    // In a browser the page cannot be closed from here: with it open, a second
    // press does nothing (as ORC's 360 key under Linux).
    if (g_browser && g_server.running() && pageThere(id)) return;
    if (!g_server.running()) {
        g_url = g_server.start(serve, [](const std::string& line) { window::logLine("%s", line.c_str()); });
        if (g_url.empty()) {
            window::logLine("web window: no server, the window stays closed");
            return;
        }
    }
    if (id == window::kSettings) {
        g_shell.query.clear();
        // ⇨ THE PANE IT OPENS ON, as the ImGui window decided it
        // (MixerWindow.cpp's applyReopenLastTab, last in 4b4c03ff): with "Reopen on last tab
        // viewed" the pane last shown, kept across REAPER's restarts under
        // settings_last_tab; without it always Devices, although the window
        // remembers its pane while REAPER runs.
        const char* en   = GetExtState ? GetExtState("rea_sixty", "settings_reopen_last_tab") : nullptr;
        const char* last = GetExtState ? GetExtState("rea_sixty", "settings_last_tab") : nullptr;
        g_shell.page = (en && *en && atoi(en) != 0 && last && paneExists(last)) ? last : "devices";
        g_lastPage_ = g_shell.page;
        g_shell.settings = true;
        // In a browser the page says it is there only once it has loaded: count
        // it as there from now, or its first states would come without the pane.
        g_seen[window::kSettings] = std::chrono::steady_clock::now();
    } else {
        g_shell.hud = true;
    }
    g_shell.textFocus = false;
    // The page has its state the moment it connects.
    g_server.publish(buildState(g_shell, window::platName()));
    // The theme rides in the address, so the first thing drawn has its colour;
    // so does the view, which says whose window the page is in.
    const std::string url = g_url + (reasixty_theme() == 2 ? "?theme=light" : "?theme=dark") + "&view=" + kViews[id];
    // ⇨ FOR LOOKING AT A BUILD FROM OUTSIDE (the test machine under Windows,
    // where the window is ours and its address is in no process list): with
    // ExtState rea_sixty / debug_web_url = 1 the address goes into the log
    // (rea_sixty_web.log), so a second page can be opened on it through a
    // tunnel. Not a setting; nothing sets it but the test script. The address
    // carries the key to the page, which is why it is not logged otherwise.
    if (const char* dbg = GetExtState ? GetExtState("rea_sixty", "debug_web_url") : nullptr; dbg && *dbg == '1')
        window::logLine("web: %s", url.c_str());
    const bool own = window::open(id, url, title, width, height);
    window::logLine("web: window %d %s", id, own ? "opened as a window of ours" : "is the browser's");
    if (id == window::kSettings && own) g_settingsOpen.store(true);
    g_browser = !own;
    g_lastPage = std::chrono::steady_clock::now();
    timer(true);
    hooks(own);
}

} // namespace

void toggleSettings() { toggleWindow(window::kSettings, "Rea-Sixty", 1240, 860); }

bool settingsOpen() { return g_settingsOpen.load(); }
bool hasKeyboard() { return g_typing.load(); }

// 920 x 720: the size the Lua HUD opened at. Called by
// reasixty_setAssignmentHud (main.cpp) and nobody else: the HUD key, Shift+360
// and "Rea-Sixty: Toggle Learn-HUD" all end there.
void toggleHud()
{
    toggleWindow(window::kHud, "Rea-Sixty Learn-HUD", 920, 720);
}

bool hudShown()
{
    return g_server.running() && (window::visible(window::kHud) || (g_browser && pageThere(window::kHud)));
}

bool closeHud()
{
    if (window::visible(window::kHud)) window::close(window::kHud);
    return !hudShown();
}

void shutdown()
{
    for (int i = 0; i < window::kWindows; ++i)
        if (window::visible(i)) window::close(i);
    stopAll();
}

} // namespace uf8::webui
