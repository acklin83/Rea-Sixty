#pragma once
//
// A tiny TCP server on 127.0.0.1 for the extension tests (test_ext_net,
// test_ext_moved), and the WebSocket frames they speak. Header only. Nothing
// leaves the machine.

#include "OrcSock.h"   // ⛔ first (winsock2)

#include <atomic>
#include <chrono>
#include <cstddef>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace testnet {

using orc::sock::sock_t;
using orc::sock::kNone;

// ── a tiny TCP server on 127.0.0.1 ───────────────────────────────────────────

struct Server {
    sock_t           fd = kNone;
    int              port = 0;
    std::thread      th;
    std::atomic<bool> stop{false};
    std::mutex       mu;
    std::string      seen;   // everything the last client sent

    // `serve(clientFd, server)` runs once per connection on the server thread.
    void start(std::function<void(sock_t, Server&)> serve)
    {
        orc::sock::startup();
        fd = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        sockaddr_in me{};
        me.sin_family = AF_INET;
        me.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        me.sin_port = 0;
        ::bind(fd, reinterpret_cast<sockaddr*>(&me), sizeof(me));
        ::listen(fd, 8);
        socklen_t len = sizeof(me);
        ::getsockname(fd, reinterpret_cast<sockaddr*>(&me), &len);
        port = ntohs(me.sin_port);
        orc::sock::setNonBlocking(fd);
        th = std::thread([this, serve] {
            while (!stop.load()) {
                std::vector<pollfd> fds{ pollfd{ fd, POLLIN, 0 } };
                if (orc::sock::pollAll(fds, 20) <= 0) continue;
                const sock_t c = ::accept(fd, nullptr, nullptr);
                if (c == kNone) continue;
                serve(c, *this);
                orc::sock::closeSock(c);
            }
        });
    }
    ~Server()
    {
        stop.store(true);
        if (th.joinable()) th.join();
        if (fd != kNone) orc::sock::closeSock(fd);
    }
};

// Blocking-ish read on a server socket until `done(buffer)` or 3 s.
// `eof`: set when the client closed (rather than just went quiet).
inline std::string readUntil(sock_t c, const std::function<bool(const std::string&)>& done, bool* eof = nullptr,
                             std::string in = std::string())
{
    char buf[4096];
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (!done(in) && std::chrono::steady_clock::now() < until) {
        std::vector<pollfd> fds{ pollfd{ c, POLLIN, 0 } };
        if (orc::sock::pollAll(fds, 20) <= 0) continue;
        const long n = orc::sock::recvSome(c, buf, sizeof(buf));
        if (n <= 0) {
            if (eof) *eof = true;
            break;
        }
        in.append(buf, static_cast<std::size_t>(n));
    }
    return in;
}

inline void writeAll(sock_t c, const std::string& s)
{
    std::size_t off = 0;
    while (off < s.size()) {
        const long n = orc::sock::sendSome(c, s.data() + off, s.size() - off);
        if (n > 0) { off += static_cast<std::size_t>(n); continue; }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

// One server text frame (unmasked). Up to 64 KB.
inline std::string wsFrame(const std::string& text)
{
    std::string f;
    f += static_cast<char>(0x81);
    if (text.size() < 126) {
        f += static_cast<char>(text.size());
    } else {
        f += static_cast<char>(126);
        f += static_cast<char>((text.size() >> 8) & 0xff);
        f += static_cast<char>(text.size() & 0xff);
    }
    f += text;
    return f;
}

// A close frame with a code and a reason.
inline std::string wsClose(int code, const std::string& why)
{
    std::string f;
    f += static_cast<char>(0x88);
    f += static_cast<char>(2 + why.size());
    f += static_cast<char>((code >> 8) & 0xff);
    f += static_cast<char>(code & 0xff);
    f += why;
    return f;
}

// Reads one masked client text frame (up to 64 KB), unmasked. "" when none came;
// `eof` set when the client closed. ⛔ Two frames can arrive in one read: pass
// `carry` (one per connection) and the bytes after this frame wait there for the
// next call instead of being lost.
inline std::string wsRead(sock_t c, bool* eof = nullptr, std::string* carry = nullptr)
{
    auto need = [](const std::string& b) -> std::size_t {
        if (b.size() < 2) return 2;
        const std::size_t len7 = static_cast<unsigned char>(b[1]) & 0x7f;
        if (len7 < 126) return 6 + len7;
        if (b.size() < 4) return 4;
        return 8 + ((static_cast<std::size_t>(static_cast<unsigned char>(b[2])) << 8) | static_cast<unsigned char>(b[3]));
    };
    std::string start;
    if (carry) start.swap(*carry);
    const std::string head = readUntil(c, [&](const std::string& b) { return b.size() >= need(b); }, eof, start);
    if (head.size() < 2 || head.size() < need(head)) {
        if (carry) *carry = head;   // a part of a frame: keep it
        return {};
    }
    if (carry) *carry = head.substr(need(head));
    const std::size_t len7 = static_cast<unsigned char>(head[1]) & 0x7f;
    const std::size_t at = len7 < 126 ? 2 : 4;
    const std::size_t n = need(head) - at - 4;
    std::string out;
    for (std::size_t i = 0; i < n; ++i) out += static_cast<char>(head[at + 4 + i] ^ head[at + (i % 4)]);
    return out;
}

} // namespace testnet
