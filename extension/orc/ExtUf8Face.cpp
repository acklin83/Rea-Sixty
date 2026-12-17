// ⇨ AN EXTENSION ON THE UF8 (plan .local-docs/orc-extensions-plan.md, block F,
// stage 2). Paints the latest Uf8Show the script left (ExtFace.h) and hands the
// controls back through its Uf8Link. Nothing here calls a script or waits for one.

#include "ExtUf8Face.h"

#include "Palette.h"
#include "Protocol.h"
#include "TrackName.h"
#include "Uf8Fader.h"

#include <algorithm>
#include <atomic>
#include <cmath>

namespace orc {

namespace {

using namespace uf8key;

// The value line under the name: as long as Rea-Sixty's room strips use it
// (Uf8ModeViews.h, "X50  Y0   R90  OFF").
constexpr std::size_t kValueChars = 19;

std::string cell(const std::string& utf8, std::size_t width)
{
    std::string s = utf8ToLatin1(utf8);
    if (s.size() > width) s.resize(width);
    return s;
}

class ExtensionFace final : public Uf8Face {
  public:
    explicit ExtensionFace(std::shared_ptr<ext::Uf8Link> link) : link_(std::move(link)) {}

    void frame(Uf8FaceFrame& out) override
    {
        shown_.store(true);
        const auto show = link_->show();
        // The face's name where the DAW face shows the DAW's (12 characters).
        const std::string title = cell(link_->name(), 12);
        for (int s = 0; s < ext::kUf8Strips; ++s) {
            uf8strips::View& v = out.views[static_cast<size_t>(s)];
            const ext::Uf8SoftKey& k = show->soft[static_cast<size_t>(s)];
            v.slotLabel = cell(k.label, uf8::kUf8ScribbleChars);
            v.topKey    = k.lamp;
            v.topKeyRgb = k.rgb;
            const ext::Uf8Strip& st = show->strips[static_cast<size_t>(s)];
            if (!st.present) { v.ringMode = 0x03; continue; }
            v.upper     = cell(st.name, uf8::kUf8ScribbleChars);
            v.csType    = st.type.empty() ? title : cell(st.type, 12);
            v.chanNum   = cell(st.number, 3);
            // The readout is a 6-character value and a 2-character unit cell
            // (uf8::buildFaderDbReadout). Without a unit, characters 7 and 8 of
            // the readout go into the unit cell, so 8 characters still show.
            {
                const std::string ro = cell(st.readout, st.unit.empty() ? uf8::kUf8ScribbleChars : 6);
                v.faderText = ro.substr(0, std::min<std::size_t>(ro.size(), 6));
                v.faderUnit = st.unit.empty() ? (ro.size() > 6 ? ro.substr(6) : std::string()) : cell(st.unit, 2);
            }
            v.valueLine = cell(st.value, kValueChars);
            v.sel       = st.sel;
            v.selRgb    = st.hasSelRgb ? st.selRgb : st.hasRgb ? st.rgb : 0xFFFFFFu;
            v.cut       = st.cut;
            v.solo      = st.solo;
            v.cutRgb    = st.hasCutRgb  ? (st.cutRgb  ? st.cutRgb  : 0x000001u) : 0;   // black stays black, not "class"
            v.soloRgb   = st.hasSoloRgb ? (st.soloRgb ? st.soloRgb : 0x000001u) : 0;
            // ⛔ The motor never fights the hand: the surface drives a strip only
            // while it is not touched (uf8strips::paintStrip), and after the
            // release it goes to the latest value here.
            v.drive     = st.fader >= 0;
            if (v.drive)
                v.faderPb = static_cast<std::uint16_t>(std::clamp(st.fader, 0.0, 1.0) * uf8fader::kPbMax + 0.5);
            if (st.ring >= 0 && st.bipolar) {
                // ⛔ 0x08, as Rea-Sixty sends its bipolar rings (main.cpp, the
                // V-Pot pass); Protocol.h's comment names 0x02.
                v.ring     = uf8::vpotPosBipolar(st.ring * 2.0 - 1.0);
                v.ringMode = 0x08;
            } else if (st.ring >= 0) {
                v.ring     = uf8::vpotPosUnipolar(st.ring);
                v.ringMode = 0x01;
            } else {
                v.ringMode = 0x03;
            }
            out.colour[static_cast<size_t>(s)] = st.hasRgb && st.rgb ? uf8::quantize(st.rgb) : 0;
            // the VU bytes, 0..31, left and right
            out.vu[static_cast<size_t>(s * 2)]     = static_cast<std::uint8_t>(std::lround(st.meterL * 31.0));
            out.vu[static_cast<size_t>(s * 2 + 1)] = static_cast<std::uint8_t>(std::lround(st.meterR * 31.0));
            out.grComp[static_cast<size_t>(s)] = uf8::grByteFromDb(st.grComp);
            out.grGate[static_cast<size_t>(s)] = uf8::grByteFromDb(st.grGate);
        }
    }

    void faderMoved(int s, double lin) override { link_->fader(s, lin); }
    void faderTouched(int s) override           { link_->touch(s, true); }
    void faderReleased(int s) override          { link_->touch(s, false); }
    void vpot(int pot, int delta) override      { link_->vpot(pot, delta); }
    void softKey(int k, bool pressed) override  { link_->softKey(k, pressed); }

    // The lamps of the keys besides the strips: what the script showed. A key it
    // left out is dark, a user key (QUICK, NAV ..., NORM ...) shows its binding.
    void lamps(Uf8FaceLamps& out) override
    {
        const auto show = link_->show();
        for (int id = 0; id < 128; ++id) {
            const auto u = static_cast<std::uint8_t>(id);
            if (!ext::uf8KeyName(u)) continue;
            const ext::KeyLamp& k = show->keys[static_cast<size_t>(id)];
            const int lamp = k.set ? k.lamp : 0;
            const std::int64_t col = k.set && k.hasRgb ? static_cast<std::int64_t>(k.rgb) : kLampTable;
            if (u >= kSendPlugin1 && u < kSendPlugin1 + 8) {
                out.sendPlugin[static_cast<size_t>(u - kSendPlugin1)] = { lamp, col };
            } else if (u == kPageLeft || u == kPageRight) {
                (u == kPageLeft ? out.page.left : out.page.right) = lamp > 0;
                out.pageKey[u == kPageLeft ? 0 : 1] = { lamp, col };
            } else if (u == kBankLeft || u == kBankRight) {
                (u == kBankLeft ? out.bank.left : out.bank.right) = lamp > 0;
                out.bankNav[u == kBankLeft ? 0 : 1] = { lamp, col };
            } else if (u >= kVpotBank && u < kVpotBank + 6) {
                out.bankKey[static_cast<size_t>(u - kVpotBank)] = { lamp, col };
            } else {
                const bool userKey = u == 0x43 || u == 0x44 || u == 0x45 || (u >= 0x70 && u <= 0x75);
                out.key[static_cast<size_t>(id)]    = k.set ? lamp : userKey ? -1 : 0;
                out.keyCol[static_cast<size_t>(id)] = col;
            }
        }
        out.panOffered = true;
        out.ownNav     = true;
    }

    int bankKeyLamp(int idx) const override
    {
        if (idx < 0 || idx >= 6) return 0;
        const ext::KeyLamp& k = link_->show()->keys[static_cast<size_t>(kVpotBank + idx)];
        return k.set ? k.lamp : 0;
    }

    // ⇨ EVERY KEY IS THE EXTENSION'S (Frank 12.12.2026: "immer alles"), pressed
    // and let go. The surface keeps LAYER 1-3, 360 and the keys with a show
    // action and never hands them here; the soft keys come through softKey.
    bool key(std::uint8_t id, bool pressed) override
    {
        if (id >= kStripKeys && id < kStripKeys + 24) {
            const int s = (id - kStripKeys) / 3;
            link_->key(s, static_cast<ext::StripKey>((id - kStripKeys) % 3), pressed);   // SOLO, CUT, SEL
            return true;
        }
        if (id >= kVpotPush1 && id < kVpotPush1 + 8) {
            link_->key(id - kVpotPush1, ext::StripKey::Push, pressed);
            return true;
        }
        link_->button(id, pressed);
        return true;
    }

    // The CHANNEL encoder too: Main belongs to TotalMix and comes with it.
    bool channelTurn(int delta) override
    {
        link_->channel(delta);
        return true;
    }

    // The surface hands every key to key() first; a press that still arrives
    // here is the same press.
    void button(std::uint8_t id) override { (void)key(id, true); }

    // Once per time on the glass: the surface may say it twice at one edge (the
    // LAYER key, then the paint that sees the new mode).
    void leave() override
    {
        if (shown_.exchange(false)) link_->leave();
    }

  private:
    const std::shared_ptr<ext::Uf8Link> link_;
    std::atomic<bool>                   shown_{false};
};

} // namespace

std::unique_ptr<Uf8Face> makeExtensionFace(std::shared_ptr<ext::Uf8Link> link)
{
    return std::make_unique<ExtensionFace>(std::move(link));
}

} // namespace orc
