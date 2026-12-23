// The Hue tab's values, from and to the Hue manager (ModesBackends.h).
//
// ⛔ THE CONFIGURATION IS NOT SAVED HERE. tickHueTransport_() in main.cpp owns
// that, on every timer tick, whenever a setter really ran (HueManager's
// takeConfigDirty). Only the application key is: pairing writes it on the
// worker thread, so whoever shows the tab notices it arriving, as the ImGui tab
// does.
//
// How a lamp, a room and a scene read in a list, and what a slot becomes when
// one is picked, are HueManager.h's rules (lightMenuLabel, sceneMenuLabel,
// slotWithLight, slotWithGroup, slotWithNothing, sceneSlotWith), shared with
// the ImGui tab and with ORC.
#include "ModesBackends.h"

#include "../HueManager.h"

#include "reaper_plugin.h"
#include "reaper_plugin_functions.h"

#include <cstdint>

namespace uf8::webui::hue {

using namespace uf8::hue;

namespace {

void persistKey()
{
    const std::string key = manager().serializeCredentials();
    SetExtState("rea_sixty", "hue_key", key.c_str(), true);
}

std::string targetKey(const SlotConfig& c)
{
    if (c.rid.empty()) return {};
    return (c.kind == TargetKind::Group ? "G:" : "L:") + c.rid;
}

} // namespace

View view()
{
    HueManager& mgr = manager();
    // Taken once: each call copies the list out from under the worker's mutex.
    const std::vector<Light> lights = mgr.lights();
    const std::vector<Group> groups = mgr.groups();
    const std::vector<Scene> scenes = mgr.scenes();

    View v;
    switch (mgr.linkState()) {
        case LinkState::Online:      v.link = 2; break;
        case LinkState::Failed:      v.link = 3; break;
        case LinkState::Pairing:
        case LinkState::Verifying:
        case LinkState::Discovering: v.link = 1; break;
        default:                     v.link = 0; break;
    }
    v.status   = mgr.statusLine();
    v.bridgeId = mgr.bridgeId();
    v.bridgeIp = mgr.bridgeIp();
    v.pairing  = mgr.linkState() == LinkState::Pairing;
    for (const DiscoveredBridge& b : mgr.discovered()) v.found.push_back(b.ip);
    // The key arrives from the worker thread: noticed here, saved here.
    {
        static std::string s_lastKey;
        const std::string key = mgr.serializeCredentials();
        if (key != s_lastKey) {
            s_lastKey = key;
            persistKey();
        }
    }

    v.fillRight = mgr.fillDir() == HueManager::FillDir::Right;
    // Every lamp, then every room and zone that HAS a grouped_light: a room
    // with no lights in it cannot be dimmed, so it is not offered.
    for (const Light& L : lights) v.targets.push_back({"L:" + L.id, lightMenuLabel(L, groups)});
    for (const Group& g : groups) {
        if (g.groupedLightId.empty()) continue;
        v.targets.push_back({"G:" + g.groupedLightId, std::string(g.isZone ? "Zone > " : "Room > ") + g.name});
        v.groups.push_back({g.id, g.name});
    }
    for (int i = 0; i < kMaxSlots; ++i) {
        const SlotConfig c = mgr.slot(i);
        Slot s;
        s.enabled    = c.enabled;
        s.label      = c.label;
        s.target     = targetKey(c);
        s.targetName = mgr.targetNameFor(c);
        s.kind       = c.rid.empty() ? 0 : (c.kind == TargetKind::Group ? 2 : 1);
        s.colour     = c.colour;
        s.recLight   = c.recLight;
        if (c.enabled && !c.rid.empty()) s.live = mgr.liveValueLine(i);
        v.slots.push_back(s);
    }

    const uf8::hue::Controls ctl = mgr.controls();
    v.controls.bottomOff    = ctl.bottomOff;
    v.controls.pot          = static_cast<int>(ctl.pot);
    v.controls.potFlip      = static_cast<int>(ctl.potFlip);
    v.controls.push         = static_cast<int>(ctl.push);
    v.controls.transitionMs = ctl.transitionMs;

    for (const Scene& sc : scenes) v.scenes.push_back({sc.id, sceneMenuLabel(sc, groups)});
    for (int i = 0; i < kMaxScenes; ++i) {
        const uf8::hue::SceneSlot s = mgr.sceneSlot(i);
        hue::SceneSlot o;
        o.scene = s.id;
        for (const Scene& sc : scenes)
            if (sc.id == s.id) {
                o.preview = sceneMenuLabel(sc, groups);
                break;
            }
        if (o.preview.empty()) o.preview = s.bridgeName;
        o.label = s.label;
        o.rgb   = static_cast<int>(s.rgb & 0xFFFFFFu);
        v.sceneSlots.push_back(o);
    }

    const RecLightConfig rc = mgr.recLight();
    v.rec.enabled        = rc.enabled;
    v.rec.group          = rc.target == RecTarget::Group;
    v.rec.groupId        = rc.groupId;
    v.rec.scene          = rc.sceneId;
    v.rec.rgb            = static_cast<int>(rc.rgb & 0xFFFFFFu);
    v.rec.brightness     = static_cast<int>(rc.brightness + 0.5);
    v.rec.restoreScene   = rc.restore == RecRestore::Scene;
    v.rec.restoreSceneId = rc.restoreSceneId;

    const MarkerConfig mc = mgr.markers();
    v.markers.enabled    = mc.enabled;
    v.markers.prefix     = mc.prefix;
    v.markers.durationMs = mc.durationMs;
    // The markers that match, and whether the name behind the prefix really
    // resolves: without it a typo only shows mid-take.
    int shown = 0;
    for (int idx = 0; idx < 4096 && shown < 24; ++idx) {
        bool        isrgn = false;
        double      pos = 0.0, rgnend = 0.0;
        const char* name = nullptr;
        int         num = 0;
        if (!EnumProjectMarkers3(nullptr, idx, &isrgn, &pos, &rgnend, &name, &num, nullptr)) break;
        if (isrgn || !name) continue;
        const std::string n = name;
        if (n.rfind(mc.prefix, 0) != 0) continue;
        const std::string want = n.substr(mc.prefix.size());
        ++shown;
        char tb[64];
        format_timestr_pos(pos, tb, sizeof(tb), -1);
        Cue cue{tb, n, {}};
        for (const Scene& sc : scenes)
            if (sc.name == want) {
                cue.resolves = sceneMenuLabel(sc, groups);
                break;
            }
        v.markers.cues.push_back(cue);
    }
    return v;
}

void findBridge() { manager().requestDiscovery(); }
void pair() { manager().requestPairing(); }
void cancelPairing() { manager().cancelPairing(); }
void refresh() { manager().requestRefresh(); }
void forget()
{
    manager().forget();
    persistKey();
}
void setBridgeIp(const std::string& ip) { manager().setBridgeIp(ip); }
void setFillRight(bool right) { manager().setFillDir(right ? HueManager::FillDir::Right : HueManager::FillDir::Left); }

void setSlotEnabled(int i, bool on)
{
    SlotConfig c = manager().slot(i);
    c.enabled = on;
    manager().setSlot(i, c);
}
void setSlotLabel(int i, const std::string& label)
{
    SlotConfig c = manager().slot(i);
    c.label = label;
    manager().setSlot(i, c);
}
void setSlotTarget(int i, const std::string& key)
{
    HueManager& mgr = manager();
    SlotConfig  c   = mgr.slot(i);
    if (key.empty()) {
        mgr.setSlot(i, slotWithNothing(c));
        return;
    }
    const std::string rid = key.substr(2);
    if (key.rfind("L:", 0) == 0) {
        for (const Light& L : mgr.lights())
            if (L.id == rid) {
                mgr.setSlot(i, slotWithLight(c, L));
                return;
            }
    } else if (key.rfind("G:", 0) == 0) {
        for (const Group& g : mgr.groups())
            if (g.groupedLightId == rid) {
                mgr.setSlot(i, slotWithGroup(c, g));
                return;
            }
    }
}
void setSlotColour(int i, int colour)
{
    SlotConfig c = manager().slot(i);
    c.colour = colour;
    manager().setSlot(i, c);
}
void setSlotRecLight(int i, bool on)
{
    SlotConfig c = manager().slot(i);
    c.recLight = on;
    manager().setSlot(i, c);
}

void setControls(const hue::Controls& in)
{
    uf8::hue::Controls ctl = manager().controls();
    ctl.bottomOff    = in.bottomOff;
    ctl.pot          = static_cast<PotRole>(in.pot);
    ctl.potFlip      = static_cast<PotRole>(in.potFlip);
    ctl.push         = static_cast<PushRole>(in.push);
    ctl.transitionMs = in.transitionMs;
    manager().setControls(ctl);
}

void setSceneSlotScene(int i, const std::string& sceneId)
{
    HueManager& mgr = manager();
    if (sceneId.empty()) {
        mgr.setSceneSlot(i, uf8::hue::SceneSlot{});
        return;
    }
    for (const Scene& sc : mgr.scenes())
        if (sc.id == sceneId) {
            mgr.setSceneSlot(i, sceneSlotWith(mgr.sceneSlot(i), sc));
            return;
        }
}
void setSceneSlotLabel(int i, const std::string& label)
{
    uf8::hue::SceneSlot s = manager().sceneSlot(i);
    s.label = label;
    manager().setSceneSlot(i, s);
}
void setSceneSlotRgb(int i, int rgb)
{
    uf8::hue::SceneSlot s = manager().sceneSlot(i);
    s.rgb = static_cast<uint32_t>(rgb) & 0xFFFFFFu;
    manager().setSceneSlot(i, s);
}

void setRecLight(const RecLight& r)
{
    RecLightConfig rc = manager().recLight();
    rc.enabled        = r.enabled;
    rc.target         = r.group ? RecTarget::Group : RecTarget::MarkedSlots;
    rc.groupId        = r.groupId;
    rc.sceneId        = r.scene;
    rc.rgb            = static_cast<uint32_t>(r.rgb) & 0xFFFFFFu;
    rc.brightness     = r.brightness;
    rc.restore        = r.restoreScene ? RecRestore::Scene : RecRestore::Previous;
    rc.restoreSceneId = r.restoreSceneId;
    manager().setRecLight(rc);
}

void toggleRecTest()
{
    HueManager& mgr = manager();
    if (mgr.recordingLightHeld()) mgr.recordingStopped();
    else                          mgr.recordingStarted();
}

void setMarkers(bool enabled, const std::string& prefix, int durationMs)
{
    MarkerConfig mc = manager().markers();
    mc.enabled    = enabled;
    mc.prefix     = prefix;
    mc.durationMs = durationMs;
    manager().setMarkers(mc);
}

} // namespace uf8::webui::hue
