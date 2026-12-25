#pragma once
//
// UserPluginCatalog — runtime catalogue of user-learned plugin maps.
//
// Built-in PluginMaps (CS 2 / 4K B/E/G / BC 2 / SSL 360 Link variants) live
// in PluginMap.cpp's compile-time `kMaps[]` registry. UserPluginMaps live
// here, persisted to <REAPER_RESOURCE>/rea_sixty/user_plugins.json. The
// two registries combine in a two-stage lookup: built-ins first, user maps
// second (see lookupPluginMapByName in PluginMap.cpp).
//
// A map is keyed by `match`, a case-sensitive substring of the FX name, and
// carries one binding block per surface:
//   slots[]            UC1 controls, addressed by SSL 360 Link linkIdx, each
//                      with up to three held-modifier overlays (see FxLayer)
//   uf8.banks / .strips  2 fader-banks x 8 V-Pot-banks x 8 strips, plus the
//                      per-strip Fader / Solo / Cut / Sel bindings
//   uf1.vpots / .softKeys  SPARSE, by flat position (page*4 + idx), and
//                      deliberately layer-free
// The UF1 block is optional: with none, the UF1 fills itself sequentially from
// the UC1 `slots` (uf1LearnedStreamSlots_ in main.cpp), which is why a UC1
// mapping already works on the UF1 without extra effort.
//
// Beyond the bindings a map also carries metering calibration, a curated UC1
// EXT FUNCS list, per-parameter user display names, and a snapshot of the
// plug-in's VST3 param list so the editor stays usable with no live instance.
//
// Editor is Settings -> FX Learn (SettingsScreen::drawFxLearn) plus the Learn
// HUD companion; suggestions come from AutoLearnEngine; single maps travel
// between users as .rea60map through the mapping exchange (see MapShare below).
//

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "FocusedParam.h"   // Domain
#include "PluginMap.h"      // PluginMap (returned from resolved view)

namespace uf8 {

// Parameter polarity. Forward-declared near the top of the namespace so
// UserLinkSlot (below) can carry a member of this type — the full
// description still lives next to the UF8 V-Pot bank structs further
// down, where the original V-Pot semantic comments live.
enum class VPotPolarity : uint8_t {
    Unipolar = 0,
    Bipolar  = 1,
};

// One entry in a per-button push-cycle. `norm` is the target value in
// normalised param space [0..1]. `enabled` lets an option stay in the list
// (and keep its position / stay visible in the editor) while being skipped
// by the push-cycle — that's how "untick to exclude" works without losing
// the option. See UserLinkSlot::pushSteps.
struct PushStep {
    int   vst3Param = -1;
    float norm      = 0.0f;
    bool  enabled   = true;
};

// Advance through a PushStep list by `delta` logical steps (signed), skipping
// !enabled / unbound entries. CLAMPS at the ends — unlike the UC1 button
// push-cycle (which wraps), a rotary should stop at the last option rather
// than jump back to the first. `curIdx < 0` means "nothing matched the live
// state": start at the first enabled step when turning up, the last when
// turning down. Returns the resulting index, or -1 if no step is live.
inline int stepCycleAdvance(const std::vector<PushStep>& steps,
                            int curIdx, int delta) {
    const int n = static_cast<int>(steps.size());
    auto live = [&](int i) {
        return i >= 0 && i < n && steps[i].vst3Param >= 0 && steps[i].enabled;
    };
    int firstE = -1, lastE = -1;
    for (int i = 0; i < n; ++i) if (live(i)) { if (firstE < 0) firstE = i; lastE = i; }
    if (firstE < 0) return -1;
    if (curIdx < 0) return delta >= 0 ? firstE : lastE;
    if (delta == 0) return live(curIdx) ? curIdx : firstE;
    const int dir = delta > 0 ? 1 : -1;
    int idx = live(curIdx) ? curIdx : (dir > 0 ? firstE : lastE);
    for (int remaining = delta > 0 ? delta : -delta; remaining > 0; --remaining) {
        int probe = idx + dir;
        while (probe >= 0 && probe < n && !live(probe)) probe += dir;
        if (probe < 0 || probe >= n) break;   // clamp at the end
        idx = probe;
    }
    return idx;
}

// FX-Learn modifier layers. The Normal layer is the base, always-active
// mapping; Option / Control / Control+Option are held-modifier overrides chosen
// at runtime by reasixty_fxLearnActiveLayer(). Shift stays reserved for Fine
// mode and is NOT a layer. Index values matter: UserLinkSlot::modLayers stores
// Option at [0], Control at [1], ControlOption at [2] (i.e. FxLayer value minus
// 1). ControlOption = both modifiers held together (was previously treated as
// the neutral Normal state). Frank 2026-06-17.
enum FxLayer { Normal = 0, Option = 1, Control = 2, ControlOption = 3 };
constexpr int kNumFxLayers = 4;

// One layer's worth of a control→param mapping. The Normal layer of every
// UserLinkSlot IS a SlotLayer (via inheritance below); the Option/Control
// modifier layers are extra SlotLayer instances. Splitting these mutable
// fields out lets the same physical control carry an independent param +
// invert + knob-travel + push-cycle per held modifier.
struct SlotLayer {
    // VST3 parameter index on this user plugin. -1 = unmapped on this layer
    // (a modifier layer left at -1 with no pushSteps falls back to Normal at
    // runtime). The base/Normal layer uses -1 for a macro-only slot.
    int  vst3Param = -1;
    bool inverted = false;
    // Per-slot display override — shown on scribble strips instead of the
    // default name (VST3 param name or canonical SSL slot name). Empty
    // string means "use default".
    std::string customLabel;

    // Knob-travel customisation (additive; defaults are byte-identical
    // to the pre-feature behaviour). All values are in normalised param
    // space [0..1]. `sensitivity` scales the raw encoder delta before
    // clamp/curve so coarse-stepped params (compressor ratios, stepped
    // sidechain freqs) can be slowed down per-slot. `curvePoints` carries
    // intermediate (x,y) breakpoints for a piecewise-linear knob-travel
    // curve; endpoints are implicit at (0,rangeMin) and (1,rangeMax).
    // Empty curvePoints => pure linear with range.
    float rangeMin    = 0.0f;
    float rangeMax    = 1.0f;
    float sensitivity = 1.0f;
    std::vector<std::pair<float, float>> curvePoints;
    // Polarity — same semantic as UserUf8BankSlot::polarity (uses the
    // same VPotPolarity enum, declared just above the UF8 V-Pot bank
    // structs below). UC1 hardware has no native bipolar ring mode
    // (see pushKnobRing_ in UC1Surface), so this currently only drives
    // the curve-editor Log/Exp preset shape (mirror around 0.5 when
    // Bipolar). Useful symmetry with the UF8 V-Pot right-click menu so
    // the same param doesn't carry different polarity defaults across
    // surfaces.
    VPotPolarity polarity = VPotPolarity::Unipolar;
    // Push-reset target in normalised param space [0..1]. UC1 has no
    // push, so this is dormant on UC1; persisted for the editor UI's
    // parity with UF8 V-Pots and as a slot-level hint for future UF8-
    // mirroring paths that fall back to the slot when no dedicated UF8
    // V-Pot binding exists. Default 0.5 mirrors the UF8 V-Pot default.
    double defaultNorm = 0.5;

    // Per-button push-cycle step list (additive; empty => legacy
    // behaviour). For UC1 channel-strip discrete buttons (EQ Type, HF/LF
    // Bell, Fast Attack, Peak, Expand, Gate Attack) bound to a stepped
    // param, an EMPTY list means "auto-cycle through ALL of the bound
    // param's discrete options" (the shipped behaviour). A NON-EMPTY list
    // overrides that: each press advances to the next entry and writes
    // `vst3Param := norm`. This serves two cases uniformly:
    //   1. a curated SUBSET of one param's options (all entries share the
    //      same vst3Param), and
    //   2. a multi-param MACRO (entries reference different params) — used
    //      when a third-party plugin splits an SSL-style concept across
    //      several toggle params.
    // A macro slot may carry vst3Param == -1 (no primary binding) and rely
    // solely on pushSteps. Only the advanced-to step's param is written;
    // sibling params are left as-is.
    std::vector<PushStep> pushSteps;
};

struct UserLinkSlot : SlotLayer {
    int  linkIdx;     // SSL 360 Link virtual-strip slot. 0..46 + 100..119.
    // Modifier overlays: [0]=Option, [1]=Control. The base SlotLayer above
    // is the Normal layer. A modifier layer is "mapped" when it carries a
    // bound param or a push-cycle (see fxLayerMapped); an unmapped modifier
    // layer makes runtime fall back to the Normal layer for that control.
    SlotLayer modLayers[kNumFxLayers - 1];
};

// Reference to the SlotLayer backing FX-Learn layer L: 0=Normal returns the
// slot itself (the base), 1=Option -> modLayers[0], 2=Control -> modLayers[1],
// 3=ControlOption -> modLayers[2].
inline SlotLayer& fxLayerOf(UserLinkSlot& s, int L) {
    return (L <= FxLayer::Normal) ? static_cast<SlotLayer&>(s)
                                  : s.modLayers[L - 1];
}
inline const SlotLayer& fxLayerOf(const UserLinkSlot& s, int L) {
    return (L <= FxLayer::Normal) ? static_cast<const SlotLayer&>(s)
                                  : s.modLayers[L - 1];
}
// True when a layer carries a real mapping (a bound param or a push-cycle).
inline bool fxLayerMapped(const SlotLayer& sl) {
    return sl.vst3Param >= 0 || !sl.pushSteps.empty();
}
// The SlotLayer that actually drives a control under FX-Learn layer L: the
// requested layer if it carries a mapping, otherwise the Normal/base layer.
// This is the single source of the "modifier overlay falls back to Normal
// for controls you didn't remap" rule — used by both synthesis and dispatch.
inline const SlotLayer& fxEffectiveLayer(const UserLinkSlot& s, int L) {
    const SlotLayer& lay = fxLayerOf(s, L);
    return fxLayerMapped(lay) ? lay : fxLayerOf(s, FxLayer::Normal);
}
// True when a layer differs from a freshly-constructed default — i.e. it is
// worth serialising. Used to keep JSON diffs minimal.
inline bool fxLayerNonDefault(const SlotLayer& sl) {
    return fxLayerMapped(sl) || sl.inverted || !sl.customLabel.empty()
        || sl.rangeMin != 0.0f || sl.rangeMax != 1.0f
        || sl.sensitivity != 1.0f || !sl.curvePoints.empty()
        || sl.polarity != VPotPolarity::Unipolar || sl.defaultNorm != 0.5;
}
// True when slot s has ANY modifier-layer override populated — used to keep
// JSON diffs minimal (only emit modLayers when present).
inline bool hasAnyModLayer(const UserLinkSlot& s) {
    for (const auto& ml : s.modLayers)
        if (fxLayerNonDefault(ml)) return true;
    return false;
}

// Knob-travel evaluators. `applyCurve(sl, t)` maps the encoder's
// virtual position t∈[0..1] to a normalised FX param value v∈[0..1],
// honouring rangeMin/rangeMax and any user-defined curve breakpoints.
// `inverseCurve(sl, v)` is the inverse — given the current FX param
// value, recover t so deltas can be applied in encoder-space and then
// re-mapped. Both are O(curvePoints.size()) — typical use is ≤10
// points so cost is negligible.
//
// Defaults (rangeMin=0, rangeMax=1, sensitivity=1, no curve) make
// applyCurve(t)=t and inverseCurve(v)=v — byte-identical to the
// pre-feature linear path.
//
// `sensitivity` is applied OUTSIDE these helpers — at the encoder-
// delta site, before clamp. Keeping it out of the curve math makes
// the inverse exact.
//
// Primitive-argument variants exist so non-UserLinkSlot bindings (e.g.
// UF8 user-map per-strip fader / V-Pot records) can apply the same
// math without forcing every binding type to inherit a common base.
float applyCurve(float t, float rangeMin, float rangeMax,
                 const std::vector<std::pair<float, float>>& curvePoints);
float inverseCurve(float v, float rangeMin, float rangeMax,
                   const std::vector<std::pair<float, float>>& curvePoints);
// Take SlotLayer (the base of UserLinkSlot) so both the Normal layer and the
// Option/Control modifier layers evaluate with the same math.
inline float applyCurve(const SlotLayer& sl, float t) {
    return applyCurve(t, sl.rangeMin, sl.rangeMax, sl.curvePoints);
}
inline float inverseCurve(const SlotLayer& sl, float v) {
    return inverseCurve(v, sl.rangeMin, sl.rangeMax, sl.curvePoints);
}

// Stepped-parameter helpers. REAPER reports per-step size in normalised
// [0..1] space via TrackFX_GetParameterStepSizes — we treat that as the
// authoritative grid. The encoder handlers use these to:
//   - tickStepped: convert raw detents into logical step ticks, honouring
//     the user's sensitivity (interpreted as detent speed). Default sens=1
//     emits one step per 2 detents (matches the existing UC1 baseline
//     in handleKnob_'s stepped branch).
//   - snapToStep: round any normalised value to the nearest step grid
//     point, used for Min/Max clamps and push-reset targets on stepped
//     params so they always land exactly on a valid step.
//   - numStepsFor: derive the discrete value count from pStep for editor
//     display ("Stepped parameter — N values").
struct SteppedTickResult {
    int   logicalSteps;   // signed; 0 = sub-threshold, caller skips write
    float newAccum;       // residual to persist on caller's accumulator
};
SteppedTickResult tickStepped(float accum, int rawDetents, float sensitivity);
float snapToStep(float v, float pStep);
int   numStepsFor(float pStep);

// JSFX sliders mis-report pStep=1.0 (full range) for what are really
// continuous params, so the encoder handlers drive them as continuous.
// The firmware applies its own velocity acceleration (≈1 detent on a slow
// turn … up to ~14 on a fast flick); passing that through linearly makes a
// fast flick overshoot ~20 % of range while slow turns crawl. This maps a
// signed raw-detent count to a SIGNED normalised step magnitude with a
// floor-lifted sub-linear curve: a slow detent gets a usable base step
// (~1/33 of range, vs the old sluggish 1/64) and fast flicks are capped
// near ~1/16 so no single event overshoots. Identical on UC1 + UF8 so both
// surfaces feel the same; the per-surface global speed + fine factor scale
// the result downstream. Returns 0 for a zero detent count.
double jsfxContinuousStep(int rawDetents);

// Grid-fine mode for long continuous JSFX sliders. The analog
// jsfxContinuousStep floor (~1/33 of range, quartered in Fine) is still
// dozens-to-hundreds of native increments on a slider like <20,20000,1> —
// too coarse to set cleanly. This instead steps by whole native slider
// increments: `normStep` is the slider's own quantum (rawStep/range, from
// jsfxStepClassify). A slow detent moves exactly ONE increment (the finest
// the plug-in supports); a fast flick accelerates to a few increments so a
// hard spin still covers ground without leaving Fine. Returns a SIGNED
// normalised delta, already quantised to whole increments. 0 for a zero
// detent count or a non-positive normStep (gridless slider).
double jsfxGridFineStep(int rawDetents, double normStep);

// JSFX sliders are often coarsely quantised, so a small fine-mode nudge
// (~0.008 normalised) rounds straight back to the stored value and the
// param never moves. This accumulates the intended move against a caller-
// owned per-control virtual position `wantN`: `curN` is the live value,
// `intendedNext` what this event computed. Returns the un-rounded target
// to write — REAPER rounds it for storage but the residual persists in
// `wantN`, so sub-quantum moves add up until they cross the grid. Re-syncs
// `wantN` to `curN` when they diverge past a few quanta (external edit, or
// first use) so the encoder never fights a stale virtual position.
double jsfxAccumulate(double& wantN, double curN, double intendedNext);

struct UserMetering {
    // Set vst3Param ≥ 0 to enable; -1 means "not learned" (fall back to
    // REAPER's GainReduction_dB named-config-parm).
    int    grVst3Param = -1;
    // Pre-abs additive shift for plug-ins whose meter reads negative-going
    // dB or sits at a non-zero floor at rest. Applied before |abs|.
    double grOffsetDb  = 0.0;
    // Per-breakpoint correction tables — applied AFTER |abs|, piecewise
    // linear between sample points. Index aligns with the bp constants
    // declared in GrCalibration.h. Default 0.0 ⇒ identity. The two
    // tables are independent because the BC VU motor (continuous needle
    // at 0/4/8/12/16/20 dB ticks) and the DYN GR LED strip (quantised at
    // 3/6/10/14/20 dB SSL-plugin segment boundaries) have different
    // native scales.
    double grBcVuCalDb[6] = {0.0, 0.0, 0.0, 0.0, 0.0, 0.0};
    double grLedsCalDb[5] = {0.0, 0.0, 0.0, 0.0, 0.0};
    // WHERE each correction sits on the incoming scale (v18). Empty (< 0) means
    // "at the tick itself", which is what the tables did on their own and what
    // every older file loads as, so behaviour is unchanged without a capture.
    //
    // ⛔ THE TICK IS WHAT THE PLUG-IN SHOWS. THE STÜTZSTELLE IS WHAT IT REPORTS.
    // Those are not the same number, and treating them as one is why a plug-in
    // whose needle and host reading disagree could not be calibrated by typing:
    // the column headed "4 dB" corrected the reading at 4, while the user was
    // watching a needle at 4 that reported 2.2 (bx_townhouse, Frank
    // 2026-09-09). Capturing fills this in with the value actually read, and
    // then the pair says the whole truth: "when it reports 2.2, show 4".
    double grBcVuRawDb[6] = {-1.0, -1.0, -1.0, -1.0, -1.0, -1.0};
    double grLedsRawDb[5] = {-1.0, -1.0, -1.0, -1.0, -1.0};
};

// Resolve one calibration table into the pair applyGrCalibration wants: the
// breakpoints on the INCOMING scale, and the correction at each.
//
// ⇨ ONE CAPTURED POINT DESCRIBES THE WHOLE SCALE, and that is the point of
// capturing. A plug-in that reports 2.2 where it shows 4 is reporting a
// fraction, not an offset, so the same fraction is the best available guess at
// 8, 12 and 20 (Frank 2026-09-09: "wenn ich doch bei 4dB schon 6 daneben liege
// dann sollen die gegen höhere GR werte schon stehen"). Uncaptured ticks are
// therefore DERIVED from the captured ones rather than left at themselves, and
// capturing further up replaces the guess with a measurement, which is what
// makes the higher end fine-tuning rather than a second full pass.
//
// The map runs "reported -> shown". Known pairs are the origin (0,0), which
// every compressor agrees on, plus each captured (reading, tick). An
// uncaptured tick is placed by interpolating between the neighbouring known
// pairs, and above the highest by extending the last segment's slope.
//
// LEGACY: with nothing captured at all, the table is what it always was —
// offsets typed at the ticks — and this returns exactly that, so every map
// written before v18 behaves identically.
//
// Strictly increasing breakpoints are a PRECONDITION of applyGrCalibration and
// captured readings are measurements, so anything that would not increase is
// nudged past its predecessor rather than trusted.
inline void grResolveCalibration(const double* ticks, const double* raw,
                                 const double* offIn, int n,
                                 double* bpOut, double* offOut)
{
    bool anyMeasured = false;
    if (raw) for (int i = 0; i < n; ++i) if (raw[i] >= 0.0) { anyMeasured = true; break; }

    if (!anyMeasured) {
        for (int i = 0; i < n; ++i) {
            bpOut[i]  = ticks[i];
            offOut[i] = offIn ? offIn[i] : 0.0;
        }
        return;
    }

    // Known pairs, ascending in tick. The origin anchors the low end so a
    // single capture already defines a slope.
    double kTick[17], kRaw[17];
    int kn = 0;
    kTick[kn] = 0.0; kRaw[kn] = 0.0; ++kn;
    for (int i = 0; i < n && kn < 16; ++i) {
        if (raw[i] < 0.0)      continue;
        if (ticks[i] <= 0.0)   { kRaw[0] = raw[i]; continue; }   // captured at 0
        kTick[kn] = ticks[i]; kRaw[kn] = raw[i]; ++kn;
    }

    auto readingFor = [&](double tick) {
        if (kn == 1) return tick;                 // only the origin: identity
        if (tick <= kTick[0]) return kRaw[0];
        for (int j = 0; j < kn - 1; ++j) {
            if (tick <= kTick[j + 1]) {
                const double span = kTick[j + 1] - kTick[j];
                const double t = (span > 0.0) ? (tick - kTick[j]) / span : 0.0;
                return kRaw[j] + t * (kRaw[j + 1] - kRaw[j]);
            }
        }
        // Above the highest capture: extend the last segment.
        const double span = kTick[kn - 1] - kTick[kn - 2];
        const double slope = (span > 0.0)
            ? (kRaw[kn - 1] - kRaw[kn - 2]) / span : 1.0;
        return kRaw[kn - 1] + (tick - kTick[kn - 1]) * slope;
    };

    double prev = -1e9;
    for (int i = 0; i < n; ++i) {
        double bp = (raw[i] >= 0.0) ? raw[i] : readingFor(ticks[i]);
        if (bp < 0.0)     bp = 0.0;
        if (bp <= prev)   bp = prev + 1e-6;
        bpOut[i]  = bp;
        offOut[i] = ticks[i] - bp;    // land on the tick when that comes in
        prev = bp;
    }
}

// Breakpoints only, for callers that already hold the offsets.
inline void grEffectiveBreakpoints(const double* ticks, const double* raw,
                                   int n, double* out)
{
    double off[17];
    grResolveCalibration(ticks, raw, nullptr, n, out, off);
}

// V-Pot push behaviour for a UF8 bank slot. User chooses since user plug-in
// params don't carry SSL-style step-size hints we trust.
enum class VPotMode : uint8_t {
    Value     = 0,   // continuous; rotate scrubs, push resets to defaultNorm
    Toggle    = 1,   // binary; rotate ignored, push flips 0↔1
    StepCycle = 2,   // discrete; rotate steps through vpotSteps (signed,
                     // clamps at ends), push advances one step. Reuses the
                     // PushStep model from the UC1 button push-cycle so a
                     // rotary can cycle a curated subset / custom order of a
                     // plug-in BUTTON's options, or a multi-param macro.
};

// VPotPolarity is declared near the top of the namespace (forward-
// referenced by UserLinkSlot). Semantic: Unipolar = LED ring sweeps
// L→R, Log/Exp bend toward one end; Bipolar = LED ring renders
// centre-out, Log/Exp mirror around 0.5. The hardware encoder itself
// is polarity-agnostic — polarity only changes the LED ring direction
// (UF8 V-Pots; UC1 ring is L→R only) and the curve presets produced
// by the editor.

// Per-binding knob-travel customisation. Same semantic as UserLinkSlot's
// rangeMin/rangeMax/sensitivity/curvePoints fields (see applyCurve /
// inverseCurve), but lives directly on UF8 strip / V-Pot bindings so
// each (faderBank, vpotBank, strip) entry can carry its own curve.
// Defaults make the math byte-identical to the previous linear path.
struct KnobTravel {
    float rangeMin    = 0.0f;
    float rangeMax    = 1.0f;
    float sensitivity = 1.0f;
    std::vector<std::pair<float, float>> curvePoints;
    // Cheap "is this customised?" probe — drives tick / colour overlays
    // in the editor without poking each field.
    bool isCustom() const {
        return rangeMin != 0.0f
            || rangeMax != 1.0f
            || sensitivity != 1.0f
            || !curvePoints.empty();
    }
};

// One slot in one of eight UF8 banks. vst3Param=-1 => empty slot
// (top-soft-key blank, V-Pot no-op).
struct UserUf8BankSlot {
    int          vst3Param   = -1;
    std::string  label;                       // top-soft-key label
    VPotMode     vpotMode    = VPotMode::Value;
    bool         inverted    = false;
    double       defaultNorm = 0.5;           // V-Pot push reset (Value mode)
    // LCD colour bar override (Frank 2026-05-13: "Farbe für Farbbalken
    // auf UF8 Display"). 0xRRGGBB picked from the SSL DAW-Colour
    // palette; 0 = "no override" (falls back to bank-track colour).
    // Per (bank, strip) — each strip's bar can carry its own colour
    // within a given bank. Was named `colour` and shared by V-Pot ring
    // + TopSoftKey LED + strip bar; the V-Pot/Soft-Key sharing was
    // removed when Frank split those into independent registers.
    uint32_t     stripColour = 0;
    KnobTravel   travel{};                    // per V-Pot range/curve
    VPotPolarity polarity = VPotPolarity::Unipolar;
    // Rotary step-cycle (VPotMode::StepCycle). Same PushStep model as the
    // UC1 button push-cycle (UserLinkSlot::pushSteps): an ordered list of
    // {vst3Param, norm, enabled} the V-Pot scrubs through. Empty unless the
    // slot is in StepCycle mode. A macro entry references a different param;
    // disabled entries stay in the list (editor "untick to exclude") but are
    // skipped at runtime.
    std::vector<PushStep> vpotSteps;
};

// TopSoftKey LED appearance — bank-scoped (Frank 2026-05-13:
// TopSoftKey N in Plugin Mode is bank-N's selector). One entry per
// bank. Single colour + a fixed-label string for the bank. Active
// state (bank == g_softKeyBank) always renders Bright, inactive
// always Dim — no separate per-state colour or brightness; Frank
// 2026-05-13: "nicht separat für inactive/active... nur eine farbe.
// active immer bright, inactive immer dimm".
struct UserUf8TopSoftKeyLed {
    uint32_t     colour = 0xFFFFFFu;   // white
    std::string  label;                // shown on TopSoftKey LCD;
                                        // bank-scoped so bank switches
                                        // don't rewrite the row.
};

// Bank count constants. Two orthogonal bank dimensions:
//   * V-Pot bank (8) — selected by Top-Soft-Keys 1..8 in UF8 Plugin
//     Mode. Switches which Layer of V-Pot params (Pan / EQ / Comp …)
//     the 8 physical V-Pots drive. State: g_softKeyBank.
//   * Fader bank (2) — selected by Bank ←/→ buttons in UF8 Plugin
//     Mode. Switches WHICH 8 of up-to-16 logical strips the 8
//     physical strips represent. Lets the user map plug-ins with 16
//     channels (e.g. SSL Sigma remote) onto a single UF8. State:
//     g_uf8FaderBank (Frank 2026-05-17).
constexpr int kUserUf8VpotBankCount  = 8;
constexpr int kUserUf8FaderBankCount = 2;
// Back-compat alias for callers that still refer to the old name. New
// code should use kUserUf8VpotBankCount.
constexpr int kUserUf8BankCount      = kUserUf8VpotBankCount;

// V-Pot params: 2 fader-banks × 8 V-Pot-banks × 8 strips. The Top-
// Soft-Key chooses the V-Pot layer (vpotBank), Bank ←/→ chooses which
// 8 of the 16 logical strips are surfaced. Older configs (v6 with
// banks[8][8]) migrate into faderBank=0; v5's flat strips[8] migrates
// into all (faderBank, vpotBank) pairs.
struct UserUf8BankSet {
    UserUf8BankSlot banks[kUserUf8FaderBankCount]
                         [kUserUf8VpotBankCount]
                         [8] = {};
};

// Per-fader-bank, per-strip bindings (Fader / Solo / Cut / Sel). Frank
// 2026-05-17: fader/solo/cut/sel do NOT vary with the Top-Soft-Key
// V-Pot layer — Top-Soft-Key only changes what the V-Pots drive, not
// which physical fader you're touching. They DO vary with the
// fader-bank so 16-channel plug-ins (e.g. SSL Sigma remote) can map
// each channel's fader independently. (v6 had strips[topSoftKey][slot]
// — that per-top-soft-key dimension is dropped, migration takes
// strips[0][slot] only.)
struct UserUf8StripBinding {
    int          faderVst3Param = -1;         // -1 = fall through to track vol
    bool         faderInverted  = false;
    // Fader knob travel was tried 2026-05-26 and reverted same day:
    // absolute-position + motor-feedback creates round-trip races
    // (fader jumps during user motion, snaps on release). V-Pot keeps
    // the feature — see UserUf8BankSlot::travel. If someone wants to
    // revisit, the fix needs touch-snapshot echo, not curve math.
    std::string  faderLabel;                  // scribble-strip override for
                                              // the fader's bound param (1..7
                                              // chars). Empty = use the
                                              // plug-in's own param name.
    int  soloVst3Param  = -1;                 // -1 = track solo
    int  cutVst3Param   = -1;                 // -1 = track mute
    int  selVst3Param   = -1;                 // -1 = track select
    // Per-LED colour overrides (0xRRGGBB; 0 = class default — yellow Solo,
    // red Cut, white Sel / track colour).
    uint32_t soloColour = 0;
    uint32_t cutColour  = 0;
    uint32_t selColour  = 0;
    // Per-LED "Reverse" toggle. When true, the LED on/off state is XORed
    // before rendering so a plug-in whose Cut param reads 1 = inactive
    // (and 0 = active) still produces the conventional bright-when-active
    // behaviour. No effect for buttons falling through to track-state
    // (Vst3Param == -1).
    bool soloInvert = false;
    bool cutInvert  = false;
    bool selInvert  = false;
};

// FX-Learn modifier layers (Option/Control) were removed from UF8 — they remain
// a UC1-only feature (Option on UF8 collided with fader Alt-drag, and the
// overlay coverage was partial). These identity shims keep the V-Pot/strip
// dispatch + render call sites unchanged; the layer argument is ignored and the
// Normal/base binding is always returned. Frank 2026-06-15.
inline const UserUf8BankSlot& fxEffectiveVpot(const UserUf8BankSlot& base, int) {
    return base;
}
inline const UserUf8StripBinding& fxEffectiveStrip(const UserUf8StripBinding& base, int) {
    return base;
}

// Bank Left / Bank Right buttons are reserved for fader-bank switching
// inside UF8 Plugin Mode (Frank 2026-05-17 reversal of the 2026-05-16
// "buttons frei auf plugin params belegbar" — that VST3-param override
// is dropped). Outside UF8 Plugin Mode the buttons remain bindable
// through the regular Bindings system (default = ±8-strip scroll).

struct UserUf8Map {
    UserUf8BankSet       banks;
    // 2 fader-banks × 8 strips. v6 had strips[8 topSoftKey][8 slots]
    // — that dimension is dropped (see UserUf8StripBinding comment).
    // Older v5 catalogs serialised a flat strips[8]; migration copies
    // that single row into faderBank=0.
    UserUf8StripBinding  strips[kUserUf8FaderBankCount][8] = {};
    // Per-bank TopSoftKey LED appearance (Plugin Mode). Index = V-Pot
    // bank 0..7; matches TopSoftKey position 1..8 on the hardware.
    // Not faderBank-scoped — the Top-Soft-Key row layout is the same
    // regardless of which 8-of-16 logical strips are surfaced.
    UserUf8TopSoftKeyLed topSoftKeyLeds[kUserUf8VpotBankCount] = {};
};

// ---- UF1 plugin-mode mapping (Frank 2026-08-08) ---------------------------
// Without one of these the UF1 shows a learned plug-in by SEQUENTIALLY filling
// the UC1 `slots` (buttons -> soft-keys, knobs -> V-Pots, sorted by linkIdx,
// 4 per page — uf1LearnedStreamSlots_ in main.cpp). That stays the fallback.
// An EXPLICIT map lets a UC1+UF1 owner put params on the UF1 that have no room
// on the UC1, or that today only live on a held modifier overlay.
//
// DELIBERATELY layer-free: no `modLayers`. The whole point is permanent,
// hold-nothing access — the fallback path keeps following the held layer
// (uf1LearnedEffParam_), an explicit map does not. UF8 layers were removed for
// related reasons 2026-06-15; don't reintroduce the pattern here.
//
// SPARSE: `pos` is the flat position (page*4 + idx) of the stream the slot
// lives in, so mapping only V-Pot position 7 costs one entry, and a map with
// no UF1 layer costs nothing. Inherits SlotLayer, so every existing tuning
// mutator (range/curve/sensitivity/polarity/label/invert/pushSteps) applies.
// v14 — the fixed non-parameter actions a UF1 soft-key can carry. The p188
// built-in pages hardcode some of these (PLUG-IN on soft-key 4 of page 1, HQ
// MODE / A/B on page 2); this lets the user put them on any soft-key, or take
// them off. None = the slot behaves exactly as it did before: plug-in param /
// push-cycle, or the built-in table's own action for that position.
// NOT a general action binding by design (Frank 2026-08-09 chose the small
// version): these five are the ones the UF1's plug-in mode actually needs.
enum class Uf1SkSpecial : uint8_t {
    None = 0, HQ = 1, AB = 2, StripMode = 3, StripModeGui = 4,
};
struct UserUf1Slot : SlotLayer {
    int pos = -1;                 // flat stream position: page*4 + idx
    // Soft-keys only — a V-Pot has no use for these. Stored as the raw enum
    // value so the JSON stays a plain int.
    uint8_t special = 0;          // Uf1SkSpecial; 0 = plug-in param as before
    // Per-soft-key LED colour, 0xRRGGBB. 0 = no override → the HW-verified
    // state-only bytes (what every key did before). Soft-keys only: a UF1
    // V-Pot has no LED of its own, it is drawn on the screen (v12, Frank
    // 2026-08-09 "Soft-Key LEDs sollen pro Soft-Key einstellbar sein").
    uint32_t ledRgb = 0;
    // One LED colour per STEP of a stepped parameter, 0xRRGGBB, index = step
    // (0 = the lowest value). Empty = ledRgb and brightness as before; a 0 entry
    // = that step falls back the same way. At most kUf1MaxStepColours (Frank
    // 2026-12-14, forum list #13). Soft-keys only, like ledRgb.
    std::vector<uint32_t> stepRgb;
};
constexpr int kUf1MaxStepColours = 8;
// Scope decided with Frank 2026-08-08: V-Pots + soft-keys ONLY. The
// above-fader V-Pot and the fader stay out — the fader collides with Sticky
// Pot and the motor/inverse-curve echo (the same reason UF8 faders are
// excluded from FX-Learn/HUD tuning).
struct UserUf1Map {
    std::vector<UserUf1Slot> vpots;      // 4 per page
    std::vector<UserUf1Slot> softKeys;   // 4 per page
};
constexpr int kUserUf1PerPage = 4;
// ⛔ HARD CEILING on how far the UF1 layer may reach. Without one, "Fill: Replace"
// on a plug-in with a big parameter list places a slot for EVERY unused parameter,
// and a FabFilter easily has hundreds. That propagates: uf1MapPageCount grows with
// the highest position, and the FX-Learn page selector draws one button per page
// on a single SameLine row, so the editor ends up drawing hundreds of widgets in
// one endless line. Frank lost REAPER twice on 2026-08-14 with Pro-C, once on the
// fill itself and once on the UF1's page-left key, both times to a C++ exception
// escaping into the host's run loop.
//
// 16 pages = 64 V-Pot slots + 64 soft-key slots. That is double what the built-in
// SSL strips use (kUf1CsPageCount = 8) and far past what anyone pages through by
// hand on a four-knob surface; the point of the layer is a usable mapping, not a
// complete parameter dump.
constexpr int kUserUf1MaxPages = 16;
constexpr int kUserUf1MaxPos   = kUserUf1MaxPages * kUserUf1PerPage - 1;
// True when the UF1 layer carries anything at all — the "is there an explicit
// map?" test used by runtime, the v10->v11 migration and the save filter.
inline bool uf1MapHasContent(const UserUf1Map& u)
{
    // A soft-key carrying only a special action (v14) is content too — without
    // this it would be dropped by the save filter and never survive a restart.
    for (const auto& s : u.vpots)    if (s.vst3Param >= 0 || !s.pushSteps.empty()) return true;
    for (const auto& s : u.softKeys) if (s.vst3Param >= 0 || !s.pushSteps.empty()
                                       || s.special) return true;
    return false;
}
// The slot at flat position `pos` of a stream, or nullptr when unmapped.
inline const UserUf1Slot* uf1SlotAt(const std::vector<UserUf1Slot>& v, int pos)
{
    if (pos < 0) return nullptr;
    for (const auto& s : v) if (s.pos == pos) return &s;
    return nullptr;
}
// Pages needed to show every mapped UF1 position (both streams share the page
// cursor, exactly like the sequential fallback). At least 1, never more than
// kUserUf1MaxPages.
//
// The ceiling lives HERE rather than at the call sites because every consumer
// derives from this one number — the FX-Learn page selector, the HUD tab and the
// hardware's own page count. A map saved by a build without the fill cap can still
// carry positions far past the ceiling, so clamping at the source is what makes
// those old maps survive being opened instead of taking REAPER down.
inline int uf1MapPageCount(const UserUf1Map& u)
{
    int hi = -1;
    for (const auto& s : u.vpots)    if (s.vst3Param >= 0 && s.pos > hi) hi = s.pos;
    for (const auto& s : u.softKeys) if (s.vst3Param >= 0 && s.pos > hi) hi = s.pos;
    if (hi < 0) return 1;
    const int pages = (hi / kUserUf1PerPage) + 1;
    return pages > kUserUf1MaxPages ? kUserUf1MaxPages : pages;
}

// ---- The PLUG-IN soft-key on a LEARNED channel strip (Frank 2026-09-09) -----
// SSL's own p188 pages weld PLUG-IN to page 1, soft-key 4 (kUf1CsSoftKeys in
// main.cpp), and a learned plug-in skips that table entirely — it packs the
// user's own button params onto the four keys. So a user-learned CS had no way
// to reach SSL Strip Mode from the strip view at all, while every factory strip
// has it one press away.
//
// Same position on a learned strip, so the muscle memory carries over. The
// packed param stream moves ONE place along rather than losing a slot: nothing
// the user mapped disappears, it just sits one key further on.
//
// ⇨ ONE DEFINITION, FOUR READERS. uf1LearnedStreamSlots_ reserves the position,
// the UF1 press and paint paths in main.cpp answer "is this key the PLUG-IN
// key?" from it, and seedUf1FromSlots below places the same key as a real slot
// so switching the explicit UF1 layer on changes nothing visible.
constexpr int kUf1LearnedStripKeyPos = 3;     // flat pos = page 0, soft-key 4

// Does this learned map get the key at all? Only when the plug-in could BE the
// strip: CS domain (a Bus Compressor has no strip fader to take over) and a
// FaderLevel slot actually mapped — which is exactly what SSL Strip Mode needs
// to do anything (csPluginHasFader_ / csFaderForTrack in main.cpp resolve a
// user CS through this same linkIdx 1). Without the slot the key would toggle a
// mode that changes nothing, which is worse than no key. Defined just below
// UserPluginMap, which it needs whole.

// Snapshot of one VST3 parameter on the learned plug-in. Captured when an
// instance is present so the editor can offer the param list (V-Pot picker,
// GR-meter picker, listening fallback) even on sessions where the plug-in
// hasn't been instantiated. `name` is the live name at snapshot time;
// `defaultNorm` lives in [0..1]; `wasEnum` is a hint from
// TrackFX_GetParameterStepSizes (any non-zero step ⇒ likely a toggle/enum).
struct UserParamInfo {
    int          vst3Param   = -1;
    std::string  name;
    double       defaultNorm = 0.5;
    bool         wasEnum     = false;
};

// One user-chosen display name for a PARAMETER, read by every surface (v13).
// Kept separate from UserParamInfo because that one is a SNAPSHOT of the
// plug-in (re-taken on rescan and therefore not a safe home for user data).
struct UserParamLabel {
    int          vst3Param = -1;
    std::string  label;
};

// Plugin "mode" is encoded by (domain, uf8Mode) per the new domain
// structure (2026-05-12):
//   domain=ChannelStrip, uf8Mode=false → CS only
//   domain=ChannelStrip, uf8Mode=true  → CS + UF8
//   domain=BusComp,      uf8Mode=false → BC only
//   domain=BusComp,      uf8Mode=true  → BC + UF8
//   domain=None,         uf8Mode=true  → UF8 only
//   domain=None,         uf8Mode=false → invalid (filtered at load/save)
// One user-curated EXT FUNCS slot (UC1 BACK-button drill-down menu, CS mode
// only). The hidden menu's contents are normally the fixed SSL list
// (kExtFuncs in UC1Surface.cpp); for a non-SSL user-mapped CS plug-in the
// user can instead fill these 10 slots (2×5 grid under the CS mockup) with
// any of the plug-in's params. `name` doubles as the LCD header (full) and
// the 3-slot carousel label (truncated to 14). `vst3Param == -1` = empty
// slot (skipped in the carousel). Decoupled from `slots` on purpose — an
// EXT FUNCS param need not be on any physical control.
struct ExtFuncEntry {
    std::string name;
    int         vst3Param = -1;
};
constexpr int kUserExtFuncsCount = 10;

struct UserPluginMap {
    // The map's NAME: what the editor lists and keys its edits by (upsert,
    // removeByMatch, g_editingMatch). ⛔ Not used to find the plug-in any more.
    std::string                match;
    // ⛔ THE plug-in this map drives: its key (pluginKeyFrom, PluginMap.h),
    // exact match, never a substring (Frank 2026-12-09). Empty until known:
    // a map from an older catalog, a typed-in map, or an old exchange file.
    // Additive key "plugin_key".
    std::string                pluginKey;
    // The old name rule, kept only to hand an older map to its plug-in once:
    // the first instance that fits it (see adoptForInstance) and has no map of
    // its own gives the map its key. Loaded maps without a key get `match`
    // here. Empty on maps learned with a key. "legacy_match".
    std::string                legacyMatch;
    Domain                     domain = Domain::None;
    bool                       uf8Mode = false;
    // UF8 Plug-in Mode takes names and colours from the plug-in where the user
    // set none of their own (PluginStripInfo.h). Per map, off by default (Frank
    // 2026-12-25). Additive key "usePluginNames", written only when on.
    bool                       usePluginNames = false;
    std::string                displayShort;   // 4-char zone label
    bool                       isDefault = false;
    std::vector<UserLinkSlot>  slots;
    UserMetering               metering;
    UserUf8Map                 uf8;            // optional UF8 strip-mode bindings
    // Optional EXPLICIT UF1 plugin-mode mapping. Empty = the UF1 keeps
    // sequentially filling from `slots` (the shipped behaviour), so a map
    // without this block behaves byte-identically. Frank 2026-08-08.
    UserUf1Map                 uf1;
    bool                       uf1Mode = false;
    // v15 — draw OUR EQ graph on the UF1 for this plug-in. The built-in SSL
    // strips get it automatically because uf1PaintEqGraph_ finds their params by
    // SSL's own names ("HF Gain", "HMF Freq", …); a learned CS names them
    // differently, so the curve stayed blank. With this on, the EQ params are
    // resolved through the map's UC1 link slots instead — the same canonical
    // names the UC1 has engraved (Frank 2026-08-09).
    // v16 — TRI-STATE. 0 = follow the global switch (Settings → FX Learn →
    // "EQ graph on learned Channel Strips"), 1 = always on for this plug-in,
    // 2 = never. New maps start at 0 so one global switch covers the normal case
    // and a map only carries a value when the user overrode it (Frank
    // 2026-08-10). A v15 file's `"uf1EqGraph": true` loads as 1: it WAS an
    // explicit choice back when there was no global, so it stays one.
    enum class Uf1EqGraph : int { Follow = 0, On = 1, Off = 2 };
    Uf1EqGraph                 uf1EqGraph = Uf1EqGraph::Follow;
    // ONE user name per PARAMETER, shared by UC1, UF8 and UF1 (v13). The old
    // per-slot customLabel still wins where it is set (a deliberate per-control
    // override), but a name typed into any surface's "Display name" field lands
    // here, so it shows up on all three instead of drifting apart — the three
    // surfaces used to keep three independent names for the same parameter
    // (SlotLayer::customLabel, UserUf8BankSlot::label, UserUf1Slot::customLabel).
    // Sparse and additive: absent = no user name, and a map without one
    // serialises exactly as it did in v12. Frank 2026-08-09.
    std::vector<UserParamLabel> paramLabels;
    std::vector<UserParamInfo> paramSnapshot;  // last-seen VST3 param list
    int64_t                    snapshotTakenAt = 0;  // unix-sec; 0 = never
    // Per-domain slot caches (Frank 2026-05-15). When the user toggles
    // primary mode CS ↔ BC the slot list gets swapped onto the matching
    // cache rather than wiped, so flipping back and forth preserves
    // both sets. Empty until the user has built bindings in that
    // domain at least once.
    std::vector<UserLinkSlot>  csSlotCache;
    std::vector<UserLinkSlot>  bcSlotCache;
    // User-curated UC1 EXT FUNCS list (v8). CS-mode only; empty = the hidden
    // menu shows nothing for this plug-in (SSL built-ins keep their fixed
    // list, handled entirely in UC1Surface — they never reach this struct).
    std::array<ExtFuncEntry, kUserExtFuncsCount> extFuncs{};
    // UC1 POL button behaviour. Default true = the Polarity button toggles
    // REAPER's per-track phase (B_PHASE), as it always has. When false the
    // button instead drives whatever param is FX-Learned onto the Polarity
    // slot (linkIdx 5), like any other CS button. Additive — old files
    // default to true. Frank 2026-06-02.
    bool useReaperTrackPolarity = true;
    // Full plug-in factory name — REAPER's `original_name` — captured live
    // when the FX-Learn view follows the focused FX. `match` is a user-editable
    // substring and carries no manufacturer; this string does ("Name (Vendor)"
    // for VST/CLAP, "Vendor: Name" for AU), which is what lets the mapping
    // exchange resolve the vendor and the plug-in identity server-side.
    // Additive — empty until captured; the exchange falls back to `match`.
    // Frank 2026-07-19.
    std::string originalName;
    // Count of the plug-in's FUNCTIONAL parameters at snapshot time: total
    // params minus REAPER's MIDI-learn junk (2080 on some UADx plug-ins),
    // minus the :wet/:bypass/:delta wrapper params, minus anything the plug-in
    // marks non-automatable. This is the denominator for the exchange's
    // "parameter coverage" (how much of the plug-in the map controls), which
    // the pruned paramSnapshot can't provide. -1 = not captured. Frank 2026-07-20.
    int functionalParamCount = -1;
};

// Does this learned map get the UF1's PLUG-IN soft-key? See
// kUf1LearnedStripKeyPos above for what the key is and who asks.
inline bool uf1MapWantsStripKey(const UserPluginMap& m)
{
    if (m.domain != Domain::ChannelStrip) return false;
    for (const auto& s : m.slots)
        if (s.linkIdx == 1 /*FaderLevel*/ && s.vst3Param >= 0) return true;
    return false;
}

struct UserPluginCatalog {
    int                         formatVersion = 1;
    std::vector<UserPluginMap>  maps;
};

namespace user_plugins {

// Current on-disk schema version. Bump when introducing breaking changes.
// v2 (2026-05-08): added optional `uf8` block on UserPluginMap (UF8 strip-mode
// bindings). v1 readers seeing a v2 file with no `uf8` block load identically.
// v3 (2026-05-09): added `colour` on bank slots and per-strip Solo/Cut/Sel.
// Missing fields parse as 0 (= class default), so v3 files load fine in v2
// readers (they just ignore the colours), and v2 files load in v3 readers.
// v4 (2026-05-12): added `uf8Mode` (decoupled UF8 layer from CS/BC domain;
// enables UF8-only maps) and `paramSnapshot` (persisted param-name list so
// the editor stays usable without a live FX instance). v3 readers seeing a
// v4 file silently drop the new fields; v3 files load in v4 readers with
// uf8Mode derived from "is the uf8 block non-empty".
// v5 (2026-05-15): added `grBcVuCalDb[6]` and `grLedsCalDb[5]` on
// UserMetering — per-breakpoint correction tables for the BC VU motor
// (ticks 0/4/8/12/16/20 dB) and the DYN GR LEDs / UF8 GR row (segment
// boundaries 3/6/10/14/20 dB). v4 readers seeing v5 files drop the
// arrays (no calibration); v4 files load in v5 with arrays = all zeros
// (identity, no behaviour change).
// v6 (2026-05-16): strips[8] became strips[8][8] (per-bank × per-strip).
// On disk the new field is `stripsByBank` (2D array, 8 banks × 8 strips).
// v5 readers seeing v6 files drop the new field (revert to track default
// for fader/solo/cut/sel); v5 files load in v6 readers by replicating
// the single `strips` row into all 8 banks (behaviour preserved).
// v7 (2026-05-28): added top-level `skipped_matches` array (Quick-Learn
// skip list). ⚠ GONE since 2026-09-03: the Quick-Learn sweep it belonged to was
// removed, so the array is no longer written or read. An older file still
// carrying it loads fine (the reader only looks for keys it knows) and the
// field is dropped on the next save. No version bump: the schema only lost a
// key that nothing consumed.
// v8 (2026-06-01): added `extFuncs` on UserPluginMap (user-curated UC1
// EXT FUNCS list, CS mode). v7 readers seeing a v8 file ignore the field;
// v8 readers seeing a v7 file load with an empty list (no behaviour change).
// v9  (2026-06-15): added per-control FX-Learn modifier layers (`modLayers`).
// v10 (2026-06-17): added the Control+Option layer (`modLayers.ctrlOption`).
//     v9 files load byte-identical — an absent key is an empty overlay.
// v11 (2026-08-08): added the explicit UF1 plugin-mode map (`uf1{vpots,
//     softKeys}` + `uf1Mode`). Absent block = no UF1 layer = the sequential
//     fallback, which is what every older file gets.
// v12 (2026-08-09): added per-soft-key UF1 LED colour (uf1 slot `ledRgb`).
// v13 (2026-08-09): added `paramLabels` — ONE user display name per
//     parameter, read by all three surfaces. Emitted only when non-empty.
// v14 (2026-08-09): added the UF1 soft-key `special` (fixed non-parameter
//     action: HQ / A/B / Strip Mode / Strip Mode+GUI). Emitted only when set.
// v15 (2026-08-09): added `uf1EqGraph` — draw our EQ graph on the UF1 for a
//     LEARNED channel strip, params resolved via the UC1 link slots.
// v16 (2026-08-10): `uf1EqGraph` became a TRI-STATE (0 follow the global
//     setting / 1 always on / 2 never). A v15 `true` loads as 1: back when
//     there was no global switch it WAS an explicit choice, so it stays one.
//
// v17 (2026-09-09): the UF1's PLUG-IN soft-key on a LEARNED Channel Strip takes
//     soft-key 4 of page 1 (kUf1LearnedStripKeyPos), the same place every
//     factory strip has it. A map with NO explicit UF1 layer gets it at
//     runtime, from the packed stream. A map WITH one gets it written in, and
//     that is what this bump is for: the shift of every soft-key at or past
//     that position is a one-time edit of stored data, so it must happen
//     exactly once. The first entry above that is not purely additive.
//
// The rule every entry above follows: additive and emitted-only-when-set, so
// an older reader ignores the key and an older file loads byte-identical.
// (v17 breaks the second half of that on purpose, see above.)
// v18 (2026-09-09): the GR calibration tables gained `bcVuRawDb` / `ledsRawDb`,
//     the reading each correction was captured at. Absent = at the tick, which
//     is exactly what v17 did, so an older file loads byte-identical. Additive
//     again; v17 remains the only entry that edits.
constexpr int kCurrentFormatVersion = 18;

// Result of a save attempt. `IoError` covers fopen/fwrite/rename failures.
// ⛔ There is no "refused" any more (Frank 2026-12-09): a save used to be
// turned down whenever ANY map's name overlapped a built-in's, which one stale
// entry turned into "nothing ever saves again" (forum #643). Maps are told apart
// by plug-in key now, so there is nothing for a save to refuse.
enum class SaveResult {
    Ok,
    IoError,
};

// Initialise from <REAPER_RESOURCE>/rea_sixty/user_plugins.json. Missing
// file is not an error (catalog stays empty). Parse errors leave the
// catalog empty and emit a single line to /tmp/rea_sixty.log.
void load();

// Atomic write: serialise to <path>.tmp, fsync optional, rename onto
// <path>. Pre-write backup to <path>.bak if the destination exists.
SaveResult save();

// ---- Deferred save -------------------------------------------------------
// ⇨ THE CATALOG IS ONE FILE, AND IT IS BIG. save() serialises every map and
// writes the lot atomically; on a mapped session that is three quarters of a
// megabyte. The editor calls it on every change — every step you tick, every
// frame of a slider drag — so the write, not the work, was what the user felt
// (Frank 2026-09-04). saveSoon() records that a write is owed; saveFlush()
// performs it once the edits have stopped for `quietMs`, from the timer.
// ⚠ THE TRADE, SAID OUT LOUD: a crash between the last edit and the flush
// loses that edit. That is why the quiet window is short, why every flush path
// (timer, unload) forces one, and why nothing else was made lazy.
void       saveSoon();
bool       savePending();
// force = write now if anything is owed. Otherwise write only after quietMs of
// quiet. Returns Ok when there was nothing to do.
SaveResult saveFlush(bool force, int quietMs = 350);

// ---- Undo / Redo for FX Learn (Frank 2026-12-23) ---------------------------
// ⇨ A STEP IS WHAT ONE WRITE CHANGED. save() compares the catalog it writes
// with the one it wrote last and keeps the older one as an undo step when they
// differ. The editor writes once its edits have been quiet for 350 ms
// (saveFlush), so a slider drag, a Copy from Normal or an Unbind all is one step,
// not one per frame. Import is a step too; load() starts a fresh history.
// undo()/redo() first fold in an edit still waiting for its write, then put the
// catalog back, write it and bump generation() like an import, so every cache
// keyed on it reads again. Each returns false when there is nothing to do.
// ⚠ A change the extension makes by itself (a map adopting a plug-in's ID, the
// UF1 layer seeding) rides along with the next step and is undone with it; it
// happens again by itself the next time it applies.
bool undo();
bool redo();
bool canUndo();
bool canRedo();

// Export the current in-memory catalog to an arbitrary path (file
// dialog target). Same on-disk format as user_plugins.json. Returns
// true on success; on failure fills `*errOut` (if non-null) with a
// short message. Skipped catalogs go out as `{}` so re-import yields
// an empty list.
bool exportToFile(const std::string& path, std::string* errOut);

// Import a user_plugins.json from an arbitrary path. Parses first,
// then atomically REPLACES the in-memory catalog AND the on-disk
// copy at configPath_(). Returns false if parse fails or write
// fails — the old state stays intact in that case. `*errOut` (if
// non-null) carries a short reason.
bool importFromFile(const std::string& path, std::string* errOut);

// ----- Single-map sharing (.rea60map) --------------------------------------
// One map plus the metadata the mapping exchange needs, so a file exported
// today is still a valid upload later. Deliberately NOT a setup bundle: a
// .rea60config embeds bindings.json, which can carry REAPER action IDs and
// keyboard macros, so importing one runs whatever the author put in it. A
// plugin map is pure data — param indices, labels, curves, colours — which is
// what makes it safe to pass between strangers. See docs/mapping-exchange-plan.md.
struct MapShare {
    UserPluginMap map;
    std::string   vendor;       // not derivable from `match`; user-entered
    std::string   author;       // free text until the exchange has accounts
    std::string   description;  // optional, a line or two
    std::string   licence;      // SPDX id; "CC0-1.0" for exchange uploads
    int64_t       createdAt = 0;  // unix seconds, 0 = unknown
};

// Surface scope a map applies to, derived from (domain, uf8Mode):
// "uc1", "uf8", "uc1+uf8". Empty string for the invalid combination
// (domain=None, uf8Mode=false), which the catalog filters at load/save.
const char* surfaceScope(const UserPluginMap& m);

// Write ONE map as a .rea60map envelope. `paramSnapshot` is pruned to the
// params the map actually binds — an unpruned snapshot runs to thousands of
// entries on plug-ins like the UADx range, which is dead weight in a file
// meant to be passed around. `isDefault` is forced off: a shared map must not
// claim the recipient's Default slot.
bool exportMapToFile(const std::string& path, const MapShare& share,
                     std::string* errOut);

// Build the .rea60map envelope into `out` without writing a file — used by the
// in-app "Publish to exchange" upload, which POSTs the bytes. Same pruning and
// isDefault handling as exportMapToFile (which now delegates here).
bool serializeMapShare(const MapShare& share, std::string& out,
                       std::string* errOut);

// Read a .rea60map WITHOUT applying it — the caller decides what to do when
// the match already exists (upsert overwrites wholesale) or collides with a
// built-in (which would make save() refuse the WHOLE catalog). Returns false
// with a short reason in `*errOut` on any malformed input.
bool importMapFromFile(const std::string& path, MapShare& out,
                       std::string* errOut);

// Same as importMapFromFile but parses bytes already in memory — used by the
// in-app Exchange download, which has the .rea60map from the API, not a file.
bool importMapFromString(const std::string& contents, MapShare& out,
                         std::string* errOut);

// Absolute path where user_plugins.json is persisted.
std::string configPath();

// Read-only access to the in-memory catalog. Pointers are stable until
// the next mutating call.
const UserPluginCatalog& get();

// Mutators — replace the whole list, or add/remove/update one map. They
// stage changes in memory; call save() to persist. The collision check
// runs in save(), not here, so the editor UI can stage a partial state.
void setAll(UserPluginCatalog c);
void upsert(UserPluginMap m);              // matches by `match` field
bool removeByMatch(std::string_view match);

// Record the live plug-in factory name (`original_name`) onto an existing
// map, keyed by `match`. Called when the FX-Learn view follows a focused
// live FX that resolves to an owned map — that is the one moment the full
// name (which carries the vendor) is available; `match` alone never is.
// Persists (save()) ONLY when the value actually changes, so the
// focus-follow hot path costs nothing after the first capture. No-op when
// the match is not in the catalog or `originalName` is empty. Returns true
// when it changed and was saved.
bool captureOriginalName(std::string_view match, std::string_view originalName);

// Sibling for the v3 functional-param count (parameter coverage). Same persist-
// on-change contract; no-op when the match is absent or `count` < 0. Called from
// the Share-time FX scan so a re-Share records the count for maps learned before
// v3 or never re-snapshotted this session.
bool captureFunctionalParamCount(std::string_view match, int count);

// Seed an EMPTY UF1 map from the UC1 slots so enabling the layer changes nothing
// visible (the sequential fallback's layout becomes editable). No-op when the
// UF1 map already carries something.
void seedUf1FromSlots(UserPluginMap& m);
// Enable + seed the UF1 layer for `match`. True when the catalog changed.
// ⛔ ONE ORDER FOR THE LEARNED UF1 LAYOUT, because two of them drift.
//
// Flat UF1 position (page*4 + idx) that a CS linkIdx occupies on a FACTORY
// strip, or -1 when the factory pages never show it. Read straight off
// kUf1CsVPots in main.cpp — the table SSL's UF1 manual p188 is transcribed
// into — so a learned Channel Strip lands page for page where every factory
// strip has the same control.
//
// Why it exists: the learned stream used to be sorted by linkIdx, and SSL
// numbers the EQ from the top down (HF 8-10 … LF 19-21) while the panel reads
// from the bottom up. On the UC1 that never shows, because each slot goes to
// its ENGRAVED knob and the engraving is the order. On the UF1 there is no
// engraving: the number BECOMES the order, and the EQ came out upside down
// (Frank 2026-09-18: "geht doch bei Factory CS immer von LF nach HF!").
//
// Both the surface (uf1LearnedStreamSlots_) and the seeder (seedUf1FromSlots)
// ask THIS — the seeder exists so switching the explicit UF1 layer on does not
// move anything, which it could not promise if it packed in a different order.
// Bus Comp has its own two-page factory layout and its own linkIdx namespace,
// so it gets its own table and its own position count (Frank 2026-09-18:
// "bus comp auch wie factory").
int  uf1FactoryVpotFlatPos(int linkIdx, bool busComp);
int  uf1FactoryVpotPositionCount(bool busComp);   // 32 for CS (8 pages), 8 for BC (2)
// ⛔ AND THE SOFT-KEYS THE SAME WAY (Frank 22.09.: "wieso ist die Verteilung auf
// dem UF1 nicht GANZ GENAU so wie bei SSL Factory CS? ... nur die V-Pots
// angeglichen?"). On 18.09. only the V-Pots moved to their factory places; the
// soft-keys stayed packed by linkIdx. The CS2 p188 soft-key pages, as linkIdx:
// the linkIdx on flat position `flat`, or -1 where the factory key is empty or is
// not a parameter (SOLO SAFE, S/C MODE, HQ, A/B, and PLUG-IN on position 3, which
// uf1MapWantsStripKey places). A factory key that repeats (EQ TYPE and EQ on the
// four EQ pages, DYNAMICS on both dynamics pages) repeats here too. Bus Comp has
// no table (count 0): its only button is IN, which its factory pages never show.
int  uf1FactorySoftKeyLinkAt(int flat, bool busComp);
int  uf1FactorySoftKeyPositionCount(bool busComp);   // 32 for CS, 0 for BC

bool enableUf1Layer(std::string_view match);

// Lookup by plug-in key (PluginMap.h, pluginKeyFrom): the map whose
// pluginKey EQUALS `key`. Returns a synthesised PluginMap view (lifetime:
// until the next mutation); its `slots` point into the catalog. nullptr when no
// learned map has that key.
const PluginMap* lookupByKey(std::string_view key);

// Same rule, returning the owned UserPluginMap so callers can read the uf8.*
// fields directly. Lifetime: until next mutation.
const UserPluginMap* lookupOwnedByKey(std::string_view key);

// Hand an older map to a plug-in instance that has no map of its own yet (see
// UserPluginMap::legacyMatch). `key` = the instance's plug-in key, `name` = its
// factory name (fxIdentityName). One map goes to one plug-in, never copied;
// evidence order: captured factory name equal > map name equal to the plug-in's
// name > (allowPartial) map name part of it. Does nothing for a built-in key or
// a key that already has a map. Returns true when the catalog changed (saved).
bool adoptForInstance(std::string_view key, std::string_view name,
                      bool allowPartial = true);
// True while any map still waits for its key — lets the caller skip the walk.
bool hasMapsWithoutKey();
// `base`, or "base (2)", "base (3)", ... — the first name no map carries yet.
// Two plug-ins can share a name (VST3 and CLAP of one product); the name is
// the editor's key, so a new map must not land on another's.
std::string uniqueMatch(const std::string& base);

// Lookup a single UserLinkSlot by (key, linkIdx). Uses lookupOwnedByKey,
// then searches the resolved map's
// `slots` for one with `linkIdx == idx`. Returns nullptr when no map
// matches or no slot in the map has the requested linkIdx — at which
// point callers fall back to the default linear encoder path. Used at
// the V-Pot delta site to fetch knob-travel customisation (range,
// sensitivity, curve points) for user-learned FX params.
const UserLinkSlot* lookupOwnedSlotByKey(std::string_view key, int linkIdx);

// v13 — ONE user name per parameter, read by UC1, UF8 and UF1 alike.
// paramLabelForKey returns "" when the plug-in has no map or the param no name.
// setParamLabel writes into a map the caller then upserts + saves; an empty
// label clears the entry. Returns true when something actually changed.
std::string paramLabelForKey(std::string_view key, int vst3Param);
bool        setParamLabel(UserPluginMap& m, int vst3Param, std::string_view label);


// Monotonic counter incremented on every mutating call (setAll, upsert,
// removeByMatch). Downstream caches (e.g. UC1's synthesized PluginBindings
// for user maps) compare against a stored snapshot to detect changes
// without having to walk the catalog content for diffs.
int generation();

} // namespace user_plugins
} // namespace uf8
