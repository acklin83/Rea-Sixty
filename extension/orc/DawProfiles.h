#pragma once
//
// ⇨ DAW PROFILES (ORC DAW Bridge plan, block E1). A profile is data, not code per
// DAW: what the settings page calls it, which program it is (so ORC knows when it
// quits, Frank 04.12.2026: MCU has no goodbye), the soft keys and the global keys.
//
// ⛔ THE FACTORY TABLES COME FROM SSL's UF8 USER GUIDE (Rev11, docs/docs), page
// in the comment, never from memory. Frank decided (04.12.2026) that a user may
// override any key later, per profile, saving only what differs from these.
//
// A key sends an MCU note (McuLayer.h, mcu::note), or nothing (-1). What the
// surface does itself in every profile (NORM/REC for SEL, V-POT and 1-5 for the
// soft-key bank, NAV and the encoder push for the CHANNEL encoder) is not here
// but in the DAW face (Uf8Faces.cpp).

#include "McuLayer.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace orc::daw {

struct ProfileKey {
    int         note  = -1;    // MCU note, -1 = the key does nothing
    const char* label = "";    // on the scribble above a soft key, 8 characters at most
};

constexpr int kSoftBanks = 6;  // V-POT, 1-5

struct Profile {
    std::string name;   // on the settings page and the UF8's scribble
    std::string app;    // the DAW's bundle identifier on the Mac, "" = not watched
    std::array<std::array<ProfileKey, 8>, kSoftBanks> soft{};
    // Every other UF8 key by its id (mcu::uf8key): the note it sends, -1 none.
    std::array<int, 128> global{};
};

// Logic Pro. SSL UF8 User Guide Rev11, Logic tutorial p. 41-48 (banks p. 47/48),
// as the plan's table E2 that Frank approved (B1-B4, 04.12.2026). The bundle
// identifier read from /Applications/Logic Pro.app on the Mac Studio, 04.12.2026.
inline Profile logicProfile()
{
    namespace n = mcu::note;
    namespace k = mcu::uf8key;
    Profile p;
    p.name = "Logic";
    p.app  = "com.apple.logic10";
    p.soft = {{
        // V-POT: the V-Pot assignments and two of Logic's MCU views.
        {{ {n::Send, "SEND"}, {n::Instrument, "INSTR"}, {n::Eq, "EQ"}, {n::Track, "TRACK"},
           {n::Group, "GROUP"}, {n::Marker, "MARKER"}, {n::Nudge, "NUDGE"}, {} }},
        // 1: transport.
        {{ {n::Rewind, "REW"}, {n::Forward, "FWD"}, {n::Stop, "STOP"}, {n::Play, "PLAY"},
           {n::Record, "REC"}, {n::Cycle, "CYCLE"}, {}, {} }},
        // 2: recording and the solo key (MCU's, not a strip's).
        {{ {n::Click, "CLICK"}, {n::Drop, "DROP"}, {n::Replace, "REPLACE"}, {n::Marker, "MARKER"},
           {n::SoloKey, "SOLO"}, {}, {n::Nudge, "NUDGE"}, {n::Scrub, "SCRUB"} }},
        // 3: modifiers and utilities.
        {{ {n::Control, "CTRL"}, {n::Option, "OPT"}, {n::Alt, "ALT"}, {n::Shift, "SHIFT"},
           {n::Save, "SAVE"}, {n::Undo, "UNDO"}, {n::Cancel, "CANCEL"}, {n::Enter, "ENTER"} }},
        // 4: Global View.
        {{ {n::GvMidi, "MIDI"}, {n::GvInputs, "INPUTS"}, {n::GvAudio, "AUDIO"}, {n::GvInstr, "INSTR"},
           {n::GvAux, "AUX"}, {n::GvBusses, "BUSSES"}, {n::GvOutputs, "OUTPUTS"}, {n::GvUser, "USER"} }},
        // 5: function keys.
        {{ {n::F1 + 0, "F1"}, {n::F1 + 1, "F2"}, {n::F1 + 2, "F3"}, {n::F1 + 3, "F4"},
           {n::F1 + 4, "F5"}, {n::F1 + 5, "F6"}, {n::F1 + 6, "F7"}, {n::F1 + 7, "F8"} }},
    }};
    p.global.fill(-1);
    p.global[k::Flip]       = n::Flip;
    p.global[k::Pan]        = n::Pan;
    p.global[k::Plugin]     = n::Plugin;
    p.global[k::AutoRead]   = n::Read;
    p.global[k::AutoWrite]  = n::Write;
    p.global[k::AutoTrim]   = n::Trim;
    p.global[k::AutoLatch]  = n::Latch;
    p.global[k::AutoTouch]  = n::Touch;
    p.global[k::ZoomUp]     = n::Up;
    p.global[k::ZoomDown]   = n::Down;
    p.global[k::ZoomLeft]   = n::Left;
    p.global[k::ZoomRight]  = n::Right;
    p.global[k::ZoomCentre] = n::Zoom;
    // FINE is Logic's Cmd/Alt modifier, held (p. 44).
    p.global[k::Fine]       = n::Alt;
    // QUICK 2: the AUX view, QUICK 3: Global View on/off (p. 44). QUICK 1 shows
    // the mixer, a Logic key command with no MCU note: nothing until a key can
    // send a key command (plan block I).
    p.global[k::Quick2]     = n::GvAux;
    p.global[k::Quick3]     = n::Global;
    p.global[k::Foot1]      = n::UserA;
    p.global[k::Foot2]      = n::UserB;
    return p;
}

// The profiles a slot can pick, in the settings page's order.
inline std::vector<std::string> profileNames() { return { "Logic" }; }

// The profile a slot names ("daw" in its hello), nullptr for one ORC does not have.
inline const Profile* findProfile(const std::string& name)
{
    static const Profile logic = logicProfile();
    if (name == logic.name) return &logic;
    return nullptr;
}

} // namespace orc::daw
