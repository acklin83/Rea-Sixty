#pragma once
//
// ⇨ ORC EXTENSIONS, THE MANIFEST (plan .local-docs/orc-extensions-plan.md, block C;
// author's guide .local-docs/orc-extensions-guide-draft.md, section 4).
//
// extension.json in an extension's folder: who it is, which API it speaks, which
// surfaces it draws on and what it may reach. Pure: text in, a Manifest or a
// reason out. No file access, no Luau, so the index's check and ORC read it the
// same way.
//
// ⛔ PERMISSIONS ARE CHECKED HERE ONLY FOR FORM. Whether a call is allowed is the
// host API's question, at every call (plan, block D). What this file refuses is a
// manifest that could never be enforced: a host that is no host, a port outside
// 1-65535, a main file that leaves the extension's folder.

#include <string>
#include <vector>

namespace orc::ext {

// The extension API this ORC speaks (plan, block B). A manifest with another
// `api` is refused: an extension written for a later API would call functions
// this ORC does not have.
constexpr int kApiVersion = 1;

struct NetRule {
    // "lan", "user:<field>", or a host name in lower case. ⇨ The field may be a
    // list's column, "user:<list>.<column>": any row's value (stage 4, DynaMount).
    std::string      host;
    std::vector<int> ports;
    // A port the user enters: "ports": [ "user:<field>" ] names a number field
    // (stage 4, OBS). Empty: only `ports`.
    std::string      portField;
};

struct Permissions {
    std::vector<NetRule> net;
    bool                 files = false;
    bool                 peer  = false;
    bool                 daw   = false;   // orc.daw: reads and works the DAW Bridge (plan 19, F2)
    // ⇨ THE APP PART (plan block G, section 16 M6): files ORC copies into another
    // program's folder when the user says so. `companionApp` names the program as
    // ORC's list of known programs has it (ExtCompanion.h; Frank 14.12.2026, S2:
    // empty until he agrees to one, never REAPER). Empty: none.
    std::string              companionApp;
    std::vector<std::string> companionFiles;   // paths inside the package
};

struct Manifest {
    std::string              id;        // reverse domain name, lower case
    std::string              name;
    std::string              version;   // x.y.z
    int                      api = 0;
    std::string              minOrc;    // x.y.z
    std::string              author;
    std::string              license;
    std::string              repo;
    std::string              main;      // relative path, ends in .luau
    std::vector<std::string> surfaces;  // "uf8", "uf1", "uc1"
    Permissions              permissions;
    std::vector<std::string> secrets;   // orc.store keys kept out of exported profiles
};

// Reads and checks extension.json. `orcVersion` is this ORC's version ("1.8.3");
// "?" (a test build) accepts any minOrc. False with `err` in words.
bool parseManifest(const std::string& json, const std::string& orcVersion, Manifest& out, std::string& err);

// The pieces, open for the tests and for the host API.
bool validId(const std::string& id);
bool parseVersion(const std::string& v, int out[3]);
// -1, 0, 1 like strcmp; two invalid versions compare equal.
int  compareVersions(const std::string& a, const std::string& b);
// A path inside the extension's folder: relative, '/'-separated, no "..", no
// empty part, only [A-Za-z0-9_.-] in each part.
bool safeRelativePath(const std::string& p);
// "lan", "user:<field>" or a lower-case host name.
bool validNetHost(const std::string& h);

} // namespace orc::ext
