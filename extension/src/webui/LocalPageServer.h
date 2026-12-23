#pragma once
//
// The server behind Rea-Sixty's web windows (.local-docs/gui-facelift/BAUPLAN.md,
// stage 1). The same shape as ORC's orc/SettingsServer, and the same parts
// (orc/WebSocket.cpp for HTTP and frames, orc/OrcSock.h for the sockets).
//
// ⛔ THIS COMPUTER ONLY, AND ONLY WHILE A WINDOW IS OPEN. It binds 127.0.0.1 on a
// port the system picks, new each time, and runs only between start() and stop().
//
// ⛔ A TOKEN NOBODY SEES. Every path holds a random value only the window knows,
// and Host and Origin have to be exactly this address, port included
// (localRequestAllowed). No other program on this computer and no page in a
// browser gets in.
//
// ⛔ THE SERVER THREAD NEVER TOUCHES REAPER. This is where it differs from ORC's:
// REAPER's API is main thread only. A message of the page lands in an inbox
// (takeMessages), and what the pages show is a text the main thread hands over
// (publish). The thread in here only moves bytes.
//
// One thread, poll() over the listening socket and the connections. ⛔ Never
// select() (memory sslcore-fd-setsize-kills-reaper).

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace uf8::webui {

// Host and Origin against this server's own address. Origin may be missing (a
// plain page load); when it is there it has to match, port and all. A proxy on
// this computer (a forwarding header) is refused too.
bool localRequestAllowed(const std::string& peer, const std::string& xRealIp, const std::string& xForwardedFor,
                         const std::string& host, const std::string& origin, int port);

// One file of the page, as it sits in the extension.
struct Asset {
    const char*          type = nullptr;   // "text/html; charset=utf-8" ...
    const unsigned char* data = nullptr;
    std::size_t          size = 0;
};

class LocalPageServer {
  public:
    // The file for a name below the server's base ("" is the page itself). false:
    // there is no such file. Called on the server's thread; the names come from
    // the network, so it answers from a fixed list and nothing else.
    using Serve = std::function<bool(const std::string& name, Asset& out)>;
    using Log   = std::function<void(const std::string& line)>;

    LocalPageServer() = default;
    ~LocalPageServer();
    LocalPageServer(const LocalPageServer&)            = delete;
    LocalPageServer& operator=(const LocalPageServer&) = delete;

    // Starts it and returns the page's address ("http://127.0.0.1:<port>/s/<token>/"),
    // "" when no socket could be opened. Stops what ran before.
    std::string start(Serve serve, Log log);
    void        stop();
    bool        running() const { return run_.load(); }
    int         port() const { return port_.load(); }
    // A page's WebSocket is open.
    bool        pageConnected() const { return page_.load(); }

    // What the pages sent since the last call, in order. Any thread.
    std::vector<std::string> takeMessages();
    // What every page should show. A page is sent it when it differs from what
    // that page was sent last, and a page that connects gets it at once. Any thread.
    void publish(std::string state);
    // One message to every connected page, once. Not kept for pages that connect
    // later. Any thread.
    void send(std::string event);

  private:
    void loop(std::uintptr_t listenFd, std::string token, Serve serve, Log log);

    std::thread       worker_;
    std::atomic<bool> run_{false};
    std::atomic<int>  port_{0};
    std::atomic<bool> page_{false};
    std::mutex        mx_;
    std::vector<std::string> inbox_;
    std::vector<std::string> events_;
    std::string       state_;
    std::uint64_t     stateGen_ = 0;
};

} // namespace uf8::webui
