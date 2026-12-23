// ⛔ First: winsock2.h before anything that brings windows.h in.
#include "../../orc/OrcSock.h"

#include "LocalPageServer.h"

#include "../../orc/WebSocket.h"

#include <cctype>
#include <chrono>
#include <map>

#if defined(_WIN32)
#  include <windows.h>
#  include <bcrypt.h>
#  pragma comment(lib, "bcrypt.lib")
#elif defined(__APPLE__)
#  include <cstdlib>
#else
#  include <sys/random.h>
#endif

namespace uf8::webui {

namespace ws = orc::ws;
using orc::sock::kNone;
using orc::sock::sock_t;

namespace {

constexpr std::size_t kMaxConns   = 8;
constexpr std::size_t kMaxHead    = 16 * 1024;
constexpr std::size_t kMaxPending = 8 * 1024 * 1024;
constexpr std::size_t kMaxInbox   = 2000;

struct Conn {
    sock_t        fd = kNone;
    std::string   peer;
    std::string   in, out;
    bool          ws      = false;
    bool          closing = false;   // close once `out` is sent
    bool          dead    = false;
    std::uint64_t sentGen = 0;       // the state it was last sent
    ws::Reader    reader;
    std::chrono::steady_clock::time_point lastRx;
};

std::string lower(std::string s)
{
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

void randomBytes(unsigned char* out, std::size_t n)
{
#if defined(_WIN32)
    ::BCryptGenRandom(nullptr, out, static_cast<ULONG>(n), BCRYPT_USE_SYSTEM_PREFERRED_RNG);
#elif defined(__APPLE__)
    arc4random_buf(out, n);
#else
    // glibc has arc4random only from 2.36; the floor here is older (linux-glibc-abi-floor).
    while (n > 0) {
        const ssize_t got = ::getrandom(out, n, 0);
        if (got <= 0) continue;   // EINTR: again
        out += got;
        n -= static_cast<std::size_t>(got);
    }
#endif
}

// ⛔ NO CHILD INHERITS A SOCKET OF THIS SERVER. Measured on Linux, 23.12.2026: a
// browser started from REAPER kept the listening socket open after REAPER had
// quit, port and all. Whatever the extension starts later (a browser, xdg-open,
// a shell) gets none of these.
void noInherit(sock_t s)
{
#if defined(_WIN32)
    ::SetHandleInformation(reinterpret_cast<HANDLE>(s), HANDLE_FLAG_INHERIT, 0);
#else
    ::fcntl(s, F_SETFD, ::fcntl(s, F_GETFD) | FD_CLOEXEC);
#endif
}

std::string makeToken()
{
    unsigned char b[16];
    randomBytes(b, sizeof(b));
    static const char k[] = "0123456789abcdef";
    std::string o;
    for (const unsigned char c : b) { o.push_back(k[c >> 4]); o.push_back(k[c & 15]); }
    return o;
}

} // namespace

bool localRequestAllowed(const std::string& peer, const std::string& xRealIp, const std::string& xForwardedFor,
                         const std::string& host, const std::string& origin, int port)
{
    if (peer != "127.0.0.1") return false;
    if (!xRealIp.empty() || !xForwardedFor.empty()) return false;
    const std::string me = "127.0.0.1:" + std::to_string(port);
    if (lower(host) != me) return false;
    return origin.empty() || lower(origin) == "http://" + me;
}

LocalPageServer::~LocalPageServer() { stop(); }

std::string LocalPageServer::start(Serve serve, Log log)
{
    stop();
    orc::sock::startup();
    const sock_t fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (fd == kNone) return {};
    noInherit(fd);
    sockaddr_in me{};
    me.sin_family      = AF_INET;
    me.sin_port        = 0;                         // the system picks
    me.sin_addr.s_addr = htonl(INADDR_LOOPBACK);    // ⛔ never the network
    socklen_t len = sizeof(me);
    if (::bind(fd, reinterpret_cast<sockaddr*>(&me), sizeof(me)) != 0 || ::listen(fd, 8) != 0
        || ::getsockname(fd, reinterpret_cast<sockaddr*>(&me), &len) != 0) {
        orc::sock::closeSock(fd);
        if (log) log("web: could not open a socket");
        return {};
    }
    orc::sock::setNonBlocking(fd);
    const int port = ntohs(me.sin_port);
    port_.store(port);
    const std::string token = makeToken();
    {
        std::lock_guard<std::mutex> lk(mx_);
        inbox_.clear();
        events_.clear();
    }
    run_.store(true);
    worker_ = std::thread([this, fd, token, serve = std::move(serve), log = std::move(log)] {
        loop(static_cast<std::uintptr_t>(fd), token, serve, log);
    });
    return "http://127.0.0.1:" + std::to_string(port) + "/s/" + token + "/";
}

void LocalPageServer::stop()
{
    run_.store(false);
    if (worker_.joinable() && worker_.get_id() != std::this_thread::get_id()) worker_.join();
    port_.store(0);
}

std::vector<std::string> LocalPageServer::takeMessages()
{
    std::vector<std::string> got;
    std::lock_guard<std::mutex> lk(mx_);
    got.swap(inbox_);
    return got;
}

void LocalPageServer::publish(std::string state)
{
    std::lock_guard<std::mutex> lk(mx_);
    if (state == state_) return;
    state_ = std::move(state);
    ++stateGen_;
}

void LocalPageServer::send(std::string event)
{
    std::lock_guard<std::mutex> lk(mx_);
    events_.push_back(std::move(event));
}

void LocalPageServer::loop(std::uintptr_t listenValue, std::string token, Serve serve, Log log)
{
    const sock_t listenFd = static_cast<sock_t>(listenValue);
    using clock = std::chrono::steady_clock;
    const std::string base   = "/s/" + token + "/";
    const std::string wsPath = base + "ws";
    const int myPort = port_.load();
    std::map<sock_t, Conn> conns;

    auto queue = [](Conn& c, const std::string& bytes) {
        c.out += bytes;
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
    auto onRequest = [&](Conn& c) {
        const std::size_t end = c.in.find("\r\n\r\n");
        if (end == std::string::npos) {
            if (c.in.size() > kMaxHead) c.dead = true;
            return;
        }
        ws::Request r;
        const std::string head = c.in.substr(0, end + 4);
        c.in.erase(0, end + 4);
        c.closing = true;
        if (!ws::parseRequest(head, r)) {
            queue(c, ws::response(400, "text/plain; charset=utf-8", "bad request"));
            return;
        }
        if (!localRequestAllowed(c.peer, r.header("x-real-ip"), r.header("x-forwarded-for"),
                                 r.header("host"), r.header("origin"), myPort)) {
            if (log) log("web: refused a request from " + c.peer);
            queue(c, ws::response(403, "text/plain; charset=utf-8", "this window only"));
            return;
        }
        if (r.path == wsPath && ws::isUpgrade(r)) {
            queue(c, ws::upgradeResponse(r));
            c.ws = true;
            c.closing = false;
            return;
        }
        if (r.method != "GET") {
            queue(c, ws::response(405, "text/plain; charset=utf-8", "method not allowed"));
            return;
        }
        Asset a;
        if (r.path.rfind(base, 0) == 0 && serve && serve(r.path.substr(base.size()), a) && a.type && a.data)
            queue(c, ws::response(200, a.type, std::string(reinterpret_cast<const char*>(a.data), a.size)));
        else
            queue(c, ws::response(404, "text/plain; charset=utf-8", "not found"));
    };
    auto onFrames = [&](Conn& c) {
        for (;;) {
            ws::Frame f;
            const ws::Take t = ws::takeFrame(c.in, f);
            if (t == ws::Take::Need) return;
            if (t == ws::Take::Bad) { c.dead = true; return; }
            std::string text;
            switch (c.reader.feed(f, text)) {
                case ws::Reader::Got::Nothing: break;
                case ws::Reader::Got::Message: {
                    std::lock_guard<std::mutex> lk(mx_);
                    if (inbox_.size() < kMaxInbox) inbox_.push_back(std::move(text));
                    break;
                }
                case ws::Reader::Got::Ping: queue(c, ws::encodeFrame(ws::kPong, text)); break;
                case ws::Reader::Got::Close:
                    queue(c, ws::encodeFrame(ws::kClose, {}));
                    c.closing = true;
                    return;
                case ws::Reader::Got::Bad: c.dead = true; return;
            }
        }
    };

    while (run_.load()) {
        bool any = false;
        for (const auto& [fd, c] : conns) any = any || (c.ws && !c.dead);
        page_.store(any);

        std::vector<pollfd> fds;
        fds.reserve(conns.size() + 1);
        fds.push_back({ listenFd, POLLIN, 0 });
        for (auto& [fd, c] : conns)
            fds.push_back({ fd, static_cast<short>(POLLIN | (c.out.empty() ? 0 : POLLOUT)), 0 });
        const int ready = orc::sock::pollAll(fds, 20);
        const auto t = clock::now();
        if (ready > 0) {
            for (const pollfd& p : fds) {
                if (!p.revents) continue;
                if (p.fd == listenFd) {
                    for (;;) {
                        sockaddr_in peer{};
                        socklen_t len = sizeof(peer);
                        const sock_t fd = ::accept(listenFd, reinterpret_cast<sockaddr*>(&peer), &len);
                        if (fd == kNone) break;
                        if (conns.size() >= kMaxConns) { orc::sock::closeSock(fd); continue; }
                        noInherit(fd);
                        orc::sock::setNonBlocking(fd);
                        orc::sock::noSigPipe(fd);
                        char ip[INET_ADDRSTRLEN] = {};
                        ::inet_ntop(AF_INET, &peer.sin_addr, ip, sizeof(ip));
                        Conn c;
                        c.fd = fd;
                        c.peer = ip;
                        c.lastRx = t;
                        conns[fd] = std::move(c);
                    }
                    continue;
                }
                const auto it = conns.find(p.fd);
                if (it == conns.end()) continue;
                Conn& c = it->second;
                if (p.revents & POLLIN) {
                    char buf[16384];
                    for (;;) {
                        const long n = orc::sock::recvSome(c.fd, buf, sizeof(buf));
                        if (n > 0) { c.in.append(buf, static_cast<std::size_t>(n)); c.lastRx = t; continue; }
                        if (n == 0 || !orc::sock::wouldBlock())
                            c.dead = true;
                        break;
                    }
                    if (!c.ws && !c.closing) onRequest(c);
                    if (c.ws && !c.dead && !c.closing) onFrames(c);
                } else if (p.revents & (POLLHUP | POLLERR | POLLNVAL)) {
                    c.dead = true;
                }
                if ((p.revents & POLLOUT) && !c.dead) flush(c);
            }
        }

        // What the main thread handed over since the last pass.
        std::string state;
        std::uint64_t gen = 0;
        std::vector<std::string> events;
        {
            std::lock_guard<std::mutex> lk(mx_);
            gen = stateGen_;
            bool wanted = !events_.empty();
            for (const auto& [fd, c] : conns) wanted = wanted || (c.ws && !c.dead && !c.closing && c.sentGen != gen);
            if (wanted) state = state_;
            events.swap(events_);
        }
        for (auto& [fd, c] : conns) {
            if (!c.ws || c.dead || c.closing) continue;
            if (gen != 0 && c.sentGen != gen) {
                c.sentGen = gen;
                queue(c, ws::encodeFrame(ws::kText, state));
            }
            for (const std::string& e : events) queue(c, ws::encodeFrame(ws::kText, e));
        }

        // HTTP that never finishes its request.
        for (auto& [fd, c] : conns)
            if (!c.ws && t - c.lastRx > std::chrono::seconds(10)) c.dead = true;
        for (auto& [fd, c] : conns)
            if (!c.dead && !c.out.empty()) flush(c);
        for (auto it = conns.begin(); it != conns.end();) {
            if (!it->second.dead) { ++it; continue; }
            orc::sock::closeSock(it->first);
            it = conns.erase(it);
        }
    }
    for (auto& [fd, c] : conns) orc::sock::closeSock(fd);
    orc::sock::closeSock(listenFd);
    page_.store(false);
}

} // namespace uf8::webui
