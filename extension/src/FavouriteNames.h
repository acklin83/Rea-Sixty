#pragma once
//
// What a favourite slot is called and which plug-ins one can hold.
//
// ONE rule for both settings windows (SettingsScreen::drawFavourites and
// src/webui/Model_Favourites.cpp), so the two cannot list different plug-ins or
// name one differently.
//
// Built once per drawn frame / per state: it reads the user's maps once.
// Main thread only.
//
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace uf8 {

class FavouriteNames {
  public:
    FavouriteNames();

    // The short name of a favourite: the user's own short name first, then the
    // built-in plug-in's, then the stored label or the raw identity.
    std::string display(const std::string& add, const std::string& label) const;

    // identity, shown name
    using Pool = std::vector<std::pair<std::string, std::string>>;
    // Every plug-in a set slot can hold: the user's maps of that domain first
    // (their short name wins), then the built-in strips / compressors, then
    // anything already favourited. No identity twice and no name twice,
    // whatever its case: a learned "4k E" stands for the built-in "4K E".
    void pool(bool cs, Pool& out) const;

  private:
    struct Data;
    std::shared_ptr<const Data> d_;
};

} // namespace uf8
