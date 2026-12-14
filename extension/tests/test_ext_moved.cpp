// ORC extensions, stage 4 (plan .local-docs/orc-extensions-plan.md, section 15):
// the extensions ORC brings along, installed from the source's orc/extensions as
// ORC installs them from its package, privileged, and run against servers on
// 127.0.0.1 that this test starts itself. Nothing leaves the machine.
//
// OBS: a fake obs-websocket v5 server (Hello with a password, Identify, the scene
// list, the record state), the "OBS Scenes" bank, the actions, Rea-Sixty's copy
// of the settings (orc.modes), what OBS says about a wrong password (4009).

#include "OrcSock.h"   // ⛔ first (winsock2)

#include "DynaMountManager.h"
#include "ExtFace.h"
#include "HueManager.h"
#include "ObsManager.h"
#include "ExtHost.h"
#include "ExtRuntime.h"
#include "TestNetServer.h"
#include "TestScratch.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <sstream>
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

    // What the server got, for a failure's report.
    std::string dump()
    {
        std::lock_guard<std::mutex> lk(mu);
        std::string s = "  connections: " + std::to_string(conns.load()) + "\n";
        for (const auto& f : got) s += "  got: " + f + "\n";
        return s;
    }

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
            std::string carry;   // frames that came in one read with the last one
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
                const std::string f = wsRead(c, &eof, &carry);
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

    if (g_fail) std::printf("%s%s  status: %s\n", lines.all().c_str(), obs.dump().c_str(), statusOf(x).c_str());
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

// ── DynaMount ────────────────────────────────────────────────────────────────

static std::string readAll(const std::string& path)
{
    std::ifstream f(path, std::ios::binary);
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

static void writeAllFile(const std::string& path, const std::string& text)
{
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    f << text;
}

static void replaceIn(std::string& s, const std::string& a, const std::string& b)
{
    const std::size_t at = s.find(a);
    if (at != std::string::npos) s.replace(at, a.size(), b);
}

// A free TCP port on 127.0.0.1 that nobody listens on.
static int closedPort()
{
    Server s;
    s.start([](sock_t, Server&) {});
    return s.port;   // the server closes with s
}

// ⛔ The Gen1 port is 80 (Webduino), which a test cannot listen on. The extension
// runs here from a copy whose dyna.luau and manifest name test ports instead,
// otherwise unchanged, privileged by hand as the host makes the packaged one.
static void testDyna(const std::string& base)
{
    const int gen2Port = closedPort();
    std::mutex mu;
    std::vector<std::string> requests;
    std::atomic<int> probes{0};
    Server gen1;
    gen1.start([&](sock_t c, Server&) {
        bool eof = false;
        const std::string req = readUntil(c, [](const std::string& b) { return b.find("\r\n\r\n") != std::string::npos; }, &eof);
        if (req.empty()) { ++probes; return; }   // a detect: connect, close
        { std::lock_guard<std::mutex> lk(mu); requests.push_back(req); }
        writeAll(c, "HTTP/1.0 200 OK\r\nContent-Type: application/json\r\n\r\n{\"result\": \"success\"}");
    });
    auto sawRequest = [&](const std::string& part) {
        std::lock_guard<std::mutex> lk(mu);
        for (const auto& r : requests) if (contains(r, part)) return true;
        return false;
    };

    const std::string dir = base + "/ch.stoersender.dynamount";
    fs::create_directories(dir);
    for (const char* f : { "extension.json", "main.luau", "dyna.luau" })
        fs::copy_file(std::string(ORC_BUNDLED_EXT_DIR) + "/ch.stoersender.dynamount/" + f, dir + "/" + f);
    {
        std::string d = readAll(dir + "/dyna.luau");
        replaceIn(d, "M.GEN1_PORT = 80", "M.GEN1_PORT = " + std::to_string(gen1.port));
        replaceIn(d, "M.GEN2_PORT = 5000", "M.GEN2_PORT = " + std::to_string(gen2Port));
        writeAllFile(dir + "/dyna.luau", d);
        std::string m = readAll(dir + "/extension.json");
        replaceIn(m, "\"ports\": [ 80, 5000 ]", "\"ports\": [ " + std::to_string(gen1.port) + ", " + std::to_string(gen2Port) + " ]");
        writeAllFile(dir + "/extension.json", m);
    }

    // Rea-Sixty's values, written by the C++ manager: the extension must read them
    // and write the same text back.
    Modes modes;
    modes.install();
    uf8::dynamount::DynaMountManager cpp;
    cpp.setMount(0, true, "Snare", "127.0.0.1", 3);
    cpp.setMount(2, true, "OH;L", "127.0.0.2", 5);
    uf8::dynamount::Calibration cal;
    cal.hMin = 10; cal.hMax = 90; cal.valid = true;
    cpp.setCalibration(2, cal);
    cpp.setTargets(0, 70, 120, 80, false);
    cpp.storePreset(0);
    cpp.setPresetName(0, "Drums");
    modes.set("dynamount_devices", cpp.serialize());
    modes.set("dynamount_presets", cpp.serializePresets());
    modes.set("dynamount_fill", "L");
    modes.set("dynamount_state", "0,10,45,30;");
    const std::string devices = modes.get("dynamount_devices"), presetsText = modes.get("dynamount_presets");

    Manifest m;
    std::string err;
    EXPECT(parseManifest(readAll(dir + "/extension.json"), "9.9.9", m, err));
    Lines lines;
    Extension x(m, dir, dir + "/data", "9.9.9", relaxed(), lines.fn());
    x.setPrivileged(true);
    x.allow();
    x.start();
    EXPECT(x.waitLoaded(10000) && x.state() == RunState::Running);

    // The page shows what the files hold.
    // start has run to its end once the presets' stand counts are on the page
    // (the C++ preset holds both enabled stands).
    EXPECT(waitFor([&] { return statusOf(&x, "presets.1.stands") == "2"; }));
    {
        auto v = x.settingsView();
        EXPECT(v.values["mounts.1.ip"] == "\"127.0.0.1\"" && v.values["mounts.1.on"] == "true" && v.values["mounts.1.colour"] == "3");
        EXPECT(v.values["mounts.3.name"] == "\"OH L\"");          // the C++ scrub
        EXPECT(v.values.count("mounts.2.on") && v.values["mounts.2.on"] == "false");
        EXPECT(v.values["presets.1.name"] == "\"Drums\"");
    }
    EXPECT(modes.get("dynamount_devices") == devices);           // the same text back
    EXPECT(modes.get("dynamount_presets") == presetsText);
    // Detected: the stand on 127.0.0.1 answers on the Gen1 port, the other nowhere.
    EXPECT(waitFor([&] { return statusOf(&x, "mounts.1.status") == "Gen1"; }));
    EXPECT(waitFor([&] { return statusOf(&x, "mounts.3.status") == "offline"; }, 12000));
    // The extension sees the stand open once the kernel has the connection; the
    // server thread counts the probe only after its own accept and read.
    EXPECT(waitFor([&] { return probes.load() >= 1; }));

    // The face: stand 1 on strip 1, stand 3 on strip 2 (fill from left), the last
    // positions as they were stored (not driven: no request).
    auto link = x.uf8();
    EXPECT(link != nullptr);
    if (!link) return;
    std::shared_ptr<const Uf8Show> sh;
    // ⛔ The exact line: the script sets the page's status before it draws, so the
    // status "Gen1" can be there while the face still shows the stand as OFF.
    EXPECT(waitFor([&] { sh = link->show(); return sh && sh->strips[0].present && sh->strips[0].value == "X30  Y10  R45 "; }));
    if (sh && sh->strips[0].value != "X30  Y10  R45 ") std::printf("  strip 1 value: \"%s\"\n", sh->strips[0].value.c_str());
    if (sh) {
        EXPECT(sh->strips[0].name == "Snare" && sh->strips[0].type == "DYNA" && sh->strips[0].number == "1");
        EXPECT(sh->strips[0].value == "X30  Y10  R45 " && sh->strips[0].readout == "X30");
        EXPECT(sh->strips[1].present && sh->strips[1].number == "3" && sh->strips[1].name == "OH L");
        EXPECT(!sh->strips[2].present);
        EXPECT(sh->soft[0].label == "Drums" && sh->soft[0].lamp == 1 && sh->soft[1].label.empty());
    }
    EXPECT(!sawRequest("GET /move"));

    // A fader: the screen follows the hand, the stand moves once on release. No
    // FLIP: the fader is X (left / right); the query's h is the stand's horizontal.
    link->touch(0, true);
    link->fader(0, 0.25);
    EXPECT(waitFor([&] { sh = link->show(); return sh && sh->strips[0].readout == "X25"; }));
    EXPECT(!sawRequest("GET /move"));
    link->touch(0, false);
    EXPECT(waitFor([&] { return sawRequest("GET /move?h=25&r=45&v=10&s=9 HTTP/1.0\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n"); }));
    EXPECT(waitFor([&] { return modes.get("dynamount_state") == "0,10,45,25;2,0,90,50;"; }));
    EXPECT(modes.get("dynamount_positions") == "127.0.0.1,10,45,25;127.0.0.2,0,90,50;");

    // A long press on an empty soft key stores the stands there.
    link->softKey(1, true);
    std::this_thread::sleep_for(std::chrono::milliseconds(600));
    link->softKey(1, false);
    EXPECT(waitFor([&] { return contains(modes.get("dynamount_presets"), "1\tPreset 2\t127.0.0.1,10,45,25|127.0.0.2,0,90,50;"); }));
    uf8::dynamount::DynaMountManager back;
    back.deserializePresets(modes.get("dynamount_presets"));
    EXPECT(back.preset(1).name == "Preset 2" && back.preset(1).pos.size() == 2 && back.preset(0).name == "Drums");
    // A push recalls preset 1 (Drums: stand 1 at 70/120/80).
    link->softKey(0, true);
    link->softKey(0, false);
    EXPECT(waitFor([&] { return sawRequest("GET /move?h=80&r=120&v=70&s=9"); }));
    EXPECT(waitFor([&] { sh = link->show(); return sh && sh->soft[0].lamp == 2 && sh->soft[1].lamp == 1; }));

    // The handover: the positions by IP for REAPER, then REAPER's back, not driven.
    x.postEvent("surfacesLost");
    EXPECT(waitFor([&] { return modes.get("dynamount_positions") == "127.0.0.1,70,120,80;127.0.0.2,0,90,50;"; }));
    std::size_t before;
    { std::lock_guard<std::mutex> lk(mu); before = requests.size(); }
    modes.set("dynamount_positions_in", "127.0.0.1,0,90,50;10.9.9.9,1,2,3;");
    x.postEvent("modes");
    x.postEvent("surfacesBack");
    EXPECT(waitFor([&] { sh = link->show(); return sh && sh->strips[0].readout == "X50"; }));
    EXPECT(modes.get("dynamount_positions_in").empty());
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    { std::lock_guard<std::mutex> lk(mu); EXPECT(requests.size() == before); }
    EXPECT(contains(lines.all(), "took the positions of 1 stand(s) back from REAPER"));

    if (g_fail) std::printf("%s", lines.all().c_str());
    x.stop();
    setModesStore({});
}

// ── Hue ──────────────────────────────────────────────────────────────────────

// What the C++ manager writes, the extension shows on its page and its face and
// writes back unchanged. No bridge here (HTTPS on 443): it says so.
static void testHue(const std::string& base)
{
    const std::string root = base + "/extensions", id = "ch.stoersender.hue";
    Modes modes;
    modes.install();
    uf8::hue::HueManager cpp;
    cpp.setBridgeIp("127.0.0.1");
    uf8::hue::SlotConfig a;
    a.enabled = true; a.label = "DRUMS"; a.kind = uf8::hue::TargetKind::Light; a.rid = "l-1";
    a.bridgeName = "Spot links"; a.colour = 3; a.recLight = true;
    cpp.setSlot(0, a);
    uf8::hue::SlotConfig z;
    z.enabled = true; z.kind = uf8::hue::TargetKind::Group; z.rid = "gl-9"; z.groupId = "room-1"; z.bridgeName = "Studio";
    cpp.setSlot(2, z);
    uf8::hue::SceneSlot sc;
    sc.id = "s-1"; sc.label = "Track"; sc.bridgeName = "Tracking"; sc.rgb = 0xFF0000;
    cpp.setSceneSlot(1, sc);
    uf8::hue::Controls ctl;
    ctl.pot = uf8::hue::PotRole::Warmth; ctl.transitionMs = 250;
    cpp.setControls(ctl);
    uf8::hue::RecLightConfig rec;
    rec.enabled = true; rec.sceneId = "s-9";
    cpp.setRecLight(rec);
    cpp.deserializeCredentials("APPKEY\tCLIENT");
    modes.set("hue_config", cpp.serialize());
    modes.set("hue_key", cpp.serializeCredentials());
    const std::string wrote = modes.get("hue_config");

    Lines lines;
    Host host(root, "9.9.9", relaxed(), lines.fn());
    host.setBundled(ORC_BUNDLED_EXT_DIR);
    host.startAll();
    Extension* x = host.find(id);
    EXPECT(x && x->privileged());
    if (!x) return;
    // No bridge on 127.0.0.1:443: the verify says so (and ORC keeps trying).
    EXPECT(waitFor([&] { return statusOf(x) == "The bridge did not answer at 127.0.0.1"; }, 15000));
    auto v = x->settingsView();
    EXPECT(v.values["ip"] == "\"127.0.0.1\"" && v.values["pot"] == "\"2\"");
    EXPECT(v.values["slots.1.on"] == "true" && v.values["slots.1.label"] == "\"DRUMS\"" && v.values["slots.1.target"] == "\"Ll-1\"");
    EXPECT(v.values["slots.3.target"] == "\"Ggl-9\"" && v.values["scenes.2.scene"] == "\"s-1\"");
    EXPECT(v.options.count("slots.target") && v.options["slots.target"].size() == 3);   // none + the two configured
    EXPECT(modes.get("hue_config") == wrote && modes.get("hue_key") == "APPKEY\tCLIENT");

    // The face: the two slots on strips 1 and 2, offline; the scene on soft key 2.
    auto link = x->uf8();
    EXPECT(link != nullptr);
    if (!link) return;
    std::shared_ptr<const Uf8Show> sh;
    EXPECT(waitFor([&] { sh = link->show(); return sh && sh->strips[1].present; }));
    if (sh) {
        EXPECT(sh->strips[0].name == "DRUMS" && sh->strips[0].type == "LAMP" && sh->strips[0].number == "1");
        EXPECT(sh->strips[0].value == "OFFLINE" && sh->strips[0].readout == "OFF");
        EXPECT(sh->strips[1].name == "Studio" && sh->strips[1].type == "ZONE" && sh->strips[1].number == "3");
        EXPECT(!sh->strips[2].present);
        EXPECT(sh->soft[1].label == "Track" && sh->soft[1].lamp == 1 && sh->soft[1].rgb == 0xFF0000 && sh->soft[0].label.empty());
    }
    // A fader: the lamp is on at that level on the face (nothing to send it to).
    link->fader(0, 0.5);
    EXPECT(waitFor([&] { sh = link->show(); return sh && sh->strips[0].readout == "50"; }));

    // The page changes a label; the manager reads the extension's text.
    std::string err;
    EXPECT(x->setSetting("slots.1.label", "KIT", err));
    EXPECT(waitFor([&] { return contains(modes.get("hue_config"), "\tKIT\t"); }));
    uf8::hue::HueManager back;
    EXPECT(back.deserialize(modes.get("hue_config")));
    EXPECT(back.slot(0).label == "KIT" && back.slot(0).rid == "l-1" && back.recLight().sceneId == "s-9");
    EXPECT(back.controls().pot == uf8::hue::PotRole::Warmth && back.controls().transitionMs == 250);
    EXPECT(back.serialize() == modes.get("hue_config"));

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
    testDyna(scratch + "/dyna");
    testHue(scratch + "/hue");

    std::error_code ec;
    fs::remove_all(scratch, ec);
    if (g_fail) { std::printf("%d failure(s)\n", g_fail); return 1; }
    std::printf("ext_moved: all passed\n");
    return 0;
}
