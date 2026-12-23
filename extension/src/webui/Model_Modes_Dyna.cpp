// Modes › Dynamount of the web settings window. Control for control the ImGui
// pane's tab (drawDynaMountTab_ in SettingsScreen.cpp), arranged as in the
// mockup Frank approved (23.12.2026): what it is and the fill direction on top,
// the stands and the presets side by side, the notes under them.
#include "Model_Modes.h"
#include "ModesBackends.h"

#include <cstdio>
#include <string>

const char* reasixty_sp(const char* uk, const char* us);

namespace uf8::webui {

void modesTabDyna(Form& f)
{
    const dyna::View v = dyna::view();

    f.section("", nullptr, /*wide*/ true);
    f.text("Control up to 8 DynaMount robotic mic stands from the UF8 strips. "
           "In DynaMount mode the left UF8 is theirs; strips without a mount are dark.");
    modesImportFromOrc(f, "dyna");
    // Which side the stands' strips collect on.
    f.radio("dm_fill", "", v.fillRight ? 1 : 0, {"Fill from left", "Fill from right"}, [](int i) { dyna::setFillRight(i == 1); });

    // The stands. The columns carry names, so an empty line explains itself.
    f.section("", nullptr, false, /*weight*/ 3);
    const std::vector<int> pal = surfacePalette();
    f.tableBegin({"On", "Name", "IP address", reasixty_sp("Colour", "Color"), "", "Calibrate", "Status"});
    for (int i = 0; i < static_cast<int>(v.mounts.size()); ++i) {
        const dyna::Mount m = v.mounts[static_cast<size_t>(i)];
        char id[32];
        f.row();
        f.cell();
        snprintf(id, sizeof(id), "dm_en_%d", i);
        f.toggle(id, "", m.enabled, [i, m](bool on) { dyna::setMount(i, on, m.name, m.ip, m.color); });
        f.cell();
        snprintf(id, sizeof(id), "dm_name_%d", i);
        f.input(id, "", m.name, "mic name", [i, m](const std::string& s) { dyna::setMount(i, m.enabled, s, m.ip, m.color); });
        f.cell();
        snprintf(id, sizeof(id), "dm_ip_%d", i);
        f.input(id, "", m.ip, "192.168.1.50", [i, m](const std::string& s) { dyna::setMount(i, m.enabled, m.name, s, m.color); });
        // The strip's colour: a place in the surfaces' palette.
        f.cell();
        snprintf(id, sizeof(id), "dm_col_%d", i);
        f.palette(id, m.color, pal, [i, m](int k) { dyna::setMount(i, m.enabled, m.name, m.ip, k); });
        f.cell();
        snprintf(id, sizeof(id), "dm_det_%d", i);
        f.button(id, "Detect", [i] { dyna::detect(i); });
        // Drives the stand to the reference pose X50 Y0 R90.
        f.cell();
        snprintf(id, sizeof(id), "dm_home_%d", i);
        f.button(id, "Home", [i] { dyna::home(i); });
        f.cell();
        f.note(m.status);
    }
    f.tableEnd();

    // Every stand's position at once, eight of them. The soft-key bank
    // "DynaMount Presets" and the two actions use the same eight.
    f.section("Presets", nullptr, false, /*weight*/ 2);
    f.tableBegin({"#", "Name", "Stands", "", "", ""});
    for (int k = 0; k < static_cast<int>(v.presets.size()); ++k) {
        const dyna::Preset pr = v.presets[static_cast<size_t>(k)];
        const bool defined = pr.stands >= 0;
        char id[32], hint[16];
        f.row();
        f.cell();
        f.text(std::to_string(k + 1));
        f.cell();
        snprintf(id, sizeof(id), "dm_pname_%d", k);
        snprintf(hint, sizeof(hint), "Preset %d", k + 1);
        f.input(id, "", pr.name, hint, [k](const std::string& s) { dyna::setPresetName(k, s); });
        f.cell();
        if (defined) f.text(std::to_string(pr.stands));
        else         f.note("--");
        f.cell();
        snprintf(id, sizeof(id), "dm_pgo_%d", k);
        if (defined) f.button(id, "Go", [k] { dyna::recallPreset(k); });
        f.cell();
        snprintf(id, sizeof(id), "dm_pst_%d", k);
        f.button(id, "Store", [k] { dyna::storePreset(k); });
        f.cell();
        snprintf(id, sizeof(id), "dm_pclr_%d", k);
        if (defined) f.button(id, "Clear", [k] { dyna::clearPreset(k); });
    }
    f.tableEnd();

    f.section("", nullptr, /*wide*/ true);
    f.note("  Fader = X (left/right); FLIP = Y (distance, fader up = nearest); "
           "V-Pot = R (rotation).\n"
           "  Calibrate (Home) sets the mount to the reference pose X50 Y0 R90. "
           "Positions are saved globally, so they stay correct until the "
           "DynaMount app moves a mount \xE2\x80\x94 then just recalibrate. Motor speed "
           "is fixed (9).");
}

} // namespace uf8::webui
