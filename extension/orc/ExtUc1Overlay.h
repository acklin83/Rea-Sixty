#pragma once
//
// ⇨ OVERLAYS ON THE UC1 (plan .local-docs/orc-extensions-plan.md, section 19, F1).
//
// As on the UF1 (ExtUf1Overlay.h): what is under the overlay (ORC's TotalMix
// channel strip in Uc1Surface, or an extension's face) is not cut open. Every
// lamp, ring and meter LED of the UC1 is one frame FF 13 04 <bank> <cell> <b5>,
// and the pair (cell, b5) names one LED: measured 17.12.2026 over every ring, key,
// meter and GR ladder ORC can draw, 387 of them, no two alike. So the gate drops
// the frames of the LEDs whose cell the overlay owns, and Uc1OverPainter draws them.
//
// ⛔ ONE OWNER PER CELL: Uc1OverMap is built once per pass (Uc1Surface::paint_);
// the gate, the painter and the input read it. A change of owned cells repaints
// what is under once.

#include "ExtFace.h"
#include "Uc1Leds.h"

#include <array>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace orc {

struct Uc1OverMap {
    std::vector<std::shared_ptr<ext::Uc1Overlay>>        ovs;
    std::vector<std::shared_ptr<const ext::Uc1OverShow>> shows;
    std::array<int, 32> knob, key;
    int meters = -1, grBus = -1, grComp = -1, grGate = -1;
    Uc1OverMap() { knob.fill(-1); key.fill(-1); }
    bool empty() const { return ovs.empty(); }
    ext::Uc1Link* owner(int i) const { return i >= 0 ? &ovs[static_cast<size_t>(i)]->input() : nullptr; }
    const ext::Uc1Show* showOf(int i) const { return i >= 0 ? &shows[static_cast<size_t>(i)]->s : nullptr; }
    std::string claims() const;
};

// The overlays on what the UC1 shows now, in the user's order, first come first served.
Uc1OverMap buildUc1OverMap(const std::vector<std::shared_ptr<ext::Uc1Overlay>>& all, int underBit);

// True: the frame lights an LED the overlay owns, so the painter under it must not send it.
bool uc1Gated(const Uc1OverMap& m, const std::vector<std::uint8_t>& f);

// The bus compressor's needle: the overlay's, or -1 when no overlay owns it.
float uc1OverBusGr(const Uc1OverMap& m);

class Uc1OverPainter {
  public:
    using Send = std::function<void(std::vector<std::uint8_t>)>;
    // `force`: what is under was painted from scratch, every owned LED again.
    void paint(const Uc1OverMap& m, const Send& send, bool force);
    // The LEDs it drew and no longer owns in `m`, dark: call BEFORE what is under
    // repaints, so the painter under it has the last word on them.
    void letGo(const Uc1OverMap& m, const Send& send);

  private:
    std::array<std::vector<std::uint16_t>, 32> ring_;
    std::array<int, 32>  lamp_{};          // lamp + 1, 0 = never sent
    std::array<bool, 32> ringOwned_{};
    std::uint8_t         meter_[4][uc1::kIoMeterLeds] = {};
    bool                 metersSent_ = false;
    uc1::GrLadder        grComp_, grGate_;
    bool                 compOwned_ = false, gateOwned_ = false;
};

} // namespace orc
