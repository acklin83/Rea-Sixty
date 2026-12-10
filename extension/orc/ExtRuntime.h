#pragma once
//
// ⇨ ORC EXTENSIONS, ONE EXTENSION RUNNING (plan .local-docs/orc-extensions-plan.md,
// blocks A and B, stage 1).
//
// One Luau state, one thread, one queue per extension. Everything the script does
// runs on that thread, one callback after the other; nothing else ever touches the
// state. Later stages hand work in through post() (surface input, settings) and
// read what the script left behind through their own snapshots, never the state.
//
// ⛔ THE LIMITS ARE THE POINT (plan A, guide section 6). One callback may run
// Limits::callMs, the main chunk Limits::loadMs, the state may hold Limits::memBytes.
// An extension over a limit, or with an error nobody caught, is stopped and stays
// stopped with a reason; ORC does not restart it in a loop. A script cannot catch
// its way out: once over, every safepoint raises again until the call unwinds.
//
// ⛔ ONLY WHAT THE GUIDE LISTS. Libraries: base (print goes to the log), coroutine,
// table, os (Luau's: clock, date, difftime, time), string, math, bit32, utf8,
// buffer. No debug library, no bytecode loading, `require` only inside the
// extension's own folder. Globals are read-only (luaL_sandbox), the script writes
// into its own proxy (luaL_sandboxthread).
//
// The API of stage 1: orc.log, orc.on, orc.timer.after/every/cancel, orc.now,
// orc.store.get/set, orc.json.encode/decode, orc.base64.encode/decode,
// orc.sha256, orc.extension, orc.version.

#include "ExtManifest.h"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

struct lua_State;

namespace orc::ext {

struct Limits {
    int         callMs     = 50;
    int         loadMs     = 500;
    std::size_t memBytes   = 64u << 20;
    std::size_t storeBytes = 1u << 20;   // orc.store, all values together
    int         maxTimers  = 256;
};

enum class RunState { NotStarted, Running, Stopped, Failed };

class Extension {
  public:
    // A line for ORC's own log (orc.log already went to the extension's log.txt).
    using LogFn = std::function<void(const std::string& id, const std::string& line)>;

    // `folder`: the extension's files (extension.json, main). `dataDir`: its
    // store.json and log.txt, kept across updates. Both exist or are created.
    Extension(Manifest manifest, std::string folder, std::string dataDir, std::string orcVersion,
              Limits limits = {}, LogFn log = {});
    ~Extension();
    Extension(const Extension&)            = delete;
    Extension& operator=(const Extension&) = delete;

    // Starts the thread: load main, run it, fire "start". Returns at once.
    void start();
    // Fires "stop" (each handler under the callback limit), saves the store,
    // closes the state, joins. Safe to call twice.
    void stop();

    RunState    state() const { return state_.load(); }
    std::string reason() const;
    const Manifest& manifest() const { return manifest_; }

    // The last lines of the extension's log, oldest first (for the settings page).
    std::vector<std::string> recentLog() const;

    // Work for the extension's thread: `pushCall` pushes a function and its
    // arguments onto T and returns how many arguments (-1: nothing to call).
    // The call runs under the callback limit. Ignored once the extension is no
    // longer running.
    void post(std::function<int(lua_State* T)> pushCall);

    // ⇨ For the host API (this file and later stages): the extension a Luau
    // state belongs to.
    static Extension* of(lua_State* L);

  private:
    friend struct Api;

    struct Timer {
        std::int64_t due      = 0;
        int          interval = 0;   // 0: once
        int          ref      = 0;
    };

    void threadMain_();
    bool setup_();
    void teardown_();
    // Calls the function on top of T's stack with `nargs` arguments under the
    // limit `ms`. False if it failed; the extension is failed then.
    bool call_(int nargs, int ms, const char* what);
    // Compiles and loads a file of the extension onto S's stack (a function).
    // False with the message on the stack.
    bool loadChunk_(lua_State* S, const std::string& rel);
    void fire_(const char* event, int ms);
    void fail_(const std::string& why);
    void log_(const std::string& line);
    void saveStore_(bool force);
    std::int64_t nowMs_() const;

    static void* alloc_(void* ud, void* ptr, std::size_t osize, std::size_t nsize);
    static void  interrupt_(lua_State* L, int gc);

    const Manifest    manifest_;
    const std::string folder_;
    const std::string dataDir_;
    const std::string orcVersion_;
    const Limits      limits_;
    const LogFn       logFn_;

    // The thread's own (the state and what hangs off it).
    lua_State*   L_ = nullptr;
    lua_State*   T_ = nullptr;     // the sandboxed thread every script runs on
    int          threadRef_ = 0;
    std::size_t  memUsed_ = 0;
    bool         memOver_ = false;
    bool         timedOut_ = false;
    std::int64_t deadline_ = INT64_MAX;   // no call running: no limit
    std::int64_t startMs_ = 0;
    std::map<std::string, std::vector<int>> handlers_;
    std::map<int, Timer> timers_;
    int          nextTimerId_ = 1;
    std::map<std::string, std::string> store_;
    std::size_t  storeSize_ = 0;
    bool         storeDirty_ = false;
    std::int64_t storeSavedMs_ = 0;
    std::vector<std::string> loading_;   // require: files being loaded, for cycles

    // Shared with other threads.
    mutable std::mutex      mu_;
    std::condition_variable cv_;
    std::deque<std::function<int(lua_State*)>> queue_;
    bool                    stopReq_ = false;
    std::atomic<RunState>   state_{RunState::NotStarted};
    std::string             reason_;
    std::deque<std::string> recent_;

    struct ThreadHandle;
    std::unique_ptr<ThreadHandle> thread_;
};

} // namespace orc::ext
