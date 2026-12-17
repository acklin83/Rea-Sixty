// ⇨ ORC ON LINUX (Frank 17.12.2026: "orc für Linux ist ein Muss. Rme kann bei Linux
// vorerst weg bleiben."; plan .local-docs/orc-extensions-plan.md, section 19, L3).
//
// What the Mac's status item (OrcApp.mm) and Windows' tray icon (OrcTray.cpp) do,
// without a toolkit:
//   · ONE ORC, through a socket in ORC's folder. A second start hands over and
//     leaves: it opens the first one's settings, passes on an .orcext, or with
//     --quit ends it. The .desktop file offers "Settings" and "Quit" that way.
//   · THE SETTINGS IN THE DEFAULT BROWSER (Frank 17.12.: Q2 "browser"), opened with
//     xdg-open. The page's server stops by itself a minute after the last page
//     closed (SettingsServer::stopWhenIdle): nothing listens when nobody looks.
//   · OPEN AT LOGIN as ~/.config/autostart/orc.desktop.
//   · THE FILE DIALOGS through zenity or kdialog, when one is installed.
// No icon in a panel: GNOME shows none without an extension, and a D-Bus tray
// would be a toolkit of its own. The launcher is the way in.

#include "OrcUi.h"
#include "OrcWebWindow.h"

#include "ExtFace.h"
#include "ExtHost.h"
#include "OrcConfig.h"
#include "OrcFiles.h"
#include "OrcLog.h"
#include "SettingsServer.h"
#include "Surface.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <fcntl.h>
#include <spawn.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;

namespace orc {

namespace {

namespace set = orc::settings;

int               g_listen = -1;     // the one-ORC socket, this ORC's
bool              g_autostart = false;   // started at login: no browser
std::atomic<bool> g_quit{false};     // --quit from a second start
std::mutex        g_addrMx;
std::string       g_addr;            // the running page server's address

std::string socketPath() { return supportDir() + "/orc.sock"; }

// The command line, from /proc: an .orcext to open, or --quit.
std::vector<std::string> arguments()
{
    std::vector<std::string> out;
    std::ifstream f("/proc/self/cmdline", std::ios::binary);
    std::string a;
    bool first = true;
    while (std::getline(f, a, '\0')) {
        if (first) { first = false; continue; }   // the program itself
        if (!a.empty()) out.push_back(a);
    }
    return out;
}

// Runs a program with these arguments, not waiting for it. No shell.
bool spawn(const std::vector<std::string>& argv)
{
    std::vector<char*> args;
    for (const auto& s : argv) args.push_back(const_cast<char*>(s.c_str()));
    args.push_back(nullptr);
    pid_t pid = 0;
    if (::posix_spawnp(&pid, args[0], nullptr, nullptr, args.data(), environ) != 0) return false;
    // Reaped on a thread of its own, so no zombie stays behind.
    std::thread([pid] { int st = 0; ::waitpid(pid, &st, 0); }).detach();
    return true;
}

// A file dialog through zenity or kdialog, on a thread; `done` gets the path ("" for
// none). Without either: the page's error line says so.
void chooseFile(bool save, const std::string& title, const std::string& filter,
                std::function<void(const std::string&)> done)
{
    std::thread([save, title, filter, done = std::move(done)] {
        std::string cmd;
        if (::access("/usr/bin/zenity", X_OK) == 0)
            cmd = std::string("/usr/bin/zenity --file-selection") + (save ? " --save --confirm-overwrite" : "")
                + " --title='" + title + "'" + (filter.empty() ? "" : " --file-filter='" + filter + "'");
        else if (::access("/usr/bin/kdialog", X_OK) == 0)
            cmd = std::string("/usr/bin/kdialog ") + (save ? "--getsavefilename" : "--getopenfilename") + " . '"
                + filter + "' --title '" + title + "'";
        if (cmd.empty()) {
            set::server().post([](set::Context& c) { c.error = "No file dialog: install zenity or kdialog"; });
            return;
        }
        std::string path;
        if (FILE* p = ::popen(cmd.c_str(), "r")) {
            char buf[4096];
            while (std::fgets(buf, sizeof buf, p)) path += buf;
            ::pclose(p);
        }
        while (!path.empty() && (path.back() == '\n' || path.back() == '\r')) path.pop_back();
        done(path);
    }).detach();
}

std::string autostartFile()
{
    const char* x = std::getenv("XDG_CONFIG_HOME");
    std::string base = x && *x == '/' ? std::string(x) : std::string();
    if (base.empty()) {
        const char* home = std::getenv("HOME");
        if (!home || !*home) return {};
        base = std::string(home) + "/.config";
    }
    return base + "/autostart/orc.desktop";
}

std::string exePath()
{
    char exe[4096];
    const ssize_t n = ::readlink("/proc/self/exe", exe, sizeof(exe) - 1);
    if (n <= 0) return {};
    exe[n] = 0;
    return exe;
}

void setLogin(bool on)
{
    const std::string f = autostartFile();
    if (f.empty()) return;
    if (!on) {
        orc_files::removeFile(f);
    } else {
        ::mkdir(f.substr(0, f.find_last_of('/')).c_str(), 0755);
        std::ofstream o(f, std::ios::binary | std::ios::trunc);
        o << "[Desktop Entry]\nType=Application\nName=ORC\nExec=\"" << exePath()
          << "\" --autostart\nX-GNOME-Autostart-enabled=true\nNoDisplay=true\n";
    }
    const bool now = ::access(f.c_str(), F_OK) == 0;
    set::server().post([now](set::Context& c) { c.loginAvailable = true; c.loginOn = now; });
}

// A line from a second start: "open", "quit" or "package <path>".
void handle(const std::string& line)
{
    if (line == "none") return;
    if (line == "quit") g_quit.store(true);
    else if (line.rfind("package ", 0) == 0) webwindow::presentPackage(line.substr(8));
    else webwindow::present("");
}

void serveSecondStarts()
{
    if (g_listen < 0) return;
    for (;;) {
        const int c = ::accept(g_listen, nullptr, nullptr);
        if (c < 0) return;
        std::string line;
        char buf[1024];
        // A short line, sent at once by the other ORC; it waits for nothing.
        for (int tries = 0; tries < 20; ++tries) {
            const ssize_t n = ::recv(c, buf, sizeof buf, MSG_DONTWAIT);
            if (n > 0) { line.append(buf, static_cast<std::size_t>(n)); if (line.find('\n') != std::string::npos) break; }
            else if (n == 0) break;
            else std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        ::close(c);
        if (const auto nl = line.find('\n'); nl != std::string::npos) line.resize(nl);
        handle(line);
    }
}

} // namespace

// ── one ORC ──────────────────────────────────────────────────────────────────

bool handedToRunningCopy()
{
    std::string say = "open";
    for (const auto& a : arguments()) {
        if (a == "--quit") say = "quit";
        else if (a == "--autostart") { g_autostart = true; say = "none"; }
        else if (orc::ext::kShipped && a.size() > 7 && a.compare(a.size() - 7, 7, ".orcext") == 0) {
            char real[4096];
            say = "package " + std::string(::realpath(a.c_str(), real) ? real : a.c_str());
        }
    }
    const std::string path = socketPath();
    if (path.size() >= sizeof(sockaddr_un::sun_path)) return false;
    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    std::strncpy(addr.sun_path, path.c_str(), sizeof(addr.sun_path) - 1);

    // Another ORC answers: hand over and leave.
    const int c = ::socket(AF_UNIX, SOCK_STREAM, 0);
    if (c >= 0 && ::connect(c, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0) {
        const std::string line = say + "\n";
        // At login with an ORC already there: leave quietly, no page.
        if (say != "none") (void)!::send(c, line.data(), line.size(), MSG_NOSIGNAL);
        ::close(c);
        return true;
    }
    if (c >= 0) ::close(c);
    if (say == "quit") return true;   // nothing to quit: leave all the same

    // This is the one: a socket left by an ORC that crashed goes first.
    ::unlink(path.c_str());
    g_listen = ::socket(AF_UNIX, SOCK_STREAM, 0);
    if (g_listen >= 0) {
        ::fcntl(g_listen, F_SETFL, ::fcntl(g_listen, F_GETFL, 0) | O_NONBLOCK);
        ::fcntl(g_listen, F_SETFD, FD_CLOEXEC);
        if (::bind(g_listen, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0 || ::listen(g_listen, 4) != 0) {
            ::close(g_listen);
            g_listen = -1;
        } else {
            ::chmod(path.c_str(), 0600);   // this user's ORC only
        }
    }
    if (say.rfind("package ", 0) == 0) orc::openPackage(say.substr(8));
    return false;
}

void runApp(Surface& surface, const std::function<bool()>& interrupted, const std::function<void()>&)
{
    // Open at login can be set here: every ORC on Linux is "installed".
    set::server().post([](set::Context& c) {
        c.loginAvailable = true;
        c.loginOn = ::access(autostartFile().c_str(), F_OK) == 0;
    });
    // ⇨ NO ICON IN A PANEL, SO THE PAGE IS THE SIGN THAT ORC RUNS: started from the
    // launcher, ORC opens its settings; at login (--autostart) it does not.
    if (!g_autostart) webwindow::present("");
    while (!(interrupted && interrupted()) && !g_quit.load()) {
        serveSecondStarts();
        // 360 on a surface: the settings.
        if (surface.takeSettingsRequest()) webwindow::toggle();
        // Back from a restart for an extension: its page (ExtInstall.h).
        const std::string startPage = orc::takeStartPage();
        if (!startPage.empty()) webwindow::present(startPage);
        const std::string package = orc::takePackage();
        if (!package.empty()) webwindow::presentPackage(package);
        surface.setSettingsShown(webwindow::isShowing());
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    webwindow::closeForQuit();
    if (g_listen >= 0) {
        ::close(g_listen);
        g_listen = -1;
        ::unlink(socketPath().c_str());
    }
}

void relaunch()
{
    if (g_listen >= 0) {
        ::close(g_listen);
        g_listen = -1;
        ::unlink(socketPath().c_str());
    }
    const std::string exe = exePath();
    if (!exe.empty()) spawn({ exe });
}

// ── the settings, in the browser ─────────────────────────────────────────────

namespace webwindow {

void present(const std::string& page)
{
    std::string address;
    if (!set::server().running()) {
        set::Host host;
        host.setLogin   = [](bool on) { setLogin(on); };
        host.chooseLogo = [] {
            chooseFile(false, "Logo", "*.png *.jpg *.jpeg",
                       [](const std::string& p) { if (!p.empty()) set::server().post([p](set::Context& c) { set::logoChosen(p, c); }); });
        };
        host.chooseProfileExport = [] {
            chooseFile(true, "Export profile", "*.orcprofile",
                       [](const std::string& p) { if (!p.empty()) set::server().post([p](set::Context& c) { set::profileExportChosen(p, c); }); });
        };
        host.chooseProfileImport = [] {
            chooseFile(false, "Import profile", "*.orcprofile",
                       [](const std::string& p) { if (!p.empty()) set::server().post([p](set::Context& c) { set::profileImportChosen(p, c); }); });
        };
        host.chooseExtPackage = [] {
            chooseFile(false, "Extension", "*.orcext",
                       [](const std::string& p) { if (!p.empty()) set::server().post([p](set::Context& c) { set::extPackageChosen(p, c); }); });
        };
        set::server().stopWhenIdle(60000);
        address = set::server().start(resourcesDir() + "/settings", host);
        set::server().post([](set::Context& c) {
            c.loginAvailable = true;
            c.loginOn = ::access(autostartFile().c_str(), F_OK) == 0;
        });
        if (address.empty()) return;
        std::lock_guard<std::mutex> lk(g_addrMx);
        g_addr = address;
    } else {
        std::lock_guard<std::mutex> lk(g_addrMx);
        address = g_addr;
    }
    if (address.empty()) return;
    std::string url = address;
    if (!page.empty()) url += "#" + page;
    if (!spawn({ "xdg-open", url }))
        orc::logLine("Settings: could not run xdg-open; open %s in a browser\n", url.c_str());
}

void presentPackage(const std::string& path)
{
    present("extensions");
    set::server().post([path](set::Context& c) { set::extPackageChosen(path, c); });
}

// 360 on a surface: a browser tab cannot be closed from here, so a second press
// with the page open does nothing.
void toggle()
{
    if (!isShowing()) present("");
}

bool isShowing()
{
    return set::server().running() && set::server().pageConnected();
}

void closeForQuit()
{
    set::server().stop();
}

} // namespace webwindow

} // namespace orc
