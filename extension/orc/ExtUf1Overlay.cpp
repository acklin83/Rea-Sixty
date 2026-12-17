#include "ExtUf1Overlay.h"

#include "Palette.h"
#include "Protocol.h"
#include "TrackName.h"
#include "UF1Protocol.h"

#include <algorithm>
#include <cmath>
#include <span>

namespace orc {

namespace {

namespace scr = ::uf1::scr;
namespace btn = ::uf1::btn;
namespace led = ::uf1::led;

std::string latin(const std::string& utf8, std::size_t width)
{
    std::string s = utf8ToLatin1(utf8);
    if (s.size() > width) s.resize(width);
    return s;
}

std::uint8_t paletteOf(bool has, std::uint32_t rgb)
{
    return has && rgb ? uf8::quantize(rgb) : 0;
}

// A text cell of the small display: 0x00, then the glyphs.
std::vector<std::uint8_t> textFrame(std::uint16_t addr, const std::string& latin1)
{
    std::vector<std::uint8_t> p;
    p.push_back(0x00);
    p.insert(p.end(), latin1.begin(), latin1.end());
    return ::uf1::buildScreen(addr, p);
}

bool isScreen(const std::vector<std::uint8_t>& f, std::uint16_t& addr)
{
    if (f.size() < 6 || f[0] != 0xFF || f[1] != 0x67) return false;
    addr = static_cast<std::uint16_t>((f[3] << 8) | f[4]);
    return true;
}

// The payload of a screen frame (between the address and the checksum).
std::vector<std::uint8_t> payloadOf(const std::vector<std::uint8_t>& f)
{
    return std::vector<std::uint8_t>(f.begin() + 5, f.end() - 1);
}

} // namespace

std::string Uf1OverMap::claims() const
{
    std::string s;
    auto add = [&](int v) { s += std::to_string(v); s += ','; };
    for (int v : cell) add(v);
    for (int v : pot) add(v);
    for (int v : soft) add(v);
    for (int v : key) add(v);
    for (int v : header) add(v);
    add(time); add(jog); add(channel);
    for (const auto& o : ovs) { s += o->id(); s += ';'; }
    return s;
}

Uf1OverMap buildUf1OverMap(const std::vector<std::shared_ptr<ext::Uf1Overlay>>& all, int underBit)
{
    auto ordered = all;
    std::stable_sort(ordered.begin(), ordered.end(), [](const auto& a, const auto& b) {
        return ext::overlayRank(a->id()) < ext::overlayRank(b->id());
    });
    Uf1OverMap m;
    for (const auto& o : ordered) {
        if (!o || !o->alive() || (o->under() & underBit) == 0) continue;
        const int idx = static_cast<int>(m.ovs.size());
        m.ovs.push_back(o);
        m.shows.push_back(o->show());
        const ext::Uf1OverShow& sh = *m.shows.back();
        auto take = [idx](int& slot, bool want) { if (want && slot < 0) slot = idx; };
        for (int c = 0; c < ext::kUf1Cells; ++c) take(m.cell[static_cast<size_t>(c)], sh.own[static_cast<size_t>(c)]);
        for (int i = 0; i < 4; ++i) {
            take(m.pot[static_cast<size_t>(i)], sh.potOwn[static_cast<size_t>(i)]);
            take(m.soft[static_cast<size_t>(i)], sh.softOwn[static_cast<size_t>(i)]);
        }
        for (int id = 0; id < 64; ++id)
            take(m.key[static_cast<size_t>(id)], sh.keyOwn[static_cast<size_t>(id)] && ext::uf1KeyName(static_cast<std::uint8_t>(id)));
        for (int i = 0; i < ext::kUf1HeaderCells; ++i) take(m.header[static_cast<size_t>(i)], sh.headerOwn[static_cast<size_t>(i)]);
        take(m.time, sh.timeOwn);
        take(m.jog, sh.jog);
        take(m.channel, sh.channel);
    }
    return m;
}

// ── the gate ─────────────────────────────────────────────────────────────────

std::vector<std::uint8_t> Uf1Gate::filter(const Uf1OverMap& m, std::vector<std::uint8_t> f)
{
    if (m.empty() || f.size() < 4 || f[0] != 0xFF) return f;
    auto owned = [&](ext::Uf1Cell c) { return m.cell[static_cast<size_t>(c)] >= 0; };
    std::uint16_t addr = 0;
    if (isScreen(f, addr)) {
        switch (addr) {
            case scr::kTrackName: case scr::kChNumber: case scr::kCsType: case scr::kChActive: case scr::kColourBar:
                return owned(ext::Uf1Cell::Name) ? std::vector<std::uint8_t>{} : f;
            case scr::kOutputDb:
                return owned(ext::Uf1Cell::Fader) ? std::vector<std::uint8_t>{} : f;
            case scr::kValueLine: case scr::kVPotReadoutBar: case scr::kBarStyle:
                return owned(ext::Uf1Cell::FaderPot) ? std::vector<std::uint8_t>{} : f;
            case scr::kChSoftKey:
                return owned(ext::Uf1Cell::ChannelSoftKey) ? std::vector<std::uint8_t>{} : f;
            case scr::kTimecode:
                return m.time >= 0 ? std::vector<std::uint8_t>{} : f;
            case scr::kColourBars4: {
                // Four cells in one frame: keep the painter's, put the overlay's in.
                const auto p = payloadOf(f);
                if (p.size() != 4) return f;
                for (std::size_t i = 0; i < 4; ++i) bars_[i] = p[i];
                std::array<std::uint8_t, 4> out = bars_;
                bool any = false;
                for (std::size_t i = 0; i < 4; ++i)
                    if (const int o = m.pot[i]; o >= 0) {
                        const ext::Uf1Pot& pt = m.showOf(o)->pots[i];
                        out[i] = paletteOf(pt.hasRgb, pt.rgb);
                        any = true;
                    }
                return any ? ::uf1::buildScreen(scr::kColourBars4, out) : f;
            }
            default:
                return f;
        }
    }
    // The motor: the fader's cell.
    if ((f[1] == 0x1D || f[1] == 0x1E) && owned(ext::Uf1Cell::Fader)) return {};
    // A lamp: FF 38 / 39 / 3B <len> <led id>, the key's id is the led's + 0x18.
    if ((f[1] == 0x38 || f[1] == 0x39 || f[1] == 0x3B) && f.size() > 4) {
        const int key = f[3] + 0x18;
        if (key == btn::kSolo && owned(ext::Uf1Cell::Solo)) return {};
        if (key == btn::kCut && owned(ext::Uf1Cell::Cut)) return {};
        if (key == btn::kSel && owned(ext::Uf1Cell::Sel)) return {};
        if (key == btn::kChannelSoftKey && owned(ext::Uf1Cell::ChannelSoftKey)) return {};
        if (key >= 0 && key < 64 && m.key[static_cast<size_t>(key)] >= 0) return {};
    }
    return f;
}

// ── the hooks ────────────────────────────────────────────────────────────────

void patchVpotRow(const Uf1OverMap& m, uf1spread::VpotRow& row)
{
    for (int i = 0; i < 4; ++i) {
        const int o = m.pot[static_cast<size_t>(i)];
        if (o < 0) continue;
        const ext::Uf1Pot& p = m.showOf(o)->pots[static_cast<size_t>(i)];
        const bool empty = p.ring < 0;
        if (row.layout1) {
            uf1spread::vpotCellL1(row, i, p.name, p.value, empty ? 0.0 : p.ring, empty);
        } else {
            uf1spread::vpotCell(row, i, p.name, p.value);
            uf1spread::vpotBar(row, i, empty ? 0.0 : p.ring, p.bipolar, empty);
        }
    }
}

void patchSoftKeys(const Uf1OverMap& m, std::array<uf1spread::SkCell, 4>& cells)
{
    for (int i = 0; i < 4; ++i) {
        const int o = m.soft[static_cast<size_t>(i)];
        if (o < 0) continue;
        const ext::Uf8SoftKey& k = m.showOf(o)->soft[static_cast<size_t>(i)];
        uf1spread::SkCell& c = cells[static_cast<size_t>(i)];
        c.label     = k.label;
        c.haveLabel = true;
        c.on        = k.lamp == 2;
        c.hasColour = true;
        c.colRgb    = k.lamp == 0 ? 0u : k.rgb;
        c.colBright = k.lamp == 2;
    }
}

void patchCycle(const Uf1OverMap& m, std::vector<std::vector<std::uint8_t>>& meters,
                std::vector<std::vector<std::uint8_t>>& tail)
{
    if (m.empty()) return;
    if (const ext::Uf1Show* s = m.showOf(m.cell[static_cast<size_t>(ext::Uf1Cell::Meter)])) {
        for (auto& f : meters) {
            std::uint16_t addr = 0;
            if (!isScreen(f, addr)) continue;
            if (addr == 0x0009) {
                const std::uint8_t lr[] = { static_cast<std::uint8_t>(std::lround(s->meterL * 31.0)),
                                            static_cast<std::uint8_t>(std::lround(s->meterR * 31.0)), 0x00, 0x00 };
                f = ::uf1::buildScreen(0x0009, lr);
            } else if (addr == 0x0015 || addr == 0x0016) {
                const std::uint8_t b = uf8::grByteFromDb(addr == 0x0015 ? s->grComp : s->grGate);
                f = ::uf1::buildScreen(addr, std::span<const std::uint8_t>(&b, 1));
            }
        }
    }
    bool anyHeader = false;
    for (int v : m.header) anyHeader = anyHeader || v >= 0;
    if (!anyHeader) return;
    for (auto& f : tail) {
        std::uint16_t addr = 0;
        if (!isScreen(f, addr) || addr != scr::kHeaderRow) continue;
        auto p = payloadOf(f);
        if (p.size() < 200) continue;
        for (int c = 0; c < ext::kUf1HeaderCells; ++c) {
            const ext::Uf1Show* s = m.showOf(m.header[static_cast<size_t>(c)]);
            if (!s) continue;
            const std::string& t = c == 0 ? s->title : c == 1 ? s->subtitle : c == 2 ? s->subtitle2 : c == 3 ? s->page : s->fine;
            const std::string l = latin(t, c == 4 ? 3 : 25);
            // Cell 4 is FINE's three bytes (uf1spread::pageHeader); the others 25.
            const std::size_t width = c == 4 ? 3 : 25;
            for (std::size_t k = 0; k < width; ++k)
                p[static_cast<size_t>(c) * 25 + k] = k < l.size() ? static_cast<std::uint8_t>(l[k]) : 0;
        }
        f = ::uf1::buildScreen(scr::kHeaderRow, p);
    }
}

// ── the overlay's own cells ──────────────────────────────────────────────────

void Uf1OverPainter::paint(const Uf1OverMap& m, const Uf1Gate& gate, const reasixty::rme::face::Out& o,
                           const std::function<bool()>& faderTouched, bool force)
{
    if (force) {
        name_ = number_ = info_ = readout_ = line_ = chSoft_ = "\x01";
        palette_ = bar_ = motor_ = solo_ = cut_ = sel_ = -1;
        timeSent_ = false;
        bars_.fill(0xFF);
        lamp_.fill(0);
    }
    auto cellShow = [&](ext::Uf1Cell c) { return m.showOf(m.cell[static_cast<size_t>(c)]); };

    if (const ext::Uf1Show* s = cellShow(ext::Uf1Cell::Name)) {
        const std::string nm = latin(s->name, 8), no = latin(s->number, 3);
        std::string info = latin(s->info, 12);
        if (info.empty()) info.assign(12, ' ');   // ⛔ never empty (RmeFace::paintSmall)
        if (nm != name_)   { name_ = nm;     o.send(textFrame(scr::kTrackName, nm)); }
        if (no != number_) { number_ = no;   o.send(textFrame(scr::kChNumber, no)); }
        if (info != info_) { info_ = info;   o.send(textFrame(scr::kCsType, info)); }
        const int pal = paletteOf(s->hasRgb, s->rgb);
        if (pal != palette_) {
            palette_ = pal;
            const std::uint8_t act = pal > 0 ? 0x01 : 0x00, p8 = static_cast<std::uint8_t>(pal);
            o.send(::uf1::buildScreen(scr::kChActive, std::span<const std::uint8_t>(&act, 1)));
            o.send(::uf1::buildScreen(scr::kColourBar, std::span<const std::uint8_t>(&p8, 1)));
        }
    } else {
        name_ = number_ = info_ = "\x01";
        palette_ = -1;
    }

    if (const ext::Uf1Show* s = cellShow(ext::Uf1Cell::Fader)) {
        const std::string ro = latin(s->readout, 6) + (s->dbUnit ? "dB" : "  ");
        if (ro != readout_) {
            readout_ = ro;
            std::vector<std::uint8_t> p;
            p.push_back(0x00);
            const std::string v = latin(s->readout, 6);
            for (std::size_t k = 0; k < 6; ++k) p.push_back(k < v.size() ? static_cast<std::uint8_t>(v[k]) : 0x00);
            p.push_back(v.empty() || !s->dbUnit ? 0x20 : 'd');
            p.push_back(v.empty() || !s->dbUnit ? 0x20 : 'B');
            o.send(::uf1::buildScreen(scr::kOutputDb, p));
        }
        // ⛔ The motor never fights the hand: while it is touched nothing goes out,
        // and after the release the latest value.
        if (faderTouched && faderTouched()) {
            motor_ = -1;
        } else if (s->fader >= 0) {
            const int want = static_cast<int>(std::lround(std::clamp(s->fader, 0.0, 1.0) * ::uf1::kFaderMax));
            if (want != motor_) {
                motor_ = want;
                o.send(::uf1::buildMotorPosition(static_cast<std::uint16_t>(want)));
                o.send(::uf1::buildMotorEnable(true));
            }
        }
    } else {
        readout_ = "\x01";
        motor_ = -1;
    }

    if (const ext::Uf1Show* s = cellShow(ext::Uf1Cell::FaderPot)) {
        const std::string line = latin(s->value, 32);
        if (line != line_) { line_ = line; o.send(textFrame(scr::kValueLine, line)); }
        const int pos = s->ring >= 0 ? std::clamp(static_cast<int>(std::lround(s->ring * 100.0)), 0, 100) : -1;
        const int key = pos < 0 ? -1 : pos * 2 + (s->ringCentre ? 1 : 0);
        if (key != bar_) {
            if (bar_ == -1) {
                const std::uint8_t pointer = 0x01;   // the bar's style, as RmeFace's small painter
                o.send(::uf1::buildScreen(scr::kBarStyle, std::span<const std::uint8_t>(&pointer, 1)));
            }
            bar_ = key;
            const std::uint8_t pb[2] = { static_cast<std::uint8_t>(pos < 0 ? 0 : pos),
                                         static_cast<std::uint8_t>(pos >= 0 && s->ringCentre ? 0x80 : 0x00) };
            o.send(::uf1::buildScreen(scr::kVPotReadoutBar, pb));
        }
    } else {
        line_ = "\x01";
        bar_ = -1;
    }

    if (const ext::Uf1Show* s = cellShow(ext::Uf1Cell::ChannelSoftKey)) {
        if (s->softKey != chSoft_) { chSoft_ = s->softKey; o.send(textFrame(scr::kChSoftKey, latin(s->softKey, 12))); }
    } else {
        chSoft_ = "\x01";
    }

    // SOLO, CUT, SEL: the bytes of RmeFace::paintStripKeys, one key at a time.
    auto ledPair = [&](std::uint8_t id, bool on, std::uint8_t lit, std::uint8_t dim, int& cache) {
        const int want = on ? 1 : 0;
        if (want == cache) return;
        if (cache < 0) o.send(::uf1::buildLed(id, true));
        cache = want;
        o.send(::uf1::buildLedPrimary(id, on ? lit : dim));
        o.send(::uf1::buildLedLevel(id, on ? led::kFf39Lit : dim));
    };
    if (const ext::Uf1Show* s = cellShow(ext::Uf1Cell::Solo)) ledPair(led::kSolo, s->solo, led::kPrimSoloLit, led::kDimSolo, solo_);
    else solo_ = -1;
    if (const ext::Uf1Show* s = cellShow(ext::Uf1Cell::Cut)) ledPair(led::kCut, s->cut, led::kPrimCutLit, led::kDimCut, cut_);
    else cut_ = -1;
    if (const ext::Uf1Show* s = cellShow(ext::Uf1Cell::Sel)) {
        const std::uint32_t rgb = s->sel ? (s->hasSelRgb ? s->selRgb : 0xFFFFFFu) & 0xFFFFFFu : 0u;
        const int want = static_cast<int>(rgb) | (s->sel ? 1 << 24 : 0);
        if (want != sel_) {
            if (sel_ < 0) o.send(::uf1::buildLed(led::kSel, true));
            sel_ = want;
            o.send(::uf1::buildColourRgb(led::kSel, rgb));
            o.send(::uf1::buildLedLevel(led::kSel, led::kFf39Lit));
        }
    } else {
        sel_ = -1;
    }

    // The keys the overlay owns: their lamps, through RmeFace's emitter.
    {
        std::vector<reasixty::rme::face::KeyLamp> lamps;
        std::vector<int> idx;
        for (int id = 0; id < 64; ++id) {
            const int ow = m.key[static_cast<size_t>(id)];
            if (ow < 0) { lamp_[static_cast<size_t>(id)] = 0; continue; }
            const ext::KeyLamp& e = m.showOf(ow)->keys[static_cast<size_t>(id)];
            reasixty::rme::face::KeyLamp l;
            l.btn  = static_cast<std::uint8_t>(id);
            l.lamp = e.lamp == 2 ? reasixty::rme::face::Lamp::Lit
                   : e.lamp == 1 ? reasixty::rme::face::Lamp::Dim : reasixty::rme::face::Lamp::Dark;
            if (e.hasRgb && l.lamp != reasixty::rme::face::Lamp::Dark) {
                std::uint32_t c = e.rgb & 0xFFFFFFu;
                if (l.lamp == reasixty::rme::face::Lamp::Dim)   // a quarter, as the white rule dims
                    c = (((c >> 16) & 0xFF) / 4) << 16 | (((c >> 8) & 0xFF) / 4) << 8 | ((c & 0xFF) / 4);
                l.rgb = static_cast<std::int32_t>(c);
            }
            lamps.push_back(l);
            idx.push_back(id);
        }
        if (!lamps.empty()) {
            std::vector<int> cache(lamps.size());
            for (std::size_t k = 0; k < lamps.size(); ++k) cache[k] = lamp_[static_cast<size_t>(idx[k])];
            reasixty::rme::face::emitLamps(lamps.data(), lamps.size(), cache.data(), navSent_, o, false);
            for (std::size_t k = 0; k < lamps.size(); ++k) lamp_[static_cast<size_t>(idx[k])] = cache[k];
        }
    }

    if (const ext::Uf1Show* s = m.showOf(m.time)) {
        std::array<std::uint8_t, 11> tc{};
        if (!s->time.empty()) ::uf1::encodeSeg7Text(utf8ToLatin1(s->time).c_str(), tc.data());
        if (!timeSent_ || tc != time_) {
            time_ = tc;
            timeSent_ = true;
            o.send(::uf1::buildScreen(scr::kTimecode, tc));
        }
    } else {
        timeSent_ = false;
    }

    // The colour bars over the pots: the painter's four with the overlay's in them.
    {
        std::array<std::uint8_t, 4> want = gate.baseBars();
        bool any = false;
        for (std::size_t i = 0; i < 4; ++i)
            if (const int ow = m.pot[i]; ow >= 0) {
                const ext::Uf1Pot& p = m.showOf(ow)->pots[i];
                want[i] = paletteOf(p.hasRgb, p.rgb);
                any = true;
            }
        if (any && want != bars_) {
            bars_ = want;
            o.send(::uf1::buildScreen(scr::kColourBars4, want));
        } else if (!any) {
            bars_.fill(0xFF);
        }
    }
}

} // namespace orc
