#include "OrcSock.h"   // ⛔ first: before anything that brings windows.h in

#include "DawServer.h"

#include "DawBridge.h"
#include "DawPeer.h"
#include "OrcLog.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <map>
#include <vector>

namespace orc::daw {

namespace {

using orc::sock::sock_t;
using orc::sock::kNone;

constexpr std::size_t kMaxLine    = 64 * 1024;   // a line longer than this is not ours
constexpr std::size_t kMaxPending = 1024 * 1024; // a client that stops reading is dropped
constexpr int         kPollMs     = 5;           // how soon a fader move leaves ORC

struct Conn {
    sock_t        fd   = kNone;
    int           slot = -1;
    std::string   ext;           // an extension's app part (DawPeer.h), no slot
    std::uint64_t id   = 0;      // for the router: which connection of that extension
    std::string   in, out;
    bool          closing = false, dead = false;
};

} // namespace

Server& server()
{
    static Server s;
    return s;
}

Server::~Server() { stop(); }

bool Server::start(int port, std::string& err)
{
    stop();
    orc::sock::startup();
    const sock_t fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (fd == kNone) { err = "no socket"; return false; }
    orc::sock::allowQuickRebind(fd);
    sockaddr_in me{};
    me.sin_family      = AF_INET;
    me.sin_port        = htons(static_cast<std::uint16_t>(port));
    me.sin_addr.s_addr = htonl(INADDR_LOOPBACK);    // ⛔ never the network
    socklen_t len = sizeof(me);
    if (::bind(fd, reinterpret_cast<sockaddr*>(&me), sizeof(me)) != 0 || ::listen(fd, 8) != 0
        || ::getsockname(fd, reinterpret_cast<sockaddr*>(&me), &len) != 0) {
        orc::sock::closeSock(fd);
        err = "port " + std::to_string(port) + " is in use";
        return false;
    }
    orc::sock::setNonBlocking(fd);
    port_.store(ntohs(me.sin_port));
    run_.store(true);
    th_ = std::thread([this, fd] { loop_(static_cast<std::uintptr_t>(fd)); });
    err.clear();
    return true;
}

void Server::keep(bool want, int port)
{
    if (!want) {
        if (running()) {
            stop();
            bridge().reset();
            orc::logLine("DAW: bridge off\n");
        }
        failedPort_ = -1;
        std::lock_guard<std::mutex> lk(mx_);
        err_.clear();
        return;
    }
    if (running() && port_.load() == port) return;
    if (!running() && failedPort_ == port) return;   // tried, failed: wait for a change
    std::string err;
    if (running()) { stop(); bridge().reset(); }
    if (start(port, err)) {
        failedPort_ = -1;
        orc::logLine("DAW: bridge listening on 127.0.0.1:%d\n", port_.load());
    } else {
        failedPort_ = port;
        orc::logLine("DAW: bridge not started: %s\n", err.c_str());
    }
    std::lock_guard<std::mutex> lk(mx_);
    err_ = err;
}

void Server::stop()
{
    if (run_.exchange(false) && th_.joinable()) th_.join();
    port_.store(0);
    clients_.store(0);
}

void Server::loop_(std::uintptr_t listenValue)
{
    const sock_t listenFd = static_cast<sock_t>(listenValue);
    std::map<sock_t, Conn> conns;
    Bridge& br = bridge();
    std::uint64_t nextId = 1;

    auto queue = [](Conn& c, const std::string& line) {
        c.out += line;
        c.out += '\n';
        if (c.out.size() > kMaxPending) c.dead = true;
    };
    auto flush = [](Conn& c) {
        while (!c.out.empty()) {
            const long n = orc::sock::sendSome(c.fd, c.out.data(), c.out.size());
            if (n > 0) { c.out.erase(0, static_cast<std::size_t>(n)); continue; }
            if (n < 0 && orc::sock::wouldBlock()) return;
            c.dead = true;
            return;
        }
        if (c.closing) c.dead = true;
    };
    auto lines = [&](Conn& c) {
        for (;;) {
            const std::size_t nl = c.in.find('\n');
            if (nl == std::string::npos) {
                if (c.in.size() > kMaxLine) c.dead = true;
                return;
            }
            std::string text = c.in.substr(0, nl);
            c.in.erase(0, nl + 1);
            if (!text.empty() && text.back() == '\r') text.pop_back();
            if (text.empty()) continue;
            if (!c.ext.empty()) {
                if (PeerRouter* pr = peerRouter()) pr->line(c.ext, c.id, text);
                continue;
            }
            const Bridge::Result r = br.line(c.slot, text);
            if (!r.ext.empty()) {
                // A newer app part of the same extension replaces the older.
                for (auto& [ofd, other] : conns)
                    if (&other != &c && other.ext == r.ext && !other.closing) {
                        queue(other, errorLine("another app part of " + r.ext + " connected"));
                        other.closing = true;
                    }
                c.ext = r.ext;
                c.id  = nextId++;
                for (const auto& l : r.reply) queue(c, l);
                if (PeerRouter* pr = peerRouter()) pr->connected(c.ext, c.id, r.extVer);
                orc::logLine("ORC: app part of %s connected\n", c.ext.c_str());
                continue;
            }
            if (r.slot != c.slot && r.slot >= 0) {
                c.slot = r.slot;
                // A hub that joined its DAW's slot has a handle of its own (ORC Link).
                if (c.slot >= Bridge::kJoinBase) orc::logLine("DAW: a hub joined slot %d\n", br.slotOf(c.slot) + 1);
                else                             orc::logLine("DAW: slot %d connected\n", c.slot + 1);
            }
            for (const auto& l : r.reply) queue(c, l);
            if (r.close) { c.closing = true; return; }
        }
    };

    while (run_.load()) {
        std::vector<pollfd> fds;
        fds.push_back(pollfd{ listenFd, POLLIN, 0 });
        for (auto& [fd, c] : conns) {
            // What the surface queued for this client's slot.
            if (c.slot >= 0) for (const auto& l : br.takeOutgoing(c.slot)) queue(c, l);
            // What the extension sent its app part.
            if (!c.ext.empty() && !c.closing)
                if (PeerRouter* pr = peerRouter())
                    for (const auto& l : pr->takeOutgoing(c.ext, c.id)) queue(c, l);
            // LP1: the socket runs for extensions alone, the DAW bridge is off.
            if (c.slot >= 0 && !br.slotsOpen()) c.dead = true;
            short ev = POLLIN;
            if (!c.out.empty()) ev |= POLLOUT;
            fds.push_back(pollfd{ fd, ev, 0 });
        }
        const int n = orc::sock::pollAll(fds, kPollMs);
        if (n < 0 && !orc::sock::wouldBlock()) break;

        if (fds[0].revents & POLLIN) {
            for (;;) {
                sockaddr_in peer{};
                socklen_t   plen = sizeof(peer);
                const sock_t cfd = ::accept(listenFd, reinterpret_cast<sockaddr*>(&peer), &plen);
                if (cfd == kNone) break;
                orc::sock::setNonBlocking(cfd);
                orc::sock::noSigPipe(cfd);
                Conn c;
                c.fd = cfd;
                conns.emplace(cfd, std::move(c));
            }
        }
        for (std::size_t i = 1; i < fds.size(); ++i) {
            auto it = conns.find(fds[i].fd);
            if (it == conns.end()) continue;
            Conn& c = it->second;
            const short re = fds[i].revents;
            if (re & (POLLERR | POLLNVAL)) { c.dead = true; continue; }
            if (re & (POLLIN | POLLHUP)) {
                char buf[8192];
                for (;;) {
                    const long got = orc::sock::recvSome(c.fd, buf, sizeof(buf));
                    if (got > 0) { c.in.append(buf, static_cast<std::size_t>(got)); continue; }
                    if (got < 0 && orc::sock::wouldBlock()) break;
                    c.dead = true;   // 0: the client hung up
                    break;
                }
                if (!c.closing) lines(c);
            }
            flush(c);
        }
        for (auto it = conns.begin(); it != conns.end();) {
            if (!it->second.dead) { ++it; continue; }
            if (it->second.slot >= 0) {
                const int si = br.slotOf(it->second.slot);
                br.detach(it->second.slot);
                if (it->second.slot >= Bridge::kJoinBase) orc::logLine("DAW: a hub left slot %d\n", si + 1);
                else                                      orc::logLine("DAW: slot %d disconnected\n", it->second.slot + 1);
            }
            if (!it->second.ext.empty()) {
                if (PeerRouter* pr = peerRouter()) pr->disconnected(it->second.ext, it->second.id);
                orc::logLine("ORC: app part of %s disconnected\n", it->second.ext.c_str());
            }
            orc::sock::closeSock(it->second.fd);
            it = conns.erase(it);
        }
        clients_.store(static_cast<int>(conns.size()));
    }
    for (auto& [fd, c] : conns) {
        if (c.slot >= 0) br.detach(c.slot);
        if (!c.ext.empty())
            if (PeerRouter* pr = peerRouter()) pr->disconnected(c.ext, c.id);
        orc::sock::closeSock(fd);
    }
    orc::sock::closeSock(listenFd);
    clients_.store(0);
}

} // namespace orc::daw
