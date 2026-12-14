#pragma once
//
// ⇨ ORC EXTENSIONS, THE APP PART (plan .local-docs/orc-extensions-plan.md, block G, F3,
// section 16 M6).
//
// An extension may bring files for another program (a script for DaVinci Resolve,
// say). ORC copies them into that program's folder only when the user says so, and
// only into a folder from this list. ⛔ Frank 14.12.2026 (S2): the list starts
// EMPTY. A program comes onto it when a submission needs it and Frank agrees; its
// folder per system is looked up then and ships with an ORC version. NEVER REAPER:
// in REAPER, Rea-Sixty has the surfaces. Until then ORC refuses every package with
// a companion (ExtInstall.cpp), and there is nothing for the settings page to show.

#include <string>
#include <vector>

namespace orc::ext {

struct CompanionApp {
    std::string name;     // as the manifest's "companion.app" names it
    std::string folder;   // where its files go on this system, "~/..." or "%APPDATA%\..."
};

// The programs ORC copies into, on this system.
const std::vector<CompanionApp>& companionApps();
// ⇨ TESTS ONLY: a list in place of the real one.
void setCompanionAppsForTests(std::vector<CompanionApp> apps);

// The folder for `app`, expanded ("" when ORC does not know the program).
std::string companionFolder(const std::string& app);

// Copies the extension's companion files (<root>/<id>/<file>) into the program's
// folder, by their file name. An existing file is replaced only with `overwrite`.
// `copied` gets the full paths written. False with `err`; then nothing is left
// half done (what was written is removed again).
bool copyCompanion(const std::string& root, const std::string& id, bool overwrite,
                   std::vector<std::string>& copied, std::string& err);

// Deletes what copyCompanion wrote (the paths it returned).
void removeCompanion(const std::vector<std::string>& copied);

} // namespace orc::ext
