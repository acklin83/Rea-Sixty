#include "ExtUc1Overlay.h"

#include <algorithm>
#include <set>
#include <utility>

namespace orc {

namespace {

using LedId = std::pair<std::uint8_t, std::uint8_t>;   // cell, b5

void collect(std::set<LedId>& out, const std::vector<std::vector<std::uint8_t>>& frames)
{
    for (const auto& f : frames)
        if (f.size() >= 8 && f[0] == 0xFF && f[1] == 0x13) out.insert({ f[4], f[5] });
}

// ⇨ WHICH LEDS A CELL LIGHTS, from the frames ORC's own builders make (Uc1Leds.h):
// a ring at both ends, dimmed or not, and cleared; a key on, off and dimmed; the
// meters and ladders full. Built once.
struct LedTables {
    std::array<std::set<LedId>, 32> knob, key;
    std::set<LedId> meters, grComp, grGate;
    LedTables()
    {
        for (int k = 0; k < 32; ++k) {
            const auto id = static_cast<std::uint8_t>(k);
            for (double v : { 0.0, 1.0 })
                for (bool dim : { false, true }) {
                    std::vector<std::uint16_t> c;
                    collect(knob[static_cast<size_t>(k)], uc1::ringFrames(id, v, dim, c));
                }
            std::vector<std::uint16_t> c;
            collect(knob[static_cast<size_t>(k)], uc1::ringClearFrames(id, c));
            for (bool on : { false, true })
                for (bool dim : { false, true })
                    collect(key[static_cast<size_t>(k)], uc1::buttonLedFrames(id, on, dim));
        }
        for (bool out : { false, true }) {
            std::uint8_t l[uc1::kIoMeterLeds], r[uc1::kIoMeterLeds];
            std::fill(std::begin(l), std::end(l), uc1::kIoMeterUnknown);
            std::fill(std::begin(r), std::end(r), uc1::kIoMeterUnknown);
            collect(meters, uc1::ioMeterFrames(out, 0.f, 0.f, l, r));
        }
        const std::uint8_t full[5] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
        uc1::GrLadder a, b;
        collect(grComp, uc1::grLadderFrames(uc1::kGrCompCell, full, a));
        collect(grGate, uc1::grLadderFrames(uc1::kGrGateCell, full, b));
    }
};

const LedTables& tables()
{
    static const LedTables t;
    return t;
}

float meterDb(double v)   // 0..1 as the meters' dB, as ExtUc1Face
{
    return v <= 0.0 ? -150.f : static_cast<float>(60.0 * (v - 1.0));
}

} // namespace

std::string Uc1OverMap::claims() const
{
    std::string s;
    auto add = [&](int v) { s += std::to_string(v); s += ','; };
    for (int v : knob) add(v);
    for (int v : key) add(v);
    add(meters); add(grBus); add(grComp); add(grGate);
    for (const auto& o : ovs) { s += o->id(); s += ';'; }
    return s;
}

Uc1OverMap buildUc1OverMap(const std::vector<std::shared_ptr<ext::Uc1Overlay>>& all, int underBit)
{
    auto ordered = all;
    std::stable_sort(ordered.begin(), ordered.end(), [](const auto& a, const auto& b) {
        return ext::overlayRank(a->id()) < ext::overlayRank(b->id());
    });
    Uc1OverMap m;
    for (const auto& o : ordered) {
        if (!o || !o->alive() || (o->under() & underBit) == 0) continue;
        const int idx = static_cast<int>(m.ovs.size());
        m.ovs.push_back(o);
        m.shows.push_back(o->show());
        const ext::Uc1OverShow& sh = *m.shows.back();
        auto take = [idx](int& slot, bool want) { if (want && slot < 0) slot = idx; };
        for (int i = 0; i < 32; ++i) {
            take(m.knob[static_cast<size_t>(i)], sh.knobOwn[static_cast<size_t>(i)]);
            take(m.key[static_cast<size_t>(i)], sh.keyOwn[static_cast<size_t>(i)] && ext::uc1ButtonName(static_cast<std::uint8_t>(i)));
        }
        take(m.meters, sh.meters);
        take(m.grBus, sh.grBus);
        take(m.grComp, sh.grComp);
        take(m.grGate, sh.grGate);
    }
    return m;
}

bool uc1Gated(const Uc1OverMap& m, const std::vector<std::uint8_t>& f)
{
    if (m.empty() || f.size() < 8 || f[0] != 0xFF || f[1] != 0x13) return false;
    const LedId id{ f[4], f[5] };
    const LedTables& t = tables();
    for (int i = 0; i < 32; ++i) {
        if (m.knob[static_cast<size_t>(i)] >= 0 && t.knob[static_cast<size_t>(i)].count(id)) return true;
        if (m.key[static_cast<size_t>(i)] >= 0 && t.key[static_cast<size_t>(i)].count(id)) return true;
    }
    if (m.meters >= 0 && t.meters.count(id)) return true;
    if (m.grComp >= 0 && t.grComp.count(id)) return true;
    if (m.grGate >= 0 && t.grGate.count(id)) return true;
    return false;
}

float uc1OverBusGr(const Uc1OverMap& m)
{
    const ext::Uc1Show* s = m.showOf(m.grBus);
    return s ? static_cast<float>(s->grBus) : -1.f;
}

void Uc1OverPainter::letGo(const Uc1OverMap& m, const Send& send)
{
    for (int i = 0; i < 32; ++i) {
        if (ringOwned_[static_cast<size_t>(i)] && m.knob[static_cast<size_t>(i)] < 0) {
            for (auto& f : uc1::ringClearFrames(static_cast<std::uint8_t>(i), ring_[static_cast<size_t>(i)])) send(std::move(f));
            ringOwned_[static_cast<size_t>(i)] = false;
            ring_[static_cast<size_t>(i)].clear();
        }
        if (lamp_[static_cast<size_t>(i)] != 0 && m.key[static_cast<size_t>(i)] < 0) {
            for (auto& f : uc1::buttonLedFrames(static_cast<std::uint8_t>(i), false, false)) send(std::move(f));
            lamp_[static_cast<size_t>(i)] = 0;
        }
    }
    const std::uint8_t dark[5] = { 0, 0, 0, 0, 0 };
    if (compOwned_ && m.grComp < 0) {
        for (auto& f : uc1::grLadderFrames(uc1::kGrCompCell, dark, grComp_)) send(std::move(f));
        compOwned_ = false;
    }
    if (gateOwned_ && m.grGate < 0) {
        for (auto& f : uc1::grLadderFrames(uc1::kGrGateCell, dark, grGate_)) send(std::move(f));
        gateOwned_ = false;
    }
    if (metersSent_ && m.meters < 0) metersSent_ = false;   // what is under paints them again
}

void Uc1OverPainter::paint(const Uc1OverMap& m, const Send& send, bool force)
{
    if (force) {
        for (auto& r : ring_) r.clear();
        lamp_.fill(0);
        metersSent_ = false;
        grComp_ = uc1::GrLadder{};
        grGate_ = uc1::GrLadder{};
    }
    for (int i = 0; i < 32; ++i) {
        const auto k = static_cast<std::uint8_t>(i);
        if (const ext::Uc1Show* s = m.showOf(m.knob[static_cast<size_t>(i)])) {
            ringOwned_[static_cast<size_t>(i)] = true;
            const double v = s->rings[static_cast<size_t>(i)];
            auto& cache = ring_[static_cast<size_t>(i)];
            if (v >= 0) for (auto& f : uc1::ringFrames(k, v, s->dim[static_cast<size_t>(i)], cache)) send(std::move(f));
            else        for (auto& f : uc1::ringClearFrames(k, cache)) send(std::move(f));
        }
        if (const ext::Uc1Show* s = m.showOf(m.key[static_cast<size_t>(i)])) {
            const ext::KeyLamp& kl = s->keys[static_cast<size_t>(i)];
            const int lamp = kl.set ? kl.lamp : 0;
            if (lamp_[static_cast<size_t>(i)] != lamp + 1) {
                lamp_[static_cast<size_t>(i)] = lamp + 1;
                for (auto& f : uc1::buttonLedFrames(k, lamp > 0, lamp == 1)) send(std::move(f));
            }
        }
    }
    if (const ext::Uc1Show* s = m.showOf(m.meters)) {
        if (!metersSent_) {
            for (auto& row : meter_) std::fill(std::begin(row), std::end(row), uc1::kIoMeterUnknown);
            metersSent_ = true;
        }
        for (auto& f : uc1::ioMeterFrames(false, meterDb(s->meterInL), meterDb(s->meterInR), meter_[0], meter_[1])) send(std::move(f));
        for (auto& f : uc1::ioMeterFrames(true, meterDb(s->meterOutL), meterDb(s->meterOutR), meter_[2], meter_[3])) send(std::move(f));
    }
    if (const ext::Uc1Show* s = m.showOf(m.grComp)) {
        std::uint8_t t[5];
        uc1::grLadderTargets(uc1::grSubStep(static_cast<float>(s->grComp)), t);
        for (auto& f : uc1::grLadderFrames(uc1::kGrCompCell, t, grComp_)) send(std::move(f));
        compOwned_ = true;
    }
    if (const ext::Uc1Show* s = m.showOf(m.grGate)) {
        std::uint8_t t[5];
        uc1::grLadderTargets(uc1::grSubStep(static_cast<float>(s->grGate)), t);
        for (auto& f : uc1::grLadderFrames(uc1::kGrGateCell, t, grGate_)) send(std::move(f));
        gateOwned_ = true;
    }
}

} // namespace orc
