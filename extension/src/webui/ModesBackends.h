#pragma once
//
// What the Modes pane's device tabs (OBS, …) read and set, as plain values and
// functions. The managers behind them own threads and sockets; a pane's model
// asks through this, so the model runs without them (tools/webui_demo, the pane
// test) and the manager's header stays out of it.
//
// Inside REAPER the functions are Backend_*.cpp's; main thread only.
//
#include <string>
#include <vector>

namespace uf8::webui {
// The surfaces' key colours, 0xRRGGBB each: what a key can be lit in. A colour
// chosen for a key is a place in this list.
std::vector<int> surfacePalette();
} // namespace uf8::webui

// ── DynaMount: up to eight robotic mic stands on the UF8's strips ──
namespace uf8::webui::dyna {

struct Mount {
    bool        enabled = false;
    std::string name, ip;
    int         color = 0;   // a place in surfacePalette()
    std::string status;      // the protocol it answers with, "offline", or "--" while off
};
struct Preset {
    std::string name;
    int         stands = -1;   // how many stands it holds a position for; -1 = empty
};
struct View {
    bool                fillRight = false;   // which side the stands' strips collect on
    std::vector<Mount>  mounts;
    std::vector<Preset> presets;
};

View view();
void setFillRight(bool right);
void setMount(int idx, bool enabled, const std::string& name, const std::string& ip, int color);
void detect(int idx);
void home(int idx);   // drive it to the reference pose
void setPresetName(int slot, const std::string& name);
void recallPreset(int slot);
void storePreset(int slot);
void clearPreset(int slot);

} // namespace uf8::webui::dyna

// ── Philips Hue: lamps, rooms and zones on the UF8's strips, scenes on keys ──
namespace uf8::webui::hue {

// One entry of a list: what is sent when it is picked, and what it reads.
struct Entry {
    std::string key, label;
};
struct Slot {
    bool        enabled = false;
    std::string label;        // what the scribble row shows
    std::string target;       // an entry of View::targets, "" = none
    std::string targetName;   // what the bridge calls it (also when it is not in the list)
    int         kind = 0;     // 0 none, 1 a lamp, 2 a room or zone
    int         colour = 0;   // a place in surfacePalette()
    bool        recLight = false;
    std::string live;         // its state in words, "" while off or empty
};
struct SceneSlot {
    std::string scene;     // an entry of View::scenes, "" = none
    std::string preview;   // its name ("Room > Scene"), or the bridge's name when it is not in the list
    std::string label;     // the key's label
    int         rgb = 0xFFFFFF;
};
struct Controls {
    bool bottomOff = true;
    int  pot = 0, potFlip = 1;   // 0 hue, 1 saturation, 2 colour temperature, 3 nothing
    int  push = 0;               // 0 white / colour, 1 lamp on / off, 2 nothing
    int  transitionMs = 100;
};
struct RecLight {
    bool        enabled = false;
    bool        group = false;    // false: the slots ticked under Rec light; true: a room or zone
    std::string groupId;          // an entry of View::groups
    std::string scene;            // while recording: a scene's id, "" = a colour
    int         rgb = 0xE02020;
    int         brightness = 100;   // per cent
    bool        restoreScene = false;   // when it stops: false = as they were, true = recall a scene
    std::string restoreSceneId;
};
struct Cue {
    std::string at, marker;
    std::string resolves;   // "Room > Scene", "" = no scene of that name
};
struct Markers {
    bool             enabled = false;
    std::string      prefix;
    int              durationMs = 400;
    std::vector<Cue> cues;   // the project's markers that carry the prefix
};
struct View {
    int                      link = 0;   // 0 no bridge, 1 trying, 2 online, 3 failed
    std::string              status, bridgeId, bridgeIp;
    bool                     pairing = false;
    std::vector<std::string> found;      // addresses discovery turned up
    bool                     fillRight = false;
    std::vector<Entry>       targets;    // every lamp, then every room and zone that can be dimmed
    std::vector<Slot>        slots;
    Controls                 controls;
    std::vector<Entry>       scenes;
    std::vector<SceneSlot>   sceneSlots;
    std::vector<Entry>       groups;     // rooms and zones for the recording light
    RecLight                 rec;
    Markers                  markers;
};

View view();
void findBridge();
void pair();
void cancelPairing();
void refresh();
void forget();
void setBridgeIp(const std::string& ip);
void setFillRight(bool right);
void setSlotEnabled(int i, bool on);
void setSlotLabel(int i, const std::string& label);
void setSlotTarget(int i, const std::string& key);
void setSlotColour(int i, int colour);
void setSlotRecLight(int i, bool on);
void setControls(const Controls& c);
void setSceneSlotScene(int i, const std::string& sceneId);
void setSceneSlotLabel(int i, const std::string& label);
void setSceneSlotRgb(int i, int rgb);
void setRecLight(const RecLight& r);
void toggleRecTest();   // holds the recording light until pressed again
void setMarkers(bool enabled, const std::string& prefix, int durationMs);

} // namespace uf8::webui::hue

// ── OBS Studio over its WebSocket server ──
namespace uf8::webui::obs {

struct View {
    bool                     enabled = false;
    std::string              host;
    int                      port = 0;
    std::string              password;
    int                      link = 0;   // 0 off, 1 connecting, 2 ready, 3 failed
    std::string              status;     // the link in words, "" while off
    std::vector<std::string> scenes;
    std::string              current;    // the scene on air
};

View view();
void setEnabled(bool on);
void setHost(const std::string& host);
void setPort(int port);
void setPassword(const std::string& password);
void refreshScenes();

} // namespace uf8::webui::obs
