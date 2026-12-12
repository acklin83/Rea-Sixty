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
            v.csType    = title;
            v.faderText = cell(st.readout, uf8::kUf8ScribbleChars);
            v.faderUnit = "";
            v.valueLine = cell(st.value, uf8::kUf8ScribbleChars);
            v.sel       = st.sel;
            v.selRgb    = st.hasRgb ? st.rgb : 0xFFFFFFu;
            v.cut       = st.cut;
            v.solo      = st.solo;
            // ⛔ The motor never fights the hand: the surface drives a strip only
            // while it is not touched (uf8strips::paintStrip), and after the
            // release it goes to the latest value here.
            v.drive     = st.fader >= 0;
            if (v.drive)
                v.faderPb = static_cast<std::uint16_t>(std::clamp(st.fader, 0.0, 1.0) * uf8fader::kPbMax + 0.5);
            if (st.ring >= 0) {
                v.ring     = uf8::vpotPosUnipolar(st.ring);
                v.ringMode = 0x01;
            } else {
                v.ringMode = 0x03;
            }
            out.colour[static_cast<size_t>(s)] = st.hasRgb && st.rgb ? uf8::quantize(st.rgb) : 0;
            const auto vu = static_cast<std::uint8_t>(std::lround(st.meter * 31.0));   // the VU byte, 0..31
            out.vu[static_cast<size_t>(s * 2)]     = vu;
            out.vu[static_cast<size_t>(s * 2 + 1)] = vu;
        }
    }

    void faderMoved(int s, double lin) override { link_->fader(s, lin); }
    void faderTouched(int s) override           { link_->touch(s, true); }
    void faderReleased(int s) override          { link_->touch(s, false); }
    void vpot(int pot, int delta) override      { link_->vpot(pot, delta); }
    void softKey(int k, bool pressed) override  { link_->softKey(k, pressed); }

    void button(std::uint8_t id) override
    {
        if (id >= kStripKeys && id < kStripKeys + 24) {
            const int s = (id - kStripKeys) / 3;
            link_->key(s, static_cast<ext::StripKey>((id - kStripKeys) % 3));   // SOLO, CUT, SEL
            return;
        }
        if (id >= kVpotPush1 && id < kVpotPush1 + 8) link_->key(id - kVpotPush1, ext::StripKey::Push);
    }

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
