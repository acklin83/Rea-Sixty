// Modes › OBS of the web settings window. Control for control the ImGui pane's
// tab (drawObsTab_ in SettingsScreen.cpp), arranged in two cards as in the
// mockup Frank approved (23.12.2026): the link, and what OBS says back.
#include "Model_Modes.h"
#include "ModesBackends.h"

#include <cstdio>
#include <string>

std::string reasixty_orcModesDir();          // ORC's own mode settings, or empty
int         reasixty_importModesFromOrc();   // copy them over; how many came

namespace uf8::webui {

void modesImportFromOrc(Form& f, const char* id)
{
    if (reasixty_orcModesDir().empty()) return;
    static int s_lastCount = -1;
    f.button((std::string("import_") + id).c_str(), "Import from ORC", [] { s_lastCount = reasixty_importModesFromOrc(); },
             /*same*/ false, "Takes ORC's Hue, OBS and DynaMount settings over these.");
    if (s_lastCount >= 0) {
        char done[48];
        snprintf(done, sizeof(done), "%d values imported", s_lastCount);
        f.note(done);
    }
}

void modesTabObs(Form& f)
{
    f.columns(2);
    const obs::View v = obs::view();

    f.section("OBS Studio");
    f.note("Server on in OBS under Tools, WebSocket Server Settings.");
    modesImportFromOrc(f, "obs");
    f.toggle("obs_on", "Talk to OBS", v.enabled, [](bool on) { obs::setEnabled(on); });
    // What the link is doing: connected, trying, gave up.
    f.status(v.link, v.status.empty() ? std::string("off") : v.status);
    f.input("obs_host", "Host", v.host, "", [](const std::string& s) { obs::setHost(s); }, nullptr, 0, false, 200);
    f.number("obs_port", "Port", v.port, 0, [](double p) { obs::setPort(static_cast<int>(p)); });
    f.input("obs_pw", "Password", v.password, "", [](const std::string& s) { obs::setPassword(s); }, nullptr, 0, false, 200,
            /*secret*/ true);
    f.note("Stored in clear text.");

    // What OBS says back, so a wrong password or a missing scene shows here and
    // not only on the keys.
    char hdr[64];
    snprintf(hdr, sizeof(hdr), "Scenes (%d)", static_cast<int>(v.scenes.size()));
    f.section(hdr);
    if (v.scenes.empty()) {
        f.note("None yet, they arrive when the link is up.");
    } else {
        for (size_t i = 0; i < v.scenes.size(); ++i)
            f.marked(std::to_string(i + 1) + "  " + v.scenes[i], v.scenes[i] == v.current, /*live*/ true);
    }
    f.button("obs_refresh", "Read the scenes again", [] { obs::refreshScenes(); }, /*same*/ false,
             "A marker named \"obs: Wide\" switches to that scene while\n"
             "rolling.");
}

} // namespace uf8::webui
