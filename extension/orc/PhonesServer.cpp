// ⛔ First: winsock2.h before anything that brings windows.h in.
#include "OrcSock.h"

#include "PhonesServer.h"

#include "JsonTree.h"
#include "OrcConfig.h"
#include "OrcFiles.h"
#include "OrcHandover.h"
#include "OrcLog.h"
#include "Performers.h"
#include "Phones.h"
#include "WebSocket.h"

#include <chrono>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <map>
#include <system_error>
#include <vector>

#if defined(_WIN32)
#  include <iphlpapi.h>
#  pragma comment(lib, "iphlpapi.lib")
#else
#  include <fcntl.h>
#  include <ifaddrs.h>
#  include <net/if.h>
#  include <sys/stat.h>
#  include <unistd.h>
#endif

namespace orc::phones {

namespace rme = reasixty::rme;
using orc::sock::kNone;
using orc::sock::sock_t;

// ── the files ────────────────────────────────────────────────────────────────

std::string settingsPath() { return orc::supportDir() + "/moreme.json"; }
static std::string pinPath() { return orc::supportDir() + "/moreme.pin"; }
std::string performersPath() { return orc::supportDir() + "/moreme-performers.json"; }

namespace {

std::string jsonStr(const std::string& s)
{
    std::string o = "\"";
    for (const char ch : s) {
        const auto c = static_cast<unsigned char>(ch);
        if (c == '"') o += "\\\"";
        // ⛔ wdl_json_parser reads two backslashes as a quote (jsonparse.h).
        else if (c == '\\') o += "\\u005c";
        else if (c < 0x20) { char b[8]; snprintf(b, sizeof(b), "\\u%04x", c); o += b; }
        else o.push_back(ch);
    }
    return o + "\"";
}

std::string lowerExt(const std::string& path)
{
    const std::size_t dot = path.find_last_of('.');
    const std::size_t slash = path.find_last_of("/\\");
    if (dot == std::string::npos || (slash != std::string::npos && dot < slash)) return {};
    std::string e = path.substr(dot + 1);
    for (char& c : e) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return e;
}

const char* imageType(const std::string& ext)
{
    if (ext == "png") return "image/png";
    if (ext == "jpg" || ext == "jpeg") return "image/jpeg";
    if (ext == "svg") return "image/svg+xml";
    return nullptr;
}

bool validPort(int p) { return p > 0 && p <= 65535; }

} // namespace

bool loadSettings(Settings& out)
{
    return parseSettings(orc_handover::readFile(settingsPath()), out);
}

bool parseSettings(const std::string& json, Settings& out)
{
    if (json.empty()) return false;
    wdl_json_parser p;
    const wdl_json_element* root = p.parse(json.c_str(), static_cast<int>(json.size()));
    JsonTreeGuard rootGuard{p, root};
    if (!root || !root->is_object()) return false;
    Settings s;
    auto num = [&](const char* k, int& dst) {
        if (const char* v = root->get_string_by_name(k, true)) {
            const int n = std::atoi(v);
            if (validPort(n)) dst = n;
        }
    };
    if (const char* v = root->get_string_by_name("enabled", true)) s.enabled = std::strcmp(v, "true") == 0;
    num("webPort", s.webPort);
    num("sendPort", s.sendPort);
    num("recvPort", s.recvPort);
    if (const char* v = root->get_string_by_name("studio")) s.studio = v;
    if (const char* v = root->get_string_by_name("logo")) {
        // A file name in ORC's folder and nothing else: no path from a file
        // that somebody else might have written.
        // ⛔ Under Windows a backslash and a drive are paths too.
        const std::string l = v;
        if (l.find_first_of("/\\:") == std::string::npos && l != "." && l != "..") s.logo = l;
    }
    out = s;
    return true;
}

bool saveSettings(const Settings& s)
{
    return orc_handover::writeFile(settingsPath(), settingsJson(s));
}

std::string settingsJson(const Settings& s)
{
    return std::string("{\n  \"version\": 1,\n")
        + "  \"enabled\": " + (s.enabled ? "true" : "false") + ",\n"
        + "  \"webPort\": " + std::to_string(s.webPort) + ",\n"
        + "  \"sendPort\": " + std::to_string(s.sendPort) + ",\n"
        + "  \"recvPort\": " + std::to_string(s.recvPort) + ",\n"
        + "  \"studio\": " + jsonStr(s.studio) + ",\n"
        + "  \"logo\": " + jsonStr(s.logo) + "\n}\n";
}

std::string loadPin()
{
    std::string p = orc_handover::readFile(pinPath());
    while (!p.empty() && (p.back() == '\n' || p.back() == '\r' || p.back() == ' ')) p.pop_back();
    return p;
}

bool savePin(const std::string& pin)
{
    const std::string path = pinPath();
#if defined(_WIN32)
    // ORC's folder is this user's alone (orc_files::makeOwnerOnlyDir).
    return orc_handover::writeFile(path, pin + "\n");
#else
    // Readable by the user only, before anything is in it.
    const int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0) return false;
    ::fchmod(fd, 0600);
    const std::string text = pin + "\n";
    const bool ok = ::write(fd, text.data(), text.size()) == static_cast<ssize_t>(text.size());
    ::close(fd);
    return ok;
#endif
}

std::string generatePin()
{
    char b[8];
    snprintf(b, sizeof(b), "%04u", orc::randomBelow(10000));
    return b;
}

std::string importLogo(const std::string& sourcePath, std::string& err)
{
    const std::string ext = lowerExt(sourcePath);
    if (!imageType(ext)) { err = "PNG, JPG or SVG"; return {}; }
    std::error_code ec;
    if (!std::filesystem::is_regular_file(sourcePath, ec)) { err = "Cannot read the file"; return {}; }
    const auto bytes = std::filesystem::file_size(sourcePath, ec);
    if (ec) { err = "Cannot read the file"; return {}; }
    if (bytes > 5 * 1024 * 1024) { err = "Larger than 5 MB"; return {}; }
    std::string data;
    if (FILE* f = std::fopen(sourcePath.c_str(), "rb")) {
        char buf[16384];
        std::size_t n;
        while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) data.append(buf, n);
        std::fclose(f);
    }
    if (data.empty()) { err = "Cannot read the file"; return {}; }
    const std::string name = "moreme-logo." + (ext == "jpeg" ? std::string("jpg") : ext);
    for (const char* old : { "moreme-logo.png", "moreme-logo.jpg", "moreme-logo.svg" })
        if (name != old) orc_files::removeFile(orc::supportDir() + "/" + old);
    if (!orc_handover::writeFile(orc::supportDir() + "/" + name, data)) {
        err = "Cannot write to " + orc::supportDir();
        return {};
    }
    err.clear();
    return name;
}

std::string logoData(std::string& type)
{
    const std::string logo = server().settings().logo;
    if (logo.empty()) return {};
    const char* t = imageType(lowerExt(logo));
    if (!t) return {};
    type = t;
    return orc_handover::readFile(orc::supportDir() + "/" + logo);
}

// ── what the page is made of ─────────────────────────────────────────────────

namespace {

// Where the build puts the page and the mark.
std::string resourceDir() { return orc::resourcesDir() + "/moreme"; }

std::string htmlAttr(const std::string& s)
{
    std::string o;
    for (const char c : s) {
        switch (c) {
            case '&': o += "&amp;"; break;
            case '<': o += "&lt;"; break;
            case '>': o += "&gt;"; break;
            case '"': o += "&quot;"; break;
            case '\'': o += "&#39;"; break;
            default: o.push_back(c);
        }
    }
    return o;
}

void replaceOnce(std::string& s, const std::string& what, const std::string& with)
{
    const std::size_t at = s.find(what);
    if (at != std::string::npos) s.replace(at, what.size(), with);
}

std::string serve(const ws::Request& r, const Settings& s, const std::string& res, const std::string& peer)
{
    if (r.method != "GET" && r.method != "HEAD")
        return ws::response(405, "text/plain; charset=utf-8", "method not allowed");
    // ⇨ A PERFORMER'S LINK: the same page, told whose it is.
    std::string performer;
    if (r.path.rfind("/p/", 0) == 0) {
        performer = r.path.substr(3);
        if (!validToken(performer)) return ws::response(404, "text/plain; charset=utf-8", "not found");
    }
    if (r.path == "/" || r.path == "/index.html" || r.path == "/moreme.html" || !performer.empty()) {
        std::string page = orc_handover::readFile(res + "/moreme.html");
        if (page.empty()) return ws::response(404, "text/plain; charset=utf-8", "not found");
        // The studio's name and ORC's version go into two meta tags the page
        // reads at start.
        replaceOnce(page, "<meta name=\"moreme-studio\" content=\"\">",
                    "<meta name=\"moreme-studio\" content=\"" + htmlAttr(s.studio) + "\">");
        replaceOnce(page, "<meta name=\"moreme-version\" content=\"\">",
                    "<meta name=\"moreme-version\" content=\"" + htmlAttr(orc::version()) + "\">");
        replaceOnce(page, "<meta name=\"moreme-performer\" content=\"\">",
                    "<meta name=\"moreme-performer\" content=\"" + performer + "\">");
        return ws::response(200, "text/html; charset=utf-8", page);
    }
    if (r.path == "/desk") {
        if (!deskAllowed(peer, r.header("x-real-ip"), r.header("x-forwarded-for"), r.header("host"), {}))
            return ws::response(403, "text/plain; charset=utf-8", "This page answers on this computer only");
        const std::string page = orc_handover::readFile(res + "/desk.html");
        if (page.empty()) return ws::response(404, "text/plain; charset=utf-8", "not found");
        return ws::response(200, "text/html; charset=utf-8", page);
    }
    // Studio Control's font, the settings page's files.
    if (r.path.rfind("/fonts/inter-", 0) == 0 && r.path.find("..") == std::string::npos
        && r.path.size() > 6 && r.path.compare(r.path.size() - 6, 6, ".woff2") == 0) {
        const std::string data = orc_handover::readFile(res + "/../settings" + r.path);
        if (!data.empty()) return ws::response(200, "font/woff2", data);
    }
    if (r.path == "/logo") {
        if (!s.logo.empty()) {
            const std::string data = orc_handover::readFile(orc::supportDir() + "/" + s.logo);
            if (const char* t = imageType(lowerExt(s.logo)); t && !data.empty())
                return ws::response(200, t, data);
        }
        const std::string mark = orc_handover::readFile(res + "/moreme-logo.svg");
        if (!mark.empty()) return ws::response(200, "image/svg+xml", mark);
    }
    return ws::response(404, "text/plain; charset=utf-8", "not found");
}

std::string peerAddress(const sockaddr_in& a)
{
    char b[INET_ADDRSTRLEN] = {};
    ::inet_ntop(AF_INET, &a.sin_addr, b, sizeof(b));
    return b;
}

constexpr std::size_t kMaxConns   = 48;          // phones, plus their reconnects
constexpr std::size_t kMaxHead    = 16 * 1024;
constexpr std::size_t kMaxPending = 1024 * 1024; // a peer that stopped reading

struct Conn {
    sock_t         fd = kNone;
    std::string    peer;
    std::string    in, out;
    bool           ws      = false;
    bool           closing = false;   // close once `out` is sent
    bool           dead    = false;
    int            mixId   = 0;
    bool           desk    = false;   // Studio Control, not a phone
    std::string    deskSent;          // the state it was last sent
    ws::Reader     reader;
    std::chrono::steady_clock::time_point lastRx;
};

} // namespace

// ── the server ───────────────────────────────────────────────────────────────

Server& server()
{
    static Server s;
    return s;
}

Server::~Server()
{
    stop();
    if (keep_.exchange(false) && keeper_.joinable()) keeper_.join();
    link_.stop();
}

// ⇨ THE ONE WRITER OF THE LINK'S CONFIG: the surfaces' host (General page), the
// page's ports. Followed once a second, so a host changed there moves it too.
void Server::keeperLoop_()
{
    std::string host;
    int send = -1, recv = -1;
    while (keep_.load()) {
        Settings w;
        {
            std::lock_guard<std::mutex> lk(mx_);
            w = want_;
        }
        const std::string h = rme::manager().config().host;
        if (h != host || w.sendPort != send || w.recvPort != recv) {
            host = h;
            send = w.sendPort;
            recv = w.recvPort;
            rme::Config c;
            c.enabled  = true;
            c.host     = host.empty() ? std::string("127.0.0.1") : host;
            c.sendPort = send;
            c.recvPort = recv;
            link_.setConfig(c);
            link_.takeConfigDirty();   // nothing to write: this remote has no rme.json
        }
        for (int i = 0; i < 10 && keep_.load(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
}

void Server::apply(const Settings& s, const std::string& pin)
{
    {
        std::lock_guard<std::mutex> lk(mx_);
        want_ = s;
        pin_  = pin;
        ++gen_;
    }
    // The second remote, once and for good: rounds every 3 s (stoerme's), host
    // and ports from the keeper.
    if (!keep_.exchange(true)) {
        link_.setRounds(3000);
        link_.start();
        keeper_ = std::thread([this] { keeperLoop_(); });
    }
    if (!s.enabled) { stop(); return; }
    if (!run_.exchange(true)) worker_ = std::thread([this] { loop(); });
}

void Server::stop()
{
    if (!run_.exchange(false)) return;
    if (worker_.joinable()) worker_.join();
    // The link stays: it serves the surfaces' rounds too (keeperLoop_).
    std::lock_guard<std::mutex> lk(mx_);
    status_ = Status{};
}

Settings Server::settings() const
{
    std::lock_guard<std::mutex> lk(mx_);
    return want_;
}

std::string Server::pin() const
{
    std::lock_guard<std::mutex> lk(mx_);
    return pin_;
}

Status Server::status() const
{
    std::lock_guard<std::mutex> lk(mx_);
    Status st = status_;
    st.link = link_.link();
    return st;
}

void Server::loop()
{
    using clock = std::chrono::steady_clock;
    auto ms = [](clock::time_point t) {
        return std::chrono::duration_cast<std::chrono::milliseconds>(t.time_since_epoch()).count();
    };

    const std::string res = resourceDir();
    Mixer mixer;
    mixer.setVersion(orc::version());
    mixer.setLog([](const std::string& line) { orc::logLine("%s\n", line.c_str()); });

    sock_t        listenFd   = kNone;
    int           listenPort = 0;
    std::string   listenErr;
    auto          retryAt    = clock::now();
    std::uint32_t gen        = ~0u;
    Settings      cur;
    std::string   curPin;
    // ⇨ THE PERFORMERS. This thread is the only one that touches them or the file.
    Book          book;
    parseBook(orc_handover::readFile(performersPath()), book);
    mixer.setPerformers(book.performers);
    mixer.setGroups(book.groups);
    bool          firstPin   = true;
    auto          lastSync   = clock::now() - std::chrono::hours(1);
    unsigned      meterTick  = 0;
    auto          lastPing   = clock::now();
    std::map<sock_t, Conn> conns;       // by fd
    std::map<int, sock_t> fdOfMix;      // mixer id -> fd
    bool                tmSeen = false;
    std::size_t         shownIn = 0, shownPb = 0;   // for the log, when they change

    auto closeListen = [&] {
        if (listenFd != kNone) { orc::sock::closeSock(listenFd); listenFd = kNone; }
    };
    auto openListen = [&](int port) {
        closeListen();
        listenPort = port;
        orc::sock::startup();
        const sock_t fd = ::socket(AF_INET, SOCK_STREAM, 0);
        if (fd == kNone) { listenErr = "could not open a socket"; return; }
        orc::sock::allowQuickRebind(fd);
        sockaddr_in me{};
        me.sin_family      = AF_INET;
        me.sin_port        = htons(static_cast<std::uint16_t>(port));
        me.sin_addr.s_addr = htonl(INADDR_ANY);   // the phones are on the network
        if (::bind(fd, reinterpret_cast<sockaddr*>(&me), sizeof(me)) != 0 || ::listen(fd, 16) != 0) {
            orc::sock::closeSock(fd);
            char t[96];
            snprintf(t, sizeof(t), "port %d is in use by another program", port);
            listenErr = t;
            return;
        }
        orc::sock::setNonBlocking(fd);
        listenFd = fd;
        listenErr.clear();
        orc::logLine("MoreMe: page on port %d\n", port);
    };
    auto queue = [&](Conn& c, const std::string& bytes) {
        c.out += bytes;
        if (c.out.size() > kMaxPending) c.dead = true;
    };
    auto flush = [&](Conn& c) {
        while (!c.out.empty()) {
            const long n = orc::sock::sendSome(c.fd, c.out.data(), c.out.size());
            if (n > 0) { c.out.erase(0, static_cast<std::size_t>(n)); continue; }
            if (n < 0 && orc::sock::wouldBlock()) return;
            c.dead = true;   // the peer is gone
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
        if (!ws::parseRequest(head, r)) {
            queue(c, ws::response(400, "text/plain; charset=utf-8", "bad request"));
            c.closing = true;
            return;
        }
        if (r.path == "/deskws" && ws::isUpgrade(r)) {
            // ⛔ This Mac only, and never through the reverse proxy.
            if (!deskAllowed(c.peer, r.header("x-real-ip"), r.header("x-forwarded-for"),
                             r.header("host"), r.header("origin"))) {
                orc::logLine("MoreMe: its setup page refused for %s\n", c.peer.c_str());
                queue(c, ws::response(403, "text/plain; charset=utf-8", "this computer only"));
                c.closing = true;
                return;
            }
            queue(c, ws::upgradeResponse(r));
            c.ws   = true;
            c.desk = true;
            return;
        }
        if (r.path == "/ws" && ws::isUpgrade(r)) {
            queue(c, ws::upgradeResponse(r));
            c.ws    = true;
            c.mixId = mixer.open(clientKey(c.peer, r.header("x-real-ip"),
                                           r.header("x-forwarded-for")));
            fdOfMix[c.mixId] = c.fd;
            return;
        }
        std::string resp = serve(r, cur, res, c.peer);
        if (r.method == "HEAD") resp = resp.substr(0, resp.find("\r\n\r\n") + 4);
        queue(c, resp);
        c.closing = true;
    };
    auto deskText = [&](const std::string& text) {
        // A link is eight of these: hard to guess, short enough to read out.
        const auto token = [] {
            static const char k[] = "abcdefghijklmnopqrstuvwxyz0123456789";
            std::string o;
            for (int i = 0; i < 8; ++i) o.push_back(k[orc::randomBelow(sizeof(k) - 1)]);
            return o;
        };
        if (applyDesk(book, text, token)) {
            if (!orc_handover::writeFile(performersPath(), bookJson(book)))
                orc::logLine("MoreMe: cannot write %s\n", performersPath().c_str());
            mixer.setPerformers(book.performers);
            mixer.setGroups(book.groups);
        }
    };
    auto onFrames = [&](Conn& c, long long nowMs) {
        for (;;) {
            ws::Frame f;
            const ws::Take t = ws::takeFrame(c.in, f);
            if (t == ws::Take::Need) return;
            if (t == ws::Take::Bad) { c.dead = true; return; }
            std::string text;
            switch (c.reader.feed(f, text)) {
                case ws::Reader::Got::Nothing: break;
                case ws::Reader::Got::Message:
                    // ⇨ The desk has already shown its edit. Refused or cut back
                    // (an output someone has), it gets the book again regardless.
                    if (c.desk) { deskText(text); c.deskSent.clear(); }
                    else        mixer.message(c.mixId, text, nowMs);
                    break;
                case ws::Reader::Got::Ping:    queue(c, ws::encodeFrame(ws::kPong, text)); break;
                case ws::Reader::Got::Close:
                    queue(c, ws::encodeFrame(ws::kClose, {}));
                    c.closing = true;
                    return;
                case ws::Reader::Got::Bad: c.dead = true; return;
            }
        }
    };

    while (run_.load()) {
        const auto now = clock::now();

        // Settings and PIN, when the page changed them.
        {
            std::lock_guard<std::mutex> lk(mx_);
            if (gen_ != gen) {
                gen = gen_;
                const bool web   = cur.webPort != want_.webPort || listenFd == kNone;
                const bool pin   = curPin != pin_;
                cur = want_;
                if (pin) {
                    curPin = pin_;
                    // The first one is the PIN the mixer starts with; a change
                    // sends everybody inside back to the PIN page.
                    mixer.setPin(curPin);
                    if (!firstPin) orc::logLine("MoreMe: new PIN, phones asked again\n");
                    firstPin = false;
                }
                if (web) retryAt = now;
                if (web && listenFd != kNone && listenPort != cur.webPort) closeListen();
            }
        }
        // The link's host and ports: keeperLoop_, the one writer.
        // ⛔ No PIN, no page (Frank 29.10.2026: a PIN as soon as it is on).
        // The settings page never leaves it empty; this is the second lock.
        if (curPin.empty()) {
            if (listenFd != kNone) closeListen();
            listenErr = "no PIN set";
        } else if (listenFd == kNone && now >= retryAt) {
            openListen(cur.webPort);
            if (listenFd == kNone) retryAt = now + std::chrono::seconds(3);
        }

        std::vector<pollfd> fds;
        fds.reserve(conns.size() + 1);
        if (listenFd != kNone) fds.push_back({ listenFd, POLLIN, 0 });
        for (auto& [fd, c] : conns)
            fds.push_back({ fd, static_cast<short>(POLLIN | (c.out.empty() ? 0 : POLLOUT)), 0 });
        const int ready = fds.empty() ? (std::this_thread::sleep_for(std::chrono::milliseconds(50)), 0)
                                      : orc::sock::pollAll(fds, 50);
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
                        orc::sock::setNonBlocking(fd);
                        orc::sock::noSigPipe(fd);
                        Conn c;
                        c.fd     = fd;
                        c.peer   = peerAddress(peer);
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
                        // ⛔ 0 AND a real error both end the connection: once, the
                        // impersonator cleaned up only on 0 and leaked a socket per
                        // reset until the process died (memory sslcore-fd-setsize).
                        if (n == 0 || !orc::sock::wouldBlock())
                            c.dead = true;
                        break;
                    }
                    if (!c.ws) onRequest(c);
                    if (c.ws && !c.dead && !c.closing) onFrames(c, ms(t));
                } else if (p.revents & (POLLHUP | POLLERR | POLLNVAL)) {
                    c.dead = true;
                }
                if ((p.revents & POLLOUT) && !c.dead) flush(c);
            }
        }

        // TotalMix to the phones, 20 times a second at most.
        if (t - lastSync >= std::chrono::milliseconds(50)) {
            lastSync = t;
            const rme::State st = link_.snapshot();
            tmSeen = st.ingested > 0;
            const rme::Manager::Visible vis = link_.visible();
            if (vis.round != 0 && (vis.in.size() != shownIn || vis.pb.size() != shownPb)) {
                shownIn = vis.in.size();
                shownPb = vis.pb.size();
                orc::logLine("MoreMe: TotalMix shows %zu inputs, %zu playbacks\n", shownIn, shownPb);
            }
            mixer.sync(st, vis, tmSeen);
            // The meters ten times a second: TotalMix sends ~24 a second, and
            // the phone draws the fall in between.
            if (++meterTick % 2 == 0) mixer.meters();
            // Studio Control: its state, whenever any of it changed.
            std::string desk;
            for (auto& [fd, c] : conns) {
                if (!c.desk || c.dead) continue;
                if (desk.empty()) {
                    std::string book1 = bookJson(book);
                    desk = "{\"t\":\"state\",\"book\":" + book1
                         + ",\"channels\":" + mixer.channelsJson()
                         + ",\"outputs\":" + outputsJson(st)
                         + ",\"base\":\"" + pageAddress(cur.webPort) + "\""
                         + ",\"phonePin\":\"" + curPin + "\""
                         + ",\"tmSeen\":" + (tmSeen ? "true" : "false") + "}";
                }
                if (c.deskSent == desk) continue;
                c.deskSent = desk;
                queue(c, ws::encodeFrame(ws::kText, desk));
            }
        }
        for (auto& [id, json] : mixer.takeOut()) {
            const auto f = fdOfMix.find(id);
            if (f == fdOfMix.end()) continue;
            const auto c = conns.find(f->second);
            if (c != conns.end() && !c->second.dead) queue(c->second, ws::encodeFrame(ws::kText, json));
        }
        for (const Osc& o : mixer.takeOsc()) link_.send(o.address, o.value);
        if (mixer.takeRefresh()) link_.refresh();

        // ⇨ A PHONE THAT WENT TO SLEEP never says goodbye, and its headphone
        // would stay taken for whoever picks the phone up again. A ping every
        // 15 s (browsers answer on their own); nothing back in 45 s ends it.
        if (t - lastPing >= std::chrono::seconds(15)) {
            lastPing = t;
            for (auto& [fd, c] : conns) {
                if (!c.ws || c.dead) continue;
                if (t - c.lastRx > std::chrono::seconds(45)) { c.dead = true; continue; }
                queue(c, ws::encodeFrame(ws::kPing, {}));
            }
        }
        // HTTP that never finishes its request.
        for (auto& [fd, c] : conns)
            if (!c.ws && t - c.lastRx > std::chrono::seconds(10)) c.dead = true;

        for (auto& [fd, c] : conns)
            if (!c.dead && !c.out.empty()) flush(c);
        for (auto it = conns.begin(); it != conns.end();) {
            if (!it->second.dead) { ++it; continue; }
            if (it->second.mixId) {
                mixer.close(it->second.mixId);
                fdOfMix.erase(it->second.mixId);
            }
            orc::sock::closeSock(it->first);
            it = conns.erase(it);
        }

        {
            std::lock_guard<std::mutex> lk(mx_);
            status_.enabled   = true;
            status_.listening = listenFd != kNone;
            status_.port      = cur.webPort;
            status_.error     = listenErr;
            status_.tmSeen    = tmSeen;
            status_.phones    = mixer.clients();
            status_.held      = mixer.held();
        }
    }

    for (auto& [fd, c] : conns) orc::sock::closeSock(fd);
    closeListen();
}

// ── for the menu ─────────────────────────────────────────────────────────────

std::string summary(const Status& st)
{
    if (!st.enabled) return "off";
    if (!st.error.empty()) return st.error;
    if (st.link == rme::LinkState::PortBusy) return "TotalMix port in use by another program";
    if (!st.tmSeen) return "TotalMix does not answer";
    if (st.phones == 0) return "no phones connected";
    if (st.phones == 1) return "1 phone connected";
    return std::to_string(st.phones) + " phones connected";
}

std::string pageAddress(int port)
{
    std::string best, any;
#if defined(_WIN32)
    // The wired and the wireless port first, one with a way out before one
    // without: the phones are on that network, not on a VPN tunnel or on the
    // virtual switch of a VM, which also calls itself Ethernet.
    std::string wired;
    ULONG size = 15 * 1024;
    std::vector<unsigned char> mem(size);
    const ULONG flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER
                      | GAA_FLAG_INCLUDE_GATEWAYS;
    auto* first = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(mem.data());
    ULONG rc = ::GetAdaptersAddresses(AF_INET, flags, nullptr, first, &size);
    if (rc == ERROR_BUFFER_OVERFLOW) {
        mem.resize(size);
        first = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(mem.data());
        rc = ::GetAdaptersAddresses(AF_INET, flags, nullptr, first, &size);
    }
    if (rc != NO_ERROR) return {};
    for (const IP_ADAPTER_ADDRESSES* i = first; i; i = i->Next) {
        if (i->OperStatus != IfOperStatusUp || i->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
        for (const IP_ADAPTER_UNICAST_ADDRESS* u = i->FirstUnicastAddress; u; u = u->Next) {
            if (!u->Address.lpSockaddr || u->Address.lpSockaddr->sa_family != AF_INET) continue;
            const std::string ip = peerAddress(*reinterpret_cast<const sockaddr_in*>(u->Address.lpSockaddr));
            if (ip.rfind("169.254.", 0) == 0) continue;   // no DHCP answer: unreachable
            const bool lan = i->IfType == IF_TYPE_ETHERNET_CSMACD || i->IfType == IF_TYPE_IEEE80211;
            if (lan && i->FirstGatewayAddress) { if (best.empty()) best = ip; }
            else if (lan) { if (wired.empty()) wired = ip; }
            else if (any.empty()) any = ip;
        }
    }
    if (best.empty()) best = wired;
#else
    ifaddrs* list = nullptr;
    if (::getifaddrs(&list) != 0) return {};
    for (ifaddrs* i = list; i; i = i->ifa_next) {
        if (!i->ifa_addr || i->ifa_addr->sa_family != AF_INET) continue;
        if (!(i->ifa_flags & IFF_UP) || (i->ifa_flags & IFF_LOOPBACK)) continue;
        const auto* a = reinterpret_cast<const sockaddr_in*>(i->ifa_addr);
        const std::string ip = peerAddress(*a);
        if (ip.rfind("169.254.", 0) == 0) continue;   // no DHCP answer: unreachable
        // The wired and the wireless port first: the phones are on that
        // network, not on a VPN tunnel.
        if (std::strncmp(i->ifa_name, "en", 2) == 0) { if (best.empty()) best = ip; }
        else if (any.empty()) any = ip;
    }
    ::freeifaddrs(list);
#endif
    const std::string ip = best.empty() ? any : best;
    if (ip.empty()) return {};
    return "http://" + ip + (port == 80 ? std::string() : ":" + std::to_string(port));
}

} // namespace orc::phones
