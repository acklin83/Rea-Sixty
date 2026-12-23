// The Favourites pane of the web settings window. Control for control the ImGui
// pane (SettingsScreen::drawFavourites), with its conditions.
//
// ⇨ ARRANGED AS IN THE MOCKUP FRANK APPROVED (23.12.2026): the switches and the
// two libraries side by side, the line about the libraries under them. A
// library's New / Dup / Del stand beside its list.
//
// What a favourite is called and which plug-ins a slot can hold is
// FavouriteNames' rule, the same the ImGui pane uses.
#include "WebUiForm.h"

#include "../FavouriteNames.h"
#include "../SearchMatch.h"

#include "reaper_plugin.h"
#include "reaper_plugin_functions.h"

#include <cstdio>
#include <string>
#include <vector>

bool reasixty_settingsShowsDevice(int mask);
int  reasixty_pruneDanglingFavourites(bool apply);
bool reasixty_csFavOwnSettings();
void reasixty_setCsFavOwnSettings(bool on);
bool reasixty_bcFavOwnSettings();
void reasixty_setBcFavOwnSettings(bool on);
bool reasixty_uc1AutoInsertCsFav();
void reasixty_setUc1AutoInsertCsFav(bool on);
bool reasixty_csCopyEq();
void reasixty_setCsCopyEq(bool on);
bool reasixty_csCopyDyn();
void reasixty_setCsCopyDyn(bool on);
bool reasixty_csCopyGate();
void reasixty_setCsCopyGate(bool on);
bool reasixty_csCopyFader();
void reasixty_setCsCopyFader(bool on);
bool reasixty_csFavRememberNonCopied();
void reasixty_setCsFavRememberNonCopied(bool on);
bool reasixty_favCopyMappedOnly();
void reasixty_setFavCopyMappedOnly(bool on);
bool reasixty_favMultiUnify();
void reasixty_setFavMultiUnify(bool on);
bool reasixty_favProjectBank();
void reasixty_setFavProjectBank(bool on);
// The base bank (the project's own or the global one).
bool baseCsFav(int slot, std::string& addName, std::string& label);
bool baseBcFav(int slot, std::string& addName, std::string& label);
void favSetCsFav(int slot, const char* addName, const char* label);
void favSetBcFav(int slot, const char* addName, const char* label);
// The named sets, one library for Channel Strips (cs) and one for Bus Compressors.
int  reasixty_favSetCount(bool cs);
bool reasixty_favSetName(bool cs, int idx, std::string& out);
int  reasixty_favSetCreate(bool cs, const char* name);   // the new set's index
void reasixty_favSetRename(bool cs, int idx, const char* name);
void reasixty_favSetDelete(bool cs, int idx);
int  reasixty_favSetDuplicate(bool cs, int idx);         // the new set's index
bool reasixty_favSetGet(bool cs, int setIdx, int slot, std::string& add, std::string& label);
void reasixty_favSetSet(bool cs, int setIdx, int slot, const char* add, const char* label);
bool reasixty_trackAssignedSet(bool cs, MediaTrack* tr, std::string& setName);
void reasixty_assignTrackSet(bool cs, MediaTrack* tr, const char* setName);

namespace uf8::webui {

namespace {

constexpr int kDevUc1 = 0b010;   // as the ImGui panes (SettingsScreen_General.cpp)

// Which bank each library's editor shows: -1 = the base bank, 0.. = a named set.
int g_sel[2] = {-1, -1};   // [0] Channel Strip, [1] Bus Compressor
// The search text of the slot list that is open, and which list it belongs to:
// a list that opens starts with an empty search.
std::string g_search, g_searchFor;

// One library: which bank, New / Dup / Del, the set's name, its eight slots.
void library(Form& f, const uf8::FavouriteNames& names, bool cs)
{
    const std::string dom = cs ? "cs" : "bc";
    int&              sel = g_sel[cs ? 0 : 1];
    const int         setCount = reasixty_favSetCount(cs);
    if (sel >= setCount) sel = setCount - 1;
    if (sel < -1) sel = -1;
    const bool isBase = (sel < 0);

    f.section(cs ? "Channel Strip sets" : "Bus Compressor sets");

    std::string selName;
    if (!isBase) reasixty_favSetName(cs, sel, selName);
    const std::string baseLabel = reasixty_favProjectBank() ? "Base (this project)" : "Base (global)";
    const std::string selId = "sel_" + dom;
    if (f.popup(selId.c_str(), isBase ? baseLabel : selName, "", {}, false, /*field*/ true)) {
        f.choice((selId + ":base").c_str(), "Base Favourites", isBase, [&sel] {
            sel = -1;
            openPopup().clear();
        });
        for (int s = 0; s < setCount; ++s) {
            std::string nm;
            reasixty_favSetName(cs, s, nm);
            f.choice((selId + ":" + std::to_string(s)).c_str(), nm, s == sel, [&sel, s] {
                sel = s;
                openPopup().clear();
            });
        }
    }
    f.popupEnd();
    f.button(("new_" + dom).c_str(), "New", [cs, setCount, &sel] {
        char nm[32];
        snprintf(nm, sizeof(nm), "Set %d", setCount + 1);
        sel = reasixty_favSetCreate(cs, nm);
    }, /*same*/ true);
    if (!isBase) {
        f.button(("dup_" + dom).c_str(), "Dup", [cs, &sel] { sel = reasixty_favSetDuplicate(cs, sel); }, /*same*/ true);
        f.button(("del_" + dom).c_str(), "Del", [cs, &sel] {
            reasixty_favSetDelete(cs, sel);
            if (sel >= reasixty_favSetCount(cs)) sel = reasixty_favSetCount(cs) - 1;
        }, /*same*/ true);
    }
    // A message that picked another bank, or made or dropped a set, has changed
    // what the lines below would read.
    if (f.done()) return;

    if (!isBase)
        f.input(("ren_" + dom).c_str(), "", selName, "set name",
                [cs, sel](const std::string& v) { reasixty_favSetRename(cs, sel, v.c_str()); });

    uf8::FavouriteNames::Pool pool;
    names.pool(cs, pool);

    // Eight slots, each a list with a search field.
    for (int i = 0; i < 8; ++i) {
        std::string a, l;
        if (isBase) {
            if (cs) baseCsFav(i, a, l);
            else    baseBcFav(i, a, l);
        } else {
            reasixty_favSetGet(cs, sel, i, a, l);
        }
        f.text(std::to_string(i + 1), 0, false, 10);
        const std::string slotId = "slot_" + dom + "_" + std::to_string(i);
        const int         selNow = sel;
        auto writeSlot = [cs, isBase, selNow, i](const std::string& add) {
            if (isBase) {
                if (cs) favSetCsFav(i, add.c_str(), add.c_str());
                else    favSetBcFav(i, add.c_str(), add.c_str());
            } else {
                reasixty_favSetSet(cs, selNow, i, add.c_str(), add.c_str());
            }
            openPopup().clear();
        };
        if (f.popup(slotId.c_str(), a.empty() ? std::string("(empty)") : names.display(a, l), "", {}, /*same*/ true,
                    /*field*/ true)) {
            f.input("search", "", g_search, "Search plug-ins\xE2\x80\xA6", [](const std::string& v) { g_search = v; }, nullptr, 0,
                    /*focus*/ true);
            const auto toks = uf8::search::tokensLower(g_search.c_str());
            f.choice((slotId + ":").c_str(), "(empty)", a.empty(), [writeSlot] { writeSlot(""); });
            for (const auto& e : pool) {
                // A token may be in the shown name or in the plug-in's own; every one must be there.
                if (!uf8::search::allTokensCI(toks, e.second + ' ' + e.first)) continue;
                const std::string add = e.first;
                f.choice((slotId + ":" + add).c_str(), e.second, add == a, [writeSlot, add] { writeSlot(add); });
            }
        }
        f.popupEnd();
        if (f.done()) return;
    }
}

// One set for the selected tracks: what they share, or "(mixed)".
void assignCombo(Form& f, bool cs, int nSel, const char* tip)
{
    std::string common;
    bool        first = true, mixed = false;
    for (int i = 0; i < nSel; ++i) {
        MediaTrack* t = GetSelectedTrack(nullptr, i);
        if (!t) continue;
        std::string a;
        const bool        has = reasixty_trackAssignedSet(cs, t, a);
        const std::string v   = has ? a : std::string();
        if (first) {
            common = v;
            first  = false;
        } else if (v != common) {
            mixed = true;
        }
    }
    std::vector<Form::Option> options = {{"(Base Favourites)"}};
    std::vector<std::string>  setNames;
    int cur = (!mixed && common.empty()) ? 0 : -1;
    for (int s = 0; s < reasixty_favSetCount(cs); ++s) {
        std::string nm;
        reasixty_favSetName(cs, s, nm);
        if (!mixed && cur < 0 && common == nm) cur = s + 1;
        options.push_back({nm});
        setNames.push_back(nm);
    }
    // Shown, not to pick: the tracks differ, or they name a set that is gone.
    if (cur < 0) {
        options.push_back({mixed ? std::string("(mixed)") : common, /*off*/ true});
        cur = static_cast<int>(options.size()) - 1;
    }
    f.combo(cs ? "trk_cs" : "trk_bc", cs ? "CS set" : "BC set", cur, options,
            [cs, nSel, setNames](int v) {
                const std::string name = (v <= 0) ? std::string() : setNames[static_cast<size_t>(v - 1)];
                for (int i = 0; i < nSel; ++i)
                    if (MediaTrack* t = GetSelectedTrack(nullptr, i)) reasixty_assignTrackSet(cs, t, name.c_str());
            },
            tip);
}

void describe(Form& f)
{
    if (openPopup() != g_searchFor) {
        g_search.clear();
        g_searchFor = openPopup();
    }
    const uf8::FavouriteNames names;

    f.section("");
    // Favourites that lost their plug-in's mapping: a slot cannot switch a strip
    // without one. Shown only when there is something to clear.
    if (const int dangling = reasixty_pruneDanglingFavourites(/*apply*/ false); dangling > 0) {
        char msg[220];
        snprintf(msg, sizeof(msg),
                 "%d favourite %s at a plug-in with no mapping, usually one that was "
                 "un-learned. Without a mapping it is not a strip, so the slot "
                 "cannot switch to it.",
                 dangling, dangling == 1 ? "points" : "slots point");
        f.warn(msg);
        f.button("prune", "Clear them", [] { reasixty_pruneDanglingFavourites(/*apply*/ true); });
    }
    f.toggle("csown", "Channel Strip: use own settings (vs copy values)", reasixty_csFavOwnSettings(),
             [](bool v) { reasixty_setCsFavOwnSettings(v); });
    f.toggle("bcown", "Bus Compressor: use own settings (vs copy values)", reasixty_bcFavOwnSettings(),
             [](bool v) { reasixty_setBcFavOwnSettings(v); },
             "Copy carries the live values onto the next Favourite; own\n"
             "settings restores each Favourite's own per-channel values.\n"
             "Defaults: Channel Strip copies, Bus Comp uses own.");
    if (reasixty_settingsShowsDevice(kDevUc1))
        f.toggle("autoins", "UC1: EQ / Dyn knob inserts CS Favourite 1 on a track without one", reasixty_uc1AutoInsertCsFav(),
                 [](bool v) { reasixty_setUc1AutoInsertCsFav(v); },
                 "The first turn inserts the favourite and moves nothing,\n"
                 "the next turn edits it. Only the track the UC1 shows.\n"
                 "Nothing happens when slot 1 is empty.");
    // Which Channel-Strip sections carry across in copy mode.
    f.heading("Copy sections (copy mode only):");
    f.toggle("copyeq", "EQ", reasixty_csCopyEq(), [](bool v) { reasixty_setCsCopyEq(v); });
    f.toggle("copydyn", "Dyn", reasixty_csCopyDyn(), [](bool v) { reasixty_setCsCopyDyn(v); }, nullptr, 0, /*same*/ true);
    f.toggle("copygate", "Gate", reasixty_csCopyGate(), [](bool v) { reasixty_setCsCopyGate(v); }, nullptr, 0, /*same*/ true);
    f.toggle("copyfader", "Fader", reasixty_csCopyFader(), [](bool v) { reasixty_setCsCopyFader(v); }, nullptr, 0, /*same*/ true);
    f.toggle("remember", "Favourites remember non-copied sections", reasixty_csFavRememberNonCopied(),
             [](bool v) { reasixty_setCsFavRememberNonCopied(v); });
    f.toggle("mappedonly", "Copy only mapped parameters", reasixty_favCopyMappedOnly(),
             [](bool v) { reasixty_setFavCopyMappedOnly(v); },
             "On: carry only parameters mapped to a UC1 control. Off: also\n"
             "match unmapped parameters by name (can drag plug-in internals\n"
             "like Auto Makeup Gain).");
    f.toggle("unify", "Multi-select: unify sets to focused track", reasixty_favMultiUnify(),
             [](bool v) { reasixty_setFavMultiUnify(v); },
             "On: switching several tracks with different sets re-assigns\n"
             "them all to the focused track's set. Off: each keeps its own.");
    f.toggle("projbank", "This project uses its own Favourites", reasixty_favProjectBank(),
             [](bool v) { reasixty_setFavProjectBank(v); });
    if (f.done()) return;

    library(f, names, /*cs*/ true);
    if (f.done()) return;
    library(f, names, /*cs*/ false);
    if (f.done()) return;

    f.section("Favourite sets", nullptr, /*wide*/ true);
    f.note("Channel-Strip and Bus-Comp sets are separate libraries. "
           "Edit the base Favourites or a named set; assign one CS and "
           "one BC set per track below.");

    // One CS set and one BC set per track.
    f.section("Assign sets to selected tracks", nullptr, /*wide*/ true);
    const int nSel = CountSelectedTracks(nullptr);
    if (nSel <= 0) {
        f.note("Select one or more tracks to assign a CS and/or BC set.");
        return;
    }
    std::string trackNames;
    for (int i = 0; i < nSel; ++i) {
        MediaTrack* t = GetSelectedTrack(nullptr, i);
        if (!t) continue;
        char tn[128] = {0};
        GetTrackName(t, tn, sizeof(tn));
        if (!trackNames.empty()) trackNames += ", ";
        trackNames += tn;
    }
    f.text("Selected (" + std::to_string(nSel) + "): " + trackNames);
    assignCombo(f, /*cs*/ true, nSel, nullptr);
    assignCombo(f, /*cs*/ false, nSel,
                "When assigned, each track's Switch / Cycle / soft-keys use its\n"
                "set's Favourites instead of the base.");
}

} // namespace

UF8_WEBUI_FORM_MODEL(kFavouritesModel, "favourites", describe)

} // namespace uf8::webui
