#include "Uf8Faces.h"

#include "Bindings.h"
#include "DawBridge.h"
#include "DawMcu.h"
#include "DawProfileStore.h"
#include "DynaMountManager.h"
#include "HueManager.h"
#include "Palette.h"
#include "Protocol.h"
#include "RmeManager.h"
#include "RmeSoftKeys.h"
#include "RoomCells.h"
#include "SelsetBank.h"
#include "TrackName.h"
#include "Uf1Text.h"
#include "Uf8Fader.h"
#include "Uf8ModeViews.h"

#include <algorithm>

namespace rme  = reasixty::rme;
namespace rmei = reasixty::rme::input;
namespace u8s  = reasixty::rme::uf8side;

namespace orc {

namespace {

using namespace uf8key;

// A soft key held this long is a long press (the bindings engine's 500 ms).
constexpr std::int64_t kLongPressMs = 500;

// The colour bar's palette index for an RGB, as ColorSync does it.
std::uint8_t barIndex(std::uint32_t rgb)
{
    return rgb == 0 ? 0x00 : uf8::quantize(rgb);
}

void send(const u8s::Writes& w)
{
    auto& mgr = rme::manager();
    for (const auto& [addr, val] : w) mgr.send(addr, val);
}

// ── TotalMix ─────────────────────────────────────────────────────────────────
// ORC's ground state: the mixer on the strips, the rules Uf8Rme's (shared with
// Rea-Sixty's side-car).
class TotalMixFace final : public Uf8Face {
  public:
    explicit TotalMixFace(Uf8FaceCtx& c) : c_(c) {}

    // ⇨ THE SOFT KEYS BELONG TO THE MODE (Frank 29.10.2026). TotalMix: the bank
    // V-POT / 1-5 picked, which is the UF1's bank too, both halves at once (keys
    // 1-4 the first, 5-8 the second); OBS scenes are a bank kind there.
    std::array<u8s::SoftCell, 8> softCells()
    {
        namespace bnd = uf8::bindings;
        // A bank that went out of use (ORC's Soft Keys page) falls back to the first.
        if (c_.scBank.load() >= bnd::uf1SideCarBankInUseCount(bnd::kUf1SideCarSetRme)) c_.scBank.store(0);
        return rme::softkeys::uf8Row(bnd::uf1SideCarBankBase(bnd::kUf1SideCarSetRme) + c_.scBank.load(), &c_.in);
    }

    void frame(Uf8FaceFrame& out) override
    {
        auto& mgr = rme::manager();
        const rme::Config cfg = mgr.config();
        const rme::State  st  = mgr.snapshot();
        u8s::follow(st, c_.in, c_.side);
        const u8s::Frame fr = u8s::frame(st, c_.in, c_.side, cfg, softCells());
        out.views  = fr.strips;
        out.colour = fr.colour;
        out.vu     = fr.vu;
    }

    void lamps(Uf8FaceLamps& out) override
    {
        const rme::State  st  = rme::manager().snapshot();
        const rme::Config cfg = rme::manager().config();
        // SEND/PLUG-IN: the submix keys with their colours (Uf8Rme::submixKeyLed,
        // shared with Rea-Sixty).
        for (int k = 0; k < 8; ++k) {
            const u8s::KeyLed l = u8s::submixKeyLed(st, c_.in, cfg, k);
            out.sendPlugin[static_cast<size_t>(k)] = { l.state, l.cue ? kLampCue : static_cast<std::int64_t>(l.rgb) };
        }
        out.page       = u8s::pageLamps(st, c_.in, c_.side, cfg);
        out.bank       = u8s::bankLamps(st, c_.in, c_.side);
        out.panOffered = true;
    }

    // V-POT / 1-5: the bank, 1-6, when there is one (Soft Keys page). The UF1
    // shows the same bank, from its first half, as after its own < >.
    int bankKeyLamp(int idx) const override
    {
        namespace bnd = uf8::bindings;
        if (idx >= bnd::uf1SideCarBankInUseCount(bnd::kUf1SideCarSetRme)) return 0;
        return c_.scBank.load() == idx ? 2 : 1;
    }

    void faderMoved(int s, double lin) override
    {
        const rme::State st = rme::manager().snapshot();
        send(u8s::fader(st, c_.in, c_.side, s, lin));
    }

    void vpot(int pot, int delta) override
    {
        auto& mgr = rme::manager();
        const rme::State  st  = mgr.snapshot();
        const rme::Config cfg = mgr.config();
        // A V-Pot's: the speed from the UF8 page on top (Frank 30.10.2026).
        send(u8s::vpot(st, c_.in, c_.side, cfg, pot, delta, cfg.uf8PotSpeed * c_.scale(), c_.nowMs()));
    }

    // TotalMix keys follow press and release (the bindings decide). In STRIP's
    // channel view the eight keys pick the page instead.
    void softKey(int k, bool pressed) override
    {
        if (c_.side.chanView.load()) {
            if (pressed) {
                auto& mgr = rme::manager();
                send(u8s::pickPage(mgr.snapshot(), c_.in, c_.side, mgr.config(), k));
            }
            return;
        }
        namespace bnd = uf8::bindings;
        rme::softkeys::press(bnd::uf1SideCarBankBase(bnd::kUf1SideCarSetRme) + c_.scBank.load(),
                             k / 4, k % 4, pressed, {}, &c_.in, c_.shiftNow());
    }

    void button(std::uint8_t id) override
    {
        auto& mgr = rme::manager();
        const rme::State  st  = mgr.snapshot();
        const rme::Config cfg = mgr.config();
        auto& in   = c_.in;
        auto& side = c_.side;
        if (id >= kStripKeys && id < kStripKeys + 24) {
            const int s = (id - kStripKeys) / 3;
            switch ((id - kStripKeys) % 3) {
                case 0: send(u8s::solo(st, in, side, s)); break;
                case 1: send(u8s::cut(st, in, side, s));  break;
                case 2: u8s::sel(st, in, side, s);         break;
            }
            return;
        }
        if (id >= kVpotPush1 && id < kVpotPush1 + 8) {
            send(u8s::vpotPush(st, in, side, cfg, id - kVpotPush1, c_.nowMs()));
            return;
        }
        if (id >= kSendPlugin1 && id < kSendPlugin1 + 8) {
            if (c_.shiftNow()) send(u8s::cueKey(st, cfg, id - kSendPlugin1));
            else               u8s::pickSubmix(st, in, cfg, id - kSendPlugin1);
            return;
        }
        rmei::Writes w;
        switch (id) {
            case kBankLeft:   u8s::shiftWindow(st, in, side, -8); break;
            case kBankRight:  u8s::shiftWindow(st, in, side, +8); break;
            case kPageLeft:
                if (side.chanView.load()) u8s::stepPage(st, in, side, cfg, -1);
                else                      u8s::shiftWindow(st, in, side, -1);
                break;
            case kPageRight:
                if (side.chanView.load()) u8s::stepPage(st, in, side, cfg, +1);
                else                      u8s::shiftWindow(st, in, side, +1);
                break;
            // The nav cross, as on the UF1 (RmeInput::button, Frank 29.10.): rows,
            // submix, TotalMix' window.
            case kZoomUp:     rmei::stepRow(in, -1); break;
            case kZoomDown:   rmei::stepRow(in, +1); break;
            case kZoomLeft:   rmei::stepSubmix(in, st, cfg, -1); break;
            case kZoomRight:  rmei::stepSubmix(in, st, cfg, +1); break;
            case kZoomCenter: {
                rmei::Host h;
                h.online = [] { return rme::manager().link() == rme::LinkState::Online; };
                rmei::toggleWindow(in, h, w);
                break;
            }
            // A push on the CHANNEL encoder too, as on the UF1, where it opens
            // STRIP (Frank 29.10.2026).
            case kPlugin:
            case kChannelPush: u8s::toggleChannelView(st, in, side); break;
            case kPan:         u8s::togglePanOnPots(side); break;
            default: break;
        }
        send(w);
    }

  private:
    Uf8FaceCtx& c_;
};

// ── Hue and DynaMount ────────────────────────────────────────────────────────
// The cells are Uf8ModeViews' (Rea-Sixty's own), the strips without a lamp or a
// stand dark, the soft keys the scenes or presets (RoomCells). Scenes and
// presets act on release, so a long press can mean something else.
class RoomFace : public Uf8Face {
  public:
    explicit RoomFace(Uf8FaceCtx& c) : c_(c) {}

    void frame(Uf8FaceFrame& out) override
    {
        const bool flip = c_.flip.load();
        for (int s = 0; s < 8; ++s) {
            uf8strips::View& v = out.views[static_cast<size_t>(s)];
            const roomcells::Cell k = softCell(s);
            if (k.present) {
                v.slotLabel = utf8ToLatin1(k.label);
                if (v.slotLabel.size() > uf8::kUf8ScribbleChars) v.slotLabel.resize(uf8::kUf8ScribbleChars);
                v.topKey    = k.led;
                v.topKeyRgb = k.hasRgb ? k.rgb : 0xFFFFFFu;
            } else {
                // An absent key: what an empty SoftCell gave before (Uf8Rme.h).
                const u8s::SoftCell none{};
                v.slotLabel = utf8ToLatin1(none.label);
                v.topKey    = none.lamp;
                v.topKeyRgb = none.rgb;
            }
            uf8modes::Cells c;
            std::uint32_t rgb = 0;
            if (!strip(s, flip, c, rgb)) { v.ringMode = 0x03; continue; }
            v.upper     = c.upper;
            v.csType    = c.csType;
            v.chanNum   = c.chanNum;
            v.faderText = c.faderText;
            v.faderUnit = "";
            v.valueLine = c.valueLine;
            v.drive     = true;
            v.faderPb   = static_cast<std::uint16_t>(std::clamp(c.fader01, 0.0, 1.0) * uf8fader::kPbMax + 0.5);
            v.ring      = uf8::vpotPosUnipolar(c.ring);
            v.ringMode  = 0x01;
            out.colour[static_cast<size_t>(s)] = barIndex(rgb);
        }
    }

    void softKey(int k, bool pressed) override
    {
        if (pressed) { keyDownMs_[static_cast<size_t>(k)].store(c_.nowMs()); return; }
        const bool longPress = c_.nowMs() - keyDownMs_[static_cast<size_t>(k)].load() >= kLongPressMs;
        released(k, longPress);
    }

  protected:
    virtual roomcells::Cell softCell(int k) = 0;
    // The strip's cells and colour; false = nothing on this strip (dark).
    virtual bool strip(int s, bool flip, uf8modes::Cells& c, std::uint32_t& rgb) = 0;
    virtual void released(int k, bool longPress) = 0;

    Uf8FaceCtx& c_;
    std::array<std::atomic<std::int64_t>, 8> keyDownMs_{};
};

class HueFace final : public RoomFace {
  public:
    using RoomFace::RoomFace;

    void faderMoved(int s, double lin) override
    {
        auto& hm = uf8::hue::manager();
        const int slot = hm.slotForStrip(s);
        if (slot >= 0) hm.setFader(slot, lin, /*released=*/false);   // streamed, the manager paces it
    }
    // A lamp gets its last value as the released one, as Rea-Sixty does.
    void faderReleased(int s) override
    {
        auto& hm = uf8::hue::manager();
        const int slot = hm.slotForStrip(s);
        if (slot >= 0) hm.setFader(slot, hm.liveBri01(slot), /*released=*/true);
    }
    void vpot(int pot, int delta) override
    {
        auto& hm = uf8::hue::manager();
        const int slot = hm.slotForStrip(pot);
        if (slot >= 0) hm.nudgePot(slot, delta, c_.flip.load());
    }
    void button(std::uint8_t id) override
    {
        auto& hm = uf8::hue::manager();
        if (id >= kStripKeys && id < kStripKeys + 24) {
            const int slot = hm.slotForStrip((id - kStripKeys) / 3);
            if (slot < 0) return;
            switch ((id - kStripKeys) % 3) {
                case 0: hm.soloLight(slot); break;   // SOLO: this one on, the others dark
                case 1: hm.toggleOn(slot);  break;   // CUT: on / off
                default: break;                       // SEL picks the UF1's lamp in Rea-Sixty only
            }
            return;
        }
        if (id >= kVpotPush1 && id < kVpotPush1 + 8) {
            const int slot = hm.slotForStrip(id - kVpotPush1);
            if (slot >= 0) hm.pushPot(slot);
        }
    }

  protected:
    roomcells::Cell softCell(int k) override { return roomcells::hueScene(k); }
    bool strip(int s, bool flip, uf8modes::Cells& c, std::uint32_t& rgb) override
    {
        auto& hm = uf8::hue::manager();
        const int slot = hm.slotForStrip(s);
        if (slot < 0) return false;
        c   = uf8modes::hue(hm, slot, flip);
        rgb = uf8modes::hueRgb(hm, slot);
        return true;
    }
    // Hue: push recalls, long starts it moving (Rea-Sixty's HueScenes bank).
    void released(int k, bool longPress) override
    {
        uf8::hue::manager().recallSceneSlot(k, /*dynamic=*/longPress);
    }
};

class DynaFace final : public RoomFace {
  public:
    using RoomFace::RoomFace;

    // A stand's fader is sent on release (Frank 2026-06-28): the position under
    // the hand waits here.
    void faderMoved(int s, double lin) override
    {
        if (uf8::dynamount::manager().mountForStrip(s) >= 0) {
            pendingNorm_[static_cast<size_t>(s)].store(lin);
            pending_[static_cast<size_t>(s)].store(true);
        }
    }
    // Release: a stand moves once now (FLIP picks the axis).
    void faderReleased(int s) override
    {
        auto& dm = uf8::dynamount::manager();
        const int mnt = dm.mountForStrip(s);
        if (mnt >= 0 && pending_[static_cast<size_t>(s)].exchange(false)) {
            const double norm = pendingNorm_[static_cast<size_t>(s)].load();
            if (c_.flip.load()) dm.setDistance(mnt, norm);
            else                dm.setHorizontal(mnt, norm);
        }
    }
    void vpot(int pot, int delta) override
    {
        auto& dm = uf8::dynamount::manager();
        const int mnt = dm.mountForStrip(pot);
        if (mnt >= 0) dm.nudgeRotation(mnt, delta);
    }
    void button(std::uint8_t) override {}   // a stand has no keys of its own (as in Rea-Sixty)
    void leave() override
    {
        for (auto& p : pending_) p.store(false);
    }

  protected:
    roomcells::Cell softCell(int k) override { return roomcells::dynaPreset(k); }
    bool strip(int s, bool flip, uf8modes::Cells& c, std::uint32_t& rgb) override
    {
        auto& dm = uf8::dynamount::manager();
        const int mnt = dm.mountForStrip(s);
        if (mnt < 0) return false;
        c   = uf8modes::dyna(dm, mnt, flip, pending_[static_cast<size_t>(s)].load(),
                             pendingNorm_[static_cast<size_t>(s)].load());
        rgb = uf8modes::dynaRgb(dm, mnt);
        return true;
    }
    // DynaMount: the Selection Sets' gestures (selbank::op, as Rea-Sixty's
    // DynaMountPresets bank): push recalls, long stores into an empty slot, FINE
    // + push stores over.
    void released(int k, bool longPress) override
    {
        auto& dm = uf8::dynamount::manager();
        const int gesture = longPress ? 4 : (c_.fineHeld.load() ? 1 : 0);
        switch (selbank::op(gesture, dm.preset(k).defined())) {
            case selbank::Op::Recall: dm.recallPreset(k); break;
            case selbank::Op::Save:   if (dm.definedCount() > 0) dm.storePreset(k); break;
            case selbank::Op::Clear:  dm.clearPreset(k); break;
            default: break;
        }
    }

  private:
    std::array<std::atomic<bool>, 8>   pending_{};
    std::array<std::atomic<double>, 8> pendingNorm_{};
};

// ── the DAW ──────────────────────────────────────────────────────────────────
// What the bridge's active slot says, painted as Rea-Sixty paints a track: the
// name on top, the DAW's own fader and pan texts (never recomputed here: ORC does
// not know the DAW's fader law), the colour bar, SOLO / CUT / SEL, the meters. A
// strip the DAW sent nothing for is dark.
class DawFace final : public Uf8Face {
  public:
    explicit DawFace(Uf8FaceCtx& c) : c_(c) {}

    void frame(Uf8FaceFrame& out) override
    {
        const daw::Slot sl = daw::bridge().activeSnapshot();
        const auto prof = profileOf_(sl);
        std::string dawName = utf8ToLatin1(sl.daw.empty()
            ? "DAW " + std::to_string(daw::bridge().active() + 1) : sl.daw);
        if (dawName.size() > 12) dawName.resize(12);
        const int bank = softBank_.load();
        for (int s = 0; s < 8; ++s) {
            uf8strips::View& v = out.views[static_cast<size_t>(s)];
            // The profile's soft key above the strip, also over a strip without a
            // track: its label, lit while the DAW lights that key.
            if (prof) {
                const daw::ProfileKey& k = prof->soft[static_cast<size_t>(bank)][static_cast<size_t>(s)];
                v.slotLabel = k.label;
                v.topKey    = k.action.empty() ? 0 : lit_(sl, k.action, c_.nowMs ? c_.nowMs() : 0) ? 2 : 1;
            }
            const daw::Channel& ch = sl.ch[static_cast<size_t>(s)];
            if (!ch.present) { v.ringMode = 0x03; continue; }
            v.upper = utf8ToLatin1(ch.name);
            if (v.upper.size() > uf8::kUf8ScribbleChars) v.upper.resize(uf8::kUf8ScribbleChars);
            v.csType    = dawName;
            v.chanNum   = std::to_string(sl.first + s + 1);
            v.faderText = utf8ToLatin1(ch.faderText);
            v.faderUnit = "";
            v.valueLine = uf8ValueLine("Pan", utf8ToLatin1(ch.panText));
            v.ring      = uf8::vpotPosPan(ch.pan * 2.0 - 1.0);
            v.ringMode  = 0x01;   // pan is a line, unipolar (Frank 2026-08-19)
            // SEL shows arming in REC (SSL's profiles, UF8 User Guide p. 41).
            v.sel       = prof && selRec_.load() ? ch.arm : ch.sel;
            v.selRgb    = ch.hasRgb ? ch.rgb : 0xFFFFFFu;
            v.cut       = ch.mute;
            v.solo      = ch.solo;
            v.drive     = true;
            v.faderPb   = static_cast<std::uint16_t>(std::clamp(ch.fader, 0.0, 1.0) * uf8fader::kPbMax + 0.5);
            out.colour[static_cast<size_t>(s)] = ch.hasRgb ? barIndex(ch.rgb) : 0;
            out.vu[static_cast<size_t>(s * 2)]     = dbToVuByte_(ch.meterL);
            out.vu[static_cast<size_t>(s * 2 + 1)] = dbToVuByte_(ch.meterR);
        }
    }

    // BANK and PAGE lit where the window can move: left once it has, right while
    // the DAW has more tracks (or has not said how many). With a profile, the
    // global keys light from the DAW's own lamps.
    void lamps(Uf8FaceLamps& out) override
    {
        const daw::Slot sl = daw::bridge().activeSnapshot();
        if (!sl.connected) return;
        const auto prof = profileOf_(sl);
        if (!prof) {
            const bool left  = sl.first > 0;
            const bool right = sl.total == 0 || sl.first + daw::kStrips < sl.total;
            out.bank = { left, right };
            out.page = { left, right };
            return;
        }
        // The DAW moves its own window and does not say where it is: all four lit.
        out.bank = { true, true };
        out.page = { true, true };
        out.panOffered = true;
        // Every key the profile does not use is dark, every key it uses dim, a
        // key whose lamp the DAW lights bright (a blinking one blinks).
        const std::int64_t now = c_.nowMs ? c_.nowMs() : 0;
        for (int id = 0; id < 128; ++id) {
            const std::string& a = prof->global[static_cast<size_t>(id)];
            out.key[static_cast<size_t>(id)] = a.empty() ? 0 : lit_(sl, a, now) ? 2 : 1;
        }
        // The surface's own: SEND/PLUG-IN stays dark (Logic has none), FINE
        // shows the hand on it, the layers and 360 are ORC's.
        out.key[kFine] = -1;
        out.key[mcu::uf8key::Norm] = selRec_.load() ? 1 : 2;
        out.key[mcu::uf8key::Rec]  = selRec_.load() ? 2 : 1;
        out.key[mcu::uf8key::Nav]  = encNav_.load() ? 2 : 1;
    }

    int bankKeyLamp(int idx) const override
    {
        if (!profileOf_(daw::bridge().activeSnapshot())) return 0;
        return idx == softBank_.load() ? 2 : 1;
    }

    void faderMoved(int s, double lin) override { daw::bridge().setFader(s, lin); }
    void faderTouched(int s) override           { daw::bridge().touch(s, true); }
    void faderReleased(int s) override          { daw::bridge().touch(s, false); }

    void vpot(int pot, int delta) override
    {
        const daw::Slot sl = daw::bridge().activeSnapshot();
        const daw::Channel& ch = sl.ch[static_cast<size_t>(pot)];
        if (!ch.present) return;
        daw::bridge().setPan(pot, ch.pan + delta * 0.01 * c_.scale());
    }

    void softKey(int k, bool pressed) override
    {
        const auto prof = profileOf_(daw::bridge().activeSnapshot());
        if (!prof || k < 0 || k >= 8) return;
        run_(prof->soft[static_cast<size_t>(softBank_.load())][static_cast<size_t>(k)].action, pressed);
    }

    // ⇨ THE PROFILE OWNS THE UF8 (Frank B1/B2, 04.12.2026): every key but LAYER
    // 1-3 and 360, pressed and let go, and the CHANNEL encoder.
    bool key(std::uint8_t id, bool pressed) override
    {
        const daw::Slot sl = daw::bridge().activeSnapshot();
        const auto prof = profileOf_(sl);
        if (!prof) return false;
        namespace k = mcu::uf8key;
        if (id == k::Layer1 || id == k::Layer2 || id == k::Layer3 || id == k::Btn360) return false;
        auto& br = daw::bridge();
        if (id >= kStripKeys && id < kStripKeys + 24) {
            if (pressed) {
                const int s = (id - kStripKeys) / 3;
                switch ((id - kStripKeys) % 3) {
                    case 0: br.key(s, daw::Field::Solo); break;
                    case 1: br.key(s, daw::Field::Mute); break;
                    case 2: br.key(s, selRec_.load() ? daw::Field::Arm : daw::Field::Sel); break;
                }
            }
            return true;
        }
        if (id >= kVpotPush1 && id < kVpotPush1 + 8) {   // MCU's V-Select
            br.press(daw::mcuId(mcu::note::VSelect + (id - kVpotPush1)), pressed);
            return true;
        }
        if (id >= kVpotBank && id < kVpotBank + daw::kSoftBanks) {
            if (pressed) softBank_.store(id - kVpotBank);
            return true;
        }
        switch (id) {
            case k::Norm:    if (pressed) selRec_.store(false); return true;
            case k::Rec:     if (pressed) selRec_.store(true);  return true;
            case k::Nav:     if (pressed) encNav_.store(true);  return true;
            case k::EncPush: if (pressed) encNav_.store(false); return true;   // back to CHANNEL (p. 42)
            case kBankLeft:  if (pressed) br.moveWindow(-daw::kStrips); return true;
            case kBankRight: if (pressed) br.moveWindow(+daw::kStrips); return true;
            case kPageLeft:  if (pressed) br.moveWindow(-1); return true;
            case kPageRight: if (pressed) br.moveWindow(+1); return true;
            default: break;
        }
        run_(prof->global[id & 0x7F], pressed);
        return true;   // the profile's, even where it sends nothing
    }

    // CHANNEL moves the tracks one at a time, NAV jogs the playhead (p. 42).
    bool channelTurn(int delta) override
    {
        if (!profileOf_(daw::bridge().activeSnapshot())) return false;
        if (encNav_.load()) daw::bridge().jog(delta);
        else                daw::bridge().moveWindow(delta);
        return true;
    }

    void button(std::uint8_t id) override
    {
        auto& br = daw::bridge();
        if (id >= kStripKeys && id < kStripKeys + 24) {
            const int s = (id - kStripKeys) / 3;
            switch ((id - kStripKeys) % 3) {
                case 0: br.key(s, daw::Field::Solo); break;
                case 1: br.key(s, daw::Field::Mute); break;
                case 2: br.key(s, daw::Field::Sel);  break;
            }
            return;
        }
        if (id >= kVpotPush1 && id < kVpotPush1 + 8) {   // a push centres the pan
            br.setPan(id - kVpotPush1, 0.5);
            return;
        }
        switch (id) {
            case kBankLeft:  br.moveWindow(-daw::kStrips); break;
            case kBankRight: br.moveWindow(+daw::kStrips); break;
            case kPageLeft:  br.moveWindow(-1); break;
            case kPageRight: br.moveWindow(+1); break;
            default: break;
        }
    }

    void leave() override { encNav_.store(false); }

  private:
    // The profile when the active slot is an MCU port, else none: a socket
    // client keeps the stage-2 keys.
    static std::shared_ptr<const daw::Profile> profileOf_(const daw::Slot& sl)
    {
        return sl.connected && sl.dialect == "mcu" ? daw::findProfile(sl.daw) : nullptr;
    }
    // A profile key's action: an MCU key held and let go, or an ORC builtin on
    // the press (as a bound key fires it, Uf8Surface::onButton_).
    static void run_(const std::string& action, bool pressed)
    {
        if (action.empty()) return;
        if (daw::noteOfId(action) >= 0) daw::bridge().press(action, pressed);
        else if (pressed)               uf8::bindings::invokeBuiltin(action, 0);
    }
    // Lit: an MCU key while the DAW lights it (blinking blinks), an ORC builtin
    // while its state is on.
    static bool lit_(const daw::Slot& sl, const std::string& action, std::int64_t now)
    {
        if (daw::noteOfId(action) < 0) return uf8::bindings::builtinStateOf(action, 0);
        const auto it = sl.lamps.find(action);
        if (it == sl.lamps.end()) return false;
        return it->second != 2 || ((now / mcu::kBlinkHalfMs) & 1) == 0;
    }

    Uf8FaceCtx&       c_;
    std::atomic<int>  softBank_{0};
    std::atomic<bool> selRec_{false};
    std::atomic<bool> encNav_{false};
};

} // namespace

std::unique_ptr<Uf8Face> makeTotalMixFace(Uf8FaceCtx& ctx) { return std::make_unique<TotalMixFace>(ctx); }
std::unique_ptr<Uf8Face> makeHueFace(Uf8FaceCtx& ctx)      { return std::make_unique<HueFace>(ctx); }
std::unique_ptr<Uf8Face> makeDynaFace(Uf8FaceCtx& ctx)     { return std::make_unique<DynaFace>(ctx); }
std::unique_ptr<Uf8Face> makeDawFace(Uf8FaceCtx& ctx)      { return std::make_unique<DawFace>(ctx); }

} // namespace orc
