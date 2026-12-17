#include "OrcSettingsModel.h"

#include "Bindings.h"
#include "DawBridge.h"
#include "DawMidi.h"
#include "DawProfileStore.h"
#include "DawServer.h"
#include "DynaMountManager.h"
#include "ExtHost.h"
#include "ExtInstall.h"
#include "ExtMarket.h"
#include "ExtPackage.h"
#include "ExtProfile.h"
#include "ExtJson.h"
#include "HueManager.h"
#include "JsonTree.h"
#include "ObsManager.h"
#include "OrcActions.h"
#include "OrcConfig.h"
#include "OrcMedia.h"
#include "OrcModes.h"
#include "OrcProfile.h"
#include "Palette.h"
#include "PhonesServer.h"
#include "Protocol.h"
#include "RmeManager.h"
#include "RmeSoftKeys.h"
#include "RmeState.h"
#include "RmeUf1.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <iterator>
#include <vector>

#if defined(_WIN32)
#include "WinUsbDriver.h"
#include <chrono>
#endif

namespace orc::settings {

namespace bnd  = uf8::bindings;
namespace dyna = uf8::dynamount;
namespace hue  = uf8::hue;
namespace ph   = orc::phones;
namespace rme  = reasixty::rme;
namespace rmeu = reasixty::rme::uf1;

namespace {

// ── JSON out ─────────────────────────────────────────────────────────────────

std::string jstr(const std::string& s)
{
    std::string o = "\"";
    for (const char ch : s) {
        const auto c = static_cast<unsigned char>(ch);
        if (c == '"') o += "\\\"";
        else if (c == '\\') o += "\\\\";
        else if (c < 0x20) { char b[8]; snprintf(b, sizeof(b), "\\u%04x", c); o += b; }
        else o.push_back(ch);
    }
    return o + "\"";
}

const char* jbool(bool v) { return v ? "true" : "false"; }

std::string jnum(double v)
{
    char b[32];
    snprintf(b, sizeof(b), "%.2f", v);
    return b;
}

std::string hexColour(uint8_t r, uint8_t g, uint8_t b)
{
    char t[8];
    snprintf(t, sizeof(t), "#%02x%02x%02x", r, g, b);
    return t;
}

template <typename T, typename F>
std::string arr(const T& items, F each)
{
    std::string o = "[";
    bool first = true;
    for (const auto& x : items) {
        if (!first) o += ",";
        first = false;
        o += each(x);
    }
    return o + "]";
}

std::string indexed(int n, const std::function<std::string(int)>& each)
{
    std::string o = "[";
    for (int i = 0; i < n; ++i) {
        if (i) o += ",";
        o += each(i);
    }
    return o + "]";
}

// ── the menus ────────────────────────────────────────────────────────────────

// Every target a pot or the jog wheel can carry: the control-room roles first,
// then whatever this remote can actually see, named as TotalMix names it.
// ⇨ Built from the live state, so the list is the mixer's answer rather than one
// we keep in step by hand.
// ⇨ WORDS, NOT SPECS (Frank 27.09.2026: "liest sich wie code", "nicht
// wiederholen"). A role reads as its name, with the channel only where TotalMix
// calls it something else; a channel reads as its TotalMix name under a heading
// for its row. The spec stays behind the entry. A heading has no spec.
struct Choice {
    std::string spec;
    std::string label;
    bool header = false;
};

std::vector<Choice> targetChoices(const rme::State& st)
{
    std::vector<Choice> out;
    out.push_back({ "", "None" });
    struct Role { const char* spec; const char* name; };
    const Role roles[] = { { "main", "Main" }, { "mainB", "Main B" },
                           { "phones1", "Phones 1" }, { "phones2", "Phones 2" },
                           { "phones3", "Phones 3" }, { "phones4", "Phones 4" },
                           { "talk", "Talkback" } };
    for (const auto& r : roles) {
        const auto t = rmeu::resolveTarget(st, r.spec);
        std::string label = r.name;
        if (!t.assigned)     label += " (not assigned)";
        else if (!t.visible) label += " (hidden)";
        else {
            const std::string ch = rmeu::displayName(st, t.row, t.ch);
            if (!ch.empty() && ch != r.name) label += " (" + ch + ")";
        }
        out.push_back({ r.spec, label });
    }
    // TotalMix' channel rows only: an effect is no V-Pot or jog target, and
    // these two arrays have three entries (kRowCount became 4 with the FX row).
    const char* kinds[]   = { "input", "playback", "output" };
    const char* headers[] = { "Inputs", "Playback", "Outputs" };
    static_assert(rmeu::kMixerRowCount == 3, "kinds[] and headers[] name each mixer row");
    for (int r = 0; r < rmeu::kMixerRowCount; ++r) {
        const auto row = static_cast<rmeu::Row>(r);
        // An output with a role is the role above, under the same name.
        const auto chans = row == rmeu::Row::Output ? rmeu::outputsWithoutRole(st)
                                                    : rmeu::visibleChannels(st, row);
        if (chans.empty()) continue;
        out.push_back({ "", headers[r], true });
        for (int ch : chans) {
            char spec[32];
            snprintf(spec, sizeof spec, "%s:%d", kinds[r], ch);
            out.push_back({ spec, rmeu::displayName(st, row, ch) });
        }
    }
    return out;
}

// The jog wheel's: the same, and the computer's own volume right after None
// (OrcMedia.h, Frank 15.11.2026). Only the jog and the UF8's channel encoder,
// which follows it, know that target.
std::vector<Choice> jogChoices(const rme::State& st)
{
    auto out = targetChoices(st);
    out.insert(out.begin() + 1, { orc::media::kJogSystemSpec, "System volume" });
    return out;
}

// What a key can pick: the output half of the same list (RmeUf1::keyOutput).
std::vector<Choice> outputChoices(const rme::State& st)
{
    std::vector<Choice> out;
    bool headed = false, outputs = false;
    for (const auto& c : targetChoices(st)) {
        if (c.header) {
            headed  = true;
            outputs = c.label == "Outputs";
            if (outputs) out.push_back(c);
        } else if (c.spec != "talk" && (!headed || outputs)) {
            out.push_back(c);
        }
    }
    return out;
}

std::string choicesJson(const std::vector<Choice>& v)
{
    return arr(v, [](const Choice& c) {
        return c.header ? "{\"h\":" + jstr(c.label) + "}"
                        : "{\"s\":" + jstr(c.spec) + ",\"l\":" + jstr(c.label) + "}";
    });
}

// The entry a spec shows as, or null. ⛔ A spec the live list cannot contain (the
// link is down, or the channel is hidden) shows no entry at all and leaves the
// file alone. The page must not fall to whatever sits first in the menu.
std::string specSelected(const rme::State& st, const std::string& spec, const std::vector<Choice>& choices)
{
    const auto has = [&](const std::string& s) {
        return std::any_of(choices.begin(), choices.end(),
                           [&](const Choice& c) { return !c.header && c.spec == s; });
    };
    if (has(spec)) return jstr(spec);
    // A fixed output that has since got a role is listed as that role.
    const std::string asRole = rmeu::menuSpec(st, spec);
    if (asRole != spec && has(asRole)) return jstr(asRole);
    return "null";
}

// A pot's push, stored as the word on the left, shown as the one on the right.
struct PushChoice { const char* value; const char* title; };
const PushChoice kPushes[] = {
    { "submix", "Submix" }, { "select", "Select" }, { "mute", "Mute" }, { "none", "Nothing" },
};

// The five transport keys the side-car hands to ORC's bindings (Bindings.cpp,
// dispatchSideCarKey), in the order they sit on the surface, then the UF8's
// keys the user binds (Frank 29.10.2026, orc/Uf8Surface.cpp kUserKeys).
struct KeyName { bnd::ButtonId id; const char* name; };
constexpr int kTransportCount = 5;
constexpr int kKeyCount = kTransportCount + 9;
const KeyName kKeys[kKeyCount] = {
    { bnd::ButtonId::Uf1Rwd,  "Rewind" },
    { bnd::ButtonId::Uf1Ffw,  "Forward" },
    { bnd::ButtonId::Uf1Stop, "Stop" },
    { bnd::ButtonId::Uf1Play, "Play" },
    { bnd::ButtonId::Uf1Rec,  "Record" },
    { bnd::ButtonId::Quick1,        "QUICK 1" },
    { bnd::ButtonId::Quick2,        "QUICK 2" },
    { bnd::ButtonId::Quick3,        "QUICK 3" },
    { bnd::ButtonId::Nav,           "NAV" },
    { bnd::ButtonId::Nudge,         "NUDGE" },
    { bnd::ButtonId::EncFocus,      "FOCUS" },
    { bnd::ButtonId::SelectionNorm, "NORM" },
    { bnd::ButtonId::SelectionRec,  "REC" },
    { bnd::ButtonId::SelectionAuto, "AUTO" },
};

// Every action ORC offers is TotalMix', so the "RME: " in front of each would
// only repeat itself down the menu.
std::string actionTitle(const std::string& builtin)
{
    std::string d = bnd::builtinDisplayName(builtin);
    const std::string prefix = "RME: ";
    if (d.rfind(prefix, 0) == 0) d.erase(0, prefix.size());
    return d;
}

bool isOurAction(const std::vector<std::string>& actions, const std::string& a)
{
    return std::find(actions.begin(), actions.end(), a) != actions.end();
}

// ── lamps ────────────────────────────────────────────────────────────────────

// A lamp colour in a colour menu: Off (0), or the SSL entry it is. A colour that
// is no entry (set elsewhere) shows no selection rather than a wrong one (null).
std::string ledSelected(const uint8_t (&rgb)[3], bnd::Brightness bri)
{
    if (bri == bnd::Brightness::Off) return "0";
    for (int p = 1; p < 16; ++p) {
        const auto s = uf8::paletteSwatch(static_cast<uint8_t>(p));
        if (s && s->r == rgb[0] && s->g == rgb[1] && s->b == rgb[2]) return std::to_string(p);
    }
    return "null";
}

// The menu's choice into a lamp colour. Active is bright, Inactive dim, the way
// a fresh binding has them (white, Bright / Dim); Off is the lamp's own Off.
void ledFromEntry(int entry, bool active, uint8_t (&rgb)[3], bnd::Brightness& bri)
{
    if (entry <= 0) { bri = bnd::Brightness::Off; return; }
    const auto s = uf8::paletteSwatch(static_cast<uint8_t>(entry));
    if (!s) return;
    rgb[0] = s->r; rgb[1] = s->g; rgb[2] = s->b;
    bri = active ? bnd::Brightness::Bright : bnd::Brightness::Dim;
}

// rme.json keeps a key's colours as RGB and 0 / 1 / 2 (rme::KeyColours); the
// menus above speak the bindings' shape. One side of the pair each way.
void keyColourOut(const rme::KeyColours& k, bool active, uint8_t (&rgb)[3], bnd::Brightness& bri)
{
    const std::uint32_t c = active ? k.on : k.off;
    rgb[0] = static_cast<uint8_t>(c >> 16); rgb[1] = static_cast<uint8_t>(c >> 8);
    rgb[2] = static_cast<uint8_t>(c);
    const int b = active ? k.onBri : k.offBri;
    bri = b >= 2 ? bnd::Brightness::Bright : b == 1 ? bnd::Brightness::Dim : bnd::Brightness::Off;
}

void keyColourIn(rme::KeyColours& k, bool active, const uint8_t (&rgb)[3], bnd::Brightness bri)
{
    const std::uint32_t c = (std::uint32_t(rgb[0]) << 16) | (std::uint32_t(rgb[1]) << 8) | rgb[2];
    const int b = bri == bnd::Brightness::Bright ? 2 : bri == bnd::Brightness::Dim ? 1 : 0;
    if (active) { k.on = c;  k.onBri = b; }
    else        { k.off = c; k.offBri = b; }
}

std::string paletteJson()
{
    std::string o = "[{\"i\":0,\"n\":\"Off\",\"c\":null}";
    // ⇨ Only what lights: 0x0D-0x0F show nothing on a panel.
    for (int p = 1; p < 16; ++p) {
        const auto idx = static_cast<uint8_t>(p);
        const auto rgb = uf8::paletteSwatch(idx);
        if (!rgb) continue;
        o += ",{\"i\":" + std::to_string(p) + ",\"n\":" + jstr(uf8::paletteName(idx))
           + ",\"c\":" + jstr(hexColour(rgb->r, rgb->g, rgb->b)) + "}";
    }
    return o + "]";
}

// ── the soft keys ────────────────────────────────────────────────────────────

int kindIndex(bnd::DynamicBankKind k)
{
    switch (k) {
        case bnd::DynamicBankKind::None:         return 0;
        case bnd::DynamicBankKind::RmeSnapshots: return 1;
        case bnd::DynamicBankKind::RmeLayouts:   return 2;
        case bnd::DynamicBankKind::ObsScenes:    return 3;
        case bnd::DynamicBankKind::RmeSubmixes:  return 4;
        default:                                 return -1;
    }
}

bnd::DynamicBankKind kindFromIndex(int i)
{
    return i == 1 ? bnd::DynamicBankKind::RmeSnapshots
         : i == 2 ? bnd::DynamicBankKind::RmeLayouts
         : i == 3 ? bnd::DynamicBankKind::ObsScenes
         : i == 4 ? bnd::DynamicBankKind::RmeSubmixes
                  : bnd::DynamicBankKind::None;
}

std::string softKeysJson(const rme::State& st, const std::vector<Choice>& outs, const std::vector<std::string>& actions)
{
    return indexed(bnd::kUf1RmeBankCount, [&](int rel) {
        const int bank = bnd::kUf1RmeBankBase + rel;
        const auto kind = bnd::getUf1SoftBankDynamic(bank, 0);
        const int  ki   = kindIndex(kind);
        const bool dyn  = ki >= 1 && ki <= 3;
        const bool subs = ki == 4;
        const std::string halves = indexed(2, [&](int half) {
            return indexed(4, [&](int i) {
                const bnd::Binding bd = bnd::getUf1SoftBankSlot(bank, i);
                const auto& sp = bd.shortPress[half];
                const std::string own = (half == 0 && sp.label.empty()) ? bd.label : sp.label;
                std::string action;
                if (subs)     action = specSelected(st, rme::softkeys::submixSpec(bank, half * 4 + i), outs);
                else if (dyn) action = "null";
                else if (sp.type != bnd::ActionType::Builtin || sp.action.empty())
                    action = (sp.type == bnd::ActionType::Noop && sp.action.empty()) ? "\"\"" : "null";
                else
                    // Something ORC cannot run (a REAPER action from the inherited
                    // factory) shows no entry rather than pretending to be None.
                    action = isOurAction(actions, sp.action) ? jstr(sp.action) : "null";
                // A snapshot or layout key takes its colours from here too (Frank
                // 02.10.2026, RmeSoftKeys::dynKeyLamp): Active = the loaded one,
                // Inactive = the others. Only the label and the action are fixed.
                uint8_t rgb[3]; bnd::Brightness bri;
                bnd::effectiveLedActive(bd, sp, rgb, bri);
                const std::string on = ledSelected(rgb, bri);
                bnd::effectiveLedInactive(bd, sp, rgb, bri);
                const std::string off = ledSelected(rgb, bri);
                return "{\"label\":" + jstr(dyn ? std::string() : own)
                     + ",\"ph\":" + jstr(dyn || subs ? std::string() : bnd::softKeyFallbackLabel(sp))
                     + ",\"action\":" + action + ",\"on\":" + on + ",\"off\":" + off + "}";
            });
        });
        // The bank's own key on the UF8 (V-POT, 1-5), Frank 23.11.2026.
        const bnd::SubBankLed led = bnd::getRmeBankLed(rel);
        return "{\"kind\":" + (ki < 0 ? std::string("null") : std::to_string(ki))
             + ",\"name\":" + jstr(bnd::getUf1SoftBankName(bank, 0))
             + ",\"on\":" + ledSelected(led.color, led.brightness)
             + ",\"off\":" + ledSelected(led.inactiveColor, led.inactiveBrightness)
             + ",\"halves\":" + halves + "}";
    });
}

std::string keysJson(const std::vector<std::string>& actions)
{
    const int layer = bnd::getActiveLayer();
    return indexed(kKeyCount, [&](int k) {
        const bnd::Binding bd = bnd::getBinding(layer, kKeys[k].id);
        const auto& sp = bd.shortPress[0];
        // A REAPER action there is ORC's inherited factory and does nothing in
        // ORC: it reads as None, which is also what Rea-Sixty makes of it.
        const bool ours = sp.type == bnd::ActionType::Builtin && isOurAction(actions, sp.action);
        return "{\"n\":" + jstr(kKeys[k].name) + ",\"action\":" + jstr(ours ? sp.action : std::string())
             + ",\"on\":" + ledSelected(bd.color, bd.brightness)
             + ",\"off\":" + ledSelected(bd.inactiveColor, bd.inactiveBrightness) + "}";
    });
}

// ── reading a message ────────────────────────────────────────────────────────

std::string text(const wdl_json_element* e, const char* k)
{
    const char* v = e->get_string_by_name(k, true);
    return v ? v : "";
}

bool flag(const wdl_json_element* e, const char* k)
{
    const std::string v = text(e, k);
    return v == "1" || v == "true";
}

bool number(const std::string& s, double& out)
{
    char* end = nullptr;
    const double v = std::strtod(s.c_str(), &end);
    if (end == s.c_str() || !std::isfinite(v)) return false;
    out = v;
    return true;
}

bool validPort(const std::string& s, int& out)
{
    double v = 0;
    if (!number(s, v) || v < 1 || v > 65535 || v != std::floor(v)) return false;
    out = static_cast<int>(v);
    return true;
}

// A PIN is digits, four to eight of them.
bool validPin(const std::string& p)
{
    if (p.size() < 4 || p.size() > 8) return false;
    return std::all_of(p.begin(), p.end(), [](char c) { return c >= '0' && c <= '9'; });
}

// ── writing ──────────────────────────────────────────────────────────────────

// ⛔ EVERY EDIT GOES THROUGH setConfig AND THEN saveRmeConfigIfDirty: the manager
// is read when the page is drawn and handed a whole Config back on a change.
template <typename F>
void editRme(Context& c, F mutate)
{
    auto& mgr = rme::manager();
    auto cfg = mgr.config();
    mutate(cfg);
    mgr.setConfig(cfg);
    c.error = orc::saveRmeConfigIfDirty();
}

void saveDynaDevices()
{
    orc::modes::write("dynamount_devices", dyna::manager().serialize());
}

void storeMoreme(Context& c, const ph::Settings& s, const std::string& pin)
{
    std::string err;
    if (!ph::saveSettings(s)) err = "Cannot write " + ph::settingsPath();
    else if (!pin.empty() && pin != ph::loadPin() && !ph::savePin(pin))
        err = "Cannot write the PIN to " + orc::supportDir();
    ph::server().apply(s, pin);
    c.error = err;
}

void applyRme(const wdl_json_element* m, Context& c)
{
    const std::string f = text(m, "f"), v = text(m, "v");
    double n = 0;
    const bool on = v == "1" || v == "true";
    if (f == "enabled")         editRme(c, [&](rme::Config& x) { x.enabled = on; });
    else if (f == "host")       editRme(c, [&](rme::Config& x) { x.host = v; });
    else if (f == "sendPort" || f == "recvPort") {
        int p = 0;
        if (!validPort(v, p)) { c.error = "A port is a number from 1 to 65535."; return; }
        editRme(c, [&](rme::Config& x) { (f == "sendPort" ? x.sendPort : x.recvPort) = p; });
    }
    else if (f == "jogTarget")  editRme(c, [&](rme::Config& x) { x.jogTarget = v; });
    else if (f == "jogStepDb" && number(v, n))  editRme(c, [&](rme::Config& x) { x.jogStepDb = n; });
    else if (f == "vpotStepDb" && number(v, n)) editRme(c, [&](rme::Config& x) { x.vpotStepDb = n; });
    else if ((f == "uf1PotSpeed" || f == "uf8PotSpeed") && number(v, n)) {
        const double s = std::clamp(n, rme::Config::kPotSpeedMin, rme::Config::kPotSpeedMax);
        editRme(c, [&](rme::Config& x) { (f == "uf1PotSpeed" ? x.uf1PotSpeed : x.uf8PotSpeed) = s; });
    }
    else if (f == "sleepEnabled") editRme(c, [&](rme::Config& x) { x.sleepEnabled = on; });
    else if (f == "sleepMinutes" && number(v, n)) {
        const int mins = std::clamp(static_cast<int>(n), 1, 99);
        editRme(c, [&](rme::Config& x) { x.sleepMinutes = mins; });
    }
    else if (f == "uf1Enabled") editRme(c, [&](rme::Config& x) { x.uf1Enabled = on; });
    else if (f == "uf8Enabled") editRme(c, [&](rme::Config& x) { x.uf8Enabled = on; });
    else if (f == "uf8ShowMainOnChange") editRme(c, [&](rme::Config& x) { x.uf8ShowMainOnChange = on; });
    else if (f == "uc1Enabled") editRme(c, [&](rme::Config& x) { x.uc1Enabled = on; });
    // The UF8's six LAYER places (rme::Config::layerKeys); the surface reads them
    // on the next pass. Anything but the choices layerChoices offers is refused.
    else if (f == "layerKey") {
        const int i = std::atoi(text(m, "i").c_str());
        if (i < 0 || i >= rme::Config::kLayerKeys) { c.error = "no such LAYER place"; return; }
        bool known = v.empty() || v == "ground" || (v == "daw_next" && orc::daw::kShipped);
        if (auto* h = orc::ext::Host::current(); h && !known)
            for (const auto& link : h->uf8Faces()) known = known || link->id() == v;
        if (!known) { c.error = "not a choice for a LAYER key: " + v; return; }
        editRme(c, [&](rme::Config& x) { x.layerKeys[static_cast<size_t>(i)] = v; });
    }
    // The DAW bridge (DawServer.h): Surface's loop starts or stops it on the next pass.
    else if (f == "dawEnabled") editRme(c, [&](rme::Config& x) { x.dawEnabled = on; });
    else if (f == "dawPort") {
        int p = 0;
        if (!validPort(v, p)) { c.error = "A port is a number from 1 to 65535."; return; }
        editRme(c, [&](rme::Config& x) { x.dawPort = p; });
    }
    // A DAW slot: "dawSlot<n>On" / "dawSlot<n>Profile", n 0-2. The ports follow on
    // Surface's next pass (DawMidi.h, keep).
    else if (f.rfind("dawSlot", 0) == 0 && f.size() > 8) {
        const int i = f[7] - '0';
        const std::string what = f.substr(8);
        if (i < 0 || i >= rme::Config::kDawSlots) return;
        if (what == "On") editRme(c, [&](rme::Config& x) { x.dawSlots[static_cast<size_t>(i)].on = on; });
        else if (what == "Profile" && orc::daw::findProfile(v))
            editRme(c, [&](rme::Config& x) { x.dawSlots[static_cast<size_t>(i)].profile = v; });
    }
}

// The DAW Keys page's data: every profile with its keys (an own profile's also
// with its factory key, to show what "back to factory" gives) and its DAW's MCU
// commands to pick from, the global keys, and the programs running now (for an
// own profile's program).
std::string dawKeysJson()
{
    namespace dw = orc::daw;
    auto& ps = dw::profiles();
    auto key = [&](const dw::ProfileKey& now, const dw::ProfileKey& was, bool own, const std::string& id,
                   const std::string& name) {
        return "{\"a\":" + jstr(now.action) + ",\"l\":" + jstr(now.label)
             + ",\"fa\":" + jstr(was.action) + ",\"fl\":" + jstr(was.label)
             + ",\"c\":" + jbool(own && ps.changed(name, id)) + "}";
    };
    std::string profs, keys;
    for (const auto& info : ps.list()) {
        const auto p = ps.find(info.name);
        const auto b = ps.base(info.name);
        if (!p || !b) continue;
        profs += std::string(profs.empty() ? "" : ",") + "{\"n\":" + jstr(info.name) + ",\"own\":"
               + jbool(info.own) + ",\"base\":" + jstr(info.base) + ",\"app\":" + jstr(info.app) + "}";
        std::string soft;
        for (int bk = 0; bk < dw::kSoftBanks; ++bk) {
            std::string row;
            for (int k = 0; k < 8; ++k) {
                const std::string id = "s" + std::to_string(bk) + "." + std::to_string(k);
                row += std::string(k ? "," : "") + key(p->soft[static_cast<size_t>(bk)][static_cast<size_t>(k)],
                                                       b->soft[static_cast<size_t>(bk)][static_cast<size_t>(k)],
                                                       info.own, id, info.name);
            }
            soft += std::string(bk ? "," : "") + "[" + row + "]";
        }
        std::string glob;
        for (const auto& g : dw::globalKeys()) {
            const std::string id = "g" + std::to_string(g.id);
            glob += std::string(glob.empty() ? "" : ",") + jstr(id) + ":"
                  + key({ p->global[g.id], "" }, { b->global[g.id], "" }, info.own, id, info.name);
        }
        // The UF1's own keys (Frank 17.12.2026), "u0" to "u5".
        std::string u1;
        for (int i = 0; i < dw::kUf1Keys; ++i) {
            const std::string id = "u" + std::to_string(i);
            u1 += std::string(i ? "," : "") + jstr(id) + ":"
                + key({ p->uf1[static_cast<size_t>(i)], "" }, { b->uf1[static_cast<size_t>(i)], "" }, info.own, id, info.name);
        }
        std::string cmds;
        for (const auto& c : p->commands)
            cmds += std::string(cmds.empty() ? "" : ",") + "{\"a\":" + jstr(c.id) + ",\"l\":" + jstr(c.name) + "}";
        keys += std::string(keys.empty() ? "" : ",") + jstr(info.name) + ":{\"soft\":[" + soft + "],\"global\":{" + glob
              + "},\"uf1\":{" + u1 + "},\"cmds\":[" + cmds + "]}";
    }
    std::string globals;
    for (const auto& g : dw::globalKeys())
        globals += std::string(globals.empty() ? "" : ",") + "{\"k\":" + jstr("g" + std::to_string(g.id)) + ",\"n\":" + jstr(g.name) + "}";
    std::string apps;
    for (const auto& a : dw::runningApps())
        apps += std::string(apps.empty() ? "" : ",") + "{\"id\":" + jstr(a.first) + ",\"n\":" + jstr(a.second) + "}";
    std::string uf1;
    for (int i = 0; i < dw::kUf1Keys; ++i)
        uf1 += std::string(i ? "," : "") + "{\"k\":" + jstr("u" + std::to_string(i)) + ",\"n\":" + jstr(dw::uf1KeyName(i)) + "}";
    return "{\"profiles\":[" + profs + "],\"keys\":{" + keys + "},\"globals\":["
         + globals + "],\"uf1Keys\":[" + uf1 + "],\"apps\":[" + apps + "]}";
}

// ⇨ THE DAW KEYS PAGE (bridge plan step C, Frank 04.12.2026): own profiles, their
// program and their keys (DawProfileStore.h). A renamed or deleted profile takes
// the DAW slots that used it along (rme.json "daw" "slots").
void applyDawProfile(const std::string& t, const wdl_json_element* m, Context& c)
{
    auto& ps = orc::daw::profiles();
    const std::string p = text(m, "p"), v = text(m, "v"), k = text(m, "k");
    std::string err;
    auto slotsFollow = [&](const std::string& from, const std::string& to) {
        const auto cfg = rme::manager().config();
        bool any = false;
        for (const auto& s : cfg.dawSlots) any |= s.profile == from;
        if (any)
            editRme(c, [&](rme::Config& x) { for (auto& s : x.dawSlots) if (s.profile == from) s.profile = to; });
    };
    if (t == "dawProfDup")            err = ps.duplicate(p, v);
    else if (t == "dawProfRename") {
        err = ps.rename(p, v);
        if (err.empty()) slotsFollow(p, v);
    }
    else if (t == "dawProfDel") {
        const auto base = ps.base(p);
        err = ps.remove(p);
        if (err.empty() && base) slotsFollow(p, base->name);
    }
    else if (t == "dawProfApp")       err = ps.setApp(p, v);
    else if (t == "dawKeyAction")     err = ps.setAction(p, k, v);
    else if (t == "dawKeyLabel")      err = ps.setLabel(p, k, v);
    else if (t == "dawKeyReset")      err = ps.reset(p, k);
    if (!err.empty()) c.error = err;
}

void applySoftKey(const std::string& t, const wdl_json_element* m)
{
    const int rel = std::atoi(text(m, "b").c_str());
    if (rel < 0 || rel >= bnd::kUf1RmeBankCount) return;
    const int bank = bnd::kUf1RmeBankBase + rel;
    if (t == "skFactory") { bnd::restoreRmeSideCarBank(rel); return; }
    if (t == "skBankLed") {
        bnd::SubBankLed led = bnd::getRmeBankLed(rel);
        const int e = std::atoi(text(m, "v").c_str());
        if (flag(m, "active")) ledFromEntry(e, true, led.color, led.brightness);
        else                   ledFromEntry(e, false, led.inactiveColor, led.inactiveBrightness);
        bnd::setRmeBankLed(rel, led);
        return;
    }
    if (t == "skKind") {
        const auto kind = kindFromIndex(std::atoi(text(m, "v").c_str()));
        // Leaving a submix bank takes its outputs along: on a plain bank a slot
        // naming no action of ours would be a key that shows the wrong thing.
        if (kind != bnd::DynamicBankKind::RmeSubmixes)
            for (int item = 0; item < 8; ++item)
                if (!rme::softkeys::submixSpec(bank, item).empty())
                    rme::softkeys::setSubmixSpec(bank, item, {});
        bnd::setUf1SoftBankDynamic(bank, 0, kind);
        // The kind belongs to the bank, both halves (RmeSoftKeys::rmeKind).
        bnd::setUf1SoftBankDynamic(bank, 1, bnd::DynamicBankKind::None);
        return;
    }
    if (t == "skName") {
        // One name for the bank, whichever half is showing when it is announced.
        const std::string n = text(m, "v");
        bnd::setUf1SoftBankName(bank, 0, n);
        bnd::setUf1SoftBankName(bank, 1, n);
        return;
    }
    const int half = std::atoi(text(m, "h").c_str());
    const int i    = std::atoi(text(m, "i").c_str());
    if (half < 0 || half > 1 || i < 0 || i > 3) return;
    const std::string v = text(m, "v");
    bnd::Binding bd = bnd::getUf1SoftBankSlot(bank, i);
    if (t == "skLabel") {
        // The first half's name is the key's own (Binding::label), the second
        // half's lives in its set (ActionSlot::label): uf1SoftBankKeyLabel.
        if (half == 0) {
            bd.label = v;
            bd.labelIsUserSet = !v.empty();
            bd.shortPress[0].label.clear();
        } else {
            bd.shortPress[1].label = v;
        }
        bnd::setUf1SoftBankSlot(bank, i, bd);
    } else if (t == "skAction") {
        if (bnd::getUf1SoftBankDynamic(bank, 0) == bnd::DynamicBankKind::RmeSubmixes) {
            rme::softkeys::setSubmixSpec(bank, half * 4 + i, v);
            return;
        }
        auto& sp = bd.shortPress[half];
        const std::string keepLabel = sp.label;
        const bnd::LedOverride keepLed = sp.led;   // the colour belongs to the key
        sp = bnd::ActionSlot{};
        sp.led = keepLed;
        if (!v.empty()) {
            sp.type   = bnd::ActionType::Builtin;
            sp.action = v;
        }
        if (half == 1) sp.label = v.empty() ? std::string() : keepLabel;
        // A label nobody typed follows the new action (the placeholder shows it).
        if (half == 0 && !bd.labelIsUserSet) bd.label.clear();
        bnd::setUf1SoftBankSlot(bank, i, bd);
    } else if (t == "skLed") {
        const bool active = flag(m, "active");
        auto& led = bd.shortPress[half].led;
        if (active) {
            led.hasActive = true;
            ledFromEntry(std::atoi(v.c_str()), true, led.color, led.brightness);
        } else {
            led.hasInactive = true;
            ledFromEntry(std::atoi(v.c_str()), false, led.inactiveColor, led.inactiveBrightness);
        }
        bnd::setUf1SoftBankSlot(bank, i, bd);
    }
}

void applyKey(const std::string& t, const wdl_json_element* m)
{
    const int k = std::atoi(text(m, "k").c_str());
    if (k < 0 || k >= kKeyCount) return;
    const int layer = bnd::getActiveLayer();
    bnd::Binding bd = bnd::getBinding(layer, kKeys[k].id);
    const std::string v = text(m, "v");
    if (t == "keyAction") {
        bd.shortPress[0] = bnd::ActionSlot{};
        if (!v.empty()) {
            bd.shortPress[0].type   = bnd::ActionType::Builtin;
            bd.shortPress[0].action = v;
        }
        bd.label.clear();
    } else if (flag(m, "active")) {
        ledFromEntry(std::atoi(v.c_str()), true, bd.color, bd.brightness);
    } else {
        ledFromEntry(std::atoi(v.c_str()), false, bd.inactiveColor, bd.inactiveBrightness);
    }
    bnd::setBinding(layer, kKeys[k].id, bd);
}

void applyObs(const std::string& t, const wdl_json_element* m, Context& c)
{
    auto& om = reasixty::obs::manager();
    const std::string v = text(m, "v");
    if (t == "obsPassword") { om.setPassword(v); return; }
    auto cfg = om.config();
    const std::string f = text(m, "f");
    if (f == "enabled")   cfg.enabled = v == "1" || v == "true";
    else if (f == "host") cfg.host = v;
    else if (f == "port") {
        int p = 0;
        if (!validPort(v, p)) { c.error = "A port is a number from 1 to 65535."; return; }
        cfg.port = p;
    }
    om.setConfig(cfg);
}

void applyDyna(const std::string& t, const wdl_json_element* m)
{
    auto& dm = dyna::manager();
    const int i = std::atoi(text(m, "i").c_str());
    const std::string v = text(m, "v");
    if (t == "dynaFill") {
        const bool right = v == "1";
        dm.setFillDir(right ? dyna::FillDir::Right : dyna::FillDir::Left);
        orc::modes::write("dynamount_fill", right ? "R" : "L");
    } else if (t == "dyna") {
        if (i < 0 || i >= dyna::kMaxMounts) return;
        const auto in = dm.info(i);
        const std::string f = text(m, "f");
        dm.setMount(i, f == "on" ? (v == "1") : in.enabled, f == "name" ? v : in.name,
                    f == "ip" ? v : in.ip, f == "colour" ? std::max(0, std::atoi(v.c_str())) : in.color);
        saveDynaDevices();
    } else if (t == "dynaDetect") dm.requestDetect(i);
    else if (t == "dynaHome")     dm.home(i);
    else if (t == "presetName")   dm.setPresetName(i, v);
    else if (t == "presetGo")     dm.recallPreset(i);
    else if (t == "presetStore")  dm.storePreset(i);
    else if (t == "presetClear")  dm.clearPreset(i);
}

void applyHue(const std::string& t, const wdl_json_element* m)
{
    auto& hm = hue::manager();
    const int i = std::atoi(text(m, "i").c_str());
    const std::string v = text(m, "v");
    if (t == "hueFind")         hm.requestDiscovery();
    else if (t == "huePair")    hm.requestPairing();
    else if (t == "hueCancel")  hm.cancelPairing();
    else if (t == "hueRefresh") hm.requestRefresh();
    else if (t == "hueForget")  hm.forget();
    else if (t == "hueIp")      hm.setBridgeIp(v);
    else if (t == "hueFill")
        hm.setFillDir(v == "1" ? hue::HueManager::FillDir::Right : hue::HueManager::FillDir::Left);
    else if (t == "hueSlot") {
        if (i < 0 || i >= hue::kMaxSlots) return;
        hue::SlotConfig sc = hm.slot(i);
        if (text(m, "f") == "on") sc.enabled = v == "1";
        else                      sc.label   = v.substr(0, hue::kLabelChars);
        hm.setSlot(i, sc);
    } else if (t == "hueTarget") {
        if (i < 0 || i >= hue::kMaxSlots) return;
        const hue::SlotConfig sc = hm.slot(i);
        if (v.empty()) { hm.setSlot(i, hue::slotWithNothing(sc)); return; }
        const std::string id = v.substr(1);
        if (v[0] == 'L') {
            for (const auto& L : hm.lights())
                if (L.id == id) { hm.setSlot(i, hue::slotWithLight(sc, L)); return; }
        } else {
            for (const auto& g : hm.groups())
                if (g.groupedLightId == id) { hm.setSlot(i, hue::slotWithGroup(sc, g)); return; }
        }
    } else if (t == "hueScene") {
        if (i < 0 || i >= hue::kMaxScenes) return;
        if (v.empty()) { hm.setSceneSlot(i, hue::SceneSlot{}); return; }
        for (const auto& sc : hm.scenes())
            if (sc.id == v) { hm.setSceneSlot(i, hue::sceneSlotWith(hm.sceneSlot(i), sc)); return; }
    } else if (t == "hueSceneLabel") {
        if (i < 0 || i >= hue::kMaxScenes) return;
        hue::SceneSlot s = hm.sceneSlot(i);
        s.label = v.substr(0, 12);
        hm.setSceneSlot(i, s);
    } else if (t == "hueControls") {
        hue::Controls ctl = hm.controls();
        const auto role = static_cast<hue::PotRole>(std::clamp(std::atoi(v.c_str()), 0, 3));
        if (text(m, "f") == "pot") ctl.pot = role;
        else                       ctl.potFlip = role;
        hm.setControls(ctl);
    }
}

void applyMoreme(const std::string& t, const wdl_json_element* m, Context& c)
{
    ph::Settings s = ph::server().settings();
    std::string pin = ph::server().pin();
    const std::string v = text(m, "v");
    if (t == "mmOn") {
        s.enabled = v == "1";
        // ⛔ A PIN AS SOON AS IT IS ON (Frank 29.10.2026): the first switch-on
        // makes one, and the page shows it.
        if (s.enabled && !validPin(pin)) pin = ph::generatePin();
    } else if (t == "mmPin") {
        if (!validPin(v)) { c.error = "The PIN is 4 to 8 digits."; return; }
        pin = v;
    } else if (t == "mmPort") {
        int p = 0;
        if (!validPort(v, p)) { c.error = "A port is a number from 1 to 65535."; return; }
        const std::string f = text(m, "f");
        if (f == "webPort") {
            if (p == c.ownPort) { c.error = "Port " + v + " is in use by this window."; return; }
            s.webPort = p;
        }
        else if (f == "sendPort") s.sendPort = p;
        else if (f == "recvPort") s.recvPort = p;
    } else if (t == "mmStudio") {
        s.studio = v;
    } else if (t == "mmLogoDefault") {
        s.logo.clear();
        ++c.logoStamp;
    } else {
        return;
    }
    storeMoreme(c, s, pin);
}

// ⇨ THE EXTENSIONS (plan .local-docs/orc-extensions-plan.md, block E, stage 2):
// each with its state, its log and the fields its schema describes. ⛔ Every text
// in here comes from an extension: the page escapes it like any other (esc).
// A secret's value never comes back, only whether there is one (as OBS' password).
const char* runStateName(orc::ext::RunState s)
{
    switch (s) {
        case orc::ext::RunState::Running: return "running";
        case orc::ext::RunState::Stopped: return "stopped";
        case orc::ext::RunState::Failed:  return "failed";
        default:                          return "starting";
    }
}

// A choice's entries: the script's (orc.settings.options) where it set them.
std::string extOptionsJson(const orc::ext::Field& f, const std::string& key, const orc::ext::Extension::SettingsView& v)
{
    const auto dyn = v.options.find(orc::ext::optionsKey(key));
    const auto& opts = dyn != v.options.end() ? dyn->second : f.options;
    return arr(opts, [](const orc::ext::Option& o) { return "{\"v\":" + jstr(o.value) + ",\"l\":" + jstr(o.label) + "}"; });
}

// One value field or one cell: "value", "has", and what hangs on its key.
std::string extValueJson(const orc::ext::Field& f, const std::string& key, const orc::ext::Extension::SettingsView& v)
{
    namespace ex = orc::ext;
    std::string value;
    const auto set = v.values.find(key);
    const std::string json = set != v.values.end() ? set->second : f.def;
    if (!json.empty()) (void)ex::jsonScalarText(json, value);
    const bool secret = f.type == ex::FieldType::Secret;
    std::string o = "\"value\":" + jstr(secret ? std::string() : value) + ",\"has\":" + jbool(set != v.values.end());
    if (const auto st = v.status.find(key); st != v.status.end()) o += ",\"status\":" + jstr(st->second);
    if (const auto pr = v.proposed.find(key); pr != v.proposed.end()) o += ",\"proposed\":" + jstr(pr->second);
    return o;
}

std::string extFieldJson(const orc::ext::Field& f, const orc::ext::Extension::SettingsView& v)
{
    namespace ex = orc::ext;
    std::string o = "{\"type\":" + jstr(ex::fieldTypeName(f.type)) + ",\"key\":" + jstr(f.key)
                  + ",\"label\":" + jstr(f.label) + ",\"hint\":" + jstr(f.hint);
    if (f.type == ex::FieldType::List) {
        // ⇨ A LIST: its columns once, then one array per row, a cell per column.
        o += ",\"columns\":" + arr(f.columns, [&](const ex::Field& c) {
            std::string col = "{\"type\":" + jstr(ex::fieldTypeName(c.type)) + ",\"key\":" + jstr(c.key)
                            + ",\"label\":" + jstr(c.label) + ",\"hint\":" + jstr(c.hint);
            if (c.type == ex::FieldType::Choice) col += ",\"options\":" + extOptionsJson(c, f.key + ".1." + c.key, v);
            return col + "}";
        });
        std::vector<int> rows;
        for (int r = 1; r <= f.rows; ++r) rows.push_back(r);
        o += ",\"rows\":" + arr(rows, [&](int r) {
            return arr(f.columns, [&](const ex::Field& c) {
                return "{" + extValueJson(c, f.key + "." + std::to_string(r) + "." + c.key, v) + "}";
            });
        });
        return o + "}";
    }
    o += "," + extValueJson(f, f.key, v);
    if (f.type == ex::FieldType::Choice) o += ",\"options\":" + extOptionsJson(f, f.key, v);
    return o + "}";
}

std::string extJson()
{
    namespace ex = orc::ext;
    ex::Host* h = ex::Host::current();
    if (!h) return "[]";
    std::vector<std::string> items;
    // Where each came from (ExtInstall.h): "file", a source's key, "" for ORC's own copy.
    const auto origins = ex::readInstalled(orc::supportDir() + "/extensions");
    const auto originOf = [&](const std::string& id) {
        const auto o = origins.find(id);
        return jstr(o == origins.end() ? std::string() : o->second.origin);
    };
    for (const auto& e : h->list()) {
        if (!e.problem.empty()) {
            items.push_back("{\"id\":" + jstr(e.folder) + ",\"name\":" + jstr(e.folder)
                            + ",\"version\":" + jstr(e.version) + ",\"state\":\"problem\",\"reason\":"
                            + jstr(e.problem) + ",\"log\":[],\"fields\":[]}");
            continue;
        }
        if (e.held) {
            // Not started: switched off, or taken out by its source (ExtMarket.h).
            items.push_back("{\"id\":" + jstr(e.id) + ",\"name\":" + jstr(e.name) + ",\"version\":" + jstr(e.version)
                            + ",\"state\":\"off\",\"reason\":" + jstr(e.reason) + ",\"origin\":" + originOf(e.id)
                            + ",\"bundled\":" + jbool(originOf(e.id) == "\"\"" && std::any_of(std::begin(ex::Host::kBundledIds),
                                                       std::end(ex::Host::kBundledIds), [&](const char* b) { return e.id == b; }))
                            + ",\"log\":[],\"fields\":[]}");
            continue;
        }
        ex::Extension* x = h->find(e.id);
        if (!x) continue;
        const bool loaded = x->waitLoaded(0);
        std::vector<std::string> log = x->recentLog();
        if (log.size() > 40) log.erase(log.begin(), log.end() - 40);
        std::string fields = "[]", perms = "[]";
        if (loaded) {
            const auto view = x->settingsView();
            fields = arr(x->schema(), [&](const ex::Field& f) { return extFieldJson(f, view); });
            perms = arr(x->permissionWords(), [](const std::string& w) { return jstr(w); });
        }
        // Decision E1: "waiting" until the user allows net, files or peer.
        const char* consent = !x->needsConsent() ? "none" : x->allowed() ? "allowed" : "waiting";
        items.push_back("{\"id\":" + jstr(e.id) + ",\"name\":" + jstr(x->manifest().name)
                        + ",\"version\":" + jstr(e.version) + ",\"author\":" + jstr(x->manifest().author)
                        + ",\"state\":" + jstr(runStateName(e.state)) + ",\"reason\":" + jstr(e.reason)
                        + ",\"face\":" + jbool(loaded && x->faceSurfaces() != 0)
                        + ",\"overlay\":" + jbool(loaded && (x->uf8Overlay() != nullptr || x->uf1Overlay() != nullptr || x->uc1Overlay() != nullptr))
                        + ",\"ovRank\":" + std::to_string(ex::overlayRank(e.id))
                        + ",\"consent\":" + jstr(consent) + ",\"perms\":" + perms
                        + ",\"bundled\":" + jbool(x->privileged()) + ",\"origin\":" + originOf(e.id)
                        + ",\"log\":" + arr(log, [](const std::string& l) { return jstr(l); })
                        + ",\"fields\":" + fields + "}");
    }
    return arr(items, [](const std::string& i) { return i; });
}

// ⇨ THE MARKETPLACE (ExtMarket.h, plan section 16): its sources, what they offer for
// this ORC against what is installed, and an install under way.
std::string marketJson()
{
    namespace ex = orc::ext;
    ex::Market* mk = ex::Market::current();
    if (!mk) return "null";
    const auto sources = mk->sources();
    const auto now = ex::installedNow(orc::supportDir() + "/extensions");
    const auto list = ex::offers(sources, orc::version(), now);
    const ex::MarketJob job = mk->job();
    const auto strs = [](const std::vector<std::string>& v) { return arr(v, [](const std::string& s) { return jstr(s); }); };
    return "{\"checking\":" + std::string(jbool(mk->checking())) + ",\"checkedAt\":" + jstr(mk->checkedAt())
         + ",\"auto\":" + jbool(mk->autoCheck())
         + ",\"sources\":" + arr(sources, [&](const ex::SourceState& s) {
               return "{\"key\":" + jstr(s.source.key) + ",\"name\":" + jstr(s.source.name) + ",\"repo\":"
                      + jstr(s.source.repo) + ",\"reviewed\":" + jbool(s.source.reviewed) + ",\"count\":"
                      + std::to_string(s.entries.size()) + ",\"error\":" + jstr(s.error) + "}"; })
         + ",\"entries\":" + arr(list, [&](const ex::Offer& o) {
               return "{\"source\":" + jstr(o.source.key) + ",\"sourceName\":" + jstr(o.source.name)
                      + ",\"reviewed\":" + jbool(o.source.reviewed) + ",\"id\":" + jstr(o.entry.id)
                      + ",\"name\":" + jstr(o.entry.name) + ",\"author\":" + jstr(o.entry.author)
                      + ",\"description\":" + jstr(o.entry.description) + ",\"repo\":" + jstr(o.entry.repo)
                      + ",\"licence\":" + jstr(o.entry.licence) + ",\"surfaces\":" + strs(o.entry.surfaces)
                      + ",\"version\":" + jstr(o.version.version) + ",\"changes\":" + jstr(o.version.changes)
                      + ",\"perms\":" + strs(o.version.permissions) + ",\"installed\":" + jstr(o.installed)
                      + ",\"installedPerms\":" + strs(now.count(o.entry.id) ? now.at(o.entry.id).words : std::vector<std::string>{})
                      + ",\"update\":" + jbool(o.update) + ",\"more\":" + jbool(o.more)
                      + ",\"removed\":" + jstr(o.removed) + "}"; })
         + ",\"job\":{\"running\":" + jbool(job.running) + ",\"ids\":" + strs(job.ids) + ",\"step\":" + jstr(job.step)
         + ",\"error\":" + jstr(job.error) + "}}";
}

// ⇨ AN .orcext, READ WHOLE (plan section 16, M2/M4): the package's own limit on
// bytes, so a wrong file of gigabytes is refused before it is read.
std::string readPackageFile(const std::string& path, std::string& err)
{
    std::error_code ec;
    const auto size = std::filesystem::file_size(path, ec);
    if (ec) { err = "Cannot read " + path; return {}; }
    if (size > orc::ext::PackLimits{}.totalBytes) { err = "This file is too large for an extension."; return {}; }
    std::ifstream f(path, std::ios::binary);
    std::ostringstream ss;
    ss << f.rdbuf();
    if (!f && !f.eof()) { err = "Cannot read " + path; return {}; }
    return ss.str();
}

std::string extRoot() { return orc::supportDir() + "/extensions"; }

void applyExt(const std::string& t, const wdl_json_element* m, Context& c)
{
    namespace ex = orc::ext;
    ex::Host* h = ex::Host::current();
    std::string err;
    // ⇨ INSTALL, UPDATE, REMOVE WITH A RESTART (Frank 14.12.2026, S4; ExtInstall.h):
    // the work goes to .pending, ORC starts again and opens the extension's page.
    if (t == "extChoose") { if (c.host.chooseExtPackage) c.host.chooseExtPackage(); return; }
    if (t == "extWantedClear") { orc::ext::dropProfileWanted(extRoot()); return; }
    // ⇨ THE MARKETPLACE (ExtMarket.h). Installs stage and restart (S4) when done.
    if (ex::Market* mk = ex::Market::current()) {
        if (t == "extCheck")     { mk->refresh(); return; }
        if (t == "extAuto")      { mk->setAutoCheck(text(m, "v") == "1"); return; }
        if (t == "extSourceAdd") { if (!mk->addSource(text(m, "v"), err)) c.error = err; return; }
        if (t == "extSourceRemove") { mk->removeSource(text(m, "key")); return; }
        if (t == "extGet") {
            // "items": "<source key> <id>" pairs, separated by ";" (Update all).
            std::vector<ex::Market::Item> items;
            const std::string all = text(m, "items");
            for (std::size_t a = 0; a < all.size();) {
                std::size_t b = all.find(';', a);
                if (b == std::string::npos) b = all.size();
                const std::string one = all.substr(a, b - a);
                const std::size_t sp = one.find(' ');
                if (sp != std::string::npos) items.push_back({ one.substr(0, sp), one.substr(sp + 1) });
                a = b + 1;
            }
            if (!mk->install(items, err)) c.error = err;
            return;
        }
    }
    if (t == "extOverlayOrder") {
        // The overlays' order (plan 19, F1): ids separated by spaces, first keeps a cell.
        std::vector<std::string> ids;
        std::istringstream in(text(m, "ids"));
        for (std::string id; in >> id;) ids.push_back(id);
        if (auto* h = ex::Host::current(); !h || !h->setOverlayOrder(ids, err)) c.error = err.empty() ? "no extensions" : err;
        return;
    }
    if (t == "extOnOff") {
        // ⇨ ON AND OFF WITH A RESTART, like installing (S4): what starts is fixed at start.
        if (!ex::setSwitchedOff(extRoot(), text(m, "id"), text(m, "v") != "1", err)) { c.error = err; return; }
        ex::setOpenPage(extRoot(), "extensions");
        orc::requestRestart();
        return;
    }
    if (t == "extDrop") {
        // ⇨ DROPPED ON THE WINDOW (M8): the page sends the file in pieces, in order.
        // Kept as a file in .pending, then shown like one chosen in the dialog.
        const std::string id = text(m, "id");
        const int i = std::atoi(text(m, "i").c_str()), n = std::atoi(text(m, "n").c_str());
        if (i == 0) { c.extDropId = id; c.extDropNext = 0; c.extDropBytes.clear(); }
        if (id != c.extDropId || i != c.extDropNext || n < 1) { c.extDropId.clear(); c.extDropBytes.clear(); return; }
        bool ok = false;
        c.extDropBytes += orc::profile::base64Decode(text(m, "d"), ok);
        if (!ok || c.extDropBytes.size() > ex::PackLimits{}.totalBytes) {
            c.extDropId.clear(); c.extDropBytes.clear();
            c.error = "This file is too large for an extension.";
            return;
        }
        if (++c.extDropNext < n) return;
        const std::string path = extRoot() + "/.pending/" + ex::kDroppedPackage;
        std::error_code ec;
        std::filesystem::create_directories(extRoot() + "/.pending", ec);
        {
            std::ofstream f(path, std::ios::binary | std::ios::trunc);
            f.write(c.extDropBytes.data(), static_cast<std::streamsize>(c.extDropBytes.size()));
        }
        c.extDropId.clear(); c.extDropBytes.clear();
        extPackageChosen(path, c, text(m, "name"));
        return;
    }
    if (t == "extFileCancel") { c.extFilePath.clear(); c.extFileSha.clear(); c.extFileJson.clear(); return; }
    if (t == "extFileInstall") {
        if (c.extFilePath.empty()) return;
        const std::string bytes = readPackageFile(c.extFilePath, err);
        // ⛔ The file the page showed, not one put in its place since.
        if (err.empty() && ex::sha256Hex(bytes) != c.extFileSha) err = "The file changed since it was checked. Choose it again.";
        std::string id;
        if (err.empty() && ex::stageInstall(extRoot(), bytes, "file", orc::version(), id, err)) {
            ex::setOpenPage(extRoot(), "ext:" + id);
            c.extFilePath.clear(); c.extFileSha.clear(); c.extFileJson.clear();
            orc::requestRestart();
            return;
        }
        c.error = err;
        return;
    }
    if (t == "extRemove") {
        const std::string id = text(m, "id");
        if (!ex::stageRemove(extRoot(), id, text(m, "keep") == "1", err)) { c.error = err; return; }
        ex::setOpenPage(extRoot(), "extensions");
        orc::requestRestart();
        return;
    }
    ex::Extension* x = h ? h->find(text(m, "id")) : nullptr;
    if (!x) return;
    const std::string k = text(m, "k");
    if (t == "extSet")         { if (!x->setSetting(k, text(m, "v"), err)) c.error = err; }
    else if (t == "extAccept") { if (!x->acceptProposal(k, err)) c.error = err; }
    else if (t == "extButton") x->pressButton(k);
    else if (t == "extAllow")  { if (!h->allow(x->manifest().id, err)) c.error = err; }
    else if (t == "extImport" && x->privileged()) {
        // ⇨ "IMPORT FROM REAPER" on the pages of the extensions ORC brings along
        // (plan section 15): Rea-Sixty's values into ORC's files, then each of them
        // reads them again.
        c.importResult = std::to_string(orc::modes::importFromReaper()) + " values imported";
        h->postEventAll("modes");
    }
}

} // namespace

std::vector<std::string> rmeActions()
{
    std::vector<std::string> out;
    // The TotalMix builtins and the ones ORC registers itself (Surface::start):
    // Sleep, the brightness steps, the media keys. One rule with the manual's dump.
    for (const auto& n : bnd::builtinNames())
        if (orc::offersAction(n)) out.push_back(n);
    std::sort(out.begin(), out.end(), [](const std::string& a, const std::string& b) {
        return bnd::builtinDisplayName(a) < bnd::builtinDisplayName(b);
    });
    return out;
}

void profileExportChosen(const std::string& path, Context& c)
{
    std::string err;
    c.profilePending.clear();
    if (!orc::profile::exportTo(path, err)) { c.error = err; return; }
    c.profileResult = "Saved " + std::filesystem::path(path).filename().string() + ".";
}

void profileImportChosen(const std::string& path, Context& c)
{
    orc::profile::Info info;
    std::string err;
    c.profilePending.clear();
    if (!orc::profile::check(path, info, err)) { c.error = err; return; }
    c.profilePending = path;
    c.profileResult = "From ORC " + info.orc + (info.created.empty() ? std::string() : ", " + info.created) + ".";
}

void extPackageChosen(const std::string& path, Context& c, const std::string& shownName)
{
    namespace ex = orc::ext;
    c.extFilePath.clear(); c.extFileSha.clear(); c.extFileJson.clear();
    std::string err;
    const std::string bytes = readPackageFile(path, err);
    if (!err.empty()) { c.error = err; return; }
    ex::PackageInfo info;
    if (!ex::inspectPackage(bytes, extRoot(), orc::version(), info, err)) {
        c.error = "ORC cannot install this file: " + err;
        return;
    }
    const ex::Manifest& mf = info.manifest;
    c.extFilePath = path;
    c.extFileSha  = info.sha256;
    const std::string shown = shownName.empty() ? std::filesystem::path(path).filename().string() : shownName;
    c.extFileJson = "{\"file\":" + jstr(shown) + ",\"id\":" + jstr(mf.id)
                  + ",\"name\":" + jstr(mf.name) + ",\"version\":" + jstr(mf.version)
                  + ",\"author\":" + jstr(mf.author) + ",\"licence\":" + jstr(mf.license)
                  + ",\"repo\":" + jstr(mf.repo) + ",\"installed\":" + jstr(info.installed)
                  + ",\"surfaces\":" + arr(mf.surfaces, [](const std::string& s) { return jstr(s); })
                  + ",\"perms\":" + arr(info.words, [](const std::string& w) { return jstr(w); }) + "}";
}

void logoChosen(const std::string& path, Context& c)
{
    std::string err;
    const std::string name = ph::importLogo(path, err);
    if (name.empty()) { c.error = err; return; }
    ph::Settings s = ph::server().settings();
    s.logo = name;
    ++c.logoStamp;   // same name, new picture: draw it again
    storeMoreme(c, s, ph::server().pin());
}

#if defined(_WIN32)
namespace {

const std::vector<winusb::Device> kUsbDevices = {
    { "VID_31E9&PID_0025", "UF1" },
    { "VID_31E9&PID_0021", "UF8" },
    { "VID_31E9&PID_0023", "UC1" },   // ORC DAW Bridge plan, block U (Frank U3, 04.12.2026)
};

// A walk over the USB tree: every few seconds, and at once after anything happened.
std::string usbJson(const Context& c)
{
    const int job = winusb::jobState();
    if (job == 2) {
        c.usbMessage = winusb::jobMessage();
        winusb::jobClear();
        c.usbStateAt = 0;
    } else if (job == 1) {
        c.usbMessage = winusb::jobMessage();
    }
    const long long now = std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
    if (c.usbState.empty() || c.usbStateAt == 0 || now - c.usbStateAt >= 3) {
        c.usbStateAt = now;
        std::string list;
        for (const winusb::DeviceState& d : winusb::status(kUsbDevices)) {
            if (!list.empty()) list += ",";
            list += "{\"n\":" + jstr(d.name) + ",\"s\":"
                  + jstr(!d.connected ? "not connected"
                         : d.ready ? "ready"
                         : d.service.empty() ? "no driver" : "needs the driver, on " + d.service)
                  + ",\"ok\":" + jbool(d.ready) + "}";
        }
        c.usbState = "[" + list + "]";
    }
    return "{\"devices\":" + c.usbState + ",\"busy\":" + jbool(job == 1) + ",\"msg\":" + jstr(c.usbMessage) + "}";
}

} // namespace
#endif

void apply(const std::string& json, Context& c)
{
    wdl_json_parser jp;
    const wdl_json_element* m = jp.parse(json.c_str(), static_cast<int>(json.size()));
    JsonTreeGuard guard{jp, m};
    if (!m || !m->is_object()) return;
    const std::string t = text(m, "t");
    const std::string v = text(m, "v");
    c.error.clear();
    const auto starts = [&](const char* p) { return t.rfind(p, 0) == 0; };

    if (t == "rme")        applyRme(m, c);
    else if (t == "ask")   rme::manager().refresh();
    else if (starts("dawProf") || starts("dawKey")) applyDawProfile(t, m, c);
    else if (starts("ext")) applyExt(t, m, c);
#if defined(_WIN32)
    else if (t == "usbInstall") {
        // ORC binds what it can use. The UC1 stays with SSL 360.
        std::string err;
        if (!winusb::install(kUsbDevices, &err)) c.usbMessage = "Driver install could not start: " + err;
        c.usbStateAt = 0;
    }
    else if (t == "usbRemove") {
        std::string err;
        if (!winusb::uninstall(&err)) c.usbMessage = "Driver uninstall could not start: " + err;
        c.usbStateAt = 0;
    }
    else if (t == "usbRefresh") c.usbStateAt = 0;
#endif
    else if (t == "login") { if (c.host.setLogin && c.loginAvailable) c.host.setLogin(v == "1"); }
    else if (t == "pot") {
        const int i = std::atoi(text(m, "i").c_str());
        if (i < 0 || i >= rme::Config::kVpotSlots) return;
        if (text(m, "f") == "target") editRme(c, [&](rme::Config& x) { x.vpots[i].target = v; });
        else {
            const bool known = std::any_of(std::begin(kPushes), std::end(kPushes),
                                           [&](const PushChoice& p) { return v == p.value; });
            if (known) editRme(c, [&](rme::Config& x) { x.vpots[i].push = v; });
        }
    }
    else if (t == "submixKey") {
        const int i = std::atoi(text(m, "i").c_str());
        if (i >= 0 && i < rme::Config::kUf8SubmixKeys)
            editRme(c, [&](rme::Config& x) { x.uf8SubmixKeys[i] = v; });
    }
    else if (t == "submixLed") {
        const int i = std::atoi(text(m, "i").c_str());
        const bool active = flag(m, "active");
        if (i >= 0 && i < rme::Config::kUf8SubmixKeys)
            editRme(c, [&](rme::Config& x) {
                uint8_t rgb[3]; bnd::Brightness bri;
                keyColourOut(x.uf8SubmixLeds[i], active, rgb, bri);
                ledFromEntry(std::atoi(v.c_str()), active, rgb, bri);
                keyColourIn(x.uf8SubmixLeds[i], active, rgb, bri);
            });
    }
    else if (t == "colour") {
        const int i = std::atoi(text(m, "i").c_str());
        const int e = std::atoi(v.c_str());
        if (i >= 0 && i < 9 && e >= 0 && e < 16) editRme(c, [&](rme::Config& x) { x.colourMap[i] = e; });
    }
    else if (t == "keyAction" || t == "keyLed") applyKey(t, m);
    else if (starts("sk"))   applySoftKey(t, m);
    else if (t == "import") {
        c.importResult = std::to_string(orc::modes::importFromReaper()) + " values imported";
    }
    else if (starts("obs"))  applyObs(t, m, c);
    else if (starts("dyna") || starts("preset")) applyDyna(t, m);
    else if (starts("hue"))  applyHue(t, m);
    else if (t == "chooseLogo") { if (c.host.chooseLogo) c.host.chooseLogo(); }
    else if (t == "profileExport") { if (c.host.chooseProfileExport) c.host.chooseProfileExport(); }
    else if (t == "profileImport") { if (c.host.chooseProfileImport) c.host.chooseProfileImport(); }
    else if (t == "profileCancel") { c.profilePending.clear(); c.profileResult.clear(); }
    else if (t == "profileApply" && !c.profilePending.empty()) {
        std::string err;
        if (!orc::profile::stage(c.profilePending, err)) { c.error = err; return; }
        c.profilePending.clear();
        c.profileResult = "ORC restarts with the profile.";
        orc::requestRestart();
    }
    else if (starts("mm"))   applyMoreme(t, m, c);
}
// ⇨ THE SECOND REMOTE (RmeManager.h, setRoundSink; Frank 15.12.2026): while it
// sends no rounds, the surfaces' link asks itself and its meters pause.
static std::string roundsWarning(const rme::Manager& mgr)
{
    if (mgr.link() != rme::LinkState::Online) return {};
    const std::int64_t now = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
    const std::int64_t last = mgr.externalRoundMs();
    if (last && now - last < rme::Manager::kExternalRoundsMs) return {};
    const auto ps = orc::phones::server().settings();
    return "TotalMix' second remote (ports " + std::to_string(ps.sendPort) + "/" + std::to_string(ps.recvPort)
         + ") does not answer: the meters pause every 3 s. Set it up as for MoreMe.";
}


std::string stateJson(const Context& c)
{
    auto& mgr = rme::manager();
    const auto cfg = mgr.config();
    const auto st  = mgr.snapshot();
    const auto targets = targetChoices(st);
    const auto jogs    = jogChoices(st);
    const auto outs    = outputChoices(st);
    const auto actions = rmeActions();

    std::string linkText = orc::linkSummary();
    if (!linkText.empty()) linkText[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(linkText[0])));

    std::string o = "{\"t\":\"state\"";
    o += ",\"error\":" + jstr(c.error);
    o += std::string(",\"rme\":") + jbool(orc::kRme);   // Linux: no TotalMix, no MoreMe (OrcConfig.h)
    o += ",\"general\":{\"enabled\":" + std::string(jbool(cfg.enabled))
       + ",\"host\":" + jstr(cfg.host)
       + ",\"sendPort\":" + std::to_string(cfg.sendPort)
       + ",\"recvPort\":" + std::to_string(cfg.recvPort)
       + ",\"status\":" + jstr(linkText)
       + ",\"online\":" + jbool(mgr.link() == rme::LinkState::Online)
       + ",\"roundsErr\":" + jstr(roundsWarning(mgr))
       + ",\"loginAvailable\":" + jbool(c.loginAvailable)
#if defined(_WIN32)
       + ",\"loginHint\":" + jstr("Only for the installed ORC.")
#else
       + ",\"loginHint\":" + jstr("Only for the ORC in Applications.")
#endif
       + ",\"loginOn\":" + jbool(c.loginOn)
       + ",\"sleepEnabled\":" + jbool(cfg.sleepEnabled)
       + ",\"sleepMinutes\":" + std::to_string(cfg.sleepMinutes)
#if defined(_WIN32)
       + ",\"usb\":" + usbJson(c)
#endif
       + ",\"profile\":{\"result\":"
       + jstr(c.profileResult.empty() ? orc::profile::lastApplied() : c.profileResult)
       + ",\"pending\":" + jstr(c.profilePending.empty() ? std::string()
                                 : std::filesystem::path(c.profilePending).filename().string())
       + "}}";

    o += ",\"targets\":" + choicesJson(targets) + ",\"jogTargets\":" + choicesJson(jogs)
       + ",\"outputs\":" + choicesJson(outs);
    o += ",\"pushes\":" + arr(kPushes, [](const PushChoice& p) {
        return "{\"v\":" + jstr(p.value) + ",\"l\":" + jstr(p.title) + "}";
    });
    o += ",\"actions\":" + arr(actions, [](const std::string& a) {
        return "{\"a\":" + jstr(a) + ",\"l\":" + jstr(actionTitle(a)) + "}";
    });
    o += ",\"palette\":" + paletteJson();
    o += ",\"keys\":" + keysJson(actions) + ",\"transportCount\":" + std::to_string(kTransportCount);

    o += ",\"uf1\":{\"use\":" + std::string(jbool(cfg.uf1Enabled))
       + ",\"pots\":" + indexed(rme::Config::kVpotSlots, [&](int i) {
             return "{\"target\":" + specSelected(st, cfg.vpots[i].target, targets)
                  + ",\"push\":" + jstr(cfg.vpots[i].push) + "}";
         })
       + ",\"jogTarget\":" + specSelected(st, cfg.jogTarget, jogs)
       + ",\"jogStepDb\":" + jstr(jnum(cfg.jogStepDb))
       + ",\"vpotStepDb\":" + jstr(jnum(cfg.vpotStepDb))
       + ",\"speed\":" + jstr(jnum(cfg.uf1PotSpeed)) + "}";

    o += ",\"uf8\":{\"use\":" + std::string(jbool(cfg.uf8Enabled))
       + ",\"showMain\":" + jbool(cfg.uf8ShowMainOnChange)
       + ",\"speed\":" + jstr(jnum(cfg.uf8PotSpeed))
       + ",\"submix\":" + indexed(rme::Config::kUf8SubmixKeys, [&](int i) {
             return specSelected(st, cfg.uf8SubmixKeys[i], outs);
         })
       + ",\"submixLed\":" + indexed(rme::Config::kUf8SubmixKeys, [&](int i) {
             uint8_t rgb[3]; bnd::Brightness bri;
             keyColourOut(cfg.uf8SubmixLeds[i], true, rgb, bri);
             const std::string on = ledSelected(rgb, bri);
             keyColourOut(cfg.uf8SubmixLeds[i], false, rgb, bri);
             return "{\"on\":" + on + ",\"off\":" + ledSelected(rgb, bri) + "}";
         }) + "}";

    o += ",\"uc1\":{\"use\":" + std::string(jbool(cfg.uc1Enabled)) + "}";

    o += ",\"banks\":" + softKeysJson(st, outs, actions);

    // ⇨ THE DAW BRIDGE: on, the port, whether it listens, and who is on each slot.
    // Not sent before ORC ships it (DawBridge.h, kShipped): no "daw", no page.
    if (orc::daw::kShipped) {
        auto& srv = orc::daw::server();
        auto& br  = orc::daw::bridge();
        std::string status;
        if (!cfg.dawEnabled)         status = "Off";
        else if (!cfg.uf8Enabled)    status = "Needs the UF8 (UF8 page)";
        else if (srv.running())      status = "Listening on 127.0.0.1:" + std::to_string(srv.port());
        else if (!srv.lastError().empty()) status = "Not started: " + srv.lastError();
        else                         status = "Starting";
        const auto& mp = orc::daw::midiPorts();
        std::string profiles;
        for (const auto& n : orc::daw::profiles().list())
            profiles += std::string(profiles.empty() ? "" : ",") + jstr(n.name);
        o += ",\"daw\":{\"use\":" + std::string(jbool(cfg.dawEnabled))
           + ",\"midiErr\":" + jstr(mp.lastError())
           + ",\"profiles\":[" + profiles + "]"
           + ",\"port\":" + jstr(std::to_string(cfg.dawPort))
           + ",\"status\":" + jstr(status)
           + ",\"ok\":" + jbool(srv.running())
           + ",\"slots\":" + indexed(orc::daw::kSlots, [&](int i) {
                 const orc::daw::Slot s = br.snapshot(i);
                 std::string owns;
                 for (int f = 0; f < static_cast<int>(orc::daw::Field::Count); ++f)
                     if (s.owns & (1u << f))
                         owns += std::string(owns.empty() ? "" : ", ")
                               + orc::daw::fieldName(static_cast<orc::daw::Field>(f));
                 std::string who = s.connected ? (s.daw.empty() ? std::string("Connected") : s.daw) : std::string("Free");
                 if (s.connected && !s.ver.empty()) who += " " + s.ver;
                 // The slot's settings and its MIDI port (DawMidi.h).
                 const rme::Config::DawSlot& ds = cfg.dawSlots[static_cast<size_t>(i)];
                 // The dialect is the profile's (DawProfiles.h).
                 const auto prof = orc::daw::findProfile(ds.profile);
                 const bool hui = (prof ? prof->dialect : ds.dialect) == "hui";
                 const std::string port = !ds.on ? std::string("Off")
                                        : mp.open(i) ? orc::daw::portName(i) + (hui ? " (HUI)" : " (Mackie Control)")
                                        : cfg.dawEnabled ? std::string("Not open") : std::string("Bridge off");
                 return "{\"who\":" + jstr(who)
                      + ",\"use\":" + jbool(ds.on)
                      + ",\"profile\":" + jstr(ds.profile)
                      + ",\"dialect\":" + jstr(hui ? "HUI" : "MCU")
                      + ",\"port\":" + jstr(port) + ",\"portOk\":" + jbool(mp.open(i))
                      + ",\"on\":" + jbool(s.connected)
                      + ",\"active\":" + jbool(s.connected && br.active() == i)
                      + ",\"owns\":" + jstr(s.connected ? owns : std::string())
                      + ",\"err\":" + jstr(s.dropped ? std::to_string(s.dropped) + " dropped, " + s.lastError
                                                         : s.lastError) + "}";
             }) + "}";
        o += ",\"dawKeys\":" + dawKeysJson();
    }

    // ⇨ THE EXTENSIONS: not sent before ORC ships them (ExtHost.h, kShipped).
    if (orc::ext::kShipped && orc::ext::Host::current()) {
        // The UF8's LAYER keys (Frank 17.12.2026): the six places and what may go
        // there. An id no longer installed is still sent, so the page shows it.
        o += ",\"layerKeys\":" + indexed(rme::Config::kLayerKeys, [&](int i) {
            return jstr(cfg.layerKeys[static_cast<size_t>(i)]);
        });
        {
            std::string ch = "{\"v\":\"\",\"l\":\"Nothing\"},{\"v\":\"ground\",\"l\":"
                           + jstr(orc::kRme ? "TotalMix / DAW" : "DAW") + "}";
            if (orc::daw::kShipped) ch += ",{\"v\":\"daw_next\",\"l\":\"Next DAW slot\"}";
            for (const auto& link : orc::ext::Host::current()->uf8Faces())
                ch += ",{\"v\":" + jstr(link->id()) + ",\"l\":" + jstr(link->name()) + "}";
            o += ",\"layerChoices\":[" + ch + "]";
        }
        o += ",\"ext\":" + extJson() + ",\"extDir\":" + jstr(orc::supportDir() + "/extensions");
        // The colours a colour field offers (orc.palette()), as Settings' swatches.
        o += ",\"extPalette\":" + arr(orc::ext::palette(), [](std::uint32_t c) {
            return jstr(hexColour(static_cast<uint8_t>(c >> 16), static_cast<uint8_t>(c >> 8), static_cast<uint8_t>(c)));
        });
        // An .orcext waiting for "Install and restart", and what waits for the next start.
        o += ",\"extFile\":" + (c.extFileJson.empty() ? std::string("null") : c.extFileJson);
        std::string pend;
        for (const auto& [id, action] : orc::ext::pending(extRoot()))
            pend += std::string(pend.empty() ? "" : ",") + jstr(id) + ":" + jstr(action);
        o += ",\"extPending\":{" + pend + "}";
        o += ",\"market\":" + marketJson();
        // M10: what an imported profile has and this computer has not.
        o += ",\"extWanted\":" + arr(orc::ext::profileWanted(extRoot()), [](const orc::ext::Wanted& w) {
            return "{\"id\":" + jstr(w.id) + ",\"version\":" + jstr(w.version) + ",\"origin\":" + jstr(w.origin) + "}";
        });
    }

    // Who wears a TotalMix colour: mixer channels only. The effects carry a
    // colour we set ourselves (RmeState, State::fx), not one from TotalMix.
    std::array<std::string, 9> wearers;
    for (int r = 0; r < rmeu::kMixerRowCount; ++r) {
        const auto row = static_cast<rmeu::Row>(r);
        for (int ch : rmeu::visibleChannels(st, row)) {
            const auto* cc = rmeu::channelOf(st, row, ch);
            if (!cc) continue;
            const int idx = cc->colour < 0 ? 0 : (cc->colour > 8 ? 8 : cc->colour);
            auto& w = wearers[static_cast<size_t>(idx)];
            if (w.size() > 48) continue;
            if (!w.empty()) w += ", ";
            w += rmeu::displayName(st, row, ch);
        }
    }
    o += ",\"colours\":" + indexed(9, [&](int i) {
        // ⇨ TotalMix' own word for the number, from RmeUf1::colourName.
        std::string name = rmeu::colourName(i);
        if (!name.empty()) name[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(name[0])));
        const int cur = cfg.colourMap[i] < 0 ? 0 : (cfg.colourMap[i] > 15 ? 15 : cfg.colourMap[i]);
        const bool known = cur == 0 || uf8::paletteSwatch(static_cast<uint8_t>(cur)).has_value();
        return "{\"n\":" + jstr(name) + ",\"v\":" + (known ? std::to_string(cur) : std::string("null"))
             + ",\"w\":" + jstr(wearers[static_cast<size_t>(i)]) + "}";
    });

    // OBS. ⛔ The password never comes back to the page, only whether there is one.
    {
        auto& om = reasixty::obs::manager();
        const auto oc = om.config();
        std::string line = om.status();
        o += ",\"obs\":{\"enabled\":" + std::string(jbool(oc.enabled)) + ",\"host\":" + jstr(oc.host)
           + ",\"port\":" + std::to_string(oc.port) + ",\"hasPassword\":" + jbool(!om.password().empty())
           + ",\"status\":" + jstr(line.empty() ? std::string("off") : line) + "}";
    }
    // DynaMount
    {
        auto& dm = dyna::manager();
        int palCount = 0;
        const uf8::PaletteRgb* pal = uf8::selPaletteRgb(&palCount);
        o += ",\"dyna\":{\"fillRight\":" + std::string(jbool(dm.fillDir() == dyna::FillDir::Right))
           + ",\"swatches\":" + indexed(palCount, [&](int k) { return jstr(hexColour(pal[k].r, pal[k].g, pal[k].b)); })
           + ",\"mounts\":" + indexed(dyna::kMaxMounts, [&](int i) {
                 const auto in = dm.info(i);
                 return "{\"on\":" + std::string(jbool(in.enabled)) + ",\"name\":" + jstr(in.name)
                      + ",\"ip\":" + jstr(in.ip) + ",\"colour\":" + std::to_string(in.color)
                      + ",\"status\":" + jstr(in.online ? std::string(dyna::protoName(in.proto))
                                                        : std::string(in.enabled ? "offline" : "--")) + "}";
             })
           + ",\"presets\":" + indexed(dyna::DynaMountManager::kMaxPresets, [&](int k) {
                 const auto p = dm.preset(k);
                 return "{\"name\":" + jstr(p.name) + ",\"stands\":"
                      + jstr(p.defined() ? std::to_string(p.pos.size()) : std::string("--")) + "}";
             }) + "}";
    }
    // Hue
    {
        auto& hm = hue::manager();
        const auto lights = hm.lights();
        const auto groups = hm.groups();
        const auto scenes = hm.scenes();
        std::string tg = "[{\"v\":\"\",\"l\":\"(none)\"}";
        for (const auto& L : lights) tg += ",{\"v\":" + jstr("L" + L.id) + ",\"l\":" + jstr(L.name) + "}";
        for (const auto& g : groups)
            if (!g.groupedLightId.empty())
                tg += ",{\"v\":" + jstr("G" + g.groupedLightId) + ",\"l\":"
                    + jstr(std::string(g.isZone ? "Zone > " : "Room > ") + g.name) + "}";
        tg += "]";
        std::string sc = "[{\"v\":\"\",\"l\":\"(none)\"}";
        for (const auto& s : scenes)
            sc += ",{\"v\":" + jstr(s.id) + ",\"l\":" + jstr(hue::sceneMenuLabel(s, groups)) + "}";
        sc += "]";
        const hue::Controls ctl = hm.controls();
        o += ",\"hue\":{\"status\":" + jstr(hm.statusLine()) + ",\"ip\":" + jstr(hm.bridgeIp())
           + ",\"fillRight\":" + jbool(hm.fillDir() == hue::HueManager::FillDir::Right)
           + ",\"targets\":" + tg + ",\"scenes\":" + sc
           + ",\"slots\":" + indexed(hue::kMaxSlots, [&](int i) {
                 const hue::SlotConfig s = hm.slot(i);
                 const char* pre = s.kind == hue::TargetKind::Light ? "L" : s.kind == hue::TargetKind::Group ? "G" : "";
                 const std::string val = *pre && !s.rid.empty() ? pre + s.rid : std::string();
                 return "{\"on\":" + std::string(jbool(s.enabled)) + ",\"label\":" + jstr(s.label)
                      + ",\"target\":" + jstr(val) + "}";
             })
           + ",\"sceneSlots\":" + indexed(hue::kMaxScenes, [&](int i) {
                 const hue::SceneSlot s = hm.sceneSlot(i);
                 return "{\"id\":" + jstr(s.id) + ",\"label\":" + jstr(s.label) + "}";
             })
           + ",\"pot\":" + std::to_string(static_cast<int>(ctl.pot))
           + ",\"potFlip\":" + std::to_string(static_cast<int>(ctl.potFlip)) + "}";
    }
    o += ",\"importResult\":" + jstr(c.importResult);
    // MoreMe
    {
        const ph::Settings s = ph::server().settings();
        const ph::Status   ms = ph::server().status();
        const bool serving = s.enabled && ms.listening;
        o += ",\"moreme\":{\"enabled\":" + std::string(jbool(s.enabled))
           + ",\"address\":" + jstr(serving ? ph::pageAddress(s.webPort) : std::string())
           + ",\"pin\":" + jstr(ph::server().pin())
           + ",\"webPort\":" + std::to_string(s.webPort)
           + ",\"sendPort\":" + std::to_string(s.sendPort)
           + ",\"recvPort\":" + std::to_string(s.recvPort)
           + ",\"status\":" + jstr(ph::summary(ms))
           + ",\"good\":" + jbool(serving && ms.tmSeen)
           + ",\"studio\":" + jstr(s.studio)
           + ",\"logoStamp\":" + std::to_string(c.logoStamp)
           + ",\"desk\":" + jstr(serving ? "http://127.0.0.1:" + std::to_string(s.webPort) + "/desk?embed=1"
                                         : std::string())
           + "}";
    }
    return o + "}";
}

} // namespace orc::settings
