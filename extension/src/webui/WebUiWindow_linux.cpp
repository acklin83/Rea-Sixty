// Linux' half of Rea-Sixty's web windows: there is no window of ours. REAPER
// draws through SWELL on GDK with its own event handler (WDL swell-generic-gdk.cpp),
// and a GTK window in the same process would replace it. So the page goes to the
// browser, as ORC's settings do (orc/OrcLinux.cpp).
#if defined(__linux__)

#include "WebUiWindow.h"

#include <string>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

namespace uf8::webui::window {

namespace {

bool spawnDetached(const char* prog, const std::string& arg)
{
    const pid_t pid = fork();
    if (pid < 0) return false;
    if (pid == 0) {
        // Twice, so the browser is nobody's child and REAPER never waits for it.
        if (fork() == 0) {
            execlp(prog, prog, arg.c_str(), static_cast<char*>(nullptr));
            _exit(127);
        }
        _exit(0);
    }
    int status = 0;
    waitpid(pid, &status, 0);
    return true;
}

} // namespace

const char* platName() { return "linux"; }

bool open(int, const std::string& url, const char*, int, int)
{
    if (!spawnDetached("xdg-open", url)) logLine("linux: could not run xdg-open; open %s in a browser", url.c_str());
    return false;   // nothing of ours is on screen
}

// A browser tab cannot be closed from here.
void close(int) {}
bool visible(int) { return false; }
bool isKey() { return false; }
void eval(int, const std::string&) {}

} // namespace uf8::webui::window

#endif
