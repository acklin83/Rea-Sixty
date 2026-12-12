#include "OrcSock.h"   // ⛔ first: winsock2 before anything that brings windows.h in

#include "ExtNet.h"

#include "HttpClient.h"
#include "WsClient.h"

#if !defined(_WIN32)
#  include <netdb.h>
#  include <netinet/tcp.h>
#endif

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <set>
#include <thread>

namespace orc::ext::net {
namespace {

using orc::sock::sock_t;
using orc::sock::kNone;
using Clock = std::chrono::steady_clock;

std::string lower(std::string s)
{
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return s;
}

bool isToken(const std::string& s)
{
    if (s.empty()) return false;
    for (char c : s) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')
                     || std::strchr("!#$%&'*+-.^_`|~", c) != nullptr;
        if (!ok || c == '\0') return false;
    }
    return true;
}

int clampTimeout(int ms)
{
    if (ms <= 0) return kDefaultTimeout;
    return std::min(ms, kMaxTimeout);
}

bool expired(Clock::time_point deadline) { return Clock::now() >= deadline; }

void refuse(const Owner& o, const std::string& why)
{
    if (o.log) o.log("refused: " + why);
}

// ── addresses and sockets ────────────────────────────────────────────────────

socklen_t toSockaddr(const IpAddr& a, int port, sockaddr_storage& ss)
{
    std::memset(&ss, 0, sizeof(ss));
    if (!a.v6) {
        sockaddr_in* in = reinterpret_cast<sockaddr_in*>(&ss);
        in->sin_family = AF_INET;
        in->sin_port = htons(static_cast<uint16_t>(port));
        std::memcpy(&in->sin_addr, a.b, 4);
        return sizeof(sockaddr_in);
    }
    sockaddr_in6* in6 = reinterpret_cast<sockaddr_in6*>(&ss);
    in6->sin6_family = AF_INET6;
    in6->sin6_port = htons(static_cast<uint16_t>(port));
    std::memcpy(&in6->sin6_addr, a.b, 16);
    return sizeof(sockaddr_in6);
}

bool fromSockaddr(const sockaddr_storage& ss, IpAddr& a, int& port)
{
    a = IpAddr{};
    if (ss.ss_family == AF_INET) {
        const sockaddr_in* in = reinterpret_cast<const sockaddr_in*>(&ss);
        std::memcpy(a.b, &in->sin_addr, 4);
        port = ntohs(in->sin_port);
        return true;
    }
    if (ss.ss_family == AF_INET6) {
        const sockaddr_in6* in6 = reinterpret_cast<const sockaddr_in6*>(&ss);
        a.v6 = true;
        std::memcpy(a.b, &in6->sin6_addr, 16);
        port = ntohs(in6->sin6_port);
        return true;
    }
    return false;
}

int lastSockError()
{
#if defined(_WIN32)
    return WSAGetLastError();
#else
    return errno;
#endif
}

bool connectInProgress()
{
    const int e = lastSockError();
#if defined(_WIN32)
    return e == WSAEWOULDBLOCK;
#else
    return e == EINPROGRESS;
#endif
}

// Connects to the first of `addrs` that answers, before `deadline`. The socket
// stays non-blocking.
sock_t connectTo(const Owner& o, const std::vector<IpAddr>& addrs, int port, Clock::time_point deadline,
                 std::string& err)
{
    orc::sock::startup();
    err = "no answer";
    for (const IpAddr& a : addrs) {
        sockaddr_storage ss;
        const socklen_t len = toSockaddr(a, port, ss);
        const sock_t s = ::socket(ss.ss_family, SOCK_STREAM, IPPROTO_TCP);
        if (s == kNone) { err = "no socket"; continue; }
        orc::sock::setNonBlocking(s);
        orc::sock::noSigPipe(s);
        const int rc = ::connect(s, reinterpret_cast<const sockaddr*>(&ss), len);
        if (rc != 0 && !connectInProgress()) {
            orc::sock::closeSock(s);
            err = "connection refused by " + ipText(a);
            continue;
        }
        bool up = rc == 0;
        while (!up && !expired(deadline) && !o.closed.load()) {
            std::vector<pollfd> fds{ pollfd{ s, POLLOUT, 0 } };
            const int n = orc::sock::pollAll(fds, kPollMs);
            if (n < 0 && !orc::sock::wouldBlock()) break;
            if (n <= 0) continue;
            int soErr = 0;
            socklen_t sl = sizeof(soErr);
            if (::getsockopt(s, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&soErr), &sl) == 0 && soErr == 0)
                up = true;
            break;
        }
        if (!up) {
            orc::sock::closeSock(s);
            err = expired(deadline) ? "no answer from " + ipText(a) + " in time" : "connection refused by " + ipText(a);
            if (o.closed.load() || expired(deadline)) return kNone;
            continue;
        }
        int one = 1;
        ::setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&one), sizeof(one));
        err.clear();
        return s;
    }
    return kNone;
}

// Sends everything before `deadline`.
bool sendAll(const Owner& o, sock_t s, const std::string& data, Clock::time_point deadline)
{
    std::size_t sent = 0;
    while (sent < data.size()) {
        if (o.closed.load() || expired(deadline)) return false;
        const long n = orc::sock::sendSome(s, data.data() + sent, data.size() - sent);
        if (n > 0) { sent += static_cast<std::size_t>(n); continue; }
        if (n < 0 && orc::sock::wouldBlock()) {
            std::vector<pollfd> fds{ pollfd{ s, POLLOUT, 0 } };
            orc::sock::pollAll(fds, kPollMs);
            continue;
        }
        return false;
    }
    return true;
}

// ── HTTP pieces ──────────────────────────────────────────────────────────────

bool findHeader(const Headers& h, const std::string& name, std::string& value)
{
    for (const auto& kv : h)
        if (kv.first == name) { value = kv.second; return true; }
    return false;
}

std::string trim(const std::string& s)
{
    std::size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t')) ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t')) --b;
    return s.substr(a, b - a);
}

// Decodes a chunked body from `p`. 1 complete, 0 more, -1 broken.
int dechunk(const std::string& raw, std::size_t p, std::string& body, std::string& err)
{
    body.clear();
    for (;;) {
        const std::size_t eol = raw.find("\r\n", p);
        if (eol == std::string::npos) return 0;
        std::string sizeText = raw.substr(p, eol - p);
        if (const std::size_t semi = sizeText.find(';'); semi != std::string::npos) sizeText.resize(semi);
        sizeText = trim(sizeText);
        if (sizeText.empty() || sizeText.size() > 8) { err = "broken chunked answer"; return -1; }
        std::size_t size = 0;
        for (char c : sizeText) {
            int v = -1;
            if (c >= '0' && c <= '9') v = c - '0';
            else if (c >= 'a' && c <= 'f') v = c - 'a' + 10;
            else if (c >= 'A' && c <= 'F') v = c - 'A' + 10;
            if (v < 0) { err = "broken chunked answer"; return -1; }
            size = size * 16 + static_cast<std::size_t>(v);
        }
        p = eol + 2;
        if (size == 0) {
            // trailers, then an empty line
            for (;;) {
                const std::size_t tEol = raw.find("\r\n", p);
                if (tEol == std::string::npos) return 0;
                if (tEol == p) return 1;
                p = tEol + 2;
            }
        }
        if (body.size() + size > kMaxBody) { err = "the answer is larger than 4 MB"; return -1; }
        if (raw.size() < p + size + 2) return 0;
        body.append(raw, p, size);
        if (raw.compare(p + size, 2, "\r\n") != 0) { err = "broken chunked answer"; return -1; }
        p += size + 2;
    }
}

std::vector<std::string> headerLines(const Headers& h)
{
    std::vector<std::string> out;
    for (const auto& kv : h) out.push_back(kv.first + ": " + kv.second);
    return out;
}

// ── the HTTP threads ─────────────────────────────────────────────────────────

void runPlainHttp(const std::shared_ptr<Owner>& o, const HttpCall& call, const Url& u, const std::string& request,
                  const std::function<void(HttpResult)>& done)
{
    HttpResult r;
    const Clock::time_point deadline = Clock::now() + std::chrono::milliseconds(clampTimeout(call.timeoutMs));
    std::vector<IpAddr> addrs;
    std::string err;
    if (!resolveChecked(*o, u.host, u.port, addrs, err)) { r.error = err; done(std::move(r)); return; }
    const sock_t s = connectTo(*o, addrs, u.port, deadline, err);
    if (s == kNone) { r.error = o->closed.load() ? "stopped" : err; done(std::move(r)); return; }
    if (!sendAll(*o, s, request, deadline)) {
        orc::sock::closeSock(s);
        r.error = expired(deadline) ? "timed out" : "the request could not be sent";
        done(std::move(r));
        return;
    }
    const bool head = lower(call.method) == "head";
    std::string raw;
    char buf[16384];
    for (;;) {
        if (o->closed.load()) { r = HttpResult{}; r.error = "stopped"; break; }
        if (expired(deadline)) { r = HttpResult{}; r.error = "timed out"; break; }
        std::vector<pollfd> fds{ pollfd{ s, POLLIN, 0 } };
        const int n = orc::sock::pollAll(fds, kPollMs);
        bool eof = false;
        if (n > 0) {
            const long got = orc::sock::recvSome(s, buf, sizeof(buf));
            if (got > 0) raw.append(buf, static_cast<std::size_t>(got));
            else if (got == 0 || !orc::sock::wouldBlock()) eof = true;
        }
        if (raw.size() > kMaxBody + 65536) { r = HttpResult{}; r.error = "the answer is larger than 4 MB"; break; }
        const int st = parseHttpResponse(raw, eof, r, head);
        if (st != 0) break;
        if (eof) { r = HttpResult{}; r.error = "the connection closed before the answer"; break; }
    }
    orc::sock::closeSock(s);
    done(std::move(r));
}

void runHttps(const std::shared_ptr<Owner>& o, const HttpCall& call, const Url& u,
              const std::function<void(HttpResult)>& done)
{
    HttpResult r;
    const int timeoutMs = clampTimeout(call.timeoutMs);
    std::vector<IpAddr> addrs;
    std::string err;
    // Before: our own lookup (the system will look again, see below).
    if (!resolveChecked(*o, u.host, u.port, addrs, err)) { r.error = err; done(std::move(r)); return; }
    reasixty::http::Options opt;
    opt.timeoutSeconds = (timeoutMs + 999) / 1000;
    opt.allowUntrustedCert = call.untrustedCert;
    opt.followRedirects = false;
    opt.wantRemote = true;
    const uint64_t id = reasixty::http::beginWith(call.method, call.url, headerLines(call.headers), call.body, opt);
    if (!id) { r.error = "the request could not be started"; done(std::move(r)); return; }
    const Clock::time_point deadline = Clock::now() + std::chrono::milliseconds(timeoutMs + 3000);
    reasixty::http::Response resp;
    for (;;) {
        if (reasixty::http::poll(id, resp)) break;
        if (o->closed.load()) { reasixty::http::cancel(id); r.error = "stopped"; done(std::move(r)); return; }
        if (expired(deadline)) { reasixty::http::cancel(id); r.error = "timed out"; done(std::move(r)); return; }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    if (resp.status == 0) { r.error = resp.error.empty() ? "request failed" : resp.error; done(std::move(r)); return; }
    // After: the address the system really connected to (decision E3).
    IpAddr remote;
    if (resp.remoteIp.empty() || !parseIp(resp.remoteIp, remote)) {
        r.error = "ORC could not confirm which address answered, so the answer is withheld";
        refuse(*o, r.error + " (" + u.host + ")");
        done(std::move(r));
        return;
    }
    const Verdict after = allowNet(o->perms, o->fieldFn(), u.host, u.port, { remote });
    if (!after.ok) {
        r.error = "the answer came from " + ipText(remote) + ", which is not allowed: " + after.why;
        refuse(*o, r.error);
        done(std::move(r));
        return;
    }
    if (resp.body.size() > kMaxBody) { r.error = "the answer is larger than 4 MB"; done(std::move(r)); return; }
    r.ok = true;
    r.status = resp.status;
    r.headers = resp.headers;
    r.body = std::move(resp.body);
    done(std::move(r));
}

} // namespace

// ── Owner, Slot ──────────────────────────────────────────────────────────────

void Owner::setFields(std::map<std::string, std::string> f)
{
    std::lock_guard<std::mutex> lk(mu_);
    fields_ = std::move(f);
}

std::string Owner::field(const std::string& name) const
{
    std::lock_guard<std::mutex> lk(mu_);
    const auto it = fields_.find(name);
    return it == fields_.end() ? std::string() : it->second;
}

FieldValue Owner::fieldFn() const
{
    return [this](const std::string& f) { return field(f); };
}

bool Slot::take()
{
    if (o_->closed.load()) return false;
    if (o_->open.fetch_add(1) >= kMaxOpen) {
        o_->open.fetch_sub(1);
        return false;
    }
    taken_ = true;
    return true;
}

// ── pieces ───────────────────────────────────────────────────────────────────

bool parseUrl(const std::string& url, Url& out, std::string& err)
{
    out = Url{};
    const std::size_t sep = url.find("://");
    if (sep == std::string::npos) { err = "not a URL: " + url; return false; }
    out.scheme = lower(url.substr(0, sep));
    int defPort = 0;
    if (out.scheme == "http" || out.scheme == "ws") defPort = 80;
    else if (out.scheme == "https") defPort = 443;
    else { err = "ORC speaks http, https and ws, not " + out.scheme; return false; }
    const std::size_t hostStart = sep + 3;
    std::size_t pathStart = url.find_first_of("/?#", hostStart);
    if (pathStart == std::string::npos) pathStart = url.size();
    const std::string authority = url.substr(hostStart, pathStart - hostStart);
    if (authority.find('@') != std::string::npos) { err = "a user name in the URL is not supported"; return false; }
    std::string hostPart = authority, portPart;
    if (!authority.empty() && authority[0] == '[') {
        const std::size_t close = authority.find(']');
        if (close == std::string::npos) { err = "broken address in " + url; return false; }
        hostPart = authority.substr(1, close - 1);
        const std::string rest = authority.substr(close + 1);
        if (!rest.empty()) {
            if (rest[0] != ':') { err = "broken address in " + url; return false; }
            portPart = rest.substr(1);
        }
    } else if (const std::size_t colon = authority.rfind(':'); colon != std::string::npos) {
        hostPart = authority.substr(0, colon);
        portPart = authority.substr(colon + 1);
    }
    if (hostPart.empty()) { err = "no host in " + url; return false; }
    for (char c : hostPart) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '-'
                     || c == ':' || c == '%' || c == '_';
        if (!ok) { err = "broken host in " + url; return false; }
    }
    out.host = hostPart;
    out.port = defPort;
    if (!portPart.empty()) {
        if (portPart.size() > 5) { err = "broken port in " + url; return false; }
        int p = 0;
        for (char c : portPart) {
            if (c < '0' || c > '9') { err = "broken port in " + url; return false; }
            p = p * 10 + (c - '0');
        }
        if (p < 1 || p > 65535) { err = "broken port in " + url; return false; }
        out.port = p;
    }
    std::string target = url.substr(pathStart);
    if (const std::size_t hash = target.find('#'); hash != std::string::npos) target.resize(hash);
    if (target.empty() || target[0] == '?') target = "/" + target;
    for (char c : target)
        if (static_cast<unsigned char>(c) <= ' ' || c == 0x7f) { err = "spaces or control characters in " + url; return false; }
    out.target = target;
    return true;
}

bool validHeader(const std::string& name, const std::string& value, std::string& err)
{
    if (!isToken(name)) { err = "\"" + name + "\" is not a header name"; return false; }
    const std::string n = lower(name);
    if (n == "host" || n == "content-length" || n == "connection" || n == "transfer-encoding") {
        err = "ORC sets the header " + name + " itself";
        return false;
    }
    for (char c : value)
        if (c == '\r' || c == '\n' || c == '\0') { err = "a line break in the header " + name; return false; }
    return true;
}

bool buildHttpRequest(const std::string& method, const Url& u, const Headers& headers,
                      const std::string& body, std::string& out, std::string& err)
{
    if (!isToken(method)) { err = "\"" + method + "\" is not an HTTP method"; return false; }
    std::string req = method + " " + u.target + " HTTP/1.1\r\n";
    std::string host = u.host.find(':') != std::string::npos ? "[" + u.host + "]" : u.host;
    const int defPort = u.scheme == "https" ? 443 : 80;
    if (u.port != defPort) host += ":" + std::to_string(u.port);
    req += "Host: " + host + "\r\n";
    bool agent = false;
    for (const auto& kv : headers) {
        if (!validHeader(kv.first, kv.second, err)) return false;
        if (lower(kv.first) == "user-agent") agent = true;
        req += kv.first + ": " + kv.second + "\r\n";
    }
    if (!agent) req += "User-Agent: ORC\r\n";
    const std::string m = lower(method);
    if (!body.empty() || m == "post" || m == "put" || m == "patch")
        req += "Content-Length: " + std::to_string(body.size()) + "\r\n";
    req += "Connection: close\r\n\r\n";
    req += body;
    out = std::move(req);
    return true;
}

int parseHttpResponse(const std::string& raw, bool eof, HttpResult& out, bool head)
{
    std::size_t start = 0;
    for (;;) {
        const std::size_t end = raw.find("\r\n\r\n", start);
        if (end == std::string::npos) {
            if (raw.size() - start > 65536) { out = HttpResult{}; out.error = "the answer's header is too long"; return -1; }
            if (eof) { out = HttpResult{}; out.error = "the connection closed before the answer"; return -1; }
            return 0;
        }
        HttpResult r;
        const std::string head0 = raw.substr(start, end - start);
        std::size_t lineEnd = head0.find("\r\n");
        const std::string statusLine = head0.substr(0, lineEnd);
        if (statusLine.compare(0, 5, "HTTP/") != 0) { out = HttpResult{}; out.error = "not an HTTP answer"; return -1; }
        const std::size_t sp = statusLine.find(' ');
        if (sp == std::string::npos || statusLine.size() < sp + 4) { out = HttpResult{}; out.error = "not an HTTP answer"; return -1; }
        r.status = std::strtol(statusLine.c_str() + sp + 1, nullptr, 10);
        if (r.status < 100 || r.status > 999) { out = HttpResult{}; out.error = "not an HTTP answer"; return -1; }
        while (lineEnd != std::string::npos) {
            const std::size_t next = head0.find("\r\n", lineEnd + 2);
            const std::string line = head0.substr(lineEnd + 2, next == std::string::npos ? std::string::npos : next - lineEnd - 2);
            lineEnd = next;
            const std::size_t colon = line.find(':');
            if (colon == std::string::npos || colon == 0) continue;
            r.headers.emplace_back(lower(trim(line.substr(0, colon))), trim(line.substr(colon + 1)));
        }
        const std::size_t bodyAt = end + 4;
        // 1xx before the real answer (100 Continue): skip it.
        if (r.status >= 100 && r.status < 200 && r.status != 101) { start = bodyAt; continue; }

        if (head || r.status == 204 || r.status == 304 || r.status == 101) {
            r.ok = true;
            out = std::move(r);
            return 1;
        }
        std::string te, cl;
        if (findHeader(r.headers, "transfer-encoding", te) && lower(te).find("chunked") != std::string::npos) {
            std::string err;
            const int st = dechunk(raw, bodyAt, r.body, err);
            if (st < 0) { out = HttpResult{}; out.error = err; return -1; }
            if (st == 0) {
                if (eof) { out = HttpResult{}; out.error = "the connection closed in the middle of the answer"; return -1; }
                return 0;
            }
            r.ok = true;
            out = std::move(r);
            return 1;
        }
        if (findHeader(r.headers, "content-length", cl)) {
            char* e = nullptr;
            const unsigned long long n = std::strtoull(cl.c_str(), &e, 10);
            if (cl.empty() || (e && *e)) { out = HttpResult{}; out.error = "broken Content-Length"; return -1; }
            if (n > kMaxBody) { out = HttpResult{}; out.error = "the answer is larger than 4 MB"; return -1; }
            if (raw.size() - bodyAt < n) {
                if (eof) { out = HttpResult{}; out.error = "the connection closed in the middle of the answer"; return -1; }
                return 0;
            }
            r.body = raw.substr(bodyAt, static_cast<std::size_t>(n));
            r.ok = true;
            out = std::move(r);
            return 1;
        }
        // No length: the body ends when the server closes.
        if (raw.size() - bodyAt > kMaxBody) { out = HttpResult{}; out.error = "the answer is larger than 4 MB"; return -1; }
        if (!eof) return 0;
        r.body = raw.substr(bodyAt);
        r.ok = true;
        out = std::move(r);
        return 1;
    }
}

bool resolveChecked(const Owner& o, const std::string& hostIn, int port, std::vector<IpAddr>& out, std::string& err)
{
    out.clear();
    const FieldValue fv = o.fieldFn();
    const Verdict pre = mayAsk(o.perms, fv, hostIn, port);
    if (!pre.ok) { err = pre.why; refuse(o, err); return false; }
    const std::string host = normalHost(hostIn);
    IpAddr lit;
    if (parseIp(host, lit)) {
        out.push_back(lit);
    } else {
        orc::sock::startup();
        addrinfo hints{};
        hints.ai_family = AF_UNSPEC;
        hints.ai_socktype = SOCK_STREAM;
        addrinfo* res = nullptr;
        if (::getaddrinfo(host.c_str(), nullptr, &hints, &res) != 0 || !res) {
            err = "the name " + host + " was not found";
            return false;
        }
        for (addrinfo* ai = res; ai; ai = ai->ai_next) {
            if (!ai->ai_addr) continue;
            sockaddr_storage ss{};
            std::memcpy(&ss, ai->ai_addr, std::min<std::size_t>(ai->ai_addrlen, sizeof(ss)));
            IpAddr a;
            int ignored = 0;
            if (!fromSockaddr(ss, a, ignored)) continue;
            bool dup = false;
            for (const IpAddr& b : out)
                if (b.v6 == a.v6 && std::memcmp(b.b, a.b, 16) == 0) { dup = true; break; }
            if (!dup) out.push_back(a);
        }
        ::freeaddrinfo(res);
    }
    const Verdict v = allowNet(o.perms, fv, host, port, out);
    if (!v.ok) { err = v.why; refuse(o, err); out.clear(); return false; }
    return true;
}

// ── operations ───────────────────────────────────────────────────────────────

bool httpRequest(const std::shared_ptr<Owner>& o, HttpCall call, std::function<void(HttpResult)> done,
                 std::string& err)
{
    Url u;
    if (!parseUrl(call.url, u, err)) return false;
    if (u.scheme == "ws") { err = "use orc.ws.connect for ws://"; return false; }
    if (call.method.empty()) call.method = "GET";
    for (const auto& kv : call.headers)
        if (!validHeader(kv.first, kv.second, err)) return false;
    if (call.body.size() > kMaxBody) { err = "the body is larger than 4 MB"; return false; }
    if (call.untrustedCert && u.scheme != "https") { err = "untrustedCert is for https only"; return false; }
    const Verdict pre = mayAsk(o->perms, o->fieldFn(), u.host, u.port);
    if (!pre.ok) { err = pre.why; refuse(*o, err); return false; }
    std::string request;
    if (u.scheme == "http" && !buildHttpRequest(call.method, u, call.headers, call.body, request, err)) return false;
    if (u.scheme == "https" && !isToken(call.method)) { err = "\"" + call.method + "\" is not an HTTP method"; return false; }
    auto slot = std::make_shared<Slot>(o);
    if (!slot->take()) { err = "too many network operations at once (at most 16)"; return false; }
    try {
        std::thread([o, call, u, request, done, slot] {
            if (u.scheme == "https") runHttps(o, call, u, done);
            else                     runPlainHttp(o, call, u, request, done);
        }).detach();
    } catch (...) {
        err = "no thread for the request";
        return false;
    }
    return true;
}

// ── streams ──────────────────────────────────────────────────────────────────

bool Stream::send(std::string data)
{
    if (closing_.load()) return false;
    std::lock_guard<std::mutex> lk(mu_);
    if (pending_ + data.size() > kMaxPendingOut) return false;
    pending_ += data.size();
    msgs_.push_back(std::move(data));
    return true;
}

void Stream::close() { closing_.store(true); }

struct StreamRun {
    static std::vector<std::string> take(Stream& s)
    {
        std::lock_guard<std::mutex> lk(s.mu_);
        std::vector<std::string> v;
        v.swap(s.msgs_);
        s.pending_ = 0;
        return v;
    }

    static void tcp(std::shared_ptr<Owner> o, std::shared_ptr<Stream> st, std::shared_ptr<Slot> slot,
                    std::string host, int port, int timeoutMs, StreamEvents ev)
    {
        (void)slot;
        auto finish = [&](int code, const std::string& why) {
            st->closing_.store(true);
            if (ev.onClose) ev.onClose(code, why);
        };
        std::vector<IpAddr> addrs;
        std::string err;
        if (!resolveChecked(*o, host, port, addrs, err)) { finish(0, err); return; }
        const Clock::time_point deadline = Clock::now() + std::chrono::milliseconds(clampTimeout(timeoutMs));
        const sock_t s = connectTo(*o, addrs, port, deadline, err);
        if (s == kNone) { finish(0, o->closed.load() ? "stopped" : err); return; }
        if (ev.onOpen) ev.onOpen();
        std::string out;
        char buf[16384];
        std::string why = "closed";
        for (;;) {
            if (o->closed.load()) { why = "stopped"; break; }
            for (auto& m : take(*st)) out += m;
            if (st->closing_.load() && out.empty()) break;
            std::vector<pollfd> fds{ pollfd{ s, static_cast<short>(POLLIN | (out.empty() ? 0 : POLLOUT)), 0 } };
            const int n = orc::sock::pollAll(fds, kPollMs);
            if (n < 0 && !orc::sock::wouldBlock()) { why = "connection lost"; break; }
            if (n <= 0) continue;
            if (fds[0].revents & (POLLERR | POLLNVAL)) { why = "connection lost"; break; }
            bool gone = false;
            if (fds[0].revents & (POLLIN | POLLHUP)) {
                const long got = orc::sock::recvSome(s, buf, sizeof(buf));
                if (got > 0) { if (ev.onData) ev.onData(std::string(buf, static_cast<std::size_t>(got))); }
                else if (got == 0 || !orc::sock::wouldBlock()) gone = true;
            }
            if (!out.empty() && (fds[0].revents & POLLOUT)) {
                const long w = orc::sock::sendSome(s, out.data(), out.size());
                if (w > 0) out.erase(0, static_cast<std::size_t>(w));
                else if (w < 0 && !orc::sock::wouldBlock()) { why = "connection lost"; break; }
            }
            if (gone) { why = "closed by the other side"; break; }
        }
        orc::sock::closeSock(s);
        finish(0, why);
    }

    static void ws(std::shared_ptr<Owner> o, std::shared_ptr<Stream> st, std::shared_ptr<Slot> slot, Url u,
                   int timeoutMs, StreamEvents ev)
    {
        (void)slot;
        auto finish = [&](int code, const std::string& why) {
            st->closing_.store(true);
            if (ev.onClose) ev.onClose(code, why);
        };
        std::vector<IpAddr> addrs;
        std::string err;
        if (!resolveChecked(*o, u.host, u.port, addrs, err)) { finish(0, err); return; }
        const int ms = clampTimeout(timeoutMs);
        const Clock::time_point deadline = Clock::now() + std::chrono::milliseconds(ms);
        const sock_t s = connectTo(*o, addrs, u.port, deadline, err);
        if (s == kNone) { finish(0, o->closed.load() ? "stopped" : err); return; }
        reasixty::ws::Client c;
        const std::string hostHeader = u.host.find(':') != std::string::npos ? "[" + u.host + "]" : u.host;
        if (!c.adopt(static_cast<long long>(s), hostHeader, u.port, u.target, ms)) {
            finish(c.closeCode(), c.lastError().empty() ? "the WebSocket handshake failed" : c.lastError());
            return;
        }
        if (ev.onOpen) ev.onOpen();
        int code = 1000;
        std::string why = "closed";
        for (;;) {
            if (o->closed.load()) { code = 1001; why = "stopped"; break; }
            bool broken = false;
            for (auto& m : take(*st))
                if (!c.sendText(m)) { broken = true; break; }
            if (broken) { code = 0; why = "connection lost"; break; }
            if (st->closing_.load()) break;
            std::string msg;
            const int r = c.poll(msg, kPollMs);
            if (r == 1) { if (ev.onData) ev.onData(std::move(msg)); continue; }
            if (r < 0) {
                code = c.closeCode();
                why = !c.closeReason().empty() ? c.closeReason()
                    : !c.lastError().empty()  ? c.lastError() : std::string("closed by the other side");
                break;
            }
        }
        c.close();
        finish(code, why);
    }
};

std::shared_ptr<Stream> tcpConnect(const std::shared_ptr<Owner>& o, const std::string& host, int port,
                                   int timeoutMs, StreamEvents ev, std::string& err)
{
    const Verdict pre = mayAsk(o->perms, o->fieldFn(), host, port);
    if (!pre.ok) { err = pre.why; refuse(*o, err); return nullptr; }
    auto slot = std::make_shared<Slot>(o);
    if (!slot->take()) { err = "too many network operations at once (at most 16)"; return nullptr; }
    auto st = std::make_shared<Stream>();
    try {
        std::thread(&StreamRun::tcp, o, st, slot, host, port, timeoutMs, std::move(ev)).detach();
    } catch (...) {
        err = "no thread for the connection";
        return nullptr;
    }
    return st;
}

std::shared_ptr<Stream> wsConnect(const std::shared_ptr<Owner>& o, const std::string& url, int timeoutMs,
                                  StreamEvents ev, std::string& err)
{
    Url u;
    if (!parseUrl(url, u, err)) return nullptr;
    if (u.scheme != "ws") { err = "orc.ws.connect takes a ws:// URL (wss:// is not there yet)"; return nullptr; }
    const Verdict pre = mayAsk(o->perms, o->fieldFn(), u.host, u.port);
    if (!pre.ok) { err = pre.why; refuse(*o, err); return nullptr; }
    auto slot = std::make_shared<Slot>(o);
    if (!slot->take()) { err = "too many network operations at once (at most 16)"; return nullptr; }
    auto st = std::make_shared<Stream>();
    try {
        std::thread(&StreamRun::ws, o, st, slot, u, timeoutMs, std::move(ev)).detach();
    } catch (...) {
        err = "no thread for the connection";
        return nullptr;
    }
    return st;
}

// ── datagrams ────────────────────────────────────────────────────────────────

bool Datagram::sendTo(const std::string& host, int port, std::string data)
{
    if (closing_.load() || data.size() > kMaxDatagram) return false;
    std::lock_guard<std::mutex> lk(mu_);
    if (pending_ + data.size() > kMaxPendingOut) return false;
    pending_ += data.size();
    out_.push_back(Out{ host, port, std::move(data) });
    return true;
}

void Datagram::close() { closing_.store(true); }

struct DatagramRun {
    struct Peer {
        IpAddr addr;
        int    port = 0;
        bool operator<(const Peer& b) const
        {
            if (addr.v6 != b.addr.v6) return addr.v6 < b.addr.v6;
            const int c = std::memcmp(addr.b, b.addr.b, 16);
            if (c != 0) return c < 0;
            return port < b.port;
        }
    };
    struct Cached {
        std::vector<IpAddr> addrs;
        Clock::time_point   until;
    };

    static void run(std::shared_ptr<Owner> o, std::shared_ptr<Datagram> dg, std::shared_ptr<Slot> slot,
                    sock_t s4, sock_t s6, DatagramEvents ev)
    {
        (void)slot;
        std::set<Peer> peers;
        std::map<std::string, Cached> cache;
        char* buf = new char[kMaxDatagram + 1];
        std::string why = "closed";
        for (;;) {
            if (o->closed.load()) { why = "stopped"; break; }
            if (dg->closing_.load()) break;
            std::vector<Datagram::Out> outs;
            {
                std::lock_guard<std::mutex> lk(dg->mu_);
                outs.swap(dg->out_);
                dg->pending_ = 0;
            }
            for (auto& m : outs) {
                const std::string key = normalHost(m.host) + ":" + std::to_string(m.port);
                auto it = cache.find(key);
                if (it == cache.end() || Clock::now() > it->second.until) {
                    Cached c;
                    std::string err;
                    if (!resolveChecked(*o, m.host, m.port, c.addrs, err)) {
                        if (ev.onError) ev.onError(err);
                        continue;
                    }
                    c.until = Clock::now() + std::chrono::seconds(30);
                    it = cache.insert_or_assign(key, std::move(c)).first;
                }
                // Prefer IPv4: most studio devices only listen there.
                const IpAddr* target = nullptr;
                for (const IpAddr& a : it->second.addrs)
                    if (!a.v6 && s4 != kNone) { target = &a; break; }
                if (!target)
                    for (const IpAddr& a : it->second.addrs)
                        if (a.v6 && s6 != kNone) { target = &a; break; }
                if (!target) { if (ev.onError) ev.onError("no socket for " + m.host); continue; }
                sockaddr_storage ss;
                const socklen_t len = toSockaddr(*target, m.port, ss);
                const sock_t s = target->v6 ? s6 : s4;
                const long n = ::sendto(s, m.data.data(), static_cast<int>(m.data.size()), 0,
                                        reinterpret_cast<const sockaddr*>(&ss), len);
                if (n < 0) { if (ev.onError) ev.onError("could not send to " + m.host); continue; }
                peers.insert(Peer{ *target, m.port });
            }
            std::vector<pollfd> fds;
            if (s4 != kNone) fds.push_back(pollfd{ s4, POLLIN, 0 });
            if (s6 != kNone) fds.push_back(pollfd{ s6, POLLIN, 0 });
            const int n = orc::sock::pollAll(fds, kPollMs);
            if (n < 0 && !orc::sock::wouldBlock()) { why = "socket lost"; break; }
            if (n <= 0) continue;
            for (const pollfd& f : fds) {
                if (!(f.revents & POLLIN)) continue;
                for (int k = 0; k < 64; ++k) {
                    sockaddr_storage from{};
                    socklen_t flen = sizeof(from);
                    const long got = ::recvfrom(f.fd, buf, static_cast<int>(kMaxDatagram + 1), 0,
                                                reinterpret_cast<sockaddr*>(&from), &flen);
                    if (got < 0) break;
                    IpAddr a;
                    int port = 0;
                    if (!fromSockaddr(from, a, port)) continue;
                    // Only an answer from an address and port we sent to.
                    if (!peers.count(Peer{ a, port })) continue;
                    if (static_cast<std::size_t>(got) > kMaxDatagram) continue;
                    if (ev.onMessage) ev.onMessage(std::string(buf, static_cast<std::size_t>(got)), ipText(a), port);
                }
            }
        }
        delete[] buf;
        if (s4 != kNone) orc::sock::closeSock(s4);
        if (s6 != kNone) orc::sock::closeSock(s6);
        dg->closing_.store(true);
        if (ev.onClose) ev.onClose(why);
    }
};

std::shared_ptr<Datagram> udpOpen(const std::shared_ptr<Owner>& o, int localPort, DatagramEvents ev,
                                  std::string& err)
{
    if (o->perms.net.empty()) { err = "the extension has no net permission"; refuse(*o, err); return nullptr; }
    if (localPort < 0 || localPort > 65535) { err = "port " + std::to_string(localPort) + " is not a port"; return nullptr; }
    auto slot = std::make_shared<Slot>(o);
    if (!slot->take()) { err = "too many network operations at once (at most 16)"; return nullptr; }
    orc::sock::startup();
    sock_t s4 = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s4 != kNone) {
        sockaddr_in me{};
        me.sin_family = AF_INET;
        me.sin_port = htons(static_cast<uint16_t>(localPort));
        me.sin_addr.s_addr = htonl(INADDR_ANY);
        if (::bind(s4, reinterpret_cast<const sockaddr*>(&me), sizeof(me)) != 0) {
            orc::sock::closeSock(s4);
            s4 = kNone;
        } else {
            orc::sock::setNonBlocking(s4);
        }
    }
    sock_t s6 = ::socket(AF_INET6, SOCK_DGRAM, IPPROTO_UDP);
    if (s6 != kNone) {
        int one = 1;
        ::setsockopt(s6, IPPROTO_IPV6, IPV6_V6ONLY, reinterpret_cast<const char*>(&one), sizeof(one));
        sockaddr_in6 me{};
        me.sin6_family = AF_INET6;
        me.sin6_port = htons(static_cast<uint16_t>(localPort));
        me.sin6_addr = in6addr_any;
        if (::bind(s6, reinterpret_cast<const sockaddr*>(&me), sizeof(me)) != 0) {
            orc::sock::closeSock(s6);
            s6 = kNone;
        } else {
            orc::sock::setNonBlocking(s6);
        }
    }
    if (s4 == kNone && s6 == kNone) {
        err = localPort ? "port " + std::to_string(localPort) + " is taken" : "no UDP socket";
        return nullptr;
    }
    auto dg = std::make_shared<Datagram>();
    try {
        std::thread(&DatagramRun::run, o, dg, slot, s4, s6, std::move(ev)).detach();
    } catch (...) {
        if (s4 != kNone) orc::sock::closeSock(s4);
        if (s6 != kNone) orc::sock::closeSock(s6);
        err = "no thread for the socket";
        return nullptr;
    }
    return dg;
}

} // namespace orc::ext::net
