#include "ExtUc1Face.h"

#include "Palette.h"
#include "TrackName.h"
#include "Uc1Leds.h"

#include <algorithm>

namespace orc {

namespace {

std::string cut(const std::string& utf8, std::size_t n)
{
    std::string s = utf8ToLatin1(utf8);
    if (s.size() > n) s.resize(n);
    return s;
}

// 0..1 as the meters' dB: 1 is 0 dB, 0 is off, the rest 60 dB below that.
float meterDb(double v)
{
    return v <= 0.0 ? -150.f : static_cast<float>(60.0 * (v - 1.0));
}

} // namespace

void ExtUc1Face::paint(const Send& send, bool force)
{
    shown_.store(true);
    const auto show = link_->show();
    const ext::Uc1Show& s = *show;

    // ⇨ THE CENTRE SCREEN: a change is a repaint of everything, the main screen's
    // entry sequence included when it goes back there.
    if (s.screen != screen_) force = true;
    if (force) {
        screen_ = s.screen;
        cScreen_.clear();
        cHeader_.clear();
        cLarge_.clear();
        cReadout_[0].clear(); cReadout_[1].clear();
        cLamp_.fill(-1);
        for (auto& r : cRing_) r.clear();
        for (auto& m : cMeter_) for (auto& c : m) c = uc1::kIoMeterUnknown;
        grComp_ = uc1::GrLadder{};
        grGate_ = uc1::GrLadder{};
        if (s.screen == 0) {
            // The main screen, as Uc1Surface enters it.
            send(uc1::buildCentralMode(uc1::CentralMode::Main));
            send(uc1::buildBcModeDot(true));
            for (auto& f : uc1::buildMenuDot(uc1::kCellPresetsDot, false)) send(std::move(f));
            for (int z = 0; z < 2; ++z)
                send(uc1::buildDisplayInvalidate(z == 0 ? uc1::zone::kChannelStripReadout : uc1::zone::kBusCompReadout));
        }
    }

    // ── params and list: the frames and their order as Rea-Sixty's UC1Surface
    // sends EXT FUNCS (renderExtFuncsSubscreen_) and ORC its PRESETS list
    // (Uc1Surface::paintMenu_), each time anything on them changed ──────────────
    if (s.screen == 1) {
        const std::string left = cut(s.left, 12), title = cut(s.title, 12), right = cut(s.right, 12);
        const std::string header = cut(s.header, 24), value = cut(s.value, 8), unit = cut(s.unit, 6);
        const std::string key = header + "|" + left + "|" + title + "|" + right + "|" + value + "|" + unit + "|"
                              + std::to_string(s.arc) + "|" + (s.active ? "1" : "0");
        if (key != cScreen_) {
            cScreen_ = key;
            send(uc1::buildCentralMode(uc1::CentralMode::ExtFuncs));
            send(uc1::buildLcdHeader(header));
            send(uc1::buildTrackNameTripleLarge(left, title, right));
            send(uc1::buildLcdValue(value));
            send(uc1::buildLcdUnit(unit));   // the separator the arc needs, also when empty
            if (s.arc >= 0) send(uc1::buildLcdRoundIndicator(s.arc));
            send(uc1::buildMenuCommit(s.active));
        }
    } else if (s.screen == 2) {
        std::array<std::string, 5> rows;
        for (std::size_t i = 0; i < 5; ++i) rows[i] = cut(s.rows[i], 14);
        const std::string header = cut(s.header, 24), sub = cut(s.subheader, 24);
        const std::string key = header + "|" + sub + "|" + rows[0] + "|" + rows[1] + "|" + rows[2] + "|" + rows[3] + "|" + rows[4];
        if (key != cScreen_) {
            cScreen_ = key;
            send(uc1::buildCentralMode(uc1::CentralMode::PresetsSub));
            send(uc1::buildLcdHeader(header));
            send(uc1::buildPresetListScroll(rows[0], rows[1], rows[2], rows[3], rows[4]));
            send(uc1::buildLcdSubHeader(sub));
            send(uc1::buildMenuIndicator08());
            send(uc1::buildMenuCommit());
        }
    }

    // ── the centre: the names, the colour bar and its text, the number ──────────
    if (s.screen == 0) {
        const std::string left = cut(s.left, 12), title = cut(s.title, 12), right = cut(s.right, 12);
        const std::string info = cut(s.info, 12);
        const int palette = s.hasRgb && s.rgb ? uf8::quantize(s.rgb) : 0;
        const std::string key = left + "|" + title + "|" + right + "|" + info + "|"
                              + std::to_string(palette) + "|" + std::to_string(s.number);
        if (key != cHeader_) {
            cHeader_ = key;
            send(uc1::buildCentralLabel(info));
            send(uc1::buildFocusedColour(static_cast<std::uint8_t>(palette)));
            send(uc1::buildTrackNameTripleSmall(left, title, right));
            cLarge_ = uc1::buildTrackNameTripleLarge(left, title, right);
            send(std::vector<std::uint8_t>(cLarge_));
            for (auto& f : uc1::buildSevenSeg(static_cast<unsigned>(s.number))) send(std::move(f));
        }
    }

    // ── the two readout lines, as SSL 360° sends them (the main screen's) ───────
    for (int z = 0; z < 2 && s.screen == 0; ++z) {
        const std::string text = cut(z == 0 ? s.readout : s.busReadout, 32);
        if (text == cReadout_[z]) continue;
        cReadout_[z] = text;
        const auto zone = z == 0 ? uc1::zone::kChannelStripReadout : uc1::zone::kBusCompReadout;
        if (text.empty()) {
            send(uc1::buildDisplayInvalidate(zone));
            continue;
        }
        send(uc1::buildReadoutPrecursor(0x00));
        if (!cLarge_.empty()) send(std::vector<std::uint8_t>(cLarge_));
        send(uc1::buildDisplayText(zone, text, text.size()));
    }

    // ── every key's lamp: what the script showed, dark where it said nothing ───
    for (int id = 0; id < 32; ++id) {
        const auto b = static_cast<std::uint8_t>(id);
        if (!ext::uc1ButtonName(b) || uc1::cellForButton(b).bank == 0) continue;
        const ext::KeyLamp& k = s.keys[static_cast<size_t>(id)];
        const int lamp = k.set ? k.lamp : 0;
        if (cLamp_[static_cast<size_t>(id)] == lamp) continue;
        cLamp_[static_cast<size_t>(id)] = lamp;
        for (auto& f : uc1::buttonLedFrames(b, lamp > 0, lamp == 1)) send(std::move(f));
    }

    // PRESETS' lamp is the dot under it (the face's since 17.12.2026).
    {
        constexpr std::uint8_t kPresets = 0x11;
        const ext::KeyLamp& k = s.keys[kPresets];
        const int lamp = k.set ? k.lamp : 0;
        if (cLamp_[kPresets] != lamp) {
            cLamp_[kPresets] = lamp;
            for (auto& f : uc1::buildMenuDot(uc1::kCellPresetsDot, lamp == 2)) send(std::move(f));
        }
    }

    // ── every ring ───────────────────────────────────────────────────────────────
    for (int id = 0; id < 32; ++id) {
        const auto k = static_cast<std::uint8_t>(id);
        if (!ext::uc1KnobName(k) || k == uc1::knob::kChannelEncoder || k == uc1::knob::kBcEncoder) continue;
        const double v = s.rings[static_cast<size_t>(id)];
        auto& cache = cRing_[static_cast<size_t>(id)];
        if (v >= 0) for (auto& f : uc1::ringFrames(k, v, s.dim[static_cast<size_t>(id)], cache)) send(std::move(f));
        else        for (auto& f : uc1::ringClearFrames(k, cache)) send(std::move(f));
    }

    // ── the meters ───────────────────────────────────────────────────────────────
    for (auto& f : uc1::ioMeterFrames(false, meterDb(s.meterInL), meterDb(s.meterInR), cMeter_[0], cMeter_[1]))
        send(std::move(f));
    for (auto& f : uc1::ioMeterFrames(true, meterDb(s.meterOutL), meterDb(s.meterOutR), cMeter_[2], cMeter_[3]))
        send(std::move(f));

    // ── gain reduction: the two ladders here, the needle through the surface ────
    {
        std::uint8_t comp[5], gate[5];
        uc1::grLadderTargets(uc1::grSubStep(static_cast<float>(s.grComp)), comp);
        uc1::grLadderTargets(uc1::grSubStep(static_cast<float>(s.grGate)), gate);
        for (auto& f : uc1::grLadderFrames(uc1::kGrCompCell, comp, grComp_)) send(std::move(f));
        for (auto& f : uc1::grLadderFrames(uc1::kGrGateCell, gate, grGate_)) send(std::move(f));
        busGr_.store(static_cast<float>(s.grBus));
        // The needle's pose on a real change only, never at the first word (as
        // Rea-Sixty's UC1Surface: no phantom "you just toggled").
        if (s.busBypass >= 0) {
            if (cBypass_ >= 0 && cBypass_ != s.busBypass) send(uc1::buildBcBypassPose(s.busBypass == 1));
            cBypass_ = s.busBypass;
        }
    }
}

void ExtUc1Face::release(const Send& send)
{
    // The ladders dark and the needle at rest: no other face of ORC draws them.
    const std::uint8_t dark[5] = {0, 0, 0, 0, 0};
    for (auto& f : uc1::grLadderFrames(uc1::kGrCompCell, dark, grComp_)) send(std::move(f));
    for (auto& f : uc1::grLadderFrames(uc1::kGrGateCell, dark, grGate_)) send(std::move(f));
    busGr_.store(0.f);
    cBypass_ = -1;
}

void ExtUc1Face::knob(const ::uc1::KnobEvent& e)
{
    if (e.delta == 0) return;
    // The two encoders count detents, as ORC's own (uc1::stepDetents); the pots
    // hand every count on.
    int steps = e.delta;
    if (e.id == uc1::knob::kChannelEncoder) steps = uc1::stepDetents(chAcc_, chLast_, e.delta);
    else if (e.id == uc1::knob::kBcEncoder) steps = uc1::stepDetents(secAcc_, secLast_, e.delta);
    if (steps != 0) link_->knob(e.id, steps);
}

void ExtUc1Face::button(const ::uc1::ButtonEvent& e)
{
    link_->button(e.id, e.pressed);
}

void ExtUc1Face::leave()
{
    if (shown_.exchange(false)) link_->leave();
}

} // namespace orc
