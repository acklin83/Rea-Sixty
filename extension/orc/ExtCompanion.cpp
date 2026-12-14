#include "ExtCompanion.h"

#include "ExtManifest.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <system_error>

namespace fs = std::filesystem;

namespace orc::ext {
namespace {

std::mutex                g_mx;
std::vector<CompanionApp> g_apps;   // ⛔ empty (S2)

std::string expand(const std::string& folder)
{
    const auto env = [](const char* n) { const char* v = std::getenv(n); return std::string(v ? v : ""); };
    if (folder.compare(0, 2, "~/") == 0) { const std::string h = env("HOME"); return h.empty() ? "" : h + folder.substr(1); }
    if (folder.compare(0, 9, "%APPDATA%") == 0) { const std::string a = env("APPDATA"); return a.empty() ? "" : a + folder.substr(9); }
    return folder;
}

std::string readText(const fs::path& p)
{
    std::ifstream f(p, std::ios::binary);
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

} // namespace

const std::vector<CompanionApp>& companionApps()
{
    std::lock_guard<std::mutex> lk(g_mx);
    return g_apps;
}

void setCompanionAppsForTests(std::vector<CompanionApp> apps)
{
    std::lock_guard<std::mutex> lk(g_mx);
    g_apps = std::move(apps);
}

std::string companionFolder(const std::string& app)
{
    std::lock_guard<std::mutex> lk(g_mx);
    for (const CompanionApp& a : g_apps)
        if (a.name == app) return expand(a.folder);
    return {};
}

bool copyCompanion(const std::string& root, const std::string& id, bool overwrite,
                   std::vector<std::string>& copied, std::string& err)
{
    copied.clear();
    Manifest m;
    if (!parseManifest(readText(fs::path(root) / id / "extension.json"), "?", m, err)) return false;
    const Permissions& p = m.permissions;
    if (p.companionApp.empty()) { err = id + " has no part for another program"; return false; }
    const std::string dir = companionFolder(p.companionApp);
    if (dir.empty()) { err = "ORC does not copy files into " + p.companionApp; return false; }
    std::error_code ec;
    // The program's own folder must be there: ORC does not make it (F3).
    if (!fs::is_directory(dir, ec)) { err = "There is no folder " + dir + ". Is " + p.companionApp + " installed?"; return false; }
    for (const std::string& f : p.companionFiles) {
        const fs::path to = fs::path(dir) / fs::path(f).filename();
        if (fs::exists(to, ec) && !overwrite) { err = "There is already a " + to.string(); return false; }
    }
    for (const std::string& f : p.companionFiles) {
        const fs::path to = fs::path(dir) / fs::path(f).filename();
        fs::copy_file(fs::path(root) / id / f, to, fs::copy_options::overwrite_existing, ec);
        if (ec) {
            err = "Cannot write " + to.string() + ": " + ec.message();
            removeCompanion(copied);
            copied.clear();
            return false;
        }
        copied.push_back(to.string());
    }
    return true;
}

void removeCompanion(const std::vector<std::string>& copied)
{
    std::error_code ec;
    for (const std::string& f : copied) fs::remove(f, ec);
}

} // namespace orc::ext
