// The web settings window without REAPER: the real embedded page, the real server
// (src/webui/LocalPageServer) and the real panes (src/webui/WebUiPages, Model_*),
// with stand-ins for the extension's functions (tools/webui_demo_stubs.cpp). A
// pane can be looked at in a browser and clicked through; what it sets lands in
// the stand-ins and comes back in the next state, as it would from REAPER.
//
//   webui_demo [seconds] [mac|windows|linux] [pane] [key=value ...]
//
// key=value: an ExtState of section rea_sixty set before the first state, to
// open a pane where it is to be looked at (modes_subtab=3 = Modes on NAV).
// theme=light shows the page in the light theme. A key that starts with debug_
// (debug_fxl_surface=menu:cs_26) asks a pane to open something once; it is set
// again when the page connects, because a page that connects shuts what is open.
//
// pane "hud": the Learn-HUD's window (look at it with "&view=hud" after the
// address's "?theme=dark"). Its starts and what it opens once are listed in
// tools/webui_demo_stubs_hud.cpp: `webui_demo 60 mac hud hud_imgui_view=mockup
// hud_imgui_params=1 debug_hud=tab:uf8,menu:uf8:0:2`.
//
// Prints the address, then every message the page sends. Ends after `seconds`.
#include "webui/LocalPageServer.h"
#include "webui/WebUiPages.h"

#include "reaper_plugin.h"
#include "reaper_plugin_functions.h"

#include "webui_app_css.h"
#include "webui_app_js.h"
#include "webui_archivo_woff2.h"
#include "webui_devices_css.h"
#include "webui_devices_js.h"
#include "webui_softkeys_css.h"
#include "webui_softkeys_js.h"
#include "webui_fxlearn_css.h"
#include "webui_fxlearn_js.h"
#include "webui_hud_css.h"
#include "webui_hud_js.h"
#include "webui_index_html.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#include <utility>
#include <vector>

void reasixty_setTheme(int t);   // 1 dark, 2 light (the stand-in's)

using uf8::webui::Asset;

static bool serve(const std::string& name, Asset& a)
{
    namespace b = uf8::setup_bundle;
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

int main(int argc, char** argv)
{
    const int seconds = argc > 1 ? std::atoi(argv[1]) : 600;
    const std::string platform = argc > 2 ? argv[2] : "mac";
    uf8::webui::Shell shell;
    // "hud": the Learn-HUD's window. Its state rides along, and the page shows it
    // when the address ends in "&view=hud" (after "?theme=dark").
    if (argc > 3 && std::string(argv[3]) == "hud") shell.hud = true;
    else if (argc > 3) shell.page = argv[3];
    // The keys that ask a pane to open something, set again when the page connects.
    std::vector<std::pair<std::string, std::string>> openOnHello;
    for (int i = 4; i < argc; ++i) {
        const std::string kv = argv[i];
        const size_t eq = kv.find('=');
        if (eq == std::string::npos) continue;
        // theme=light is not an ExtState: it is the extension's theme setting.
        if (kv.substr(0, eq) == "theme") reasixty_setTheme(kv.substr(eq + 1) == "light" ? 2 : 1);
        else if (SetExtState) SetExtState("rea_sixty", kv.substr(0, eq).c_str(), kv.substr(eq + 1).c_str(), false);
        if (kv.compare(0, 6, "debug_") == 0) openOnHello.emplace_back(kv.substr(0, eq), kv.substr(eq + 1));
    }

    uf8::webui::LocalPageServer srv;
    const std::string url = srv.start(serve, [](const std::string& line) { std::printf("log: %s\n", line.c_str()); std::fflush(stdout); });
    if (url.empty()) { std::printf("no socket\n"); return 1; }
    std::printf("%s\n", url.c_str());
    std::fflush(stdout);

    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(seconds);
    while (std::chrono::steady_clock::now() < until) {
        for (const std::string& m : srv.takeMessages()) {
            std::printf("page: %s\n", m.c_str());
            std::fflush(stdout);
            uf8::webui::handleMessage(m, shell);
            if (SetExtState && m.find("\"hello\"") != std::string::npos)
                for (const auto& kv : openOnHello) SetExtState("rea_sixty", kv.first.c_str(), kv.second.c_str(), false);
        }
        srv.publish(uf8::webui::buildState(shell, platform.c_str()));
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
    }
    srv.stop();
    return 0;
}
