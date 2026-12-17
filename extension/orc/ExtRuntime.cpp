#include "ExtRuntime.h"

#include "ExtJson.h"
#include "ExtNet.h"
#include "ExtOsc.h"
#include "ExtPermit.h"
#include "OrcFiles.h"
#include "Sha256.h"

#include "lua.h"
#include "luacode.h"
#include "lualib.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <exception>
#include <filesystem>
#include <fstream>
#include <limits>
#include <sstream>
#include <system_error>

#if defined(_WIN32)
#include <thread>
#else
#include <pthread.h>
#endif

namespace fs = std::filesystem;

namespace orc::ext {

namespace {

constexpr std::int64_t kNoDeadline = std::numeric_limits<std::int64_t>::max();
constexpr std::size_t  kMaxFileBytes = 4u << 20;     // one .luau file
constexpr std::size_t  kMaxLogBytes  = 1u << 20;     // log.txt before it moves to log.old.txt
constexpr std::size_t  kRecentLines  = 200;
constexpr std::size_t  kMaxLogLine   = 2000;
constexpr const char*  kModulesKey   = "orc.ext.modules";

std::int64_t steadyMs()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}

bool readFile(const std::string& path, std::string& out, std::size_t maxBytes)
{
    std::error_code ec;
    const auto size = fs::file_size(path, ec);
    if (ec || size > maxBytes) return false;
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    std::ostringstream ss;
    ss << f.rdbuf();
    out = ss.str();
    return true;
}

// Writes next to `path` and replaces it in one step (OrcFiles.h: never std::rename).
bool writeFileReplacing(const std::string& path, const std::string& data)
{
    const std::string tmp = path + ".tmp";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        if (!f) return false;
        f << data;
        if (!f) return false;
    }
    return orc_files::replaceFile(tmp, path);
}

// `rel` inside `folder`, after following links: a link that leads out is refused.
bool insideFolder(const std::string& folder, const std::string& rel, std::string& full)
{
    std::error_code ec;
    const fs::path base = fs::weakly_canonical(fs::path(folder), ec);
    if (ec) return false;
    const fs::path p = fs::weakly_canonical(fs::path(folder) / fs::path(rel), ec);
    if (ec) return false;
    const std::string b = base.generic_string(), s = p.generic_string();
    if (s.size() <= b.size() || s.compare(0, b.size(), b) != 0 || s[b.size()] != '/') return false;
    full = p.string();
    return true;
}

std::string clockStamp()
{
    const std::time_t t = std::time(nullptr);
    std::tm tm{};
#if defined(_WIN32)
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    char b[16];
    snprintf(b, sizeof b, "%02d:%02d:%02d", tm.tm_hour, tm.tm_min, tm.tm_sec);
    return b;
}

bool base64Decode(const std::string& in, std::string& out)
{
    auto val = [](unsigned char c) -> int {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return c - 'a' + 26;
        if (c >= '0' && c <= '9') return c - '0' + 52;
        if (c == '+') return 62;
        if (c == '/') return 63;
        return -1;
    };
    out.clear();
    int buf = 0, bits = 0, pad = 0;
    for (unsigned char c : in) {
        if (c == '=') { ++pad; continue; }
        if (c == '\n' || c == '\r' || c == ' ') continue;
        if (pad) return false;   // data after padding
        const int v = val(c);
        if (v < 0) return false;
        buf = (buf << 6) | v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out += static_cast<char>((buf >> bits) & 0xFF);
        }
    }
    return pad <= 2;
}

const char* const kEvents[] = { "start", "stop", "settings", "surfacesLost", "surfacesBack", "modes", "daw" };
// orc.peer.on(...): kept with the others as "peer.<event>".
const char* const kPeerEvents[] = { "connect", "message", "disconnect" };
constexpr std::size_t kMaxPeerLine = 60 * 1024;          // under the socket's 64 KB line
constexpr std::size_t kMaxPeerOut  = 1024 * 1024;        // queued for the app part

constexpr std::size_t kMaxText    = 256;   // one text from a script for a surface or the page
constexpr int         kMaxActions = 64;
constexpr int         kMaxFields  = 64;
constexpr int         kMaxRows    = 32;    // a list (stage 4)
constexpr int         kMaxColumns = 12;
constexpr int         kMaxOptions = 256;   // a choice, Hue lists every lamp, room and scene

// [a-z0-9_] (lowerOnly) or [A-Za-z0-9_], 1 to 64 characters.
bool validKey(const std::string& k, bool lowerOnly)
{
    if (k.empty() || k.size() > 64) return false;
    for (unsigned char c : k) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'
                     || (!lowerOnly && c >= 'A' && c <= 'Z');
        if (!ok) return false;
    }
    return true;
}

// A host name or an address as a user types it: letters, digits, '.', '-', ':'
// (IPv6), at most 253 characters.
bool validAddress(const std::string& a)
{
    if (a.size() > 253) return false;
    for (unsigned char c : a) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')
                     || c == '.' || c == '-' || c == ':';
        if (!ok) return false;
    }
    return true;
}

// "RRGGBB" or "#RRGGBB".
bool parseRgb(std::string s, std::uint32_t& out)
{
    if (!s.empty() && s[0] == '#') s.erase(0, 1);
    if (s.size() != 6) return false;
    std::uint32_t v = 0;
    for (unsigned char c : s) {
        int d = -1;
        if (c >= '0' && c <= '9') d = c - '0';
        else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
        if (d < 0) return false;
        v = (v << 4) | static_cast<std::uint32_t>(d);
    }
    out = v;
    return true;
}

// ── reading a table the script handed in ──────────────────────────────────────
// Each raises a Luau error that names the place (`where`) when the type is wrong.

std::string optText(lua_State* L, int t, const char* k, const char* where)
{
    lua_getfield(L, t, k);
    std::string out;
    if (lua_type(L, -1) == LUA_TSTRING || lua_type(L, -1) == LUA_TNUMBER) {
        size_t n = 0;
        const char* s = lua_tolstring(L, -1, &n);
        out.assign(s, std::min(n, kMaxText));
    } else if (!lua_isnil(L, -1)) {
        luaL_error(L, "%s.%s: text expected", where, k);
    }
    lua_pop(L, 1);
    return out;
}

double optNumber(lua_State* L, int t, const char* k, double dflt, const char* where)
{
    lua_getfield(L, t, k);
    double out = dflt;
    if (lua_type(L, -1) == LUA_TNUMBER) out = lua_tonumber(L, -1);
    else if (!lua_isnil(L, -1)) luaL_error(L, "%s.%s: number expected", where, k);
    lua_pop(L, 1);
    return out;
}

bool optBool(lua_State* L, int t, const char* k, const char* where)
{
    lua_getfield(L, t, k);
    bool out = false;
    if (lua_type(L, -1) == LUA_TBOOLEAN) out = lua_toboolean(L, -1) != 0;
    else if (!lua_isnil(L, -1)) luaL_error(L, "%s.%s: true or false expected", where, k);
    lua_pop(L, 1);
    return out;
}

// A function field: its registry ref, 0 when absent.
int optFunction(lua_State* L, int t, const char* k, const char* where)
{
    lua_getfield(L, t, k);
    int ref = 0;
    if (lua_isfunction(L, -1)) ref = lua_ref(L, -1);
    else if (!lua_isnil(L, -1)) luaL_error(L, "%s.%s: function expected", where, k);
    lua_pop(L, 1);
    return ref;
}

bool optRgb(lua_State* L, int t, const char* k, std::uint32_t& out, const char* where)
{
    const std::string s = optText(L, t, k, where);
    if (s.empty()) return false;
    if (!parseRgb(s, out)) luaL_error(L, "%s.%s: a colour is \"RRGGBB\"", where, k);
    return true;
}

// The value at `idx` as a lamp: "off" / "dim" / "bright", 0 / 1 / 2, or true
// (bright) / false. nil is dark.
int lampAt(lua_State* L, int idx, const char* where, const char* k)
{
    const int ty = lua_type(L, idx);
    if (ty == LUA_TSTRING) {
        const std::string s = lua_tostring(L, idx);
        if (s == "off") return 0;
        if (s == "dim") return 1;
        if (s == "bright") return 2;
    } else if (ty == LUA_TNUMBER) {
        return std::clamp(static_cast<int>(lua_tonumber(L, idx)), 0, 2);
    } else if (ty == LUA_TBOOLEAN) {
        return lua_toboolean(L, idx) ? 2 : 0;
    } else if (ty == LUA_TNIL) {
        return 0;
    }
    luaL_error(L, "%s.%s: \"off\", \"dim\" or \"bright\"", where, k);
    return 0;
}

int optLamp(lua_State* L, int t, const char* k, const char* where)
{
    lua_getfield(L, t, k);
    const int out = lampAt(L, -1, where, k);
    lua_pop(L, 1);
    return out;
}

// show{ keys = { flip = "bright", sendPlugin1 = { lamp = "dim", colour = "FF0000" } } }:
// the lamps of the keys by name, into `out` by the surface's key id.
template <std::size_t N>
void readKeyLamps(lua_State* L, int t, int (*idOf)(const std::string&), std::array<KeyLamp, N>& out,
                  const char* where)
{
    lua_getfield(L, t, "keys");
    if (lua_istable(L, -1)) {
        const int kt = lua_gettop(L);
        lua_pushnil(L);
        while (lua_next(L, kt) != 0) {
            if (lua_type(L, -2) != LUA_TSTRING) luaL_error(L, "%s.keys: keys go by name", where);
            const std::string name = lua_tostring(L, -2);
            const int id = idOf(name);
            if (id < 0 || id >= static_cast<int>(N)) luaL_error(L, "%s.keys: no key \"%s\"", where, name.c_str());
            KeyLamp& k = out[static_cast<size_t>(id)];
            k.set = true;
            if (lua_istable(L, -1)) {
                const int e = lua_gettop(L);
                k.lamp   = optLamp(L, e, "lamp", where);
                k.hasRgb = optRgb(L, e, "colour", k.rgb, where);
            } else {
                k.lamp = lampAt(L, -1, where, name.c_str());
            }
            lua_pop(L, 1);
        }
    } else if (!lua_isnil(L, -1)) {
        luaL_error(L, "%s: keys is not a table", where);
    }
    lua_pop(L, 1);
}

} // namespace

// ── the thread with room for the compiler's recursion ─────────────────────────
// ⛔ 8 MB, like ORC's other threads under Windows (/STACK, orc_windows_settings).
// A macOS std::thread gets 512 KB, and Luau's parser recurses per nesting level.
struct Extension::ThreadHandle {
#if defined(_WIN32)
    std::thread t;
#else
    pthread_t t{};
    bool      started = false;
#endif
};

// ── the host API (plan, block B, stage 1) ─────────────────────────────────────
struct Api {
    static Extension& ext(lua_State* L) { return *Extension::of(L); }

    static int log(lua_State* L)
    {
        std::string line;
        const int n = lua_gettop(L);
        for (int i = 1; i <= n; ++i) {
            size_t len = 0;
            const char* s = luaL_tolstring(L, i, &len);
            if (i > 1) line += ' ';
            line.append(s, len);
            lua_pop(L, 1);
        }
        ext(L).log_(line);
        return 0;
    }

    static int on(lua_State* L)
    {
        const char* name = luaL_checkstring(L, 1);
        luaL_checktype(L, 2, LUA_TFUNCTION);
        bool known = false;
        for (const char* e : kEvents) known = known || !std::strcmp(e, name);
        if (!known) luaL_error(L, "orc.on: no event \"%s\"", name);
        if (!std::strcmp(name, "daw") && !ext(L).manifest_.permissions.daw)
            luaL_error(L, "orc.on: \"daw\" needs the daw permission");
        ext(L).handlers_[name].push_back(lua_ref(L, 2));
        return 0;
    }

    static int addTimer(lua_State* L, bool repeat)
    {
        Extension& x = ext(L);
        double ms = luaL_checknumber(L, 1);
        luaL_checktype(L, 2, LUA_TFUNCTION);
        if (repeat && ms < 10) luaL_error(L, "orc.timer.every: at least 10 ms");
        if (ms < 0) ms = 0;
        if (ms > 86400000.0) ms = 86400000.0;
        if (static_cast<int>(x.timers_.size()) >= x.limits_.maxTimers)
            luaL_error(L, "orc.timer: more than %d timers", x.limits_.maxTimers);
        Extension::Timer t;
        t.due      = x.nowMs_() + static_cast<std::int64_t>(ms);
        t.interval = repeat ? static_cast<int>(ms) : 0;
        t.ref      = lua_ref(L, 2);
        const int id = x.nextTimerId_++;
        x.timers_[id] = t;
        lua_pushinteger(L, id);
        return 1;
    }
    static int timerAfter(lua_State* L) { return addTimer(L, false); }
    static int timerEvery(lua_State* L) { return addTimer(L, true); }
    static int timerCancel(lua_State* L)
    {
        Extension& x = ext(L);
        const int id = luaL_checkinteger(L, 1);
        auto it = x.timers_.find(id);
        if (it != x.timers_.end()) {
            lua_unref(L, it->second.ref);
            x.timers_.erase(it);
        }
        return 0;
    }

    static int now(lua_State* L)
    {
        Extension& x = ext(L);
        lua_pushnumber(L, static_cast<double>(x.nowMs_() - x.startMs_));
        return 1;
    }

    static int storeGet(lua_State* L)
    {
        Extension& x = ext(L);
        const char* k = luaL_checkstring(L, 1);
        auto it = x.store_.find(k);
        if (it == x.store_.end()) { lua_pushnil(L); return 1; }
        std::string err;
        if (!pushJson(L, it->second, err)) luaL_error(L, "orc.store.get: %s", err.c_str());
        return 1;
    }
    static int storeSet(lua_State* L)
    {
        Extension& x = ext(L);
        size_t klen = 0;
        const char* k = luaL_checklstring(L, 1, &klen);
        if (klen == 0 || klen > 256) luaL_error(L, "orc.store.set: a key has 1 to 256 characters");
        const std::string key(k, klen);
        auto it = x.store_.find(key);
        const std::size_t old = it == x.store_.end() ? 0 : key.size() + it->second.size();
        if (lua_isnoneornil(L, 2)) {
            if (it != x.store_.end()) {
                x.storeSize_ -= old;
                x.store_.erase(it);
                x.storeDirty_ = true;
            }
            return 0;
        }
        std::string json, err;
        if (!luaToJson(L, 2, json, err)) luaL_error(L, "orc.store.set: %s", err.c_str());
        const std::size_t neu = key.size() + json.size();
        if (x.storeSize_ - old + neu > x.limits_.storeBytes)
            luaL_error(L, "orc.store.set: the store would exceed %d bytes", static_cast<int>(x.limits_.storeBytes));
        x.storeSize_ = x.storeSize_ - old + neu;
        x.store_[key] = std::move(json);
        x.storeDirty_ = true;
        return 0;
    }

    static int jsonEncode(lua_State* L)
    {
        luaL_checkany(L, 1);
        std::string json, err;
        if (!luaToJson(L, 1, json, err)) luaL_error(L, "orc.json.encode: %s", err.c_str());
        lua_pushlstring(L, json.data(), json.size());
        return 1;
    }
    static int jsonDecode(lua_State* L)
    {
        size_t n = 0;
        const char* s = luaL_checklstring(L, 1, &n);
        std::string err;
        if (!pushJson(L, std::string(s, n), err)) luaL_error(L, "orc.json.decode: %s", err.c_str());
        return 1;
    }

    static int b64Encode(lua_State* L)
    {
        size_t n = 0;
        const char* s = luaL_checklstring(L, 1, &n);
        const std::string out = reasixty::base64Encode(s, n);
        lua_pushlstring(L, out.data(), out.size());
        return 1;
    }
    static int b64Decode(lua_State* L)
    {
        size_t n = 0;
        const char* s = luaL_checklstring(L, 1, &n);
        std::string out;
        if (!base64Decode(std::string(s, n), out)) luaL_error(L, "orc.base64.decode: not base64");
        lua_pushlstring(L, out.data(), out.size());
        return 1;
    }

    static int sha256(lua_State* L)
    {
        size_t n = 0;
        const char* s = luaL_checklstring(L, 1, &n);
        const bool raw = lua_toboolean(L, 2) != 0;
        unsigned char d[32];
        reasixty::sha256(s, n, d);
        if (raw) {
            lua_pushlstring(L, reinterpret_cast<const char*>(d), sizeof d);
        } else {
            char hex[65];
            for (int i = 0; i < 32; ++i) snprintf(hex + 2 * i, 3, "%02x", d[i]);
            lua_pushlstring(L, hex, 64);
        }
        return 1;
    }

    // require("lib/x") or require("lib/x.luau"): a file of this extension, run
    // once, its result kept. Runs inside the caller's call and its limit.
    static int require(lua_State* L)
    {
        Extension& x = ext(L);
        std::string rel = luaL_checkstring(L, 1);
        if (rel.size() < 5 || rel.compare(rel.size() - 5, 5, ".luau") != 0) rel += ".luau";
        if (!safeRelativePath(rel)) luaL_error(L, "require: \"%s\" is not a file of this extension", rel.c_str());

        lua_getfield(L, LUA_REGISTRYINDEX, kModulesKey);
        if (lua_isnil(L, -1)) {
            lua_pop(L, 1);
            lua_createtable(L, 0, 0);
            lua_pushvalue(L, -1);
            lua_setfield(L, LUA_REGISTRYINDEX, kModulesKey);
        }
        const int cache = lua_gettop(L);
        lua_getfield(L, cache, rel.c_str());
        if (!lua_isnil(L, -1)) return 1;
        lua_pop(L, 1);

        for (const auto& l : x.loading_)
            if (l == rel) luaL_error(L, "require: \"%s\" requires itself", rel.c_str());
        if (!x.loadChunk_(L, rel)) lua_error(L);   // the message is on the stack
        struct Loading {
            std::vector<std::string>& v;
            ~Loading() { v.pop_back(); }
        };
        x.loading_.push_back(rel);
        {
            Loading guard{x.loading_};   // an error in the module unwinds through here
            lua_call(L, 0, 1);
        }
        if (lua_isnil(L, -1)) { lua_pop(L, 1); lua_pushboolean(L, 1); }
        lua_pushvalue(L, -1);
        lua_setfield(L, cache, rel.c_str());
        return 1;
    }

    // ── stage 2: the UF8 face ─────────────────────────────────────────────────

    static void needMain(lua_State* L, const char* what)
    {
        if (!ext(L).inMain_) luaL_error(L, "%s: only while the extension loads (in its main chunk)", what);
    }

    // orc.uf8.face{ name, onFader, onTouch, onVpot, onSoftKey, onKey, onLeave }
    static int uf8Face(lua_State* L)
    {
        Extension& x = ext(L);
        needMain(L, "orc.uf8.face");
        const auto& sf = x.manifest_.surfaces;
        if (std::find(sf.begin(), sf.end(), "uf8") == sf.end())
            luaL_error(L, "orc.uf8.face: \"uf8\" is not among the manifest's surfaces");
        if (x.uf8_) luaL_error(L, "orc.uf8.face: an extension has one UF8 face");
        luaL_checktype(L, 1, LUA_TTABLE);
        std::string name = optText(L, 1, "name", "orc.uf8.face");
        if (name.empty()) name = x.manifest_.name;
        Uf8Refs r;
        r.onFader   = optFunction(L, 1, "onFader", "orc.uf8.face");
        r.onTouch   = optFunction(L, 1, "onTouch", "orc.uf8.face");
        r.onVpot    = optFunction(L, 1, "onVpot", "orc.uf8.face");
        r.onSoftKey = optFunction(L, 1, "onSoftKey", "orc.uf8.face");
        r.onKey     = optFunction(L, 1, "onKey", "orc.uf8.face");
        r.onLeave   = optFunction(L, 1, "onLeave", "orc.uf8.face");
        r.onChannel = optFunction(L, 1, "onChannel", "orc.uf8.face");
        r.onButton  = optFunction(L, 1, "onButton", "orc.uf8.face");
        x.uf8_ = std::make_shared<Uf8Link>(x.manifest_.id, name, x.port_, r);
        lua_createtable(L, 0, 1);
        lua_pushcfunction(L, &Api::uf8Show, "show");
        lua_setfield(L, -2, "show");
        lua_setreadonly(L, -1, 1);
        return 1;
    }

    // One strip's fields (face:show and overlay:show alike).
    static void readUf8Strip(lua_State* L, int e, const char* where, Uf8Strip& s)
    {
        s.name    = optText(L, e, "name", where);
        s.value   = optText(L, e, "value", where);
        s.readout = optText(L, e, "readout", where);
        s.unit    = optText(L, e, "unit", where);
        s.type    = optText(L, e, "type", where);
        s.number  = optText(L, e, "number", where);
        s.hasRgb  = optRgb(L, e, "colour", s.rgb, where);
        const double f = optNumber(L, e, "fader", -1, where);
        const double r = optNumber(L, e, "ring", -1, where);
        s.fader = f < 0 ? -1 : std::min(f, 1.0);
        s.ring  = r < 0 ? -1 : std::min(r, 1.0);
        const std::string style = optText(L, e, "ringStyle", where);
        if (!style.empty() && style != "uni" && style != "bi")
            luaL_error(L, "face:show: %s.ringStyle is \"uni\" or \"bi\"", where);
        s.bipolar = style == "bi";
        const double m = std::clamp(optNumber(L, e, "meter", 0, where), 0.0, 1.0);
        s.meterL = std::clamp(optNumber(L, e, "meterL", m, where), 0.0, 1.0);
        s.meterR = std::clamp(optNumber(L, e, "meterR", m, where), 0.0, 1.0);
        s.grComp = std::clamp(optNumber(L, e, "grComp", 0, where), 0.0, 20.0);
        s.grGate = std::clamp(optNumber(L, e, "grGate", 0, where), 0.0, 20.0);
        s.solo  = optBool(L, e, "solo", where);
        s.cut   = optBool(L, e, "cut", where);
        s.sel   = optBool(L, e, "sel", where);
        s.hasSelRgb  = optRgb(L, e, "selColour", s.selRgb, where);
        s.hasSoloRgb = optRgb(L, e, "soloColour", s.soloRgb, where);
        s.hasCutRgb  = optRgb(L, e, "cutColour", s.cutRgb, where);
    }

    // face:show{ strips = {...}, softKeys = {...} }: what the UF8 shows from now on.
    static int uf8Show(lua_State* L)
    {
        Extension& x = ext(L);
        if (!x.uf8_) luaL_error(L, "face:show: no face (orc.uf8.face)");
        const int t = lua_gettop(L) >= 2 ? 2 : 1;   // face:show{...} or face.show{...}
        luaL_checktype(L, t, LUA_TTABLE);
        auto show = std::make_shared<Uf8Show>();
        char where[32];

        lua_getfield(L, t, "strips");
        if (lua_istable(L, -1)) {
            const int st = lua_gettop(L);
            for (int i = 0; i < kUf8Strips; ++i) {
                lua_rawgeti(L, st, i + 1);
                if (lua_istable(L, -1)) {
                    const int e = lua_gettop(L);
                    snprintf(where, sizeof where, "strips[%d]", i + 1);
                    Uf8Strip& s = show->strips[static_cast<size_t>(i)];
                    s.present = true;
                    readUf8Strip(L, e, where, s);
                } else if (!lua_isnil(L, -1)) {
                    luaL_error(L, "face:show: strips[%d] is not a table", i + 1);
                }
                lua_pop(L, 1);
            }
        } else if (!lua_isnil(L, -1)) {
            luaL_error(L, "face:show: strips is not a table");
        }
        lua_pop(L, 1);

        lua_getfield(L, t, "softKeys");
        if (lua_istable(L, -1)) {
            const int st = lua_gettop(L);
            for (int i = 0; i < kUf8Strips; ++i) {
                lua_rawgeti(L, st, i + 1);
                if (lua_istable(L, -1)) {
                    const int e = lua_gettop(L);
                    snprintf(where, sizeof where, "softKeys[%d]", i + 1);
                    Uf8SoftKey& k = show->soft[static_cast<size_t>(i)];
                    k.label = optText(L, e, "label", where);
                    k.lamp  = optLamp(L, e, "lamp", where);
                    std::uint32_t rgb = 0;
                    if (optRgb(L, e, "colour", rgb, where)) k.rgb = rgb;
                } else if (!lua_isnil(L, -1)) {
                    luaL_error(L, "face:show: softKeys[%d] is not a table", i + 1);
                }
                lua_pop(L, 1);
            }
        } else if (!lua_isnil(L, -1)) {
            luaL_error(L, "face:show: softKeys is not a table");
        }
        lua_pop(L, 1);

        readKeyLamps(L, t, &uf8KeyId, show->keys, "face:show");

        x.uf8_->setShow(std::move(show));
        return 0;
    }

    // ── plan 19, F1: the UF8's overlay ─────────────────────────────────────────

    // A field is there (even false): the cell it belongs to is the overlay's.
    static bool has(lua_State* L, int t, const char* key)
    {
        lua_getfield(L, t, key);
        const bool there = !lua_isnil(L, -1);
        lua_pop(L, 1);
        return there;
    }

    // orc.uf8.overlay{ under = { "totalmix", "daw", "faces" }, onFader, onTouch, onVpot,
    //                  onSoftKey, onKey, onChannel, onButton, onLeave }
    static int uf8Overlay(lua_State* L)
    {
        Extension& x = ext(L);
        needMain(L, "orc.uf8.overlay");
        const char* w = "orc.uf8.overlay";
        const auto& sf = x.manifest_.surfaces;
        if (std::find(sf.begin(), sf.end(), "uf8") == sf.end())
            luaL_error(L, "%s: \"uf8\" is not among the manifest's surfaces", w);
        if (x.uf8Ov_) luaL_error(L, "%s: an extension has one UF8 overlay", w);
        luaL_checktype(L, 1, LUA_TTABLE);
        const int under = readUnder(L, w);
        Uf8Refs r;
        r.onFader   = optFunction(L, 1, "onFader", w);
        r.onTouch   = optFunction(L, 1, "onTouch", w);
        r.onVpot    = optFunction(L, 1, "onVpot", w);
        r.onSoftKey = optFunction(L, 1, "onSoftKey", w);
        r.onKey     = optFunction(L, 1, "onKey", w);
        r.onLeave   = optFunction(L, 1, "onLeave", w);
        r.onChannel = optFunction(L, 1, "onChannel", w);
        r.onButton  = optFunction(L, 1, "onButton", w);
        x.uf8Ov_ = std::make_shared<Uf8Overlay>(
            x.manifest_.id, under, std::make_shared<Uf8Link>(x.manifest_.id, x.manifest_.name, x.port_, r));
        lua_createtable(L, 0, 1);
        lua_pushcfunction(L, &Api::uf8OverlayShow, "show");
        lua_setfield(L, -2, "show");
        lua_setreadonly(L, -1, 1);
        return 1;
    }

    // overlay:show{ strips = {...}, softKeys = {...}, keys = {...}, channel = true }:
    // the cells it names are the overlay's from now on, the rest goes back.
    static int uf8OverlayShow(lua_State* L)
    {
        Extension& x = ext(L);
        if (!x.uf8Ov_) luaL_error(L, "overlay:show: no overlay (orc.uf8.overlay)");
        const int t = lua_gettop(L) >= 2 ? 2 : 1;
        luaL_checktype(L, t, LUA_TTABLE);
        auto show = std::make_shared<Uf8OverShow>();
        char where[32];

        lua_getfield(L, t, "strips");
        if (lua_istable(L, -1)) {
            const int st = lua_gettop(L);
            for (int i = 0; i < kUf8Strips; ++i) {
                lua_rawgeti(L, st, i + 1);
                if (lua_istable(L, -1)) {
                    const int e = lua_gettop(L);
                    snprintf(where, sizeof where, "strips[%d]", i + 1);
                    Uf8Strip& s = show->strips[static_cast<size_t>(i)];
                    s.present = true;
                    readUf8Strip(L, e, where, s);
                    auto& own = show->own[static_cast<size_t>(i)];
                    auto any = [&](std::initializer_list<const char*> keys) {
                        for (const char* k : keys) if (has(L, e, k)) return true;
                        return false;
                    };
                    own[static_cast<int>(StripCell::Name)]  = any({ "name", "type", "number", "colour" });
                    own[static_cast<int>(StripCell::Pot)]   = any({ "ring", "ringStyle", "value" });
                    own[static_cast<int>(StripCell::Fader)] = any({ "fader", "readout", "unit" });
                    own[static_cast<int>(StripCell::Solo)]  = any({ "solo", "soloColour" });
                    own[static_cast<int>(StripCell::Cut)]   = any({ "cut", "cutColour" });
                    own[static_cast<int>(StripCell::Sel)]   = any({ "sel", "selColour" });
                    own[static_cast<int>(StripCell::Meter)] = any({ "meter", "meterL", "meterR", "grComp", "grGate" });
                } else if (!lua_isnil(L, -1)) {
                    luaL_error(L, "overlay:show: strips[%d] is not a table", i + 1);
                }
                lua_pop(L, 1);
            }
        } else if (!lua_isnil(L, -1)) {
            luaL_error(L, "overlay:show: strips is not a table");
        }
        lua_pop(L, 1);

        lua_getfield(L, t, "softKeys");
        if (lua_istable(L, -1)) {
            const int st = lua_gettop(L);
            for (int i = 0; i < kUf8Strips; ++i) {
                lua_rawgeti(L, st, i + 1);
                if (lua_istable(L, -1)) {
                    const int e = lua_gettop(L);
                    snprintf(where, sizeof where, "softKeys[%d]", i + 1);
                    Uf8SoftKey& k = show->soft[static_cast<size_t>(i)];
                    k.label = optText(L, e, "label", where);
                    k.lamp  = optLamp(L, e, "lamp", where);
                    std::uint32_t rgb = 0;
                    if (optRgb(L, e, "colour", rgb, where)) k.rgb = rgb;
                    show->softOwn[static_cast<size_t>(i)] = true;
                } else if (!lua_isnil(L, -1)) {
                    luaL_error(L, "overlay:show: softKeys[%d] is not a table", i + 1);
                }
                lua_pop(L, 1);
            }
        } else if (!lua_isnil(L, -1)) {
            luaL_error(L, "overlay:show: softKeys is not a table");
        }
        lua_pop(L, 1);

        readKeyLamps(L, t, &uf8KeyId, show->keys, "overlay:show");
        for (int id = 0; id < 128; ++id) show->keyOwn[static_cast<size_t>(id)] = show->keys[static_cast<size_t>(id)].set;
        show->channel = optBool(L, t, "channel", "overlay:show");

        x.uf8Ov_->setShow(std::move(show));
        return 0;
    }

    // ── stage 2b: the UF1 face ────────────────────────────────────────────────

    // orc.uf1.face{ name, onFader, onTouch, onVpot, onFaderPot, onJog, onChannel,
    //               onSoftKey, onButton, onLeave }
    static int uf1Face(lua_State* L)
    {
        Extension& x = ext(L);
        needMain(L, "orc.uf1.face");
        const auto& sf = x.manifest_.surfaces;
        if (std::find(sf.begin(), sf.end(), "uf1") == sf.end())
            luaL_error(L, "orc.uf1.face: \"uf1\" is not among the manifest's surfaces");
        if (x.uf1_) luaL_error(L, "orc.uf1.face: an extension has one UF1 face");
        luaL_checktype(L, 1, LUA_TTABLE);
        const char* w = "orc.uf1.face";
        std::string name = optText(L, 1, "name", w);
        if (name.empty()) name = x.manifest_.name;
        Uf1Refs r;
        r.onFader    = optFunction(L, 1, "onFader", w);
        r.onTouch    = optFunction(L, 1, "onTouch", w);
        r.onVpot     = optFunction(L, 1, "onVpot", w);
        r.onFaderPot = optFunction(L, 1, "onFaderPot", w);
        r.onJog      = optFunction(L, 1, "onJog", w);
        r.onChannel  = optFunction(L, 1, "onChannel", w);
        r.onSoftKey  = optFunction(L, 1, "onSoftKey", w);
        r.onButton   = optFunction(L, 1, "onButton", w);
        r.onLeave    = optFunction(L, 1, "onLeave", w);
        x.uf1_ = std::make_shared<Uf1Link>(x.manifest_.id, name, x.port_, r);
        lua_createtable(L, 0, 1);
        lua_pushcfunction(L, &Api::uf1Show, "show");
        lua_setfield(L, -2, "show");
        lua_setreadonly(L, -1, 1);
        return 1;
    }

    // A number for both sides, or { l = , r = }.
    static void optPair(lua_State* L, int t, const char* k, float& l, float& r, const char* where)
    {
        lua_getfield(L, t, k);
        if (lua_isnumber(L, -1)) {
            l = r = static_cast<float>(lua_tonumber(L, -1));
        } else if (lua_istable(L, -1)) {
            const int e = lua_gettop(L);
            char w[48];
            snprintf(w, sizeof w, "%s.%s", where, k);
            l = static_cast<float>(optNumber(L, e, "l", l, w));
            r = static_cast<float>(optNumber(L, e, "r", r, w));
        } else if (!lua_isnil(L, -1)) {
            luaL_error(L, "face:show: %s.%s is a number or { l = , r = }", where, k);
        }
        lua_pop(L, 1);
    }
    static void optBoolPair(lua_State* L, int t, const char* k, bool& l, bool& r, const char* where)
    {
        lua_getfield(L, t, k);
        if (lua_isboolean(L, -1)) {
            l = r = lua_toboolean(L, -1) != 0;
        } else if (lua_istable(L, -1)) {
            const int e = lua_gettop(L);
            char w[48];
            snprintf(w, sizeof w, "%s.%s", where, k);
            l = optBool(L, e, "l", w);
            r = optBool(L, e, "r", w);
        } else if (!lua_isnil(L, -1)) {
            luaL_error(L, "face:show: %s.%s is a boolean or { l = , r = }", where, k);
        }
        lua_pop(L, 1);
    }
    // Up to `n` numbers into `out` (the rest keep their value).
    static void optNumbers(lua_State* L, int t, const char* k, float* out, int n, const char* where)
    {
        lua_getfield(L, t, k);
        if (lua_istable(L, -1)) {
            const int e = lua_gettop(L);
            const int len = static_cast<int>(lua_objlen(L, e));
            if (len > n) luaL_error(L, "face:show: %s.%s has at most %d values", where, k, n);
            for (int i = 1; i <= len; ++i) {
                lua_rawgeti(L, e, i);
                if (!lua_isnumber(L, -1)) luaL_error(L, "face:show: %s.%s[%d] is not a number", where, k, i);
                out[i - 1] = static_cast<float>(lua_tonumber(L, -1));
                lua_pop(L, 1);
            }
        } else if (!lua_isnil(L, -1)) {
            luaL_error(L, "face:show: %s.%s is not a list", where, k);
        }
        lua_pop(L, 1);
    }

    // face:show{ screen = "meter", meter = { view, ... } } (plan 19, F5 (12)).
    static void readUf1Meter(lua_State* L, int t, Uf1MeterShow& m)
    {
        lua_getfield(L, t, "meter");
        if (lua_isnil(L, -1)) { lua_pop(L, 1); return; }
        if (!lua_istable(L, -1)) luaL_error(L, "face:show: meter is not a table");
        const int e = lua_gettop(L);
        const char* w = "meter";
        const std::string view = optText(L, e, "view", w);
        if (view.empty() || view == "overview") m.view = Uf1MeterShow::View::Overview;
        else if (view == "analogue")            m.view = Uf1MeterShow::View::Analogue;
        else if (view == "rta")                 m.view = Uf1MeterShow::View::Rta;
        else if (view == "loudness")            m.view = Uf1MeterShow::View::Loudness;
        else luaL_error(L, "face:show: meter.view is overview, analogue, rta or loudness");

        lua_getfield(L, e, "readouts");
        if (lua_istable(L, -1)) {
            const int r = lua_gettop(L);
            const int n = static_cast<int>(lua_objlen(L, r));
            if (n > 6) luaL_error(L, "face:show: meter.readouts has at most 6 fields");
            for (int i = 1; i <= n; ++i) {
                lua_rawgeti(L, r, i);
                if (!lua_isstring(L, -1)) luaL_error(L, "face:show: meter.readouts[%d] is not a text", i);
                m.readouts[static_cast<size_t>(i - 1)] = lua_tostring(L, -1);
                lua_pop(L, 1);
            }
        } else if (!lua_isnil(L, -1)) {
            luaL_error(L, "face:show: meter.readouts is not a list");
        }
        lua_pop(L, 1);

        // Overview.
        optPair(L, e, "rms", m.rmsL, m.rmsR, w);
        optPair(L, e, "peak", m.peakL, m.peakR, w);
        optPair(L, e, "hold", m.holdL, m.holdR, w);
        {
            static const char* kScales[7] = { "nonLinear", "nonLinear2x", "linear", "linear2x", "k20", "k14", "k12" };
            const std::string sc = optText(L, e, "scale", w);
            m.scale = -1;
            if (sc.empty()) m.scale = 0;
            for (int i = 0; i < 7 && m.scale < 0; ++i) if (sc == kScales[i]) m.scale = i;
            if (m.scale < 0)
                luaL_error(L, "face:show: meter.scale is nonLinear, nonLinear2x, linear, linear2x, k20, k14 or k12");
        }
        optBoolPair(L, e, "over", m.overL, m.overR, w);
        optBoolPair(L, e, "latch", m.latchL, m.latchR, w);
        if (has(L, e, "balance")) {
            m.hasBalance = true;
            m.balance = static_cast<float>(std::clamp(optNumber(L, e, "balance", 0, w), -1.0, 1.0));
        }
        if (has(L, e, "correlation")) {
            m.hasCorrelation = true;
            m.correlation = static_cast<float>(std::clamp(optNumber(L, e, "correlation", 0, w), -1.0, 1.0));
        }
        lua_getfield(L, e, "gonio");
        if (lua_istable(L, -1)) {
            const int g = lua_gettop(L);
            const int n = static_cast<int>(lua_objlen(L, g));
            if (n > kGonioDots) luaL_error(L, "face:show: meter.gonio has at most %d dots", kGonioDots);
            m.gonio.reserve(static_cast<size_t>(n));
            for (int i = 1; i <= n; ++i) {
                lua_rawgeti(L, g, i);
                if (!lua_istable(L, -1)) luaL_error(L, "face:show: meter.gonio[%d] is not { x, y, a }", i);
                const int d = lua_gettop(L);
                Uf1MeterShow::Dot dot;
                lua_rawgeti(L, d, 1); dot.x = static_cast<float>(luaL_optnumber(L, -1, 0)); lua_pop(L, 1);
                lua_rawgeti(L, d, 2); dot.y = static_cast<float>(luaL_optnumber(L, -1, 0)); lua_pop(L, 1);
                lua_rawgeti(L, d, 3); dot.a = static_cast<float>(std::clamp(luaL_optnumber(L, -1, 1), 0.0, 1.0)); lua_pop(L, 1);
                m.gonio.push_back(dot);
                lua_pop(L, 1);
            }
        } else if (!lua_isnil(L, -1)) {
            luaL_error(L, "face:show: meter.gonio is not a list");
        }
        lua_pop(L, 1);

        // Analogue.
        m.ppm = optBool(L, e, "ppm", w);
        if (m.ppm) { m.needleL = m.needleR = m.maxL = m.maxR = 0; }   // PPM rests below mark 1
        optPair(L, e, "needle", m.needleL, m.needleR, w);
        optPair(L, e, "maxNeedle", m.maxL, m.maxR, w);

        // RTA.
        optNumbers(L, e, "bands", m.bands.data(), 31, w);
        optNumbers(L, e, "bandHolds", m.bandHolds.data(), 31, w);
        m.top    = static_cast<float>(optNumber(L, e, "top", 0, w));
        m.bottom = static_cast<float>(optNumber(L, e, "bottom", -120, w));
        if (!(m.top > m.bottom)) luaL_error(L, "face:show: meter.top is above meter.bottom");
        { const double hz = optNumber(L, e, "band", 0, w); m.bandHz = hz > 0 ? hz : 0; }

        // Loudness.
        lua_getfield(L, e, "loudness");
        if (lua_istable(L, -1)) {
            const int r = lua_gettop(L);
            const int n = static_cast<int>(lua_objlen(L, r));
            if (n > 4) luaL_error(L, "face:show: meter.loudness has at most 4 readouts");
            char wl[32];
            for (int i = 1; i <= n; ++i) {
                lua_rawgeti(L, r, i);
                if (!lua_istable(L, -1)) luaL_error(L, "face:show: meter.loudness[%d] is not a table", i);
                const int c = lua_gettop(L);
                snprintf(wl, sizeof wl, "meter.loudness[%d]", i);
                auto& o = m.loud[static_cast<size_t>(i - 1)];
                o.value   = optText(L, c, "value", wl);
                o.unit    = optText(L, c, "unit", wl);
                o.caption = optText(L, c, "caption", wl);
                lua_pop(L, 1);
            }
        } else if (!lua_isnil(L, -1)) {
            luaL_error(L, "face:show: meter.loudness is not a list");
        }
        lua_pop(L, 1);
        lua_getfield(L, e, "history");
        if (lua_istable(L, -1)) {
            const int h = lua_gettop(L);
            const int n = static_cast<int>(lua_objlen(L, h));
            if (n > kLoudHistory) luaL_error(L, "face:show: meter.history has at most %d values", kLoudHistory);
            m.history.resize(static_cast<size_t>(n));
            for (int i = 1; i <= n; ++i) {
                lua_rawgeti(L, h, i);
                if (!lua_isnumber(L, -1)) luaL_error(L, "face:show: meter.history[%d] is not a number", i);
                m.history[static_cast<size_t>(i - 1)] = static_cast<float>(lua_tonumber(L, -1));
                lua_pop(L, 1);
            }
        } else if (!lua_isnil(L, -1)) {
            luaL_error(L, "face:show: meter.history is not a list");
        }
        lua_pop(L, 1);
        m.target = optNumber(L, e, "target", -23, w);
        {
            const double rg = optNumber(L, e, "range", 1, w);
            if (rg != 1 && rg != 2 && rg != 3) luaL_error(L, "face:show: meter.range is 1, 2 or 3");
            m.range = static_cast<int>(rg) - 1;
        }
        m.relative  = optBool(L, e, "relative", w);
        m.momentary = static_cast<float>(optNumber(L, e, "momentary", -150, w));
        m.shortTerm = static_cast<float>(optNumber(L, e, "shortTerm", -150, w));
        lua_pop(L, 1);
    }

    // face:show{ strip = {...}, pots = {...}, softKeys = {...}, title, subtitle, time, keys = {...} }
    // A UF1 show's fields (face:show and overlay:show alike).
    static void readUf1Show(lua_State* L, int t, Uf1Show* show)
    {
        const char* w = "face:show";
        show->title     = optText(L, t, "title", w);
        show->subtitle  = optText(L, t, "subtitle", w);
        show->subtitle2 = optText(L, t, "subtitle2", w);
        show->page      = optText(L, t, "page", w);
        show->fine      = optText(L, t, "fine", w);
        show->time      = optText(L, t, "time", w);
        {
            const std::string screen = optText(L, t, "screen", w);
            if (!screen.empty() && screen != "overview" && screen != "eq" && screen != "meter")
                luaL_error(L, "face:show: screen is \"overview\", \"eq\" or \"meter\"");
            show->eqScreen    = screen == "eq";
            show->meterScreen = screen == "meter";
        }
        readUf1Meter(L, t, show->meter);
        lua_getfield(L, t, "eq");
        if (lua_istable(L, -1)) {
            const int et = lua_gettop(L);
            show->eqOn = optBool(L, et, "on", "eq");
            lua_getfield(L, et, "bands");
            if (lua_istable(L, -1)) {
                const int bt = lua_gettop(L);
                const int n = static_cast<int>(lua_objlen(L, bt));
                if (n > kEqBands) luaL_error(L, "face:show: eq.bands has at most %d bands", kEqBands);
                char wb[32];
                for (int i = 1; i <= n; ++i) {
                    lua_rawgeti(L, bt, i);
                    if (!lua_istable(L, -1)) luaL_error(L, "face:show: eq.bands[%d] is not a table", i);
                    const int e = lua_gettop(L);
                    snprintf(wb, sizeof wb, "eq.bands[%d]", i);
                    EqBand b;
                    const std::string type = optText(L, e, "type", wb);
                    if (type.empty() || type == "bell")  b.kind = EqBand::Kind::Bell;
                    else if (type == "lowShelf")         b.kind = EqBand::Kind::LowShelf;
                    else if (type == "highShelf")        b.kind = EqBand::Kind::HighShelf;
                    else if (type == "highPass")         b.kind = EqBand::Kind::HighPass;
                    else if (type == "lowPass")          b.kind = EqBand::Kind::LowPass;
                    else luaL_error(L, "face:show: %s.type is bell, lowShelf, highShelf, highPass or lowPass", wb);
                    b.freq   = std::clamp(optNumber(L, e, "freq", 1000, wb), 10.0, 30000.0);
                    b.gainDb = std::clamp(optNumber(L, e, "gain", 0, wb), -30.0, 30.0);
                    b.q      = std::clamp(optNumber(L, e, "q", 0.7, wb), 0.05, 40.0);
                    b.order  = std::clamp(static_cast<int>(optNumber(L, e, "order", 2, wb)), 1, 8);
                    const std::string shape = optText(L, e, "shape", wb);
                    if (!shape.empty() && shape != "ssl" && shape != "rbj")
                        luaL_error(L, "face:show: %s.shape is \"ssl\" or \"rbj\"", wb);
                    b.rbj = shape == "rbj";
                    show->eqBands.push_back(b);
                    lua_pop(L, 1);
                }
            } else if (!lua_isnil(L, -1)) {
                luaL_error(L, "face:show: eq.bands is not a table");
            }
            lua_pop(L, 1);
        } else if (!lua_isnil(L, -1)) {
            luaL_error(L, "face:show: eq is not a table");
        }
        lua_pop(L, 1);

        lua_getfield(L, t, "strip");
        if (lua_istable(L, -1)) {
            const int e = lua_gettop(L);
            const char* ws = "strip";
            show->name    = optText(L, e, "name", ws);
            show->value   = optText(L, e, "value", ws);
            show->readout = optText(L, e, "readout", ws);
            {
                const std::string unit = optText(L, e, "unit", ws);
                if (!unit.empty() && unit != "dB") luaL_error(L, "face:show: strip.unit is \"dB\" or left out");
                show->dbUnit = !unit.empty();
            }
            show->number  = optText(L, e, "number", ws);
            show->info    = optText(L, e, "info", ws);
            show->softKey = optText(L, e, "softKey", ws);
            show->hasRgb  = optRgb(L, e, "colour", show->rgb, ws);
            const double f = optNumber(L, e, "fader", -1, ws);
            const double r = optNumber(L, e, "ring", -1, ws);
            show->fader = f < 0 ? -1 : std::min(f, 1.0);
            show->ring  = r < 0 ? -1 : std::min(r, 1.0);
            {
                const std::string style = optText(L, e, "ringStyle", ws);
                if (!style.empty() && style != "uni" && style != "bi")
                    luaL_error(L, "face:show: strip.ringStyle is \"uni\" or \"bi\"");
                show->ringCentre = style == "bi";
            }
            const double m = std::clamp(optNumber(L, e, "meter", 0, ws), 0.0, 1.0);
            show->meterL = std::clamp(optNumber(L, e, "meterL", m, ws), 0.0, 1.0);
            show->meterR = std::clamp(optNumber(L, e, "meterR", m, ws), 0.0, 1.0);
            show->grComp = std::clamp(optNumber(L, e, "grComp", 0, ws), 0.0, 20.0);
            show->grGate = std::clamp(optNumber(L, e, "grGate", 0, ws), 0.0, 20.0);
            show->solo  = optBool(L, e, "solo", ws);
            show->cut   = optBool(L, e, "cut", ws);
            show->sel   = optBool(L, e, "sel", ws);
            show->hasSelRgb = optRgb(L, e, "selColour", show->selRgb, ws);
        } else if (!lua_isnil(L, -1)) {
            luaL_error(L, "face:show: strip is not a table");
        }
        lua_pop(L, 1);

        char where[32];
        lua_getfield(L, t, "pots");
        if (lua_istable(L, -1)) {
            const int pt = lua_gettop(L);
            for (int i = 0; i < 4; ++i) {
                lua_rawgeti(L, pt, i + 1);
                if (lua_istable(L, -1)) {
                    const int e = lua_gettop(L);
                    snprintf(where, sizeof where, "pots[%d]", i + 1);
                    Uf1Pot& p = show->pots[static_cast<size_t>(i)];
                    p.name   = optText(L, e, "name", where);
                    p.value  = optText(L, e, "value", where);
                    const double r = optNumber(L, e, "ring", -1, where);
                    p.ring   = r < 0 ? -1 : std::min(r, 1.0);
                    const std::string style = optText(L, e, "ringStyle", where);
                    if (!style.empty() && style != "uni" && style != "bi")
                        luaL_error(L, "face:show: %s.ringStyle is \"uni\" or \"bi\"", where);
                    p.bipolar = style == "bi";
                    p.hasRgb = optRgb(L, e, "colour", p.rgb, where);
                } else if (!lua_isnil(L, -1)) {
                    luaL_error(L, "face:show: pots[%d] is not a table", i + 1);
                }
                lua_pop(L, 1);
            }
        } else if (!lua_isnil(L, -1)) {
            luaL_error(L, "face:show: pots is not a table");
        }
        lua_pop(L, 1);

        lua_getfield(L, t, "softKeys");
        if (lua_istable(L, -1)) {
            const int st = lua_gettop(L);
            for (int i = 0; i < 4; ++i) {
                lua_rawgeti(L, st, i + 1);
                if (lua_istable(L, -1)) {
                    const int e = lua_gettop(L);
                    snprintf(where, sizeof where, "softKeys[%d]", i + 1);
                    Uf8SoftKey& k = show->soft[static_cast<size_t>(i)];
                    k.label = optText(L, e, "label", where);
                    k.lamp  = optLamp(L, e, "lamp", where);
                    std::uint32_t rgb = 0;
                    if (optRgb(L, e, "colour", rgb, where)) k.rgb = rgb;
                } else if (!lua_isnil(L, -1)) {
                    luaL_error(L, "face:show: softKeys[%d] is not a table", i + 1);
                }
                lua_pop(L, 1);
            }
        } else if (!lua_isnil(L, -1)) {
            luaL_error(L, "face:show: softKeys is not a table");
        }
        lua_pop(L, 1);

        readKeyLamps(L, t, &uf1KeyId, show->keys, w);
    }

    static int uf1Show(lua_State* L)
    {
        Extension& x = ext(L);
        if (!x.uf1_) luaL_error(L, "face:show: no face (orc.uf1.face)");
        const int t = lua_gettop(L) >= 2 ? 2 : 1;
        luaL_checktype(L, t, LUA_TTABLE);
        auto show = std::make_shared<Uf1Show>();
        readUf1Show(L, t, show.get());
        x.uf1_->setShow(std::move(show));
        return 0;
    }

    // ── plan 19, F1: the UF1's overlay ─────────────────────────────────────────

    // `under` of an overlay: "totalmix", "daw", "faces"; default the first two.
    static int readUnder(lua_State* L, const char* w)
    {
        int under = 0;
        lua_getfield(L, 1, "under");
        if (lua_istable(L, -1)) {
            const int ut = lua_gettop(L);
            const int n = static_cast<int>(lua_objlen(L, ut));
            for (int i = 1; i <= n; ++i) {
                lua_rawgeti(L, ut, i);
                const std::string u = lua_isstring(L, -1) ? lua_tostring(L, -1) : "";
                if      (u == "totalmix") under |= kUnderTotalMix;
                else if (u == "daw")      under |= kUnderDaw;
                else if (u == "faces")    under |= kUnderFaces;
                else luaL_error(L, "%s: under lists \"totalmix\", \"daw\" or \"faces\"", w);
                lua_pop(L, 1);
            }
        } else if (!lua_isnil(L, -1)) {
            luaL_error(L, "%s: under is a list", w);
        }
        lua_pop(L, 1);
        return under ? under : (kUnderTotalMix | kUnderDaw);
    }

    // orc.uf1.overlay{ under, onFader, onTouch, onVpot, onFaderPot, onJog, onChannel,
    //                  onSoftKey, onButton, onLeave }
    static int uf1Overlay(lua_State* L)
    {
        Extension& x = ext(L);
        needMain(L, "orc.uf1.overlay");
        const char* w = "orc.uf1.overlay";
        const auto& sf = x.manifest_.surfaces;
        if (std::find(sf.begin(), sf.end(), "uf1") == sf.end())
            luaL_error(L, "%s: \"uf1\" is not among the manifest's surfaces", w);
        if (x.uf1Ov_) luaL_error(L, "%s: an extension has one UF1 overlay", w);
        luaL_checktype(L, 1, LUA_TTABLE);
        const int under = readUnder(L, w);
        Uf1Refs r;
        r.onFader    = optFunction(L, 1, "onFader", w);
        r.onTouch    = optFunction(L, 1, "onTouch", w);
        r.onVpot     = optFunction(L, 1, "onVpot", w);
        r.onFaderPot = optFunction(L, 1, "onFaderPot", w);
        r.onJog      = optFunction(L, 1, "onJog", w);
        r.onChannel  = optFunction(L, 1, "onChannel", w);
        r.onSoftKey  = optFunction(L, 1, "onSoftKey", w);
        r.onButton   = optFunction(L, 1, "onButton", w);
        r.onLeave    = optFunction(L, 1, "onLeave", w);
        x.uf1Ov_ = std::make_shared<Uf1Overlay>(
            x.manifest_.id, under, std::make_shared<Uf1Link>(x.manifest_.id, x.manifest_.name, x.port_, r));
        lua_createtable(L, 0, 1);
        lua_pushcfunction(L, &Api::uf1OverlayShow, "show");
        lua_setfield(L, -2, "show");
        lua_setreadonly(L, -1, 1);
        return 1;
    }

    // overlay:show{ strip, pots, softKeys, keys, title ... time, jog = true, channel = true }
    static int uf1OverlayShow(lua_State* L)
    {
        Extension& x = ext(L);
        if (!x.uf1Ov_) luaL_error(L, "overlay:show: no overlay (orc.uf1.overlay)");
        const int t = lua_gettop(L) >= 2 ? 2 : 1;
        luaL_checktype(L, t, LUA_TTABLE);
        if (has(L, t, "screen") || has(L, t, "eq") || has(L, t, "meter"))
            luaL_error(L, "overlay:show: an overlay does not change the screen; screen, eq and meter are a face's");
        auto o = std::make_shared<Uf1OverShow>();
        readUf1Show(L, t, &o->s);
        auto any = [&](int tbl, std::initializer_list<const char*> keys) {
            for (const char* k : keys) if (has(L, tbl, k)) return true;
            return false;
        };
        lua_getfield(L, t, "strip");
        if (lua_istable(L, -1)) {
            const int e = lua_gettop(L);
            auto& own = o->own;
            own[static_cast<int>(Uf1Cell::Name)]           = any(e, { "name", "number", "info", "colour" });
            own[static_cast<int>(Uf1Cell::Fader)]          = any(e, { "fader", "readout", "unit" });
            own[static_cast<int>(Uf1Cell::FaderPot)]       = any(e, { "ring", "ringStyle", "value" });
            own[static_cast<int>(Uf1Cell::ChannelSoftKey)] = any(e, { "softKey" });
            own[static_cast<int>(Uf1Cell::Solo)]           = any(e, { "solo" });
            own[static_cast<int>(Uf1Cell::Cut)]            = any(e, { "cut" });
            own[static_cast<int>(Uf1Cell::Sel)]            = any(e, { "sel", "selColour" });
            own[static_cast<int>(Uf1Cell::Meter)]          = any(e, { "meter", "meterL", "meterR", "grComp", "grGate" });
        }
        lua_pop(L, 1);
        lua_getfield(L, t, "pots");
        if (lua_istable(L, -1)) {
            const int pt = lua_gettop(L);
            for (int i = 0; i < 4; ++i) {
                lua_rawgeti(L, pt, i + 1);
                o->potOwn[static_cast<size_t>(i)] = lua_istable(L, -1);
                lua_pop(L, 1);
            }
        }
        lua_pop(L, 1);
        lua_getfield(L, t, "softKeys");
        if (lua_istable(L, -1)) {
            const int st = lua_gettop(L);
            for (int i = 0; i < 4; ++i) {
                lua_rawgeti(L, st, i + 1);
                o->softOwn[static_cast<size_t>(i)] = lua_istable(L, -1);
                lua_pop(L, 1);
            }
        }
        lua_pop(L, 1);
        for (int id = 0; id < 64; ++id) o->keyOwn[static_cast<size_t>(id)] = o->s.keys[static_cast<size_t>(id)].set;
        const char* hdr[kUf1HeaderCells] = { "title", "subtitle", "subtitle2", "page", "fine" };
        for (int i = 0; i < kUf1HeaderCells; ++i) o->headerOwn[static_cast<size_t>(i)] = has(L, t, hdr[i]);
        o->timeOwn = has(L, t, "time");
        o->jog     = optBool(L, t, "jog", "overlay:show");
        o->channel = optBool(L, t, "channel", "overlay:show");
        x.uf1Ov_->setShow(std::move(o));
        return 0;
    }

    // ── stage 2b: the UC1 face ────────────────────────────────────────────────

    // orc.uc1.face{ name, onKnob, onButton, onLeave }
    static int uc1Face(lua_State* L)
    {
        Extension& x = ext(L);
        needMain(L, "orc.uc1.face");
        const auto& sf = x.manifest_.surfaces;
        if (std::find(sf.begin(), sf.end(), "uc1") == sf.end())
            luaL_error(L, "orc.uc1.face: \"uc1\" is not among the manifest's surfaces");
        if (x.uc1_) luaL_error(L, "orc.uc1.face: an extension has one UC1 face");
        luaL_checktype(L, 1, LUA_TTABLE);
        const char* w = "orc.uc1.face";
        std::string name = optText(L, 1, "name", w);
        if (name.empty()) name = x.manifest_.name;
        Uc1Refs r;
        r.onKnob   = optFunction(L, 1, "onKnob", w);
        r.onButton = optFunction(L, 1, "onButton", w);
        r.onLeave  = optFunction(L, 1, "onLeave", w);
        x.uc1_ = std::make_shared<Uc1Link>(x.manifest_.id, name, x.port_, r);
        lua_createtable(L, 0, 1);
        lua_pushcfunction(L, &Api::uc1Show, "show");
        lua_setfield(L, -2, "show");
        lua_setreadonly(L, -1, 1);
        return 1;
    }

    // face:show{ title, left, right, info, colour, number, readout, busReadout,
    //            knobs = { name = 0..1 }, keys = {...}, meters = { inL, inR, outL, outR } }
    // A UC1 show's fields (face:show and overlay:show alike).
    static void readUc1Show(lua_State* L, int t, Uc1Show* show)
    {
        const char* w = "face:show";
        show->title      = optText(L, t, "title", w);
        show->left       = optText(L, t, "left", w);
        show->right      = optText(L, t, "right", w);
        show->info       = optText(L, t, "info", w);
        show->readout    = optText(L, t, "readout", w);
        show->busReadout = optText(L, t, "busReadout", w);
        show->hasRgb     = optRgb(L, t, "colour", show->rgb, w);
        show->number     = std::clamp(static_cast<int>(optNumber(L, t, "number", 0, w)), 0, 999);

        lua_getfield(L, t, "knobs");
        if (lua_istable(L, -1)) {
            const int kt = lua_gettop(L);
            lua_pushnil(L);
            while (lua_next(L, kt) != 0) {
                if (lua_type(L, -2) != LUA_TSTRING) luaL_error(L, "face:show: knobs go by name");
                const std::string name = lua_tostring(L, -2);
                const int id = uc1KnobId(name);
                if (id < 0) luaL_error(L, "face:show: no knob \"%s\"", name.c_str());
                double v = 0;
                if (lua_type(L, -1) == LUA_TNUMBER) {
                    v = lua_tonumber(L, -1);
                } else if (lua_istable(L, -1)) {
                    // { value = 0..1, dim = true }: a ring of a bypassed section
                    const int e = lua_gettop(L);
                    const std::string where = "knobs." + name;
                    v = optNumber(L, e, "value", -1, where.c_str());
                    show->dim[static_cast<size_t>(id)] = optBool(L, e, "dim", where.c_str());
                } else {
                    luaL_error(L, "face:show: knobs.%s is a number from 0 to 1 or { value, dim }", name.c_str());
                }
                show->rings[static_cast<size_t>(id)] = v < 0 ? -1 : std::min(v, 1.0);
                lua_pop(L, 1);
            }
        } else if (!lua_isnil(L, -1)) {
            luaL_error(L, "face:show: knobs is not a table");
        }
        lua_pop(L, 1);

        lua_getfield(L, t, "meters");
        if (lua_istable(L, -1)) {
            const int e = lua_gettop(L);
            show->meterInL  = std::clamp(optNumber(L, e, "inL", 0, "meters"), 0.0, 1.0);
            show->meterInR  = std::clamp(optNumber(L, e, "inR", 0, "meters"), 0.0, 1.0);
            show->meterOutL = std::clamp(optNumber(L, e, "outL", 0, "meters"), 0.0, 1.0);
            show->meterOutR = std::clamp(optNumber(L, e, "outR", 0, "meters"), 0.0, 1.0);
        } else if (!lua_isnil(L, -1)) {
            luaL_error(L, "face:show: meters is not a table");
        }
        lua_pop(L, 1);

        {
            const std::string screen = optText(L, t, "screen", w);
            if (screen.empty() || screen == "main") show->screen = 0;
            else if (screen == "params")             show->screen = 1;
            else if (screen == "list")               show->screen = 2;
            else luaL_error(L, "face:show: screen is \"main\", \"params\" or \"list\"");
        }
        show->header    = optText(L, t, "header", w);
        show->subheader = optText(L, t, "subheader", w);
        show->value     = optText(L, t, "value", w);
        show->unit      = optText(L, t, "unit", w);
        {
            const double a = optNumber(L, t, "arc", -1, w);
            show->arc = a < 0 ? -1 : std::min(a, 1.0);
        }
        show->active    = optBool(L, t, "active", w);
        lua_getfield(L, t, "rows");
        if (lua_istable(L, -1)) {
            const int rt = lua_gettop(L);
            for (int i = 0; i < 5; ++i) {
                lua_rawgeti(L, rt, i + 1);
                if (lua_isstring(L, -1)) show->rows[static_cast<size_t>(i)] = lua_tostring(L, -1);
                else if (!lua_isnil(L, -1)) luaL_error(L, "face:show: rows[%d] is text", i + 1);
                lua_pop(L, 1);
            }
        } else if (!lua_isnil(L, -1)) {
            luaL_error(L, "face:show: rows is not a table");
        }
        lua_pop(L, 1);
        show->grBus  = std::clamp(optNumber(L, t, "grBus", 0, w), 0.0, 20.0);
        show->grComp = std::clamp(optNumber(L, t, "grComp", 0, w), 0.0, 20.0);
        show->grGate = std::clamp(optNumber(L, t, "grGate", 0, w), 0.0, 20.0);
        lua_getfield(L, t, "busBypass");
        if (lua_isboolean(L, -1)) show->busBypass = lua_toboolean(L, -1) ? 1 : 0;
        else if (!lua_isnil(L, -1)) luaL_error(L, "face:show: busBypass is true or false");
        lua_pop(L, 1);

        readKeyLamps(L, t, &uc1ButtonId, show->keys, w);
    }

    static int uc1Show(lua_State* L)
    {
        Extension& x = ext(L);
        if (!x.uc1_) luaL_error(L, "face:show: no face (orc.uc1.face)");
        const int t = lua_gettop(L) >= 2 ? 2 : 1;
        luaL_checktype(L, t, LUA_TTABLE);
        auto show = std::make_shared<Uc1Show>();
        readUc1Show(L, t, show.get());
        x.uc1_->setShow(std::move(show));
        return 0;
    }

    // ── plan 19, F1: the UC1's overlay ─────────────────────────────────────────

    // orc.uc1.overlay{ under, onKnob, onButton, onLeave }
    static int uc1Overlay(lua_State* L)
    {
        Extension& x = ext(L);
        needMain(L, "orc.uc1.overlay");
        const char* w = "orc.uc1.overlay";
        const auto& sf = x.manifest_.surfaces;
        if (std::find(sf.begin(), sf.end(), "uc1") == sf.end())
            luaL_error(L, "%s: \"uc1\" is not among the manifest's surfaces", w);
        if (x.uc1Ov_) luaL_error(L, "%s: an extension has one UC1 overlay", w);
        luaL_checktype(L, 1, LUA_TTABLE);
        const int under = readUnder(L, w);
        Uc1Refs r;
        r.onKnob   = optFunction(L, 1, "onKnob", w);
        r.onButton = optFunction(L, 1, "onButton", w);
        r.onLeave  = optFunction(L, 1, "onLeave", w);
        x.uc1Ov_ = std::make_shared<Uc1Overlay>(
            x.manifest_.id, under, std::make_shared<Uc1Link>(x.manifest_.id, x.manifest_.name, x.port_, r));
        lua_createtable(L, 0, 1);
        lua_pushcfunction(L, &Api::uc1OverlayShow, "show");
        lua_setfield(L, -2, "show");
        lua_setreadonly(L, -1, 1);
        return 1;
    }

    // overlay:show{ knobs, keys, meters, grBus, grComp, grGate }
    static int uc1OverlayShow(lua_State* L)
    {
        Extension& x = ext(L);
        if (!x.uc1Ov_) luaL_error(L, "overlay:show: no overlay (orc.uc1.overlay)");
        const int t = lua_gettop(L) >= 2 ? 2 : 1;
        luaL_checktype(L, t, LUA_TTABLE);
        for (const char* k : { "title", "left", "right", "info", "colour", "number", "readout", "busReadout",
                               "screen", "header", "subheader", "value", "unit", "arc", "active", "rows", "busBypass" })
            if (has(L, t, k))
                luaL_error(L, "overlay:show: %s is the UC1's display, which stays with what is under the overlay", k);
        auto o = std::make_shared<Uc1OverShow>();
        readUc1Show(L, t, &o->s);
        lua_getfield(L, t, "knobs");
        if (lua_istable(L, -1)) {
            const int kt = lua_gettop(L);
            lua_pushnil(L);
            while (lua_next(L, kt) != 0) {
                const int id = uc1KnobId(lua_tostring(L, -2));   // a name, readUc1Show checked it
                if (id >= 0) o->knobOwn[static_cast<size_t>(id)] = true;
                lua_pop(L, 1);
            }
        }
        lua_pop(L, 1);
        for (int id = 0; id < 32; ++id) o->keyOwn[static_cast<size_t>(id)] = o->s.keys[static_cast<size_t>(id)].set;
        o->meters = has(L, t, "meters");
        o->grBus  = has(L, t, "grBus");
        o->grComp = has(L, t, "grComp");
        o->grGate = has(L, t, "grGate");
        x.uc1Ov_->setShow(std::move(o));
        return 0;
    }

    // ── stage 2: actions ──────────────────────────────────────────────────────

    // orc.actions.add{ id, name, kind = "press" | "toggle", run, state }
    static int actionsAdd(lua_State* L)
    {
        Extension& x = ext(L);
        needMain(L, "orc.actions.add");
        luaL_checktype(L, 1, LUA_TTABLE);
        const std::string id   = optText(L, 1, "id", "orc.actions.add");
        const std::string name = optText(L, 1, "name", "orc.actions.add");
        const std::string label = optText(L, 1, "label", "orc.actions.add");
        std::string kind = optText(L, 1, "kind", "orc.actions.add");
        if (kind.empty()) kind = "press";
        if (!validKey(id, true)) luaL_error(L, "orc.actions.add: id is 1 to 64 of a-z, 0-9, _");
        if (name.empty() || name.size() > 64) luaL_error(L, "orc.actions.add: name has 1 to 64 characters");
        if (label.size() > 12) luaL_error(L, "orc.actions.add: label has at most 12 characters");
        if (kind != "press" && kind != "toggle") luaL_error(L, "orc.actions.add: kind is \"press\" or \"toggle\"");
        for (const auto& a : x.actions_)
            if (a->id == id) luaL_error(L, "orc.actions.add: \"%s\" is there already", id.c_str());
        if (static_cast<int>(x.actions_.size()) >= kMaxActions)
            luaL_error(L, "orc.actions.add: more than %d actions", kMaxActions);
        lua_getfield(L, 1, "run");
        if (!lua_isfunction(L, -1)) luaL_error(L, "orc.actions.add: run is a function");
        lua_pop(L, 1);
        lua_getfield(L, 1, "state");
        const bool hasState = !lua_isnil(L, -1);
        lua_pop(L, 1);
        if (hasState && kind != "toggle") luaL_error(L, "orc.actions.add: only a toggle has a state");
        auto a = std::make_shared<ActionLink>();
        a->extId    = x.manifest_.id;
        a->id       = id;
        a->name     = name;
        a->label    = label;
        a->toggle   = kind == "toggle";
        a->runRef   = optFunction(L, 1, "run", "orc.actions.add");
        a->stateRef = optFunction(L, 1, "state", "orc.actions.add");
        a->port     = x.port_;
        x.actions_.push_back(std::move(a));
        return 0;
    }

    // ── stage 2: the settings page ────────────────────────────────────────────

    // One field of orc.settings.schema, the table at `e`. `inList`: a column of a
    // list (no secret, note or list in a row).
    static Field schemaField(lua_State* L, int e, const char* where, const std::vector<Field>& before, bool inList)
    {
        Field f;
        const std::string ty = optText(L, e, "type", where);
        if (!fieldTypeFrom(ty, f.type)) luaL_error(L, "%s: no type \"%s\"", where, ty.c_str());
        if (inList && (f.type == FieldType::Secret || f.type == FieldType::Note || f.type == FieldType::List))
            luaL_error(L, "%s: a list row has no %s", where, ty.c_str());
        f.key   = optText(L, e, "key", where);
        f.label = optText(L, e, "label", where);
        f.hint  = optText(L, e, "hint", where);
        if (f.type != FieldType::Note || !f.key.empty()) {
            if (!validKey(f.key, false)) luaL_error(L, "%s: key is 1 to 64 of A-Z, a-z, 0-9, _", where);
            for (const auto& o : before)
                if (o.key == f.key) luaL_error(L, "%s: key \"%s\" twice", where, f.key.c_str());
        }
        if (f.type == FieldType::Choice) {
            // Texts (value = what the page shows) or { value, label }. Empty: the
            // script fills them in with orc.settings.options.
            lua_getfield(L, e, "options");
            if (!lua_istable(L, -1)) luaL_error(L, "%s: a choice needs options (an empty list if the script fills them in)", where);
            const int on = lua_objlen(L, -1);
            for (int k = 1; k <= on && k <= kMaxOptions; ++k) {
                lua_rawgeti(L, -1, k);
                Option o;
                if (lua_type(L, -1) == LUA_TSTRING) {
                    o.value = o.label = lua_tostring(L, -1);
                } else if (lua_istable(L, -1)) {
                    o.value = optText(L, lua_gettop(L), "value", where);
                    o.label = optText(L, lua_gettop(L), "label", where);
                    if (o.label.empty()) o.label = o.value;
                } else {
                    luaL_error(L, "%s: an option is a text or { value, label }", where);
                }
                f.options.push_back(std::move(o));
                lua_pop(L, 1);
            }
            lua_pop(L, 1);
        }
        if (f.type == FieldType::Number) {
            f.min = optNumber(L, e, "min", 0, where);
            f.max = optNumber(L, e, "max", 0, where);
        }
        if (f.type == FieldType::Button) {
            f.runRef = optFunction(L, e, "run", where);
            if (!f.runRef) luaL_error(L, "%s: a button needs run", where);
        }
        if (f.type == FieldType::List) {
            f.rows = static_cast<int>(optNumber(L, e, "rows", 0, where));
            if (f.rows < 1 || f.rows > kMaxRows) luaL_error(L, "%s: a list has 1 to %d rows", where, kMaxRows);
            lua_getfield(L, e, "fields");
            if (!lua_istable(L, -1)) luaL_error(L, "%s: a list needs fields", where);
            const int t = lua_gettop(L);
            const int cn = lua_objlen(L, t);
            if (cn < 1 || cn > kMaxColumns) luaL_error(L, "%s: a list has 1 to %d fields", where, kMaxColumns);
            char inner[64];
            for (int c = 1; c <= cn; ++c) {
                lua_rawgeti(L, t, c);
                if (!lua_istable(L, -1)) luaL_error(L, "%s: field %d is not a table", where, c);
                snprintf(inner, sizeof inner, "%s.fields[%d]", where, c);
                f.columns.push_back(schemaField(L, lua_gettop(L), inner, f.columns, true));
                lua_pop(L, 1);
            }
            lua_pop(L, 1);
        }
        lua_getfield(L, e, "default");
        if (!lua_isnil(L, -1)) {
            const int d = lua_gettop(L);
            const int dt = lua_type(L, d);
            const bool okType =
                (f.type == FieldType::Toggle && dt == LUA_TBOOLEAN)
             || ((f.type == FieldType::Number || f.type == FieldType::Colour) && dt == LUA_TNUMBER)
             || ((f.type == FieldType::Text || f.type == FieldType::Address || f.type == FieldType::Choice)
                 && dt == LUA_TSTRING);
            if (!okType) luaL_error(L, "%s: this default does not fit a %s field", where, ty.c_str());
            if (f.type == FieldType::Choice && !f.options.empty()) {
                const std::string v = lua_tostring(L, d);
                bool found = false;
                for (const auto& o : f.options) found = found || o.value == v;
                if (!found) luaL_error(L, "%s: the default is none of the options", where);
            }
            std::string json, err;
            if (!luaToJson(L, d, json, err)) luaL_error(L, "%s: %s", where, err.c_str());
            f.def = json;
        }
        lua_pop(L, 1);
        return f;
    }

    // orc.settings.schema{ { type, key, label, hint, default, options, min, max, run,
    // rows, fields }, ... }
    static int settingsSchema(lua_State* L)
    {
        Extension& x = ext(L);
        needMain(L, "orc.settings.schema");
        if (x.schemaSet_) luaL_error(L, "orc.settings.schema: once per extension");
        luaL_checktype(L, 1, LUA_TTABLE);
        std::vector<Field> fields;
        const int n = lua_objlen(L, 1);
        if (n > kMaxFields) luaL_error(L, "orc.settings.schema: more than %d fields", kMaxFields);
        char where[40];
        for (int i = 1; i <= n; ++i) {
            lua_rawgeti(L, 1, i);
            if (!lua_istable(L, -1)) luaL_error(L, "orc.settings.schema: field %d is not a table", i);
            snprintf(where, sizeof where, "orc.settings.schema[%d]", i);
            fields.push_back(schemaField(L, lua_gettop(L), where, fields, false));
            lua_pop(L, 1);
        }
        x.schema_    = std::move(fields);
        x.schemaSet_ = true;
        return 0;
    }

    static const Field& valueField(lua_State* L, const char* what, const std::string& key)
    {
        const Field* f = ext(L).field_(key);
        if (!f || !fieldHoldsValue(f->type)) luaL_error(L, "%s: no field \"%s\" with a value", what, key.c_str());
        return *f;
    }

    // orc.settings.get(key): what the user set, else the default, else nil. A list
    // gives its rows, each a table of its columns' values.
    static int settingsGet(lua_State* L)
    {
        Extension& x = ext(L);
        const std::string key = luaL_checkstring(L, 1);
        if (const Field* list = x.field_(key); list && list->type == FieldType::List) {
            std::map<std::string, std::string> vals;
            {
                std::lock_guard<std::mutex> lk(x.settingsMu_);
                vals = x.settings_;
            }
            lua_createtable(L, list->rows, 0);
            for (int r = 1; r <= list->rows; ++r) {
                lua_createtable(L, 0, static_cast<int>(list->columns.size()));
                for (const Field& c : list->columns) {
                    if (!fieldHoldsValue(c.type)) continue;
                    const auto it = vals.find(key + "." + std::to_string(r) + "." + c.key);
                    const std::string& json = it != vals.end() ? it->second : c.def;
                    std::string err;
                    if (json.empty() || !pushJson(L, json, err)) continue;
                    lua_setfield(L, -2, c.key.c_str());
                }
                lua_rawseti(L, -2, r);
            }
            return 1;
        }
        const Field& f = valueField(L, "orc.settings.get", key);
        std::string json;
        {
            std::lock_guard<std::mutex> lk(x.settingsMu_);
            auto it = x.settings_.find(key);
            json = it != x.settings_.end() ? it->second : f.def;
        }
        if (json.empty()) { lua_pushnil(L); return 1; }
        std::string err;
        if (!pushJson(L, json, err)) luaL_error(L, "orc.settings.get: %s", err.c_str());
        return 1;
    }

    // orc.settings.status(key, text): a status line on the page.
    static int settingsStatus(lua_State* L)
    {
        Extension& x = ext(L);
        const std::string key = luaL_checkstring(L, 1);
        const Field* f = x.field_(key);
        if (!f || f->type != FieldType::Status) luaL_error(L, "orc.settings.status: no status field \"%s\"", key.c_str());
        size_t n = 0;
        const char* s = lua_isnoneornil(L, 2) ? "" : luaL_checklstring(L, 2, &n);
        std::lock_guard<std::mutex> lk(x.settingsMu_);
        x.status_[key] = std::string(s, std::min(n, kMaxText));
        return 0;
    }

    // orc.settings.propose(key, value): the page offers it, the user takes it or not.
    // nil takes a proposal back.
    static int settingsPropose(lua_State* L)
    {
        Extension& x = ext(L);
        const std::string key = luaL_checkstring(L, 1);
        const Field& f = valueField(L, "orc.settings.propose", key);
        if (f.type == FieldType::Secret) luaL_error(L, "orc.settings.propose: not for a secret");
        if (lua_isnoneornil(L, 2)) {
            std::lock_guard<std::mutex> lk(x.settingsMu_);
            x.proposed_.erase(key);
            return 0;
        }
        std::string text;
        if (lua_type(L, 2) == LUA_TBOOLEAN) text = lua_toboolean(L, 2) ? "1" : "0";
        else if (lua_isstring(L, 2)) text = lua_tostring(L, 2);
        else luaL_error(L, "orc.settings.propose: text, a number or true/false");
        std::string json, err;
        if (!x.settingJson_(f, key, text, json, err)) luaL_error(L, "orc.settings.propose: %s", err.c_str());
        std::lock_guard<std::mutex> lk(x.settingsMu_);
        x.proposed_[key] = text;   // the page's text, checked
        return 0;
    }
    // orc.settings.options(key, { "a", { value = "L1", label = "Desk" }, ... }): a
    // choice's entries, set by the script (Hue's lamps come from the bridge). For a
    // list's column the key is "<list>.<column>" and holds for every row. nil goes
    // back to the schema's.
    static int settingsOptions(lua_State* L)
    {
        Extension& x = ext(L);
        const std::string key = luaL_checkstring(L, 1);
        // "<list>.<column>" is looked up as the column of the first row.
        std::string probe = key;
        if (const std::size_t d = key.find('.'); d != std::string::npos && key.find('.', d + 1) == std::string::npos)
            probe = key.substr(0, d) + ".1" + key.substr(d);
        const Field* f = x.field_(probe);
        if (!f || f->type != FieldType::Choice) luaL_error(L, "orc.settings.options: no choice \"%s\"", key.c_str());
        const std::string ok = optionsKey(probe);
        if (lua_isnoneornil(L, 2)) {
            std::lock_guard<std::mutex> lk(x.settingsMu_);
            x.options_.erase(ok);
            return 0;
        }
        luaL_checktype(L, 2, LUA_TTABLE);
        std::vector<Option> opts;
        const int n = lua_objlen(L, 2);
        if (n > kMaxOptions) luaL_error(L, "orc.settings.options: more than %d", kMaxOptions);
        for (int k = 1; k <= n; ++k) {
            lua_rawgeti(L, 2, k);
            Option o;
            if (lua_type(L, -1) == LUA_TSTRING) {
                o.value = o.label = lua_tostring(L, -1);
            } else if (lua_istable(L, -1)) {
                o.value = optText(L, lua_gettop(L), "value", "orc.settings.options");
                o.label = optText(L, lua_gettop(L), "label", "orc.settings.options");
                if (o.label.empty()) o.label = o.value;
            } else {
                luaL_error(L, "orc.settings.options: an option is a text or { value, label }");
            }
            opts.push_back(std::move(o));
            lua_pop(L, 1);
        }
        std::lock_guard<std::mutex> lk(x.settingsMu_);
        x.options_[ok] = std::move(opts);
        return 0;
    }

    // orc.settings.set(key, value): the script writes a value itself (a preset's
    // name stored from the surface, a list it read). ⛔ Not a secret and not an
    // address (LP3: the user names the devices and types the passwords), except for
    // the extensions ORC brings along: their values also come back from REAPER at
    // the handover (plan section 15). nil: back to the default.
    static int settingsSet(lua_State* L)
    {
        Extension& x = ext(L);
        const std::string key = luaL_checkstring(L, 1);
        const Field& f = valueField(L, "orc.settings.set", key);
        if (f.type == FieldType::Secret && !x.privileged()) luaL_error(L, "orc.settings.set: not for a secret");
        if (f.type == FieldType::Address && !x.privileged())
            luaL_error(L, "orc.settings.set: an address is the user's to enter; use orc.settings.propose");
        std::string json;
        if (!lua_isnoneornil(L, 2)) {
            std::string text;
            if (lua_type(L, 2) == LUA_TBOOLEAN) text = lua_toboolean(L, 2) ? "1" : "0";
            else if (lua_isstring(L, 2)) text = lua_tostring(L, 2);
            else luaL_error(L, "orc.settings.set: text, a number or true/false");
            std::string err;
            if (!x.settingJson_(f, key, text, json, err)) luaL_error(L, "orc.settings.set: %s", err.c_str());
        }
        x.storeSetting_(f, key, json);
        return 0;
    }

    // orc.palette(): the colours ORC's pages offer, { 0xRRGGBB, ... } from 1; a
    // colour field holds the position in it, from 0 (as Settings counts).
    static int palette(lua_State* L)
    {
        const auto pal = orc::ext::palette();
        lua_createtable(L, static_cast<int>(pal.size()), 0);
        for (std::size_t i = 0; i < pal.size(); ++i) {
            lua_pushinteger(L, static_cast<int>(pal[i]));
            lua_rawseti(L, -2, static_cast<int>(i + 1));
        }
        return 1;
    }

    // orc.run(name [, down]): an ORC action by name. Without `down`: one press and
    // its release. With it: that edge only, for an action held down. False when ORC
    // has no action of that name.
    static int run(lua_State* L)
    {
        const std::string name = luaL_checkstring(L, 1);
        if (name.rfind("ext_show", 0) == 0) luaL_error(L, "orc.run: the show actions are the user's");
        bool ok = false;
        if (lua_isnoneornil(L, 2)) {
            ok = orc::ext::runAction(name, true, true);
            if (ok) orc::ext::runAction(name, false, false);
        } else {
            const bool down = lua_toboolean(L, 2);
            ok = orc::ext::runAction(name, down, down);
        }
        lua_pushboolean(L, ok);
        return 1;
    }

    // orc.modifiers(): { shift, cmd, ctrl, alt, surfaceShift }, read at the call.
    static int modifiers(lua_State* L)
    {
        const Modifiers m = orc::ext::modifiers();
        lua_createtable(L, 0, 5);
        lua_pushboolean(L, m.shift);        lua_setfield(L, -2, "shift");
        lua_pushboolean(L, m.cmd);          lua_setfield(L, -2, "cmd");
        lua_pushboolean(L, m.ctrl);         lua_setfield(L, -2, "ctrl");
        lua_pushboolean(L, m.alt);          lua_setfield(L, -2, "alt");
        lua_pushboolean(L, m.surfaceShift); lua_setfield(L, -2, "surfaceShift");
        return 1;
    }

    // ── stage 4: only for the extensions ORC brings along (plan section 15) ──

    // orc.modes.get(key) / orc.modes.set(key, value): Rea-Sixty's values for the
    // handover, in its format (OrcModes.h). Only the keys modesKeyAllowed knows.
    static std::string modesKey(lua_State* L, const char* what)
    {
        const std::string key = luaL_checkstring(L, 1);
        if (!modesKeyAllowed(key)) luaL_error(L, "%s: no key \"%s\"", what, key.c_str());
        return key;
    }
    static int modesGet(lua_State* L)
    {
        const std::string key = modesKey(L, "orc.modes.get");
        const ModesStore m = modesStore();
        const std::string v = m.get ? m.get(key) : std::string();
        lua_pushlstring(L, v.data(), v.size());
        return 1;
    }
    static int modesSet(lua_State* L)
    {
        const std::string key = modesKey(L, "orc.modes.set");
        size_t n = 0;
        const char* v = luaL_checklstring(L, 2, &n);
        const std::string value(v, n);
        // ⛔ A newline cuts the value in REAPER's ExtState (OrcModes.h).
        if (value.find('\n') != std::string::npos || value.find('\r') != std::string::npos)
            luaL_error(L, "orc.modes.set: no newline in a value");
        if (value.size() > 64 * 1024) luaL_error(L, "orc.modes.set: at most 64 KB");
        const ModesStore m = modesStore();
        if (m.set) m.set(key, value);
        return 0;
    }

    // orc.bank.show{ [1..8] = { label = "Live", lamp = "bright" } }: the keys of the
    // TotalMix banks set to "OBS Scenes". A missing entry is a dark key.
    static int bankShow(lua_State* L)
    {
        Extension& x = ext(L);
        luaL_checktype(L, 1, LUA_TTABLE);
        std::array<BankKey, kBankKeys> keys{};
        for (int k = 1; k <= kBankKeys; ++k) {
            lua_rawgeti(L, 1, k);
            if (lua_istable(L, -1)) {
                const int e = lua_gettop(L);
                BankKey& b = keys[static_cast<size_t>(k - 1)];
                b.present = true;
                b.label   = optText(L, e, "label", "orc.bank.show");
                if (b.label.size() > kMaxText) b.label.resize(kMaxText);
                lua_getfield(L, e, "lamp");
                b.lamp = lampAt(L, lua_gettop(L), "orc.bank.show", "lamp");
                lua_pop(L, 1);
            }
            lua_pop(L, 1);
        }
        x.bank_->setKeys(keys);
        x.bankShown_.store(true);
        return 0;
    }
    // orc.bank.on("press", function(key) end), key from 1.
    static int bankOn(lua_State* L)
    {
        const char* name = luaL_checkstring(L, 1);
        luaL_checktype(L, 2, LUA_TFUNCTION);
        if (std::strcmp(name, "press") != 0) luaL_error(L, "orc.bank.on: no event \"%s\"", name);
        ext(L).bank_->addHandler(lua_ref(L, 2));
        return 0;
    }

    // ── stage 3: the network and files ────────────────────────────────────────

    // ⛔ Not in the main chunk, not without the permission, not before the user
    // allowed it (decision E1).
    static void needNet(lua_State* L, const char* what, bool files = false)
    {
        Extension& x = ext(L);
        if (x.inMain_) luaL_error(L, "%s: not while loading; start the network in orc.on(\"start\")", what);
        if (files ? !x.manifest_.permissions.files : x.manifest_.permissions.net.empty())
            luaL_error(L, "%s: the extension has no %s permission", what, files ? "files" : "net");
        if (!x.allowed_.load()) luaL_error(L, "%s: waiting for the user to allow the extension's permissions", what);
    }

    // A string field of up to `max` bytes ("" when absent).
    static std::string optBytes(lua_State* L, int t, const char* k, std::size_t max, const char* where)
    {
        lua_getfield(L, t, k);
        std::string out;
        if (lua_type(L, -1) == LUA_TSTRING) {
            size_t n = 0;
            const char* s = lua_tolstring(L, -1, &n);
            if (n > max) luaL_error(L, "%s.%s: longer than %d bytes", where, k, static_cast<int>(max));
            out.assign(s, n);
        } else if (!lua_isnil(L, -1)) {
            luaL_error(L, "%s.%s: text expected", where, k);
        }
        lua_pop(L, 1);
        return out;
    }

    // A job for the extension's thread: callback `which` of operation `op` with
    // what `push` puts on the stack. `last`: the operation is over, its refs go.
    static Job netCall(int op, int NetOpRef, std::function<int(lua_State*)> push, bool last)
    {
        return [op, NetOpRef, push, last](lua_State* T) -> int {
            Extension& x = *Extension::of(T);
            auto it = x.netOps_.find(op);
            if (it == x.netOps_.end()) return -1;
            const Extension::NetOp& o = it->second;
            const int ref = NetOpRef == 0 ? o.cb : NetOpRef == 1 ? o.onOpen : NetOpRef == 2 ? o.onData
                          : NetOpRef == 3 ? o.onClose : o.onError;
            if (!ref) {
                if (last) x.dropNetOp_(op, T);
                return -1;
            }
            lua_getref(T, ref);
            const int n = push ? push(T) : 0;
            if (last) x.dropNetOp_(op, T);   // the function and its arguments are on the stack
            return n;
        };
    }
    enum { kCb = 0, kOpen = 1, kData = 2, kClose = 3, kError = 4 };

    static int newOp(Extension& x, Extension::NetOp o)
    {
        const int op = x.nextNetOp_++;
        x.netOps_[op] = std::move(o);
        return op;
    }

    // orc.http.request({ method, url, headers, body, timeout, untrustedCert }, function(res) ... end)
    static int httpRequest(lua_State* L)
    {
        Extension& x = ext(L);
        const char* W = "orc.http.request";
        needNet(L, W);
        luaL_checktype(L, 1, LUA_TTABLE);
        luaL_checktype(L, 2, LUA_TFUNCTION);
        net::HttpCall c;
        c.method = optBytes(L, 1, "method", 16, W);
        if (c.method.empty()) c.method = "GET";
        c.url = optBytes(L, 1, "url", 8192, W);
        c.body = optBytes(L, 1, "body", net::kMaxBody, W);
        c.timeoutMs = static_cast<int>(optNumber(L, 1, "timeout", net::kDefaultTimeout, W));
        c.untrustedCert = optBool(L, 1, "untrustedCert", W);
        lua_getfield(L, 1, "headers");
        if (lua_istable(L, -1)) {
            const int ht = lua_gettop(L);
            lua_pushnil(L);
            while (lua_next(L, ht) != 0) {
                if (lua_type(L, -2) != LUA_TSTRING || !lua_isstring(L, -1))
                    luaL_error(L, "%s.headers: name = value, both text", W);
                c.headers.emplace_back(lua_tostring(L, -2), lua_tostring(L, -1));
                lua_pop(L, 1);
            }
        } else if (!lua_isnil(L, -1)) {
            luaL_error(L, "%s.headers: a table", W);
        }
        lua_pop(L, 1);
        Extension::NetOp o;
        o.cb = lua_ref(L, 2);
        const int op = newOp(x, o);
        auto port = x.port_;
        std::string err;
        const bool ok = net::httpRequest(x.net_, std::move(c), [port, op](net::HttpResult r) {
            auto res = std::make_shared<net::HttpResult>(std::move(r));
            port->post(netCall(op, kCb, [res](lua_State* T) {
                const bool good = res->ok && res->status >= 200 && res->status < 300;
                lua_createtable(T, 0, 5);
                lua_pushboolean(T, good);                       lua_setfield(T, -2, "ok");
                lua_pushinteger(T, static_cast<int>(res->status)); lua_setfield(T, -2, "status");
                lua_pushlstring(T, res->body.data(), res->body.size()); lua_setfield(T, -2, "body");
                const std::string e = !res->ok ? res->error : good ? std::string() : "HTTP " + std::to_string(res->status);
                lua_pushlstring(T, e.data(), e.size());         lua_setfield(T, -2, "error");
                lua_createtable(T, 0, static_cast<int>(res->headers.size()));
                for (const auto& h : res->headers) {
                    lua_pushlstring(T, h.second.data(), h.second.size());
                    lua_setfield(T, -2, h.first.c_str());
                }
                lua_setfield(T, -2, "headers");
                return 1;
            }, true));
        }, err);
        if (!ok) {
            x.dropNetOp_(op, L);
            x.log_("refused: " + err);
            luaL_error(L, "%s: %s", W, err.c_str());
        }
        return 0;
    }

    // conn:send(data) / ws:send(text): true when queued.
    static int streamSend(lua_State* L)
    {
        Extension& x = ext(L);
        const int op = static_cast<int>(lua_tointeger(L, lua_upvalueindex(1)));
        const int base = lua_istable(L, 1) ? 2 : 1;
        size_t n = 0;
        const char* s = luaL_checklstring(L, base, &n);
        auto it = x.netOps_.find(op);
        lua_pushboolean(L, it != x.netOps_.end() && it->second.stream && it->second.stream->send(std::string(s, n)));
        return 1;
    }
    // conn:close(), ws:close(), sock:close(): onClose follows.
    static int opClose(lua_State* L)
    {
        Extension& x = ext(L);
        const int op = static_cast<int>(lua_tointeger(L, lua_upvalueindex(1)));
        auto it = x.netOps_.find(op);
        if (it != x.netOps_.end()) {
            if (it->second.stream) it->second.stream->close();
            if (it->second.dgram) it->second.dgram->close();
        }
        return 0;
    }
    // sock:send(host, port, data): true when queued.
    static int dgramSend(lua_State* L)
    {
        Extension& x = ext(L);
        const int op = static_cast<int>(lua_tointeger(L, lua_upvalueindex(1)));
        const int base = lua_istable(L, 1) ? 2 : 1;
        const std::string host = luaL_checkstring(L, base);
        const int port = luaL_checkinteger(L, base + 1);
        size_t n = 0;
        const char* s = luaL_checklstring(L, base + 2, &n);
        auto it = x.netOps_.find(op);
        lua_pushboolean(L, it != x.netOps_.end() && it->second.dgram && it->second.dgram->sendTo(host, port, std::string(s, n)));
        return 1;
    }

    // The handle the script holds: { send = ..., close = ... }, read-only.
    static void pushHandle(lua_State* L, int op, lua_CFunction send, const char* sendName)
    {
        lua_createtable(L, 0, 2);
        lua_pushinteger(L, op);
        lua_pushcclosure(L, send, sendName, 1);
        lua_setfield(L, -2, "send");
        lua_pushinteger(L, op);
        lua_pushcclosure(L, &Api::opClose, "close", 1);
        lua_setfield(L, -2, "close");
        lua_setreadonly(L, -1, 1);
    }

    static net::StreamEvents streamEvents(const std::shared_ptr<Port>& port, int op, bool ws)
    {
        net::StreamEvents ev;
        ev.onOpen = [port, op] { port->post(netCall(op, kOpen, nullptr, false)); };
        ev.onData = [port, op](std::string d) {
            auto sp = std::make_shared<std::string>(std::move(d));
            port->post(netCall(op, kData, [sp](lua_State* T) {
                lua_pushlstring(T, sp->data(), sp->size());
                return 1;
            }, false));
        };
        ev.onClose = [port, op, ws](int code, std::string why) {
            port->post(netCall(op, kClose, [code, why, ws](lua_State* T) {
                if (ws) {
                    lua_pushinteger(T, code);
                    lua_pushlstring(T, why.data(), why.size());
                    return 2;
                }
                lua_pushlstring(T, why.data(), why.size());
                return 1;
            }, true));
        };
        return ev;
    }

    // orc.tcp.connect{ host, port, timeout, onOpen, onData, onClose } -> conn
    static int tcpConnect(lua_State* L)
    {
        Extension& x = ext(L);
        const char* W = "orc.tcp.connect";
        needNet(L, W);
        luaL_checktype(L, 1, LUA_TTABLE);
        const std::string host = optBytes(L, 1, "host", 253, W);
        const int port = static_cast<int>(optNumber(L, 1, "port", 0, W));
        const int timeout = static_cast<int>(optNumber(L, 1, "timeout", net::kDefaultTimeout, W));
        Extension::NetOp o;
        o.onOpen  = optFunction(L, 1, "onOpen", W);
        o.onData  = optFunction(L, 1, "onData", W);
        o.onClose = optFunction(L, 1, "onClose", W);
        const int op = newOp(x, o);
        std::string err;
        auto st = net::tcpConnect(x.net_, host, port, timeout, streamEvents(x.port_, op, false), err);
        if (!st) {
            x.dropNetOp_(op, L);
            luaL_error(L, "%s: %s", W, err.c_str());
        }
        x.netOps_[op].stream = st;
        pushHandle(L, op, &Api::streamSend, "send");
        return 1;
    }

    // orc.ws.connect{ url, timeout, onOpen, onMessage, onClose(code, reason) } -> ws
    static int wsConnect(lua_State* L)
    {
        Extension& x = ext(L);
        const char* W = "orc.ws.connect";
        needNet(L, W);
        luaL_checktype(L, 1, LUA_TTABLE);
        const std::string url = optBytes(L, 1, "url", 8192, W);
        const int timeout = static_cast<int>(optNumber(L, 1, "timeout", net::kDefaultTimeout, W));
        Extension::NetOp o;
        o.onOpen  = optFunction(L, 1, "onOpen", W);
        o.onData  = optFunction(L, 1, "onMessage", W);
        o.onClose = optFunction(L, 1, "onClose", W);
        const int op = newOp(x, o);
        std::string err;
        auto st = net::wsConnect(x.net_, url, timeout, streamEvents(x.port_, op, true), err);
        if (!st) {
            x.dropNetOp_(op, L);
            luaL_error(L, "%s: %s", W, err.c_str());
        }
        x.netOps_[op].stream = st;
        pushHandle(L, op, &Api::streamSend, "send");
        return 1;
    }

    // orc.udp.open{ port, onMessage(data, host, port), onError(why), onClose(why) } -> sock
    static int udpOpen(lua_State* L)
    {
        Extension& x = ext(L);
        const char* W = "orc.udp.open";
        needNet(L, W);
        if (lua_isnoneornil(L, 1)) lua_newtable(L);
        luaL_checktype(L, 1, LUA_TTABLE);
        const int localPort = static_cast<int>(optNumber(L, 1, "port", 0, W));
        Extension::NetOp o;
        o.onData  = optFunction(L, 1, "onMessage", W);
        o.onError = optFunction(L, 1, "onError", W);
        o.onClose = optFunction(L, 1, "onClose", W);
        const int op = newOp(x, o);
        auto port = x.port_;
        net::DatagramEvents ev;
        ev.onMessage = [port, op](std::string d, std::string ip, int from) {
            auto sp = std::make_shared<std::string>(std::move(d));
            port->post(netCall(op, kData, [sp, ip, from](lua_State* T) {
                lua_pushlstring(T, sp->data(), sp->size());
                lua_pushlstring(T, ip.data(), ip.size());
                lua_pushinteger(T, from);
                return 3;
            }, false));
        };
        ev.onError = [port, op](std::string why) {
            port->post(netCall(op, kError, [why](lua_State* T) {
                lua_pushlstring(T, why.data(), why.size());
                return 1;
            }, false));
        };
        ev.onClose = [port, op](std::string why) {
            port->post(netCall(op, kClose, [why](lua_State* T) {
                lua_pushlstring(T, why.data(), why.size());
                return 1;
            }, true));
        };
        std::string err;
        auto dg = net::udpOpen(x.net_, localPort, std::move(ev), err);
        if (!dg) {
            x.dropNetOp_(op, L);
            luaL_error(L, "%s: %s", W, err.c_str());
        }
        x.netOps_[op].dgram = dg;
        pushHandle(L, op, &Api::dgramSend, "send");
        return 1;
    }

    // orc.osc.encode(address, types, ...) -> bytes
    static int oscEncode(lua_State* L)
    {
        osc::Message m;
        m.address = luaL_checkstring(L, 1);
        m.types = lua_isnoneornil(L, 2) ? std::string() : luaL_checkstring(L, 2);
        int arg = 3;
        for (char t : m.types) {
            osc::Arg a;
            a.type = t;
            switch (t) {
                case 'i': case 'h': a.i = static_cast<int64_t>(luaL_checknumber(L, arg++)); break;
                case 'f': case 'd': a.f = luaL_checknumber(L, arg++); break;
                case 's': case 'b': {
                    size_t n = 0;
                    const char* s = luaL_checklstring(L, arg++, &n);
                    a.s.assign(s, n);
                    break;
                }
                case 'T': case 'F': case 'N': break;
                default: luaL_error(L, "orc.osc.encode: type '%c' is not supported (i f s b T F N h d)", t);
            }
            m.args.push_back(std::move(a));
        }
        std::string out, err;
        if (!osc::encode(m, out, err)) luaL_error(L, "orc.osc.encode: %s", err.c_str());
        lua_pushlstring(L, out.data(), out.size());
        return 1;
    }

    // orc.osc.decode(bytes) -> { { address, types, args = { ... , n } }, ... }
    static int oscDecode(lua_State* L)
    {
        size_t n = 0;
        const char* s = luaL_checklstring(L, 1, &n);
        std::vector<osc::Message> msgs;
        std::string err;
        if (!osc::decode(std::string(s, n), msgs, err)) {
            lua_pushnil(L);
            lua_pushstring(L, err.c_str());
            return 2;
        }
        lua_createtable(L, static_cast<int>(msgs.size()), 0);
        for (std::size_t k = 0; k < msgs.size(); ++k) {
            const osc::Message& m = msgs[k];
            lua_createtable(L, 0, 3);
            lua_pushstring(L, m.address.c_str()); lua_setfield(L, -2, "address");
            lua_pushstring(L, m.types.c_str());   lua_setfield(L, -2, "types");
            lua_createtable(L, static_cast<int>(m.args.size()), 1);
            for (std::size_t a = 0; a < m.args.size(); ++a) {
                const osc::Arg& v = m.args[a];
                switch (v.type) {
                    case 'i': case 'h': lua_pushnumber(L, static_cast<double>(v.i)); break;
                    case 'f': case 'd': lua_pushnumber(L, v.f); break;
                    case 's': case 'b': lua_pushlstring(L, v.s.data(), v.s.size()); break;
                    case 'T': lua_pushboolean(L, 1); break;
                    case 'F': lua_pushboolean(L, 0); break;
                    default: lua_pushnil(L); break;
                }
                lua_rawseti(L, -2, static_cast<int>(a + 1));
            }
            lua_pushinteger(L, static_cast<int>(m.args.size()));
            lua_setfield(L, -2, "n");
            lua_setfield(L, -2, "args");
            lua_rawseti(L, -2, static_cast<int>(k + 1));
        }
        return 1;
    }

    // orc.hmac(key, data [, raw]): HMAC-SHA-256, hex unless raw.
    static int hmac(lua_State* L)
    {
        size_t kn = 0, dn = 0;
        const char* k = luaL_checklstring(L, 1, &kn);
        const char* d = luaL_checklstring(L, 2, &dn);
        const bool raw = lua_toboolean(L, 3) != 0;
        unsigned char key[64] = {};
        if (kn > 64) reasixty::sha256(k, kn, key);
        else         std::memcpy(key, k, kn);
        std::string inner(64, '\0'), outer(64, '\0');
        for (int i = 0; i < 64; ++i) {
            inner[i] = static_cast<char>(key[i] ^ 0x36);
            outer[i] = static_cast<char>(key[i] ^ 0x5c);
        }
        inner.append(d, dn);
        unsigned char ih[32], oh[32];
        reasixty::sha256(inner.data(), inner.size(), ih);
        outer.append(reinterpret_cast<const char*>(ih), 32);
        reasixty::sha256(outer.data(), outer.size(), oh);
        if (raw) {
            lua_pushlstring(L, reinterpret_cast<const char*>(oh), 32);
        } else {
            char hex[65];
            for (int i = 0; i < 32; ++i) snprintf(hex + 2 * i, 3, "%02x", oh[i]);
            lua_pushlstring(L, hex, 64);
        }
        return 1;
    }

    // ── orc.peer: the app part (stage 3.8) ────────────────────────────────────
    static void needPeer(lua_State* L, const char* what)
    {
        Extension& x = ext(L);
        if (!x.manifest_.permissions.peer) luaL_error(L, "%s: the extension has no peer permission", what);
    }
    // orc.peer.on("connect" | "message" | "disconnect", fn)
    static int peerOn(lua_State* L)
    {
        needPeer(L, "orc.peer.on");
        const char* name = luaL_checkstring(L, 1);
        luaL_checktype(L, 2, LUA_TFUNCTION);
        bool known = false;
        for (const char* e : kPeerEvents) known = known || !std::strcmp(e, name);
        if (!known) luaL_error(L, "orc.peer.on: no event \"%s\" (connect, message, disconnect)", name);
        ext(L).handlers_[std::string("peer.") + name].push_back(lua_ref(L, 2));
        return 0;
    }
    // orc.peer.send(tbl): one line of JSON to the app part. False when none is connected.
    static int peerSend(lua_State* L)
    {
        Extension& x = ext(L);
        needPeer(L, "orc.peer.send");
        luaL_checkany(L, 1);
        std::string json, err;
        if (!luaToJson(L, 1, json, err)) luaL_error(L, "orc.peer.send: %s", err.c_str());
        if (json.size() > kMaxPeerLine) luaL_error(L, "orc.peer.send: longer than 60 KB");
        std::lock_guard<std::mutex> lk(x.peerMu_);
        if (!x.peerConn_ || x.peerOutBytes_ + json.size() > kMaxPeerOut) { lua_pushboolean(L, 0); return 1; }
        x.peerOutBytes_ += json.size();
        x.peerOut_.push_back(std::move(json));
        lua_pushboolean(L, 1);
        return 1;
    }
    static int peerConnectedNow(lua_State* L)
    {
        Extension& x = ext(L);
        std::lock_guard<std::mutex> lk(x.peerMu_);
        lua_pushboolean(L, x.peerConn_ != 0);
        return 1;
    }

    // ── orc.daw: the DAW Bridge (plan 19, F2/F3) ──────────────────────────────
    static void needDaw(lua_State* L, const char* what)
    {
        Extension& x = ext(L);
        if (!x.manifest_.permissions.daw) luaL_error(L, "%s: the extension has no daw permission", what);
        if (!x.allowed_.load()) luaL_error(L, "%s: waiting for the user to allow the extension's permissions", what);
    }
    static int pushJsonOrNil(lua_State* L, const std::string& json, const char* what)
    {
        if (json.empty()) { lua_pushnil(L); return 1; }
        std::string err;
        if (!pushJson(L, json, err)) luaL_error(L, "%s: %s", what, err.c_str());
        return 1;
    }
    static int dawSlots(lua_State* L)
    {
        needDaw(L, "orc.daw.slots");
        const DawAccess a = dawAccess();
        return pushJsonOrNil(L, a.slotsJson ? a.slotsJson() : std::string("[]"), "orc.daw.slots");
    }
    static int dawSlot(lua_State* L)
    {
        needDaw(L, "orc.daw.slot");
        const int n = static_cast<int>(luaL_checkinteger(L, 1));
        const DawAccess a = dawAccess();
        return pushJsonOrNil(L, a.slotJson ? a.slotJson(n - 1) : std::string(), "orc.daw.slot");
    }
    // The slot the surfaces show, from 1; nil when no DAW is connected.
    static int dawActive(lua_State* L)
    {
        needDaw(L, "orc.daw.active");
        const DawAccess a = dawAccess();
        std::string err;
        const std::string all = a.slotsJson ? a.slotsJson() : std::string("[]");
        // The slot whose "active" is true: read back through the same JSON the script sees.
        if (!pushJson(L, all, err)) luaL_error(L, "orc.daw.active: %s", err.c_str());
        const int t = lua_gettop(L);
        const int n = static_cast<int>(lua_objlen(L, t));
        for (int i = 1; i <= n; ++i) {
            lua_rawgeti(L, t, i);
            lua_getfield(L, -1, "active");
            const bool on = lua_toboolean(L, -1);
            lua_pop(L, 2);
            if (on) { lua_pop(L, 1); lua_pushinteger(L, i); return 1; }
        }
        lua_pop(L, 1);
        lua_pushnil(L);
        return 1;
    }
    static int dawAct(lua_State* L, const char* what, const std::string& op, double a, double b, const std::string& s)
    {
        needDaw(L, what);
        const DawAccess acc = dawAccess();
        lua_pushboolean(L, acc.act && acc.act(op, a, b, s));
        return 1;
    }
    static int stripArg(lua_State* L, const char* what)
    {
        const int s = static_cast<int>(luaL_checkinteger(L, 1));
        if (s < 1 || s > 8) luaL_error(L, "%s: strip is 1 to 8", what);
        return s - 1;
    }
    static int dawSetFader(lua_State* L) { return dawAct(L, "orc.daw.setFader", "fader", stripArg(L, "orc.daw.setFader"), luaL_checknumber(L, 2), {}); }
    static int dawSetPan(lua_State* L)   { return dawAct(L, "orc.daw.setPan", "pan", stripArg(L, "orc.daw.setPan"), luaL_checknumber(L, 2), {}); }
    static int dawTouch(lua_State* L)    { return dawAct(L, "orc.daw.touch", "touch", stripArg(L, "orc.daw.touch"), lua_toboolean(L, 2) ? 1 : 0, {}); }
    static int dawKey(lua_State* L)
    {
        const int s = stripArg(L, "orc.daw.key");
        const std::string which = luaL_checkstring(L, 2);
        if (which != "mute" && which != "solo" && which != "sel" && which != "arm")
            luaL_error(L, "orc.daw.key: the key is \"mute\", \"solo\", \"sel\" or \"arm\"");
        return dawAct(L, "orc.daw.key", "key", s, 0, which);
    }
    static int dawMoveWindow(lua_State* L) { return dawAct(L, "orc.daw.moveWindow", "window", luaL_checknumber(L, 1), 0, {}); }
    static int dawRunAction(lua_State* L)  { return dawAct(L, "orc.daw.runAction", "action", 0, 0, luaL_checkstring(L, 1)); }
    static int dawPress(lua_State* L)      { return dawAct(L, "orc.daw.press", "press", lua_toboolean(L, 2) ? 1 : 0, 0, luaL_checkstring(L, 1)); }
    static int dawJog(lua_State* L)        { return dawAct(L, "orc.daw.jog", "jog", luaL_checknumber(L, 1), 0, {}); }
    // orc.daw.send(slot, value): one ext line to that slot's client. False when none is there.
    static int dawSend(lua_State* L)
    {
        Extension& x = ext(L);
        needDaw(L, "orc.daw.send");
        const int slot = static_cast<int>(luaL_checkinteger(L, 1));
        luaL_checkany(L, 2);
        std::string json, err;
        if (!luaToJson(L, 2, json, err)) luaL_error(L, "orc.daw.send: %s", err.c_str());
        if (json.size() > kMaxPeerLine) luaL_error(L, "orc.daw.send: longer than 60 KB");
        const DawAccess a = dawAccess();
        lua_pushboolean(L, a.send && a.send(slot - 1, x.manifest_.id, json));
        return 1;
    }
    // orc.daw.on("message", fn(slot, value))
    static int dawOn(lua_State* L)
    {
        // Registering waits for nobody: only the permission (as orc.peer.on).
        if (!ext(L).manifest_.permissions.daw) luaL_error(L, "orc.daw.on: the extension has no daw permission");
        const char* name = luaL_checkstring(L, 1);
        luaL_checktype(L, 2, LUA_TFUNCTION);
        if (std::strcmp(name, "message") != 0) luaL_error(L, "orc.daw.on: no event \"%s\" (message)", name);
        ext(L).handlers_["daw.message"].push_back(lua_ref(L, 2));
        return 0;
    }

    // ── orc.files: the extension's own folder, data/files ─────────────────────
    static constexpr std::size_t kMaxFolderBytes = 64u << 20;

    static std::string filesDir(Extension& x) { return x.dataDir_ + "/files"; }

    static std::string filePath(lua_State* L, const char* what, int idx)
    {
        Extension& x = ext(L);
        const std::string rel = luaL_checkstring(L, idx);
        if (!safeRelativePath(rel)) luaL_error(L, "%s: \"%s\" is not a path in the extension's folder", what, rel.c_str());
        std::error_code ec;
        fs::create_directories(filesDir(x), ec);
        std::string full;
        if (!insideFolder(filesDir(x), rel, full)) luaL_error(L, "%s: \"%s\" leads out of the extension's folder", what, rel.c_str());
        return full;
    }

    static int filesRead(lua_State* L)
    {
        needNet(L, "orc.files.read", true);
        const std::string path = filePath(L, "orc.files.read", 1);
        std::error_code ec;
        if (!fs::is_regular_file(path, ec)) { lua_pushnil(L); return 1; }
        std::string data;
        if (!readFile(path, data, kMaxFileBytes)) luaL_error(L, "orc.files.read: cannot read it (at most 4 MB)");
        lua_pushlstring(L, data.data(), data.size());
        return 1;
    }

    static int filesWrite(lua_State* L)
    {
        Extension& x = ext(L);
        needNet(L, "orc.files.write", true);
        const std::string path = filePath(L, "orc.files.write", 1);
        size_t n = 0;
        const char* s = luaL_checklstring(L, 2, &n);
        if (n > kMaxFileBytes) luaL_error(L, "orc.files.write: at most 4 MB per file");
        std::error_code ec;
        std::uintmax_t total = 0;
        for (fs::recursive_directory_iterator it(filesDir(x), ec), end; !ec && it != end; it.increment(ec))
            if (it->is_regular_file(ec) && it->path().string() != path) total += it->file_size(ec);
        if (total + n > kMaxFolderBytes) luaL_error(L, "orc.files.write: the folder would hold more than 64 MB");
        fs::create_directories(fs::path(path).parent_path(), ec);
        if (!writeFileReplacing(path, std::string(s, n))) luaL_error(L, "orc.files.write: cannot write it");
        return 0;
    }

    static int filesList(lua_State* L)
    {
        Extension& x = ext(L);
        needNet(L, "orc.files.list", true);
        std::error_code ec;
        fs::create_directories(filesDir(x), ec);
        const fs::path base(filesDir(x));
        std::vector<std::string> names;
        for (fs::recursive_directory_iterator it(base, ec), end; !ec && it != end; it.increment(ec))
            if (it->is_regular_file(ec)) names.push_back(fs::relative(it->path(), base, ec).generic_string());
        std::sort(names.begin(), names.end());
        lua_createtable(L, static_cast<int>(names.size()), 0);
        for (std::size_t k = 0; k < names.size(); ++k) {
            lua_pushstring(L, names[k].c_str());
            lua_rawseti(L, -2, static_cast<int>(k + 1));
        }
        return 1;
    }

    static int filesRemove(lua_State* L)
    {
        needNet(L, "orc.files.remove", true);
        const std::string path = filePath(L, "orc.files.remove", 1);
        std::error_code ec;
        lua_pushboolean(L, fs::is_regular_file(path, ec) && fs::remove(path, ec));
        return 1;
    }
};

// ── Extension ─────────────────────────────────────────────────────────────────

Extension::Extension(Manifest manifest, std::string folder, std::string dataDir, std::string orcVersion,
                     Limits limits, LogFn log)
    : manifest_(std::move(manifest))
    , folder_(std::move(folder))
    , dataDir_(std::move(dataDir))
    , orcVersion_(std::move(orcVersion))
    , limits_(limits)
    , logFn_(std::move(log))
    , thread_(std::make_unique<ThreadHandle>())
{
    net_ = std::make_shared<net::Owner>();
    net_->id    = manifest_.id;
    net_->perms = manifest_.permissions;
    net_->port  = port_;
    // Refusals from a network thread reach the log through the extension's own
    // thread: the thread may outlive this object, the port says when it is gone.
    std::weak_ptr<Port> weak = port_;
    net_->log = [weak](const std::string& line) {
        if (auto p = weak.lock())
            p->post([line](lua_State* T) {
                Extension::of(T)->log_(line);
                return -1;
            });
    };
    allowed_.store(!orc::ext::needsConsent(manifest_.permissions));
}

Extension::~Extension() { stop(); }

Extension* Extension::of(lua_State* L) { return static_cast<Extension*>(lua_callbacks(L)->userdata); }

std::int64_t Extension::nowMs_() const { return steadyMs(); }

std::string Extension::reason() const
{
    std::lock_guard<std::mutex> lk(mu_);
    return reason_;
}

std::vector<std::string> Extension::recentLog() const
{
    std::lock_guard<std::mutex> lk(mu_);
    return { recent_.begin(), recent_.end() };
}

void Extension::start()
{
    if (state_.load() != RunState::NotStarted) return;
    state_.store(RunState::Running);
#if defined(_WIN32)
    thread_->t = std::thread([this] { threadMain_(); });
#else
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 8u << 20);
    thread_->started = pthread_create(&thread_->t, &attr, [](void* p) -> void* {
        static_cast<Extension*>(p)->threadMain_();
        return nullptr;
    }, this) == 0;
    pthread_attr_destroy(&attr);
    if (!thread_->started) { fail_("no thread"); markLoaded_(); }
#endif
}

void Extension::stop()
{
    {
        std::lock_guard<std::mutex> lk(mu_);
        stopReq_ = true;
    }
    cv_.notify_all();
#if defined(_WIN32)
    if (thread_->t.joinable()) thread_->t.join();
#else
    if (thread_->started) {
        pthread_join(thread_->t, nullptr);
        thread_->started = false;
    }
#endif
    port_->detach();
}

void Extension::post(std::function<int(lua_State*)> pushCall)
{
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (stopReq_ || state_.load() != RunState::Running) return;
        queue_.push_back(std::move(pushCall));
    }
    cv_.notify_all();
}

void Extension::log_(const std::string& text)
{
    std::string line = text.size() > kMaxLogLine ? text.substr(0, kMaxLogLine) + "..." : text;
    const std::string stamped = clockStamp() + "  " + line;
    {
        std::lock_guard<std::mutex> lk(mu_);
        recent_.push_back(stamped);
        while (recent_.size() > kRecentLines) recent_.pop_front();
    }
    const std::string path = dataDir_ + "/log.txt";
    std::error_code ec;
    if (fs::exists(path, ec) && fs::file_size(path, ec) > kMaxLogBytes)
        orc_files::replaceFile(path, dataDir_ + "/log.old.txt");
    std::ofstream f(path, std::ios::binary | std::ios::app);
    if (f) f << stamped << "\n";
    if (logFn_) logFn_(manifest_.id, line);
}

void Extension::fail_(const std::string& why)
{
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (state_.load() == RunState::Failed) return;
        reason_ = why;
        state_.store(RunState::Failed);
    }
    log_("stopped: " + why);
}

void* Extension::alloc_(void* ud, void* ptr, std::size_t osize, std::size_t nsize)
{
    auto* x = static_cast<Extension*>(ud);
    if (nsize == 0) {
        std::free(ptr);
        x->memUsed_ -= osize;
        return nullptr;
    }
    if (nsize > osize && x->memUsed_ + (nsize - osize) > x->limits_.memBytes) {
        x->memOver_ = true;
        return nullptr;
    }
    void* p = std::realloc(ptr, nsize);
    if (!p) return nullptr;
    x->memUsed_ = x->memUsed_ - osize + nsize;
    return p;
}

void Extension::interrupt_(lua_State* L, int gc)
{
    if (gc >= 0) return;   // a GC step, not a safepoint of the script
    Extension* x = of(L);
    if (!x) return;
    if (x->memOver_ || x->timedOut_ || x->nowMs_() > x->deadline_) {
        // ⛔ Sticky: a pcall in the script that catches this gets the next one at
        // its next safepoint, until the call has unwound back to ORC.
        if (!x->memOver_) x->timedOut_ = true;
        lua_rawcheckstack(L, 1);
        luaL_error(L, "%s", x->memOver_ ? "over the memory limit" : "took too long");
    }
}

bool Extension::loadChunk_(lua_State* S, const std::string& rel)
{
    std::string full;
    std::string src;
    if (!insideFolder(folder_, rel, full) || !readFile(full, src, kMaxFileBytes)) {
        lua_pushfstring(S, "cannot read %s", rel.c_str());
        return false;
    }
    size_t bcSize = 0;
    char* bc = luau_compile(src.data(), src.size(), nullptr, &bcSize);
    if (!bc) {
        lua_pushfstring(S, "cannot compile %s", rel.c_str());
        return false;
    }
    const std::string chunk = "@" + rel;
    const int r = luau_load(S, chunk.c_str(), bc, bcSize, 0);
    std::free(bc);
    return r == 0;
}

bool Extension::call_(int nargs, int ms, const char* what, bool* result)
{
    deadline_ = nowMs_() + ms;
    const int status = lua_pcall(T_, nargs, result ? 1 : 0, 0);
    deadline_ = kNoDeadline;
    if (memOver_) {
        lua_settop(T_, 0);
        fail_(std::string(what) + " went over the memory limit of "
              + std::to_string(limits_.memBytes >> 20) + " MB");
        return false;
    }
    if (timedOut_) {
        lua_settop(T_, 0);
        fail_(std::string(what) + " took longer than " + std::to_string(ms) + " ms");
        return false;
    }
    if (status != LUA_OK) {
        const char* m = lua_tostring(T_, -1);
        const std::string msg = m ? m : "error";
        lua_settop(T_, 0);
        fail_(std::string(what) + ": " + msg);
        return false;
    }
    if (result) *result = lua_toboolean(T_, -1) != 0;
    lua_settop(T_, 0);
    return true;
}

void Extension::fire_(const char* event, int ms, const Job& args)
{
    auto it = handlers_.find(event);
    if (it == handlers_.end()) return;
    const std::vector<int> refs = it->second;   // a handler may add more
    for (int ref : refs) {
        if (state_.load() == RunState::Failed) return;
        lua_getref(T_, ref);
        const int n = args ? args(T_) : 0;
        if (n < 0) { lua_settop(T_, 0); return; }
        if (!call_(n, ms, (std::string("on ") + event).c_str())) return;
    }
}

// The lamps of the toggles: each `state` asked once per round of work, on this
// thread; the surfaces read the answer (ActionLink::on).
void Extension::refreshActionStates_()
{
    for (const auto& a : actions_) {
        if (!a->toggle || !a->stateRef || state_.load() != RunState::Running) continue;
        lua_getref(T_, a->stateRef);
        bool on = false;
        if (!call_(0, limits_.callMs, ("state of " + a->id).c_str(), &on)) return;
        a->on.store(on);
    }
}

void Extension::markLoaded_()
{
    {
        std::lock_guard<std::mutex> lk(mu_);
        loaded_ = true;
    }
    loadedCv_.notify_all();
}

bool Extension::waitLoaded(int ms)
{
    std::unique_lock<std::mutex> lk(mu_);
    return loadedCv_.wait_for(lk, std::chrono::milliseconds(ms), [this] { return loaded_; });
}

void Extension::postEvent(const std::string& event)
{
    post([this, event](lua_State*) {
        fire_(event.c_str(), limits_.callMs);
        return -1;
    });
}

// ── consent and the network (stage 3) ────────────────────────────────────────

bool Extension::needsConsent() const { return orc::ext::needsConsent(manifest_.permissions); }

std::shared_ptr<BankLink> Extension::bank() const
{
    // bank_ is written on the extension's thread before bankShown_ (seq_cst).
    return bankShown_.load() ? bank_ : nullptr;
}

void Extension::allow()
{
    if (allowed_.exchange(true)) return;
    post([this](lua_State*) {
        if (startDeferred_) {
            startDeferred_ = false;
            log_("permissions allowed");
            fire_("start", limits_.callMs);
        }
        return -1;
    });
}

std::vector<std::string> Extension::permissionWords() const
{
    return describePermissions(manifest_.permissions, [this](const std::string& key) {
        const Field* f = ruleField_(key);
        return f ? f->label : std::string();
    });
}

bool Extension::peerWanted() const
{
    if (!manifest_.permissions.peer || !allowed_.load() || state_.load() != RunState::Running) return false;
    std::lock_guard<std::mutex> lk(mu_);
    return loaded_;
}

void Extension::peerConnected(std::uint64_t conn, const std::string& ver)
{
    {
        std::lock_guard<std::mutex> lk(peerMu_);
        peerConn_ = conn;
        peerOut_.clear();
        peerOutBytes_ = 0;
    }
    post([this, ver](lua_State*) {
        fire_("peer.connect", limits_.callMs, [ver](lua_State* T) {
            lua_pushlstring(T, ver.data(), ver.size());
            return 1;
        });
        return -1;
    });
}

void Extension::peerLine(std::uint64_t conn, const std::string& text)
{
    {
        std::lock_guard<std::mutex> lk(peerMu_);
        if (conn != peerConn_) return;
    }
    post([this, text](lua_State*) {
        // ⛔ Untrusted (LP5): a line that is no JSON is logged and dropped.
        fire_("peer.message", limits_.callMs, [this, text](lua_State* T) {
            std::string err;
            if (!pushJson(T, text, err)) {
                log_("app part sent a line that is not JSON: " + err);
                return -1;
            }
            return 1;
        });
        return -1;
    });
}

bool Extension::dawMessage(int slot, const std::string& json)
{
    if (!manifest_.permissions.daw || !allowed_.load() || state_.load() != RunState::Running) return false;
    post([this, slot, json](lua_State*) {
        // ⛔ Untrusted, as a peer's line: anything on the computer can be a DAW client.
        fire_("daw.message", limits_.callMs, [this, slot, json](lua_State* T) {
            std::string err;
            lua_pushinteger(T, slot + 1);
            if (!pushJson(T, json, err)) {
                lua_pop(T, 1);
                log_("a DAW client sent data that is not JSON: " + err);
                return -1;
            }
            return 2;
        });
        return -1;
    });
    return true;
}

void Extension::peerDisconnected(std::uint64_t conn)
{
    {
        std::lock_guard<std::mutex> lk(peerMu_);
        if (conn != peerConn_) return;
        peerConn_ = 0;
        peerOut_.clear();
        peerOutBytes_ = 0;
    }
    postEvent("peer.disconnect");
}

std::vector<std::string> Extension::peerTake(std::uint64_t conn)
{
    std::lock_guard<std::mutex> lk(peerMu_);
    std::vector<std::string> out;
    if (conn != peerConn_) return out;
    out.swap(peerOut_);
    peerOutBytes_ = 0;
    return out;
}

void Extension::syncNetFields_()
{
    std::map<std::string, std::string> fields;
    {
        std::lock_guard<std::mutex> lk(settingsMu_);
        for (const Field& f : schema_) {
            if (f.type == FieldType::List) {
                // A column of addresses: every row's value, one per line (ExtPermit
                // takes any of them, "user:<list>.<column>").
                for (const Field& c : f.columns) {
                    if (c.type != FieldType::Address) continue;
                    std::string all;
                    for (int r = 1; r <= f.rows; ++r) {
                        auto it = settings_.find(f.key + "." + std::to_string(r) + "." + c.key);
                        const std::string json = it != settings_.end() ? it->second : c.def;
                        std::string text;
                        if (json.empty() || !jsonScalarText(json, text) || text.empty()) continue;
                        if (!all.empty()) all += '\n';
                        all += text;
                    }
                    fields[f.key + "." + c.key] = all;
                }
                continue;
            }
            // A number too: a rule's port can be the one the user enters (OBS).
            if (f.type != FieldType::Address && f.type != FieldType::Number) continue;
            auto it = settings_.find(f.key);
            const std::string json = it != settings_.end() ? it->second : f.def;
            std::string text;
            if (!json.empty() && jsonScalarText(json, text)) fields[f.key] = text;
        }
    }
    net_->setFields(std::move(fields));
}

void Extension::dropNetOp_(int op, lua_State* L)
{
    auto it = netOps_.find(op);
    if (it == netOps_.end()) return;
    for (int ref : { it->second.cb, it->second.onOpen, it->second.onData, it->second.onClose, it->second.onError })
        if (ref) lua_unref(L, ref);
    netOps_.erase(it);
}

// ── the settings page ────────────────────────────────────────────────────────

const Field* Extension::ruleField_(const std::string& name) const
{
    // "<list>.<column>" is the column (looked up through its first row).
    if (const std::size_t d = name.find('.'); d != std::string::npos)
        return field_(name.substr(0, d) + ".1" + name.substr(d));
    return field_(name);
}

const Field* Extension::field_(const std::string& key) const
{
    for (const auto& f : schema_)
        if (!f.key.empty() && f.key == key) return &f;
    std::string list, column;
    int row = 0;
    if (!splitCell(key, list, row, column)) return nullptr;
    for (const auto& f : schema_) {
        if (f.type != FieldType::List || f.key != list || row > f.rows) continue;
        for (const auto& c : f.columns)
            if (c.key == column) return &c;
    }
    return nullptr;
}

bool Extension::settingJson_(const Field& f, const std::string& key, const std::string& text, std::string& json,
                             std::string& err) const
{
    switch (f.type) {
        case FieldType::Toggle:
            if (text != "0" && text != "1" && text != "true" && text != "false") { err = "on or off"; return false; }
            json = (text == "1" || text == "true") ? "true" : "false";
            return true;
        case FieldType::Number: {
            char* end = nullptr;
            const double v = std::strtod(text.c_str(), &end);
            if (text.empty() || !end || *end != '\0' || v != v) { err = f.label + ": a number"; return false; }
            if (f.max > f.min && (v < f.min || v > f.max)) {
                char b[96];
                snprintf(b, sizeof b, ": from %g to %g", f.min, f.max);
                err = f.label + b;
                return false;
            }
            char b[40];
            snprintf(b, sizeof b, "%.17g", v);
            json = b;
            return true;
        }
        case FieldType::Choice: {
            std::vector<Option> opts = f.options;
            {
                std::lock_guard<std::mutex> lk(settingsMu_);
                if (auto it = options_.find(optionsKey(key)); it != options_.end()) opts = it->second;
            }
            bool found = false;
            for (const auto& o : opts) found = found || o.value == text;
            if (!found) {
                err = f.label + ": none of the options";
                return false;
            }
            json = jsonQuote(text);
            return true;
        }
        case FieldType::Colour: {
            // A position in ORC's palette, from 0.
            const int n = static_cast<int>(palette().size());
            char* end = nullptr;
            const long v = std::strtol(text.c_str(), &end, 10);
            const int limit = n > 0 ? n : 64;   // no palette (a test): any of 64
            if (text.empty() || !end || *end != '\0' || v < 0 || v >= limit) {
                err = f.label + ": a colour of the palette";
                return false;
            }
            json = std::to_string(v);
            return true;
        }
        case FieldType::Address:
            if (!validAddress(text)) { err = f.label + ": a host name or an IP address"; return false; }
            json = jsonQuote(text);
            return true;
        case FieldType::Text:
        case FieldType::Secret:
            if (text.size() > kMaxText) { err = f.label + ": at most 256 characters"; return false; }
            json = jsonQuote(text);
            return true;
        default:
            err = "this field has no value";
            return false;
    }
}

void Extension::saveSettings_()
{
    // settingsMu_ held by the caller.
    if (!writeFileReplacing(dataDir_ + "/settings.json", storeToJson(settings_)))
        log_("could not save settings.json");
}

Extension::SettingsView Extension::settingsView() const
{
    std::lock_guard<std::mutex> lk(settingsMu_);
    return { settings_, status_, proposed_, options_ };
}

void Extension::storeSetting_(const Field& f, const std::string& key, const std::string& json)
{
    {
        std::lock_guard<std::mutex> lk(settingsMu_);
        if (json.empty()) settings_.erase(key);
        else              settings_[key] = json;
        proposed_.erase(key);
        saveSettings_();
    }
    if (f.type == FieldType::Address || f.type == FieldType::Number) syncNetFields_();
}

bool Extension::setSetting(const std::string& key, const std::string& text, std::string& err)
{
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (!loaded_) { err = "the extension is still loading"; return false; }
    }
    const Field* f = field_(key);
    if (!f || !fieldHoldsValue(f->type)) { err = "no field " + key; return false; }
    std::string json;
    // Empty text: back to the default (a number, a text, an address, a secret).
    const bool clear = text.empty() && f->type != FieldType::Toggle && f->type != FieldType::Choice;
    if (!clear && !settingJson_(*f, key, text, json, err)) return false;
    {
        std::lock_guard<std::mutex> lk(settingsMu_);
        if (clear) settings_.erase(key);
        else       settings_[key] = json;
        proposed_.erase(key);
        saveSettings_();
    }
    if (f->type == FieldType::Address || f->type == FieldType::Number) syncNetFields_();
    const std::string sent = clear ? f->def : json;
    post([this, key, sent](lua_State*) {
        fire_("settings", limits_.callMs, [key, sent](lua_State* T) {
            lua_pushlstring(T, key.data(), key.size());
            std::string e;
            if (sent.empty() || !pushJson(T, sent, e)) lua_pushnil(T);
            return 2;
        });
        return -1;
    });
    return true;
}

bool Extension::acceptProposal(const std::string& key, std::string& err)
{
    std::string text;
    {
        std::lock_guard<std::mutex> lk(settingsMu_);
        auto it = proposed_.find(key);
        if (it == proposed_.end()) { err = "nothing proposed for " + key; return false; }
        text = it->second;
    }
    return setSetting(key, text, err);
}

bool Extension::pressButton(const std::string& key)
{
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (!loaded_) return false;
    }
    const Field* f = field_(key);
    if (!f || f->type != FieldType::Button) return false;
    const int ref = f->runRef;
    // A button in a list gets its row.
    std::string list, column;
    int row = 0;
    const bool inList = splitCell(key, list, row, column);
    post([ref, inList, row](lua_State* T) {
        lua_getref(T, ref);
        if (!inList) return 0;
        lua_pushinteger(T, row);
        return 1;
    });
    return true;
}

void Extension::saveStore_(bool force)
{
    if (!storeDirty_) return;
    const std::int64_t now = nowMs_();
    if (!force && now - storeSavedMs_ < 1000) return;
    if (writeFileReplacing(dataDir_ + "/store.json", storeToJson(store_))) {
        storeDirty_   = false;
        storeSavedMs_ = now;
    } else {
        log_("could not save store.json");
        storeSavedMs_ = now;   // try again in a second, not every pass
    }
}

bool Extension::setup_()
{
    std::error_code ec;
    fs::create_directories(dataDir_, ec);
    if (!fs::is_directory(dataDir_, ec)) {
        fail_("no data folder " + dataDir_);
        return false;
    }

    // The store. A broken file is kept aside, never silently overwritten.
    {
        std::string text;
        const std::string path = dataDir_ + "/store.json";
        if (fs::exists(path, ec) && readFile(path, text, limits_.storeBytes * 2 + 4096)) {
            std::string err;
            if (!parseStore(text, store_, err)) {
                orc_files::replaceFile(path, dataDir_ + "/store.bad.json");
                log_("store.json was unreadable, kept as store.bad.json: " + err);
                store_.clear();
            }
            for (const auto& [k, v] : store_) storeSize_ += k.size() + v.size();
        }
    }
    // The settings page's values, the same format. Keys the schema does not know
    // stay in the file (an older or newer version may know them).
    {
        std::string text;
        const std::string path = dataDir_ + "/settings.json";
        if (fs::exists(path, ec) && readFile(path, text, 1u << 20)) {
            std::string err;
            std::lock_guard<std::mutex> lk(settingsMu_);
            if (!parseStore(text, settings_, err)) {
                orc_files::replaceFile(path, dataDir_ + "/settings.bad.json");
                log_("settings.json was unreadable, kept as settings.bad.json: " + err);
                settings_.clear();
            }
        }
    }

    L_ = lua_newstate(&Extension::alloc_, this);
    if (!L_) {
        fail_("no Luau state");
        return false;
    }
    lua_callbacks(L_)->userdata  = this;
    lua_callbacks(L_)->interrupt = &Extension::interrupt_;

    try {
        static const luaL_Reg libs[] = {
            {"", luaopen_base},        {LUA_COLIBNAME, luaopen_coroutine}, {LUA_TABLIBNAME, luaopen_table},
            {LUA_OSLIBNAME, luaopen_os}, {LUA_STRLIBNAME, luaopen_string},  {LUA_MATHLIBNAME, luaopen_math},
            {LUA_BITLIBNAME, luaopen_bit32}, {LUA_UTF8LIBNAME, luaopen_utf8}, {LUA_BUFFERLIBNAME, luaopen_buffer},
        };
        for (const auto& lib : libs) {
            lua_pushcfunction(L_, lib.func, nullptr);
            lua_pushstring(L_, lib.name);
            lua_call(L_, 1, 0);
        }
        lua_pushcfunction(L_, &Api::log, "print");
        lua_setglobal(L_, "print");
        lua_pushcfunction(L_, &Api::require, "require");
        lua_setglobal(L_, "require");

        auto fn = [this](const char* name, lua_CFunction f) {
            lua_pushcfunction(L_, f, name);
            lua_setfield(L_, -2, name);
        };
        auto sub = [this](const char* name) { lua_createtable(L_, 0, 4); (void)name; };
        auto close = [this](const char* name) {
            lua_setreadonly(L_, -1, 1);
            lua_setfield(L_, -2, name);
        };

        lua_createtable(L_, 0, 24);   // orc
        fn("log", &Api::log);
        fn("on", &Api::on);
        fn("now", &Api::now);
        fn("palette", &Api::palette);
        fn("modifiers", &Api::modifiers);
        fn("run", &Api::run);
        fn("sha256", &Api::sha256);
        sub("timer");
        fn("after", &Api::timerAfter);
        fn("every", &Api::timerEvery);
        fn("cancel", &Api::timerCancel);
        close("timer");
        sub("store");
        fn("get", &Api::storeGet);
        fn("set", &Api::storeSet);
        close("store");
        sub("json");
        fn("encode", &Api::jsonEncode);
        fn("decode", &Api::jsonDecode);
        close("json");
        sub("base64");
        fn("encode", &Api::b64Encode);
        fn("decode", &Api::b64Decode);
        close("base64");
        sub("uf8");
        fn("face", &Api::uf8Face);
        fn("overlay", &Api::uf8Overlay);
        close("uf8");
        sub("uf1");
        fn("face", &Api::uf1Face);
        fn("overlay", &Api::uf1Overlay);
        close("uf1");
        sub("uc1");
        fn("face", &Api::uc1Face);
        fn("overlay", &Api::uc1Overlay);
        close("uc1");
        sub("actions");
        fn("add", &Api::actionsAdd);
        close("actions");
        fn("hmac", &Api::hmac);
        sub("http");
        fn("request", &Api::httpRequest);
        close("http");
        sub("tcp");
        fn("connect", &Api::tcpConnect);
        close("tcp");
        sub("ws");
        fn("connect", &Api::wsConnect);
        close("ws");
        sub("udp");
        fn("open", &Api::udpOpen);
        close("udp");
        sub("osc");
        fn("encode", &Api::oscEncode);
        fn("decode", &Api::oscDecode);
        close("osc");
        sub("daw");
        fn("slots", &Api::dawSlots);
        fn("slot", &Api::dawSlot);
        fn("active", &Api::dawActive);
        fn("setFader", &Api::dawSetFader);
        fn("setPan", &Api::dawSetPan);
        fn("touch", &Api::dawTouch);
        fn("key", &Api::dawKey);
        fn("moveWindow", &Api::dawMoveWindow);
        fn("runAction", &Api::dawRunAction);
        fn("press", &Api::dawPress);
        fn("jog", &Api::dawJog);
        fn("send", &Api::dawSend);
        fn("on", &Api::dawOn);
        close("daw");
        sub("peer");
        fn("on", &Api::peerOn);
        fn("send", &Api::peerSend);
        fn("connected", &Api::peerConnectedNow);
        close("peer");
        sub("files");
        fn("read", &Api::filesRead);
        fn("write", &Api::filesWrite);
        fn("list", &Api::filesList);
        fn("remove", &Api::filesRemove);
        close("files");
        sub("settings");
        fn("schema", &Api::settingsSchema);
        fn("get", &Api::settingsGet);
        fn("status", &Api::settingsStatus);
        fn("propose", &Api::settingsPropose);
        fn("options", &Api::settingsOptions);
        fn("set", &Api::settingsSet);
        close("settings");
        if (privileged_.load()) {
            bank_ = std::make_shared<BankLink>(port_);
            sub("modes");
            fn("get", &Api::modesGet);
            fn("set", &Api::modesSet);
            close("modes");
            sub("bank");
            fn("show", &Api::bankShow);
            fn("on", &Api::bankOn);
            close("bank");
        }
        lua_createtable(L_, 0, 4);    // orc.extension
        lua_pushstring(L_, manifest_.id.c_str());      lua_setfield(L_, -2, "id");
        lua_pushstring(L_, manifest_.name.c_str());    lua_setfield(L_, -2, "name");
        lua_pushstring(L_, manifest_.version.c_str()); lua_setfield(L_, -2, "version");
        lua_pushinteger(L_, manifest_.api);            lua_setfield(L_, -2, "api");
        close("extension");
        lua_pushstring(L_, orcVersion_.c_str());
        lua_setfield(L_, -2, "version");
        lua_setglobal(L_, "orc");

        luaL_sandbox(L_);
        T_ = lua_newthread(L_);
        threadRef_ = lua_ref(L_, -1);
        lua_pop(L_, 1);
        luaL_sandboxthread(T_);
    } catch (const std::exception& e) {
        fail_(std::string("setting up Luau: ") + e.what());
        return false;
    }

    deadline_ = kNoDeadline;
    startMs_  = nowMs_();
    port_->attach([this](Job j) { post(std::move(j)); });
    return true;
}

void Extension::teardown_()
{
    // Faces and builtins outside let go first: nothing posts into a closed state.
    port_->detach();
    // The network threads see this within net::kPollMs and close what they hold.
    net_->closed.store(true);
    netOps_.clear();
    if (L_) lua_close(L_);
    L_ = T_ = nullptr;
    handlers_.clear();
    timers_.clear();
}

void Extension::threadMain_()
{
    if (!setup_()) {
        teardown_();
        markLoaded_();
        return;
    }
    log_("started " + manifest_.version);

    bool ok = loadChunk_(T_, manifest_.main);
    if (!ok) {
        const char* m = lua_tostring(T_, -1);
        fail_(m ? m : "cannot load " + manifest_.main);
    } else {
        inMain_ = true;
        ok = call_(0, limits_.loadMs, manifest_.main.c_str());
        inMain_ = false;
    }
    // ⛔ From here the face, the actions and the schema are fixed: ORC reads them
    // from its main thread once waitLoaded returns.
    if (ok) syncNetFields_();
    markLoaded_();
    if (ok) {
        for (const NetRule& r : manifest_.permissions.net) {
            if (!r.portField.empty()) {
                const Field* pf = ruleField_(r.portField);
                if (!pf || pf->type != FieldType::Number)
                    log_("the port user:" + r.portField + " names no number field of the settings page: it allows nothing");
            }
            if (r.host.rfind("user:", 0) != 0) continue;
            const Field* f = ruleField_(r.host.substr(5));
            if (!f || f->type != FieldType::Address)
                log_("the permission " + r.host + " names no address field of the settings page: it allows nothing");
        }
        if (allowed_.load()) {
            fire_("start", limits_.callMs);
        } else {
            startDeferred_ = true;
            log_("waiting for the user to allow its permissions on its settings page");
        }
    }
    if (ok) refreshActionStates_();

    while (state_.load() == RunState::Running) {
        std::deque<std::function<int(lua_State*)>> work;
        {
            std::unique_lock<std::mutex> lk(mu_);
            std::int64_t next = nowMs_() + 1000;
            for (const auto& [id, t] : timers_) next = std::min(next, t.due);
            const auto until = std::chrono::steady_clock::time_point(std::chrono::milliseconds(next));
            cv_.wait_until(lk, until, [&] { return stopReq_ || !queue_.empty(); });
            if (stopReq_) break;
            work.swap(queue_);
        }

        bool worked = !work.empty();
        for (auto& w : work) {
            if (state_.load() != RunState::Running) break;
            const int nargs = w(T_);
            if (nargs < 0) { lua_settop(T_, 0); continue; }
            if (!call_(nargs, limits_.callMs, "event")) break;
        }

        // Due timers, in the order they fall due.
        const std::int64_t now = nowMs_();
        std::vector<std::pair<std::int64_t, int>> due;
        for (const auto& [id, t] : timers_)
            if (t.due <= now) due.emplace_back(t.due, id);
        std::sort(due.begin(), due.end());
        for (const auto& [when, id] : due) {
            if (state_.load() != RunState::Running) break;
            auto it = timers_.find(id);
            if (it == timers_.end()) continue;   // cancelled by an earlier one
            const int ref = it->second.ref;
            const bool once = it->second.interval == 0;
            if (once) {
                timers_.erase(it);
            } else {
                // No catching up after a stall: the next one is an interval from now.
                it->second.due = std::max(it->second.due + it->second.interval, now + 1);
            }
            lua_getref(T_, ref);
            const bool fine = call_(0, limits_.callMs, "timer");
            if (once && L_) lua_unref(L_, ref);
            worked = true;
            if (!fine) break;
        }

        if (worked) refreshActionStates_();
        saveStore_(false);
    }

    if (state_.load() == RunState::Running) fire_("stop", limits_.callMs);
    saveStore_(true);
    teardown_();
    if (state_.load() == RunState::Running) {
        state_.store(RunState::Stopped);
        log_("stopped");
    }
}

} // namespace orc::ext
