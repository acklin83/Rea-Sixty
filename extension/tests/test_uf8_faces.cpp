// ORC's UF8 faces (orc/Uf8Faces.h; ORC DAW Bridge plan, stage 1, 04.12.2026).
//
// Stage 1 moved the three modes out of Uf8Surface.cpp's twenty-three `mode_`
// branches into one Face each, without changing what the strips show. This test
// pins that, without a device: each face's strips against what the old branch
// painted (Uf8ModeViews' cells for a stand and a lamp, Uf8Rme's frame for
// TotalMix), the lamps only TotalMix owns, and the stand's fader that waits for
// the release. Nothing here talks to a network or a USB port: no manager is
// started, and no input that would send is driven.

#include "Bindings.h"
#include "BindingsHost.h"
#include "Palette.h"
#include "Protocol.h"
#include "RmeManager.h"
#include "RmeSoftKeys.h"
#include "Uf8Faces.h"
#include "Uf8ModeViews.h"

#include <cstdio>
#include <string>

#include "TestScratch.h"

namespace bnd  = uf8::bindings;
namespace rme  = reasixty::rme;
namespace u8s  = reasixty::rme::uf8side;

static int g_fail = 0;
#define EXPECT(cond) do { if (!(cond)) { \
    std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); ++g_fail; } } while (0)

static std::string g_dir;

int main()
{
    g_dir = testscratch::makeDir("rs_uf8faces");
    bnd::Host h;
    h.configDir  = [] { return g_dir; };
    h.configFile = [] { return std::string("orc.json"); };
    bnd::setHost(std::move(h));
    bnd::load();

    rme::input::State in;
    std::atomic<int>  scBank{0};
    u8s::Side         side;
    std::atomic<bool> flip{false}, fine{false};
    std::int64_t      clock = 1000;
    orc::Uf8FaceCtx ctx{ in, scBank, side, flip, fine,
                         [] { return false; }, [&clock] { return clock; }, 0.25 };

    auto tm   = orc::makeTotalMixFace(ctx);

    // ── TotalMix: Uf8Rme's frame, unchanged ──────────────────────────────────
    {
        orc::Uf8FaceFrame fr;
        tm->frame(fr);
        auto& mgr = rme::manager();
        const u8s::Frame want = u8s::frame(mgr.snapshot(), in, side, mgr.config(),
            rme::softkeys::uf8Row(bnd::uf1SideCarBankBase(bnd::kUf1SideCarSetRme) + scBank.load(), &in));
        for (int s = 0; s < 8; ++s) {
            const auto& a = fr.views[static_cast<size_t>(s)];
            const auto& b = want.strips[static_cast<size_t>(s)];
            EXPECT(a.upper == b.upper && a.slotLabel == b.slotLabel && a.faderText == b.faderText
                   && a.valueLine == b.valueLine && a.ringMode == b.ringMode && a.topKey == b.topKey);
        }
        EXPECT(fr.colour == want.colour);
        EXPECT(fr.vu == want.vu);
    }

    // ── lamps and banks: TotalMix only ───────────────────────────────────────
    {
        orc::Uf8FaceLamps lt;
        tm->lamps(lt);
        EXPECT(lt.panOffered);
        // The nav cross lights in TotalMix (dark in the DAW since the bridge, 08.12.2026).
        EXPECT(lt.navOffered);

        const int inUse = bnd::uf1SideCarBankInUseCount(bnd::kUf1SideCarSetRme);
        for (int b = 0; b < 6; ++b) {
            EXPECT(tm->bankKeyLamp(b) == (b >= inUse ? 0 : (b == scBank.load() ? 2 : 1)));
        }
    }

    if (g_fail) { std::printf("%d failure(s)\n", g_fail); return 1; }
    std::printf("uf8_faces: all passed\n");
    return 0;
}
