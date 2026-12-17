#include "ExtHost.h"

#include "ExtInstall.h"

#include "ExtJson.h"
#include "ExtPermit.h"
#include "OrcFiles.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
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

std::string readText(const std::string& path)
{
    std::ifstream f(path, std::ios::binary);
    if (!f) return {};
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

// The files of an extension folder, relative, '/'-separated, without data/ (what
// it writes itself) and without dot files (.DS_Store).
std::vector<std::string> codeFiles(const std::string& dir)
{
    std::vector<std::string> out;
    std::error_code ec;
    const fs::path base(dir);
    for (fs::recursive_directory_iterator it(base, ec), end; !ec && it != end; it.increment(ec)) {
        const fs::path rel = it->path().lexically_relative(base);
        const std::string first = rel.begin() != rel.end() ? rel.begin()->string() : std::string();
        if (first == "data" || (!first.empty() && first[0] == '.')) {
            if (it->is_directory(ec)) it.disable_recursion_pending();
            continue;
        }
        if (it->is_regular_file(ec)) out.push_back(rel.generic_string());
    }
    std::sort(out.begin(), out.end());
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

void Host::installBundled_()
{
    if (bundled_.empty()) return;
    std::error_code ec;
    std::map<std::string, std::string> removed;
    {
        std::string err;
        const std::string text = readText(root_ + "/removed.json");
        if (!text.empty()) (void)parseStore(text, removed, err);
    }
    for (fs::directory_iterator it(bundled_, ec), end; !ec && it != end; it.increment(ec)) {
        if (!it->is_directory(ec)) continue;
        const std::string id = it->path().filename().string();
        if (removed.count(id)) continue;   // the user took it away (LP9)
        Manifest ship, have;
        std::string err;
        if (!parseManifest(readText(it->path().string() + "/extension.json"), orcVersion_, ship, err) || ship.id != id)
            continue;
        const std::string dest = root_ + "/" + id;
        const bool there = fs::exists(dest + "/extension.json", ec);
        if (there && parseManifest(readText(dest + "/extension.json"), orcVersion_, have, err)
            && compareVersions(ship.version, have.version) <= 0)
            continue;   // as new or newer already
        // Missing, unreadable or older: the package's code, the data stays.
        for (const std::string& f : codeFiles(dest)) fs::remove(fs::path(dest) / f, ec);
        fs::create_directories(dest, ec);
        for (const std::string& f : codeFiles(it->path().string())) {
            const fs::path to = fs::path(dest) / f;
            fs::create_directories(to.parent_path(), ec);
            fs::copy_file(it->path() / f, to, fs::copy_options::overwrite_existing, ec);
        }
        forgetInstalled(root_, id);   // ORC's own copy now, not what installed.json says
        if (log_) log_(id, there ? "updated to " + ship.version + " from ORC's package" : "installed from ORC's package");
    }
}

bool Host::matchesBundled_(const std::string& id) const
{
    bool known = false;
    for (const char* k : kBundledIds) known = known || id == k;
    if (!known) return false;
    // ⇨ M5: from Störsender's index, as installed.
    {
        const auto all = readInstalled(root_);
        const auto in = all.find(id);
        if (in != all.end() && in->second.origin == "stoersender"
            && trusted_.count(id + " " + in->second.version + " " + in->second.sha256)
            && !in->second.files.empty() && codeHashes(root_ + "/" + id) == in->second.files)
            return true;
    }
    if (bundled_.empty()) return false;
    // ⛔ Every file as ORC ships it, and no file more: a changed or added one runs
    // as an ordinary extension. Compared byte for byte (the plan said SHA-256; the
    // package is on this disk, so the bytes themselves are the cheaper proof).
    const std::string ship = bundled_ + "/" + id, have = root_ + "/" + id;
    const std::vector<std::string> a = codeFiles(ship), b = codeFiles(have);
    if (a.empty() || a != b) return false;
    for (const std::string& f : a)
        if (readText(ship + "/" + f) != readText(have + "/" + f)) return false;
    return true;
}

bool Host::setOverlayOrder(const std::vector<std::string>& ids, std::string& err)
{
    std::string text;
    for (const auto& id : ids) {
        if (id.empty() || id.size() > 128 || id.find_first_of("\r\n/\\") != std::string::npos) {
            err = "not an extension id";
            return false;
        }
        text += id + "\n";
    }
    const std::string path = root_ + "/overlays.txt", tmp = path + ".tmp";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        if (!(f << text)) { err = "cannot write " + tmp; return false; }
    }
    if (!orc_files::replaceFile(tmp, path)) { err = "cannot write " + path; return false; }
    orc::ext::setOverlayOrder(ids);
    return true;
}

void Host::startAll()
{
    {
        std::vector<std::string> ids;
        std::ifstream f(root_ + "/overlays.txt", std::ios::binary);
        for (std::string line; std::getline(f, line);) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (!line.empty()) ids.push_back(line);
        }
        orc::ext::setOverlayOrder(std::move(ids));
    }
    stopAll();
    std::error_code ec;
    fs::create_directories(root_, ec);
    installBundled_();

    std::map<std::string, std::string> consent = readConsent(root_);
    std::vector<std::string> folders;
    for (fs::directory_iterator it(root_, ec), end; !ec && it != end; it.increment(ec))
        // ⛔ A dot folder is ORC's own (.pending, .kept, .trash: ExtInstall.h).
        if (it->is_directory(ec) && it->path().filename().string()[0] != '.')
            folders.push_back(it->path().filename().string());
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
        if (const auto h = held_.find(name); h != held_.end()) {
            entry.held = true;
            entry.name = m.name;
            entry.reason = h->second;
            problems_.push_back(entry);
            continue;
        }
        const std::string key = permissionsKey(m.permissions);
        auto x = std::make_unique<Extension>(std::move(m), dir, dir + "/data", orcVersion_, limits_, log_);
        if (matchesBundled_(name)) {
            // ORC brought it: its permissions came with ORC, for existing users
            // nothing changes (LP9). No "Allow".
            x->setPrivileged(true);
            x->allow();
        } else if (x->needsConsent() && consent[name] == key) {
            x->allow();
        }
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

std::vector<std::shared_ptr<Uf8Overlay>> Host::uf8Overlays() const
{
    std::vector<std::shared_ptr<Uf8Overlay>> out;
    for (const auto& x : running_) {
        if (!x->waitLoaded(0)) continue;
        if (auto o = x->uf8Overlay()) out.push_back(std::move(o));
    }
    return out;
}

std::vector<std::shared_ptr<Uf1Overlay>> Host::uf1Overlays() const
{
    std::vector<std::shared_ptr<Uf1Overlay>> out;
    for (const auto& x : running_) {
        if (!x->waitLoaded(0)) continue;
        if (auto o = x->uf1Overlay()) out.push_back(std::move(o));
    }
    return out;
}

std::vector<std::shared_ptr<Uc1Overlay>> Host::uc1Overlays() const
{
    std::vector<std::shared_ptr<Uc1Overlay>> out;
    for (const auto& x : running_) {
        if (!x->waitLoaded(0)) continue;
        if (auto o = x->uc1Overlay()) out.push_back(std::move(o));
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

bool Host::settlePrivileged(int ms)
{
    struct Gate {
        std::mutex              mu;
        std::condition_variable cv;
        int                     left = 0;
    };
    auto g = std::make_shared<Gate>();
    std::vector<Extension*> wait;
    for (const auto& x : running_)
        if (x->privileged() && x->state() == RunState::Running) wait.push_back(x.get());
    g->left = static_cast<int>(wait.size());
    for (Extension* x : wait)
        x->post([g](lua_State*) {
            {
                std::lock_guard<std::mutex> lk(g->mu);
                --g->left;
            }
            g->cv.notify_all();
            return -1;
        });
    std::unique_lock<std::mutex> lk(g->mu);
    return g->cv.wait_for(lk, std::chrono::milliseconds(ms), [&] { return g->left <= 0; });
}

std::shared_ptr<BankLink> Host::obsBank() const
{
    for (const auto& x : running_)
        if (x->privileged() && x->manifest().id == "ch.stoersender.obs")
            if (auto b = x->bank()) return b;
    return nullptr;
}

namespace {
std::atomic<Host*> g_current{nullptr};
}
bool Host::allow(const std::string& id, std::string& err)
{
    Extension* x = find(id);
    if (!x) { err = "no extension " + id; return false; }
    if (!writeConsent(root_, id, permissionsKey(x->manifest().permissions), err)) return false;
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

struct HostDaw final : orc::daw::ExtRouter {
    bool message(const std::string& id, int slot, const std::string& json) override
    {
        Host* h = Host::current();
        Extension* x = h ? h->find(id) : nullptr;
        return x && x->dawMessage(slot, json);
    }
};

orc::daw::ExtRouter* Host::dawRouter()
{
    static HostDaw r;
    return &r;
}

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
