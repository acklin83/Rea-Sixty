// ORC extensions, stage 5 M4 (plan .local-docs/orc-extensions-plan.md, section 16;
// Frank 14.12.2026, S4: with a restart): put aside, carried out at the next start.
// Install, update with the settings kept, remove with and without them, ORC's own
// ones, a broken package, and the host skipping ORC's dot folders.

#include "ExtHost.h"
#include "ExtCompanion.h"
#include "ExtInstall.h"
#include "ExtPackage.h"
#include "ExtPermit.h"
#include "ExtProfile.h"
#include "Sha256.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>
#include <string>
#include <system_error>
#include <vector>

namespace fs = std::filesystem;
using namespace orc::ext;

static int g_fail = 0;
#define EXPECT(cond) do { if (!(cond)) { \
    std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); ++g_fail; } } while (0)

static bool contains(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

static std::string readText(const fs::path& p)
{
    std::ifstream f(p, std::ios::binary);
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

static void writeText(const fs::path& p, const std::string& t)
{
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    std::ofstream(p, std::ios::binary) << t;
}

static std::string package(const std::string& id, const std::string& version, bool net,
                           const std::string& extra = "lib.luau")
{
    const std::string manifest = "{\"id\":\"" + id + "\",\"name\":\"Test\",\"version\":\"" + version
        + "\",\"api\":1,\"minOrc\":\"1.8.3\",\"author\":\"T\",\"license\":\"MIT\",\"main\":\"main.luau\""
        + (net ? ",\"permissions\":{\"net\":[{\"host\":\"lan\",\"ports\":[80]}]}" : "") + "}";
    return writePackage({ { "extension.json", manifest }, { "main.luau", "print('v" + version + "')\n" },
                          { extra, "return {}\n" } });
}

static std::vector<std::string> g_log;
static std::string apply(const fs::path& root, std::vector<std::string> bundled = {})
{
    g_log.clear();
    return applyPending(root.string(), "?", bundled, g_log);
}

static void testInstallUpdateRemove(const fs::path& root)
{
    const std::string id = "org.example.inst";
    std::string got, err;
    PackageInfo info;
    EXPECT(inspectPackage(package(id, "1.0.0", true), root.string(), "?", info, err));
    EXPECT(info.manifest.id == id && info.installed.empty() && info.words.size() == 1 && info.sha256.size() == 64);

    // Install: put aside, nothing in place until the next start.
    const std::string p1 = package(id, "1.0.0", true);
    EXPECT(stageInstall(root.string(), p1, "file", "?", got, err) && got == id);
    EXPECT(pending(root.string()).count(id) && pending(root.string())[id] == "install");
    EXPECT(!fs::exists(root / id));
    setOpenPage(root.string(), "ext:" + id);
    EXPECT(apply(root) == "ext:" + id);
    EXPECT(fs::exists(root / id / "main.luau") && fs::exists(root / id / "lib.luau"));
    EXPECT(pending(root.string()).empty() && !fs::exists(root / ".pending" / id));
    auto in = readInstalled(root.string());
    EXPECT(in.count(id) && in[id].origin == "file" && in[id].version == "1.0.0" && in[id].sha256 == sha256Hex(p1));
    EXPECT(in[id].files.size() == 3 && in[id].files["main.luau"] == sha256Hex("print('v1.0.0')\n"));
    EXPECT(contains(readText(root / "consent.json"), id));   // the click was the consent
    EXPECT(apply(root).empty());                               // the page once

    // Update: the code changes, its settings stay, a file the new version lacks goes.
    writeText(root / id / "data" / "settings.json", "{\"x\":\"1\"}");
    EXPECT(inspectPackage(package(id, "1.1.0", true, "other.luau"), root.string(), "?", info, err)
           && info.installed == "1.0.0");
    EXPECT(stageInstall(root.string(), package(id, "1.1.0", true, "other.luau"), "file", "?", got, err));
    apply(root);
    EXPECT(contains(readText(root / id / "main.luau"), "v1.1.0"));
    EXPECT(!fs::exists(root / id / "lib.luau") && fs::exists(root / id / "other.luau"));
    EXPECT(readText(root / id / "data" / "settings.json") == "{\"x\":\"1\"}");
    EXPECT(readInstalled(root.string())[id].version == "1.1.0");
    EXPECT(!fs::exists(root / ".trash"));

    // Remove, settings kept: they come back with the next install.
    EXPECT(stageRemove(root.string(), id, true, err));
    EXPECT(pending(root.string())[id] == "remove");
    apply(root);
    EXPECT(!fs::exists(root / id));
    EXPECT(readText(root / ".kept" / id / "data" / "settings.json") == "{\"x\":\"1\"}");
    EXPECT(!readInstalled(root.string()).count(id) && !contains(readText(root / "consent.json"), id));
    EXPECT(stageInstall(root.string(), package(id, "1.1.0", true), "file", "?", got, err));
    apply(root);
    EXPECT(readText(root / id / "data" / "settings.json") == "{\"x\":\"1\"}");
    EXPECT(!fs::exists(root / ".kept" / id));

    // Remove without them.
    EXPECT(stageRemove(root.string(), id, false, err));
    apply(root);
    EXPECT(!fs::exists(root / id) && !fs::exists(root / ".kept" / id));

    // Changed one's mind before the restart.
    EXPECT(stageInstall(root.string(), package(id, "2.0.0", false), "file", "?", got, err));
    unstage(root.string(), id);
    apply(root);
    EXPECT(!fs::exists(root / id));
}

static void testBundledAndBroken(const fs::path& root)
{
    const std::string id = "ch.stoersender.obs";
    std::string got, err;
    EXPECT(stageInstall(root.string(), package(id, "9.0.0", false), "file", "?", got, err));
    apply(root, { id });
    EXPECT(fs::exists(root / id / "main.luau"));
    // Removing ORC's own: removed.json, so ORC does not bring it back (LP9).
    EXPECT(stageRemove(root.string(), id, false, err));
    apply(root, { id });
    EXPECT(contains(readText(root / "removed.json"), id));
    // Installed again by hand: ORC may bring it again.
    EXPECT(stageInstall(root.string(), package(id, "9.0.0", false), "file", "?", got, err));
    apply(root, { id });
    EXPECT(!contains(readText(root / "removed.json"), id));

    // A package put aside whose manifest no longer reads: the installed one stays.
    const std::string other = "org.example.keep";
    EXPECT(stageInstall(root.string(), package(other, "1.0.0", false), "file", "?", got, err));
    apply(root);
    EXPECT(stageInstall(root.string(), package(other, "1.0.1", false), "file", "?", got, err));
    writeText(root / ".pending" / other / "extension.json", "{\"id\":\"org.example.someone\"}");
    apply(root);
    EXPECT(contains(readText(root / other / "main.luau"), "v1.0.0"));
    EXPECT(!g_log.empty() && contains(g_log[0], "does not read"));
    EXPECT(pending(root.string()).empty());

    // Not a package: refused before anything is written.
    EXPECT(!stageInstall(root.string(), "PK no zip", "file", "?", got, err));
    EXPECT(!stageRemove(root.string(), "../evil", true, err));
}

static void testHostSkipsDotFolders(const fs::path& root)
{
    std::error_code ec;
    fs::create_directories(root / ".pending" / "x", ec);
    fs::create_directories(root / ".kept" / "y" / "data", ec);
    Host host(root.string(), "?");
    host.startAll();
    bool problem = false;
    for (const Entry& e : host.list()) problem = problem || !e.problem.empty();
    EXPECT(!problem);
    EXPECT(host.find("org.example.keep") != nullptr);
    host.stopAll();
}

// ⇨ M5: ORC's own (kBundledIds) updated from Störsender's index keep their rights;
// from a file, from elsewhere, or changed after the install they do not.
static void testRightsAfterAnUpdate(const fs::path& root)
{
    const std::string id = "ch.stoersender.dynamount";
    const std::string pkg = package(id, "7.0.0", false);
    std::string got, err;
    const auto run = [&](std::set<std::string> trusted) {
        Host host(root.string(), "?");
        host.setTrusted(std::move(trusted));
        host.startAll();
        Extension* x = host.find(id);
        const bool p = x && x->privileged();
        host.stopAll();
        return p;
    };
    const std::string mark = id + " 7.0.0 " + sha256Hex(pkg);
    EXPECT(stageInstall(root.string(), pkg, "stoersender", "?", got, err));
    apply(root);
    EXPECT(run({ mark }));
    EXPECT(!run({}));                                     // not in the index (any more)
    EXPECT(!run({ id + " 7.0.0 " + std::string(64, '0') }));
    writeText(root / id / "lib.luau", "return { changed = true }\n");
    EXPECT(!run({ mark }));                                // a file changed since
    EXPECT(stageInstall(root.string(), pkg, "file", "?", got, err));
    apply(root);
    EXPECT(!run({ mark }));                                // from a file
    EXPECT(stageInstall(root.string(), pkg, "github.com/someone/index", "?", got, err));
    apply(root);
    EXPECT(!run({ mark }));                                // from another source
    // Not one of ORC's own: never, whatever the index says.
    const std::string other = package("org.example.other", "1.0.0", false);
    EXPECT(stageInstall(root.string(), other, "stoersender", "?", got, err));
    apply(root);
    Host host(root.string(), "?");
    host.setTrusted({ "org.example.other 1.0.0 " + sha256Hex(other) });
    host.startAll();
    EXPECT(host.find("org.example.other") && !host.find("org.example.other")->privileged());
    host.stopAll();
}

// ⇨ M6: the app part. Refused while ORC does not know the program (S2: the list
// starts empty); with a program on the list, copied on request and removed again.
static void testCompanion(const fs::path& root)
{
    const std::string id = "org.example.withpart";
    const std::string manifest = "{\"id\":\"" + id + "\",\"name\":\"Part\",\"version\":\"1.0.0\",\"api\":1,"
        "\"minOrc\":\"1.0.0\",\"main\":\"main.luau\",\"permissions\":{\"peer\":true,"
        "\"companion\":{\"app\":\"Test App\",\"files\":[\"part/hello.py\"]}}}";
    const std::string pkg = writePackage({ { "extension.json", manifest }, { "main.luau", "print(1)\n" },
                                           { "part/hello.py", "print('hello')\n" } });
    PackageInfo info;
    std::string err, got;
    EXPECT(!inspectPackage(pkg, root.string(), "?", info, err) && contains(err, "part for Test App, and ORC does not copy files"));
    EXPECT(!stageInstall(root.string(), pkg, "file", "?", got, err));
    // Its file must be in the package.
    Manifest m;
    std::vector<PackFile> files;
    EXPECT(!checkPackage(writePackage({ { "extension.json", manifest }, { "main.luau", "x" } }), "?", m, files, err)
           && contains(err, "part/hello.py"));

    const fs::path app = root / "TestApp" / "Scripts";
    setCompanionAppsForTests({ { "Test App", app.string() } });
    EXPECT(inspectPackage(pkg, root.string(), "?", info, err));
    EXPECT(!info.words.empty() && contains(info.words.back(), "Comes with a part for Test App"));
    EXPECT(needsConsent(info.manifest.permissions));
    EXPECT(stageInstall(root.string(), pkg, "file", "?", got, err));
    apply(root);
    std::vector<std::string> copied;
    EXPECT(!copyCompanion(root.string(), id, false, copied, err) && contains(err, "Is Test App installed?"));
    std::error_code ec;
    fs::create_directories(app, ec);
    EXPECT(copyCompanion(root.string(), id, false, copied, err) && copied.size() == 1);
    EXPECT(readText(app / "hello.py") == "print('hello')\n");
    EXPECT(!copyCompanion(root.string(), id, false, copied, err) && contains(err, "already"));
    EXPECT(copyCompanion(root.string(), id, true, copied, err));
    removeCompanion(copied);
    EXPECT(!fs::exists(app / "hello.py"));
    setCompanionAppsForTests({});

    // A key without a companion is what it always was (consent.json keeps them).
    Permissions none;
    EXPECT(permissionsKey(none) == reasixty::sha256Base64("net:files:0;peer:0;"));
}

// ⇨ M10: a profile carries the list and the settings, without addresses and secrets.
static void testProfile(const fs::path& base)
{
    const fs::path a = base / "profile-a", b = base / "profile-b";
    const std::string id = "org.example.prof";
    const std::string manifest = "{\"id\":\"" + id + "\",\"name\":\"Prof\",\"version\":\"1.4.0\",\"api\":1,"
                                 "\"minOrc\":\"1.0.0\",\"main\":\"main.luau\"}";
    const std::string main =
        "orc.settings.schema({\n"
        "  { type = 'text', key = 'label', label = 'Label' },\n"
        "  { type = 'address', key = 'ip', label = 'IP' },\n"
        "  { type = 'secret', key = 'key', label = 'Key' },\n"
        "  { type = 'list', key = 'rows', label = 'Rows', rows = 2, fields = {\n"
        "      { type = 'text', key = 'name', label = 'Name' }, { type = 'address', key = 'ip', label = 'IP' } } },\n"
        "})\n";
    for (const fs::path& r : { a, b }) {
        writeText(r / id / "extension.json", manifest);
        writeText(r / id / "main.luau", main);
    }
    writeText(a / id / "data" / "settings.json",
              R"({"label":"Studio A","ip":"10.0.0.5","key":"s3cret","rows.1.name":"Kick","rows.1.ip":"10.0.0.6","gone":"x"})");
    std::vector<orc::profile::File> files;
    {
        Host host(a.string(), "?");
        host.startAll();
        files = exportExtensions(&host, a.string());
        host.stopAll();
    }
    std::string list, settings;
    for (const auto& f : files) {
        if (f.name == "extensions.json") list = f.data;
        if (f.name == "extensions/" + id + "/settings.json") settings = f.data;
    }
    EXPECT(contains(list, "\"id\":\"" + id + "\",\"version\":\"1.4.0\""));
    EXPECT(contains(settings, "Studio A") && contains(settings, "Kick"));
    EXPECT(!contains(settings, "10.0.0") && !contains(settings, "s3cret") && !contains(settings, "gone"));

    // Here: its own address and key stay, the label comes from the profile.
    writeText(b / id / "data" / "settings.json", R"({"label":"Studio B","ip":"192.168.1.9","key":"mine"})");
    files.push_back({ "extensions.json", "[{\"id\":\"" + id + "\",\"version\":\"1.4.0\",\"origin\":\"stoersender\"},"
                                         "{\"id\":\"org.example.missing\",\"version\":\"2.0.0\",\"origin\":\"file\"}]" });
    files.push_back({ "extensions/org.example.missing/settings.json", R"({"label":"Later"})" });
    const std::string line = importExtensions(files, b.string());
    const std::string mine = readText(b / id / "data" / "settings.json");
    EXPECT(contains(mine, "Studio A") && contains(mine, "192.168.1.9") && contains(mine, "mine") && contains(mine, "Kick"));
    EXPECT(contains(line, "not installed here"));
    // Not installed: its settings wait for the install, and it is listed.
    EXPECT(contains(readText(b / ".kept" / "org.example.missing" / "data" / "settings.json"), "Later"));
    auto w = profileWanted(b.string());
    EXPECT(w.size() == 1 && w[0].id == "org.example.missing" && w[0].origin == "file");
    dropProfileWanted(b.string());
    EXPECT(profileWanted(b.string()).empty());
}

int main(int argc, char** argv)
{
    const fs::path root = fs::absolute(argc > 1 ? argv[1] : "ext_install_scratch");
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root, ec);
    testInstallUpdateRemove(root);
    testBundledAndBroken(root);
    testHostSkipsDotFolders(root);
    testRightsAfterAnUpdate(root);
    testCompanion(root);
    testProfile(root);
    fs::remove_all(root, ec);
    if (g_fail) { std::printf("%d failed\n", g_fail); return 1; }
    std::printf("ext_install ok\n");
    return 0;
}
