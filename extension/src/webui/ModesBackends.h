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
