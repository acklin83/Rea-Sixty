//
// Plug-in identity by KEY, never by name (Frank 2026-12-09: "wieso kannst du die
// plugins nicht eindeutig zuweisen?"). Pins:
//   - pluginKeyFrom: the key built from what REAPER reported live on 2026-12-09
//     (fx_type / fx_ident / au_ids), format by format.
//   - the built-ins answer to their VST3 class ids and to nothing else: not the
//     AU of the same strip (VST3 parameter tables, forum + Frank 2026-12-09),
//     not another maker's SSL emulation.
//   - pluginKeyForName (favourites keep names): exact names only.
//   - the catalog: an older map without a key goes to ONE plug-in, exact
//     evidence first (captured factory name, then the plug-in's own name), the
//     old part-of-the-name rule last; never copied; a built-in key is never
//     taken; a save never refuses.
//
// Build: part of the reaper_uf8 CMake project (test_plugin_key target).
//

// parse_ / serialize_ are file-local, so the translation unit is pulled in
// whole (same as test_user_catalog_uf1). REAPERAPI_IMPLEMENT defines the API
// pointers here; only GetResourcePath is set, so save() writes into a scratch
// folder and never into REAPER's.
// TestScratch.h pulls in <random>: it has to come BEFORE the REAPER/SWELL
// headers, which define min/max as macros on Linux (linux-build-fixes).
#include "TestScratch.h"
#define REAPERAPI_IMPLEMENT
#include "UserPluginCatalog.cpp"

namespace uc1 {
bool linkIdxIsButton(int linkIdx, bool /*busComp*/) { return (linkIdx % 2) == 1; }
}

#include <cstdio>
#include <cstdlib>
#include <string>

#define EXPECT(cond) do {                                              \
    if (!(cond)) {                                                     \
        std::fprintf(stderr, "FAIL %s:%d  %s\n", __FILE__, __LINE__,   \
                     #cond);                                           \
        std::exit(1);                                                  \
    }                                                                  \
} while(0)

using namespace uf8;
using namespace uf8::user_plugins;

static std::string g_scratch;
static const char* scratchResourcePath() { return g_scratch.c_str(); }

static const char* shortOf(std::string_view key)
{
    const PluginMap* m = lookupBuiltinByKey(key);
    return m ? m->displayShort : "";
}

int main()
{
    g_scratch = testscratch::makeDir("rs_plugin_key_");
    EXPECT(!g_scratch.empty());
    GetResourcePath = scratchResourcePath;

    // --- pluginKeyFrom, per format, as REAPER reported it -------------------
    EXPECT(pluginKeyFrom("VST3",
        "/Library/Audio/Plug-Ins/VST3/SSL 4K E.vst3<362400625{56535453344B4573736C20346B206500", "")
        == "VST3:56535453344B4573736C20346B206500");
    // Same class id from another folder / machine: same key.
    EXPECT(pluginKeyFrom("VST3",
        "C:\\Program Files\\Common Files\\VST3\\SSL 4K E.vst3<1{56535453344B4573736C20346B206500}", "")
        == "VST3:56535453344B4573736C20346B206500");
    EXPECT(pluginKeyFrom("AU", "Universal Audio (UADx): UADx SSL E Channel Strip",
                         "1635083896 1429422679 1430340728")
        == "AU:1635083896 1429422679 1430340728");
    EXPECT(pluginKeyFrom("CLAP", "com.FabFilter.preset-discovery.Pro-C.2", "")
        == "CLAP:com.FabFilter.preset-discovery.Pro-C.2");
    EXPECT(pluginKeyFrom("JS", "DocShadrach/The_Analog_Molecule_Deluxe.jsfx", "")
        == "JS:DocShadrach/The_Analog_Molecule_Deluxe.jsfx");
    EXPECT(pluginKeyFrom("VST3i", "/x/Synth.vst3<5{ABCD}", "") == "VST3:ABCD");
    EXPECT(pluginKeyFrom("VST", "/x/reaeq.vst.dylib<1919247729", "") == "VST:1919247729");
    EXPECT(pluginKeyFrom("", "anything", "").empty());
    EXPECT(pluginKeyFrom("VST3", "", "").empty());

    // --- the eight built-ins, by VST3 class id ------------------------------
    EXPECT(std::string(shortOf("VST3:56535453344B4273736C20346B206200")) == "4K B");
    EXPECT(std::string(shortOf("VST3:56535453344B4573736C20346B206500")) == "4K E");
    EXPECT(std::string(shortOf("VST3:56535453344B4773736C20346B206700")) == "4K G");
    EXPECT(std::string(shortOf("VST3:5653544E43533273736C206E61746976")) == "CS 2");
    EXPECT(std::string(shortOf("VST3:5653544E42433273736C206E61746976")) == "BC 2");
    EXPECT(std::string(shortOf("VST3:5653543336304C73736C20333630206C")) == "Link");
    EXPECT(std::string(shortOf("VST3:5653543336304273736C20333630206C")) == "L-BC");
    EXPECT(std::string(shortOf("VST3:56535448636C636861727269736F6E20")) == "32C");
    // ⛔ The AU of the 4K E is NOT the built-in: its parameters are counted
    // differently, the VST3 table would drive the wrong ones.
    EXPECT(lookupBuiltinByKey("AU:1635083896 1395936069 1397967950") == nullptr);
    // Another maker's SSL emulation, and names, never hit a built-in.
    EXPECT(lookupBuiltinByKey("AU:1635083896 1429422679 1430340728") == nullptr);
    EXPECT(lookupBuiltinByKey("4K E") == nullptr);
    EXPECT(lookupBuiltinByKey("VST3: SSL Native Channel Strip 2 (SSL)") == nullptr);
    EXPECT(lookupBuiltinByKey("") == nullptr);

    // --- favourites keep names: exact names only ----------------------------
    const std::string k4kE = "VST3:56535453344B4573736C20346B206500";
    const std::string kCs2 = "VST3:5653544E43533273736C206E61746976";
    EXPECT(pluginKeyForName("4K E") == k4kE);                 // pre-key favourite
    EXPECT(pluginKeyForName("VST3: 4K E") == k4kE);
    EXPECT(pluginKeyForName("Channel Strip 2") == kCs2);      // pre-key favourite
    EXPECT(pluginKeyForName("VST3: SSL Native Channel Strip 2 (SSL)") == kCs2);
    EXPECT(pluginKeyForName("UADx SSL E Channel Strip").empty());
    EXPECT(pluginKeyForName("Lindell 80 Channel Strip 2").empty());
    notePluginInstance("VST3: UADx 1176 Rev A Compressor (Universal Audio (UADx))",
                       "VST3:ABCDEF019182FAEB5541447855333956");
    EXPECT(pluginKeyForName("VST3: UADx 1176 Rev A Compressor (Universal Audio (UADx))")
           == "VST3:ABCDEF019182FAEB5541447855333956");
    EXPECT(pluginKeyForName("UADx 1176").empty());            // a part is not the name

    // --- the catalog: an older file, no keys --------------------------------
    static const char* kOld = R"JSON({
  "format_version": 18,
  "plugins": [
    { "match": "Pro-C", "domain": "BusComp", "displayShort": "PROC" },
    { "match": "32Classic Channel Strip", "domain": "ChannelStrip", "displayShort": "MY32" },
    { "match": "EchoBoy", "domain": "None", "uf8Mode": true, "displayShort": "ECHO" },
    { "match": "Delta 16", "domain": "None", "uf8Mode": true, "displayShort": "D16",
      "original_name": "VST3: SSL Delta Control 16 (SSL) (mono)" }
  ]
})JSON";
    {
        UserPluginCatalog c{};
        EXPECT(parse_(kOld, c));
        EXPECT(c.maps.size() == 4);
        for (const auto& m : c.maps) {
            EXPECT(m.pluginKey.empty());
            EXPECT(m.legacyMatch == m.match);   // waits with its old name rule
        }
        setAll(c);
    }
    EXPECT(hasMapsWithoutKey());
    EXPECT(lookupOwnedByKey("CLAP:com.FabFilter.Pro-C.2") == nullptr);

    // The old part-of-the-name rule, for a map with nothing better to go by.
    EXPECT(adoptForInstance("CLAP:com.FabFilter.Pro-C.2", "CLAP: Pro-C 2 (FabFilter)"));
    const UserPluginMap* proc = lookupOwnedByKey("CLAP:com.FabFilter.Pro-C.2");
    EXPECT(proc && proc->match == "Pro-C" && proc->displayShort == "PROC");
    EXPECT(proc->originalName == "CLAP: Pro-C 2 (FabFilter)");   // now captured
    EXPECT(lookupByKey("CLAP:com.FabFilter.Pro-C.2") != nullptr);
    EXPECT(!adoptForInstance("CLAP:com.FabFilter.Pro-C.2", "CLAP: Pro-C 2 (FabFilter)"));
    // ⛔ ONE map, ONE plug-in: the VST3 of the same product is another plug-in
    // (other parameter numbers) and gets no copy.
    EXPECT(!adoptForInstance("VST3:FFPROC2", "VST3: Pro-C 2 (FabFilter)"));
    EXPECT(lookupOwnedByKey("VST3:FFPROC2") == nullptr);

    // Exact evidence beats the part-of-the-name rule: with exact-only first,
    // "EchoBoy Jr." does not get the map "EchoBoy", whichever track came first.
    EXPECT(!adoptForInstance("VST3:EBJR", "VST3: EchoBoy Jr. (Soundtoys)", false));
    EXPECT(adoptForInstance("VST3:EB", "VST3: EchoBoy (Soundtoys)", false));
    EXPECT(!adoptForInstance("VST3:EBJR", "VST3: EchoBoy Jr. (Soundtoys)", true));
    EXPECT(lookupOwnedByKey("VST3:EB") && lookupOwnedByKey("VST3:EB")->displayShort == "ECHO");

    // A captured factory name is decisive: another plug-in whose name merely
    // contains the map's name does not get it, the named one does.
    EXPECT(!adoptForInstance("VST3:OTHER", "VST3: SSL Delta 16 Something (SSL)", true));
    EXPECT(adoptForInstance("VST3:D16", "VST3: SSL Delta Control 16 (SSL) (mono)", false));

    // ⛔ An old map whose name now belongs to a built-in (the 32C, built in
    // since 2026-09-11) never takes the built-in's key: the built-in wins, the
    // old map sleeps, and NOTHING blocks saving (forum #643).
    EXPECT(!adoptForInstance("VST3:56535448636C636861727269736F6E20",
                             "VST3: Harrison 32Classic Channel Strip (Harrison Audio)"));
    EXPECT(lookupOwnedByKey("VST3:56535448636C636861727269736F6E20") == nullptr);
    EXPECT(save() == SaveResult::Ok);

    // A plug-in no old rule fits: no map.
    EXPECT(!adoptForInstance("VST3:0000", "VST3: Something Else (Acme)"));

    // --- keys survive the round trip ----------------------------------------
    {
        UserPluginCatalog back{};
        EXPECT(parse_(serialize_(get()), back));
        int keyed = 0;
        for (const auto& m : back.maps) if (!m.pluginKey.empty()) ++keyed;
        EXPECT(keyed == 3);
    }

    // --- one map per name, even for two plug-ins with one name --------------
    EXPECT(uniqueMatch("Pro-C") != "Pro-C");
    EXPECT(uniqueMatch("Brand New") == "Brand New");

    std::printf("test_plugin_key: OK\n");
    return 0;
}
