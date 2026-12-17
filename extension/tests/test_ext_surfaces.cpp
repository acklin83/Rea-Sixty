// ORC extensions, stage 2b (plan .local-docs/orc-extensions-plan.md, section 13):
// an extension's UF1 and UC1 faces. The script's show into frames through
// ExtUf1Face / ExtUc1Face, the controls' input back to the script. Frames go to a
// recorder; no device.

#include "ExtFace.h"
#include "ExtRuntime.h"
#include "ExtUc1Face.h"
#include "ExtUc1Overlay.h"
#include "ExtUf1Face.h"
#include "ExtUf1Overlay.h"
#include "Palette.h"
#include "Uc1Leds.h"
#include "Uf1EqCurve.h"
#include "Protocol.h"

#include "lua.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "TestScratch.h"

namespace fs = std::filesystem;
using namespace orc;
using namespace orc::ext;

static int g_fail = 0;
#define EXPECT(cond) do { if (!(cond)) { \
    std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); ++g_fail; } } while (0)

static bool contains(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

static bool waitFor(const std::function<bool()>& pred, int ms = 5000)
{
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    while (std::chrono::steady_clock::now() < end) {
        if (pred()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return pred();
}

static void settle(Extension& x)
{
    auto stage = std::make_shared<std::atomic<int>>(0);
    x.post([&x, stage](lua_State*) {
        x.post([stage](lua_State*) { stage->store(2); return -1; });
        stage->store(1);
        return -1;
    });
    waitFor([&] { return stage->load() == 2 || x.state() != RunState::Running; });
}

static std::unique_ptr<Extension> run(const std::string& name, const std::string& main, const std::string& surfaces)
{
    const std::string dir = testscratch::makeDir("ext_uf1_" + name);
    fs::create_directories(dir);
    std::ofstream(dir + "/main.luau") << main;
    Manifest m;
    std::string err;
    const std::string json = "{\"id\":\"ch.test." + name + "\",\"name\":\"T\",\"version\":\"1.0.0\",\"api\":1,"
                             "\"minOrc\":\"1.0.0\",\"main\":\"main.luau\",\"surfaces\":" + surfaces + "}";
    if (!parseManifest(json, "2.0.0", m, err)) std::printf("manifest: %s\n", err.c_str());
    Limits l;
    l.callMs = 3000;
    l.loadMs = 10000;
    auto x = std::make_unique<Extension>(m, dir, dir + "/data", "2.0.0", l);
    x->start();
    x->waitLoaded(15000);
    settle(*x);
    return x;
}

static std::string log(Extension& x)
{
    std::string s;
    for (const auto& l : x.recentLog()) s += l + "\n";
    return s;
}

// The recorded frames as one text, so a test can look for what was written.
struct Recorder {
    std::vector<std::vector<std::uint8_t>> frames;
    reasixty::rme::face::Out out()
    {
        return { [this](std::vector<std::uint8_t> f) { frames.push_back(std::move(f)); },
                 [this](std::vector<std::uint8_t> f) { frames.push_back(std::move(f)); } };
    }
    bool hasText(const std::string& t) const
    {
        for (const auto& f : frames)
            if (std::search(f.begin(), f.end(), t.begin(), t.end()) != f.end()) return true;
        return false;
    }
};

int main()
{
    // ── what a script declares and shows ─────────────────────────────────────
    {
        auto x = run("show",
            "local face = orc.uf1.face {\n"
            "  name = 'One',\n"
            "  onFader = function(pos) orc.store.set('fader', pos) end,\n"
            "  onTouch = function(down) orc.log('touch ' .. tostring(down)) end,\n"
            "  onVpot = function(p, n) orc.log('vpot ' .. p .. ' ' .. n) end,\n"
            "  onFaderPot = function(n) orc.log('faderpot ' .. n) end,\n"
            "  onJog = function(n) orc.log('jog ' .. n) end,\n"
            "  onChannel = function(n) orc.log('channel ' .. n) end,\n"
            "  onSoftKey = function(k, d) orc.log('soft ' .. k .. ' ' .. tostring(d)) end,\n"
            "  onButton = function(name, d) orc.log('button ' .. name .. ' ' .. tostring(d)) end,\n"
            "  onLeave = function() orc.log('left') end,\n"
            "}\n"
            "face:show {\n"
            "  strip = { name = 'Lamp', value = 'Bri 80%', readout = '80%', number = 3, info = 'Hue room',\n"
            "            softKey = 'ON', colour = 'FF8000', fader = 0.8, ring = 0.5, meter = 1, solo = true },\n"
            "  pots = { { name = 'Hue', value = '120', ring = 0.3, colour = '00FF00' }, nil, { name = 'Sat' } },\n"
            "  softKeys = { { label = 'Warm', lamp = 'bright' }, { label = 'Cold', lamp = 'dim' } },\n"
            "  title = 'Lights', subtitle = '1/2', time = 'HUE',\n"
            "  keys = { flip = 'bright', play = { lamp = 'dim', colour = '00FF00' } },\n"
            "}\n",
            "[\"uf1\"]");
        EXPECT(x->state() == RunState::Running);
        EXPECT(x->uf1() && x->uf1()->name() == "One" && !x->uf8());
        EXPECT(x->faceSurfaces() == kSurfaceUf1);
        const auto s = x->uf1()->show();
        EXPECT(s->name == "Lamp" && s->number == "3" && s->fader > 0.79 && s->solo && !s->cut);
        EXPECT(s->pots[0].name == "Hue" && s->pots[0].hasRgb && s->pots[1].name.empty() && s->pots[2].ring < 0);
        EXPECT(s->soft[0].lamp == 2 && s->soft[1].lamp == 1 && s->title == "Lights" && s->time == "HUE");
        EXPECT(s->keys[0x38].set && s->keys[0x38].lamp == 2 && s->keys[0x3D].hasRgb);

        // Painted: every cell TotalMix' painter owns gets written on a forced pass.
        ExtUf1Face face(x->uf1());
        Recorder rec;
        int vpotRows = 0, skRows = 0, cycles = 0;
        std::array<uf1spread::SkCell, 4> lastCells{};
        uf1spread::VpotRow lastRow;
        Uf1ExtHooks h;
        h.emitVpotRow  = [&](const uf1spread::VpotRow& r, bool) { ++vpotRows; lastRow = r; };
        h.emitSoftKeys = [&](const std::array<uf1spread::SkCell, 4>& c, bool) { ++skRows; lastCells = c; };
        h.publishCycle = [&](std::vector<std::vector<std::uint8_t>>, std::vector<std::vector<std::uint8_t>> tail) {
            ++cycles;
            for (auto& f : tail) rec.frames.push_back(std::move(f));
        };
        h.faderTouched = [] { return false; };
        h.faderPos     = [] { return std::uint16_t(0); };
        face.paint(rec.out(), h, /*force*/ true);
        EXPECT(rec.hasText("Lamp") && rec.hasText("Bri 80%") && rec.hasText("Hue room") && rec.hasText("ON"));
        EXPECT(rec.hasText("LIGHTS") || rec.hasText("Lights"));
        EXPECT(vpotRows == 1 && skRows == 1 && cycles == 1);
        EXPECT(lastRow.names[0] == "Hue" || contains(lastRow.line[0], "Hue"));
        EXPECT(lastCells[0].label == "Warm" && lastCells[0].on && lastCells[1].label == "Cold" && !lastCells[1].on);
        EXPECT(lastCells[2].haveLabel && lastCells[2].label.empty());   // a key left out: its old name goes
        // The motor goes to 0.8 of its travel.
        bool motor = false;
        for (const auto& f : rec.frames)
            if (f.size() > 2 && f == ::uf1::buildMotorPosition(static_cast<std::uint16_t>(std::lround(0.8 * ::uf1::kFaderMax))))
                motor = true;
        EXPECT(motor);
        // A second pass with nothing new sends nothing but the paced cycle.
        rec.frames.clear();
        face.paint(rec.out(), h, false);
        EXPECT(cycles == 2 && rec.frames.size() <= 2);

        // The UF1's controls back to the script.
        using K = ::uf1::InputKind;
        face.input({ K::FaderTouch, 0, true });
        face.input({ K::FaderPosition, 0, false, 0, static_cast<std::uint16_t>(::uf1::kFaderMax / 2) });
        face.input({ K::FaderTouch, 0, false });
        face.input({ K::FaderPosition, 0, false, 0, 100 });   // no hand: the motor, not a move
        face.input({ K::EncoderRotate, ::uf1::enc::kVpot3, false, 2 });
        face.input({ K::EncoderRotate, ::uf1::enc::kVpotAboveFader, false, -1 });
        face.input({ K::EncoderRotate, ::uf1::enc::kJog, false, 5 });
        face.input({ K::EncoderRotate, ::uf1::enc::kChannel, false, 1 });
        face.input({ K::Button, ::uf1::btn::kDisplaySoft2, true });
        face.input({ K::Button, ::uf1::btn::kMode, true });
        face.input({ K::Button, ::uf1::btn::kSolo, false });
        face.leave();
        face.leave();
        settle(*x);
        const std::string l = log(*x);
        EXPECT(contains(l, "touch true") && contains(l, "touch false"));
        EXPECT(contains(l, "vpot 3 2") && contains(l, "faderpot -1") && contains(l, "jog 5") && contains(l, "channel 1"));
        EXPECT(contains(l, "soft 2 true") && contains(l, "button mode true") && contains(l, "button solo false"));
        std::size_t left = 0;
        for (std::size_t p = l.find("left"); p != std::string::npos; p = l.find("left", p + 1)) ++left;
        EXPECT(left == 1);
        if (g_fail) std::printf("%s", l.c_str());
    }
    {
        // F5 (plan section 19): GR, L/R level, SEL's colour, the header's other cells.
        auto x = run("vocab1",
            "local face = orc.uf1.face {}\n"
            "face:show {\n"
            "  strip = { readout = '-3.0', unit = 'dB', ring = 0.5, ringStyle = 'bi', meterL = 1, meterR = 0,\n"
            "            grComp = 6, grGate = 20, sel = true, selColour = 'FF0000' },\n"
            "  title = 'Plug', subtitle = 'Row two', subtitle2 = 'Row three', page = '2/3', fine = 'ON',\n"
            "}\n",
            "[\"uf1\"]");
        EXPECT(x->state() == RunState::Running);
        ExtUf1Face face(x->uf1());
        Recorder rec;
        std::vector<std::vector<std::uint8_t>> meters;
        Uf1ExtHooks h;
        h.publishCycle = [&](std::vector<std::vector<std::uint8_t>> m, std::vector<std::vector<std::uint8_t>> tail) {
            meters = std::move(m);
            for (auto& f : tail) rec.frames.push_back(std::move(f));
        };
        h.faderTouched = [] { return false; };
        h.faderPos     = [] { return std::uint16_t(0); };
        face.paint(rec.out(), h, true);
        auto has = [&](const std::vector<std::uint8_t>& want) {
            for (const auto& f : meters) if (f == want) return true;
            return false;
        };
        const std::uint8_t lr[] = { 31, 0, 0, 0 };
        const std::uint8_t gc = uf8::grByteFromDb(6), gg = uf8::grByteFromDb(20);
        EXPECT(has(::uf1::buildScreen(0x0009, lr)));
        EXPECT(has(::uf1::buildScreen(0x0015, std::span<const std::uint8_t>(&gc, 1))) && gc > 0);
        EXPECT(has(::uf1::buildScreen(0x0016, std::span<const std::uint8_t>(&gg, 1))));
        bool selRed = false;
        for (const auto& f : rec.frames)
            if (f == ::uf1::buildColourRgb(::uf1::led::kSel, 0xFF0000u)) selRed = true;
        EXPECT(selRed);
        EXPECT(rec.hasText("Row three") && rec.hasText("2/3") && rec.hasText("ON"));
    }
    {
        // F5: the EQ screen, Layout 3, the graph through the one renderer.
        auto x = run("eqscreen",
            "local face = orc.uf1.face {}\n"
            "face:show { screen = 'eq', eq = { on = true, bands = {\n"
            "  { type = 'bell', freq = 1000, gain = 6, q = 1 },\n"
            "  { type = 'highPass', freq = 80, order = 4 },\n"
            "  { type = 'lowShelf', freq = 200, gain = -3, q = 2, shape = 'rbj' } } },\n"
            "  pots = { { name = 'Gain', value = '+6.0', ring = 0.7, ringStyle = 'bi' } } }\n",
            "[\"uf1\"]");
        EXPECT(x->state() == RunState::Running);
        const auto s = x->uf1()->show();
        EXPECT(s->eqScreen && s->eqOn && s->eqBands.size() == 3 && s->eqBands[1].order == 4 && s->eqBands[2].rbj);
        EXPECT(s->pots[0].bipolar);
        ExtUf1Face face(x->uf1());
        Recorder rec;
        uf1spread::VpotRow row;
        Uf1ExtHooks h;
        h.emitVpotRow  = [&](const uf1spread::VpotRow& r, bool) { row = r; };
        h.faderTouched = [] { return false; };
        h.faderPos     = [] { return std::uint16_t(0); };
        face.paint(rec.out(), h, true);
        auto sent = [&](const std::vector<std::uint8_t>& want) {
            for (const auto& f : rec.frames) if (f == want) return true;
            return false;
        };
        const std::uint8_t to3[2] = { 0x03, 0x00 }, to1[2] = { 0x01, 0x00 };
        EXPECT(sent(::uf1::buildScreen(0x0100, to3)));
        // The same picture the renderer draws from the same bands.
        uf1eq::Model m;
        m.on = true;
        uf1eq::Band b1; b1.kind = uf1eq::Band::Kind::Bell; b1.freq = 1000; b1.gainDb = 6; b1.q = 1;
        uf1eq::Band b2; b2.kind = uf1eq::Band::Kind::HighPass; b2.freq = 80; b2.order = 4;
        uf1eq::Band b3; b3.kind = uf1eq::Band::Kind::LowShelf; b3.freq = 200; b3.gainDb = -3; b3.q = 2; b3.totalMix = true;
        m.bands = { b1, b2, b3 };
        std::array<std::uint8_t, 251> col{};
        std::uint8_t tail = 0;
        uf1eq::render(m, col, tail);
        EXPECT(sent(::uf1::buildScreen(0x0122, std::span<const std::uint8_t>(col.data(), col.size()))));
        EXPECT(row.styles[0] == 0x08 && !row.layout1);   // from the centre, Layout 3's row
        // Nothing new: no graph again.
        rec.frames.clear();
        face.paint(rec.out(), h, false);
        bool graph = false;
        for (const auto& f : rec.frames) if (f.size() > 300) graph = true;
        EXPECT(!graph);
        // Back to the overview: Layout 1 again.
        auto ov = std::make_shared<Uf1Show>(*s);
        ov->eqScreen = false;
        x->uf1()->setShow(ov);
        rec.frames.clear();
        face.paint(rec.out(), h, false);
        EXPECT(sent(::uf1::buildScreen(0x0100, to1)) && row.layout1);
    }
    {
        // F1 (plan 19): an overlay on the UF1. The cells it names, the gate that keeps
        // the painter under it off them, the hooks, its own painter, its input.
        auto x = run("uf1ov",
            "local o = orc.uf1.overlay {\n"
            "  onVpot = function(p, n) orc.log('ovpot ' .. p .. ' ' .. n) end,\n"
            "  onButton = function(name, d) orc.log('ovbutton ' .. name .. ' ' .. tostring(d)) end,\n"
            "  onSoftKey = function(k, d) orc.log('ovsoft ' .. k .. ' ' .. tostring(d)) end,\n"
            "}\n"
            "o:show { strip = { name = 'Pin', meterL = 1, meterR = 0 },\n"
            "         pots = { nil, { name = '1176', value = 'In 3', ring = 0.4, colour = 'FF0000' } },\n"
            "         softKeys = { [4] = { label = 'Pin', lamp = 'bright' } },\n"
            "         keys = { play = 'bright' }, page = '1/1', time = 'PIN' }\n",
            "[\"uf1\"]");
        EXPECT(x->state() == RunState::Running && x->uf1Overlay() && !x->uf1());
        const auto sh = x->uf1Overlay()->show();
        EXPECT(sh->own[static_cast<int>(Uf1Cell::Name)] && sh->own[static_cast<int>(Uf1Cell::Meter)]
               && !sh->own[static_cast<int>(Uf1Cell::Fader)] && !sh->own[static_cast<int>(Uf1Cell::FaderPot)]);
        EXPECT(!sh->potOwn[0] && sh->potOwn[1] && sh->softOwn[3] && !sh->softOwn[0]);
        EXPECT(sh->keyOwn[::uf1::btn::kPlay] && sh->headerOwn[3] && !sh->headerOwn[0] && sh->timeOwn);
        const Uf1OverMap m = buildUf1OverMap({ x->uf1Overlay() }, kUnderTotalMix);
        EXPECT(!m.empty() && m.cell[static_cast<int>(Uf1Cell::Name)] == 0 && m.pot[1] == 0 && m.pot[0] == -1);
        EXPECT(buildUf1OverMap({ x->uf1Overlay() }, kUnderFaces).empty());
        // The gate: the name's cell dropped, the readout through, the bars rewritten.
        Uf1Gate gate;
        const std::uint8_t nm[] = { 0x00, 'B', 'a', 's', 'e' };
        EXPECT(gate.filter(m, ::uf1::buildScreen(::uf1::scr::kTrackName, nm)).empty());
        EXPECT(!gate.filter(m, ::uf1::buildScreen(::uf1::scr::kOutputDb, nm)).empty());
        EXPECT(gate.filter(m, ::uf1::buildLedLevel(static_cast<std::uint8_t>(::uf1::btn::kPlay - 0x18), 0)).empty());
        EXPECT(!gate.filter(m, ::uf1::buildLedLevel(static_cast<std::uint8_t>(::uf1::btn::kStop - 0x18), 0)).empty());
        const std::array<std::uint8_t, 4> base{ 1, 2, 3, 4 };
        const auto bars = gate.filter(m, ::uf1::buildScreen(::uf1::scr::kColourBars4, base));
        std::array<std::uint8_t, 4> want = base;
        want[1] = uf8::quantize(0xFF0000);
        EXPECT(bars == ::uf1::buildScreen(::uf1::scr::kColourBars4, want) && gate.baseBars() == base);
        // The hooks.
        uf1spread::VpotRow row;
        uf1spread::vpotCellL1(row, 1, "Base", "base", 0.5, false);
        patchVpotRow(m, row);
        EXPECT(row.names[1] == "1176" && row.line[1] == "In 3");
        std::array<uf1spread::SkCell, 4> cells{};
        cells[0].label = "Snap";
        patchSoftKeys(m, cells);
        EXPECT(cells[3].label == "Pin" && cells[3].on && cells[0].label == "Snap");
        std::vector<std::vector<std::uint8_t>> meters, tail;
        const std::uint8_t z4[] = { 0, 0, 0, 0 };
        meters.push_back(::uf1::buildScreen(0x0009, z4));
        auto hdr = uf1spread::pageHeader(2, 3, false);
        tail.push_back(::uf1::buildScreen(::uf1::scr::kHeaderRow, hdr));
        patchCycle(m, meters, tail);
        const std::uint8_t lr[] = { 31, 0, 0, 0 };
        EXPECT(meters[0] == ::uf1::buildScreen(0x0009, lr));
        hdr = uf1spread::pageHeader(2, 3, false);
        for (std::size_t k = 0; k < 25; ++k) hdr[75 + k] = k < 3 ? static_cast<std::uint8_t>("1/1"[k]) : 0;
        EXPECT(tail[0] == ::uf1::buildScreen(::uf1::scr::kHeaderRow, hdr));
        // Its own painter: the name and the time go out past the gate.
        Uf1OverPainter painter;
        Recorder rec;
        painter.paint(m, gate, rec.out(), [] { return false; }, true);
        EXPECT(rec.hasText("Pin"));
        std::array<std::uint8_t, 11> tc{};
        ::uf1::encodeSeg7Text("PIN", tc.data());
        bool time = false;
        for (const auto& f : rec.frames) if (f == ::uf1::buildScreen(::uf1::scr::kTimecode, tc)) time = true;
        EXPECT(time);
        const std::size_t n = rec.frames.size();
        painter.paint(m, gate, rec.out(), [] { return false; }, false);
        EXPECT(rec.frames.size() == n);   // nothing new: nothing sent
        // Its input.
        m.owner(m.pot[1])->turn(Uf1Turn::Pot2, 2);
        m.owner(m.key[::uf1::btn::kPlay])->button(::uf1::btn::kPlay, true);
        m.owner(m.soft[3])->softKey(3, true);
        settle(*x);
        const std::string l = log(*x);
        EXPECT(contains(l, "ovpot 2 2") && contains(l, "ovbutton play true") && contains(l, "ovsoft 4 true"));
        if (g_fail) std::printf("%s", l.c_str());
    }
    {
        auto x = run("uf1ovscreen", "local o = orc.uf1.overlay {}\no:show { screen = 'eq' }\n", "[\"uf1\"]");
        EXPECT(x->state() == RunState::Failed && contains(x->reason(), "does not change the screen"));
    }
    {
        auto x = run("badunit", "local f = orc.uf1.face {}\nf:show { strip = { unit = 'Hz' } }\n", "[\"uf1\"]");
        EXPECT(x->state() == RunState::Failed && contains(x->reason(), "strip.unit"));
    }
    {
        auto x = run("nouf1", "orc.uf1.face {}\n", "[\"uf8\"]");
        EXPECT(x->state() == RunState::Failed && contains(x->reason(), "\"uf1\" is not among"));
    }
    {
        auto x = run("badkey", "local f = orc.uf1.face {}\nf:show { keys = { ['360'] = 'bright' } }\n", "[\"uf1\"]");
        EXPECT(x->state() == RunState::Failed && contains(x->reason(), "no key \"360\""));
    }
    // ── the UC1 ───────────────────────────────────────────────────────────────
    {
        auto x = run("uc1",
            "local face = orc.uc1.face {\n"
            "  onKnob = function(name, n) orc.log('knob ' .. name .. ' ' .. n) end,\n"
            "  onButton = function(name, d) orc.log('button ' .. name .. ' ' .. tostring(d)) end,\n"
            "  onLeave = function() orc.log('left') end,\n"
            "}\n"
            "face:show { title = 'Lamp 2', left = 'Lamp 1', right = 'Lamp 3', info = 'Living room', colour = 'FF8000',\n"
            "            number = 2, readout = 'Bri 80%', knobs = { hfGain = 0.5, level = 1 },\n"
            "            keys = { solo = 'bright', eqIn = 'dim' }, meters = { inL = 1, outR = 0.5 } }\n",
            "[\"uc1\"]");
        EXPECT(x->state() == RunState::Running && x->uc1() && x->faceSurfaces() == kSurfaceUc1);
        const auto s = x->uc1()->show();
        EXPECT(s->title == "Lamp 2" && s->number == 2 && s->rings[::uc1::knob::kCSHfGain] == 0.5);
        EXPECT(s->rings[::uc1::knob::kCSLowPass] < 0 && s->keys[::uc1::button::kSolo].lamp == 2);
        EXPECT(s->meterInL == 1.0 && s->meterOutR == 0.5);
        ExtUc1Face face(x->uc1());
        Recorder rec;
        face.paint([&](std::vector<std::uint8_t> f) { rec.frames.push_back(std::move(f)); }, true);
        EXPECT(rec.hasText("Lamp 2") && rec.hasText("Living room") && rec.hasText("Bri 80%"));
        const std::size_t first = rec.frames.size();
        face.paint([&](std::vector<std::uint8_t> f) { rec.frames.push_back(std::move(f)); }, false);
        EXPECT(rec.frames.size() == first);   // nothing new: nothing sent
        face.knob({ ::uc1::knob::kCSHfGain, 3 });
        face.knob({ ::uc1::knob::kChannelEncoder, 3 });   // three counts = one detent
        face.button({ ::uc1::button::kSolo, true });
        face.leave();
        face.leave();
        settle(*x);
        const std::string l = log(*x);
        EXPECT(contains(l, "knob hfGain 3") && contains(l, "knob channel 1") && contains(l, "button solo true"));
        std::size_t left = 0;
        for (std::size_t p = l.find("left"); p != std::string::npos; p = l.find("left", p + 1)) ++left;
        EXPECT(left == 1);
        if (g_fail) std::printf("%s", l.c_str());
    }
    {
        // F5 (plan section 19): gain reduction, dimmed rings, the needle's pose.
        auto x = run("uc1vocab",
            "local face = orc.uc1.face {}\n"
            "face:show { grBus = 4, grComp = 6, grGate = 0, busBypass = false,\n"
            "            knobs = { level = { value = 0.5, dim = true }, hfGain = 0.5 } }\n",
            "[\"uc1\"]");
        EXPECT(x->state() == RunState::Running);
        const auto s = x->uc1()->show();
        EXPECT(s->grBus == 4 && s->grComp == 6 && s->busBypass == 0);
        EXPECT(s->dim[0x16] && s->rings[0x16] == 0.5 && !s->dim[::uc1::knob::kCSHfGain]);
        // 6 dB = sub-step 12: LEDs 1 and 2 full, LED 3 at its first step.
        std::uint8_t t[5];
        ::uc1::grLadderTargets(::uc1::grSubStep(6.f), t);
        EXPECT(t[0] == 0xFF && t[1] == 0xFF && t[2] == 0x03 && t[3] == 0 && t[4] == 0);
        ExtUc1Face face(x->uc1());
        Recorder rec;
        auto send = [&](std::vector<std::uint8_t> f) { rec.frames.push_back(std::move(f)); };
        auto sent = [&](const std::vector<std::uint8_t>& want) {
            for (const auto& f : rec.frames) if (f == want) return true;
            return false;
        };
        face.paint(send, true);
        EXPECT(sent(::uc1::buildLedWrite(0x01, 0x5C, 0x01)) && sent(::uc1::buildLedWrite(0x02, 0x5E, 0x03)));
        EXPECT(!sent(::uc1::buildLedWrite(0x01, 0x61, 0x01)));   // the gate: dark
        EXPECT(face.busGr() == 4.f);
        EXPECT(!sent(::uc1::buildBcBypassPose(true)) && !sent(::uc1::buildBcBypassPose(false)));   // no pose at the first word
        auto bypassed = std::make_shared<Uc1Show>(*s);
        bypassed->busBypass = 1;
        x->uc1()->setShow(bypassed);
        rec.frames.clear();
        face.paint(send, false);
        EXPECT(sent(::uc1::buildBcBypassPose(true)));
        rec.frames.clear();
        face.release(send);
        EXPECT(sent(::uc1::buildLedWrite(0x01, 0x5C, 0x00)) && face.busGr() == 0.f);
    }
    {
        // F5: the UC1's params and list screens, and back to main.
        auto x = run("uc1screens",
            "local face = orc.uc1.face {}\n"
            "face:show { screen = 'params', header = 'Auto Makeup', left = 'Mix', title = 'Makeup', right = 'Ratio',\n"
            "            value = '+3.0', unit = 'dB', arc = 0.5, active = true }\n",
            "[\"uc1\"]");
        EXPECT(x->state() == RunState::Running);
        ExtUc1Face face(x->uc1());
        Recorder rec;
        auto send = [&](std::vector<std::uint8_t> f) { rec.frames.push_back(std::move(f)); };
        auto sent = [&](const std::vector<std::uint8_t>& want) {
            for (const auto& f : rec.frames) if (f == want) return true;
            return false;
        };
        face.paint(send, true);
        EXPECT(sent(::uc1::buildCentralMode(::uc1::CentralMode::ExtFuncs)) && !sent(::uc1::buildCentralMode(::uc1::CentralMode::Main)));
        EXPECT(sent(::uc1::buildLcdHeader("Auto Makeup")) && sent(::uc1::buildLcdValue("+3.0")) && sent(::uc1::buildLcdUnit("dB")));
        EXPECT(sent(::uc1::buildLcdRoundIndicator(0.5)) && sent(::uc1::buildMenuCommit(true)));
        EXPECT(sent(::uc1::buildTrackNameTripleLarge("Mix", "Makeup", "Ratio")));
        rec.frames.clear();
        face.paint(send, false);
        EXPECT(rec.frames.empty() || !sent(::uc1::buildCentralMode(::uc1::CentralMode::ExtFuncs)));   // nothing new
        auto list = std::make_shared<Uc1Show>(*x->uc1()->show());
        list->screen = 2;
        list->header = "PRESETS";
        list->subheader = "VOCALS";
        list->rows = { "Air", "Bright", "Warm", "Dark", "" };
        x->uc1()->setShow(list);
        rec.frames.clear();
        face.paint(send, false);
        EXPECT(sent(::uc1::buildCentralMode(::uc1::CentralMode::PresetsSub)));
        EXPECT(sent(::uc1::buildPresetListScroll("Air", "Bright", "Warm", "Dark", "")) && sent(::uc1::buildLcdSubHeader("VOCALS")));
        auto main = std::make_shared<Uc1Show>(*list);
        main->screen = 0;
        x->uc1()->setShow(main);
        rec.frames.clear();
        face.paint(send, false);
        EXPECT(sent(::uc1::buildCentralMode(::uc1::CentralMode::Main)));
    }
    {
        auto x = run("uc1badscreen", "local f = orc.uc1.face {}\nf:show { screen = 'routing' }\n", "[\"uc1\"]");
        EXPECT(x->state() == RunState::Failed && contains(x->reason(), "screen is"));
    }
    {
        // F1 (plan 19): an overlay on the UC1. Its pots, keys, meters and GR; the gate
        // keeps the painter under it off those LEDs; its own painter; its input.
        auto x = run("uc1ov",
            "local o = orc.uc1.overlay {\n"
            "  onKnob = function(name, n) orc.log('ovknob ' .. name .. ' ' .. n) end,\n"
            "  onButton = function(name, d) orc.log('ovbutton ' .. name .. ' ' .. tostring(d)) end,\n"
            "}\n"
            "o:show { knobs = { level = 0.5 }, keys = { solo = 'bright' }, grComp = 6, grBus = 3 }\n",
            "[\"uc1\"]");
        EXPECT(x->state() == RunState::Running && x->uc1Overlay() && !x->uc1());
        const auto sh = x->uc1Overlay()->show();
        EXPECT(sh->knobOwn[::uc1::knob::kCSFaderLevel] && !sh->knobOwn[::uc1::knob::kCSHfGain]);
        EXPECT(sh->keyOwn[::uc1::button::kSolo] && !sh->keyOwn[::uc1::button::kCut] && sh->grComp && sh->grBus && !sh->meters);
        const Uc1OverMap m = buildUc1OverMap({ x->uc1Overlay() }, kUnderTotalMix);
        EXPECT(m.knob[::uc1::knob::kCSFaderLevel] == 0 && m.key[::uc1::button::kSolo] == 0 && m.grComp == 0 && m.meters == -1);
        EXPECT(buildUc1OverMap({ x->uc1Overlay() }, 0).empty());   // PRESETS open: none
        // The gate: the level's ring and SOLO's lamp are the overlay's, HF gain's ring and CUT's lamp not.
        std::vector<std::uint16_t> c1, c2;
        for (const auto& f : ::uc1::ringFrames(::uc1::knob::kCSFaderLevel, 0.3, false, c1)) EXPECT(uc1Gated(m, f));
        for (const auto& f : ::uc1::ringFrames(::uc1::knob::kCSHfGain, 0.3, false, c2)) EXPECT(!uc1Gated(m, f));
        for (const auto& f : ::uc1::buttonLedFrames(::uc1::button::kSolo, true, false)) EXPECT(uc1Gated(m, f));
        for (const auto& f : ::uc1::buttonLedFrames(::uc1::button::kCut, true, false)) EXPECT(!uc1Gated(m, f));
        EXPECT(uc1OverBusGr(m) == 3.f);
        // Its painter: the ring and the ladder.
        Uc1OverPainter painter;
        Recorder rec;
        auto send = [&](std::vector<std::uint8_t> f) { rec.frames.push_back(std::move(f)); };
        painter.paint(m, send, true);
        std::vector<std::uint16_t> c3;
        const auto ring = ::uc1::ringFrames(::uc1::knob::kCSFaderLevel, 0.5, false, c3);
        bool sawRing = false;
        for (const auto& f : rec.frames) if (f == ring[0]) sawRing = true;
        bool sawLadder = false;
        for (const auto& f : rec.frames) if (f == ::uc1::buildLedWrite(0x01, 0x5C, 0x01)) sawLadder = true;
        EXPECT(sawRing && sawLadder);
        const std::size_t n = rec.frames.size();
        painter.paint(m, send, false);
        EXPECT(rec.frames.size() == n);   // nothing new: nothing sent
        // Letting go: the ladder dark.
        rec.frames.clear();
        painter.letGo(Uc1OverMap{}, send);
        bool dark = false;
        for (const auto& f : rec.frames) if (f == ::uc1::buildLedWrite(0x01, 0x5C, 0x00)) dark = true;
        EXPECT(dark);
        // Its input.
        m.owner(m.knob[::uc1::knob::kCSFaderLevel])->knob(::uc1::knob::kCSFaderLevel, 2);
        m.owner(m.key[::uc1::button::kSolo])->button(::uc1::button::kSolo, true);
        settle(*x);
        const std::string l = log(*x);
        EXPECT(contains(l, "ovknob level 2") && contains(l, "ovbutton solo true"));
        if (g_fail) std::printf("%s", l.c_str());
    }
    {
        auto x = run("uc1ovdisplay", "local o = orc.uc1.overlay {}\no:show { title = 'No' }\n", "[\"uc1\"]");
        EXPECT(x->state() == RunState::Failed && contains(x->reason(), "stays with what is under"));
    }
    {
        auto x = run("uc1badknob", "local f = orc.uc1.face {}\nf:show { knobs = { presets = 1 } }\n", "[\"uc1\"]");
        EXPECT(x->state() == RunState::Failed && contains(x->reason(), "no knob \"presets\""));
    }
    EXPECT(uc1ButtonId("presets") == -1 && !uc1ButtonName(::uc1::button::k360) && uc1KnobId("level") == 0x16);

    EXPECT(uf1KeyId("mode") == ::uf1::btn::kMode && uf1KeyId("play") == ::uf1::btn::kPlay);
    EXPECT(!uf1KeyName(::uf1::btn::k360) && !uf1KeyName(::uf1::btn::kDisplaySoft1));

    if (g_fail) { std::printf("ext_surfaces: %d failed\n", g_fail); return 1; }
    std::printf("ext_surfaces: all passed\n");
    return 0;
}
