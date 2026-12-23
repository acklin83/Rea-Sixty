// The Parameter Groups pane of the web settings window. Control for control the
// ImGui pane (SettingsScreen::drawParameterGroups), in its order.
//
// Eight slots. A slot's name and its active flag are the project's; which
// tracks are in it is stored per track.
#include "WebUiForm.h"

#include "../ParameterGroups.h"

#include "reaper_plugin.h"
#include "reaper_plugin_functions.h"

#include <cstdint>
#include <cstdio>
#include <string>

uint32_t reasixty_paramGroupColour(int i);
void     reasixty_setParamGroupColour(int i, uint32_t rgb);

namespace uf8::webui {

namespace {

void describe(Form& f)
{
    namespace pg = uf8::param_groups;
    f.section("", nullptr, /*wide*/ true);
    f.text("Eight slots. While a slot is active, plug-in tweaks on the "
           "focused track copy to every member track.");
    f.toggle("temp", "Multi-Select acts as temporary Parameter Group", pg::multiSelectAsTempGroup(),
             [](bool v) { uf8::param_groups::setMultiSelectAsTempGroup(v); });
    f.text("  No slot active + multiple tracks selected = those tracks "
           "are the group.",
           1);

    // The members of each slot, from one walk over the tracks.
    int memberCount[pg::kSlotCount] = {0};
    const int nTracks = CountTracks(nullptr);
    for (int i = 0; i < nTracks; ++i) {
        MediaTrack* t = GetTrack(nullptr, i);
        if (!t) continue;
        const uint8_t m = pg::getMaskForTrack(t);
        for (int s = 0; s < pg::kSlotCount; ++s)
            if (m & (1u << s)) memberCount[s]++;
    }

    const pg::State& st = pg::state();
    f.tableBegin();
    for (int slot = 0; slot < pg::kSlotCount; ++slot) {
        const bool active = st.slots[static_cast<size_t>(slot)].active;
        char label[24], id[24], info[40];
        snprintf(label, sizeof(label), "Slot %d", slot + 1);
        f.row();
        f.cell();
        f.marked(label, active);
        f.cell();
        snprintf(id, sizeof(id), "act_%d", slot);
        // The slot's switch flips it, as the surface's key does.
        f.toggle(id, "Active", active, [slot, active](bool v) {
            if (v != active) uf8::param_groups::toggleGroupActive(slot);
        });
        f.cell();
        snprintf(id, sizeof(id), "name_%d", slot);
        f.input(id, "", st.slots[static_cast<size_t>(slot)].name, "Slot name (e.g. Drums)",
                [slot](const std::string& v) { uf8::param_groups::setGroupName(slot, v.c_str()); });
        // The key's colour on the surface. White is "not touched".
        f.cell();
        snprintf(id, sizeof(id), "col_%d", slot);
        f.color(id, "", static_cast<int>(reasixty_paramGroupColour(slot)),
                [slot](int v) { reasixty_setParamGroupColour(slot, static_cast<uint32_t>(v) & 0xFFFFFFu); });
        f.cell();
        snprintf(info, sizeof(info), "(%d members)", memberCount[slot]);
        f.note(info);
        f.cell();
        snprintf(id, sizeof(id), "add_%d", slot);
        f.button(id, "Add Selected", [slot] { uf8::param_groups::addSelectedToGroup(slot); });
        f.cell();
        snprintf(id, sizeof(id), "clr_%d", slot);
        f.button(id, "Clear", [slot] { uf8::param_groups::clearGroupMembership(slot); });
    }
    f.tableEnd();

    f.button("removesel", "Remove Selected Tracks from All Groups", [] { uf8::param_groups::removeSelectedFromAllGroups(); });
    f.text("Drive slots from hardware via the Param Group actions in "
           "Settings \xe2\x86\x92 Bindings.");
}

} // namespace

UF8_WEBUI_FORM_MODEL(kParameterGroupsModel, "parametergroups", describe)

} // namespace uf8::webui
