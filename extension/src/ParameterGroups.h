#pragma once
//
// ParameterGroups — multi-track parameter-sync feature ("8 persistent
// groups + temp-group from selection"). Inspired by Selection Sets but
// dedicated to fanning out hardware-originated parameter writes onto
// every member of any active group.
//
// Membership: per-track 8-bit mask stored in REAPER's
// P_EXT:reasixty:pg_mask (survives save/load natively, no chunk patch).
// Bit N (0..7) set ⇔ track is a member of group N.
//
// Group meta (name + active flag) + the global "multi-select as temp
// group" toggle persist to <REAPER_RESOURCE>/rea_sixty/parameter_groups.json.
//
// PluginMap-recognised plug-ins broadcast variant-aware (SSL CS / BC
// built-in maps via linkIdx + user FX-Learn maps). Plug-ins that NO map
// recognises broadcast 1:1 by raw VST3 param index onto group members
// that host the IDENTICAL plug-in (exact plug-in key, fxPluginKey) — see
// broadcastRawParam. No map / no learning required for that case.
//

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "FocusedParam.h"           // uf8::Domain

// Must match reaper_plugin.h's `class MediaTrack;` forward declaration
// or MSVC name-mangles function pointers with this type differently
// from the SDK's, producing LNK2019 with `class MediaTrack *` vs
// `struct MediaTrack *` mismatches.
class MediaTrack;

namespace uf8 {

struct UserPluginMap;                // fwd from UserPluginCatalog.h

namespace param_groups {

constexpr int kSlotCount = 8;

struct SlotMeta {
    std::string name;
    bool        active = false;
};

struct State {
    std::array<SlotMeta, kSlotCount> slots{};
    bool                             multiSelectAsTempGroup = true;
};

State& state();

// Per-track bitmask accessors (read/write P_EXT). bit N = group N member.
uint8_t getMaskForTrack(MediaTrack* tr);
void    setMaskForTrack(MediaTrack* tr, uint8_t mask);

// Add every currently-selected track to group `slotIdx`. No-op when
// slotIdx is out of range.
void addSelectedToGroup(int slotIdx);

// Remove every currently-selected track from all groups.
void removeSelectedFromAllGroups();

// Wipe membership of group `slotIdx` across every track in the project.
void clearGroupMembership(int slotIdx);

// Toggle the `active` flag. The on/off state is PER-PROJECT (persisted via
// the projectconfig hook in main.cpp), so this only flips + marks the
// project dirty — a new/empty project always loads with every group off.
void toggleGroupActive(int slotIdx);
bool isGroupActive(int slotIdx);

// Per-project active-flag + name persistence, driven by the projectconfig
// extension. Names AND on/off are per-project now (only the multi-select
// toggle stays global); a new/empty project loads with every group off and
// unnamed. reset*() = BeginLoad defaults; *Bits/groupName serialise; apply*
// restore on load (no dirty); setGroupName edits + marks the project dirty.
void        resetActiveFlags();
std::string activeFlagsBits();
void        applyActiveFlags(const char* bits);
void        resetGroupNames();
std::string groupName(int slot);
void        setGroupName(int slot, const char* name);   // + marks dirty
void        applyGroupName(int slot, const char* name); // load: no dirty

// Multi-select fallback (Settings checkbox).
bool multiSelectAsTempGroup();
void setMultiSelectAsTempGroup(bool on);

// Returns the set of member tracks (excluding `leader`) that should
// mirror a write originated on `leader`, the UNION of (Frank 2026-12-10,
// variant "A"):
//   - every track that shares an ACTIVE persistent group with the leader.
//     ⛔ The leader's own membership counts: before, any track wrote into
//     every active group, so a 4K E on an ungrouped track 3 dragged
//     grouped tracks 1 and 2 along.
//   - if multiSelectAsTempGroup is on and the leader is part of a selection
//     of ≥2 tracks: the other selected tracks. Before, this temp group only
//     existed while NO persistent group was active.
// Leader excluded, no track twice.
std::vector<MediaTrack*> resolveBroadcastTargets(MediaTrack* leader);

// ⛔ ECHOES (Frank 2026-12-10). REAPER reports our own member / cement writes
// through CSURF_EXT_SETFXPARAM AFTER the broadcast has returned, so the
// inBroadcast() gate never sees them: each echo looked like a fresh edit and
// was broadcast back, A -> B -> A -> ... without end (1.16 million log lines
// on Windows). The echo of an older value then overwrote every controller
// move on the grouped tracks, and the 250 ms chase cooldown it kept renewing
// stopped selection from following the touched parameter. Every write a
// broadcast makes is noted here; the hook drops a report that matches one.
// Pure, unit-tested (tests/test_param_groups.cpp). Main thread only.
class EchoLedger {
public:
    static constexpr int64_t kTtlMs  = 1000;   // a report comes within a tick or two
    static constexpr double  kEps    = 1e-6;
    static constexpr size_t  kMaxLen = 1024;   // a runaway never grows memory

    void note(const void* tr, int fx, int param, double value, int64_t nowMs)
    {
        expire_(nowMs);
        if (e_.size() >= kMaxLen) e_.erase(e_.begin());
        e_.push_back({tr, fx, param, value, nowMs});
    }
    // True (and the entry is gone) when this report is one of our own writes.
    bool consume(const void* tr, int fx, int param, double value, int64_t nowMs)
    {
        expire_(nowMs);
        for (size_t i = 0; i < e_.size(); ++i) {
            const Entry& x = e_[i];
            if (x.tr != tr || x.fx != fx || x.param != param) continue;
            const double d = x.value - value;
            if (d > kEps || d < -kEps) continue;
            e_.erase(e_.begin() + static_cast<std::ptrdiff_t>(i));
            return true;
        }
        return false;
    }
    size_t size() const { return e_.size(); }

private:
    struct Entry { const void* tr; int fx; int param; double value; int64_t ms; };
    void expire_(int64_t nowMs)
    {
        size_t keep = 0;
        while (keep < e_.size() && nowMs - e_[keep].ms > kTtlMs) ++keep;
        if (keep) e_.erase(e_.begin(), e_.begin() + static_cast<std::ptrdiff_t>(keep));
    }
    std::vector<Entry> e_;
};

// The hook asks this first: true = the report is an echo of a group write,
// do nothing with it (no broadcast, no learn capture).
bool consumeEcho(MediaTrack* tr, int fx, int param, double value);

// The track + fx the last broadcast started from. The chase cooldown after a
// broadcast swallows the MEMBERS' last-touched updates only; the leader is the
// user's own edit and is chased like any edit without a group, so "track
// selection follows parameter change" works on grouped tracks too.
bool isLastBroadcastLeader(MediaTrack* tr, int fx);

// The two rules above and below as pure functions, so ctest pins them
// (tests/test_param_groups.cpp).
// A member is a target when it shares at least one ACTIVE group with the leader.
constexpr bool isGroupTarget(uint8_t leaderMask, uint8_t memberMask,
                             uint8_t activeMask)
{
    return (leaderMask & memberMask & activeMask) != 0;
}
// ⛔ Only the instance under the leader's cursor broadcasts (Frank 2026-12-10:
// "es sollen die instanzen unter dem cursor zusammen laufen, wie bei
// temporary groups"). A write on any other instance of the domain stays on
// that instance. Before, a 4K B moved with the mouse while the cursor sat on
// the 4K E above it broadcast as if it were the 4K E, and wrote its value into
// that 4K E as well.
constexpr bool instanceBroadcasts(int writtenFx, int cursorFx)
{
    return writtenFx >= 0 && writtenFx == cursorFx;
}

// ---- Broadcast helpers ----------------------------------------------------
//
// Call AFTER the leader's TrackFX_SetParamNormalized / SetMediaTrackInfo_*
// completes. The helper is a no-op when resolveBroadcastTargets returns
// empty.

// SSL CS / BC built-in PluginMap path. `leaderFx` is the instance the
// caller just wrote; nothing happens unless it is the instance under the
// leader's cursor (instanceBroadcasts). Members: the instance under EACH
// member's cursor, whatever variant (lookupPluginOnTrack(domain) +
// findSlotByLinkIdx(slotLinkIdx)), skipped when it has no such slot.
void broadcastBuiltinSlot(MediaTrack* leader,
                          int leaderFx,
                          Domain domain,
                          int slotLinkIdx,
                          double normValue);

// User-FX-Learn (UserPluginMap) path. Members must host the SAME plug-in
// (its key, leaderMap->pluginKey); the first such instance on each member is
// written. vst3Param is taken 1:1 because matching FX share the VST3 param
// layout. `leaderFx` is the instance the caller wrote: the only one on the
// leader's track that is touched again.
void broadcastUserParam(MediaTrack* leader,
                        int leaderFx,
                        const UserPluginMap* leaderMap,
                        int vst3Param,
                        double normValue);

// Map-less path: broadcast a raw VST3 param write onto every group member
// that hosts the IDENTICAL plug-in (exact plug-in key equality, so the
// VST3 param layout is guaranteed the same). `vst3Param` is written 1:1.
// Used by the CSURF_EXT_SETFXPARAM hook for plug-ins that neither a
// built-in nor a user map recognises, so unmapped third-party plug-ins
// still mirror across an active group without any FX-Learn. Restricted to
// identical plug-ins because mirroring the same value across DIFFERENT
// plug-ins is meaningless (norm 0.5 ≠ same engineering value).
void broadcastRawParam(MediaTrack* leader,
                       int leaderFx,
                       const char* fxIdentity,   // the plug-in KEY (fxPluginKey)
                       int vst3Param,
                       double normValue);

// Track attribute (e.g. "B_PHASE"). Writes the same numeric `value` to
// every target track via SetMediaTrackInfo_Value.
void broadcastTrackBool(MediaTrack* leader,
                        const char* attrName,
                        double value);

// Solo / Mute fan-out. Targets get the leader's *absolute* new state via
// CSurf_OnSoloChange / CSurf_OnMuteChange (not -1 toggle) so a mixed
// selection lands at a uniform state. Call after the leader's own
// CSurf_OnSoloChange(-1) / CSurf_OnMuteChange(-1) has settled and the
// new state has been read back.
void broadcastSoloMute(MediaTrack* leader, bool isSolo, int absoluteValue);

// Track volume is intentionally NOT broadcast: REAPER gangs the faders of
// multiple selected tracks natively (relative, offset-preserving). A
// fan-out here only collapsed a mixed-level selection onto the leader's
// absolute level (Frank 2026-06-09). Groups carry mute/solo + CS/BC only.

// True when the broadcast helpers are currently executing (member
// writes in flight). The REAPER CSURF_EXT_SETFXPARAM hook checks this
// to avoid re-broadcasting our own writes when they round-trip back
// through REAPER's param-change callback.
bool inBroadcast();

// Raise / lower the broadcast-suppression depth around a batch of programmatic
// FX-param writes (e.g. CS-Switch value transfer) so the CSURF_EXT_SETFXPARAM
// hook doesn't fan those writes out to group members. Balanced push/pop.
void pushBroadcastSuppress();
void popBroadcastSuppress();

// Wall-clock milliseconds since a broadcast finished writing members.
// chaseLastTouchedFx uses this to suppress UC1 focus jumps while
// broadcast member writes are still propagating through REAPER's
// last-touched tracking. Returns INT64_MAX when no broadcast has run.
int64_t millisSinceLastBroadcast();

// Persistence (JSON sidecar). Safe to call multiple times.
void load();
void save();

// Absolute path where parameter_groups.json is persisted. Exposed
// for the setup-bundle module's direct file I/O.
std::string configPath();

} // namespace param_groups
} // namespace uf8
