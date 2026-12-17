#pragma once
//
// ⇨ THE UC1's LAMPS AND RINGS, AS FRAMES (moved out of UC1Surface.cpp on
// 04.12.2026 so ORC lights the UC1 the same way; Rea-Sixty sends byte for byte
// what it sent before). Which cell a key or a pot ring is, the "role" byte each
// section's LEDs answer to, and the two-frame (selection + brightness) writes the
// firmware needs. ORC's first UC1 sent one plain frame per key and nothing lit.
//
// No device, no REAPER: frames out, the caller sends them.

#include "UC1Protocol.h"

#include <cmath>
#include <cstdint>
#include <vector>

namespace uc1 {

// Which LED cell belongs to this button? Returns {0,0} if there's no
// dedicated LED (Fine, Polarity without display, etc.).
inline led::Cell cellForButton(uint8_t buttonId)
{
    switch (buttonId) {
        case button::kHfBell:      return led::kHfBell;
        case button::kEqType:      return led::kEqType;
        case button::kEqIn:        return led::kEqIn;
        case button::kLfBell:      return led::kLfBell;
        case button::kBusCompIn:   return led::kBusCompIn;
        case button::kFastAttComp: return led::kFastAttComp;
        case button::kPeak:        return led::kPeak;
        case button::kDynIn:       return led::kDynIn;
        case button::kExpand:      return led::kExpand;
        case button::kFastAttGate: return led::kFastAttGate;
        case button::kPolarity:    return led::kPolarity;
        case button::kScListen:    return led::kScListen;
        case button::kSolo:        return led::kSolo;
        case button::kSoloClear:   return led::kSoloClear;
        case button::kCut:         return led::kCut;
        case button::kChannelIn:   return led::kChannelIn;
        case button::kFine:        return led::kFine;
    }
    return {0, 0};
}

// Pot LED ring cell maps. ALL UC1 pot rings render as a single moving
// LED dot — the "Kerbe" of the analog knob. No fill/trace, regardless
// of the underlying parameter (gain, frequency, threshold, etc.). This
// is what SSL 360° does natively for the FREQ + Q knobs and what we
// want for every pot.
//
// Cell map source: uc1_15_knob_channelstrip_sweep.pcapng (full CS+Dyn
// sweep, 22 knobs), dual_40_bc_pots.pcapng + uc1_04..07 (BC pots).
// Per-knob attribution by correlating EP 0x81 IN knob events
// (`FF 24 02 <id> <delta>`) with EP 0x02 OUT LED writes, midpoint-
// bucketed by knob-id transitions.
// Two render modes for the LED ring:
//   Position — single bright dot at the LED nearest the value (default).
//   Gradient — single dot on bank 0x01, with bank 0x02 brightness fading
//              over 3 steps {0xFF, 0x4C, 0x19} to neighbouring cells.
//              Used by the bipolar pots whose physical LEDs visibly fade
//              between positions: all 4 EQ Gains, Comp Threshold, Gate
//              Threshold, BC Threshold/Makeup/Mix, Input/Output Gain,
//              Comp Ratio. Decoded from uc1_28/29/31/32 captures
//              showing bank-0x02 states {0x00, 0x19, 0x4C, 0xFF}.
enum class RingMode : uint8_t { Position = 0, Gradient = 1 };
// Most rings use a uniform byte5 (the section "role" byte) for every
// cell. A few have a quirk LED whose byte5 differs — e.g. BC Release
// LED 7/7 lives at cell 0x00 byte5=0x01 (decoded from uc1_34 sweep)
// because cell 0x00 byte5=0x00 is taken by the hundreds 7-seg
// segment 'a'. `b5Override` is an optional parallel array — when
// non-null, b5Override[i] supersedes the knob-default byte5 for
// cell i. Keep it null for rings without quirks.
struct RingDef {
    const uint8_t* cells;
    int            nCells;
    RingMode       mode = RingMode::Position;
    const uint8_t* b5Override = nullptr;
};

// ---- EQ section (12 knobs) ----
// All rings contiguous 11 cells. Earlier guess that the centre cell of
// each Gain pot was a separately-driven 0-dB indicator was wrong — the
// user reported the 12 o'clock LED missing on all four Gains after we
// excluded those cells. The capture happened to miss writes to those
// cells (sweep timing artefact), but they ARE part of the ring.
inline constexpr uint8_t kLpfCells[]    = {0x95,0x96,0x97,0x98,0x99,0x9A,0x9B,0x9C,0x9D,0x9E,0x9F};
inline constexpr uint8_t kHpfCells[]    = {0x8A,0x8B,0x8C,0x8D,0x8E,0x8F,0x90,0x91,0x92,0x93,0x94};
inline constexpr uint8_t kHfGainCells[] = {0x7E,0x7F,0x80,0x81,0x82,0x83,0x84,0x85,0x86,0x87,0x88};
inline constexpr uint8_t kHfFreqCells[] = {0x73,0x74,0x75,0x76,0x77,0x78,0x79,0x7A,0x7B,0x7C,0x7D};
inline constexpr uint8_t kHmfGainCells[]= {0x68,0x69,0x6A,0x6B,0x6C,0x6D,0x6E,0x6F,0x70,0x71,0x72};
inline constexpr uint8_t kHmfFreqCells[]= {0x5D,0x5E,0x5F,0x60,0x61,0x62,0x63,0x64,0x65,0x66,0x67};
inline constexpr uint8_t kHmfQCells[]   = {0x52,0x53,0x54,0x55,0x56,0x57,0x58,0x59,0x5A,0x5B,0x5C};
inline constexpr uint8_t kLmfGainCells[]= {0x45,0x46,0x47,0x48,0x49,0x4A,0x4B,0x4C,0x4D,0x4E,0x4F};
inline constexpr uint8_t kLmfFreqCells[]= {0x3A,0x3B,0x3C,0x3D,0x3E,0x3F,0x40,0x41,0x42,0x43,0x44};
inline constexpr uint8_t kLmfQCells[]   = {0x2F,0x30,0x31,0x32,0x33,0x34,0x35,0x36,0x37,0x38,0x39};
inline constexpr uint8_t kLfFreqCells[] = {0x24,0x25,0x26,0x27,0x28,0x29,0x2A,0x2B,0x2C,0x2D,0x2E};
inline constexpr uint8_t kLfGainCells[] = {0x18,0x19,0x1A,0x1B,0x1C,0x1D,0x1E,0x1F,0x20,0x21,0x22};

// ---- Channel Strip I/O (Input Trim + Fader Level / Output Gain) ----
// uc1_32: Input Trim — 11 contiguous cells, 3-step brightness, byte5=0x00.
inline constexpr uint8_t kInputTrimCells[]  = {0xC0,0xC1,0xC2,0xC3,0xC4,0xC5,0xC6,0xC7,0xC8,0xC9,0xCA};
// Fader Level / Output Gain — knob 0x16, byte5=0x01. Confirmed in
// Output Gain / Fader Level — full 11-LED ring per user 2026-05-01.
// First-revision map (0x0C..0x16) was off-by-one: 0x0C belongs to
// BC Mix LED 11/11 (BC Mix's high-address neighbour, byte5=0x01).
// Real Output Gain range is 0x0D..0x17. The 7-seg digit cells at
// 0x10..0x16 are byte5=0x00 — independent address space, no collision.
inline constexpr uint8_t kFaderLevelCells[] = {0x0D,0x0E,0x0F,0x10,0x11,0x12,0x13,0x14,0x15,0x16,0x17};

// ---- Dyn / Gate section (7 knobs) ----
inline constexpr uint8_t kGateReleaseCells[]   = {0x7C,0x7D,0x7E,0x7F,0x80,0x81,0x82,0x83,0x84,0x85,0x86};
inline constexpr uint8_t kGateHoldCells[]      = {0x87,0x88,0x89,0x8A,0x8B,0x8C,0x8D,0x8E,0x8F,0x90,0x91};
// 11-LED ring (user 2026-05-01) — earlier 10-cell map missed the CCW LED.
inline constexpr uint8_t kGateThresholdCells[] = {0x71,0x72,0x73,0x74,0x75,0x76,0x77,0x78,0x79,0x7A,0x7B};
// Gate Range = 11-cell ring 0x66..0x70. The 5 cells BELOW the ring
// (0x61..0x65) are the **Gate GR meter** — the right-hand of the two
// 5-LED GR strips on the Channel Strip Dynamics section (Comp GR is
// the left strip at 0x5C..0x60). Earlier guess that the ring was
// 0x61..0x6B was wrong — the dot bled into the Gate GR strip at
// CCW positions because we were addressing GR cells as ring cells.
inline constexpr uint8_t kGateRangeCells[]     = {0x66,0x67,0x68,0x69,0x6A,0x6B,0x6C,0x6D,0x6E,0x6F,0x70};
inline constexpr uint8_t kCompReleaseCells[]   = {0x50,0x51,0x52,0x53,0x54,0x55,0x56,0x57,0x58,0x59,0x5A};
// 11-LED rings (user 2026-05-01) — earlier 10-cell maps missed the CCW LED.
inline constexpr uint8_t kCompThresholdCells[] = {0x45,0x46,0x47,0x48,0x49,0x4A,0x4B,0x4C,0x4D,0x4E,0x4F};
inline constexpr uint8_t kCompRatioCells[]     = {0x3A,0x3B,0x3C,0x3D,0x3E,0x3F,0x40,0x41,0x42,0x43,0x44};

// ---- Bus Comp section (7 knobs) ----
// Cell maps confirmed in uc1_31 (2026-04-26). All BC pots use byte5=0x00
// EXCEPT BC Mix which uses byte5=0x01 (a quirk — Mix shares the address
// space with Dyn/Gate rings rather than the rest of BC).
inline constexpr uint8_t kBcRatioCells[]    = {0xD6,0xD7,0xD8,0xD9,0xDA,0xDB,0xDC};
inline constexpr uint8_t kBcScHpfCells[]    = {0xCB,0xCC,0xCD,0xCE,0xCF,0xD0,0xD1,0xD2,0xD3,0xD4,0xD5};
inline constexpr uint8_t kBcAttackCells[]   = {0xDD,0xDE,0xDF,0xE0,0xE1,0xE2,0xE3};
// BC Release: 7 LEDs. First 6 at byte5=0x00 (0xFA..0xFF). LED 7/7
// (Auto position, full-CW) lives at cell 0x00 byte5=0x01 — quirk
// decoded from uc1_34_bc_release_sweep at t=4.08s. Cell 0x00 at
// byte5=0x00 is the hundreds 7-seg segment 'a', so SSL360 routes
// the wrap LED through the byte5=0x01 address space instead.
inline constexpr uint8_t kBcReleaseCells[]      = {0xFA,0xFB,0xFC,0xFD,0xFE,0xFF,0x00};
inline constexpr uint8_t kBcReleaseB5Override[] = {0x00,0x00,0x00,0x00,0x00,0x00,0x01};
// BC Threshold: 11 LEDs (user 2026-05-01) — extend CW past previous 10-cell map.
inline constexpr uint8_t kBcThresholdCells[]= {0xE4,0xE5,0xE6,0xE7,0xE8,0xE9,0xEA,0xEB,0xEC,0xED,0xEE};
// BC Makeup: 11 LEDs (user 2026-05-01) — extend CCW past previous 10-cell map.
inline constexpr uint8_t kBcMakeupCells[]   = {0xEF,0xF0,0xF1,0xF2,0xF3,0xF4,0xF5,0xF6,0xF7,0xF8,0xF9};
// BC Mix — byte5=0x01, 11 LEDs (user 2026-05-01); previous 9-cell map
// missed both the CCW and CW LEDs. 0x0C is BC Mix LED 11/11 (Output
// Gain map starts at 0x0D right above it).
inline constexpr uint8_t kBcMixCells[]      = {0x02,0x03,0x04,0x05,0x06,0x07,0x08,0x09,0x0A,0x0B,0x0C};

inline const RingDef* ringFor(uint8_t knobId)
{
    constexpr auto P = RingMode::Position;
    constexpr auto G = RingMode::Gradient;
    static const RingDef kLpf       {kLpfCells,        11, P};
    static const RingDef kHpf       {kHpfCells,        11, P};
    static const RingDef kHfGain    {kHfGainCells,     11, G};
    static const RingDef kHfFreq    {kHfFreqCells,     11, P};
    static const RingDef kHmfGain   {kHmfGainCells,    11, G};
    static const RingDef kHmfFreq   {kHmfFreqCells,    11, P};
    static const RingDef kHmfQ      {kHmfQCells,       11, P};
    static const RingDef kLmfGain   {kLmfGainCells,    11, G};
    static const RingDef kLmfFreq   {kLmfFreqCells,    11, P};
    static const RingDef kLmfQ      {kLmfQCells,       11, P};
    static const RingDef kLfFreq    {kLfFreqCells,     11, P};
    static const RingDef kLfGain    {kLfGainCells,     11, G};
    static const RingDef kInputTrim {kInputTrimCells,  11, G};
    static const RingDef kFaderLevel{kFaderLevelCells, 11, G};
    static const RingDef kGateRelease  {kGateReleaseCells,   11, P};
    static const RingDef kGateHold     {kGateHoldCells,      11, P};
    static const RingDef kGateThr      {kGateThresholdCells, 11, G};
    static const RingDef kGateRange    {kGateRangeCells,     11, P};
    static const RingDef kCompRelease  {kCompReleaseCells,   11, P};
    static const RingDef kCompThr      {kCompThresholdCells, 11, G};
    static const RingDef kCompRatio    {kCompRatioCells,     11, G};
    static const RingDef kBcRatio   {kBcRatioCells,     7, P};
    static const RingDef kBcScHpf   {kBcScHpfCells,    11, P};
    static const RingDef kBcAttack  {kBcAttackCells,    7, P};
    static const RingDef kBcRelease {kBcReleaseCells,   7, P, kBcReleaseB5Override};
    static const RingDef kBcThr     {kBcThresholdCells,11, G};
    static const RingDef kBcMakeup  {kBcMakeupCells,   11, G};
    static const RingDef kBcMix     {kBcMixCells,      11, G};

    switch (knobId) {
        // EQ
        case knob::kCSLowPass:    return &kLpf;
        case knob::kCSHighPass:   return &kHpf;
        case knob::kCSHfGain:     return &kHfGain;
        case knob::kCSHfFreq:     return &kHfFreq;
        case knob::kCSHmfGain:    return &kHmfGain;
        case knob::kCSHmfFreq:    return &kHmfFreq;
        case knob::kCSHmfQ:       return &kHmfQ;
        case knob::kCSLmfGain:    return &kLmfGain;
        case knob::kCSLmfFreq:    return &kLmfFreq;
        case knob::kCSLmfQ:       return &kLmfQ;
        case knob::kCSLfFreq:     return &kLfFreq;
        case knob::kCSLfGain:     return &kLfGain;
        // Channel Strip I/O
        case knob::kCSInputTrim:      return &kInputTrim;
        case knob::kCSFaderLevel:     return &kFaderLevel;
        // Dyn / Gate
        case knob::kCSGateRelease:    return &kGateRelease;
        case knob::kCSGateHold:       return &kGateHold;
        case knob::kCSGateThreshold:  return &kGateThr;
        case knob::kCSGateRange:      return &kGateRange;
        case knob::kCSCompRelease:    return &kCompRelease;
        case knob::kCSCompThreshold:  return &kCompThr;
        case knob::kCSCompRatio:      return &kCompRatio;
        // Bus Comp
        case knob::kBCRatio:          return &kBcRatio;
        case knob::kBCScHpf:          return &kBcScHpf;
        case knob::kBCAttack:         return &kBcAttack;
        case knob::kBCRelease:        return &kBcRelease;
        case knob::kBCThreshold:      return &kBcThr;
        case knob::kBCMakeup:         return &kBcMakeup;
        case knob::kBCMix:            return &kBcMix;
    }
    return nullptr;
}

// One LED write with an explicit role byte: FF 13 04 <bank> <cell> <b5> <state>.
// buildLedWrite is the same frame with b5 = 0x01.
inline std::vector<uint8_t> ledFrame(uint8_t bank, uint8_t cell, uint8_t b5, uint8_t state)
{
    std::vector<uint8_t> f{0xFF, 0x13, 0x04, bank, cell, b5, state};
    uint32_t sum = 0;
    for (size_t k = 1; k < f.size(); ++k) sum += f[k];
    f.push_back(static_cast<uint8_t>(sum & 0xFF));
    return f;
}

// The section role byte of a pot ring (decoded from SSL 360's captures uc1_28,
// uc1_29, dual_40): EQ, Input Trim and the bus-comp pots 0x00, BC Mix, the output
// pot and the Dyn/Gate pots 0x01.
inline uint8_t ringB5(uint8_t knobId)
{
    return (knobId == knob::kBCMix || knobId == knob::kCSFaderLevel
            || (knobId >= 0x17 && knobId <= 0x1D)) ? 0x01 : 0x00;
}

// A ring at `normalized` (0..1): one dot, Position or Gradient as RingDef says,
// dimmed to 0x33 when `dim`. `last` is the caller's per-cell cache (selection |
// brightness << 8); only changed cells come back. Empty for a knob without a ring.
inline std::vector<std::vector<uint8_t>> ringFrames(uint8_t knobId, double normalized, bool dim,
                                                    std::vector<uint16_t>& last)
{
    std::vector<std::vector<uint8_t>> out;
    const RingDef* def = ringFor(knobId);
    if (!def) return out;
    if (normalized < 0.0) normalized = 0.0;
    if (normalized > 1.0) normalized = 1.0;
    if (static_cast<int>(last.size()) != def->nCells) last.assign(def->nCells, 0xFFFF);
    const uint8_t brFull = dim ? 0x33 : 0xFF;
    std::vector<uint8_t> target(def->nCells, 0);
    std::vector<uint8_t> brTarget(def->nCells, 0);
    if (def->mode == RingMode::Gradient) {
        // x3 resolution: the current LED full, the next one fading in 0x19, 0x4C.
        const int subMax = (def->nCells - 1) * 3;
        int k = static_cast<int>(normalized * subMax + 0.5);
        if (k < 0) k = 0;
        if (k > subMax) k = subMax;
        const int mainCell = k / 3;
        const int frac     = k % 3;
        target[mainCell] = 1;
        brTarget[mainCell] = brFull;
        if (frac > 0 && mainCell + 1 < def->nCells)
            brTarget[mainCell + 1] = (frac == 1) ? 0x19 : 0x4C;
    } else {
        const double f = normalized * (def->nCells - 1);
        int idx = static_cast<int>(f + 0.5);
        if (idx < 0) idx = 0;
        if (idx >= def->nCells) idx = def->nCells - 1;
        target[idx] = 1;
        brTarget[idx] = brFull;
    }
    const uint8_t b5Default = ringB5(knobId);
    for (int i = 0; i < def->nCells; ++i) {
        const uint8_t selState = target[i] ? 0x01 : 0x00;
        const uint16_t want = static_cast<uint16_t>(selState)
                            | (static_cast<uint16_t>(brTarget[i]) << 8);
        if (last[i] == want) continue;
        last[i] = want;
        const uint8_t cell = def->cells[i];
        const uint8_t b5 = def->b5Override ? def->b5Override[i] : b5Default;
        out.push_back(ledFrame(0x01, cell, b5, selState));
        out.push_back(ledFrame(0x02, cell, b5, brTarget[i]));
    }
    return out;
}

// Every cell of a ring dark, through the same cache.
inline std::vector<std::vector<uint8_t>> ringClearFrames(uint8_t knobId, std::vector<uint16_t>& last)
{
    std::vector<std::vector<uint8_t>> out;
    const RingDef* def = ringFor(knobId);
    if (!def) return out;
    if (static_cast<int>(last.size()) != def->nCells) last.assign(def->nCells, 0xFFFF);
    const uint8_t b5Default = ringB5(knobId);
    for (int i = 0; i < def->nCells; ++i) {
        constexpr uint16_t want = 0x0000;
        if (last[i] == want) continue;
        last[i] = want;
        const uint8_t cell = def->cells[i];
        const uint8_t b5 = def->b5Override ? def->b5Override[i] : b5Default;
        out.push_back(ledFrame(0x01, cell, b5, 0x00));
        out.push_back(ledFrame(0x02, cell, b5, 0x00));
    }
    return out;
}

// A key's lamp: off, on, or on dimmed. Three groups, measured on the device:
//  · Dyn / Gate / SC keys (FAST ATT, PEAK, DYN IN, EXPAND, SC LISTEN): selection
//    and brightness, role byte 0x01.
//  · EQ keys (HF BELL, EQ TYPE, EQ IN, LF BELL): the same pair on role byte 0x00.
//    SSL 360 sends one frame there, but on Rea-Sixty that one frame does not light.
//  · the rest one frame: SOLO, CUT, POLARITY, CHANNEL IN, BUS COMP IN on bank 0x01
//    with 0x01 for on (no dim), SOLO CLEAR 0x01, FINE on its own cell 0xFF / 0x33.
// Empty for a key without a lamp.
inline std::vector<std::vector<uint8_t>> buttonLedFrames(uint8_t buttonId, bool on, bool dim)
{
    std::vector<std::vector<uint8_t>> out;
    const led::Cell cell = cellForButton(buttonId);
    if (cell.bank == 0 && cell.cell == 0) return out;
    const bool isDyn = buttonId == button::kFastAttComp || buttonId == button::kPeak
                    || buttonId == button::kDynIn       || buttonId == button::kExpand
                    || buttonId == button::kFastAttGate || buttonId == button::kScListen;
    const bool isEq  = buttonId == button::kHfBell || buttonId == button::kEqType
                    || buttonId == button::kEqIn   || buttonId == button::kLfBell;
    if (isDyn || isEq) {
        const uint8_t b5  = isDyn ? 0x01 : 0x00;
        const uint8_t bri = !on ? 0x00 : (dim ? 0x33 : 0xFF);
        out.push_back(ledFrame(0x01, cell.cell, b5, on ? 0x01 : 0x00));
        out.push_back(ledFrame(0x02, cell.cell, b5, bri));
        return out;
    }
    uint8_t bank = cell.bank;
    uint8_t stateOn = led::kStateOn;
    if (buttonId == button::kSoloClear) {
        stateOn = 0x01;
    } else if (buttonId == button::kSolo || buttonId == button::kCut || buttonId == button::kPolarity
               || buttonId == button::kChannelIn || buttonId == button::kBusCompIn) {
        bank = 0x01;
        stateOn = 0x01;
    }
    uint8_t stateByte;
    if (!on)                                  stateByte = led::kStateOff;
    else if (dim && stateOn == led::kStateOn) stateByte = led::kStateDim;
    else                                      stateByte = stateOn;
    out.push_back(buildLedWrite(bank, cell.cell, stateByte));
    return out;
}

// ⇨ THE CHANNEL STRIP's I/O METERS (cell map from uc1_13_vu_meters, 2026-04-28;
// moved out of UC1Surface::pushCsVu 04.12.2026, shared with ORC). Each meter is
// 16 LEDs, two cells per LED (L, R interleaved), bank 0x01, binary 0x01 / 0x00.
// Input: role byte 0x00, cells from 0xA0. Output: role byte 0x01, cells from
// 0x18. LED i lights at kIoMeterDb[i] dBFS, -60 at the bottom, 0 = clip on top.
inline constexpr int     kIoMeterLeds = 16;
inline constexpr float   kIoMeterDb[kIoMeterLeds] = {
    -60.f, -50.f, -40.f, -30.f, -27.f, -24.f, -21.f, -18.f,
    -15.f, -12.f,  -9.f,  -6.f,  -3.f,  -2.f,  -1.f,   0.f,
};
inline constexpr uint8_t kIoMeterUnknown = 0xFE;   // a cache entry nothing was sent for yet

// One meter at `dbL` / `dbR`. `lastL` / `lastR` are the caller's per-LED caches
// (start them at kIoMeterUnknown); only changed cells come back.
//  · Tolerance 0.1 dB: a tone at exactly a labelled level lights that LED (a
//    measured peak sits a sliver below the true level; Frank 2026-06-01).
//  · Hysteresis 0.6 dB: once lit, an LED stays lit until the level drops that
//    far below its threshold, so a steady tone on a boundary does not flicker.
inline std::vector<std::vector<uint8_t>> ioMeterFrames(bool output, float dbL, float dbR,
                                                       uint8_t (&lastL)[kIoMeterLeds],
                                                       uint8_t (&lastR)[kIoMeterLeds])
{
    constexpr float kLedTolDb  = 0.1f;
    constexpr float kLedHystDb = 0.6f;
    const uint8_t base  = output ? 0x18 : 0xA0;
    const uint8_t byte5 = output ? 0x01 : 0x00;
    auto ledOn = [&](float db, int i, uint8_t prev) -> uint8_t {
        const float onTh = kIoMeterDb[i] - kLedTolDb;
        if (prev == 0x01) return (db >= onTh - kLedHystDb) ? 0x01 : 0x00;
        return (db >= onTh) ? 0x01 : 0x00;
    };
    std::vector<std::vector<uint8_t>> out;
    for (int i = 0; i < kIoMeterLeds; ++i) {
        const uint8_t targetL = ledOn(dbL, i, lastL[i]);
        const uint8_t targetR = ledOn(dbR, i, lastR[i]);
        if (lastL[i] != targetL) {
            lastL[i] = targetL;
            out.push_back(ledFrame(0x01, static_cast<uint8_t>(base + 2 * i), byte5, targetL));
        }
        if (lastR[i] != targetR) {
            lastR[i] = targetR;
            out.push_back(ledFrame(0x01, static_cast<uint8_t>(base + 2 * i + 1), byte5, targetR));
        }
    }
    return out;
}

// ⇨ THE CHANNEL STRIP'S GAIN-REDUCTION LADDERS (comp 0x5C..0x60, gate 0x61..0x65),
// out of UC1Surface::pushGainReduction (17.12.2026) so ORC's extensions draw them
// with the same bytes. Five LEDs, six steps each, over SSL's 3/6/10/14/20 dB
// segments: the same sub-step as the UF8's GR byte (uf8::grByteFromDb).
constexpr uint8_t kGrCompCell = 0x5C, kGrGateCell = 0x61;

inline int grSubStep(float dB)
{
    constexpr int kSubsTotal = 30;
    if (dB <= 0) return 0;
    double s;
    if      (dB <=  3.0) s =       (dB        ) * (6.0 / 3.0);
    else if (dB <=  6.0) s =  6.0 + (dB -  3.0) * (6.0 / 3.0);
    else if (dB <= 10.0) s = 12.0 + (dB -  6.0) * (6.0 / 4.0);
    else if (dB <= 14.0) s = 18.0 + (dB - 10.0) * (6.0 / 4.0);
    else if (dB <= 20.0) s = 24.0 + (dB - 14.0) * (6.0 / 6.0);
    else                  s = static_cast<double>(kSubsTotal);
    int r = static_cast<int>(std::lround(s));
    if (r < 0)          r = 0;
    if (r > kSubsTotal) r = kSubsTotal;
    return r;
}

// The five LEDs' brightness for a sub-step: full below, the active one at its step.
inline void grLadderTargets(int subStep, uint8_t (&out)[5])
{
    static const uint8_t kLevels[6] = {0x03, 0x19, 0x2D, 0x54, 0x99, 0xFF};
    constexpr int kSubsPerLed = 6, kSubsTotal = 30;
    if (subStep < 0) subStep = 0;
    if (subStep >= kSubsTotal) {
        for (auto& o : out) o = 0xFF;
        return;
    }
    const int active = subStep / kSubsPerLed;   // 0..4
    const int sub    = subStep % kSubsPerLed;   // 0..5
    for (int i = 0; i < 5; ++i) out[i] = 0;
    for (int i = 0; i < active; ++i) out[i] = 0xFF;
    out[active] = (subStep == 0) ? 0x00 : kLevels[sub];
}

// What one ladder showed last: brightness (0xFE = unknown) and selection.
struct GrLadder {
    uint8_t bri[5] = {0xFE, 0xFE, 0xFE, 0xFE, 0xFE};
    uint8_t sel[5] = {0, 0, 0, 0, 0};
};

// The frames for one ladder, as SSL 360° sends them (dual_35): bank 0x01 only on a
// cell's activation edge (preset bank 0x02 to dark first), then bank 0x02 for every
// lit cell and every cell that changed. Nothing when no brightness changed.
inline std::vector<std::vector<uint8_t>> grLadderFrames(uint8_t baseCell, const uint8_t (&target)[5], GrLadder& c)
{
    std::vector<std::vector<uint8_t>> out;
    bool anyChanged = false;
    for (int i = 0; i < 5; ++i)
        if (target[i] != c.bri[i]) { anyChanged = true; break; }
    if (!anyChanged) return out;
    for (int i = 0; i < 5; ++i) {
        const uint8_t cell = static_cast<uint8_t>(baseCell + i);
        const uint8_t newSel = target[i] ? 0x01 : 0x00;
        if (newSel != c.sel[i]) {
            if (newSel == 0x01) {
                out.push_back(buildLedWrite(0x02, cell, 0x00));
                out.push_back(buildLedWrite(0x01, cell, 0x01));
            } else {
                out.push_back(buildLedWrite(0x01, cell, 0x00));
            }
            c.sel[i] = newSel;
        }
    }
    for (int i = 0; i < 5; ++i) {
        const uint8_t cell = static_cast<uint8_t>(baseCell + i);
        if (target[i] != 0 || c.bri[i] != target[i]) out.push_back(buildLedWrite(0x02, cell, target[i]));
        c.bri[i] = target[i];
    }
    return out;
}

} // namespace uc1
