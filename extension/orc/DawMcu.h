#pragma once
//
// ⇨ MCU ON A DAW SLOT (ORC DAW Bridge plan, block E, stage 3).
//
// One MCU port pair belongs to one DAW slot. What the DAW sends is parsed and
// kept by McuLayer.h (the fork's parser and shadow) and goes into the Bridge as
// the same lines a socket client sends ("hello", "ch", "m", "transport"), so the
// Bridge stays the one place that writes the model and checks who owns a field.
// What the Bridge queues for the slot (fader, pan, touch, keys, bank, actions)
// goes back to the DAW as MCU.
//
// No MIDI here and no device: the ports (DawMidi.h) hand bytes in and send what
// comes out, so a test drives all of it.
//
// Threads: fromDaw() runs on the MIDI thread, tick() on the ports' ticker. One
// mutex for both; the Bridge has its own.

#include "DawClient.h"
#include "DawProfiles.h"   // mcuId, noteOfId
#include "McuLayer.h"

#include <array>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace orc::daw {

class McuClient : public DawClient {
  public:
    static constexpr std::uint8_t kModel = 0x14;   // Mackie Control, the main unit

    // `slot` 0-2: the one asked for in "hello"; the Bridge may give another.
    // `daw`: what the settings page shows for it, the profile's name.
    McuClient(int slot, std::string daw);

    // Bytes from the DAW. Returns what goes back at once (the handshake answers).
    std::vector<mcu::Bytes> fromDaw(const std::uint8_t* p, std::size_t n, std::int64_t nowMs) override;

    // Every pass of the ticker: the meters into the Bridge, and what the Bridge
    // has for the DAW as MCU.
    std::vector<mcu::Bytes> tick(std::int64_t nowMs) override;

    // The ports went away: the slot empties.
    void close() override;

    // The slot the Bridge gave, -1 before the DAW has said anything.
    int slot() const override;

  private:
    void attach_();
    void push_(std::int64_t nowMs);
    void toMcu_(const std::string& line, std::vector<mcu::Bytes>& out, std::int64_t nowMs);
    bool transient_(int strip, std::int64_t nowMs) const;

    struct Sent {
        bool        known = false;
        std::string name;
        int         fader = -1;          // pitch bend, -1 = never sent
        int         ring  = -1;
        std::string lower;               // the scribble's bottom row (plan 20, U-D2)
        int         colour = -1;
        bool        mute = false, solo = false, sel = false, arm = false;
    };

    mutable std::mutex       mx_;
    const int                want_;
    const std::string        daw_;
    int                      slot_ = -1;
    mcu::Parser              parser_;
    mcu::Shadow              sh_;
    mcu::Identity            id_;
    std::array<Sent, mcu::kStrips> sent_{};
    std::array<double, mcu::kStrips> pan_{};     // where the DAW's pan is, for V-Pot steps
    std::array<int, mcu::kStrips>    meterSent_{};
    int                      transportSent_ = -1;   // play | rec<<1 | cycle<<2
    std::array<int, 128>     lampSent_{};          // the global keys' LEDs as last told
    std::int64_t             meterAtMs_ = 0;
    // ⇨ THE NAME STAYS WHILE A HAND IS ON THE STRIP (Frank 04.12.2026): Logic
    // writes the parameter ("Lautstaerke") over the name row while a fader is
    // touched, and it runs on into the next cell. The UF8 has its own lines for
    // name and value, so a name-row write to a strip that is being touched or
    // turned, or to its right neighbour, is not a name.
    std::array<bool, mcu::kStrips>         touched_{};
    std::array<std::int64_t, mcu::kStrips> quietUntil_{};
    std::array<bool, mcu::kStrips>         nameDirty_{};
    // ⇨ COLOURS (Frank 04.12.2026): Logic sends SysEx 0x72 with one colour per
    // strip, the X-Touch's eight (0 none, 1 red .. 7 white), McuLayer.h skips it.
    std::array<int, mcu::kStrips>          colour_{};
public:
    static constexpr std::int64_t kNameQuietMs = 1500;
};

// The pan an MCU ring shows, 0 left .. 1 right; -1 for a ring that shows none.
double panOfRing(std::uint8_t cc);

// An X-Touch strip colour (SysEx 0x72) as RGB, "" for 0 (none) or out of range.
std::string rgbOfColour(int c);

} // namespace orc::daw
