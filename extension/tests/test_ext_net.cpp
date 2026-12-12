// ORC extensions, stages 3.2-3.5 (plan .local-docs/orc-extensions-plan.md,
// section 14): the network under orc.http/tcp/udp/ws, against servers on
// 127.0.0.1 that this test starts itself. Nothing leaves the machine.

#include "OrcSock.h"   // ⛔ first (winsock2)

#include "ExtNet.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

using namespace orc::ext;
using namespace orc::ext::net;
using orc::sock::sock_t;
using orc::sock::kNone;

static int g_fail = 0;
#define EXPECT(cond) do { if (!(cond)) { \
    std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); ++g_fail; } } while (0)

static bool contains(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

// Waits for `pred` up to `ms`.
template <class F> static bool waitFor(F pred, int ms = 5000)
{
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    while (std::chrono::steady_clock::now() < until) {
        if (pred()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return pred();
}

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
static std::string readUntil(sock_t c, const std::function<bool(const std::string&)>& done)
{
    std::string in;
    char buf[4096];
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (!done(in) && std::chrono::steady_clock::now() < until) {
        std::vector<pollfd> fds{ pollfd{ c, POLLIN, 0 } };
        if (orc::sock::pollAll(fds, 20) <= 0) continue;
        const long n = orc::sock::recvSome(c, buf, sizeof(buf));
        if (n <= 0) break;
        in.append(buf, static_cast<std::size_t>(n));
    }
    return in;
}

static void writeAll(sock_t c, const std::string& s)
{
    std::size_t off = 0;
    while (off < s.size()) {
        const long n = orc::sock::sendSome(c, s.data() + off, s.size() - off);
        if (n > 0) { off += static_cast<std::size_t>(n); continue; }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

static std::shared_ptr<Owner> owner(const std::string& rule, std::vector<int> ports, const std::string& fieldValue = "127.0.0.1")
{
    auto o = std::make_shared<Owner>();
    o->id = "ch.test.net";
    o->perms.net.push_back({ rule, std::move(ports) });
    o->setFields({ { "host", fieldValue } });
    return o;
}

// ── pure pieces ──────────────────────────────────────────────────────────────

static void testUrl()
{
    Url u;
    std::string err;
    EXPECT(parseUrl("http://192.168.1.5/api/level?x=1", u, err) && u.scheme == "http" && u.host == "192.168.1.5"
           && u.port == 80 && u.target == "/api/level?x=1");
    EXPECT(parseUrl("https://Discovery.MeetHue.com", u, err) && u.port == 443 && u.target == "/");
    EXPECT(parseUrl("ws://127.0.0.1:4455", u, err) && u.port == 4455 && u.target == "/");
    EXPECT(parseUrl("http://[fe80::1]:8080/x#frag", u, err) && u.host == "fe80::1" && u.port == 8080 && u.target == "/x");
    EXPECT(parseUrl("http://host?q", u, err) && u.target == "/?q");
    EXPECT(!parseUrl("ftp://host/", u, err));
    EXPECT(!parseUrl("http://user:pw@host/", u, err));
    EXPECT(!parseUrl("http://host:0/", u, err));
    EXPECT(!parseUrl("http://host:70000/", u, err));
    EXPECT(!parseUrl("http:///x", u, err));
    EXPECT(!parseUrl("http://host/a b", u, err));
    EXPECT(!parseUrl("host/x", u, err));
}

static void testRequest()
{
    Url u;
    std::string err, out;
    parseUrl("http://10.0.0.5:8080/move?h=1", u, err);
    EXPECT(buildHttpRequest("GET", u, {}, "", out, err));
    EXPECT(contains(out, "GET /move?h=1 HTTP/1.1\r\n") && contains(out, "Host: 10.0.0.5:8080\r\n")
           && contains(out, "Connection: close\r\n\r\n") && contains(out, "User-Agent: ORC\r\n")
           && !contains(out, "Content-Length"));
    EXPECT(buildHttpRequest("PUT", u, { { "Content-Type", "application/json" } }, "{}", out, err));
    EXPECT(contains(out, "Content-Length: 2\r\n") && contains(out, "\r\n\r\n{}"));
    EXPECT(!buildHttpRequest("GET", u, { { "Host", "evil" } }, "", out, err));
    EXPECT(!buildHttpRequest("GET", u, { { "X-A", "1\r\nX-B: 2" } }, "", out, err));
    EXPECT(!buildHttpRequest("GET", u, { { "Bad Name", "1" } }, "", out, err));
    EXPECT(!buildHttpRequest("GE T", u, {}, "", out, err));
    parseUrl("http://[fe80::1]/", u, err);
    EXPECT(buildHttpRequest("GET", u, {}, "", out, err) && contains(out, "Host: [fe80::1]\r\n"));
}

static void testParseResponse()
{
    HttpResult r;
    const std::string ok = "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nContent-Length: 5\r\n\r\nhello";
    EXPECT(parseHttpResponse(ok.substr(0, 20), false, r) == 0);
    EXPECT(parseHttpResponse(ok.substr(0, ok.size() - 2), false, r) == 0);
    EXPECT(parseHttpResponse(ok.substr(0, ok.size() - 2), true, r) == -1);
    EXPECT(parseHttpResponse(ok, false, r) == 1 && r.ok && r.status == 200 && r.body == "hello");
    EXPECT(r.headers.size() == 2 && r.headers[0].first == "content-type" && r.headers[0].second == "text/plain");

    const std::string chunked = "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n4\r\nWiki\r\n5;x=y\r\npedia\r\n0\r\n\r\n";
    EXPECT(parseHttpResponse(chunked.substr(0, chunked.size() - 3), false, r) == 0);
    EXPECT(parseHttpResponse(chunked, false, r) == 1 && r.body == "Wikipedia");
    EXPECT(parseHttpResponse("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nzz\r\n", false, r) == -1);

    const std::string cont = "HTTP/1.1 100 Continue\r\n\r\nHTTP/1.1 201 Created\r\nContent-Length: 2\r\n\r\nok";
    EXPECT(parseHttpResponse(cont, false, r) == 1 && r.status == 201 && r.body == "ok");

    const std::string closeDelim = "HTTP/1.0 200 OK\r\n\r\n{\"result\": \"success\"}";
    EXPECT(parseHttpResponse(closeDelim, false, r) == 0);
    EXPECT(parseHttpResponse(closeDelim, true, r) == 1 && r.body == "{\"result\": \"success\"}");

    EXPECT(parseHttpResponse("HTTP/1.1 200 OK\r\nContent-Length: 99\r\n\r\n", false, r, /*head*/ true) == 1 && r.body.empty());
    EXPECT(parseHttpResponse("HTTP/1.1 204 No Content\r\n\r\n", false, r) == 1 && r.status == 204);
    EXPECT(parseHttpResponse("HTTP/1.1 301 Moved\r\nLocation: http://x/\r\nContent-Length: 0\r\n\r\n", false, r) == 1
           && r.status == 301 && r.headers[0].second == "http://x/");
    EXPECT(parseHttpResponse("SSH-2.0-OpenSSH\r\n\r\n", false, r) == -1);
    EXPECT(parseHttpResponse("HTTP/1.1 200 OK\r\nContent-Length: 99999999999\r\n\r\n", false, r) == -1);
}

// ── HTTP against a local server ──────────────────────────────────────────────

static void testHttp()
{
    Server srv;
    srv.start([](sock_t c, Server& s) {
        const std::string req = readUntil(c, [](const std::string& b) { return b.find("\r\n\r\n") != std::string::npos; });
        { std::lock_guard<std::mutex> lk(s.mu); s.seen = req; }
        if (contains(req, "GET /chunked "))
            writeAll(c, "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n3\r\nabc\r\n0\r\n\r\n");
        else if (contains(req, "GET /slow "))
            std::this_thread::sleep_for(std::chrono::milliseconds(800));
        else
            writeAll(c, "HTTP/1.1 200 OK\r\nX-Thing: yes\r\nContent-Length: 7\r\n\r\nlevel=8");
    });

    // user:<field> = what the user typed, here 127.0.0.1
    auto o = owner("user:host", { srv.port });
    std::mutex mu;
    std::vector<HttpResult> got;
    auto done = [&](HttpResult r) { std::lock_guard<std::mutex> lk(mu); got.push_back(std::move(r)); };
    auto count = [&] { std::lock_guard<std::mutex> lk(mu); return got.size(); };
    std::string err;

    HttpCall call;
    call.url = "http://127.0.0.1:" + std::to_string(srv.port) + "/api/level";
    call.headers = { { "Accept", "text/plain" } };
    EXPECT(httpRequest(o, call, done, err));
    EXPECT(waitFor([&] { return count() == 1; }));
    {
        std::lock_guard<std::mutex> lk(mu);
        EXPECT(got.size() == 1 && got[0].ok && got[0].status == 200 && got[0].body == "level=8");
        EXPECT(got.size() == 1 && got[0].headers.size() == 2 && got[0].headers[0].first == "x-thing");
    }
    {
        std::lock_guard<std::mutex> lk(srv.mu);
        EXPECT(contains(srv.seen, "GET /api/level HTTP/1.1\r\n"));
        EXPECT(contains(srv.seen, "Host: 127.0.0.1:" + std::to_string(srv.port) + "\r\n"));
        EXPECT(contains(srv.seen, "Accept: text/plain\r\n"));
    }

    call.url = "http://127.0.0.1:" + std::to_string(srv.port) + "/chunked";
    EXPECT(httpRequest(o, call, done, err));
    EXPECT(waitFor([&] { return count() == 2; }));
    { std::lock_guard<std::mutex> lk(mu); EXPECT(got.size() == 2 && got[1].ok && got[1].body == "abc"); }

    // timeout: the server holds the line, the request gives up
    call.url = "http://127.0.0.1:" + std::to_string(srv.port) + "/slow";
    call.timeoutMs = 200;
    EXPECT(httpRequest(o, call, done, err));
    EXPECT(waitFor([&] { return count() == 3; }));
    { std::lock_guard<std::mutex> lk(mu); EXPECT(got.size() == 3 && !got[2].ok && contains(got[2].error, "timed out")); }
    call.timeoutMs = kDefaultTimeout;

    // refused before anything starts: another port, another address, loopback under lan
    call.url = "http://127.0.0.1:" + std::to_string(srv.port + 1) + "/";
    EXPECT(!httpRequest(o, call, done, err) && contains(err, "port"));
    call.url = "http://127.0.0.2:" + std::to_string(srv.port) + "/";
    EXPECT(!httpRequest(o, call, done, err));
    auto lanOnly = owner("lan", { srv.port });
    std::vector<std::string> logged;
    lanOnly->log = [&](const std::string& l) { std::lock_guard<std::mutex> lk(mu); logged.push_back(l); };
    call.url = "http://127.0.0.1:" + std::to_string(srv.port) + "/";
    // mayAsk passes (lan could cover a name or address), the lookup refuses: the
    // script hears it in the callback and the log has it
    EXPECT(httpRequest(lanOnly, call, done, err));
    EXPECT(waitFor([&] { return count() == 4; }));
    {
        std::lock_guard<std::mutex> lk(mu);
        EXPECT(got.size() == 4 && !got[3].ok && contains(got[3].error, "not in the local network"));
        EXPECT(!logged.empty() && contains(logged[0], "refused"));
    }
    // headers ORC sets itself
    call.headers = { { "Host", "x" } };
    EXPECT(!httpRequest(o, call, done, err) && contains(err, "itself"));
    call.headers.clear();
    // untrustedCert only with https
    call.untrustedCert = true;
    EXPECT(!httpRequest(o, call, done, err));
    call.untrustedCert = false;
    // the 17th operation is refused
    o->open.store(kMaxOpen);
    EXPECT(!httpRequest(o, call, done, err) && contains(err, "too many"));
    o->open.store(0);
    EXPECT(waitFor([&] { return o->open.load() == 0; }));
}

// ── TCP ──────────────────────────────────────────────────────────────────────

static void testTcp()
{
    Server srv;
    srv.start([](sock_t c, Server& s) {
        // echo until the client closes or "bye" arrives
        std::string all;
        char buf[1024];
        const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(3);
        while (std::chrono::steady_clock::now() < until && !s.stop.load()) {
            std::vector<pollfd> fds{ pollfd{ c, POLLIN, 0 } };
            if (orc::sock::pollAll(fds, 20) <= 0) continue;
            const long n = orc::sock::recvSome(c, buf, sizeof(buf));
            if (n <= 0) break;
            all.append(buf, static_cast<std::size_t>(n));
            writeAll(c, std::string(buf, static_cast<std::size_t>(n)));
            if (contains(all, "bye")) break;
        }
    });
    auto o = owner("user:host", { srv.port });
    std::mutex mu;
    std::string data, why;
    std::atomic<bool> opened{false}, closed{false};
    StreamEvents ev;
    ev.onOpen  = [&] { opened.store(true); };
    ev.onData  = [&](std::string d) { std::lock_guard<std::mutex> lk(mu); data += d; };
    ev.onClose = [&](int, std::string w) { std::lock_guard<std::mutex> lk(mu); why = w; closed.store(true); };
    std::string err;
    auto st = tcpConnect(o, "127.0.0.1", srv.port, 2000, ev, err);
    EXPECT(st != nullptr);
    if (!st) return;
    EXPECT(waitFor([&] { return opened.load(); }));
    EXPECT(st->send("hello "));
    EXPECT(st->send("bye"));
    EXPECT(waitFor([&] { std::lock_guard<std::mutex> lk(mu); return data == "hello bye"; }));
    EXPECT(waitFor([&] { return closed.load(); }));
    { std::lock_guard<std::mutex> lk(mu); EXPECT(contains(why, "other side")); }
    EXPECT(!st->send("late"));

    // a stopped extension closes its connections
    opened.store(false);
    closed.store(false);
    auto st2 = tcpConnect(o, "127.0.0.1", srv.port, 2000, ev, err);
    EXPECT(st2 != nullptr);
    EXPECT(waitFor([&] { return opened.load(); }));
    o->closed.store(true);
    EXPECT(waitFor([&] { return closed.load(); }));
    { std::lock_guard<std::mutex> lk(mu); EXPECT(why == "stopped"); }
    EXPECT(waitFor([&] { return o->open.load() == 0; }));
    // nothing new once closed
    EXPECT(tcpConnect(o, "127.0.0.1", srv.port, 2000, ev, err) == nullptr);

    // not allowed
    auto other = owner("user:host", { srv.port }, "10.0.0.1");
    EXPECT(tcpConnect(other, "127.0.0.1", srv.port, 2000, ev, err) == nullptr);
}

// ── UDP ──────────────────────────────────────────────────────────────────────

static void testUdp()
{
    orc::sock::startup();
    // an echo device on 127.0.0.1
    const sock_t dev = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    sockaddr_in me{};
    me.sin_family = AF_INET;
    me.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    ::bind(dev, reinterpret_cast<sockaddr*>(&me), sizeof(me));
    socklen_t len = sizeof(me);
    ::getsockname(dev, reinterpret_cast<sockaddr*>(&me), &len);
    const int devPort = ntohs(me.sin_port);
    std::atomic<bool> stop{false};
    std::atomic<int>  clientPort{0};
    std::thread echo([&] {
        char buf[2048];
        while (!stop.load()) {
            std::vector<pollfd> fds{ pollfd{ dev, POLLIN, 0 } };
            if (orc::sock::pollAll(fds, 20) <= 0) continue;
            sockaddr_in from{};
            socklen_t fl = sizeof(from);
            const long n = ::recvfrom(dev, buf, sizeof(buf), 0, reinterpret_cast<sockaddr*>(&from), &fl);
            if (n <= 0) continue;
            clientPort.store(ntohs(from.sin_port));
            ::sendto(dev, buf, static_cast<int>(n), 0, reinterpret_cast<sockaddr*>(&from), fl);
        }
    });

    auto o = owner("user:host", { devPort });
    std::mutex mu;
    std::vector<std::string> msgs, errors;
    std::string fromIp;
    int fromPort = 0;
    std::atomic<bool> closed{false};
    DatagramEvents ev;
    ev.onMessage = [&](std::string d, std::string ip, int port) {
        std::lock_guard<std::mutex> lk(mu);
        msgs.push_back(d);
        fromIp = ip;
        fromPort = port;
    };
    ev.onError = [&](std::string e) { std::lock_guard<std::mutex> lk(mu); errors.push_back(e); };
    ev.onClose = [&](std::string) { closed.store(true); };
    std::string err;
    auto dg = udpOpen(o, 0, ev, err);
    EXPECT(dg != nullptr);
    if (dg) {
        EXPECT(dg->sendTo("127.0.0.1", devPort, "ping"));
        EXPECT(waitFor([&] { std::lock_guard<std::mutex> lk(mu); return msgs.size() == 1; }));
        {
            std::lock_guard<std::mutex> lk(mu);
            EXPECT(msgs.size() == 1 && msgs[0] == "ping" && fromIp == "127.0.0.1" && fromPort == devPort);
        }
        // a stranger that was never sent to is not heard
        const sock_t stranger = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        sockaddr_in to{};
        to.sin_family = AF_INET;
        to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        to.sin_port = htons(static_cast<uint16_t>(clientPort.load()));
        ::sendto(stranger, "spam", 4, 0, reinterpret_cast<sockaddr*>(&to), sizeof(to));
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        { std::lock_guard<std::mutex> lk(mu); EXPECT(msgs.size() == 1); }
        orc::sock::closeSock(stranger);
        // a refused destination is an error, not a datagram
        EXPECT(dg->sendTo("127.0.0.1", devPort + 1, "x"));
        EXPECT(waitFor([&] { std::lock_guard<std::mutex> lk(mu); return errors.size() == 1; }));
        // broadcast never
        EXPECT(dg->sendTo("255.255.255.255", devPort, "x"));
        EXPECT(waitFor([&] { std::lock_guard<std::mutex> lk(mu); return errors.size() == 2; }));
        dg->close();
        EXPECT(waitFor([&] { return closed.load(); }));
        EXPECT(!dg->sendTo("127.0.0.1", devPort, "late"));
    }
    stop.store(true);
    echo.join();
    orc::sock::closeSock(dev);

    auto none = std::make_shared<Owner>();
    EXPECT(udpOpen(none, 0, ev, err) == nullptr && contains(err, "no net permission"));
}

// ── WebSocket ────────────────────────────────────────────────────────────────

static std::string wsFrame(const std::string& text)
{
    std::string f;
    f += static_cast<char>(0x81);
    f += static_cast<char>(text.size());   // short messages only
    f += text;
    return f;
}

// Reads one masked client text frame (short), unmasked.
static std::string wsRead(sock_t c)
{
    const std::string head = readUntil(c, [](const std::string& b) {
        return b.size() >= 2 && b.size() >= 6u + (static_cast<unsigned char>(b[1]) & 0x7f);
    });
    if (head.size() < 6) return {};
    const std::size_t n = static_cast<unsigned char>(head[1]) & 0x7f;
    std::string out;
    for (std::size_t i = 0; i < n && 6 + i < head.size(); ++i) out += static_cast<char>(head[6 + i] ^ head[2 + (i % 4)]);
    return out;
}

static void testWs()
{
    Server srv;
    srv.start([](sock_t c, Server& s) {
        const std::string req = readUntil(c, [](const std::string& b) { return b.find("\r\n\r\n") != std::string::npos; });
        { std::lock_guard<std::mutex> lk(s.mu); s.seen = req; }
        writeAll(c, "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                    "Sec-WebSocket-Accept: x\r\n\r\n");
        writeAll(c, wsFrame("hi"));
        const std::string back = wsRead(c);
        writeAll(c, wsFrame("echo:" + back));
        // close frame, code 1000, "done"
        std::string close;
        close += static_cast<char>(0x88);
        close += static_cast<char>(6);
        close += static_cast<char>(0x03);
        close += static_cast<char>(0xe8);
        close += "done";
        writeAll(c, close);
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    });
    auto o = owner("user:host", { srv.port });
    std::mutex mu;
    std::vector<std::string> msgs;
    int code = -1;
    std::string why;
    std::atomic<bool> opened{false}, closed{false};
    std::shared_ptr<Stream> st;
    StreamEvents ev;
    ev.onOpen  = [&] { opened.store(true); };
    ev.onData  = [&](std::string d) {
        std::lock_guard<std::mutex> lk(mu);
        msgs.push_back(d);
        if (d == "hi" && st) st->send("there");
    };
    ev.onClose = [&](int c, std::string w) { std::lock_guard<std::mutex> lk(mu); code = c; why = w; closed.store(true); };
    std::string err;
    {
        std::lock_guard<std::mutex> lk(mu);
        st = wsConnect(o, "ws://127.0.0.1:" + std::to_string(srv.port) + "/obs", 2000, ev, err);
    }
    EXPECT(st != nullptr);
    if (!st) return;
    EXPECT(waitFor([&] { return closed.load(); }));
    {
        std::lock_guard<std::mutex> lk(mu);
        EXPECT(opened.load());
        EXPECT(msgs.size() == 2 && msgs[0] == "hi" && msgs[1] == "echo:there");
        EXPECT(code == 1000 && contains(why, "done"));
    }
    { std::lock_guard<std::mutex> lk(srv.mu); EXPECT(contains(srv.seen, "GET /obs HTTP/1.1") && contains(srv.seen, "Upgrade: websocket")); }
    EXPECT(wsConnect(o, "wss://127.0.0.1/", 2000, ev, err) == nullptr && contains(err, "wss"));
    EXPECT(wsConnect(o, "http://127.0.0.1/", 2000, ev, err) == nullptr);
}

// HTTPS through the system's client, only when a server is there: tools or a
// developer start one on 127.0.0.1 (self-signed) and set ORC_EXT_HTTPS_PORT. "/"
// answers 200 "secure", "/moved" answers 302 to "/". The redirect must come back
// as the answer, and the address check after the connection must pass.
static void testHttpsOptional()
{
    const char* env = std::getenv("ORC_EXT_HTTPS_PORT");
    if (!env || !*env) { std::printf("ext net: https skipped (no ORC_EXT_HTTPS_PORT)\n"); return; }
    const int port = std::atoi(env);
    auto o = owner("user:host", { port });
    std::mutex mu;
    std::vector<HttpResult> got;
    auto done = [&](HttpResult r) { std::lock_guard<std::mutex> lk(mu); got.push_back(std::move(r)); };
    auto count = [&] { std::lock_guard<std::mutex> lk(mu); return got.size(); };
    std::string err;
    HttpCall call;
    call.url = "https://127.0.0.1:" + std::to_string(port) + "/";
    call.untrustedCert = true;
    EXPECT(httpRequest(o, call, done, err));
    EXPECT(waitFor([&] { return count() == 1; }, 15000));
    call.url = "https://127.0.0.1:" + std::to_string(port) + "/moved";
    EXPECT(httpRequest(o, call, done, err));
    EXPECT(waitFor([&] { return count() == 2; }, 15000));
    // without untrustedCert the self-signed certificate fails
    call.untrustedCert = false;
    call.url = "https://127.0.0.1:" + std::to_string(port) + "/";
    EXPECT(httpRequest(o, call, done, err));
    EXPECT(waitFor([&] { return count() == 3; }, 15000));
    std::lock_guard<std::mutex> lk(mu);
    EXPECT(got.size() == 3 && got[0].ok && got[0].status == 200 && got[0].body == "secure");
    if (got.size() == 3 && !got[0].ok) std::printf("  https error: %s\n", got[0].error.c_str());
    bool loc = false;
    if (got.size() == 3) for (const auto& h : got[1].headers) if (h.first == "location") loc = true;
    EXPECT(got.size() == 3 && got[1].ok && got[1].status == 302 && loc);
    EXPECT(got.size() == 3 && !got[2].ok);
    std::printf("ext net: https checked on port %d\n", port);
}

int main()
{
    testUrl();
    testRequest();
    testParseResponse();
    testHttp();
    testTcp();
    testUdp();
    testWs();
    testHttpsOptional();
    if (g_fail) { std::printf("%d failure(s)\n", g_fail); return 1; }
    std::printf("ext net: all passed\n");
    return 0;
}
