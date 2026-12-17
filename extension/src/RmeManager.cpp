#if defined(_WIN32)
  // ⛔ winsock2.h BEFORE anything that drags in windows.h (JsonTree.h pulls in
  // WDL, and WDL pulls in windows.h), or the old winsock.h wins and every
  // socket type is defined twice. Same trap as WsClient.cpp. CI 2026-09-21.
  #ifndef WIN32_LEAN_AND_MEAN
    #define WIN32_LEAN_AND_MEAN
  #endif
  #include <winsock2.h>
  #include <ws2tcpip.h>
  #pragma comment(lib, "ws2_32.lib")
#else
  #include <arpa/inet.h>
  #include <netinet/in.h>
  #include <sys/socket.h>
  #include <sys/time.h>
  #include <unistd.h>
#endif

#include "RmeManager.h"

#include "JsonTree.h"
#include "RmeOsc.h"
#include "LogPath.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>

#if defined(_WIN32)
  using rme_socket_t = SOCKET;
  static constexpr rme_socket_t kNoSocket = INVALID_SOCKET;
  #define RME_CLOSE closesocket
#else
  using rme_socket_t = int;
  static constexpr rme_socket_t kNoSocket = -1;
  #define RME_CLOSE ::close
#endif

namespace reasixty::rme {

// ── rme.json ─────────────────────────────────────────────────────────────────

std::vector<StripPage> defaultStripPages()
{
    // Parameter ids: RmeStrip.cpp. The Output page carries Ref Level, because
    // the Input page is inputs and playbacks only and an output's ref level would
    // otherwise have no place at all. No Pan there: it rides the V-Pot above the
    // fader, and leaving it off the page fits FX Ret onto it (Frank 01.10.2026:
    // eight pages for an output instead of nine, the ninth holding FX Ret alone).
    return {
        { "Input",     "in,pb", { "gain", "fxsend", "reflevel", "width" },
                                { "48v", "pad", "phase", "phaseR" } },
        { "Input 2",   "in,pb", { "", "", "", "" },
                                { "stereo", "msproc", "instrument", "autoset" } },
        { "Low Cut",   "",      { "lc_freq", "lc_slope", "", "" },
                                { "lc_on", "", "", "" } },
        { "EQ 1",      "",      { "b1gain", "b1freq", "b1q", "b1type" },
                                { "eq_on", "", "", "" } },
        { "EQ 2",      "",      { "b2gain", "b2freq", "b2q", "" },
                                { "eq_on", "", "", "" } },
        { "EQ 3",      "",      { "b3gain", "b3freq", "b3q", "b3type" },
                                { "eq_on", "", "", "" } },
        { "Dyn",       "",      { "compthres", "compratio", "attack", "release" },
                                { "dyn_on", "", "", "" } },
        { "Expander",  "",      { "expthres", "expratio", "dyngain", "" },
                                { "dyn_on", "", "", "" } },
        { "AutoLevel", "",      { "maxgain", "headroom", "risetime", "" },
                                { "al_on", "", "", "" } },
        { "Output",    "out",   { "crossfeed", "delay", "reflevel", "fxreturn" },
                                { "loopback", "talkbacksel", "phase", "phaseR" } },
        { "Reverb",    "reverb", { "rev_type", "rev_predelay", "rev_roomscale", "rev_time" },
                                 { "rev_on", "", "", "" } },
        { "Reverb 2",  "reverb", { "rev_lowcut", "rev_highcut", "rev_highdamp", "rev_smooth" },
                                 { "", "", "", "" } },
        { "Reverb 3",  "reverb", { "rev_width", "rev_attack", "rev_hold", "rev_release" },
                                 { "", "", "", "" } },
        // TotalMix' order: Delay, BPM, Feedback, Width, High Cut (Volume is the fader).
        { "Echo",      "echo",  { "echo_type", "echo_delay", "echo_bpm", "echo_feedback" },
                                { "echo_on", "", "", "" } },
        { "Echo 2",    "echo",  { "echo_width", "echo_highcut", "", "" },
                                { "", "", "", "" } },
    };
}

// ⇨ VERSION 5 (29.09.2026): FX RETURN AND THE FX ROW. A file with a "strip" list
// replaces the factory pages whole, so without this the new pages would never
// reach anyone who has an rme.json already, Frank included. "Output 2" went
// right after the first page for outputs (FX Ret after Pan, Xfeed, Delay, Ref
// Lvl, Frank 29.09.); the FX pages go to the end. Each only when no page of
// that name is there, so running it twice changes nothing. Since v6 the factory
// has no "Output 2" any more, so that half finds nothing to insert, and v6 puts
// FX Ret on the Output page instead.
void upgradeStripPagesToV5(std::vector<StripPage>& pages)
{
    const std::vector<StripPage> fac = defaultStripPages();
    auto has = [&](const std::string& name) {
        return std::any_of(pages.begin(), pages.end(),
                           [&](const StripPage& p) { return p.name == name; });
    };
    auto facPage = [&](const std::string& name) -> const StripPage* {
        for (const auto& p : fac) if (p.name == name) return &p;
        return nullptr;
    };
    if (!has("Output 2")) {
        if (const StripPage* o2 = facPage("Output 2")) {
            auto at = std::find_if(pages.begin(), pages.end(),
                                   [](const StripPage& p) { return p.rows == "out"; });
            if (at != pages.end()) pages.insert(at + 1, *o2);
            else                   pages.push_back(*o2);
        }
    }
    for (const char* n : { "Reverb", "Reverb 2", "Reverb 3", "Echo", "Echo 2" })
        if (!has(n))
            if (const StripPage* pg = facPage(n)) pages.push_back(*pg);
}

// ⇨ VERSION 6 (01.10.2026): PAN OFF THE OUTPUT PAGE, FX RET ONTO IT. Pan is on
// the V-Pot above the fader already; without it the Output page has room for FX
// Ret, and an output has eight pages instead of nine (Frank 01.10.2026). Only a
// page still as the factory wrote it changes: the Output page with the v5 pots,
// and "Output 2" either missing (a v4 file) or holding FX Ret alone. A page the
// user arranged stays as it is.
void upgradeStripPagesToV6(std::vector<StripPage>& pages)
{
    const std::string oldPots[4] = { "balpan", "crossfeed", "delay", "reflevel" };
    auto out = std::find_if(pages.begin(), pages.end(), [&](const StripPage& p) {
        return p.name == "Output" && p.rows == "out"
            && std::equal(std::begin(p.pots), std::end(p.pots), std::begin(oldPots));
    });
    if (out == pages.end()) return;
    auto o2 = std::find_if(pages.begin(), pages.end(),
                           [](const StripPage& p) { return p.name == "Output 2"; });
    if (o2 != pages.end()) {
        const StripPage& q = *o2;
        const bool factory = q.rows == "out" && q.pots[0] == "fxreturn"
            && q.pots[1].empty() && q.pots[2].empty() && q.pots[3].empty()
            && q.keys[0].empty() && q.keys[1].empty() && q.keys[2].empty() && q.keys[3].empty();
        if (!factory) return;
    }
    const std::string newPots[4] = { "crossfeed", "delay", "reflevel", "fxreturn" };
    std::copy(std::begin(newPots), std::end(newPots), std::begin(out->pots));
    if (o2 != pages.end()) pages.erase(o2);
}

std::string configToJson(const Config& c)
{
    // The host is the only free text. It is an address, so quotes and
    // backslashes are not expected; they are dropped rather than escaped, which
    // keeps the file readable and parseable either way.
    std::string host;
    for (const char ch : c.host)
        if (ch != '"' && ch != '\\' && static_cast<unsigned char>(ch) >= 0x20) host += ch;
    auto clean = [](const std::string& v) {
        std::string o;
        for (const char ch : v)
            if (ch != '"' && ch != '\\' && static_cast<unsigned char>(ch) >= 0x20) o += ch;
        return o;
    };
    std::string j;
    char buf[512];
    snprintf(buf, sizeof(buf),
        "{\n"
        "  \"version\": 6,\n"
        "  \"enabled\": %s,\n"
        "  \"connection\": { \"host\": \"%s\", \"send\": %d, \"receive\": %d },\n",
        c.enabled ? "true" : "false", host.c_str(), c.sendPort, c.recvPort);
    j += buf;
    j += "  \"vpots\": [\n";
    for (int i = 0; i < Config::kVpotSlots; ++i) {
        snprintf(buf, sizeof(buf),
            "    { \"target\": \"%s\", \"turn\": \"%s\", \"push\": \"%s\" }%s\n",
            clean(c.vpots[i].target).c_str(), clean(c.vpots[i].turn).c_str(),
            clean(c.vpots[i].push).c_str(), i < Config::kVpotSlots - 1 ? "," : "");
        j += buf;
    }
    j += "  ],\n";
    snprintf(buf, sizeof(buf),
        "  \"jog\": { \"target\": \"%s\", \"stepDb\": %.2f },\n"
        "  \"steps\": { \"vpotDb\": %.2f, \"uf1Speed\": %.2f, \"uf8Speed\": %.2f },\n"
        "  \"sleep\": { \"enabled\": %s, \"minutes\": %d },\n",
        clean(c.jogTarget).c_str(), c.jogStepDb, c.vpotStepDb, c.uf1PotSpeed, c.uf8PotSpeed,
        c.sleepEnabled ? "true" : "false", c.sleepMinutes);
    j += buf;
    j += std::string("  \"uf8\": { \"showMainOnChange\": ")
       + (c.uf8ShowMainOnChange ? "true" : "false") + ", \"submixKeys\": [";
    for (int i = 0; i < Config::kUf8SubmixKeys; ++i)
        j += std::string(i ? ", " : "") + "\"" + clean(c.uf8SubmixKeys[i]) + "\"";
    j += "],\n    \"submixLeds\": [";
    for (int i = 0; i < Config::kUf8SubmixKeys; ++i) {
        const KeyColours& k = c.uf8SubmixLeds[i];
        snprintf(buf, sizeof(buf),
            "%s{ \"on\": \"%06X\", \"onBri\": %d, \"off\": \"%06X\", \"offBri\": %d }",
            i ? ", " : "", static_cast<unsigned>(k.on & 0xFFFFFFu), k.onBri,
            static_cast<unsigned>(k.off & 0xFFFFFFu), k.offBri);
        j += buf;
    }
    j += "] },\n";
    snprintf(buf, sizeof(buf),
        "  \"brightness\": { \"led\": %d, \"lcd\": %d },\n"
        "  \"surfaces\": { \"uf1\": %s, \"uf8\": %s, \"uc1\": %s },\n",
        c.brightLed, c.brightLcd,
        c.uf1Enabled ? "true" : "false", c.uf8Enabled ? "true" : "false",
        c.uc1Enabled ? "true" : "false");
    j += buf;
    snprintf(buf, sizeof(buf), "  \"daw\": { \"enabled\": %s, \"port\": %d, \"slots\": [",
             c.dawEnabled ? "true" : "false", c.dawPort);
    j += buf;
    for (int i = 0; i < Config::kDawSlots; ++i) {
        const Config::DawSlot& s = c.dawSlots[static_cast<size_t>(i)];
        j += std::string(i ? ", " : " ") + "{ \"on\": " + (s.on ? "true" : "false")
           + ", \"dialect\": \"" + clean(s.dialect) + "\", \"profile\": \"" + clean(s.profile) + "\" }";
    }
    j += " ] },\n";
    j += "  \"layerKeys\": [";
    for (int i = 0; i < Config::kLayerKeys; ++i)
        j += std::string(i ? ", " : "") + "\"" + clean(c.layerKeys[static_cast<size_t>(i)]) + "\"";
    j += "],\n";
    j += "  \"colours\": [";
    for (int i = 0; i < 9; ++i) {
        snprintf(buf, sizeof(buf), "%s%d", i ? ", " : "", c.colourMap[i]);
        j += buf;
    }
    j += "],\n";
    // The channel view, one page per line so it stays editable by hand.
    j += "  \"strip\": [\n";
    auto quad = [&](const std::string (&a)[4]) {
        std::string o = "[";
        for (int i = 0; i < 4; ++i)
            o += std::string(i ? ", " : "") + "\"" + clean(a[i]) + "\"";
        return o + "]";
    };
    for (std::size_t i = 0; i < c.stripPages.size(); ++i) {
        const StripPage& pg = c.stripPages[i];
        j += "    { \"name\": \"" + clean(pg.name) + "\", \"rows\": \"" + clean(pg.rows)
           + "\", \"pots\": " + quad(pg.pots) + ", \"keys\": " + quad(pg.keys) + " }"
           + (i + 1 < c.stripPages.size() ? ",\n" : "\n");
    }
    j += "  ]\n}\n";
    return j;
}

bool configFromJson(const std::string& json, Config& out)
{
    wdl_json_parser p;
    const wdl_json_element* root = p.parse(json.c_str(), static_cast<int>(json.size()));
    JsonTreeGuard guard{p, root};
    if (!root || !root->is_object()) return false;

    Config c = out;
    int version = 1;
    if (const char* v = root->get_string_by_name("version", true)) version = std::atoi(v);
    if (const char* v = root->get_string_by_name("enabled", true))
        c.enabled = (std::strcmp(v, "true") == 0 || std::strcmp(v, "1") == 0);
    if (const wdl_json_element* conn = root->get_item_by_name("connection");
        conn && conn->is_object()) {
        if (const char* v = conn->get_string_by_name("host")) c.host = v;
        if (const char* v = conn->get_string_by_name("send", true))    c.sendPort = std::atoi(v);
        if (const char* v = conn->get_string_by_name("receive", true)) c.recvPort = std::atoi(v);
    }
    if (const wdl_json_element* arr = root->get_item_by_name("vpots"); arr && arr->is_array()) {
        // v2 had four pots: they stay bank 1, and bank 2 keeps its defaults.
        for (int i = 0; i < Config::kVpotSlots; ++i) {
            const wdl_json_element* e = arr->enum_item(i);
            if (!e || !e->is_object()) continue;
            if (const char* v = e->get_string_by_name("target")) c.vpots[i].target = v;
            if (const char* v = e->get_string_by_name("turn"))   c.vpots[i].turn   = v;
            if (const char* v = e->get_string_by_name("push"))   c.vpots[i].push   = v;
            // v1 wrote the old default "select" for every pot. Frank 21.09.:
            // a push on Phones 1-4 must not move the fader, it picks the
            // submix. v1 had no way to say "select" on purpose, so all of it
            // goes.
            if (version < 2 && c.vpots[i].push == "select") c.vpots[i].push = "submix";
        }
    }
    if (const wdl_json_element* jog = root->get_item_by_name("jog"); jog && jog->is_object()) {
        if (const char* v = jog->get_string_by_name("target")) c.jogTarget = v;
        if (const char* v = jog->get_string_by_name("stepDb", true)) c.jogStepDb = std::atof(v);
    }
    if (const wdl_json_element* st = root->get_item_by_name("steps"); st && st->is_object()) {
        if (const char* v = st->get_string_by_name("vpotDb", true))   c.vpotStepDb  = std::atof(v);
        if (const char* v = st->get_string_by_name("uf1Speed", true)) c.uf1PotSpeed = std::atof(v);
        if (const char* v = st->get_string_by_name("uf8Speed", true)) c.uf8PotSpeed = std::atof(v);
    }
    if (const wdl_json_element* sl = root->get_item_by_name("sleep"); sl && sl->is_object()) {
        if (const char* v = sl->get_string_by_name("enabled", true))
            c.sleepEnabled = (std::strcmp(v, "true") == 0 || std::strcmp(v, "1") == 0);
        if (const char* v = sl->get_string_by_name("minutes", true)) c.sleepMinutes = std::atoi(v);
    }
    if (const wdl_json_element* u8 = root->get_item_by_name("uf8"); u8 && u8->is_object()) {
        if (const char* v = u8->get_string_by_name("showMainOnChange", true))
            c.uf8ShowMainOnChange = (std::strcmp(v, "true") == 0 || std::strcmp(v, "1") == 0);
        if (const wdl_json_element* keys = u8->get_item_by_name("submixKeys"); keys && keys->is_array())
            for (int i = 0; i < Config::kUf8SubmixKeys; ++i)
                if (const wdl_json_element* e = keys->enum_item(i))
                    if (const char* v = e->get_string_value()) c.uf8SubmixKeys[i] = v;
        if (const wdl_json_element* leds = u8->get_item_by_name("submixLeds"); leds && leds->is_array())
            for (int i = 0; i < Config::kUf8SubmixKeys; ++i) {
                const wdl_json_element* e = leds->enum_item(i);
                if (!e || !e->is_object()) continue;
                KeyColours& k = c.uf8SubmixLeds[i];
                auto bri = [](const char* v) { return std::clamp(std::atoi(v), 0, 2); };
                if (const char* v = e->get_string_by_name("on"))
                    k.on = static_cast<std::uint32_t>(std::strtoul(v, nullptr, 16)) & 0xFFFFFFu;
                if (const char* v = e->get_string_by_name("off"))
                    k.off = static_cast<std::uint32_t>(std::strtoul(v, nullptr, 16)) & 0xFFFFFFu;
                if (const char* v = e->get_string_by_name("onBri", true))  k.onBri  = bri(v);
                if (const char* v = e->get_string_by_name("offBri", true)) k.offBri = bri(v);
            }
    }
    if (const wdl_json_element* br = root->get_item_by_name("brightness"); br && br->is_object()) {
        if (const char* v = br->get_string_by_name("led", true)) c.brightLed = std::atoi(v);
        if (const char* v = br->get_string_by_name("lcd", true)) c.brightLcd = std::atoi(v);
    }
    if (const wdl_json_element* sf = root->get_item_by_name("surfaces"); sf && sf->is_object()) {
        if (const char* v = sf->get_string_by_name("uf1", true))
            c.uf1Enabled = !(std::strcmp(v, "false") == 0 || std::strcmp(v, "0") == 0);
        if (const char* v = sf->get_string_by_name("uf8", true))
            c.uf8Enabled = !(std::strcmp(v, "false") == 0 || std::strcmp(v, "0") == 0);
        if (const char* v = sf->get_string_by_name("uc1", true))
            c.uc1Enabled = !(std::strcmp(v, "false") == 0 || std::strcmp(v, "0") == 0);
    }
    if (const wdl_json_element* dw = root->get_item_by_name("daw"); dw && dw->is_object()) {
        if (const char* v = dw->get_string_by_name("enabled", true))
            c.dawEnabled = (std::strcmp(v, "true") == 0 || std::strcmp(v, "1") == 0);
        if (const char* v = dw->get_string_by_name("port", true)) {
            const int p = std::atoi(v);
            c.dawPort = (p >= 1 && p <= 65535) ? p : Config::kDawPortDefault;
        }
        if (const wdl_json_element* sl = dw->get_item_by_name("slots"); sl && sl->is_array())
            for (int i = 0; i < Config::kDawSlots; ++i) {
                const wdl_json_element* e = sl->enum_item(i);
                if (!e || !e->is_object()) continue;
                Config::DawSlot& s = c.dawSlots[static_cast<size_t>(i)];
                if (const char* v = e->get_string_by_name("on", true))
                    s.on = (std::strcmp(v, "true") == 0 || std::strcmp(v, "1") == 0);
                if (const char* v = e->get_string_by_name("dialect"); v && *v) s.dialect = v;
                if (const char* v = e->get_string_by_name("profile"); v && *v) s.profile = v;
            }
    }
    if (const wdl_json_element* lk = root->get_item_by_name("layerKeys"); lk && lk->is_array())
        for (int i = 0; i < Config::kLayerKeys; ++i)
            if (const wdl_json_element* e = lk->enum_item(i))
                if (const char* v = e->get_string_value()) c.layerKeys[static_cast<size_t>(i)] = v;
    if (const wdl_json_element* arr = root->get_item_by_name("colours"); arr && arr->is_array())
        for (int i = 0; i < 9; ++i)
            if (const wdl_json_element* e = arr->enum_item(i))
                if (const char* v = e->get_string_value(true)) c.colourMap[i] = std::atoi(v) & 0x0F;
    // A file without "strip" (v2 and older) keeps the factory pages.
    if (const wdl_json_element* arr = root->get_item_by_name("strip"); arr && arr->is_array()) {
        std::vector<StripPage> pages;
        for (int i = 0; ; ++i) {
            const wdl_json_element* e = arr->enum_item(i);
            if (!e) break;
            if (!e->is_object()) continue;
            StripPage pg;
            if (const char* v = e->get_string_by_name("name")) pg.name = v;
            if (const char* v = e->get_string_by_name("rows")) pg.rows = v;
            auto quad = [&](const char* key, std::string (&out)[4]) {
                const wdl_json_element* q = e->get_item_by_name(key);
                if (!q || !q->is_array()) return;
                for (int k = 0; k < 4; ++k)
                    if (const wdl_json_element* s = q->enum_item(k))
                        if (const char* v = s->get_string_value()) out[k] = v;
            };
            quad("pots", pg.pots);
            quad("keys", pg.keys);
            pages.push_back(std::move(pg));
        }
        if (!pages.empty()) {
            if (version < 5) upgradeStripPagesToV5(pages);
            if (version < 6) upgradeStripPagesToV6(pages);
            c.stripPages = std::move(pages);
        }
    }
    if (!(c.jogStepDb > 0.0 && c.jogStepDb <= 12.0))   c.jogStepDb  = Config{}.jogStepDb;
    if (!(c.vpotStepDb > 0.0 && c.vpotStepDb <= 12.0)) c.vpotStepDb = Config{}.vpotStepDb;
    if (!(c.uf1PotSpeed >= Config::kPotSpeedMin && c.uf1PotSpeed <= Config::kPotSpeedMax)) c.uf1PotSpeed = Config{}.uf1PotSpeed;
    if (!(c.uf8PotSpeed >= Config::kPotSpeedMin && c.uf8PotSpeed <= Config::kPotSpeedMax)) c.uf8PotSpeed = Config{}.uf8PotSpeed;
    if (c.sleepMinutes < 1 || c.sleepMinutes > 99) c.sleepMinutes = Config{}.sleepMinutes;
    if (c.brightLed < 0 || c.brightLed > 4) c.brightLed = Config{}.brightLed;
    if (c.brightLcd < 0 || c.brightLcd > 4) c.brightLcd = Config{}.brightLcd;
    if (c.sendPort <= 0 || c.sendPort > 65535) c.sendPort = Config{}.sendPort;
    if (c.recvPort <= 0 || c.recvPort > 65535) c.recvPort = Config{}.recvPort;
    if (c.host.empty()) c.host = Config{}.host;
    out = c;
    return true;
}

// ── the "no echo" workaround ─────────────────────────────────────────────────

// ⇨ THE OSC TRACE (26.09.2026, for the fader that jumped back after the jog).
// Every message out and in, level meters excluded (they are 333/s), with a ms
// timestamp, to <log dir>/rme_osc_trace.log. Off unless switched on.
static std::atomic<bool> g_oscTrace{false};
void setOscTrace(bool on) { g_oscTrace.store(on); }
static void oscTrace_(char dir, const std::string& address, double value)
{
    if (!g_oscTrace.load(std::memory_order_relaxed)) return;
    if (address.rfind("/level/", 0) == 0) return;
    if (FILE* f = std::fopen(uf8::logPath("rme_osc_trace.log").c_str(), "a")) {
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
        std::fprintf(f, "[%lld] %c %s %.4f\n", static_cast<long long>(ms), dir,
                     address.c_str(), value);
        std::fclose(f);
    }
}

Message localEcho(const std::string& address, float value)
{
    Message m;
    const std::string kLin = "/faderlin";
    if (address.size() > kLin.size()
        && address.compare(address.size() - kLin.size(), kLin.size(), kLin) == 0) {
        const std::string stem = address.substr(0, address.size() - kLin.size());
        // /output/<n>/faderlin reports as /output/<n>/volume,
        // /mix/<in|pb>/<n>/<bus>/faderlin as .../fader.
        m.address = (stem.rfind("/mix/", 0) == 0) ? stem + "/fader" : stem + "/volume";
        m.args.push_back(Arg::fromFloat(static_cast<float>(faderlinToDb(value))));
        return m;
    }
    m.address = address;
    m.args.push_back(Arg::fromFloat(value));
    return m;
}

// ── manager ──────────────────────────────────────────────────────────────────

Manager& manager()
{
    static Manager m;
    return m;
}

Manager::~Manager() { stop(); }

void Manager::start()
{
    if (run_.exchange(true)) return;
    worker_ = std::thread([this] { workerLoop(); });
}

void Manager::stop()
{
    if (!run_.exchange(false)) return;
    if (worker_.joinable()) worker_.join();
}

Config Manager::config() const
{
    std::lock_guard<std::mutex> lk(mx_);
    return cfg_;
}

void Manager::setConfig(const Config& c)
{
    {
        std::lock_guard<std::mutex> lk(mx_);
        const std::string before = configToJson(cfg_);
        if (configToJson(c) == before) return;
        if (!c.sameConnection(cfg_)) ++cfgGen_;   // only then reconnect
        cfg_ = c;
    }
    cfgDirty_.store(true);
}

std::string Manager::status() const
{
    std::lock_guard<std::mutex> lk(mx_);
    return status_;
}

Manager::ControlRoom Manager::controlRoom() const
{
    std::lock_guard<std::mutex> lk(mx_);
    return { state_.dim, state_.mono, state_.speakerB, state_.talkback, state_.mainOut,
             state_.externalIn, state_.muteFx, state_.linkAB };
}

Manager::Scenes Manager::scenes() const
{
    std::lock_guard<std::mutex> lk(mx_);
    Scenes sc;
    for (int i = 0; i < 8; ++i) sc.snapshot[i] = state_.snapshot[i];
    sc.lastLayout = state_.lastLayout;
    return sc;
}

static std::int64_t steadyMsNow()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}

void Manager::setRoundSink(std::function<void(const NameRound&)> sink)
{
    std::lock_guard<std::mutex> lk(mx_);
    roundSink_ = std::move(sink);
}

void Manager::applyNameRoundFrom(const NameRound& round)
{
    if (round.empty()) return;
    bool ask = false;
    {
        std::lock_guard<std::mutex> lk(mx_);
        // Right after a layout loaded from here one miss is enough, as with our
        // own rounds.
        const bool afterLoad = layoutRounds_.load() > 0;
        applyNameRound(state_, round, afterLoad ? 1 : kRoundsToForget);
        if (afterLoad) layoutRounds_.fetch_sub(1);
        // ⇨ A CHANNEL SHOWN AGAIN (Frank 15.12.2026): TotalMix sends this remote
        // only its colour then, and `seen` follows the name (RmeState.cpp), so
        // it would stay off the surfaces. Named in the other remote's round: back
        // at once if we know it, and one round of our own for its values (and for
        // a channel hidden since before ORC started, which we never got). One
        // ask per new set of such channels, so a channel that never names itself
        // here cannot make us ask every 3 s again.
        std::set<std::string> back;
        const auto walk = [&](std::map<int, Channel>& m, const std::set<int>& named, const char* kind) {
            for (const int idx : named) {
                auto it = m.find(idx);
                if (it != m.end() && it->second.seen) continue;
                if (it != m.end() && !it->second.name.empty()) it->second.seen = true;
                back.insert(std::string(kind) + std::to_string(idx));
            }
        };
        walk(state_.inputs, round.inputs, "in");
        walk(state_.playbacks, round.playbacks, "pb");
        walk(state_.outputs, round.outputs, "out");
        if (!back.empty() && back != shownAgainAsked_) {
            shownAgainAsked_ = back;
            ask = true;
        } else if (back.empty()) {
            shownAgainAsked_.clear();
        }
    }
    extRoundMs_.store(steadyMsNow());
    rev_.fetch_add(1);
    if (ask) refreshReq_.store(true);
}

Manager::Visible Manager::visible() const
{
    std::lock_guard<std::mutex> lk(mx_);
    return visible_;
}

State Manager::snapshot() const
{
    std::lock_guard<std::mutex> lk(mx_);
    return state_;
}

void Manager::send(const std::string& address, float value)
{
    if (address.empty() || address[0] != '/') return;
    {
        std::lock_guard<std::mutex> lk(mx_);
        if (!cfg_.enabled) return;
        queue_.emplace_back(address, value);
        if (roundsMs_.load() > 0) writtenSinceAsk_.insert(address);
        oscTrace_('>', address, value);
        const std::uint64_t flips = state_.stereoFlips;
        ingest(state_, localEcho(address, value));
        // Our own link or unlink: ask again after the write (queue first).
        if (state_.stereoFlips != flips) refreshReq_.store(true);
        // ⇨ A LAYOUT LOADED FROM HERE: ask at once, and a channel missing from the
        // next rounds is gone after one (Frank 05.11.2026, forum: a layout that
        // hides channels took 5 to 7 s on the surfaces, two rounds of 3 s). Two
        // rounds get the shortcut, because the first can still catch the old layout.
        if (roundsMs_.load() > 0 && address.rfind("/layout/load/", 0) == 0) {
            layoutRounds_.store(kLayoutRounds);
            refreshReq_.store(true);
        }
    }
    rev_.fetch_add(1);
}

void Manager::setStatus(LinkState st, const std::string& text)
{
    link_.store(st);
    std::lock_guard<std::mutex> lk(mx_);
    status_ = text;
}

void Manager::workerLoop()
{
#if defined(_WIN32)
    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);
#endif
    using clock = std::chrono::steady_clock;
    rme_socket_t  sock   = kNoSocket;
    std::uint32_t gen    = 0xFFFFFFFFu;
    Config        cfg;
    sockaddr_in   to{};
    auto          lastAsk     = clock::now() - std::chrono::hours(1);
    auto          lastRx      = clock::now() - std::chrono::hours(1);
    auto          retryAt     = clock::now();
    bool          heardSinceAsk = false;
    // ⇨ TOTALMIX ANSWERS BEFORE IT HAS FINISHED LOADING. The first reply after
    // a reboot or a relaunch can come while TotalMix is still building its
    // mixer, and then only part of the state arrives: soft keys work, faders and
    // switches do not, until someone asks again (forum report 2026-10-12, a slow
    // machine). The 30 s re-ask below never helps, because a running TotalMix
    // is never silent (333 level messages/s). So every time the link comes up we
    // ask twice more, a little later; a reply that was already complete is just
    // sent again.
    constexpr std::chrono::seconds kFollowUps[] = { std::chrono::seconds(3),
                                                    std::chrono::seconds(10) };
    clock::time_point onlineAt{};
    int           followUpsLeft = 0;
    std::vector<std::uint8_t> buf(65536);
    // The round being collected (setRounds): who reported a submix node since
    // the last ask, and when the round counts as over.
    // ⛔ A ROUND ENDS WHEN TOTALMIX HAS FINISHED IT, NOT AFTER A FIXED TIME. It sends
    // about 110 packets per 100 ms with the submix nodes last, so with every channel
    // in the layout they ran from 630 to 2063 ms (StoerPC, 04.11.2026, 60 inputs,
    // 47 playbacks, 47 outputs). A fixed 400 ms saw none and MoreMe stayed empty.
    constexpr std::chrono::milliseconds kRoundEndQuiet{400};
    constexpr std::chrono::seconds      kRoundFirstAnswer{2};
    constexpr std::chrono::seconds      kRoundLimit{15};
    // Levels and the heartbeat run on their own, also between rounds.
    auto partOfRound = [](const std::string& a) {
        return a.rfind("/level/", 0) != 0 && a.rfind("/status/", 0) != 0;
    };
    bool               collecting = false;
    std::vector<int>   collectIn, collectPb;
    clock::time_point  commitAt{};
    constexpr std::chrono::milliseconds kRoundQuietMs{1000};
    NameRound          roundNames;   // the same round's strip names (applyNameRound)
    clock::time_point  lastWrite = clock::now() - std::chrono::hours(1);
    auto noteNode = [&](const std::string& a) {
        // /mix/<in|pb>/<channel>/<submix>/<what>
        if (a.size() < 9 || a.compare(0, 5, "/mix/") != 0 || a[7] != '/') return;
        const bool in = a.compare(5, 2, "in") == 0;
        if (!in && a.compare(5, 2, "pb") != 0) return;
        if (a[8] < '0' || a[8] > '9') return;
        auto& v = in ? collectIn : collectPb;
        const int n = std::atoi(a.c_str() + 8);
        if (std::find(v.begin(), v.end(), n) == v.end()) v.push_back(n);
    };

    auto closeSock = [&] {
        if (sock != kNoSocket) { RME_CLOSE(sock); sock = kNoSocket; }
    };
    auto ask = [&] {
        const auto pkt = encodeFloat("/sendall", 1.0f);
        ::sendto(sock, reinterpret_cast<const char*>(pkt.data()),
                 static_cast<int>(pkt.size()), 0,
                 reinterpret_cast<sockaddr*>(&to), sizeof(to));
        lastAsk = clock::now();
        heardSinceAsk = false;
        // A new ask starts the round afresh, also when the last one was still
        // collecting: stoerme's bridge does the same (clearTimeout, new sets).
        if (roundsMs_.load() > 0) {
            // ⛔ A NEW ASK DOES NOT LIFT THE OLD ROUND'S GUARD. TotalMix sends a round
            // over up to two seconds; its late packets still carry the value from
            // before a write. A second ask in between (the follow-ups after
            // connecting, a stereo flip, a layout load) used to clear the list, and
            // the next late packet moved the fader back (CI macos-x86_64, 05./06.11.2026,
            // test_rme_osc "a late round value"). The list ends with the round's commit.
            const bool underWay = collecting;
            collecting = true;
            collectIn.clear();
            collectPb.clear();
            commitAt = lastAsk + kRoundFirstAnswer;
            roundNames = NameRound{};
            if (!underWay) {
                std::lock_guard<std::mutex> lk(mx_);
                writtenSinceAsk_.clear();
            }
        }
    };

    while (run_.load()) {
        std::uint32_t curGen;
        {
            std::lock_guard<std::mutex> lk(mx_);
            curGen = cfgGen_;
            if (curGen != gen) { cfg = cfg_; }
        }
        if (curGen != gen) {
            gen = curGen;
            closeSock();
            {
                // A different mixer, or the same one on other ports: what we
                // knew no longer describes what is on the other end.
                std::lock_guard<std::mutex> lk(mx_);
                state_ = State{};
                queue_.clear();
                visible_ = Visible{};
            }
            collecting = false;
            rev_.fetch_add(1);
            retryAt = clock::now();
        }

        if (!cfg.enabled) {
            closeSock();
            if (link_.load() != LinkState::Off) setStatus(LinkState::Off, "off");
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
            continue;
        }

        const auto now = clock::now();

        if (sock == kNoSocket) {
            if (now < retryAt) {
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
                continue;
            }
            sock = ::socket(AF_INET, SOCK_DGRAM, 0);
            if (sock == kNoSocket) {
                setStatus(LinkState::PortBusy, "could not open a socket");
                retryAt = now + std::chrono::seconds(3);
                continue;
            }
            const bool local = (cfg.host == "127.0.0.1" || cfg.host == "localhost");
            sockaddr_in me{};
            me.sin_family      = AF_INET;
            me.sin_port        = htons(static_cast<std::uint16_t>(cfg.recvPort));
            // Loopback when TotalMix is on this machine, so the OS never asks
            // whether REAPER may accept connections from the network.
            me.sin_addr.s_addr = htonl(local ? INADDR_LOOPBACK : INADDR_ANY);
            if (::bind(sock, reinterpret_cast<sockaddr*>(&me), sizeof(me)) != 0) {
                closeSock();
                char t[160];
                snprintf(t, sizeof(t),
                    // ⛔ No guesses at which program: those were Frank's (stoerme,
                    // TotalReaper), and ORC runs on machines that have neither.
                    "port %d is in use by another program",
                    cfg.recvPort);
                setStatus(LinkState::PortBusy, t);
                retryAt = now + std::chrono::seconds(3);
                continue;
            }
#if defined(_WIN32)
            // ⛔ Windows answers a send to a port nobody holds with WSAECONNRESET
            // on the next recv, on a UDP socket too. TotalMix not running is a
            // normal state here, not an event for this socket.
            BOOL report = FALSE;
            DWORD unused = 0;
            ::WSAIoctl(sock, _WSAIOW(IOC_VENDOR, 12), &report, sizeof(report), nullptr, 0,
                       &unused, nullptr, nullptr);
            DWORD tv = 100;
#else
            timeval tv{}; tv.tv_usec = 100000;
#endif
            ::setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO,
                         reinterpret_cast<const char*>(&tv), sizeof(tv));
            // A round with every channel in the layout is 1 MB in two seconds
            // (StoerPC, 04.11.2026). What does not fit is lost without a word.
            const int rcvBuf = 2 * 1024 * 1024;
            ::setsockopt(sock, SOL_SOCKET, SO_RCVBUF,
                         reinterpret_cast<const char*>(&rcvBuf), sizeof(rcvBuf));
            to = sockaddr_in{};
            to.sin_family = AF_INET;
            to.sin_port   = htons(static_cast<std::uint16_t>(cfg.sendPort));
            const std::string h = (cfg.host == "localhost") ? "127.0.0.1" : cfg.host;
            if (::inet_pton(AF_INET, h.c_str(), &to.sin_addr) != 1) {
                closeSock();
                setStatus(LinkState::PortBusy, "host is not an IPv4 address: " + cfg.host);
                retryAt = now + std::chrono::seconds(3);
                continue;
            }
            char t[160];
            snprintf(t, sizeof(t), "waiting for TotalMix on %s:%d",
                          h.c_str(), cfg.sendPort);
            setStatus(LinkState::Waiting, t);
            ask();
        }

        // Outgoing first, so a fader move does not wait behind a /sendall reply.
        std::vector<std::pair<std::string, float>> out;
        {
            std::lock_guard<std::mutex> lk(mx_);
            out.swap(queue_);
        }
        if (!out.empty()) lastWrite = clock::now();
        for (const auto& [addr, v] : out) {
            const auto pkt = encodeFloat(addr, v);
            ::sendto(sock, reinterpret_cast<const char*>(pkt.data()),
                     static_cast<int>(pkt.size()), 0,
                     reinterpret_cast<sockaddr*>(&to), sizeof(to));
        }
        if (refreshReq_.exchange(false)) ask();

        const int n = ::recv(sock, reinterpret_cast<char*>(buf.data()),
                             static_cast<int>(buf.size()), 0);
        if (n > 0) {
            std::size_t got = 0;
            bool flipped = false;
            {
                std::lock_guard<std::mutex> lk(mx_);
                const std::uint64_t flips = state_.stereoFlips;
                got = forEachMessage(
                    std::span<const std::uint8_t>(buf.data(), static_cast<std::size_t>(n)),
                    [&](const Message& m) {
                        oscTrace_('<', m.address, m.args.empty() ? 0.0 : m.args[0].number());
                        if (collecting && partOfRound(m.address))
                            commitAt = std::min(clock::now() + kRoundEndQuiet,
                                                lastAsk + kRoundLimit);
                        if (collecting && writtenSinceAsk_.count(m.address)) return;
                        ingest(state_, m);
                        if (collecting) {
                            noteNode(m.address);
                            noteRoundName(roundNames, m.address);
                        }
                    });
                flipped = state_.stereoFlips != flips;
            }
            // A pair linked or unlinked in TotalMix: both halves again.
            if (flipped) refreshReq_.store(true);
            if (got > 0) {
                rev_.fetch_add(1);
                lastRx = clock::now();
                heardSinceAsk = true;
                if (link_.load() != LinkState::Online) {
                    onlineAt      = lastRx;
                    followUpsLeft = static_cast<int>(std::size(kFollowUps));
                    char t[160];
                    snprintf(t, sizeof(t), "connected to TotalMix (%s:%d, answers on %d)",
                                  cfg.host.c_str(), cfg.sendPort, cfg.recvPort);
                    setStatus(LinkState::Online, t);
                }
            }
        }

        if (collecting && clock::now() >= commitAt) {
            std::function<void(const NameRound&)> sink;
            collecting = false;
            std::sort(collectIn.begin(), collectIn.end());
            std::sort(collectPb.begin(), collectPb.end());
            {
                std::lock_guard<std::mutex> lk(mx_);
                visible_.in = collectIn;
                visible_.pb = collectPb;
                ++visible_.round;
                if (!roundNames.empty()) {
                    const bool afterLoad = layoutRounds_.load() > 0;
                    applyNameRound(state_, roundNames, afterLoad ? 1 : kRoundsToForget);
                    if (afterLoad) layoutRounds_.fetch_sub(1);
                }
                writtenSinceAsk_.clear();
                sink = roundSink_;
            }
            rev_.fetch_add(1);
            // The same names to the surfaces' link (setRoundSink), outside our lock.
            if (sink && !roundNames.empty()) sink(roundNames);
        }

        // TotalMix only speaks when something changes, so silence is normal.
        // Every 30 s of it we ask once; no answer within 3 s means it is gone.
        const auto t = clock::now();
        const LinkState ls = link_.load();
        if (ls == LinkState::Online && followUpsLeft > 0) {
            const auto next = kFollowUps[std::size(kFollowUps) - followUpsLeft];
            if (t - onlineAt >= next) { ask(); --followUpsLeft; }
        } else if (ls != LinkState::Online) {
            followUpsLeft = 0;
        }
        if (ls == LinkState::Waiting || ls == LinkState::Silent) {
            if (t - lastAsk > std::chrono::seconds(3)) ask();
        } else if (ls == LinkState::Online) {
            if (!heardSinceAsk && t - lastAsk > std::chrono::seconds(3)
                && lastAsk > lastRx) {
                setStatus(LinkState::Silent,
                          "TotalMix stopped answering (quit, or the remote is off)");
            } else if (const int every = roundsMs_.load();
                       every > 0 && !collecting
                       && !(extRoundMs_.load() && steadyMsNow() - extRoundMs_.load() < kExternalRoundsMs)
                       && t - lastAsk >= std::chrono::milliseconds(every)
                       && t - lastWrite >= kRoundQuietMs) {
                ask();   // the next round (setRounds)
            } else if (t - lastRx > std::chrono::seconds(30)
                       && t - lastAsk > std::chrono::seconds(30)) {
                ask();
            }
        }
    }

    closeSock();
#if defined(_WIN32)
    WSACleanup();
#endif
}

}  // namespace reasixty::rme
