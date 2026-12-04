#pragma once
//
// ⇨ THE DAW BRIDGE's SOCKET (plan .local-docs/orc-daw-bridge-plan.md, block B).
//
// TCP on 127.0.0.1 only, no login, one thread, poll() (never select(), memory
// sslcore-fd-setsize-kills-reaper). Every complete line a client sends goes to
// the Bridge (DawBridge.h); what the Bridge queues for a client's slot goes out
// on the same thread. Three clients can hold a slot; a fourth is told so and
// closed by the Bridge's answer to its "hello".

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>

namespace orc::daw {

class Server {
  public:
    ~Server();

    // Listen on `port` (0: the system picks, for tests). False with `err` set if
    // the port cannot be had; nothing is left running then.
    bool start(int port, std::string& err);
    void stop();

    bool running() const { return run_.load(); }
    int  port() const { return port_.load(); }        // the one actually bound
    int  clients() const { return clients_.load(); }  // connections, with or without a slot
    // Why the last start failed, "" when it did not (the settings page shows it).
    std::string lastError() const { std::lock_guard<std::mutex> lk(mx_); return err_; }

    // ⇨ THE ONE PLACE THAT DECIDES WHETHER THE BRIDGE LISTENS (Surface's loop,
    // every pass): on and on this port when `want`, otherwise off, and the
    // slots empty with it. Logs a failure once, not every pass.
    void keep(bool want, int port);

  private:
    void loop_(std::uintptr_t listenFd);

    std::atomic<bool> run_{false};
    std::atomic<int>  port_{0};
    std::atomic<int>  clients_{0};
    std::thread       th_;
    mutable std::mutex mx_;
    std::string       err_;
    int               failedPort_ = -1;   // keep(): the port that failed last, not retried every pass
};

// The one ORC has; Surface starts and stops it from rme.json's "daw".
Server& server();

} // namespace orc::daw
