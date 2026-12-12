#pragma once
//
// ⇨ ORC EXTENSIONS, THE NETWORK (plan .local-docs/orc-extensions-plan.md, section 14,
// stages 3.2-3.5; author's guide section 10).
//
// What orc.http, orc.tcp, orc.udp and orc.ws do underneath, without Luau: the
// runtime (ExtRuntime.cpp) turns calls into these and posts the results back to
// the extension's thread through its Port. Tests drive this file directly against
// local servers.
//
// ⛔ EVERY CONNECTION IS CHECKED (ExtPermit.h). The name is resolved here and the
// addresses go to allowNet; then ORC connects to exactly those addresses, so a
// second lookup cannot point somewhere else. Only https:// goes through the
// system's client (reasixty::http, it resolves itself): checked before with our
// own lookup and after with the address the system connected to; a mismatch
// gives the script an error and never the answer (decision E3). Redirects are not
// followed there: the 3xx goes to the script, which asks again and is checked again.
//
// ⛔ ONE THREAD PER OPERATION, NEVER THE EXTENSION'S. Lookups block, connects
// wait; each request, connection and socket runs on its own short-lived thread
// that holds the Owner, never the Extension (it may be gone). A stopped
// extension sets Owner::closed; every thread sees it within kPollMs and closes
// what it holds. Results to a detached Port are dropped. At most kMaxOpen
// operations per extension: the 17th is refused, not queued.
//
// Left out of api 1 (decision E2): server-sent event streams, wss://, TLS over
// tcp, listening for connections, broadcast and multicast.

#include "ExtFace.h"
#include "ExtManifest.h"
#include "ExtPermit.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace orc::ext::net {

constexpr int         kMaxOpen        = 16;
constexpr std::size_t kMaxBody        = 4u << 20;    // one HTTP answer, one WebSocket message
constexpr std::size_t kMaxDatagram    = 65507;
constexpr std::size_t kMaxPendingOut  = 4u << 20;    // queued and not yet sent, per connection
constexpr int         kDefaultTimeout = 10000;
constexpr int         kMaxTimeout     = 60000;
constexpr int         kPollMs         = 50;

// What the operations of one extension share. Never the Extension itself: a
// thread may outlive it.
struct Owner {
    std::string                  id;
    Permissions                  perms;
    std::shared_ptr<Port>        port;      // may be null in tests
    std::atomic<bool>            closed{false};
    std::atomic<int>             open{0};
    // A line for the extension's log (refusals). Called from network threads;
    // the runtime posts it to the extension's thread.
    std::function<void(const std::string&)> log;

    // The address fields of the settings page, as the user typed them (LP3: the
    // page writes them, the runtime copies them here on every change).
    void        setFields(std::map<std::string, std::string> f);
    std::string field(const std::string& name) const;
    FieldValue  fieldFn() const;

  private:
    mutable std::mutex                 mu_;
    std::map<std::string, std::string> fields_;
};

// Counts an operation as open for its lifetime; false from take() when the
// extension already has kMaxOpen or is closed.
class Slot {
  public:
    explicit Slot(std::shared_ptr<Owner> o) : o_(std::move(o)) {}
    ~Slot() { if (taken_) o_->open.fetch_sub(1); }
    Slot(const Slot&)            = delete;
    Slot& operator=(const Slot&) = delete;
    bool take();
  private:
    std::shared_ptr<Owner> o_;
    bool                   taken_ = false;
};

// ── pieces, pure, open for the tests ─────────────────────────────────────────

struct Url {
    std::string scheme;   // "http", "https", "ws"
    std::string host;     // as written, brackets stripped from IPv6
    int         port = 0;
    std::string target;   // path and query, at least "/"
};
bool parseUrl(const std::string& url, Url& out, std::string& err);

using Headers = std::vector<std::pair<std::string, std::string>>;

// The request ORC sends for http:// (HTTP/1.1, Connection: close). False when a
// header would break the request (CR/LF, a name that is no token) or names a
// header ORC sets itself (Host, Content-Length, Connection, Transfer-Encoding).
bool buildHttpRequest(const std::string& method, const Url& u, const Headers& headers,
                      const std::string& body, std::string& out, std::string& err);

struct HttpResult {
    bool        ok = false;      // a whole answer arrived (any status)
    long        status = 0;
    Headers     headers;         // names in lower case
    std::string body;
    std::string error;           // why not ok
};
// Reads an answer from what arrived so far. 1: complete (in `out`), 0: needs
// more, -1: broken (out.error). `eof`: the peer closed. Content-Length, chunked
// and close-delimited bodies; at most kMaxBody. `head`: the answer to a HEAD,
// which has no body whatever Content-Length says.
int parseHttpResponse(const std::string& raw, bool eof, HttpResult& out, bool head = false);

// A header the script may set: a token name, no CR/LF in the value, not one of
// the headers ORC or the system sets (Host, Content-Length, Connection,
// Transfer-Encoding).
bool validHeader(const std::string& name, const std::string& value, std::string& err);

// ── blocking helpers (network threads only) ──────────────────────────────────

// Resolve `host` (or take the literal) and ask allowNet. False with `err` in words.
bool resolveChecked(const Owner& o, const std::string& host, int port, std::vector<IpAddr>& out,
                    std::string& err);

// ── the operations ───────────────────────────────────────────────────────────

struct HttpCall {
    std::string method = "GET";
    std::string url;
    Headers     headers;
    std::string body;
    int         timeoutMs = kDefaultTimeout;
    bool        untrustedCert = false;   // https only, the Hue case (HttpClient.h)
};
// Checks the call (false + err: nothing started, the script gets a Lua error),
// then runs it on its own thread and calls `done` there once.
bool httpRequest(const std::shared_ptr<Owner>& o, HttpCall call, std::function<void(HttpResult)> done,
                 std::string& err);

// A TCP or WebSocket connection. send() and close() from any thread; the events
// come from the connection's thread.
class Stream {
  public:
    bool send(std::string data);   // false: closed or too much queued
    void close();
    bool isClosed() const { return closing_.load(); }

  private:
    friend struct StreamRun;
    std::mutex               mu_;
    std::vector<std::string> msgs_;          // TCP: pieces of bytes; WebSocket: messages
    std::size_t              pending_ = 0;
    std::atomic<bool>       closing_{false};
};

struct StreamEvents {
    std::function<void()>                            onOpen;
    std::function<void(std::string)>                 onData;
    // Once, last. `code` is the WebSocket close code (0 otherwise).
    std::function<void(int code, std::string why)>   onClose;
};

// tcp: host and port; ws: a ws:// URL. Checked like httpRequest.
std::shared_ptr<Stream> tcpConnect(const std::shared_ptr<Owner>& o, const std::string& host, int port,
                                   int timeoutMs, StreamEvents ev, std::string& err);
std::shared_ptr<Stream> wsConnect(const std::shared_ptr<Owner>& o, const std::string& url,
                                  int timeoutMs, StreamEvents ev, std::string& err);

// A UDP socket. Datagrams arrive only from an address and port it sent to (the
// answer of the device it talks to, like a home router lets answers in).
class Datagram {
  public:
    bool sendTo(const std::string& host, int port, std::string data);
    void close();

  private:
    friend struct DatagramRun;
    struct Out { std::string host; int port; std::string data; };
    std::mutex        mu_;
    std::vector<Out>  out_;
    std::size_t       pending_ = 0;
    std::atomic<bool> closing_{false};
};

struct DatagramEvents {
    std::function<void(std::string data, std::string fromIp, int fromPort)> onMessage;
    std::function<void(std::string why)>                                     onError;   // a refused or failed send
    std::function<void(std::string why)>                                     onClose;
};
// `localPort` 0: the system picks.
std::shared_ptr<Datagram> udpOpen(const std::shared_ptr<Owner>& o, int localPort, DatagramEvents ev,
                                  std::string& err);

} // namespace orc::ext::net
