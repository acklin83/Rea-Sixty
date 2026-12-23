#pragma once
//
// What a program started from REAPER must not get: REAPER's open sockets.
//
// ⛔ MEASURED ON LINUX, 23.12.2026: a Chrome started from the extension held the
// extension's listening sockets after REAPER had quit: the web settings' port
// and 49900, the Stream Deck bridge's. `ss -ltnp` named chrome as their holder.
// A child inherits every descriptor that is not close-on-exec, and a browser
// lives on long after the click that started it. The next REAPER could then not
// bind a fixed port until that browser was closed.
//
// Two halves, and both are needed, because either one alone leaves a gap:
//   sockNoInherit()          on every socket the extension opens or accepts
//   spawnDetachedNoInherit() for every program it starts and does not wait for
//
// ⛔ Include after the platform's socket headers (winsock2.h before windows.h).
//
#include <cstdint>
#include <string>
#include <vector>

#if defined(_WIN32)
#  include <windows.h>
#else
#  include <fcntl.h>
#  include <sys/types.h>
#  include <sys/wait.h>
#  include <unistd.h>
#endif

namespace uf8 {

// `s`: a socket of whichever type the platform has. Nothing started later gets it.
template <class Sock>
inline void sockNoInherit(Sock s)
{
#if defined(_WIN32)
    ::SetHandleInformation(reinterpret_cast<HANDLE>(static_cast<std::uintptr_t>(s)), HANDLE_FLAG_INHERIT, 0);
#else
    const int fd = static_cast<int>(s);
    ::fcntl(fd, F_SETFD, ::fcntl(fd, F_GETFD) | FD_CLOEXEC);
#endif
}

#if !defined(_WIN32)
// Starts `args` (program, then its arguments; found on PATH) as nobody's child:
// REAPER never waits for it, and it gets none of REAPER's open files. No shell,
// so an address or a path with a quote in it is just an argument.
inline bool spawnDetachedNoInherit(const std::vector<std::string>& args)
{
    if (args.empty()) return false;
    const pid_t pid = ::fork();
    if (pid < 0) return false;
    if (pid == 0) {
        // Twice, so the program is nobody's child.
        if (::fork() == 0) {
            // ⛔ ::close, with the colons. A caller's namespace may have a close()
            // of its own; then the loop calls that one and closes nothing (it did,
            // in uf8::webui::window, and only Chrome's open files showed it).
            long max = ::sysconf(_SC_OPEN_MAX);
            if (max < 0 || max > 65536) max = 65536;
            for (int fd = 3; fd < max; ++fd) ::close(fd);
            std::vector<char*> argv;
            for (const std::string& a : args) argv.push_back(const_cast<char*>(a.c_str()));
            argv.push_back(nullptr);
            ::execvp(argv[0], argv.data());
            ::_exit(127);
        }
        ::_exit(0);
    }
    int status = 0;
    ::waitpid(pid, &status, 0);
    return true;
}
#endif

} // namespace uf8
