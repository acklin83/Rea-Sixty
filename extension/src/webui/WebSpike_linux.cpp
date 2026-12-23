// Linux' half of the stage-0 test: no window of ours. REAPER draws through SWELL
// on GDK with its own event handler (WDL swell-generic-gdk.cpp), so what this
// measures is which ways to a web view the machine has at all, and it opens the
// page in the browser, the way ORC does.
#if defined(__linux__)

#include "WebSpike.h"

#include "../LogPath.h"

#include <cstdio>
#include <cstdlib>
#include <dlfcn.h>
#include <string>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

namespace uf8::webspike {

namespace {

// One line of a command's output, or "".
std::string firstLine(const char* cmd)
{
    std::string out;
    if (FILE* p = popen(cmd, "r")) {
        char buf[512];
        if (fgets(buf, sizeof(buf), p)) out = buf;
        pclose(p);
    }
    while (!out.empty() && (out.back() == '\n' || out.back() == '\r')) out.pop_back();
    return out;
}

void spawnDetached(const char* prog, const std::string& arg)
{
    const pid_t pid = fork();
    if (pid == 0) {
        // Twice, so the browser is nobody's child and REAPER never waits for it.
        if (fork() == 0) {
            // ⛔ The browser keeps none of REAPER's open files and sockets: measured
            // 23.12.2026, Chrome held REAPER's listening ports after REAPER had quit.
            long max = sysconf(_SC_OPEN_MAX);
            if (max < 0 || max > 65536) max = 65536;
            for (int fd = 3; fd < max; ++fd) ::close(fd);
            execlp(prog, prog, arg.c_str(), static_cast<char*>(nullptr));
            _exit(127);
        }
        _exit(0);
    }
    if (pid > 0) waitpid(pid, nullptr, 0);
}

} // namespace

const char* platName() { return "linux"; }

bool platOpen(const std::string& html)
{
    // Is GTK in REAPER's process at all, or only GDK?
    logLine("linux: gtk_init_check in the process: %s", dlsym(RTLD_DEFAULT, "gtk_init_check") ? "yes" : "no");
    logLine("linux: gtk_main_do_event in the process: %s", dlsym(RTLD_DEFAULT, "gtk_main_do_event") ? "yes" : "no");
    logLine("linux: gdk_event_handler_set in the process: %s", dlsym(RTLD_DEFAULT, "gdk_event_handler_set") ? "yes" : "no");
    // Which WebKitGTK the system has. Not loaded: only looked up.
    const std::string webkit = firstLine("ldconfig -p 2>/dev/null | grep -E 'libwebkit2?gtk' | head -1");
    logLine("linux: WebKitGTK on this system: %s", webkit.empty() ? "none found" : webkit.c_str());
    for (const char* b : {"xdg-open", "chromium", "chromium-browser", "google-chrome", "firefox", "epiphany"}) {
        const std::string where = firstLine((std::string("command -v ") + b + " 2>/dev/null").c_str());
        logLine("linux: %s: %s", b, where.empty() ? "not there" : where.c_str());
    }
    logLine("linux: session %s, desktop %s", getenv("XDG_SESSION_TYPE") ? getenv("XDG_SESSION_TYPE") : "?",
            getenv("XDG_CURRENT_DESKTOP") ? getenv("XDG_CURRENT_DESKTOP") : "?");

    const std::string path = uf8::logPath("rea_sixty_web_stage0.html");
    if (FILE* f = fopen(path.c_str(), "w")) {
        fputs(html.c_str(), f);
        fclose(f);
        spawnDetached("xdg-open", "file://" + path);
        logLine("linux: handed %s to xdg-open", path.c_str());
    } else {
        logLine("linux: could not write %s", path.c_str());
    }
    return false;   // nothing of ours is on screen
}

void platClose() {}
bool platVisible() { return false; }
bool platIsKey() { return false; }
void platEval(const std::string&) {}

} // namespace uf8::webspike

#endif
