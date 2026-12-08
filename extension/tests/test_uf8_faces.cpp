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
#include "DynaMountManager.h"
#include "HueManager.h"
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
    auto hue  = orc::makeHueFace(ctx);
    auto dyna = orc::makeDynaFace(ctx);

    // ── DynaMount: one stand, the old paintMode_ cells ───────────────────────
    {
        auto& dm = uf8::dynamount::manager();
        dm.setMount(0, true, "Kick In", "10.0.0.3", 1);
        uf8::dynamount::Calibration cal;
        cal.hMin = 10; cal.hMax = 90; cal.vMin = 0; cal.vMax = 100; cal.valid = true;
        dm.setCalibration(0, cal);
        dm.setTargets(0, /*h*/30, /*r*/90, /*v*/40, false);

        const int s0 = [&] { for (int s = 0; s < 8; ++s) if (dm.mountForStrip(s) == 0) return s; return -1; }();
        EXPECT(s0 >= 0);

        orc::Uf8FaceFrame fr;
        dyna->frame(fr);
        const auto& v = fr.views[static_cast<size_t>(s0)];
        const auto  c = uf8modes::dyna(dm, 0, false, false, 0.0);
        EXPECT(v.upper == "Kick In" && v.upper == c.upper);
        EXPECT(v.csType == "DYNA");
        EXPECT(v.faderText == "X40");
        EXPECT(v.valueLine == c.valueLine);
        EXPECT(v.faderUnit.empty());
        EXPECT(v.drive);
        EXPECT(v.ringMode == 0x01);
        EXPECT(v.ring == uf8::vpotPosUnipolar(c.ring));
        const std::uint32_t rgb = uf8modes::dynaRgb(dm, 0);
        EXPECT(fr.colour[static_cast<size_t>(s0)] == (rgb == 0 ? 0 : uf8::quantize(rgb)));
        for (int s = 0; s < 8; ++s) {
            if (s == s0) continue;
            EXPECT(fr.views[static_cast<size_t>(s)].ringMode == 0x03);   // no stand: dark
            EXPECT(fr.views[static_cast<size_t>(s)].upper.empty());
            EXPECT(fr.colour[static_cast<size_t>(s)] == 0);
        }
        for (auto b : fr.vu) EXPECT(b == 0);

        // FLIP: the fader is the distance.
        flip.store(true);
        dyna->frame(fr);
        EXPECT(fr.views[static_cast<size_t>(s0)].faderText == "Y30");
        flip.store(false);

        // Under the hand the readout follows the fader; nothing is sent until the
        // release, and leaving the mode drops it.
        dyna->faderMoved(s0, 0.25);
        dyna->frame(fr);
        EXPECT(fr.views[static_cast<size_t>(s0)].faderText == "X25");
        dyna->leave();
        dyna->frame(fr);
        EXPECT(fr.views[static_cast<size_t>(s0)].faderText == "X40");

        // A strip without a stand takes no fader.
        const int sEmpty = (s0 + 1) % 8;
        dyna->faderMoved(sEmpty, 0.9);
        dyna->frame(fr);
        EXPECT(fr.views[static_cast<size_t>(sEmpty)].faderText.empty());
    }

    // ── Hue: one lamp ────────────────────────────────────────────────────────
    {
        auto& hm = uf8::hue::manager();
        uf8::hue::SlotConfig lamp;
        lamp.enabled = true; lamp.label = "Desk"; lamp.kind = uf8::hue::TargetKind::Light;
        lamp.rid = "abc";
        hm.setSlot(0, lamp);
        const int s0 = [&] { for (int s = 0; s < 8; ++s) if (hm.slotForStrip(s) == 0) return s; return -1; }();
        EXPECT(s0 >= 0);

        orc::Uf8FaceFrame fr;
        hue->frame(fr);
        const auto& v = fr.views[static_cast<size_t>(s0)];
        const auto  c = uf8modes::hue(hm, 0, false);
        EXPECT(v.upper == "Desk" && v.upper == c.upper);
        EXPECT(v.csType == "LAMP");
        EXPECT(v.faderText == "OFF");                        // nothing heard from the bridge
        EXPECT(v.ringMode == 0x01);
        EXPECT(v.drive);
    }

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
        orc::Uf8FaceLamps lt, lh, ld;
        tm->lamps(lt);
        hue->lamps(lh);
        dyna->lamps(ld);
        EXPECT(lt.panOffered);
        EXPECT(!lh.panOffered && !ld.panOffered);
        // The nav cross lights in TotalMix only (dark since the DAW bridge, 08.12.2026).
        EXPECT(lt.navOffered);
        EXPECT(!lh.navOffered && !ld.navOffered);
        for (int k = 0; k < 8; ++k) {
            EXPECT(lh.sendPlugin[static_cast<size_t>(k)].state == 0);
            EXPECT(ld.sendPlugin[static_cast<size_t>(k)].state == 0);
        }
        EXPECT(!lh.page.left && !lh.page.right && !lh.bank.left && !lh.bank.right);

        const int inUse = bnd::uf1SideCarBankInUseCount(bnd::kUf1SideCarSetRme);
        for (int b = 0; b < 6; ++b) {
            EXPECT(tm->bankKeyLamp(b) == (b >= inUse ? 0 : (b == scBank.load() ? 2 : 1)));
            EXPECT(hue->bankKeyLamp(b) == 0);
            EXPECT(dyna->bankKeyLamp(b) == 0);
        }
    }

    if (g_fail) { std::printf("%d failure(s)\n", g_fail); return 1; }
    std::printf("uf8_faces: all passed\n");
    return 0;
}
