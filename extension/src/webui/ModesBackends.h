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
