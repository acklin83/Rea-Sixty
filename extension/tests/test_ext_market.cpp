// ORC extensions, stage 5 M3/M4/M9 (plan .local-docs/orc-extensions-plan.md, section 16):
// the indexes of the sources and installing from them, against a server on
// 127.0.0.1 that stands in for GitHub (Market::setUrlMap). Nothing leaves the machine.

#include "TestNetServer.h"   // ⛔ first (winsock2)

#include "ExtIndex.h"
#include "ExtInstall.h"
#include "ExtMarket.h"
#include "ExtPackage.h"
#include "ExtPermit.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <map>
#include <mutex>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

namespace fs = std::filesystem;
using namespace orc::ext;

static int g_fail = 0;
#define EXPECT(cond) do { if (!(cond)) { \
    std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); ++g_fail; } } while (0)

static bool contains(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

static bool waitFor(const std::function<bool()>& f, int ms = 10000)
{
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    while (std::chrono::steady_clock::now() < end) {
        if (f()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return f();
}

// GitHub in miniature: path -> body.
struct FakeGitHub {
    testnet::Server srv;
    std::mutex mu;
    std::map<std::string, std::string> files;
    std::atomic<int> requests{ 0 };

    void start()
    {
        srv.start([this](testnet::sock_t c, testnet::Server&) {
            const std::string head = testnet::readUntil(c, [](const std::string& b) { return b.find("\r\n\r\n") != std::string::npos; });
            const std::size_t a = head.find(' '), b = head.find(' ', a + 1);
            const std::string path = a == std::string::npos || b == std::string::npos ? "" : head.substr(a + 1, b - a - 1);
            ++requests;
            std::string body;
            bool found = false;
            {
                std::lock_guard<std::mutex> lk(mu);
                const auto it = files.find(path);
                if (it != files.end()) { body = it->second; found = true; }
            }
            testnet::writeAll(c, std::string(found ? "HTTP/1.1 200 OK" : "HTTP/1.1 404 Not Found")
                                     + "\r\nContent-Length: " + std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n" + body);
        });
    }
    void put(const std::string& path, const std::string& body)
    {
        std::lock_guard<std::mutex> lk(mu);
        files[path] = body;
    }
    std::string map(const std::string& url) const
    {
        const std::string base = "http://127.0.0.1:" + std::to_string(srv.port);
        for (const auto& [from, to] : { std::pair<std::string, std::string>{ "https://raw.githubusercontent.com/", "/raw/" },
                                        { "https://github.com/", "/gh/" } })
            if (url.compare(0, from.size(), from) == 0) return base + to + url.substr(from.size());
        return "http://127.0.0.1:1/unmapped";
    }
};

static std::string package(const std::string& id, const std::string& version, const std::string& net)
{
    const std::string manifest = "{\"id\":\"" + id + "\",\"name\":\"N\",\"version\":\"" + version
        + "\",\"api\":1,\"minOrc\":\"1.0.0\",\"license\":\"MIT\",\"main\":\"main.luau\""
        + (net.empty() ? "" : ",\"permissions\":{\"net\":[" + net + "]}") + "}";
    return writePackage({ { "extension.json", manifest }, { "main.luau", "print('" + version + "')\n" } });
}

static std::string keyOf(const std::string& net)
{
    Manifest m;
    std::string err;
    parseManifest("{\"id\":\"a.b.c\",\"name\":\"N\",\"version\":\"1.0.0\",\"api\":1,\"minOrc\":\"1.0.0\",\"main\":\"m.luau\""
                      + (net.empty() ? std::string() : ",\"permissions\":{\"net\":[" + net + "]}") + "}",
                  "?", m, err);
    return permissionsKey(m.permissions);
}

static std::string versionJson(const std::string& v, const std::string& url, const std::string& bytes,
                               const std::string& key, const std::string& minOrc = "1.0.0")
{
    return "{\"version\":\"" + v + "\",\"url\":\"" + url + "\",\"sha256\":\"" + sha256Hex(bytes) + "\",\"minOrc\":\"" + minOrc
           + "\",\"api\":1,\"permissions\":[],\"permissionsKey\":\"" + key + "\",\"changes\":\"\"}";
}

static std::string entryJson(const std::string& id, const std::string& repo, const std::string& versions)
{
    return "{\"id\":\"" + id + "\",\"name\":\"" + id + "\",\"author\":\"T\",\"description\":\"d\",\"repo\":\"" + repo
           + "\",\"licence\":\"MIT\",\"surfaces\":[\"uf8\"],\"versions\":[" + versions + "]}";
}

static void testIndexRules()
{
    const Source own = stoersenderSource(), other{ "github.com/o/r", "o/r", "https://github.com/o/r", false };
    IndexEntry e;
    e.id = "org.example.x";
    e.repo = "https://github.com/someone/x";
    EXPECT(packageUrlAllowed(e, own, "https://github.com/someone/x/releases/download/v1/x.orcext"));
    EXPECT(!packageUrlAllowed(e, own, "https://github.com/someone/y/releases/download/v1/x.orcext"));
    EXPECT(!packageUrlAllowed(e, own, "https://github.com/someone/x/releases/download/../../y/x.orcext"));
    EXPECT(!packageUrlAllowed(e, own, "https://github.com/acklin83/orc-extensions/releases/download/a/x.orcext"));
    e.id = "ch.stoersender.hue";
    EXPECT(packageUrlAllowed(e, own, "https://github.com/acklin83/orc-extensions/releases/download/a/x.orcext"));
    EXPECT(!packageUrlAllowed(e, other, "https://github.com/acklin83/orc-extensions/releases/download/a/x.orcext"));

    Source s;
    std::string err;
    EXPECT(sourceFor("https://github.com/someone/index/", s, err) && s.key == "github.com/someone/index" && !s.reviewed);
    EXPECT(sourceFor("https://github.com/someone/index.git", s, err) && s.repo == "https://github.com/someone/index");
    EXPECT(!sourceFor("https://gitlab.com/someone/index", s, err));
    EXPECT(!sourceFor("https://github.com/someone", s, err));
    EXPECT(!sourceFor("https://github.com/a/b/c", s, err));
    EXPECT(!sourceFor("https://github.com/acklin83/orc-extensions", s, err));
    EXPECT(sourceFileUrl(stoersenderSource(), "extensions.json")
           == "https://raw.githubusercontent.com/acklin83/orc-extensions/HEAD/extensions.json");

    IndexEntry v;
    v.versions = { { "1.0.0", "", "", "1.0.0", "", "", 1, {} }, { "1.1.0", "", "", "2.5.0", "", "", 1, {} },
                   { "1.2.0", "", "", "1.0.0", "", "", 2, {} } };
    EXPECT(bestVersion(v, "2.0.0") && bestVersion(v, "2.0.0")->version == "1.0.0");   // 1.1.0 needs 2.5, 1.2.0 api 2
    EXPECT(bestVersion(v, "3.0.0")->version == "1.1.0");
}

static void testMarket(const fs::path& root)
{
    FakeGitHub gh;
    gh.start();
    const std::string lan = R"({"host":"lan","ports":[80]})";
    const std::string good = package("org.example.thing", "1.2.0", lan);
    const std::string liar = package("org.example.liar", "1.0.0", R"({"host":"lan","ports":[443]})");
    const std::string swapped = package("org.example.swapped", "1.0.0", "");
    const std::string own = package("ch.stoersender.clock", "1.0.0", "");
    gh.put("/gh/someone/thing/releases/download/v1.2.0/thing.orcext", good);
    gh.put("/gh/someone/liar/releases/download/v1/liar.orcext", liar);
    gh.put("/gh/someone/swapped/releases/download/v1/s.orcext", package("org.example.swapped", "1.0.0", "") + " ");
    gh.put("/gh/acklin83/orc-extensions/releases/download/clock-1.0.0/clock.orcext", own);
    const std::string index = std::string("{\"version\":1,\"extensions\":[")
        + entryJson("org.example.thing", "https://github.com/someone/thing",
                    versionJson("1.0.0", "https://github.com/someone/thing/releases/download/v1.0.0/thing.orcext", "x", keyOf(lan)) + ","
                    + versionJson("1.2.0", "https://github.com/someone/thing/releases/download/v1.2.0/thing.orcext", good, keyOf(lan)) + ","
                    + versionJson("1.3.0", "https://github.com/someone/thing/releases/download/v1.3.0/thing.orcext", "y", keyOf(lan), "9.0.0"))
        // The index shows port 443... no: the entry says port 80, the package asks for 443.
        + "," + entryJson("org.example.liar", "https://github.com/someone/liar",
                          versionJson("1.0.0", "https://github.com/someone/liar/releases/download/v1/liar.orcext", liar, keyOf(lan)))
        + "," + entryJson("org.example.swapped", "https://github.com/someone/swapped",
                          versionJson("1.0.0", "https://github.com/someone/swapped/releases/download/v1/s.orcext", swapped, keyOf("")))
        + "," + entryJson("ch.stoersender.clock", "https://github.com/acklin83/Rea-Sixty",
                          versionJson("1.0.0", "https://github.com/acklin83/orc-extensions/releases/download/clock-1.0.0/clock.orcext", own, keyOf("")))
        + "," + entryJson("org.example.elsewhere", "https://github.com/someone/elsewhere",
                          versionJson("1.0.0", "https://example.com/x.orcext", own, keyOf("")))
        + "]}";
    gh.put("/raw/acklin83/orc-extensions/HEAD/extensions.json", index);
    gh.put("/raw/acklin83/orc-extensions/HEAD/removed.json", R"({"version":1,"removed":[{"id":"org.example.gone","reason":"Broke the UF8."}]})");

    std::atomic<int> staged{ 0 };
    {
        Market m(root.string(), "2.0.0", [&] { ++staged; });
        m.setUrlMap([&](const std::string& u) { return gh.map(u); });
        EXPECT(m.sources().size() == 1 && m.sources()[0].source.reviewed && m.sources()[0].entries.empty());
        EXPECT(m.checkedAt().empty());
        m.refresh();
        EXPECT(waitFor([&] { return !m.checking(); }));
        auto st = m.sources()[0];
        EXPECT(st.error.empty());
        EXPECT(st.entries.size() == 4);
        EXPECT(st.skipped.size() == 1 && contains(st.skipped[0], "org.example.elsewhere"));
        EXPECT(st.removed.count("org.example.gone") && st.removed["org.example.gone"] == "Broke the UF8.");
        EXPECT(!m.checkedAt().empty());

        // The newest this ORC runs: 1.2.0 (1.3.0 needs ORC 9).
        std::string err;
        EXPECT(m.install({ { "stoersender", "org.example.thing" } }, err));
        EXPECT(waitFor([&] { return !m.job().running; }));
        EXPECT(m.job().error.empty() && staged.load() == 1);
        EXPECT(pending(root.string())["org.example.thing"] == "install");
        std::vector<std::string> log;
        EXPECT(applyPending(root.string(), "2.0.0", {}, log) == "ext:org.example.thing");
        const auto in = readInstalled(root.string());
        EXPECT(in.count("org.example.thing") && in.at("org.example.thing").origin == "stoersender"
               && in.at("org.example.thing").version == "1.2.0" && in.at("org.example.thing").sha256 == sha256Hex(good));

        // A package that asks for more than the index showed, and one that is not the listed file.
        EXPECT(m.install({ { "stoersender", "org.example.liar" } }, err));
        EXPECT(waitFor([&] { return !m.job().running; }));
        EXPECT(contains(m.job().error, "other permissions") && staged.load() == 1);
        EXPECT(m.install({ { "stoersender", "org.example.swapped" } }, err));
        EXPECT(waitFor([&] { return !m.job().running; }));
        EXPECT(contains(m.job().error, "not the file the index lists"));
        EXPECT(pending(root.string()).empty());
        // Two at once, one restart; a missing one stops both.
        gh.put("/raw/acklin83/orc-extensions/HEAD/extensions.json", index);
        EXPECT(m.install({ { "stoersender", "ch.stoersender.clock" }, { "stoersender", "org.example.thing" } }, err));
        EXPECT(waitFor([&] { return !m.job().running; }));
        EXPECT(m.job().error.empty() && staged.load() == 2 && pending(root.string()).size() == 2);
        EXPECT(applyPending(root.string(), "2.0.0", {}, log) == "extensions");
        EXPECT(!m.install({ { "stoersender", "org.example.nobody" } }, err) && contains(err, "not listed"));
        EXPECT(!m.install({ { "github.com/x/y", "org.example.thing" } }, err));

        // A source the user adds, and one that does not answer.
        EXPECT(!m.addSource("https://example.com/index", err));
        gh.put("/raw/friend/index/HEAD/extensions.json", std::string("{\"version\":1,\"extensions\":[")
               + entryJson("org.friend.lamp", "https://github.com/friend/lamp",
                           versionJson("1.0.0", "https://github.com/friend/lamp/releases/download/v1/l.orcext", "z", keyOf("")))
               + "]}");
        EXPECT(m.addSource("https://github.com/friend/index", err));
        EXPECT(!m.addSource("https://github.com/friend/index", err));
        EXPECT(m.addSource("https://github.com/nobody/here", err));
        EXPECT(waitFor([&] {
            if (m.checking()) return false;
            const auto all = m.sources();
            return all.size() == 3 && all[1].entries.size() == 1 && !all[2].error.empty();
        }));
        EXPECT(!m.sources()[1].source.reviewed);
        EXPECT(contains(m.sources()[2].error, "404"));
        EXPECT(readSources(root.string()).size() == 2);
        m.removeSource("github.com/nobody/here");
        m.removeSource("stoersender");   // never
        EXPECT(m.sources().size() == 2 && readSources(root.string()).size() == 1);

        // GitHub away: the last good answer stays.
        gh.put("/raw/acklin83/orc-extensions/HEAD/extensions.json", "not json");
        m.refresh();
        EXPECT(waitFor([&] { return !m.checking(); }));
        EXPECT(m.sources()[0].entries.size() == 4 && !m.sources()[0].error.empty());
        gh.put("/raw/acklin83/orc-extensions/HEAD/extensions.json", index);

        // ⇨ M9: a check on its own, soon after it is switched on.
        const int before = gh.requests.load();
        m.setAutoCheck(true, 50);
        EXPECT(waitFor([&] { return gh.requests.load() >= before + 4 && !m.checking(); }));
        m.setAutoCheck(false);
        EXPECT(!m.autoCheck());
    }
    // The next start: the cache, without the network, and the switch remembered.
    {
        Market m(root.string(), "2.0.0");
        m.setUrlMap([](const std::string&) { return std::string("http://127.0.0.1:1/"); });
        EXPECT(m.sources().size() == 2 && m.sources()[0].entries.size() == 4 && m.sources()[1].entries.size() == 1);
        EXPECT(!m.checkedAt().empty() && !m.autoCheck());
    }
}

int main(int argc, char** argv)
{
    const fs::path root = fs::absolute(argc > 1 ? argv[1] : "ext_market_scratch");
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root, ec);
    testIndexRules();
    testMarket(root);
    fs::remove_all(root, ec);
    if (g_fail) { std::printf("%d failed\n", g_fail); return 1; }
    std::printf("ext_market ok\n");
    return 0;
}
