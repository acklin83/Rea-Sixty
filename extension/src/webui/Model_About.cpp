// The About page of the web settings window. Every text and every rule is the
// ImGui pane's (SettingsScreen::drawAbout); that pane keeps its own copy until
// the web window replaces it (BAUPLAN.md, stage 7).
#include "WebUiModel.h"

#include "../LogPath.h"
#include "commit_count.h"   // generated: REASIXTY_COMMIT_COUNT, _VERSION_STR, _VERSION_NAME

#include <chrono>
#include <string>

// The same functions drawAbout calls (main.cpp).
bool        reasixty_consoleOutput();
void        reasixty_setConsoleOutput(bool on);
std::string reasixty_setupExportViaDialog(std::string* errOut);
bool        reasixty_setupImportViaDialog(std::string* errOut);
bool        reasixty_setupRestoreFactoryDefaults(std::string* errOut);
const char* reasixty_reaperVersion();
void        reasixty_openUrl(const char* url);
void        reasixty_revealInFinder(const char* path);
#if defined(_WIN32)
bool        reasixty_installWinUsbDriver(std::string* errOut);
bool        reasixty_uninstallWinUsbDriver(std::string* errOut);
int         reasixty_winUsbJobState();      // 0 idle, 1 running, 2 finished
std::string reasixty_winUsbJobMessage();
void        reasixty_winUsbJobClear();      // consume a finished result
std::string reasixty_winUsbDriverStatus();  // per-device binding, SetupAPI, no UAC
#endif
#if defined(__linux__)
bool        reasixty_installLinuxUdevRule(std::string* errOut);
bool        reasixty_uninstallLinuxUdevRule(std::string* errOut);
#endif

namespace uf8::webui {

namespace {

constexpr const char* kAuthorUrl = "https://stoersender-studio.ch";
constexpr const char* kBeerUrl   = "https://paypal.me/FrankAcklin";
constexpr const char* kRepoUrl   = "https://github.com/acklin83/Rea-Sixty";
// A confirmation that never leaves starts reading like current state (drawAbout).
constexpr double kNoteSeconds = 5.0;

using clock_t_ = std::chrono::steady_clock;

std::string           g_setupMsg;
clock_t_::time_point  g_setupSince;
#if defined(_WIN32)
std::string g_drvStatus;
bool        g_drvStatusInit = false;
std::string g_winusbMsg;
#endif
#if defined(__linux__)
std::string g_udevMsg;
#endif

void setSetupMsg(std::string m)
{
    g_setupMsg = std::move(m);
    g_setupSince = clock_t_::now();
}

std::string logDir(const std::string& file)
{
    std::string dir = file;
    const size_t cut = dir.find_last_of("/\\");
    if (cut != std::string::npos) dir.erase(cut);
    return dir;
}

void state(Json& o)
{
    if (!g_setupMsg.empty()
        && std::chrono::duration<double>(clock_t_::now() - g_setupSince).count() > kNoteSeconds)
        g_setupMsg.clear();

    const std::string frames = uf8::logPath("reaper_uf8_frames.log");
    const std::string colors = uf8::logPath("reaper_uf8_colors.log");
    o.obj();
    o.kv("commits", REASIXTY_COMMIT_COUNT);
    o.kv("version", REASIXTY_VERSION_STR);
    o.kv("codename", REASIXTY_VERSION_NAME);
    o.kv("build", std::string(__DATE__) + " " + __TIME__);
    o.kv("reaper", reasixty_reaperVersion());
    o.kv("repo", kRepoUrl);
    o.kv("setupMsg", g_setupMsg);
    o.kv("console", reasixty_consoleOutput());
    o.kv("logFrames", frames);
    o.kv("logColors", colors);
#if defined(_WIN32)
    o.kv("reveal", "Reveal log folder in Explorer");
    if (!g_drvStatusInit) {
        g_drvStatusInit = true;
        g_drvStatus = reasixty_winUsbDriverStatus();
    }
    // The job runs on a worker; while it runs the two buttons are not there.
    const int jobState = reasixty_winUsbJobState();
    if (jobState == 2) {
        g_winusbMsg = reasixty_winUsbJobMessage();
        g_drvStatus = reasixty_winUsbDriverStatus();
        reasixty_winUsbJobClear();
    } else if (jobState == 1) {
        g_winusbMsg = reasixty_winUsbJobMessage();
    }
    o.key("win").obj();
    o.kv("status", g_drvStatus);
    o.kv("busy", jobState == 1);
    o.kv("msg", g_winusbMsg);
    o.endObj();
#elif defined(__APPLE__)
    o.kv("reveal", "Reveal log folder in Finder");
#else
    o.kv("reveal", "Reveal log folder");
#endif
#if defined(__linux__)
    o.key("udev").obj();
    o.kv("msg", g_udevMsg);
    o.endObj();
#endif
    o.endObj();
}

void act(const Msg& m)
{
    if (m.t == "set") {
        if (m.id == "console") reasixty_setConsoleOutput(m.on);
        return;
    }
    if (m.id == "site")  { reasixty_openUrl(kAuthorUrl); return; }
    if (m.id == "beer")  { reasixty_openUrl(kBeerUrl); return; }
    if (m.id == "repo")  { reasixty_openUrl(kRepoUrl); return; }
    if (m.id == "reveal") {
        reasixty_revealInFinder(logDir(uf8::logPath("reaper_uf8_frames.log")).c_str());
        return;
    }
    if (m.id == "export") {
        std::string err;
        const std::string chosen = reasixty_setupExportViaDialog(&err);
        if (chosen.empty()) setSetupMsg(err.empty() ? "" : "Export failed: " + err);
        else                setSetupMsg("Exported to " + chosen);
        return;
    }
    if (m.id == "import") {
        std::string err;
        if (reasixty_setupImportViaDialog(&err))
            setSetupMsg(err.empty() ? "Setup imported." : ("Setup imported (warning: " + err + ")"));
        else if (!err.empty())
            setSetupMsg("Import failed: " + err);
        return;
    }
    if (m.id == "factory") {
        std::string err;
        if (reasixty_setupRestoreFactoryDefaults(&err))
            setSetupMsg(err.empty() ? "Factory defaults restored." : ("Factory restore warning: " + err));
        else
            setSetupMsg(err.empty() ? "Factory restore failed." : ("Factory restore failed: " + err));
        return;
    }
#if defined(_WIN32)
    if (m.id == "winusb_refresh") { g_drvStatus = reasixty_winUsbDriverStatus(); return; }
    if (m.id == "winusb_install" && reasixty_winUsbJobState() != 1) {
        // The worker owns the outcome message. This only reports a failure to launch.
        std::string err;
        if (!reasixty_installWinUsbDriver(&err))
            g_winusbMsg = err.empty() ? "Driver install could not start." : ("Driver install could not start: " + err);
        return;
    }
    if (m.id == "winusb_uninstall" && reasixty_winUsbJobState() != 1) {
        std::string err;
        if (!reasixty_uninstallWinUsbDriver(&err))
            g_winusbMsg = err.empty() ? "Driver uninstall could not start." : ("Driver uninstall could not start: " + err);
        return;
    }
#endif
#if defined(__linux__)
    if (m.id == "udev_install") {
        std::string err;
        if (reasixty_installLinuxUdevRule(&err))
            g_udevMsg = "udev rule installed. Unplug and replug UF8, UC1 and UF1, then restart REAPER.";
        else
            g_udevMsg = err.empty() ? "udev install failed." : ("udev install failed: " + err);
        return;
    }
    if (m.id == "udev_uninstall") {
        std::string err;
        if (reasixty_uninstallLinuxUdevRule(&err))
            g_udevMsg = "udev rule removed. Unplug and replug UF8, UC1 and UF1, then restart REAPER.";
        else
            g_udevMsg = err.empty() ? "udev uninstall failed." : ("udev uninstall failed: " + err);
        return;
    }
#endif
}

} // namespace

const PageModel kAboutModel{"about", state, act};

} // namespace uf8::webui
