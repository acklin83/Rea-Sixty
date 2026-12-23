#include "FavouriteNames.h"

#include "PluginMap.h"
#include "UC1PluginMap.h"
#include "UserPluginCatalog.h"

#include <cctype>
#include <unordered_map>

// main.cpp: the base bank (the project's own or the global one) and the named sets.
bool baseCsFav(int slot, std::string& addName, std::string& label);
bool baseBcFav(int slot, std::string& addName, std::string& label);
int  reasixty_favSetCount(bool cs);
bool reasixty_favSetGet(bool cs, int setIdx, int slot, std::string& add, std::string& label);

namespace uf8 {

struct FavouriteNames::Data {
    UserPluginCatalog                            cat;         // a copy: the walk below must not see it change
    std::unordered_map<std::string, std::string> userShort;   // identity → the user's short name
};

namespace {
std::string lower(std::string s)
{
    for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
} // namespace

FavouriteNames::FavouriteNames()
{
    auto d = std::make_shared<Data>();
    d->cat = uf8::user_plugins::get();
    for (const auto& m : d->cat.maps)
        if (!m.match.empty()) d->userShort[m.match] = m.displayShort.empty() ? m.match : m.displayShort;
    d_ = d;
}

std::string FavouriteNames::display(const std::string& add, const std::string& label) const
{
    if (add.empty()) return label.empty() ? add : label;
    const auto u = d_->userShort.find(add);
    if (u != d_->userShort.end()) return u->second;
    if (const auto* pb = uc1::lookupBindingsByKey(uf8::pluginKeyForName(add)); pb && pb->shortName && *pb->shortName)
        return pb->shortName;
    return label.empty() ? add : label;
}

void FavouriteNames::pool(bool cs, Pool& out) const
{
    auto push = [&](const std::string& a, const std::string& shown) {
        if (a.empty() || shown.empty()) return;
        const std::string dl = lower(shown);
        for (auto& e : out)
            if (e.first == a || lower(e.second) == dl) return;
        out.push_back({a, shown});
    };
    // The user's maps of this domain.
    const auto want = cs ? uf8::Domain::ChannelStrip : uf8::Domain::BusComp;
    for (const auto& m : d_->cat.maps)
        if (m.domain == want) push(m.match, display(m.match, m.displayShort));
    // The built-in strips / compressors.
    for (const auto* b : (cs ? uc1::builtinChannelStripBindings() : uc1::builtinBusCompBindings()))
        if (b && b->match) push(b->match, display(b->match, b->shortName ? b->shortName : ""));
    // Anything already favourited (base and sets) that the two above do not cover.
    std::string a, l;
    for (int i = 0; i < 8; ++i) {
        if (cs) baseCsFav(i, a, l);
        else    baseBcFav(i, a, l);
        push(a, display(a, l));
    }
    for (int s = 0; s < reasixty_favSetCount(cs); ++s)
        for (int i = 0; i < 8; ++i) {
            reasixty_favSetGet(cs, s, i, a, l);
            push(a, display(a, l));
        }
}

} // namespace uf8
