#pragma once
//
// ⇨ ORC EXTENSIONS IN A PROFILE (plan .local-docs/orc-extensions-plan.md section 16, M10;
// F10, LP8). What OrcProfile's hook does for the extensions:
//
//   extensions.json                 [{ "id", "version", "origin" }] of every installed one
//   extensions/<id>/settings.json   its settings, without address and secret fields
//                                   (OrcProfile.h, answer A: the computer's links stay)
//
// Import, at start before anything runs: an installed extension gets the profile's
// values over its own (its addresses and secrets stay). One that is not installed
// keeps them in .kept for its next install (ExtInstall.h) and is listed in
// <root>/profile-wanted.json; the Installed page offers it from the sources, or
// says to install it by hand (LP8: a file from no index cannot be fetched).

#include "ExtHost.h"
#include "OrcProfile.h"

#include <string>
#include <vector>

namespace orc::ext {

std::vector<orc::profile::File> exportExtensions(const Host* host, const std::string& root);
std::string importExtensions(const std::vector<orc::profile::File>& files, const std::string& root);

struct Wanted {
    std::string id, version, origin;
};
std::vector<Wanted> profileWanted(const std::string& root);
void dropProfileWanted(const std::string& root);

} // namespace orc::ext
