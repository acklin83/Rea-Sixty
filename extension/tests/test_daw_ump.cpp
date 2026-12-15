//
// orc/DawUmp.h: MIDI 1.0 bytes to Universal MIDI Packets and back, as the
// Windows ports of the DAW bridge use them. No Windows needed.

#include "DawUmp.h"

#include <cstdio>
#include <vector>

static int g_fail = 0;
#define EXPECT(cond) do { if (!(cond)) { \
    std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); ++g_fail; } } while (0)

using namespace orc::daw;
using Bytes = std::vector<std::uint8_t>;
using Words = std::vector<std::uint32_t>;

static Words pack(const Bytes& b, std::uint8_t group = 0)
{
    Words w;
    ump::fromMidi1(b.data(), b.size(), group, w);
    return w;
}

// Packet by packet, as the receive callback hands them over.
static Bytes unpack(const Words& w)
{
    Bytes out;
    std::size_t i = 0;
    while (i < w.size()) {
        const int n = ump::packetWords(w[i]);
        if (i + static_cast<std::size_t>(n) > w.size()) break;
        ump::toMidi1(w.data() + i, n, out);
        i += static_cast<std::size_t>(n);
    }
    return out;
}

int main()
{
    // ---- packet sizes -------------------------------------------------------------
    EXPECT(ump::packetWords(0x20903C7Fu) == 1);
    EXPECT(ump::packetWords(0x10F80000u) == 1);
    EXPECT(ump::packetWords(0x30060000u) == 2);
    EXPECT(ump::packetWords(0x40903C00u) == 2);
    EXPECT(ump::packetWords(0xF0000000u) == 4);

    // ---- channel voice ------------------------------------------------------------
    EXPECT(pack({ 0x90, 0x3C, 0x7F }) == Words{ 0x20903C7Fu });          // a key
    EXPECT(pack({ 0xE0, 0x00, 0x40 }) == Words{ 0x20E00040u });          // a fader
    EXPECT(pack({ 0xB0, 0x10, 0x41 }) == Words{ 0x20B01041u });          // a V-Pot
    EXPECT(pack({ 0xD0, 0x12 }) == Words{ 0x20D01200u });                // a meter
    EXPECT(pack({ 0x90, 0x3C, 0x7F }, 1) == Words{ 0x21903C7Fu });       // group 2
    // Running status: two notes, one status byte.
    EXPECT(pack({ 0x90, 0x3C, 0x7F, 0x3D, 0x00 }) == (Words{ 0x20903C7Fu, 0x20903D00u }));
    // Cut off: nothing half.
    EXPECT(pack({ 0x90, 0x3C }).empty());
    for (const Bytes& b : { Bytes{ 0x90, 0x3C, 0x7F }, Bytes{ 0xE7, 0x7F, 0x7F }, Bytes{ 0xD0, 0x12 },
                            Bytes{ 0xB0, 0x30, 0x01 } })
        EXPECT(unpack(pack(b)) == b);

    // ---- system -------------------------------------------------------------------
    EXPECT(pack({ 0xF8 }) == Words{ 0x10F80000u });
    EXPECT(unpack(Words{ 0x10F80000u }) == Bytes{ 0xF8 });

    // ---- SysEx --------------------------------------------------------------------
    // The MCU device query: five bytes, one whole packet.
    const Bytes query{ 0xF0, 0x00, 0x00, 0x66, 0x14, 0x00, 0xF7 };
    EXPECT(pack(query) == (Words{ 0x30050000u, 0x66140000u }));
    EXPECT(unpack(pack(query)) == query);
    // An LCD write of eleven bytes: start (6) and end (5).
    const Bytes lcd{ 0xF0, 0x00, 0x00, 0x66, 0x14, 0x12, 0x00, 'H', 'e', 'l', 'l', 'o', 0xF7 };
    const Words lw = pack(lcd);
    EXPECT(lw.size() == 4);
    EXPECT(lw.size() == 4 && (lw[0] >> 20) == 0x301 && ((lw[0] >> 16) & 0xF) == 6);
    EXPECT(lw.size() == 4 && (lw[2] >> 20) == 0x303 && ((lw[2] >> 16) & 0xF) == 5);
    EXPECT(unpack(lw) == lcd);
    // Twelve bytes: start and end, no continue. Thirteen: start, continue, end.
    Bytes twelve{ 0xF0 };
    for (int k = 0; k < 12; ++k) twelve.push_back(static_cast<std::uint8_t>(k));
    twelve.push_back(0xF7);
    EXPECT(pack(twelve).size() == 4);
    EXPECT(unpack(pack(twelve)) == twelve);
    Bytes thirteen{ 0xF0 };
    for (int k = 0; k < 13; ++k) thirteen.push_back(static_cast<std::uint8_t>(k));
    thirteen.push_back(0xF7);
    const Words tw = pack(thirteen);
    EXPECT(tw.size() == 6 && (tw[2] >> 20) == 0x302 && (tw[4] >> 20) == 0x303);
    EXPECT(unpack(tw) == thirteen);
    // An empty SysEx is one whole packet with no bytes.
    EXPECT(pack({ 0xF0, 0xF7 }) == (Words{ 0x30000000u, 0u }));
    EXPECT(unpack(pack({ 0xF0, 0xF7 })) == (Bytes{ 0xF0, 0xF7 }));
    // A note right after a SysEx.
    EXPECT(unpack(pack({ 0xF0, 0x01, 0xF7, 0x90, 0x3C, 0x7F })) == (Bytes{ 0xF0, 0x01, 0xF7, 0x90, 0x3C, 0x7F }));

    // ---- what has no MIDI 1.0 bytes ------------------------------------------------
    const Words m2{ 0x40903C00u, 0xFFFF0000u };   // a MIDI 2.0 note on
    EXPECT(unpack(m2).empty());

    if (g_fail == 0) std::printf("test_daw_ump: ok\n");
    return g_fail == 0 ? 0 : 1;
}
