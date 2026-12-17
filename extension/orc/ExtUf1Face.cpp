#include "ExtUf1Face.h"

#include "Palette.h"
#include "Protocol.h"
#include "TrackName.h"
#include "Uf1Text.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <span>
#include <string>

namespace rmef = reasixty::rme::face;

namespace orc {

namespace {

namespace btn = ::uf1::btn;

// Every key with a lamp, in a fixed order (lampCache_). SOLO, CUT, SEL and the
// four display soft keys have their own painters.
constexpr std::uint8_t kLampKeys[27] = {
    btn::kArrowLeft, btn::kArrowRight, btn::kBankLeft, btn::kBankRight, btn::k5to8,
    btn::kNavUp, btn::kNavLeft, btn::kNavCentre, btn::kNavRight, btn::kNavDown,
    btn::kMaster, btn::kChannelSoftKey, btn::kScrub, btn::kFlip,
    btn::kTLeft, btn::kTRight, btn::kT1, btn::kT2, btn::kShift,
    btn::kRwd, btn::kFfw, btn::kStop, btn::kPlay, btn::kRec, btn::kCycle, btn::kClick,
    btn::k360,
};

std::uint8_t palette(bool has, std::uint32_t rgb)
{
    return has && rgb ? uf8::quantize(rgb) : 0;
}

std::string upperLatin1(const std::string& utf8, std::size_t width)
{
    std::string s = utf8ToLatin1(utf8);
    if (s.size() > width) s.resize(width);
    return s;
}

} // namespace

void ExtUf1Face::paint(const rmef::Out& o, const Uf1ExtHooks& h, bool force)
{
    shown_.store(true);
    const auto show = link_->show();
    const ext::Uf1Show& s = *show;

    // ⇨ THE LAYER (plan 19, F5): the overview (Layout 1) or the EQ graph (Layout 3,
    // the only layer the graph exists in). A change of layer is a full repaint,
    // as uf1spread::enterLayout says.
    const std::uint8_t layout = s.eqScreen ? uf1spread::kLayoutGraph : uf1spread::kLayoutOverview;
    if (layout != layout_) force = true;
    if (force) {
        // Entered as TotalMix enters it (uf1spread::enterLayout, two steps as SSL
        // does), with the header row's state bytes for no list.
        uf1spread::enterLayout(layout, o.send);
        layout_ = layout;
        const std::uint8_t s0110 = 0x0f, s011a = 0x02, s011e = 0x19;
        o.send(::uf1::buildScreen(0x0110, std::span<const std::uint8_t>(&s0110, 1)));
        o.send(::uf1::buildScreen(0x011a, std::span<const std::uint8_t>(&s011a, 1)));
        o.send(::uf1::buildScreen(0x011e, std::span<const std::uint8_t>(&s011e, 1)));
        cache_ = rmef::Cache{};
        lampCache_.fill(0);
        bars4_.fill(0xFF);
        tc_.fill(0xFF);
        eqTail_ = 0xFF;
        eqCol_.fill(0xFF);
    }

    // ── the fader: never against the hand (the 150 ms hold as RmeFace's) ────────
    {
        const auto now = std::chrono::steady_clock::now();
        const bool hand = h.faderTouched && h.faderTouched();
        if (hand) cache_.sLastTouch = now;
        const bool touched = hand || (now - cache_.sLastTouch < std::chrono::milliseconds(150));
        if (touched) {
            // The hand's position into the target while the motor is limp, so it
            // engages where the hand let go (RmeFace, the echo).
            if (hand && h.faderPos) {
                const std::uint16_t pos = h.faderPos();
                if (pos != cache_.sMotorPos) o.send(::uf1::buildMotorPosition(pos));
                cache_.sMotorPos = pos;
                cache_.sMotorLimp = true;
            }
        } else if (s.fader >= 0) {
            const auto want = static_cast<std::uint16_t>(std::lround(std::clamp(s.fader, 0.0, 1.0) * ::uf1::kFaderMax));
            if (force || cache_.sMotorLimp || want != cache_.sMotorPos) {
                cache_.sMotorPos = want;
                cache_.sMotorLimp = false;
                o.send(::uf1::buildMotorPosition(want));
                o.send(::uf1::buildMotorEnable(true));
            }
        }
    }

    // ── the small display, through TotalMix' own writer ─────────────────────────
    {
        const int number = std::atoi(s.number.c_str());
        const int barPos = s.ring >= 0 ? std::clamp(static_cast<int>(std::lround(s.ring * 100.0)), 0, 100) : -1;
        rmef::paintSmallZone(cache_, o, s.name, upperLatin1(s.readout, 6), s.value, number > 0 ? number : 0,
                             palette(s.hasRgb, s.rgb), barPos, s.ringCentre, s.softKey, s.info, force,
                             s.dbUnit);
        rmef::paintStripKeys(cache_, o, s.solo, s.cut, s.sel, force,
                             s.hasSelRgb ? s.selRgb : 0xFFFFFFu);   // white unless selColour, as before F5
    }

    // ── the V-Pot row and the colour bars over it ───────────────────────────────
    // Layout 1: name and value apart, filled from the left (a centre style would
    // hide the row there, Uf1Spread.h). Layout 3: one line, label and value, and
    // the bar from the centre where the script asks.
    {
        uf1spread::VpotRow vr;
        std::array<std::uint8_t, 4> bars{};
        for (int i = 0; i < 4; ++i) {
            const ext::Uf1Pot& p = s.pots[static_cast<size_t>(i)];
            const bool empty = p.ring < 0;
            if (layout == uf1spread::kLayoutGraph) {
                uf1spread::vpotCell(vr, i, p.name, p.value);
                uf1spread::vpotBar(vr, i, empty ? 0.0 : p.ring, p.bipolar, empty);
            } else {
                uf1spread::vpotCellL1(vr, i, p.name, p.value, empty ? 0.0 : p.ring, empty);
            }
            bars[static_cast<size_t>(i)] = palette(p.hasRgb, p.rgb);
        }
        if (h.emitVpotRow) h.emitVpotRow(vr, force);
        if (force || bars != bars4_) {
            bars4_ = bars;
            o.send(::uf1::buildScreen(::uf1::scr::kColourBars4, bars));
        }
    }

    // ── the EQ graph (Layout 3), through the one renderer (Uf1EqCurve.h) ────────
    // Compared as drawn, as uf1spread::paintStrip does: two models can draw the
    // same picture.
    if (layout == uf1spread::kLayoutGraph) {
        uf1eq::Model m;
        m.on = s.eqOn;
        for (const ext::EqBand& b : s.eqBands) {
            uf1eq::Band e;
            switch (b.kind) {
                case ext::EqBand::Kind::Bell:      e.kind = uf1eq::Band::Kind::Bell; break;
                case ext::EqBand::Kind::LowShelf:  e.kind = uf1eq::Band::Kind::LowShelf; break;
                case ext::EqBand::Kind::HighShelf: e.kind = uf1eq::Band::Kind::HighShelf; break;
                case ext::EqBand::Kind::HighPass:  e.kind = uf1eq::Band::Kind::HighPass; break;
                case ext::EqBand::Kind::LowPass:   e.kind = uf1eq::Band::Kind::LowPass; break;
            }
            e.freq = b.freq; e.gainDb = b.gainDb; e.q = b.q; e.order = b.order; e.totalMix = b.rbj;
            m.bands.push_back(e);
        }
        std::array<std::uint8_t, 251> col{};
        std::uint8_t tail = 0;
        uf1eq::render(m, col, tail);
        if (col != eqCol_ || tail != eqTail_) {
            eqCol_  = col;
            eqTail_ = tail;
            uf1spread::eqFrames(col, tail, o.send);
        }
    }

    // ── the four soft keys: names, lamps, highlight, through the surface's row ─
    {
        std::array<uf1spread::SkCell, 4> cells{};
        for (int i = 0; i < 4; ++i) {
            const ext::Uf8SoftKey& k = s.soft[static_cast<size_t>(i)];
            uf1spread::SkCell& c = cells[static_cast<size_t>(i)];
            c.label     = k.label;
            c.haveLabel = true;
            c.on        = k.lamp == 2;
            c.hasColour = true;
            c.colRgb    = k.lamp == 0 ? 0u : k.rgb;
            c.colBright = k.lamp == 2;
        }
        if (h.emitSoftKeys) h.emitSoftKeys(cells, force);
    }

    // ── the time field ──────────────────────────────────────────────────────────
    {
        std::array<std::uint8_t, 11> tc{};
        if (!s.time.empty()) ::uf1::encodeSeg7Text(utf8ToLatin1(s.time).c_str(), tc.data());
        if (force || tc != tc_) {
            tc_ = tc;
            o.send(::uf1::buildScreen(::uf1::scr::kTimecode, tc));
        }
    }

    // ── every other key's lamp ──────────────────────────────────────────────────
    {
        std::array<rmef::KeyLamp, 27> lamps{};
        for (std::size_t k = 0; k < lamps.size(); ++k) {
            const std::uint8_t id = kLampKeys[k];
            rmef::KeyLamp& l = lamps[k];
            l.btn = id;
            if (id == btn::k360) {   // ORC's: the settings window
                l.lamp = h.settingsShown && h.settingsShown() ? rmef::Lamp::Lit : rmef::Lamp::Dim;
                continue;
            }
            const ext::KeyLamp& e = s.keys[id];
            l.lamp = !e.set ? rmef::Lamp::Dark : e.lamp == 2 ? rmef::Lamp::Lit
                   : e.lamp == 1 ? rmef::Lamp::Dim : rmef::Lamp::Dark;
            if (e.set && e.hasRgb && l.lamp != rmef::Lamp::Dark) {
                std::uint32_t c = e.rgb & 0xFFFFFFu;
                // Dim as the white rule dims: a quarter (RmeFace::emitLamps).
                if (l.lamp == rmef::Lamp::Dim)
                    c = (((c >> 16) & 0xFF) / 4) << 16 | (((c >> 8) & 0xFF) / 4) << 8 | ((c & 0xFF) / 4);
                l.rgb = static_cast<std::int32_t>(c);
            }
        }
        rmef::emitLamps(lamps.data(), lamps.size(), lampCache_.data(), navSent_, o, force);
    }

    // ── header row and meter, paced by the surface ──────────────────────────────
    {
        auto hdr = uf1spread::pageHeader(1, 1, /*fine*/ false);
        auto putCell = [&](int cell, const std::string& t) {
            for (std::size_t k = 0; k < 25; ++k)
                hdr[static_cast<size_t>(cell) * 25 + k] = k < t.size() ? static_cast<std::uint8_t>(t[k]) : 0;
        };
        putCell(0, upperLatin1(s.title, 25));
        putCell(1, upperLatin1(s.subtitle, 25));
        putCell(2, upperLatin1(s.subtitle2, 25));
        putCell(3, upperLatin1(s.page, 24));
        putCell(4, upperLatin1(s.fine, 3));
        const auto vuL = static_cast<std::uint8_t>(std::lround(s.meterL * 31.0));
        const auto vuR = static_cast<std::uint8_t>(std::lround(s.meterR * 31.0));
        const std::uint8_t k0009[] = { vuL, vuR, 0x00, 0x00 };
        const std::uint8_t z4[]    = { 0x00, 0x00, 0x00, 0x00 };
        const std::uint8_t z1      = 0x00;
        // The small display's GR rows, the UF8's ladder (main.cpp uf1ChannelMeterBytes_).
        const std::uint8_t grC = uf8::grByteFromDb(s.grComp), grG = uf8::grByteFromDb(s.grGate);
        std::vector<std::vector<std::uint8_t>> meters, tail;
        meters.push_back(::uf1::buildScreen(0x0009, k0009));
        meters.push_back(::uf1::buildScreen(0x000a, z4));
        meters.push_back(::uf1::buildScreen(0x0015, std::span<const std::uint8_t>(&grC, 1)));
        meters.push_back(::uf1::buildScreen(0x0016, std::span<const std::uint8_t>(&grG, 1)));
        tail.push_back(::uf1::buildScreen(::uf1::scr::kHeaderRow, std::span<const std::uint8_t>(hdr.data(), hdr.size())));
        tail.push_back(::uf1::buildScreen(0x011d, std::span<const std::uint8_t>(&z1, 1)));
        if (h.publishCycle) h.publishCycle(std::move(meters), std::move(tail));
    }
}

void ExtUf1Face::input(const ::uf1::InputEvent& ev)
{
    switch (ev.kind) {
        case ::uf1::InputKind::FaderTouch:
            touched_.store(ev.pressed);
            link_->touch(ev.pressed);
            break;
        case ::uf1::InputKind::FaderPosition:
            if (touched_.load()) link_->fader(::uf1::faderPosToNorm(ev.position));
            break;
        case ::uf1::InputKind::EncoderRotate:
            switch (ev.id) {
                case ::uf1::enc::kVpot1: link_->turn(ext::Uf1Turn::Pot1, ev.delta); break;
                case ::uf1::enc::kVpot2: link_->turn(ext::Uf1Turn::Pot2, ev.delta); break;
                case ::uf1::enc::kVpot3: link_->turn(ext::Uf1Turn::Pot3, ev.delta); break;
                case ::uf1::enc::kVpot4: link_->turn(ext::Uf1Turn::Pot4, ev.delta); break;
                case ::uf1::enc::kVpotAboveFader: link_->turn(ext::Uf1Turn::FaderPot, ev.delta); break;
                case ::uf1::enc::kJog:     link_->turn(ext::Uf1Turn::Jog, ev.delta); break;
                case ::uf1::enc::kChannel: link_->turn(ext::Uf1Turn::Channel, ev.delta); break;
                default: break;
            }
            break;
        case ::uf1::InputKind::Button:
            if (ev.id >= btn::kDisplaySoft1 && ev.id <= btn::kDisplaySoft4)
                link_->softKey(ev.id - btn::kDisplaySoft1, ev.pressed);
            else
                link_->button(ev.id, ev.pressed);
            break;
        default:
            break;
    }
}

void ExtUf1Face::leave()
{
    if (shown_.exchange(false)) {
        touched_.store(false);
        link_->leave();
    }
}

} // namespace orc
