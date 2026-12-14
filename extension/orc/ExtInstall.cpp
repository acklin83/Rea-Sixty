#include "ExtInstall.h"

#include "ExtCompanion.h"

#include "ExtJson.h"
#include "ExtPackage.h"
#include "ExtPermit.h"
#include "OrcFiles.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <system_error>

namespace fs = std::filesystem;

namespace orc::ext {
namespace {

std::string readText(const fs::path& p)
{
    std::ifstream f(p, std::ios::binary);
    if (!f) return {};
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

// Written whole or not at all: a temporary file, then replaceFile (⛔ never
// std::rename to replace, Windows does not).
bool writeText(const fs::path& p, const std::string& text)
{
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    const std::string tmp = p.string() + ".tmp";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        f << text;
        if (!f) return false;
    }
    return orc_files::replaceFile(tmp, p.string());
}

std::map<std::string, std::string> readStore(const fs::path& p)
{
    std::map<std::string, std::string> out;
    std::string err;
    const std::string text = readText(p);
    if (!text.empty()) (void)parseStore(text, out, err);
    return out;
}

std::string scalar(const std::map<std::string, std::string>& m, const char* key)
{
    const auto it = m.find(key);
    std::string out;
    if (it != m.end()) (void)jsonScalarText(it->second, out);
    return out;
}

fs::path pendingDir(const std::string& root) { return fs::path(root) / ".pending"; }

// ⛔ S2: a part for a program ORC does not know is refused (ExtCompanion.h).
bool companionKnown(const Manifest& m, std::string& err)
{
    if (m.permissions.companionApp.empty() || !companionFolder(m.permissions.companionApp).empty()) return true;
    err = "it brings a part for " + m.permissions.companionApp + ", and ORC does not copy files into that program";
    return false;
}

// Every file of an extension folder (without data/ and dot files) with its hash.
std::map<std::string, std::string> hashFiles(const fs::path& dir)
{
    std::map<std::string, std::string> out;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        const fs::path rel = it->path().lexically_relative(dir);
        const std::string first = rel.begin() != rel.end() ? rel.begin()->string() : std::string();
        if (first == "data" || (!first.empty() && first[0] == '.')) {
            if (it->is_directory(ec)) it.disable_recursion_pending();
            continue;
        }
        if (it->is_regular_file(ec)) out[rel.generic_string()] = sha256Hex(readText(it->path()));
    }
    return out;
}

} // namespace

std::map<std::string, std::string> codeHashes(const std::string& dir) { return hashFiles(dir); }

namespace {

bool writeInstalled(const std::string& root, const std::map<std::string, Installed>& all)
{
    std::map<std::string, std::string> top;
    for (const auto& [id, in] : all) {
        std::map<std::string, std::string> files;
        for (const auto& [p, h] : in.files) files[p] = jsonQuote(h);
        std::string files_json = storeToJson(files);
        while (!files_json.empty() && files_json.back() == '\n') files_json.pop_back();
        std::map<std::string, std::string> one = { { "origin", jsonQuote(in.origin) },
                                                   { "version", jsonQuote(in.version) },
                                                   { "sha256", jsonQuote(in.sha256) },
                                                   { "files", files_json } };
        std::string one_json = storeToJson(one);
        while (!one_json.empty() && one_json.back() == '\n') one_json.pop_back();
        top[id] = one_json;
    }
    return writeText(fs::path(root) / "installed.json", storeToJson(top));
}

void dropConsent(const std::string& root, const std::string& id)
{
    auto consent = readStore(fs::path(root) / "consent.json");
    if (consent.erase(id)) (void)writeText(fs::path(root) / "consent.json", storeToJson(consent));
}

std::string stamp()
{
    return std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(
                              std::chrono::system_clock::now().time_since_epoch()).count());
}

// A folder out of the way, then gone. A rename first: if the delete fails half
// way (a file open on Windows), the extension's place is free all the same.
void discard(const std::string& root, const fs::path& dir)
{
    std::error_code ec;
    const fs::path trash = fs::path(root) / ".trash" / (dir.filename().string() + "-" + stamp());
    fs::create_directories(trash.parent_path(), ec);
    fs::rename(dir, trash, ec);
    fs::remove_all(ec ? dir : trash, ec);
}

bool applyInstall(const std::string& root, const std::string& id, const std::map<std::string, std::string>& job,
                  const std::string& orcVersion, std::vector<std::string>& log)
{
    std::error_code ec;
    const fs::path from = pendingDir(root) / id, dest = fs::path(root) / id;
    Manifest m;
    std::string err;
    if (!parseManifest(readText(from / "extension.json"), orcVersion, m, err) || m.id != id) {
        log.push_back(id + ": the package waiting to be installed does not read: " + err);
        return false;
    }
    // Its settings: the ones it has now, or the ones kept when it was removed.
    const fs::path kept = fs::path(root) / ".kept" / id / "data";
    if (fs::exists(dest / "data", ec)) fs::rename(dest / "data", from / "data", ec);
    else if (fs::exists(kept, ec)) fs::rename(kept, from / "data", ec);
    if (ec) { log.push_back(id + ": cannot carry its settings over: " + ec.message()); return false; }
    const fs::path old = fs::path(root) / ".trash" / (id + "-" + stamp());
    const bool had = fs::exists(dest, ec);
    if (had) {
        fs::create_directories(old.parent_path(), ec);
        fs::rename(dest, old, ec);
        if (ec) {
            log.push_back(id + ": cannot move the old version aside: " + ec.message());
            std::error_code back;
            if (fs::exists(from / "data", back)) fs::rename(from / "data", dest / "data", back);
            return false;
        }
    }
    fs::rename(from, dest, ec);
    if (ec) {
        log.push_back(id + ": cannot put the new version in place: " + ec.message());
        std::error_code back;
        if (had) fs::rename(old, dest, back);
        if (fs::exists(from / "data", back)) fs::rename(from / "data", dest / "data", back);
        return false;
    }
    if (had) fs::remove_all(old, ec);
    fs::remove_all(fs::path(root) / ".kept" / id, ec);

    auto all = readInstalled(root);
    Installed& in = all[id];
    in.origin  = scalar(job, "origin");
    in.version = m.version;
    in.sha256  = scalar(job, "sha256");
    in.files   = hashFiles(dest);
    if (!writeInstalled(root, all)) log.push_back(id + ": cannot write installed.json");
    // The click on "Install" was the consent to what the page showed (plan section 14).
    if (needsConsent(m.permissions) && !writeConsent(root, id, permissionsKey(m.permissions), err))
        log.push_back(id + ": " + err);
    // Installed again after the user had removed ORC's own copy: ORC may bring it again.
    auto removed = readStore(fs::path(root) / "removed.json");
    if (removed.erase(id)) (void)writeText(fs::path(root) / "removed.json", storeToJson(removed));
    log.push_back(id + ": " + (had ? "updated to " : "installed ") + m.version);
    return true;
}

bool applyRemove(const std::string& root, const std::string& id, const std::map<std::string, std::string>& job,
                 const std::vector<std::string>& bundledIds, std::vector<std::string>& log)
{
    std::error_code ec;
    const fs::path dest = fs::path(root) / id;
    if (scalar(job, "keep") == "1" && fs::exists(dest / "data", ec)) {
        const fs::path kept = fs::path(root) / ".kept" / id;
        fs::remove_all(kept, ec);
        fs::create_directories(kept, ec);
        fs::rename(dest / "data", kept / "data", ec);
        if (ec) { log.push_back(id + ": cannot keep its settings: " + ec.message()); return false; }
    }
    if (fs::exists(dest, ec)) discard(root, dest);
    auto all = readInstalled(root);
    if (all.erase(id)) (void)writeInstalled(root, all);
    dropConsent(root, id);
    if (std::find(bundledIds.begin(), bundledIds.end(), id) != bundledIds.end()) {
        auto removed = readStore(fs::path(root) / "removed.json");
        removed[id] = "true";
        (void)writeText(fs::path(root) / "removed.json", storeToJson(removed));
    }
    log.push_back(id + ": removed" + std::string(scalar(job, "keep") == "1" ? ", its settings kept" : ""));
    return true;
}

} // namespace

bool inspectPackage(const std::string& bytes, const std::string& root, const std::string& orcVersion,
                    PackageInfo& info, std::string& err)
{
    std::vector<PackFile> files;
    if (!checkPackage(bytes, orcVersion, info.manifest, files, err)) return false;
    if (!companionKnown(info.manifest, err)) return false;
    info.words = describePermissions(info.manifest.permissions, [](const std::string&) { return std::string(); });
    info.sha256 = sha256Hex(bytes);
    Manifest have;
    std::string ignore;
    info.installed.clear();
    if (parseManifest(readText(fs::path(root) / info.manifest.id / "extension.json"), "?", have, ignore))
        info.installed = have.version;
    return true;
}

bool stageInstall(const std::string& root, const std::string& bytes, const std::string& origin,
                  const std::string& orcVersion, std::string& id, std::string& err)
{
    Manifest m;
    std::vector<PackFile> files;
    if (!checkPackage(bytes, orcVersion, m, files, err)) return false;
    if (!companionKnown(m, err)) return false;
    id = m.id;
    std::error_code ec;
    const fs::path dir = pendingDir(root) / id;
    fs::remove_all(dir, ec);
    fs::create_directories(pendingDir(root), ec);
    if (!writeFolder(files, dir.string(), err)) return false;
    const std::map<std::string, std::string> job = { { "action", jsonQuote("install") },
                                                     { "origin", jsonQuote(origin) },
                                                     { "sha256", jsonQuote(sha256Hex(bytes)) } };
    if (!writeText(pendingDir(root) / (id + ".json"), storeToJson(job))) {
        fs::remove_all(dir, ec);
        err = "cannot write to " + pendingDir(root).string();
        return false;
    }
    return true;
}

bool stageRemove(const std::string& root, const std::string& id, bool keepSettings, std::string& err)
{
    if (!validId(id)) { err = "no extension " + id; return false; }
    std::error_code ec;
    fs::remove_all(pendingDir(root) / id, ec);
    const std::map<std::string, std::string> job = { { "action", jsonQuote("remove") },
                                                     { "keep", keepSettings ? "true" : "false" } };
    if (!writeText(pendingDir(root) / (id + ".json"), storeToJson(job))) {
        err = "cannot write to " + pendingDir(root).string();
        return false;
    }
    return true;
}

void unstage(const std::string& root, const std::string& id)
{
    std::error_code ec;
    fs::remove(pendingDir(root) / (id + ".json"), ec);
    fs::remove_all(pendingDir(root) / id, ec);
}

std::map<std::string, std::string> pending(const std::string& root)
{
    std::map<std::string, std::string> out;
    std::error_code ec;
    for (fs::directory_iterator it(pendingDir(root), ec), end; !ec && it != end; it.increment(ec)) {
        const fs::path p = it->path();
        if (p.extension() != ".json") continue;
        const std::string id = p.stem().string();
        if (!validId(id)) continue;
        out[id] = scalar(readStore(p), "action");
    }
    return out;
}

void setOpenPage(const std::string& root, const std::string& page)
{
    (void)writeText(pendingDir(root) / "open", page);
}

std::string applyPending(const std::string& root, const std::string& orcVersion,
                         const std::vector<std::string>& bundledIds, std::vector<std::string>& log)
{
    std::error_code ec;
    for (const auto& [id, action] : pending(root)) {
        const auto job = readStore(pendingDir(root) / (id + ".json"));
        if (action == "install") (void)applyInstall(root, id, job, orcVersion, log);
        else if (action == "remove") (void)applyRemove(root, id, job, bundledIds, log);
        unstage(root, id);
    }
    fs::remove_all(fs::path(root) / ".trash", ec);
    fs::remove(pendingDir(root) / kDroppedPackage, ec);
    const fs::path openFile = pendingDir(root) / "open";
    std::string page = readText(openFile);
    fs::remove(openFile, ec);
    while (!page.empty() && (page.back() == '\n' || page.back() == '\r')) page.pop_back();
    return page;
}

std::map<std::string, Installed> readInstalled(const std::string& root)
{
    std::map<std::string, Installed> out;
    for (const auto& [id, text] : readStore(fs::path(root) / "installed.json")) {
        std::map<std::string, std::string> one, files;
        std::string err;
        if (!parseStore(text, one, err)) continue;
        Installed in;
        in.origin  = scalar(one, "origin");
        in.version = scalar(one, "version");
        in.sha256  = scalar(one, "sha256");
        if (const auto f = one.find("files"); f != one.end() && parseStore(f->second, files, err))
            for (const auto& [p, h] : files) (void)jsonScalarText(h, in.files[p]);
        out[id] = std::move(in);
    }
    return out;
}

void forgetInstalled(const std::string& root, const std::string& id)
{
    auto all = readInstalled(root);
    if (all.erase(id)) (void)writeInstalled(root, all);
}

bool writeConsent(const std::string& root, const std::string& id, const std::string& key, std::string& err)
{
    auto consent = readStore(fs::path(root) / "consent.json");
    consent[id] = jsonQuote(key);
    if (!writeText(fs::path(root) / "consent.json", storeToJson(consent))) {
        err = "cannot write consent.json";
        return false;
    }
    return true;
}

} // namespace orc::ext
