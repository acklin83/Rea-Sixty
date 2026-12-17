#include "DawUf1.h"

#include "DawBridge.h"
#include "DawProfileStore.h"
#include "UF1Protocol.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>

namespace orc::daw {

namespace {

namespace btn = ::uf1::btn;
namespace n   = mcu::note;
namespace k   = mcu::uf8key;

// The slot's profile while its ports speak MCU or HUI; a socket client has none.
std::shared_ptr<const Profile> profileOf(const Slot& sl)
{
    return sl.connected && (sl.dialect == "mcu" || sl.dialect == "hui") ? findProfile(sl.daw) : nullptr;
}

// A UF1 key the profile has no entry for, in the slot's dialect.
std::string fixedAction(const Slot& sl, std::uint8_t id)
{
    if (sl.dialect == "mcu") {
        switch (id) {
            case btn::kRwd:   return mcuId(n::Rewind);
            case btn::kFfw:   return mcuId(n::Forward);
            case btn::kStop:  return mcuId(n::Stop);
            case btn::kPlay:  return mcuId(n::Play);
            case btn::kRec:   return mcuId(n::Record);
            case btn::kCycle: return mcuId(n::Cycle);
            case btn::kClick: return mcuId(n::Click);
            case btn::kScrub: return mcuId(n::Scrub);
            default: return {};
        }
    }
    if (sl.dialect == "hui") {
        switch (id) {
            case btn::kRwd:   return huiId(0x0E, 1);
            case btn::kFfw:   return huiId(0x0E, 2);
            case btn::kStop:  return huiId(0x0E, 3);
            case btn::kPlay:  return huiId(0x0E, 4);
            case btn::kRec:   return huiId(0x0E, 5);
            case btn::kCycle: return huiId(0x0F, 3);
            case btn::kScrub: return huiId(0x0D, 5);
            default: return {};
        }
    }
    return {};
}

// The UF1 keys that are the profile's UF8 keys of the same name, and the UF1's
// own keys (Profile::uf1, Frank 17.12.2026).
int uf1KeyIndex(std::uint8_t id)
{
    switch (id) {
        case btn::kT1:             return 0;
        case btn::kT2:             return 1;
        case btn::kTLeft:          return 2;
        case btn::kTRight:         return 3;
        case btn::kMaster:         return 4;
        case btn::kChannelSoftKey: return 5;
        default: return -1;
    }
}

std::string profileAction(const Profile& p, std::uint8_t id)
{
    if (const int i = uf1KeyIndex(id); i >= 0) return p.uf1[static_cast<size_t>(i)];
    switch (id) {
        case btn::kNavUp:     return p.global[k::ZoomUp];
        case btn::kNavDown:   return p.global[k::ZoomDown];
        case btn::kNavLeft:   return p.global[k::ZoomLeft];
        case btn::kNavRight:  return p.global[k::ZoomRight];
        case btn::kNavCentre: return p.global[k::ZoomCentre];
        case btn::kFlip:      return p.global[k::Flip];
        default: return {};
    }
}

std::string keyAction(const Slot& sl, std::uint8_t id)
{
    if (auto p = profileOf(sl)) {
        const std::string a = profileAction(*p, id);
        if (!a.empty()) return a;
    }
    return fixedAction(sl, id);
}

// 0 dark, 1 dim (assigned), 2 bright (the DAW lights it); a blinking lamp blinks.
int lampOf(const Slot& sl, const std::string& action)
{
    if (action.empty()) return 0;
    const auto it = sl.lamps.find(action);
    if (it == sl.lamps.end() || it->second == 0) return 1;
    if (it->second == 1) return 2;
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
    return ((ms / mcu::kBlinkHalfMs) & 1) == 0 ? 2 : 1;
}

// A strip with a track: MCU and HUI send all eight, an empty name is none.
bool hasTrack(const Slot& sl, int t)
{
    return t >= 0 && t < kStrips && sl.ch[static_cast<size_t>(t)].present && !sl.ch[static_cast<size_t>(t)].name.empty();
}

double meterOf(const Channel& c)
{
    const double db = std::max(c.meterL, c.meterR);
    return std::clamp((db + 60.0) / 60.0, 0.0, 1.0);
}

} // namespace

const std::string& DawUf1::kId()
{
    static const std::string id = "daw";
    return id;
}

bool DawUf1::alive() const
{
    return kShipped && bridge().anyConnected();
}

int DawUf1::strip_() const
{
    const Slot sl = bridge().activeSnapshot();
    for (int s = 0; s < kStrips; ++s)
        if (sl.ch[static_cast<size_t>(s)].present && sl.ch[static_cast<size_t>(s)].sel) return s;
    return 0;
}

std::string DawUf1::softAction_(int key) const
{
    const Slot sl = bridge().activeSnapshot();
    const auto p = profileOf(sl);
    if (!p) return {};
    const int b = std::clamp(bank_.load(), 0, kSoftBanks - 1);
    const int i = key + (shift_.load() ? 4 : 0);
    return p->soft[static_cast<size_t>(b)][static_cast<size_t>(i)].action;
}

std::shared_ptr<const ext::Uf1Show> DawUf1::show() const
{
    auto out = std::make_shared<ext::Uf1Show>();
    ext::Uf1Show& s = *out;
    const Slot sl = bridge().activeSnapshot();
    const int cur = strip_();
    const Channel& c = sl.ch[static_cast<size_t>(cur)];
    const bool shift = shift_.load();

    // The channel on the left.
    s.name    = c.name;
    s.number  = std::to_string(sl.first + cur + 1);
    s.value   = c.faderText;
    s.readout = c.panText;
    s.hasRgb  = c.hasRgb;
    s.rgb     = c.rgb;
    s.fader   = c.present ? c.fader : -1;
    s.ring    = c.present ? c.pan : -1;
    s.meterL  = s.meterR = meterOf(c);   // one level on both halves, as before F5
    s.solo    = c.solo;
    s.cut     = c.mute;
    s.sel     = c.sel;
    s.info    = sl.daw;

    // The four pots: four tracks from the selected one on.
    for (int i = 0; i < 4; ++i) {
        const int t = cur + offset_.load() + i;
        ext::Uf1Pot& p = s.pots[static_cast<size_t>(i)];
        if (!hasTrack(sl, t)) continue;
        const Channel& ch = sl.ch[static_cast<size_t>(t)];
        p.name   = ch.name;
        p.value  = shift ? ch.panText : ch.faderText;
        p.ring   = shift ? ch.pan : ch.fader;
        p.hasRgb = ch.hasRgb;
        p.rgb    = ch.rgb;
    }

    // The display soft keys: the profile's bank.
    if (const auto prof = profileOf(sl)) {
        const int b = std::clamp(bank_.load(), 0, kSoftBanks - 1);
        for (int i = 0; i < 4; ++i) {
            const ProfileKey& key = prof->soft[static_cast<size_t>(b)][static_cast<size_t>(i + (shift ? 4 : 0))];
            s.soft[static_cast<size_t>(i)].label = key.label;
            s.soft[static_cast<size_t>(i)].lamp  = lampOf(sl, key.action);
        }
    }

    // The large screen: the DAW and its slot.
    s.title    = sl.daw.empty() ? std::string("DAW") : sl.daw;
    s.subtitle = "DAW " + std::to_string(bridge().active() + 1);

    // Lamps.
    auto lamp = [&](std::uint8_t id, int v) {
        ext::KeyLamp& l = s.keys[id];
        l.set  = true;
        l.lamp = v;
    };
    for (std::uint8_t id : { btn::kRwd, btn::kFfw, btn::kStop, btn::kPlay, btn::kRec, btn::kCycle, btn::kClick,
                             btn::kScrub, btn::kFlip, btn::kNavUp, btn::kNavDown, btn::kNavLeft, btn::kNavRight,
                             btn::kNavCentre, btn::kT1, btn::kT2, btn::kTLeft, btn::kTRight, btn::kMaster,
                             btn::kChannelSoftKey })
        lamp(id, lampOf(sl, keyAction(sl, id)));
    // The soft key over the channel shows the command it sends, as the DAW names it.
    if (const auto prof = profileOf(sl)) {
        const std::string a = prof->uf1[5];
        for (const auto& c : prof->commands)
            if (!a.empty() && c.id == a) s.softKey = c.name.substr(0, 8);
    }
    lamp(btn::kShift, shift ? 2 : 1);
    lamp(btn::k5to8, offset_.load() ? 2 : 1);
    lamp(btn::kArrowLeft, 1);
    lamp(btn::kArrowRight, 1);
    lamp(btn::kBankLeft, 1);
    lamp(btn::kBankRight, 1);
    return out;
}

void DawUf1::fader(double pos)
{
    bridge().setFader(strip_(), std::clamp(pos, 0.0, 1.0));
}

void DawUf1::touch(bool down)
{
    touched_.store(down);
    bridge().touch(strip_(), down);
}

void DawUf1::turn(ext::Uf1Turn what, int steps)
{
    if (steps == 0) return;
    const Slot sl = bridge().activeSnapshot();
    const int cur = strip_();
    auto nudgePan = [&](int t) {
        const double v = std::clamp(sl.ch[static_cast<size_t>(t)].pan + steps * 0.01, 0.0, 1.0);
        bridge().setPan(t, v);
    };
    switch (what) {
        case ext::Uf1Turn::FaderPot:
            nudgePan(cur);
            break;
        case ext::Uf1Turn::Pot1: case ext::Uf1Turn::Pot2: case ext::Uf1Turn::Pot3: case ext::Uf1Turn::Pot4: {
            const int t = cur + offset_.load() + static_cast<int>(what);
            if (!hasTrack(sl, t)) break;
            if (shift_.load()) {
                nudgePan(t);
            } else {
                // A fader the DAW takes only in a hand (MCU, HUI): touched around the move.
                const double v = std::clamp(sl.ch[static_cast<size_t>(t)].fader + steps * 0.01, 0.0, 1.0);
                bridge().touch(t, true);
                bridge().setFader(t, v);
                bridge().touch(t, false);
            }
            break;
        }
        case ext::Uf1Turn::Jog:
            bridge().jog(steps);
            break;
        case ext::Uf1Turn::Channel:
            bridge().moveWindow(steps);
            break;
        default:
            break;
    }
}

void DawUf1::softKey(int key, bool down)
{
    const std::string a = softAction_(key);
    if (!a.empty()) bridge().press(a, down);
}

void DawUf1::button(std::uint8_t id, bool down)
{
    const int cur = strip_();
    switch (id) {
        case btn::kShift:      shift_.store(down); return;
        case btn::kSolo:       if (down) bridge().key(cur, Field::Solo); return;
        case btn::kCut:        if (down) bridge().key(cur, Field::Mute); return;
        case btn::kSel:        if (down) bridge().key(cur, Field::Sel);  return;
        case btn::k5to8:       if (down) offset_.store(offset_.load() ? 0 : 4); return;
        case btn::kArrowLeft:  if (down) bank_.store((bank_.load() + kSoftBanks - 1) % kSoftBanks); return;
        case btn::kArrowRight: if (down) bank_.store((bank_.load() + 1) % kSoftBanks); return;
        case btn::kBankLeft:   if (down) bridge().moveWindow(-kStrips); return;
        case btn::kBankRight:  if (down) bridge().moveWindow(kStrips); return;
        default: break;
    }
    // A pot's push: SHIFT centres the pan, otherwise the strip's V-Pot push.
    int t = -1;
    if (id == btn::kVpotAboveFaderPush) t = cur;
    else if (id >= btn::kVpot1Push && id <= btn::kVpot4Push) t = cur + offset_.load() + (id - btn::kVpot1Push);
    if (t >= 0) {
        if (t >= kStrips) return;
        if (shift_.load()) { if (down) bridge().setPan(t, 0.5); }
        else bridge().press(mcuId(n::VSelect + t), down);
        return;
    }
    const Slot sl = bridge().activeSnapshot();
    const std::string a = keyAction(sl, id);
    if (!a.empty()) bridge().press(a, down);
}

void DawUf1::leave()
{
    shift_.store(false);
    if (touched_.exchange(false)) bridge().touch(strip_(), false);
}

} // namespace orc::daw
