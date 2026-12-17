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
// Stage 2: orc.uf8.face + face:show, orc.actions.add, orc.settings.schema/get/
// status/propose (ExtFace.h has what crosses to the surfaces and the page).
//
// Stage 3: orc.http.request, orc.tcp.connect, orc.udp.open, orc.ws.connect,
// orc.osc.encode/decode, orc.files.read/write/list/remove, orc.hmac, orc.peer
// (send, connected, on "connect"/"message"/"disconnect") (ExtNet.h has
// the network underneath, ExtPermit.h the check).
//
// ⛔ CONSENT FIRST (plan section 14, decision E1). An extension that asks for
// net, files or peer loads (face, actions and page are there) but its "start"
// fires only once the user has allowed its permissions on its page; until then
// every network and file call raises. No network or files in the main chunk at
// all: an extension starts talking in orc.on("start").
//
// ⛔ DECLARED WHILE LOADING, FIXED AFTER. orc.uf8.face, orc.actions.add and
// orc.settings.schema work only in the main chunk. ORC registers the builtins on
// its main thread before any surface runs (the builtin table has no lock), so a
// face or an action added later would have nowhere to go.

#include "ExtFace.h"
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

namespace net { struct Owner; class Stream; class Datagram; }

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

    // Blocks until main has run, or the extension failed before, or `ms` passed.
    // True if loading is over. Only then are uf8(), actions() and schema() fixed.
    bool waitLoaded(int ms);
    std::shared_ptr<Uf8Link>                        uf8() const     { return uf8_; }
    std::shared_ptr<Uf8Overlay>                     uf8Overlay() const { return uf8Ov_; }
    std::shared_ptr<Uf1Link>                        uf1() const     { return uf1_; }
    std::shared_ptr<Uf1Overlay>                     uf1Overlay() const { return uf1Ov_; }
    std::shared_ptr<Uc1Link>                        uc1() const     { return uc1_; }
    std::shared_ptr<Uc1Overlay>                     uc1Overlay() const { return uc1Ov_; }
    const std::vector<std::shared_ptr<ActionLink>>& actions() const { return actions_; }
    const std::vector<Field>&                       schema() const  { return schema_; }
    // The surfaces the extension draws on (kSurface* bits): a face was declared.
    int faceSurfaces() const
    {
        return (uf8_ ? kSurfaceUf8 : 0) | (uf1_ ? kSurfaceUf1 : 0) | (uc1_ ? kSurfaceUc1 : 0);
    }

    // ⇨ THE SETTINGS PAGE (any thread). Values are the user's: the page writes them,
    // the script reads them and can only propose (LP3). Kept in data/settings.json,
    // apart from orc.store, so a script cannot write an address the user did not type.
    struct SettingsView {
        std::map<std::string, std::string> values;     // key -> JSON text, set ones only
        std::map<std::string, std::string> status;     // status lines
        std::map<std::string, std::string> proposed;   // key -> the page's text
        // A choice's options as the script set them (orc.settings.options), keyed
        // like optionsKey(): they replace the schema's.
        std::map<std::string, std::vector<Option>> options;
    };
    SettingsView settingsView() const;
    // The page's text for a field: "1"/"0" for a toggle, the text otherwise.
    bool setSetting(const std::string& key, const std::string& text, std::string& err);
    bool acceptProposal(const std::string& key, std::string& err);
    bool pressButton(const std::string& key);
    // "surfacesLost" / "surfacesBack" and the like, from outside.
    void postEvent(const std::string& event);
    // A DAW client's message for this extension (plan 19, F3): to orc.daw.on("message").
    // False when it may not have it (no daw permission, not allowed, not running).
    bool dawMessage(int slot, const std::string& json);

    // ⇨ CONSENT (decision E1, any thread). needsConsent: net, files or peer asked
    // for. allowed: the user said yes (or nothing needs it). allow() starts what
    // waited; the host calls it before start() for a consent it kept.
    bool needsConsent() const;
    bool allowed() const { return allowed_.load(); }
    void allow();
    // The permissions in words, field ids as their labels (after loading).
    std::vector<std::string> permissionWords() const;

    // ⇨ ORC BROUGHT IT ALONG (plan section 15, LP10): one of the fixed ids, every
    // file as ORC ships it. Then orc.modes, orc.bank and orc.settings.set on an
    // address exist, and it needs no "Allow". Set by the host before start().
    void setPrivileged(bool p) { privileged_.store(p); }
    bool privileged() const { return privileged_.load(); }
    // The OBS scenes bank kind, filled by orc.bank.show; nullptr if never shown.
    std::shared_ptr<BankLink> bank() const;

    // ⇨ THE APP PART (stage 3.8, DawPeer.h; the bridge socket's thread calls these).
    // peerWanted: running, loaded, "peer" asked for and allowed.
    bool peerWanted() const;
    void peerConnected(std::uint64_t conn, const std::string& ver);
    void peerLine(std::uint64_t conn, const std::string& text);
    void peerDisconnected(std::uint64_t conn);
    std::vector<std::string> peerTake(std::uint64_t conn);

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
    // limit `ms`. False if it failed; the extension is failed then. `result`:
    // the call's first result as a boolean.
    bool call_(int nargs, int ms, const char* what, bool* result = nullptr);
    // Compiles and loads a file of the extension onto S's stack (a function).
    // False with the message on the stack.
    bool loadChunk_(lua_State* S, const std::string& rel);
    // Every handler of `event`, each with the arguments `args` pushes.
    void fire_(const char* event, int ms, const Job& args = {});
    void refreshActionStates_();
    void markLoaded_();
    // The address fields' values to net_ (the permission check reads them there).
    void syncNetFields_();
    void dropNetOp_(int op, lua_State* L);
    // Checks the page's text against the field and turns it into JSON.
    // `key` is the field's or the cell's (a choice's options hang on it).
    bool settingJson_(const Field& f, const std::string& key, const std::string& text, std::string& json,
                      std::string& err) const;
    // The field, or for "<list>.<row>.<column>" the column (row checked).
    const Field* field_(const std::string& key) const;
    // The field a permission names: "<field>" or a list's "<list>.<column>".
    const Field* ruleField_(const std::string& name) const;
    // A value the script set (orc.settings.set): stored, net fields synced, no
    // "settings" event back to it. Empty json: back to the default.
    void storeSetting_(const Field& f, const std::string& key, const std::string& json);
    void saveSettings_();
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
    bool         inMain_ = false;        // the main chunk runs: faces, actions, schema allowed

    // Declared in the main chunk, fixed once loaded_ is set.
    std::shared_ptr<Port>                    port_ = std::make_shared<Port>();
    std::shared_ptr<Uf8Link>                 uf8_;
    std::shared_ptr<Uf8Overlay>              uf8Ov_;   // plan 19, F1
    std::shared_ptr<Uf1Link>                 uf1_;
    std::shared_ptr<Uf1Overlay>              uf1Ov_;   // plan 19, F1
    std::shared_ptr<Uc1Link>                 uc1_;
    std::shared_ptr<Uc1Overlay>              uc1Ov_;   // plan 19, F1
    std::vector<std::shared_ptr<ActionLink>> actions_;
    std::vector<Field>                       schema_;
    bool                                     schemaSet_ = false;

    // Stage 3. net_ is shared with the network threads (never `this`).
    std::shared_ptr<net::Owner> net_;
    std::atomic<bool>           allowed_{false};
    std::atomic<bool>           privileged_{false};
    std::shared_ptr<BankLink>   bank_;        // created with the API for a privileged one
    std::atomic<bool>           bankShown_{false};
    bool                        startDeferred_ = false;   // the thread's own
    struct NetOp {
        int cb = 0, onOpen = 0, onData = 0, onClose = 0, onError = 0;
        std::shared_ptr<net::Stream>   stream;
        std::shared_ptr<net::Datagram> dgram;
    };
    std::map<int, NetOp> netOps_;      // the thread's own
    int                  nextNetOp_ = 1;
    // The app part's connection and what the script sent it (peerMu_, any thread).
    mutable std::mutex       peerMu_;
    std::uint64_t            peerConn_ = 0;    // 0: none
    std::vector<std::string> peerOut_;
    std::size_t              peerOutBytes_ = 0;

    // Shared with other threads.
    mutable std::mutex      mu_;
    std::condition_variable cv_;
    std::deque<std::function<int(lua_State*)>> queue_;
    bool                    stopReq_ = false;
    std::atomic<RunState>   state_{RunState::NotStarted};
    std::string             reason_;
    std::deque<std::string> recent_;
    bool                    loaded_ = false;
    std::condition_variable loadedCv_;
    // The settings page's values (settingsMu_, any thread).
    mutable std::mutex                 settingsMu_;
    std::map<std::string, std::string> settings_, status_, proposed_;
    std::map<std::string, std::vector<Option>> options_;

    struct ThreadHandle;
    std::unique_ptr<ThreadHandle> thread_;
};

} // namespace orc::ext
