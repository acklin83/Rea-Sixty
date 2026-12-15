//
// src/HuiLayer.h against the bytes of theageman's HUI description (2010) and the
// host side in Cakewalk's Control Surface SDK: ping, LEDs by zone and port, keys,
// faders, V-Pots, rings, meters, the displays.

#include "HuiLayer.h"

#include <cstdio>

static int g_fail = 0;
#define EXPECT(cond) do { if (!(cond)) { \
    std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); ++g_fail; } } while (0)

using hui::Bytes;

// Bytes as the DAW sends them, split into whole messages as the ports would.
static std::vector<Bytes> feed(hui::Shadow& S, const Bytes& in, int64_t now = 1000)
{
    mcu::Parser p;
    std::vector<Bytes> msgs, reply;
    p.feed(in.data(), in.size(), msgs);
    for (const auto& m : msgs) hui::apply(S, m, now, reply);
    return reply;
}

int main()
{
    // ---- ping ----------------------------------------------------------------------
    {
        hui::Shadow S;
        EXPECT(!S.online);
        const auto r = feed(S, { 0x90, 0x00, 0x00 }, 5000);
        EXPECT(r.size() == 1 && r[0] == (Bytes{ 0x90, 0x00, 0x7F }));
        EXPECT(S.online && S.pingMs == 5000);
        EXPECT(!hui::timedOut(S, 5000 + hui::kOfflineMs));
        EXPECT(hui::timedOut(S, 5000 + hui::kOfflineMs + 1));
        // A note that is not the ping answers nothing.
        EXPECT(feed(S, { 0x90, 0x01, 0x00 }).empty());
    }

    // ---- LEDs: zone, then port; running status --------------------------------------
    {
        hui::Shadow S;
        feed(S, { 0xB0, 0x0C, 0x04, 0xB0, 0x2C, 0x43 });            // strip 5 solo on
        EXPECT(S.lit(4, hui::port::Solo));
        feed(S, { 0xB0, 0x0C, 0x08, 0x2C, 0x40, 0x2C, 0x41, 0x2C, 0x42 });   // zone 8, ports 0-2
        EXPECT(S.lit(8, 0) && S.lit(8, 1) && S.lit(8, 2) && !S.lit(8, 3));
        feed(S, { 0xB0, 0x2C, 0x01 });                              // still zone 8: port 1 off
        EXPECT(S.lit(8, 0) && !S.lit(8, 1));
        feed(S, { 0xB0, 0x0C, 0x0E, 0xB0, 0x2C, 0x44 });            // play
        EXPECT(S.lit(hui::zone::Transport, 4));
        EXPECT(!S.lit(-1, 0) && !S.lit(0x1E, 0));
    }

    // ---- keys from the surface: always the pair, 0F then 2F ---------------------------
    {
        const auto k = hui::keyMsg(4, hui::port::Solo, true);
        EXPECT(k.size() == 2 && k[0] == (Bytes{ 0xB0, 0x0F, 0x04 }) && k[1] == (Bytes{ 0xB0, 0x2F, 0x43 }));
        const auto u = hui::keyMsg(4, hui::port::Solo, false);
        EXPECT(u.size() == 2 && u[1] == (Bytes{ 0xB0, 0x2F, 0x03 }));
        EXPECT(hui::keyPress(0x0E, 4).size() == 4);
        const auto t = hui::touchMsg(2, true);
        EXPECT(t[0] == (Bytes{ 0xB0, 0x0F, 0x02 }) && t[1] == (Bytes{ 0xB0, 0x2F, 0x40 }));
    }

    // ---- faders ---------------------------------------------------------------------
    {
        const auto f = hui::faderMsg(3, 0x3FFF);
        EXPECT(f.size() == 2 && f[0] == (Bytes{ 0xB0, 0x03, 0x7F }) && f[1] == (Bytes{ 0xB0, 0x23, 0x7F }));
        EXPECT(hui::faderMsg(0, 99999)[0][2] == 0x7F && hui::faderMsg(0, -5)[1][2] == 0x00);
        hui::Shadow S;
        feed(S, { 0xB0, 0x01, 0x40, 0x21, 0x10 });                   // running status
        EXPECT(S.faderKnown[1] && S.fader[1] == ((0x40 << 7) | 0x10));
        EXPECT(!S.faderKnown[0]);
    }

    // ---- V-Pots, jog, rings -----------------------------------------------------------
    {
        EXPECT(hui::relByte(3) == 0x43 && hui::relByte(-3) == 0x03);
        EXPECT(hui::relValue(0x43) == 3 && hui::relValue(0x03) == -3);
        EXPECT(hui::relByte(100) == 0x7F && hui::relByte(-100) == 0x3F);
        EXPECT(hui::vpotMsg(2, 1) == (Bytes{ 0xB0, 0x42, 0x41 }));
        EXPECT(hui::jogMsg(-2) == (Bytes{ 0xB0, 0x0D, 0x02 }));
        hui::Shadow S;
        feed(S, { 0xB0, 0x12, 0x06 });                               // strip 3: the centre dot
        EXPECT(S.ring[2] == 0x06);
        EXPECT(hui::panOfRing(0x06) == 0.5 && hui::panOfRing(0x01) == 0.0 && hui::panOfRing(0x0B) == 1.0);
        EXPECT(hui::panOfRing(0x46) == 0.5);                          // with the LED under the pot
        EXPECT(hui::panOfRing(0x16) < 0 && hui::panOfRing(0x00) < 0);
    }

    // ---- meters -----------------------------------------------------------------------
    {
        hui::Shadow S;
        feed(S, { 0xA0, 0x02, 0x0C, 0xA0, 0x02, 0x15 });               // strip 3: L clip, R -20
        EXPECT(S.meter[2][0] == 12 && S.meter[2][1] == 5);
        EXPECT(hui::meterDb(12) == 0 && hui::meterDb(5) == -20 && hui::meterDb(0) == -120);
    }

    // ---- displays ---------------------------------------------------------------------
    {
        hui::Shadow S;
        feed(S, { 0xF0, 0x00, 0x00, 0x66, 0x05, 0x00, 0x10, 0x01, 'K', 'i', 'c', 'k', 0xF7 });
        EXPECT(S.name[1] == "Kick");
        feed(S, { 0xF0, 0x00, 0x00, 0x66, 0x05, 0x00, 0x10, 0x08, 'P', 'a', 'n', ' ', 0xF7 });
        EXPECT(S.name[8] == "Pan ");
        // Another product id is not ours.
        feed(S, { 0xF0, 0x00, 0x00, 0x66, 0x14, 0x00, 0x10, 0x01, 'X', 'X', 'X', 'X', 0xF7 });
        EXPECT(S.name[1] == "Kick");
        // Two zones of the main display in one SysEx.
        Bytes m{ 0xF0, 0x00, 0x00, 0x66, 0x05, 0x00, 0x12, 0x00 };
        for (char c : std::string("0123456789")) m.push_back(static_cast<uint8_t>(c));
        m.push_back(0x07);
        for (char c : std::string("abcdefghij")) m.push_back(static_cast<uint8_t>(c));
        m.push_back(0xF7);
        feed(S, m);
        EXPECT(S.main.substr(0, 10) == "0123456789");
        EXPECT(S.main.substr(70, 10) == "abcdefghij");
        EXPECT(S.main.substr(10, 10) == "          ");
        EXPECT(hui::trimRight("Kick  ") == "Kick");
    }

    if (g_fail == 0) std::printf("test_hui_layer: ok\n");
    return g_fail == 0 ? 0 : 1;
}
