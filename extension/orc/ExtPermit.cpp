#include "ExtPermit.h"

#include "Sha256.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace orc::ext {
namespace {

std::string lower(std::string s)
{
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return s;
}

bool parseV4(const std::string& s, uint8_t out[4])
{
    int part = 0;
    std::size_t i = 0;
    while (part < 4) {
        if (i >= s.size() || s[i] < '0' || s[i] > '9') return false;
        // ⛔ No leading zero: "010" is 8 to some resolvers and 10 to others.
        if (s[i] == '0' && i + 1 < s.size() && s[i + 1] >= '0' && s[i + 1] <= '9') return false;
        int v = 0, digits = 0;
        while (i < s.size() && s[i] >= '0' && s[i] <= '9') {
            v = v * 10 + (s[i] - '0');
            if (++digits > 3 || v > 255) return false;
            ++i;
        }
        out[part++] = static_cast<uint8_t>(v);
        if (part < 4) {
            if (i >= s.size() || s[i] != '.') return false;
            ++i;
        }
    }
    return i == s.size();
}

int hexVal(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

bool parseV6(const std::string& s, uint8_t out[16])
{
    if (s.empty()) return false;
    uint16_t words[8] = {};
    int n = 0, gap = -1;
    std::size_t i = 0;
    if (s.compare(0, 2, "::") == 0) { gap = 0; i = 2; if (i == s.size()) { std::memset(out, 0, 16); return true; } }
    else if (s[0] == ':') return false;
    while (i < s.size()) {
        // A trailing dotted IPv4 takes the last two words.
        const std::size_t end = s.find(':', i);
        const std::string piece = s.substr(i, end == std::string::npos ? std::string::npos : end - i);
        if (piece.find('.') != std::string::npos) {
            if (end != std::string::npos || n > 6) return false;
            uint8_t v4[4];
            if (!parseV4(piece, v4)) return false;
            words[n++] = static_cast<uint16_t>(v4[0] << 8 | v4[1]);
            words[n++] = static_cast<uint16_t>(v4[2] << 8 | v4[3]);
            i = s.size();
            break;
        }
        if (piece.empty() || piece.size() > 4 || n >= 8) return false;
        int v = 0;
        for (char c : piece) {
            const int h = hexVal(c);
            if (h < 0) return false;
            v = v * 16 + h;
        }
        words[n++] = static_cast<uint16_t>(v);
        if (end == std::string::npos) { i = s.size(); break; }
        i = end + 1;
        if (i < s.size() && s[i] == ':') {
            if (gap >= 0) return false;   // two "::"
            gap = n;
            ++i;
            if (i == s.size()) break;
        } else if (i == s.size()) {
            return false;                  // ends in a single ':'
        }
    }
    if (gap < 0 && n != 8) return false;
    if (gap >= 0 && n > 7) return false;
    uint16_t full[8] = {};
    if (gap < 0) {
        std::memcpy(full, words, sizeof(full));
    } else {
        const int tail = n - gap;
        for (int k = 0; k < gap; ++k) full[k] = words[k];
        for (int k = 0; k < tail; ++k) full[8 - tail + k] = words[gap + k];
    }
    for (int k = 0; k < 8; ++k) {
        out[2 * k]     = static_cast<uint8_t>(full[k] >> 8);
        out[2 * k + 1] = static_cast<uint8_t>(full[k] & 0xff);
    }
    return true;
}

AddrClass classifyV4(const uint8_t a[4])
{
    if (a[0] == 0) return AddrClass::Forbidden;
    if (a[0] >= 224) return AddrClass::Forbidden;                 // multicast, 240/4, broadcast
    if (a[0] == 127) return AddrClass::Loopback;
    if (a[0] == 10) return AddrClass::Lan;
    if (a[0] == 172 && a[1] >= 16 && a[1] <= 31) return AddrClass::Lan;
    if (a[0] == 192 && a[1] == 168) return AddrClass::Lan;
    if (a[0] == 169 && a[1] == 254) return AddrClass::Lan;
    if (a[0] == 100 && a[1] >= 64 && a[1] <= 127) return AddrClass::Lan;
    return AddrClass::Public;
}

// A fixed port of the rule, or the one the user entered in its port field.
bool ruleHasPort(const NetRule& r, int port, const FieldValue& field)
{
    if (std::find(r.ports.begin(), r.ports.end(), port) != r.ports.end()) return true;
    if (r.portField.empty() || !field) return false;
    const std::string v = field(r.portField);
    char* end = nullptr;
    const double d = std::strtod(v.c_str(), &end);
    return !v.empty() && end && *end == '\0' && d == static_cast<double>(port);
}

std::string portsText(const std::vector<int>& ports)
{
    std::string s;
    for (std::size_t i = 0; i < ports.size(); ++i) {
        if (i) s += i + 1 == ports.size() ? " and " : ", ";
        s += std::to_string(ports[i]);
    }
    return (ports.size() == 1 ? "port " : "ports ") + s;
}

std::string userField(const std::string& host)
{
    return host.rfind("user:", 0) == 0 ? host.substr(5) : std::string();
}

// Is `host` what the user entered? A list's column holds one value per line
// (Extension::syncNetFields_), any of them counts.
bool fieldNames(const std::string& value, const std::string& host)
{
    std::size_t at = 0;
    while (at <= value.size()) {
        std::size_t nl = value.find('\n', at);
        if (nl == std::string::npos) nl = value.size();
        const std::string v = normalHost(value.substr(at, nl - at));
        if (!v.empty() && v == host) return true;
        at = nl + 1;
    }
    return false;
}

} // namespace

bool parseIp(const std::string& textIn, IpAddr& out)
{
    out = IpAddr{};
    std::string text = textIn;
    if (text.size() >= 2 && text.front() == '[' && text.back() == ']') text = text.substr(1, text.size() - 2);
    if (const std::size_t pct = text.find('%'); pct != std::string::npos) text.resize(pct);
    if (text.find(':') == std::string::npos) return parseV4(text, out.b);
    out.v6 = true;
    return parseV6(text, out.b);
}

std::string ipText(const IpAddr& a)
{
    char buf[64];
    if (!a.v6) {
        snprintf(buf, sizeof(buf), "%u.%u.%u.%u", a.b[0], a.b[1], a.b[2], a.b[3]);
        return buf;
    }
    static const uint8_t kMapped[12] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xff };
    if (std::memcmp(a.b, kMapped, 12) == 0) {
        snprintf(buf, sizeof(buf), "::ffff:%u.%u.%u.%u", a.b[12], a.b[13], a.b[14], a.b[15]);
        return buf;
    }
    uint16_t w[8];
    for (int k = 0; k < 8; ++k) w[k] = static_cast<uint16_t>(a.b[2 * k] << 8 | a.b[2 * k + 1]);
    // The longest run of two or more zero words becomes "::".
    int bestAt = -1, bestLen = 0;
    for (int k = 0; k < 8;) {
        if (w[k] != 0) { ++k; continue; }
        int len = 0;
        while (k + len < 8 && w[k + len] == 0) ++len;
        if (len > bestLen && len >= 2) { bestAt = k; bestLen = len; }
        k += len;
    }
    std::string s;
    for (int k = 0; k < 8; ++k) {
        if (k == bestAt) {
            s += "::";
            k += bestLen - 1;
            continue;
        }
        if (!s.empty() && s.back() != ':') s += ':';
        snprintf(buf, sizeof(buf), "%x", w[k]);
        s += buf;
    }
    return s;
}

AddrClass classify(const IpAddr& a)
{
    if (!a.v6) return classifyV4(a.b);
    static const uint8_t kMapped[12] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xff };
    if (std::memcmp(a.b, kMapped, 12) == 0) return classifyV4(a.b + 12);
    bool zeroHead = true;
    for (int k = 0; k < 15; ++k)
        if (a.b[k]) { zeroHead = false; break; }
    if (zeroHead && a.b[15] == 0) return AddrClass::Forbidden;    // ::
    if (zeroHead && a.b[15] == 1) return AddrClass::Loopback;     // ::1
    if (a.b[0] == 0xff) return AddrClass::Forbidden;              // multicast
    if ((a.b[0] & 0xfe) == 0xfc) return AddrClass::Lan;           // fc00::/7
    if (a.b[0] == 0xfe && (a.b[1] & 0xc0) == 0x80) return AddrClass::Lan;   // fe80::/10
    return AddrClass::Public;
}

std::string normalHost(const std::string& host)
{
    std::string h = lower(host);
    if (h.size() >= 2 && h.front() == '[' && h.back() == ']') h = h.substr(1, h.size() - 2);
    while (!h.empty() && h.back() == '.') h.pop_back();
    return h;
}

Verdict mayAsk(const Permissions& p, const FieldValue& field, const std::string& hostIn, int port)
{
    const std::string host = normalHost(hostIn);
    if (host.empty()) return { false, "no host" };
    if (port < 1 || port > 65535) return { false, "port " + std::to_string(port) + " is not a port" };
    bool hostKnown = false;
    for (const NetRule& r : p.net) {
        bool hostFits = false;
        if (r.host == "lan") hostFits = true;
        else if (const std::string f = userField(r.host); !f.empty()) {
            hostFits = field && fieldNames(field(f), host);
        } else {
            hostFits = r.host == host;
        }
        if (!hostFits) continue;
        if (r.host != "lan") hostKnown = true;
        if (ruleHasPort(r, port, field)) return { true, {} };
    }
    if (p.net.empty()) return { false, "the extension has no net permission" };
    if (hostKnown) return { false, "port " + std::to_string(port) + " is not in the net permission for " + host };
    return { false, "no net permission covers " + host + ":" + std::to_string(port) };
}

Verdict allowNet(const Permissions& p, const FieldValue& field,
                 const std::string& hostIn, int port, const std::vector<IpAddr>& resolved)
{
    const Verdict first = mayAsk(p, field, hostIn, port);
    if (!first.ok) return first;
    const std::string host = normalHost(hostIn);
    if (resolved.empty()) return { false, host + " has no address" };
    for (const IpAddr& a : resolved)
        if (classify(a) == AddrClass::Forbidden)
            return { false, host + " resolves to " + ipText(a) + ", which cannot be reached" };

    std::string why;
    for (const NetRule& r : p.net) {
        if (!ruleHasPort(r, port, field)) continue;
        if (const std::string f = userField(r.host); !f.empty()) {
            if (field && fieldNames(field(f), host)) return { true, {} };   // the user named it
            continue;
        }
        if (r.host == "lan") {
            bool all = true;
            for (const IpAddr& a : resolved)
                if (classify(a) != AddrClass::Lan) { all = false; why = host + " (" + ipText(a) + ") is not in the local network"; break; }
            if (all) return { true, {} };
            continue;
        }
        if (r.host != host) continue;
        bool all = true;
        for (const IpAddr& a : resolved) {
            const AddrClass c = classify(a);
            if (c != AddrClass::Public) {
                all = false;
                why = host + " resolves to " + ipText(a) + (c == AddrClass::Loopback ? " on this computer" : " in the local network")
                    + "; reaching that needs lan or user:<field>";
                break;
            }
        }
        if (all) return { true, {} };
    }
    return { false, why.empty() ? "no net permission covers " + host + ":" + std::to_string(port) : why };
}

std::vector<std::string> describePermissions(const Permissions& p,
                                             const std::function<std::string(const std::string&)>& fieldLabel)
{
    // ⇨ A FIELD BY ITS LABEL, OR NOT AT ALL (Frank 14.12.2026). Labels come from
    // the script's schema, so only a loaded extension has them (its own page).
    // Before that (Discover, a file, an update, orcext for the index) the words
    // say where the address comes from, never a field's key ("mounts.ip").
    auto labelOf = [&](const std::string& field) { return fieldLabel ? fieldLabel(field) : std::string(); };
    std::vector<std::string> out;
    auto add = [&out](std::string line) {
        if (std::find(out.begin(), out.end(), line) == out.end()) out.push_back(std::move(line));
    };
    for (const NetRule& r : p.net) {
        const std::string hostField = userField(r.host);
        std::string ports = r.ports.empty() ? std::string() : portsText(r.ports);
        if (!r.portField.empty()) {
            const std::string label = labelOf(r.portField);
            ports += (ports.empty() ? "" : " or ");
            if (!label.empty())          ports += "the port you enter in \xE2\x80\x9C" + label + "\xE2\x80\x9D";
            else if (!hostField.empty()) ports += "the port you enter there";
            else                         ports += "the port you enter on its page";
        }
        if (r.host == "lan") {
            add("Talks to any device in your local network, on " + ports + ".");
        } else if (!hostField.empty()) {
            const std::string label = labelOf(hostField);
            const bool many = hostField.find('.') != std::string::npos;   // a list's column
            if (!label.empty())
                add(std::string(many ? "Talks to the addresses you enter in \xE2\x80\x9C" : "Talks to the address you enter in \xE2\x80\x9C")
                    + label + "\xE2\x80\x9D, on " + ports + ".");
            else
                add(std::string(many ? "Talks to the addresses you enter in a list on its page, on "
                                     : "Talks to the address you enter on its page, on ") + ports + ".");
        } else {
            add("Talks to " + r.host + " on the internet, on " + ports + ".");
        }
    }
    if (p.files) add("Reads and writes files in its own folder.");
    if (p.peer) add("Lets a part of it inside another program connect to ORC.");
    if (p.daw)  add("Reads what the DAW connected to ORC shows and works its faders, keys and transport.");
    if (!p.companionApp.empty())
        add("Comes with a part for " + p.companionApp
            + ". ORC copies it into that program's folder when you say so and cannot limit what it does there.");
    return out;
}

bool needsConsent(const Permissions& p)
{
    return !p.net.empty() || p.files || p.peer || p.daw || !p.companionApp.empty();
}

std::string permissionsKey(const Permissions& p)
{
    std::vector<std::string> rules;
    for (const NetRule& r : p.net) {
        std::vector<int> ports = r.ports;
        std::sort(ports.begin(), ports.end());
        ports.erase(std::unique(ports.begin(), ports.end()), ports.end());
        std::string s = r.host + "=";
        for (std::size_t i = 0; i < ports.size(); ++i) s += (i ? "," : "") + std::to_string(ports[i]);
        if (!r.portField.empty()) s += (ports.empty() ? "user:" : ",user:") + r.portField;
        rules.push_back(s);
    }
    std::sort(rules.begin(), rules.end());
    rules.erase(std::unique(rules.begin(), rules.end()), rules.end());
    std::string text = "net:";
    for (const std::string& s : rules) text += s + ";";
    text += p.files ? "files:1;" : "files:0;";
    text += p.peer ? "peer:1;" : "peer:0;";
    // Only when asked for, so every key without it stays what it was (consent.json).
    if (p.daw) text += "daw:1;";
    // ⛔ Only when there is one: every key without a companion stays what it was
    // (consent.json keeps them).
    if (!p.companionApp.empty()) {
        std::vector<std::string> files = p.companionFiles;
        std::sort(files.begin(), files.end());
        text += "companion:" + p.companionApp + "=";
        for (std::size_t i = 0; i < files.size(); ++i) text += (i ? "," : "") + files[i];
        text += ";";
    }
    return reasixty::sha256Base64(text);
}

} // namespace orc::ext
