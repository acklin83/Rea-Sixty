#include "Uc1Surface.h"

#include "Bindings.h"
#include "DawUc1.h"
#include "ExtHost.h"
#include "Brightness.h"
#include "OrcLog.h"
#include "RmeFace.h"
#include "RmeManager.h"
#include "RmeSoftKeys.h"
#include "RmeState.h"
#include "RmeStrip.h"
#include "RmeUf1.h"
#include "TrackName.h"
#include "UC1Protocol.h"
#include "Uc1Leds.h"
#include "Uc1Rme.h"

#include <algorithm>
#include <cstdio>
#include <map>

namespace rme  = reasixty::rme;
namespace rmeu = reasixty::rme::uf1;
namespace rmei = reasixty::rme::input;
namespace rmes = reasixty::rme::strip;
namespace bnd  = uf8::bindings;

namespace orc {

namespace {

constexpr double       kFineFactor      = 0.25;   // as the UF1 and the UF8 (Uf8Surface.h)
constexpr std::int64_t kReadoutHoldMs   = 3000;   // SSL 360° releases the slot ~3 s after the last turn
constexpr int          kNameChars       = 12;     // the small triple's slot

using DK = bnd::DynamicBankKind;

DK kindOf(int k) { return k == 0 ? DK::RmeSnapshots : DK::RmeLayouts; }
int countOf(int k) { return k == 0 ? 8 : rme::kLayoutSlots; }

std::string cut(std::string s, std::size_t n)
{
    if (s.size() > n) s.resize(n);
    return s;
}

// The selected channel's row and number, and the parameter `id` on it if it has it.
struct Here {
    rmeu::Row r = rmeu::Row::Output;
    int ch = -1;
};
Here here(const rmei::State& in, const rme::State& st)
{
    Here h;
    h.r  = rmeu::rowAt(in.row.load());
    h.ch = rmei::selected(in, st, h.r);
    return h;
}

} // namespace

Uc1Surface::Uc1Surface(rmei::State& in, surfsleep::Clock& sleep, std::atomic<bool>& settings)
    : in_(in), sleep_(sleep), settings_(settings)
{
    if (auto* h = ext::Host::current()) {
        for (auto& link : h->uc1Faces()) ext_.push_back(std::make_unique<ExtUc1Face>(link));
        ov_ = h->uc1Overlays();
    }
    // ⇨ THE DAW ON THE UC1 (DawUc1.h, plan 20): one more face for the same painter.
    ext_.push_back(std::make_unique<ExtUc1Face>(std::make_shared<daw::DawUc1>()));
    dawFace_ = static_cast<int>(ext_.size()) - 1;
    cLamp_.fill(-1);
    dev_.setButtonHandler([this](const uc1::ButtonEvent& e) { onButton_(e); });
    dev_.setKnobHandler([this](const uc1::KnobEvent& e) { onKnob_(e); });
}

Uc1Surface::~Uc1Surface() { close(); }

std::int64_t Uc1Surface::nowMs_() const
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}

void Uc1Surface::close()
{
    if (dev_.isOpen()) dev_.close();
    std::lock_guard<std::mutex> lk(mu_);
    st_.open = false;
    st_.serial.clear();
}

Uc1Status Uc1Surface::status() const
{
    std::lock_guard<std::mutex> lk(mu_);
    return st_;
}

void Uc1Surface::off()
{
    if (dev_.isOpen()) {
        dev_.close();
        orc::logLine("ORC: UC1 switched off in the settings\n");
    }
    std::lock_guard<std::mutex> lk(mu_);
    st_.open = false;
    st_.serial.clear();
    st_.error.clear();
    st_.off = true;
}

void Uc1Surface::send_(const rmei::Writes& w)
{
    auto& mgr = rme::manager();
    for (const auto& [addr, val] : w) mgr.send(addr, val);
}

void Uc1Surface::tick(bool yielding)
{
    {
        std::lock_guard<std::mutex> lk(mu_);
        st_.off = false;
    }
    if (yielding) {
        if (dev_.isOpen()) {
            dev_.close();
            orc::logLine("ORC: UC1 handed over to REAPER\n");
        }
        std::lock_guard<std::mutex> lk(mu_);
        st_.open  = false;
        st_.serial.clear();
        st_.error = "handed over to REAPER";
        return;
    }
    if (dev_.isOpen() && dev_.needsReopen()) {
        orc::logLine("ORC: reopening the UC1\n");
        dev_.close();
        lastTry_ = {};
    }
    if (!dev_.isOpen()) {
        const auto now = std::chrono::steady_clock::now();
        if (now - lastTry_ < std::chrono::seconds(2)) return;
        lastTry_ = now;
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
                orc::logLine("ORC: UC1 not open: %s\n", lastErr_.c_str());
            }
            return;
        }
        lastErr_.clear();
        orc::logLine("ORC: UC1 open, serial %s.\n", dev_.serial().c_str());
        repaint_.store(true);
        menuDirty_.store(true);
        pushLight(sleep_.asleep.load(), led_.load(), lcd_.load());
    }
    paint_();
}

void Uc1Surface::pushLight(bool asleep, int led, int lcd)
{
    led_.store(brightness::clampLevel(led));
    lcd_.store(brightness::clampLevel(lcd));
    if (!dev_.isOpen()) return;
    const auto& bl = brightness::kTable[led_.load()];
    const auto& bs = brightness::kTable[lcd_.load()];
    for (auto& f : surfsleep::uc1Frames(asleep, bl.uc1_led, bs.uc1_lcd, bs.uc1_status))
        send_(std::move(f));
}

// ── painting, on the loop thread ─────────────────────────────────────────────

int Uc1Surface::extNow_() const
{
    const int m = extMode_.load();
    if (m < 0 || m >= static_cast<int>(ext_.size()) || !ext_[static_cast<size_t>(m)]->alive()) return -1;
    return m;
}

void Uc1Surface::send_(std::vector<std::uint8_t> f)
{
    if (uc1Gated(*ovMap(), f)) return;   // an overlay's LED (plan 19, F1)
    dev_.send(std::move(f));
}

void Uc1Surface::updateOverlays_(int ext)
{
    // On TotalMix or a face, and only on the main screen: PRESETS is ORC's.
    const int under = menu_.load() != kMain ? 0 : ext >= 0 ? ext::kUnderFaces : ext::kUnderTotalMix;
    auto next = std::make_shared<const Uc1OverMap>(buildUc1OverMap(ov_, under));
    const auto old = ovMap();
    for (const auto& o : old->ovs) {
        bool still = false;
        for (const auto& n : next->ovs) still = still || n == o;
        if (!still) o->input().leave();
    }
    const std::string claims = next->claims();
    if (claims != ovClaims_) {
        // What it let go of, dark first; then what is under paints it all again.
        ovPaint_.letGo(*next, [this](std::vector<std::uint8_t> f) { dev_.send(std::move(f)); });
        ovClaims_ = claims;
        repaint_.store(true);
    }
    std::lock_guard<std::mutex> lk(ovMu_);
    ovMap_ = std::move(next);
}

void Uc1Surface::paint_()
{
    const bool forced = paintBase_();
    const auto m = ovMap();
    if (!m->empty())
        ovPaint_.paint(*m, [this](std::vector<std::uint8_t> f) { dev_.send(std::move(f)); }, forced);
}

bool Uc1Surface::paintBase_()
{
    // ⇨ WHICH FACE: an extension's, asked for by a show action or the menu
    // (ExtFace.h requestShow); the same one again, or the menu's "TotalMix" (an
    // empty id), goes back. The edge repaints everything, either way.
    {
        std::string want;
        if (ext::takeShow(ext::kSurfaceUc1, want)) {
            for (std::size_t i = 0; i < ext_.size(); ++i)
                if (ext_[i]->id() == want && ext_[i]->alive())
                    extMode_.store(extNow_() == static_cast<int>(i) ? -1 : static_cast<int>(i));
            if (want.empty()) extMode_.store(-1);
        }
        // ⇨ WITHOUT TOTALMIX THE UC1 SHOWS THE DAW (plan 20, as the UF1): while a
        // DAW is connected and nothing else was asked for.
        if (!totalMixOn_.load() && extMode_.load() < 0 && dawFace_ >= 0 && ext_[static_cast<size_t>(dawFace_)]->alive())
            extMode_.store(dawFace_);
        const int m = extNow_();
        if (m != extPainted_) {
            if (extPainted_ >= 0) {
                ext_[static_cast<size_t>(extPainted_)]->release([this](std::vector<std::uint8_t> f) { send_(std::move(f)); });
                ext_[static_cast<size_t>(extPainted_)]->leave();
            }
            extPainted_ = m;
            repaint_.store(true);
            ext::setShowing(ext::kSurfaceUc1, m >= 0 ? ext_[static_cast<size_t>(m)]->id() : std::string());
        }
        updateOverlays_(m);
        // ⇨ THE BUS COMPRESSOR'S NEEDLE: only an extension moves it in ORC, an
        // overlay's first; the device streams the value (UC1Device's 50 Hz GR
        // frame), at rest otherwise.
        const float ovGr = uc1OverBusGr(*ovMap());
        dev_.setGainReduction(ovGr >= 0 ? ovGr : m >= 0 ? ext_[static_cast<size_t>(m)]->busGr() : 0.f);
        // The extension's glass, unless PRESETS has it (ORC's, painted below).
        if (m >= 0 && menu_.load() == kMain) {
            const bool force = repaint_.exchange(false) || shownMenu_ != kMain;
            shownMenu_ = kMain;
            ext_[static_cast<size_t>(m)]->paint([this](std::vector<std::uint8_t> f) { send_(std::move(f)); }, force);
            return force;
        }
    }
    bool forced = false;
    if (repaint_.exchange(false)) {
        forced = true;
        shownMenu_ = -1;
        cChannel_.clear();
        cLarge_.clear();
        cReadout_[0].clear(); cReadout_[1].clear();
        cLamp_.fill(-1);
        for (auto& r : cRing_) r.clear();   // a size mismatch makes ringFrames send every cell
        for (auto& m : cMeter_) for (auto& c : m) c = uc1::kIoMeterUnknown;
        darkSent_ = false;
        menuDirty_.store(true);
    }
    // The keys that do nothing here, dark once per open.
    if (!darkSent_) {
        for (std::uint8_t id : uc1rme::kDarkKeys)
            for (auto& f : uc1::buttonLedFrames(id, false, false)) send_(std::move(f));
        darkSent_ = true;
    }
    const int m = menu_.load();
    if (m != shownMenu_) {
        // The banner and the menu dots, as Rea-Sixty's UC1Surface::setMode sends them.
        send_(uc1::buildCentralMode(m == kMain ? uc1::CentralMode::Main : uc1::CentralMode::Presets));
        send_(uc1::buildBcModeDot(m == kMain));
        for (auto& f : uc1::buildMenuDot(uc1::kCellPresetsDot, m != kMain)) send_(std::move(f));
        if (m == kMain) {
            // Back from the menu: everything of the main screen again.
            cChannel_.clear();
            cReadout_[0].clear(); cReadout_[1].clear();
        }
        shownMenu_ = m;
        menuDirty_.store(true);
    }
    if (m == kMain) paintMain_();
    else if (menuDirty_.exchange(false)) paintMenu_();

    // The lamps, in every menu: they say what the channel does.
    auto& mgr = rme::manager();
    const rme::State st = mgr.snapshot();
    const Here h = here(in_, st);
    for (std::uint8_t id : uc1rme::kLampKeys) {
        const uc1rme::Key k = uc1rme::key(id);
        bool on = false;
        if (h.ch >= 0) {
            switch (k.kind) {
                case uc1rme::Kind::Toggle:
                case uc1rme::Kind::Shelf: {
                    const rmes::Param* p = rmes::find(k.param);
                    double v = 0.0;
                    if (p && rmes::available(st, h.r, h.ch, *p) && rmes::value(st, h.r, h.ch, *p, v))
                        on = (k.kind == uc1rme::Kind::Shelf) ? v < 0.5 : v >= 0.5;   // Shelf: lit on Bell (0)
                    break;
                }
                // The UF8's rule (Uf8Rme): solo in the effective submix, the cue on an output.
                case uc1rme::Kind::Solo:
                    on = rmeu::soloLampOn(st, h.r, h.ch, rmeu::effectiveSubmix(st, in_.submix.load()));
                    break;
                case uc1rme::Kind::Cut:  on = rmeu::muted(st, h.r, h.ch); break;
                default: break;
            }
        }
        if (k.kind == uc1rme::Kind::Fine) on = fineHeld_.load();
        const int want = on ? 1 : 0;
        if (cLamp_[id] == want) continue;
        cLamp_[id] = want;
        // The two-frame writes per key group: Uc1Leds.h, the rules Rea-Sixty uses.
        for (auto& f : uc1::buttonLedFrames(id, on, false)) send_(std::move(f));
    }

    // The rings: where each mapped parameter stands, dark for the rest.
    for (std::uint8_t id : uc1rme::kRingKnobs) {
        const uc1rme::Knob kn = uc1rme::knob(id);
        const rmes::Param* p = kn.param ? rmes::find(kn.param) : nullptr;
        double v = 0.0;
        auto& cache = cRing_[id];
        if (kn.level && h.ch >= 0) {
            bool known = false;
            const double db = rmeu::levelDb(st, h.r, h.ch, rmeu::effectiveSubmix(st, in_.submix.load()), known);
            if (known) for (auto& f : uc1::ringFrames(id, rme::dbToFaderlin(db), false, cache)) send_(std::move(f));
            else       for (auto& f : uc1::ringClearFrames(id, cache)) send_(std::move(f));
        } else if (h.ch >= 0 && p && rmes::available(st, h.r, h.ch, *p) && rmes::value(st, h.r, h.ch, *p, v)) {
            for (auto& f : uc1::ringFrames(id, rmes::norm(*p, h.r, v), false, cache)) send_(std::move(f));
        } else {
            for (auto& f : uc1::ringClearFrames(id, cache)) send_(std::move(f));
        }
    }

    // ⇨ THE I/O METERS: the channel's level from TotalMix, on input and output
    // alike (Frank 04.12.2026). Read as the UF8 reads it (Uf8Rme): the row's level
    // map, the right side from n + 1 on a stereo channel only. Dark while TotalMix
    // sends no levels ("Send Peak Level" off in its OSC settings) or on the FX row.
    float dbL = -150.f, dbR = -150.f;
    if (h.ch >= 0) {
        const std::map<int, double>* lv = (h.r == rmeu::Row::Input) ? &st.levelIn
                                        : (h.r == rmeu::Row::Playback) ? &st.levelPb
                                        : (h.r == rmeu::Row::Output) ? &st.levelOut : nullptr;
        if (lv) {
            if (const auto it = lv->find(h.ch); it != lv->end()) dbL = dbR = static_cast<float>(it->second);
            const rme::Channel* c = rmeu::channelOf(st, h.r, h.ch);
            if (c && c->stereo)
                if (const auto ir = lv->find(h.ch + 1); ir != lv->end()) dbR = static_cast<float>(ir->second);
        }
    }
    for (auto& f : uc1::ioMeterFrames(false, dbL, dbR, cMeter_[0], cMeter_[1])) send_(std::move(f));
    for (auto& f : uc1::ioMeterFrames(true,  dbL, dbR, cMeter_[2], cMeter_[3])) send_(std::move(f));
    return forced;
}

void Uc1Surface::paintMain_()
{
    auto& mgr = rme::manager();
    const rme::State  st  = mgr.snapshot();
    const rme::Config cfg = mgr.config();
    const Here h = here(in_, st);
    const std::int64_t now = nowMs_();

    // ── the header: row, colour, the channel and its neighbours, its number ──
    const std::vector<int> vis = rmeu::visibleChannels(st, h.r);
    std::string prev, curr, next;
    auto nameOf = [&](int ch) { return cut(utf8ToLatin1(rmeu::displayName(st, h.r, ch)), kNameChars); };
    if (h.ch >= 0) {
        curr = nameOf(h.ch);
        const int at = static_cast<int>(std::find(vis.begin(), vis.end(), h.ch) - vis.begin());
        if (at > 0 && at <= static_cast<int>(vis.size())) prev = nameOf(vis[static_cast<size_t>(at - 1)]);
        if (at + 1 < static_cast<int>(vis.size())) next = nameOf(vis[static_cast<size_t>(at + 1)]);
    } else {
        curr = rme::manager().link() == rme::LinkState::Online ? "no channel" : "no TotalMix";
    }
    int palette = 0;
    if (const rme::Channel* c = h.ch >= 0 ? rmeu::channelOf(st, h.r, h.ch) : nullptr; c && c->colour >= 0 && c->colour < 9)
        palette = cfg.colourMap[c->colour];
    // ⇨ THE COLOUR BAR SAYS WHERE THE LEVEL GOES, as on the UF8 and the UF1
    // (rmeu::barText): "> Phones 2" on inputs and playbacks, OUTPUT, FX (Frank
    // 04.12.2026). Twelve characters, as the UF8's cell.
    const std::string bar = cut(utf8ToLatin1(rmeu::barText(st, h.r, rmeu::effectiveSubmix(st, in_.submix.load()))), 12);
    const std::string key = std::to_string(static_cast<int>(h.r)) + "|" + std::to_string(h.ch) + "|"
                          + prev + "|" + curr + "|" + next + "|" + std::to_string(palette) + "|" + bar;
    if (key != cChannel_) {
        const bool channelMoved = cChannel_.empty()
            || cChannel_.substr(0, cChannel_.find('|', cChannel_.find('|') + 1))
               != key.substr(0, key.find('|', key.find('|') + 1));
        cChannel_ = key;
        send_(uc1::buildCentralLabel(bar));
        send_(uc1::buildFocusedColour(static_cast<std::uint8_t>(palette)));
        send_(uc1::buildTrackNameTripleSmall(prev, curr, next));
        cLarge_ = uc1::buildTrackNameTripleLarge(prev, curr, next);
        send_(std::vector<std::uint8_t>(cLarge_));
        for (auto& f : uc1::buildSevenSeg(h.ch >= 0 ? static_cast<unsigned>(h.ch + 1) : 0u))
            send_(std::move(f));
        // Another channel: the last readout belonged to the old one.
        if (channelMoved) {
            for (int z = 0; z < 2; ++z)
                if (!cReadout_[z].empty()) {
                    cReadout_[z].clear();
                    send_(uc1::buildDisplayInvalidate(z == 0 ? uc1::zone::kChannelStripReadout
                                                                 : uc1::zone::kBusCompReadout));
                }
        }
    }

    // ── the readout: what the UC1 just changed ────────────────────────────────
    std::string param;
    bool bus = false, fresh = false;
    {
        std::lock_guard<std::mutex> lk(edMx_);
        if (edDirty_) { param = edParam_; bus = edBus_; fresh = true; edDirty_ = false; }
    }
    if (fresh && h.ch >= 0) {
        const rmes::Param* p = rmes::find(param);
        double v = 0.0;
        std::string label, value;
        if (param == uc1rme::kLevel) {
            // The channel's level, as the UF8 shows it under its fader.
            bool known = false;
            const double db = rmeu::levelDb(st, h.r, h.ch, rmeu::effectiveSubmix(st, in_.submix.load()), known);
            if (known) { label = "Level"; value = rme::face::dbText(db) + (db > -99.0 ? " dB" : ""); }
        } else if (p && rmes::value(st, h.r, h.ch, *p, v)) {
            label = utf8ToLatin1(rmes::label(st, h.r, h.ch, *p));
            value = utf8ToLatin1(rmes::format(*p, h.r, v));
        }
        if (!label.empty()) {
            const int z = bus ? 1 : 0;
            const std::string text = uc1::formatReadout(label, value);
            if (text != cReadout_[z]) {
                cReadout_[z] = text;
                // SSL 360°'s burst (Rea-Sixty's pushFocusedParamReadout_):
                // precursor, the large triple, the text.
                send_(uc1::buildReadoutPrecursor(0x00));
                if (!cLarge_.empty()) send_(std::vector<std::uint8_t>(cLarge_));
                send_(uc1::buildDisplayText(z == 0 ? uc1::zone::kChannelStripReadout
                                                       : uc1::zone::kBusCompReadout, text, text.size()));
            }
            readoutMs_[z] = now;
            // One line at a time: the other zone lets go.
            const int o = 1 - z;
            if (!cReadout_[o].empty()) {
                cReadout_[o].clear();
                send_(uc1::buildDisplayInvalidate(o == 0 ? uc1::zone::kChannelStripReadout
                                                             : uc1::zone::kBusCompReadout));
            }
        }
    }
    for (int z = 0; z < 2; ++z) {
        if (cReadout_[z].empty() || now - readoutMs_[z] < kReadoutHoldMs) continue;
        cReadout_[z].clear();
        send_(uc1::buildDisplayInvalidate(z == 0 ? uc1::zone::kChannelStripReadout
                                                     : uc1::zone::kBusCompReadout));
    }
}

// PRESETS: TotalMix' snapshots and layouts, the frames and their order as
// Rea-Sixty's UC1Surface::renderPresetsSubscreen_ sends them.
void Uc1Surface::paintMenu_()
{
    const int kind = presetKind_.load();
    if (menu_.load() == kPick) {
        send_(uc1::buildLcdHeader("PRESETS"));
        send_(uc1::buildTrackNameTripleLarge("", kind == 0 ? "SNAPSHOTS" : "LAYOUTS",
                                                 kind == 0 ? "LAYOUTS" : "SNAPSHOTS"));
        send_(uc1::buildMenuCommit());
        return;
    }
    const int n   = countOf(kind);
    const int sel = std::clamp(presetSel_.load(), 0, n - 1);
    auto slot = [&](int i) -> std::string {
        if (i < 0 || i >= n) return {};
        const rme::softkeys::DynSlot d = rme::softkeys::dynSlot(kindOf(kind), i);
        // The loaded one is marked; the list has no lamp of its own.
        std::string s = (d.led == 2 ? "* " : "") + utf8ToLatin1(d.label);
        return cut(s, 14);
    };
    send_(uc1::buildCentralMode(uc1::CentralMode::PresetsSub));
    send_(uc1::buildLcdHeader(kind == 0 ? "SNAPSHOTS " : "LAYOUTS "));
    send_(uc1::buildPresetListScroll(slot(sel - 2), slot(sel - 1), slot(sel), slot(sel + 1), slot(sel + 2)));
    send_(uc1::buildLcdSubHeader("PRESETS"));
    send_(uc1::buildMenuIndicator08());
    send_(uc1::buildMenuCommit());
}

// ── input, on the device thread ──────────────────────────────────────────────

void Uc1Surface::setMenu_(int m)
{
    if (m == kList) presetSel_.store(0);
    menu_.store(m);
    menuDirty_.store(true);
}

void Uc1Surface::note_(const char* param, bool busComp)
{
    std::lock_guard<std::mutex> lk(edMx_);
    edParam_ = param;
    edBus_   = busComp;
    edDirty_ = true;
}

void Uc1Surface::onKnob_(const uc1::KnobEvent& e)
{
    ext::setInputSurface(ext::kSurfaceUc1);
    if (sleep_.wake(nowMs_(), true)) return;       // a turn on a dark surface only wakes
    if (e.delta == 0) return;
    // ⇨ AN OVERLAY'S POT (plan 19, F1): its turns go to the overlay only. The two
    // encoders count detents, as a face's (uc1::stepDetents).
    if (e.id < 32) {
        const auto om = ovMap();
        if (ext::Uc1Link* o = om->owner(om->knob[e.id])) {
            int steps = e.delta;
            if (e.id == uc1::knob::kChannelEncoder)  steps = uc1::stepDetents(ovChAcc_, ovChLast_, e.delta);
            else if (e.id == uc1::knob::kBcEncoder)  steps = uc1::stepDetents(ovSecAcc_, ovSecLast_, e.delta);
            if (steps != 0) o->knob(e.id, steps);
            return;
        }
    }
    // An extension shows: every pot is its own (Frank 12.12.2026), unless PRESETS is open.
    if (const int m = extNow_(); m >= 0 && menu_.load() == kMain) {
        ext_[static_cast<size_t>(m)]->knob(e);
        return;
    }
    auto& mgr = rme::manager();
    const rme::State  st  = mgr.snapshot();
    const rme::Config cfg = mgr.config();

    // The second encoder: the row, or in PRESETS the kind and then the entry.
    // Both encoders count detents, not counts (uc1::stepDetents).
    if (e.id == uc1::knob::kBcEncoder) {
        const int delta = uc1::stepDetents(secAcc_, secLast_, e.delta);
        if (delta == 0) return;
        switch (menu_.load()) {
            case kPick:
                presetKind_.store(1 - presetKind_.load());
                menuDirty_.store(true);
                return;
            case kList: {
                const int n = countOf(presetKind_.load());
                presetSel_.store(std::clamp(presetSel_.load() + (delta > 0 ? 1 : -1), 0, n - 1));
                menuDirty_.store(true);
                return;
            }
            default:
                rmei::stepRow(in_, delta > 0 ? 1 : -1);
                return;
        }
    }
    if (menu_.load() != kMain) return;

    // CHANNEL: the selected channel, as the UF1's channel encoder (RmeInput).
    if (e.id == uc1::knob::kChannelEncoder) {
        const int delta = uc1::stepDetents(chAcc_, chLast_, e.delta);
        if (delta == 0) return;
        // ⇨ FINE + CHANNEL: the submix, as SEND/PLUG-IN 1-8 or the nav cross's
        // left / right on the UF1 and the UF8 (RmeInput::stepSubmix; Frank
        // 04.12.2026). The colour bar says which one ("> Phones 2").
        if (fineHeld_.load()) {
            rmei::stepSubmix(in_, st, cfg, delta > 0 ? 1 : -1);
            return;
        }
        const auto r = rmeu::rowAt(in_.row.load());
        const int n = rmeu::stepChannel(rmeu::visibleChannels(st, r), rmei::selected(in_, st, r), delta,
                                        [&](int ch) { return rmeu::orderKey(st, r, ch); });
        if (n >= 0) {
            rmei::select(in_, r, n);
            rmei::followBank(in_, st, cfg, r, n);
        }
        return;
    }

    const uc1rme::Knob k = uc1rme::knob(e.id);
    if (k.level) {
        // The channel's fader: the step of a pot on the UF1 (Pot step on its page),
        // finer with FINE (RmeInput::nudgeLevel, as the UF1's pots).
        const Here h = here(in_, st);
        if (h.ch < 0) return;
        rmei::Writes w;
        rmei::nudgeLevel(in_, st, h.r, h.ch, e.delta, cfg.vpotStepDb, fineHeld_.load() ? kFineFactor : 1.0, w);
        send_(w);
        note_(uc1rme::kLevel, false);
        return;
    }
    if (!k.param) return;
    const rmes::Param* p = rmes::find(k.param);
    const Here h = here(in_, st);
    if (!p || h.ch < 0 || !rmes::available(st, h.r, h.ch, *p)) return;
    // A pot: every count, as the UF1's pots in STRIP (RmeStrip::nudge scales it).
    send_(rmes::nudge(st, h.r, h.ch, *p, e.delta, fineHeld_.load() ? kFineFactor : 1.0));
    note_(k.param, k.busComp);
}

void Uc1Surface::onButton_(const uc1::ButtonEvent& e)
{
    ext::setInputSurface(ext::kSurfaceUc1);
    const bool woke = sleep_.wake(nowMs_(), e.pressed);
    if (wakeSwallow_.button(e.id, e.pressed, woke)) return;
    const uc1rme::Key k = uc1rme::key(e.id);
    // ⇨ AN OVERLAY'S KEY (plan 19, F1). Never 360: it has no name, so no overlay
    // can own it.
    if (e.id < 32) {
        const auto om = ovMap();
        if (ext::Uc1Link* o = om->owner(om->key[e.id])) {
            o->button(e.id, e.pressed);
            return;
        }
    }
    // A face shows (an extension's or the DAW's): every key is its own but 360
    // (Frank 12.12.2026), PRESETS too since 17.12.2026 ("Der Fläche geben"); under
    // TotalMix PRESETS opens its snapshots and layouts, below.
    if (const int m = extNow_(); m >= 0 && menu_.load() == kMain && k.kind != uc1rme::Kind::Settings) {
        ext_[static_cast<size_t>(m)]->button(e);
        return;
    }
    if (k.kind == uc1rme::Kind::Fine) { fineHeld_.store(e.pressed); return; }
    if (!e.pressed) return;

    switch (k.kind) {
        case uc1rme::Kind::Settings: settings_.store(true); return;
        case uc1rme::Kind::Presets:  setMenu_(menu_.load() == kMain ? kPick : kMain); return;
        case uc1rme::Kind::Back:
            if (menu_.load() == kList)      setMenu_(kPick);
            else if (menu_.load() == kPick) setMenu_(kMain);
            return;
        case uc1rme::Kind::EncPush:
            if (menu_.load() == kMain) {
                // TotalMix' window, the same decision as the nav cross centre
                // (RmeInput::toggleWindow, Uf8Faces' TotalMix face).
                rmei::Host host;
                host.online = [] { return rme::manager().link() == rme::LinkState::Online; };
                rmei::Writes w;
                rmei::toggleWindow(in_, host, w);
                send_(w);
                return;
            }
            [[fallthrough]];   // in PRESETS: a confirm
        case uc1rme::Kind::Confirm:
            if (menu_.load() == kPick) { setMenu_(kList); return; }
            if (menu_.load() == kList) {
                // Loaded on CONFIRM, never by turning: a snapshot moves the whole
                // mix (Frank 04.12.2026).
                rme::softkeys::loadDyn(kindOf(presetKind_.load()), presetSel_.load());
                menuDirty_.store(true);
            }
            return;
        default: break;
    }
    if (menu_.load() != kMain) return;

    auto& mgr = rme::manager();
    const rme::State st = mgr.snapshot();
    const Here h = here(in_, st);
    if (h.ch < 0) return;
    switch (k.kind) {
        case uc1rme::Kind::Toggle: {
            const rmes::Param* p = rmes::find(k.param);
            if (!p || !rmes::available(st, h.r, h.ch, *p)) return;
            send_(rmes::press(st, h.r, h.ch, *p));
            note_(k.param, false);
            return;
        }
        case uc1rme::Kind::Shelf: {
            const rmes::Param* p = rmes::find(k.param);
            double v = 0.0;
            if (!p || !rmes::available(st, h.r, h.ch, *p)) return;
            rmes::value(st, h.r, h.ch, *p, v);
            send_(rmes::setTo(st, h.r, h.ch, *p, v < 0.5 ? 1.0 : 0.0));   // Bell <-> Shelf
            note_(k.param, false);
            return;
        }
        case uc1rme::Kind::Solo: {
            // As the UF8's SOLO (Uf8Rme::solo): on an output the Cue, where TotalMix
            // has it too; otherwise solo into the EFFECTIVE submix. The stored one
            // is -1 until a submix was picked, and with it there was no address
            // at all (Frank 04.12.2026: "Solo geht nicht").
            if (h.r == rmeu::Row::Output) {
                const auto m = rmeu::cueToggle(st, h.ch);
                if (!m.first.empty()) mgr.send(m.first, m.second);
                return;
            }
            const int sub = rmeu::effectiveSubmix(st, in_.submix.load());
            const std::string a = rmeu::soloAddress(h.r, h.ch, sub);
            if (!a.empty()) mgr.send(a, rmeu::soloed(st, h.r, h.ch, sub) ? 0.0f : 1.0f);
            return;
        }
        case uc1rme::Kind::Cut: {
            const auto t = rmeu::muteToggle(st, h.r, h.ch);
            if (!t.first.empty()) mgr.send(t.first, t.second);
            return;
        }
        default: return;
    }
}

} // namespace orc
