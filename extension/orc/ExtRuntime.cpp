#include "ExtRuntime.h"

#include "ExtJson.h"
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

const char* const kEvents[] = { "start", "stop", "settings", "surfacesLost", "surfacesBack" };

constexpr std::size_t kMaxText    = 256;   // one text from a script for a surface or the page
constexpr int         kMaxActions = 64;
constexpr int         kMaxFields  = 64;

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
                    s.name    = optText(L, e, "name", where);
                    s.value   = optText(L, e, "value", where);
                    s.readout = optText(L, e, "readout", where);
                    s.hasRgb  = optRgb(L, e, "colour", s.rgb, where);
                    const double f = optNumber(L, e, "fader", -1, where);
                    const double r = optNumber(L, e, "ring", -1, where);
                    s.fader = f < 0 ? -1 : std::min(f, 1.0);
                    s.ring  = r < 0 ? -1 : std::min(r, 1.0);
                    s.meter = std::clamp(optNumber(L, e, "meter", 0, where), 0.0, 1.0);
                    s.solo  = optBool(L, e, "solo", where);
                    s.cut   = optBool(L, e, "cut", where);
                    s.sel   = optBool(L, e, "sel", where);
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

    // face:show{ strip = {...}, pots = {...}, softKeys = {...}, title, subtitle, time, keys = {...} }
    static int uf1Show(lua_State* L)
    {
        Extension& x = ext(L);
        if (!x.uf1_) luaL_error(L, "face:show: no face (orc.uf1.face)");
        const int t = lua_gettop(L) >= 2 ? 2 : 1;
        luaL_checktype(L, t, LUA_TTABLE);
        auto show = std::make_shared<Uf1Show>();
        const char* w = "face:show";
        show->title    = optText(L, t, "title", w);
        show->subtitle = optText(L, t, "subtitle", w);
        show->time     = optText(L, t, "time", w);

        lua_getfield(L, t, "strip");
        if (lua_istable(L, -1)) {
            const int e = lua_gettop(L);
            const char* ws = "strip";
            show->name    = optText(L, e, "name", ws);
            show->value   = optText(L, e, "value", ws);
            show->readout = optText(L, e, "readout", ws);
            show->number  = optText(L, e, "number", ws);
            show->info    = optText(L, e, "info", ws);
            show->softKey = optText(L, e, "softKey", ws);
            show->hasRgb  = optRgb(L, e, "colour", show->rgb, ws);
            const double f = optNumber(L, e, "fader", -1, ws);
            const double r = optNumber(L, e, "ring", -1, ws);
            show->fader = f < 0 ? -1 : std::min(f, 1.0);
            show->ring  = r < 0 ? -1 : std::min(r, 1.0);
            show->meter = std::clamp(optNumber(L, e, "meter", 0, ws), 0.0, 1.0);
            show->solo  = optBool(L, e, "solo", ws);
            show->cut   = optBool(L, e, "cut", ws);
            show->sel   = optBool(L, e, "sel", ws);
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
        x.uf1_->setShow(std::move(show));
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
    static int uc1Show(lua_State* L)
    {
        Extension& x = ext(L);
        if (!x.uc1_) luaL_error(L, "face:show: no face (orc.uc1.face)");
        const int t = lua_gettop(L) >= 2 ? 2 : 1;
        luaL_checktype(L, t, LUA_TTABLE);
        auto show = std::make_shared<Uc1Show>();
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
                if (lua_type(L, -1) != LUA_TNUMBER) luaL_error(L, "face:show: knobs.%s is a number from 0 to 1", name.c_str());
                const double v = lua_tonumber(L, -1);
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

        readKeyLamps(L, t, &uc1ButtonId, show->keys, w);
        x.uc1_->setShow(std::move(show));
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

    // orc.settings.schema{ { type, key, label, hint, default, options, min, max, run }, ... }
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
            const int e = lua_gettop(L);
            snprintf(where, sizeof where, "orc.settings.schema[%d]", i);
            Field f;
            const std::string ty = optText(L, e, "type", where);
            if (!fieldTypeFrom(ty, f.type)) luaL_error(L, "%s: no type \"%s\"", where, ty.c_str());
            f.key   = optText(L, e, "key", where);
            f.label = optText(L, e, "label", where);
            f.hint  = optText(L, e, "hint", where);
            if (f.type != FieldType::Note || !f.key.empty()) {
                if (!validKey(f.key, false)) luaL_error(L, "%s: key is 1 to 64 of A-Z, a-z, 0-9, _", where);
                for (const auto& o : fields)
                    if (o.key == f.key) luaL_error(L, "%s: key \"%s\" twice", where, f.key.c_str());
            }
            if (f.type == FieldType::Choice) {
                lua_getfield(L, e, "options");
                if (!lua_istable(L, -1)) luaL_error(L, "%s: a choice needs options", where);
                const int on = lua_objlen(L, -1);
                for (int k = 1; k <= on && k <= 64; ++k) {
                    lua_rawgeti(L, -1, k);
                    if (!lua_isstring(L, -1)) luaL_error(L, "%s: options are texts", where);
                    f.options.emplace_back(lua_tostring(L, -1));
                    lua_pop(L, 1);
                }
                lua_pop(L, 1);
                if (f.options.empty()) luaL_error(L, "%s: a choice needs options", where);
            }
            if (f.type == FieldType::Number) {
                f.min = optNumber(L, e, "min", 0, where);
                f.max = optNumber(L, e, "max", 0, where);
            }
            if (f.type == FieldType::Button) {
                f.runRef = optFunction(L, e, "run", where);
                if (!f.runRef) luaL_error(L, "%s: a button needs run", where);
            }
            lua_getfield(L, e, "default");
            if (!lua_isnil(L, -1)) {
                const int d = lua_gettop(L);
                const int dt = lua_type(L, d);
                const bool okType =
                    (f.type == FieldType::Toggle && dt == LUA_TBOOLEAN)
                 || (f.type == FieldType::Number && dt == LUA_TNUMBER)
                 || ((f.type == FieldType::Text || f.type == FieldType::Address || f.type == FieldType::Choice)
                     && dt == LUA_TSTRING);
                if (!okType) luaL_error(L, "%s: this default does not fit a %s field", where, ty.c_str());
                if (f.type == FieldType::Choice
                    && std::find(f.options.begin(), f.options.end(), lua_tostring(L, d)) == f.options.end())
                    luaL_error(L, "%s: the default is none of the options", where);
                std::string json, err;
                if (!luaToJson(L, d, json, err)) luaL_error(L, "%s: %s", where, err.c_str());
                f.def = json;
            }
            lua_pop(L, 1);
            fields.push_back(std::move(f));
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

    // orc.settings.get(key): what the user set, else the default, else nil.
    static int settingsGet(lua_State* L)
    {
        Extension& x = ext(L);
        const std::string key = luaL_checkstring(L, 1);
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
        if (!x.settingJson_(f, text, json, err)) luaL_error(L, "orc.settings.propose: %s", err.c_str());
        std::lock_guard<std::mutex> lk(x.settingsMu_);
        x.proposed_[key] = text;   // the page's text, checked
        return 0;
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

// ── the settings page ────────────────────────────────────────────────────────

const Field* Extension::field_(const std::string& key) const
{
    for (const auto& f : schema_)
        if (!f.key.empty() && f.key == key) return &f;
    return nullptr;
}

bool Extension::settingJson_(const Field& f, const std::string& text, std::string& json, std::string& err) const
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
        case FieldType::Choice:
            if (std::find(f.options.begin(), f.options.end(), text) == f.options.end()) {
                err = f.label + ": none of the options";
                return false;
            }
            json = jsonQuote(text);
            return true;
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
    return { settings_, status_, proposed_ };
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
    if (!clear && !settingJson_(*f, text, json, err)) return false;
    {
        std::lock_guard<std::mutex> lk(settingsMu_);
        if (clear) settings_.erase(key);
        else       settings_[key] = json;
        proposed_.erase(key);
        saveSettings_();
    }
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
    post([ref](lua_State* T) {
        lua_getref(T, ref);
        return 0;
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

        lua_createtable(L_, 0, 12);   // orc
        fn("log", &Api::log);
        fn("on", &Api::on);
        fn("now", &Api::now);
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
        close("uf8");
        sub("uf1");
        fn("face", &Api::uf1Face);
        close("uf1");
        sub("uc1");
        fn("face", &Api::uc1Face);
        close("uc1");
        sub("actions");
        fn("add", &Api::actionsAdd);
        close("actions");
        sub("settings");
        fn("schema", &Api::settingsSchema);
        fn("get", &Api::settingsGet);
        fn("status", &Api::settingsStatus);
        fn("propose", &Api::settingsPropose);
        close("settings");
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
    markLoaded_();
    if (ok) fire_("start", limits_.callMs);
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
