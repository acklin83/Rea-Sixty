// The DynaMount tab's values, from and to the DynaMount manager
// (ModesBackends.h), and the surfaces' palette.
//
// The stands are saved here, as the ImGui tab saves them: ExtState
// dynamount_devices on every change, dynamount_fill with the direction. The
// presets are the timer's to save (persistDynaState_).
#include "ModesBackends.h"

#include "../DynaMountManager.h"
#include "../Protocol.h"

#include "reaper_plugin.h"
#include "reaper_plugin_functions.h"

namespace uf8::webui {

std::vector<int> surfacePalette()
{
    int count = 0;
    const uf8::PaletteRgb* pal = uf8::selPaletteRgb(&count);
    std::vector<int> out;
    for (int i = 0; i < count; ++i) out.push_back((int(pal[i].r) << 16) | (int(pal[i].g) << 8) | int(pal[i].b));
    return out;
}

} // namespace uf8::webui

namespace uf8::webui::dyna {

using uf8::dynamount::DynaMountManager;

View view()
{
    DynaMountManager& mgr = uf8::dynamount::manager();
    View v;
    v.fillRight = mgr.fillDir() == uf8::dynamount::FillDir::Right;
    for (int i = 0; i < uf8::dynamount::kMaxMounts; ++i) {
        const DynaMountManager::Info in = mgr.info(i);
        Mount m;
        m.enabled = in.enabled;
        m.name    = in.name;
        m.ip      = in.ip;
        m.color   = in.color;
        m.status  = in.online ? uf8::dynamount::protoName(in.proto) : (in.enabled ? "offline" : "--");
        v.mounts.push_back(m);
    }
    for (int k = 0; k < DynaMountManager::kMaxPresets; ++k) {
        const auto pr = mgr.preset(k);
        v.presets.push_back({pr.name, pr.defined() ? static_cast<int>(pr.pos.size()) : -1});
    }
    return v;
}

void setFillRight(bool right)
{
    uf8::dynamount::manager().setFillDir(right ? uf8::dynamount::FillDir::Right : uf8::dynamount::FillDir::Left);
    SetExtState("rea_sixty", "dynamount_fill", right ? "R" : "L", true);
}

void setMount(int idx, bool enabled, const std::string& name, const std::string& ip, int color)
{
    DynaMountManager& mgr = uf8::dynamount::manager();
    mgr.setMount(idx, enabled, name, ip, color);
    const std::string blob = mgr.serialize();
    SetExtState("rea_sixty", "dynamount_devices", blob.c_str(), true);
}

void detect(int idx) { uf8::dynamount::manager().requestDetect(idx); }
void home(int idx) { uf8::dynamount::manager().home(idx); }
void setPresetName(int slot, const std::string& name) { uf8::dynamount::manager().setPresetName(slot, name); }
void recallPreset(int slot) { uf8::dynamount::manager().recallPreset(slot); }
void storePreset(int slot) { uf8::dynamount::manager().storePreset(slot); }
void clearPreset(int slot) { uf8::dynamount::manager().clearPreset(slot); }

} // namespace uf8::webui::dyna
