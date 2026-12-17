#pragma once
//
// ORC's surface thread: the UF1 half, running on its own.
//
// Up to stage 6 this was the body of main(). Stage 7 gives ORC a window, and a
// window owns the main thread on macOS, so the tick moved here. What crosses
// between the two threads is one small struct behind one mutex, plus the atomic
// that says which view has the screen.
//
// ⛔ THE UI NEVER TOUCHES THE DEVICE. It reads status() and sets setStrip();
// every libusb call and every frame stays on this thread. UF1Device::send is
// documented thread-safe (UF1Device.h), but "thread-safe" is not a licence to
// have two owners, and one owner is cheaper to reason about than a mutex.
//
// ⇨ A CLOSED SURFACE IS A STATE, NOT AN EXIT. Before stage 7, ORC quit with
// status 1 when the UF1 would not open. It cannot do that any more: the window
// has to come up so it can SAY that the surface is held by something else, and
// ORC has to be able to run next to REAPER while Rea-Sixty holds the hardware.

#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "RmeInput.h"
#include "SurfaceSleep.h"
#include "Uf1Pacer.h"
#include "UF1Device.h"
#include "Uf1Spread.h"
#include "ExtUf1Face.h"
#include "ExtUf1Overlay.h"
#include "Uc1Surface.h"
#include "Uf8Surface.h"

namespace orc {

// What the surface knows about itself. Copied out under the lock; the window
// gets a snapshot, never a reference.
struct Status {
    bool        open   = false;
    std::string serial;
    // Why it is not open, verbatim from UF1Device::lastError(). ⛔ Not
    // interpreted: libusb cannot tell "no UF1 on the bus" from "another program
    // holds it" at the open step, so ORC repeats what it was told instead of
    // inventing a third state it cannot prove.
    std::string error;
    long        frames = 0;
    bool        off    = false;   // switched off on the UF1 page
};

class Surface {
  public:
    ~Surface();

    void start();
    void stop();

    Status status() const;
    Uf8Status uf8Status() const { return uf8_ ? uf8_->status() : Uf8Status{}; }
    Uc1Status uc1Status() const { return uc1_ ? uc1_->status() : Uc1Status{}; }

    // ⇨ THE VIEW IS PART OF THE INPUT STATE, not a flag of its own. The channel
    // encoder's push and the settings window are two ways to the same switch,
    // and a second copy of it would be one of them going stale.
    bool strip() const { return in_.strip.load(); }
    void setStrip(bool on) { in_.strip.store(on); }
    // 360 was pressed: the app opens the settings window on its main thread.
    // Set on the device thread, taken (and cleared) by the app's timer.
    bool takeSettingsRequest() { return settingsRequest_.exchange(false); }
    // The window, once, as if 360 had been pressed (after an imported profile).
    void requestSettings() { settingsRequest_.store(true); }
    // Whether that window is showing: the app's timer writes it, the 360 lamps
    // on both surfaces read it.
    void setSettingsShown(bool on) { settingsShown_.store(on); }

  private:
    void loop_();

    void onEvent_(const ::uf1::InputEvent& ev);
    // ⇨ AN EXTENSION ON THE UF1 (ExtUf1Face.h, plan stage 2b): the face showing,
    // -1 = TotalMix. One that stopped gives the surface back (LP6).
    int  uf1ExtNow_() const;
    // A UF1 key whose binding is a show action (ext_show:<id>): ORC's in every view.
    bool uf1RunsShow_(std::uint8_t id) const;
    void pacerLoop_();
    bool softKeys_(const ::uf1::InputEvent& ev);

    mutable std::mutex mu_;
    Status             st_;
    std::atomic<bool>  quit_{false};
    std::atomic<bool>  settingsRequest_{false};
    std::atomic<bool>  settingsShown_{false};
    std::thread        th_;
    std::thread        pacer_;
    ::uf1::UF1Device   dev_;

    // Header and meter for the pacer, published by the painter each pass.
    std::mutex                              cycMx_;
    std::shared_ptr<const uf1pace::Parts>   cycle_;
    std::atomic<bool>                       cycleActive_{false};
    std::atomic<long>                       sent_{0};   // frames the painter put out

    // ⇨ WHAT THE SURFACE HAS SELECTED, and the rules that act on it. Shared
    // with the extension: src/RmeInput.{h,cpp}, not a second copy. ORC leaves
    // two of the three host callbacks unset, because it has no MODE menu and no
    // fine mode; an unset callback is a state, not a failure.
    reasixty::rme::input::State in_;
    reasixty::rme::input::Host  host_;

    // The fader: whether a hand is on it, and where it stands. While it is held
    // the surface writes to TotalMix and the motor is left alone; let go and the
    // painter drives it again.
    // The side-car's soft-key bank, relative within the RME set.
    std::atomic<int>      scBank_{0};      // the bank on the UF1
    std::atomic<int>      uf8ScBank_{0};   // the bank on the UF8 (Frank 03.11.2026: one store, each shows its own)

    // ⇨ SLEEP, the extension's clock (SurfaceSleep.h): dark after the minutes
    // set on the Controls page, the first touch only wakes. The waking press is
    // swallowed with its release.
    surfsleep::Clock       sleep_;
    surfsleep::WakeSwallow wakeSwallow_;

    // ⇨ THE UF8 (docs/orc-uf8-plan.md stage 5): TotalMix on its strips, with
    // this surface's selection, soft-key bank and sleep clock. Created in
    // start(), after the members it points at.
    std::unique_ptr<Uf8Surface> uf8_;
    std::unique_ptr<Uc1Surface> uc1_;   // ORC DAW Bridge plan, block U (04.12.2026)

    // The extensions' UF1 faces, made in start() from the host's list and kept for
    // the surface's life (no face is freed under the device thread).
    std::vector<std::unique_ptr<ExtUf1Face>> uf1Ext_;
    std::atomic<int>                         uf1Mode_{-1};
    // The DAW's UF1 face (DawUf1.h), the last in uf1Ext_; -1 before start().
    int                                      uf1Daw_ = -1;
    // ⇨ THE UF1's OVERLAYS (plan 19, F1, ExtUf1Overlay.h): all of them, and who owns
    // which cell this pass (built in loop_, read by onEvent_ as one snapshot).
    std::vector<std::shared_ptr<orc::ext::Uf1Overlay>> uf1Ov_;
    mutable std::mutex                    uf1OvMu_;
    std::shared_ptr<const Uf1OverMap>     uf1OvMap_ = std::make_shared<Uf1OverMap>();
    std::shared_ptr<const Uf1OverMap> uf1OverMap() const
    {
        std::lock_guard<std::mutex> lk(uf1OvMu_);
        return uf1OvMap_;
    }
    // An event for an overlay's cell: handed to it, true. Device thread.
    bool routeUf1Overlay_(const Uf1OverMap& m, const ::uf1::InputEvent& ev);

    std::atomic<bool>     faderTouched_{false};
    std::atomic<uint16_t> faderPos_{0};
    std::atomic<bool>     faderHasPos_{false};
};

} // namespace orc
