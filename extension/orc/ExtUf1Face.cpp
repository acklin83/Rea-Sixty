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

// The meter layout's selector, 0x0100 = {04, screen} (uf1meter::screenBurst).
constexpr std::uint8_t kLayoutMeter = 0x04;

// The script's dots as the plug-in's raster (uf1meter::goniometerImage takes the
// plug-in's diamond: 185 rows of 1, 3, 5 ... 185 ... 3, 1 cells, 17113 in all).
// Row 0 is the top; x to the right, y up, |x| + |y| <= 1. A cell lit twice keeps
// the brighter dot.
std::vector<float> gonioRaster(const std::vector<ext::Uf1MeterShow::Dot>& dots)
{
    static const uf1meter::GonioGeom g = uf1meter::gonioGeomFor(17113);
    std::vector<float> r(17113, 0.f);
    if (!g.ok) return r;
    const int half = (uf1meter::kGonioRows - 1) / 2;   // 92
    for (const auto& d : dots) {
        if (!std::isfinite(d.x) || !std::isfinite(d.y)) continue;
        if (std::fabs(d.x) + std::fabs(d.y) > 1.0001f) continue;   // outside the diamond
        const int row = std::clamp(static_cast<int>(std::lround((1.0 - d.y) * half)), 0, uf1meter::kGonioRows - 1);
        const int w   = g.w[static_cast<size_t>(row)];
        const int col = std::clamp((w - 1) / 2 + static_cast<int>(std::lround(d.x * half)), 0, w - 1);
        float& cell = r[static_cast<size_t>(g.start[static_cast<size_t>(row)] + col)];
        if (d.a > cell) cell = d.a;   // no std::max: the MSVC macro trap
    }
    return r;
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
    // Or the meter layout (screen "meter", plan 19 F5 (12)): entered with SSL's
    // own burst for the screen, then the script's pots and soft keys over its
    // labels (both forced below).
    const bool meter = s.meterScreen;
    const ext::Uf1MeterShow& mt = s.meter;
    const int view = meter ? static_cast<int>(mt.view) : -1;
    const std::uint8_t layout = meter ? kLayoutMeter
                              : s.eqScreen ? uf1spread::kLayoutGraph : uf1spread::kLayoutOverview;
    if (layout != layout_ || view != view_) force = true;
    if (force) {
        if (meter) {
            for (const auto& f : uf1meter::screenBurst(view))
                o.send(::uf1::buildScreen(f.addr, f.payload));
        } else {
            // Entered as TotalMix enters it (uf1spread::enterLayout, two steps as SSL
            // does), with the header row's state bytes for no list.
            uf1spread::enterLayout(layout, o.send);
            const std::uint8_t s0110 = 0x0f, s011a = 0x02, s011e = 0x19;
            o.send(::uf1::buildScreen(0x0110, std::span<const std::uint8_t>(&s0110, 1)));
            o.send(::uf1::buildScreen(0x011a, std::span<const std::uint8_t>(&s011a, 1)));
            o.send(::uf1::buildScreen(0x011e, std::span<const std::uint8_t>(&s011e, 1)));
        }
        layout_ = layout;
        view_   = view;
        rta_.fill(0xFF);
        rtaBand_ = -1;
        rtaAxis_.fill(0xFF);
        loud_ = {};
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
            if (layout == uf1spread::kLayoutGraph || meter) {   // one line in both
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

    // ── the time field (not on the meter screens: SSL's burst owns 0x0119 there) ─
    if (!meter) {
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

    // ── the meter layout's screens ──────────────────────────────────────────────
    paced_ = !meter || mt.view == ext::Uf1MeterShow::View::Overview;
    if (meter) {
        paintMeter_(o, h, s);
        return;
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

// The small display's meter group (0009 000a 0015 0016) from the strip.
static std::vector<std::vector<std::uint8_t>> smallMeters(const ext::Uf1Show& s)
{
    const auto vuL = static_cast<std::uint8_t>(std::lround(s.meterL * 31.0));
    const auto vuR = static_cast<std::uint8_t>(std::lround(s.meterR * 31.0));
    const std::uint8_t k0009[] = { vuL, vuR, 0x00, 0x00 };
    const std::uint8_t z4[]    = { 0x00, 0x00, 0x00, 0x00 };
    const std::uint8_t grC = uf8::grByteFromDb(s.grComp), grG = uf8::grByteFromDb(s.grGate);
    std::vector<std::vector<std::uint8_t>> m;
    m.push_back(::uf1::buildScreen(0x0009, k0009));
    m.push_back(::uf1::buildScreen(0x000a, z4));
    m.push_back(::uf1::buildScreen(0x0015, std::span<const std::uint8_t>(&grC, 1)));
    m.push_back(::uf1::buildScreen(0x0016, std::span<const std::uint8_t>(&grG, 1)));
    return m;
}

void ExtUf1Face::paintMeter_(const rmef::Out& o, const Uf1ExtHooks& h, const ext::Uf1Show& s)
{
    using View = ext::Uf1MeterShow::View;
    const ext::Uf1MeterShow& m = s.meter;
    // The readout row (Overview, Analogue and RTA), as the plug-in's text.
    std::array<std::string, 6> fields;
    for (std::size_t i = 0; i < 6; ++i) fields[i] = utf8ToLatin1(m.readouts[i]);
    const std::uint8_t mask = static_cast<std::uint8_t>((m.overL ? 0x01 : 0) | (m.latchL ? 0x02 : 0)
                                                      | (m.overR ? 0x04 : 0) | (m.latchR ? 0x08 : 0));
    auto send2 = [&](std::uint16_t addr, std::array<std::uint8_t, 2> v) {
        o.send(::uf1::buildScreen(addr, std::span<const std::uint8_t>(v.data(), v.size())));
    };

    switch (m.view) {
        case View::Overview: {
            // ⇨ ONE CYCLE, PACED BY THE SURFACE (uf1pace): image, meters, the
            // closing group, as Rea-Sixty's Overview (main.cpp uf1PaintMeter_).
            const std::uint8_t* tbl = uf1meter::barScaleFor(m.scale);
            const std::array<std::uint8_t, 2> rms { uf1meter::barByte(m.rmsL, tbl),  uf1meter::barByte(m.rmsR, tbl) };
            const std::array<std::uint8_t, 2> pk  { uf1meter::barByte(m.peakL, tbl), uf1meter::barByte(m.peakR, tbl) };
            const std::array<std::uint8_t, 2> hd  { uf1meter::barByte(m.holdL, tbl), uf1meter::barByte(m.holdR, tbl) };
            std::array<std::uint8_t, uf1meter::kDiamondBytes> img{};
            uf1meter::goniometerImage(gonioRaster(m.gonio), m.hasBalance, m.balance,
                                      m.hasCorrelation, m.correlation, img);
            std::vector<std::vector<std::uint8_t>> chunks;
            uf1meter::appendImageChunks(img.data(), chunks);
            auto tail = uf1meter::overviewTail(uf1meter::readoutRow(fields), rms, pk, hd, mask);
            if (h.publishMeterCycle) h.publishMeterCycle(std::move(chunks), smallMeters(s), std::move(tail));
            else if (h.publishCycle) h.publishCycle(smallMeters(s), std::move(tail));
            return;
        }
        case View::Analogue: {
            // The readout row, the small display's group as SSL sends it on this
            // screen (ff ff, constant), the needles, the overload lamps.
            o.send(::uf1::buildScreen(::uf1::scr::kHeaderRow, uf1meter::readoutRow(fields)));
            const std::uint8_t k0009Ff[] = { 0xff, 0xff, 0x00, 0x00 };
            const std::uint8_t k000a[]   = { 0x00, 0x00, 0x00, 0x00 };
            const std::uint8_t kFf = 0xff;
            o.send(::uf1::buildScreen(0x0009, k0009Ff));
            o.send(::uf1::buildScreen(0x000a, k000a));
            o.send(::uf1::buildScreen(0x0015, std::span<const std::uint8_t>(&kFf, 1)));
            o.send(::uf1::buildScreen(0x0016, std::span<const std::uint8_t>(&kFf, 1)));
            auto b = [&](float v) { return m.ppm ? uf1meter::ppmByte(v) : uf1meter::vuByte(v); };
            send2(0x0125, { b(m.needleL), b(m.needleR) });
            send2(0x0127, { b(m.maxL), b(m.maxR) });
            o.send(::uf1::buildScreen(0x0128, std::span<const std::uint8_t>(&mask, 1)));
            return;
        }
        case View::Rta: {
            o.send(::uf1::buildScreen(::uf1::scr::kHeaderRow, uf1meter::readoutRow(fields)));
            for (auto& f : smallMeters(s)) o.send(std::move(f));
            const auto rta = uf1meter::rtaFrame(m.bands.data(), m.bandHolds.data(), m.top, m.bottom);
            if (rta != rta_) {
                rta_ = rta;
                o.send(::uf1::buildScreen(::uf1::scr::kGraphic, std::span<const std::uint8_t>(rta.data(), rta.size())));
            }
            const std::uint8_t band = uf1meter::rtaBandFor(m.bandHz);
            if (band != rtaBand_) {
                rtaBand_ = band;
                o.send(::uf1::buildScreen(0x0124, std::span<const std::uint8_t>(&band, 1)));
            }
            const auto axis = uf1meter::rtaAxis(m.top, m.bottom);
            if (axis != rtaAxis_) {
                rtaAxis_ = axis;
                send2(0x012a, axis);
            }
            return;
        }
        case View::Loudness: {
            std::array<uf1meter::LoudCell, 4> cells;
            for (std::size_t i = 0; i < 4; ++i) {
                const auto& r = m.loud[i];
                const std::string unit = utf8ToLatin1(r.unit);
                cells[i] = { utf8ToLatin1(r.value), unit, utf8ToLatin1(r.caption),
                             static_cast<std::uint8_t>(unit == "dBFS" ? 0x02 : 0x01) };
            }
            o.send(::uf1::buildScreen(::uf1::scr::kHeaderRow, uf1meter::loudnessRow(cells)));
            for (auto& f : smallMeters(s)) o.send(std::move(f));
            std::array<std::uint8_t, 313> byAge{};
            const std::size_t n = m.history.size();
            for (std::size_t a = 0; a < byAge.size() && a < n; ++a)
                byAge[a] = uf1meter::loudY(m.history[n - 1 - a], m.target, m.range);
            const auto sfs = uf1meter::loudnessPlot(byAge, m.range, m.target, m.relative,
                                                    uf1meter::loudY(m.momentary, m.target, m.range),
                                                    uf1meter::loudY(m.shortTerm, m.target, m.range));
            if (sfs != loud_) {
                loud_ = sfs;
                for (const auto& sf : sfs) o.send(::uf1::buildScreen(::uf1::scr::kGraphic, sf));
            }
            return;
        }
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
