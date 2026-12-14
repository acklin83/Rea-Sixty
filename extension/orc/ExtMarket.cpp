#include "ExtMarket.h"

#include "ExtJson.h"
#include "ExtManifest.h"
#include "ExtPackage.h"
#include "ExtPermit.h"
#include "HttpClient.h"
#include "OrcFiles.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <system_error>

namespace fs = std::filesystem;

namespace orc::ext {
namespace {

long long nowMs()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch()).count();
}

std::string readText(const fs::path& p)
{
    std::ifstream f(p, std::ios::binary);
    if (!f) return {};
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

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

std::string clockText()
{
    const std::time_t t = std::time(nullptr);
    std::tm tm{};
#if defined(_WIN32)
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    char buf[32];
    std::strftime(buf, sizeof buf, "%d.%m.%Y %H:%M", &tm);
    return buf;
}

constexpr std::size_t kIndexLimit = 4u << 20;
constexpr long long   kDayMs      = 24LL * 60 * 60 * 1000;

std::atomic<Market*> g_current{ nullptr };

} // namespace

std::map<std::string, InstalledNow> installedNow(const std::string& root)
{
    std::map<std::string, InstalledNow> out;
    const auto origins = readInstalled(root);
    std::error_code ec;
    for (fs::directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
        const std::string name = it->path().filename().string();
        if (!it->is_directory(ec) || name.empty() || name[0] == '.') continue;
        Manifest m;
        std::string err;
        if (!parseManifest(readText(it->path() / "extension.json"), "?", m, err) || m.id != name) continue;
        InstalledNow n;
        n.name = m.name;
        n.version = m.version;
        n.words = describePermissions(m.permissions, [](const std::string&) { return std::string(); });
        if (const auto o = origins.find(name); o != origins.end()) n.origin = o->second.origin;
        out[name] = std::move(n);
    }
    return out;
}

std::vector<Offer> offers(const std::vector<SourceState>& sources, const std::string& orcVersion,
                          const std::map<std::string, InstalledNow>& now)
{
    std::vector<Offer> out;
    std::map<std::string, std::size_t> byId;
    // Twice: first each installed one from where it came, then the rest in source order.
    for (int pass = 0; pass < 2; ++pass) {
        for (const SourceState& st : sources) {
            for (const IndexEntry& e : st.entries) {
                if (byId.count(e.id)) continue;
                const auto inst = now.find(e.id);
                if (pass == 0) {
                    if (inst == now.end()) continue;
                    const std::string from = inst->second.origin.empty() || inst->second.origin == "file"
                                                 ? std::string("stoersender") : inst->second.origin;
                    if (st.source.key != from) continue;
                }
                const IndexVersion* v = bestVersion(e, orcVersion);
                if (!v) continue;
                Offer o{ st.source, e, *v, {}, false, false, {} };
                if (inst != now.end()) {
                    o.installed = inst->second.version;
                    o.update = compareVersions(v->version, o.installed) > 0;
                    for (const std::string& w : v->permissions)
                        if (o.update && std::find(inst->second.words.begin(), inst->second.words.end(), w)
                                            == inst->second.words.end())
                            o.more = true;
                }
                if (const auto r = st.removed.find(e.id); r != st.removed.end()) o.removed = r->second.empty() ? "taken out" : r->second;
                byId[e.id] = out.size();
                out.push_back(std::move(o));
            }
        }
    }
    return out;
}

std::map<std::string, std::string> heldAtStart(const std::string& root, const std::vector<SourceState>& sources)
{
    std::map<std::string, std::string> held;
    std::map<std::string, std::string> state;
    std::string err;
    const std::string text = readText(fs::path(root) / "state.json");
    if (!text.empty() && parseStore(text, state, err))
        for (const auto& [id, v] : state)
            if (v == "\"off\"") held[id] = "";
    for (const auto& [id, in] : readInstalled(root))
        for (const SourceState& st : sources)
            if (st.source.key == in.origin)
                if (const auto r = st.removed.find(id); r != st.removed.end())
                    held[id] = "Taken out of the list of " + st.source.name + (r->second.empty() ? "." : ": " + r->second);
    return held;
}

std::set<std::string> trustedPackages(const std::vector<SourceState>& sources)
{
    std::set<std::string> out;
    for (const SourceState& st : sources)
        if (st.source.key == "stoersender")
            for (const IndexEntry& e : st.entries)
                for (const IndexVersion& v : e.versions) out.insert(e.id + " " + v.version + " " + v.sha256);
    return out;
}

bool setSwitchedOff(const std::string& root, const std::string& id, bool off, std::string& err)
{
    if (!validId(id)) { err = "no extension " + id; return false; }
    std::map<std::string, std::string> state;
    std::string ignore;
    const std::string text = readText(fs::path(root) / "state.json");
    if (!text.empty()) (void)parseStore(text, state, ignore);
    if (off) state[id] = "\"off\"";
    else state.erase(id);
    if (!writeText(fs::path(root) / "state.json", storeToJson(state))) { err = "cannot write state.json"; return false; }
    return true;
}

Market* Market::current() { return g_current.load(); }
void    Market::setCurrent(Market* m) { g_current.store(m); }

Market::Market(std::string root, std::string orcVersion, std::function<void()> onStaged)
    : root_(std::move(root)), orcVersion_(std::move(orcVersion)), onStaged_(std::move(onStaged))
{
    sources_.push_back({ stoersenderSource(), {}, {}, {}, {} });
    for (Source& s : readSources(root_)) sources_.push_back({ std::move(s), {}, {}, {}, {} });
    std::map<std::string, std::string> settings;
    std::string err;
    const std::string text = readText(fs::path(root_) / "market.json");
    if (!text.empty() && parseStore(text, settings, err)) autoCheck_ = settings["autoCheck"] != "false";
    loadCache_();
    thread_ = std::thread([this] { worker_(); });
}

Market::~Market()
{
    {
        std::lock_guard<std::mutex> lk(mx_);
        stop_ = true;
    }
    cv_.notify_all();
    if (thread_.joinable()) thread_.join();
}

std::string Market::cachePath_(const Source& s, const char* what) const
{
    std::string key = s.key;
    for (char& c : key)
        if (c == '/') c = '_';
    return (fs::path(root_) / ".cache" / (std::string(what) + "-" + key + ".json")).string();
}

void Market::loadCache_()
{
    for (SourceState& st : sources_) {
        std::string err;
        const std::string idx = readText(cachePath_(st.source, "index"));
        if (!idx.empty()) parseIndex(idx, st.source, st.entries, st.skipped, err);
        const std::string rem = readText(cachePath_(st.source, "removed"));
        if (!rem.empty()) parseRemoved(rem, st.removed, err);
    }
    checkedAt_ = readText(fs::path(root_) / ".cache" / "checked");
}

void Market::storeSettings_() const
{
    (void)writeText(fs::path(root_) / "market.json",
                    storeToJson({ { "autoCheck", autoCheck_ ? "true" : "false" } }));
}

std::vector<SourceState> Market::sources() const
{
    std::lock_guard<std::mutex> lk(mx_);
    return sources_;
}

bool Market::addSource(const std::string& url, std::string& err)
{
    Source s;
    if (!sourceFor(url, s, err)) return false;
    std::vector<Source> added;
    {
        std::lock_guard<std::mutex> lk(mx_);
        for (const SourceState& st : sources_)
            if (st.source.key == s.key) { err = "This source is already there."; return false; }
        sources_.push_back({ s, {}, {}, {}, {} });
        for (const SourceState& st : sources_)
            if (st.source.key != "stoersender") added.push_back(st.source);
    }
    if (!writeSources(root_, added)) { err = "Cannot write sources.json"; return false; }
    refresh();
    return true;
}

void Market::removeSource(const std::string& key)
{
    if (key == "stoersender") return;
    std::vector<Source> added;
    Source gone;
    {
        std::lock_guard<std::mutex> lk(mx_);
        for (auto it = sources_.begin(); it != sources_.end();) {
            if (it->source.key == key) { gone = it->source; it = sources_.erase(it); }
            else ++it;
        }
        for (const SourceState& st : sources_)
            if (st.source.key != "stoersender") added.push_back(st.source);
    }
    (void)writeSources(root_, added);
    std::error_code ec;
    if (!gone.key.empty()) {
        fs::remove(cachePath_(gone, "index"), ec);
        fs::remove(cachePath_(gone, "removed"), ec);
    }
}

void Market::refresh()
{
    {
        std::lock_guard<std::mutex> lk(mx_);
        ++checks_;
        tasks_.push_back([this] { check_(); });
    }
    cv_.notify_all();
}

bool Market::checking() const
{
    std::lock_guard<std::mutex> lk(mx_);
    return checks_ > 0;
}

std::string Market::checkedAt() const
{
    std::lock_guard<std::mutex> lk(mx_);
    return checkedAt_;
}

void Market::setAutoCheck(bool on, int firstDelayMs)
{
    {
        std::lock_guard<std::mutex> lk(mx_);
        autoCheck_ = on;
        nextCheck_ = on ? nowMs() + firstDelayMs : 0;
    }
    storeSettings_();
    cv_.notify_all();
}

bool Market::autoCheck() const
{
    std::lock_guard<std::mutex> lk(mx_);
    return autoCheck_;
}

void Market::setUrlMap(std::function<std::string(const std::string&)> map)
{
    std::lock_guard<std::mutex> lk(mx_);
    urlMap_ = std::move(map);
}

MarketJob Market::job() const
{
    std::lock_guard<std::mutex> lk(mx_);
    return job_;
}

bool Market::install(const std::vector<Item>& items, std::string& err)
{
    std::lock_guard<std::mutex> lk(mx_);
    if (job_.running) { err = "An install is already running."; return false; }
    if (items.empty()) { err = "Nothing to install."; return false; }
    std::vector<std::string> ids;
    for (const auto& [key, id] : items) {
        const SourceState* st = nullptr;
        for (const SourceState& s : sources_)
            if (s.source.key == key) st = &s;
        if (!st) { err = "No such source."; return false; }
        bool listed = false;
        for (const IndexEntry& e : st->entries) listed = listed || (e.id == id && bestVersion(e, orcVersion_));
        if (!listed) { err = id + " is not listed for this ORC."; return false; }
        ids.push_back(id);
    }
    job_ = MarketJob{ true, ids, "Starting", "" };
    tasks_.push_back([this, items] { install_(items); });
    cv_.notify_all();
    return true;
}

void Market::worker_()
{
    std::unique_lock<std::mutex> lk(mx_);
    while (!stop_) {
        if (!tasks_.empty()) {
            auto task = std::move(tasks_.front());
            tasks_.erase(tasks_.begin());
            lk.unlock();
            task();
            lk.lock();
            continue;
        }
        if (autoCheck_ && nextCheck_ && nowMs() >= nextCheck_) {
            nextCheck_ = nowMs() + kDayMs;
            ++checks_;
            lk.unlock();
            check_();
            lk.lock();
            continue;
        }
        if (autoCheck_ && nextCheck_)
            cv_.wait_for(lk, std::chrono::milliseconds(std::max<long long>(1, nextCheck_ - nowMs())));
        else
            cv_.wait(lk);
    }
}

bool Market::fetch_(const std::string& url, std::string& body, std::string& err, std::size_t limit)
{
    std::function<std::string(const std::string&)> map;
    {
        std::lock_guard<std::mutex> lk(mx_);
        map = urlMap_;
    }
    const std::string real = map ? map(url) : url;
    reasixty::http::Options o;
    o.timeoutSeconds = 60;
    const uint64_t id = reasixty::http::beginWith("GET", real, { "User-Agent: ORC" }, {}, o);
    if (!id) { err = "cannot start the download"; return false; }
    reasixty::http::Response r;
    while (!reasixty::http::poll(id, r)) {
        {
            std::lock_guard<std::mutex> lk(mx_);
            if (stop_) { reasixty::http::cancel(id); err = "ORC is quitting"; return false; }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    if (r.status != 200) {
        err = r.status ? "the server answered " + std::to_string(r.status) : (r.error.empty() ? "no answer" : r.error);
        return false;
    }
    if (r.body.size() > limit) { err = "the answer is larger than allowed"; return false; }
    body = std::move(r.body);
    return true;
}

void Market::check_()
{
    std::vector<Source> list;
    {
        std::lock_guard<std::mutex> lk(mx_);
        for (const SourceState& st : sources_) list.push_back(st.source);
    }
    for (const Source& s : list) {
        SourceState fresh{ s, {}, {}, {}, {} };
        std::string idx, rem, err;
        bool ok = fetch_(sourceFileUrl(s, "extensions.json"), idx, err, kIndexLimit)
                  && parseIndex(idx, s, fresh.entries, fresh.skipped, err);
        if (ok && fetch_(sourceFileUrl(s, "removed.json"), rem, err, kIndexLimit))
            (void)parseRemoved(rem, fresh.removed, err);
        else if (ok)
            rem = "{\"removed\":[]}";   // a source without removed.json removed nothing
        std::lock_guard<std::mutex> lk(mx_);
        for (SourceState& st : sources_) {
            if (st.source.key != s.key) continue;
            if (ok) {
                st = std::move(fresh);
                (void)writeText(cachePath_(s, "index"), idx);
                (void)writeText(cachePath_(s, "removed"), rem);
            } else {
                st.error = err;   // the last good answer stays
            }
        }
    }
    std::lock_guard<std::mutex> lk(mx_);
    checkedAt_ = clockText();
    (void)writeText(fs::path(root_) / ".cache" / "checked", checkedAt_);
    --checks_;
}

void Market::install_(std::vector<Item> items)
{
    const auto fail = [&](const std::string& why) {
        std::lock_guard<std::mutex> lk(mx_);
        job_.running = false;
        job_.error = why;
        job_.step.clear();
    };
    // What to fetch, copied out under the lock.
    struct Want { IndexEntry entry; IndexVersion version; Source source; };
    std::vector<Want> wants;
    {
        std::lock_guard<std::mutex> lk(mx_);
        for (const auto& [key, id] : items)
            for (const SourceState& st : sources_)
                if (st.source.key == key)
                    for (const IndexEntry& e : st.entries)
                        if (e.id == id)
                            if (const IndexVersion* v = bestVersion(e, orcVersion_)) wants.push_back({ e, *v, st.source });
    }
    if (wants.size() != items.size()) { fail("The index changed. Check again."); return; }
    std::vector<std::string> staged;
    for (const Want& w : wants) {
        {
            std::lock_guard<std::mutex> lk(mx_);
            job_.step = "Downloading " + w.entry.name + " " + w.version.version;
        }
        std::string bytes, err;
        if (!fetch_(w.version.url, bytes, err, PackLimits{}.totalBytes)) {
            for (const std::string& id : staged) unstage(root_, id);
            fail(w.entry.name + ": " + err);
            return;
        }
        {
            std::lock_guard<std::mutex> lk(mx_);
            job_.step = "Checking " + w.entry.name;
        }
        PackageInfo info;
        std::string why;
        if (sha256Hex(bytes) != w.version.sha256) why = "the download is not the file the index lists";
        else if (!inspectPackage(bytes, root_, orcVersion_, info, err)) why = err;
        else if (info.manifest.id != w.entry.id || info.manifest.version != w.version.version)
            why = "the package is " + info.manifest.id + " " + info.manifest.version;
        else if (permissionsKey(info.manifest.permissions) != w.version.permissionsKey)
            why = "the package asks for other permissions than the index shows";
        std::string id;
        if (why.empty() && !stageInstall(root_, bytes, w.source.key, orcVersion_, id, err)) why = err;
        if (!why.empty()) {
            for (const std::string& s : staged) unstage(root_, s);
            fail(w.entry.name + ": " + why);
            return;
        }
        staged.push_back(id);
    }
    setOpenPage(root_, staged.size() == 1 ? "ext:" + staged.front() : "extensions");
    {
        std::lock_guard<std::mutex> lk(mx_);
        job_.step = "Restarting";
    }
    // ⛔ Before `running` goes false: whoever waits for the job sees the restart asked for.
    if (onStaged_) onStaged_();
    std::lock_guard<std::mutex> lk(mx_);
    job_.running = false;
}

} // namespace orc::ext
