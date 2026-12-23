// Modes › Hue of the web settings window. Control for control the ImGui pane's
// tab (drawHueTab_ in SettingsScreen.cpp), arranged as in the mockup Frank
// approved (23.12.2026): the bridge and the controls side by side, the strips
// over the page's width, then the scenes beside the recording light and the
// marker cues.
//
// What a lamp, a room and a scene read as, and what a slot becomes when one is
// picked, is the manager's (HueManager.h through Backend_Hue.cpp).
#include "Model_Modes.h"
#include "ModesBackends.h"

#include <cstdio>
#include <string>
#include <vector>

const char* reasixty_sp(const char* uk, const char* us);

namespace uf8::webui {

namespace {

// A list of entries. `withNone`: its first entry takes the choice away; it reads
// "(none)" while something is chosen and is the field's own hint (`shown`, "pick
// a lamp …") while nothing is, so the field never shows a choice that was not
// made. What is chosen may be missing from the list (the bridge no longer
// reports it, or a list without "(none)" has nothing chosen yet): then `shown`
// stands in the field, listed and not to pick.
// Hands back the place of what is chosen.
int entryList(std::vector<Form::Option>& out, const std::vector<hue::Entry>& entries, const std::string& key,
              const std::string& shown, bool withNone)
{
    int cur = -1;
    if (withNone) out.push_back({key.empty() ? shown : std::string("(none)")});
    for (const hue::Entry& e : entries) {
        if (!key.empty() && e.key == key) cur = static_cast<int>(out.size());
        out.push_back({e.label});
    }
    if (cur < 0 && withNone && key.empty()) cur = 0;
    if (cur < 0) {
        out.push_back({shown, /*off*/ true});
        cur = static_cast<int>(out.size()) - 1;
    }
    return cur;
}

// The entry at place `i` of such a list: "" for "(none)".
std::string entryKey(const std::vector<hue::Entry>& entries, int i, bool withNone)
{
    const int k = withNone ? i - 1 : i;
    return (k >= 0 && k < static_cast<int>(entries.size())) ? entries[static_cast<size_t>(k)].key : std::string();
}

void bridge(Form& f, const hue::View& v)
{
    f.section("BRIDGE");
    f.status(v.link, v.status.empty() ? std::string("No bridge") : v.status);
    if (!v.bridgeId.empty()) {
        f.sameLine();
        f.note("  id " + v.bridgeId);
    }
    f.button("hue_find", "Find bridge", [] { hue::findBridge(); });
    if (v.pairing) f.button("hue_paircancel", "Cancel pairing", [] { hue::cancelPairing(); }, /*same*/ true);
    else           f.button("hue_pair", "Pair (press link button)", [] { hue::pair(); }, /*same*/ true);
    f.button("hue_refresh", "Refresh lights + scenes", [] { hue::refresh(); }, /*same*/ true);
    f.button("hue_forget", "Forget", [] { hue::forget(); }, /*same*/ true);

    // By hand, for a bridge discovery cannot see (VLAN, no internet).
    f.text("IP");
    f.sameLine();
    f.input("hue_ip", "", v.bridgeIp, "192.168.1.20", [](const std::string& s) { hue::setBridgeIp(s); },
            "certificate check off for this bridge only, identity held by\n"
            "bridge ID",
            0, false, 160);

    // What discovery turned up, one press each.
    if (v.found.size() > 1) {
        f.note("Found on this network:");
        for (size_t k = 0; k < v.found.size(); ++k) {
            const std::string ip = v.found[k];
            f.button(("hue_pick" + std::to_string(k)).c_str(), ip.c_str(), [ip] { hue::setBridgeIp(ip); }, /*same*/ k > 0);
        }
    }
}

void controls(Form& f, const hue::View& v)
{
    f.section("CONTROLS");
    const hue::Controls c = v.controls;
    f.toggle("hue_bottomoff", "Fader = brightness; bottom of travel switches the lamp off", c.bottomOff, [c](bool on) {
        hue::Controls n = c;
        n.bottomOff = on;
        hue::setControls(n);
    });
    const std::vector<Form::Option> pots = {
        {"Hue"}, {"Saturation"}, {reasixty_sp("Colour temperature", "Color temperature")}, {"Nothing"}};
    f.combo("hue_pot", "V-Pot", c.pot, pots, [c](int k) {
        hue::Controls n = c;
        n.pot = k;
        hue::setControls(n);
    });
    f.combo("hue_potflip", "V-Pot + FLIP", c.potFlip, pots, [c](int k) {
        hue::Controls n = c;
        n.potFlip = k;
        hue::setControls(n);
    });
    f.combo("hue_push", "V-Pot push", c.push,
            {{reasixty_sp("White / colour toggle", "White / color toggle")}, {"Lamp on / off"}, {"Nothing"}}, [c](int k) {
                hue::Controls n = c;
                n.push = k;
                hue::setControls(n);
            });
    f.slider("hue_trans", "Transition (ms)", c.transitionMs, 0, 1000, 0,
             [c](double ms) {
                 hue::Controls n = c;
                 n.transitionMs = static_cast<int>(ms);
                 hue::setControls(n);
             },
             "Strip keys: CUT = on / off, SOLO = light solo, SEL = focus\n"
             "lamp for the UF1.\n UF1: V-Pots 1 hue, 2 saturation, 3 colour\n"
             "temperature; the CHANNEL encoder picks the lamp.\n The\n"
             "transition is sent with every write, so the bridge fills in\n"
             "between our packets and a fader ramp stays smooth at ten\n"
             "packets a second.",
             0, "ms");
}

void strips(Form& f, const hue::View& v)
{
    f.section("STRIPS", nullptr, /*wide*/ true);
    f.radio("hue_fill", "", v.fillRight ? 1 : 0, {"Fill from left", "Fill from right"}, [](int i) { hue::setFillRight(i == 1); });
    const std::vector<int> pal = surfacePalette();
    f.tableBegin({"On", "Label", "Target", "Kind", "Bar", "Rec light", "State"});
    for (int i = 0; i < static_cast<int>(v.slots.size()); ++i) {
        const hue::Slot s = v.slots[static_cast<size_t>(i)];
        char id[40];
        f.row();
        f.cell();
        snprintf(id, sizeof(id), "hue_en_%d", i);
        f.toggle(id, "", s.enabled, [i](bool on) { hue::setSlotEnabled(i, on); });
        // What the scribble row shows.
        f.cell();
        snprintf(id, sizeof(id), "hue_lbl_%d", i);
        f.input(id, "", s.label, "label", [i](const std::string& t) { hue::setSlotLabel(i, t); });
        f.cell();
        {
            std::vector<Form::Option> options;
            const std::vector<hue::Entry> targets = v.targets;
            const int cur = entryList(options, targets, s.target,
                                      s.targetName.empty() ? std::string("pick a lamp, room or zone") : s.targetName, true);
            snprintf(id, sizeof(id), "hue_tgt_%d", i);
            f.combo(id, "", cur, options, [i, targets](int k) { hue::setSlotTarget(i, entryKey(targets, k, true)); });
        }
        // Shown because it decides the rate: a lamp ten times a second, a zone once.
        f.cell();
        if (s.kind == 0)      f.note("--");
        else if (s.kind == 2) f.text("zone");
        else                  f.note("lamp");
        f.cell();
        snprintf(id, sizeof(id), "hue_col_%d", i);
        f.palette(id, s.colour, pal, [i](int k) { hue::setSlotColour(i, k); });
        f.cell();
        snprintf(id, sizeof(id), "hue_rec_%d", i);
        f.toggle(id, "", s.recLight, [i](bool on) { hue::setSlotRecLight(i, on); });
        f.cell();
        if (s.live.empty()) f.note("--");
        else                f.text(s.live);
    }
    f.tableEnd();
    f.note("  Zone slots update once a second, single lamps ten times a second: "
           "that is the bridge, not us.");
}

void scenes(Form& f, const hue::View& v)
{
    f.section("SCENES");
    f.note("  Eight slots. Bind the action \"Hue: recall scene\" with parameter "
           "1 to 8 to any key on any surface. Short press recalls, long press "
           "starts the scene dynamically.");
    f.tableBegin({"#", "Scene", "Key label", reasixty_sp("LED colour", "LED color")});
    for (int i = 0; i < static_cast<int>(v.sceneSlots.size()); ++i) {
        const hue::SceneSlot s = v.sceneSlots[static_cast<size_t>(i)];
        char id[40];
        f.row();
        f.cell();
        f.note(std::to_string(i + 1));
        f.cell();
        {
            std::vector<Form::Option> options;
            const std::vector<hue::Entry> all = v.scenes;
            const int cur = entryList(options, all, s.scene, s.preview.empty() ? std::string("pick a scene") : s.preview, true);
            snprintf(id, sizeof(id), "hue_scn_%d", i);
            f.combo(id, "", cur, options, [i, all](int k) { hue::setSceneSlotScene(i, entryKey(all, k, true)); });
        }
        f.cell();
        snprintf(id, sizeof(id), "hue_scnlbl_%d", i);
        f.input(id, "", s.label, "label", [i](const std::string& t) { hue::setSceneSlotLabel(i, t); });
        f.cell();
        snprintf(id, sizeof(id), "hue_scncol_%d", i);
        f.color(id, "", s.rgb, [i](int rgb) { hue::setSceneSlotRgb(i, rgb); });
    }
    f.tableEnd();
}

void recordingLight(Form& f, const hue::View& v)
{
    f.section("RECORDING LIGHT");
    const hue::RecLight            r   = v.rec;
    const std::vector<hue::Entry>  all = v.scenes;
    const std::vector<hue::Entry>  groups = v.groups;
    auto with = [r](void (*change)(hue::RecLight&, int, const std::string&), int n = 0, const std::string& s = {}) {
        hue::RecLight next = r;
        change(next, n, s);
        hue::setRecLight(next);
    };

    f.toggle("hue_recon", "On", r.enabled, [with](bool on) { with([](hue::RecLight& x, int n, const std::string&) { x.enabled = n != 0; }, on); });
    f.text("  Applies to", 0, /*same*/ true);
    f.sameLine();
    f.radio("hue_rectarget", "", r.group ? 1 : 0, {"the slots ticked under Rec light", "a room or zone"},
            [with](int k) { with([](hue::RecLight& x, int n, const std::string&) { x.group = n == 1; }, k); });
    if (r.group) {
        std::vector<Form::Option> options;
        const int cur = entryList(options, groups, r.groupId, "pick one", false);
        f.combo("hue_recgrp", "", cur, options,
                [with, groups](int k) {
                    with([](hue::RecLight& x, int, const std::string& s) { x.groupId = s; }, 0, entryKey(groups, k, false));
                },
                nullptr, 0, /*same*/ true);
    }

    // A colour or a scene. A scene carries its own lights and their colours, so
    // the colour and the brightness go when one is picked.
    f.text("While recording");
    const bool useScene = !r.scene.empty();
    const std::string firstScene = all.empty() ? std::string() : all.front().key;
    f.combo("hue_recwhat", "", useScene ? 1 : 0, {{"a colour"}, {"a scene"}},
            [with, firstScene](int k) {
                with([](hue::RecLight& x, int n, const std::string& first) {
                    if (n == 0) x.scene.clear();
                    else if (x.scene.empty() && !first.empty()) x.scene = first;
                }, k, firstScene);
            },
            nullptr, 0, /*same*/ true);
    if (useScene) {
        std::vector<Form::Option> options;
        const int cur = entryList(options, all, r.scene, "pick a scene", false);
        f.combo("hue_reconscn", "", cur, options,
                [with, all](int k) { with([](hue::RecLight& x, int, const std::string& s) { x.scene = s; }, 0, entryKey(all, k, false)); },
                nullptr, 0, /*same*/ true);
    } else {
        f.sameLine();
        f.color("hue_reccol", "", r.rgb, [with](int rgb) { with([](hue::RecLight& x, int n, const std::string&) { x.rgb = n; }, rgb); });
    }
    // Held until pressed again, so one can walk into the room and look at it.
    f.button("hue_rectest", "Test", [] { hue::toggleRecTest(); }, /*same*/ true);
    if (!useScene)
        f.slider("hue_recbri", "Brightness", r.brightness, 1, 100, 0,
                 [with](double b) { with([](hue::RecLight& x, int n, const std::string&) { x.brightness = n; }, static_cast<int>(b)); });

    f.text("When it stops");
    f.combo("hue_recrestore", "", r.restoreScene ? 1 : 0, {{"put the lights back the way they were"}, {"recall a scene"}},
            [with](int k) { with([](hue::RecLight& x, int n, const std::string&) { x.restoreScene = n == 1; }, k); },
            "Only the record state touches the lights. Play and stop leave\n"
            "them alone, otherwise no scene would survive a transport\n"
            "run.\n The state of every affected lamp is read just before\n"
            "the override and written back after, so a scene you recalled\n"
            "by hand comes back untouched. Hue Mode does not have to be\n"
            "engaged.",
            0, /*same*/ true);
    if (r.restoreScene) {
        std::vector<Form::Option> options;
        const int cur = entryList(options, all, r.restoreSceneId, "pick a scene", false);
        f.combo("hue_recscn", "", cur, options, [with, all](int k) {
            with([](hue::RecLight& x, int, const std::string& s) { x.restoreSceneId = s; }, 0, entryKey(all, k, false));
        });
    }
}

void markerCues(Form& f, const hue::View& v)
{
    f.section("MARKER CUES");
    const hue::Markers m = v.markers;
    f.toggle("hue_mkon", "On", m.enabled, [m](bool on) { hue::setMarkers(on, m.prefix, m.durationMs); });
    f.text("  Prefix", 0, /*same*/ true);
    f.sameLine();
    f.input("hue_mkprefix", "", m.prefix, "hue:", [m](const std::string& p) { hue::setMarkers(m.enabled, p, m.durationMs); },
            nullptr, 0, false, 90);
    f.slider("hue_mkdur", "Transition (ms)", m.durationMs, 0, 5000, 0,
             [m](double ms) { hue::setMarkers(m.enabled, m.prefix, static_cast<int>(ms)); },
             "A marker named hue:Relax recalls the scene Relax while the\n"
             "transport rolls.",
             0, "ms");

    // The markers that match, and whether the name behind the prefix resolves.
    f.tableBegin({"At", "Marker", "Resolves to"});
    for (const hue::Cue& c : m.cues) {
        f.row();
        f.cell();
        f.note(c.at);
        f.cell();
        f.text(c.marker);
        f.cell();
        if (c.resolves.empty()) f.toned("no scene of that name", 2);
        else                    f.toned(c.resolves, 1);
    }
    if (m.cues.empty()) {
        f.row();
        f.cell();
        f.note("--");
        f.cell();
        f.note("no matching markers");
        f.cell();
    }
    f.tableEnd();
}

} // namespace

void modesTabHue(Form& f)
{
    f.columns(2);
    const hue::View v = hue::view();

    f.section("", nullptr, /*wide*/ true);
    f.text("Control Philips Hue lights from the UF8 strips and the UF1. In Hue mode "
           "the left UF8 is theirs; strips without a lamp are dark.");
    modesImportFromOrc(f, "hue");

    bridge(f, v);
    controls(f, v);
    strips(f, v);
    scenes(f, v);
    recordingLight(f, v);
    markerCues(f, v);
}

} // namespace uf8::webui
