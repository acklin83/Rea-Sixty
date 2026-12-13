// ORC extensions, stage 1 (plan .local-docs/orc-extensions-plan.md): the manifest,
// JSON between Luau and text, one extension running with its limits, and the host
// that finds them. Only a scratch folder; nothing reaches a device or the network.

#include "OrcSock.h"   // ⛔ first (winsock2)

#include "ExtHost.h"
#include "ExtJson.h"
#include "ExtManifest.h"
#include "ExtRuntime.h"

#include "lua.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "TestScratch.h"

namespace fs = std::filesystem;
using namespace orc::ext;

static int g_fail = 0;
#define EXPECT(cond) do { if (!(cond)) { \
    std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); ++g_fail; } } while (0)

static bool contains(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

static void writeFile(const std::string& path, const std::string& text)
{
    fs::create_directories(fs::path(path).parent_path());
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    f << text;
}

static std::string manifestJson(const std::string& id, const std::string& extra = "")
{
    return "{\"id\":\"" + id + "\",\"name\":\"Test\",\"version\":\"1.0.0\",\"api\":1,"
           "\"minOrc\":\"2.0.0\",\"main\":\"main.luau\"" + extra + "}";
}

// Collects what the extensions log.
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
    bool has(const std::string& part)
    {
        std::lock_guard<std::mutex> lk(mu);
        for (const auto& l : v) if (contains(l, part)) return true;
        return false;
    }
    std::string all()
    {
        std::lock_guard<std::mutex> lk(mu);
        std::string s;
        for (const auto& l : v) s += l + "\n";
        return s;
    }
};

static bool waitFor(const std::function<bool()>& pred, int ms = 3000)
{
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    while (std::chrono::steady_clock::now() < end) {
        if (pred()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return pred();
}

// ⛔ Limits that a slow CI machine cannot hit by accident (an Intel runner on
// 10.12.2026 took the strict 500 ms for loading). Only the limit tests use the
// real ones, and with work that never ends.
static Limits relaxed()
{
    Limits l;
    l.callMs = 3000;
    l.loadMs = 10000;
    return l;
}

// An extension in `root`/<id> with this main.luau; started, with `lines` collecting.
struct Run {
    std::unique_ptr<Extension> x;
    Run(const std::string& root, const std::string& id, const std::string& main, Lines& lines, Limits lim = relaxed(),
        const std::vector<std::pair<std::string, std::string>>& files = {})
    {
        const std::string dir = root + "/" + id;
        writeFile(dir + "/extension.json", manifestJson(id));
        writeFile(dir + "/main.luau", main);
        for (const auto& [rel, text] : files) writeFile(dir + "/" + rel, text);
        Manifest m;
        std::string err;
        const bool ok = parseManifest(manifestJson(id), "9.9.9", m, err);
        EXPECT(ok);
        x = std::make_unique<Extension>(m, dir, dir + "/data", "9.9.9", lim, lines.fn());
        x->start();
    }
};

static void testManifest()
{
    Manifest m;
    std::string err;
    EXPECT(parseManifest(manifestJson("com.example.lights",
        ",\"surfaces\":[\"uf8\",\"uc1\"],\"secrets\":[\"key\"],"
        "\"permissions\":{\"net\":[{\"host\":\"user:bridge\",\"ports\":[443]},{\"host\":\"lan\",\"ports\":[80,8080]},"
        "{\"host\":\"discovery.meethue.com\",\"ports\":[443]}],\"files\":true}"), "2.0.0", m, err));
    EXPECT(m.id == "com.example.lights" && m.api == 1 && m.surfaces.size() == 2);
    EXPECT(m.permissions.net.size() == 3 && m.permissions.net[1].ports.size() == 2 && m.permissions.files);
    EXPECT(!m.permissions.peer && m.secrets.size() == 1);

    // Refused, each with a reason.
    EXPECT(!parseManifest("not json", "2.0.0", m, err) && !err.empty());
    EXPECT(!parseManifest(manifestJson("Com.Example"), "2.0.0", m, err));           // upper case
    EXPECT(!parseManifest(manifestJson("example"), "2.0.0", m, err));               // one part
    EXPECT(!parseManifest(manifestJson("com.example.x"), "1.9.0", m, err) && contains(err, "2.0.0"));
    EXPECT(parseManifest(manifestJson("com.example.x"), "?", m, err));              // a test build
    {
        std::string j = manifestJson("com.example.x");
        j.replace(j.find("\"api\":1"), 7, "\"api\":2");
        EXPECT(!parseManifest(j, "2.0.0", m, err) && contains(err, "API"));
    }
    {
        std::string j = manifestJson("com.example.x");
        j.replace(j.find("main.luau"), 9, "../evil.luau");
        EXPECT(!parseManifest(j, "2.0.0", m, err));
    }
    EXPECT(!parseManifest(manifestJson("com.example.x", ",\"surfaces\":[\"uf9\"]"), "2.0.0", m, err));
    EXPECT(!parseManifest(manifestJson("com.example.x",
        ",\"permissions\":{\"net\":[{\"host\":\"*.example.com\",\"ports\":[443]}]}"), "2.0.0", m, err));
    EXPECT(!parseManifest(manifestJson("com.example.x",
        ",\"permissions\":{\"net\":[{\"host\":\"lan\",\"ports\":[0]}]}"), "2.0.0", m, err));
    EXPECT(!parseManifest(manifestJson("com.example.x",
        ",\"permissions\":{\"net\":[{\"host\":\"lan\",\"ports\":[]}]}"), "2.0.0", m, err));
    EXPECT(!parseManifest(manifestJson("com.example.x", ",\"permissions\":{\"files\":\"yes\"}"), "2.0.0", m, err));

    EXPECT(compareVersions("1.10.0", "1.9.9") == 1 && compareVersions("2.0.0", "2.0.0") == 0);
    EXPECT(compareVersions("0.9.0", "1.0.0") == -1);
    int v[3];
    EXPECT(!parseVersion("1.0", v) && !parseVersion("1.0.0.0", v) && !parseVersion("1.a.0", v));
    EXPECT(safeRelativePath("lib/util.luau") && !safeRelativePath("/abs.luau") && !safeRelativePath("a/../b.luau"));
    EXPECT(!safeRelativePath("a//b.luau") && !safeRelativePath("a\\b.luau") && !safeRelativePath("./a.luau"));
    EXPECT(validNetHost("lan") && validNetHost("user:bridgeAddress") && validNetHost("api.example.com"));
    EXPECT(!validNetHost("user:") && !validNetHost("localhost") && !validNetHost("API.example.com"));
}

static void testRunning(const std::string& root)
{
    Lines lines;
    Run r(root, "com.test.basic",
          "orc.log('hello', 1, true)\n"
          "orc.on('start', function() orc.log('start-event') end)\n"
          "orc.on('stop', function() orc.log('stop-event') end)\n"
          "local n = 0\n"
          "local id\n"
          "id = orc.timer.every(10, function()\n"
          "  n += 1\n"
          "  if n == 3 then orc.timer.cancel(id); orc.log('three') end\n"
          "end)\n"
          "orc.timer.after(5, function() orc.log('once') end)\n"
          "orc.log('ext', orc.extension.id, orc.extension.version, orc.version)\n"
          "orc.log('sha', orc.sha256('abc'))\n"
          "orc.log('b64', orc.base64.encode('hello'), orc.base64.decode('aGVsbG8='))\n"
          "orc.log('json', orc.json.encode({a = {1, 2, 3}}), orc.json.decode('{\"b\":[1,true,null]}').b[2])\n"
          "local ok, e = pcall(orc.json.encode, {1, 2, nil, 4}); orc.log('holes', ok)\n"
          "ok, e = pcall(orc.json.encode, {1, x = 2}); orc.log('mixed', ok)\n"
          "orc.log('scalar', orc.json.decode('5'), (pcall(orc.json.decode, '1,2')))\n"
          "print('printed')\n",
          lines);
    EXPECT(waitFor([&] { return lines.has("three") && lines.has("once"); }));
    EXPECT(lines.has("hello 1 true") && lines.has("start-event") && lines.has("printed"));
    EXPECT(lines.has("ext com.test.basic 1.0.0 9.9.9"));
    EXPECT(lines.has("sha ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
    EXPECT(lines.has("b64 aGVsbG8= hello"));
    EXPECT(lines.has("json {\"a\":[1,2,3]} true"));
    EXPECT(lines.has("holes false") && lines.has("mixed false"));
    EXPECT(lines.has("scalar 5 false"));
    EXPECT(r.x->state() == RunState::Running);

    // Work handed in from another thread runs on the extension's.
    r.x->post([](lua_State* T) {
        lua_getglobal(T, "orc");
        lua_getfield(T, -1, "log");
        lua_remove(T, -2);
        lua_pushstring(T, "posted");
        return 1;
    });
    EXPECT(waitFor([&] { return lines.has("posted"); }));

    r.x->stop();
    EXPECT(lines.has("stop-event"));
    EXPECT(r.x->state() == RunState::Stopped);
    EXPECT(fs::exists(root + "/com.test.basic/data/log.txt"));
    if (g_fail) std::printf("%s", lines.all().c_str());
}

static void expectFailure(const std::string& root, const std::string& id, const std::string& main,
                          const std::string& why, Limits lim = Limits{}, const std::string& mustNotLog = "")
{
    Lines lines;
    Run r(root, id, main, lines, lim);
    const bool failed = waitFor([&] { return r.x->state() == RunState::Failed; }, 5000);
    EXPECT(failed);
    if (!failed || !contains(r.x->reason(), why)) {
        std::printf("  %s: reason \"%s\", wanted \"%s\"\n%s", id.c_str(), r.x->reason().c_str(), why.c_str(),
                    lines.all().c_str());
        ++g_fail;
    }
    if (!mustNotLog.empty()) EXPECT(!lines.has(mustNotLog));
    r.x->stop();
    EXPECT(r.x->state() == RunState::Failed);
}

static void testLimits(const std::string& root)
{
    expectFailure(root, "com.test.loop", "orc.timer.after(0, function() while true do end end)", "took longer than 50 ms");
    // A pcall in the script does not get it out of the limit.
    expectFailure(root, "com.test.catch",
                  "orc.timer.after(0, function()\n"
                  "  for i = 1, 1000 do pcall(function() while true do end end) end\n"
                  "  orc.log('escaped')\n"
                  "end)",
                  "took longer than", {}, "escaped");
    Limits small;
    small.memBytes = 4u << 20;
    small.callMs   = 5000;
    expectFailure(root, "com.test.memory",
                  "orc.timer.after(0, function()\n"
                  "  local t = {}\n"
                  "  while true do\n"
                  "    local ok = pcall(function() table.insert(t, string.rep('x', 4096)) end)\n"
                  "  end\n"
                  "end)",
                  "memory limit", small);
    expectFailure(root, "com.test.error", "orc.timer.after(0, function() error('boom') end)", "boom");
    expectFailure(root, "com.test.slowmain", "while true do end", "took longer than 500 ms");
    expectFailure(root, "com.test.event", "orc.on('bogus', function() end)", "no event");
    expectFailure(root, "com.test.syntax", "local = 1", "main.luau");
    expectFailure(root, "com.test.timers", "for i = 1, 300 do orc.timer.after(1000, function() end) end", "timers");
}

static void testSandbox(const std::string& root)
{
    Lines lines;
    Run r(root, "com.test.sandbox",
          "orc.log('libs', tostring(io), tostring(debug), tostring(loadstring), tostring(dofile))\n"
          "orc.log('os', tostring(os.execute), tostring(os.remove), type(os.clock))\n"
          "orc.log('strwrite', pcall(function() string.upper = nil end))\n"
          "orc.log('orcwrite', pcall(function() orc.log = nil end))\n"
          "orc.log('timerwrite', pcall(function() orc.timer.after = nil end))\n"
          "x = 5\n"
          "orc.log('global', x)\n"
          "local u = require('lib/util')\n"
          "local u2 = require('lib/util.luau')\n"
          "orc.log('require', u.answer, u == u2)\n"
          "orc.log('parent', pcall(require, '../outside'))\n"
          "orc.log('missing', pcall(require, 'lib/nothere'))\n"
          "orc.log('cycle', pcall(require, 'lib/a'))\n"
          "orc.log('after', 'cycle')\n",
          lines, {},
          { { "lib/util.luau", "return { answer = 42 }" },
            { "lib/a.luau", "return require('lib/b')" },
            { "lib/b.luau", "return require('lib/a')" } });
    EXPECT(waitFor([&] { return lines.has("after cycle") || r.x->state() == RunState::Failed; }));
    EXPECT(lines.has("libs nil nil nil nil"));
    EXPECT(lines.has("os nil nil function"));
    EXPECT(lines.has("strwrite false") && lines.has("orcwrite false") && lines.has("timerwrite false"));
    EXPECT(lines.has("global 5"));
    EXPECT(lines.has("require 42 true"));
    EXPECT(lines.has("parent false") && lines.has("missing false") && lines.has("cycle false"));
    if (g_fail) std::printf("%s", lines.all().c_str());
    r.x->stop();
}

static void testStore(const std::string& root)
{
    {
        Lines lines;
        Limits lim = relaxed();
        lim.storeBytes = 4096;
        Run r(root, "com.test.store",
              "orc.store.set('a', 1)\n"
              "orc.store.set('list', {1, 2, 3})\n"
              "orc.store.set('s', 'x\"y')\n"
              "orc.store.set('gone', true)\n"
              "orc.store.set('gone', nil)\n"
              "orc.log('big', pcall(orc.store.set, 'big', string.rep('x', 5000)))\n"
              "orc.log('fn', pcall(orc.store.set, 'fn', function() end))\n"
              "orc.log('store-written')\n",
              lines, lim);
        EXPECT(waitFor([&] { return lines.has("store-written"); }));
        EXPECT(lines.has("big false") && lines.has("fn false"));
        if (g_fail) std::printf("%s", lines.all().c_str());
        r.x->stop();
    }
    EXPECT(fs::exists(root + "/com.test.store/data/store.json"));
    {
        Lines lines;
        Run r(root, "com.test.store",
              "local l = orc.store.get('list')\n"
              "orc.log('back', orc.store.get('a'), #l, l[3], orc.store.get('s'), tostring(orc.store.get('gone')))\n",
              lines);
        EXPECT(waitFor([&] { return lines.has("back"); }));
        EXPECT(lines.has("back 1 3 3 x\"y nil"));
        if (g_fail) std::printf("%s", lines.all().c_str());
        r.x->stop();
    }
    // A broken store is kept aside and the extension starts empty.
    writeFile(root + "/com.test.store/data/store.json", "{broken");
    {
        Lines lines;
        Run r(root, "com.test.store", "orc.log('empty', tostring(orc.store.get('a')))", lines);
        EXPECT(waitFor([&] { return lines.has("empty"); }));
        EXPECT(lines.has("empty nil") && lines.has("store.bad.json"));
        r.x->stop();
    }
    EXPECT(fs::exists(root + "/com.test.store/data/store.bad.json"));
}

static void testHost(const std::string& base)
{
    const std::string root = base + "/extensions";
    writeFile(root + "/com.test.good/extension.json", manifestJson("com.test.good"));
    writeFile(root + "/com.test.good/main.luau", "orc.log('good running')");
    writeFile(root + "/wrong-name/extension.json", manifestJson("com.test.other"));
    writeFile(root + "/wrong-name/main.luau", "");
    writeFile(root + "/com.test.broken/extension.json", "{");
    fs::create_directories(root + "/com.test.empty");

    Lines lines;
    Host host(root, "2.0.0", {}, lines.fn());
    host.startAll();
    EXPECT(waitFor([&] { return lines.has("good running"); }));
    const auto list = host.list();
    EXPECT(list.size() == 4);
    int problems = 0, running = 0;
    for (const auto& e : list) {
        if (!e.problem.empty()) ++problems;
        if (e.state == RunState::Running) ++running;
        if (e.folder == "wrong-name") EXPECT(contains(e.problem, "com.test.other"));
        if (e.folder == "com.test.empty") EXPECT(contains(e.problem, "extension.json"));
    }
    EXPECT(problems == 3 && running == 1);
    EXPECT(host.find("com.test.good") != nullptr && host.find("com.test.other") == nullptr);
    host.stopAll();
    EXPECT(host.list().empty());
}

// ── stage 3: the network from Luau, consent, files, OSC, HMAC ─────────────────

// A server on 127.0.0.1: `answer(request)` is written back, then the line closes
// (HTTP), or every piece is echoed (answer == nullptr).
struct LocalServer {
    orc::sock::sock_t fd = orc::sock::kNone;
    int               port = 0;
    std::atomic<bool> stop{false};
    std::thread       th;
    explicit LocalServer(std::function<std::string(const std::string&)> answer)
    {
        orc::sock::startup();
        fd = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        sockaddr_in me{};
        me.sin_family = AF_INET;
        me.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        ::bind(fd, reinterpret_cast<sockaddr*>(&me), sizeof(me));
        ::listen(fd, 8);
        socklen_t len = sizeof(me);
        ::getsockname(fd, reinterpret_cast<sockaddr*>(&me), &len);
        port = ntohs(me.sin_port);
        orc::sock::setNonBlocking(fd);
        th = std::thread([this, answer] {
            while (!stop.load()) {
                std::vector<pollfd> fds{ pollfd{ fd, POLLIN, 0 } };
                if (orc::sock::pollAll(fds, 20) <= 0) continue;
                const orc::sock::sock_t c = ::accept(fd, nullptr, nullptr);
                if (c == orc::sock::kNone) continue;
                std::string in;
                char buf[4096];
                const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(3);
                while (std::chrono::steady_clock::now() < until && !stop.load()) {
                    std::vector<pollfd> cf{ pollfd{ c, POLLIN, 0 } };
                    if (orc::sock::pollAll(cf, 20) <= 0) continue;
                    const long n = orc::sock::recvSome(c, buf, sizeof(buf));
                    if (n <= 0) break;
                    in.append(buf, static_cast<std::size_t>(n));
                    if (!answer) {
                        orc::sock::sendSome(c, buf, static_cast<std::size_t>(n));
                        continue;
                    }
                    if (in.find("\r\n\r\n") != std::string::npos) {
                        const std::string out = answer(in);
                        orc::sock::sendSome(c, out.data(), out.size());
                        break;
                    }
                }
                orc::sock::closeSock(c);
            }
        });
    }
    ~LocalServer()
    {
        stop.store(true);
        th.join();
        orc::sock::closeSock(fd);
    }
};

static void testNetwork(const std::string& base)
{
    LocalServer http([](const std::string&) {
        return std::string("HTTP/1.1 200 OK\r\nX-Thing: yes\r\nContent-Length: 5\r\n\r\nlevel");
    });
    LocalServer echo(nullptr);
    const std::string hp = std::to_string(http.port), ep = std::to_string(echo.port);
    const std::string id = "com.test.net";
    const std::string root = base + "/extensions";
    const std::string perms = ",\"permissions\":{\"net\":[{\"host\":\"user:host\",\"ports\":[" + hp + "," + ep + "]}],\"files\":true}";
    writeFile(root + "/" + id + "/extension.json", manifestJson(id, perms));
    writeFile(root + "/" + id + "/main.luau", R"(
orc.settings.schema{ { type = "address", key = "host", label = "Device", default = "127.0.0.1" } }
local inMain = pcall(function() orc.http.request({ url = "http://127.0.0.1:)" + hp + R"(/" }, function() end) end)
orc.log("main net " .. tostring(inMain))
orc.timer.after(1, function()
  local ok, e = pcall(function() orc.http.request({ url = "http://127.0.0.1:)" + hp + R"(/" }, function() end) end)
  orc.log("early " .. tostring(ok) .. " " .. tostring(e))
end)
orc.on("start", function()
  orc.log("on start ran")
  orc.http.request({ url = "http://127.0.0.1:)" + hp + R"(/x", headers = { Accept = "text/plain" } }, function(res)
    orc.log("http " .. tostring(res.ok) .. " " .. res.status .. " " .. res.body .. " " .. tostring(res.headers["x-thing"]))
  end)
  local bad = pcall(function() orc.http.request({ url = "http://10.9.9.9:)" + hp + R"(/" }, function() end) end)
  orc.log("refused " .. tostring(not bad))
  orc.files.write("a/b.txt", "hello")
  orc.log("files " .. orc.files.read("a/b.txt") .. " " .. table.concat(orc.files.list(), ",") .. " " .. tostring(orc.files.read("none")))
  local escaped = pcall(function() orc.files.write("../store.json", "x") end)
  orc.log("escape " .. tostring(escaped))
  local p = orc.osc.encode("/1/volume1", "fis", 0.5, 3, "x")
  local m = orc.osc.decode(p)[1]
  orc.log("osc " .. m.address .. " " .. m.types .. " " .. m.args[1] .. " " .. m.args[2] .. " " .. m.args[3])
  orc.log("hmac " .. orc.hmac("Jefe", "what do ya want for nothing?"))
  local c
  c = orc.tcp.connect{ host = "127.0.0.1", port = )" + ep + R"(,
    onOpen = function() c:send("ping") end,
    onData = function(d) orc.log("tcp " .. d); c:close() end,
    onClose = function(why) orc.log("tcp closed " .. why) end }
end)
)");
    Lines lines;
    Limits lim = relaxed();
    Host host(root, "9.9.9", lim, lines.fn());
    host.startAll();
    Extension* x = host.find(id);
    EXPECT(x != nullptr);
    if (!x) return;
    EXPECT(x->needsConsent() && !x->allowed());
    EXPECT(waitFor([&] { return lines.has("waiting for the user"); }));
    EXPECT(lines.has("main net false"));
    EXPECT(waitFor([&] { return lines.has("early false"); }));
    EXPECT(lines.has("early false") && lines.has("waiting for the user to allow"));
    EXPECT(!lines.has("on start ran"));
    const auto words = x->permissionWords();
    EXPECT(words.size() == 2 && contains(words[0], "\xE2\x80\x9C" "Device" "\xE2\x80\x9D") && contains(words[1], "own folder"));

    std::string err;
    EXPECT(host.allow(id, err));
    EXPECT(waitFor([&] { return lines.has("on start ran"); }));
    EXPECT(waitFor([&] { return lines.has("http true 200 level yes"); }));
    EXPECT(lines.has("refused true"));
    EXPECT(lines.has("files hello a/b.txt nil"));
    EXPECT(lines.has("escape false"));
    EXPECT(lines.has("osc /1/volume1 fis 0.5 3 x"));
    EXPECT(lines.has("hmac 5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843"));
    EXPECT(waitFor([&] { return lines.has("tcp ping"); }));
    EXPECT(waitFor([&] { return lines.has("tcp closed"); }));
    if (!lines.has("tcp closed")) std::printf("%s", lines.all().c_str());

    // The yes is kept: the next start does not wait.
    host.stopAll();
    lines.v.clear();
    host.startAll();
    x = host.find(id);
    EXPECT(x && x->allowed());
    EXPECT(waitFor([&] { return lines.has("on start ran"); }));
    // More permissions: waits again.
    host.stopAll();
    lines.v.clear();
    writeFile(root + "/" + id + "/extension.json",
              manifestJson(id, ",\"permissions\":{\"net\":[{\"host\":\"user:host\",\"ports\":[" + hp + "," + ep + ",9]}],\"files\":true}"));
    host.startAll();
    x = host.find(id);
    EXPECT(x && !x->allowed());
    EXPECT(waitFor([&] { return lines.has("waiting for the user"); }));
    EXPECT(!lines.has("on start ran"));
    host.stopAll();
}

// Stage 3.8: the app part as the extension sees it (the socket is test_daw_bridge's).
static void testPeer(const std::string& base)
{
    const std::string id = "com.test.peer";
    const std::string root = base + "/extensions";
    writeFile(root + "/" + id + "/extension.json", manifestJson(id, ",\"permissions\":{\"peer\":true}"));
    writeFile(root + "/" + id + "/main.luau", R"(
orc.peer.on("connect", function(ver) orc.log("peer connect " .. ver .. " " .. tostring(orc.peer.connected())) end)
orc.peer.on("message", function(m) orc.log("peer says " .. m.ev .. " " .. m.v); orc.peer.send({ ev = "ack", v = m.v * 2 }) end)
orc.peer.on("disconnect", function() orc.log("peer gone " .. tostring(orc.peer.connected())) end)
orc.on("start", function() orc.log("peer ext up " .. tostring(orc.peer.send({ ev = "early" }))) end)
)");
    Lines lines;
    Host host(root, "9.9.9", relaxed(), lines.fn());
    host.startAll();
    Extension* x = host.find(id);
    EXPECT(x && !x->peerWanted());                 // not before the user's yes
    std::string err;
    EXPECT(host.allow(id, err));
    EXPECT(waitFor([&] { return lines.has("peer ext up false"); }));   // nobody connected yet
    EXPECT(x->peerWanted() && host.anyPeer());
    EXPECT(Host::peerRouter()->accepts(id) == false);   // Host::current() is not set here
    x->peerConnected(7, "0.3");
    EXPECT(waitFor([&] { return lines.has("peer connect 0.3 true"); }));
    x->peerLine(7, "{\"ev\":\"level\",\"v\":21}");
    x->peerLine(6, "{\"ev\":\"level\",\"v\":99}");   // an old connection: ignored
    x->peerLine(7, "not json");
    EXPECT(waitFor([&] { return lines.has("peer says level 21"); }));
    EXPECT(waitFor([&] { return lines.has("not JSON"); }));
    std::vector<std::string> out;
    EXPECT(waitFor([&] { auto v = x->peerTake(7); out.insert(out.end(), v.begin(), v.end()); return !out.empty(); }));
    EXPECT(out.size() == 1 && contains(out[0], "\"ack\"") && contains(out[0], "42"));
    EXPECT(x->peerTake(6).empty());
    EXPECT(!lines.has("peer says level 99"));
    x->peerDisconnected(6);                         // not the current one
    x->peerDisconnected(7);
    EXPECT(waitFor([&] { return lines.has("peer gone false"); }));
    host.stopAll();
}

// ⇨ STAGE 4 (plan section 15): what ORC brings along is installed from its package,
// runs privileged while its files are the package's, reaches Rea-Sixty's values and
// fills the OBS bank; the handover waits for it.
static void testBundled(const std::string& base)
{
    const std::string pkg = base + "/package", root = base + "/extensions";
    const std::string id = "ch.stoersender.obs";
    const std::string main = R"(
orc.on("start", function()
  orc.log("modes " .. tostring(orc.modes ~= nil) .. " bank " .. tostring(orc.bank ~= nil))
  orc.modes.set("obs_config", "127.0.0.1\t4455\t1")
  orc.log("read " .. orc.modes.get("obs_config"))
  local ok = pcall(orc.modes.set, "rme_secret", "x")
  orc.log(ok and "any key" or "only its keys")
  ok = pcall(orc.modes.set, "obs_key", "a\nb")
  orc.log(ok and "newline taken" or "no newline")
  orc.settings.set("host", "192.168.1.9")
  orc.bank.show({ { label = "Live", lamp = "bright" }, { label = "Break", lamp = "dim" } })
end)
orc.bank.on("press", function(k) orc.log("bank press " .. k) end)
orc.on("surfacesLost", function() orc.modes.set("obs_key", "pw-at-handover") end)
orc.on("modes", function() orc.log("modes again " .. orc.modes.get("obs_key")) end)
orc.settings.schema({ { type = "address", key = "host", label = "Host" } })
)";
    writeFile(pkg + "/" + id + "/extension.json", manifestJson(id, ",\"permissions\":{\"net\":[{\"host\":\"user:host\",\"ports\":[4455]}]}"));
    writeFile(pkg + "/" + id + "/main.luau", main);
    writeFile(pkg + "/ch.stoersender.hue/extension.json", manifestJson("ch.stoersender.hue"));
    writeFile(pkg + "/ch.stoersender.hue/main.luau", "orc.log('hue here')\n");
    writeFile(root + "/removed.json", "{\"ch.stoersender.hue\":true}");

    std::map<std::string, std::string> modes;
    std::mutex modesMu;
    setModesStore({
        [&](const std::string& k) { std::lock_guard<std::mutex> lk(modesMu); return modes[k]; },
        [&](const std::string& k, const std::string& v) { std::lock_guard<std::mutex> lk(modesMu); modes[k] = v; },
    });

    Lines lines;
    {
        Host host(root, "9.9.9", relaxed(), lines.fn());
        host.setBundled(pkg);
        host.startAll();
        EXPECT(fs::exists(root + "/" + id + "/main.luau"));
        EXPECT(!fs::exists(root + "/ch.stoersender.hue"));        // the user removed it (LP9)
        EXPECT(lines.has("installed from ORC's package"));
        Extension* x = host.find(id);
        EXPECT(x && x->privileged() && x->allowed());              // no "Allow" for it
        // ⛔ Wait for the last thing start does (the bank), not for a log line in the
        // middle of it: what follows that line may not be done yet (macos-arm64, 13.12.).
        EXPECT(waitFor([&] { auto bk = host.obsBank(); return bk && bk->keys()[0].present; }));
        EXPECT(lines.has("read 127.0.0.1"));
        EXPECT(lines.has("modes true bank true") && lines.has("only its keys") && lines.has("no newline"));
        {
            std::lock_guard<std::mutex> lk(modesMu);
            EXPECT(modes["obs_config"] == "127.0.0.1\t4455\t1" && modes.count("rme_secret") == 0);
        }
        // A privileged one may set an address (a value from REAPER).
        EXPECT(x && x->settingsView().values.count("host") && x->settingsView().values.at("host") == "\"192.168.1.9\"");
        auto bank = host.obsBank();
        EXPECT(waitFor([&] { bank = host.obsBank(); return bank && bank->keys()[0].present; }));
        if (bank) {
            const auto k = bank->keys();
            EXPECT(k[0].label == "Live" && k[0].lamp == 2 && k[1].lamp == 1 && !k[2].present);
            EXPECT(bank->press(1));
            EXPECT(!bank->press(2));                                // a dark key
            EXPECT(waitFor([&] { return lines.has("bank press 2"); }));
        }
        // The handover: the event, then the wait until it is worked through.
        host.postEventAll("surfacesLost");
        EXPECT(host.settlePrivileged(3000));
        {
            std::lock_guard<std::mutex> lk(modesMu);
            EXPECT(modes["obs_key"] == "pw-at-handover");
        }
        host.postEventAll("modes");
        EXPECT(waitFor([&] { return lines.has("modes again pw-at-handover"); }));
        host.stopAll();
    }
    // A changed file: an ordinary extension, without orc.modes.
    writeFile(root + "/" + id + "/main.luau", main + "-- changed\n");
    {
        Host host(root, "9.9.9", relaxed(), lines.fn());
        host.setBundled(pkg);
        host.startAll();
        Extension* x = host.find(id);
        EXPECT(x && !x->privileged() && !x->allowed());
        EXPECT(!host.obsBank());
        host.stopAll();
    }
    // A newer version in the package replaces it; its data stays.
    writeFile(root + "/" + id + "/data/settings.json", "{\"host\":\"10.0.0.2\"}");
    std::string newer = manifestJson(id, ",\"permissions\":{\"net\":[{\"host\":\"user:host\",\"ports\":[4455]}]}");
    newer.replace(newer.find("1.0.0"), 5, "1.1.0");
    writeFile(pkg + "/" + id + "/extension.json", newer);
    writeFile(root + "/" + id + "/stray.luau", "return 1\n");
    {
        Host host(root, "9.9.9", relaxed(), lines.fn());
        host.setBundled(pkg);
        host.startAll();
        Extension* x = host.find(id);
        EXPECT(lines.has("updated to 1.1.0"));
        EXPECT(x && x->privileged() && x->manifest().version == "1.1.0");
        EXPECT(!fs::exists(root + "/" + id + "/stray.luau"));
        EXPECT(fs::exists(root + "/" + id + "/data/settings.json"));
        host.stopAll();
    }
    setModesStore({});
}

int main()
{
    const std::string scratch = testscratch::makeDir("orc_ext_");
    if (scratch.empty()) { std::printf("FAIL no scratch folder\n"); return 1; }

    testManifest();
    testRunning(scratch + "/run");
    testLimits(scratch + "/limits");
    testSandbox(scratch + "/sandbox");
    testStore(scratch + "/store");
    testHost(scratch + "/host");
    testNetwork(scratch + "/net");
    testPeer(scratch + "/peer");
    testBundled(scratch + "/bundled");

    std::error_code ec;
    fs::remove_all(scratch, ec);
    if (g_fail) { std::printf("%d failure(s)\n", g_fail); return 1; }
    std::printf("ext_host: all passed\n");
    return 0;
}
