// The Selection Sets pane of the web settings window. Control for control the
// ImGui pane (SettingsScreen::drawSelectionSets), in its order.
//
// Eight slots, 1-based here as in the pane. A slot is a snapshot of tracks or
// follows REAPER's track groups; recalling one is the hardware's, not this
// pane's.
#include "WebUiForm.h"

#include "reaper_plugin.h"
#include "reaper_plugin_functions.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

int                     reasixty_selsetActive();
bool                    reasixty_selsetGlobal(int slot);
void                    reasixty_setSelsetGlobal(int slot, bool global);
int                     reasixty_selsetType(int slot);   // 0 = Snapshot, 1 = Group
void                    reasixty_setSelsetType(int slot, int type);
const char*             reasixty_selsetName(int slot);
void                    reasixty_setSelsetName(int slot, const char* name);
const std::vector<int>& reasixty_selsetGroups(int slot);
void                    reasixty_setSelsetGroupOn(int slot, int group, bool on);
int                     reasixty_selsetTrackCount(int slot);
void                    reasixty_selsetSaveCurrent(int slot);
void                    reasixty_selsetClear(int slot);
uint32_t                reasixty_selsetColour(int i);   // 0-based
void                    reasixty_setSelsetColour(int i, uint32_t rgb);

namespace uf8::webui {

namespace {

void describe(Form& f)
{
    f.section("", nullptr, /*wide*/ true);
    f.text("Eight slots. Recall toggles \xe2\x80\x94 press the active slot's button "
           "again to deactivate.");
    f.text("The slot acts as a filter, combined with any active "
           "Folder Mode / Show-Only-Selected / AUTO-mode filters.");
    f.text("  Global = workspace-wide, persists immediately. "
           "Unchecked = project-scoped, persists with project save.");

    const int active = reasixty_selsetActive();
    f.tableBegin();
    for (int slot = 1; slot <= 8; ++slot) {
        char label[24], id[24];
        snprintf(label, sizeof(label), "Slot %d", slot);
        f.row();
        f.cell();
        f.marked(label, active == slot);
        f.cell();
        snprintf(id, sizeof(id), "gl_%d", slot);
        f.toggle(id, "Global", reasixty_selsetGlobal(slot), [slot](bool v) { reasixty_setSelsetGlobal(slot, v); });
        f.cell();
        const int typeInt = reasixty_selsetType(slot);
        snprintf(id, sizeof(id), "type_%d", slot);
        f.combo(id, "", typeInt == 1 ? 1 : 0, {{"Snapshot"}, {"Group"}}, [slot](int v) { reasixty_setSelsetType(slot, v); });
        f.cell();
        snprintf(id, sizeof(id), "name_%d", slot);
        f.input(id, "", reasixty_selsetName(slot), "Slot name",
                [slot](const std::string& v) { reasixty_setSelsetName(slot, v.c_str()); });
        // The key's colour on the Selection Sets bank; 0-based there.
        f.cell();
        snprintf(id, sizeof(id), "col_%d", slot);
        f.color(id, "", static_cast<int>(reasixty_selsetColour(slot - 1)),
                [slot](int v) { reasixty_setSelsetColour(slot - 1, static_cast<uint32_t>(v) & 0xFFFFFFu); });

        // A Group slot: its groups. A track in ANY of them is in the set; the
        // button names them, its list ticks them 1..128, each with the group's
        // name from REAPER where it has one. A Snapshot slot: how many tracks.
        f.cell();
        if (typeInt == 1) {
            const std::vector<int> groups = reasixty_selsetGroups(slot);
            std::string shown;
            for (size_t gi = 0; gi < groups.size(); ++gi) {
                if (gi) shown += ", ";
                shown += std::to_string(groups[gi]);
            }
            if (shown.empty()) shown = "none";
            snprintf(id, sizeof(id), "grp_%d", slot);
            if (f.popup(id, "Grp " + shown, "A track in any ticked group is in the set", "Groups: " + shown)) {
                for (int g = 1; g <= 128; ++g) {
                    char nm[1024] = {0};
                    char key[32];
                    snprintf(key, sizeof(key), "TRACK_GROUP_NAME:%d", g);
                    GetSetProjectInfo_String(nullptr, key, nm, false);
                    const std::string lbl = nm[0] ? std::to_string(g) + "  " + nm : std::to_string(g);
                    const bool on = std::find(groups.begin(), groups.end(), g) != groups.end();
                    char gid[32];
                    snprintf(gid, sizeof(gid), "g_%d_%d", slot, g);
                    f.toggle(gid, lbl.c_str(), on, [slot, g](bool v) { reasixty_setSelsetGroupOn(slot, g, v); });
                }
            }
            f.popupEnd();
        } else {
            char info[32];
            snprintf(info, sizeof(info), "(%d tracks)", reasixty_selsetTrackCount(slot));
            f.note(info);
        }

        // Save and Clear are a Snapshot slot's alone.
        f.cell();
        if (typeInt == 0) {
            snprintf(id, sizeof(id), "save_%d", slot);
            f.button(id, "Save", [slot] { reasixty_selsetSaveCurrent(slot); });
        }
        f.cell();
        if (typeInt == 0) {
            snprintf(id, sizeof(id), "clear_%d", slot);
            f.button(id, "Clear", [slot] { reasixty_selsetClear(slot); });
        }
    }
    f.tableEnd();

    f.text("Hardware: bind buttons to \"Recall Selection Slot (toggle)\" "
           "(param 1..8) and / or");
    f.text("\"Save current REAPER selection to slot\" (param 1..8).");
    f.text("Group slots refresh live from REAPER track-group membership "
           "(ANY category).");
    f.text("Selection-Set Auto-Mode is configured globally in Modes \xe2\x86\x92 Auto.");
}

} // namespace

UF8_WEBUI_FORM_MODEL(kSelectionSetsModel, "selectionsets", describe)

} // namespace uf8::webui
