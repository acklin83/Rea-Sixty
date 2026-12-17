#pragma once
//
// ⇨ A FACE ON THE UF8 IN SOFTWARE (tools/ext_sim, tests/test_ext_face). What
// Uf8Surface::paint_ does with a face each pass, the strips, the rings, the colour
// bars and the meters, through the same painter (Uf8Strips.h) into a Uf8Sim
// instead of a device. Header only, for tools and tests; ORC itself paints in
// Uf8Surface.
//
// What it leaves out: the global lamps (LAYER, the user's keys), the CHANNEL
// encoder, sleep. Those are the surface's, not the face's.

#include "ExtUf8Face.h"
#include "Uf8Faces.h"
#include "Uf8Sim.h"
#include "Uf8Strips.h"

#include <array>
#include <string>

namespace orc {

struct Uf8SimPaint {
    uf8sim::Uf8 sim;
    std::array<bool, 8> touched{};

    Uf8SimPaint() { reset(); }

    void reset()
    {
        for (int s = 0; s < 8; ++s) {
            cUpper[s] = cCs[s] = cChan[s] = cFt[s] = cFu[s] = cVl[s] = cSl[s] = std::string(1, '\x01');
            cTop[s] = -1; cTopRgb[s] = 0; cSel[s] = cCut[s] = cSolo[s] = -1; cPb[s] = 0xFFFF;
            engaged[s] = false;
        }
        ringInit = false;
        cColour.fill(-1);
        cVu.fill(0xFF);
    }

    // `over`: the overlays' cells over the face's frame (plan 19, F1), as Uf8Surface.
    void paint(Uf8Face& face, const Uf8OverMap* over = nullptr)
    {
        Uf8FaceFrame fr;
        face.frame(fr);
        if (over) applyOverMap(*over, fr);
        std::array<std::uint16_t, 8> bar{};
        std::array<std::uint8_t, 8>  mode{};
        auto send = [this](std::vector<std::uint8_t> f) { sim.feed(f); };
        auto leds = [this](uf8::LedColourFrames f) {
            if (!f.ff38.empty())   sim.feed(f.ff38);
            if (!f.ff39.empty())   sim.feed(f.ff39);
            if (!f.legacy.empty()) sim.feed(f.legacy);
        };
        for (int s = 0; s < 8; ++s) {
            const auto& v = fr.views[static_cast<size_t>(s)];
            uf8strips::forgetTopKeyOnColour(cTop[s], cTopRgb[s], v);
            uf8strips::forgetLedOnColour(cSel[s], cSelRgb[s], v.selRgb);
            uf8strips::forgetLedOnColour(cCut[s], cCutRgb[s], v.cutRgb);
            uf8strips::forgetLedOnColour(cSolo[s], cSoloRgb[s], v.soloRgb);
            uf8strips::paintStrip(
                uf8strips::Cells{ cUpper[s], cCs[s], cChan[s], cFt[s], cFu[s], cVl[s], cSl[s],
                                  cTop[s], cSel[s], cCut[s], cSolo[s], cPb[s] },
                v, static_cast<std::uint8_t>(s), touched[static_cast<size_t>(s)], engaged[s], send, leds);
            bar[static_cast<size_t>(s)]  = v.ring;
            mode[static_cast<size_t>(s)] = v.ringMode;
        }
        uf8strips::paintRings(cBar, cMode, ringInit, bar, mode, send);
        ringInit = true;
        if (fr.colour != cColour) {
            cColour = fr.colour;
            std::array<std::uint8_t, 8> pal{};
            for (int s = 0; s < 8; ++s) pal[static_cast<size_t>(s)] = static_cast<std::uint8_t>(fr.colour[static_cast<size_t>(s)]);
            sim.feed(uf8::buildColorCommand(pal));
        }
        if (fr.vu != cVu) {
            cVu = fr.vu;
            auto f = uf8::buildVuMeter(fr.vu);
            sim.feed(f[0]);
            sim.feed(f[1]);
        }
        colour = fr.colour;
        grComp = fr.grComp;
        grGate = fr.grGate;
    }

    std::array<int, 8> colour{};   // the bars' palette index, as last painted
    std::array<std::uint8_t, 8> grComp{}, grGate{};   // the GR rows' bytes, as last painted

  private:
    std::string   cUpper[8], cCs[8], cChan[8], cFt[8], cFu[8], cVl[8], cSl[8];
    std::int32_t  cTop[8]{};
    std::uint32_t cTopRgb[8]{};
    std::int8_t   cSel[8]{}, cCut[8]{}, cSolo[8]{};
    std::uint32_t cSelRgb[8]{}, cCutRgb[8]{}, cSoloRgb[8]{};
    std::uint16_t cPb[8]{};
    bool          engaged[8]{};
    std::uint16_t cBar[8]{};
    std::uint8_t  cMode[8]{};
    bool          ringInit = false;
    std::array<int, 8>           cColour{};
    std::array<std::uint8_t, 16> cVu{};
};

} // namespace orc
