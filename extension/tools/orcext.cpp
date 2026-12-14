// orcext: an ORC extension's package, for its author and for the index's check
// (plan .local-docs/orc-extensions-plan.md, section 16, M2).
//
//   orcext pack <extension folder> <out.orcext>
//       Packs the folder as ORC installs it: every file except data/ and dot files.
//       Checks the manifest first. Prints id, version and the sha256 for the index.
//   orcext check <file.orcext> [--json]
//       Reads the package as ORC does and prints what it is and may do.
//       --json: one object (id, name, version, api, minOrc, licence, surfaces,
//       sha256, permissions, permissionsKey, files) for scripts.
//
// Exit code 0 when the package is good, 1 when it is not, 2 on a usage error.

#include "ExtManifest.h"
#include "ExtPackage.h"
#include "ExtPermit.h"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <system_error>
#include <vector>

namespace fs = std::filesystem;
using namespace orc::ext;

static std::string readFile(const fs::path& p, bool& ok)
{
    std::ifstream f(p, std::ios::binary);
    ok = static_cast<bool>(f);
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

static std::string q(const std::string& s)
{
    std::string out = "\"";
    for (char c : s) {
        if (c == '"' || c == '\\') { out += '\\'; out += c; }
        else if (static_cast<unsigned char>(c) < 0x20) {
            static const char* hex = "0123456789abcdef";
            out += "\\u00";
            out += hex[(static_cast<unsigned char>(c) >> 4) & 15];
            out += hex[c & 15];
        } else out += c;
    }
    return out + "\"";
}

static std::string list(const std::vector<std::string>& v)
{
    std::string out = "[";
    for (std::size_t i = 0; i < v.size(); ++i) out += (i ? "," : "") + q(v[i]);
    return out + "]";
}

static int pack(const std::string& dir, const std::string& outPath)
{
    std::vector<PackFile> files;
    std::error_code ec;
    const fs::path base(dir);
    if (!fs::is_directory(base, ec)) { std::fprintf(stderr, "not a folder: %s\n", dir.c_str()); return 1; }
    for (fs::recursive_directory_iterator it(base, ec), end; !ec && it != end; it.increment(ec)) {
        const fs::path rel = it->path().lexically_relative(base);
        const std::string first = rel.begin() != rel.end() ? rel.begin()->string() : std::string();
        const std::string leaf = rel.filename().string();
        if (first == "data" || (!first.empty() && first[0] == '.') || (!leaf.empty() && leaf[0] == '.')) {
            if (it->is_directory(ec)) it.disable_recursion_pending();
            continue;
        }
        if (!it->is_regular_file(ec)) continue;
        bool ok = false;
        PackFile f{ rel.generic_string(), readFile(it->path(), ok) };
        if (!ok) { std::fprintf(stderr, "cannot read %s\n", f.path.c_str()); return 1; }
        files.push_back(std::move(f));
    }
    const std::string zip = writePackage(files);
    Manifest m;
    std::vector<PackFile> back;
    std::string err;
    if (!checkPackage(zip, "?", m, back, err)) { std::fprintf(stderr, "not a good package: %s\n", err.c_str()); return 1; }
    if (m.id != base.filename().string() && !base.filename().empty())
        std::fprintf(stderr, "note: the folder is called %s, the id is %s (ORC installs it as %s)\n",
                     base.filename().string().c_str(), m.id.c_str(), m.id.c_str());
    std::ofstream o(outPath, std::ios::binary);
    o.write(zip.data(), static_cast<std::streamsize>(zip.size()));
    o.close();
    if (!o) { std::fprintf(stderr, "cannot write %s\n", outPath.c_str()); return 1; }
    std::printf("%s %s\n%zu files, %zu bytes\nsha256 %s\n", m.id.c_str(), m.version.c_str(), back.size(), zip.size(),
                sha256Hex(zip).c_str());
    return 0;
}

static int check(const std::string& path, bool json)
{
    bool ok = false;
    const std::string zip = readFile(path, ok);
    if (!ok) { std::fprintf(stderr, "cannot read %s\n", path.c_str()); return 1; }
    Manifest m;
    std::vector<PackFile> files;
    std::string err;
    if (!checkPackage(zip, "?", m, files, err)) {
        if (json) std::printf("{\"ok\":false,\"error\":%s}\n", q(err).c_str());
        else std::fprintf(stderr, "not a good package: %s\n", err.c_str());
        return 1;
    }
    const std::vector<std::string> words = describePermissions(m.permissions, [](const std::string&) { return std::string(); });
    std::vector<std::string> names;
    for (const PackFile& f : files) names.push_back(f.path);
    if (json) {
        std::printf("{\"ok\":true,\"id\":%s,\"name\":%s,\"version\":%s,\"api\":%d,\"minOrc\":%s,\"licence\":%s,"
                    "\"author\":%s,\"repo\":%s,\"surfaces\":%s,\"sha256\":%s,\"permissions\":%s,"
                    "\"permissionsKey\":%s,\"files\":%s}\n",
                    q(m.id).c_str(), q(m.name).c_str(), q(m.version).c_str(), m.api, q(m.minOrc).c_str(),
                    q(m.license).c_str(), q(m.author).c_str(), q(m.repo).c_str(), list(m.surfaces).c_str(),
                    q(sha256Hex(zip)).c_str(), list(words).c_str(), q(permissionsKey(m.permissions)).c_str(),
                    list(names).c_str());
        return 0;
    }
    std::printf("%s %s (%s)\nby %s, %s, needs ORC %s\nsha256 %s\n", m.id.c_str(), m.version.c_str(), m.name.c_str(),
                m.author.c_str(), m.license.c_str(), m.minOrc.c_str(), sha256Hex(zip).c_str());
    std::printf("May:\n");
    if (words.empty()) std::printf("  nothing beyond its own surfaces and settings\n");
    for (const std::string& w : words) std::printf("  %s\n", w.c_str());
    std::printf("%zu files:\n", files.size());
    for (const PackFile& f : files) std::printf("  %s (%zu bytes)\n", f.path.c_str(), f.data.size());
    return 0;
}

int main(int argc, char** argv)
{
    const std::string cmd = argc > 1 ? argv[1] : "";
    if (cmd == "pack" && argc == 4) return pack(argv[2], argv[3]);
    if (cmd == "check" && (argc == 3 || (argc == 4 && std::string(argv[3]) == "--json")))
        return check(argv[2], argc == 4);
    std::fprintf(stderr, "usage: orcext pack <extension folder> <out.orcext>\n"
                         "       orcext check <file.orcext> [--json]\n");
    return 2;
}
