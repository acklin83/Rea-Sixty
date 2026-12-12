#pragma once
//
// ⇨ ORC EXTENSIONS, WHO MAY BE REACHED (plan .local-docs/orc-extensions-plan.md,
// block D and section 14, stage 3.1; author's guide section 5).
//
// Pure: no socket, no Luau, no clock. The network calls of the host API (ExtNet)
// ask this file before every connection and every datagram, with the addresses
// the name resolved to; HTTPS asks a second time with the address the system
// actually connected to (plan, decision E3).
//
// The three kinds of rule (the manifest's "net" list, ExtManifest.h):
//   "user:<field>"  the host is exactly what the user typed into that address field
//                   of the settings page. Then anything goes, loopback included:
//                   the user named the device. The script cannot write the field,
//                   it can only propose a value (LP3).
//   "lan"           every address the host resolves to is in the local network.
//                   ⛔ Loopback is NOT the local network: with it an extension
//                   would reach ORC's own settings socket and MoreMe.
//   a host name     exactly that name, and every address it resolves to lies
//                   outside the local network (LP4: an author controls the DNS of
//                   his own domain and could point it at a printer).
// In every case the port has to be in the rule's list.

#include "ExtManifest.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace orc::ext {

// An IPv4 or IPv6 address, bytes in network order. IPv4 uses b[0..3].
struct IpAddr {
    bool    v6 = false;
    uint8_t b[16] = {};
};

enum class AddrClass {
    Loopback,    // 127/8, ::1
    Lan,         // 10/8, 172.16/12, 192.168/16, 169.254/16, fc00::/7, fe80::/10, and
                 // 100.64/10: shared address space, never a server on the internet,
                 // and where Tailscale puts every device of a tailnet
    Public,      // everything else that can be connected to
    Forbidden,   // 0.0.0.0/8, ::, multicast (224/4, ff00::/8), 240/4 with 255.255.255.255
};

// A literal address: "192.168.1.20", "fe80::1", "[::1]", "fe80::1%en0" (the zone
// is dropped). False for a name.
bool parseIp(const std::string& text, IpAddr& out);
// IPv4 dotted, IPv6 in the short form ("::ffff:192.168.1.1" for a mapped one).
std::string ipText(const IpAddr& a);
// ⛔ An IPv4 address inside IPv6 (::ffff:a.b.c.d) is judged by the IPv4 address.
AddrClass classify(const IpAddr& a);

// Lower case, no trailing dot, no brackets around an IPv6 literal.
std::string normalHost(const std::string& host);

// The value of a settings field of type address, "" when empty or unknown.
using FieldValue = std::function<std::string(const std::string& field)>;

struct Verdict {
    bool        ok = false;
    std::string why;   // in words, for the script's error and the extension's log
};

// May `host`:`port` be reached at these addresses? `resolved` is every address
// the host resolved to (for a literal: the literal). An empty list is refused.
Verdict allowNet(const Permissions& p, const FieldValue& field,
                 const std::string& host, int port, const std::vector<IpAddr>& resolved);

// Before resolving: is there any rule this host and port could pass at all? Saves
// the lookup (and the DNS query an author could watch) for a host no rule names.
Verdict mayAsk(const Permissions& p, const FieldValue& field, const std::string& host, int port);

// ⇨ THE PERMISSIONS IN WORDS (plan, decision E1: shown before "Allow"). One line
// per rule. `fieldLabel` turns a field id into the label the settings page shows
// ("" falls back to the id).
std::vector<std::string> describePermissions(const Permissions& p,
                                             const std::function<std::string(const std::string&)>& fieldLabel);

// Does the extension need the user's consent at all (net, files or peer)?
bool needsConsent(const Permissions& p);

// A fingerprint of the permissions: the same rules give the same text in any
// order. The consent is kept against it, so a changed list waits again (E1).
std::string permissionsKey(const Permissions& p);

} // namespace orc::ext
