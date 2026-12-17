#pragma once
//
// ⇨ ORC's UC1 (ORC DAW Bridge plan, block U; Frank 04.12.2026): the UC1 as a
// channel strip for the selected TotalMix channel, the one the UF1 and the UF8
// have selected (rmei::State, one per program). PRESETS opens TotalMix'
// snapshots and layouts.
//
// ⛔ NOTHING HERE IS A SECOND COPY. The frames are the extension's (UC1Protocol,
// UC1Device), the parameters RmeStrip's, the channel rules RmeUf1's / RmeInput's,
// the snapshots RmeSoftKeys'. This file is the loop around them: which control
// goes where (Uc1Rme.h), what the glass shows, the cache.
//
// Threads, as Uf8Surface: input on the UC1 device's worker (button / knob
// handlers), painting on the Surface's loop thread (tick). Between the two:
// atomics, one small mutex for the last edit, and the TotalMix manager's lock.

#include "ExtUc1Face.h"
#include "ExtUc1Overlay.h"
#include "RmeInput.h"
#include "SurfaceSleep.h"
#include "UC1Device.h"

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace orc {

struct Uc1Status {
    bool        open = false;
    std::string serial;
    std::string error;
    bool        off = false;   // switched off on the UC1 page
};

class Uc1Surface {
  public:
    Uc1Surface(reasixty::rme::input::State& in, surfsleep::Clock& sleep, std::atomic<bool>& settings);
    ~Uc1Surface();

    // One pass of the Surface's loop: retry the device every 2 s while it is
    // shut, paint while it is open. `yielding`: REAPER holds the surfaces.
    void tick(bool yielding);
    // Whether TotalMix is in use (Surface's loop, every pass): without it the UC1
    // shows the DAW while one is connected (plan 20, U-D4, as the UF1).
    void setTotalMixOn(bool on) { totalMixOn_.store(on); }
    void off();
    void close();
    // Asleep (dark) or awake at the Brightness steps (Brightness.h).
    void pushLight(bool asleep, int led, int lcd);
    Uc1Status status() const;

  private:
    enum Menu : int { kMain = 0, kPick = 1, kList = 2 };   // PRESETS: pick the kind, then the list

    void onButton_(const uc1::ButtonEvent& e);
    void onKnob_(const uc1::KnobEvent& e);
    void paint_();
    // What is under the overlays; true when it painted from scratch this pass.
    bool paintBase_();
    // ⇨ THE OVERLAYS (plan 19, F1, ExtUc1Overlay.h): this pass's map, built once the
    // face is chosen (paintBase_), read by the gate (send_), the painter and the input.
    void updateOverlays_(int ext);
    void send_(std::vector<std::uint8_t> f);   // the gated sink of what is under
    std::shared_ptr<const Uc1OverMap> ovMap() const
    {
        std::lock_guard<std::mutex> lk(ovMu_);
        return ovMap_;
    }
    void paintMain_();
    void paintMenu_();
    void setMenu_(int m);
    void note_(const char* param, bool busComp);   // a value just changed: read it out
    void send_(const reasixty::rme::input::Writes& w);
    // ⇨ AN EXTENSION ON THE UC1 (ExtUc1Face.h, plan stage 2b): the face showing,
    // -1 = TotalMix. One that stopped gives the surface back (LP6).
    int  extNow_() const;
    std::int64_t nowMs_() const;

    reasixty::rme::input::State& in_;
    surfsleep::Clock&            sleep_;
    std::atomic<bool>&           settings_;
    surfsleep::WakeSwallow       wakeSwallow_;

    uc1::UC1Device dev_;

    std::atomic<bool> fineHeld_{false};
    std::atomic<int>  menu_{kMain};
    std::atomic<int>  presetKind_{0};   // 0 snapshots, 1 layouts
    std::atomic<int>  presetSel_{0};
    std::atomic<bool> menuDirty_{true};
    std::atomic<bool> repaint_{true};
    std::atomic<int>  led_{4}, lcd_{4};
    // The two encoders' counts to detents (uc1::stepDetents). Device thread only.
    int  chAcc_ = 0, secAcc_ = 0;
    std::chrono::steady_clock::time_point chLast_{}, secLast_{};

    // The last value the UC1 changed, for the readout (device thread writes,
    // loop thread reads).
    std::mutex   edMx_;
    std::string  edParam_;
    bool         edBus_   = false;
    bool         edDirty_ = false;

    // What the glass shows (loop thread).
    int          shownMenu_ = -1;
    std::string  cChannel_;            // row | channel | names, the key of the header
    std::vector<std::uint8_t> cLarge_; // the large triple, repeated in every readout burst
    std::string  cReadout_[2];         // zone 0x03, 0x05
    std::int64_t readoutMs_[2] = {0, 0};
    std::array<int, 32> cLamp_{};      // per button id, -1 = not sent
    std::array<std::vector<std::uint16_t>, 32> cRing_;   // per knob id, uc1::ringFrames' cache
    std::uint8_t cMeter_[4][16] = {};  // I/O meters, uc1::ioMeterFrames' caches: in L, in R, out L, out R
    bool         darkSent_ = false;

    // The extensions' UC1 faces, made when the surface is, kept for its life.
    std::vector<std::unique_ptr<ExtUc1Face>> ext_;
    std::atomic<int>                         extMode_{-1};
    int                                      dawFace_ = -1;      // the DAW's face in ext_ (DawUc1.h)
    std::atomic<bool>                        totalMixOn_{true};
    int                                      extPainted_ = -1;   // loop thread
    std::vector<std::shared_ptr<ext::Uc1Overlay>> ov_;
    mutable std::mutex                    ovMu_;
    std::shared_ptr<const Uc1OverMap>     ovMap_ = std::make_shared<Uc1OverMap>();
    std::string                           ovClaims_;      // loop thread
    Uc1OverPainter                        ovPaint_;       // loop thread
    // The two encoders count detents for an overlay too (uc1::stepDetents). Device thread.
    int ovChAcc_ = 0, ovSecAcc_ = 0;
    std::chrono::steady_clock::time_point ovChLast_{}, ovSecLast_{};

    std::chrono::steady_clock::time_point lastTry_{};
    std::string        lastErr_;
    mutable std::mutex mu_;
    Uc1Status          st_;
};

} // namespace orc
