#pragma once
//
// ⇨ THE APP PARTS OF EXTENSIONS ON THE BRIDGE'S SOCKET (extensions plan
// .local-docs/orc-extensions-plan.md, section 14, stage 3.8; LP1, LP2, LP5, LP7).
//
// A client whose hello carries "ext":"<id>" is an extension's app part, never a
// DAW: it takes no slot (LP2), and its lines go to the extension, which answers
// through the same connection. One connection per extension: a newer one replaces
// the older. ⛔ Anybody on the computer can open the socket and claim an id (LP5):
// what arrives is untrusted input for the script.
//
// The server (DawServer.cpp, its thread) calls the router; ORC sets the router
// once (ExtPeer.cpp) and the extensions decide. No router: every "ext" hello is
// refused.

#include <cstdint>
#include <string>
#include <vector>

namespace orc::daw {

struct PeerRouter {
    virtual ~PeerRouter() = default;
    // A running extension that asked for "peer" and was allowed.
    virtual bool accepts(const std::string& id) = 0;
    virtual void connected(const std::string& id, std::uint64_t conn, const std::string& ver) = 0;
    virtual void line(const std::string& id, std::uint64_t conn, const std::string& text) = 0;
    virtual void disconnected(const std::string& id, std::uint64_t conn) = 0;
    // What the extension sent since, for this connection (nothing for an old one).
    virtual std::vector<std::string> takeOutgoing(const std::string& id, std::uint64_t conn) = 0;
};

void        setPeerRouter(PeerRouter* r);
PeerRouter* peerRouter();

// ⇨ A DAW CLIENT'S MESSAGE FOR AN EXTENSION (plan 19, F3): the line
// {"ev":"ext","ext":"<id>","data":...} on a DAW slot. `json` is `data` as JSON text.
// False: no running extension with the daw permission takes it. ORC sets the
// router once (ExtHost.cpp); none: every such line is refused. ⛔ Untrusted input
// for the script, as a peer's.
struct ExtRouter {
    virtual ~ExtRouter() = default;
    virtual bool message(const std::string& id, int slot, const std::string& json) = 0;
};
void       setExtRouter(ExtRouter* r);
ExtRouter* extRouter();

} // namespace orc::daw
