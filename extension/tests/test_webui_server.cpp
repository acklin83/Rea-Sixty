// src/webui/LocalPageServer: the server behind Rea-Sixty's web windows, end to end
// over real loopback sockets. ⛔ Only a port the system hands out; nothing here
// knows a fixed one.

// ⛔ First: winsock2.h before anything that brings windows.h in.
#include "OrcSock.h"

#include "webui/LocalPageServer.h"

#include "WebSocket.h"

#include <chrono>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>

static int g_fail = 0;
#define EXPECT(cond) do { if (!(cond)) { \
    std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); ++g_fail; } } while (0)

using orc::sock::kNone;
using orc::sock::sock_t;
using uf8::webui::Asset;
using uf8::webui::LocalPageServer;

namespace {

sock_t connectTo(int port)
{
    const sock_t fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (fd == kNone) return kNone;
    sockaddr_in to{};
    to.sin_family      = AF_INET;
    to.sin_port        = htons(static_cast<unsigned short>(port));
    to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (::connect(fd, reinterpret_cast<sockaddr*>(&to), sizeof(to)) != 0) {
        orc::sock::closeSock(fd);
        return kNone;
    }
    orc::sock::setNonBlocking(fd);
    return fd;
}

void sendAll(sock_t fd, const std::string& bytes)
{
    std::size_t at = 0;
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (at < bytes.size() && std::chrono::steady_clock::now() < until) {
        const long n = orc::sock::sendSome(fd, bytes.data() + at, bytes.size() - at);
        if (n > 0) at += static_cast<std::size_t>(n);
        else std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
}

// Reads until `done` says the buffer is enough, the peer closes or 3 s pass.
template <class Done>
std::string readUntil(sock_t fd, Done done)
{
    std::string got;
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (std::chrono::steady_clock::now() < until) {
        char buf[8192];
        const long n = orc::sock::recvSome(fd, buf, sizeof(buf));
        if (n > 0) { got.append(buf, static_cast<std::size_t>(n)); if (done(got)) break; continue; }
        if (n == 0) break;
        if (!orc::sock::wouldBlock()) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return got;
}

// One whole HTTP answer: the server closes after it.
std::string httpGet(int port, const std::string& path, const std::string& host, const std::string& origin = {})
{
    const sock_t fd = connectTo(port);
    if (fd == kNone) return {};
    std::string req = "GET " + path + " HTTP/1.1\r\nHost: " + host + "\r\n";
    if (!origin.empty()) req += "Origin: " + origin + "\r\n";
    req += "\r\n";
    sendAll(fd, req);
    const std::string got = readUntil(fd, [](const std::string&) { return false; });
    orc::sock::closeSock(fd);
    return got;
}

// A client frame: masked, as every browser sends it.
std::string clientText(const std::string& payload)
{
    const unsigned char mask[4] = { 0x12, 0x34, 0x56, 0x78 };
    std::string f;
    f.push_back(static_cast<char>(0x81));
    f.push_back(static_cast<char>(0x80 | payload.size()));   // the test's messages are short
    for (const unsigned char m : mask) f.push_back(static_cast<char>(m));
    for (std::size_t i = 0; i < payload.size(); ++i)
        f.push_back(static_cast<char>(static_cast<unsigned char>(payload[i]) ^ mask[i & 3]));
    return f;
}

// The payload of the first unmasked text frame in `buf`, taken off its front. "" = none whole yet.
bool takeServerText(std::string& buf, std::string& out)
{
    if (buf.size() < 2) return false;
    std::size_t n = static_cast<unsigned char>(buf[1]) & 0x7F, head = 2;
    if (n == 126) {
        if (buf.size() < 4) return false;
        n = (static_cast<unsigned char>(buf[2]) << 8) | static_cast<unsigned char>(buf[3]);
        head = 4;
    }
    if (buf.size() < head + n) return false;
    out = buf.substr(head, n);
    buf.erase(0, head + n);
    return true;
}

template <class Cond>
bool waitFor(Cond cond)
{
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (std::chrono::steady_clock::now() < until) {
        if (cond()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return cond();
}

} // namespace

int main()
{
    using uf8::webui::localRequestAllowed;
    // The rule, as ORC's settings server has it.
    EXPECT(localRequestAllowed("127.0.0.1", "", "", "127.0.0.1:5000", "", 5000));
    EXPECT(localRequestAllowed("127.0.0.1", "", "", "127.0.0.1:5000", "http://127.0.0.1:5000", 5000));
    EXPECT(!localRequestAllowed("192.168.1.5", "", "", "127.0.0.1:5000", "", 5000));            // from the network
    EXPECT(!localRequestAllowed("127.0.0.1", "8.8.8.8", "", "127.0.0.1:5000", "", 5000));       // through a proxy
    EXPECT(!localRequestAllowed("127.0.0.1", "", "8.8.8.8", "127.0.0.1:5000", "", 5000));
    EXPECT(!localRequestAllowed("127.0.0.1", "", "", "localhost:5000", "", 5000));              // another name
    EXPECT(!localRequestAllowed("127.0.0.1", "", "", "127.0.0.1:5001", "", 5000));              // another port
    EXPECT(!localRequestAllowed("127.0.0.1", "", "", "127.0.0.1:5000", "http://evil.example", 5000));   // a page elsewhere

    static const unsigned char kPage[] = "<!doctype html><title>t</title>";
    static const unsigned char kFont[] = { 0x77, 0x4F, 0x46, 0x32, 0x00, 0x01, 0xFF };
    LocalPageServer srv;
    std::string logged;
    const std::string url = srv.start(
        [](const std::string& name, Asset& a) {
            if (name.empty())        { a = { "text/html; charset=utf-8", kPage, sizeof(kPage) - 1 }; return true; }
            if (name == "font.woff2") { a = { "font/woff2", kFont, sizeof(kFont) }; return true; }
            return false;
        },
        [&logged](const std::string& line) { logged += line + "\n"; });
    EXPECT(!url.empty());
    const int port = srv.port();
    EXPECT(port > 0 && srv.running());
    const std::string me = "127.0.0.1:" + std::to_string(port);
    EXPECT(url.rfind("http://" + me + "/s/", 0) == 0 && url.back() == '/');
    const std::string base = url.substr(("http://" + me).size());   // "/s/<token>/"
    EXPECT(base.size() == 4 + 32);

    // The page, a file with a zero byte in it, and what is not there.
    {
        const std::string r = httpGet(port, base, me);
        EXPECT(r.rfind("HTTP/1.1 200", 0) == 0);
        EXPECT(r.find("text/html") != std::string::npos);
        EXPECT(r.size() >= sizeof(kPage) - 1 && r.substr(r.size() - (sizeof(kPage) - 1)) == std::string(reinterpret_cast<const char*>(kPage)));
        const std::string f = httpGet(port, base + "font.woff2", me);
        EXPECT(f.rfind("HTTP/1.1 200", 0) == 0);
        EXPECT(f.size() >= sizeof(kFont) && std::memcmp(f.data() + f.size() - sizeof(kFont), kFont, sizeof(kFont)) == 0);
        EXPECT(httpGet(port, base + "nothing", me).rfind("HTTP/1.1 404", 0) == 0);
        EXPECT(httpGet(port, base + "../secret", me).rfind("HTTP/1.1 404", 0) == 0);
    }
    // Without the token there is nothing, whatever is asked for.
    EXPECT(httpGet(port, "/", me).rfind("HTTP/1.1 404", 0) == 0);
    EXPECT(httpGet(port, "/s/00000000000000000000000000000000/", me).rfind("HTTP/1.1 404", 0) == 0);
    // Another name for this computer, and a page from elsewhere, are refused.
    EXPECT(httpGet(port, base, "localhost:" + std::to_string(port)).rfind("HTTP/1.1 403", 0) == 0);
    EXPECT(httpGet(port, base, me, "http://evil.example").rfind("HTTP/1.1 403", 0) == 0);
    EXPECT(logged.find("refused") != std::string::npos);

    // The WebSocket: what was published before the page came arrives at once.
    srv.publish("{\"n\":1}");
    const sock_t ws = connectTo(port);
    EXPECT(ws != kNone);
    sendAll(ws, "GET " + base + "ws HTTP/1.1\r\nHost: " + me + "\r\nOrigin: http://" + me
                + "\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
                  "Sec-WebSocket-Version: 13\r\n\r\n");
    std::string in = readUntil(ws, [](const std::string& g) { return g.find("\r\n\r\n") != std::string::npos; });
    EXPECT(in.rfind("HTTP/1.1 101", 0) == 0);
    EXPECT(in.find("s3pPLMBiTxaQ9kYGzzhZRbK+xOo=") != std::string::npos);
    in.erase(0, in.find("\r\n\r\n") + 4);
    const auto nextText = [&]() {
        std::string text;
        if (takeServerText(in, text)) return text;
        in += readUntil(ws, [&](const std::string& g) { std::string all = in + g, t; return takeServerText(all, t); });
        takeServerText(in, text);
        return text;
    };
    EXPECT(nextText() == "{\"n\":1}");
    EXPECT(waitFor([&] { return srv.pageConnected(); }));

    // The same text again is not sent again; a new one is.
    srv.publish("{\"n\":1}");
    srv.publish("{\"n\":2}");
    EXPECT(nextText() == "{\"n\":2}");
    // An event goes out once, as it is.
    srv.send("{\"t\":\"show\"}");
    EXPECT(nextText() == "{\"t\":\"show\"}");

    // What the page says lands in the inbox, in order, and is handed out once.
    sendAll(ws, clientText("{\"t\":\"hello\"}") + clientText("{\"t\":\"page\",\"id\":\"about\"}"));
    std::vector<std::string> got;
    EXPECT(waitFor([&] { for (auto& m : srv.takeMessages()) got.push_back(m); return got.size() >= 2; }));
    EXPECT(got.size() == 2 && got[0] == "{\"t\":\"hello\"}" && got[1] == "{\"t\":\"page\",\"id\":\"about\"}");
    EXPECT(srv.takeMessages().empty());

    // Stopped: nothing listens any more.
    orc::sock::closeSock(ws);
    srv.stop();
    EXPECT(!srv.running() && srv.port() == 0);
    EXPECT(connectTo(port) == kNone);

    // Started again: a new token, and the old address is nothing.
    const std::string url2 = srv.start([](const std::string&, Asset&) { return false; }, nullptr);
    EXPECT(!url2.empty() && url2 != url);
    srv.stop();

    if (g_fail == 0) std::printf("webui_server: ok\n");
    return g_fail == 0 ? 0 : 1;
}
