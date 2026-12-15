#pragma once
//
// ⇨ ONE DAW ON ONE PORT PAIR, WHATEVER IT SPEAKS (ORC DAW Bridge plan, block G):
// the ports (DawMidiMac.cpp, DawMidiWin.cpp) hand the DAW's bytes in and send
// what comes out; McuClient (DawMcu.h) and HuiClient (DawHui.h) turn them into
// the Bridge's lines. The ports pick the one the slot's dialect names.
//
// Threads: fromDaw() runs on the MIDI thread, tick() on the ports' ticker; each
// client has its own mutex.

#include "McuLayer.h"   // mcu::Bytes

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace orc::daw {

class DawClient {
  public:
    virtual ~DawClient() = default;
    // Bytes from the DAW. Returns what goes back at once (handshakes, the ping).
    virtual std::vector<mcu::Bytes> fromDaw(const std::uint8_t* p, std::size_t n, std::int64_t nowMs) = 0;
    // Every pass of the ticker: what the Bridge has for the DAW.
    virtual std::vector<mcu::Bytes> tick(std::int64_t nowMs) = 0;
    // The ports went away: the slot empties.
    virtual void close() = 0;
    // The slot the Bridge gave, -1 while the DAW is not there.
    virtual int slot() const = 0;
};

// "hui" or "mcu" (anything else is MCU, as the settings default).
std::unique_ptr<DawClient> makeClient(const std::string& dialect, int slot, const std::string& daw);

} // namespace orc::daw
