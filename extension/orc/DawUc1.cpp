#include "DawUc1.h"

#include "DawBridge.h"
#include "ExtFace.h"
#include "DawProfiles.h"
#include "McuLayer.h"
#include "UC1Protocol.h"

#include <algorithm>
#include <cmath>

namespace orc::daw {

namespace knob = ::uc1::knob;
namespace key  = ::uc1::button;
namespace n    = mcu::note;

const std::uint8_t kUc1VpotKnobs[8] = {
    knob::kCSHfGain, knob::kCSHfFreq, knob::kCSHmfGain, knob::kCSHmfFreq,
    knob::kCSHmfQ,   knob::kCSLmfGain, knob::kCSLmfFreq, knob::kCSLmfQ,
};

namespace {

// The six assignments of Mackie Control, as the menu lists them.
struct Assign { std::uint8_t note; const char* name; };
constexpr Assign kAssign[6] = {
    { n::Track, "Track" }, { n::Send, "Send" }, { n::Pan, "Pan" },
    { n::Plugin, "Plug-in" }, { n::Eq, "EQ" }, { n::Instrument, "Instrument" },
};

constexpr auto kReadoutHold = std::chrono::milliseconds(1500);

bool lit(const Slot& sl, std::uint8_t note)
{
    const auto it = sl.lamps.find(mcuId(note));
    return it != sl.lamps.end() && it->second != 0;
}

double meterOf(const Channel& c)
{
    const double db = std::max(c.meterL, c.meterR);
    return std::clamp((db + 60.0) / 60.0, 0.0, 1.0);
}

// The ring of a V-Pot as 0..1 (from the centre: -1..1 around 0.5), -1 dark.
double ringOf(const Channel& c)
{
    if (!c.present || c.vpotStyle == 0) return -1;
    return c.vpotStyle == 2 ? std::clamp((c.vpot + 1.0) / 2.0, 0.0, 1.0) : std::clamp(c.vpot, 0.0, 1.0);
}

// The part a role belongs to: the bus compressor's pots and keys, or the channel strip.
std::string partOf(const std::string& role)
{
    return (role.rfind("bc", 0) == 0 || role == "busCompIn") ? "bc" : "cs";
}

// A client inside the DAW speaks for the plug-in (plan 20, U-D3).
bool named(const Slot& sl) { return sl.cs.present || sl.bc.present; }

std::string trimmed(std::string s)
{
    while (!s.empty() && s.back() == ' ') s.pop_back();
    while (!s.empty() && s.front() == ' ') s.erase(s.begin());
    return s;
}

} // namespace

const std::string& DawUc1::kId()
{
    static const std::string id = "daw";
    return id;
}

bool DawUc1::alive() const
{
    return kShipped && bridge().anyConnected();
}

int DawUc1::strip_() const
{
    const Slot sl = bridge().activeSnapshot();
    for (int s = 0; s < kStrips; ++s)
        if (sl.ch[static_cast<size_t>(s)].present && sl.ch[static_cast<size_t>(s)].sel) return s;
    return 0;
}

std::shared_ptr<const ext::Uc1Show> DawUc1::show() const
{
    auto out = std::make_shared<ext::Uc1Show>();
    ext::Uc1Show& s = *out;
    const Slot sl = bridge().activeSnapshot();
    const int cur = strip_();
    const Channel& c = sl.ch[static_cast<size_t>(cur)];

    // ⇨ THE PLUG-IN BY NAME (U-D3): as SSL's UC1 with 360 Link shows it.
    if (named(sl)) {
        const StripPart& cs = sl.cs;
        const StripPart& bc = sl.bc;
        s.title  = cs.plugin.empty() ? bc.plugin : cs.plugin;
        s.left   = cs.track;
        s.right  = transport_.load() ? std::string("TRANSPORT") : bc.track;
        s.info   = "DAW " + std::to_string(bridge().active() + 1);
        s.hasRgb = cs.hasRgb;
        s.rgb    = cs.rgb;
        s.number = cs.number;
        for (std::uint8_t id = 0; id < 32; ++id) {
            const char* role = ext::uc1KnobName(id);
            if (!role) continue;
            const StripPart& p = partOf(role) == "bc" ? bc : cs;
            const auto it = p.params.find(role);
            if (it != p.params.end() && it->second.value >= 0) {
                s.rings[id] = it->second.value;
                s.dim[id]   = p.bypass;   // a bypassed plug-in's rings dim, as SSL's
            }
        }
        for (std::uint8_t id = 0; id < 32; ++id) {
            const char* role = ext::uc1ButtonName(id);
            if (!role) continue;
            const StripPart& p = partOf(role) == "bc" ? bc : cs;
            ext::KeyLamp& l = s.keys[id];
            if (const auto it = p.keys.find(role); it != p.keys.end()) {
                l.set = true;
                l.lamp = it->second ? 2 : 1;
            }
        }
        // The IN keys: the plug-ins' bypass. SOLO, CUT: the DAW's track.
        auto lamp = [&](std::uint8_t id, int v) { s.keys[id].set = true; s.keys[id].lamp = v; };
        if (cs.present) lamp(key::kChannelIn, cs.bypass ? 1 : 2);
        if (bc.present) lamp(key::kBusCompIn, bc.bypass ? 1 : 2);
        lamp(key::kSolo, c.solo ? 2 : 1);
        lamp(key::kCut, c.mute ? 2 : 1);
        lamp(key::kFine, fine_.load() ? 2 : 1);
        s.grComp = sl.grComp;
        s.grGate = sl.grGate;
        s.grBus  = sl.grBus;
        s.busBypass = bc.present ? (bc.bypass ? 1 : 0) : -1;
        // The readouts: the role last turned, its name and value, for a moment.
        std::string role;
        std::chrono::steady_clock::time_point at;
        {
            std::lock_guard<std::mutex> lk(mx_);
            role = lastRole_;
            at   = lastAt_;
        }
        if (!role.empty() && std::chrono::steady_clock::now() - at < kReadoutHold) {
            const StripPart& p = partOf(role) == "bc" ? bc : cs;
            if (const auto it = p.params.find(role); it != p.params.end()) {
                const std::string t = trimmed(it->second.name + " " + it->second.text);
                (partOf(role) == "bc" ? s.busReadout : s.readout) = t;
            }
        }
        return out;
    }

    // The names: the DAW and its assignment over the track, as SSL shows the
    // plug-in's model over the track's name.
    std::string mode;
    for (const Assign& a : kAssign)
        if (lit(sl, a.note)) mode = a.name;
    s.title  = (sl.daw.empty() ? std::string("DAW") : sl.daw) + (mode.empty() ? "" : " " + mode);
    s.left   = c.present ? c.name : std::string();
    s.right  = transport_.load() ? "TRANSPORT" : "";
    s.info   = "DAW " + std::to_string(bridge().active() + 1);
    s.hasRgb = c.hasRgb;
    s.rgb    = c.rgb;
    s.number = c.present ? sl.first + cur + 1 : 0;

    // The rings: the level, and the eight V-Pots.
    s.rings[knob::kCSFaderLevel] = c.present ? c.fader : -1;
    for (int v = 0; v < kStrips; ++v)
        s.rings[kUc1VpotKnobs[v]] = ringOf(sl.ch[static_cast<size_t>(v)]);

    // The readout: what was turned last, for a moment; the level otherwise.
    {
        int pot;
        std::chrono::steady_clock::time_point at;
        {
            std::lock_guard<std::mutex> lk(mx_);
            pot = lastPot_;
            at  = lastAt_;
        }
        if (pot >= 0 && pot < kStrips && std::chrono::steady_clock::now() - at < kReadoutHold) {
            const Channel& v = sl.ch[static_cast<size_t>(pot)];
            s.readout = trimmed(trimmed(v.name) + " " + trimmed(v.lower));
        } else if (c.present) {
            s.readout = c.faderText.empty() ? std::string() : c.faderText + " dB";
        }
    }

    // The meter: the track's level on the output.
    s.meterOutL = s.meterOutR = c.present ? meterOf(c) : 0.0;

    // The keys.
    auto lamp = [&](std::uint8_t id, int v) {
        ext::KeyLamp& l = s.keys[id];
        l.set  = true;
        l.lamp = v;
    };
    lamp(key::kSolo, c.solo ? 2 : 1);
    lamp(key::kCut, c.mute ? 2 : 1);
    lamp(key::kChannelIn, c.sel ? 2 : 1);
    bool anySolo = false;
    for (const Channel& ch : sl.ch) anySolo = anySolo || ch.solo;
    lamp(key::kSoloClear, anySolo ? 2 : 0);
    lamp(key::kFine, fine_.load() ? 2 : 1);
    lamp(key::kBack, 1);
    lamp(key::kConfirm, menu_.load() || transport_.load() ? 1 : 0);

    // The menu behind BACK: the six assignments, the one picked in the middle.
    if (menu_.load()) {
        s.screen    = 2;
        s.header    = "V-POTS";
        s.subheader = mode.empty() ? std::string("CONFIRM PICKS") : "NOW " + mode;
        const int sel = std::clamp(menuSel_.load(), 0, 5);
        for (int r = 0; r < 5; ++r) {
            const int i = sel + r - 2;
            s.rows[static_cast<size_t>(r)] = (i >= 0 && i < 6) ? kAssign[i].name : "";
        }
    }
    return out;
}

void DawUc1::knob(std::uint8_t id, int steps)
{
    if (steps == 0) return;
    const Slot sl = bridge().activeSnapshot();
    const int cur = strip_();
    if (named(sl)) {
        // The encoders pick the instance; the second one is TRANSPORT's jog first.
        if (id == knob::kChannelEncoder) { bridge().stripPick("cs", steps > 0 ? 1 : -1); return; }
        if (id == knob::kBcEncoder) {
            if (transport_.load()) bridge().jog(steps);
            else bridge().stripPick("bc", steps > 0 ? 1 : -1);
            return;
        }
        if (const char* role = ext::uc1KnobName(id)) {
            bridge().stripTurn(partOf(role), role, steps, fine_.load());
            std::lock_guard<std::mutex> lk(mx_);
            lastRole_ = role;
            lastAt_   = std::chrono::steady_clock::now();
        }
        return;
    }
    if (id == knob::kCSFaderLevel) {
        // A fader the DAW takes only in a hand (MCU, HUI): touched around the move.
        const double step = fine_.load() ? 0.0025 : 0.01;
        const double v = std::clamp(sl.ch[static_cast<size_t>(cur)].fader + steps * step, 0.0, 1.0);
        bridge().touch(cur, true);
        bridge().setFader(cur, v);
        bridge().touch(cur, false);
        std::lock_guard<std::mutex> lk(mx_);
        lastPot_ = kStrips;
        lastAt_  = std::chrono::steady_clock::now();
        return;
    }
    if (id == knob::kChannelEncoder) {
        // The next or the previous track: its SEL, or the window when it runs out.
        const int to = cur + (steps > 0 ? 1 : -1);
        if (to >= 0 && to < kStrips && sl.ch[static_cast<size_t>(to)].present) bridge().key(to, Field::Sel);
        else bridge().moveWindow(steps > 0 ? 1 : -1);
        return;
    }
    if (id == knob::kBcEncoder) {
        if (menu_.load()) menuSel_.store(std::clamp(menuSel_.load() + (steps > 0 ? 1 : -1), 0, 5));
        else if (transport_.load()) bridge().jog(steps);
        return;
    }
    for (int v = 0; v < kStrips; ++v) {
        if (kUc1VpotKnobs[v] != id) continue;
        bridge().vpot(v, fine_.load() ? (steps > 0 ? 1 : -1) : steps);
        std::lock_guard<std::mutex> lk(mx_);
        lastPot_ = v;
        lastAt_  = std::chrono::steady_clock::now();
        return;
    }
}

void DawUc1::button(std::uint8_t id, bool down)
{
    const int cur = strip_();
    if (id == key::kFine) { if (down) fine_.store(!fine_.load()); return; }
    if (named(bridge().activeSnapshot())) {
        // SOLO and CUT stay the DAW's track (the DAWs SSL links them in); the second
        // encoder's push is TRANSPORT, and in it BACK and CONFIRM; every other key
        // goes to the plug-in by its role, pressed and let go.
        if (id == key::kSolo) { if (down) bridge().key(cur, Field::Solo); return; }
        if (id == key::kCut)  { if (down) bridge().key(cur, Field::Mute); return; }
        if (id == key::kSecEncPush) { if (down) transport_.store(!transport_.load()); return; }
        if (transport_.load() && (id == key::kBack || id == key::kConfirm)) {
            if (down) {
                const std::uint8_t note = id == key::kBack ? n::Stop : n::Play;
                bridge().press(mcuId(note), true);
                bridge().press(mcuId(note), false);
            }
            return;
        }
        if (const char* role = ext::uc1ButtonName(id)) bridge().stripPress(partOf(role), role, down);
        return;
    }
    if (!down) return;
    switch (id) {
        case key::kSolo:      bridge().key(cur, Field::Solo); return;
        case key::kCut:       bridge().key(cur, Field::Mute); return;
        case key::kChannelIn: bridge().key(cur, Field::Sel);  return;
        case key::kSoloClear: {
            const Slot sl = bridge().activeSnapshot();
            for (int s = 0; s < kStrips; ++s)
                if (sl.ch[static_cast<size_t>(s)].solo) bridge().key(s, Field::Solo);
            return;
        }
        case key::kSecEncPush:
            menu_.store(false);
            transport_.store(!transport_.load());
            return;
        case key::kBack:
            if (transport_.load()) { bridge().press(mcuId(n::Stop), true); bridge().press(mcuId(n::Stop), false); return; }
            menu_.store(!menu_.load());
            return;
        case key::kConfirm:
            if (transport_.load()) { bridge().press(mcuId(n::Play), true); bridge().press(mcuId(n::Play), false); return; }
            if (menu_.load()) {
                const Assign& a = kAssign[std::clamp(menuSel_.load(), 0, 5)];
                bridge().press(mcuId(a.note), true);
                bridge().press(mcuId(a.note), false);
                menu_.store(false);
            }
            return;
        default:
            return;
    }
}

void DawUc1::leave()
{
    menu_.store(false);
}

} // namespace orc::daw
