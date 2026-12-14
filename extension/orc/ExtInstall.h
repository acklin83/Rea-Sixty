#pragma once
//
// ⇨ ORC EXTENSIONS, INSTALLING (plan .local-docs/orc-extensions-plan.md, section 16, M4).
//
// ⛔ WITH A RESTART (Frank 14.12.2026, S4). ORC ties the extensions to the surfaces and
// to the builtin table once, at start (Uf8Surface's constructor, ExtActions.h: the
// table has no lock). So "Install", "Update" and "Remove" only put the work into
// <root>/.pending, and ORC restarts like after a profile import; applyPending
// carries it out at the next start, before Host::startAll, when nothing of the
// extension runs (Windows keeps a running one's log open). Nothing that runs now
// is touched.
//
//   <root>/.pending/<id>/        the package, unpacked and checked
//   <root>/.pending/<id>.json    {"action":"install"|"remove", "origin", "sha256", "keep"}
//   <root>/.pending/open         the settings page to show after the restart
//   <root>/.kept/<id>/data       a removed extension's settings, kept on request
//   <root>/installed.json        per id: origin, version, sha256 of the package, the
//                                sha256 of every file (M5 checks them, M10 exports them)
//
// ⛔ installed.json and consent.json live in the root, never in an extension's own
// folder: one with "files" could write there (consent.json's rule, ExtHost.h).
// Folders whose name starts with a dot are ORC's, Host::startAll skips them.

#include "ExtManifest.h"

#include <map>
#include <string>
#include <vector>

namespace orc::ext {

// What the page shows before "Install and restart".
struct PackageInfo {
    Manifest                 manifest;
    std::vector<std::string> words;      // the permissions in words
    std::string              sha256;
    std::string              installed;  // the version installed now, "" for none
};

// Reads a package (the bytes of an .orcext) for this ORC. False with `err`.
bool inspectPackage(const std::string& bytes, const std::string& root, const std::string& orcVersion,
                    PackageInfo& info, std::string& err);

// Puts the package into <root>/.pending for the next start. `origin`: "file", or
// the key of the source it came from (M3). `id` gets the extension's id.
bool stageInstall(const std::string& root, const std::string& bytes, const std::string& origin,
                  const std::string& orcVersion, std::string& id, std::string& err);

// The extension goes at the next start. `keepSettings`: its data/ goes to
// <root>/.kept/<id> and comes back if it is installed again.
bool stageRemove(const std::string& root, const std::string& id, bool keepSettings, std::string& err);

// Drops what is pending for `id` (the page's "Cancel" after the fact).
void unstage(const std::string& root, const std::string& id);

// What waits for the next start: id -> "install" or "remove".
std::map<std::string, std::string> pending(const std::string& root);

// An .orcext dropped on the settings window, kept in .pending until installed or
// the next start (OrcSettingsModel.cpp, "extDrop").
constexpr const char* kDroppedPackage = "dropped.orcext";

// The settings page to show after the restart ("ext:<id>", "extensions").
void setOpenPage(const std::string& root, const std::string& page);

// ⇨ AT START, before Host::startAll. Carries out what is pending; a step that
// fails leaves the extension as it was and says so in `log`. `bundledIds`:
// removing one of these writes removed.json, so ORC does not bring it back (LP9).
// Returns the page to show ("" for none) and clears it.
std::string applyPending(const std::string& root, const std::string& orcVersion,
                         const std::vector<std::string>& bundledIds, std::vector<std::string>& log);

// Every file of an extension folder (without data/ and dot files) -> its sha256.
std::map<std::string, std::string> codeHashes(const std::string& dir);

// installed.json.
struct Installed {
    std::string                        origin;
    std::string                        version;
    std::string                        sha256;
    std::map<std::string, std::string> files;   // relative path -> sha256 hex
};
std::map<std::string, Installed> readInstalled(const std::string& root);
// ORC's package put its own copy in place (Host::installBundled_): the entry goes.
void forgetInstalled(const std::string& root, const std::string& id);

// consent.json: the user allowed `id` with these permissions (Host::allow, and an
// install, whose click is the consent). False with `err`.
bool writeConsent(const std::string& root, const std::string& id, const std::string& key, std::string& err);

} // namespace orc::ext
