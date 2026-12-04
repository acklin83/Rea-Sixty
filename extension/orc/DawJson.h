#pragma once
//
// One JSON string literal for the DAW bridge's protocol, ASCII only: anything at
// or above 0x80 as \u (UTF-8 decoded, surrogate pairs above the BMP, a broken
// sequence as U+FFFD), control characters escaped. Header only, so a client
// like tools/daw_sim needs nothing else of ORC.

#include <cstdio>
#include <string>

namespace orc::daw {

// ⛔ plain snprintf, never std::snprintf: WDL (wdlcstring.h) makes it a macro on
// Windows, and std::WDL_snprintf does not exist (CI 04.12.2026).
inline std::string jsonString(const std::string& utf8)
{
    std::string o = "\"";
    const auto* p = reinterpret_cast<const unsigned char*>(utf8.data());
    const auto* e = p + utf8.size();
    auto hex4 = [&o](unsigned v) {
        char b[8];
        snprintf(b, sizeof(b), "\\u%04x", v & 0xFFFFu);
        o += b;
    };
    while (p < e) {
        unsigned c = *p++;
        if (c < 0x80) {
            if (c == '"')       o += "\\\"";
            else if (c == '\\') o += "\\\\";
            else if (c == '\n') o += "\\n";
            else if (c == '\r') o += "\\r";
            else if (c == '\t') o += "\\t";
            else if (c < 0x20)  hex4(c);
            else                o += static_cast<char>(c);
            continue;
        }
        // UTF-8 to a code point; a broken sequence becomes U+FFFD.
        int more = (c >= 0xF0 && c < 0xF8) ? 3 : (c >= 0xE0) ? 2 : (c >= 0xC0) ? 1 : -1;
        unsigned cp = more == 3 ? (c & 0x07) : more == 2 ? (c & 0x0F) : (c & 0x1F);
        bool ok = more > 0 && e - p >= more;
        for (int i = 0; ok && i < more; ++i) {
            if ((p[i] & 0xC0) != 0x80) ok = false;
            else cp = (cp << 6) | (p[i] & 0x3F);
        }
        if (!ok) { hex4(0xFFFD); continue; }
        p += more;
        if (cp >= 0x10000) {
            cp -= 0x10000;
            hex4(0xD800 + (cp >> 10));
            hex4(0xDC00 + (cp & 0x3FF));
        } else {
            hex4(cp);
        }
    }
    return o + "\"";
}

} // namespace orc::daw
