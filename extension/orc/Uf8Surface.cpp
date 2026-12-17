#include "Uf8Surface.h"

#include "Bindings.h"
#include "OrcActions.h"
#include "OrcMedia.h"
#include "Brightness.h"
#include "DawBridge.h"
#include "ExtHost.h"
#include "ExtUf8Face.h"
#include "OrcConfig.h"
#include "OrcKeyboard.h"
#include "OrcLog.h"
#include "Protocol.h"
#include "Uf1SoftKeys.h"
#include "Uf8Fader.h"
#include "Uf8Strips.h"

#include <algorithm>
#include <cstdio>

namespace rme  = reasixty::rme;
namespace rmeu = reasixty::rme::uf1;
namespace rmei = reasixty::rme::input;
namespace u8s  = reasixty::rme::uf8side;

namespace orc {

namespace {

using namespace uf8key;   // the button ids, Uf8Faces.h

// Release held this long counts as touched still (RmeFace, the UF1 side-car).
constexpr std::int64_t kTouchHoldMs = 150;
constexpr int kPages = 6;   // V-POT, 1-5

// ⇨ THE KEYS THE USER BINDS (Frank 29.10.2026): QUICK 1-3, NAV / NUDGE / FOCUS,
// NORM / REC / AUTO. Each runs what the Soft Keys page puts on it, through the
// bindings engine, in every mode. Sleep on QUICK 1 from the factory.
constexpr std::uint8_t kQuick1 = 0x43, kQuick2 = 0x44, kQuick3 = 0x45;
constexpr std::uint8_t kSelNorm = 0x70, kSelRec = 0x71, kSelAuto = 0x72;
constexpr std::uint8_t kNav = 0x73, kNudge = 0x74, kFocus = 0x75;
struct UserKey { std::uint8_t id; uf8::Uf8GlobalLed led; };
constexpr UserKey kUserKeys[Uf8Surface::kUserKeyCount] = {
    { kQuick1,  uf8::Uf8GlobalLed::Quick1 }, { kQuick2, uf8::Uf8GlobalLed::Quick2 },
    { kQuick3,  uf8::Uf8GlobalLed::Quick3 },
    { kNav,     uf8::Uf8GlobalLed::Nav },    { kNudge,  uf8::Uf8GlobalLed::Nudge },
    { kFocus,   uf8::Uf8GlobalLed::Focus },
    { kSelNorm, uf8::Uf8GlobalLed::Norm },   { kSelRec, uf8::Uf8GlobalLed::Rec },
    { kSelAuto, uf8::Uf8GlobalLed::Auto },
};

// What ORC can run: a builtin it registered (TotalMix, sleep, the modifiers, the
// media keys). The one rule, shared with the UF1's transport lamps (OrcActions.h).
const uf8::bindings::ActionSlot* orcSlot(const uf8::bindings::Binding& bd, int mod)
{
    return orc::runsSlot(bd, mod);
}

} // namespace

Uf8Surface::Uf8Surface(rmei::State& in, std::atomic<int>& scBank,
                       surfsleep::Clock& sleep, std::atomic<bool>& settings,
                       const std::atomic<bool>& settingsShown)
    : in_(in), scBank_(scBank), sleep_(sleep), settings_(settings), settingsShown_(settingsShown),
      ctx_{ in_, scBank_, side_, flip_, fineHeld_,
            [this] { return shiftNow_(); }, [this] { return nowMs_(); }, kFineFactor }
{
    faces_[static_cast<size_t>(Mode::TotalMix)] = makeTotalMixFace(ctx_);
    faces_[static_cast<size_t>(Mode::Hue)]      = makeHueFace(ctx_);
    faces_[static_cast<size_t>(Mode::Dyna)]     = makeDynaFace(ctx_);
    faces_[static_cast<size_t>(Mode::Daw)]      = makeDawFace(ctx_);
    if (auto* host = ext::Host::current()) {
        for (auto& link : host->uf8Faces()) {
            extIds_.push_back(link->id());
            extAlive_.push_back([link] { return link->alive(); });
            extFaces_.push_back(makeExtensionFace(link));
        }
        overlays_ = host->uf8Overlays();
    }
    resetCache_();
    dev_.setRawInputHandler([this](const std::uint8_t* d, std::size_t n) { onRaw_(d, n); });
}

Uf8Surface::~Uf8Surface() { close(); }

std::int64_t Uf8Surface::nowMs_() const
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}

void Uf8Surface::close()
{
    if (dev_.isOpen()) dev_.close();
    std::lock_guard<std::mutex> lk(mu_);
    st_.open = false;
    st_.serial.clear();
}

Uf8Status Uf8Surface::status() const
{
    std::lock_guard<std::mutex> lk(mu_);
    return st_;
}

void Uf8Surface::resetCache_()
{
    for (int s = 0; s < 8; ++s) {
        cUpper_[s].assign(1, '\x01'); cCs_[s].assign(1, '\x01'); cChan_[s].assign(1, '\x01');
        cFt_[s].assign(1, '\x01');    cFu_[s].assign(1, '\x01'); cVl_[s].assign(1, '\x01');
        cSl_[s].assign(1, '\x01');
        cTop_[s] = -1; cSel_[s] = -1; cCut_[s] = -1; cSolo_[s] = -1;
        cPb_[s] = 0xFFFF;
        cColour_[s] = -1;
        engaged_[s].store(false);
    }
    ringInit_ = false;
    cVu_.fill(0xFF);
    cSelMask_ = -1;
    cLed_.fill(-1);
    cUser_.fill(-1);
    if (cChanLed_ != -1) cChanLed_ = -2;   // sent once: send again, whatever it is now
}

void Uf8Surface::send_(const u8s::Writes& w)
{
    auto& mgr = rme::manager();
    for (const auto& [addr, val] : w) mgr.send(addr, val);
}

int Uf8Surface::layerMode_(int which) const
{
    return static_cast<int>(which == 0 ? Mode::Hue : Mode::Dyna);
}

void Uf8Surface::setLayerKeys(const std::array<std::string, 6>& keys)
{
    std::lock_guard<std::mutex> lk(layerMu_);
    layerKeys_ = keys;
}

int Uf8Surface::layerPlace_(int key, bool shift) const
{
    if (!shift) return key;
    std::lock_guard<std::mutex> lk(layerMu_);
    return layerKeys_[static_cast<size_t>(key + 3)].empty() ? key : key + 3;
}

int Uf8Surface::layerTarget_(int place) const
{
    std::string what;
    {
        std::lock_guard<std::mutex> lk(layerMu_);
        what = layerKeys_[static_cast<size_t>(place)];
    }
    if (what.empty()) return kLayerNone;
    // TotalMix, or (Linux, no TotalMix) the DAW; picked again it goes to the
    // ground state, the DAW while one is connected (as LAYER 1 always did).
    if (what == "ground") return static_cast<int>(orc::kRme ? Mode::TotalMix : Mode::Daw);
    if (what == "daw_next") return kLayerDawNext;
    for (size_t i = 0; i < extIds_.size(); ++i)
        if (extIds_[i] == what) return extAlive_[i]() ? kExtBase + static_cast<int>(i) : kLayerNone;
    return kLayerNone;   // not installed, or no UF8 face
}

void Uf8Surface::layerPress_(int key)
{
    if (!ext::kShipped) {   // a build without extensions: as in ORC 1.8
        if (key == 0) {
            if (shiftNow_() && daw::bridge().anyConnected()) {
                if (modeNow_() == static_cast<int>(Mode::Daw)) daw::bridge().cycle();
                else                                           mode_.store(kGround);
                return;
            }
            setMode_(static_cast<int>(orc::kRme ? Mode::TotalMix : Mode::Daw));
        } else {
            setMode_(layerMode_(key - 1));
        }
        return;
    }
    const int t = layerTarget_(layerPlace_(key, shiftNow_()));
    if (t == kLayerNone) return;
    if (t == kLayerDawNext) {
        // ⇨ THE NEXT DAW SLOT (Frank, F12, 04.12.2026). From a side-car it first
        // brings the DAW back, on the slot it was on. No DAW: TotalMix.
        if (daw::bridge().anyConnected()) {
            if (modeNow_() == static_cast<int>(Mode::Daw)) daw::bridge().cycle();
            else                                           mode_.store(kGround);
        } else {
            setMode_(static_cast<int>(orc::kRme ? Mode::TotalMix : Mode::Daw));
        }
        return;
    }
    setMode_(t);
}

int Uf8Surface::layerLamp_(int key, int mode) const
{
    if (!ext::kShipped) {
        if (key == 0) return mode == 0 ? 2 : 1;
        return mode == layerMode_(key - 1) ? 2 : 1;
    }
    // Lit while one of its two places shows, dim while one does something, else dark.
    int lamp = 0;
    for (const int place : { layerPlace_(key, false), layerPlace_(key, true) }) {
        const int t = layerTarget_(place);
        if (t == kLayerNone) continue;
        const bool shows = t == kLayerDawNext ? mode == static_cast<int>(Mode::Daw) : mode == t;
        if ((shows ? 2 : 1) > lamp) lamp = shows ? 2 : 1;   // no std::max: the MSVC macro trap
    }
    return lamp;
}

int Uf8Surface::modeNow_() const
{
    const int m = mode_.load();
    if (m >= kExtBase) {
        // LP6: an extension that stopped leaves the ground state behind.
        const auto i = static_cast<size_t>(m - kExtBase);
        if (i < extFaces_.size() && extAlive_[i]()) return m;
    } else if (m != kGround) {
        return m;
    }
    // Without TotalMix (Linux, OrcConfig.h kRme) the ground is always the DAW.
    return static_cast<int>(daw::bridge().anyConnected() || !orc::kRme ? Mode::Daw : Mode::TotalMix);
}

void Uf8Surface::setMode_(int m)
{
    const int cur = modeNow_();
    // The same key again: back to the ground state (the DAW while one is
    // connected, TotalMix otherwise; plan 2.2 and DAW Bridge plan section 5).
    const int next = (m == cur) ? kGround : m;
    if (next == mode_.load()) return;
    mode_.store(next);
    if (modeNow_() == cur) return;   // TotalMix picked while it is the ground: nothing moves
    face_().leave();
    side_.chanView.store(false);
    // ⛔ THE EDGE REPAINTS EVERYTHING: both painters dedup against what they
    // believe the device shows, so leaving one mode without this would leave its
    // text on the glass (the Hue lesson of 27.08.2026).
    repaint_.store(true);
}

// ── open, retry, paint ───────────────────────────────────────────────────────

void Uf8Surface::off()
{
    if (dev_.isOpen()) {
        dev_.close();
        orc::logLine("ORC: UF8 switched off in the settings\n");
        std::fflush(stdout);
    }
    std::lock_guard<std::mutex> lk(mu_);
    st_.open = false;
    st_.serial.clear();
    st_.error.clear();
    st_.off = true;
}

void Uf8Surface::tick(bool yielding)
{
    {
        std::lock_guard<std::mutex> lk(mu_);
        st_.off = false;
    }
    if (yielding) {
        if (dev_.isOpen()) {
            dev_.close();
            orc::logLine("ORC: UF8 handed over to REAPER\n");
            std::fflush(stdout);
        }
        std::lock_guard<std::mutex> lk(mu_);
        st_.open  = false;
        st_.serial.clear();
        st_.error = "handed over to REAPER";
        return;
    }
    if (dev_.isOpen() && dev_.needsReopen()) {
        orc::logLine("ORC: reopening the UF8\n");
        std::fflush(stdout);
        dev_.close();
        lastTry_ = {};
    }
    if (!dev_.isOpen()) {
        const auto now = std::chrono::steady_clock::now();
        if (now - lastTry_ < std::chrono::seconds(2)) return;
        lastTry_ = now;
        asm_.residual.clear();
        const bool ok = dev_.open();
        {
            std::lock_guard<std::mutex> lk(mu_);
            st_.open   = ok;
            st_.serial = ok ? dev_.serial() : std::string();
            st_.error  = ok ? std::string() : dev_.lastError();
        }
        if (!ok) {
            if (dev_.lastError() != lastErr_) {
                lastErr_ = dev_.lastError();
                orc::logLine("ORC: UF8 not open: %s\n", lastErr_.c_str());
                std::fflush(stdout);
            }
            return;
        }
        lastErr_.clear();
        orc::logLine("ORC: UF8 open, serial %s.\n", dev_.serial().c_str());
        std::fflush(stdout);
        // A device that just came up believes nothing we cached.
        resetCache_();
        repaint_.store(true);
        // Lit at the Brightness steps, or dark if the surfaces sleep.
        pushLight(sleep_.asleep.load(), led_.load(), lcd_.load());
    }
    paint_();
}

void Uf8Surface::pushLight(bool asleep, int led, int lcd)
{
    led_.store(brightness::clampLevel(led));
    lcd_.store(brightness::clampLevel(lcd));
    if (!dev_.isOpen()) return;
    for (auto& f : surfsleep::uf8Frames(asleep, brightness::kTable[led_.load()].uf8_led,
                                        brightness::kTable[lcd_.load()].uf8_lcd))
        dev_.send(std::move(f));
}

void Uf8Surface::paintLeds_()
{
    using G = uf8::Uf8GlobalLed;
    using S = uf8::GlobalLedState;
    // A lamp: state 0 dark, 1 dim, 2 bright, and its colour: an RGB, kTable for
    // the key's own table colour, kCue for the cue's yellow.
    constexpr std::int64_t kTable = kLampTable, kCue = kLampCue;
    using Lamp = Uf8Lamp;
    // The DAW and the extensions light none of the three: all dim, as "available".
    const int mode = modeNow_();
    // SEND/PLUG-IN, PAGE, BANK and whether PAN means anything: the face's.
    Uf8FaceLamps fl;
    face_().lamps(fl);
    const auto& sp = fl.sendPlugin;
    const u8s::PageLamps pl = fl.page, bl = fl.bank;
    Lamp bk[6];
    // V-POT / 1-5: the bank's own colours (Frank 23.11.2026), Active for the
    // bank showing, Inactive for another bank in use.
    for (int b = 0; b < 6 && fl.ownNav; ++b) bk[b] = fl.bankKey[static_cast<size_t>(b)];
    for (int b = 0; b < 6 && !fl.ownNav; ++b) {
        const int lamp = face_().bankKeyLamp(b);
        if (!lamp) continue;
        const uf8::bindings::SubBankLed led = uf8::bindings::getRmeBankLed(b);
        const bool on = (lamp == 2);
        const uf8::bindings::Brightness bri = on ? led.brightness : led.inactiveBrightness;
        const std::uint8_t* c = on ? led.color : led.inactiveColor;
        bk[b] = { bri == uf8::bindings::Brightness::Bright ? 2 : bri == uf8::bindings::Brightness::Dim ? 1 : 0,
                  (std::int64_t(c[0]) << 16) | (std::int64_t(c[1]) << 8) | std::int64_t(c[2]) };
    }
    // A key an overlay owns lights as the overlay says (plan 19, F1); otherwise a
    // face that owns the global keys (the DAW profile) says how they light.
    const auto ovMap = overMap();
    auto ov = [&](std::uint8_t id, Lamp dflt) {
        Lamp l;
        return overLamp(*ovMap, id, l) ? l : dflt;
    };
    auto own = [&](std::uint8_t id, Lamp dflt) {
        const int k = fl.key[id];
        return ov(id, k >= 0 ? Lamp{ k, fl.keyCol[id] } : dflt);
    };
    // The nav cross where it does something (TotalMix): all five dim white
    // (Frank 08.12.2026), dark where it does nothing.
    const Lamp nav = fl.navOffered ? Lamp{ 1, 0xFFFFFF } : Lamp{};
    const struct { G led; Lamp lamp; } want[] = {
        { G::Layer1,   { layerLamp_(0, mode) } },
        { G::Layer2,   { layerLamp_(1, mode) } },
        { G::Layer3,   { layerLamp_(2, mode) } },
        { G::Flip,     own(kFlip,   { flip_.load() ? 2 : 1 }) },
        { G::Plugin,   own(kPlugin, { side_.chanView.load() ? 2 : 1 }) },
        { G::Fine,     own(kFine,   { fineHeld_.load() ? 2 : 1 }) },
        { G::Pan,      own(kPan,    { !fl.panOffered ? 0 : side_.panOnPots.load() ? 2 : 1 }) },
        // Automation: only a DAW profile uses it, dark elsewhere. The nav cross:
        // the DAW profile's lamps, else `nav`.
        { G::AutoOff,   own(0x58, {}) }, { G::AutoRead,  own(0x59, {}) },
        { G::AutoWrite, own(0x5A, {}) }, { G::AutoTrim,  own(0x5B, {}) },
        { G::AutoLatch, own(0x5C, {}) }, { G::AutoTouch, own(0x5D, {}) },
        { G::ZoomUp,    own(kZoomUp, nav) },   { G::ZoomLeft,  own(kZoomLeft, nav) },
        { G::ZoomCenter, own(kZoomCenter, nav) }, { G::ZoomRight, own(kZoomRight, nav) },
        { G::ZoomDown,  own(kZoomDown, nav) },
        // 360: lit while the settings window it opens is showing.
        { G::Btn360,   { settingsShown_.load() ? 2 : 1 } },
        { G::VPotBank, ov(kVpotBank, bk[0]) },
        { G::Soft1,    ov(kVpotBank + 1, bk[1]) },
        { G::Soft2,    ov(kVpotBank + 2, bk[2]) },
        { G::Soft3,    ov(kVpotBank + 3, bk[3]) },
        { G::Soft4,    ov(kVpotBank + 4, bk[4]) },
        { G::Soft5,    ov(kVpotBank + 5, bk[5]) },
        // SEND/PLUG-IN: the submix keys, in TotalMix only.
        { G::SendPlugin1, ov(kSendPlugin1 + 0, sp[0]) }, { G::SendPlugin2, ov(kSendPlugin1 + 1, sp[1]) },
        { G::SendPlugin3, ov(kSendPlugin1 + 2, sp[2]) }, { G::SendPlugin4, ov(kSendPlugin1 + 3, sp[3]) },
        { G::SendPlugin5, ov(kSendPlugin1 + 4, sp[4]) }, { G::SendPlugin6, ov(kSendPlugin1 + 5, sp[5]) },
        { G::SendPlugin7, ov(kSendPlugin1 + 6, sp[6]) }, { G::SendPlugin8, ov(kSendPlugin1 + 7, sp[7]) },
        // PAGE ◄ ►: lit where they lead somewhere (Uf8Rme::pageLamps).
        { G::PageLeft,  ov(kPageLeft,  fl.ownNav ? fl.pageKey[0] : Lamp{ pl.left ? 2 : 0 }) },
        { G::PageRight, ov(kPageRight, fl.ownNav ? fl.pageKey[1] : Lamp{ pl.right ? 2 : 0 }) },
        { G::BankLeft,  ov(kBankLeft,  fl.ownNav ? fl.bankNav[0] : Lamp{ bl.left ? 2 : 0 }) },
        { G::BankRight, ov(kBankRight, fl.ownNav ? fl.bankNav[1] : Lamp{ bl.right ? 2 : 0 }) },
    };
    static_assert(std::size(want) == std::tuple_size<decltype(cLed_)>::value);
    for (size_t i = 0; i < std::size(want); ++i) {
        const Lamp& l = want[i].lamp;
        const std::int64_t key = (l.col + 3) * 4 + l.state;
        if (cLed_[i] == key) continue;
        cLed_[i] = key;
        const S s = l.state == 2 ? S::Bright : l.state == 1 ? S::Dim : S::Off;
        auto f = l.col == kCue   ? uf8::buildUf8GlobalLed(want[i].led, s, uf8::ledColourYellow())
               : l.col == kTable ? uf8::buildUf8GlobalLed(want[i].led, s)
               : uf8::buildUf8GlobalLed(want[i].led, s,
                                        uf8::ledColourForTrackRgb(static_cast<std::uint32_t>(l.col)));
        if (!f.ff38.empty())   dev_.send(std::move(f.ff38));
        if (!f.ff39.empty())   dev_.send(std::move(f.ff39));
        if (!f.legacy.empty()) dev_.send(std::move(f.legacy));
    }

    // ⇨ THE CHANNEL KEY (0x51): ORC never lit it before the extensions (F5, 17.12.2026).
    // A face that lights it (an extension, a DAW profile) does; once lit, it goes
    // dark again when another face takes over. Never sent, it stays the firmware's.
    {
        constexpr std::uint8_t kChannelKey = 0x51;
        Lamp ovl;
        const bool byOverlay = overLamp(*ovMap, kChannelKey, ovl);
        const int own = byOverlay ? ovl.state : fl.key[kChannelKey];
        if (own >= 0 || cChanLed_ != -1) {
            const Lamp l = byOverlay ? ovl : own >= 0 ? Lamp{ own, fl.keyCol[kChannelKey] } : Lamp{};
            const std::int64_t key = (l.col + 3) * 4 + l.state;
            if (cChanLed_ != key) {
                cChanLed_ = key;
                const S s = l.state == 2 ? S::Bright : l.state == 1 ? S::Dim : S::Off;
                auto f = l.col == kTable ? uf8::buildUf8GlobalLed(G::Channel, s)
                       : uf8::buildUf8GlobalLed(G::Channel, s, uf8::ledColourForTrackRgb(static_cast<std::uint32_t>(l.col)));
                if (!f.ff38.empty())   dev_.send(std::move(f.ff38));
                if (!f.ff39.empty())   dev_.send(std::move(f.ff39));
                if (!f.legacy.empty()) dev_.send(std::move(f.legacy));
            }
        }
    }

    // The user's keys: the binding's colours, active bright, otherwise dim, dark
    // when ORC runs nothing there (as the UF1's transport keys, Surface.cpp).
    namespace bnd = uf8::bindings;
    const int layer = bnd::getActiveLayer();
    const int mod   = static_cast<int>(bnd::currentModifierSnapshot());
    for (int i = 0; i < kUserKeyCount; ++i) {
        const auto& u = kUserKeys[i];
        const bnd::Binding bd = bnd::getBinding(layer, bnd::fromUf8DeviceId(u.id));
        std::int64_t want = 0;
        S state = S::Off;
        std::uint32_t rgb = 0;
        const int ownLamp = fl.key[u.id];
        Lamp ovl;
        if (!runsShow_(u.id) && overLamp(*ovMap, u.id, ovl)) {
            // An overlay's key (plan 19, F1): its lamp, in its colour or white.
            state = ovl.state == 2 ? S::Bright : ovl.state == 1 ? S::Dim : S::Off;
            rgb = ovl.col >= 0 ? static_cast<std::uint32_t>(ovl.col) : 0xFFFFFFu;
        } else if (ownLamp >= 0) {
            // The DAW profile's key: its lamp in white, as the global keys. An
            // extension's in its own colour, if it gave one.
            state = ownLamp == 2 ? S::Bright : ownLamp == 1 ? S::Dim : S::Off;
            rgb = fl.keyCol[u.id] >= 0 ? static_cast<std::uint32_t>(fl.keyCol[u.id]) : 0xFFFFFFu;
        } else if (const bnd::ActionSlot* sl = orcSlot(bd, mod)) {
            const bool on = bnd::bindingHasActiveSlotForSet(bd, mod);
            rgb = uf1sk::bindingLedColour(bd, *sl, on);
            if (rgb) state = on ? S::Bright : S::Dim;
        }
        want = (static_cast<std::int64_t>(state) << 32) | rgb;
        if (cUser_[static_cast<size_t>(i)] == want) continue;
        cUser_[static_cast<size_t>(i)] = want;
        auto f = state == S::Off ? uf8::buildUf8GlobalLed(u.led, S::Off)
                                 : uf8::buildUf8GlobalLed(u.led, state, uf8::ledColourForTrackRgb(rgb));
        if (!f.ff38.empty())   dev_.send(std::move(f.ff38));
        if (!f.ff39.empty())   dev_.send(std::move(f.ff39));
        if (!f.legacy.empty()) dev_.send(std::move(f.legacy));
    }
}

void Uf8Surface::seedUserKeys()
{
    namespace bnd = uf8::bindings;
    const bnd::ButtonId q1 = bnd::fromUf8DeviceId(kQuick1);
    for (int layer = 0; layer < 3; ++layer) {
        bnd::Binding bd = bnd::getBinding(layer, q1);
        bnd::ActionSlot& sl = bd.shortPress[static_cast<int>(bnd::Modifier::Plain)];
        // Only over the inherited factory: an empty key is the user's choice.
        if (bnd::slotIsEmpty(sl) || orcSlot(bd, static_cast<int>(bnd::Modifier::Plain))) continue;
        sl = bnd::ActionSlot{};
        sl.type   = bnd::ActionType::Builtin;
        sl.action = "sleep_now";
        bd.label.clear();
        bnd::setBinding(layer, q1, bd);
    }
}

void Uf8Surface::paint_()
{
    // An action asked for the DAW (daw_slot_*): its slot is set, the UF8 goes to
    // the ground state, which is the DAW while one is connected.
    if (daw::bridge().takeShowRequest() && mode_.exchange(kGround) != kGround) repaint_.store(true);
    // An action asked for an extension's face (ext_show:<id>, ExtActions.cpp).
    // Asked again while it shows, the surface goes back, as with a LAYER key.
    {
        std::string id;
        if (ext::takeShow(ext::kSurfaceUf8, id)) {
            for (size_t i = 0; i < extIds_.size(); ++i)
                if (extIds_[i] == id && extAlive_[i]()) setMode_(kExtBase + static_cast<int>(i));
            // The menu's "TotalMix" (an empty id): back to the ground state.
            if (id.empty() && mode_.load() >= kExtBase) mode_.store(kGround);
        }
    }
    // ⛔ THE EDGE REPAINTS EVERYTHING, whoever moved it: a LAYER key, a DAW
    // connecting or going, the DAW's slot changing, an extension's face called
    // up or its extension stopping. Both painters dedup against what they believe
    // the device shows (the Hue lesson of 27.08.2026).
    {
        constexpr int kStride = 1024;   // above every mode, kExtBase + faces included
        const int m   = modeNow_();
        const int now = m + (m == static_cast<int>(Mode::Daw) ? kStride * daw::bridge().active() : 0);
        if (now != painted_) {
            if (painted_ >= 0 && painted_ % kStride != m) {
                faceAt_(painted_ % kStride).leave();
                side_.chanView.store(false);
            }
            painted_ = now;
            repaint_.store(true);
            ext::setShowing(ext::kSurfaceUf8,
                            m >= kExtBase ? extIds_[static_cast<size_t>(m - kExtBase)] : std::string());
        }
    }
    if (repaint_.exchange(false)) {
        // Start from a dark unit, then every cell again.
        for (auto& f : uf8::blankUnitFrames()) dev_.send(std::move(f));
        resetCache_();
    }
    // ⇨ WHO OWNS WHICH CELL THIS PASS: the overlays that sit on what shows now.
    {
        const int m = modeNow_();
        const int under = m == static_cast<int>(Mode::TotalMix) ? ext::kUnderTotalMix
                        : m == static_cast<int>(Mode::Daw)      ? ext::kUnderDaw : ext::kUnderFaces;
        // The user's order first (the Extensions page), the start order after it.
        auto ordered = overlays_;
        std::stable_sort(ordered.begin(), ordered.end(), [](const auto& a, const auto& b) {
            return ext::overlayRank(a->id()) < ext::overlayRank(b->id());
        });
        auto map = std::make_shared<const Uf8OverMap>(buildOverMap(ordered, under));
        auto old = overMap();
        // An overlay that stops sitting on the surface hears it once, as a face does.
        for (const auto& o : old->ovs) {
            bool still = false;
            for (const auto& n : map->ovs) still = still || n == o;
            if (!still) o->input().leave();
        }
        std::lock_guard<std::mutex> lk(ovMu_);
        overMap_ = std::move(map);
    }
    Uf8FaceFrame fr;
    face_().frame(fr);
    applyOverMap(*overMap(), fr);
    const auto& views  = fr.views;
    const auto& colour = fr.colour;
    const auto& vu     = fr.vu;

    const std::int64_t now = nowMs_();
    std::array<std::uint16_t, 8> bar{};
    std::array<std::uint8_t, 8>  mode{};
    std::uint16_t selMask = 0;
    for (int s = 0; s < 8; ++s) {
        const auto& v = views[static_cast<size_t>(s)];
        const bool touched = touched_[s].load() || (now - releasedMs_[s].load() < kTouchHoldMs);
        bool engaged = engaged_[s].load();
        uf8strips::forgetTopKeyOnColour(cTop_[s], cTopRgb_[s], v);
        uf8strips::forgetLedOnColour(cSel_[s], cSelRgb_[s], v.selRgb);
        uf8strips::forgetLedOnColour(cCut_[s], cCutRgb_[s], v.cutRgb);
        uf8strips::forgetLedOnColour(cSolo_[s], cSoloRgb_[s], v.soloRgb);
        uf8strips::paintStrip(
            uf8strips::Cells{ cUpper_[s], cCs_[s], cChan_[s], cFt_[s], cFu_[s], cVl_[s], cSl_[s],
                              cTop_[s], cSel_[s], cCut_[s], cSolo_[s], cPb_[s] },
            v, static_cast<std::uint8_t>(s), touched, engaged,
            [this](std::vector<std::uint8_t> f) { dev_.send(std::move(f)); },
            [this](uf8::LedColourFrames f) {
                if (!f.ff38.empty())   dev_.send(std::move(f.ff38));
                if (!f.ff39.empty())   dev_.send(std::move(f.ff39));
                if (!f.legacy.empty()) dev_.send(std::move(f.legacy));
            });
        engaged_[s].store(engaged);
        bar[static_cast<size_t>(s)]  = v.ring;
        mode[static_cast<size_t>(s)] = v.ringMode;
        if (v.sel) selMask = static_cast<std::uint16_t>(selMask | (1u << s));
    }
    uf8strips::paintRings(cBar_, cMode_, ringInit_, bar, mode,
                          [this](std::vector<std::uint8_t> f) { dev_.send(std::move(f)); });
    ringInit_ = true;

    // The colour bars, one frame for eight.
    {
        std::array<std::uint8_t, 8> pal{};
        bool changed = false;
        for (int s = 0; s < 8; ++s) {
            pal[static_cast<size_t>(s)] = static_cast<std::uint8_t>(colour[static_cast<size_t>(s)]);
            if (cColour_[s] != colour[static_cast<size_t>(s)]) changed = true;
        }
        if (changed) {
            for (int s = 0; s < 8; ++s) cColour_[s] = colour[static_cast<size_t>(s)];
            dev_.send(uf8::buildColorCommand(pal));
        }
    }
    // Which SEL is the lit one (Protocol.h: without it the firmware draws white).
    if (selMask != cSelMask_) {
        cSelMask_ = selMask;
        dev_.send(uf8::buildSelectedStripBitmask(selMask));
    }
    // The meters: TotalMix' peak levels, when it sends them.
    if (vu != cVu_) {
        cVu_ = vu;
        auto f = uf8::buildVuMeter(vu);
        dev_.send(std::move(f[0]));
        dev_.send(std::move(f[1]));
    }
    // ⇨ THE GAIN-REDUCTION ROWS: only this pass writes them in ORC, from the face
    // (an extension's grComp/grGate; 0 everywhere else, so every other face keeps
    // them dark as before). The device stamps them into its heartbeat.
    dev_.setGrBytes(fr.grComp);
    dev_.setGateGrBytes(fr.grGate);
    paintLeds_();
}

// ── input, on the device thread ──────────────────────────────────────────────

void Uf8Surface::onRaw_(const std::uint8_t* data, std::size_t len)
{
    // A builtin fired from here knows its key is on the UF8 (ext_show:<id>).
    ext::setInputSurface(ext::kSurfaceUf8);
    std::vector<uf8frames::Frame> frames;
    uf8frames::feed(asm_, data, len, frames, [](uf8frames::Skip, const std::uint8_t*, std::size_t) {});
    for (const auto& f : frames) onFrame_(f);
}

void Uf8Surface::onFrame_(const uf8frames::Frame& f)
{
    const std::uint8_t cmd = f.b[1];
    Uf8Face& face = face_();

    // ⇨ AN OVERLAY'S CELL (plan 19, F1): its input goes to the overlay, never to the
    // face as well. The map is this pass's, the same the paint used.
    const auto ovMap = overMap();

    if (cmd == 0x20 && f.b[2] == 0x02) {               // fader touch: FF 20 02 strip state
        const int s = f.b[3];
        if (s > 7) return;
        const bool on = f.b[4] != 0;
        ext::Uf8Link* ovFader = ovMap->stripOwner(s, ext::StripCell::Fader);
        // A hand on a dark surface wakes it and is used at once, as on the UF1.
        (void)sleep_.wake(nowMs_(), on);
        if (on) {
            touched_[s].store(true);
            engaged_[s].store(false);
            dev_.sendPriority(uf8fader::limp(static_cast<std::uint8_t>(s)));
            if (ovFader) ovFader->touch(s, true);
            else         face.faderTouched(s);
            return;
        }
        touched_[s].store(false);
        releasedMs_[s].store(nowMs_());
        // Release: the face decides (a stand moves once now, a lamp gets its last
        // value as the released one).
        if (ovFader) ovFader->touch(s, false);
        else         face.faderReleased(s);
        return;
    }
    if (cmd == 0x21 && f.b[2] == 0x03) {               // fader position, under the hand only
        const int s = f.b[3];
        if (s > 7 || !touched_[s].load()) return;
        const std::uint16_t pb14 = static_cast<std::uint16_t>((f.b[4] & 0x7F) | ((f.b[5] & 0x7F) << 7));
        // No grab here (a controller, like the MIDI CC layer): the stream with
        // bit 7 and the stops.
        const uf8fader::Read rd = uf8fader::read(pb14, (f.b[4] & 0x80) != 0, false);
        if (!rd.usable) return;
        dev_.send(uf8fader::echo(static_cast<std::uint8_t>(s), rd.pbOut));
        const double lin = static_cast<double>(rd.pbOut) / static_cast<double>(uf8fader::kPbMax);
        if (ext::Uf8Link* o = ovMap->stripOwner(s, ext::StripCell::Fader)) o->fader(s, lin);
        else face.faderMoved(s, lin);
        return;
    }
    if (cmd == 0x24 && f.b[2] == 0x02) {               // V-Pot rotation
        const int pot   = f.b[3];
        const int delta = uf8frames::vpotDelta(f.b[4]);
        // ⇨ A UF8 THAT JUST OPENED TURNS ITS OWN V-POTS (OpenQuiet.h, 25.11.2026):
        // nothing, not even the wake, in every mode.
        if (reasixty::inputSettling()) {
            char src[32];
            if (pot == kChannelEncoder) snprintf(src, sizeof(src), "UF8 channel encoder");
            else snprintf(src, sizeof(src), "UF8 V-Pot %d", pot + 1);
            rmeu::logSettlingTurn(src, delta);
            return;
        }
        if (sleep_.wake(nowMs_(), true)) return;       // a turn on a dark surface only wakes
        // The channel encoder is Main in every mode: monitor volume never hides
        // behind a light.
        if (pot == kChannelEncoder) {
            if (ext::Uf8Link* o = ovMap->owner(ovMap->channel)) { o->channel(delta); return; }
            // The DAW profile has the encoder (CHANNEL / NAV); everywhere else it is Main.
            if (face.channelTurn(delta)) return;
            auto& mgr = rme::manager();
            const rme::State st = mgr.snapshot();
            const rme::Config cfg = mgr.config();
            // The jog wheel's target, the system volume too (OrcMedia.h).
            if (media::jogIsSystem(cfg.jogTarget)) {
                media::stepSystemVolume(delta * media::kJogSystemStep * scale_());
                return;
            }
            send_(u8s::mainVolume(st, in_, side_, cfg, delta, scale_()));
            return;
        }
        if (pot >= 8) return;
        if (ext::Uf8Link* o = ovMap->stripOwner(pot, ext::StripCell::Pot)) o->vpot(pot, delta);
        else face.vpot(pot, delta);
        return;
    }
    if (cmd == 0x22 && f.b[2] == 0x03) {               // button: FF 22 03 id 00 state
        const std::uint8_t id = f.b[3];
        const bool pressed = f.b[5] == 0x01;
        const bool woke = sleep_.wake(nowMs_(), pressed);
        if (wakeSwallow_.button(id, pressed, woke)) return;
        onButton_(id, pressed);
        return;
    }
}

bool Uf8Surface::runsShow_(std::uint8_t id) const
{
    namespace bnd = uf8::bindings;
    for (const auto& u : kUserKeys) {
        if (u.id != id) continue;
        const int mod = static_cast<int>(bnd::currentModifierSnapshot());
        const bnd::ActionSlot* sl = orcSlot(bnd::getBinding(bnd::getActiveLayer(), bnd::fromUf8DeviceId(id)), mod);
        return sl && (sl->action.rfind("ext_show:", 0) == 0 || sl->action.rfind("ext_show_all:", 0) == 0);
    }
    return false;
}

bool Uf8Surface::shiftNow_() const
{
    return fineHeld_.load()
        || uf8::bindings::modifierHeld(uf8::bindings::Modifier::Shift)
        || keyboardShiftHeld();
}

void Uf8Surface::onButton_(std::uint8_t id, bool pressed)
{
    Uf8Face& face = face_();

    // ⇨ AN OVERLAY'S KEY (plan 19, F1), before anything else: a strip key, a V-Pot
    // push, a soft key or a named key it owns this pass. Never LAYER 1-3 and 360
    // (no names, so never in the map), never a key the user put a show action on.
    if (!runsShow_(id)) {
        const auto ovMap = overMap();
        if (id >= kStripKeys && id < kStripKeys + 24) {
            const int s = (id - kStripKeys) / 3;
            const int k = (id - kStripKeys) % 3;   // SOLO, CUT, SEL
            const ext::StripCell c = k == 0 ? ext::StripCell::Solo : k == 1 ? ext::StripCell::Cut : ext::StripCell::Sel;
            if (ext::Uf8Link* o = ovMap->stripOwner(s, c)) { o->key(s, static_cast<ext::StripKey>(k), pressed); return; }
        } else if (id >= kVpotPush1 && id < kVpotPush1 + 8) {
            const int s = id - kVpotPush1;
            if (ext::Uf8Link* o = ovMap->stripOwner(s, ext::StripCell::Pot)) { o->key(s, ext::StripKey::Push, pressed); return; }
        } else if (id >= kTopSoft1 && id < kTopSoft1 + 8) {
            if (ext::Uf8Link* o = ovMap->owner(ovMap->soft[static_cast<size_t>(id - kTopSoft1)])) {
                o->softKey(id - kTopSoft1, pressed);
                return;
            }
        } else if (ext::Uf8Link* o = ovMap->owner(ovMap->key[id & 0x7F])) {
            o->button(id, pressed);
            return;
        }
    }

    if (id == kFine) {
        fineHeld_.store(pressed);
        (void)face.key(id, pressed);   // in a DAW profile also its modifier (Cmd/Alt in Logic)
        return;
    }
    // ⇨ A FACE THAT OWNS THE KEYS (the DAW profile, Frank B1/B2; an extension,
    // Frank 12.12.2026: "immer alles"): everything but LAYER 1-3 and 360, pressed
    // and let go. The soft keys go below, as always. And a key the user put a
    // "Show ..." action on stays ORC's in every face, so the way back is there.
    const bool orcsOwn = id == kLayer1 || id == kLayer2 || id == kLayer3 || id == kBtn360
                      || (id >= kTopSoft1 && id < kTopSoft1 + 8) || runsShow_(id);
    if (!orcsOwn && face.key(id, pressed)) return;
    for (const auto& u : kUserKeys) {
        if (u.id != id) continue;
        namespace bnd = uf8::bindings;
        const bnd::ButtonId b = bnd::fromUf8DeviceId(id);
        const int mod = static_cast<int>(bnd::currentModifierSnapshot());
        if (orcSlot(bnd::getBinding(bnd::getActiveLayer(), b), mod)) bnd::dispatch(b, pressed);
        return;
    }
    if (id >= kTopSoft1 && id < kTopSoft1 + 8) {
        face.softKey(id - kTopSoft1, pressed);
        return;
    }
    if (!pressed) return;

    // The keys that are the same in every mode.
    switch (id) {
        // ⇨ LAYER 1-3 and SHIFT + LAYER 1-3: what ORC › Surfaces put there
        // (rme::Config::layerKeys).
        case kLayer1: layerPress_(0); return;
        case kLayer2: layerPress_(1); return;
        case kLayer3: layerPress_(2); return;
        case kFlip:   flip_.store(!flip_.load()); return;
        case kBtn360: settings_.store(true);    return;
        default: break;
    }
    if (id >= kVpotBank && id < kVpotBank + kPages) {   // V-POT, 1-5: the TotalMix bank
        if (face.bankKeyLamp(id - kVpotBank) != 0) {
            scBank_.store(id - kVpotBank);
        }
        return;
    }

    // Everything else is the mode's: strip keys, V-Pot pushes, the submix keys,
    // BANK / PAGE, the cross.
    face.button(id);
}

} // namespace orc
