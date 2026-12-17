#include "OrcLog.h"
#include "Surface.h"

#include "DawBridge.h"
#include "DawMidi.h"
#include "DawProfileStore.h"
#include "DawUf1.h"
#include "DawServer.h"
#include "ExtHost.h"

#include "OrcConfig.h"
#include "OrcLight.h"
#include "OrcActions.h"
#include "OrcMedia.h"
#include "OrcHandover.h"
#include "OrcKeyboard.h"
#include "OrcModes.h"
#include "DynaMountManager.h"
#include "Uf1SoftKeys.h"
#include "Uf1Text.h"
#include "RmeBuiltins.h"
#include "RmeSoftKeys.h"
#include "Bindings.h"
#include "Brightness.h"
#include "RmeFace.h"
#include "RmeInput.h"
#include "Uf1Pacer.h"
#include "RmeManager.h"
#include "RmeState.h"
#include "RmeStrip.h"
#include "RmeUf1.h"
#include "UF1Protocol.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace rme  = reasixty::rme;
namespace rmeu = reasixty::rme::uf1;
namespace rmes = reasixty::rme::strip;
namespace rmei = reasixty::rme::input;
namespace rmef = reasixty::rme::face;

namespace orc {
namespace {

int64_t steadyMs()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}

const char* kindName(uf1::InputKind k)
{
    switch (k) {
        case uf1::InputKind::FaderTouch:    return "fader-touch";
        case uf1::InputKind::FaderPosition: return "fader-pos";
        case uf1::InputKind::EncoderRotate: return "encoder";
        case uf1::InputKind::EncoderTouch:  return "encoder-touch";
        case uf1::InputKind::Button:        return "button";
    }
    return "?";
}

const char* linkName(rme::LinkState st)
{
    switch (st) {
        case rme::LinkState::Off:      return "off";
        case rme::LinkState::PortBusy: return "port busy";
        case rme::LinkState::Waiting:  return "waiting";
        case rme::LinkState::Online:   return "online";
        case rme::LinkState::Silent:   return "silent";
    }
    return "?";
}

// What TotalMix has told us so far. Printed once when the link comes up. Up to
// stage 6 this repeated every second because there was nowhere else to look;
// the window shows the same counts now, so the console says it once.
void dumpModel(const rme::State& st)
{
    const auto cr = rme::manager().controlRoom();
    orc::logLine("-- control room -------------------------------------------\n");
    std::printf("   main out %d   main B %d   phones %d %d %d %d\n",
                st.mainOut, st.mainOutB, st.phones[0], st.phones[1],
                st.phones[2], st.phones[3]);
    std::printf("   dim %d  mono %d  speaker B %d  talkback %d\n",
                cr.dim, cr.mono, cr.speakerB, cr.talkback);

    // ⛔ visibleChannels, not the raw map. A parameter that exists per side of a
    // stereo pair arrives under index+1, so counting anything that ever sent a
    // value reported 94 outputs where the mixer shows 5. A strip announces
    // itself with a NAME; that is what makes it a channel.
    for (auto row : { rmeu::Row::Input, rmeu::Row::Playback, rmeu::Row::Output }) {
        const auto list = rmeu::visibleChannels(st, row);
        std::printf("-- %-8s %2zu channels", rmeu::rowName(row), list.size());
        for (size_t i = 0; i < list.size() && i < 6; ++i)
            std::printf("  %d:%s", list[i], rmeu::displayName(st, row, list[i]).c_str());
        std::printf("%s\n", list.size() > 6 ? "  ..." : "");
    }
    std::fflush(stdout);
}

// ⇨ PLAY, FFW AND RWD ON THE MEDIA KEYS FROM THE FACTORY (Frank 15.11.2026): next
// and previous track on FFW and RWD, Stop stays as it was. Only over the factory
// layer orc.json inherited from Rea-Sixty, as Uf8Surface::seedUserKeys does: an
// empty key or one on something ORC runs is the user's choice. Rea-Sixty's
// side-car leaves these keys to REAPER (bnd::orcKeySlot), so with REAPER up
// they are REAPER's transport.
void seedTransportKeys()
{
    namespace bnd = uf8::bindings;
    const struct { std::uint8_t key; const char* action; } kSeed[] = {
        { ::uf1::btn::kPlay, "media_play_pause" },
        { ::uf1::btn::kFfw,  "media_next" },
        { ::uf1::btn::kRwd,  "media_previous" },
    };
    const int plain = static_cast<int>(bnd::Modifier::Plain);
    for (const auto& k : kSeed) {
        const bnd::ButtonId id = bnd::fromUf1DeviceId(k.key);
        for (int layer = 0; layer < 3; ++layer) {
            bnd::Binding bd = bnd::getBinding(layer, id);
            bnd::ActionSlot& sl = bd.shortPress[plain];
            if (bnd::slotIsEmpty(sl) || orc::runsSlot(bd, plain)) continue;
            sl = bnd::ActionSlot{};
            sl.type   = bnd::ActionType::Builtin;
            sl.action = k.action;
            bd.label.clear();
            bnd::setBinding(layer, id, bd);
        }
    }
}

// ⇨ NO GATHERER HERE ANY MORE. Until 2026-09-25 ORC built its own view of the
// mixer for the painter (viewFor / stripViewFor), from memory, and it showed
// no pot labels, no colour bars and text in the seven-segment field. It paints
// with the extension's side-car painter now, src/RmeFace.cpp, word for word.

} // namespace

// ⇨ WHERE ORC ACTS. Until 2026-09-25 this printed the event and did nothing
// else: ORC read the mixer and painted the surface, and no knob reached
// TotalMix. The rules are the extension's, out of src/RmeInput.{h,cpp}, so
// there is one description of what a pot does and not two.
//
// ⛔ Runs on the device's worker thread. Everything it touches is either atomic
// (the input state) or has its own lock (the manager), and it never calls into
// the window.
int Surface::uf1ExtNow_() const
{
    const int m = uf1Mode_.load();
    if (m < 0 || m >= static_cast<int>(uf1Ext_.size()) || !uf1Ext_[static_cast<size_t>(m)]->alive()) return -1;
    return m;
}

bool Surface::uf1RunsShow_(std::uint8_t id) const
{
    namespace bnd = uf8::bindings;
    const bnd::ButtonId b = bnd::fromUf1DeviceId(id);
    if (b == bnd::ButtonId::None) return false;
    const int mod = static_cast<int>(bnd::currentModifierSnapshot());
    const bnd::ActionSlot* sl = orc::runsSlot(bnd::getBinding(bnd::getActiveLayer(), b), mod);
    return sl && (sl->action.rfind("ext_show:", 0) == 0 || sl->action.rfind("ext_show_all:", 0) == 0);
}

void Surface::onEvent_(const ::uf1::InputEvent& ev)
{
    // A builtin fired from here knows its key is on the UF1 (ext_show:<id>).
    orc::ext::setInputSurface(orc::ext::kSurfaceUf1);
    orc::daw::setInputOnUf1(true);   // and daw_slot_* shows the DAW here (DawUf1.h)
    // ⇨ A UF1 THAT JUST OPENED TURNS ITS OWN JOG (OpenQuiet.h, 25.11.2026: 16
    // detents of Main in its first 1.6 s). Nothing, not even the wake.
    if (ev.kind == ::uf1::InputKind::EncoderRotate && reasixty::inputSettling()) {
        char src[32];
        if (ev.id == ::uf1::enc::kJog) snprintf(src, sizeof(src), "UF1 jog");
        else snprintf(src, sizeof(src), "UF1 encoder 0x%02X", ev.id);
        rmeu::logSettlingTurn(src, ev.delta);
        return;
    }
    // ⇨ THE FIRST TOUCH ONLY WAKES (the extension's rule, onUf1Event): a key
    // and its release, or a detent, do nothing else. The fader is the exception
    // there too: a hand on it works at once. Its motor reporting back is no hand.
    // A release (key, fader, encoder touch) is activity, never the wake.
    const bool arrives = ev.pressed || ev.kind == ::uf1::InputKind::EncoderRotate;
    const bool woke = ev.kind != ::uf1::InputKind::FaderPosition
                   && sleep_.wake(steadyMs(), arrives);
    if (ev.kind == ::uf1::InputKind::Button) {
        if (wakeSwallow_.button(ev.id, ev.pressed, woke)) return;
    } else if (woke && ev.kind == ::uf1::InputKind::EncoderRotate) {
        return;
    }

    // ⇨ AN OVERLAY'S CELL (plan 19, F1): its input goes to the overlay, never to
    // what is under it as well. The map is this pass's, the same the paint used.
    if (const auto om = uf1OverMap(); !om->empty() && routeUf1Overlay_(*om, ev)) return;

    // ⇨ AN EXTENSION SHOWS: every control is its own (Frank 12.12.2026: "immer
    // alles"), the jog included. ORC keeps 360 and the keys with a show action.
    if (const int m = uf1ExtNow_(); m >= 0) {
        if (ev.kind == ::uf1::InputKind::FaderTouch) {
            faderTouched_.store(ev.pressed);
            if (ev.pressed) dev_.sendPriority(::uf1::buildMotorEnable(false));
        } else if (ev.kind == ::uf1::InputKind::FaderPosition) {
            faderPos_.store(ev.position);
            faderHasPos_.store(true);
        }
        if (ev.kind == ::uf1::InputKind::Button && ev.id == ::uf1::btn::k360) {
            if (ev.pressed) settingsRequest_.store(true);
            return;
        }
        if (ev.kind == ::uf1::InputKind::Button && uf1RunsShow_(ev.id)) {
            uf8::bindings::dispatch(uf8::bindings::fromUf1DeviceId(ev.id), ev.pressed);
            return;
        }
        uf1Ext_[static_cast<size_t>(m)]->input(ev);
        return;
    }

    auto& mgr = rme::manager();
    const auto st  = mgr.snapshot();
    const auto cfg = mgr.config();
    rmei::Writes w;

    switch (ev.kind) {
        case ::uf1::InputKind::Button:
            // The extension's order (onUf1Event): STRIP's page keys, then the
            // side-car's soft-key banks, then the side-car's own keys, and what
            // it lets through (transport, SHIFT, 360) goes to the bindings.
            if (rmei::stripSoftKey(in_, host_, st, cfg, ev, w)) break;
            if (softKeys_(ev)) break;
            if (rmei::button(in_, host_, st, cfg, ev, w)) break;
            // 360 opens the settings window and closes it again; the app picks
            // the request up on its main thread (runApp). CYCLE and CLICK do nothing in ORC for
            // now (Frank 30.09.2026), whatever orc.json inherited for them.
            if (ev.id == ::uf1::btn::k360) {
                if (ev.pressed) settingsRequest_.store(true);
                break;
            }
            if (ev.id == ::uf1::btn::kCycle || ev.id == ::uf1::btn::kClick) break;
            if (auto b = uf8::bindings::fromUf1DeviceId(ev.id);
                b != uf8::bindings::ButtonId::None)
                uf8::bindings::dispatch(b, ev.pressed);
            break;
        case ::uf1::InputKind::EncoderRotate:
            // ⇨ THE JOG ON THE SYSTEM VOLUME (OrcMedia.h): ORC's alone. The shared
            // input path knows TotalMix only and would do nothing with it.
            if (ev.id == ::uf1::enc::kJog && media::jogIsSystem(cfg.jogTarget)) {
                media::stepSystemVolume(ev.delta * media::kJogSystemStep * host_.knobScale());
                break;
            }
            rmei::encoder(in_, host_, st, cfg, ev.id, ev.delta, w);
            break;
        case ::uf1::InputKind::FaderTouch:
            faderTouched_.store(ev.pressed);
            // Let the motor go the instant a hand arrives, so it does not fight
            // the finger. The painter takes it back when the hand leaves.
            if (ev.pressed) dev_.sendPriority(::uf1::buildMotorEnable(false));
            break;
        case ::uf1::InputKind::FaderPosition:
            faderPos_.store(ev.position);
            faderHasPos_.store(true);
            break;
        default:
            break;
    }

    for (const auto& [addr, val] : w) mgr.send(addr, val);
}

bool Surface::routeUf1Overlay_(const Uf1OverMap& m, const ::uf1::InputEvent& ev)
{
    namespace b = ::uf1::btn;
    using C = orc::ext::Uf1Cell;
    using T = orc::ext::Uf1Turn;
    switch (ev.kind) {
        case ::uf1::InputKind::FaderTouch:
            if (auto* o = m.cellOwner(C::Fader)) {
                faderTouched_.store(ev.pressed);
                if (ev.pressed) dev_.sendPriority(::uf1::buildMotorEnable(false));
                o->touch(ev.pressed);
                return true;
            }
            return false;
        case ::uf1::InputKind::FaderPosition:
            if (auto* o = m.cellOwner(C::Fader)) {
                faderPos_.store(ev.position);
                faderHasPos_.store(true);
                if (faderTouched_.load()) o->fader(::uf1::faderPosToNorm(ev.position));
                return true;
            }
            return false;
        case ::uf1::InputKind::EncoderRotate: {
            orc::ext::Uf1Link* o = nullptr;
            T what = T::Pot1;
            switch (ev.id) {
                case ::uf1::enc::kVpot1: o = m.owner(m.pot[0]); what = T::Pot1; break;
                case ::uf1::enc::kVpot2: o = m.owner(m.pot[1]); what = T::Pot2; break;
                case ::uf1::enc::kVpot3: o = m.owner(m.pot[2]); what = T::Pot3; break;
                case ::uf1::enc::kVpot4: o = m.owner(m.pot[3]); what = T::Pot4; break;
                case ::uf1::enc::kVpotAboveFader: o = m.cellOwner(C::FaderPot); what = T::FaderPot; break;
                case ::uf1::enc::kJog:     o = m.owner(m.jog); what = T::Jog; break;
                case ::uf1::enc::kChannel: o = m.owner(m.channel); what = T::Channel; break;
                default: break;
            }
            if (!o) return false;
            o->turn(what, ev.delta);
            return true;
        }
        case ::uf1::InputKind::Button: {
            // ORC's: 360 and a key the user put a show action on.
            if (ev.id == b::k360 || uf1RunsShow_(ev.id)) return false;
            if (ev.id >= b::kDisplaySoft1 && ev.id <= b::kDisplaySoft4) {
                const int k = ev.id - b::kDisplaySoft1;
                if (auto* o = m.owner(m.soft[static_cast<size_t>(k)])) { o->softKey(k, ev.pressed); return true; }
                return false;
            }
            orc::ext::Uf1Link* o = nullptr;
            if      (ev.id == b::kSolo) o = m.cellOwner(C::Solo);
            else if (ev.id == b::kCut)  o = m.cellOwner(C::Cut);
            else if (ev.id == b::kSel)  o = m.cellOwner(C::Sel);
            else if (ev.id == b::kChannelSoftKey) o = m.cellOwner(C::ChannelSoftKey);
            else if (ev.id == b::kVpotAboveFaderPush) o = m.cellOwner(C::FaderPot);
            else if (ev.id >= b::kVpot1Push && ev.id <= b::kVpot4Push) o = m.owner(m.pot[static_cast<size_t>(ev.id - b::kVpot1Push)]);
            if (!o && ev.id < 64) o = m.owner(m.key[ev.id]);
            if (!o) return false;
            o->button(ev.id, ev.pressed);
            return true;
        }
        default:
            return false;
    }
}

// ⇨ THE SIDE-CAR'S SOFT-KEY BANKS, the extension's uf1SideCarSoftKeys_ minus
// what ORC has not got: no MODE menu owning the keys. The four keys fire their slot of
// the RME set's current bank through the bindings engine; < > step the bank,
// with no wrap, because the lamp says whether there is more that way, and
// Bank ◄ ► pick the bank's half.
bool Surface::softKeys_(const ::uf1::InputEvent& ev)
{
    namespace bnd = uf8::bindings;
    const int set = bnd::kUf1SideCarSetRme;
    const std::uint8_t id = ev.id;
    if (id >= ::uf1::btn::kDisplaySoft1 && id <= ::uf1::btn::kDisplaySoft4) {
        // The extension's press (src/RmeSoftKeys): the half from Bank ◄ ►,
        // and a TotalMix bank loads right here on the device thread.
        rme::softkeys::press(bnd::uf1SideCarBankBase(set) + scBank_.load(),
                             rme::softkeys::half(in_),
                             static_cast<int>(id - ::uf1::btn::kDisplaySoft1),
                             ev.pressed, {}, &in_,
                             // A submix bank's key with Shift cues: the keyboard counts.
                             ev.pressed && (bnd::modifierHeld(bnd::Modifier::Shift)
                                            || orc::keyboardShiftHeld()));
        return true;
    }
    // < > the bank, Bank ◄ ► the half: the extension's function (RmeSoftKeys).
    return rme::softkeys::stepKey(in_, scBank_, bnd::uf1SideCarBankBase(set),
                                  bnd::uf1SideCarBankInUseCount(set), ev);
}

Surface::~Surface() { stop(); }

void Surface::start()
{
    if (th_.joinable()) return;

    // ⇨ ORC'S HOST ANSWERS. It has no MODE menu and no fine mode, so those two
    // stay unset and RmeInput reads them as "no" and "1.0". The link question it
    // can answer.
    host_.online = [] { return rme::manager().link() == rme::LinkState::Online; };
    // ⇨ FINE = THE SHIFT MODIFIER, AS THE BINDINGS ENGINE HOLDS IT. The UF1's
    // SHIFT key is bound to mod_shift in orc.json by default, exactly as in the
    // extension, so rebinding it in orc.json is what makes it "bindable"
    // (Frank 25.09.: "schalts ein und machs bindable"). Factor: the extension's
    // default, g_fineFactorUf1 = 0.25.
    host_.knobScale = [] {
        return uf8::bindings::modifierHeld(uf8::bindings::Modifier::Shift) ? kFineFactor : 1.0;
    };
    // The pots' speed from the UF1 page; the jog keeps its own step.
    host_.potSpeed = [] { return rme::manager().config().uf1PotSpeed; };

    // The six rme_* builtins, the extension's own (src/RmeBuiltins.cpp), against
    // this surface's side-car state. Without them the factory bank's rme_dim
    // and friends in orc.json were names that did nothing.
    reasixty::rme::registerBuiltins(in_, host_);
    // ⇨ AND THE MODIFIERS (Frank 27.09.: "mod_shift in ORC fixen"). orc.json
    // binds SHIFT to mod_shift, but nothing had registered it here, so the key
    // did nothing: no fine mode, no second bank half, and its lamp never lit.
    // The extension's own three, with its double-press latch (Bindings.cpp).
    uf8::bindings::registerModifierBuiltins(nullptr);
    // ⇨ SLEEP ON A KEY, as in the extension (Frank 02.10.2026). Only posts the
    // request: the loop pushes, it owns the device. A second press wakes, and
    // so does any other touch.
    uf8::bindings::registerBuiltin("sleep_now", uf8::bindings::BuiltinDescriptor{
        [this](bool firing, bool, int) { if (firing) sleep_.toggleRequest.store(true); },
        [this](int) { return sleep_.asleep.load(); },
        "Sleep the surface now", false });
    uf8::bindings::setBuiltinKind("sleep_now", uf8::bindings::BuiltinKind::Switch);
    // ⇨ BRIGHTNESS ON A KEY (OrcLight.h): ORC's two steps in rme.json; the loop
    // lights the surfaces from there.
    auto stepLight = [](int dLed, int dLcd) {
        auto& m = rme::manager();
        rme::Config c = m.config();
        c.brightLed = brightness::clampLevel(c.brightLed + dLed);
        c.brightLcd = brightness::clampLevel(c.brightLcd + dLcd);
        m.setConfig(c);
    };
    orc::registerBrightnessBuiltins(stepLight);
    // ⇨ THE MEDIA KEYS AND THE SYSTEM VOLUME (OrcMedia.h, Frank 15.11.2026).
#if !defined(__linux__)
    media::registerBuiltins(media::press);   // not on Linux yet (plan 19, L6, OrcMediaLinux.cpp)
#endif
    // ⇨ THE DAW BRIDGE's SLOTS (DawBridge.h, Frank 04.12.2026), from ORC 2.0.
    if (orc::daw::kShipped) orc::daw::registerBuiltins();
    seedTransportKeys();
    // Sleep on the UF8's QUICK 1 from the factory (Frank 29.10.2026).
    Uf8Surface::seedUserKeys();

    // The handler fires on the device's worker thread.
    dev_.setInputHandler([this](const ::uf1::InputEvent& ev) {
        onEvent_(ev);
        switch (ev.kind) {
            case uf1::InputKind::FaderPosition:
                orc::logLine("%-14s pos=%5u\n", kindName(ev.kind), ev.position);
                break;
            case uf1::InputKind::EncoderRotate:
                orc::logLine("%-14s id=0x%02X delta=%+d\n", kindName(ev.kind), ev.id, ev.delta);
                break;
            default:
                orc::logLine("%-14s id=0x%02X %s\n", kindName(ev.kind), ev.id,
                            ev.pressed ? "down" : "up");
                break;
        }
        std::fflush(stdout);
    });

    // ⇨ THE SAME FRAME TRACE THE EXTENSION HAS (UF1Device::setFrameTrace), so
    // the two can be compared frame for frame. ORC_TRACE=1 switches it on; it
    // writes to the same file name the extension does, in the same log folder.
    if (!uf8_) uf8_ = std::make_unique<Uf8Surface>(in_, uf8ScBank_, sleep_, settingsRequest_, settingsShown_);
    if (!uc1_) uc1_ = std::make_unique<Uc1Surface>(in_, sleep_, settingsRequest_);
    if (uf1Daw_ < 0) {
        if (auto* h = orc::ext::Host::current()) {
            for (auto& link : h->uf1Faces()) uf1Ext_.push_back(std::make_unique<ExtUf1Face>(link));
            uf1Ov_ = h->uf1Overlays();
        }
        // ⇨ THE DAW ON THE UF1 (DawUf1.h): one more face for the same painter.
        uf1Ext_.push_back(std::make_unique<ExtUf1Face>(std::make_shared<orc::daw::DawUf1>()));
        uf1Daw_ = static_cast<int>(uf1Ext_.size()) - 1;
    }

    if (const char* t = std::getenv("ORC_TRACE"); t && *t && std::string(t) != "0") {
        dev_.setFrameTrace(true);
        rme::setOscTrace(true);   // the mixer's side too: rme_osc_trace.log
        // And the UF8's frames, as the extension writes them (UF8Device's trace
        // log). Without it a report from the UF8 in ORC was blind (DAW Bridge
        // plan, stage 1).
        uf8_->setFrameTrace(true);
    }

    quit_.store(false);
    th_    = std::thread([this] { loop_(); });
    pacer_ = std::thread([this] { pacerLoop_(); });
}

void Surface::stop()
{
    quit_.store(true);
    if (pacer_.joinable()) pacer_.join();
    if (th_.joinable()) th_.join();
    dev_.close();
    if (uf8_) uf8_->close();
    if (uc1_) uc1_->close();
    orc::daw::server().keep(false, 0);
    orc::daw::midiPorts().keep(false, {});
}

Status Surface::status() const
{
    std::lock_guard<std::mutex> lk(mu_);
    Status s = st_;
    s.frames = sent_.load();
    return s;
}

void Surface::loop_()
{
    auto lastLink = rme::LinkState::Off;
    auto lastOpenTry = std::chrono::steady_clock::now() - std::chrono::seconds(5);

    bool force = true;
    // What the surfaces were last lit at (Brightness.h steps), and whether each was open.
    int  lightLed = -1, lightLcd = -1;
    bool lightUf1 = false, lightUf8 = false, lightUc1 = false;

    // ⇨ THE HOST'S ANSWERS TO THE SHARED PAINTER. Each one is a thing the
    // extension answers from its own globals; unset ones are states (no MODE
    // menu, one soft-key bank, no flash text, no lamps of ours yet).
    // ⇨ THE OVERLAYS (plan 19, F1): this pass's map, the gate on the painters' sink,
    // the overlay's own painter. The hooks below read `ovMap` as they run.
    std::shared_ptr<const Uf1OverMap> ovMap = std::make_shared<Uf1OverMap>();
    Uf1Gate        ovGate;
    Uf1OverPainter ovPaint;
    std::string    ovClaims;
    auto gated = [this, &ovMap, &ovGate](std::vector<std::uint8_t> fr, bool priority) {
        auto g = ovGate.filter(*ovMap, std::move(fr));
        if (g.empty()) return;
        ++sent_;
        if (priority) dev_.sendPriority(std::move(g));
        else          dev_.send(std::move(g));
    };

    rmef::Host host;
    host.faderTouched = [this] { return faderTouched_.load(); };
    host.faderHasPos  = [this] { return faderHasPos_.load(); };
    host.faderPos     = [this] { return faderPos_.load(); };
    // The device has ONE V-Pot row and one cache for it.
    uf1spread::VpotCache vpotCache;
    host.emitVpotRow = [this, &vpotCache, &ovMap](const uf1spread::VpotRow& r, bool f) {
        if (f) vpotCache = uf1spread::VpotCache{};
        uf1spread::VpotRow row = r;
        patchVpotRow(*ovMap, row);   // an overlay's pots (plan 19, F1)
        uf1spread::paintVpotRow(row, vpotCache,
            [this](std::vector<std::uint8_t> fr) { dev_.send(std::move(fr)); });
    };
    // ⇨ THE SOFT KEYS: the extension's own emitter and bank cell
    // (src/Uf1SoftKeys), so names, lamps and highlight come out as they do in
    // the side-car. One row, one cache, as on the device.
    uf1sk::RowCache skCache;
    auto skSink = [this](std::vector<std::uint8_t> fr) { dev_.send(std::move(fr)); };
    host.bankNow   = [this] { return scBank_.load(); };
    host.bankCount = [] {
        return std::max(1, uf8::bindings::uf1SideCarBankInUseCount(
                               uf8::bindings::kUf1SideCarSetRme));
    };
    host.bankHalf = [this] { return rme::softkeys::half(in_); };
    host.bankHasSecondHalf = [this] {
        namespace bnd = uf8::bindings;
        return rme::softkeys::hasSecondHalf(
            bnd::uf1SideCarBankBase(bnd::kUf1SideCarSetRme) + scBank_.load());
    };
    // ⇨ THE KEYS THAT PASS THROUGH (RmeInput::passesThrough). Every other key's
    // lamp the shared painter sends (RmeFace::keyLamps). Frank 30.09.2026:
    //   SHIFT      as before, from orc.json: bound = dim, on = lit (fine steps).
    //   transport  lit only when ORC runs it: a builtin ORC registered (runsSlot,
    //              the UF8's rule too; TotalMix, Sleep, brightness, media keys
    //              since 15.11.2026, before that only rme_ through orcKeySlot),
    //              in the colours set in ORC, active when the action is on. A
    //              REAPER action from the inherited factory layer does nothing
    //              here, so dark.
    //   360        opens the settings window (onEvent_), lit while it shows, else dim.
    //   CYCLE, CLICK  nothing in ORC for now, dark.
    std::array<int, 9> ptCache{};
    auto ptNav = std::chrono::steady_clock::time_point{};
    host.buttonLeds = [this, &ptCache, &ptNav, &gated](bool f, const uf1spread::BtnAvail&) {
        namespace bnd = uf8::bindings;
        static constexpr std::uint8_t kKeys[9] = {
            ::uf1::btn::kShift, ::uf1::btn::kRwd, ::uf1::btn::kFfw, ::uf1::btn::kStop,
            ::uf1::btn::kPlay, ::uf1::btn::kRec, ::uf1::btn::kCycle, ::uf1::btn::kClick,
            ::uf1::btn::k360 };
        std::array<rmef::KeyLamp, 9> lamps{};
        const int layer = bnd::getActiveLayer();
        // The modifier dispatch() fires with, so the lamp shows what a press does.
        const int mod = static_cast<int>(bnd::currentModifierSnapshot());
        for (std::size_t k = 0; k < lamps.size(); ++k) {
            const std::uint8_t key = kKeys[k];
            rmef::KeyLamp& l = lamps[k];
            l.btn = key;
            l.lamp = rmef::Lamp::Dark;
            if (key == ::uf1::btn::kCycle || key == ::uf1::btn::kClick) continue;
            if (key == ::uf1::btn::k360) {
                l.lamp = settingsShown_.load() ? rmef::Lamp::Lit : rmef::Lamp::Dim;
                continue;
            }
            const bnd::Binding bd = bnd::getBinding(layer, bnd::fromUf1DeviceId(key));
            if (key == ::uf1::btn::kShift) {
                const bool bound = !bnd::slotIsEmpty(
                    bd.shortPress[static_cast<int>(bnd::Modifier::Plain)]);
                l.lamp = !bound ? rmef::Lamp::Dark
                       : bnd::bindingHasActiveSlot(bd) ? rmef::Lamp::Lit : rmef::Lamp::Dim;
                continue;
            }
            const bnd::ActionSlot* slot = orc::runsSlot(bd, mod);
            if (!slot) continue;
            const bool on = bnd::bindingHasActiveSlotForSet(bd, mod);
            const std::uint32_t rgb = uf1sk::bindingLedColour(bd, *slot, on);
            l.lamp = !rgb ? rmef::Lamp::Dark : on ? rmef::Lamp::Lit : rmef::Lamp::Dim;
            l.rgb = static_cast<std::int32_t>(rgb);
        }
        const rmef::Out o{ [&gated](std::vector<std::uint8_t> fr) { gated(std::move(fr), false); },
                           [&gated](std::vector<std::uint8_t> fr) { gated(std::move(fr), true); } };
        rmef::emitLamps(lamps.data(), lamps.size(), ptCache.data(), ptNav, o, f);
    };
    // The overview: the RME set's current bank, the extension's cells
    // (src/RmeSoftKeys), TotalMix' snapshots and layouts included since
    // 25.09.2026. No MODE menu to yield to.
    host.sideCarSoftKeys = [this, &skCache, skSink, &ovMap](bool f) {
        namespace bnd = uf8::bindings;
        const int bank = bnd::uf1SideCarBankBase(bnd::kUf1SideCarSetRme) + scBank_.load();
        auto cells = rme::softkeys::row(bank, rme::softkeys::half(in_), &in_);
        patchSoftKeys(*ovMap, cells);
        uf1sk::emitRow(cells, f, /*ledsBorrowed*/ false, /*menuOpen*/ false, skCache, skSink);
    };
    // STRIP: the page's switches, built by the shared painter.
    host.stripSoftKeys = [&skCache, skSink, &ovMap](const std::array<uf1spread::SkCell, 4>& c,
                                                    bool f, bool ledsBorrowed, bool menuOpen) {
        auto cells = c;
        patchSoftKeys(*ovMap, cells);
        uf1sk::emitRow(cells, f, ledsBorrowed, menuOpen, skCache, skSink);
    };
    // Header and meter: handed to the pacer thread below.
    host.publishCycle = [this, &ovMap](std::vector<std::vector<std::uint8_t>> meters,
                                       std::vector<std::vector<std::uint8_t>> tail) {
        patchCycle(*ovMap, meters, tail);   // an overlay's meter and header cells
        auto p = std::make_shared<uf1pace::Parts>();
        p->meters = std::move(meters);
        p->tail   = std::move(tail);
        std::lock_guard<std::mutex> lk(cycMx_);
        cycle_ = std::move(p);
    };

    // The painters' sink goes through the overlays' gate; the overlay's own
    // painter writes past it (`ovOut`).
    const rmef::Out out{
        [&gated](std::vector<std::uint8_t> f) { gated(std::move(f), false); },
        [&gated](std::vector<std::uint8_t> f) { gated(std::move(f), true); },
    };
    const rmef::Out ovOut{
        [this](std::vector<std::uint8_t> f) { ++sent_; dev_.send(std::move(f)); },
        [this](std::vector<std::uint8_t> f) { ++sent_; dev_.sendPriority(std::move(f)); },
    };
    rmef::Cache faceCache;
    // What an extension's face needs of the surface: the one V-Pot row, the one
    // soft-key row, the pacer, the fader (ExtUf1Face.h).
    Uf1ExtHooks extHooks;
    extHooks.emitVpotRow  = host.emitVpotRow;
    extHooks.emitSoftKeys = [&skCache, skSink, &ovMap](const std::array<uf1spread::SkCell, 4>& c, bool f) {
        auto cells = c;
        patchSoftKeys(*ovMap, cells);
        uf1sk::emitRow(cells, f, /*ledsBorrowed*/ false, /*menuOpen*/ false, skCache, skSink);
    };
    extHooks.publishCycle  = host.publishCycle;
    // The meter layout's Overview: the goniometer image in the same cycle.
    extHooks.publishMeterCycle = [this, &ovMap](std::vector<std::vector<std::uint8_t>> img,
                                                std::vector<std::vector<std::uint8_t>> meters,
                                                std::vector<std::vector<std::uint8_t>> tail) {
        patchCycle(*ovMap, meters, tail);
        auto p = std::make_shared<uf1pace::Parts>();
        p->img    = std::move(img);
        p->meters = std::move(meters);
        p->tail   = std::move(tail);
        std::lock_guard<std::mutex> lk(cycMx_);
        cycle_ = std::move(p);
    };
    extHooks.faderTouched  = host.faderTouched;
    extHooks.faderPos      = host.faderPos;
    extHooks.settingsShown = [this] { return settingsShown_.load(); };
    int extPainted = -1;   // the extension face last painted, -1 = TotalMix
    // The handover check's own state, local to this loop (one surface, one loop).
    auto lastCheck = std::chrono::steady_clock::time_point{};
    bool yielding  = false;
    bool released  = false;   // the receipt for this handover is written
    int  lastDawPort = rme::Config::kDawPortDefault;   // the socket's port while REAPER has the surfaces
    std::string lastOpenErr;

    while (!quit_.load()) {
        // Same rule as the extension's tick: a stale handle after a USB
        // re-enumeration is reopened rather than nursed. A device that was never
        // open is retried on the same path, every two seconds, for as long as
        // ORC runs — SSL 360 or REAPER may be holding it and may let go.
        // ⇨ REAPER ASKED FOR THE UF1 (Rea-Sixty's handover marker, OrcConfig.h).
        // Checked twice a second: let go, and do not reopen while it stands.
        {
            const auto now = std::chrono::steady_clock::now();
            if (now - lastCheck >= std::chrono::milliseconds(500)) {
                lastCheck = now;
                const bool want = reaperWantsUf1();
                // ⛔ THE UF1 AND THE TOTALMIX PORT GO TOGETHER (Frank 25.09.:
                // "orc muss die totalmix osc bindung zu machen bei der
                // übergabe"). Both programs use Remote 3, so while ORC held
                // 7006, REAPER's side-car had the surface and no mixer: "RME
                // no TotalMix". Rea-Sixty retries a busy port every 3 s, so
                // closing ours is all it needs.
                if (want && !yielding) {
                    orc::logLine("ORC: REAPER asked for the UF1, letting go of it and of TotalMix\n");
                    std::fflush(stdout);
                    rme::manager().stop();
                    // ⛔ NOT MoreMe's remote (orc/PhonesServer.h): the musicians'
                    // headphones keep their mixer while REAPER records.
                    // Hue, OBS and the stands too: one program talks to them
                    // at a time.
                    orc::modes::stopWorkers();
                    // The extensions keep running and draw nothing (plan F).
                    if (auto* h = orc::ext::Host::current()) h->postEventAll("surfacesLost");
                }
                if (!want && yielding) {
                    orc::logLine("ORC: REAPER let go of the UF1, taking it and TotalMix back\n");
                    std::fflush(stdout);
                    if (orc::kRme) rme::manager().start();
                    lastOpenTry = now - std::chrono::seconds(5);   // try at once
                    orc::clearReleased();
                    released = false;
                    // The stands are where REAPER left them (handover.returned),
                    // and Hue, DynaMount and OBS as REAPER last had them where
                    // that is newer (ModeSync.h).
                    if (const std::string back = orc::takeReturned(); !back.empty()) {
                        const std::string pos = orc_handover::returnedPositions(back);
                        if (!pos.empty() && orc::ext::kShipped) {
                            // The DynaMount extension takes them (plan section 15).
                            orc::modes::write(orc::ext::kPositionsIn, pos);
                        } else if (!pos.empty()) {
                            const int n = uf8::dynamount::manager().applyPositionsByIp(pos);
                            orc::logLine("ORC: took the positions of %d stand(s) back from REAPER\n", n);
                        }
                        orc::modes::syncIn(back);
                    }
                    orc::modes::startWorkers();
                    if (auto* h = orc::ext::Host::current()) {
                        // What came back is in the files: the extensions read it
                        // before they connect again.
                        h->postEventAll("modes");
                        h->postEventAll("surfacesBack");
                    }
                }
                yielding = want;
            }
            if (yielding) {
                if (dev_.isOpen()) {
                    cycleActive_.store(false);
                    dev_.close();
                }
                // The UF8 and the UC1 go with it, before the receipt below.
                if (uf8_) uf8_->tick(/*yielding*/ true);
                if (uc1_) uc1_->tick(/*yielding*/ true);
                {
                    std::lock_guard<std::mutex> lk(mu_);
                    st_.open = false;
                    st_.serial.clear();
                    st_.error = "handed over to REAPER";
                }
                // ⇨ THE RECEIPT, once the surface is closed and the TotalMix
                // port with it (manager().stop() above joins its worker).
                // Rea-Sixty opens the devices on this instead of guessing.
                if (!released) {
                    const int pid = orc::reaperMarkerPid();
                    if (pid > 0) {
                        // ⇨ The extensions ORC brings along close their links and
                        // write their last values first (plan section 15).
                        std::string positions;
                        if (auto* h = orc::ext::Host::current(); h && orc::ext::kShipped) {
                            if (!h->settlePrivileged(1000))
                                orc::logLine("ORC: an extension did not settle for the handover in 1 s\n");
                            positions = orc::modes::read(orc::ext::kPositionsOut);
                        } else {
                            positions = uf8::dynamount::manager().positionsByIp();
                        }
                        orc::markReleased(pid, positions, orc::modes::syncOut());
                        released = true;
                        orc::logLine("ORC: released the surfaces to REAPER pid %d\n", pid);
                        std::fflush(stdout);
                    }
                }
                // The DAW bridge is ORC's only while ORC has the surfaces, its
                // MIDI ports too (Frank F3: not in REAPER's MIDI list). The socket
                // stays for the extensions' app parts (LP1), without DAW slots.
                {
                    const orc::ext::Host* h = orc::ext::Host::current();
                    const bool peers = orc::ext::kShipped && h && h->anyPeer();
                    orc::daw::bridge().setSlotsOpen(false);
                    orc::daw::server().keep(peers, lastDawPort);
                }
                orc::daw::midiPorts().keep(false, {});
                std::this_thread::sleep_for(std::chrono::milliseconds(33));
                continue;
            }
        }

        // ⇨ SWITCHED OFF ON THE UF1 PAGE (Frank 30.10.2026): closed, and not
        // tried again until it is on.
        const rme::Config use = rme::manager().config();
        if (!use.uf1Enabled) {
            if (dev_.isOpen()) {
                cycleActive_.store(false);
                dev_.close();
                orc::logLine("ORC: UF1 switched off in the settings\n");
                std::fflush(stdout);
            }
            std::lock_guard<std::mutex> lk(mu_);
            st_.open = false;
            st_.serial.clear();
            st_.error.clear();
            st_.off = true;
        } else {
            std::lock_guard<std::mutex> lk(mu_);
            st_.off = false;
        }
        if (use.uf1Enabled && dev_.isOpen() && dev_.needsReopen()) {
            // Stale handle, or no answer to the wake (UF1Device::runInit_,
            // right after the unit was switched on): open again at once.
            orc::logLine("ORC: reopening the UF1 (%s)\n", dev_.lastError().c_str());
            std::fflush(stdout);
            dev_.close();
            lastOpenTry = std::chrono::steady_clock::now() - std::chrono::seconds(5);
        }
        if (use.uf1Enabled && !dev_.isOpen()) {
            const auto now = std::chrono::steady_clock::now();
            if (now - lastOpenTry >= std::chrono::seconds(2)) {
                lastOpenTry = now;
                const bool ok = dev_.open();
                {
                    std::lock_guard<std::mutex> lk(mu_);
                    st_.open   = ok;
                    st_.serial = ok ? dev_.serial() : std::string();
                    st_.error  = ok ? std::string() : dev_.lastError();
                }
                // Why it did not open, once per new reason, not every 2 s.
                if (!ok && dev_.lastError() != lastOpenErr) {
                    lastOpenErr = dev_.lastError();
                    orc::logLine("ORC: UF1 not open: %s\n", lastOpenErr.c_str());
                    std::fflush(stdout);
                }
                if (ok) {
                    lastOpenErr.clear();
                    orc::logLine("ORC: UF1 open, serial %s.\n", dev_.serial().c_str());
                    std::fflush(stdout);
                    // The device that just came up is blank: the painter must
                    // believe nothing it cached (the extension's g_uf1Gen bump).
                    force = true;
                    faceCache = rmef::Cache{};
                    // Its init sequence lit it: it is awake, and the countdown
                    // starts now (also after REAPER handed it back).
                    sleep_.asleep.store(false);
                    sleep_.lastInputMs.store(steadyMs());
                }
            }
        }

        const auto link = rme::manager().link();
        if (link != lastLink) {
            orc::logLine("ORC: link %s (%s)\n", linkName(link),
                        rme::manager().status().c_str());
            std::fflush(stdout);
            lastLink = link;
            if (link == rme::LinkState::Online) dumpModel(rme::manager().snapshot());
        }

        // ⇨ SLEEP, ONE CLOCK FOR BOTH SURFACES: the setting from rme.json, then
        // the clock. Awake, the UF1 goes back to the levels its init sequence
        // set and the UF8 to Rea-Sixty's factory Brightness; ORC sets no others.
        // Runs whenever either surface is open (a UF8 alone sleeps too).
        const bool uf1Open = dev_.isOpen();
        const bool uf8Open = uf8_ && uf8_->status().open;
        const bool uc1Open = uc1_ && uc1_->status().open;
        if (uf1Open || uf8Open || uc1Open) {
            const auto sc = rme::manager().config();
            // ⇨ THE BRIGHTNESS STEPS (Brightness.h, rme.json, the brightness_*
            // actions; Frank 29.10.2026), both surfaces alike, as in Rea-Sixty.
            const int led = brightness::clampLevel(sc.brightLed);
            const int lcd = brightness::clampLevel(sc.brightLcd);
            auto push = [this, led, lcd](bool a) {
                if (dev_.isOpen()) {
                    for (auto& fr : surfsleep::uf1Frames(a, brightness::kTable[led].uf8_led,
                                                         brightness::kTable[lcd].uf1_lcd)) {
                        ++sent_;
                        dev_.send(std::move(fr));
                    }
                }
                if (uf8_) uf8_->pushLight(a, led, lcd);
                if (uc1_) uc1_->pushLight(a, led, lcd);
            };
            // A new step, or a surface that just came up at its own levels:
            // light it at the steps, unless the surfaces sleep.
            if ((led != lightLed || lcd != lightLcd || (uf1Open && !lightUf1) || (uf8Open && !lightUf8)
                 || (uc1Open && !lightUc1))
                && !sleep_.asleep.load())
                push(false);
            lightLed = led; lightLcd = lcd;
            // Switched OFF while dark: light it, as the extension's setter
            // does. Only on that change: asked every pass, it lit the
            // surface 33 ms after "Sleep now" whenever idle sleep was off.
            if (sleep_.enabled.exchange(sc.sleepEnabled) && !sc.sleepEnabled)
                sleep_.set(false, steadyMs(), push);
            sleep_.minutes.store(sc.sleepMinutes);
            sleep_.tick(steadyMs(), /*busy*/ false, push);
        }
        lightUf1 = uf1Open;
        lightUf8 = uf8Open;
        lightUc1 = uc1Open;

        // ⇨ ONE PASS OF THE SIDE-CAR PAINTER, the extension's own. It paints
        // "no TotalMix" when the link is down, so it runs whenever the surface
        // is open, not only when the mixer answers.
        // ⇨ WHICH FACE: an extension's, asked for by a show action or the menu
        // (ExtFace.h requestShow), the same one again goes back to TotalMix.
        {
            std::string want;
            if (orc::ext::takeShow(orc::ext::kSurfaceUf1, want)) {
                for (std::size_t i = 0; i < uf1Ext_.size(); ++i)
                    if (uf1Ext_[i]->id() == want && uf1Ext_[i]->alive())
                        uf1Mode_.store(uf1ExtNow_() == static_cast<int>(i) ? -1 : static_cast<int>(i));
                if (want.empty()) uf1Mode_.store(-1);   // the menu's "TotalMix"
            }
            // A daw_slot_* key on the UF1 brings the DAW (DawBridge.h).
            if (orc::daw::bridge().takeShowUf1Request() && uf1Daw_ >= 0) uf1Mode_.store(uf1Daw_);
            // ⇨ WITHOUT TOTALMIX THE UF1 SHOWS THE DAW (Frank 15.12.2026): while
            // a DAW is connected and nothing else was asked for.
            if (!use.enabled && uf1Mode_.load() < 0 && uf1Daw_ >= 0 && uf1Ext_[static_cast<size_t>(uf1Daw_)]->alive())
                uf1Mode_.store(uf1Daw_);
            const int m = uf1ExtNow_();
            if (m != extPainted) {
                // ⛔ THE EDGE REPAINTS EVERYTHING: whoever comes next believes
                // nothing the other left on the glass.
                if (extPainted >= 0) uf1Ext_[static_cast<size_t>(extPainted)]->leave();
                extPainted = m;
                force = true;
                faceCache = rmef::Cache{};
                ptCache.fill(0);
                skCache = uf1sk::RowCache{};
                orc::ext::setShowing(orc::ext::kSurfaceUf1, m >= 0 ? uf1Ext_[static_cast<size_t>(m)]->id() : std::string());
            }
        }
        // ⇨ WHO OWNS WHICH CELL THIS PASS (plan 19, F1): the overlays on what shows
        // now. A change of owned cells repaints everything under them once, so a
        // cell let go is the painter's again on the glass.
        {
            const int under = extPainted < 0 ? orc::ext::kUnderTotalMix
                            : extPainted == uf1Daw_ ? orc::ext::kUnderDaw : orc::ext::kUnderFaces;
            auto next = std::make_shared<const Uf1OverMap>(buildUf1OverMap(uf1Ov_, under));
            for (const auto& o : ovMap->ovs) {
                bool still = false;
                for (const auto& n : next->ovs) still = still || n == o;
                if (!still) o->input().leave();
            }
            const std::string claims = next->claims();
            if (claims != ovClaims) { ovClaims = claims; force = true; }
            ovMap = next;
            std::lock_guard<std::mutex> lk(uf1OvMu_);
            uf1OvMap_ = ovMap;
        }
        if (dev_.isOpen()) {
            const bool forced = force;
            if (extPainted >= 0) uf1Ext_[static_cast<size_t>(extPainted)]->paint(out, extHooks, force);
            else                 rmef::paint(faceCache, in_, host, out, force);
            if (!ovMap->empty() || forced) ovPaint.paint(*ovMap, ovGate, ovOut, host.faderTouched, forced);
            force = false;
            // The meter layout's Analogue, RTA and Loudness run without the cycle
            // (ExtUf1Face::paced).
            cycleActive_.store(extPainted < 0 || uf1Ext_[static_cast<size_t>(extPainted)]->paced());
        } else {
            cycleActive_.store(false);
        }

        // ⇨ AND THE UF8: open it, retry it, paint TotalMix on it. Or leave it
        // alone, switched off on its page.
        if (uf8_) {
            uf8_->setLayerKeys(use.layerKeys);
            if (use.uf8Enabled) uf8_->tick(/*yielding*/ false);
            else                uf8_->off();
        }
        // ⇨ AND THE UC1 (block U): TotalMix on the selected channel.
        if (uc1_) {
            uc1_->setTotalMixOn(use.enabled);
            if (use.uc1Enabled) uc1_->tick(/*yielding*/ false);
            else                uc1_->off();
        }

        // ⇨ THE DAW BRIDGE (ORC DAW Bridge plan, stage 2): listening while it is
        // switched on and the UF8 is in use, on the port rme.json says.
        // And for the extensions' app parts (LP1): the socket runs while any wants
        // it, the DAW slots only on the old terms.
        {
            const bool daw = orc::daw::kShipped && use.dawEnabled && use.uf8Enabled;
            const orc::ext::Host* h = orc::ext::Host::current();
            const bool peers = orc::ext::kShipped && h && h->anyPeer();
            orc::daw::bridge().setSlotsOpen(daw);
            lastDawPort = use.dawPort;
            orc::daw::server().keep(daw || peers, use.dawPort);
        }
        // And its MIDI ports (DawMidi.h), on the same terms: only while ORC has
        // the UF8, so REAPER's MIDI list never shows them. One per slot that is on.
        {
            orc::daw::PortPlan plan;
            for (size_t i = 0; i < plan.size(); ++i) {
                // The dialect is the profile's (Frank 15.12.2026); rme.json's only
                // for a profile ORC does not have.
                const auto prof = orc::daw::findProfile(use.dawSlots[i].profile);
                plan[i] = { use.dawSlots[i].on, prof ? prof->dialect : use.dawSlots[i].dialect,
                            use.dawSlots[i].profile };
            }
            orc::daw::midiPorts().keep(orc::daw::kShipped && use.dawEnabled && use.uf8Enabled, plan);
        }

        // ⇨ orc.on("daw") (plan 19, F2): the bridge changed (anything but the
        // meters), once per pass at most.
        {
            static std::uint64_t dawGen = 0;
            const std::uint64_t g = orc::daw::bridge().generation();
            if (g != dawGen) {
                dawGen = g;
                if (orc::ext::kShipped)
                    if (auto* h = orc::ext::Host::current()) h->postEventAll("daw");
            }
        }

        // Hue, OBS and DynaMount: whatever a manager marked changed, to ORC's
        // own files (OrcModes).
        orc::modes::saveIfDirty();
        // rme.json too, when a key changed it (the brightness actions); the
        // settings window saves its own edits at once.
        orc::saveRmeConfigIfDirty();

        std::this_thread::sleep_for(std::chrono::milliseconds(33));
    }
    cycleActive_.store(false);

    orc::logLine("ORC: surface closing.\n");
    std::fflush(stdout);
}

// ⇨ THE PACER, ORC'S HALF. The cycle itself is the extension's
// (uf1pace::emitCycle); this is only the loop around it. The extension's loop
// is locked to the meter plug-in's frames and falls back to the ceiling when
// none arrive, which in the side-car is always, because the side-car never
// sets `seq`. So ORC runs on the ceiling, and the wire sees the same spacing.
void Surface::pacerLoop_()
{
    using namespace std::chrono;
    auto slot = steady_clock::now();
    while (!quit_.load()) {
        if (!cycleActive_.load() || !dev_.isOpen()) {
            std::this_thread::sleep_for(milliseconds(5));
            slot = steady_clock::now();
            continue;
        }
        std::this_thread::sleep_until(slot + uf1pace::kCeiling);
        slot = steady_clock::now();
        std::shared_ptr<const uf1pace::Parts> snap;
        {
            std::lock_guard<std::mutex> lk(cycMx_);
            snap = cycle_;
        }
        if (snap && dev_.isOpen()) uf1pace::emitCycle(dev_, *snap, slot);
    }
}

} // namespace orc
