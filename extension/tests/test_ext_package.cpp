// ORC extensions, stage 5 M2 (plan .local-docs/orc-extensions-plan.md, section 16):
// the .orcext package. What a good one gives, and every way a bad one is refused.

#include "ExtPackage.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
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

static const char* kManifest = R"({"id":"org.example.pkg","name":"Package test","version":"1.2.3","api":1,
"minOrc":"1.8.3","author":"Test","license":"MIT","main":"main.luau","surfaces":["uf8"]})";

static std::vector<PackFile> good()
{
    return { { "extension.json", kManifest }, { "main.luau", "local x = require(\"lib/util\")\n" },
             { "lib/util.luau", std::string(5000, 'a') + "\nreturn {}\n" }, { "empty.txt", "" } };
}

// The n-th central directory record of `zip` (from 0), as an offset.
static std::size_t central(const std::string& zip, int n)
{
    std::size_t at = 0;
    for (int i = 0; i <= n; ++i) {
        at = zip.find(std::string("PK\x01\x02", 4), i == 0 ? 0 : at + 4);
        if (at == std::string::npos) return 0;
    }
    return at;
}

static void put32(std::string& s, std::size_t at, unsigned v)
{
    for (int i = 0; i < 4; ++i) s[at + i] = static_cast<char>((v >> (8 * i)) & 0xff);
}

static std::string refusal(const std::string& zip, PackLimits lim = {})
{
    std::vector<PackFile> out;
    std::string err;
    if (readPackage(zip, out, err, lim)) return "(read)";
    return err;
}

static void testRoundTrip()
{
    const std::string zip = writePackage(good());
    std::vector<PackFile> out;
    std::string err;
    EXPECT(readPackage(zip, out, err));
    EXPECT(out.size() == 4);
    EXPECT(out.size() == 4 && out[0].path == "empty.txt" && out[0].data.empty());
    EXPECT(out.size() == 4 && out[2].path == "lib/util.luau" && out[2].data.size() == 5011);
    // Deflated where it pays: 5000 a's take a few bytes.
    EXPECT(zip.size() < 1500);
    // The same files in another order give the same bytes, so the same hash.
    std::vector<PackFile> other = good();
    std::swap(other[0], other[3]);
    EXPECT(writePackage(other) == zip);
    EXPECT(sha256Hex(zip) == sha256Hex(writePackage(other)) && sha256Hex(zip).size() == 64);
    EXPECT(sha256Hex("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");

    Manifest m;
    EXPECT(checkPackage(zip, "?", m, out, err) && m.id == "org.example.pkg" && m.version == "1.2.3");
    EXPECT(!checkPackage(zip, "1.0.0", m, out, err) && contains(err, "ORC"));   // minOrc 1.8.3
}

static void testRefusedPaths()
{
    for (const char* bad : { "../evil.luau", "/abs.luau", "a/../b.luau", "a//b.luau", "C:evil.luau",
                             "a\\b.luau", ".hidden", "lib/.secret", "data/store.json", "data", "sp ace.luau",
                             "\xc3\xa4.luau" }) {
        std::vector<PackFile> f = good();
        f.push_back({ bad, "x" });
        const std::string why = refusal(writePackage(f));
        EXPECT(why != "(read)");
        if (why == "(read)") std::printf("  read: %s\n", bad);
    }
    // The same name in two cases: one file on Mac and Windows.
    std::vector<PackFile> f = good();
    f.push_back({ "Main.luau", "x" });
    EXPECT(contains(refusal(writePackage(f)), "twice"));
    // What the Finder adds is skipped, not refused.
    f = good();
    f.push_back({ "__MACOSX/._main.luau", "junk" });
    f.push_back({ "lib/.DS_Store", "junk" });
    std::vector<PackFile> out;
    std::string err;
    EXPECT(readPackage(writePackage(f), out, err) && out.size() == 4);
}

static void testLimits()
{
    PackLimits lim;
    lim.files = 3;
    EXPECT(contains(refusal(writePackage(good()), lim), "more than 3 files"));
    lim = {};
    lim.fileBytes = 1000;
    EXPECT(contains(refusal(writePackage(good()), lim), "larger"));
    lim = {};
    lim.totalBytes = 5000;
    EXPECT(contains(refusal(writePackage(good()), lim), "more bytes"));
}

static void testBrokenZips()
{
    const std::string zip = writePackage(good());
    EXPECT(contains(refusal(""), "not a zip"));
    EXPECT(contains(refusal("hello, this is no zip at all, really not"), "not a zip"));
    EXPECT(refusal(zip.substr(0, zip.size() - 5)) != "(read)");
    EXPECT(refusal(zip.substr(10)) != "(read)");

    // Central record: +8 flags, +10 method, +16 crc, +38 external attributes.
    const std::size_t c = central(zip, 1);   // extension.json, after empty.txt
    EXPECT(c != 0);
    std::string z = zip;
    z[c + 8] = 1;
    EXPECT(contains(refusal(z), "encrypted"));
    z = zip;
    z[c + 10] = 12;   // bzip2
    EXPECT(contains(refusal(z), "compression"));
    z = zip;
    put32(z, c + 16, 0x12345678);
    EXPECT(contains(refusal(z), "checksum"));
    z = zip;
    put32(z, c + 38, 0120777u << 16);   // a link
    EXPECT(contains(refusal(z), "link"));
    z = zip;
    put32(z, c + 20, 0xffffffffu);   // zip64 marker in the compressed size
    EXPECT(contains(refusal(z), "zip64"));
    z = zip;
    put32(z, c + 42, static_cast<unsigned>(zip.size()));   // local header past the end
    EXPECT(contains(refusal(z), "broken"));
    // A size the deflated data does not have.
    const std::size_t u = central(zip, 2);   // lib/util.luau, deflated
    z = zip;
    put32(z, u + 24, 6000);
    EXPECT(refusal(z) != "(read)");
}

static void testManifestInPackage()
{
    std::vector<PackFile> f = good();
    f.erase(f.begin());   // extension.json
    Manifest m;
    std::vector<PackFile> out;
    std::string err;
    EXPECT(!checkPackage(writePackage(f), "?", m, out, err) && contains(err, "extension.json"));
    f = good();
    f.erase(f.begin() + 1);   // main.luau
    EXPECT(!checkPackage(writePackage(f), "?", m, out, err) && contains(err, "main.luau"));
    f = good();
    f[0].data = "{\"id\":\"x\"}";
    EXPECT(!checkPackage(writePackage(f), "?", m, out, err));
    // In a folder below: not at the top.
    f = good();
    for (PackFile& p : f) p.path = "org.example.pkg/" + p.path;
    EXPECT(!checkPackage(writePackage(f), "?", m, out, err) && contains(err, "top"));
}

static void testWriteFolder(const fs::path& scratch)
{
    std::error_code ec;
    fs::remove_all(scratch, ec);
    const std::string dir = (scratch / "org.example.pkg").string();
    std::vector<PackFile> out;
    std::string err;
    EXPECT(readPackage(writePackage(good()), out, err));
    EXPECT(writeFolder(out, dir, err));
    std::ifstream f(fs::path(dir) / "lib" / "util.luau", std::ios::binary);
    std::ostringstream ss;
    ss << f.rdbuf();
    EXPECT(ss.str().size() == 5011);
    EXPECT(fs::exists(fs::path(dir) / "empty.txt", ec));
    EXPECT(!writeFolder(out, dir, err) && contains(err, "already"));
    fs::remove_all(scratch, ec);
}

int main(int argc, char** argv)
{
    testRoundTrip();
    testRefusedPaths();
    testLimits();
    testBrokenZips();
    testManifestInPackage();
    testWriteFolder(fs::path(argc > 1 ? argv[1] : "ext_package_scratch"));
    if (g_fail) { std::printf("%d failed\n", g_fail); return 1; }
    std::printf("ext_package ok\n");
    return 0;
}
