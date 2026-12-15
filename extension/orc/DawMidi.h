#pragma once
//
// ⇨ THE DAW BRIDGE's MIDI PORTS (ORC DAW Bridge plan, block G, stage 3).
//
// One virtual port pair per MCU slot, "ORC DAW 1" and so on: a DAW sets its
// Mackie Control to it. What comes in goes to that slot's McuClient (DawMcu.h),
// what the client has goes out on the pair's source.
//
// The ports exist only while the bridge is on and ORC has the UF8 (Frank, F3):
// when ORC hands the surfaces to REAPER they go, so REAPER's MIDI list does not
// show ports nobody serves. Surface's loop decides, next to the socket.
//
// Mac: CoreMIDI (DawMidiMac.cpp). Windows: Windows MIDI Services virtual devices,
// Windows 11 25H2 and later (DawMidiWin.cpp, block H). Tests: none (DawMidiNone.cpp).

#include <array>
#include <string>
#include <utility>
#include <vector>

namespace orc::daw {

// What one slot wants from the ports (rme.json "daw" "slots", Frank 04.12.2026).
struct PortSlot {
    bool        on = false;
    std::string dialect;   // "mcu"; "hui" with stage 4
    std::string profile;   // DawProfiles.h, by name
    bool operator==(const PortSlot&) const = default;
};
using PortPlan = std::array<PortSlot, 3>;

class MidiPorts {
  public:
    // ⇨ THE ONE PLACE THAT DECIDES WHETHER THE PORTS EXIST (Surface's loop, every
    // pass): while `want`, one pair per slot that is on; otherwise their slots
    // empty. Mac: built again when the plan changes, gone when not wanted.
    // ⛔ Windows: made once and silent when not wanted, never taken down while
    // ORC runs (a Windows fault, DawMidiWin.cpp); keep() never waits there.
    void keep(bool want, const PortPlan& plan);

    bool        running() const;          // any port open
    bool        open(int slot) const;     // this slot's port
    std::string lastError() const;
};

MidiPorts& midiPorts();

// The port's name for a slot (0-2): "ORC DAW 1".
std::string portName(int slot);

// Whether a program with this bundle identifier runs (Mac, DawAppsMac.mm). MCU
// says nothing when the DAW quits; the profile names the program instead.
bool appRunning(const std::string& bundleId);
// The programs running now that have a window, as (bundle identifier, name):
// the choice for an own profile's program (settings page DAW > Keys).
std::vector<std::pair<std::string, std::string>> runningApps();

} // namespace orc::daw
