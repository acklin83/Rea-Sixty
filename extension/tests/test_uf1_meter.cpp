// Unit tests for the UF1's meter screens (src/Uf1Meter), shared by Rea-Sixty
// and ORC since 2026-12-17 (plan 19, F5 (12)).
//
// Pinned here: the values the comments in Uf1Meter.cpp tie to a capture, so a
// drift in a table or a law shows up without a device.
//
#include "Uf1Meter.h"

#include <array>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

static int g_fail = 0;

static void check(bool ok, const char* what)
{
    if (!ok) { std::printf("FAIL: %s\n", what); ++g_fail; }
}

int main()
{
    // ── entry bursts: the layout selector, 0x0100 = {04, screen} ─────────────
    {
        const std::uint8_t want[4] = { 0x00, 0x01, 0x02, 0x05 };   // Loudness is 05
        for (int v = 0; v < 4; ++v) {
            bool found = false;
            for (const auto& f : uf1meter::screenBurst(v))
                if (f.addr == 0x0100)
                    found = f.payload.size() == 2 && f.payload[0] == 0x04 && f.payload[1] == want[v];
            check(found, "every burst selects the meter layout and its screen");
        }
    }

    // ── Overview bars: -20 dBFS read 108 / 109 / 89 on the wire on Non-Linear /
    //    K-20 / K-12 (cap110/111/113); the tables were rebuilt from the RMS bar
    //    and hold to ±2 (Uf1Meter.cpp). Silence is empty ────────────────────────
    auto near = [](int a, int b) { return a - b <= 2 && b - a <= 2; };
    check(near(uf1meter::barByte(-20.f, uf1meter::barScaleFor(0)), 108), "Non-Linear -20 dBFS ~ 108");
    check(near(uf1meter::barByte(-20.f, uf1meter::barScaleFor(4)), 109), "K-20 -20 dBFS ~ 109");
    check(near(uf1meter::barByte(-20.f, uf1meter::barScaleFor(6)), 89),  "K-12 -20 dBFS ~ 89");
    check(uf1meter::barByte(-20.f, uf1meter::barScaleFor(0)) != uf1meter::barByte(-20.f, uf1meter::barScaleFor(6)),
          "each Digital Type is its own scale");
    check(uf1meter::barByte(-120.f, uf1meter::barScaleFor(0)) == 0, "below the floor = empty");
    check(uf1meter::barByte(NAN, uf1meter::barScaleFor(0)) == 0, "NaN = empty");
    check(uf1meter::barScaleFor(99) == uf1meter::barScaleFor(0), "an unknown type is Non-Linear");

    // ── needles: VU rests at 4 and pins at 180; PPM mark 1 = 9 (cap88, cap94) ─
    check(uf1meter::vuByte(-40.f) == 4,  "VU below the dial rests at 4");
    check(uf1meter::vuByte(5.f) == 180,  "VU above the dial pins at 180");
    check(uf1meter::vuByte(0.f) == 134,  "0 VU = 134 (kVuScale[20])");
    check(uf1meter::ppmByte(1.f) == 9,   "PPM mark 1 = 9");
    check(uf1meter::ppmByte(7.f) == 173, "PPM mark 7 = 9 + 6 * 27.3");

    // ── RTA: 198 at -3 dBFS on 0 / -120 (cap90), 0 below the scale ────────────
    check(uf1meter::rtaByte(-3.f, 0.f, -120.f) == 198, "RTA -3 dBFS = 198");
    check(uf1meter::rtaByte(-130.f, 0.f, -120.f) == 0, "RTA below the scale = 0");
    {
        const auto ax = uf1meter::rtaAxis(0.f, -120.f);
        check(ax[0] == 0x00 && ax[1] == 0x78, "RTA axis 0 / -120 = 00 78 (the burst's own)");
        check(uf1meter::rtaBandFor(5000.0) == 25, "5.0 kHz = band 25 (cap108)");
        check(uf1meter::rtaBandFor(200.0) == 11,  "200 Hz = band 11 (cap108)");
        check(uf1meter::rtaBandFor(0.0) == 0,     "no frequency = no band");
        float b[31], h[31];
        for (int i = 0; i < 31; ++i) { b[i] = -3.f; h[i] = -130.f; }
        const auto fr = uf1meter::rtaFrame(b, h, 0.f, -120.f);
        check(fr[0] == 0x00 && fr[1] == 0x03 && fr[2] == 198 && fr[3] == 0, "RTA frame: 00 03, then level and hold");
    }

    // ── printed dB: one decimal, -inf, never -0.0 (cap76, cap110) ─────────────
    check(uf1meter::formatDb(-6.14f) == "-6.1", "-6.1");
    check(uf1meter::formatDb(-120.f) == "-inf", "-inf at -120");
    check(uf1meter::formatDb(-0.04f) == "0.0", "no -0.0");

    // ── readout rows ───────────────────────────────────────────────────────────
    {
        const auto r = uf1meter::readoutRow({ "-6.1", std::string(30, 'x'), "", "", "", "R" });
        check(r.size() == 150, "six fields of 25");
        check(r[0] == '-' && r[4] == 0 && r[25 + 24] == 'x' && r[125] == 'R', "fields cut and padded");
        std::array<uf1meter::LoudCell, 4> c{};
        c[0] = { "-23.0", "LUFS", "Integrated", 0x01 };
        const auto l = uf1meter::loudnessRow(c);
        check(l.size() == 100, "four cells of 25");
        check(l[0] == '-' && l[6] == 'L' && l[10] == 'I' && l[24] == 0x01, "value 6, unit 4, caption 14, style");
    }

    // ── goniometer: byte 0 is 02, the widgets ±48, two cells a byte ───────────
    {
        std::vector<float> raster(17113, 0.f);
        raster[0] = 1.f;      // cell 0: low nibble of byte 3
        raster[1] = 0.5f;     // cell 1: high nibble, 0.5 * 15 truncated = 7
        std::array<std::uint8_t, uf1meter::kDiamondBytes> img{};
        uf1meter::goniometerImage(raster, true, 1.f, true, -1.f, img);
        check(img[0] == 0x02, "byte 0 = 02");
        check(img[1] == 48 && img[2] == 208, "balance +1 = 48, correlation -1 = -48");
        check(img[3] == 0x7F, "two cells a byte, low first, truncated");
        check(uf1meter::gonioGeomFor(17113).ok, "17113 is a whole raster");
        std::vector<std::vector<std::uint8_t>> burst;
        uf1meter::appendImageChunks(img.data(), burst);
        check(burst.size() == 35, "35 chunk frames");
    }

    // ── loudness: the plot row and the tick labels ─────────────────────────────
    {
        check(uf1meter::loudY(-23.f, -23.0, 0) == 120, "the target sits at 120 on -18..+9");
        check(uf1meter::loudY(-150.f, -23.0, 0) == 0, "no value = off the plot");
        std::array<std::uint8_t, 313> byAge{};
        byAge[0] = 77; byAge[63] = 55; byAge[312] = 11;
        const auto sf = uf1meter::loudnessPlot(byAge, 0, -23.0, /*relative*/ true, 1, 2);
        check(sf[0].size() == 251 && sf[1].size() == 251 && sf[2].size() == 251 && sf[3].size() == 208,
              "four sub-frames, sf3 208 bytes");
        check(sf[1][0] == 0x01 && sf[1][1] == 11 && sf[1][250] == 55, "sf1: oldest left, age 63 right");
        check(sf[2][1] == 55 && sf[2][64] == 77, "sf2: age 63 .. now");
        check(sf[0][26] == 1 && sf[0][27] == 2, "momentary and short-term marks");
        // Relative, range 0: +9 +6 +3 0 ... as "9", "6", "3", "0", one digit and
        // two NULs each (the field that read past its end).
        check(sf[0][2] == '9' && sf[0][3] == 0 && sf[0][4] == 0, "a one-digit label is padded with NULs");
        check(sf[0][11] == '0' && sf[0][12] == 0 && sf[0][13] == 0, "0 the same");
        const auto abs = uf1meter::loudnessPlot(byAge, 0, -23.0, false, 0, 0);
        check(abs[0][2] == '-' && abs[0][3] == '1' && abs[0][4] == '4', "absolute: +9 LU on -23 = -14");
    }

    if (g_fail) { std::printf("%d failed\n", g_fail); return 1; }
    std::printf("test_uf1_meter: ok\n");
    return 0;
}
