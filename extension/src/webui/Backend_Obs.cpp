// The OBS tab's values, from and to the OBS manager (ModesBackends.h).
#include "ModesBackends.h"

#include "../ObsManager.h"

namespace uf8::webui::obs {

View view()
{
    auto& om = reasixty::obs::manager();
    const reasixty::obs::Config cfg = om.config();
    View v;
    v.enabled  = cfg.enabled;
    v.host     = cfg.host;
    v.port     = cfg.port;
    v.password = om.password();
    switch (om.link()) {
        case reasixty::obs::LinkState::Connecting: v.link = 1; break;
        case reasixty::obs::LinkState::Ready:      v.link = 2; break;
        case reasixty::obs::LinkState::Failed:     v.link = 3; break;
        default:                                   v.link = 0; break;
    }
    v.status  = om.status();
    v.scenes  = om.scenes();
    v.current = om.currentScene();
    return v;
}

void setEnabled(bool on)
{
    auto& om = reasixty::obs::manager();
    reasixty::obs::Config cfg = om.config();
    cfg.enabled = on;
    om.setConfig(cfg);
}

void setHost(const std::string& host)
{
    auto& om = reasixty::obs::manager();
    reasixty::obs::Config cfg = om.config();
    cfg.host = host;
    om.setConfig(cfg);
}

void setPort(int port)
{
    auto& om = reasixty::obs::manager();
    reasixty::obs::Config cfg = om.config();
    cfg.port = port;
    om.setConfig(cfg);
}

void setPassword(const std::string& password) { reasixty::obs::manager().setPassword(password); }

void refreshScenes() { reasixty::obs::manager().refreshScenes(); }

} // namespace uf8::webui::obs
