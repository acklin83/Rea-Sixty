#pragma once
//
// ⇨ ORC EXTENSIONS, THE PACKAGE (plan .local-docs/orc-extensions-plan.md, section 16, M2).
//
// An .orcext is a zip with extension.json at its top: the extension's folder as it
// lands in <supportDir>/extensions/<id>. Read in memory, checked whole, and only
// then written anywhere. Pure apart from writeFolder: the index's check, the
// authors' tool (tools/orcext) and ORC read it the same way.
//
// ⛔ A PACKAGE IS FOREIGN INPUT. Refused: a path that leaves the folder or is not
// one safeRelativePath (ExtManifest.h) takes, a dot part, anything under data/
// (the extension's own files, never the package's), a link, a name twice (also
// in other case: Mac and Windows file systems would merge them), encryption,
// zip64, a method other than stored and deflate, sizes or a CRC that do not hold,
// more files or bytes than PackLimits. Skipped without a word: folders and what
// the Finder adds (__MACOSX/, .DS_Store).
//
// The zip comes from zlib in WDL (vendor/WDL/WDL/zlib), which the build has anyway.

#include "ExtManifest.h"

#include <cstddef>
#include <string>
#include <vector>

namespace orc::ext {

struct PackFile {
    std::string path;   // relative, '/'-separated
    std::string data;
};

struct PackLimits {
    std::size_t files      = 512;
    std::size_t fileBytes  = 16u << 20;
    std::size_t totalBytes = 64u << 20;
};

// The zip's files, sorted by path. False with `err` in words.
bool readPackage(const std::string& zip, std::vector<PackFile>& out, std::string& err, PackLimits lim = {});

// A zip of `files` (deflated, sorted by path, fixed dates): the same files give
// the same bytes, so the same sha256 in the index.
std::string writePackage(std::vector<PackFile> files);

// readPackage, then the manifest at its top for this ORC (parseManifest).
bool checkPackage(const std::string& zip, const std::string& orcVersion, Manifest& m, std::vector<PackFile>& files,
                  std::string& err, PackLimits lim = {});

// Writes `files` into `dir`, which must not exist yet (it is created). False
// with `err`; then whatever was written is removed again.
bool writeFolder(const std::vector<PackFile>& files, const std::string& dir, std::string& err);

// Lower-case hex sha256 of `bytes`, as the index writes it.
std::string sha256Hex(const std::string& bytes);

} // namespace orc::ext
