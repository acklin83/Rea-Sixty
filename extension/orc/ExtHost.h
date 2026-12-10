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

#include "ExtRuntime.h"

#include <memory>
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
    std::string reason;     // why it stopped, for a failed one
};

class Host {
  public:
    // `root`: <supportDir>/extensions. Created if missing. Each extension keeps
    // its data in <root>/<id>/data.
    Host(std::string root, std::string orcVersion, Limits limits = {}, Extension::LogFn log = {});
    ~Host();
    Host(const Host&)            = delete;
    Host& operator=(const Host&) = delete;

    // Reads every folder and starts what is valid. Calling it again stops all first.
    void startAll();
    void stopAll();

    std::vector<Entry> list() const;
    // The running extension with this id, or nullptr.
    Extension* find(const std::string& id) const;

  private:
    const std::string      root_;
    const std::string      orcVersion_;
    const Limits           limits_;
    const Extension::LogFn log_;
    std::vector<Entry>                       problems_;
    std::vector<std::unique_ptr<Extension>>  running_;
};

} // namespace orc::ext
