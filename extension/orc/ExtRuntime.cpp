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
    if (!thread_->started) fail_("no thread");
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

bool Extension::call_(int nargs, int ms, const char* what)
{
    deadline_ = nowMs_() + ms;
    const int status = lua_pcall(T_, nargs, 0, 0);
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
    lua_settop(T_, 0);
    return true;
}

void Extension::fire_(const char* event, int ms)
{
    auto it = handlers_.find(event);
    if (it == handlers_.end()) return;
    const std::vector<int> refs = it->second;   // a handler may add more
    for (int ref : refs) {
        if (state_.load() == RunState::Failed) return;
        lua_getref(T_, ref);
        if (!call_(0, ms, (std::string("on ") + event).c_str())) return;
    }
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
    return true;
}

void Extension::teardown_()
{
    if (L_) lua_close(L_);
    L_ = T_ = nullptr;
    handlers_.clear();
    timers_.clear();
}

void Extension::threadMain_()
{
    if (!setup_()) {
        teardown_();
        return;
    }
    log_("started " + manifest_.version);

    bool ok = loadChunk_(T_, manifest_.main);
    if (!ok) {
        const char* m = lua_tostring(T_, -1);
        fail_(m ? m : "cannot load " + manifest_.main);
    } else {
        ok = call_(0, limits_.loadMs, manifest_.main.c_str());
    }
    if (ok) fire_("start", limits_.callMs);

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
            if (!fine) break;
        }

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
