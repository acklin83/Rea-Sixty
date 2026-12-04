#pragma once
//
// ⇨ THE UC1 ON TOTALMIX (ORC DAW Bridge plan, block U-2; table approved by Frank
// 04.12.2026). Which UC1 control drives which parameter of the selected TotalMix
// channel. The parameters are RmeStrip's catalogue ids (RmeStrip.cpp, RME's OSC
// sheet), so every range, step, label and value text is the one the UF1 and the
// UF8 already show; nothing here knows a range.
//
// TotalMix has three EQ bands, a low cut, a compressor, an expander, AutoLevel.
// The UC1 is laid out for SSL's channel strip and bus compressor. Approved:
//   · HF = band 3, HMF = band 2, LF = band 1; LMF, LPF dark.
//   · The bus-comp row is the channel's compressor (it has a stepless attack).
//   · The channel strip's compressor pots are AutoLevel.
//   · The gate's threshold and range are the expander.
//   · Output (the channel-strip fader pot) and Gate Hold / Release dark.
// The UC1's own display names the parameter while it is turned, so a control
// that means something else here says so.
//
// Header only, no device, no TotalMix: tests/test_uc1_rme.cpp reads it.

#include "UC1Protocol.h"

#include <cstdint>

namespace orc::uc1rme {

// A knob: the parameter it turns, and whether it reads out in the bus-comp zone
// (0x05) rather than the channel-strip zone (0x03). nullptr = the knob is dark.
struct Knob { const char* param = nullptr; bool busComp = false; };

inline Knob knob(std::uint8_t id)
{
    namespace k = ::uc1::knob;
    switch (id) {
        // EQ and filters
        case k::kCSHighPass:  return { "lc_freq" };
        case k::kCSHfGain:    return { "b3gain" };
        case k::kCSHfFreq:    return { "b3freq" };
        case k::kCSHmfGain:   return { "b2gain" };
        case k::kCSHmfFreq:   return { "b2freq" };
        case k::kCSHmfQ:      return { "b2q" };
        case k::kCSLfGain:    return { "b1gain" };
        case k::kCSLfFreq:    return { "b1freq" };
        // Input
        case k::kCSInputTrim: return { "gain" };
        // Gate = expander
        case k::kCSGateThreshold: return { "expthres" };
        case k::kCSGateRange:     return { "expratio" };
        // Channel-strip compressor = AutoLevel
        case k::kCSCompThreshold: return { "headroom" };
        case k::kCSCompRatio:     return { "maxgain" };
        case k::kCSCompRelease:   return { "risetime" };
        // Bus-comp row = the channel's compressor
        case k::kBCThreshold: return { "compthres", true };
        case k::kBCRatio:     return { "compratio", true };
        case k::kBCAttack:    return { "attack",    true };
        case k::kBCRelease:   return { "release",   true };
        case k::kBCMakeup:    return { "dyngain",   true };
        default:              return {};
    }
}

// A key. Toggle: RmeStrip::press on `param`. Shelf: the band's form between
// Bell (0) and Shelf (1), its lamp lit on Bell, as SSL's HF / LF BELL.
enum class Kind : std::uint8_t {
    None, Toggle, Shelf, Solo, Cut, Fine, Settings, Presets, Back, Confirm,
};
struct Key { Kind kind = Kind::None; const char* param = nullptr; ::uc1::led::Cell cell{}; bool lamp = false; };

inline Key key(std::uint8_t id)
{
    namespace b = ::uc1::button;
    namespace l = ::uc1::led;
    switch (id) {
        case b::kEqIn:      return { Kind::Toggle, "eq_on",  l::kEqIn,      true };
        case b::kEqType:    return { Kind::Toggle, "lc_on",  l::kEqType,    true };
        case b::kHfBell:    return { Kind::Shelf,  "b3type", l::kHfBell,    true };
        case b::kLfBell:    return { Kind::Shelf,  "b1type", l::kLfBell,    true };
        case b::kBusCompIn: return { Kind::Toggle, "dyn_on", l::kBusCompIn, true };
        case b::kDynIn:     return { Kind::Toggle, "dyn_on", l::kDynIn,     true };
        case b::kExpand:    return { Kind::Toggle, "al_on",  l::kExpand,    true };
        case b::kPolarity:  return { Kind::Toggle, "phase",  l::kPolarity,  true };
        case b::kChannelIn: return { Kind::Toggle, "48v",    l::kChannelIn, true };
        case b::kSolo:      return { Kind::Solo,   nullptr,  l::kSolo,      true };
        case b::kCut:       return { Kind::Cut,    nullptr,  l::kCut,       true };
        case b::kFine:      return { Kind::Fine,   nullptr,  l::kFine,      true };
        case b::k360:       return { Kind::Settings };
        case b::kPresets:   return { Kind::Presets };
        case b::kBack:      return { Kind::Back };
        case b::kConfirm:   return { Kind::Confirm };
        case b::kSecEncPush:return { Kind::Confirm };
        default:            return {};
    }
}

// Every key with a lamp, for painting and for darkening the rest.
inline constexpr std::uint8_t kLampKeys[] = {
    ::uc1::button::kEqIn, ::uc1::button::kEqType, ::uc1::button::kHfBell, ::uc1::button::kLfBell,
    ::uc1::button::kBusCompIn, ::uc1::button::kDynIn, ::uc1::button::kExpand,
    ::uc1::button::kPolarity, ::uc1::button::kChannelIn, ::uc1::button::kSolo,
    ::uc1::button::kCut, ::uc1::button::kFine,
};
// The keys that do nothing on TotalMix: dark, so none of them looks live.
inline constexpr ::uc1::led::Cell kDarkCells[] = {
    ::uc1::led::kFastAttComp, ::uc1::led::kPeak, ::uc1::led::kFastAttGate, ::uc1::led::kScListen,
};

// Four characters for the model field: which row the channel is on.
inline const char* rowTag(int row)
{
    switch (row) {
        case 0:  return "IN  ";
        case 1:  return "PB  ";
        case 2:  return "OUT ";
        default: return "FX  ";
    }
}

} // namespace orc::uc1rme
