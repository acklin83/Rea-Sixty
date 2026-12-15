#pragma once
//
// UC1Surface — the REAPER-facing glue that wires UC1Device events to
// track/plugin state and back.
//
// Threading: UC1Device fires knob/button callbacks on its libusb worker
// thread. REAPER API calls must happen on REAPER's main thread. So the
// surface enqueues raw events and exposes poll() — the host (main.cpp)
// calls poll() from a REAPER timer / Run() hook on the main thread.
// All REAPER API calls happen inside poll().
//

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>
#include "SslPresetLibrary.h"

#include "FocusedParam.h"
#include "UC1Device.h"
#include "UC1PluginMap.h"
#include "UC1Protocol.h"
#include "VirtualNotch.h"

namespace uc1 {

// Central Control Panel mode (UC1 User Guide p.18-21). The Back/Confirm
// buttons + Secondary Encoder change semantics depending on this mode;
// LCD top-label reflects the current mode. TRANSPORT lives outside any
// menu hierarchy — entered from MAIN via Sec-Encoder push.
enum class Uc1Mode : uint8_t {
    Main,
    ExtFuncs,   // Phase B — display only for now, no scroll/adjust UX
    Routing,    // Phase A3 — Sec-Enc cycles SSL CS routing-order chunk attr
    Presets,    // Phase A4 — Sec-Enc scrolls presets, Confirm/push loads
    Transport,  // Phase A2 — Back=Stop, Confirm=Play, Sec-Enc scrubs
};

// Simple host-visible state. Filled by poll(); inspect for debugging.
struct SurfaceStats {
    uint64_t knobEventsHandled    = 0;
    uint64_t buttonEventsHandled  = 0;
    uint64_t knobEventsSuppressed = 0;  // no plugin binding
    uint64_t buttonEventsSuppressed = 0;
};

class UC1Surface {
public:
    UC1Surface();

    // Attach to a UC1Device. Must be called before the device is opened
    // (so the callbacks are in place when events start flowing) OR right
    // after open(). Safe to call multiple times — replaces the prior
    // hookup.
    void attach(UC1Device& device);

    // Set the track whose SSL plugins the UC1 should drive. Pass nullptr
    // to detach (no track focused — UC1 goes idle). Call this from
    // REAPER's SetTrackSelected callback or similar.
    // `file`/`line` name the caller for the full-repaint statistics
    // (noteFullRepaint_); callers never pass them.
    void setFocusedTrack(void* track /*MediaTrack**/,
                         const char* file = __builtin_FILE(), int line = __builtin_LINE());

    // Force a full re-push of every cached LED state on the next refresh.
    // Used to recover from device init-flood overlap at startup: our
    // initial refresh() can race with the firmware's own LED clear that
    // fires shortly after open(), leaving rings in stale positions until
    // the next focus change. Calling this drops the cache so the next
    // refresh writes every cell from scratch.
    void invalidateCache(const char* file = __builtin_FILE(), int line = __builtin_LINE());

    // Accessor so REAPER callbacks (e.g. SetSurfaceMute) can gate their
    // UC1 refreshes on whether the event concerns the focused track.
    // ⛔ nullptr for a track that was deleted: REAPER sends no track-list
    // callback, so focusedTrack_ dangles until dropDeletedFocus() runs, and
    // a reader in between crashed inside REAPER (dna598 dump 15.12.2026,
    // Track_GetPeakInfo in the UC1 I/O meter).
    void* focusedTrack() const;
    // Drop a focused track that was deleted and move the focus to the
    // track that sat directly above it. The timer calls it every tick in
    // every mode, before any reader; refresh() and Encoder 1 call it too.
    // Returns true when it dropped one.
    bool dropDeletedFocus();
    // Public version of the BC-anchor resolver — used by the
    // multi-instance picker dispatch to know which track to cycle
    // BC instances on (independent of focused track).
    void* bcAnchorTrackPublic() const { return effectiveBcTrack_(); }

    // Set the BC anchor without changing REAPER's track selection. Used
    // by chaseLastTouchedFx when "Track selection follows parameter
    // change" is on and a BC-domain param is edited: BC encoder follows
    // the manipulated track while REAPER selection (= CS Channel) stays
    // put. Validates the pointer; nullptr / stale = no-op.
    void setBcAnchorTrack(void* track /*MediaTrack**/);

    // BC-track scroll (was the hardcoded MAIN-mode behaviour of
    // Encoder 2). Walks BC-bearing tracks in project order relative to
    // the current BC anchor, then re-anchors to the hit. Now exposed
    // publicly so the `bc_track_scroll` builtin can reach it after
    // bindings dispatch. step < 0 = previous BC track, step > 0 = next.
    void applyBcTrackScroll(int step);

    // Same scroll logic as applyBcTrackScroll, but additionally calls
    // SetOnlyTrackSelected + followSelectedInMixer so REAPER's track
    // selection and the UF8 bank follow the BC anchor. Exposed for the
    // `bc_track_scroll_select` builtin — alternative for users who
    // want the BC encoder to drive selection too.
    void applyBcTrackScrollAndSelect(int step);

private:
    void applyBcTrackScrollImpl_(int step, bool selectAlso);
public:

    // Show a 3-slot instance/FX-cycle carousel on the central LCD.
    // Mirrors the BC-scroll overlay UX: claims the central layout
    // sub=0x02, writes `header` to the LCD top label, and replaces
    // the LARGE track-name triple with the supplied strings for ~3 s.
    // After timeout, refresh() repaints the regular MAIN layout
    // (BC carousel + central label). Mutually exclusive with the
    // BC-scroll overlay — switching either way clears the other.
    void showInstanceCarousel(const std::string& prev,
                              const std::string& curr,
                              const std::string& next,
                              const std::string& header);

    // Nav Mode carousel (Phase 2.8b). Same 3-slot triple as the
    // instance carousel but PERSISTENT — no auto-fade timer. Holds
    // the LCD until hideNavCarousel(). Strings + palette are cached;
    // re-calling with identical args is a no-op (lets callers push on
    // every poll without flooding USB). Pass paletteIdx=0 to leave
    // the colour bar dark.
    void showNavCarousel(const std::string& prev,
                         const std::string& curr,
                         const std::string& next,
                         const std::string& header,
                         uint8_t paletteIdx);

    // Tear down the Nav carousel and repaint the regular MAIN layout.
    void hideNavCarousel();
    bool navCarouselActive() const { return navCarouselActive_; }

    // Current Central Control Panel mode (Phase 2.8b — needed so the
    // Nav-mode arbitration loop can edge-detect entry/exit and save
    // the prior mode for restore on Nav exit).
    Uc1Mode mode() const { return mode_; }

    // Programmatically switch the Central Control Panel mode. Must be
    // called on the main thread — internally runs the same LCD-banner /
    // dot-LED / refresh sequence the menu buttons trigger. Used by
    // the Nav arbitration loop: force Main on Nav entry, restore prior
    // on Nav exit.
    void setMode(Uc1Mode m);

    // Drain queued hardware events. Call from REAPER's main thread on a
    // timer (Run() or a deferred action). Returns the number of events
    // handled this tick.
    int poll();

    // Refresh derived state: re-read all plugin params, push current
    // display text and LED states to the UC1. Call after setFocusedTrack
    // or after the user edits plugin params in REAPER.
    //
    // Coalescing: while `refreshCoalescing_` is set (during poll()'s knob/
    // button drain), refresh() only marks `refreshDirty_` and returns —
    // poll() runs ONE real refresh afterwards. A fast CHANNEL-encoder flick
    // queues many events, each landing a track-step → setFocusedTrack →
    // refresh(); without coalescing those N heavy frame-bursts back up in
    // the device's firmware queue and the 7-seg / LCD visibly count up for
    // a second after the turn stops. One final refresh jumps straight to
    // the landed track (matching the UF8 strips). Frank 2026-06-19.
    void refresh();

    // Push GR values (positive dB of reduction) to the UC1's three GR
    // surfaces independently:
    //   bcGrDb       → BC mechanical needle (FF 5B stream at 50 Hz)
    //   csCompGrDb   → CS Comp 5-LED strip (cells 0x5C..0x60)
    //   csGateGrDb   → CS Gate 5-LED strip (cells 0x61..0x65)
    // Thread-safe; enqueued and flushed on the next send. Safe to call
    // at any rate (clamped internally). Defaults to 0 silence the
    // respective surface.
    void pushGainReduction(float bcGrDb, float csCompGrDb, float csGateGrDb);
    // Convenience: same value to all three meters.
    void pushGainReduction(float dB) { pushGainReduction(dB, dB, dB); }

    // Push a VU level (0..255 byte value) for input/output meter.
    // meter: 0 = input, 1 = output.
    void pushVu(uint8_t meter, uint8_t level);

    // Push Channel Strip stereo I/O VU meters. Each meter is 16 LEDs
    // tall × 2 channels (L + R interleaved at cell pairs), driven by
    // independent dB values per channel:
    //   inputL/inputR  → 16-LED Input  meter (pre-FX, ideally)
    //   outputL/outputR → 16-LED Output meter (post-FX track peak)
    // Bottom LED (LED 0) is "dark padding" — never lit per SSL UC1
    // hardware design. Effective range is LED 1..15.
    // Decoded from `uc1_13_vu_meters.pcapng` (silence / -20 / -10 /
    // -6 / 0 dBFS test stages).
    void pushCsVu(float inputL, float inputR, float outputL, float outputR);

    // For diagnostics.
    SurfaceStats stats() const { return stats_; }
    const std::string& lastError() const { return lastError_; }

private:
    // ⇨ WHO REPAINTS THE WHOLE UC1 (16.10.2026). Every cache drop (invalidateCache,
    // setFocusedTrack) makes the next poll rewrite every LED, ~640 frames. At
    // 14:41 that day it ran 6 to 15 times a second for four seconds. Counted per
    // caller, and a second with 3 or more goes to rea_sixty_uc1_stats.log.
    void noteFullRepaint_(const char* file, int line);
    void flushRepaintStats_();
    std::unordered_map<std::string, int> repaintBy_;
    int repaintTotal_ = 0;
    std::chrono::steady_clock::time_point repaintWindow_ = std::chrono::steady_clock::now();

    // --- event dispatch (main thread) ---
    void handleKnob_(const KnobEvent& ev);
    void handleButton_(const ButtonEvent& ev);

    // Convert a 6-bit-signed delta click into a 0..1 normalized increment.
    // Sensitivity is tuned so a full sweep takes ~half a pot rotation on
    // the UC1 (~15-20 clicks) without feeling jumpy.
    double clickToDelta_(int8_t delta) const;

    // Push the currently-active knob's value to the right display zone.
    // zone = Bus Comp reader (0x05) for Bus Comp knobs, Channel Strip
    // reader (0x03) for CS knobs.
    void pushKnobReadout_(uint8_t knobId, void* track, int fxIdx,
                          int vst3Param, uint8_t zone,
                          std::string_view label);

    // Push LED-cell state for a button. Three-state version supports
    // the section-bypass cascade — when a section is bypassed, its
    // member LEDs render at half-brightness (kStateDim, 0x33) instead
    // of full bright/off. The bool overload is a convenience for
    // single-button toggles where dim isn't applicable.
    enum class LedState : uint8_t { Off, Dim, On };
    void pushButtonLed_(uint8_t buttonId, LedState state);
    void pushButtonLed_(uint8_t buttonId, bool on) {
        pushButtonLed_(buttonId, on ? LedState::On : LedState::Off);
    }

public:
    // Touch-to-Learn hardware feedback (Frank 2026-06-20). When a knob/button
    // is touch-armed, drive its ring "breathing" / LED blink + a "Waiting"
    // readout while we wait for the plug-in wiggle. `breath01` ∈ [0,1] (ring
    // brightness), `blink` = button on/off phase. Call each poll while armed;
    // call clearTouchLearnFeedback() once on disarm to restore normal LEDs.
    void touchLearnFeedback(double breath01, bool blink);
    void clearTouchLearnFeedback();
private:
    int  tlKnob_ = -1;   // touch-armed encoder id (-1 = none)
    int  tlBtn_  = -1;   // touch-armed button id  (-1 = none)
    int  tlDom_  = 0;    // 0 = Channel Strip, 1 = Bus Comp (readout zone)
    bool tlFxActive_ = false;  // feedback currently painted

    // Push a "<label>   <value>" readout to the section LCD after a
    // button toggle, mirroring SSL 360°'s zone-0x03/0x05 transient
    // text. The manual lists this as the "currently selected param
    // name + value" field for both Channel Strip and Bus Comp Mode.
    void pushButtonReadout_(uint8_t buttonId, std::string_view label,
                            std::string_view value, uint8_t zone);

    // The track whose Bus Comp section is shown in the BC carousel /
    // BC slot. Independent of focusedTrack_: the CHANNEL encoder
    // scrolls focusedTrack_ but never moves this; the BC encoder
    // moves only this (REAPER's selection follows as a side-effect,
    // which then updates focusedTrack_ via the SetSurfaceSelected
    // callback). Returns the effective anchor — bcAnchorTrack_ if
    // still in the project, else falls back to the first BC-bearing
    // track in the project (lazy auto-anchor).
    void* effectiveBcTrack_() const;

    // Push the LED ring around a rotary pot. `normalized` is the 0..1
    // VST3 param value. Cell layout per knob is stored in a static
    // table (cap37..cap41); knobs not yet mapped no-op silently.
    // `dim`=true renders the position dot at kStateDim brightness for
    // the section-bypass cascade — rest of the ring stays unlit.
    void pushKnobRing_(uint8_t knobId, double normalized, bool dim = false);

    // Force every cell of a knob's ring fully dark. Used when the focused
    // track has no CS plug-in (or no BC anchor) so EQ/DYN/BC rings don't
    // leave stale dots glowing on the previous track's value.
    void clearKnobRing_(uint8_t knobId);

    // Section-bypass cascade. Computed once per poll() before LED
    // pushes; consumed by buttonCascadeDim_/knobCascadeDim_ to override
    // LED brightness on plug-in-param controls when their section is
    // bypassed.
    struct CascadeState {
        bool csBypassed = false;
        bool bcBypassed = false;
        bool eqOff      = false;
        bool dynOff     = false;
    };
    CascadeState computeCascade_(void* csTr, const UC1Bindings& csBindings,
                                 void* bcTr, const UC1Bindings& bcBindings);
    bool buttonCascadeDim_(uint8_t buttonId, const CascadeState&) const;
    bool knobCascadeDim_(uint8_t knobId, const CascadeState&) const;

    // Push the focused-param's value for the focused track to the right
    // section LCD zone (0x03 for ChannelStrip domain, 0x05 for BusComp).
    // Used when an external writer (UF8 Page <->, plugin GUI poll)
    // changes uf8::g_focusedParam, or when setFocusedTrack moves to a
    // new track and the same focused slot now references a different
    // plugin instance with a different value. No-op if domain is None
    // or the focused track lacks a plug-in of the focused domain.
    void pushFocusedParamReadout_();

    // Render the PRESETS-mode LCD content. Selector subscreen shows a
    // CHANNEL STRIP / BUS COMP toggle; Browse subscreen shows the
    // currently-loaded preset name + "..." prev/next indicators.
    // Called on entering PRESETS and on every encoder rotation /
    // submode switch within PRESETS. No-op outside PRESETS.
    void renderPresetsSubscreen_();

    // Render the EXTENDED FUNCTIONS list LCD content. Long-label header
    // for the currently-selected entry + 3-slot triple showing
    // prev/curr/next short labels. Sec-Encoder rotation moves the
    // cursor, BACK exits to MAIN. Adjust-mode (push to enter, rotate
    // to change value) is Phase B.1 — TBD pending capture data.
    void renderExtFuncsSubscreen_();

    // One resolved EXT FUNCS carousel entry (label + the param to read/adjust).
    // Built fresh per interaction from either the SSL built-in list (kExtFuncs,
    // resolved via slotId against the focused CS plug-in) or, for a user-mapped
    // non-SSL CS plug-in, that map's user-curated `extFuncs`.
    struct ExtFuncItem {
        std::string shortLabel;   // 3-slot carousel (<= 14 chars)
        std::string longLabel;    // LCD header
        int         vst3Param = -1;  // -1 = label only, nothing to read/adjust
        int         linkIdx   = -1;  // >=0 = SSL slot (enables usl knob-travel
                                     // + param-group broadcast); -1 = free param
        int         special   = 0;   // not a param: 1 = A/B (plug-in state), 2 = PLUG-IN (SSL Strip Mode)
    };
    // Resolve the active EXT FUNCS list for the focused CS plug-in. Empty when
    // a user-mapped CS plug-in has no curated entries (caller shows "(none)").
    std::vector<ExtFuncItem> activeExtFuncs_();

    // Render the ROUTING LCD content for the focused track's CS plug-in
    // CURRENT routing-flag combo (no change applied). Called on entering
    // ROUTING so the order indicator shows immediately instead of staying
    // blank until the user's first encoder click. No-op outside ROUTING /
    // when no focused CS plug-in.
    void renderRoutingSubscreen_();

    // --- state ---
    UC1Device* device_ = nullptr;
    void*      focusedTrack_ = nullptr;  // MediaTrack*
    // Current index within each button's explicit push-cycle (pushSteps),
    // keyed by UC1 button id. A multi-param macro can have several steps
    // matching the live param state at once, so we can't re-derive the
    // position purely from state on each press — we remember where we are
    // and only re-derive when the remembered step no longer matches.
    // -1 = unknown (derive from state). See UC1Surface::handleButton_.
    int        pushStepIdx_[0x20] = {
        -1,-1,-1,-1,-1,-1,-1,-1, -1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1, -1,-1,-1,-1,-1,-1,-1,-1 };
    // Same, keyed by UC1 KNOB id — for rotary step-cycle (a knob scrubbing
    // through a curated PushStep list). See UC1Surface::handleKnob_.
    int        knobStepIdx_[0x20] = {
        -1,-1,-1,-1,-1,-1,-1,-1, -1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1, -1,-1,-1,-1,-1,-1,-1,-1 };
    // Last-known zero-based project index of focusedTrack_. Updated each
    // poll tick while the pointer is valid; consumed when the pointer
    // goes invalid (track deletion) so the fallback can land on the
    // track that was directly above the deleted one instead of always
    // snapping to track 0.
    int        lastFocusedTrackIdx_ = -1;

    // BC display anchor — null until the BC encoder is used (then it
    // pins). Persists across CHANNEL-encoder scrolling so the BC
    // section keeps showing the same plugin instance. See
    // effectiveBcTrack_() for fallback semantics.
    void*      bcAnchorTrack_ = nullptr;  // MediaTrack*

    // Central Control Panel mode. Defaults to MAIN on construction;
    // resets to MAIN on focusedTrack change so a new track always lands
    // in the canonical view. Mode transitions update the LCD top label
    // and gate Back/Confirm/Sec-Enc behavior in poll().
    Uc1Mode    mode_ = Uc1Mode::Main;

    // PRESETS sub-mode (decoded uc1_38 2026-05-01). Pressing PRESETS
    // enters the CS/BC selector; pushing the Sec-Encoder confirms the
    // domain and drills into that domain's preset list.
    enum class PresetsSubMode : uint8_t {
        Selector,  // banner 0x03 — choose CS or BC
        Browse,    // banner 0x02 — preset list inside selected domain
    };
    PresetsSubMode presetsSub_ = PresetsSubMode::Selector;
    // SSL's OWN preset library for the browsed plug-in. REAPER's preset API is
    // EMPTY for every SSL plug-in (TrackFX_GetPreset returns nothing), which is
    // why this screen had nothing to show and no way to load — the presets live
    // on disk, one folder per plug-in, and sslpreset reads them. Same source and
    // same loader the UF1's browser uses.
    std::vector<sslpreset::Entry> presetList_;
    int         presetSel_    = 0;      // index into the CURRENT folder's rows
    // Folder the browser is standing in ("" = the plug-in's top level). SSL
    // files its presets in folders and the 4K E has 114 of them across a dozen
    // producers — a flat list of 14-character rows is unusable (Frank
    // 2026-08-20: "zeigt sie alle flach, nicht in ordnern").
    std::string presetGroup_;
    void*       presetTrack_  = nullptr;  // instance the list was built for
    int         presetFx_     = -1;
    // Rebuild presetList_ for the focused plug-in and select what it has loaded.
    void refreshPresetList_();
    // One row of the browse list: a sub-folder to step into, or a preset to load.
    struct PresetRow { std::string label; bool isFolder; int entry; };
    // The rows of presetGroup_: its sub-folders first, then its own presets.
    std::vector<PresetRow> presetRows_() const;
    bool           presetsSelectCs_ = true;  // false = BC selected

    // EXT_FUNCS scroll cursor — index into the kExtFuncs list (defined
    // inline in UC1Surface.cpp). Reset to 0 on every entry to EXT_FUNCS.
    int            extFuncsIdx_ = 0;
    // EXT_FUNCS adjust state. False = scrolling list (encoder rotation
    // cycles cursor); true = parameter is "live" (encoder rotation
    // changes the param value via TrackFX_SetParamNormalized). Toggled
    // by Sec-Encoder push.
    bool           extFuncsActive_ = false;
    // Current live ext-func target + its last-rendered value, so poll() can
    // re-render the subscreen when the param moves from OUTSIDE the UC1 (UF8
    // V-Pot, plugin GUI, automation) — keeps the UC1 value mirroring the edit.
    int            extFuncsCurFx_    = -1;
    int            extFuncsCurParam_ = -1;
    double         extFuncsLastVal_  = -999.0;

    // MAIN-mode BC-scroll overlay (decoded uc1_41 2026-05-01). On every
    // BC-encoder detent in MAIN, SSL360 puts the central LCD into a
    // sub-mode (banner 0x01 sub=0x02) with a "BUS COMP 2" header above
    // the BC-track-name carousel. After ~1.5s of no further detents the
    // overlay reverts to plain MAIN (banner 0x01 sub=0x00, header
    // "MAIN"). bcScrollOverlayUntil_ holds the timeout deadline; the
    // bool flag tracks whether a revert frame is still pending so we
    // don't spam it on every poll.
    bool                                  bcScrollOverlayActive_ = false;
    std::chrono::steady_clock::time_point bcScrollOverlayUntil_{};
    // refresh() coalescing across a single poll() drain — see refresh()
    // doc. Set/cleared by poll() around the event loop; refresh() honours
    // them to collapse N per-event repaints into one final repaint.
    bool                                  refreshCoalescing_ = false;
    bool                                  refreshDirty_ = false;
    // Mirror for CS / channel-encoder scrolling. While active,
    // pushFocusedParamReadout_ suppresses zone 0x03 (CS readout) so
    // the SMALL track-name carousel has the upper LCD area to itself.
    // Set on each Encoder 1 detent; reverts after the timeout.
    bool                                  csScrollOverlayActive_ = false;
    std::chrono::steady_clock::time_point csScrollOverlayUntil_{};

    // Instance / FX-cycle carousel overlay. Driven by showInstanceCarousel
    // (called from applyInstanceCycle_ / applyFxCycle_ via the bindings
    // builtins). Same layout slot (sub=0x02) as the BC-scroll overlay —
    // they're mutually exclusive. While active, pushFocusedParamReadout_
    // suppresses BOTH zone 0x03 and zone 0x05 so the carousel + header
    // own the upper LCD area uninterrupted. After the deadline poll()
    // emits the revert (sub=0x00) + refresh() to repaint the regular
    // MAIN layout.
    bool                                  instanceCarouselActive_ = false;
    std::chrono::steady_clock::time_point instanceCarouselUntil_{};
    std::string                           instanceCarouselHeader_;
    std::vector<uint8_t>                  instanceCarouselTripleFrame_;
    // CS track-name carousel (prev/curr/next) is shown only for a short
    // window after a channel switch — like SSL 360° (which drops it ~after
    // the encoder stops), not permanently. Set on focused-track change.
    // csCarouselCurrName_ caches the current (folded) track name so poll()
    // can collapse the carousel to curr-only at window expiry WITHOUT a full
    // refresh() (which would clobber the live parameter readout).
    std::chrono::steady_clock::time_point csCarouselUntil_{};
    std::string                           csCarouselCurrName_;

    // Nav Mode carousel (Phase 2.8b). Persistent — no timeout. Cached
    // strings + palette so showNavCarousel can be called every poll
    // tick without flooding USB; only the changed frames go out.
    bool                                  navCarouselActive_ = false;
    std::string                           navCarouselPrev_;
    std::string                           navCarouselCurr_;
    std::string                           navCarouselNext_;
    // Die eigene LARGE-Triple des Nav-Karussells, wie das Instanz-Karussell
    // sie hat. refresh() braucht sie, um die LCD nach einem Spurwechsel
    // wiederherzustellen, statt Kanalinhalt darüberzumalen.
    std::vector<uint8_t>                  navCarouselTripleFrame_;
    std::string                           navCarouselHeader_;
    uint8_t                               navCarouselPalette_ = 0xFF;  // 0xFF = "never sent"

    // Nav Mode push gesture (Phase 2.8b). Press timestamp lets us
    // distinguish short / long press on release. ~500 ms threshold.
    std::chrono::steady_clock::time_point navEnc2PressTime_{};
    bool                                  navEnc2Pressed_   = false;

    std::mutex               queueMu_;
    std::deque<ButtonEvent>  buttonQueue_;
    std::deque<KnobEvent>    knobQueue_;

    SurfaceStats      stats_;
    std::string       lastError_;

    // Per-knob "fine" toggle. UC1's Fine button acts as a modifier:
    // when on, knob clicks move the param by 1/4 the normal amount.
    std::atomic<bool> fineMode_{false};

    // Per-button LED state cache for the per-tick poll. -1 = unknown
    // (forces the first push), 0 = off, 1 = on. Indexed by button ID.
    // Cleared by setFocusedTrack/invalidateCache so a focus change or
    // explicit refresh re-pushes everything.
    std::array<int8_t, 0x20> lastButtonLed_;

    // Push every mapped button's LED based on current plugin/track
    // state, deduped against lastButtonLed_. Cheap when nothing changed.
    // Called from poll() so plugin-GUI edits and project-load init
    // both reflect on the LEDs without waiting for a UC1 button press.
    void pollButtonLeds_();

    // Push every mapped knob's ring based on the current normalized
    // VST3 param value. pushKnobRing_'s ringCellCache_ dedup means
    // unchanged rings are no-ops. Called from poll() so plugin-GUI
    // edits, automation, and preset loads reflect on the rings without
    // waiting for the user to actually move a knob.
    void pollKnobRings_();

    // Detect BC-bypass state transitions and fire the matching cosmetic
    // frames: the FF 5C single-shot needle-pose (entering vs. exiting
    // bypass) plus the BC mechanical-VU backlight binary cell
    // (bank=0x02 cell=0x01 byte5=0x01, FF when enabled / 00 when bypassed).
    // Decoded in cap43 + cap45 (2026-04-28). Cheap when nothing changes;
    // dedups against lastBcBypassed_ which stays at -1 until first poll.
    void pollBcBypassState_();
    int8_t lastBcBypassed_ = -1;  // -1=unknown, 0=enabled, 1=bypassed

    // Sample BC + CS gain-reduction from the plug-in via REAPER's
    // PreSonus-VST3-standard host hook (TrackFX_GetNamedConfigParm with
    // parmname="GainReduction_dB", documented for "ReaComp + other
    // supported compressors"). REAPER subscribes to the plug-in's GR
    // readback host-side and surfaces it as a string-valued config parm.
    // Called once per poll() tick; cheap (one API call per FX present).
    // Result is pushed into pushGainReduction(), which drives both the
    // BC mechanical needle (via the 50 Hz FF 5B stream) and the CS Comp
    // GR LED strip.
    void pollGainReduction_();

    // Settle window after focus or anchor change — during this brief
    // interval the GR poll skips its push so the BC mechanical needle
    // doesn't visibly twitch toward a stale/transient reading from the
    // outgoing track. setFocusedTrack and the BC-encoder anchor switch
    // both stamp this. ~250 ms covers REAPER's plug-in-state settle on
    // selection change without holding the meter visibly stale.
    std::chrono::steady_clock::time_point grSettleUntil_;

    // Per-knob LED-ring cell state cache. Each entry packs the last-
    // sent (selection_state | brightness_state << 8) so dedup catches
    // brightness changes too, not just selection. pushKnobRing_ skips
    // cells whose packed target matches the cache; setFocusedTrack /
    // invalidateCache clears so the next refresh re-writes everything.
    std::unordered_map<uint8_t, std::vector<uint16_t>> ringCellCache_;

    // Text-level dedup for zone 0x05 (the unified "currently edited
    // value" readout). poll() recomputes the focused param's readout
    // text every tick; if it matches this cache, the send is skipped.
    // Catches all four causes of value change with one mechanism:
    //   - UC1 knob turn (handled inline by pushFocusedParamReadout_)
    //   - UF8 V-Pot rotation on the focused track (caught by poll-tick recompute)
    //   - Page <-/-> focus shift (text changes -> cache miss -> push)
    //   - Plugin-GUI mouse edit (same as UF8 V-Pot path — value-poll catches it)
    // Empty initial value matches a literal empty readout, but real
    // readouts are always 22+ bytes so the first push always fires.
    std::string lastZone05Text_;
    std::string lastZone03Text_;
    // Was zuletzt im Model-Feld stand (das Feld ueber dem Spurnamen, in dem
    // sonst "CS 2" steht). poll() vergleicht den Eingangsnamen damit, weil ein
    // Eingangswechsel sonst kein refresh() ausloest (UC1Surface.cpp, REC + RME).
    std::string lastCentralLabel_;
    // Traegt das Model-Feld gerade einen Eingangsnamen? Damit weiss poll(),
    // dass es beim Verlassen von REC einmal zurueckmalen muss.
    bool        recLabelWasInput_ = false;
    // Haelt REC + RME gerade die CS-Readout-Zeile? Der Wechsel auf false ist
    // der Moment, in dem die Zelle geraeumt werden muss (UC1Surface.cpp).
    bool        recReadoutOwned_ = false;
    // Cached track-name-triple frames (Small = FF 66 25 02 channel
    // carousel, Large = FF 66 2B 04 BC carousel). refresh() populates
    // them; pushFocusedParamReadout_ replays them as part of the SSL
    // 360° readout burst so both carousels survive the precursor's
    // display-context reset.
    std::vector<uint8_t> lastSmallTripleFrame_;
    std::vector<uint8_t> lastLargeTripleFrame_;
    // Cache the last palette index pushed to the focused-track colour-bar
    // zone. pushFocusedParamReadout_ keeps this in sync with the touched
    // plug-in's track colour so the bar follows the active edit (CS or
    // BC), not just the UC1-selected track.
    int  lastFocusedPalette_ = -1;
    // Which plug-in the CS and BC sections were last painted for: track, map and
    // FX index. A plug-in swapped in REAPER itself (Replace, drag, delete +
    // insert) changes the map under the SAME track, which nothing else here
    // notices; poll() compares these every tick (Frank 2026-09-11).
    const void* paintedCsTrack_ = nullptr;
    const void* paintedCsMap_   = nullptr;
    int         paintedCsFx_    = -2;      // -2 = nothing painted yet
    const void* paintedBcTrack_ = nullptr;
    const void* paintedBcMap_   = nullptr;
    int         paintedBcFx_    = -2;
    // Per-zone "last value-change" timestamp. SSL 360° fires a zone-
    // invalidate burst (precursor + LARGE triple + FF 66 01 <zone>) ~3s
    // after the user stops turning a CS/BC knob to release the LCD's
    // domain-active layout slot. We mirror that: poll() checks these
    // and emits the invalidate burst when the timeout elapses.
    std::chrono::steady_clock::time_point lastZone03Edit_{};
    std::chrono::steady_clock::time_point lastZone05Edit_{};
};

} // namespace uc1
