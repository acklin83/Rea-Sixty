#include "Uf1Meter.h"

#include "UF1Protocol.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <span>

// Moved word for word from main.cpp on 2026-12-17 (see Uf1Meter.h); the
// capture names are the evidence for every byte.

namespace uf1meter {

namespace {
using std::uint8_t;
using std::uint16_t;
using std::size_t;
} // namespace

// ---- Meter screens (Overview / Analogue / RTA / Loudness) -------------------
// Each screen's setup burst, byte-exact from cap76 (SSL 360 cycling the screens
// with audio playing; extracted by analysis/uf1_meter_screen_burst.py). SSL
// sends these as one block the moment the screen changes, always in this order.
//
// The key decode: 0x0100 = { 0x04, <screen> } — 0x04 selects the Meter layout
// (vs 0x03 = plugin/channel) and the SECOND byte picks the screen: 00 Overview,
// 01 Analogue, 02 RTA, 05 Loudness. (03/04 unseen — cap76 only cycled these
// four.) The rest of the burst is the screen's chrome: 0x0104 = the 4 soft-key
// labels, 0x010e = the 4 meter-setting labels, 0x010d = soft-key styling, 0x011a
// = per-screen mode byte, then a short per-screen tail.
//
// The live content (0x011c readouts, 0x0122 graphic, 0x0125/26/27 boxes) is NOT
// part of the burst — that's streamed by uf1PaintMeter_ from real plugin values.

const std::vector<ScreenFrame>& screenBurst(int screen)
{
    // Byte-for-byte as captured; ASCII kept as raw bytes because the 0x010e
    // setting strings carry embedded NULs (label + value in one fixed-width
    // field), which a C string literal would truncate.
    static const std::vector<std::vector<ScreenFrame>> kUf1MeterScreens = {
        // [0] OVERVIEW — readouts + L-R balance + bargraphs + Lissajous + correlation.
        {
            // ⚠ REBUILT 2026-07-15 to be cap75's Overview entry, in cap75's ORDER.
            // cap75 is the ONLY capture of SSL doing what Frank actually does —
            // entering the Meter view FROM the Channel view. cap76 only cycles
            // BETWEEN meter screens, so its burst is missing every element SSL
            // writes on a view change. I compared against cap76 for hours.
            //
            // 0x0110 = 0f was the hole: SSL writes it on Overview entry and we
            // only ever wrote it in the CHANNEL branch, so it was never sent while
            // the meter view came up.
            //
            // 0x0009/0x000a/0x0015/0x0016 are NOT written at Overview entry —
            // cap101 (Frank's own cold-start, MeterPro, goniometer verifiably
            // drawing) never sends them in the entry group; they ride in the
            // per-image cycle, where Frank's session state is ffff0000/00/ff/ff
            // (cap101 t=60..120: 1469 of 1469 cycles). cap75/cap76's 00 was that
            // foreign session's state. The Overview CYCLE streams the ff values
            // now; the Analogue entry keeps its own (0x1e.. VU-number colours).
            {0x0100, {0x04,0x00}},
            {0x0101, {0x03}},
            {0x0102, {0x01}},
            {0x0104, {0x00,0x4f,0x56,0x45,0x52,0x56,0x49,0x45,0x57}},   // "OVERVIEW"
            {0x0104, {0x01,0x52,0x45,0x53,0x45,0x54}},                  // "RESET"
            {0x0104, {0x02,0x46,0x49,0x4e,0x45}},                       // "FINE"
            {0x0104, {0x03,0x50,0x52,0x45,0x53,0x45,0x54,0x53}},        // "PRESETS"
            {0x0110, {0x0f}},                                           // <- was never sent here
            {0x010d, {0x0a,0x0b,0x0a,0x0b}},
            {0x010e, {0x00,0x4d,0x41,0x53,0x54,0x45,0x52}},             // "MASTER"
            {0x010e, {0x01,0x54,0x72,0x75,0x65,0x50,0x6b,0x00,0x00,0x4f,0x6e,
                      0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00}},        // "TruePk" / "On"
            {0x010e, {0x02,0x4e,0x6f,0x6e,0x2d,0x4c,0x69,0x6e,0x65,0x61,0x72}}, // "Non-Linear"
            // "Fade" / "2 sec" — exactly 4 NULs between the two fields. We had 5,
            // which shifts the value field by one byte (cap75/cap76 both show 4).
            {0x010e, {0x03,0x46,0x61,0x64,0x65,0x00,0x00,0x00,0x00,0x32,
                      0x20,0x73,0x65,0x63,0x00,0x00,0x00,0x00,0x00}},
            {0x010f, {0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00}},
            {0x011a, {0x07}},
            // 0x10, MEASURED (cap101 Overview entry; cap138 writes 0x10 at the
            // 2.1.12 Analogue entry too). The 0x11 inferred on 2026-09-12 from
            // the init (11) and the channel view (19) was wrong for the meter
            // screens and lived one night.
            {0x011e, {0x10}},
            {0x0120, {0x00}},
            {0x0129, {0xff}},
            {0x011f, {0x00}},
            // cap101's entry closes 0125/26/27 = (0,0) then 0128, and the FIRST
            // image burst follows immediately. NO 0x011d here: SSL's first 011d
            // after a view change arrives only at the END of the first image
            // cycle. We used to close the entry with 011d=00 — an image-less
            // commit SSL never sends.
            {0x0125, {0x00,0x00}},
            {0x0126, {0x00,0x00}},
            {0x0127, {0x00,0x00}},
            {0x0128, {0x00}},
        },
        // [1] ANALOGUE — VU (or PPM Type-II) needles + readouts.
        // BYTE-EXACT FROM cap138 (SSL 360 2.1.12 on the StoerPC, 2026-09-12,
        // the Analogue select at 11.603 s), in SSL's order. cap76 (360 2.0.6),
        // the previous source, lacked 0x0101, 0x0110, 0x011e, 0x0120, 0x0129 and
        // 0x011f here, and this table once carried a 0x000c seed and a 0x0128
        // that no capture of an entry shows. The 0009 group is not in SSL's
        // entry either: it rides every cycle (uf1PaintMeter_, screen 1). The
        // V-Pot slot 0 goes out EMPTY, as SSL sends it; the live labels follow.
        // ⛔ 0x011e = 0x10 here, MEASURED: the 0x11 inferred earlier from the
        // 2.1.12 init (11) and channel view (19) does not hold for this screen.
        {
            {0x0100, {0x04,0x01}},
            {0x0101, {0x03}},
            {0x0102, {0x01}},
            {0x0104, {0x00,0x41,0x4e,0x41,0x4c,0x4f,0x47,0x55,0x45}},   // "ANALOGUE"
            {0x0104, {0x01,0x52,0x45,0x53,0x45,0x54}},                  // "RESET"
            {0x0104, {0x02,0x46,0x49,0x4e,0x45}},                       // "FINE"
            {0x0104, {0x03,0x50,0x52,0x45,0x53,0x45,0x54,0x53}},        // "PRESETS"
            {0x0110, {0x0f}},
            {0x010d, {0x0a,0x0a,0x0b,0x0b}},
            {0x010e, {0x00}},                                           // slot 0 empty
            {0x010e, {0x01,0x56,0x55}},                                 // "VU"
            {0x010e, {0x02,0x30,0x64,0x42,0x75,0x00,0x00,0x00,0x00,0x00,0x30,
                      0x20,0x64,0x42,0x75,0x00,0x00,0x00,0x00,0x00}},   // "0dBu" / "0 dBu"
            {0x010e, {0x03,0x52,0x65,0x66,0x00,0x00,0x00,0x00,0x00,0x00,0x2d,
                      0x31,0x38,0x2e,0x30,0x64,0x42,0x00,0x00,0x00}},   // "Ref" / "-18.0dB"
            {0x011a, {0x02}},
            {0x011e, {0x10}},
            {0x0120, {0x00}},
            {0x0129, {0xff}},
            {0x011f, {0x00}},
        },
        // [2] RTA — 31-band spectrum + selected-frequency readout.
        {
            {0x0100, {0x04,0x02}},
            {0x0102, {0x01}},
            {0x0009, {0xff,0xff,0x00,0x00}},
            {0x000a, {0x00,0x00,0x00,0x00}},
            {0x0015, {0xff}},
            {0x0016, {0xff}},
            {0x0119, {0x00,0x00,0x00,0x00,0x0d,0x0d,0x7e,0x7e,0x00,0x00,0x00}},
            {0x0104, {0x00,0x52,0x54,0x41}},                            // "RTA"
            {0x0104, {0x01,0x52,0x45,0x53,0x45,0x54}},                  // "RESET"
            {0x0104, {0x02,0x46,0x49,0x4e,0x45}},                       // "FINE"
            {0x0104, {0x03,0x50,0x52,0x45,0x53,0x45,0x54,0x53}},        // "PRESETS"
            {0x010d, {0x0a,0x0b,0x0b,0x0b}},
            {0x010e, {0x00,0x4d,0x41,0x53,0x54,0x45,0x52}},             // "MASTER"
            {0x010e, {0x01,0x53,0x6c,0x46,0x72,0x65,0x71,0x00,0x00,0x4e,0x6f,
                      0x6e,0x65,0x00,0x00,0x00,0x00,0x00,0x00}},        // "SlFreq" / "None"
            {0x010e, {0x02,0x53,0x63,0x6c,0x54,0x6f,0x70,0x00,0x00,0x30,0x20,
                      0x64,0x42,0x00,0x00,0x00,0x00,0x00,0x00}},        // "SclTop" / "0 dB"
            {0x010e, {0x03,0x53,0x63,0x6c,0x42,0x74,0x6d,0x00,0x00,0x2d,0x31,
                      0x32,0x30,0x20,0x64,0x42,0x00,0x00,0x00}},        // "SclBtm" / "-120 dB"
            {0x011a, {0x01}},
            {0x0124, {0x00}},
            {0x012a, {0x00,0x78}},
        },
        // [3] LOUDNESS — Meter Pro only; captured but out of the cycle (see
        // kUf1MeterScreenCycle). Note its 0x0100 selector is 05, not 03.
        {
            {0x0100, {0x04,0x05}},
            {0x0102, {0x05}},
            {0x0009, {0xff,0xff,0x00,0x00}},
            {0x000a, {0x00,0x00,0x00,0x00}},
            {0x0015, {0xff}},
            {0x0016, {0xff}},
            {0x0119, {0x00,0x00,0x00,0x00,0x0d,0x0d,0x7e,0x7e,0x00,0x00,0x00}},
            {0x0104, {0x00,0x4c,0x4f,0x55,0x44,0x4e,0x45,0x53,0x53}},   // "LOUDNESS"
            {0x0104, {0x01,0x52,0x45,0x53,0x45,0x54}},                  // "RESET"
            {0x0104, {0x02,0x50,0x4c,0x41,0x59}},                       // "PLAY"
            {0x0104, {0x03,0x50,0x52,0x45,0x53,0x45,0x54,0x53}},        // "PRESETS"
            {0x010d, {0x0a,0x0a,0x0a,0x0a}},
            {0x010e, {0x00,0x4d,0x41,0x53,0x54,0x45,0x52}},             // "MASTER"
            {0x010e, {0x01,0x44,0x41,0x57,0x20,0x53,0x79,0x6e,0x63}},   // "DAW Sync"
            {0x010e, {0x02,0x33,0x30,0x20,0x73,0x65,0x63,0x73}},        // "30 secs"
            {0x010e, {0x03,0x53,0x63,0x72,0x6f,0x6c,0x6c,0x20,0x54,0x69,0x6d,
                      0x65,0x6c,0x69,0x6e,0x65}},                       // "Scroll Timeline"
            {0x011a, {0x01}},
            {0x0123, {0x00}},
        },
    };
    if (screen < 0 || screen >= static_cast<int>(kUf1MeterScreens.size()))
        screen = 0;
    return kUf1MeterScreens[static_cast<size_t>(screen)];
}

// ---- Meter graphic codecs (decoded 2026-07-14 from level-sweep captures) ----
// Each screen paints its own graphic elements from the plugin's real meter
// floats. The scales below are byte-exact lookups measured from SSL 360 driving
// the UF1 (captures cap88–cap94; see captures/cap8*_*.md and memory
// uf1-meter-codec-decoded). We DRIVE these from impersonator protobuf values,
// never from DSP we compute (Frank's hard rule).

// Overview bargraph scale: dBFS -> bar byte. index = round(dBFS) + 93, covering
// -93..0 dBFS. Each DIGITAL TYPE (param 6) is its OWN scale — the K-System and
// Linear/2x variants map the SAME true dBFS to a DIFFERENT bar byte than
// Non-Linear (proven on the wire: at -20 dBFS the rms byte is Non-Linear 108,
// K-20 109, K-12 89; cap110/111/113). With one fixed table the bars mis-align
// under every non-Non-Linear mode ("garbage", Frank 2026-07-24).
//
// cap105 (which claimed the bytes are scale-independent) is a NULL capture: its
// 0x0125/0126/0127 are payload 0x0000, distinct=1 for the whole file — the Types
// were stepped over SILENCE, so it proves nothing about the dBFS->byte curve.
//
// Tables below rebuilt from the RMS bar (0x0125) paired with the RMS readout
// (0x011c), top ~-8..0 region filled from the PEAK bar (0x0126) filtered to a
// RISING readout only (instant attack, no hold-lag); rms & peak share one per-type
// scale (agree +/-3 in overlap). K readouts are the K-scale value; dBFS = readout
// - 20/14/12 (K-offset wire-verified: ramps top at ~0 dBFS true). This replaces
// the reverted 4cc9177 tables, which were built from the peak-HOLD bar and went
// FLAT in the program range. Method validated: Non-Linear rebuilt from cap110
// matches this kBarNonLinear within +/-2 across -55..0 (55/56 bins, 98%).
// Sources: cap110/118/116/117/111/119/113. See scratchpad meter-audit truth doc.
constexpr uint8_t kBarNonLinear[94] = {       // Digital Type 0: Non-Linear (cap89 deep tail; KEEP)
      9,  10,  10,  11,  11,  12,  12,  12,  12,  13,  13,  13,  14,  14,  15,  15,
     16,  16,  16,  16,  17,  17,  17,  18,  18,  18,  19,  19,  19,  20,  20,  20,
     21,  21,  22,  24,  25,  27,  28,  30,  31,  33,  34,  35,  36,  38,  39,  40,
     42,  43,  44,  46,  47,  48,  51,  54,  57,  60,  63,  66,  69,  72,  75,  77,
     80,  83,  86,  89,  92,  95,  98, 101, 104, 107, 111, 115, 119, 123, 126, 130,
    134, 138, 142, 147, 151, 156, 162, 167, 172, 178, 183, 188, 194, 199,
};
constexpr uint8_t kBarNonLin2x[94] = {    // Digital Type 1: Non-Linear 2x (cap118)
      0,   4,   8,   8,   8,   8,   8,   9,   9,   9,  10,  10,  10,  11,  11,  11,
     11,  12,  12,  12,  12,  12,  12,  13,  13,  13,  13,  13,  13,  14,  14,  14,
     14,  14,  15,  16,  16,  16,  16,  17,  17,  17,  17,  18,  18,  18,  18,  18,
     18,  18,  19,  19,  20,  20,  20,  20,  20,  20,  21,  21,  21,  21,  22,  22,
     24,  28,  30,  32,  35,  38,  40,  43,  46,  49,  55,  60,  66,  72,  78,  83,
     89,  96, 101, 106, 116, 121, 126, 135, 145, 154, 167, 175, 182, 199,
};
constexpr uint8_t kBarLinear[94] = {      // Digital Type 2: Linear (cap116)
     28,  29,  30,  31,  33,  34,  35,  36,  37,  38,  39,  40,  41,  42,  42,  43,
     44,  45,  46,  47,  48,  49,  51,  52,  53,  54,  54,  55,  56,  57,  58,  59,
     60,  61,  62,  62,  63,  64,  65,  66,  68,  69,  70,  71,  72,  73,  74,  75,
     76,  77,  78,  79,  79,  80,  81,  82,  84,  85,  86,  87,  87,  88,  89,  90,
     92,  93,  95,  96, 100, 103, 108, 112, 114, 120, 124, 128, 132, 136, 140, 144,
    148, 152, 156, 159, 164, 166, 170, 176, 181, 182, 188, 191, 193, 199,
};
constexpr uint8_t kBarLinear2x[94] = {    // Digital Type 3: Linear 2x (cap117)
      0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,
      0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,
      0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,
      0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   1,
      2,   4,   6,   8,  11,  15,  19,  24,  32,  39,  47,  56,  64,  72,  79,  88,
     96, 104, 113, 118, 128, 134, 140, 150, 159, 169, 176, 183, 190, 199,
};
constexpr uint8_t kBarK20[94] = {         // Digital Type 4: K-20 (cap111)
      0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,
      0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,
      0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,
      0,   2,   4,   6,  14,  17,  22,  26,  32,  36,  40,  45,  49,  54,  59,  63,
     68,  73,  76,  82,  86,  91,  96, 101, 106, 109, 114, 117, 122, 127, 132, 132,
    142, 146, 149, 154, 158, 162, 168, 172, 178, 178, 186, 186, 191, 199,
};
constexpr uint8_t kBarK14[94] = {         // Digital Type 5: K-14 (cap119)
      0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,
      0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,
      0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,
      0,   0,   0,   0,   0,   0,   0,   0,   4,   8,  14,  20,  26,  32,  35,  44,
     47,  52,  59,  64,  68,  74,  79,  84,  88,  93, 100, 101, 106, 110, 115, 119,
    124, 132, 142, 146, 151, 158, 158, 166, 173, 177, 185, 187, 190, 199,
};
constexpr uint8_t kBarK12[94] = {         // Digital Type 6: K-12 (cap113)
      0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,
      0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,
      0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,
      0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   4,  12,  12,  20,  26,  33,
     37,  46,  50,  57,  62,  68,  72,  77,  84,  88,  95,  99, 105, 109, 116, 124,
    127, 133, 139, 145, 150, 155, 157, 168, 169, 176, 182, 185, 190, 199,
};

// The bar scale for a Digital Type param value (param 6, enum 0..6 in the order
// above). Out-of-range -> Non-Linear.
const uint8_t* barScaleFor(int digitalType)
{
    switch (digitalType) {
        case 1:  return kBarNonLin2x;
        case 2:  return kBarLinear;
        case 3:  return kBarLinear2x;
        case 4:  return kBarK20;
        case 5:  return kBarK14;
        case 6:  return kBarK12;
        default: return kBarNonLinear;        // 0 = Non-Linear
    }
}

// dBFS -> Overview bar byte for the given scale table (0 = empty below the floor).
uint8_t barByte(float dbfs, const uint8_t* tbl)
{
    if (!(dbfs > -93.f)) return 0;          // includes -inf/NaN
    int idx = static_cast<int>(std::lround(dbfs)) + 93;
    if (idx < 0)  idx = 0;
    if (idx > 93) idx = 93;                  // pins at 0 dBFS -> top
    return tbl[idx];
}

// Analogue VU faceplate scale: VU units -> needle byte (cap88). index = VU + 20,
// covering -20..+3 VU. Curved dial (a table, not a formula), pins at 4/180.
constexpr uint8_t kVuScale[24] = {
    4, 7, 9, 11, 13, 15, 17, 19, 21, 23, 25, 32,
    39, 45, 55, 65, 77, 89, 104, 119, 134, 149, 164, 179,
};

// VU units -> needle byte. Clamps to the printed -20..+3 VU range.
//
// INTERPOLATES between table entries. The table is sampled at whole VU, so
// rounding to the nearest entry gives the needle exactly 24 positions across the
// whole faceplate and it visibly steps between them — Frank, 2026-07-15: "im
// plugin sind die nadeln viel flüssiger". That was quantisation, not ballistics:
// the plug-in hands us a smooth ~300 ms-ballistic value (t0/VuPpm) and we were
// throwing the fraction away. The dial is curved (5 counts/VU at the bottom, 15
// at the top), so interpolate on the byte, not on VU.
uint8_t vuByte(float vu)
{
    if (!std::isfinite(vu) || vu <= -20.f) return 4;
    if (vu >= 3.f) return 180;
    const float f = vu + 20.f;                    // 0 .. 23
    int i = static_cast<int>(std::floor(f));
    if (i < 0)  i = 0;
    if (i > 22) i = 22;                           // i+1 must stay in range
    const float frac = f - float(i);
    const float a = float(kVuScale[i]);
    const float b = float(kVuScale[i + 1]);
    const float v = a + (b - a) * frac;
    return static_cast<uint8_t>(std::lround(std::clamp(v, 0.f, 180.f)));
}

// ---- Goniometer: plug-in raster (t10) -> UF1 diamond (0x0122) --------------
//
// BOTH SIDES ARE DIAMONDS, at different resolutions. Resampling one onto the
// other is all that is left; the codecs are already decoded.
//
//   UF1    (8ecaec5, cap89/cap92): 187 rows, widths 2,1,1,2,3,…,92,92,…,3,2,1,1,
//          sum 8560, one byte per pixel = intensity.
//   plug-in (measured 2026-07-15 from cap97, the corr +1→0→−1 sweep):
//          99 rows, widths 2,4,6,…,100,…,6,4,2, sum EXACTLY 5000, one float per
//          pixel, 0..1.
//
// The proof is the row starts. At high correlation the lit float indices are
// 0, 2, 6, 12, 20, 30, 42, 56, 72, 90 … which are byte-for-byte the row starts
// of that diamond (52 of 99 rows lit in a single frame, identical across frames
// — geometry, not signal). n = 2·50² is not a coincidence: 50 is the half-height.
//
// SOLVED 2026-07-15 (cap99). The plug-in's Lissajous raster is a DIAMOND of ODD
// row widths — 1, 3, 5, …, 185, …, 5, 3, 1: **185 rows, sum 93² + 92² = 17113**,
// one float per pixel, 0..1 in 100 quantised levels (the "Fade 2 sec" trail).
//
// Derive the row count from n; never hardcode 17113 (SSL sizes the raster to its
// view, and a second instance may pick another size):
//   R odd  (= 2k-1) -> n = 2k² - 2k + 1  <=>  2n-1 = (2k-1)² and R = 2k-1
//   R even (= 2k)   -> n = 2k²                (peak row doubled)
// 17113: 2n-1 = 34225 = 185², so R = 185, k = 93. Exact.
//
// ⚠ THE PROOF IS PHYSICS ON THE COMPLETE ARRAY, and it is not a near-fit —
// it is exact (probe WAV, sections whose shape is known by construction):
//   corr +1 (mono, L=R)  -> 185 lit cells, touching ALL 185 rows, every one at
//                           frac 0.500 across its row, min = max = 0.500.
//                           A perfect vertical line down the centre column.
//   corr -1 (L=-R)       -> 185 lit cells in exactly ONE row, frac 0.0..1.0.
//                           The widest row, fully lit = a horizontal line.
//   L only / R only      -> 93 cells over 93 rows = one diamond edge.
// No lit index ever falls outside the diamond.
//
// ⚠ The array arrives CHUNKED (f7/f8/f9) and SslCoreImpersonator reassembles it,
// so src.size() here is the whole 17113 — NOT a chunk. Everything below depends
// on that: every geometry fitted before the reassembler existed was fitted to a
// chunk boundary and was wrong, including my own "odd diamond" for n=2113/5000.
// 5000 is the CHUNK SIZE and 2113 the remainder (17113 - 3*5000); neither was
// ever an array. If this ever paints garbage again, check that src.size() is a
// whole image before touching the geometry.
GonioGeom gonioGeomFor(size_t n)
{
    GonioGeom g;
    const long long N = static_cast<long long>(n);
    int rows = 0;

    // Odd row count: 2n - 1 = (2k-1)², R = 2k-1. This is what 17113 is.
    {
        const long long s = std::llround(std::sqrt(double(2 * N - 1)));
        if (s >= 3 && (s % 2) == 1 && s * s == 2 * N - 1) rows = int(s);
    }
    // Even row count: n = 2k², peak row doubled.
    if (rows == 0 && N % 2 == 0) {
        const long long k = std::llround(std::sqrt(double(N) / 2.0));
        if (k >= 2 && 2 * k * k == N) rows = int(2 * k);
    }
    if (rows < 3) return g;                                 // unknown -> paint nothing

    for (int i = 0; i < rows; ++i) {
        const int m = (i < rows - 1 - i) ? i : rows - 1 - i;   // no std::min — MSVC macro trap
        g.w.push_back(2 * m + 1);
    }

    int s = 0;
    for (int x : g.w) { g.start.push_back(s); s += x; }
    g.ok = (size_t(s) == n);                                // table must span n exactly
    return g;
}

// The UF1's own diamond — DERIVED 2026-07-18 from cap92, whose input is known by
// construction (a correlation sweep: at corr=+1 the goniometer MUST be a vertical
// line, at corr=-1 a horizontal one). Nothing here is fitted to our own decoder.
//
// The derivation, so it can be repeated rather than believed:
//   1. corr=+1 lights ONE byte per row. Those bytes are the row CENTRES, not the
//      row starts — proven independently by the corr=-1 frame, whose horizontal
//      line is a contiguous run of 93 bytes at offset 4235, while the centre
//      measured on that same row is 4281 = 4235 + 46.
//   2. Centre-to-centre distance g_r = (w_r + w_r+1)/2, so w_r+1 = 2*g_r - w_r.
//      Anchored on that one measured row (width 93) the recursion closes:
//      185 rows, every width odd, PERFECTLY symmetric, ending exactly on 8560.
//   3. It only closes if the two stray lit bytes at offsets 0 and 2 are dropped
//      first — they are lit in the corr=-1 frame too, OUTSIDE the line, i.e. they
//      belong to the balance/correlation widgets SSL renders into the same buffer
//      (cap92-93 md). Dropping one or three instead leaves 46 asymmetric rows.
//
// So the buffer is:  bytes 0..2 = other widgets,  bytes 3..8559 = the diamond,
// 185 rows of 1,1,3,3,...,91,91,93,91,91,...,3,3,1,1 (sum 8557), ONE BYTE per
// pixel. Independent check that the table cannot fake: under it, the cloud's
// axis ratio tracks sqrt((1-rho)/(1+rho)) across rho = +0.75..-0.5 to a constant
// factor 0.45 — the 93-wide/185-tall aspect. Six values the table knows nothing
// about.
//
// ⚠ The previous table (2,1,1,2,3,4,...,92,92,...,1,1 over 187 rows from offset
// 0) summed to 8560 as well, which is why it survived: an exact sum proves
// NOTHING here. It put every row boundary in the wrong place.

const std::vector<int>& diamondWidths()
{
    static const std::vector<int> w = [] {
        std::vector<int> v;
        for (int k = 1; k <= 91; k += 2) { v.push_back(k); v.push_back(k); }
        v.push_back(93);                                    // peak, single row
        for (int k = 91; k >= 1; k -= 2) { v.push_back(k); v.push_back(k); }
        return v;
    }();
    return w;
}

// Resample the plug-in's diamond onto the UF1's and paint it to 0x0122.
//
// Both are diamonds, so the map is per-row proportional: UF1 row i covers the
// same fraction of the face as plug-in row j = i·(rows_p-1)/(rows_u-1), and
// within a row the same again for the column. Nearest-neighbour, because the
// source is already an intensity raster with its own antialiasing — smoothing it
// again would only smear the trace.
//
// Chunking (8ecaec5): byte[0] = chunk index 0..34, then 250 payload bytes; the
// last chunk carries 60. 35 chunks = 8560.
//
// ⚠ SEND THE CHUNKS DESCENDING, 34 FIRST AND 0 LAST. This is not cosmetic and it
// is why the face stayed black through two sessions: cap89 has 2570 complete
// images and every single one goes 34,33,…,1,0 — the 61-byte tail leads, chunk 0
// closes. Zero images ascend. The device evidently latches on chunk 0, so
// sending 0 first published an empty buffer and the 34 chunks that followed were
// never drawn: "correct frames that the device ignores". The earlier check
// compared payload sizes and the 34:1 ratio, called that byte-identical, and
// never looked at the order.
// Chunk one complete 8560-byte diamond image into the 35 0x0122 frames
// (34 -> 0, exactly as cap89/cap101) and append them to `burst`.
void appendImageChunks(const uint8_t* img,
                           std::vector<std::vector<uint8_t>>& burst)
{
    burst.reserve(burst.size() + 35);
    for (int c = 34; c >= 0; --c) {
        const int len = (c == 34) ? 60 : 250;
        std::vector<uint8_t> pay;
        pay.reserve(size_t(len) + 1);
        pay.push_back(uint8_t(c));
        pay.insert(pay.end(), img + c * 250, img + c * 250 + len);
        burst.push_back(uf1::buildScreen(0x0122, pay));
    }
}

// PPM Type-II is linear in marks (cap94, verified vs IEC 60268-10): byte = 9 +
// (mark-1)*27.3, clamped [0,180]. mark relates to dBFS via the reference.
uint8_t ppmByte(float mark)
{
    if (!std::isfinite(mark)) return 0;
    double b = 9.0 + (static_cast<double>(mark) - 1.0) * 27.3;
    if (b < 0.0)   b = 0.0;
    if (b > 180.0) b = 180.0;
    return static_cast<uint8_t>(std::lround(b));
}

// RTA band value: dBFS -> byte, across the screen's OWN scale. cap90 measured a
// pure linear law at SclTop 0 dB / SclBtm -120 dB — byte = 3 + (dBFS + 120)·5/3 —
// and said in as many words that it "should be DERIVED from SclTop/SclBtm, not
// hardcoded; those are TrackFX params we can read". It never was, so both V-Pots
// moved the plug-in and changed nothing on the UF1 (Frank 2026-08-11).
//
// The span is what generalises: 3 is the header baseline, the bar runs to 200, so
//   byte = 3 + (dBFS - bottom) · 197/(top - bottom)
// ⚠ cap90's 5/3 is 200/120, i.e. it used 200 counts of travel, not 197 — keep
// THAT, or the byte-exact 198-at-3-dBFS check stops matching:
//   byte = 3 + (dBFS - bottom) · 200/(top - bottom), clamped [3, 200].
// At the captured settings this is the same law, digit for digit.
uint8_t rtaByte(float dbfs, float topDb, float botDb)
{
    // Empty / below-floor band: SSL emits byte 0, NOT the baseline 3. Verified
    // byte-exact against the wire (cap90_uf1_rta_level, cap81_uf1_meter_rta):
    // byte 0 is the dominant empty-band value and byte 2 is never emitted, so the
    // scale bottom is 0 (empty) -> 1 -> law baseline 3+. Emitting 3 here lit a
    // permanent 1px floor across every quiet band.
    if (!std::isfinite(dbfs) || dbfs <= botDb) return 0;
    const double span = double(topDb) - double(botDb);
    if (!(span > 0.0)) return 0;
    double b = 3.0 + (double(dbfs) - double(botDb)) * (200.0 / span);
    if (b < 3.0)   b = 3.0;
    if (b > 200.0) b = 200.0;
    return static_cast<uint8_t>(std::lround(b));
}

// Format a dB value the way the UF1's Meter view does: one decimal, "-inf"
// for silence (cap76: "-6.1", "-16.4", "-inf").
std::string formatDb(float db)
{
    if (db <= -120.f) return "-inf";
    char buf[16];
    snprintf(buf, sizeof(buf), "%.1f", db);
    // SSL never prints "-0.0": %.1f rounds any value in (-0.05, 0) to negative zero,
    // but the plug-in shows "0.0" for that band (cap110/cap80/cap107). Normalise so
    // our bytes match the wire. "%.1f" only ever yields the single form "-0.0".
    if (std::strcmp(buf, "-0.0") == 0) return "0.0";
    return std::string(buf);
}

} // namespace uf1meter

#include "uf1_loudness_chrome.h"

namespace uf1meter {

std::vector<std::uint8_t> readoutRow(const std::array<std::string, 6>& fields)
{
    std::vector<std::uint8_t> p;
    p.reserve(6 * 25);
    for (const auto& s : fields)
        for (std::size_t k = 0; k < 25; ++k)
            p.push_back(k < s.size() ? static_cast<std::uint8_t>(s[k]) : 0x00);
    return p;
}

std::vector<std::uint8_t> loudnessRow(const std::array<LoudCell, 4>& cells)
{
    std::vector<std::uint8_t> p;
    p.reserve(4 * 25);
    auto put = [&](const std::string& str, std::size_t width) {
        std::size_t n = 0;
        for (; n < str.size() && str[n] && n < width; ++n) p.push_back(static_cast<std::uint8_t>(str[n]));
        for (; n < width; ++n) p.push_back(0x00);
    };
    for (const auto& c : cells) {
        put(c.value, 6);     // value, left-justified in the 6-B zone
        put(c.unit, 4);      // "LUFS" / "dBFS" / "LU"
        put(c.caption, 14);  // caption, left-justified + NUL-padded
        p.push_back(c.style);
    }
    return p;
}

void goniometerImage(const std::vector<float>& src,
                     bool haveBalance, float balance,
                     bool haveCorrelation, float correlation,
                     std::array<std::uint8_t, kDiamondBytes>& img,
                     GonioStats* stats)
{
    img.fill(0);
    // Byte 0 is 0x02 in EVERY image SSL sends — 1000 images across cap89,
    // cap92 and cap101, three sessions with three different signals, no other
    // value ever. Bytes 1 and 2 vary and are frequently 0 (they are the
    // balance / correlation widgets that share this buffer, see below), so
    // zero is legal THERE. It is not legal in byte 0: we sent 0x00 for four
    // days, i.e. every image we ever transmitted carried an invalid marker.
    img[0] = 0x02;

    // Bytes 1 and 2 drive the two scales framing the diamond: the L/R balance
    // strip above it and the -1/+1 correlation strip below. Both are a SIGNED
    // int8 on a ±48 scale, measured against cap92 whose correlation is known by
    // construction — byte 2 reads 48/36/24/12/0/-12/-24/-36/-48 for rho
    // +1.00..-1.00, dead linear — and byte 1 spans the same ±48 in cap89/cap93,
    // where L and R sweep in opposite directions. The caller hands both in
    // (Rea-Sixty: the plug-in's Correlation(6), StereoBalance(7)).
    auto scale48 = [](float v) -> std::uint8_t {
        if (!std::isfinite(v)) return 0;
        const int n = int(std::lround(std::clamp(v, -1.f, 1.f) * 48.f));
        return std::uint8_t(n < 0 ? n + 256 : n);
    };
    if (haveBalance)     img[1] = scale48(balance);
    if (haveCorrelation) img[2] = scale48(correlation);

    GonioStats st;

    // ★ THE CODEC, CORRECTED 2026-09-17: 17113 FOUR-BIT CELLS, TWO PER BYTE,
    // LOW NIBBLE FIRST, in the plug-in's own raster order. The Lissajous goes
    // across ONE TO ONE — no row resampling, no column resampling, no gamma,
    // no brightest-cell rule. All three existed to compensate for reading a
    // PAIR of cells as one 8-bit brightness, and each was measured against
    // SSL's images and tuned until it matched. That is why they looked right.
    //
    // The old reading said 8557 pixels of one byte; this says 17113 cells of
    // four bits, and 17113 = 2 * 8557 - 1. Our own byte table already carried
    // that identity: it is the cell table halved and rounded, which is why it
    // came out as 1,1,3,3,...,93,...,3,3,1,1 (each width twice) rather than the
    // plug-in's plain 1,3,5,...,185,...,5,3,1.
    //
    // MEASURED on SSL's own transmitted images (cap101, 40 images, 234878 lit
    // bytes): the high and low nibble have the SAME distribution to within a
    // tenth of a percent at every one of the fifteen levels (14 is the peak at
    // 11.9 % / 12.0 %, 13 next at 9.7 % / 9.7 %). For an 8-bit brightness the
    // low nibble would be the least significant bits and near uniform; two
    // samples of the same quantity look like this. 12.2 % of the lit mass sits
    // on the fifteen bytes whose nibbles are EQUAL, against 5.9 % by chance —
    // neighbouring cells of a continuous trace share a level. And 0x0d/0x0e sit
    // at the same frequency as 0xd0/0xe0, which under a brightness reading
    // would mean 13 and 208 are equally common.
    //
    // Reported by sollapse in issue #8, finding 3.
    // ⇨ The plug-in's own fade is already in the floats (every trail cell loses
    // 0.01 a frame), so there is nothing to shape here. Truncate, do not round:
    // only a cell at 1.0 earns the top level.
    const std::size_t cap = std::size_t(kDiamondBytes - kGonioOffset) * 2;
    const std::size_t n   = (src.size() < cap) ? src.size() : cap;
    for (std::size_t i = 0; i < n; ++i) {
        const float v = src[i];
        const float c = (std::isfinite(v) && v > 0.f)
                      ? ((v > 1.f) ? 1.f : v) : 0.f;
        const std::uint8_t q = std::uint8_t(c * 15.f);
        if (q) {
            ++st.litCells;
            ++st.qhist[std::size_t(q)];
            if (c > st.vmax) st.vmax = c;
        }
        std::uint8_t& b = img[std::size_t(kGonioOffset) + i / 2];
        if (i & 1) b = std::uint8_t(b | std::uint8_t(q << 4));
        else       b = q;
    }
    if (stats) *stats = st;
}

std::vector<std::vector<std::uint8_t>> overviewTail(const std::vector<std::uint8_t>& header,
                                                    const std::array<std::uint8_t, 2>& rms,
                                                    const std::array<std::uint8_t, 2>& peak,
                                                    const std::array<std::uint8_t, 2>& hold,
                                                    std::uint8_t overloadMask)
{
    auto pair = [](std::uint16_t addr, const std::array<std::uint8_t, 2>& v) {
        return ::uf1::buildScreen(addr, std::span<const std::uint8_t>(v.data(), v.size()));
    };
    const std::uint8_t zero = 0x00;
    std::vector<std::vector<std::uint8_t>> tail;
    tail.push_back(::uf1::buildScreen(::uf1::scr::kHeaderRow, header));   // 011c
    tail.push_back(pair(0x0125, rms));
    tail.push_back(pair(0x0126, peak));
    tail.push_back(pair(0x0127, hold));
    tail.push_back(::uf1::buildScreen(0x0128, std::span<const std::uint8_t>(&overloadMask, 1)));
    tail.push_back(::uf1::buildScreen(0x011d, std::span<const std::uint8_t>(&zero, 1)));
    return tail;
}

std::array<std::uint8_t, 64> rtaFrame(const float* bands31, const float* holds31,
                                       float topDb, float botDb)
{
    // [0..1] = 00 03, then (level, hold) per band (cap90).
    std::array<std::uint8_t, 64> rta{};
    rta[0] = 0x00; rta[1] = 0x03;
    for (int i = 0; i < 31; ++i) {
        rta[static_cast<std::size_t>(2 + 2 * i)] = rtaByte(bands31[i], topDb, botDb);
        rta[static_cast<std::size_t>(3 + 2 * i)] = rtaByte(holds31[i], topDb, botDb);
    }
    return rta;
}

std::array<std::uint8_t, 2> rtaAxis(float topDb, float botDb)
{
    // The two scale labels as positive dB below full scale (cap90: 00 78 = 0, -120).
    return { std::uint8_t(std::clamp(int(std::lround(-double(topDb))), 0, 255)),
             std::uint8_t(std::clamp(int(std::lround(-double(botDb))), 0, 255)) };
}

std::uint8_t rtaBandFor(double hz)
{
    static const double kIsoBands[31] = {
        20, 25, 31.5, 40, 50, 63, 80, 100, 125, 160, 200, 250, 315, 400,
        500, 630, 800, 1000, 1250, 1600, 2000, 2500, 3150, 4000, 5000,
        6300, 8000, 10000, 12500, 16000, 20000 };
    if (!(hz > 0.0)) return 0;
    int best = 0;
    for (int i = 1; i < 31; ++i)
        if (std::fabs(kIsoBands[i] - hz) < std::fabs(kIsoBands[best] - hz)) best = i;
    return std::uint8_t(best + 1);
}

std::uint8_t loudY(float lufs, double target, int range)
{
    static const double kBottom[3] = { -18.0, -36.0, -54.0 };
    static const double kSpan[3]   = {  27.0,  54.0,  81.0 };
    const int ri = std::clamp(range, 0, 2);
    if (!std::isfinite(lufs) || lufs <= -99.f || lufs >= 60.f) return 0;
    const double y = (double(lufs) - target - kBottom[ri]) * 180.0 / kSpan[ri];
    return std::uint8_t(std::clamp(int(std::llround(y)), 0, 180));
}

std::array<std::vector<std::uint8_t>, 4> loudnessPlot(const std::array<std::uint8_t, 313>& byAge,
                                                      int range, double target, bool relative,
                                                      std::uint8_t momentary, std::uint8_t shortTerm)
{
    // (Moved from main.cpp with the code, 2026-12-17.)
    // ONE continuous scroll across 313 distinct time columns (loudness-truth.md,
    // cap120/121/122 + cap95 step-propagation): sf1 = left 250 cols (sf1[1] oldest
    // .. sf1[250]), sf2 LIVE = right 64 cols (sf2[1] == sf1[250] .. sf2[64] = NEWEST
    // "now" at the far-right screen edge). The plug-in anchors the newest sample to
    // sf2[64], NOT sf1[250]; the old anchor-to-sf1[250] + frozen-sf2 snapshot is why
    // the live line stopped at 80% and the right 20% stayed stale. Byte index 1 =
    // LEFT column. One target-relative law for every column (sf1 & sf2 are one
    // buffer): byte = clamp((LUFS - target - rangeBottom)*180/span, 0, 180).
    // 313 distinct columns (sf1[1..250] then sf2[2..64]; sf2[1]==sf1[250]); phys col
    // 312 = newest (age 0), phys col 0 = oldest (age 312). Spread the buffer across
    // them with one uniform step so the sf1/sf2 boundary is seamless.
    // sf1 byte c (1..250) -> phys col c-1 -> age 313-c  (sf1[1]=age312 oldest,
    // sf1[250]=age63 == sf2[1]).
    // Per-range chrome (kLoudR{0,1,2}{Sf0,Sf2,Sf3}, uf1_loudness_chrome.h). sf0 =
    // axis+grid (sets up the plot), sf1 = live short-term line (above), sf2 = the
    // right-hand now-region + target band, sf3 = cursor. sf2 idx 1..64 is the LIVE
    // now-region, rebuilt below from the SAME history; idx 0 selector + the 0x3c01
    // marker + idx 65..250 target-band chrome are KEPT from the captured snapshot.
    // ── The two LEVEL BARS live inside sf0, and sf0 was pure chrome ──
    // sf0 is the "axis" sub-frame, and it also carries the two vertical
    // bars: idx 26 = MOMENTARY (DataType 11), idx 27 = SHORT-TERM (12).
    // Sending the captured snapshot verbatim froze them at that capture's
    // IDLE values (R0 33/48, R1 0/0, R2 15/15), so they never moved
    // (Frank 2026-07-29 "zeigt nichts", again 2026-08-11 "Loudness balken
    // ... überhaupt nicht so wie plugin").
    //
    // Decoded from cap120/121/122: idx27 fits the Short-Term readout to
    // <0.6 byte across all three Scale Ranges, with the SAME
    // target-relative law as the history line; idx26 has the same slope
    // but leads it at transitions, i.e. the faster Momentary ballistic.
    // This was built and deployed on 2026-07-29 and never committed — it
    // was in the handoff as "awaiting HW verify (NOT yet committed)" and
    // went with the next build.
    // ── The axis LABELS are TEXT in sf0, and they were a CAPTURE ──────
    // sf0[2..25] is eight 3-byte, NUL-padded, left-aligned numbers. The
    // ladder they sit on is fixed per Scale Range — +9/+6/+3/0/-3/-6/
    // -12/-18 LU for -18..+9, doubled for -36..+18, tripled for
    // -54..+27 (decoded from all three captured frames; the spacing
    // tightens to double steps for the bottom two ticks in each). The
    // NUMBERS are not fixed: the capture session showed LUFS against
    // its own -23 target, so replaying them printed somebody else's
    // meter on every session with another target, and printed LUFS even
    // when the plug-in is set to LU (Frank 2026-08-20: "-18 to +9 zeigt
    // z.B. -41 bis -14"). -41..-14 IS -18..+9 LU against -23 LUFS —
    // right arithmetic, wrong question. Written live now.
    // sf2 byte c (1..64) -> phys col 248+c -> age 64-c  (sf2[1]=age63==sf1[250],
    // sf2[64]=age0 NEWEST). Overwrite ONLY the live now-region.
    const int ri = std::clamp(range, 0, 2);
    const std::uint8_t* csf0 = (ri == 0) ? kLoudR0Sf0 : (ri == 1) ? kLoudR1Sf0 : kLoudR2Sf0;
    const std::uint8_t* csf2 = (ri == 0) ? kLoudR0Sf2 : (ri == 1) ? kLoudR1Sf2 : kLoudR2Sf2;
    const std::uint8_t* csf3 = (ri == 0) ? kLoudR0Sf3 : (ri == 1) ? kLoudR1Sf3 : kLoudR2Sf3;
    // sf0: the range's own axis and grid, the eight tick labels, then the
    // momentary and short-term marks at [26] and [27].
    std::vector<std::uint8_t> sf0(csf0, csf0 + 251);
    {
        static const int kTicksLU[8] = { 9, 6, 3, 0, -3, -6, -12, -18 };
        for (int t = 0; t < 8; ++t) {
            const int  lu = kTicksLU[t] * (ri + 1);
            const long v  = relative ? long(lu) : std::lround(double(lu) + target);
            // ⛔ ZEROED, AND NOTHING PAST THE END: a one-digit label ("4") left
            // lab[2] unset, and the field took whatever the stack held there.
            // Found 2026-12-17 by comparing this code with main.cpp's.
            char lab[16] = {};
            snprintf(lab, sizeof(lab), "%ld", v);
            bool end = false;
            for (int c = 0; c < 3; ++c) {
                end = end || !lab[c];
                sf0[std::size_t(2 + 3 * t + c)] = end ? 0 : std::uint8_t(lab[c]);   // field is 3 wide
            }
        }
    }
    sf0[26] = momentary;
    sf0[27] = shortTerm;
    // sf1: sub-frame 1, the LEFT 250 columns, oldest first (ages 312..63).
    std::vector<std::uint8_t> sf1(251, 0);
    sf1[0] = 0x01;
    for (int c = 0; c < 250; ++c) sf1[std::size_t(1 + c)] = byAge[std::size_t(312 - c)];
    // sf2: the range's chrome with the 64 newest columns (ages 63..0) at 1..64.
    std::vector<std::uint8_t> sf2(csf2, csf2 + 251);
    for (int c = 1; c <= 64; ++c) sf2[std::size_t(c)] = byAge[std::size_t(64 - c)];
    // sf3: the cursor, 208 bytes as captured.
    std::vector<std::uint8_t> sf3(csf3, csf3 + 208);
    return { std::move(sf0), std::move(sf1), std::move(sf2), std::move(sf3) };
}

} // namespace uf1meter
