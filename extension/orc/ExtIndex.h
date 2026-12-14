#pragma once
//
// ⇨ ORC EXTENSIONS, THE INDEX (plan .local-docs/orc-extensions-plan.md, section 16, M3).
//
// A source is a GitHub repository with extensions.json and removed.json at its top
// (Frank 14.12.2026, S1: only GitHub). Störsender's own, acklin83/orc-extensions, is
// always there and reviewed: its check (scripts/check_index.py there) compares every
// package with its entry. A source the user adds is not reviewed, so ORC applies
// the rules that matter itself: a package only from the releases of the repository
// the entry names, its sha256, and permissions that are exactly the entry's
// (ExtMarket checks the downloaded package against the entry before staging it).
//
// Pure: text in, entries out. The download is ExtMarket's.

#include <map>
#include <string>
#include <vector>

namespace orc::ext {

struct Source {
    std::string key;       // "stoersender", or "github.com/<owner>/<repo>"
    std::string name;      // what the page shows
    std::string repo;      // https://github.com/<owner>/<repo>
    bool        reviewed = false;
};

struct IndexVersion {
    std::string              version, url, sha256, minOrc, permissionsKey, changes;
    int                      api = 0;
    std::vector<std::string> permissions;   // in words, as orcext check prints them
};

struct IndexEntry {
    std::string               id, name, author, description, repo, licence;
    std::vector<std::string>  surfaces;
    std::vector<IndexVersion> versions;     // oldest first
};

// Störsender's source.
Source stoersenderSource();

// https://github.com/<owner>/<repo> (also with .git or a trailing /) -> owner, repo.
bool githubRepo(const std::string& url, std::string& owner, std::string& repo);

// A source for a repository the user entered. False with `err`.
bool sourceFor(const std::string& url, Source& out, std::string& err);

// Where a source keeps a file: raw.githubusercontent.com/<owner>/<repo>/HEAD/<file>.
std::string sourceFileUrl(const Source& s, const std::string& file);

// May this package URL come from this entry in this source? Only a release
// download of the entry's own repository, or, for Störsender's ids
// (ch.stoersender.*) in Störsender's source, of acklin83/orc-extensions.
bool packageUrlAllowed(const IndexEntry& e, const Source& s, const std::string& url);

// extensions.json. Entries that break a rule (an invalid id, a URL not allowed,
// versions that do not go up) are left out and named in `skipped`. False only
// when the text is no index at all.
bool parseIndex(const std::string& json, const Source& s, std::vector<IndexEntry>& out,
                std::vector<std::string>& skipped, std::string& err);

// removed.json: id -> reason.
bool parseRemoved(const std::string& json, std::map<std::string, std::string>& out, std::string& err);

// The newest version this ORC can run (minOrc, api), nullptr when none.
const IndexVersion* bestVersion(const IndexEntry& e, const std::string& orcVersion);

// <root>/sources.json: the sources the user added (Störsender's is not in it).
std::vector<Source> readSources(const std::string& root);
bool writeSources(const std::string& root, const std::vector<Source>& added);

} // namespace orc::ext
