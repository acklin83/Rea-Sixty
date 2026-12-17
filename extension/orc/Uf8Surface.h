#pragma once
//
// ORC's UF8 (docs/orc-uf8-plan.md, stage 5): TotalMix on its eight strips, next
// to the UF1 or on its own.
//
// ⛔ NOTHING HERE IS A SECOND COPY. The frames are the extension's: framing
// (Uf8Frames.h), the fader read and the motor (Uf8Fader.h), the cells
// (Uf8Strips.h), the dark unit and the builders (Protocol). The rules are the
// extension's too: what a strip shows and writes (Uf8Rme), the selection, row,
// submix and window (RmeInput), the soft-key bank (RmeSoftKeys). This file is
// only the loop around them: which key goes where, the touch state, the cache.
//
// Threads: input arrives on the UF8 device's worker thread (onRaw_), painting
// runs on the Surface's loop thread (tick). Between the two: atomics, and the
// TotalMix manager, which has its own lock.

#include "RmeInput.h"
#include "RmeManager.h"
#include "SurfaceSleep.h"
#include "UF8Device.h"
#include "ExtUf8Face.h"
#include "Uf8Faces.h"
#include "Uf8Frames.h"
#include "Uf8Rme.h"
#include "Uf8Strips.h"

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <functional>
#include <string>
#include <vector>

namespace orc {

// The extension's default fine factor (g_fineFactorUf1 in main.cpp), for SHIFT
// on the UF1 and FINE on the UF8 alike. ORC has no setting for it yet.
inline constexpr double kFineFactor = 0.25;

struct Uf8Status {
    bool        open = false;
    std::string serial;   // the unit's USB serial, as the UF1 line shows its own
    std::string error;
    bool        off = false;   // switched off on the UF8 page
};

class Uf8Surface {
  public:
    // `in` is the UF1's selection (one per program), `scBank` the side-car's
    // soft-key bank, `sleep` the one clock for both surfaces, `settings` the
    // 360 request the app picks up, `settingsShown` whether its window is showing.
    Uf8Surface(reasixty::rme::input::State& in, std::atomic<int>& scBank,
               surfsleep::Clock& sleep, std::atomic<bool>& settings,
               const std::atomic<bool>& settingsShown);
    ~Uf8Surface();

    // One pass of the Surface's loop: retry the device every 2 s while it is
    // shut, paint while it is open. `yielding`: REAPER holds the surfaces, the
    // UF8 is closed and left alone (the handover, OrcConfig.h).
    void tick(bool yielding);
    // The six LAYER places (rme::Config::layerKeys: LAYER 1-3, SHIFT + LAYER 1-3),
    // from the loop every pass; a key reads them when it is pressed.
    void setLayerKeys(const std::array<std::string, 6>& keys);
    // Switched off on the UF8 page: closed, and left alone until it is on again.
    void off();
    void close();

    // Asleep (dark) or awake at the Brightness steps `led` / `lcd`
    // (Brightness.h), as the shared clock and rme.json say. Loop thread. The
    // steps are kept for a unit that opens later.
    void pushLight(bool asleep, int led, int lcd);

    Uf8Status status() const;

    // ORC_TRACE: every frame to and from the UF8 into the trace log, as the UF1's.
    void setFrameTrace(bool on) { dev_.setFrameTrace(on); }

    // ⇨ THE UF8's SIDE-CARS IN ORC (plan 2.2): Layer 1 TotalMix, 2 Hue, 3
    // DynaMount, and the DAW (the bridge's active slot). Each is a Face
    // (Uf8Faces.h), indexed by this value.
    // ⇨ THE GROUND STATE (DAW Bridge plan, section 5, Frank 04.12.2026): the DAW
    // while a slot is connected, TotalMix otherwise. The same LAYER key again
    // goes back to it, so with a DAW connected LAYER 1 twice is back on the DAW.
    enum class Mode : int { TotalMix = 0, Hue = 1, Dyna = 2, Daw = 3 };
    static constexpr int kModeCount = 4;
    // ⇨ AND THE EXTENSIONS' FACES (ExtUf8Face.h, plan stage 2): mode kExtBase + i
    // is extension face i, called up by its show action (ext_show:<id>), never by a
    // LAYER key (F1). An extension that stops gives the surface back to the ground
    // state, what LAYER 1 shows (LP6).
    static constexpr int kExtBase = 16;

    // QUICK 1-3, NAV / NUDGE / FOCUS, NORM / REC / AUTO: bound on the Soft Keys
    // page. Puts Sleep on QUICK 1 where orc.json still has the factory layer it
    // inherited. Call once the builtins are registered.
    static constexpr int kUserKeyCount = 9;
    static void seedUserKeys();

  private:
    void onRaw_(const std::uint8_t* data, std::size_t len);
    // The mode the surface is in: the one picked, or the ground state. A Mode, or
    // kExtBase + an extension face.
    int modeNow_() const;
    // LAYER 2 / 3 (which 0 / 1) in a build without extensions: the C++ Hue and
    // DynaMount side-cars (plan section 15).
    int layerMode_(int which) const;
    // ⇨ THE LAYER KEYS (Frank 17.12.2026): what place 0..5 does, as a mode to
    // pick (kGround's TotalMix / DAW choice included), kLayerDawNext, or
    // kLayerNone. An empty SHIFT place is the plain one (an empty modifier slot
    // fires plain, as every global key).
    static constexpr int kLayerNone    = -100;
    static constexpr int kLayerDawNext = -101;
    int  layerTarget_(int place) const;
    int  layerPlace_(int key, bool shift) const;     // key 0..2 -> place 0..5
    void layerPress_(int key);
    int  layerLamp_(int key, int mode) const;        // 0 dark, 1 dim, 2 lit
    mutable std::mutex           layerMu_;
    std::array<std::string, 6>   layerKeys_{ "ground", "ch.stoersender.hue", "ch.stoersender.dynamount",
                                             "daw_next", "", "" };
    // ⇨ THE OVERLAYS (plan 19, F1): all of them, and who owns which cell this pass
    // (built in paint_, read by the input on the device thread as one snapshot).
    std::vector<std::shared_ptr<ext::Uf8Overlay>> overlays_;
    std::shared_ptr<const Uf8OverMap> overMap() const
    {
        std::lock_guard<std::mutex> lk(ovMu_);
        return overMap_;
    }
    mutable std::mutex                ovMu_;
    std::shared_ptr<const Uf8OverMap> overMap_ = std::make_shared<Uf8OverMap>();
    // The face of a mode. Exactly one per pass.
    Uf8Face& faceAt_(int m) const
    {
        return m >= kExtBase ? *extFaces_[static_cast<size_t>(m - kExtBase)] : *faces_[static_cast<size_t>(m)];
    }
    Uf8Face& face_() const { return faceAt_(modeNow_()); }
    void paintLeds_();
    void setMode_(int m);
    void onFrame_(const uf8frames::Frame& f);
    void onButton_(std::uint8_t id, bool pressed);
    void paint_();
    void resetCache_();
    std::int64_t nowMs_() const;
    double scale_() const { return fineHeld_.load() ? kFineFactor : 1.0; }
    // Shift as a gesture: this surface's FINE key, a key bound to mod_shift, or
    // the keyboard, read here and now.
    bool shiftNow_() const;
    // A user key (QUICK, NAV ..., NORM ...) whose binding is a show action
    // (ext_show:<id>): ORC's in every face, never the face's.
    bool runsShow_(std::uint8_t id) const;
    // A V-Pot's: the speed from the UF8 page on top. The CHANNEL encoder keeps
    // scale_(), it has its own step (Frank 30.10.2026).
    double potScale_(double speed) const { return speed * scale_(); }
    void send_(const reasixty::rme::uf8side::Writes& w);

    reasixty::rme::input::State& in_;
    std::atomic<int>&            scBank_;
    surfsleep::Clock&            sleep_;
    std::atomic<bool>&           settings_;
    const std::atomic<bool>&     settingsShown_;
    surfsleep::WakeSwallow       wakeSwallow_;

    uf8::UF8Device               dev_;
    uf8frames::Assembler         asm_;          // device thread only
    reasixty::rme::uf8side::Side side_;

    // Touch: a hand on the cap. The release is held 150 ms, as on the UF1
    // (RmeFace, "Touch-Entprellung"): the sensor bounces under a held finger,
    // and a motor driven on every bounce fights the hand.
    std::array<std::atomic<bool>, 8>         touched_{};
    std::array<std::atomic<std::int64_t>, 8> releasedMs_{};
    std::array<std::atomic<bool>, 8>         engaged_{};
    std::atomic<bool>                        fineHeld_{false};
    // What LAYER picked, or kGround: the DAW if connected, else TotalMix.
    static constexpr int                     kGround = -1;
    std::atomic<int>                         mode_{kGround};
    int                                      painted_ = -1;  // loop thread: the mode last painted
    std::atomic<bool>                        flip_{false};
    // A lamp's state and colour in one key (paintLeds_), -1 = not sent yet.
    std::array<std::int64_t, 37>             cLed_{};
    std::array<std::int64_t, kUserKeyCount>  cUser_{};
    std::atomic<bool>                        repaint_{true};
    std::atomic<int>                         led_{4}, lcd_{4};   // Brightness.h steps

    // What the device shows (Uf8Strips::Cells point in here). Loop thread.
    std::array<std::string, 8>   cUpper_, cCs_, cChan_, cFt_, cFu_, cVl_, cSl_;
    std::array<std::int32_t, 8>  cTop_{};
    std::array<std::uint32_t, 8> cTopRgb_{};
    std::array<std::int8_t, 8>   cSel_{}, cCut_{}, cSolo_{};
    std::array<std::uint32_t, 8> cSelRgb_{}, cCutRgb_{}, cSoloRgb_{};   // forgetLedOnColour
    std::array<std::uint16_t, 8> cPb_{};
    std::uint16_t                cBar_[8] = {};
    std::uint8_t                 cMode_[8] = {};
    bool                         ringInit_ = false;
    std::array<int, 8>           cColour_{};
    std::array<std::uint8_t, 16> cVu_{};
    int                          cSelMask_ = -1;
    std::int64_t                 cChanLed_ = -1;   // the CHANNEL key's lamp, -1 = never sent

    std::chrono::steady_clock::time_point lastTry_{};
    std::string                            lastErr_;
    mutable std::mutex                     mu_;
    Uf8Status                              st_;

    // Last: they refer to the members above.
    Uf8FaceCtx                                       ctx_;
    std::array<std::unique_ptr<Uf8Face>, kModeCount> faces_;
    // The extensions that loaded before this surface was made (ExtHost.h): fixed
    // for the surface's life, so no face is ever freed under the device thread.
    std::vector<std::string>                         extIds_;
    std::vector<std::function<bool()>>               extAlive_;
    std::vector<std::unique_ptr<Uf8Face>>            extFaces_;
};

} // namespace orc
