#pragma once
//
// ⇨ HUI ON A DAW SLOT (ORC DAW Bridge plan, block F, stage 4). Pure logic: no
// ports, no device, no Bridge. orc/DawHui.cpp turns this into the Bridge's lines;
// tests/test_hui_layer.cpp is a table of what is below.
//
// What HUI puts on the wire, as read 15.12.2026 in theageman's "MACKIE HUI MIDI
// protocol" (2010, firmware 1.45) and checked against the host side in Cakewalk's
// Control Surface SDK (MIT, Surfaces/MackieControl/MackieControlXT.cpp):
//
//   Ping           DAW 90 00 00 about once a second, the surface answers 90 00 7F.
//                  Without a ping for ~2 s the surface is offline.
//   LED            DAW B0 0C zz (zone), B0 2C 4p on / 0p off, running status allowed
//   Key            surface B0 0F zz, B0 2F 4p press / 0p release, always both, no
//                  running status (theageman's summary table says 2C for a press;
//                  his text, his example and Cakewalk say 2F)
//   Fader          B0 0z hi, B0 2z lo (z 0-7, 14 bit); touch = zone z port 0
//   V-Pot turn     surface B0 4p vv, p 0-7 strips (8-B parameter pots, C scroll);
//                  vv > 40: +(vv-40), vv < 40: -vv
//   V-Pot ring     DAW B0 1y vv, y 0-7 strips; vv 01-0B a dot, 11-1B / 21-2B bars,
//                  31-36 a width, +40 the LED under the pot
//   Jog            surface B0 0D vv, as a V-Pot
//   Meter          DAW A0 0y sv, y strip, s 0 left / 1 right, v 0-C (below)
//   Text           DAW F0 00 00 66 05 00 10 yy c c c c F7: a strip's 4 characters
//                  (yy 0-7; 8 = the SELECT-ASSIGN display)
//                  F0 00 00 66 05 00 12 zz c×10 [zz c×10 ...] F7: the 2×40 main
//                  display in 8 zones of 10
//                  F0 00 00 66 05 00 11 d0 [d1 ...] F7: the time code, rightmost first
//
// A strip's zone (0-7) and its ports: 0 fader touch, 1 select, 2 mute, 3 solo,
// 4 auto, 5 v-sel, 6 insert, 7 rec/rdy. ⚠ The sources differ on 4 and 5: Cakewalk
// reads a press on port 4 as the V-Pot's push but lights V-Sel on port 5;
// theageman has 4 auto, 5 v-sel. Taken: theageman.

#include "McuLayer.h"   // mcu::Parser (running status, SysEx), mcu::Bytes

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace hui {

using Bytes = mcu::Bytes;

constexpr int kStrips = 8;
constexpr int kZones  = 0x1E;   // 00..1D
constexpr int kPorts  = 8;
constexpr int kNameChars = 4;
constexpr int kMainChars = 80;  // 2 × 40, 8 zones of 10
constexpr int kFaderMax  = 0x3FFF;
constexpr int64_t kOfflineMs = 3000;   // ~2 s on the hardware; a little slack

// A strip's ports.
namespace port {
constexpr uint8_t Touch = 0, Select = 1, Mute = 2, Solo = 3, Auto = 4, VSel = 5, Insert = 6, RecRdy = 7;
}

// Zones and ports outside the strips that the Bridge's own events use.
namespace zone {
constexpr uint8_t Channel = 0x0A;     // 0 ◄ channel, 1 ◄ bank, 2 channel ►, 3 bank ►
constexpr uint8_t Assign1 = 0x0B;     // 2 pan, 3-7 send e..a
constexpr uint8_t Transport = 0x0E;   // 0 talkback, 1 rewind, 2 fast fwd, 3 stop, 4 play, 5 record
constexpr uint8_t Loop = 0x0F;        // 0 rtz, 1 end, 2 on line, 3 loop, 4 quick punch
}

// The meter's 13 steps as dB, the lower edge of each (theageman): 0 is below -60.
inline double meterDb(int v)
{
    static const double k[13] = { -120, -60, -50, -40, -30, -20, -14, -10, -8, -6, -4, -2, 0 };
    return (v >= 0 && v <= 12) ? k[v] : -120;
}

// A relative V-Pot or jog byte, and back.
inline uint8_t relByte(int delta)
{
    if (delta > 0x3F) delta = 0x3F;
    if (delta < -0x3F) delta = -0x3F;
    return delta >= 0 ? static_cast<uint8_t>(0x40 + delta) : static_cast<uint8_t>(-delta);
}
inline int relValue(uint8_t v)
{
    return v > 0x40 ? v - 0x40 : -static_cast<int>(v);
}

// ---- what the surface sends --------------------------------------------------

inline Bytes pingReply() { return { 0x90, 0x00, 0x7F }; }

// A key: the zone, then the port, pressed or let go. Always the pair.
inline std::vector<Bytes> keyMsg(uint8_t zoneId, uint8_t portId, bool down)
{
    return { Bytes{ 0xB0, 0x0F, static_cast<uint8_t>(zoneId & 0x7F) },
             Bytes{ 0xB0, 0x2F, static_cast<uint8_t>((down ? 0x40 : 0x00) | (portId & 0x07)) } };
}

// Pressed and let go.
inline std::vector<Bytes> keyPress(uint8_t zoneId, uint8_t portId)
{
    std::vector<Bytes> v = keyMsg(zoneId, portId, true);
    for (auto& m : keyMsg(zoneId, portId, false)) v.push_back(m);
    return v;
}

inline std::vector<Bytes> touchMsg(int strip, bool touched)
{
    return keyMsg(static_cast<uint8_t>(strip), port::Touch, touched);
}

// 0..0x3FFF, high byte first.
inline std::vector<Bytes> faderMsg(int strip, int value)
{
    if (value < 0) value = 0;
    if (value > kFaderMax) value = kFaderMax;
    return { Bytes{ 0xB0, static_cast<uint8_t>(strip & 0x07), static_cast<uint8_t>((value >> 7) & 0x7F) },
             Bytes{ 0xB0, static_cast<uint8_t>(0x20 | (strip & 0x07)), static_cast<uint8_t>(value & 0x7F) } };
}

inline Bytes vpotMsg(int pot, int delta)
{
    return { 0xB0, static_cast<uint8_t>(0x40 | (pot & 0x0F)), relByte(delta) };
}

inline Bytes jogMsg(int delta) { return { 0xB0, 0x0D, relByte(delta) }; }

// ---- the shadow: everything the DAW has said ----------------------------------

struct Shadow {
    bool    online = false;
    int64_t pingMs = 0;                                   // the last ping
    int     zone = -1;                                    // the DAW's selected zone
    std::array<std::array<bool, kPorts>, kZones> led{};
    std::array<int, kStrips> fader{};                     // 0..0x3FFF
    std::array<bool, kStrips> faderKnown{};
    std::array<int, kStrips> faderHi{};
    std::array<uint8_t, kStrips> ring{};                  // B0 1y value, 0 = dark
    std::array<std::string, kStrips + 1> name;            // 4 characters; [8] SELECT-ASSIGN
    std::string main = std::string(kMainChars, ' ');
    std::array<std::array<int, 2>, kStrips> meter{};      // 0..12, left and right

    void reset() { *this = Shadow{}; }

    bool lit(int zoneId, int portId) const
    {
        return zoneId >= 0 && zoneId < kZones && portId >= 0 && portId < kPorts
               && led[static_cast<size_t>(zoneId)][static_cast<size_t>(portId)];
    }
};

// The small displays' characters (theageman's table): 0x20-0x7E as ASCII, the rest
// (arrows, accented letters, °C) as a space here.
inline char smallChar(uint8_t c) { return (c >= 0x20 && c < 0x7F) ? static_cast<char>(c) : ' '; }

// The pan a ring shows: its dot, 1..11, as 0..1; -1 when the ring is no dot.
inline double panOfRing(uint8_t v)
{
    const int x = v & 0x3F;   // without the LED under the pot
    if (x >= 0x01 && x <= 0x0B) return (x - 1) / 10.0;
    return -1.0;
}

// One whole message from the DAW into the shadow; `reply` gets the ping's answer.
inline void apply(Shadow& S, const Bytes& m, int64_t nowMs, std::vector<Bytes>& reply)
{
    if (m.empty()) return;
    const uint8_t st = m[0];
    if (st == 0x90 && m.size() >= 3 && m[1] == 0x00 && m[2] == 0x00) {
        S.online = true;
        S.pingMs = nowMs;
        reply.push_back(pingReply());
        return;
    }
    if (st == 0xA0 && m.size() >= 3) {
        const int strip = m[1] & 0x0F;
        const int side = (m[2] >> 4) & 0x01;
        const int v = m[2] & 0x0F;
        if (strip < kStrips) S.meter[static_cast<size_t>(strip)][static_cast<size_t>(side)] = v > 12 ? 12 : v;
        return;
    }
    if (st == 0xB0 && m.size() >= 3) {
        const uint8_t cc = m[1], v = m[2];
        if (cc == 0x0C) { S.zone = v; return; }
        if (cc == 0x2C) {
            if (S.zone >= 0 && S.zone < kZones)
                S.led[static_cast<size_t>(S.zone)][v & 0x07] = (v & 0x40) != 0;
            return;
        }
        if (cc <= 0x07) {
            S.faderHi[cc] = v;
            S.fader[cc] = (v << 7);
            S.faderKnown[cc] = true;
            return;
        }
        if (cc >= 0x20 && cc <= 0x27) {
            const int s = cc - 0x20;
            S.fader[static_cast<size_t>(s)] = (S.faderHi[static_cast<size_t>(s)] << 7) | v;
            S.faderKnown[static_cast<size_t>(s)] = true;
            return;
        }
        if (cc >= 0x10 && cc <= 0x17) { S.ring[cc - 0x10] = v; return; }
        return;
    }
    // SysEx: F0 00 00 66 05 00 <cmd> ... F7
    if (st == 0xF0 && m.size() >= 8 && m[1] == 0x00 && m[2] == 0x00 && m[3] == 0x66 && m[4] == 0x05 && m[5] == 0x00) {
        const uint8_t cmd = m[6];
        const size_t end = m.size() - 1;   // the F7
        if (cmd == 0x10 && m.size() >= 8 + 4) {
            const int y = m[7];
            if (y >= 0 && y <= kStrips) {
                std::string t;
                for (size_t i = 8; i < 12 && i < end; ++i) t.push_back(smallChar(m[i]));
                S.name[static_cast<size_t>(y)] = t;
            }
        } else if (cmd == 0x12) {
            for (size_t i = 7; i < end; i += 11) {   // zone + 10 characters, repeated
                const int z = m[i];
                if (z < 0 || z > 7) break;
                for (int k = 0; k < 10 && i + 1 + static_cast<size_t>(k) < end; ++k)
                    S.main[static_cast<size_t>(z * 10 + k)] = smallChar(m[i + 1 + static_cast<size_t>(k)]);
            }
        }
    }
}

// The DAW stopped pinging: offline.
inline bool timedOut(const Shadow& S, int64_t nowMs)
{
    return S.online && nowMs - S.pingMs > kOfflineMs;
}

// The strip name without the spaces at the end.
inline std::string trimRight(std::string s)
{
    while (!s.empty() && s.back() == ' ') s.pop_back();
    return s;
}

} // namespace hui
