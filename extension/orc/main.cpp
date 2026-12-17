//
// ORC — Open Remote Control. The UF1 as a monitor controller for RME TotalMix,
// without a DAW.
//
// ⛔ THE WALL. This program's sources are listed one by one in
// extension/CMakeLists.txt and the extension's main.cpp is not among them. ORC
// shares the model with Rea-Sixty (the protocol, the device, the TotalMix state,
// the strip catalogue, the EQ curve, the bindings engine) because those files
// ask REAPER nothing; it shares nothing else. If a future change makes ORC reach
// into the extension, the link fails, which is the point: the boundary is
// checked on every build rather than remembered.
//
// Stage 1: open the surface, hold it open, print what it sends.
// Stage 2: bring up the TotalMix link and print the model it answers with.
// Stage 3: draw SPREAD through the shared painter in src/Uf1Spread.{h,cpp}.
// Stage 4: STRIP and the EQ curve, same painter, same caller-owned cache.
// Stage 6: run the extension's bindings engine, through four host callbacks.
// Stage 7 (this file's shape): a face on the Mac. macOS gives the main thread
//   to the event loop, so the surface tick moved to orc/Surface.cpp and what is
//   left here is the order things start and stop in.
//
// ⛔ The Mac side is a status item and a settings page, not a mixer on screen.
// Frank, 25.09.2026: the controls are the UF1. What the Mac has to answer is
// who holds the surface, whether TotalMix is talking, and the handful of
// settings a knob cannot reach.
//
// The pieces and what each is allowed to know:
//   orc/Surface.cpp           the UF1 and TotalMix. Its own thread. No AppKit.
//   orc/OrcConfig.cpp         where ORC's own files live. Plain C++.
//   orc/OrcApp.mm             the status item and its menu. AppKit.
//   orc/OrcWebWindow.mm       the window around the settings page. AppKit.
//   orc/SettingsServer.cpp    serves that page, this computer only. Its own thread.
//   orc/OrcSettingsModel.cpp  what the page shows and changes. Plain C++.
//

#include "OrcLog.h"
#include <chrono>
#include <atomic>
#include <csignal>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

#if !defined(_WIN32)
#  include <unistd.h>
#endif

#include "Bindings.h"
#include "OrcKeyboard.h"
#include "BindingsHost.h"
#include "DawProfileStore.h"
#include "LogPath.h"
#include "OrcConfig.h"
#include "OrcFiles.h"
#include "DawBridge.h"
#include "DawPeer.h"
#include "ExtHost.h"
#include "ExtInstall.h"
#include "ExtMarket.h"
#include "ExtProfile.h"
#include "OrcModes.h"
#include "OrcProfile.h"
#include "ModeBuiltins.h"
#include "OrcUi.h"
#include "PhonesServer.h"
#include "Protocol.h"
#include "RmeManager.h"
#include "RmeRounds.h"
#include "RmeSoftKeys.h"
#include "SettingsServer.h"
#include "ExtActions.h"
#include "Surface.h"

#if defined(_WIN32)
#  include <windows.h>
#  include <timeapi.h>
#endif

namespace rme = reasixty::rme;

namespace {

std::atomic<bool> g_interrupted{false};

// ⛔ A handler does the least it can: one store. Closing a window from inside a
// signal handler would be a call into AppKit from whatever thread the signal
// landed on. The frame callback notices the flag and closes properly.
void onSignal(int) { g_interrupted.store(true); }

orc::Surface* g_surface = nullptr;

// ⇨ ORC's extensions (ExtHost.h). Only in a build with ORC_EXTENSIONS (ORC 2.0).
std::unique_ptr<orc::ext::Host> g_extensions;
// ⇨ The marketplace (ExtMarket.h, plan section 16): the sources' indexes, installs.
std::unique_ptr<orc::ext::Market> g_market;

// What main() does after the loop, in that order. Once, whoever gets there first:
// the end of the loop, or the session ending under it (OrcUi.h).
void closeDown()
{
    static std::atomic<bool> done{false};
    if (done.exchange(true)) return;
    // First: its thread may be calling into everything below.
    orc::settings::server().stop();
    g_surface->stop();
    orc::daw::setPeerRouter(nullptr);
    orc::daw::setExtRouter(nullptr);
    orc::ext::setActionRunner(nullptr);
    orc::ext::setDawAccess({});
    orc::ext::Host::setCurrent(nullptr);
    orc::ext::Market::setCurrent(nullptr);
    g_market.reset();   // its thread ends with its download
    if (g_extensions) g_extensions->stopAll();
    orc::phones::server().stop();
    rme::manager().stop();
    orc::modes::saveIfDirty();
    orc::modes::stopWorkers();
    orc::removeOrcPid();
    orc::clearReleased();
    orc::logLine("ORC: closed.\n");
}

} // namespace

int main()
{
    if (orc::handedToRunningCopy()) return 0;

    std::signal(SIGINT, onSignal);
    std::signal(SIGTERM, onSignal);
#if defined(__linux__)
    // ⛔ A write to a socket whose peer left (a closed browser tab, a DAW client)
    // raises SIGPIPE, and that ends a process. OrcSock sends with MSG_NOSIGNAL; this
    // covers every other writer too (libcurl, ExtNet).
    std::signal(SIGPIPE, SIG_IGN);
#endif

    // ⇨ ORC ALWAYS WRITES ITS LOG TO A FILE (Frank 26.09.2026). Started from
    // Finder or at login there is no terminal, and on 26.09. the reason the UF1
    // stayed on its boot screen was lost that way. Same folder as Rea-Sixty's
    // log (LogPath), orc.log; over 10 MB at start it is moved to orc.log.1.
    {
        const std::string path = uf8::logPath("orc.log");
        std::error_code ec;
        const auto bytes = std::filesystem::file_size(path, ec);
        if (!ec && bytes > 10 * 1024 * 1024) orc_files::replaceFile(path, path + ".1");
#if defined(_WIN32)
        // ⛔ Not the Mac's lines. ORC has no console, so stdout and stderr have no
        // descriptor, and _isatty or _dup2 on that end the process. And setvbuf with _IOLBF
        // and size 0 is an invalid parameter there, which ends it as well; _IOLBF
        // would be full buffering anyway (Microsoft, setvbuf).
        if (std::freopen(path.c_str(), "a", stdout)) std::setvbuf(stdout, nullptr, _IONBF, 0);
        if (std::freopen(path.c_str(), "a", stderr)) std::setvbuf(stderr, nullptr, _IONBF, 0);
#else
        if (::isatty(STDOUT_FILENO)) std::printf("ORC: logging to %s\n", path.c_str());
        if (std::freopen(path.c_str(), "a", stdout)) {
            ::dup2(::fileno(stdout), STDERR_FILENO);
            std::setvbuf(stdout, nullptr, _IOLBF, 0);
        }
#endif
        const std::time_t now = std::time(nullptr);
        char when[32];
        std::strftime(when, sizeof(when), "%Y-%m-%d %H:%M:%S", std::localtime(&now));
        std::printf("\n=== ORC start %s ===\n", when);
    }

#if defined(_WIN32)
    // ⛔ A 2 MS SLEEP TAKES 15.5 MS HERE, 2.4 MS WITH THIS (StoerPC, 04.11.2026). The
    // devices start with about a thousand frames, each followed by 2 ms: the UF8
    // took some 15 s to come up. The UF1's pacer and the 33 ms loops wait the same
    // way. Windows 11 may drop the request for a process without a visible window,
    // and all ORC has is a tray icon, so it asks to have it honoured (Microsoft,
    // SetProcessInformation). Earlier systems refuse that, which changes nothing.
    {
        PROCESS_POWER_THROTTLING_STATE honour{};
        honour.Version     = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
        honour.ControlMask = PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION;
        honour.StateMask   = 0;
        ::SetProcessInformation(::GetCurrentProcess(), ProcessPowerThrottling, &honour, sizeof(honour));
    }
    ::timeBeginPeriod(1);
    struct TimerEnd { ~TimerEnd() { ::timeEndPeriod(1); } } timerEnd;
#endif

    // ⇨ AN IMPORTED PROFILE (OrcProfile.h), before any file is read. With extensions,
    // their list and settings travel with it (ExtProfile.h, plan section 16 M10).
    if (orc::ext::kShipped)
        orc::profile::setExtensionsHook({
            [] { return orc::ext::exportExtensions(orc::ext::Host::current(), orc::supportDir() + "/extensions"); },
            [](const std::vector<orc::profile::File>& f) {
                return orc::ext::importExtensions(f, orc::supportDir() + "/extensions");
            },
        });
    if (const std::string r = orc::profile::applyStaged(); !r.empty())
        orc::logLine("ORC: %s\n", r.c_str());

    // ⇨ ORC'S BINDINGS HOST. The engine is the extension's, unchanged and
    // unforked; what differs is the four answers. Two of them ORC does not have:
    // there is no REAPER to look a command id up in, and no window to type a key
    // chord at, so both stay unset and a binding that asks for them does nothing
    // — which is the honest outcome, not a failure.
    {
        uf8::bindings::Host bh;
        bh.configDir  = []() -> std::string { return orc::supportDir(); };
        bh.configFile = []() -> std::string { return "orc.json"; };
        uf8::bindings::setHost(std::move(bh));
    }
    uf8::bindings::load();
    orc::logLine("ORC: bindings from %s\n", uf8::bindings::configPath().c_str());

    // ⇨ HUE, OBS, DYNAMOUNT (docs/orc-uf8-plan.md stage 6): ORC's own files,
    // and the actions the extension registers, from the same file. No
    // recording light: it follows REAPER's record state (Frank 29.10.2026).
    orc::modes::load();
    // ⛔ Not with extensions: Hue, DynaMount and OBS are extensions then and bring
    // their own actions (plan section 15; the old names were never offered in ORC).
    if (!orc::ext::kShipped) reasixty::modes::registerBuiltins(reasixty::modes::BuiltinHost{});

    // ⇨ EXTENSIONS (plan .local-docs/orc-extensions-plan.md, stages 1 and 2): every
    // valid one in <supportDir>/extensions runs. startAll returns once each has
    // loaded; their actions become builtins here, on the main thread, before the
    // surfaces start (the builtin table has no lock), and the UF8 makes a face for
    // each that has one (Uf8Surface).
    if (orc::ext::kShipped) {
        // What the extensions ORC brings along stand on (plan section 15): the
        // palette of the colour fields, the files Rea-Sixty reads at the handover,
        // the package they are installed from.
        {
            int n = 0;
            const uf8::PaletteRgb* pal = uf8::selPaletteRgb(&n);
            std::vector<std::uint32_t> rgb;
            for (int i = 0; i < n; ++i)
                rgb.push_back((std::uint32_t(pal[i].r) << 16) | (std::uint32_t(pal[i].g) << 8) | pal[i].b);
            orc::ext::setPalette(std::move(rgb));
        }
        orc::ext::setModifiersSource([] {
            const orc::KeyboardMods k = orc::keyboardModifiers();
            orc::ext::Modifiers m;
            m.shift = k.shift; m.cmd = k.cmd; m.ctrl = k.ctrl; m.alt = k.alt;
            m.surfaceShift = uf8::bindings::modifierHeld(uf8::bindings::Modifier::Shift);
            return m;
        });
        orc::ext::setModesStore({
            [](const std::string& k) { return orc::modes::read(k.c_str()); },
            [](const std::string& k, const std::string& v) { orc::modes::write(k.c_str(), v); },
        });
        g_extensions = std::make_unique<orc::ext::Host>(
            orc::supportDir() + "/extensions", orc::version(), orc::ext::Limits{},
            [](const std::string& id, const std::string& line) {
                orc::logLine("ORC ext %s: %s\n", id.c_str(), line.c_str());
            });
        g_extensions->setBundled(orc::resourcesDir() + "/extensions");
        // ⇨ WHAT THE LAST RUN PUT ASIDE (Frank 14.12.2026, S4: install, update and
        // remove with a restart, ExtInstall.h): carried out before anything of
        // the extensions runs, then their page.
        {
            std::vector<std::string> done;
            std::vector<std::string> bundled(std::begin(orc::ext::Host::kBundledIds),
                                             std::end(orc::ext::Host::kBundledIds));
            const std::string page = orc::ext::applyPending(orc::supportDir() + "/extensions", orc::version(),
                                                            bundled, done);
            for (const auto& line : done) orc::logLine("ORC ext %s\n", line.c_str());
            if (!page.empty()) orc::openSettingsAtStart(page);
        }
        // The marketplace, from its cache; what the user switched off and what a
        // source took out does not start (ExtMarket.h, heldAtStart).
        g_market = std::make_unique<orc::ext::Market>(orc::supportDir() + "/extensions", orc::version(),
                                                      [] { orc::requestRestart(); });
        g_extensions->setHeld(orc::ext::heldAtStart(orc::supportDir() + "/extensions", g_market->sources()));
        // M5: Hue, DynaMount and OBS updated from Störsender's index keep their rights.
        g_extensions->setTrusted(orc::ext::trustedPackages(g_market->sources()));
        g_extensions->startAll();
        // The TotalMix banks' "OBS Scenes" kind, from the OBS extension.
        reasixty::rme::softkeys::setObsBank({
            [](int slot) {
                reasixty::rme::softkeys::DynSlot d;
                auto* h = orc::ext::Host::current();
                auto b = h ? h->obsBank() : nullptr;
                if (!b) return d;
                const orc::ext::BankKey k = b->keys()[static_cast<size_t>(slot)];
                if (!k.present) return d;
                d.label = k.label;
                d.led   = k.lamp;
                return d;
            },
            [](int slot) {
                auto* h = orc::ext::Host::current();
                auto b = h ? h->obsBank() : nullptr;
                return b && b->press(slot);
            },
        });
        orc::ext::registerBuiltins(*g_extensions);
        orc::ext::Host::setCurrent(g_extensions.get());
        orc::ext::Market::setCurrent(g_market.get());
        g_market->setAutoCheck(g_market->autoCheck());   // M9: 30 s after the start, then daily
        // Their app parts come in through the bridge's socket (stage 3.8, DawPeer.h).
        orc::daw::setPeerRouter(orc::ext::Host::peerRouter());
        // ⇨ orc.daw (plan 19, F2/F3): the bridge as the scripts see it, and a DAW
        // client's "ext" lines to them.
        orc::daw::setExtRouter(orc::ext::Host::dawRouter());
        // orc.run (plan 19, F4): ORC's actions by name, as a key fires them.
        orc::ext::setActionRunner([](const std::string& name, bool firing, bool pressed) {
            return uf8::bindings::runBuiltin(name, firing, pressed);
        });
        orc::ext::setDawAccess({
            [] { return orc::daw::slotsJson(orc::daw::bridge()); },
            [](int slot) { return orc::daw::slotJson(orc::daw::bridge(), slot); },
            [](const std::string& op, double a, double b, const std::string& s) {
                return orc::daw::act(orc::daw::bridge(), op, a, b, s);
            },
            [](int slot, const std::string& id, const std::string& json) {
                return orc::daw::bridge().sendExt(slot, id, json);
            },
        });
    }

    // The link's settings, ORC's own copy of them. ⛔ Not the extension's file:
    // one writer per file (Frank, 2026-09-25). See OrcConfig.h.
    rme::Config cfg;
    const bool hadFile = orc::loadRmeConfig(cfg);
    // The DAW bridge's own profiles (DawProfileStore.h), next to rme.json.
    orc::daw::profiles().load(orc::supportDir() + "/daw-profiles.json");
    // A fresh install has no file and the extension's default is "off", because
    // there the TotalMix link is a side-car. In ORC it is the whole job, so the
    // first run comes up talking.
    if (!hadFile) cfg.enabled = true;
    if (!orc::kRme) cfg.enabled = false;   // Linux: no TotalMix (OrcConfig.h)
    // Linux's first start: the DAW is all ORC drives there, so the bridge is on and
    // slot 1 speaks plain Mackie Control (Logic, the default elsewhere, has no Linux).
    if (!orc::kRme && !hadFile) {
        cfg.dawEnabled = true;
        cfg.dawSlots[0].profile = "Mackie Control";
    }
    // ⇨ AND WRITE IT DOWN AT ONCE. Rea-Sixty reads this file for its RME
    // side-car and treats a missing one as "no ORC here" (25.09.2026). ORC used
    // to save only after an edit, so a fresh install would have looked absent
    // to REAPER until someone touched a setting.
    if (!hadFile || !orc::kRme) orc::saveRmeConfig(cfg);
    rme::manager().setConfig(cfg);
    // Loading is not an edit. Clearing the flag here is what stops the first
    // frame from writing the file back out over a file nobody touched.
    rme::manager().takeConfigDirty();
    // A channel that leaves TotalMix' layout has to leave the surfaces. The
    // rounds come from the second remote (below); these are the fallback.
    rme::manager().setRounds(3000);
    // ⛔ Not while REAPER holds the UF1: the TotalMix port goes with the surface
    // (see Surface.cpp, the handover). The surface loop starts the link the
    // moment REAPER lets go.
    if (orc::kRme && !orc::reaperWantsUf1()) rme::manager().start();
    if (orc::kRme)
        orc::logLine("ORC: TotalMix on %s, send %d, receive %d. Settings in %s\n",
                    cfg.host.c_str(), cfg.sendPort, cfg.recvPort,
                    orc::rmeConfigPath().c_str());
    else
        orc::logLine("ORC: no TotalMix in this ORC (Linux). Settings in %s\n", orc::rmeConfigPath().c_str());
    std::fflush(stdout);

    // ⇨ ORC MOREME, the headphone mixer in the browser (docs/orc-phones-plan.md).
    // Off from the factory. Its own TotalMix remote, which the handover to
    // REAPER leaves alone (PhonesServer.h).
    {
        namespace ph = orc::phones;
        ph::Settings ps;
        ph::loadSettings(ps);
        std::string pin = ph::loadPin();
        // ⛔ On means a PIN. A file deleted by hand gets a new one.
        if (ps.enabled && pin.empty()) {
            pin = ph::generatePin();
            ph::savePin(pin);
        }
        // ⇨ THE SURFACES' ROUNDS COME FROM THE SECOND REMOTE (RmeManager.h,
        // setRoundSink; Frank 15.12.2026): its rounds stall only its own meters.
        // The surfaces' link asks itself only while none come (no second remote
        // in TotalMix).
        // And next to rme.json for Rea-Sixty, which then asks no rounds of its own
        // on the same remote while REAPER has the surfaces (RmeRounds.h).
        ph::server().link().setRoundSink([](const rme::NameRound& r) {
            rme::manager().applyNameRoundFrom(r);
            const long long wall = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::system_clock::now().time_since_epoch()).count();
            const std::string json = rme::roundsToJson(r, wall);
            const std::string path = orc::supportDir() + "/" + rme::roundsFileName();
            const std::string tmp = path + "." + std::to_string(orc_files::currentPid());
            if (FILE* f = std::fopen(tmp.c_str(), "wb")) {
                const bool ok = std::fwrite(json.data(), 1, json.size(), f) == json.size();
                if (std::fclose(f) == 0 && ok && orc_files::replaceFile(tmp, path)) return;
                orc_files::removeFile(tmp);
            }
        });
        if (!orc::kRme) ps.enabled = false;   // MoreMe is TotalMix' too
        ph::server().apply(ps, pin);
        if (ps.enabled)
            orc::logLine("MoreMe: on, page port %d, TotalMix send %d, receive %d\n",
                         ps.webPort, ps.sendPort, ps.recvPort);
    }

    // ORC runs: Rea-Sixty waits for the receipt only while this pid lives.
    orc::writeOrcPid();

    orc::Surface surface;
    g_surface = &surface;
    surface.start();
    // Back from an imported profile: the settings window says how it went.
    if (!orc::profile::lastApplied().empty()) surface.requestSettings();

    // The platform owns the main thread from here until the user quits.
    orc::runApp(surface, [] { return g_interrupted.load() || orc::restartRequested(); },
                [] { closeDown(); });
    closeDown();
    if (orc::restartRequested()) orc::relaunch();
    return 0;
}
