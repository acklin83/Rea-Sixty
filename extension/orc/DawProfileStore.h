#pragma once
//
// ⇨ THE DAW PROFILES ORC KNOWS (ORC DAW Bridge plan, block E1, step C; Frank
// 04.12.2026). The factory profiles (DawProfiles.h) never change. A user's own
// profile is a copy of one: its name, its program, and the keys where it differs
// from the factory profile it came from, nothing else. Its keys belong to the
// profile, not to a DAW slot, so two slots with the same profile share them.
//
// Kept in <supportDir>/daw-profiles.json. Every reader gets a finished profile
// (factory + the own keys) as a shared pointer: the UF8's device thread and the
// loop read it while the settings page changes it, and nobody holds the lock.

#include "DawProfiles.h"

#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace orc::daw {

struct ProfileInfo {
    std::string name;
    std::string base;   // the factory profile it came from; = name for a factory one
    std::string app;
    bool        own = false;
};

class ProfileStore {
  public:
    // Reads the file (missing = no own profiles). `path` "" keeps everything in memory (tests).
    void load(const std::string& path);

    std::shared_ptr<const Profile> find(const std::string& name) const;
    // The factory profile an own one came from (itself for a factory one).
    std::shared_ptr<const Profile> base(const std::string& name) const;
    std::vector<ProfileInfo> list() const;   // factory first, then own, each in its order

    // ⇨ EDITS: own profiles only; an action must be one of the profile's commands. Each returns "" or what was wrong, and saves.
    // `key`: "s<bank>.<key>" for a soft key (bank 0-5, key 0-7), "g<id>" for a
    // global key (UF8 id, decimal).
    std::string duplicate(const std::string& from, const std::string& name);
    std::string rename(const std::string& from, const std::string& to);
    std::string remove(const std::string& name);
    std::string setApp(const std::string& name, const std::string& app);
    std::string setAction(const std::string& name, const std::string& key, const std::string& action);
    std::string setLabel(const std::string& name, const std::string& key, const std::string& label);
    std::string reset(const std::string& name, const std::string& key);   // back to the factory key
    // Whether an own profile's key differs from its factory profile.
    bool changed(const std::string& name, const std::string& key) const;

    std::string lastError() const;

  private:
    struct Own {
        std::string name, base, app;
        std::map<std::string, ProfileKey> keys;   // only what differs
    };
    std::shared_ptr<const Profile> build_(const Own& o) const;
    void rebuild_();
    std::string save_();
    Own*       own_(const std::string& name);
    const Profile* factory_(const std::string& name) const;

    mutable std::mutex mx_;
    std::string        path_;
    std::vector<Own>   own_list_;
    std::map<std::string, std::shared_ptr<const Profile>> built_;
    std::string        err_;
};

ProfileStore& profiles();

// The profile a slot names ("daw" in its hello), nullptr for one ORC does not have.
inline std::shared_ptr<const Profile> findProfile(const std::string& name) { return profiles().find(name); }

} // namespace orc::daw
