// ORC extensions, stage 2b (plan .local-docs/orc-extensions-plan.md, section 13):
// an extension's UF1 face. The script's show into frames through ExtUf1Face, the
// UF1's input back to the script. Frames go to a recorder; no device.

#include "ExtFace.h"
#include "ExtRuntime.h"
#include "ExtUf1Face.h"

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
        auto x = run("nouf1", "orc.uf1.face {}\n", "[\"uf8\"]");
        EXPECT(x->state() == RunState::Failed && contains(x->reason(), "\"uf1\" is not among"));
    }
    {
        auto x = run("badkey", "local f = orc.uf1.face {}\nf:show { keys = { ['360'] = 'bright' } }\n", "[\"uf1\"]");
        EXPECT(x->state() == RunState::Failed && contains(x->reason(), "no key \"360\""));
    }
    EXPECT(uf1KeyId("mode") == ::uf1::btn::kMode && uf1KeyId("play") == ::uf1::btn::kPlay);
    EXPECT(!uf1KeyName(::uf1::btn::k360) && !uf1KeyName(::uf1::btn::kDisplaySoft1));

    if (g_fail) { std::printf("ext_uf1: %d failed\n", g_fail); return 1; }
    std::printf("ext_uf1: all passed\n");
    return 0;
}
