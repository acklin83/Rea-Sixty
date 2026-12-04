// The UC1 on TotalMix (orc/Uc1Rme.h; ORC DAW Bridge plan, block U-2, table
// approved by Frank 04.12.2026). Pins the table against RmeStrip's catalogue, so
// a renamed parameter id cannot leave a UC1 knob silently dark, and pins the
// approved choices themselves (what is dark, what the bus-comp row drives).

#include "RmeStrip.h"
#include "UC1Protocol.h"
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
    EXPECT(params.size() == 19);

    // The approved table, 04.12.2026.
    EXPECT(std::string(orc::uc1rme::knob(k::kCSHfGain).param) == "b3gain");
    EXPECT(std::string(orc::uc1rme::knob(k::kCSHmfQ).param) == "b2q");
    EXPECT(std::string(orc::uc1rme::knob(k::kCSLfFreq).param) == "b1freq");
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
    // Dark: LPF, LMF, gate hold and release, output, SC HPF, mix.
    for (std::uint8_t id : { k::kCSLowPass, k::kCSLmfGain, k::kCSLmfFreq, k::kCSLmfQ, k::kCSGateHold,
                             k::kCSGateRelease, k::kCSFaderLevel, k::kBCScHpf, k::kBCMix })
        EXPECT(orc::uc1rme::knob(id).param == nullptr);
    // The two encoders are the surface's, not a parameter's.
    EXPECT(orc::uc1rme::knob(k::kChannelEncoder).param == nullptr);
    EXPECT(orc::uc1rme::knob(k::kBcEncoder).param == nullptr);

    // Keys: every toggle names a catalogue parameter; every lamp key has a cell.
    for (std::uint8_t id : orc::uc1rme::kLampKeys) {
        const auto key = orc::uc1rme::key(id);
        EXPECT(key.lamp && key.cell.cell != 0);
        if (key.kind == Kind::Toggle || key.kind == Kind::Shelf) EXPECT(key.param && rmes::find(key.param));
    }
    EXPECT(std::string(orc::uc1rme::key(b::kEqType).param) == "lc_on");
    EXPECT(std::string(orc::uc1rme::key(b::kChannelIn).param) == "48v");
    EXPECT(std::string(orc::uc1rme::key(b::kExpand).param) == "al_on");
    EXPECT(std::string(orc::uc1rme::key(b::kBusCompIn).param) == "dyn_on");
    EXPECT(orc::uc1rme::key(b::kHfBell).kind == Kind::Shelf && std::string(orc::uc1rme::key(b::kHfBell).param) == "b3type");
    EXPECT(orc::uc1rme::key(b::kPresets).kind == Kind::Presets);
    EXPECT(orc::uc1rme::key(b::kSecEncPush).kind == Kind::Confirm);
    EXPECT(orc::uc1rme::key(b::kPeak).kind == Kind::None);
    EXPECT(orc::uc1rme::key(b::kScListen).kind == Kind::None);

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
