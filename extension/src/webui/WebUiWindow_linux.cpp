// Linux' half of Rea-Sixty's web windows: there is no window of ours. REAPER
// draws through SWELL on GDK with its own event handler (WDL swell-generic-gdk.cpp),
// and a GTK window in the same process would replace it. So the page goes to the
// browser, as ORC's settings do (orc/OrcLinux.cpp).
#if defined(__linux__)

#include "WebUiWindow.h"

#include <cstdlib>
#include <initializer_list>
#include <string>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

namespace uf8::webui::window {

namespace {

bool spawnDetached(const std::vector<std::string>& args)
{
    if (args.empty()) return false;
    const pid_t pid = fork();
    if (pid < 0) return false;
    if (pid == 0) {
        // Twice, so the browser is nobody's child and REAPER never waits for it.
        if (fork() == 0) {
            // ⛔ The browser keeps none of REAPER's open files and sockets: measured
            // 23.12.2026, Chrome held REAPER's listening ports after REAPER had quit.
            long max = sysconf(_SC_OPEN_MAX);
            if (max < 0 || max > 65536) max = 65536;
            // ⛔ ::close, with the colons: this namespace has a close(int) of its own
            // (the window's), and without them the loop called that one and closed
            // nothing. Found by looking at Chrome's open files on Linux.
            for (int fd = 3; fd < max; ++fd) ::close(fd);
            std::vector<char*> argv;
            for (const std::string& a : args) argv.push_back(const_cast<char*>(a.c_str()));
            argv.push_back(nullptr);
            execvp(argv[0], argv.data());
            _exit(127);
        }
        _exit(0);
    }
    int status = 0;
    waitpid(pid, &status, 0);
    return true;
}

// The first of `names` that is a program on PATH, "" when none is.
std::string onPath(std::initializer_list<const char*> names)
{
    const char* path = getenv("PATH");
    if (!path) return {};
    const std::string all = path;
    for (const char* name : names) {
        size_t at = 0;
        while (at <= all.size()) {
            const size_t end = all.find(':', at);
            const std::string dir = all.substr(at, end == std::string::npos ? std::string::npos : end - at);
            if (!dir.empty()) {
                const std::string full = dir + "/" + name;
                if (access(full.c_str(), X_OK) == 0) return full;
            }
            if (end == std::string::npos) break;
            at = end + 1;
        }
    }
    return {};
}

} // namespace

const char* platName() { return "linux"; }

// ⇨ A WINDOW OF ITS OWN WHERE CHROME OR CHROMIUM IS THERE (Frank 23.12.2026).
// Measured on Ubuntu 24.04: REAPER's libSwell imports no GTK at all, only GDK, so
// nothing GTK can live in its process. Chrome and Chromium open an address as a
// window without the browser's bars (--app=); every other machine gets a tab in
// its default browser, as ORC's settings do.
bool open(int, const std::string& url, const char*, int width, int height)
{
    const std::string chrome = onPath({"google-chrome", "google-chrome-stable", "chromium", "chromium-browser"});
    if (!chrome.empty()
        && spawnDetached({chrome, "--app=" + url,
                          "--window-size=" + std::to_string(width) + "," + std::to_string(height)})) {
        logLine("linux: opened the page as a window of %s", chrome.c_str());
        return false;   // on screen, but not a window of ours
    }
    if (spawnDetached({"xdg-open", url})) logLine("linux: handed the page to xdg-open");
    else                                  logLine("linux: could not run xdg-open; open %s in a browser", url.c_str());
    return false;
}

// A browser tab cannot be closed from here.
void close(int) {}
bool visible(int) { return false; }
bool isKey() { return false; }
void eval(int, const std::string&) {}

} // namespace uf8::webui::window

#endif
