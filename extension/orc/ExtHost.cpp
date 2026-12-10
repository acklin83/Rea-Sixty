#include "ExtHost.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <system_error>

namespace fs = std::filesystem;

namespace orc::ext {

Host::Host(std::string root, std::string orcVersion, Limits limits, Extension::LogFn log)
    : root_(std::move(root)), orcVersion_(std::move(orcVersion)), limits_(limits), log_(std::move(log))
{
}

Host::~Host() { stopAll(); }

void Host::stopAll()
{
    for (auto& e : running_) e->stop();
    running_.clear();
    problems_.clear();
}

void Host::startAll()
{
    stopAll();
    std::error_code ec;
    fs::create_directories(root_, ec);

    std::vector<std::string> folders;
    for (fs::directory_iterator it(root_, ec), end; !ec && it != end; it.increment(ec))
        if (it->is_directory(ec)) folders.push_back(it->path().filename().string());
    std::sort(folders.begin(), folders.end());

    for (const auto& name : folders) {
        Entry entry;
        entry.folder = name;
        const std::string dir = root_ + "/" + name;
        std::string text;
        {
            std::ifstream f(dir + "/extension.json", std::ios::binary);
            if (!f) {
                entry.problem = "no extension.json";
                problems_.push_back(entry);
                continue;
            }
            std::ostringstream ss;
            ss << f.rdbuf();
            text = ss.str();
        }
        Manifest m;
        std::string err;
        if (!parseManifest(text, orcVersion_, m, err)) {
            entry.problem = err;
            problems_.push_back(entry);
            continue;
        }
        entry.id = m.id;
        entry.version = m.version;
        // ⛔ The folder carries the id: two copies of one extension cannot both run,
        // and its data folder is never shared with another.
        if (m.id != name) {
            entry.problem = "the folder is named \"" + name + "\", the extension's id is \"" + m.id + "\"";
            problems_.push_back(entry);
            continue;
        }
        auto x = std::make_unique<Extension>(std::move(m), dir, dir + "/data", orcVersion_, limits_, log_);
        x->start();
        running_.push_back(std::move(x));
    }
}

std::vector<Entry> Host::list() const
{
    std::vector<Entry> out = problems_;
    for (const auto& x : running_) {
        Entry e;
        e.folder  = x->manifest().id;
        e.id      = x->manifest().id;
        e.version = x->manifest().version;
        e.state   = x->state();
        e.reason  = x->reason();
        out.push_back(std::move(e));
    }
    std::sort(out.begin(), out.end(), [](const Entry& a, const Entry& b) { return a.folder < b.folder; });
    return out;
}

Extension* Host::find(const std::string& id) const
{
    for (const auto& x : running_)
        if (x->manifest().id == id) return x.get();
    return nullptr;
}

} // namespace orc::ext
