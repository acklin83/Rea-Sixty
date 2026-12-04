#pragma once
//
// ⇨ DAW PROFILES (ORC DAW Bridge plan, block E1). A profile is data, not code per
// DAW: what the settings page calls it, which program it is (so ORC knows when it
// quits, Frank 04.12.2026: MCU has no goodbye), the soft keys and the global keys.
//
// ⛔ THE FACTORY TABLES COME FROM SSL's UF8 USER GUIDE (Rev11, docs/docs), page
// in the comment, never from memory. Factory profiles never change; a user's own
// profile is a copy of one, with its own keys (Frank 04.12.2026), kept by
// DawProfileStore.h.
//
// A key carries an action: "mcu:0x5E" sends that MCU note (McuLayer.h, mcu::note),
// held and let go; any other text is an ORC builtin (sleep, the media keys ...);
// "" does nothing. What the surface does itself in every profile (NORM/REC for SEL,
// V-POT and 1-5 for the soft-key bank, NAV and the encoder push for the CHANNEL
// encoder) is not here but in the DAW face (Uf8Faces.cpp).

#include "McuLayer.h"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace orc::daw {

// A profile key's action for an MCU note, "mcu:0x5E", and back (-1: not one).
inline std::string mcuId(int note)
{
    char b[16];
    snprintf(b, sizeof(b), "mcu:0x%02X", note & 0x7F);
    return b;
}
inline int noteOfId(const std::string& id)
{
    if (id.rfind("mcu:", 0) != 0) return -1;
    char* end = nullptr;
    const long n = std::strtol(id.c_str() + 4, &end, 0);
    return (end && *end == 0 && n >= 0 && n < 0x80) ? static_cast<int>(n) : -1;
}

struct ProfileKey {
    std::string action;   // "mcu:0x5E", an ORC builtin, or "" for nothing
    std::string label;    // on the scribble above a soft key, 8 characters at most
    bool operator==(const ProfileKey&) const = default;
};

constexpr int kSoftBanks = 6;  // V-POT, 1-5

struct Profile {
    std::string name;   // on the settings page and the UF8's scribble
    std::string app;    // the DAW's bundle identifier on the Mac, "" = not watched
    std::array<std::array<ProfileKey, 8>, kSoftBanks> soft{};
    // Every other UF8 key by its id (mcu::uf8key): its action, "" none.
    std::array<std::string, 128> global{};
};

// The global keys a profile sets, in the settings page's order, with their names.
struct GlobalKey { std::uint8_t id; const char* name; };
inline const std::vector<GlobalKey>& globalKeys()
{
    namespace k = mcu::uf8key;
    static const std::vector<GlobalKey> v = {
        { k::Quick1, "QUICK 1" }, { k::Quick2, "QUICK 2" }, { k::Quick3, "QUICK 3" },
        { k::Flip, "FLIP" }, { k::Pan, "PAN" }, { k::Plugin, "PLUG-IN" }, { k::Fine, "FINE" },
        { k::AutoOff, "OFF" }, { k::AutoRead, "READ" }, { k::AutoWrite, "WRITE" },
        { k::AutoTrim, "TRIM" }, { k::AutoLatch, "LATCH" }, { k::AutoTouch, "TOUCH" },
        { k::ZoomUp, "Cursor up" }, { k::ZoomDown, "Cursor down" }, { k::ZoomLeft, "Cursor left" },
        { k::ZoomRight, "Cursor right" }, { k::ZoomCentre, "Cursor centre" },
        { k::NudgeKey, "NUDGE" }, { k::Focus, "FOCUS" }, { k::Auto, "AUTO" },
        { static_cast<std::uint8_t>(k::SendPlugin1 + 0), "SEND/PLUG-IN 1" },
        { static_cast<std::uint8_t>(k::SendPlugin1 + 1), "SEND/PLUG-IN 2" },
        { static_cast<std::uint8_t>(k::SendPlugin1 + 2), "SEND/PLUG-IN 3" },
        { static_cast<std::uint8_t>(k::SendPlugin1 + 3), "SEND/PLUG-IN 4" },
        { static_cast<std::uint8_t>(k::SendPlugin1 + 4), "SEND/PLUG-IN 5" },
        { static_cast<std::uint8_t>(k::SendPlugin1 + 5), "SEND/PLUG-IN 6" },
        { static_cast<std::uint8_t>(k::SendPlugin1 + 6), "SEND/PLUG-IN 7" },
        { static_cast<std::uint8_t>(k::SendPlugin1 + 7), "SEND/PLUG-IN 8" },
        { k::Foot1, "FOOT 1" }, { k::Foot2, "FOOT 2" },
    };
    return v;
}

// Every MCU key a profile can send, with the name the settings page shows.
struct McuKeyName { int note; const char* name; };
inline const std::vector<McuKeyName>& mcuKeyNames()
{
    namespace n = mcu::note;
    static const std::vector<McuKeyName> v = {
        { n::Track, "Track" }, { n::Send, "Send" }, { n::Pan, "Pan" }, { n::Plugin, "Plug-in" },
        { n::Eq, "EQ" }, { n::Instrument, "Instrument" },
        { n::BankLeft, "Bank left" }, { n::BankRight, "Bank right" },
        { n::ChannelLeft, "Channel left" }, { n::ChannelRight, "Channel right" },
        { n::Flip, "Flip" }, { n::Global, "Global View" }, { n::NameValue, "Name/Value" },
        { n::SmpteBeats, "SMPTE/Beats" },
        { n::F1 + 0, "F1" }, { n::F1 + 1, "F2" }, { n::F1 + 2, "F3" }, { n::F1 + 3, "F4" },
        { n::F1 + 4, "F5" }, { n::F1 + 5, "F6" }, { n::F1 + 6, "F7" }, { n::F1 + 7, "F8" },
        { n::GvMidi, "View: MIDI" }, { n::GvInputs, "View: Inputs" }, { n::GvAudio, "View: Audio" },
        { n::GvInstr, "View: Instruments" }, { n::GvAux, "View: Aux" }, { n::GvBusses, "View: Busses" },
        { n::GvOutputs, "View: Outputs" }, { n::GvUser, "View: User" },
        { n::Shift, "Shift" }, { n::Option, "Option" }, { n::Control, "Control" }, { n::Alt, "Alt/Cmd" },
        { n::Read, "Read" }, { n::Write, "Write" }, { n::Trim, "Trim" }, { n::Touch, "Touch" },
        { n::Latch, "Latch" }, { n::Group, "Group" },
        { n::Save, "Save" }, { n::Undo, "Undo" }, { n::Cancel, "Cancel" }, { n::Enter, "Enter" },
        { n::Marker, "Marker" }, { n::Nudge, "Nudge" }, { n::Cycle, "Cycle" }, { n::Drop, "Drop" },
        { n::Replace, "Replace" }, { n::Click, "Click" }, { n::SoloKey, "Solo (global)" },
        { n::Rewind, "Rewind" }, { n::Forward, "Forward" }, { n::Stop, "Stop" }, { n::Play, "Play" },
        { n::Record, "Record" },
        { n::Up, "Up" }, { n::Down, "Down" }, { n::Left, "Left" }, { n::Right, "Right" },
        { n::Zoom, "Zoom" }, { n::Scrub, "Scrub" }, { n::UserA, "User A" }, { n::UserB, "User B" },
    };
    return v;
}

// Logic Pro. SSL UF8 User Guide Rev11, Logic tutorial p. 41-48 (banks p. 47/48),
// as the plan's table E2 that Frank approved (B1-B4, 04.12.2026). The bundle
// identifier read from /Applications/Logic Pro.app on the Mac Studio, 04.12.2026.
inline Profile logicProfile()
{
    namespace n = mcu::note;
    namespace k = mcu::uf8key;
    auto K = [](int note, const char* label) { return ProfileKey{ mcuId(note), label }; };
    Profile p;
    p.name = "Logic";
    p.app  = "com.apple.logic10";
    p.soft = {{
        // V-POT: the V-Pot assignments and two of Logic's MCU views.
        {{ K(n::Send, "SEND"), K(n::Instrument, "INSTR"), K(n::Eq, "EQ"), K(n::Track, "TRACK"),
           K(n::Group, "GROUP"), K(n::Marker, "MARKER"), K(n::Nudge, "NUDGE"), {} }},
        // 1: transport.
        {{ K(n::Rewind, "REW"), K(n::Forward, "FWD"), K(n::Stop, "STOP"), K(n::Play, "PLAY"),
           K(n::Record, "REC"), K(n::Cycle, "CYCLE"), {}, {} }},
        // 2: recording and the solo key (MCU's, not a strip's).
        {{ K(n::Click, "CLICK"), K(n::Drop, "DROP"), K(n::Replace, "REPLACE"), K(n::Marker, "MARKER"),
           K(n::SoloKey, "SOLO"), {}, K(n::Nudge, "NUDGE"), K(n::Scrub, "SCRUB") }},
        // 3: modifiers and utilities.
        {{ K(n::Control, "CTRL"), K(n::Option, "OPT"), K(n::Alt, "ALT"), K(n::Shift, "SHIFT"),
           K(n::Save, "SAVE"), K(n::Undo, "UNDO"), K(n::Cancel, "CANCEL"), K(n::Enter, "ENTER") }},
        // 4: Global View.
        {{ K(n::GvMidi, "MIDI"), K(n::GvInputs, "INPUTS"), K(n::GvAudio, "AUDIO"), K(n::GvInstr, "INSTR"),
           K(n::GvAux, "AUX"), K(n::GvBusses, "BUSSES"), K(n::GvOutputs, "OUTPUTS"), K(n::GvUser, "USER") }},
        // 5: function keys.
        {{ K(n::F1 + 0, "F1"), K(n::F1 + 1, "F2"), K(n::F1 + 2, "F3"), K(n::F1 + 3, "F4"),
           K(n::F1 + 4, "F5"), K(n::F1 + 5, "F6"), K(n::F1 + 6, "F7"), K(n::F1 + 7, "F8") }},
    }};
    auto G = [&](std::uint8_t id, int note) { p.global[id] = mcuId(note); };
    G(k::Flip, n::Flip);
    G(k::Pan, n::Pan);
    G(k::Plugin, n::Plugin);
    G(k::AutoRead, n::Read);
    G(k::AutoWrite, n::Write);
    G(k::AutoTrim, n::Trim);
    G(k::AutoLatch, n::Latch);
    G(k::AutoTouch, n::Touch);
    G(k::ZoomUp, n::Up);
    G(k::ZoomDown, n::Down);
    G(k::ZoomLeft, n::Left);
    G(k::ZoomRight, n::Right);
    G(k::ZoomCentre, n::Zoom);
    // FINE is Logic's Cmd/Alt modifier, held (p. 44).
    G(k::Fine, n::Alt);
    // QUICK 2: the AUX view, QUICK 3: Global View on/off (p. 44). QUICK 1 shows
    // the mixer, a Logic key command with no MCU note: nothing until a key can
    // send a key command (plan block I).
    G(k::Quick2, n::GvAux);
    G(k::Quick3, n::Global);
    G(k::Foot1, n::UserA);
    G(k::Foot2, n::UserB);
    return p;
}

// The factory profiles, in the settings page's order.
inline const std::vector<Profile>& factoryProfiles()
{
    static const std::vector<Profile> v = { logicProfile() };
    return v;
}

} // namespace orc::daw
