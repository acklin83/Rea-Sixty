//
// Undo / Redo for FX Learn (Frank 2026-12-23): a step is what one write
// changed, an edit still waiting for its write is taken in first, a new edit
// ends the redo, and an old file's version number is no step.
//
// Includes UserPluginCatalog.cpp directly, like test_plugin_key. Only
// GetResourcePath is set, so every write lands in a scratch folder.
//

// TestScratch.h pulls in <random>: it has to come BEFORE the REAPER/SWELL
// headers, which define min/max as macros on Linux.
#include "TestScratch.h"
#define REAPERAPI_IMPLEMENT
#include "UserPluginCatalog.cpp"

namespace uc1 {
bool linkIdxIsButton(int linkIdx, bool /*busComp*/) { return (linkIdx % 2) == 1; }
}

#include <cstdio>
#include <cstdlib>
#include <fstream>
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

// A CS map with one UC1 binding: enough for the load filter to keep it.
static UserPluginMap mapWith(const char* match, int param)
{
    UserPluginMap m;
    m.match        = match;
    m.domain       = Domain::ChannelStrip;
    m.displayShort = "TEST";
    UserLinkSlot s;
    s.linkIdx   = 1;
    s.vst3Param = param;
    m.slots.push_back(s);
    return m;
}

static int paramOf(const char* match)
{
    for (const auto& m : get().maps)
        if (m.match == match) return m.slots.empty() ? -2 : m.slots[0].vst3Param;
    return -1;   // no such map
}

int main()
{
    g_scratch = testscratch::makeDir("rs_catalog_undo_");
    EXPECT(!g_scratch.empty());
    GetResourcePath = scratchResourcePath;

    // --- an old file: its version number alone is no step --------------------
    std::filesystem::create_directories(g_scratch + "/rea_sixty");
    {
        std::ofstream f(g_scratch + "/rea_sixty/user_plugins.json");
        f << R"({ "format_version": 10, "plugins": [ { "match": "Old",
              "domain": "ChannelStrip", "displayShort": "OLD", "isDefault": false,
              "uf8Mode": false, "slots": [ { "linkIdx": 1, "vst3Param": 3,
              "inverted": false } ] } ] })";
    }
    load();
    EXPECT(paramOf("Old") == 3);
    EXPECT(!canUndo() && !canRedo());
    EXPECT(save() == SaveResult::Ok);
    EXPECT(!canUndo());                    // same content, newer version number
    EXPECT(!undo());

    // --- one write, one step ---------------------------------------------------
    upsert(mapWith("A", 5));
    EXPECT(save() == SaveResult::Ok);
    upsert(mapWith("A", 6));
    EXPECT(save() == SaveResult::Ok);
    EXPECT(paramOf("A") == 6 && canUndo());
    EXPECT(undo());
    EXPECT(paramOf("A") == 5);
    EXPECT(undo());
    EXPECT(paramOf("A") == -1 && paramOf("Old") == 3);
    EXPECT(!undo());                       // back at the loaded file
    EXPECT(canRedo());
    EXPECT(redo() && paramOf("A") == 5);
    EXPECT(redo() && paramOf("A") == 6);
    EXPECT(!redo());

    // --- Undo writes the file: a fresh load sees the undone state ----------------
    EXPECT(undo() && paramOf("A") == 5);
    load();
    EXPECT(paramOf("A") == 5);
    EXPECT(!canUndo() && !canRedo());      // load starts a fresh history

    // --- an edit still waiting for its write is the newest step -----------------
    upsert(mapWith("A", 7));
    saveSoon();                            // the editor's way: no write yet
    EXPECT(canUndo());
    EXPECT(undo());
    EXPECT(paramOf("A") == 5);             // back to before the edit
    EXPECT(!savePending());                // undo wrote; nothing left owed
    EXPECT(redo() && paramOf("A") == 7);

    // --- a new edit ends the redo ------------------------------------------------
    EXPECT(undo() && paramOf("A") == 5);
    EXPECT(canRedo());
    upsert(mapWith("A", 8));
    EXPECT(save() == SaveResult::Ok);
    EXPECT(!canRedo() && !redo());
    EXPECT(paramOf("A") == 8);

    // --- an unwritten edit blocks redo (it would be thrown away) ----------------
    EXPECT(undo() && paramOf("A") == 5);
    upsert(mapWith("A", 9));
    saveSoon();
    EXPECT(!canRedo());
    EXPECT(!redo());                       // took the edit in as a step instead
    EXPECT(paramOf("A") == 9);
    EXPECT(undo() && paramOf("A") == 5);

    // --- the depth is bounded ----------------------------------------------------
    for (int i = 0; i < int(kUndoDepth) + 10; ++i) {
        upsert(mapWith("A", 100 + i));
        EXPECT(save() == SaveResult::Ok);
    }
    int steps = 0;
    while (undo()) ++steps;
    EXPECT(steps == int(kUndoDepth));

    std::printf("test_catalog_undo: OK\n");
    return 0;
}
