#pragma once
//
// ⇨ MIDI 1.0 BYTES AND UNIVERSAL MIDI PACKETS (ORC DAW Bridge plan, block H).
//
// Windows MIDI Services speaks UMP only: a virtual device sends and receives
// 32-bit words. MCU is MIDI 1.0 bytes, and McuClient (DawMcu.h) parses bytes. So
// the Windows ports (DawMidiWin.cpp) turn the DAW's packets into bytes and the
// client's bytes into packets, here, with no Windows in it: the tests run on
// every system.
//
// The packets used (MIDI 2.0 UMP spec, M2-104):
//   type 0x1  system common / real time, 32 bit   0x1G ss dd dd
//   type 0x2  MIDI 1.0 channel voice, 32 bit      0x2G ss dd dd
//   type 0x3  data (7-bit SysEx), 64 bit          0x3G Sn b0 b1 | b2 b3 b4 b5
//             S = 0 whole, 1 start, 2 continue, 3 end; n = bytes, 0-6, F0/F7 not counted
// Anything else (MIDI 2.0 voice, stream, flex data) has no MIDI 1.0 bytes here.

#include <cstddef>
#include <cstdint>
#include <vector>

namespace orc::daw::ump {

// Words per packet, from the message type in the top nibble.
inline int packetWords(std::uint32_t word0)
{
    switch (word0 >> 28) {
    case 0x0: case 0x1: case 0x2: case 0x6: case 0x7: return 1;
    case 0x3: case 0x4: case 0x8: case 0x9: case 0xA: return 2;
    case 0xB: case 0xC: return 3;
    default: return 4;   // 0x5, 0xD, 0xE, 0xF
    }
}

// Data bytes after a MIDI 1.0 status byte.
inline int dataBytes(std::uint8_t status)
{
    if (status < 0xF0) {
        const std::uint8_t hi = status & 0xF0;
        return (hi == 0xC0 || hi == 0xD0) ? 1 : 2;
    }
    switch (status) {
    case 0xF1: case 0xF3: return 1;
    case 0xF2: return 2;
    default: return 0;
    }
}

// One packet (its words) to MIDI 1.0 bytes, appended to `out`. A SysEx comes
// in pieces as the packets come: the start brings F0, the end F7; McuClient's
// parser joins a SysEx that arrives in several calls.
inline void toMidi1(const std::uint32_t* w, int n, std::vector<std::uint8_t>& out)
{
    if (n < 1) return;
    const std::uint32_t w0 = w[0];
    const int type = static_cast<int>(w0 >> 28);
    const std::uint8_t status = static_cast<std::uint8_t>((w0 >> 16) & 0xFF);
    if (type == 0x1 || type == 0x2) {
        if (status < 0x80) return;
        out.push_back(status);
        const int d = dataBytes(status);
        if (d >= 1) out.push_back(static_cast<std::uint8_t>((w0 >> 8) & 0x7F));
        if (d >= 2) out.push_back(static_cast<std::uint8_t>(w0 & 0x7F));
        return;
    }
    if (type == 0x3 && n >= 2) {
        const int form = static_cast<int>((w0 >> 20) & 0xF);
        int count = static_cast<int>((w0 >> 16) & 0xF);
        if (count > 6) count = 6;
        const std::uint8_t b[6] = {
            static_cast<std::uint8_t>((w0 >> 8) & 0x7F), static_cast<std::uint8_t>(w0 & 0x7F),
            static_cast<std::uint8_t>((w[1] >> 24) & 0x7F), static_cast<std::uint8_t>((w[1] >> 16) & 0x7F),
            static_cast<std::uint8_t>((w[1] >> 8) & 0x7F), static_cast<std::uint8_t>(w[1] & 0x7F),
        };
        if (form == 0 || form == 1) out.push_back(0xF0);
        out.insert(out.end(), b, b + count);
        if (form == 0 || form == 3) out.push_back(0xF7);
    }
}

// MIDI 1.0 bytes to packets on `group` (0-15), appended to `words`. Complete
// messages; running status is followed. A SysEx goes out in 64-bit packets of up
// to six bytes each.
inline void fromMidi1(const std::uint8_t* p, std::size_t n, std::uint8_t group, std::vector<std::uint32_t>& words)
{
    const std::uint32_t g = static_cast<std::uint32_t>(group & 0x0F) << 24;
    std::uint8_t running = 0;
    std::size_t i = 0;
    while (i < n) {
        std::uint8_t status = p[i];
        if (status == 0xF0) {
            std::size_t end = i + 1;
            while (end < n && p[end] != 0xF7) ++end;
            const std::size_t len = end - (i + 1);   // the bytes between F0 and F7
            const std::uint8_t* d = p + i + 1;
            std::size_t at = 0;
            do {
                const std::size_t take = len - at < 6 ? len - at : 6;
                const bool first = at == 0, last = at + take >= len;
                const std::uint32_t form = first && last ? 0u : first ? 1u : last ? 3u : 2u;
                std::uint8_t b[6] = { 0, 0, 0, 0, 0, 0 };
                for (std::size_t k = 0; k < take; ++k) b[k] = d[at + k] & 0x7F;
                words.push_back((0x3u << 28) | g | (form << 20) | (static_cast<std::uint32_t>(take) << 16)
                                | (static_cast<std::uint32_t>(b[0]) << 8) | b[1]);
                words.push_back((static_cast<std::uint32_t>(b[2]) << 24) | (static_cast<std::uint32_t>(b[3]) << 16)
                                | (static_cast<std::uint32_t>(b[4]) << 8) | b[5]);
                at += take;
            } while (at < len);
            i = end < n ? end + 1 : n;
            running = 0;
            continue;
        }
        if (status >= 0x80) {
            ++i;
            if (status < 0xF0) running = status;
            else if (status < 0xF8) running = 0;   // system common ends running status
        } else if (running) {
            status = running;   // a data byte under running status
        } else {
            ++i;                // a stray data byte
            continue;
        }
        const int d = dataBytes(status);
        if (i + static_cast<std::size_t>(d) > n) break;   // cut off: nothing to send
        const std::uint32_t d1 = d >= 1 ? (p[i] & 0x7Fu) : 0u;
        const std::uint32_t d2 = d >= 2 ? (p[i + 1] & 0x7Fu) : 0u;
        i += static_cast<std::size_t>(d);
        const std::uint32_t type = status >= 0xF0 ? 0x1u : 0x2u;
        words.push_back((type << 28) | g | (static_cast<std::uint32_t>(status) << 16) | (d1 << 8) | d2);
    }
}

} // namespace orc::daw::ump
