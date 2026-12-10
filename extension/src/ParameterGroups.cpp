//
// ParameterGroups — implementation.
//
// JSON style mirrors UserPluginCatalog.cpp: WDL/jsonparse for reading,
// hand-written serializer for writing. Path:
// <REAPER_RESOURCE>/rea_sixty/parameter_groups.json.
//

#include "ParameterGroups.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <mutex>
#include <sstream>
#include <sys/stat.h>

#ifdef _WIN32
  #include <direct.h>
#else
  #include <unistd.h>
#endif

#include "reaper_plugin_functions.h"

#include "ParamValueMatch.h"
#include "PluginMap.h"
#include "UserPluginCatalog.h"
#include "WDL/jsonparse.h"
#include "JsonTree.h"

// Defined in main.cpp -- diagnostic write to %TEMP%\rea_sixty_setparam.log
// on Windows, no-op stub on macOS / Linux.
extern void diagSetParamLog_(const char* site, MediaTrack* tr, int fx,
                             int param, double n, bool setRet,
                             double after);

namespace uf8::param_groups {

namespace {

std::mutex g_mutex;
State      g_state;

constexpr const char* kPExtKey = "P_EXT:reasixty:pg_mask";

// Bumped while the broadcast helpers fan out member writes. The REAPER
// CSURF_EXT_SETFXPARAM hook reads this via inBroadcast() and skips
// re-entry — our own member writes round-trip through Extended and
// would otherwise trigger another broadcast layer per write.
std::atomic<int>     g_broadcastDepth{0};
// Wall-clock ms of the most recent broadcast end. chaseLastTouchedFx
// uses this to suppress UC1 focus jumps while member writes are still
// updating REAPER's GetLastTouchedFX state. INT64_MIN = "never ran".
std::atomic<int64_t> g_lastBroadcastEndMs{(std::numeric_limits<int64_t>::min)()};

// Our own writes, waiting for REAPER to report them back (see EchoLedger).
EchoLedger g_echoes;
// Where the last broadcast started (see isLastBroadcastLeader).
MediaTrack* g_lastLeaderTr = nullptr;
int         g_lastLeaderFx = -1;

int64_t nowMs_()
{
    using clock = std::chrono::steady_clock;
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        clock::now().time_since_epoch()).count();
}

// Write one member / cement value and remember it as an expected echo, both
// as written and as the plug-in reads it back (a stepped parameter may
// round). Returns the read-back value for the diagnostics.
double writeNoted_(MediaTrack* t, int fx, int param, double v, bool* okOut = nullptr)
{
    const bool ok = TrackFX_SetParamNormalized(t, fx, param, v);
    const double after = TrackFX_GetParamNormalized(t, fx, param);
    const int64_t now = nowMs_();
    g_echoes.note(t, fx, param, v, now);
    if (after - v > EchoLedger::kEps || v - after > EchoLedger::kEps)
        g_echoes.note(t, fx, param, after, now);
    if (okOut) *okOut = ok;
    return after;
}

void noteLeader_(MediaTrack* tr, int fx)
{
    g_lastLeaderTr = tr;
    g_lastLeaderFx = fx;
}

struct ScopedSuppress {
    ScopedSuppress()  { g_broadcastDepth.fetch_add(1, std::memory_order_acq_rel); }
    ~ScopedSuppress() {
        g_broadcastDepth.fetch_sub(1, std::memory_order_acq_rel);
        g_lastBroadcastEndMs.store(nowMs_(), std::memory_order_release);
    }
    ScopedSuppress(const ScopedSuppress&)            = delete;
    ScopedSuppress& operator=(const ScopedSuppress&) = delete;
};

// ---- P_EXT helpers --------------------------------------------------------

uint8_t readMask_(MediaTrack* tr)
{
    if (!tr) return 0;
    char buf[16] = {0};
    GetSetMediaTrackInfo_String(tr, const_cast<char*>(kPExtKey), buf, false);
    if (buf[0] == 0) return 0;
    const long v = std::strtol(buf, nullptr, 10);
    if (v <= 0 || v > 255) return 0;
    return static_cast<uint8_t>(v);
}

void writeMask_(MediaTrack* tr, uint8_t mask)
{
    if (!tr) return;
    char buf[16];
    snprintf(buf, sizeof(buf), "%u", static_cast<unsigned>(mask));
    GetSetMediaTrackInfo_String(tr, const_cast<char*>(kPExtKey), buf, true);
}

uint8_t activeGroupBits_()
{
    uint8_t m = 0;
    for (int i = 0; i < kSlotCount; ++i) {
        if (g_state.slots[i].active) m |= static_cast<uint8_t>(1u << i);
    }
    return m;
}

// ---- Path / file helpers --------------------------------------------------

std::string configDir_()
{
    const char* base = GetResourcePath ? GetResourcePath() : nullptr;
    if (!base || !*base) base = ".";
    std::string d = base;
    d += "/rea_sixty";
    return d;
}

std::string configPath_()
{
    return configDir_() + "/parameter_groups.json";
}

void ensureConfigDir_()
{
    const std::string d = configDir_();
    struct stat st{};
    if (stat(d.c_str(), &st) == 0) return;
#ifdef _WIN32
    _mkdir(d.c_str());
#else
    mkdir(d.c_str(), 0755);
#endif
}

bool readFile_(const std::string& path, std::string& out)
{
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    std::fseek(f, 0, SEEK_END);
    long n = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if (n < 0) { std::fclose(f); return false; }
    out.resize(static_cast<size_t>(n));
    if (n > 0) std::fread(out.data(), 1, static_cast<size_t>(n), f);
    std::fclose(f);
    return true;
}

bool writeFileAtomic_(const std::string& path, const std::string& contents)
{
    const std::string tmp = path + ".tmp";
    FILE* f = std::fopen(tmp.c_str(), "wb");
    if (!f) return false;
    if (!contents.empty()
        && std::fwrite(contents.data(), 1, contents.size(), f) != contents.size())
    {
        std::fclose(f);
        std::remove(tmp.c_str());
        return false;
    }
    std::fclose(f);
    if (std::rename(tmp.c_str(), path.c_str()) != 0) {
        std::remove(tmp.c_str());
        return false;
    }
    return true;
}

void appendEscaped_(std::ostringstream& os, const std::string& s)
{
    os << '"';
    for (char c : s) {
        switch (c) {
            case '"':  os << "\\\""; break;
            case '\\': os << "\\\\"; break;
            case '\n': os << "\\n";  break;
            case '\r': os << "\\r";  break;
            case '\t': os << "\\t";  break;
            default:
                if (static_cast<unsigned char>(c) < 0x20) {
                    char buf[8];
                    snprintf(buf, sizeof(buf), "\\u%04x",
                                  static_cast<unsigned>(c));
                    os << buf;
                } else {
                    os << c;
                }
                break;
        }
    }
    os << '"';
}

bool getStrI_(wdl_json_element* obj, const char* key, std::string& out)
{
    if (!obj) return false;
    auto* v = obj->get_item_by_name(key);
    if (!v) return false;
    if (auto* s = v->get_string_value()) { out = s; return true; }
    return false;
}

bool getBoolI_(wdl_json_element* obj, const char* key, bool& out)
{
    if (!obj) return false;
    auto* v = obj->get_item_by_name(key);
    if (!v) return false;
    if (auto* s = v->get_string_value(true)) {
        out = (std::strcmp(s, "true") == 0 || std::strcmp(s, "1") == 0);
        return true;
    }
    return false;
}

} // anonymous namespace

// ---- Public API -----------------------------------------------------------

State& state() { return g_state; }

uint8_t getMaskForTrack(MediaTrack* tr) { return readMask_(tr); }
void    setMaskForTrack(MediaTrack* tr, uint8_t mask) { writeMask_(tr, mask); }

void addSelectedToGroup(int slotIdx)
{
    if (slotIdx < 0 || slotIdx >= kSlotCount) return;
    const uint8_t bit = static_cast<uint8_t>(1u << slotIdx);
    const int n = CountSelectedTracks(nullptr);
    for (int i = 0; i < n; ++i) {
        MediaTrack* t = GetSelectedTrack(nullptr, i);
        if (!t) continue;
        const uint8_t cur = readMask_(t);
        if ((cur & bit) == 0) writeMask_(t, static_cast<uint8_t>(cur | bit));
    }
}

void removeSelectedFromAllGroups()
{
    const int n = CountSelectedTracks(nullptr);
    for (int i = 0; i < n; ++i) {
        MediaTrack* t = GetSelectedTrack(nullptr, i);
        if (!t) continue;
        if (readMask_(t) != 0) writeMask_(t, 0);
    }
}

void clearGroupMembership(int slotIdx)
{
    if (slotIdx < 0 || slotIdx >= kSlotCount) return;
    const uint8_t bit    = static_cast<uint8_t>(1u << slotIdx);
    const uint8_t invBit = static_cast<uint8_t>(~bit);
    const int n = CountTracks(nullptr);
    for (int i = 0; i < n; ++i) {
        MediaTrack* t = GetTrack(nullptr, i);
        if (!t) continue;
        const uint8_t cur = readMask_(t);
        if (cur & bit) writeMask_(t, static_cast<uint8_t>(cur & invBit));
    }
}

void toggleGroupActive(int slotIdx)
{
    if (slotIdx < 0 || slotIdx >= kSlotCount) return;
    g_state.slots[slotIdx].active = !g_state.slots[slotIdx].active;
    // on/off is per-project → dirty the project so the projectconfig hook
    // serialises it; no global save (that file holds names only now).
    MarkProjectDirty(nullptr);
}

void resetActiveFlags()
{
    std::lock_guard<std::mutex> lk(g_mutex);
    for (auto& s : g_state.slots) s.active = false;
}

std::string activeFlagsBits()
{
    std::lock_guard<std::mutex> lk(g_mutex);
    std::string bits(kSlotCount, '0');
    for (int i = 0; i < kSlotCount; ++i)
        if (g_state.slots[i].active) bits[i] = '1';
    return bits;
}

void applyActiveFlags(const char* bits)
{
    if (!bits) return;
    std::lock_guard<std::mutex> lk(g_mutex);
    for (int i = 0; i < kSlotCount && bits[i]; ++i)
        g_state.slots[i].active = (bits[i] == '1');
}

void resetGroupNames()
{
    std::lock_guard<std::mutex> lk(g_mutex);
    for (auto& s : g_state.slots) s.name.clear();
}

std::string groupName(int slot)
{
    if (slot < 0 || slot >= kSlotCount) return {};
    std::lock_guard<std::mutex> lk(g_mutex);
    return g_state.slots[slot].name;
}

void setGroupName(int slot, const char* name)
{
    if (slot < 0 || slot >= kSlotCount) return;
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        g_state.slots[slot].name = name ? name : "";
    }
    MarkProjectDirty(nullptr);   // name is per-project now
}

void applyGroupName(int slot, const char* name)
{
    if (slot < 0 || slot >= kSlotCount) return;
    std::lock_guard<std::mutex> lk(g_mutex);
    g_state.slots[slot].name = name ? name : "";
}

bool isGroupActive(int slotIdx)
{
    if (slotIdx < 0 || slotIdx >= kSlotCount) return false;
    return g_state.slots[slotIdx].active;
}

bool multiSelectAsTempGroup() { return g_state.multiSelectAsTempGroup; }

void setMultiSelectAsTempGroup(bool on)
{
    if (g_state.multiSelectAsTempGroup == on) return;
    g_state.multiSelectAsTempGroup = on;
    save();
}

std::vector<MediaTrack*> resolveBroadcastTargets(MediaTrack* leader)
{
    std::vector<MediaTrack*> out;
    if (!leader) return out;
    auto add = [&](MediaTrack* t) {
        if (!t || t == leader) return;
        for (auto* o : out) if (o == t) return;
        out.push_back(t);
    };

    // 1. Persistent groups: tracks that share an ACTIVE group with the leader
    //    (isGroupTarget). A leader in no active group adds nobody here.
    const uint8_t activeMask = activeGroupBits_();
    const uint8_t leaderMask = activeMask ? readMask_(leader) : 0;
    if ((leaderMask & activeMask) != 0) {
        const int n = CountTracks(nullptr);
        out.reserve(static_cast<size_t>(n));
        for (int i = 0; i < n; ++i) {
            MediaTrack* t = GetTrack(nullptr, i);
            if (t && isGroupTarget(leaderMask, readMask_(t), activeMask)) add(t);
        }
    }

    // 2. Temp group from the selection, ON TOP of the groups (Frank
    //    2026-12-10, "A"): the other selected tracks, when the leader is one
    //    of ≥2 selected tracks.
    if (g_state.multiSelectAsTempGroup && CountSelectedTracks(nullptr) >= 2
        && GetMediaTrackInfo_Value(leader, "I_SELECTED") > 0.5)
    {
        const int nSel = CountSelectedTracks(nullptr);
        for (int i = 0; i < nSel; ++i) add(GetSelectedTrack(nullptr, i));
    }
    return out;
}

void broadcastBuiltinSlot(MediaTrack* leader,
                          int leaderFx,
                          Domain domain,
                          int slotLinkIdx,
                          double normValue)
{
    if (domain == Domain::None) return;
    auto targets = resolveBroadcastTargets(leader);
    diagSetParamLog_("BROADCAST/enter", leader, leaderFx, slotLinkIdx,
                     normValue, !targets.empty(),
                     static_cast<double>(targets.size()));
    if (targets.empty()) return;
    // Only the instance under the leader's cursor speaks for the track
    // (checked after the targets: no group, no plug-in walk).
    const auto leaderMatch = lookupPluginOnTrack(leader, domain);
    if (!leaderMatch.map || !instanceBroadcasts(leaderFx, leaderMatch.fxIndex)) return;
    noteLeader_(leader, leaderFx);
    // A learned map can run a control the other way round (the FX-Learn invert
    // box, e.g. a plug-in whose EQ In reads 1 = OUT). The value handed in is the
    // LEADER's raw position, so each member gets it in its own sense: flipped
    // where exactly one of the two slots is inverted. Without this an inverted
    // slot landed on every member upside down (2026-09-11).
    bool leaderInv = false;
    const LinkSlot* leaderSl = findSlotByLinkIdx(*leaderMatch.map, slotLinkIdx);
    if (leaderSl) leaderInv = leaderSl->inverted;
    // What the leader SHOWS at this position ("9.1 dB"), for members that run
    // a different plug-in (see ParamValueMatch.h). Read once, lazily.
    namespace vm = uf8::value_match;
    auto shownOn = [](MediaTrack* tr, int fx, int param, double n) {
        char buf[128] = {0};
        if (!TrackFX_FormatParamValueNormalized(tr, fx, param, n, buf, sizeof(buf)))
            return vm::Shown{};
        return vm::parseShown(buf);
    };
    bool leaderShownRead = false;
    vm::Shown leaderShown;
    ScopedSuppress guard;
    for (auto* t : targets) {
        auto match = lookupPluginOnTrack(t, domain);
        if (!match.map) {
            diagSetParamLog_("BROADCAST/skip_no_map", t, -1, slotLinkIdx,
                             normValue, false, 0);
            continue;
        }
        const LinkSlot* sl = findSlotByLinkIdx(*match.map, slotLinkIdx);
        if (!sl || sl->vst3Param < 0) {
            diagSetParamLog_("BROADCAST/skip_no_slot", t, match.fxIndex,
                             slotLinkIdx, normValue, false, 0);
            continue;
        }
        double tv = (sl->inverted != leaderInv) ? 1.0 - normValue : normValue;
        // Different plug-in (another strip): carry the shown value, not the
        // position; the curves differ (4K E vs 4K B HF Gain, Frank
        // 2026-12-10). Same plug-in: the position IS the value.
        if (match.map != leaderMatch.map && leaderSl && leaderSl->vst3Param >= 0) {
            if (!leaderShownRead) {
                leaderShown = shownOn(leader, leaderMatch.fxIndex,
                                      leaderSl->vst3Param, normValue);
                leaderShownRead = true;
            }
            bool found = false;
            const int mfx = match.fxIndex, mp = sl->vst3Param;
            const double n = vm::findNormForShown(
                [&](double x) { return shownOn(t, mfx, mp, x); }, leaderShown, found);
            if (found) tv = n;
        }
        bool tOk = false;
        const double tAfter = writeNoted_(t, match.fxIndex, sl->vst3Param, tv, &tOk);
        diagSetParamLog_("BROADCAST/target", t, match.fxIndex,
                         sl->vst3Param, tv, tOk, tAfter);
    }
    // Cement leader as last-touched-FX so chaseLastTouchedFx doesn't
    // chase the last member we just wrote and jump focus around. The
    // re-write is idempotent (same value) and Extended skips it because
    // we're still inside ScopedSuppress. It is the instance the caller
    // wrote (checked above), never another one on the leader's track.
    {
        const LinkSlot* sl = leaderSl;
        if (sl && sl->vst3Param >= 0) {
            bool lOk = false;
            const double lAfter = writeNoted_(leader, leaderMatch.fxIndex,
                                              sl->vst3Param, normValue, &lOk);
            diagSetParamLog_("BROADCAST/cement_leader", leader,
                             leaderMatch.fxIndex, sl->vst3Param,
                             normValue, lOk, lAfter);
        }
    }
}

void broadcastUserParam(MediaTrack* leader,
                        int leaderFx,
                        const UserPluginMap* leaderMap,
                        int vst3Param,
                        double normValue)
{
    // Members are found by the map's PLUG-IN KEY, never by its name as a
    // substring (Frank 2026-12-09).
    if (!leaderMap || vst3Param < 0 || leaderMap->pluginKey.empty()) return;
    auto targets = resolveBroadcastTargets(leader);
    if (targets.empty()) return;
    noteLeader_(leader, leaderFx);
    ScopedSuppress guard;
    for (auto* t : targets) {
        const int nfx = TrackFX_GetCount(t);
        for (int i = 0; i < nfx; ++i) {
            if (uf8::fxPluginKey(t, i) != leaderMap->pluginKey) continue;
            writeNoted_(t, i, vst3Param, normValue);
            break;
        }
    }
    // Cement leader as last-touched (see broadcastBuiltinSlot above): the
    // instance the caller wrote, never another copy on the leader's track.
    if (leaderFx >= 0 && uf8::fxPluginKey(leader, leaderFx) == leaderMap->pluginKey)
        writeNoted_(leader, leaderFx, vst3Param, normValue);
}

void broadcastRawParam(MediaTrack* leader,
                       int leaderFx,
                       const char* fxIdentity,
                       int vst3Param,
                       double normValue)
{
    if (!fxIdentity || !*fxIdentity || vst3Param < 0) return;
    auto targets = resolveBroadcastTargets(leader);
    if (targets.empty()) return;
    noteLeader_(leader, leaderFx);
    ScopedSuppress guard;
    for (auto* t : targets) {
        const int nfx = TrackFX_GetCount(t);
        for (int i = 0; i < nfx; ++i) {
            // EXACT plug-in key only — same plug-in ⇒ same param layout, so
            // the raw index is valid. `fxIdentity` IS the key (fxPluginKey).
            if (uf8::fxPluginKey(t, i) != fxIdentity) continue;
            bool ok = false;
            const double after = writeNoted_(t, i, vst3Param, normValue, &ok);
            diagSetParamLog_("BROADCAST/raw_target", t, i, vst3Param,
                             normValue, ok, after);
            break;
        }
    }
    // The leader already holds normValue (this is called from the param-
    // change hook AFTER the originating write), so no cement-leader pass.
}

void broadcastTrackBool(MediaTrack* leader,
                        const char* attrName, double value)
{
    if (!attrName) return;
    auto targets = resolveBroadcastTargets(leader);
    if (targets.empty()) return;
    ScopedSuppress guard;
    for (auto* t : targets) {
        SetMediaTrackInfo_Value(t, const_cast<char*>(attrName), value);
    }
}

void broadcastSoloMute(MediaTrack* leader, bool isSolo, int absoluteValue)
{
    auto targets = resolveBroadcastTargets(leader);
    if (targets.empty()) return;
    ScopedSuppress guard;
    for (auto* t : targets) {
        if (isSolo) CSurf_OnSoloChange(t, absoluteValue);
        else        CSurf_OnMuteChange(t, absoluteValue);
    }
}

// NOTE: track volume is intentionally NOT broadcast through parameter
// groups. REAPER already gangs the faders of multiple SELECTED tracks
// natively (relative, offset-preserving), so a fan-out here only fought
// it — writing the leader's ABSOLUTE level to every member collapsed a
// mixed-level selection onto one value (Frank 2026-06-09). The temp /
// persistent groups carry mute/solo and CS/BC plug-in controls only.

bool consumeEcho(MediaTrack* tr, int fx, int param, double value)
{
    return g_echoes.consume(tr, fx, param, value, nowMs_());
}

bool isLastBroadcastLeader(MediaTrack* tr, int fx)
{
    return tr && tr == g_lastLeaderTr && fx == g_lastLeaderFx;
}

bool inBroadcast()
{
    return g_broadcastDepth.load(std::memory_order_acquire) > 0;
}

void pushBroadcastSuppress()
{
    g_broadcastDepth.fetch_add(1, std::memory_order_acq_rel);
}

void popBroadcastSuppress()
{
    g_broadcastDepth.fetch_sub(1, std::memory_order_acq_rel);
    g_lastBroadcastEndMs.store(nowMs_(), std::memory_order_release);
}

int64_t millisSinceLastBroadcast()
{
    const int64_t end = g_lastBroadcastEndMs.load(std::memory_order_acquire);
    if (end == (std::numeric_limits<int64_t>::min)()) {
        return (std::numeric_limits<int64_t>::max)();
    }
    const int64_t dt = nowMs_() - end;
    return dt < 0 ? 0 : dt;
}

// ---- Persistence ----------------------------------------------------------

std::string configPath() { return configPath_(); }

void load()
{
    std::lock_guard<std::mutex> lk(g_mutex);

    // Only the multi-select toggle is global now. Group NAMES + on/off are
    // per-project (loaded by the projectconfig hook in main.cpp), so this
    // never touches them — a global load racing a project load can't wipe
    // the project's names/active.
    g_state.multiSelectAsTempGroup = true;

    std::string contents;
    if (!readFile_(configPath_(), contents) || contents.empty()) return;

    wdl_json_parser p;
    wdl_json_element* root = p.parse(contents.c_str(),
                                     static_cast<int>(contents.size()));
    JsonTreeGuard rootGuard{p, root};
    if (!root || !root->is_object()) return;

    bool b = false;
    if (getBoolI_(root, "multi_select_as_temp_group", b))
        g_state.multiSelectAsTempGroup = b;
}

void save()
{
    // No mutex re-entry: this is the only writer, called from main-thread
    // or from input-thread dispatchers; either way single-threaded per call.
    // Global file now holds ONLY the multi-select toggle; names + on/off are
    // per-project (.rpp projectconfig).
    std::ostringstream os;
    os << "{\n";
    os << "  \"format_version\": 1,\n";
    os << "  \"multi_select_as_temp_group\": "
       << (g_state.multiSelectAsTempGroup ? "true" : "false") << "\n";
    os << "}\n";

    ensureConfigDir_();
    writeFileAtomic_(configPath_(), os.str());
}

} // namespace uf8::param_groups
