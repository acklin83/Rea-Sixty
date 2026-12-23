// The web settings window's page without REAPER: the real embedded page from the
// real server (src/webui/LocalPageServer), with a state written out by hand, so
// the page can be looked at in a browser. Prints the address, then every message
// the page sends. Ends when stdin closes or after the seconds given as argument.
//
//   webui_demo [seconds] [mac]
//
// With "mac" the state has neither the Windows nor the Linux card, as on a Mac.
//
#include "webui/LocalPageServer.h"

#include "webui_app_css.h"
#include "webui_app_js.h"
#include "webui_archivo_woff2.h"
#include "webui_index_html.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>

using uf8::webui::Asset;

static bool serve(const std::string& name, Asset& a)
{
    namespace b = uf8::setup_bundle;
    if (name.empty() || name == "index.html") { a = {"text/html; charset=utf-8", b::kWebUiIndexHtmlBytes, b::kWebUiIndexHtmlSize}; return true; }
    if (name == "app.css")       { a = {"text/css; charset=utf-8", b::kWebUiAppCssBytes, b::kWebUiAppCssSize}; return true; }
    if (name == "app.js")        { a = {"text/javascript; charset=utf-8", b::kWebUiAppJsBytes, b::kWebUiAppJsSize}; return true; }
    if (name == "archivo.woff2") { a = {"font/woff2", b::kWebUiArchivoWoff2Bytes, b::kWebUiArchivoWoff2Size}; return true; }
    return false;
}

static bool g_macOnly = false;

static std::string state(bool light, bool console, const std::string& query, const std::string& setupMsg)
{
    static const char* const kRail[][2] = {
        {"Devices", "devices"}, {"Appearance", "appearance"}, {"Behaviour", "behaviour"}, {"Bindings", "bindings"},
        {"Modes", "modes"}, {"FX Learn", "fxlearn"}, {"Favourites", "favourites"}, {"Selection Sets", "selectionsets"},
        {"Sticky Pot", "stickypot"}, {"Parameter Groups", "parametergroups"}, {"Exchange", "exchange"},
        {"Manual", "manual"}, {"About", "about"},
    };
    std::string s = "{\"t\":\"state\",\"shell\":{\"platform\":\"demo\",\"theme\":\"";
    s += light ? "light" : "dark";
    s += "\",\"page\":\"about\",\"query\":\"" + query + "\",\"rail\":[";
    for (int i = 0; i < 13; ++i) {
        const std::string id = kRail[i][1];
        s += std::string(i ? "," : "") + "{\"label\":\"" + kRail[i][0] + "\",\"id\":\"" + id + "\",\"sep\":"
           + (id == "exchange" ? "true" : "false") + ",\"built\":" + (id == "about" ? "true" : "false") + "}";
    }
    s += "],\"hits\":[";
    if (!query.empty() && query != "zzz")
        s += "{\"label\":\"Versions\",\"second\":\"About\",\"crumb\":\"About \xE2\x80\xBA Versions\",\"pane\":\"about\",\"built\":true},"
             "{\"label\":\"Console output\",\"second\":\"Devices \xE2\x80\xBA Diagnostics\",\"crumb\":\"Devices \xE2\x80\xBA Diagnostics \xE2\x80\xBA Console output\",\"pane\":\"devices\",\"built\":false}";
    s += "]},\"data\":{\"commits\":3111,\"version\":\"v0.0.0-demo\",\"codename\":\"Demo\",\"build\":\"Dec 23 2026 18:00:00\","
         "\"reaper\":\"7.86/demo\",\"repo\":\"https://github.com/acklin83/Rea-Sixty\",\"setupMsg\":\"" + setupMsg + "\",\"console\":";
    s += console ? "true" : "false";
    s += ",\"logFrames\":\"/tmp/reaper_uf8_frames.log\",\"logColors\":\"/tmp/reaper_uf8_colors.log\","
         "\"reveal\":\"Reveal log folder in Finder\"";
    if (!g_macOnly)
        s += ",\"win\":{\"status\":\"UF8: not connected\\nUC1: not connected\\nUF1: not connected\",\"busy\":false,\"msg\":\"\"},"
             "\"udev\":{\"msg\":\"\"}";
    s += "}}";
    return s;
}

int main(int argc, char** argv)
{
    const int seconds = argc > 1 ? std::atoi(argv[1]) : 600;
    g_macOnly = argc > 2 && std::string(argv[2]) == "mac";
    uf8::webui::LocalPageServer srv;
    const std::string url = srv.start(serve, [](const std::string& line) { std::printf("log: %s\n", line.c_str()); std::fflush(stdout); });
    if (url.empty()) { std::printf("no socket\n"); return 1; }
    std::printf("%s\n", url.c_str());
    std::fflush(stdout);

    bool light = false, console = false;
    std::string query, setupMsg;
    srv.publish(state(light, console, query, setupMsg));
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(seconds);
    while (std::chrono::steady_clock::now() < until) {
        for (const std::string& m : srv.takeMessages()) {
            std::printf("page: %s\n", m.c_str());
            std::fflush(stdout);
            // Just enough of the extension's side to see the page react.
            if (m.find("\"t\":\"search\"") != std::string::npos) {
                const size_t at = m.find("\"v\":\"");
                query = at == std::string::npos ? "" : m.substr(at + 5, m.find('"', at + 5) - at - 5);
            }
            if (m.find("\"id\":\"console\"") != std::string::npos) console = m.find("\"v\":true") != std::string::npos;
            if (m.find("\"id\":\"factory\"") != std::string::npos) setupMsg = "Factory defaults restored.";
            if (m.find("\"id\":\"site\"") != std::string::npos) light = !light;   // the demo's theme switch
            srv.publish(state(light, console, query, setupMsg));
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
    }
    srv.stop();
    return 0;
}
