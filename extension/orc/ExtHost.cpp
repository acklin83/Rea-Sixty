#include "ExtHost.h"

#include "ExtJson.h"
#include "ExtPermit.h"
#include "OrcFiles.h"

#include <algorithm>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <system_error>

namespace fs = std::filesystem;

namespace orc::ext {
namespace {

std::map<std::string, std::string> readConsent(const std::string& root)
{
    std::map<std::string, std::string> out;
    std::ifstream f(root + "/consent.json", std::ios::binary);
    if (!f) return out;
    std::ostringstream ss;
    ss << f.rdbuf();
    std::map<std::string, std::string> raw;
    std::string err;
    if (!parseStore(ss.str(), raw, err)) return out;
    for (const auto& [id, json] : raw) {
        std::string key;
        if (jsonScalarText(json, key)) out[id] = key;
    }
    return out;
}

} // namespace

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

    std::map<std::string, std::string> consent = readConsent(root_);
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
        const std::string key = permissionsKey(m.permissions);
        auto x = std::make_unique<Extension>(std::move(m), dir, dir + "/data", orcVersion_, limits_, log_);
        if (x->needsConsent() && consent[name] == key) x->allow();
        x->start();
        running_.push_back(std::move(x));
    }
    // All load side by side; then each is waited for. The main chunk has its own
    // limit (Limits::loadMs), the rest is reading and compiling.
    for (auto& x : running_) {
        if (!x->waitLoaded(limits_.loadMs + 5000) && log_)
            log_(x->manifest().id, "did not finish loading in time: no face, no actions");
    }
}

std::vector<Extension*> Host::extensions() const
{
    std::vector<Extension*> out;
    for (const auto& x : running_) out.push_back(x.get());
    return out;
}

std::vector<std::shared_ptr<Uf8Link>> Host::uf8Faces() const
{
    std::vector<std::shared_ptr<Uf8Link>> out;
    for (const auto& x : running_) {
        if (!x->waitLoaded(0)) continue;
        if (auto f = x->uf8()) out.push_back(std::move(f));
    }
    return out;
}

std::vector<std::shared_ptr<Uf1Link>> Host::uf1Faces() const
{
    std::vector<std::shared_ptr<Uf1Link>> out;
    for (const auto& x : running_) {
        if (!x->waitLoaded(0)) continue;
        if (auto f = x->uf1()) out.push_back(std::move(f));
    }
    return out;
}

std::vector<std::shared_ptr<Uc1Link>> Host::uc1Faces() const
{
    std::vector<std::shared_ptr<Uc1Link>> out;
    for (const auto& x : running_) {
        if (!x->waitLoaded(0)) continue;
        if (auto f = x->uc1()) out.push_back(std::move(f));
    }
    return out;
}

void Host::postEventAll(const std::string& event)
{
    for (const auto& x : running_) x->postEvent(event);
}

namespace {
std::atomic<Host*> g_current{nullptr};
}
bool Host::allow(const std::string& id, std::string& err)
{
    Extension* x = find(id);
    if (!x) { err = "no extension " + id; return false; }
    std::map<std::string, std::string> consent = readConsent(root_);
    consent[id] = permissionsKey(x->manifest().permissions);
    std::map<std::string, std::string> json;
    for (const auto& [k, v] : consent) json[k] = jsonQuote(v);
    const std::string path = root_ + "/consent.json", tmp = path + ".tmp";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        f << storeToJson(json);
        if (!f) { err = "cannot write consent.json"; return false; }
    }
    if (!orc_files::replaceFile(tmp, path)) { err = "cannot write consent.json"; return false; }
    x->allow();
    return true;
}

bool Host::anyPeer() const
{
    for (const auto& x : running_)
        if (x->peerWanted()) return true;
    return false;
}

namespace {
// ⛔ On the socket's thread. Host::current() is set before the surfaces start and
// cleared before stopAll, like for the surfaces.
struct HostPeers final : orc::daw::PeerRouter {
    static Extension* ext(const std::string& id)
    {
        Host* h = Host::current();
        return h ? h->find(id) : nullptr;
    }
    bool accepts(const std::string& id) override
    {
        Extension* x = ext(id);
        return x && x->peerWanted();
    }
    void connected(const std::string& id, std::uint64_t conn, const std::string& ver) override
    {
        if (Extension* x = ext(id)) x->peerConnected(conn, ver);
    }
    void line(const std::string& id, std::uint64_t conn, const std::string& text) override
    {
        if (Extension* x = ext(id)) x->peerLine(conn, text);
    }
    void disconnected(const std::string& id, std::uint64_t conn) override
    {
        if (Extension* x = ext(id)) x->peerDisconnected(conn);
    }
    std::vector<std::string> takeOutgoing(const std::string& id, std::uint64_t conn) override
    {
        Extension* x = ext(id);
        return x ? x->peerTake(conn) : std::vector<std::string>{};
    }
};
} // namespace

orc::daw::PeerRouter* Host::peerRouter()
{
    static HostPeers p;
    return &p;
}

Host* Host::current()          { return g_current.load(); }
void  Host::setCurrent(Host* h) { g_current.store(h); }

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
