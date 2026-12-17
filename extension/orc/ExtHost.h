#pragma once
//
// ⇨ ORC EXTENSIONS, THE HOST (plan .local-docs/orc-extensions-plan.md, stage 1).
//
// Finds the extensions in <supportDir>/extensions, one folder each, named like the
// extension's id, reads their manifests and runs every valid one (ExtRuntime.h).
// A folder whose manifest does not read, does not fit this ORC, or does not match
// its folder name is listed with the reason and not run.
//
// ⛔ NOT SHIPPED YET (Frank 10.12.2026: extensions come with ORC 2.0). kShipped is
// true only in a build configured with -DORC_EXTENSIONS=ON; tools/orc-release.sh
// insists on OFF. While false, ORC never creates a host. The code and its tests
// are built either way, like the DAW bridge (DawBridge.h, kShipped).
//
// Stage 1 runs every valid extension it finds. Switching one off, installing and
// updating come with the marketplace (stage 5).
//
// ⇨ STAGE 2: startAll waits until each extension has loaded (its main chunk ran),
// so its UF8 face, its actions and its settings page are known before ORC starts
// the surfaces. ORC registers the actions as builtins (ExtActions.cpp) right after.

#include "DawPeer.h"
#include "ExtRuntime.h"

#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace orc::ext {

#ifdef ORC_EXTENSIONS
constexpr bool kShipped = true;
#else
constexpr bool kShipped = false;
#endif

struct Entry {
    std::string folder;     // the folder's name
    std::string id;         // from the manifest, empty if it did not read
    std::string version;
    std::string problem;    // why it does not run, empty if it does
    RunState    state = RunState::NotStarted;
    std::string reason;     // why it stopped, for a failed one; why it is held
    // ⇨ HELD (plan section 16): not started, by the user's "off" (reason "") or
    // because its source took it out (reason says so). Its manifest read fine.
    bool        held = false;
    std::string name;
};

class Host {
  public:
    // `root`: <supportDir>/extensions. Created if missing. Each extension keeps
    // its data in <root>/<id>/data.
    Host(std::string root, std::string orcVersion, Limits limits = {}, Extension::LogFn log = {});
    ~Host();
    Host(const Host&)            = delete;
    Host& operator=(const Host&) = delete;

    // ⇨ WHAT ORC BRINGS ALONG (plan section 15, LP9/LP10): the extensions folder in
    // ORC's package (ORC.app/Contents/Resources/extensions, next to ORC.exe on
    // Windows). startAll copies each one into `root` that is missing there and not
    // in <root>/removed.json, and replaces an older version (its data stays). One
    // of kBundledIds whose files are exactly the package's runs privileged
    // (Extension::setPrivileged). Empty: none (a test without a package).
    void setBundled(std::string dir) { bundled_ = std::move(dir); }
    // ⇨ M5 (plan section 16, LP10): an update of one of kBundledIds from Störsender's
    // index keeps its rights. "<id> <version> <sha256>" of every package Störsender's
    // index lists (ExtMarket's last answer). Privileged then: installed.json says it
    // came from there with a listed package, and every file is still the one
    // installed (installed.json's hashes).
    void setTrusted(std::set<std::string> packages) { trusted_ = std::move(packages); }
    static constexpr const char* kBundledIds[] = { "ch.stoersender.obs", "ch.stoersender.dynamount",
                                                   "ch.stoersender.hue" };

    // ⇨ NOT STARTED THIS TIME (ExtMarket.h, heldAtStart): id -> why ("" = the user
    // switched it off). Set before startAll; listed with held = true.
    void setHeld(std::map<std::string, std::string> held) { held_ = std::move(held); }

    // Reads every folder and starts what is valid. Calling it again stops all first.
    void startAll();

    // ⇨ THE OVERLAYS' ORDER (plan 19, F1): read from <root>/overlays.txt by
    // startAll, written here from the Extensions page, one id per line. Takes effect
    // on the surfaces' next pass, no restart.
    bool setOverlayOrder(const std::vector<std::string>& ids, std::string& err);
    void stopAll();

    std::vector<Entry> list() const;
    // The running extension with this id, or nullptr.
    Extension* find(const std::string& id) const;
    // Every extension startAll started, in folder order (failed ones too).
    std::vector<Extension*> extensions() const;

    // The UF8 faces of the extensions that loaded, in folder order.
    std::vector<std::shared_ptr<Uf8Link>> uf8Faces() const;
    // The UF8 overlays, first = first served when two want a cell (plan 19, F1).
    std::vector<std::shared_ptr<Uf8Overlay>> uf8Overlays() const;
    std::vector<std::shared_ptr<Uf1Overlay>> uf1Overlays() const;
    std::vector<std::shared_ptr<Uc1Overlay>> uc1Overlays() const;
    std::vector<std::shared_ptr<Uf1Link>> uf1Faces() const;
    std::vector<std::shared_ptr<Uc1Link>> uc1Faces() const;
    // An event for every running extension ("surfacesLost", "surfacesBack", "modes").
    void postEventAll(const std::string& event);
    // ⇨ THE HANDOVER WAITS FOR THEM (plan section 15): returns once every running
    // privileged extension has worked through what was posted to it before (its
    // "surfacesLost": links closed, last values in orc.modes), or after `ms`.
    // False on the timeout.
    bool settlePrivileged(int ms);
    // The extension that fills the "OBS Scenes" bank kind, nullptr if none does.
    std::shared_ptr<BankLink> obsBank() const;

    // ⇨ CONSENT (plan section 14, decision E1). The user allowed the permissions
    // of `id` on its page: kept in <root>/consent.json against the permissions'
    // key (ExtPermit.h), so a changed list waits again. ⛔ In the root, never in
    // an extension's own folder: one with "files" could write its own yes there.
    bool allow(const std::string& id, std::string& err);

    // ⇨ THE APP PARTS (stage 3.8): does any running extension want the bridge's
    // socket (LP1: it runs for them even with the DAW bridge off), and the router
    // the socket hands their connections to (it asks Host::current()).
    bool anyPeer() const;
    static orc::daw::PeerRouter* peerRouter();
    // And the one for a DAW client's "ext" lines (plan 19, F3).
    static orc::daw::ExtRouter* dawRouter();

    // The host ORC runs, for the settings page and the surfaces; nullptr when
    // extensions are off. Set by main once, before the surfaces start.
    static Host* current();
    static void  setCurrent(Host* h);

  private:
    void installBundled_();
    bool matchesBundled_(const std::string& id) const;

    std::string            bundled_;
    std::map<std::string, std::string> held_;
    std::set<std::string>              trusted_;
    const std::string      root_;
    const std::string      orcVersion_;
    const Limits           limits_;
    const Extension::LogFn log_;
    std::vector<Entry>                       problems_;
    std::vector<std::unique_ptr<Extension>>  running_;
};

} // namespace orc::ext
