#include "ExtOsc.h"

#include <cstring>

namespace orc::ext::osc {
namespace {

void pad4(std::string& s)
{
    while (s.size() % 4) s += '\0';
}

void putString(std::string& out, const std::string& s)
{
    out += s;
    out += '\0';
    pad4(out);
}

void put32(std::string& out, uint32_t v)
{
    out += static_cast<char>(v >> 24);
    out += static_cast<char>(v >> 16);
    out += static_cast<char>(v >> 8);
    out += static_cast<char>(v);
}

void put64(std::string& out, uint64_t v)
{
    put32(out, static_cast<uint32_t>(v >> 32));
    put32(out, static_cast<uint32_t>(v));
}

bool get32(const std::string& d, std::size_t& p, std::size_t end, uint32_t& v)
{
    if (p + 4 > end) return false;
    v = static_cast<uint32_t>(static_cast<unsigned char>(d[p])) << 24
      | static_cast<uint32_t>(static_cast<unsigned char>(d[p + 1])) << 16
      | static_cast<uint32_t>(static_cast<unsigned char>(d[p + 2])) << 8
      | static_cast<uint32_t>(static_cast<unsigned char>(d[p + 3]));
    p += 4;
    return true;
}

bool getString(const std::string& d, std::size_t& p, std::size_t end, std::string& s)
{
    const std::size_t z = d.find('\0', p);
    if (z == std::string::npos || z >= end) return false;
    s = d.substr(p, z - p);
    p = (z + 4) & ~static_cast<std::size_t>(3);
    return p <= end;
}

bool decodeAt(const std::string& d, std::size_t p, std::size_t end, int depth, std::vector<Message>& out,
              std::string& err)
{
    if (depth > 8) { err = "bundles nested too deep"; return false; }
    if (end - p >= 8 && d.compare(p, 8, std::string("#bundle\0", 8)) == 0) {
        p += 16;   // "#bundle\0" and the time tag
        if (p > end) { err = "broken bundle"; return false; }
        while (p < end) {
            uint32_t size = 0;
            if (!get32(d, p, end, size) || size % 4 || p + size > end) { err = "broken bundle element"; return false; }
            if (!decodeAt(d, p, p + size, depth + 1, out, err)) return false;
            p += size;
        }
        return true;
    }
    Message m;
    if (!getString(d, p, end, m.address) || m.address.empty() || m.address[0] != '/') {
        err = "not an OSC message";
        return false;
    }
    if (p >= end) { out.push_back(std::move(m)); return true; }   // no type tags (old senders)
    std::string tags;
    if (!getString(d, p, end, tags) || tags.empty() || tags[0] != ',') { err = "no OSC type tags"; return false; }
    m.types = tags.substr(1);
    for (char t : m.types) {
        Arg a;
        a.type = t;
        uint32_t v = 0, w = 0;
        switch (t) {
            case 'i':
                if (!get32(d, p, end, v)) { err = "message too short"; return false; }
                a.i = static_cast<int32_t>(v);
                break;
            case 'f': {
                if (!get32(d, p, end, v)) { err = "message too short"; return false; }
                float f;
                std::memcpy(&f, &v, 4);
                a.f = f;
                break;
            }
            case 'h':
                if (!get32(d, p, end, v) || !get32(d, p, end, w)) { err = "message too short"; return false; }
                a.i = static_cast<int64_t>(static_cast<uint64_t>(v) << 32 | w);
                break;
            case 'd': {
                if (!get32(d, p, end, v) || !get32(d, p, end, w)) { err = "message too short"; return false; }
                const uint64_t bits = static_cast<uint64_t>(v) << 32 | w;
                double x;
                std::memcpy(&x, &bits, 8);
                a.f = x;
                break;
            }
            case 's':
            case 'S':
                if (!getString(d, p, end, a.s)) { err = "broken OSC string"; return false; }
                a.type = 's';
                break;
            case 'b':
                if (!get32(d, p, end, v) || p + v > end) { err = "broken OSC blob"; return false; }
                a.s = d.substr(p, v);
                p = (p + v + 3) & ~static_cast<std::size_t>(3);
                if (p > end) { err = "broken OSC blob"; return false; }
                break;
            case 'T': case 'F': case 'N': case 'I':
                break;
            default:
                err = std::string("OSC type '") + t + "' is not supported";
                return false;
        }
        m.args.push_back(std::move(a));
    }
    out.push_back(std::move(m));
    return true;
}

} // namespace

bool encode(const Message& m, std::string& out, std::string& err)
{
    out.clear();
    if (m.address.empty() || m.address[0] != '/' || m.address.find('\0') != std::string::npos) {
        err = "an OSC address starts with /";
        return false;
    }
    if (m.args.size() != m.types.size()) { err = "one value per type"; return false; }
    putString(out, m.address);
    putString(out, "," + m.types);
    for (std::size_t k = 0; k < m.types.size(); ++k) {
        const Arg& a = m.args[k];
        switch (m.types[k]) {
            case 'i': put32(out, static_cast<uint32_t>(static_cast<int32_t>(a.i))); break;
            case 'h': put64(out, static_cast<uint64_t>(a.i)); break;
            case 'f': {
                const float f = static_cast<float>(a.f);
                uint32_t v;
                std::memcpy(&v, &f, 4);
                put32(out, v);
                break;
            }
            case 'd': {
                uint64_t v;
                std::memcpy(&v, &a.f, 8);
                put64(out, v);
                break;
            }
            case 's':
                if (a.s.find('\0') != std::string::npos) { err = "an OSC string has no zero byte"; return false; }
                putString(out, a.s);
                break;
            case 'b':
                put32(out, static_cast<uint32_t>(a.s.size()));
                out += a.s;
                pad4(out);
                break;
            case 'T': case 'F': case 'N':
                break;
            default:
                err = std::string("OSC type '") + m.types[k] + "' is not supported (i f s b T F N h d)";
                return false;
        }
    }
    return true;
}

bool decode(const std::string& data, std::vector<Message>& out, std::string& err)
{
    out.clear();
    if (data.empty() || data.size() % 4) { err = "an OSC packet is a multiple of 4 bytes"; return false; }
    return decodeAt(data, 0, data.size(), 0, out, err);
}

} // namespace orc::ext::osc
