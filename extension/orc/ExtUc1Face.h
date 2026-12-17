#pragma once
//
// ⇨ AN EXTENSION ON THE UC1 (plan .local-docs/orc-extensions-plan.md, section 13,
// stage 2b). Paints the latest Uc1Show the script left (ExtFace.h) and hands the
// pots and keys back through its Uc1Link.
//
// ⛔ ONE OWNER OF THE GLASS AT A TIME. While an extension shows, this painter
// writes what Uc1Surface's main screen writes (the centre display, the readouts,
// every ring, every lamp, the meters); Uc1Surface repaints all of it on the way
// back (repaint_). PRESETS and 360 stay ORC's: the presets menu paints over this
// face while it is open, and the face comes back whole when it closes.

#include "ExtFace.h"
#include "UC1Protocol.h"
#include "Uc1Leds.h"

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace orc {

class ExtUc1Face {
  public:
    using Send = std::function<void(std::vector<std::uint8_t>)>;

    explicit ExtUc1Face(std::shared_ptr<ext::Uc1Source> link) : link_(std::move(link)) {}

    const std::string& id() const { return link_->id(); }
    bool alive() const            { return link_->alive(); }

    // Loop thread. `force`: every cell again.
    void paint(const Send& send, bool force);
    // Device thread: a pot or a key the surface left to the extension.
    void knob(const ::uc1::KnobEvent& e);
    void button(const ::uc1::ButtonEvent& e);
    void leave();
    // Loop thread, when another face takes the glass: the GR ladders dark.
    void release(const Send& send);
    // The bus compressor's needle in dB, for the surface's device (any thread).
    float busGr() const { return busGr_.load(); }

  private:
    std::shared_ptr<ext::Uc1Source> link_;   // an extension's, or the DAW's (DawUc1.h)
    std::string               cHeader_;
    std::vector<std::uint8_t> cLarge_;
    std::string               cReadout_[2];
    std::array<int, 32>       cLamp_{};
    std::array<std::vector<std::uint16_t>, 32> cRing_;
    std::uint8_t              cMeter_[4][16] = {};
    uc1::GrLadder             grComp_, grGate_;
    std::atomic<float>        busGr_{0.f};
    int                       cBypass_ = -1;
    int                       screen_ = -1;   // the centre screen as painted
    std::string               cScreen_;       // params / list as painted
    // The two encoders send counts, not detents (uc1::stepDetents). Device thread.
    int chAcc_ = 0, secAcc_ = 0;
    std::chrono::steady_clock::time_point chLast_{}, secLast_{};
    std::atomic<bool> shown_{false};
};

} // namespace orc
