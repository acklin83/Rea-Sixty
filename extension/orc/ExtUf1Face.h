#pragma once
//
// ⇨ AN EXTENSION ON THE UF1 (plan .local-docs/orc-extensions-plan.md, section 13,
// stage 2b). Paints the latest Uf1Show the script left (ExtFace.h) and hands the
// controls back through its Uf1Link.
//
// ⛔ THE SCREEN HAS ONE OWNER AT A TIME ([[uf1-screen-owning-mode-checklist]]).
// While an extension shows, this painter writes EVERY cell TotalMix' painter
// (RmeFace) writes: the layout, the small display, the V-Pot row, the four colour
// bars, the soft-key row with lamps and highlight, SOLO / CUT / SEL, the motor,
// the time field, the header row and the meter (through the pacer), and every key
// lamp. The pieces with one cache on the device stay the surface's and come in
// through Uf1ExtHooks (the V-Pot row, the soft-key row, the pacer). On the way
// back Surface repaints everything with a cleared cache (force).
//
// The way out is the surface's: 360, a key with a show action, the ORC menu, an
// extension that stops. Nothing here decides it.

#include "ExtFace.h"
#include "RmeFace.h"
#include "Uf1Meter.h"
#include "Uf1Spread.h"
#include "UF1Protocol.h"

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace orc {

struct Uf1ExtHooks {
    std::function<void(const uf1spread::VpotRow&, bool force)>                  emitVpotRow;
    std::function<void(const std::array<uf1spread::SkCell, 4>&, bool force)>    emitSoftKeys;
    std::function<void(std::vector<std::vector<std::uint8_t>> meters,
                       std::vector<std::vector<std::uint8_t>> tail)>             publishCycle;
    // The meter layout's Overview: the goniometer image rides the same cycle
    // (uf1pace::Parts.img). Absent: publishCycle, without the image.
    std::function<void(std::vector<std::vector<std::uint8_t>> img,
                       std::vector<std::vector<std::uint8_t>> meters,
                       std::vector<std::vector<std::uint8_t>> tail)>             publishMeterCycle;
    std::function<bool()>          faderTouched;
    std::function<std::uint16_t()> faderPos;
    std::function<bool()>          settingsShown;   // 360's lamp
};

class ExtUf1Face {
  public:
    explicit ExtUf1Face(std::shared_ptr<ext::Uf1Source> link) : link_(std::move(link)) {}

    const std::string& id() const { return link_->id(); }
    bool alive() const            { return link_->alive(); }

    // Loop thread. `force`: the surface knows nothing (just opened, or the screen
    // came over from TotalMix): every cell again.
    void paint(const reasixty::rme::face::Out& o, const Uf1ExtHooks& h, bool force);
    // Device thread: a control the surface left to the extension.
    void input(const ::uf1::InputEvent& ev);
    // The surface showed something else. Once per time on the glass.
    void leave();
    // False while the meter layout shows Analogue, RTA or Loudness: those
    // screens are sent as they change, and SSL streams no cycle on them
    // (main.cpp uf1PaintMeter_). Loop thread, after paint.
    bool paced() const { return paced_; }

  private:
    void paintMeter_(const reasixty::rme::face::Out& o, const Uf1ExtHooks& h, const ext::Uf1Show& s);

    std::shared_ptr<ext::Uf1Source> link_;   // an extension's, or the DAW's (DawUf1.h)
    reasixty::rme::face::Cache     cache_;
    std::array<int, 27>            lampCache_{};
    std::chrono::steady_clock::time_point navSent_{};
    std::array<std::uint8_t, 4>    bars4_{ 0xFF, 0xFF, 0xFF, 0xFF };
    std::array<std::uint8_t, 11>   tc_{};
    std::uint8_t                   layout_ = 0;            // the large screen's layer as painted, 0 = none yet
    int                            view_ = -1;             // the meter screen as painted, -1 = none
    bool                           paced_ = true;
    std::array<std::uint8_t, 64>   rta_{};                 // the meter screens as sent
    int                            rtaBand_ = -1;
    std::array<std::uint8_t, 2>    rtaAxis_{ 0xFF, 0xFF };
    std::array<std::vector<std::uint8_t>, 4> loud_{};
    std::array<std::uint8_t, 251>  eqCol_{};               // the graph as drawn
    std::uint8_t                   eqTail_ = 0xFF;
    std::atomic<bool>              touched_{false};
    std::atomic<bool>              shown_{false};
};

} // namespace orc
