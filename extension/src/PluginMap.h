#pragma once
//
// PluginMap — cross-references SSL plugins to their UF8-addressable
// parameters.
//
// In SSL 360°'s Plug-in Mixer mode, each UF8 strip is bound to one
// REAPER track's SSL plugin. The V-Pot and the scribble strip show ONE
// of that plugin's parameters at a time. Global Page ←/→ buttons shift
// all strips simultaneously to the next parameter in the plugin's
// slot list — strips with different plugins each advance in their own
// list.
//
// So per plugin we store a flat, ordered list of slots. strip[s] renders
// slots[pageIdx] from the plugin on track[s]. Slot metadata (id, legend,
// name) comes from SSL 360 Link's virtual-strip numbering, so the same
// page index yields comparable params across 4K B / 4K E / 4K G / CS2.
//
// Tables are compiled in. A JSON / .factory loader for third-party
// plugins is a Phase-2 concern.
//

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "FocusedParam.h"

namespace uf8 {

// linkIdx convention:
//   0..46  — SSL 360 Link's own VST3 param indices (authoritative virtual
//            strip). See docs/ssl-native-params/VST3__SSL_360_Link_(SSL).md.
//  100+    — extension-defined synthetic IDs for params NOT in SSL 360
//            Link (External S/C, routing toggles, preamp section, Width
//            Mode, Auto Make-up, etc.). Stable across plug-in tables so
//            cross-plugin focused-param chase keeps working. Reference
//            these by name from soft-key bank tables — never inline.
namespace ext {
    constexpr int ExternalSC      = 100;
    constexpr int FiltersToInput  = 101;
    constexpr int DynamicsPreEq   = 102;
    constexpr int FiltersToSC     = 103;
    constexpr int EqToSC          = 104;
    constexpr int FiltersIn       = 108;
    constexpr int WidthMode       = 109;
    constexpr int WidthFreq       = 110;
    constexpr int AutoMakeup      = 111;
    constexpr int AutoMakeupOff   = 112;
    // Hardware-style preamp params on the 4K-series plug-ins. CS2 has no
    // equivalents (modern strip is post-preamp). Variant coverage:
    //   Pre, MicDrive             — 4K B / 4K E / 4K G
    //   ImpedanceIn, Impedance    — 4K G only
    //
    // MicDrive resolves to the native "Mic" gain param (vst3 4 on 4K B/E,
    // vst3 10 on 4K G). The SSL hardware label "Mic/Drive" reflects that
    // the same gain knob serves both Mic preamp and Drive modes; the
    // mode select is exposed as the separate Pre toggle (and on UC1 will
    // surface as a sub-menu — see plugin-bound UC1 work).
    constexpr int Pre             = 113;
    constexpr int MicDrive        = 114;
    constexpr int ImpedanceIn     = 115;
    constexpr int Impedance       = 116;
    // Synthetic toggles that don't map to any VST3 parameter — handled
    // directly by main.cpp's render + V-Pot push paths. Soft-key press
    // sets focus to one of these like any normal slot; per-strip render
    // reads the state from REAPER (TrackPhase) or the SSL plug-in chunk
    // (PluginAB / PluginHQ), and V-Pot push toggles it on that strip's
    // track. No PluginMap entry for these — findSlotByLinkIdx returns
    // nullptr, callers special-case the linkIdx instead.
    constexpr int TrackPhase      = 117;  // REAPER B_PHASE
    constexpr int PluginAB        = 118;  // SSL StateASelected
    constexpr int PluginHQ        = 119;  // SSL HighQuality (PARAM_NON_AUTO)
    // Harrison 32Classic Channel Strip v2 — continuous / extra params SSL's
    // virtual strip has no slot for (cap134 + cap137, 2026-09-11). Same rule:
    // synthetic, stable, referenced by name.
    constexpr int CompAttack       = 120;
    constexpr int CompMakeup       = 121;
    constexpr int CompEmphasisFreq = 122;
    constexpr int CompEmphasisIn   = 123;
    constexpr int GateScFilterFreq = 124;
    constexpr int GateScFilterIn   = 125;
    constexpr int GateHysteresis   = 126;
    constexpr int GateExpRatio     = 127;
    constexpr int GateExpKnee      = 128;
    constexpr int GateScListen     = 129;
    constexpr int HqParam          = 130;  // a REAL HQ param (the 32C), unlike SSL's chunk-only PluginHQ
}

struct LinkSlot {
    int         linkIdx;      // SSL 360 Link virtual-strip slot (stable across plugins)
    const char* id;           // "InputTrim"
    const char* name;         // long label for Value Line ("Input Trim")
    const char* legend;       // short 3-4 char scribble legend ("IN")
    int         vst3Param;    // VST3 parameter index on *this* plugin
    bool        inverted;     // rotate CCW to increase when true

    // Reset target for V-Pot push. nullopt → default to 0.5 (matches the
    // pre-Stage-7 hardcoded behaviour). Populate per-slot to match each
    // SSL plug-in's "neutral" position — 0 dB for gains, lowest cutoff
    // for filters, etc. Tables left at nullopt for now; populate as we
    // confirm each slot's natural reset point against SSL 360°.
    std::optional<double> deflt = std::nullopt;
};

// ⛔ A PLUG-IN IS IDENTIFIED BY ITS OWN ID, NEVER BY ITS NAME (Frank 2026-12-09).
// Names were matched as substrings ("4K E", "Channel Strip 2"), so any plug-in
// with those words in its name was taken for an SSL strip, and a learned map
// that merely overlapped one could block saving the whole catalog (forum #643).
// The key is built from what REAPER reports per instance, read live
// 2026-12-09 on Frank's Mac Studio:
//   VST3  fx_ident "/path/SSL 4K E.vst3<362400625{56535453344B4573736C20346B206500"
//         -> "VST3:56535453344B4573736C20346B206500"  (the class id; path and
//            the number before it are machine-specific and dropped)
//   AU    au_ids "1635083896 1429422679 1430340728" (type, subtype, maker)
//         -> "AU:1635083896 1429422679 1430340728"
//   CLAP  fx_ident "com.FabFilter.preset-discovery.Pro-C.2" -> "CLAP:<ident>"
//   JS    fx_ident "DocShadrach/The_Analog_Molecule_Deluxe.jsfx" -> "JS:<ident>"
// Other types (VST2, LV2, ...) were NOT observed: their key is "<type>:" plus
// the ident after its last '<' when there is one (the VST3 shape), else the
// whole ident. A rename never changes the key (observed: the 32C renamed to
// "Dini Mueter" kept its ident).
std::string pluginKeyFrom(std::string_view fxType, std::string_view fxIdent,
                          std::string_view auIds);

// The key of the plug-in in `fx` on `track`. Empty string when REAPER reports
// nothing usable (FX gone, track null). Main-thread-only (REAPER FX API).
std::string fxPluginKey(void* track /*MediaTrack**/, int fx);

struct PluginMap {
    const char*               match;         // the plug-in's name, for display only, NEVER for matching
    const char*               displayShort;  // 4-char Channel Strip Type zone label ("CS 2", …)
    Domain                    domain;        // family classification — drives focused-param routing
    std::span<const LinkSlot> slots;         // ordered — focused.slotIdx indexes into this directly
    const char*               displayLong = nullptr;  // longer label (UPPERCASE abbreviated)
                                                      // for the UC1 LCD header, e.g. "BUS COMP 2",
                                                      // "CHANNEL STRIP 2". Falls back to `match`
                                                      // when null (suitable default for learned
                                                      // plug-ins where the user-configured match
                                                      // string is the descriptive name).
    // Built-ins only: the plug-in keys (pluginKeyFrom) this map serves, one per
    // format. Empty for the synthesised views of learned maps, which carry
    // their single key in UserPluginMap::pluginKey instead.
    std::span<const char* const> keys = {};
};

// Lookup the first matching plugin map on a track. Walks TrackFX_GetCount
// in order (first hit wins). Returns { nullptr, -1 } when no compatible
// plugin is present.
struct PluginMatch {
    const PluginMap* map;
    int              fxIndex;
};

// Identity-name lookup — returns the FX's *original* (factory) name via
// TrackFX_GetNamedConfigParm("original_name"). Survives "Rename FX" in
// the REAPER FX chain. Falls back to TrackFX_GetFXName when the named
// config isn't available (older REAPER) so the call is always defined.
// Returns true on success, false (and empty buf) when both APIs fail or
// `tr` is null. Use this everywhere FX *identity* matters; keep
// TrackFX_GetFXName for *display* (it honours user rename).
bool fxIdentityName(void* track /*MediaTrack**/, int fx, char* buf, int bufSize);

// True when the FX is an Acustica Audio (Acqua-engine) plug-in. The Acqua
// engine has a non-standard threading model and faults inside its own code
// (access violation) when the host polls its params / named-config-parms
// from the control-surface thread, or when we open its GUI via
// TrackFX_Show. Product names are arbitrary words (TIGERMIX, AQUARIUS,
// Coral, Lava, …) and the catalogue grows constantly, so we match the
// *vendor* tag instead: REAPER appends "(Acustica…)" to VST/VST3 display
// names. That tag is present in TrackFX_GetFXName but NOT in original_name,
// so we check both, case-insensitively. Callers use this to skip Acustica
// FX in the GR "Any FX" poll walk and in the auto-GUI window-chase.
bool fxIsAcustica(void* track /*MediaTrack**/, int fx);

// True when `fx` is an SSL 360°-family plug-in, i.e. one that streams its
// meters to SSL 360° Core (and therefore to our impersonator): one of the
// built-ins by key (incl. the Harrison 32C), or any plug-in whose factory name
// carries SSL's vendor tag " (SSL)".
bool fxIsSsl360(void* track /*MediaTrack**/, int fx);

// Position of `fx` among the track's SSL 360° plug-ins in FX-chain order
// (0-based), or -1 when `fx` is not one of them. This is the ordinal that
// indexes the impersonator's per-track instance list: the plug-ins connect to
// Core in chain order, so the Nth SSL plug-in on the track is the Nth stream.
// It is what ties the ACTIVE instance (the one Rea-Sixty rings in the MCP and
// shows on the surfaces) to its own meter stream, instead of taking whichever
// instance on the track answered last. Main-thread-only (REAPER FX API).
int sslCoreInstanceOrdinal(void* track /*MediaTrack**/, int fx);

// This FX's current settings, in the parameter's real units, for the ids the
// impersonator captures off the wire (sslcore::fingerprintIds). Hand the result
// to getChannelStripMeterForTrackStrip and it will pick THIS plug-in's meter
// stream — even against a second strip of the same model on the same track,
// which nothing else on the protocol can separate. Fills `ids`/`vals` in
// parallel; returns the count (<= maxOut), 0 when the FX has no usable map.
int sslStripFingerprint(void* track /*MediaTrack**/, int fx,
                        const char** ids, double* vals, int maxOut);

// The same, for an SSL Meter Pro (ids from sslcore::meterFingerprintIds). Hand
// the result to sslcore::meterPortForFx to find out which stream this Meter
// plug-in owns — the thing that says whether the V-Pots are editing the instance
// the display is drawing. 0 for a plain SSL Meter: its parameter indices have
// never been dumped, and a fingerprint read off the Pro's indices would be
// numbers from the wrong parameters. Main-thread-only (REAPER FX API).
int sslMeterFingerprint(void* track /*MediaTrack**/, int fx,
                        const char** ids, double* vals, int maxOut);

// True when the FX slot is a JSFX (REAPER "fx_type" == "JS"). JSFX
// numeric sliders mis-report their step size as 1.0 (= full range)
// via TrackFX_GetParameterStepSizes, so the knob/encoder handlers
// special-case their feel (continuous + softened acceleration) while
// leaving VST3 / AU stepped behaviour byte-identical.
bool fxIsJsfx(void* track /*MediaTrack**/, int fx);

// Classify a JSFX param's step size. REAPER reports JSFX step sizes in the
// slider's VALUE units, NOT the normalised [0..1] space the encoder math
// assumes — so a `<-12,12,0.1>` fader returns rawStep=0.1, which used as a
// normalised grid is a 2.4 dB quantum (11 stops over the 24 dB range). This
// reads the param's value range, normalises the step (÷ range) into
// `normStepOut`, and decides via `continuousOut` whether the param is
// effectively continuous (stop count > a small enum threshold → drive it
// through the analog jsfxContinuousStep path) or a genuine small enum (drive
// the discrete branch with `normStepOut`). Returns false and leaves the
// outputs untouched for non-JSFX FX — those report already-normalised steps,
// so callers keep REAPER's `rawStep` as-is.
bool jsfxStepClassify(void* track /*MediaTrack**/, int fx, int param,
                      double rawStep, double& normStepOut, bool& continuousOut);

// FX-GUID stringification — wraps TrackFX_GetFXGUID + guidToString.
// Stable identity for an FX slot across reorder. Empty string when
// the FX is gone or REAPER returns no GUID (e.g. record-FX bit set
// in the index). Use this to remember "which FX is the cursor on"
// across FX-chain rearrangement.
std::string fxGuidString(void* track /*MediaTrack**/, int fx);

// Walk the chain on `track` and return the first FX whose GUID string
// matches `guidStr`. Returns -1 when the GUID is no longer present
// (FX deleted or chunk-replaced). O(TrackFX_GetCount); fine for the
// per-touch / per-encoder-tick call rate.
int findFxIndexByGuid(void* track /*MediaTrack**/, const std::string& guidStr);

PluginMatch lookupPluginOnTrack(void* track /*MediaTrack**/);

// Domain-aware lookup. Walks the track's FX chain and returns the first
// plugin whose PluginMap.domain matches `domain`. A track can host both
// CS-family and BC plugins simultaneously (Channel Strip 2 + Bus
// Compressor 2), and the focused-param projection on UF8 needs to route
// to the correct one. `Domain::None` is treated as "no match" (returns
// {nullptr, -1}).
PluginMatch lookupPluginOnTrack(void* track, Domain domain);

// Lookup by plug-in key (pluginKeyFrom / fxPluginKey). Exact match, never a
// substring. Built-ins first, then the learned maps.
const PluginMap* lookupPluginMapByKey(std::string_view key);
// Built-ins only. Also the answer to "is this one of SSL's own strips?".
const PluginMap* lookupBuiltinByKey(std::string_view key);
// The map for the plug-in in `fx` on `track` (lookupPluginMapByKey of its key).
const PluginMap* lookupPluginMapForFx(void* track /*MediaTrack**/, int fx);
// The LEARNED map for that plug-in, nullptr when it has none.
struct UserPluginMap;
const UserPluginMap* userMapForFx(void* track /*MediaTrack**/, int fx);
// Name -> key for the places that keep a plug-in NAME (favourites, which REAPER
// inserts by name). Exact names only, never a substring: an instance seen with
// that factory name, a learned map carrying it, or a built-in by its listed or
// pre-key short name. Empty when unknown. notePluginInstance feeds the first.
std::string pluginKeyForName(std::string_view name);
void notePluginInstance(std::string_view name, std::string_view key);
// 2 = SSL Meter Pro, 1 = SSL Meter, 0 = neither. By key, never by a word in a name.
int sslMeterKind(void* track /*MediaTrack**/, int fx);

// Multi-instance picker hook. When the user has more than one
// CS-family or BC plug-in on a track, lookupPluginOnTrack(tr, domain)
// needs to know which copy is currently the "active" instance. This
// callback returns 0..N-1 for the active position within `domain` on
// `track`. If left null, lookupPluginOnTrack falls back to first-hit
// behaviour (legacy). The cyclical state lives in UC1PluginMap.cpp;
// main.cpp wires the callback at startup so lookupPluginOnTrack and
// every caller (UF8 V-Pot rendering, UC1 chase-back-to-UF8) stay in
// sync.
using InstanceIdxFn = int (*)(void* /*track*/, Domain /*domain*/);
void setInstanceIdxProvider(InstanceIdxFn fn);

// All compiled-in maps — for debugging / tests.
std::span<const PluginMap> allPluginMaps();

// Find the SSL 360 Link slot index (linkIdx) whose vst3Param matches.
// Used by cross-device focus sync: when UC1 (or the plugin GUI) writes
// a param, we map "this plugin's VST3 param N" back to the linkIdx so
// the focused-param state can be projected onto UF8 strips that may
// host *different* plugin variants with their own slot orderings.
//
// Returns -1 when no slot maps to that VST3 param. O(N) linear scan;
// slot lists are tiny (≤32) so a hash map would be overkill.
//
// IMPORTANT: returns the LinkSlot.linkIdx field — the SSL 360 Link
// virtual-strip slot number that's stable across plugin variants —
// NOT the array index into PluginMap.slots. Callers store this in
// FocusedParam.slotIdx and look up the slot via findSlotByLinkIdx
// against whichever plugin happens to be on the rendering track.
int slotIdxForVst3Param(const PluginMap& map, int vst3Param);

// Find a slot in `map` by its SSL 360 Link slot index (linkIdx).
// Returns nullptr when the plugin doesn't expose a slot with that
// linkIdx (e.g. CompPeak's linkIdx=25 has no entry on 4K E/G/B).
const LinkSlot* findSlotByLinkIdx(const PluginMap& map, int linkIdx);

} // namespace uf8
