#pragma once
//
// ⇨ ORC EXTENSIONS, THE MARKETPLACE (plan .local-docs/orc-extensions-plan.md, section 16,
// M3, M4, M9).
//
// Reads the index of every source (ExtIndex.h) on its own thread, keeps the last
// answer in <root>/.cache so Discover works without the network, and installs from
// it: downloads the newest version this ORC runs, and stages it for the restart
// (ExtInstall.h, Frank 14.12.2026 S4) only when
//   - the download's sha256 is the entry's,
//   - the package reads as ORC installs it (ExtPackage.h, ExtManifest.h),
//   - its id and version are the entry's, and
//   - its permissions are exactly the ones the entry showed (permissionsKey):
//     the click on Install was the consent to those, so a package that asks for
//     anything else is refused, whatever its source.
//
// ⛔ Network only through reasixty::http (the system's client, TLS verified), only
// to raw.githubusercontent.com and to the GitHub release downloads the index names
// (and wherever GitHub redirects those; the sha256 checks what comes back).

#include "ExtIndex.h"
#include "ExtInstall.h"

#include <condition_variable>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace orc::ext {

struct SourceState {
    Source                             source;
    std::vector<IndexEntry>            entries;
    std::map<std::string, std::string> removed;   // id -> reason
    std::vector<std::string>           skipped;   // entries left out, with the reason
    std::string                        error;     // the last check's problem, "" when it went well
};

struct MarketJob {
    bool                     running = false;
    std::vector<std::string> ids;     // what it installs
    std::string              step;    // "Downloading Hue", ...
    std::string              error;   // why it stopped, "" when it went well
};

// ⇨ WHAT IS INSTALLED NOW, read from <root> (every folder with a manifest, off ones
// too) and installed.json: the version, the permissions in words, where it came from
// ("" for ORC's own copy or an unknown one).
struct InstalledNow {
    std::string              name;
    std::string              version;
    std::vector<std::string> words;
    std::string              origin;
};
std::map<std::string, InstalledNow> installedNow(const std::string& root);

// ⇨ ONE LINE OF DISCOVER: an extension a source lists, the newest version this ORC
// runs, and how it stands to what is installed. An installed one is offered from
// the source it came from, else from Störsender's; one not installed from the
// first source that lists it (Störsender's comes first).
struct Offer {
    Source       source;
    IndexEntry   entry;
    IndexVersion version;
    std::string  installed;      // the version installed, "" for none
    bool         update = false; // the index has a newer one
    bool         more   = false; // ... that asks for permissions the installed one has not
    std::string  removed;        // the source took it out: why ("" when it did not)
};
std::vector<Offer> offers(const std::vector<SourceState>& sources, const std::string& orcVersion,
                          const std::map<std::string, InstalledNow>& now);

// ⇨ HELD AT START (Host::setHeld): id -> why, for what the user switched off
// (<root>/state.json, reason "") and what the source it came from took out.
std::map<std::string, std::string> heldAtStart(const std::string& root, const std::vector<SourceState>& sources);
// ⇨ M5: "<id> <version> <sha256>" of every package Störsender's source lists (Host::setTrusted).
std::set<std::string> trustedPackages(const std::vector<SourceState>& sources);

// <root>/state.json: the ids the user switched off.
bool setSwitchedOff(const std::string& root, const std::string& id, bool off, std::string& err);

class Market {
  public:
    // `onStaged`: everything of an install is in .pending (ORC restarts then).
    Market(std::string root, std::string orcVersion, std::function<void()> onStaged = {});
    ~Market();
    Market(const Market&)            = delete;
    Market& operator=(const Market&) = delete;

    std::vector<SourceState> sources() const;
    bool addSource(const std::string& url, std::string& err);
    void removeSource(const std::string& key);

    // Reads every source again, in the background.
    void refresh();
    bool checking() const;
    std::string checkedAt() const;   // "" before the first check

    // ⇨ M9: check when ORC starts (after `firstDelayMs`) and once a day.
    void setAutoCheck(bool on, int firstDelayMs = 30000);
    bool autoCheck() const;

    // Downloads and stages the newest version of each {source key, id}, then one
    // restart for all (onStaged). False with `err` when it cannot start (another
    // job runs, an id is not listed there).
    using Item = std::pair<std::string, std::string>;
    bool install(const std::vector<Item>& items, std::string& err);
    MarketJob job() const;

    // ⇨ TESTS ONLY: where a URL really goes (a local server instead of GitHub).
    void setUrlMap(std::function<std::string(const std::string&)> map);
    // The market ORC runs, for the settings page; nullptr without extensions.
    static Market* current();
    static void    setCurrent(Market* m);

  private:
    void worker_();
    void check_();
    void install_(std::vector<Item> items);
    bool fetch_(const std::string& url, std::string& body, std::string& err, std::size_t limit);
    void loadCache_();
    void storeSettings_() const;
    std::string cachePath_(const Source& s, const char* what) const;

    const std::string     root_;
    const std::string     orcVersion_;
    std::function<void()> onStaged_;

    mutable std::mutex                    mx_;
    std::condition_variable               cv_;
    std::vector<SourceState>              sources_;
    std::string                           checkedAt_;
    int                                   checks_    = 0;   // queued or running: checking() until the last ends
    bool                                  autoCheck_ = true;
    long long                             nextCheck_ = 0;   // steady ms, 0: none
    MarketJob                             job_;
    std::vector<std::function<void()>>    tasks_;
    std::function<std::string(const std::string&)> urlMap_;
    bool                                  stop_ = false;
    std::thread                           thread_;
};

} // namespace orc::ext
