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
// held and let go; "" does nothing. Only the DAW's own MCU commands (Profile::
// commands), nothing of ORC's (Frank 04.12.2026). What the surface does itself in every profile (NORM/REC for SEL,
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
    std::string action;   // "mcu:0x5E", or "" for nothing
    std::string label;    // on the scribble above a soft key, 8 characters at most
    bool operator==(const ProfileKey&) const = default;
};

constexpr int kSoftBanks = 6;  // V-POT, 1-5

// One MCU command a profile offers, under the name its DAW gives it (SSL's
// "Assignable DAW Commands List" of that DAW). Frank 04.12.2026: a DAW key picks
// only from its DAW's MCU commands, nothing of ORC's or TotalMix'.
struct Command {
    int         note;
    std::string name;
};

struct Profile {
    std::string name;   // on the settings page and the UF8's scribble
    std::string app;    // the DAW's bundle identifier on the Mac, "" = not watched
    std::array<std::array<ProfileKey, 8>, kSoftBanks> soft{};
    // Every other UF8 key by its id (mcu::uf8key): its action, "" none.
    std::array<std::string, 128> global{};
    std::vector<Command> commands;   // what a key of this profile can send
    bool offers(const std::string& action) const
    {
        if (action.empty()) return true;
        for (const auto& c : commands) if (mcuId(c.note) == action) return true;
        return false;
    }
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

namespace detail {
// A command list: SSL's list for the DAW, plus the cursor pad, which is MCU's on
// every profile (Up, Down, Left, Right, Zoom) and is not in SSL's lists because
// SSL 360 does not let it be reassigned.
inline std::vector<Command> withCursor(std::vector<Command> v)
{
    namespace n = mcu::note;
    for (auto c : std::initializer_list<Command>{ { n::Up, "Up" }, { n::Down, "Down" }, { n::Left, "Left" },
                                                  { n::Right, "Right" }, { n::Zoom, "Zoom" } })
        v.push_back(std::move(c));
    return v;
}
inline ProfileKey key(int note, const char* label) { return ProfileKey{ mcuId(note), label }; }
// The cursor pad and the footswitches, the same in every profile that has them.
inline void cursorPad(Profile& p)
{
    namespace n = mcu::note;
    namespace k = mcu::uf8key;
    p.global[k::ZoomUp]     = mcuId(n::Up);
    p.global[k::ZoomDown]   = mcuId(n::Down);
    p.global[k::ZoomLeft]   = mcuId(n::Left);
    p.global[k::ZoomRight]  = mcuId(n::Right);
    p.global[k::ZoomCentre] = mcuId(n::Zoom);
}
} // namespace detail

// Logic Pro. SSL UF8 User Guide Rev11, Logic tutorial p. 41-48 (banks p. 47/48),
// as the plan's table E2 that Frank approved (B1-B4, 04.12.2026); commands p. 49.
// The bundle identifier read from /Applications/Logic Pro.app on the Mac Studio,
// 04.12.2026.
inline Profile logicProfile()
{
    namespace n = mcu::note;
    namespace k = mcu::uf8key;
    using detail::key;
    Profile p;
    p.name = "Logic";
    p.app  = "com.apple.logic10";
    p.soft = {{
        // V-POT: the V-Pot assignments and two of Logic's MCU views.
        {{ key(n::Send, "SEND"), key(n::Instrument, "INSTR"), key(n::Eq, "EQ"), key(n::Track, "TRACK"),
           key(n::Group, "GROUP"), key(n::Marker, "MARKER"), key(n::Nudge, "NUDGE"), {} }},
        // 1: transport.
        {{ key(n::Rewind, "REW"), key(n::Forward, "FWD"), key(n::Stop, "STOP"), key(n::Play, "PLAY"),
           key(n::Record, "REC"), key(n::Cycle, "CYCLE"), {}, {} }},
        // 2: recording and the solo key (MCU's, not a strip's).
        {{ key(n::Click, "CLICK"), key(n::Drop, "DROP"), key(n::Replace, "REPLACE"), key(n::Marker, "MARKER"),
           key(n::SoloKey, "SOLO"), {}, key(n::Nudge, "NUDGE"), key(n::Scrub, "SCRUB") }},
        // 3: modifiers and utilities.
        {{ key(n::Control, "CTRL"), key(n::Option, "OPT"), key(n::Alt, "ALT"), key(n::Shift, "SHIFT"),
           key(n::Save, "SAVE"), key(n::Undo, "UNDO"), key(n::Cancel, "CANCEL"), key(n::Enter, "ENTER") }},
        // 4: Global View.
        {{ key(n::GvMidi, "MIDI"), key(n::GvInputs, "INPUTS"), key(n::GvAudio, "AUDIO"), key(n::GvInstr, "INSTR"),
           key(n::GvAux, "AUX"), key(n::GvBusses, "BUSSES"), key(n::GvOutputs, "OUTPUTS"), key(n::GvUser, "USER") }},
        // 5: function keys.
        {{ key(n::F1 + 0, "F1"), key(n::F1 + 1, "F2"), key(n::F1 + 2, "F3"), key(n::F1 + 3, "F4"),
           key(n::F1 + 4, "F5"), key(n::F1 + 5, "F6"), key(n::F1 + 6, "F7"), key(n::F1 + 7, "F8") }},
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
    detail::cursorPad(p);
    // FINE is Logic's Cmd/Alt modifier, held (p. 44).
    G(k::Fine, n::Alt);
    // QUICK 2: the AUX view, QUICK 3: Global View on/off (p. 44). QUICK 1 shows
    // the mixer, a Logic key command with no MCU note: nothing until a key can
    // send a key command (plan block I).
    G(k::Quick2, n::GvAux);
    G(k::Quick3, n::Global);
    // The footswitches: SSL's list has "Play Foot-switch" and "Record Foot-switch"
    // (p. 49), MCU's User A and B (0x66, 0x67), in that order.
    G(k::Foot1, n::UserA);
    G(k::Foot2, n::UserB);
    p.commands = detail::withCursor({
        { n::Track, "Track" }, { n::Pan, "Pan/Surround" }, { n::Eq, "EQ" }, { n::Send, "Send" },
        { n::Plugin, "Plugin" }, { n::Instrument, "Instrument" }, { n::Flip, "Flip" }, { n::Global, "Global" },
        { n::NameValue, "Name/Value" }, { n::SmpteBeats, "SMPTE/Beats" },
        { n::F1 + 0, "F1" }, { n::F1 + 1, "F2" }, { n::F1 + 2, "F3" }, { n::F1 + 3, "F4" },
        { n::F1 + 4, "F5" }, { n::F1 + 5, "F6" }, { n::F1 + 6, "F7" }, { n::F1 + 7, "F8" },
        { n::GvMidi, "MIDI Tracks" }, { n::GvInputs, "Inputs" }, { n::GvAudio, "Audio Tracks" },
        { n::GvInstr, "Audio Instruments" }, { n::GvAux, "Aux" }, { n::GvBusses, "Busses" },
        { n::GvOutputs, "Outputs" }, { n::GvUser, "User" },
        { n::Shift, "Shift" }, { n::Option, "Option" }, { n::Control, "Control" }, { n::Alt, "Alt" },
        { n::Read, "Read" }, { n::Write, "Write" }, { n::Touch, "Touch" }, { n::Latch, "Latch" }, { n::Trim, "Trim" },
        { n::Save, "Save" }, { n::Undo, "Undo" }, { n::Group, "Group" }, { n::Cancel, "Cancel" }, { n::Enter, "Enter" },
        { n::Marker, "Marker" }, { n::Nudge, "Nudge" }, { n::Cycle, "Cycle" }, { n::Drop, "Drop" },
        { n::Replace, "Replace" }, { n::Click, "Click" }, { n::SoloKey, "Solo" },
        { n::Forward, "Forward" }, { n::Rewind, "Rewind" }, { n::Stop, "Stop" }, { n::Play, "Play" },
        { n::Record, "Record" }, { n::Scrub, "Scrub" },
        { n::UserA, "Play Foot-switch" }, { n::UserB, "Record Foot-switch" } });
    return p;
}

// Studio One, now Fender Studio Pro. SSL UF8 User Guide Rev11, Studio One tutorial
// p. 72-86 (banks p. 79/84, keys p. 75-78, commands p. 86). SSL's list gives each
// command by its Mackie Control name with Studio One's in brackets (p. 86), so
// every key below is that Mackie command. The bundle identifier read from
// /Applications/Studio Pro 8.app on the Mac Studio, 04.12.2026.
inline Profile studioProProfile()
{
    namespace n = mcu::note;
    namespace k = mcu::uf8key;
    using detail::key;
    Profile p;
    p.name = "Studio Pro";
    p.app  = "com.fender.studioapp";
    p.soft = {{
        // V-POT (p. 79): SEND, INSERT BYPASS (= EQ, p. 86), TRACK.
        {{ key(n::Send, "SEND"), key(n::Eq, "INS BYP"), key(n::Track, "TRACK"), {}, {}, {}, {}, {} }},
        // 1 (p. 84).
        {{ key(n::Rewind, "REWIND"), key(n::Forward, "FORWARD"), key(n::Stop, "STOP"), key(n::Play, "PLAY"),
           key(n::Record, "RECORD"), key(n::Cycle, "CYCLE"), {}, key(n::Marker, "MARKER") }},
        // 2 (p. 84): AUTO PUNCH = Drop, SOLO CLEAR = Solo (p. 86).
        {{ key(n::Click, "CLICK"), key(n::Drop, "A.PUNCH"), key(n::SoloKey, "SOLO CLR"), {},
           key(n::Shift, "SHIFT"), key(n::Option, "OPTION"), key(n::Control, "CTRL"), key(n::Alt, "ALT") }},
        // 3 (p. 84).
        {{ key(n::Save, "SAVE"), key(n::Undo, "UNDO"), {}, {}, {}, {}, key(n::Cancel, "CANCEL"), key(n::Enter, "ENTER") }},
        // 4 (p. 84): AUDIO TRACKS, AUDIO INSTS, FX CHANNELS = Aux, REMOTE BANKS = User (p. 86).
        {{ key(n::NameValue, "NAME/VAL"), key(n::SmpteBeats, "SMPTE"), key(n::GvAudio, "AUDIO"),
           key(n::GvInstr, "INSTS"), key(n::GvAux, "FX CHANS"), key(n::GvBusses, "BUSSES"),
           key(n::GvOutputs, "OUTPUTS"), key(n::GvUser, "REMOTE") }},
        // 5 (p. 84/86): F1-F8 as Studio One sets them.
        {{ key(n::F1 + 0, "INPUTS"), key(n::F1 + 1, "TRACK"), key(n::F1 + 2, "CONSOLE"), key(n::F1 + 3, "OPEN CH"),
           key(n::F1 + 4, "ADD INS"), key(n::F1 + 5, "ADD SEND"), key(n::F1 + 6, "CH EDIT"), key(n::F1 + 7, "FLOAT") }},
    }};
    auto G = [&](std::uint8_t id, int note) { p.global[id] = mcuId(note); };
    G(k::Flip, n::Flip);
    G(k::Pan, n::Pan);
    G(k::Plugin, n::Plugin);
    // Automation (p. 78): OFF, READ, WRITE, LATCH, TOUCH; TRIM disabled. The list
    // has one "Read/Off" (p. 86), so READ sends it and OFF stays empty.
    G(k::AutoRead, n::Read);
    G(k::AutoWrite, n::Write);
    G(k::AutoLatch, n::Latch);
    G(k::AutoTouch, n::Touch);
    detail::cursorPad(p);
    // FINE runs Solo Clear in Studio One (p. 78).
    G(k::Fine, n::SoloKey);
    // QUICK (p. 78): Console, Inputs View, Channel Editor, which the list has as
    // F3 (Console), F1 (Show Inputs) and F7 (Show Channel Editor) (p. 86).
    G(k::Quick1, n::F1 + 2);
    G(k::Quick2, n::F1 + 0);
    G(k::Quick3, n::F1 + 6);
    G(k::Foot1, n::UserA);
    G(k::Foot2, n::UserB);
    p.commands = detail::withCursor({
        { n::Track, "Track" }, { n::Pan, "Pan Sur" }, { n::Eq, "EQ (Insert Bypass)" }, { n::Send, "Send" },
        { n::Plugin, "Plugin" }, { n::Flip, "Flip" }, { n::Global, "Global View" }, { n::NameValue, "Name/Value" },
        { n::SmpteBeats, "SMPTE/Beats" },
        { n::F1 + 0, "F1 (Show Inputs)" }, { n::F1 + 1, "F2 (Show Track)" }, { n::F1 + 2, "F3 (Console)" },
        { n::F1 + 3, "F4 (Open Channel)" }, { n::F1 + 4, "F5 (Add Insert)" }, { n::F1 + 5, "F6 (Add Send)" },
        { n::F1 + 6, "F7 (Show Channel Editor)" }, { n::F1 + 7, "F8 (Toggle Floating Window)" },
        { n::GvAudio, "Audio Tracks" }, { n::GvInstr, "Audio Instruments" }, { n::GvAux, "Aux (FX Channels)" },
        { n::GvBusses, "Busses" }, { n::GvOutputs, "Outputs" }, { n::GvUser, "User (Remote Banks)" },
        { n::Shift, "Shift" }, { n::Option, "Option" }, { n::Control, "Control" }, { n::Alt, "Alt" },
        { n::Read, "Read/Off" }, { n::Write, "Write" }, { n::Touch, "Touch" }, { n::Latch, "Latch" },
        { n::Save, "Save" }, { n::Undo, "Undo" }, { n::Cancel, "Cancel" }, { n::Enter, "Enter" },
        { n::Marker, "Marker" }, { n::Cycle, "Cycle" }, { n::Drop, "Drop (Auto Punch)" }, { n::Click, "Click" },
        { n::SoloKey, "Solo (Clear)" }, { n::Forward, "Forward" }, { n::Rewind, "Rewind" }, { n::Stop, "Stop" },
        { n::Play, "Play" }, { n::Record, "Record" },
        { n::UserA, "Play Foot-switch" }, { n::UserB, "Record Foot-switch" } });
    return p;
}

// REAPER with its own Mackie Control Universal. SSL UF8 User Guide Rev11, REAPER
// tutorial p. 114-122 (banks p. 120/121, keys p. 116-119, commands p. 122). The
// V-Pot bank is empty: only Pan works in REAPER's stock MCU (p. 120); the starred
// commands of p. 122 have no function there and are left out, as is "Rec/Rdy",
// which has no Mackie Control name. The bundle identifier read from
// /Applications/REAPER.app on the Mac Studio, 04.12.2026.
inline Profile reaperProfile()
{
    namespace n = mcu::note;
    namespace k = mcu::uf8key;
    using detail::key;
    Profile p;
    p.name = "REAPER";
    p.app  = "com.cockos.reaper";
    p.soft = {{
        {{ }},
        // 1 (p. 121).
        {{ key(n::Rewind, "REWIND"), key(n::Forward, "FORWARD"), key(n::Stop, "STOP"), key(n::Play, "PLAY"),
           key(n::Record, "RECORD"), key(n::Cycle, "CYCLE"), key(n::Click, "CLICK"), {} }},
        {{ }},
        // 3 (p. 121): SOLO (CLEAR) = Solo.
        {{ key(n::Click, "CLICK"), key(n::Scrub, "SCRUB"), key(n::SoloKey, "SOLO CLR"), {}, {}, {}, {}, {} }},
        {{ }},
        // 5 (p. 121).
        {{ key(n::F1 + 0, "F1"), key(n::F1 + 1, "F2"), key(n::F1 + 2, "F3"), key(n::F1 + 3, "F4"),
           key(n::F1 + 4, "F5"), key(n::F1 + 5, "F6"), key(n::F1 + 6, "F7"), key(n::F1 + 7, "F8") }},
    }};
    auto G = [&](std::uint8_t id, int note) { p.global[id] = mcuId(note); };
    G(k::Flip, n::Flip);
    G(k::Pan, n::Pan);
    // Automation (p. 119): OFF disabled.
    G(k::AutoRead, n::Read);
    G(k::AutoWrite, n::Write);
    G(k::AutoTrim, n::Trim);
    G(k::AutoLatch, n::Latch);
    G(k::AutoTouch, n::Touch);
    detail::cursorPad(p);
    // FINE sends Shift (p. 119).
    G(k::Fine, n::Shift);
    // QUICK (p. 119): Solo Clear, F1, F2.
    G(k::Quick1, n::SoloKey);
    G(k::Quick2, n::F1 + 0);
    G(k::Quick3, n::F1 + 1);
    G(k::Foot1, n::UserA);
    G(k::Foot2, n::UserB);
    p.commands = detail::withCursor({
        { n::Pan, "Pan" }, { n::Flip, "Flip" }, { n::Global, "Global" }, { n::NameValue, "Name/Value" },
        { n::SmpteBeats, "SMPTE/Beats" },
        { n::F1 + 0, "F1" }, { n::F1 + 1, "F2" }, { n::F1 + 2, "F3" }, { n::F1 + 3, "F4" },
        { n::F1 + 4, "F5" }, { n::F1 + 5, "F6" }, { n::F1 + 6, "F7" }, { n::F1 + 7, "F8" },
        { n::GvMidi, "MIDI Tracks" }, { n::GvInputs, "Inputs" }, { n::GvAudio, "Audio Tracks" },
        { n::GvInstr, "Audio Instruments" }, { n::GvAux, "Aux" }, { n::GvBusses, "Busses" },
        { n::GvOutputs, "Outputs" }, { n::GvUser, "User" },
        { n::Shift, "Shift" }, { n::Option, "Option" }, { n::Control, "Control" }, { n::Alt, "Alt" },
        { n::Read, "Read" }, { n::Write, "Write" }, { n::Touch, "Touch" }, { n::Latch, "Latch" }, { n::Trim, "Trim" },
        { n::Save, "Save" }, { n::Undo, "Undo" }, { n::Group, "Group" }, { n::Cancel, "Cancel" }, { n::Enter, "Enter" },
        { n::Marker, "Marker" }, { n::Nudge, "Nudge" }, { n::Cycle, "Cycle" }, { n::Drop, "Drop" },
        { n::Replace, "Replace" }, { n::Click, "Click" }, { n::SoloKey, "Solo (Clear)" },
        { n::Forward, "Forward" }, { n::Rewind, "Rewind" }, { n::Stop, "Stop" }, { n::Play, "Play" },
        { n::Record, "Record" }, { n::Scrub, "Scrub" },
        { n::UserA, "Play Footswitch" }, { n::UserB, "Record Footswitch" } });
    return p;
}

// LUNA. SSL UF8 User Guide Rev11, LUNA tutorial p. 87-94 (banks p. 91/93, keys
// p. 89-92, commands p. 94). Left out: every command p. 94 marks "Has no
// function", and SENDS and CUES of the V-Pot bank, which the list has without a
// Mackie Control name (Frank 04.12.2026: only what the guide pins down). Bundle
// identifier not known on this Mac, so the quit is not watched.
inline Profile lunaProfile()
{
    namespace n = mcu::note;
    namespace k = mcu::uf8key;
    using detail::key;
    Profile p;
    p.name = "LUNA";
    p.soft = {{
        {{ }},
        // 1 (p. 93).
        {{ key(n::Rewind, "REWIND"), key(n::Forward, "FORWARD"), key(n::Stop, "STOP"), key(n::Play, "PLAY"),
           key(n::Record, "RECORD"), key(n::Cycle, "CYCLE"), {}, {} }},
        // 2 (p. 93): SOLO = Solo (Clear).
        {{ key(n::Click, "CLICK"), {}, {}, key(n::Marker, "MARKER"), key(n::SoloKey, "SOLO"),
           key(n::SmpteBeats, "SMPTE"), {}, {} }},
        {{ }},
        {{ }},
        // 5 (p. 93/94): SPILL = F2 (Spill Main Bus), MIXER = F1 (Mixer View).
        {{ key(n::F1 + 1, "SPILL"), key(n::F1 + 0, "MIXER"), {}, {}, {}, {}, {}, {} }},
    }};
    auto G = [&](std::uint8_t id, int note) { p.global[id] = mcuId(note); };
    G(k::Flip, n::Flip);
    G(k::Pan, n::Pan);
    // Automation (p. 92): WRITE disabled; MCU has no Off.
    G(k::AutoRead, n::Read);
    G(k::AutoTrim, n::Trim);
    G(k::AutoLatch, n::Latch);
    G(k::AutoTouch, n::Touch);
    detail::cursorPad(p);
    // FINE is LUNA's Shift (p. 92).
    G(k::Fine, n::Shift);
    // QUICK (p. 92): timeline/mixer = F1 (Mixer View), spill the Main Bus = F2,
    // Solo Clear = Solo (p. 94).
    G(k::Quick1, n::F1 + 0);
    G(k::Quick2, n::F1 + 1);
    G(k::Quick3, n::SoloKey);
    p.commands = detail::withCursor({
        { n::Pan, "Pan/Surround (Left-right Pan)" }, { n::Flip, "Flip" }, { n::SmpteBeats, "SMPTE/Beats" },
        { n::F1 + 0, "F1 (Mixer View)" }, { n::F1 + 1, "F2 (Spill Main Bus)" },
        { n::Shift, "Shift" }, { n::Option, "Option" }, { n::Control, "Control" }, { n::Alt, "Alt" },
        { n::Read, "Read" }, { n::Write, "Write" }, { n::Touch, "Touch" }, { n::Latch, "Latch" }, { n::Trim, "Trim" },
        { n::Undo, "Undo" }, { n::Marker, "Marker" }, { n::Cycle, "Cycle" }, { n::Click, "Click" },
        { n::SoloKey, "Solo (Clear)" }, { n::Forward, "Forward" }, { n::Rewind, "Rewind" }, { n::Stop, "Stop" },
        { n::Play, "Play" }, { n::Record, "Record" } });
    return p;
}

// Any other DAW with a plain Mackie Control (Frank 04.12.2026). ORC's own layout,
// not SSL's: the Mackie Control's own key names, banks in the order of its
// sections. Quit not watched.
inline Profile mackieProfile()
{
    namespace n = mcu::note;
    namespace k = mcu::uf8key;
    using detail::key;
    Profile p;
    p.name = "Mackie Control";
    p.soft = {{
        {{ key(n::Track, "TRACK"), key(n::Send, "SEND"), key(n::Pan, "PAN"), key(n::Plugin, "PLUG-IN"),
           key(n::Eq, "EQ"), key(n::Instrument, "INSTR"), key(n::NameValue, "NAME/VAL"), key(n::SmpteBeats, "SMPTE") }},
        {{ key(n::Rewind, "REWIND"), key(n::Forward, "FORWARD"), key(n::Stop, "STOP"), key(n::Play, "PLAY"),
           key(n::Record, "RECORD"), key(n::Cycle, "CYCLE"), key(n::Marker, "MARKER"), key(n::Nudge, "NUDGE") }},
        {{ key(n::Click, "CLICK"), key(n::Drop, "DROP"), key(n::Replace, "REPLACE"), key(n::SoloKey, "SOLO"),
           key(n::Scrub, "SCRUB"), key(n::Group, "GROUP"), key(n::Global, "GLOBAL"), {} }},
        {{ key(n::Shift, "SHIFT"), key(n::Option, "OPTION"), key(n::Control, "CONTROL"), key(n::Alt, "ALT"),
           key(n::Save, "SAVE"), key(n::Undo, "UNDO"), key(n::Cancel, "CANCEL"), key(n::Enter, "ENTER") }},
        {{ key(n::GvMidi, "MIDI"), key(n::GvInputs, "INPUTS"), key(n::GvAudio, "AUDIO"), key(n::GvInstr, "INSTR"),
           key(n::GvAux, "AUX"), key(n::GvBusses, "BUSSES"), key(n::GvOutputs, "OUTPUTS"), key(n::GvUser, "USER") }},
        {{ key(n::F1 + 0, "F1"), key(n::F1 + 1, "F2"), key(n::F1 + 2, "F3"), key(n::F1 + 3, "F4"),
           key(n::F1 + 4, "F5"), key(n::F1 + 5, "F6"), key(n::F1 + 6, "F7"), key(n::F1 + 7, "F8") }},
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
    detail::cursorPad(p);
    G(k::Fine, n::Shift);
    G(k::Foot1, n::UserA);
    G(k::Foot2, n::UserB);
    for (const auto& m : mcuKeyNames()) p.commands.push_back({ m.note, m.name });
    return p;
}

// The factory profiles, in the settings page's order. Cubase/Nuendo and Live wait
// for the makers' own Mackie tables (SSL names their commands, not the MCU keys);
// DAWs SSL drives through its own scripts (Mixbus, Bitwig, Digital Performer, FL
// Studio, Pyramix, Samplitude) are left out (Frank 04.12.2026); Pro Tools comes
// with HUI (stage 4).
inline const std::vector<Profile>& factoryProfiles()
{
    static const std::vector<Profile> v = { logicProfile(), studioProProfile(), reaperProfile(),
                                            lunaProfile(), mackieProfile() };
    return v;
}

} // namespace orc::daw
