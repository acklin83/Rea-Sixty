#pragma once
//
// The UC1's pots and keys by name: what an extension calls them (onKnob, show{ knobs,
// keys }) and the roles of a channel strip in the DAW bridge's protocol (plan 20,
// U-D3, DawUc1.h). The ids are the device's (UC1Protocol.h knob:: and button::).
// PRESETS has a name since 17.12.2026 (Frank: "Der Fläche geben"): it is the
// face's key like any other; only 360 stays ORC's.
// Header only, so the bridge and its tests need nothing of the extensions.

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>

namespace orc::ext {

namespace uc1names {
inline constexpr std::pair<std::uint8_t, const char*> kUc1Knobs[] = {
    { 0x00, "lowPass" },   { 0x01, "highPass" },  { 0x02, "hfGain" },    { 0x03, "hfFreq" },
    { 0x04, "hmfGain" },   { 0x05, "hmfFreq" },   { 0x06, "hmfQ" },      { 0x07, "lmfGain" },
    { 0x08, "lmfFreq" },   { 0x09, "lmfQ" },      { 0x0A, "lfFreq" },    { 0x0B, "lfGain" },
    { 0x0C, "inputTrim" }, { 0x0D, "channel" },
    { 0x0E, "bcRatio" },   { 0x0F, "bcScHpf" },   { 0x10, "bcAttack" },  { 0x11, "bcRelease" },
    { 0x12, "bcThreshold" }, { 0x13, "bcMakeup" }, { 0x14, "bcMix" },    { 0x15, "bcEncoder" },
    { 0x16, "level" },
    { 0x17, "gateRelease" }, { 0x18, "gateHold" }, { 0x19, "gateThreshold" }, { 0x1A, "gateRange" },
    { 0x1B, "compRelease" }, { 0x1C, "compThreshold" }, { 0x1D, "compRatio" },
};
inline constexpr std::pair<std::uint8_t, const char*> kUc1Buttons[] = {
    { 0x08, "hfBell" },     { 0x09, "eqType" },    { 0x0A, "eqIn" },      { 0x0B, "lfBell" },
    { 0x0C, "busCompIn" },  { 0x0D, "bcEncoderPush" },
    { 0x0E, "back" },       { 0x0F, "confirm" },   { 0x10, "routing" },   { 0x11, "presets" },
    { 0x13, "magnifier" },
    { 0x14, "fastAttComp" }, { 0x15, "peak" },     { 0x16, "dynIn" },     { 0x17, "expand" },
    { 0x18, "fastAttGate" }, { 0x19, "polarity" }, { 0x1A, "scListen" },  { 0x1B, "soloClear" },
    { 0x1C, "solo" },       { 0x1D, "cut" },       { 0x1E, "channelIn" }, { 0x1F, "fine" },
};

} // namespace uc1names

inline const char* uc1KnobName(std::uint8_t id)
{
    for (const auto& [k, n] : uc1names::kUc1Knobs) if (k == id) return n;
    return nullptr;
}
inline int uc1KnobId(const std::string& name)
{
    for (const auto& [k, n] : uc1names::kUc1Knobs) if (name == n) return k;
    return -1;
}
inline const char* uc1ButtonName(std::uint8_t id)
{
    for (const auto& [k, n] : uc1names::kUc1Buttons) if (k == id) return n;
    return nullptr;
}
inline int uc1ButtonId(const std::string& name)
{
    for (const auto& [k, n] : uc1names::kUc1Buttons) if (name == n) return k;
    return -1;
}

} // namespace orc::ext
