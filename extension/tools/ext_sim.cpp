// ext_sim: an ORC extension without ORC and without a surface (plan
// .local-docs/orc-extensions-plan.md, block K, stage 2).
//
//   ext_sim <extension folder> [commands file]
//
// Loads the extension with ORC's limits, puts its UF8 face on a UF8 in software
// (Uf8Sim, painted as Uf8Surface paints) and reads commands, from the file or from
// the terminal. Prints the strips after each command that touches the surface.
// Exit code 1 when an `expect` failed or the extension stopped with an error, so a
// commands file is a test (CI runs the example's, tests/ext_example.sim).
//
// Commands, one per line, strips / pots / keys counted from 1:
//   fader <strip> <0..1>        a hand on the fader, moving it there, letting go
//   touch <strip> on|off        move <strip> <0..1>
//   vpot <pot> <steps>          soft <key> [down|up]        key <strip> solo|cut|sel|push [down|up]
//   channel <steps>             the CHANNEL encoder
//   button <name> [down|up]     any other key by name (flip, pan, bankLeft, quick1 ...)
//   action <id>                 the extension's action, as a key would run it
//   set <field> <text>          the settings page writes a field ("" clears)
//   press <field>               accept <field>              (a button on the settings page)
//   show                        log                         wait <ms>
//   expect name|value|readout|softlabel <strip> <text>
//   expect solo|cut|sel|softkey <strip> on|dim|off   (a strip key that is off glows dim)
//   expect fader <strip> <percent>     the motor's target, within 1 %
//   expect lamp <key name> on|dim|off   a key's lamp (flip, sendPlugin1, quick1 ...)
//   expect action <id> on|off           expect status <field> <text>
//   expect setting <field> <text>       expect log <text>
//   expect running|failed
//   # a comment
//
// The UF1, when the extension has a face there: the same words after "uf1", and
// what the script showed, as text (no UF1 in software exists, so this is the
// script's description, not the glass):
//   uf1 fader <0..1>   uf1 vpot <pot> <steps>   uf1 faderpot|jog|channel <steps>
//   uf1 soft <key>     uf1 button <name>        uf1 show
//   expect uf1 name|value|readout|number|info|softkey|title|subtitle|time <text>
//   expect uf1 potname|potvalue|softlabel <n> <text>
//   expect uf1 fader <percent>    expect uf1 solo|cut|sel on|off
//   expect uf1 softlamp <n> on|dim|off     expect uf1 lamp <key name> on|dim|off
//   expect uf1 screen overview|eq|meter    expect uf1 meterview overview|analogue|rta|loudness
//   expect uf1 readout1..6 <text>          (the meter screen's header fields)
// An extension with an overlay there instead of a face takes the same commands; a
// control its overlay does not own is reported and goes nowhere (in ORC it would go
// to what is under the overlay).
// The UC1 likewise:
//   uc1 knob <name> <steps>   uc1 button <name>   uc1 show
//   expect uc1 title|left|right|info|readout|busreadout <text>   expect uc1 number <n>
//   expect uc1 ring <knob> <percent>    expect uc1 lamp <key name> on|dim|off
//
// The DAW in software (plan 19, F6): ORC's bridge, a client in commands, and a small
// face for it on the UF8. An extension with an overlay and no face sits on it; one
// with the daw permission reads and works it through orc.daw.
//   daw hello [name]      daw ch <strip> <name> [fader 0..1] [pan 0..1]
//   daw line <json>       a line of the bridge's protocol, as the client sends it
//   daw ext <json>        {"ev":"ext"} for this extension, <json> as data
//   daw under totalmix|daw|faces   what the overlay is taken to sit on (default daw)
//   expect daw sent <text>          a line the bridge sent the client, containing text
//   expect daw fader|pan <strip> <percent>   expect daw solo|mute|sel <strip> on|off
//
// The data folder (store, settings, log) is a fresh one in the system's temp
// folder each run, so a run never sees the last one's store.
//
//   ext_sim --test <extension folder> <test file>
//
// ⇨ A LUAU TEST OF AN EXTENSION'S PURE MODULES (stage 4: OBS, DynaMount, Hue). The
// test file runs as the main chunk of a copy of the extension (its files, no
// permissions), so require() finds the modules. It fails with error() / assert();
// exit code 1 then, with the message. CI runs tests/ext/*.luau this way.

#include "ExtFace.h"
#include "ExtJson.h"
#include "ExtManifest.h"
#include "ExtRuntime.h"
#include "ExtUf8Face.h"
#include "DawBridge.h"
#include "DawPeer.h"
#include "Palette.h"
#include "Protocol.h"
#include "Uf8Fader.h"
#include "Uf8SimPaint.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#ifndef ORC_VERSION
#define ORC_VERSION "?"
#endif

namespace fs = std::filesystem;
using namespace orc;

namespace {

int g_fail = 0;

// Every job posted before has run, and the round after it (the toggles' lamps).
bool settle(ext::Extension& x)
{
    auto stage = std::make_shared<std::atomic<int>>(0);
    x.post([&x, stage](lua_State*) {
        x.post([stage](lua_State*) { stage->store(2); return -1; });
        stage->store(1);
        return -1;
    });
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (stage->load() != 2 && x.state() == ext::RunState::Running) {
        if (std::chrono::steady_clock::now() > end) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return true;
}

const char* lampWord(uf8sim::Lamp l)
{
    return l == uf8sim::Lamp::On ? "on" : l == uf8sim::Lamp::Dim ? "dim" : "off";
}

std::string rest(std::istringstream& in)
{
    std::string r;
    std::getline(in, r);
    const auto a = r.find_first_not_of(' ');
    if (a == std::string::npos) return "";
    r = r.substr(a);
    if (r.size() >= 2 && r.front() == '"' && r.back() == '"') r = r.substr(1, r.size() - 2);
    return r;
}

void fail(int line, const std::string& what)
{
    std::printf("FAIL line %d: %s\n", line, what.c_str());
    ++g_fail;
}

} // namespace

// --test: a copy of the extension whose main is the test file.
// ⇨ A DAW IN SOFTWARE (plan 19, F6): ORC's own bridge model (DawBridge.cpp, plain
// data) and a small face on the UF8 for it, the strips' names, faders, pan and
// keys. Under an overlay, it is what the overlay sits on; for orc.daw it is the
// DAW. Not ORC's DAW face with its profiles: the bridge is the same, the glass
// simpler.
class SimDawFace final : public Uf8Face {
  public:
    void frame(Uf8FaceFrame& out) override
    {
        const daw::Slot s = daw::bridge().activeSnapshot();
        for (int i = 0; i < 8; ++i) {
            uf8strips::View& v = out.views[static_cast<size_t>(i)];
            const daw::Channel& c = s.ch[static_cast<size_t>(i)];
            if (!s.connected || !c.present) { v.ringMode = 0x03; continue; }
            v.upper     = c.name.substr(0, 8);
            v.valueLine = c.panText;
            v.faderText = c.faderText.substr(0, 6);
            v.drive     = true;
            v.faderPb   = static_cast<std::uint16_t>(std::clamp(c.fader, 0.0, 1.0) * uf8fader::kPbMax + 0.5);
            v.ring      = uf8::vpotPosUnipolar(c.pan);
            v.ringMode  = 0x01;
            v.sel = c.sel; v.solo = c.solo; v.cut = c.mute;
            out.colour[static_cast<size_t>(i)] = c.hasRgb && c.rgb ? uf8::quantize(c.rgb) : 0;
            auto vu = [](double db) { return static_cast<std::uint8_t>(std::clamp((db + 60.0) / 60.0, 0.0, 1.0) * 31.0 + 0.5); };
            out.vu[static_cast<size_t>(i * 2)]     = vu(c.meterL);
            out.vu[static_cast<size_t>(i * 2 + 1)] = vu(c.meterR);
        }
    }
    void faderMoved(int s, double lin) override { daw::bridge().setFader(s, lin); }
    void faderTouched(int s) override           { daw::bridge().touch(s, true); }
    void faderReleased(int s) override          { daw::bridge().touch(s, false); }
    void vpot(int pot, int delta) override
    {
        const daw::Slot sl = daw::bridge().activeSnapshot();
        daw::bridge().setPan(pot, std::clamp(sl.ch[static_cast<size_t>(pot)].pan + delta * 0.01, 0.0, 1.0));
    }
    void softKey(int, bool) override {}
    void button(std::uint8_t id) override { (void)key(id, true); }
    bool key(std::uint8_t id, bool pressed) override
    {
        if (id >= uf8key::kStripKeys && id < uf8key::kStripKeys + 24) {
            if (pressed) {
                const int s = (id - uf8key::kStripKeys) / 3, k = (id - uf8key::kStripKeys) % 3;
                daw::bridge().key(s, k == 0 ? daw::Field::Solo : k == 1 ? daw::Field::Mute : daw::Field::Sel);
            }
            return true;
        }
        return true;
    }
    bool channelTurn(int delta) override { daw::bridge().moveWindow(delta); return true; }
};

// The extension's messages from the DAW in software (orc.daw.on("message")).
struct SimExtRouter final : daw::ExtRouter {
    ext::Extension* x = nullptr;
    bool message(const std::string& id, int slot, const std::string& json) override
    {
        return x && id == x->manifest().id && x->dawMessage(slot, json);
    }
};

int runTest(const std::string& folder, const std::string& testFile)
{
    std::error_code ec;
    std::ifstream tf(testFile, std::ios::binary);
    if (!tf) { std::fprintf(stderr, "cannot read %s\n", testFile.c_str()); return 2; }
    std::ostringstream test;
    test << tf.rdbuf();
    const fs::path dir = fs::temp_directory_path(ec) / ("ext_sim-test-" + fs::path(folder).filename().string());
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    for (fs::recursive_directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        const fs::path rel = it->path().lexically_relative(folder);
        if (rel.begin() != rel.end() && rel.begin()->string() == "data") { it.disable_recursion_pending(); continue; }
        if (!it->is_regular_file(ec)) continue;
        fs::create_directories((dir / rel).parent_path(), ec);
        fs::copy_file(it->path(), dir / rel, fs::copy_options::overwrite_existing, ec);
    }
    {
        std::ofstream t(dir / "__test.luau", std::ios::binary | std::ios::trunc);
        t << test.str();
    }
    std::string text;
    {
        std::ifstream f(dir / "extension.json", std::ios::binary);
        std::ostringstream ss;
        ss << f.rdbuf();
        text = ss.str();
    }
    ext::Manifest m;
    std::string err;
    if (!ext::parseManifest(text, ORC_VERSION, m, err)) {
        std::fprintf(stderr, "extension.json: %s\n", err.c_str());
        return 2;
    }
    m.main = "__test.luau";
    m.permissions = ext::Permissions{};   // pure modules: no network, no files
    ext::Limits lim;
    lim.loadMs = 10000;   // a whole test in the main chunk, on a slow CI runner
    lim.callMs = 3000;
    ext::Extension x(m, dir.string(), (dir / "data").string(), ORC_VERSION, lim,
                     [](const std::string&, const std::string& line) { std::printf("  log: %s\n", line.c_str()); });
    x.start();
    const bool loaded = x.waitLoaded(20000);
    const bool ok = loaded && x.state() == ext::RunState::Running;
    if (!ok) std::printf("FAIL %s: %s\n", testFile.c_str(), loaded ? x.reason().c_str() : "did not finish");
    else     std::printf("%s: passed\n", testFile.c_str());
    x.stop();
    fs::remove_all(dir, ec);
    return ok ? 0 : 1;
}

int main(int argc, char** argv)
{
    if (argc == 4 && std::string(argv[1]) == "--test") return runTest(argv[2], argv[3]);
    if (argc < 2) {
        std::fprintf(stderr, "usage: ext_sim <extension folder> [commands file]\n");
        return 2;
    }
    const std::string folder = argv[1];
    std::string text;
    {
        std::ifstream f(folder + "/extension.json", std::ios::binary);
        if (!f) { std::fprintf(stderr, "no extension.json in %s\n", folder.c_str()); return 2; }
        std::ostringstream ss;
        ss << f.rdbuf();
        text = ss.str();
    }
    ext::Manifest m;
    std::string err;
    if (!ext::parseManifest(text, ORC_VERSION, m, err)) {
        std::fprintf(stderr, "extension.json: %s\n", err.c_str());
        return 2;
    }
    std::error_code ec;
    const fs::path data = fs::temp_directory_path(ec) / ("ext_sim-" + m.id);
    fs::remove_all(data, ec);

    ext::Extension x(m, folder, data.string(), ORC_VERSION, ext::Limits{},
                     [](const std::string&, const std::string& line) { std::printf("  log: %s\n", line.c_str()); });
    // ⇨ orc.daw, orc.run (plan 19, F2-F4): the DAW in software, and ORC's actions
    // named but not run (ext_sim has none of them).
    SimExtRouter extRouter;
    extRouter.x = &x;
    daw::bridge().reset();
    daw::setExtRouter(&extRouter);
    ext::setDawAccess({
        [] { return daw::slotsJson(daw::bridge()); },
        [](int slot) { return daw::slotJson(daw::bridge(), slot); },
        [](const std::string& op, double a, double b, const std::string& s) { return daw::act(daw::bridge(), op, a, b, s); },
        [](int slot, const std::string& id, const std::string& json) { return daw::bridge().sendExt(slot, id, json); },
    });
    ext::setActionRunner([](const std::string& name, bool firing, bool pressed) {
        std::printf("  orc.run %s %s\n", name.c_str(), firing && pressed ? "down" : !firing && !pressed ? "up" : "edge");
        return true;
    });
    // ⇨ The author's own machine: ext_sim allows what the manifest asks for, and
    // says so (in ORC the user does, on the extension's page).
    if (x.needsConsent()) {
        std::printf("ext_sim allows its permissions (ORC asks the user):\n");
        x.allow();
    }
    x.start();
    if (!x.waitLoaded(10000)) { std::fprintf(stderr, "did not finish loading\n"); return 1; }
    for (const std::string& w : x.permissionWords()) std::printf("  - %s\n", w.c_str());
    settle(x);

    std::unique_ptr<Uf8Face> face;
    if (auto link = x.uf8()) face = makeExtensionFace(link);
    // An overlay without a face of its own sits on the DAW in software.
    else if (x.uf8Overlay()) face = std::make_unique<SimDawFace>();
    // ⇨ WHO OWNS WHICH CELL (plan 19, F1), as Uf8Surface builds it each pass.
    int underBit = ext::kUnderDaw;
    Uf8OverMap ovMap;
    auto remap = [&] {
        ovMap = x.uf8Overlay() && !x.uf8() ? buildOverMap({ x.uf8Overlay() }, underBit) : Uf8OverMap{};
    };
    Uf8SimPaint glass;
    auto paint = [&] { remap(); if (face) glass.paint(*face, &ovMap); };
    std::uint64_t dawGen = daw::bridge().generation();
    int simSlot = -1;   // the DAW in software's connection

    // ⇨ THE UF1 AND THE UC1: a face, or an overlay (plan 19, F1/F6). There is no UF1
    // or UC1 in software, so the commands go to the script and `expect` reads what it
    // showed. An overlay gets only what it owns; the rest would be what is under it.
    auto uf1Link = [&]() -> ext::Uf1Link* {
        if (auto f = x.uf1()) return f.get();
        if (auto o = x.uf1Overlay()) return &o->input();
        return nullptr;
    };
    auto uf1Show = [&]() -> std::shared_ptr<const ext::Uf1Show> {
        if (auto f = x.uf1()) return f->show();
        if (auto o = x.uf1Overlay()) { auto sh = o->show(); return std::shared_ptr<const ext::Uf1Show>(sh, &sh->s); }
        return nullptr;
    };
    // Is this UF1 control the overlay's? Always for a face.
    auto uf1Mine = [&](const std::string& sub, int nn, int keyId) {
        auto o = x.uf1() ? nullptr : x.uf1Overlay();
        if (!o) return true;
        const auto sh = o->show();
        using C = ext::Uf1Cell;
        auto cell = [&](C c) { return sh->own[static_cast<size_t>(c)]; };
        if (sub == "fader")    return cell(C::Fader);
        if (sub == "vpot")     return nn >= 1 && nn <= 4 && sh->potOwn[static_cast<size_t>(nn - 1)];
        if (sub == "faderpot") return cell(C::FaderPot);
        if (sub == "jog")      return sh->jog;
        if (sub == "channel")  return sh->channel;
        if (sub == "soft")     return nn >= 1 && nn <= 4 && sh->softOwn[static_cast<size_t>(nn - 1)];
        if (keyId == ::uf1::btn::kSolo) return cell(C::Solo);
        if (keyId == ::uf1::btn::kCut)  return cell(C::Cut);
        if (keyId == ::uf1::btn::kSel)  return cell(C::Sel);
        if (keyId == ::uf1::btn::kChannelSoftKey) return cell(C::ChannelSoftKey);
        if (keyId == ::uf1::btn::kVpotAboveFaderPush) return cell(C::FaderPot);
        if (keyId >= ::uf1::btn::kVpot1Push && keyId <= ::uf1::btn::kVpot4Push) return sh->potOwn[static_cast<size_t>(keyId - ::uf1::btn::kVpot1Push)];
        return keyId >= 0 && keyId < 64 && sh->keyOwn[static_cast<size_t>(keyId)];
    };
    auto uc1Link = [&]() -> ext::Uc1Link* {
        if (auto f = x.uc1()) return f.get();
        if (auto o = x.uc1Overlay()) return &o->input();
        return nullptr;
    };
    auto uc1Show = [&]() -> std::shared_ptr<const ext::Uc1Show> {
        if (auto f = x.uc1()) return f->show();
        if (auto o = x.uc1Overlay()) { auto sh = o->show(); return std::shared_ptr<const ext::Uc1Show>(sh, &sh->s); }
        return nullptr;
    };
    auto uc1Mine = [&](bool knob, int id) {
        auto o = x.uc1() ? nullptr : x.uc1Overlay();
        if (!o) return true;
        const auto sh = o->show();
        return id >= 0 && id < 32 && (knob ? sh->knobOwn[static_cast<size_t>(id)] : sh->keyOwn[static_cast<size_t>(id)]);
    };
    auto notMine = [](const std::string& what) { std::printf("  (%s is not the overlay's: it stays with what is under it)\n", what.c_str()); };
    auto render = [&] {
        if (!face) { std::printf("(no UF8 face)\n"); return; }
        std::printf("%s", glass.sim.render().c_str());
        // The value line and the soft keys' labels, which render() leaves out.
        auto row = [&](const char* name, const std::array<std::string, 8>& cells) {
            std::string r = name;
            for (int s = 0; s < 8; ++s) {
                char b[16];
                snprintf(b, sizeof b, "%-9.8s", cells[static_cast<size_t>(s)].c_str());
                r += b;
            }
            std::printf("%s\n", r.c_str());
        };
        row("line  |", glass.sim.valueLine);
        row("soft  |", glass.sim.slotLabel);
    };
    paint();
    std::printf("%s %s: %s\n", m.id.c_str(), m.version.c_str(),
                x.state() == ext::RunState::Running ? "running" : x.reason().c_str());
    for (const auto& a : x.actions())
        std::printf("  action %s: %s%s\n", a->id.c_str(), a->name.c_str(), a->toggle ? " (toggle)" : "");
    render();

    std::ifstream file;
    if (argc >= 3) {
        file.open(argv[2]);
        if (!file) { std::fprintf(stderr, "cannot read %s\n", argv[2]); return 2; }
    }
    std::istream& in = argc >= 3 ? static_cast<std::istream&>(file) : std::cin;
    std::string line;
    int lineNo = 0;
    while (std::getline(in, line)) {
        ++lineNo;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::istringstream ss(line);
        std::string cmd;
        ss >> cmd;
        if (cmd.empty() || cmd[0] == '#') continue;
        if (argc >= 3) std::printf("> %s\n", line.c_str());
        bool redraw = true;
        int n = 0;
        double v = 0;
        std::string w;

        if (cmd == "uf1") {
            ext::Uf1Link* u = uf1Link();
            std::string sub;
            ss >> sub;
            if (!u) { fail(lineNo, "the extension has no UF1 face or overlay"); continue; }
            if (sub == "fader") {
                ss >> v;
                if (!uf1Mine(sub, 0, -1)) notMine("the fader");
                else { u->touch(true); u->fader(v); u->touch(false); }
            } else if (sub == "vpot") {
                ss >> n >> v;
                if (!uf1Mine(sub, n, -1)) notMine("pot " + std::to_string(n));
                else if (n >= 1 && n <= 4) u->turn(static_cast<ext::Uf1Turn>(n - 1), static_cast<int>(v));
            } else if (sub == "faderpot" || sub == "jog" || sub == "channel") {
                ss >> n;
                if (!uf1Mine(sub, 0, -1)) notMine(sub);
                else u->turn(sub == "faderpot" ? ext::Uf1Turn::FaderPot : sub == "jog" ? ext::Uf1Turn::Jog
                                                                         : ext::Uf1Turn::Channel, n);
            } else if (sub == "soft") {
                ss >> n;
                if (!uf1Mine(sub, n, -1)) notMine("soft key " + std::to_string(n));
                else { u->softKey(n - 1, true); u->softKey(n - 1, false); }
            } else if (sub == "button") {
                ss >> w;
                const int id = ext::uf1KeyId(w);
                if (id < 0) fail(lineNo, "no UF1 key " + w);
                else if (!uf1Mine(sub, 0, id)) notMine(w);
                else { u->button(static_cast<std::uint8_t>(id), true); u->button(static_cast<std::uint8_t>(id), false); }
            } else if (sub != "show") {
                fail(lineNo, "uf1 what? " + sub);
            }
            settle(x);
            const auto s = uf1Show();
            std::printf("UF1   | %s  %s  %s  %s | %s %s | time %s\n", s->name.c_str(), s->value.c_str(), s->readout.c_str(),
                        s->fader < 0 ? "-" : (std::to_string(static_cast<int>(s->fader * 100 + 0.5)) + "%").c_str(),
                        s->title.c_str(), s->subtitle.c_str(), s->time.c_str());
            if (s->meterScreen) {
                // The meter layout, as numbers (plan 19, F5 (12)).
                const auto& m = s->meter;
                static const char* kViews[4] = { "overview", "analogue", "rta", "loudness" };
                std::printf("  meter %s |", kViews[static_cast<int>(m.view)]);
                for (const auto& r : m.readouts) std::printf(" %s", r.empty() ? "-" : r.c_str());
                switch (m.view) {
                    case ext::Uf1MeterShow::View::Overview:
                        std::printf(" | rms %.1f/%.1f peak %.1f/%.1f hold %.1f/%.1f | %zu dots\n",
                                    m.rmsL, m.rmsR, m.peakL, m.peakR, m.holdL, m.holdR, m.gonio.size());
                        break;
                    case ext::Uf1MeterShow::View::Analogue:
                        std::printf(" | %s %.1f/%.1f max %.1f/%.1f\n", m.ppm ? "ppm" : "vu",
                                    m.needleL, m.needleR, m.maxL, m.maxR);
                        break;
                    case ext::Uf1MeterShow::View::Rta:
                        std::printf(" | %.0f..%.0f dB, band %.0f Hz\n", m.bottom, m.top, m.bandHz);
                        break;
                    case ext::Uf1MeterShow::View::Loudness:
                        std::printf(" | %s %s | %zu columns, target %.1f\n", m.loud[0].value.c_str(),
                                    m.loud[0].unit.c_str(), m.history.size(), m.target);
                        break;
                }
            }
            for (int i = 0; i < 4; ++i)
                std::printf("  pot %d %-8s %-14s  soft %d %-12s %s\n", i + 1, s->pots[static_cast<size_t>(i)].name.c_str(),
                            s->pots[static_cast<size_t>(i)].value.c_str(), i + 1, s->soft[static_cast<size_t>(i)].label.c_str(),
                            s->soft[static_cast<size_t>(i)].lamp == 2 ? "on" : s->soft[static_cast<size_t>(i)].lamp ? "dim" : "off");
            continue;
        }
        if (cmd == "uc1") {
            ext::Uc1Link* u = uc1Link();
            std::string sub;
            ss >> sub;
            if (!u) { fail(lineNo, "the extension has no UC1 face or overlay"); continue; }
            if (sub == "knob") {
                ss >> w >> n;
                const int id = ext::uc1KnobId(w);
                if (id < 0) fail(lineNo, "no UC1 knob " + w);
                else if (!uc1Mine(true, id)) notMine(w);
                else u->knob(static_cast<std::uint8_t>(id), n);
            } else if (sub == "button") {
                ss >> w;
                const int id = ext::uc1ButtonId(w);
                if (id < 0) fail(lineNo, "no UC1 key " + w);
                else if (!uc1Mine(false, id)) notMine(w);
                else { u->button(static_cast<std::uint8_t>(id), true); u->button(static_cast<std::uint8_t>(id), false); }
            } else if (sub != "show") {
                fail(lineNo, "uc1 what? " + sub);
            }
            settle(x);
            const auto s = uc1Show();
            std::printf("UC1   | %s < %s > %s | %s | %d | %s | %s\n", s->left.c_str(), s->title.c_str(), s->right.c_str(),
                        s->info.c_str(), s->number, s->readout.c_str(), s->busReadout.c_str());
            continue;
        }
        remap();   // an overlay's cell first, as Uf8Surface routes it
        using SC = ext::StripCell;
        if (cmd == "fader" && face) {
            ss >> n >> v;
            glass.touched[static_cast<size_t>(n - 1) & 7] = true;
            if (auto* o = ovMap.stripOwner(n - 1, SC::Fader)) {
                o->touch(n - 1, true); o->fader(n - 1, v); o->touch(n - 1, false);
            } else {
                face->faderTouched(n - 1);
                face->faderMoved(n - 1, v);
                face->faderReleased(n - 1);
            }
            glass.touched[static_cast<size_t>(n - 1) & 7] = false;
        } else if (cmd == "touch" && face) {
            ss >> n >> w;
            glass.touched[static_cast<size_t>(n - 1) & 7] = w == "on";
            if (auto* o = ovMap.stripOwner(n - 1, SC::Fader)) o->touch(n - 1, w == "on");
            else if (w == "on") face->faderTouched(n - 1); else face->faderReleased(n - 1);
        } else if (cmd == "move" && face) {
            ss >> n >> v;
            if (auto* o = ovMap.stripOwner(n - 1, SC::Fader)) o->fader(n - 1, v);
            else face->faderMoved(n - 1, v);
        } else if (cmd == "vpot" && face) {
            ss >> n >> v;
            if (auto* o = ovMap.stripOwner(n - 1, SC::Pot)) o->vpot(n - 1, static_cast<int>(v));
            else face->vpot(n - 1, static_cast<int>(v));
        } else if (cmd == "soft" && face) {
            ss >> n >> w;
            auto* o = n >= 1 && n <= 8 ? ovMap.owner(ovMap.soft[static_cast<size_t>(n - 1)]) : nullptr;
            if (w != "up")   { if (o) o->softKey(n - 1, true);  else face->softKey(n - 1, true); }
            if (w != "down") { if (o) o->softKey(n - 1, false); else face->softKey(n - 1, false); }
        } else if (cmd == "key" && face) {
            std::string edge;
            ss >> n >> w >> edge;
            const int k = w == "solo" ? 0 : w == "cut" ? 1 : w == "sel" ? 2 : -1;
            // As the surface hands it on: pressed, then let go (Uf8Surface::onButton_).
            const int id = k >= 0 ? uf8key::kStripKeys + (n - 1) * 3 + k
                         : w == "push" ? uf8key::kVpotPush1 + n - 1 : -1;
            const SC cell = k == 0 ? SC::Solo : k == 1 ? SC::Cut : k == 2 ? SC::Sel : SC::Pot;
            if (id < 0) fail(lineNo, "key: solo, cut, sel or push");
            else if (auto* o = ovMap.stripOwner(n - 1, cell)) {
                const auto which = k >= 0 ? static_cast<ext::StripKey>(k) : ext::StripKey::Push;
                if (edge != "up")   o->key(n - 1, which, true);
                if (edge != "down") o->key(n - 1, which, false);
            } else {
                if (edge != "up")   face->key(static_cast<std::uint8_t>(id), true);
                if (edge != "down") face->key(static_cast<std::uint8_t>(id), false);
            }
        } else if (cmd == "channel" && face) {
            ss >> n;
            if (auto* o = ovMap.owner(ovMap.channel)) o->channel(n);
            else face->channelTurn(n);
        } else if (cmd == "button" && face) {
            ss >> w;
            std::string edge;
            ss >> edge;
            const int id = ext::uf8KeyId(w);
            if (id < 0) fail(lineNo, "no key " + w);
            else if (auto* o = ovMap.owner(ovMap.key[static_cast<size_t>(id) & 0x7F])) {
                if (edge != "up") o->button(static_cast<std::uint8_t>(id), true);
                if (edge != "down") o->button(static_cast<std::uint8_t>(id), false);
            } else {
                if (edge != "up") face->key(static_cast<std::uint8_t>(id), true);
                if (edge != "down") face->key(static_cast<std::uint8_t>(id), false);
            }
        } else if (cmd == "daw") {
            // ⇨ THE DAW IN SOFTWARE's side (plan 19, F6): what a client of the bridge sends.
            std::string sub;
            ss >> sub;
            auto client = [&](const std::string& json) {
                const auto r = daw::bridge().line(simSlot, json);
                if (sub == "hello") simSlot = r.slot;
                for (const auto& l : r.reply)
                    if (l.find("\"error\"") != std::string::npos) std::printf("  daw: %s\n", l.c_str());
            };
            if (sub == "hello") {
                const std::string name = rest(ss);
                client("{\"ev\":\"hello\",\"proto\":1,\"daw\":" + daw::jsonString(name.empty() ? "Sim" : name) + "}");
            } else if (sub == "ch") {
                // daw ch <strip> <name> [fader 0..1] [pan 0..1]
                std::string name;
                double fd = -1, pn = -1;
                ss >> n >> name >> fd >> pn;
                std::string j = "{\"ev\":\"ch\",\"strip\":" + std::to_string(n - 1) + ",\"name\":" + daw::jsonString(name);
                if (fd >= 0) j += ",\"fader\":" + std::to_string(fd);
                if (pn >= 0) j += ",\"pan\":" + std::to_string(pn);
                client(j + "}");
            } else if (sub == "line") {
                client(rest(ss));
            } else if (sub == "ext") {
                client("{\"ev\":\"ext\",\"ext\":" + daw::jsonString(m.id) + ",\"data\":" + rest(ss) + "}");
            } else if (sub == "under") {
                ss >> w;
                underBit = w == "totalmix" ? ext::kUnderTotalMix : w == "faces" ? ext::kUnderFaces : ext::kUnderDaw;
            } else {
                fail(lineNo, "daw: hello, ch, line, ext or under");
            }
        } else if (cmd == "action") {
            ss >> w;
            bool found = false;
            for (const auto& a : x.actions())
                if (a->id == w) { ext::fireAction(a); found = true; }
            if (!found) fail(lineNo, "no action " + w);
        } else if (cmd == "set") {
            ss >> w;
            if (!x.setSetting(w, rest(ss), err)) fail(lineNo, "set " + w + ": " + err);
        } else if (cmd == "press") {
            ss >> w;
            if (!x.pressButton(w)) fail(lineNo, "no button " + w);
        } else if (cmd == "accept") {
            ss >> w;
            if (!x.acceptProposal(w, err)) fail(lineNo, err);
        } else if (cmd == "wait") {
            ss >> n;
            std::this_thread::sleep_for(std::chrono::milliseconds(n));
        } else if (cmd == "show") {
            // below
        } else if (cmd == "log") {
            for (const auto& l : x.recentLog()) std::printf("  %s\n", l.c_str());
            redraw = false;
        } else if (cmd == "expect") {
            redraw = false;
            if (const auto g = daw::bridge().generation(); g != dawGen) { dawGen = g; x.postEvent("daw"); }
            settle(x);
            paint();
            std::string what;
            ss >> what;
            const auto& g = glass.sim;
            if (what == "uf1") {
                const auto s = uf1Show();
                if (!s) { fail(lineNo, "the extension has no UF1 face or overlay"); continue; }
                std::string f;
                ss >> f;
                auto lampWordOf = [](int l) { return l == 2 ? "on" : l == 1 ? "dim" : "off"; };
                std::string got, want;
                if (f == "potname" || f == "potvalue" || f == "softlabel" || f == "softlamp") {
                    ss >> n;
                    const auto i = static_cast<size_t>(std::clamp(n, 1, 4) - 1);
                    want = rest(ss);
                    got = f == "potname" ? s->pots[i].name : f == "potvalue" ? s->pots[i].value
                        : f == "softlabel" ? s->soft[i].label : lampWordOf(s->soft[i].lamp);
                } else if (f == "lamp") {
                    ss >> w >> want;
                    const int id = ext::uf1KeyId(w);
                    if (id < 0) { fail(lineNo, "no UF1 key " + w); continue; }
                    const ext::KeyLamp& k = s->keys[static_cast<size_t>(id)];
                    got = lampWordOf(k.set ? k.lamp : 0);
                } else if (f == "solo" || f == "cut" || f == "sel") {
                    ss >> want;
                    got = (f == "solo" ? s->solo : f == "cut" ? s->cut : s->sel) ? "on" : "off";
                } else if (f == "fader") {
                    ss >> v;
                    if (std::abs((s->fader < 0 ? -100 : s->fader * 100.0) - v) > 1.0)
                        fail(lineNo, "uf1 fader is at " + std::to_string(s->fader * 100.0) + " %");
                    continue;
                } else if (f == "screen") {
                    ss >> want;
                    got = s->meterScreen ? "meter" : s->eqScreen ? "eq" : "overview";
                } else if (f == "meterview") {
                    static const char* kViews[4] = { "overview", "analogue", "rta", "loudness" };
                    ss >> want;
                    got = s->meterScreen ? kViews[static_cast<int>(s->meter.view)] : "-";
                } else if (f.size() == 8 && f.compare(0, 7, "readout") == 0 && f[7] >= '1' && f[7] <= '6') {
                    want = rest(ss);
                    got = s->meter.readouts[static_cast<size_t>(f[7] - '1')];
                } else {
                    want = rest(ss);
                    got = f == "name" ? s->name : f == "value" ? s->value : f == "readout" ? s->readout
                        : f == "number" ? s->number : f == "info" ? s->info : f == "softkey" ? s->softKey
                        : f == "title" ? s->title : f == "subtitle" ? s->subtitle : f == "time" ? s->time : "?";
                }
                if (got != want) fail(lineNo, "uf1 " + f + " is \"" + got + "\", not \"" + want + "\"");
            } else if (what == "uc1") {
                const auto s = uc1Show();
                if (!s) { fail(lineNo, "the extension has no UC1 face or overlay"); continue; }
                std::string f, got, want;
                ss >> f;
                if (f == "ring") {
                    ss >> w >> v;
                    const int id = ext::uc1KnobId(w);
                    const double r = id < 0 ? -1 : s->rings[static_cast<size_t>(id)];
                    if (std::abs((r < 0 ? -100 : r * 100.0) - v) > 1.0) fail(lineNo, "uc1 ring " + w + " is at " + std::to_string(r * 100.0));
                    continue;
                }
                if (f == "lamp") {
                    ss >> w >> want;
                    const int id = ext::uc1ButtonId(w);
                    if (id < 0) { fail(lineNo, "no UC1 key " + w); continue; }
                    const ext::KeyLamp& k = s->keys[static_cast<size_t>(id)];
                    const int l = k.set ? k.lamp : 0;
                    got = l == 2 ? "on" : l == 1 ? "dim" : "off";
                } else if (f == "number") {
                    ss >> want;
                    got = std::to_string(s->number);
                } else {
                    want = rest(ss);
                    got = f == "title" ? s->title : f == "left" ? s->left : f == "right" ? s->right : f == "info" ? s->info
                        : f == "readout" ? s->readout : f == "busreadout" ? s->busReadout : "?";
                }
                if (got != want) fail(lineNo, "uc1 " + f + " is \"" + got + "\", not \"" + want + "\"");
            } else if (what == "daw") {
                // expect daw sent <text>: a line the bridge has for the DAW in software
                // expect daw fader|pan <strip> <percent>   expect daw solo|mute|sel <strip> on|off
                std::string f;
                ss >> f;
                if (f == "sent") {
                    const std::string want = rest(ss);
                    bool found = false;
                    for (const auto& l : daw::bridge().takeOutgoing(simSlot < 0 ? 0 : simSlot))
                        found = found || l.find(want) != std::string::npos;
                    if (!found) fail(lineNo, "the DAW got no line with " + want);
                    continue;
                }
                ss >> n;
                const daw::Slot sl = daw::bridge().snapshot(simSlot < 0 ? 0 : simSlot);
                const daw::Channel& c = sl.ch[static_cast<size_t>(std::clamp(n, 1, 8) - 1)];
                if (f == "fader" || f == "pan") {
                    ss >> v;
                    const double got = (f == "fader" ? c.fader : c.pan) * 100.0;
                    if (std::abs(got - v) > 1.0) fail(lineNo, "daw " + f + " is at " + std::to_string(got) + " %");
                } else {
                    ss >> w;
                    const bool on = f == "solo" ? c.solo : f == "mute" ? c.mute : c.sel;
                    if ((on ? "on" : "off") != w) fail(lineNo, "daw " + f + " is " + (on ? "on" : "off"));
                }
            } else if (what == "running" || what == "failed") {
                const bool running = x.state() == ext::RunState::Running;
                if (running != (what == "running")) fail(lineNo, "the extension is " + std::string(running ? "running" : "not running: " + x.reason()));
            } else if (what == "name" || what == "value" || what == "readout" || what == "softlabel") {
                ss >> n;
                const std::string want = rest(ss);
                const auto i = static_cast<size_t>(n - 1) & 7;
                const std::string got = what == "name" ? g.upper[i] : what == "value" ? g.valueLine[i]
                                      : what == "readout" ? g.faderDb[i] : g.slotLabel[i];
                if (got != want) fail(lineNo, what + " " + std::to_string(n) + " is \"" + got + "\", not \"" + want + "\"");
            } else if (what == "solo" || what == "cut" || what == "sel" || what == "softkey") {
                ss >> n >> w;
                const int s = n - 1;
                const uf8sim::Lamp l = what == "solo" ? g.solo(s) : what == "cut" ? g.cut(s)
                                     : what == "sel" ? g.sel(s) : g.topKey(s);
                if (w != lampWord(l)) fail(lineNo, what + " " + std::to_string(n) + " is " + lampWord(l) + ", not " + w);
            } else if (what == "lamp" && face) {
                ss >> w;
                std::string want;
                ss >> want;
                const int id = ext::uf8KeyId(w);
                Uf8FaceLamps fl;
                face->lamps(fl);
                int lamp = -1;
                if (id >= uf8key::kSendPlugin1 && id < uf8key::kSendPlugin1 + 8) lamp = fl.sendPlugin[static_cast<size_t>(id - uf8key::kSendPlugin1)].state;
                else if (id == uf8key::kPageLeft)  lamp = fl.page.left ? 2 : 0;
                else if (id == uf8key::kPageRight) lamp = fl.page.right ? 2 : 0;
                else if (id == uf8key::kBankLeft)  lamp = fl.bank.left ? 2 : 0;
                else if (id == uf8key::kBankRight) lamp = fl.bank.right ? 2 : 0;
                else if (id >= uf8key::kVpotBank && id < uf8key::kVpotBank + 6) lamp = face->bankKeyLamp(id - uf8key::kVpotBank);
                else if (id >= 0) lamp = std::max(0, fl.key[static_cast<size_t>(id)]);
                const char* got = lamp == 2 ? "on" : lamp == 1 ? "dim" : "off";
                if (id < 0) fail(lineNo, "no key " + w);
                else if (want != got) fail(lineNo, "lamp " + w + " is " + got + ", not " + want);
            } else if (what == "fader") {
                ss >> n >> v;
                const int pb = g.motorPb[static_cast<size_t>(n - 1) & 7];
                const double pct = pb < 0 ? -100 : pb * 100.0 / 15583.0;
                if (std::abs(pct - v) > 1.0) fail(lineNo, "fader " + std::to_string(n) + " is at " + std::to_string(pct) + " %");
            } else if (what == "action") {
                ss >> w;
                std::string want;
                ss >> want;
                bool found = false;
                for (const auto& a : x.actions()) {
                    if (a->id != w) continue;
                    found = true;
                    if ((want == "on") != a->on.load()) fail(lineNo, "action " + w + " is " + (a->on.load() ? "on" : "off"));
                }
                if (!found) fail(lineNo, "no action " + w);
            } else if (what == "status" || what == "setting") {
                ss >> w;
                const std::string want = rest(ss);
                const auto view = x.settingsView();
                std::string got;
                if (what == "status") {
                    const auto it = view.status.find(w);
                    if (it != view.status.end()) got = it->second;
                } else {
                    const auto it = view.values.find(w);
                    if (it != view.values.end()) (void)ext::jsonScalarText(it->second, got);
                }
                if (got != want) fail(lineNo, what + " " + w + " is \"" + got + "\", not \"" + want + "\"");
            } else if (what == "log") {
                const std::string want = rest(ss);
                bool found = false;
                for (const auto& l : x.recentLog()) found = found || l.find(want) != std::string::npos;
                if (!found) fail(lineNo, "nothing in the log says \"" + want + "\"");
            } else {
                fail(lineNo, "expect what? " + what);
            }
        } else {
            fail(lineNo, "unknown command: " + cmd);
            redraw = false;
        }
        if (const auto g = daw::bridge().generation(); g != dawGen) { dawGen = g; x.postEvent("daw"); }
        if (redraw) {
            settle(x);
            paint();
            render();
        }
    }
    daw::setExtRouter(nullptr);
    ext::setDawAccess({});
    ext::setActionRunner(nullptr);

    if (x.state() == ext::RunState::Failed) {
        std::printf("the extension stopped: %s\n", x.reason().c_str());
        ++g_fail;
    }
    x.stop();
    fs::remove_all(data, ec);
    if (g_fail) std::printf("ext_sim: %d failed\n", g_fail);
    return g_fail ? 1 : 0;
}
