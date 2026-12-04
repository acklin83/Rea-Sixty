// The UC1 on TotalMix (orc/Uc1Rme.h; ORC DAW Bridge plan, block U-2, table
// approved by Frank 04.12.2026). Pins the table against RmeStrip's catalogue, so
// a renamed parameter id cannot leave a UC1 knob silently dark, and pins the
// approved choices themselves (what is dark, what the bus-comp row drives).

#include "RmeStrip.h"
#include "UC1Protocol.h"
#include "Uc1Leds.h"
#include "Uc1Rme.h"

#include <chrono>
#include <cstdio>
#include <set>
#include <string>

namespace rmes = reasixty::rme::strip;
namespace k    = uc1::knob;
namespace b    = uc1::button;
using orc::uc1rme::Kind;

static int g_fail = 0;
#define EXPECT(cond) do { if (!(cond)) { \
    std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); ++g_fail; } } while (0)

int main()
{
    // Every mapped knob names a parameter TotalMix' catalogue has.
    std::set<std::string> params;
    for (int id = 0; id < 0x20; ++id) {
        const auto m = orc::uc1rme::knob(static_cast<std::uint8_t>(id));
        if (!m.param) continue;
        EXPECT(rmes::find(m.param) != nullptr);
        EXPECT(params.insert(m.param).second);   // no parameter on two knobs
    }
    EXPECT(params.size() == 20);

    // The approved table, 04.12.2026.
    EXPECT(std::string(orc::uc1rme::knob(k::kCSHfGain).param) == "b3gain");
    EXPECT(std::string(orc::uc1rme::knob(k::kCSHmfQ).param) == "b2q");
    // LMF is band 1, it has a Q (Frank 04.12.2026 after the first test; LF first).
    EXPECT(std::string(orc::uc1rme::knob(k::kCSLmfFreq).param) == "b1freq");
    EXPECT(std::string(orc::uc1rme::knob(k::kCSLmfGain).param) == "b1gain");
    EXPECT(std::string(orc::uc1rme::knob(k::kCSLmfQ).param) == "b1q");
    EXPECT(std::string(orc::uc1rme::knob(k::kCSHighPass).param) == "lc_freq");
    EXPECT(std::string(orc::uc1rme::knob(k::kCSInputTrim).param) == "gain");
    // The bus-comp row is the channel's compressor, read out in the BC zone.
    EXPECT(std::string(orc::uc1rme::knob(k::kBCAttack).param) == "attack" && orc::uc1rme::knob(k::kBCAttack).busComp);
    EXPECT(std::string(orc::uc1rme::knob(k::kBCMakeup).param) == "dyngain");
    EXPECT(std::string(orc::uc1rme::knob(k::kBCThreshold).param) == "compthres");
    // The channel strip's compressor is AutoLevel, the gate the expander.
    EXPECT(std::string(orc::uc1rme::knob(k::kCSCompThreshold).param) == "headroom");
    EXPECT(std::string(orc::uc1rme::knob(k::kCSCompRatio).param) == "maxgain");
    EXPECT(std::string(orc::uc1rme::knob(k::kCSCompRelease).param) == "risetime");
    EXPECT(std::string(orc::uc1rme::knob(k::kCSGateThreshold).param) == "expthres");
    EXPECT(std::string(orc::uc1rme::knob(k::kCSGateRange).param) == "expratio");
    EXPECT(!orc::uc1rme::knob(k::kCSCompThreshold).busComp);
    // Dark: LPF, LF, gate hold and release, output, SC HPF, mix.
    for (std::uint8_t id : { k::kCSLowPass, k::kCSLfGain, k::kCSLfFreq, k::kCSGateHold,
                             k::kCSGateRelease, k::kBCScHpf, k::kBCMix })
        EXPECT(orc::uc1rme::knob(id).param == nullptr && !orc::uc1rme::knob(id).level);
    // The output pot is the channel's fader (Frank 04.12.2026).
    EXPECT(orc::uc1rme::knob(k::kCSFaderLevel).level && orc::uc1rme::knob(k::kCSFaderLevel).param == nullptr);
    // The two encoders are the surface's, not a parameter's.
    EXPECT(orc::uc1rme::knob(k::kChannelEncoder).param == nullptr);
    EXPECT(orc::uc1rme::knob(k::kBcEncoder).param == nullptr);

    // Keys: every toggle names a catalogue parameter; every lamp key has a cell.
    for (std::uint8_t id : orc::uc1rme::kLampKeys) {
        const auto key = orc::uc1rme::key(id);
        EXPECT(key.lamp && uc1::cellForButton(id).cell != 0);
        if (key.kind == Kind::Toggle || key.kind == Kind::Shelf) EXPECT(key.param && rmes::find(key.param));
    }
    EXPECT(std::string(orc::uc1rme::key(b::kEqType).param) == "lc_on");
    EXPECT(std::string(orc::uc1rme::key(b::kChannelIn).param) == "48v");
    EXPECT(std::string(orc::uc1rme::key(b::kExpand).param) == "al_on");
    EXPECT(std::string(orc::uc1rme::key(b::kBusCompIn).param) == "dyn_on");
    EXPECT(orc::uc1rme::key(b::kHfBell).kind == Kind::Shelf && std::string(orc::uc1rme::key(b::kHfBell).param) == "b3type");
    EXPECT(orc::uc1rme::key(b::kPresets).kind == Kind::Presets);
    EXPECT(orc::uc1rme::key(b::kSecEncPush).kind == Kind::EncPush);
    EXPECT(orc::uc1rme::key(b::kPeak).kind == Kind::None);
    EXPECT(orc::uc1rme::key(b::kScListen).kind == Kind::None);

    // The lamps, byte for byte what Rea-Sixty's pushButtonLed_ sent before the
    // rules moved to Uc1Leds.h (memory uc1-button-led-invariants).
    {
        auto cks = [](std::vector<std::uint8_t> f) { std::uint8_t c = 0; for (size_t i = 1; i < f.size(); ++i) c += f[i]; f.push_back(c); return f; };
        // EQ group: selection + brightness, role byte 0x00.
        auto eq = uc1::buttonLedFrames(b::kEqIn, true, false);
        EXPECT(eq.size() == 2);
        EXPECT(eq[0] == cks({0xFF, 0x13, 0x04, 0x01, 0x50, 0x00, 0x01}));
        EXPECT(eq[1] == cks({0xFF, 0x13, 0x04, 0x02, 0x50, 0x00, 0xFF}));
        // Dyn group: the same pair on role byte 0x01.
        auto dyn = uc1::buttonLedFrames(b::kDynIn, true, false);
        EXPECT(dyn.size() == 2 && dyn[0] == cks({0xFF, 0x13, 0x04, 0x01, 0x5B, 0x01, 0x01}));
        EXPECT(dyn[1] == cks({0xFF, 0x13, 0x04, 0x02, 0x5B, 0x01, 0xFF}));
        // SOLO: one frame, bank 0x01, 0x01 for on.
        auto solo = uc1::buttonLedFrames(b::kSolo, true, false);
        EXPECT(solo.size() == 1 && solo[0] == cks({0xFF, 0x13, 0x04, 0x01, 0x97, 0x01, 0x01}));
        EXPECT(uc1::buttonLedFrames(b::kSolo, false, false)[0] == cks({0xFF, 0x13, 0x04, 0x01, 0x97, 0x01, 0x00}));
        // FINE: its own cell, 0xFF.
        auto fine = uc1::buttonLedFrames(b::kFine, true, false);
        EXPECT(fine.size() == 1 && fine[0] == cks({0xFF, 0x13, 0x04, 0x02, 0x95, 0x01, 0xFF}));
        // A key without a lamp: nothing.
        EXPECT(uc1::buttonLedFrames(b::kPresets, true, false).empty());

        // A ring: HPF (Position, role 0x00) at the top lights its last cell.
        std::vector<std::uint16_t> cache;
        auto hpf = uc1::ringFrames(k::kCSHighPass, 1.0, false, cache);
        EXPECT(hpf.size() == 22);   // first paint: every cell, two frames each
        EXPECT(hpf[20] == cks({0xFF, 0x13, 0x04, 0x01, 0x94, 0x00, 0x01}));
        EXPECT(hpf[21] == cks({0xFF, 0x13, 0x04, 0x02, 0x94, 0x00, 0xFF}));
        EXPECT(uc1::ringFrames(k::kCSHighPass, 1.0, false, cache).empty());   // unchanged: nothing
        auto moved = uc1::ringFrames(k::kCSHighPass, 0.0, false, cache);
        EXPECT(moved.size() == 4);   // the old dot off, the new one on
        // A Dyn pot answers on role byte 0x01.
        std::vector<std::uint16_t> c2;
        auto thr = uc1::ringFrames(k::kCSCompThreshold, 0.0, false, c2);
        EXPECT(!thr.empty() && thr[0][5] == 0x01);
        // Clear: every cell dark once, then nothing.
        EXPECT(uc1::ringClearFrames(k::kCSHighPass, cache).size() == 2);   // only the lit cell changes
        EXPECT(uc1::ringClearFrames(k::kCSHighPass, cache).empty());
    }

    // The I/O meters (Uc1Leds.h, out of Rea-Sixty's pushCsVu): input cells from
    // 0xA0 on role byte 0x00, output from 0x18 on 0x01; -18 dBFS lights 8 LEDs.
    {
        std::uint8_t l[16], r[16];
        for (int i = 0; i < 16; ++i) l[i] = r[i] = uc1::kIoMeterUnknown;
        auto in = uc1::ioMeterFrames(false, -18.f, -150.f, l, r);
        EXPECT(in.size() == 32);   // first paint: every cell
        int lit = 0;
        for (int i = 0; i < 16; ++i) lit += l[i];
        EXPECT(lit == 8);
        EXPECT(in[0][4] == 0xA0 && in[0][5] == 0x00 && in[0][6] == 0x01);   // LED 0 left, lit
        EXPECT(uc1::ioMeterFrames(false, -18.f, -150.f, l, r).empty());
        std::uint8_t ol[16], orr[16];
        for (int i = 0; i < 16; ++i) ol[i] = orr[i] = uc1::kIoMeterUnknown;
        auto out = uc1::ioMeterFrames(true, -150.f, -150.f, ol, orr);
        EXPECT(out[0][4] == 0x18 && out[0][5] == 0x01 && out[0][6] == 0x00);
    }

    // The readout the UC1 shows (moved to UC1Protocol.h, shared with Rea-Sixty).
    EXPECT(uc1::formatReadout("Gain 3", "+3.5 dB") == "Gain 3          +3.5 dB");
    EXPECT(uc1::formatReadout("A label longer than sixteen", "1") == "A label longer t1");

    // Counts to detents for the two encoders (uc1::stepDetents): 3 counts = 1
    // step, the 4th of a long click is left over, a turn back starts afresh.
    {
        int acc = 0;
        std::chrono::steady_clock::time_point last{};
        EXPECT(uc1::stepDetents(acc, last, 1) == 0);
        EXPECT(uc1::stepDetents(acc, last, 1) == 0);
        EXPECT(uc1::stepDetents(acc, last, 1) == 1);
        EXPECT(uc1::stepDetents(acc, last, 1) == 0 && acc == 1);
        EXPECT(uc1::stepDetents(acc, last, -3) == -1 && acc == 0);   // direction change cleared the 1
        EXPECT(uc1::stepDetents(acc, last, 7) == 2 && acc == 1);
    }

    if (g_fail) { std::printf("%d failure(s)\n", g_fail); return 1; }
    std::printf("uc1_rme: all passed\n");
    return 0;
}
