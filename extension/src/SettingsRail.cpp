//
// The settings window's rail and its search index, for the web settings window
// (webui/WebUiPages.cpp): the thirteen panes in their order, and every setting
// the search field finds, with the pane and the heading it lives under.
//
// (Until stage 7 of the GUI rebuild, 24.12.2026, this was part of
// MixerWindow.cpp, the ReaImGui settings window, which drew its rail and its
// result list from the same two tables. The last commit with that window is
// 4b4c03ff.)
//
// Nothing of the extension is needed here but the two answers declared below,
// so tools/webui_demo and tests/test_webui_panes link this file as it is: the
// rail and the search hits they show are the extension's own.
//
#include "SearchMatch.h"

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

// Device filter — true when a control scoped to `mask` should be drawn at all.
// See main.cpp's g_devicesSeen: the gate is "ever attached to this machine",
// not "connected right now".
bool reasixty_settingsShowsDevice(int mask);
bool reasixty_rmeAvailable();   // ORC is set up (its rme.json is there)

namespace uf8 {

namespace {

// Left-rail navigation. Settings only — Mixer entry was removed
// 2026-05-14 after the worktree-mixer-standalone experiment was
// reverted; the Plugin Mixer view will land later as its own
// dedicated window, not as a tab in here.
// Rail ORDER is set by kRail below, not by this enum. The active tab now
// persists as RailEntry::id (a stable lowercase string), so adding or
// renumbering a section no longer repoints anybody's saved "last tab"
// (settings_last_tab, written and read in webui/WebUi.cpp). Frank 2026-08-09.
enum Section : int {
    kSecDevices = 0,
    kSecAppearance,
    kSecBindings,
    kSecModes,
    kSecFxLearn,
    kSecFavourites,
    kSecSelectionSets,
    kSecParameterGroups,
    kSecExchange,
    kSecManual,
    kSecAbout,
    kSecBehaviour,
    kSecStickyPot,
};

struct RailEntry {
    const char* label;
    // Stable id written to ExtState as the "last tab". Never change one of
    // these once shipped — a user's saved tab is matched against it.
    const char* id;
    Section     section;
    bool        separatorBefore;
};

constexpr RailEntry kRail[] = {
    { "Devices",         "devices",         kSecDevices,        false },
    { "Appearance",      "appearance",      kSecAppearance,     false },
    { "Behaviour",       "behaviour",       kSecBehaviour,      false },
    { "Bindings",        "bindings",        kSecBindings,       false },
    { "Modes",           "modes",           kSecModes,          false },
    { "FX Learn",        "fxlearn",         kSecFxLearn,        false },
    { "Favourites",      "favourites",      kSecFavourites,     false },
    { "Selection Sets",  "selectionsets",   kSecSelectionSets,  false },
    { "Sticky Pot",      "stickypot",       kSecStickyPot,      false },
    { "Parameter Groups","parametergroups", kSecParameterGroups,false },
    { "Exchange",        "exchange",        kSecExchange,       true },
    { "Manual",          "manual",          kSecManual,         false },
    { "About",           "about",           kSecAbout,          false },
};

// Section ⇄ stable id. Thirteen entries, scanned on a rail click and on
// window open — a linear scan is the whole implementation.
const char* railIdFor(int section)
{
    for (const RailEntry& e : kRail)
        if (e.section == section) return e.id;
    return kRail[0].id;
}

// ---- Rail search ----------------------------------------------------------
// A filter field sits above the pane list. Empty query → the rail renders
// exactly as it always did. Non-empty → the pane list is replaced by a result
// list; clicking a result selects that result's pane (persisted through the
// normal persistSelected path) and asks it to scroll to the owning heading.
//
// Every label below is copied verbatim out of SettingsScreen.cpp — the index
// is a mirror of the code, not a description of it. All thirteen panes are
// indexed control by control. They were not at first, and "rme" (Modes → REC →
// Enable RME / TotalReaper integration) found nothing, so the scope note that
// used to sit here was wrong in practice. Still headings-only: the per-slot and
// per-plug-in rows (Favourite slots, FX-Learn maps, Selection-Set slots), which
// are user data rather than settings and change under the index.
//
// A result row is TWO lines — the setting, then "Pane › Section" a size down.
// One line could only ever fit the label at 160 px, which made two hits from
// two different panes indistinguishable. Frank 2026-08-10.
// Device scope of a setting. Same bit order as bindings::builtinDeviceMask() and
// main.cpp's kSeenUf8/Uc1/Uf1, so nothing has to be translated between the three
// places that scope things by surface.
constexpr uint8_t kDevUf8 = 0b001;
constexpr uint8_t kDevUc1 = 0b010;
constexpr uint8_t kDevUf1 = 0b100;
constexpr uint8_t kDevAll = 0b111;

struct SearchEntry {
    const char* label;    // the control's own label
    Section     section;  // pane it lives in
    const char* group;    // section heading inside that pane ("" = pane-level)
    // Which surfaces this setting applies to. Defaulted, so the ~100 universal
    // rows below stay three-element aggregates and only the device-specific
    // ones carry a fourth field. A result whose devices are all absent is
    // filtered out of the result list, exactly as the pane hides the control —
    // otherwise search would be a back door onto a setting that isn't drawn.
    uint8_t     dev = kDevAll;
    // Only where ORC is set up (reasixty_rmeAvailable), like the control.
    bool        needsOrc = false;
};

constexpr SearchEntry kSearchIndex[] = {
    // -- Appearance ---------------------------------------------------------
    { "Show MCP Inserts overlay",              kSecAppearance, "On-screen" },
    { "Show focused-track panel",              kSecAppearance, "On-screen" },
    { "Show mode-change banner",               kSecAppearance, "On-screen" },
    { "CS colour",                             kSecAppearance, "On-screen" },
    { "BC colour",                             kSecAppearance, "On-screen" },
    { "Selected FX colour",                    kSecAppearance, "On-screen" },
    { "Fill opacity",                          kSecAppearance, "On-screen" },
    { "Border opacity",                        kSecAppearance, "On-screen" },
    { "Inserts row height",                    kSecAppearance, "On-screen" },
    { "Inserts top offset",                    kSecAppearance, "On-screen" },
    { "SEL LED follows REAPER track colour",   kSecAppearance, "Surface display" },
    { "Colour bar names the send / receive source track",
                                               kSecAppearance, "Surface display" },
    { "Long track-name handling",              kSecAppearance, "Surface display" },
    { "Theme",                                 kSecAppearance, "Theme" },
    { "Accent colour",                         kSecAppearance, "Theme" },
    { "Font Size",                             kSecAppearance, "Font Size" },
    { "Spelling",                              kSecAppearance, "Spelling" },
    { "Reopen on last tab viewed",             kSecAppearance, "Settings window" },
    // -- Devices ------------------------------------------------------------
    { "Connected devices",                     kSecDevices, "Connected devices" },
    { "Show settings for devices you don't have",
                                               kSecDevices, "Connected devices" },
    { "Second UF8",                            kSecDevices, "Connected devices", kDevUf8 },
    { "Take the UF1 over from ORC",            kSecDevices, "Connected devices", kDevUf1, true },
    { "Forget devices that aren't connected",
                                               kSecDevices, "Connected devices" },
    // Drawn as "  LEDs" / "  LCDs" — the two leading spaces are layout
    // indent, not part of the name.
    { "LEDs",                                  kSecDevices, "Brightness" },
    { "LCDs",                                  kSecDevices, "Brightness" },
    { "Sleep the surfaces when idle",          kSecDevices, "Sleep" },
    // Drawn as "  After" — the leading spaces are indent, not part of the name.
    { "After",                                 kSecDevices, "Sleep" },
    { "GR meter source",                       kSecDevices, "Metering" },
    { "Combine GR across plug-ins (UF8 strips)", kSecDevices, "Metering", kDevUf8 },
    { "Combine GR across plug-ins (UC1 Comp)", kSecDevices, "Metering", kDevUc1 },
    { "UF1 soft-key LEDs = BC gain reduction", kSecDevices, "Metering", kDevUf1 },
    // Drawn as "  Full scale" / "  Steps per LED" — leading spaces are indent.
    { "Full scale",                            kSecDevices, "Metering", kDevUf1 },
    { "Steps per LED",                         kSecDevices, "Metering", kDevUf1 },
    { "UC1 Input",                             kSecDevices, "Metering", kDevUc1 },
    { "UC1 Output",                            kSecDevices, "Metering", kDevUc1 },
    { "UF8 Strips",                            kSecDevices, "Metering", kDevUf8 },
    { "Copy Input to Output",                  kSecDevices, "Metering", kDevUc1 },
    { "Shift activates Fine mode (V-Pots / encoders, not faders)",
                                               kSecDevices, "V-Pot / encoder feel" },
    { "Fine mode steps JSFX sliders by their native increment",
                                               kSecDevices, "V-Pot / encoder feel" },
    { "UF8 V-Pot speed",                       kSecDevices, "V-Pot / encoder feel", kDevUf8 },
    { "UF8 Fine factor",                       kSecDevices, "V-Pot / encoder feel", kDevUf8 },
    { "UC1 encoder speed",                     kSecDevices, "V-Pot / encoder feel", kDevUc1 },
    { "UC1 Fine factor",                       kSecDevices, "V-Pot / encoder feel", kDevUc1 },
    { "UF1 V-Pot speed",                      kSecDevices, "V-Pot / encoder feel", kDevUf1 },
    { "UF1 Fine factor",                       kSecDevices, "V-Pot / encoder feel", kDevUf1 },
    { "Virtual notch zone",                    kSecDevices, "V-Pot / encoder feel" },
    { "Notch fine step",                       kSecDevices, "V-Pot / encoder feel" },
    { "Notch hold",                            kSecDevices, "V-Pot / encoder feel" },
    { "BC VU meter (0/4/8/12/16/20 dB)",       kSecDevices, "UC1 GR calibration", kDevUc1 },
    { "CS DYN GR LEDs (3/6/10/14/20 dB)",      kSecDevices, "UC1 GR calibration", kDevUc1 },
    // -- Behaviour ----------------------------------------------------------
    { "TCP follows UF8 selection",             kSecBehaviour, "Tracks", kDevUf8 },
    { "Surface mirrors:",                      kSecBehaviour, "Tracks" },
    { "Pinned tracks survive banking",         kSecBehaviour, "Tracks" },
    { "VCA spill shows hidden tracks",         kSecBehaviour, "Tracks" },
    { "Touch selects channel",                 kSecBehaviour, "Tracks" },
    { "Track selection follows parameter change",
                                               kSecBehaviour, "Tracks" },
    { "Selection mode resets to Normal on startup",
                                               kSecBehaviour, "Tracks" },
    { "Show Master as Track 0 on UC1",         kSecBehaviour, "Master track", kDevUc1 },
    { "Pinned Master",                         kSecBehaviour, "Master track" },
    { "Don't show offline FX",                 kSecBehaviour, "Plug-ins" },
    { "Wrap Plug-in Cycle",                    kSecBehaviour, "Plug-ins" },
    { "SSL Strip Mode follows focused plug-in window",
                                               kSecBehaviour, "Plug-ins" },
    { "Plug-in GUI follows active Instance",   kSecBehaviour, "Plug-ins" },
    { "UF1 PLUG-IN key opens the plug-in GUI", kSecBehaviour, "Plug-ins", kDevUf1 },
    { "UF1 follows UF8 SSL Strip Mode",        kSecBehaviour, "Plug-ins", kDevUf1 },
    { "Auto-engage UF8 Plug-in Mode for UF8-mapped plug-ins",
                                               kSecBehaviour, "Plug-ins", kDevUf8 },
    { "Pin plug-in GUI position",              kSecBehaviour, "Plug-ins" },
    { "Pin FX-chain GUI position",             kSecBehaviour, "Plug-ins" },
    { "Parameter change switches soft-key bank",
                                               kSecBehaviour, "Soft-keys" },
    { "Engage a fixed soft-key bank at startup",
                                               kSecBehaviour, "Soft-keys" },
    { "Use current hardware bank",             kSecBehaviour, "Soft-keys" },
    { "UF1",                                   kSecBehaviour, "UF1", kDevUf1 },
    { "Start the UF1 in a fixed view",         kSecBehaviour, "UF1", kDevUf1 },
    { "Announce the soft-key bank on the time display",
                                               kSecBehaviour, "UF1", kDevUf1 },
    { "Alt/Option + fader drag \xE2\x86\x92 snap back to original on release",
                                               kSecBehaviour, "Keyboard" },
    { "Lane steps skip comp lanes",            kSecBehaviour, "Fixed lanes" },
    { "UF8 Lanes mode shows the Lanes bank",   kSecBehaviour, "Fixed lanes" },
    { "Scrub while painting",                  kSecBehaviour, "Fixed lanes" },
    { "Play the stroke after painting",        kSecBehaviour, "Fixed lanes" },
    { "Snap cuts to the grid",                 kSecBehaviour, "Fixed lanes" },
    { "Played before and after the stroke",    kSecBehaviour, "Fixed lanes" },
    { "Cut lead-in",                           kSecBehaviour, "Fixed lanes" },
    { "Press on a surface selects it in Bindings", kSecBehaviour, "Bindings" },
    { "Keyboard Shift acts as Shift modifier", kSecBehaviour, "Keyboard" },
    { "Keyboard Cmd (\xE2\x8C\x98) acts as Cmd modifier",
                                               kSecBehaviour, "Keyboard" },
    { "Keyboard Ctrl acts as Ctrl modifier",   kSecBehaviour, "Keyboard" },
    // -- Remaining panes: headings only -------------------------------------
    { "Bindings",                              kSecBindings,        "" },
    { "Layers switch Quicks only",             kSecBindings,        "" },
    { "Modes",                                 kSecModes,           "" },
    { "AUTO",                                  kSecModes,           "" },
    { "FX / Cycle",                            kSecModes,           "" },
    { "REC",                                   kSecModes,           "" },
    { "NAV",                                   kSecModes,           "" },
    { "Nudge",                                 kSecModes,           "" },
    { "Dynamount",                             kSecModes,           "" },
    { "DynaMount presets",                     kSecModes,           "Dynamount" },
    { "OBS",                                   kSecModes,           "" },
    { "FX Learn",                              kSecFxLearn,         "" },
    // The three modifier-layer flags moved out of Behaviour → Keyboard into
    // the FX Learn pane (2026-08-09), so they are indexed control-deep even
    // though the rest of that pane is not — a setting that changed home is
    // the one a user is most likely to go looking for. Frank 2026-08-09.
    { "Hold Option for the FX-Learn Option layer",
                                               kSecFxLearn, "Modifier layers" },
    { "Hold Control for the FX-Learn Control layer",
                                               kSecFxLearn, "Modifier layers" },
    { "Hold Control+Option for the combined FX-Learn layer",
                                               kSecFxLearn, "Modifier layers" },
    { "Favourites",                            kSecFavourites,      "" },
    { "Selection Sets",                        kSecSelectionSets,   "" },
    { "Sticky Pot",                            kSecStickyPot,       "" },
    { "Sticky Pot active",                     kSecStickyPot,       "" },
    { "Parameter Groups",                      kSecParameterGroups, "" },
    { "Exchange",                              kSecExchange,        "" },
    { "Mapping Exchange",                      kSecExchange,        "" },
    { "Manual",                                kSecManual,          "" },
    { "About",                                 kSecAbout,           "" },
    { "Versions",                              kSecAbout,           "" },
    // The nine older panes were indexed by section heading only, which meant a
    // setting like "Enable RME / TotalReaper integration" was unreachable —
    // Frank typed "rme" and got nothing. Their checkbox / radio / combo labels
    // now sit here too. Still headings-only for the per-slot and per-plug-in
    // rows (Favourite slots, FX-Learn maps, Selection-Set slots): those are
    // user data, not settings, and they change under us.
    // -- Bindings --
    { "Scroll banks:",                                     kSecBindings, "" },
    { "Bank follows REAPER selection",                     kSecBindings, "" },
    { "Layer type",                                        kSecBindings, "" },
    { "MIDI CC",                                           kSecBindings, "" },
    { "Focus Set scope:",                                  kSecBindings, "" },
    { "UF1 Extender - 9th fader of the UF8 bank",          kSecBindings, "Focus Set scope", kDevUf8 },
    { "UF8 sends follow the UF1 Focus Set track",          kSecBindings, "Focus Set scope", kDevUf8 },
    { "Reset this layer to factory defaults",              kSecBindings, "" },
    // -- Modes --
    { "Show only tracks armed for automation writing",     kSecModes, "AUTO" },
    { "Selection-Set Auto-Mode:",                          kSecModes, "AUTO" },
    { "Focus-Set Auto-Mode:",                              kSecModes, "AUTO" },
    { "V-Pot push opens active FX as:",                    kSecModes, "FX / Cycle" },
    { "Enable RME / TotalReaper integration",              kSecModes, "REC" },
    { "V-Pot rotation \xE2\x86\x92 Preamp gain \xC2\xB1" "1 dB",
                                                           kSecModes, "REC", kDevUf8 },
    { "Encoder 2 rotation \xE2\x86\x92 Preamp gain \xC2\xB1" "1 dB",
                                                           kSecModes, "REC", kDevUc1 },
    { "Above-fader V-Pot rotation \xE2\x86\x92 Preamp gain \xC2\xB1" "1 dB",
                                                           kSecModes, "REC", kDevUf1 },
    { "Auto-follow playhead / edit cursor",                kSecModes, "NAV" },
    // The per-surface table: one row per question, one column per surface.
    { "Shows",                                             kSecModes, "NAV" },
    { "Encoder drives Nav",                                kSecModes, "NAV" },
    { "Plain push",                                        kSecModes, "NAV" },
    { "Shift + push",                                      kSecModes, "NAV" },
    { "Long-press",                                        kSecModes, "NAV" },
    { "Lower-row format:",                                 kSecModes, "NAV" },
    { "Region press (UF8 top-soft-key):",                  kSecModes, "NAV", kDevUf8 },
    { "Playhead nudge step",                               kSecModes, "Nudge" },
    { "Amount per detent",                                 kSecModes, "Nudge" },
    // -- FX Learn --
    { "Quick-Learn skip list",                             kSecFxLearn, "" },
    { "EQ Graph on the UF1",                               kSecFxLearn, "UF1 layer", kDevUf1 },
    { "Fill from UC1",                                     kSecFxLearn, "UF1 layer" },
    { "Unbind all",                                        kSecFxLearn, "UF1 layer" },
    // -- Favourites --
    { "Copy only mapped parameters",                       kSecFavourites, "" },
    { "Favourites remember non-copied sections",           kSecFavourites, "" },
    { "This project uses its own Favourites",              kSecFavourites, "" },
    { "Clear them (favourites with no mapping)",            kSecFavourites, "" },
    { "Multi-select: unify sets to focused track",         kSecFavourites, "" },
    { "Channel Strip: use own settings (vs copy values)",  kSecFavourites, "" },
    { "Bus Compressor: use own settings (vs copy values)", kSecFavourites, "" },
    { "UC1: EQ / Dyn knob inserts CS Favourite 1 on a track without one", kSecFavourites, "", kDevUc1 },
    // -- Parameter Groups --
    { "Multi-Select acts as temporary Parameter Group",    kSecParameterGroups, "" },
    { "Group key colour",                                  kSecParameterGroups, "" },
};

// Breadcrumb separator, shared by the tooltip trail and a row's second line.
constexpr const char kCrumbSep[] = " \xE2\x80\xBA ";   // " › "

// "Devices › Metering › GR meter source" — the full trail, used for matching
// and for the hover tooltip. The pane name always leads; the heading is
// dropped when it would only repeat the label (pane-level entries).
std::string searchBreadcrumb(const SearchEntry& e, bool withGroup)
{
    const char* pane = kRail[0].label;
    for (const RailEntry& r : kRail)
        if (r.section == e.section) { pane = r.label; break; }
    const char* kSep = kCrumbSep;
    std::string s = pane;
    if (withGroup && e.group && *e.group
        && std::strcmp(e.group, e.label) != 0) {
        s += kSep;
        s += e.group;
    }
    if (std::strcmp(e.label, pane) != 0) {
        s += kSep;
        s += e.label;
    }
    return s;
}

// The second line of a result row: "Modes \xE2\x80\xBA REC", or just the pane
// when the entry is the heading itself. The label goes on line one, so it is
// deliberately NOT repeated here.
std::string searchParentTrail(const SearchEntry& e)
{
    const char* pane = kRail[0].label;
    for (const RailEntry& r : kRail)
        if (r.section == e.section) { pane = r.label; break; }
    std::string s = pane;
    if (e.group && *e.group && std::strcmp(e.group, e.label) != 0) {
        s += kCrumbSep;
        s += e.group;
    }
    return s;
}

} // namespace

// ── For the web settings window (webui/WebUi.cpp) ────────────────────────────
// The two tables above, row by row.
void settingsRailForWeb(void (*row)(const char* label, const char* id, bool separatorBefore, void* user), void* user)
{
    for (const RailEntry& e : kRail) row(e.label, e.id, e.separatorBefore, user);
}

// The hits for `query` as the rail lists them: the label, the line under it, the
// whole trail (the tooltip) and the id of the pane it lives in. The filter and
// the matcher are the result list's own.
void settingsSearchForWeb(const char* query,
                          void (*hit)(const char* label, const char* second, const char* crumb, const char* paneId,
                                      const char* group, void* user),
                          void* user)
{
    // The additive matcher every settings search field uses (SearchMatch.h).
    const std::vector<std::string> toks = uf8::search::tokensLower(query);
    if (toks.empty()) return;
    for (const SearchEntry& s : kSearchIndex) {
        if (!reasixty_settingsShowsDevice(s.dev)) continue;
        if (s.needsOrc && !reasixty_rmeAvailable()) continue;
        const std::string crumb = searchBreadcrumb(s, /*withGroup*/ true);
        if (!uf8::search::allTokensCI(toks, crumb)) continue;
        const std::string second = searchParentTrail(s);
        hit(s.label, second.c_str(), crumb.c_str(), railIdFor(s.section), s.group, user);
    }
}

} // namespace uf8