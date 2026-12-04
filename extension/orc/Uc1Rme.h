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
//   · HF = band 3, HMF = band 2, LMF = band 1 (it has a Q; Frank 04.12.2026 after
//     the first test, LF first); LF, LPF dark.
//   · The bus-comp row is the channel's compressor (it has a stepless attack).
//   · The channel strip's compressor pots are AutoLevel.
//   · The gate's threshold and range are the expander.
//   · Output (the channel-strip fader pot) is the channel's level, its fader in
//     TotalMix (Frank 04.12.2026 after the first test; dark first).
//   · Gate Hold / Release dark.
// The UC1's own display names the parameter while it is turned, so a control
// that means something else here says so.
//
// Header only, no device, no TotalMix: tests/test_uc1_rme.cpp reads it.

#include "UC1Protocol.h"
#include "Uc1Leds.h"

#include <cstdint>

namespace orc::uc1rme {

// A knob: the parameter it turns, and whether it reads out in the bus-comp zone
// (0x05) rather than the channel-strip zone (0x03). `level`: not a parameter but
// the channel's level, its fader (RmeInput::nudgeLevel). Neither = dark.
struct Knob { const char* param = nullptr; bool busComp = false; bool level = false; };
// What note_ records for the level, so the readout knows it is not a parameter.
inline constexpr const char* kLevel = "level";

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
        case k::kCSLmfGain:   return { "b1gain" };
        case k::kCSLmfFreq:   return { "b1freq" };
        case k::kCSLmfQ:      return { "b1q" };
        // Input, and the channel's fader on the output pot
        case k::kCSInputTrim: return { "gain" };
        case k::kCSFaderLevel: return { nullptr, false, true };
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
// `lamp`: the key's lamp shows a state here. Its cell and frames are
// uc1::buttonLedFrames' (Uc1Leds.h), shared with Rea-Sixty.
struct Key { Kind kind = Kind::None; const char* param = nullptr; bool lamp = false; };

inline Key key(std::uint8_t id)
{
    namespace b = ::uc1::button;
    switch (id) {
        case b::kEqIn:      return { Kind::Toggle, "eq_on",  true };
        case b::kEqType:    return { Kind::Toggle, "lc_on",  true };
        case b::kHfBell:    return { Kind::Shelf,  "b3type", true };
        case b::kLfBell:    return { Kind::Shelf,  "b1type", true };
        case b::kBusCompIn: return { Kind::Toggle, "dyn_on", true };
        case b::kDynIn:     return { Kind::Toggle, "dyn_on", true };
        case b::kExpand:    return { Kind::Toggle, "al_on",  true };
        case b::kPolarity:  return { Kind::Toggle, "phase",  true };
        case b::kChannelIn: return { Kind::Toggle, "48v",    true };
        case b::kSolo:      return { Kind::Solo,   nullptr,  true };
        case b::kCut:       return { Kind::Cut,    nullptr,  true };
        case b::kFine:      return { Kind::Fine,   nullptr,  true };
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
// The keys with a lamp that do nothing on TotalMix: dark, so none of them looks live.
inline constexpr std::uint8_t kDarkKeys[] = {
    ::uc1::button::kFastAttComp, ::uc1::button::kPeak, ::uc1::button::kFastAttGate,
    ::uc1::button::kScListen, ::uc1::button::kSoloClear,
};

// Every pot with a ring (Uc1Leds.h ringFor), for painting mapped ones and
// darkening the rest.
inline constexpr std::uint8_t kRingKnobs[] = {
    ::uc1::knob::kCSLowPass, ::uc1::knob::kCSHighPass, ::uc1::knob::kCSHfGain, ::uc1::knob::kCSHfFreq,
    ::uc1::knob::kCSHmfGain, ::uc1::knob::kCSHmfFreq, ::uc1::knob::kCSHmfQ, ::uc1::knob::kCSLmfGain,
    ::uc1::knob::kCSLmfFreq, ::uc1::knob::kCSLmfQ, ::uc1::knob::kCSLfFreq, ::uc1::knob::kCSLfGain,
    ::uc1::knob::kCSInputTrim, ::uc1::knob::kCSFaderLevel, ::uc1::knob::kCSGateRelease,
    ::uc1::knob::kCSGateHold, ::uc1::knob::kCSGateThreshold, ::uc1::knob::kCSGateRange,
    ::uc1::knob::kCSCompRelease, ::uc1::knob::kCSCompThreshold, ::uc1::knob::kCSCompRatio,
    ::uc1::knob::kBCRatio, ::uc1::knob::kBCScHpf, ::uc1::knob::kBCAttack, ::uc1::knob::kBCRelease,
    ::uc1::knob::kBCThreshold, ::uc1::knob::kBCMakeup, ::uc1::knob::kBCMix,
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
