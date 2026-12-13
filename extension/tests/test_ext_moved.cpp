// ORC extensions, stage 4 (plan .local-docs/orc-extensions-plan.md, section 15):
// the extensions ORC brings along, installed from the source's orc/extensions as
// ORC installs them from its package, privileged, and run against servers on
// 127.0.0.1 that this test starts itself. Nothing leaves the machine.
//
// OBS: a fake obs-websocket v5 server (Hello with a password, Identify, the scene
// list, the record state), the "OBS Scenes" bank, the actions, Rea-Sixty's copy
// of the settings (orc.modes), what OBS says about a wrong password (4009).

#include "OrcSock.h"   // ⛔ first (winsock2)

#include "ExtFace.h"
#include "ObsManager.h"
#include "ExtHost.h"
#include "ExtRuntime.h"
#include "TestNetServer.h"
#include "TestScratch.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;
using namespace orc::ext;
using namespace testnet;

static int g_fail = 0;
#define EXPECT(cond) do { if (!(cond)) { \
    std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); ++g_fail; } } while (0)

static bool contains(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

template <class F> static bool waitFor(F pred, int ms = 8000)
{
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    while (std::chrono::steady_clock::now() < until) {
        if (pred()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return pred();
}

struct Lines {
    std::mutex               mu;
    std::vector<std::string> v;
    Extension::LogFn fn()
    {
        return [this](const std::string&, const std::string& line) {
            std::lock_guard<std::mutex> lk(mu);
            v.push_back(line);
        };
    }
    std::string all()
    {
        std::lock_guard<std::mutex> lk(mu);
        std::string s;
        for (const auto& l : v) s += l + "\n";
        return s;
    }
};

// ORC's modes files, as a map (OrcModes.h is ORC's; the store is the seam).
struct Modes {
    std::mutex                         mu;
    std::map<std::string, std::string> v;
    void install()
    {
        setModesStore({
            [this](const std::string& k) { std::lock_guard<std::mutex> lk(mu); return v[k]; },
            [this](const std::string& k, const std::string& val) { std::lock_guard<std::mutex> lk(mu); v[k] = val; },
        });
    }
    std::string get(const std::string& k)
    {
        std::lock_guard<std::mutex> lk(mu);
        return v[k];
    }
    void set(const std::string& k, const std::string& val)
    {
        std::lock_guard<std::mutex> lk(mu);
        v[k] = val;
    }
};

static Limits relaxed()
{
    Limits l;
    l.callMs = 3000;
    l.loadMs = 10000;
    return l;
}

static std::string statusOf(Extension* x, const std::string& key = "status")
{
    const auto v = x->settingsView();
    const auto it = v.status.find(key);
    return it == v.status.end() ? std::string() : it->second;
}

static std::shared_ptr<ActionLink> action(Extension* x, const std::string& id)
{
    for (const auto& a : x->actions())
        if (a->id == id) return a;
    return nullptr;
}

// ── OBS ──────────────────────────────────────────────────────────────────────

// The example of the obs-websocket protocol document (token computed with Python).
static const char* kPw    = "supersecretpassword";
static const char* kSalt  = "lM1GncleQOaCu9lT1yeUZhFYnqhsLLP1G5lAGo3ixaI=";
static const char* kChal  = "+IxH4CnCiqpX1rM9scsNynZzbOe4KhDeYcTNS3PDaeY=";
static const char* kToken = "1Ct943GAT+6YQUUX47Ia/ncufilbe6+oD6lY+5kaCu4=";

struct FakeObs {
    Server                   srv;
    std::mutex               mu;
    std::vector<std::string> got;        // every frame the extension sent
    std::atomic<bool>        kick{false};   // close with 4009
    std::atomic<int>         conns{0};
    std::string              current = "Live";

    void start()
    {
        srv.start([this](sock_t c, Server&) {
            ++conns;
            readUntil(c, [](const std::string& b) { return b.find("\r\n\r\n") != std::string::npos; });
            writeAll(c, "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                        "Sec-WebSocket-Accept: x\r\n\r\n");
            writeAll(c, wsFrame(std::string("{\"op\":0,\"d\":{\"obsWebSocketVersion\":\"5.5.4\",\"obsStudioVersion\":\"32.2.2\","
                                            "\"rpcVersion\":1,\"authentication\":{\"challenge\":\"") + kChal
                                + "\",\"salt\":\"" + kSalt + "\"}}}"));
            const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(20);
            while (!srv.stop.load() && std::chrono::steady_clock::now() < until) {
                if (kick.exchange(false)) {
                    writeAll(c, wsClose(4009, "Authentication failed."));
                    // Read on until the extension lets go: closing with its Identify
                    // unread would reset the connection and lose the close frame.
                    bool gone = false;
                    readUntil(c, [](const std::string&) { return false; }, &gone);
                    return;
                }
                bool eof = false;
                const std::string f = wsRead(c, &eof);
                if (eof) return;   // the extension let go: take the next connection
                if (f.empty()) continue;
                {
                    std::lock_guard<std::mutex> lk(mu);
                    got.push_back(f);
                }
                if (contains(f, "\"op\":1")) {
                    if (!contains(f, kToken)) return;   // a wrong token: no Identified
                    writeAll(c, wsFrame("{\"op\":2,\"d\":{\"negotiatedRpcVersion\":1}}"));
                } else if (contains(f, "\"GetSceneList\"")) {
                    writeAll(c, wsFrame("{\"op\":7,\"d\":{\"requestType\":\"GetSceneList\",\"requestId\":\"l0\","
                                        "\"requestStatus\":{\"result\":true,\"code\":100},\"responseData\":{"
                                        "\"currentProgramSceneName\":\"" + current + "\",\"scenes\":["
                                        "{\"sceneIndex\":0,\"sceneName\":\"Live\"},{\"sceneIndex\":1,\"sceneName\":\"Break\"}]}}}"));
                } else if (contains(f, "\"GetRecordStatus\"")) {
                    writeAll(c, wsFrame("{\"op\":7,\"d\":{\"requestType\":\"GetRecordStatus\",\"requestId\":\"g0\","
                                        "\"requestStatus\":{\"result\":true,\"code\":100},\"responseData\":{"
                                        "\"outputActive\":false,\"outputPaused\":false}}}"));
                } else if (contains(f, "\"ToggleRecord\"")) {
                    writeAll(c, wsFrame("{\"op\":5,\"d\":{\"eventType\":\"RecordStateChanged\",\"eventData\":{"
                                        "\"outputActive\":true,\"outputState\":\"OBS_WEBSOCKET_OUTPUT_STARTED\"}}}"));
                } else if (contains(f, "\"SetCurrentProgramScene\"") && contains(f, "\"Break\"")) {
                    current = "Break";
                    writeAll(c, wsFrame("{\"op\":5,\"d\":{\"eventType\":\"CurrentProgramSceneChanged\",\"eventData\":{"
                                        "\"sceneName\":\"Break\"}}}"));
                }
            }
        });
    }
    bool saw(const std::string& part)
    {
        std::lock_guard<std::mutex> lk(mu);
        for (const auto& f : got) if (contains(f, part)) return true;
        return false;
    }
};

static void testObs(const std::string& base)
{
    const std::string root = base + "/extensions", id = "ch.stoersender.obs";
    Modes modes;
    modes.install();
    FakeObs obs;
    obs.start();

    Lines lines;
    Host host(root, "9.9.9", relaxed(), lines.fn());
    host.setBundled(ORC_BUNDLED_EXT_DIR);
    host.startAll();
    Extension* x = host.find(id);
    EXPECT(x && x->privileged() && x->state() == RunState::Running);
    if (!x) return;
    EXPECT(waitFor([&] { return statusOf(x) == "off"; }));   // not switched on yet
    // An older ORC's (or REAPER's) values: off, no password; the page has not been touched.
    EXPECT(modes.get("obs_config") == "127.0.0.1\t4455\t0");

    // The user fills in the page.
    std::string err;
    EXPECT(x->setSetting("port", std::to_string(obs.srv.port), err));
    EXPECT(x->setSetting("password", kPw, err));
    EXPECT(x->setSetting("enabled", "1", err));
    EXPECT(waitFor([&] { return statusOf(x) == "connected to OBS 32.2.2"; }));
    EXPECT(obs.saw(std::string("\"authentication\":\"") + kToken + "\"") && obs.saw("\"eventSubscriptions\":68"));
    // Rea-Sixty's copy, in its format.
    EXPECT(waitFor([&] { return modes.get("obs_config") == "127.0.0.1\t" + std::to_string(obs.srv.port) + "\t1"; }));
    EXPECT(modes.get("obs_key") == kPw);

    // The bank: OBS's scenes in its order, the one on air bright.
    std::shared_ptr<BankLink> bank;
    EXPECT(waitFor([&] { bank = host.obsBank(); return bank && bank->keys()[1].present; }));
    if (bank) {
        auto k = bank->keys();
        EXPECT(k[0].label == "Live" && k[0].lamp == 2 && k[1].label == "Break" && k[1].lamp == 1 && !k[2].present);
        EXPECT(bank->press(1));
        EXPECT(waitFor([&] { return obs.saw("\"requestData\":{\"sceneName\":\"Break\"}"); }));
        EXPECT(waitFor([&] { k = bank->keys(); return k[1].lamp == 2 && k[0].lamp == 1; }));
    }

    // Record: the lamp is what OBS reports.
    auto rec = action(x, "record_toggle");
    EXPECT(rec && rec->toggle && !rec->on.load());
    if (rec) {
        fireAction(rec);
        EXPECT(waitFor([&] { return obs.saw("\"requestType\":\"ToggleRecord\""); }));
        EXPECT(waitFor([&] { return rec->on.load(); }));
    }
    auto chapter = action(x, "chapter");
    if (chapter) {
        fireAction(chapter);
        EXPECT(waitFor([&] { return obs.saw("\"requestType\":\"CreateRecordChapter\""); }));
        EXPECT(!obs.saw("chapterName"));   // OBS numbers them
    }

    // The handover: ORC lets go of OBS while REAPER has the surfaces.
    const int before = obs.conns.load();
    host.postEventAll("surfacesLost");
    EXPECT(host.settlePrivileged(3000));
    std::this_thread::sleep_for(std::chrono::milliseconds(400));
    EXPECT(obs.conns.load() == before);
    // REAPER changed the password meanwhile; it comes back with the handover.
    modes.set("obs_key", "fromreaper");
    host.postEventAll("modes");
    host.postEventAll("surfacesBack");
    EXPECT(waitFor([&] { return x->settingsView().values.count("password")
                                && x->settingsView().values.at("password") == "\"fromreaper\""; }));
    EXPECT(waitFor([&] { return obs.conns.load() > before; }));
    // The fake OBS takes only kPw: no Identified now, and with 4009 the user is told.
    obs.kick.store(true);
    EXPECT(waitFor([&] { return contains(statusOf(x), "OBS says the password is wrong"); }));

    // Switched off in REAPER: off here after the next handover.
    modes.set("obs_config", "127.0.0.1\t" + std::to_string(obs.srv.port) + "\t0");
    host.postEventAll("modes");
    EXPECT(waitFor([&] { return statusOf(x) == "off"; }));

    if (g_fail) std::printf("%s", lines.all().c_str());
    host.stopAll();
    setModesStore({});
}

// ⇨ THE SAME TEXT AS REA-SIXTY (plan section 15): what the C++ manager writes, the
// extension reads and writes back unchanged, and the manager reads what it writes.
static void testObsFormat(const std::string& base)
{
    const std::string root = base + "/extensions", id = "ch.stoersender.obs";
    Modes modes;
    modes.install();
    reasixty::obs::Manager cpp;
    reasixty::obs::Config cfg;
    cfg.host = "10.1.2.3";
    cfg.port = 4460;
    cfg.enabled = false;
    cpp.setConfig(cfg);
    cpp.setPassword("pa;ss\tword");
    modes.set("obs_config", cpp.serialize());
    modes.set("obs_key", cpp.serializeCredentials());
    const std::string wroteConfig = modes.get("obs_config"), wroteKey = modes.get("obs_key");

    Lines lines;
    Host host(root, "9.9.9", relaxed(), lines.fn());
    host.setBundled(ORC_BUNDLED_EXT_DIR);
    host.startAll();
    Extension* x = host.find(id);
    EXPECT(x && x->privileged());
    if (!x) return;
    EXPECT(waitFor([&] { return statusOf(x) == "off"; }));
    auto v = x->settingsView();
    EXPECT(v.values.count("host") && v.values["host"] == "\"10.1.2.3\"");
    EXPECT(v.values.count("port") && v.values["port"] == "4460");
    EXPECT(v.values.count("password") && v.values["password"] == "\"password\"");
    EXPECT(modes.get("obs_config") == wroteConfig && modes.get("obs_key") == wroteKey);

    // The page changes it; the manager reads the extension's text.
    std::string err;
    EXPECT(x->setSetting("host", "obs.local", err));
    EXPECT(x->setSetting("port", "4470", err));
    EXPECT(x->setSetting("password", "new", err));
    EXPECT(waitFor([&] { return modes.get("obs_key") == "new"; }));
    reasixty::obs::Manager back;
    EXPECT(back.deserialize(modes.get("obs_config")));
    EXPECT(back.config().host == "obs.local" && back.config().port == 4470 && !back.config().enabled);
    back.deserializeCredentials(modes.get("obs_key"));
    EXPECT(back.password() == "new");
    EXPECT(modes.get("obs_config") == back.serialize());

    if (g_fail) std::printf("%s", lines.all().c_str());
    host.stopAll();
    setModesStore({});
}

int main()
{
    orc::sock::startup();
    const std::string scratch = testscratch::makeDir("orc_ext_moved_");
    if (scratch.empty()) { std::printf("FAIL no scratch folder\n"); return 1; }

    testObsFormat(scratch + "/obsformat");
    testObs(scratch + "/obs");

    std::error_code ec;
    fs::remove_all(scratch, ec);
    if (g_fail) { std::printf("%d failure(s)\n", g_fail); return 1; }
    std::printf("ext_moved: all passed\n");
    return 0;
}
