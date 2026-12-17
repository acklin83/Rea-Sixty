#pragma once
//
// Uf1Meter: the UF1's meter layout (Layout 4: Overview, Analogue, RTA,
// Loudness), as bytes from numbers.
//
// ⇨ SHARED SINCE 2026-12-17 (plan 19, F5 (12)): moved word for word out of
// main.cpp, so Rea-Sixty (values from the SSL Meter plug-in) and ORC (values
// from an extension) put the same screens on the wire. Every table and law here
// was measured against SSL 360 driving the UF1; the capture names in the
// comments are the evidence. Nothing here knows where a value came from: the
// plug-in, its ballistics and its holds stay with the caller.

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace uf1meter {

// The four screens, in the order of screenBurst. Loudness is 0x0100 = {04,05}.
enum View : int { kOverview = 0, kAnalogue = 1, kRta = 2, kLoudness = 3 };

// One element of a screen's entry burst.
struct ScreenFrame { std::uint16_t addr; std::vector<std::uint8_t> payload; };

// The block SSL sends the moment a meter screen comes up, byte for byte.
const std::vector<ScreenFrame>& screenBurst(int screen);

// ── Overview bars (0x0125 rms, 0x0126 peak, 0x0127 hold) ───────────────────
// The table for a Digital Type (0 Non-Linear, 1 Non-Linear 2x, 2 Linear,
// 3 Linear 2x, 4 K-20, 5 K-14, 6 K-12; anything else is Non-Linear).
const std::uint8_t* barScaleFor(int digitalType);
// dBFS -> bar byte on that table (0 = empty below the floor).
std::uint8_t barByte(float dbfs, const std::uint8_t* tbl);

// ── Analogue needles (0x0125 needle, 0x0127 max needle) ────────────────────
std::uint8_t vuByte(float vu);       // VU units, -20 .. +3
std::uint8_t ppmByte(float mark);    // PPM Type-II marks, 1 .. 7

// ── RTA (0x0122) ───────────────────────────────────────────────────────────
std::uint8_t rtaByte(float dbfs, float topDb, float botDb);

// A dB value as the meter screens print it: one decimal, "-inf" at -120.
std::string formatDb(float db);

// ── Goniometer (the Overview's 0x0122 image) ───────────────────────────────
constexpr int kGonioRows   = 185;
constexpr int kGonioOffset = 3;      // bytes 0..2 are not the diamond
constexpr int kDiamondBytes = 8560;
constexpr int kDiamondRows  = kGonioRows;

// The plug-in's raster geometry for an array of n floats (ok = it spans n).
struct GonioGeom {
    std::vector<int> w;          // row widths, in floats
    std::vector<int> start;      // row start offsets
    bool ok = false;
};
GonioGeom gonioGeomFor(std::size_t n);
const std::vector<int>& diamondWidths();
// One complete 8560-byte image as the 35 0x0122 frames, 34 first.
void appendImageChunks(const std::uint8_t* img,
                       std::vector<std::vector<std::uint8_t>>& burst);

} // namespace uf1meter

namespace uf1meter {

// ── M2: the screens' payloads from plain values (plan 19, F5 (12)) ─────────
// Rea-Sixty gathers its values from the Meter plug-in, ORC from a script; the
// bytes are built here, once.

// The readout row (0x011c) of Overview and Analogue: six 25-byte fields,
// NUL-padded, cut at 25. Overview: Peak hold | Peak L | Peak R | RMS hold |
// RMS L | RMS R. Analogue: L | L hold | R | R hold | "L" | "R".
std::vector<std::uint8_t> readoutRow(const std::array<std::string, 6>& fields);

// The Loudness readout row (0x011c): four cells of [value:6][unit:4]
// [caption:14][style:1] (cap120/121/122).
struct LoudCell {
    std::string  value, unit, caption;
    std::uint8_t style = 0x01;   // 0x01 as captured for LUFS, 0x02 for dBFS
};
std::vector<std::uint8_t> loudnessRow(const std::array<LoudCell, 4>& cells);

// The goniometer image: bytes 0..2 = the widgets (0x02, balance, correlation,
// each -1..1 as ±48; absent = 0), then the raster as nibbles, two cells a byte.
// `raster` is the plug-in's diamond (gonioGeomFor). What the caller may want to
// log comes back in `stats`.
struct GonioStats {
    std::size_t litCells = 0;
    float       vmax = 0.f;
    std::array<std::size_t, 16> qhist{};
};
void goniometerImage(const std::vector<float>& raster,
                     bool haveBalance, float balance,
                     bool haveCorrelation, float correlation,
                     std::array<std::uint8_t, kDiamondBytes>& img,
                     GonioStats* stats = nullptr);

// The Overview's closing group, in cap89's order: 011c (`header`), 0125 rms,
// 0126 peak, 0127 hold (bar bytes, L and R), 0128 the overload mask, 011d 00.
std::vector<std::vector<std::uint8_t>> overviewTail(const std::vector<std::uint8_t>& header,
                                                    const std::array<std::uint8_t, 2>& rms,
                                                    const std::array<std::uint8_t, 2>& peak,
                                                    const std::array<std::uint8_t, 2>& hold,
                                                    std::uint8_t overloadMask);

// The RTA (0x0122): 31 bands and their holds in dBFS, on the screen's scale.
std::array<std::uint8_t, 64> rtaFrame(const float* bands31, const float* holds31,
                                       float topDb, float botDb);
// The scale's two labels (0x012a).
std::array<std::uint8_t, 2> rtaAxis(float topDb, float botDb);
// The selected band (0x0124): the ISO band nearest `hz`, 1..31; 0 = none.
std::uint8_t rtaBandFor(double hz);

// Loudness: a LUFS value as a plot row, 0..180 (0 = off the plot). `range` is
// the Scale Range 0..2 (-18..+9, -36..+18, -54..+27 around the target).
std::uint8_t loudY(float lufs, double target, int range);
// The plot's four 0x0122 sub-frames, in the order SSL sends them: sf0 (axis,
// tick labels, momentary and short-term marks), sf1 (the 250 older columns),
// sf2 (the 64 newest), sf3 (the cursor). `byAge[a]` = the row of the column
// `a` steps back, 0 = now.
std::array<std::vector<std::uint8_t>, 4> loudnessPlot(const std::array<std::uint8_t, 313>& byAge,
                                                      int range, double target, bool relative,
                                                      std::uint8_t momentary, std::uint8_t shortTerm);

} // namespace uf1meter
