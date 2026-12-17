// ORC extensions, stage 2 (plan .local-docs/orc-extensions-plan.md): what a script
// declares while it loads, its UF8 face painted into a UF8 in software, the input
// going back, the actions, the settings page's values. Scratch folders only; no
// device, no bindings (ExtActions.cpp is ORC's), no network.

#include "ExtFace.h"
#include "ExtJson.h"
#include "ExtPermit.h"
#include "ExtRuntime.h"
#include "ExtUf8Face.h"
#include "Uf8SimPaint.h"

#include "lua.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <mutex>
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

static void writeFile(const std::string& path, const std::string& text)
{
    fs::create_directories(fs::path(path).parent_path());
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    f << text;
}

static bool waitFor(const std::function<bool()>& pred, int ms = 5000)
{
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    while (std::chrono::steady_clock::now() < end) {
        if (pred()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return pred();
}

// Every job posted before has run, and one round after it (the toggles' lamps).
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

static Limits relaxed()
{
    Limits l;
    l.callMs = 3000;   // a slow CI runner never hits these by accident
    l.loadMs = 10000;
    return l;
}

// One extension in its own scratch folder, started and loaded.
struct Run {
    std::string                dir;
    std::unique_ptr<Extension> x;
    Run(const std::string& name, const std::string& main, const std::string& surfaces = "[\"uf8\"]",
        Limits limits = relaxed())
    {
        dir = testscratch::makeDir("ext_face_" + name);
        fs::remove_all(dir);
        const std::string id = "ch.test." + name;
        writeFile(dir + "/extension.json",
                  "{\"id\":\"" + id + "\",\"name\":\"Test " + name + "\",\"version\":\"1.0.0\",\"api\":1,"
                  "\"minOrc\":\"1.0.0\",\"main\":\"main.luau\",\"surfaces\":" + surfaces + "}");
        writeFile(dir + "/main.luau", main);
        Manifest m;
        std::string err;
        std::ifstream f(dir + "/extension.json");
        std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        if (!parseManifest(text, "2.0.0", m, err)) std::printf("manifest: %s\n", err.c_str());
        x = std::make_unique<Extension>(m, dir, dir + "/data", "2.0.0", limits);
        x->start();
        x->waitLoaded(15000);
        settle(*x);
    }
    ~Run() { x->stop(); }
    std::string log() const
    {
        std::string s;
        for (const auto& l : x->recentLog()) s += l + "\n";
        return s;
    }
};

int main()
{
    // ── 1. what is declared while loading, and only then ─────────────────────
    {
        Run r("declare",
              "local face = orc.uf8.face { name = 'Lights', onFader = function() end }\n"
              "orc.actions.add { id = 'all_off', name = 'All off', run = function() end }\n"
              "orc.actions.add { id = 'mute', name = 'Mute', kind = 'toggle', run = function() end, state = function() return true end }\n"
              "orc.settings.schema { { type = 'toggle', key = 'on', label = 'On', default = true } }\n"
              "orc.on('start', function()\n"
              "  local ok, e = pcall(orc.actions.add, { id = 'late', name = 'Late', run = function() end })\n"
              "  orc.log(ok and 'late action taken' or ('late refused: ' .. tostring(e)))\n"
              "  ok, e = pcall(orc.uf8.face, { name = 'Again' })\n"
              "  orc.log(ok and 'late face taken' or 'late face refused')\n"
              "end)\n");
        EXPECT(r.x->state() == RunState::Running);
        EXPECT(r.x->uf8() && r.x->uf8()->name() == "Lights");
        EXPECT(r.x->faceSurfaces() == kSurfaceUf8);
        EXPECT(r.x->actions().size() == 2);
        if (r.x->actions().size() == 2) {
            EXPECT(r.x->actions()[0]->builtinName() == "ext:ch.test.declare:all_off");
            EXPECT(!r.x->actions()[0]->toggle && r.x->actions()[1]->toggle);
            EXPECT(r.x->actions()[1]->on.load());   // its state, asked after start
        }
        EXPECT(r.x->schema().size() == 1);
        EXPECT(contains(r.log(), "late refused: ") && contains(r.log(), "only while the extension loads"));
        EXPECT(contains(r.log(), "late face refused"));
        if (g_fail) std::printf("%s", r.log().c_str());
    }
    {
        // No "uf8" among the surfaces: no face. The error stops the extension.
        Run r("nosurface", "orc.uf8.face { name = 'X' }\n", "[]");
        EXPECT(r.x->state() == RunState::Failed);
        EXPECT(contains(r.x->reason(), "not among the manifest's surfaces"));
        EXPECT(!r.x->uf8());
    }
    {
        Run r("badaction", "orc.actions.add { id = 'Bad Id', name = 'x', run = function() end }\n");
        EXPECT(r.x->state() == RunState::Failed && contains(r.x->reason(), "id is 1 to 64"));
    }
    {
        Run r("pressstate", "orc.actions.add { id = 'p', name = 'P', run = function() end, state = function() end }\n");
        EXPECT(r.x->state() == RunState::Failed && contains(r.x->reason(), "only a toggle has a state"));
    }
    {
        Run r("badschema", "orc.settings.schema { { type = 'choice', key = 'c', label = 'C', options = { 'a' }, default = 'b' } }\n");
        EXPECT(r.x->state() == RunState::Failed && contains(r.x->reason(), "none of the options"));
    }

    // ── 2. the face on the glass ──────────────────────────────────────────────
    {
        Run r("glass",
              "local face = orc.uf8.face { name = 'Glass' }\n"
              "face:show {\n"
              "  strips = {\n"
              "    [1] = { name = 'Überlänge12', value = 'v1', readout = '-6.0', colour = 'FF0000', fader = 0.5, ring = 1, meter = 1, solo = true },\n"
              "    [3] = { name = 'Three', sel = true, colour = '#00FF00' },\n"
              "  },\n"
              "  softKeys = { [2] = { label = 'Scene 2', lamp = 'bright', colour = '00FF00' } },\n"
              "}\n");
        EXPECT(r.x->state() == RunState::Running);
        auto face = makeExtensionFace(r.x->uf8());
        Uf8FaceFrame fr;
        face->frame(fr);
        // Latin-1, cut to the field's eight characters.
        EXPECT(fr.views[0].upper == std::string("\xDC") + "berl\xE4" + "ng");
        EXPECT(fr.views[0].csType == "Glass" && fr.views[0].valueLine == "v1" && fr.views[0].faderText == "-6.0");
        EXPECT(fr.views[0].drive && fr.views[0].ringMode == 0x01 && fr.views[0].solo);
        EXPECT(fr.colour[0] != 0 && fr.vu[0] == 31 && fr.vu[1] == 31);
        EXPECT(fr.views[1].upper.empty() && fr.views[1].ringMode == 0x03 && !fr.views[1].drive);   // left out: dark
        EXPECT(fr.views[2].upper == "Three" && fr.views[2].sel && !fr.views[2].drive && fr.views[2].ringMode == 0x03);
        EXPECT(fr.views[1].slotLabel == "Scene 2" && fr.views[1].topKey == 2 && fr.views[1].topKeyRgb == 0x00FF00u);

        Uf8SimPaint glass;
        glass.paint(*face);
        EXPECT(glass.sim.badChecksum == 0);
        EXPECT(glass.sim.solo(0) == uf8sim::Lamp::On);
        EXPECT(glass.sim.topKey(1) == uf8sim::Lamp::On);
        EXPECT(glass.sim.motorPb[0] >= 7700 && glass.sim.motorPb[0] <= 7900);
        if (g_fail) std::printf("%s", glass.sim.render().c_str());
    }
    {
        // ⛔ The motor never fights the hand: nothing goes to a touched fader,
        // the latest value goes after the release.
        Run r("touch",
              "local face\n"
              "local function draw(v) face:show { strips = { [1] = { name = 'A', fader = v } } } end\n"
              "face = orc.uf8.face { onFader = function(s, pos) draw(pos) end }\n"
              "draw(0.2)\n");
        auto face = makeExtensionFace(r.x->uf8());
        Uf8SimPaint glass;
        glass.paint(*face);
        const int before = glass.sim.motorPb[0];
        glass.touched[0] = true;
        face->faderTouched(0);
        face->faderMoved(0, 0.9);
        settle(*r.x);
        glass.paint(*face);
        EXPECT(glass.sim.motorPb[0] == before);
        glass.touched[0] = false;
        face->faderReleased(0);
        settle(*r.x);
        glass.paint(*face);
        EXPECT(glass.sim.motorPb[0] > before && glass.sim.motorPb[0] >= 13900);
    }
    {
        // A bad colour stops the extension with the place named.
        Run r("badcolour", "local f = orc.uf8.face {}\nf:show { strips = { { colour = 'zz' } } }\n");
        EXPECT(r.x->state() == RunState::Failed && contains(r.x->reason(), "strips[1].colour"));
    }

    // ── 3. input back to the script ───────────────────────────────────────────
    {
        Run r("input",
              "local n = 0\n"
              "orc.uf8.face {\n"
              "  onFader = function(s, pos) n = n + 1; orc.store.set('fader', { s = s, pos = pos, n = n }) end,\n"
              "  onTouch = function(s, down) orc.log('touch ' .. s .. ' ' .. tostring(down)) end,\n"
              "  onVpot = function(p, steps) orc.log('vpot ' .. p .. ' ' .. steps) end,\n"
              "  onSoftKey = function(k, down) orc.log('soft ' .. k .. ' ' .. tostring(down)) end,\n"
              "  onKey = function(s, which) orc.log('key ' .. s .. ' ' .. which) end,\n"
              "  onLeave = function() orc.log('left') end,\n"
              "}\n");
        auto face = makeExtensionFace(r.x->uf8());
        Uf8FaceFrame fr;
        face->frame(fr);
        face->faderTouched(2);
        for (int i = 0; i <= 1000; ++i) face->faderMoved(2, i / 1000.0);
        face->faderReleased(2);
        face->vpot(4, 3);
        face->vpot(4, -1);
        face->softKey(7, true);
        face->button(static_cast<std::uint8_t>(uf8key::kStripKeys + 1 * 3 + 1));   // strip 2's CUT
        face->button(static_cast<std::uint8_t>(uf8key::kVpotPush1 + 5));           // V-Pot 6's push
        face->leave();
        face->leave();   // the surface may say it twice at one edge
        settle(*r.x);
        const std::string log = r.log();
        EXPECT(contains(log, "touch 3 true") && contains(log, "touch 3 false"));
        {
            // two turns (+3, -1), folded or one after the other, add up to 2
            int vsteps = 0;
            for (std::size_t p = log.find("vpot 5 "); p != std::string::npos; p = log.find("vpot 5 ", p + 1))
                vsteps += std::atoi(log.c_str() + p + 7);
            EXPECT(vsteps == 2);
        }
        EXPECT(contains(log, "soft 8 true"));
        EXPECT(contains(log, "key 2 cut") && contains(log, "key 6 push"));
        std::size_t left = 0;
        for (std::size_t p = log.find("left"); p != std::string::npos; p = log.find("left", p + 1)) ++left;
        EXPECT(left == 1);
        // Fader moves are folded while the script is busy: the last one always
        // arrives. The store holds the last call: strip 3 at the top.
        r.x->stop();
        std::ifstream f(r.dir + "/data/store.json");
        std::string store((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        EXPECT(contains(store, "\"s\":3") && contains(store, "\"pos\":1"));
        if (g_fail) std::printf("%s\n%s", log.c_str(), store.c_str());
    }

    {
        // "Immer alles" (Frank 12.12.2026): every key and the CHANNEL encoder go to
        // the extension, the keys' lamps come from show{ keys }.
        Run r("allkeys",
              "local face = orc.uf8.face {\n"
              "  onChannel = function(n) orc.log('channel ' .. n) end,\n"
              "  onButton = function(name, down) orc.log('button ' .. name .. ' ' .. tostring(down)) end,\n"
              "  onKey = function(s, which, down) orc.log('key ' .. s .. ' ' .. which .. ' ' .. tostring(down)) end,\n"
              "}\n"
              "face:show { keys = { flip = 'bright', sendPlugin2 = { lamp = 'dim', colour = '00FF00' }, bankLeft = 'dim',\n"
              "                     bank3 = 'bright', quick1 = 'dim' } }\n");
        EXPECT(r.x->state() == RunState::Running);
        auto face = makeExtensionFace(r.x->uf8());
        Uf8FaceFrame fr;
        face->frame(fr);
        EXPECT(face->channelTurn(3));
        EXPECT(face->channelTurn(-1));
        EXPECT(face->key(0x54, true) && face->key(0x54, false));   // FLIP
        EXPECT(face->key(0x76, true));                              // the CHANNEL push
        EXPECT(face->key(static_cast<std::uint8_t>(uf8key::kStripKeys + 2), true));   // strip 1's SEL
        EXPECT(face->key(static_cast<std::uint8_t>(uf8key::kStripKeys + 2), false));  // its release, since F5
        settle(*r.x);
        const std::string log = r.log();
        // +3 and -1: folded into "channel 2" while the script is busy, or one after the
        // other when it got in between (a slow runner). What counts is the sum.
        int steps = 0;
        for (std::size_t p = log.find("channel "); p != std::string::npos; p = log.find("channel ", p + 1))
            steps += std::atoi(log.c_str() + p + 8);   // "channelPush" has no space: not counted
        EXPECT(steps == 2);
        EXPECT(contains(log, "button flip true") && contains(log, "button flip false"));
        EXPECT(contains(log, "button channelPush true"));
        EXPECT(contains(log, "key 1 sel true") && contains(log, "key 1 sel false"));
        Uf8FaceLamps fl;
        face->lamps(fl);
        EXPECT(fl.key[0x54] == 2);                        // FLIP bright
        EXPECT(fl.key[0x6E] == 0);                        // PAN left out: dark
        EXPECT(fl.key[0x43] == 1);                        // QUICK 1 dim
        EXPECT(fl.key[0x44] == -1);                       // QUICK 2 left out: its binding's lamp
        EXPECT(fl.sendPlugin[1].state == 1 && fl.sendPlugin[1].col == 0x00FF00);
        EXPECT(fl.sendPlugin[0].state == 0);
        EXPECT(fl.bank.left && !fl.bank.right && !fl.page.left);
        EXPECT(face->bankKeyLamp(3) == 2 && face->bankKeyLamp(0) == 0);
        EXPECT(uf8KeyId("flip") == 0x54 && uf8KeyId("layer1") == -1 && !uf8KeyName(0x46));   // 360 is ORC's
        if (g_fail) std::printf("%s", log.c_str());
    }
    {
        // F5 (plan section 19, 17.12.2026): the rest of what the UF8 can show.
        Run r("vocab",
              "local face = orc.uf8.face {}\n"
              "face:show {\n"
              "  strips = {\n"
              "    [1] = { readout = '-12.5', unit = 'dB', ring = 0.75, ringStyle = 'bi', meterL = 1, meterR = 0,\n"
              "            grComp = 6, grGate = 0, sel = true, colour = '0000FF', selColour = 'FF0000',\n"
              "            solo = true, soloColour = '00FF00', cut = true, cutColour = 'FFFFFF' },\n"
              "    [2] = { readout = '12345678', meter = 0.5, ring = 0.5, grGate = 25 },\n"
              "    [3] = { ring = 0.5, ringStyle = 'bi' },\n"
              "  },\n"
              "  keys = { channel = 'bright', bank2 = { lamp = 'dim', colour = '00FF00' },\n"
              "           pageLeft = { lamp = 'dim', colour = 'FF0000' } },\n"
              "}\n");
        EXPECT(r.x->state() == RunState::Running);
        auto face = makeExtensionFace(r.x->uf8());
        Uf8FaceFrame fr;
        face->frame(fr);
        const auto& a = fr.views[0];
        EXPECT(a.faderText == "-12.5" && a.faderUnit == "dB");
        EXPECT(a.ringMode == 0x08 && a.ring == uf8::vpotPosBipolar(0.5));
        EXPECT(fr.vu[0] == 31 && fr.vu[1] == 0);
        EXPECT(fr.grComp[0] == uf8::grByteFromDb(6) && fr.grComp[0] > 0 && fr.grGate[0] == 0);
        EXPECT(a.selRgb == 0xFF0000u && a.soloRgb == 0x00FF00u && a.cutRgb == 0xFFFFFFu);
        const auto& b = fr.views[1];
        // Without a unit, characters 7 and 8 of the readout go into the unit cell.
        EXPECT(b.faderText == "123456" && b.faderUnit == "78");
        EXPECT(b.ringMode == 0x01 && fr.vu[2] == fr.vu[3] && fr.vu[2] == 16);
        EXPECT(fr.grGate[1] == uf8::grByteFromDb(20));   // clamped to 20 dB
        EXPECT(b.selRgb == 0xFFFFFFu && b.soloRgb == 0 && b.cutRgb == 0);   // the usual colours
        EXPECT(fr.views[2].ringMode == 0x08 && fr.views[2].ring == 0x8000);   // centre anchor
        Uf8FaceLamps fl;
        face->lamps(fl);
        EXPECT(fl.ownNav);
        EXPECT(fl.key[0x51] == 2);                                          // CHANNEL
        EXPECT(fl.bankKey[2].state == 1 && fl.bankKey[2].col == 0x00FF00);   // 2 of 1-5
        EXPECT(fl.bankKey[0].state == 0);
        EXPECT(fl.pageKey[0].state == 1 && fl.pageKey[0].col == 0xFF0000 && fl.pageKey[1].state == 0);
        EXPECT(uf8::grByteFromDb(0) == 0 && uf8::grByteFromDb(-3) == 0 && uf8::grByteFromDb(20) == 0x18);
    }
    {
        // F1 (plan 19): an overlay takes the cells it names, nothing else; the first
        // overlay keeps a cell two want; its input goes to its script.
        Run a("ova",
              "local o = orc.uf8.overlay {\n"
              "  onVpot = function(p, n) orc.log('ovpot ' .. p .. ' ' .. n) end,\n"
              "  onKey = function(s, which, down) orc.log('ovkey ' .. s .. ' ' .. which .. ' ' .. tostring(down)) end,\n"
              "  onSoftKey = function(k, down) orc.log('ovsoft ' .. k .. ' ' .. tostring(down)) end,\n"
              "  onChannel = function(n) orc.log('ovchan ' .. n) end,\n"
              "}\n"
              "o:show { strips = { [3] = { ring = 0.7, value = '1176 In' } },\n"
              "         softKeys = { [2] = { label = 'Pin', lamp = 'bright' } },\n"
              "         keys = { flip = 'bright' }, channel = true }\n");
        Run b("ovb",
              "local o = orc.uf8.overlay { under = { 'daw' } }\n"
              "o:show { strips = { [3] = { ring = 0.1 }, [4] = { name = 'Mine', sel = true } } }\n");
        EXPECT(a.x->state() == RunState::Running && b.x->state() == RunState::Running);
        auto oa = a.x->uf8Overlay(), ob = b.x->uf8Overlay();
        EXPECT(oa && ob && !a.x->uf8());
        EXPECT(oa->under() == (kUnderTotalMix | kUnderDaw) && ob->under() == kUnderDaw);
        const auto sa = oa->show();
        EXPECT(sa->own[2][static_cast<int>(StripCell::Pot)] && !sa->own[2][static_cast<int>(StripCell::Name)]
               && !sa->own[2][static_cast<int>(StripCell::Fader)] && !sa->own[0][static_cast<int>(StripCell::Pot)]);
        // Over TotalMix: only A sits there.
        {
            const Uf8OverMap m = buildOverMap({ oa, ob }, kUnderTotalMix);
            EXPECT(m.ovs.size() == 1 && m.strip[2][static_cast<int>(StripCell::Pot)] == 0);
            EXPECT(m.strip[3][static_cast<int>(StripCell::Name)] == -1 && m.soft[1] == 0 && m.key[0x54] == 0 && m.channel == 0);
        }
        // Over the DAW: both; A keeps strip 3's pot, B gets strip 4's name and SEL.
        const Uf8OverMap m = buildOverMap({ oa, ob }, kUnderDaw);
        EXPECT(m.ovs.size() == 2 && m.strip[2][static_cast<int>(StripCell::Pot)] == 0);
        EXPECT(m.strip[3][static_cast<int>(StripCell::Name)] == 1 && m.strip[3][static_cast<int>(StripCell::Sel)] == 1);
        EXPECT(m.strip[3][static_cast<int>(StripCell::Pot)] == -1);
        EXPECT(buildOverMap({ oa, ob }, kUnderFaces).ovs.empty());
        // The picture: the face's frame, the overlays' cells over it.
        Uf8FaceFrame fr;
        for (auto& v : fr.views) { v.upper = "Base"; v.valueLine = "base"; v.ringMode = 0x03; v.slotLabel = "Soft"; }
        applyOverMap(m, fr);
        EXPECT(fr.views[2].valueLine == "1176 In" && fr.views[2].ringMode == 0x01 && fr.views[2].upper == "Base");
        EXPECT(fr.views[3].upper == "Mine" && fr.views[3].sel && fr.views[3].valueLine == "base");
        EXPECT(fr.views[1].slotLabel == "Pin" && fr.views[1].topKey == 2 && fr.views[0].slotLabel == "Soft");
        Uf8Lamp l;
        EXPECT(overLamp(m, 0x54, l) && l.state == 2 && !overLamp(m, 0x6E, l));
        // The input of a cell goes to its owner's script.
        EXPECT(m.stripOwner(2, StripCell::Pot) == &oa->input() && !m.stripOwner(0, StripCell::Pot));
        m.stripOwner(2, StripCell::Pot)->vpot(2, 3);
        m.stripOwner(2, StripCell::Pot)->key(2, StripKey::Push, true);
        m.owner(m.soft[1])->softKey(1, true);
        m.owner(m.channel)->channel(-2);
        settle(*a.x);
        const std::string log = a.log();
        EXPECT(contains(log, "ovpot 3 3") && contains(log, "ovkey 3 push true") && contains(log, "ovsoft 2 true")
               && contains(log, "ovchan -2"));
        // The user's order: B before A, and B keeps the cell both want.
        setOverlayOrder({ "ch.test.ovb", "ch.test.ova" });
        EXPECT(overlayRank("ch.test.ovb") == 0 && overlayRank("ch.test.ova") == 1 && overlayRank("ch.test.x") > 1);
        auto ordered = std::vector<std::shared_ptr<Uf8Overlay>>{ oa, ob };
        std::stable_sort(ordered.begin(), ordered.end(), [](const auto& p, const auto& q) {
            return overlayRank(p->id()) < overlayRank(q->id());
        });
        const Uf8OverMap m2 = buildOverMap(ordered, kUnderDaw);
        EXPECT(m2.ovs[0] == ob && m2.strip[2][static_cast<int>(StripCell::Pot)] == 0);   // B's now
        setOverlayOrder({});
        if (g_fail) std::printf("%s", log.c_str());
    }
    {
        Run r("ovtwice", "orc.uf8.overlay {}\norc.uf8.overlay {}\n");
        EXPECT(r.x->state() == RunState::Failed && contains(r.x->reason(), "one UF8 overlay"));
    }
    {
        Run r("ovunder", "orc.uf8.overlay { under = { 'reaper' } }\n");
        EXPECT(r.x->state() == RunState::Failed && contains(r.x->reason(), "under lists"));
    }
    {
        // orc.daw (plan 19, F2/F3) through a fake bridge: read, act, send, hear.
        std::vector<std::string> acts, sent;
        setDawAccess({
            [] { return std::string("[{\"slot\":1,\"connected\":true,\"active\":true,\"daw\":\"Sim\"}]"); },
            [](int slot) { return slot == 0 ? std::string("{\"slot\":1,\"strips\":[{\"name\":\"Kick\"}]}") : std::string(); },
            [&acts](const std::string& op, double a, double b, const std::string& s) {
                acts.push_back(op + " " + std::to_string(static_cast<int>(a)) + " " + std::to_string(b) + " " + s);
                return true;
            },
            [&sent](int slot, const std::string& id, const std::string& json) {
                sent.push_back(std::to_string(slot) + " " + id + " " + json);
                return true;
            },
        });
        const std::string dir = testscratch::makeDir("ext_face_daw");
        fs::remove_all(dir);
        writeFile(dir + "/extension.json",
                  "{\"id\":\"ch.test.daw\",\"name\":\"Test daw\",\"version\":\"1.0.0\",\"api\":1,"
                  "\"minOrc\":\"1.0.0\",\"main\":\"main.luau\",\"permissions\":{\"daw\":true}}");
        writeFile(dir + "/main.luau",
                  "orc.daw.on('message', function(slot, v) orc.log('msg ' .. slot .. ' ' .. v.markers[1].n) end)\n"
                  "orc.on('daw', function() orc.log('changed') end)\n"
                  "orc.on('start', function()\n"
                  "  local s = orc.daw.slot(1)\n"
                  "  orc.log('slot ' .. s.strips[1].name .. ' active ' .. tostring(orc.daw.active()) .. ' none ' .. tostring(orc.daw.slot(2)))\n"
                  "  orc.daw.setFader(3, 0.5)\n"
                  "  orc.daw.key(3, 'solo')\n"
                  "  orc.daw.press('mcu:0x5E', true)\n"
                  "  orc.daw.send(1, { pin = 3 })\n"
                  "end)\n");
        Manifest m;
        std::string err;
        std::ifstream f(dir + "/extension.json");
        std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        EXPECT(parseManifest(text, "2.0.0", m, err) && m.permissions.daw);
        EXPECT(needsConsent(m.permissions));
        Extension x(m, dir, dir + "/data", "2.0.0", relaxed());
        x.start();
        x.waitLoaded(15000);
        settle(x);
        EXPECT(!x.dawMessage(0, "{}"));   // not allowed yet: nothing
        x.allow();
        settle(x);
        EXPECT(x.dawMessage(0, "{\"markers\":[{\"n\":\"Verse\"}]}"));
        x.postEvent("daw");
        settle(x);
        std::string log;
        for (const auto& l : x.recentLog()) log += l + "\n";
        EXPECT(contains(log, "slot Kick active 1 none nil"));
        EXPECT(contains(log, "msg 1 Verse") && contains(log, "changed"));
        EXPECT(acts.size() == 3 && acts[0] == "fader 2 0.500000 " && acts[1] == "key 2 0.000000 solo"
               && acts[2] == "press 1 0.000000 mcu:0x5E");
        EXPECT(sent.size() == 1 && sent[0] == "0 ch.test.daw {\"pin\":3}");
        x.stop();
        setDawAccess({});
        if (g_fail) std::printf("%s", log.c_str());
    }
    {
        // Without the permission orc.daw says so.
        Run r("nodaw", "orc.daw.slots()\n");
        EXPECT(r.x->state() == RunState::Failed && contains(r.x->reason(), "no daw permission"));
    }
    {
        // orc.run (plan 19, F4): ORC's actions by name, both edges.
        std::vector<std::string> ran;
        setActionRunner([&ran](const std::string& n, bool firing, bool pressed) {
            if (n == "nope") return false;
            ran.push_back(n + " " + std::to_string(firing) + std::to_string(pressed));
            return true;
        });
        Run r("run", "orc.log('a ' .. tostring(orc.run('sleep_now')))\n"
                     "orc.log('b ' .. tostring(orc.run('mod_shift', true)))\n"
                     "orc.log('c ' .. tostring(orc.run('nope')))\n"
                     "local ok = pcall(orc.run, 'ext_show:ch.x')\n"
                     "orc.log('d ' .. tostring(ok))\n");
        const std::string log = r.log();
        EXPECT(contains(log, "a true") && contains(log, "b true") && contains(log, "c false") && contains(log, "d false"));
        EXPECT(ran.size() == 3 && ran[0] == "sleep_now 11" && ran[1] == "sleep_now 00" && ran[2] == "mod_shift 11");
        EXPECT(!runAction("ext_show_all:ch.x", true, true));
        setActionRunner(nullptr);
    }
    {
        // orc.modifiers(): what ORC's source says, read at the call; nothing without one.
        setModifiersSource([] { Modifiers m; m.shift = true; m.alt = true; m.surfaceShift = true; return m; });
        Run r("mods", "local m = orc.modifiers()\n"
                      "orc.log('mods ' .. tostring(m.shift) .. tostring(m.cmd) .. tostring(m.ctrl) .. tostring(m.alt) .. tostring(m.surfaceShift))\n");
        EXPECT(contains(r.log(), "mods truefalsefalsetruetrue"));
        setModifiersSource(nullptr);
        EXPECT(!modifiers().shift);
    }
    {
        Run r("badstyle", "local f = orc.uf8.face {}\nf:show { strips = { { ring = 0.5, ringStyle = 'pan' } } }\n");
        EXPECT(r.x->state() == RunState::Failed && contains(r.x->reason(), "strips[1].ringStyle"));
    }
    {
        Run r("badkey", "local f = orc.uf8.face {}\nf:show { keys = { layer1 = 'bright' } }\n");
        EXPECT(r.x->state() == RunState::Failed && contains(r.x->reason(), "no key \"layer1\""));
    }

    // ── 4. the settings page ──────────────────────────────────────────────────
    {
        Run r("settings",
              "orc.settings.schema {\n"
              "  { type = 'note', label = 'Hello' },\n"
              "  { type = 'address', key = 'bridge', label = 'Bridge' },\n"
              "  { type = 'number', key = 'rate', label = 'Rate', min = 1, max = 10, default = 5 },\n"
              "  { type = 'choice', key = 'mode', label = 'Mode', options = { 'a', 'b' }, default = 'a' },\n"
              "  { type = 'toggle', key = 'on', label = 'On' },\n"
              "  { type = 'secret', key = 'pw', label = 'Password' },\n"
              "  { type = 'status', key = 'link', label = 'Link' },\n"
              "  { type = 'button', key = 'find', label = 'Find', run = function() orc.settings.propose('bridge', '192.168.1.40') end },\n"
              "}\n"
              "orc.on('settings', function(k, v) orc.log('changed ' .. k .. ' = ' .. tostring(v)) end)\n"
              "orc.on('start', function()\n"
              "  orc.settings.status('link', 'Not paired')\n"
              "  orc.log('rate is ' .. orc.settings.get('rate'))\n"
              "  local ok = pcall(orc.settings.get, 'link')\n"
              "  orc.log(ok and 'status readable' or 'status not a value')\n"
              "end)\n");
        EXPECT(r.x->state() == RunState::Running);
        EXPECT(contains(r.log(), "rate is 5") && contains(r.log(), "status not a value"));
        std::string err;
        EXPECT(!r.x->setSetting("rate", "11", err) && contains(err, "from 1 to 10"));
        EXPECT(!r.x->setSetting("rate", "abc", err));
        EXPECT(r.x->setSetting("rate", "7", err));
        EXPECT(!r.x->setSetting("mode", "c", err));
        EXPECT(r.x->setSetting("mode", "b", err));
        EXPECT(!r.x->setSetting("bridge", "10.0.0.1/evil", err));
        EXPECT(!r.x->setSetting("link", "x", err));     // a status has no value
        EXPECT(!r.x->setSetting("nope", "x", err));
        EXPECT(r.x->setSetting("on", "1", err));
        EXPECT(r.x->setSetting("pw", "s3cret", err));
        settle(*r.x);
        EXPECT(contains(r.log(), "changed rate = 7") && contains(r.log(), "changed on = true"));
        auto v = r.x->settingsView();
        EXPECT(v.status["link"] == "Not paired");
        EXPECT(v.values["rate"] == "7" && v.values["mode"] == "\"b\"" && v.values["on"] == "true");
        // The script proposes, the user takes it (LP3): the address is only ever
        // written by the page.
        EXPECT(r.x->pressButton("find"));
        settle(*r.x);
        v = r.x->settingsView();
        EXPECT(v.proposed["bridge"] == "192.168.1.40" && v.values.count("bridge") == 0);
        EXPECT(r.x->acceptProposal("bridge", err));
        v = r.x->settingsView();
        EXPECT(v.values["bridge"] == "\"192.168.1.40\"" && v.proposed.count("bridge") == 0);
        // Empty text: back to the default.
        EXPECT(r.x->setSetting("rate", "", err));
        settle(*r.x);
        EXPECT(contains(r.log(), "changed rate = 5"));
        // Kept across a restart, in data/settings.json, not in the store.
        r.x->stop();
        std::ifstream f(r.dir + "/data/settings.json");
        std::string saved((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        EXPECT(contains(saved, "192.168.1.40") && contains(saved, "\"mode\"") && !contains(saved, "\"rate\""));
        EXPECT(!fs::exists(r.dir + "/data/store.json") || !contains(saved, "store"));
        if (g_fail) std::printf("%s", r.log().c_str());
    }

    // ── 4b. lists, options from the script, set, colour (stage 4) ─────────────
    {
        setPalette({ 0xFF0000, 0x00FF00, 0x0000FF });
        Run r("lists",
              "orc.settings.schema {\n"
              "  { type = 'choice', key = 'pot', label = 'Pot', options = { { value = '0', label = 'Hue' }, '1' }, default = '0' },\n"
              "  { type = 'text', key = 'title', label = 'Title' },\n"
              "  { type = 'address', key = 'host', label = 'Host' },\n"
              "  { type = 'list', key = 'mounts', label = 'Stands', rows = 3, fields = {\n"
              "      { type = 'toggle', key = 'on', label = 'On' },\n"
              "      { type = 'address', key = 'ip', label = 'IP address' },\n"
              "      { type = 'colour', key = 'colour', label = 'Colour', default = 1 },\n"
              "      { type = 'choice', key = 'target', label = 'Target', options = {} },\n"
              "      { type = 'status', key = 'status', label = 'Status' },\n"
              "      { type = 'button', key = 'detect', label = 'Detect', run = function(row) orc.log('detect ' .. row) end },\n"
              "  } },\n"
              "}\n"
              "orc.on('start', function()\n"
              "  orc.settings.options('mounts.target', { { value = 'L1', label = 'Desk' }, { value = 'L2', label = 'Wall' } })\n"
              "  orc.settings.status('mounts.2.status', 'online')\n"
              "  orc.settings.set('title', 'Room')\n"
              "  local ok, e = pcall(orc.settings.set, 'host', '10.0.0.9')\n"
              "  orc.log(ok and 'address set' or ('address refused: ' .. e))\n"
              "  orc.log('palette ' .. #orc.palette() .. ' ' .. string.format('%06X', orc.palette()[2]))\n"
              "  orc.log('modes ' .. tostring(orc.modes) .. ' bank ' .. tostring(orc.bank))\n"
              "end)\n"
              "orc.on('settings', function(k, v) orc.log('changed ' .. k .. ' = ' .. tostring(v)) end)\n"
              "orc.actions.add { id = 'dump', name = 'Dump', run = function()\n"
              "  local m = orc.settings.get('mounts')\n"
              "  orc.log('rows ' .. #m .. ' ip2 ' .. tostring(m[2].ip) .. ' on1 ' .. tostring(m[1].on) .. ' colour3 ' .. tostring(m[3].colour) .. ' target2 ' .. tostring(m[2].target))\n"
              "  orc.log('cell ' .. tostring(orc.settings.get('mounts.2.ip')) .. ' title ' .. orc.settings.get('title'))\n"
              "end }\n");
        EXPECT(r.x->state() == RunState::Running);
        settle(*r.x);
        EXPECT(contains(r.log(), "address refused") && contains(r.log(), "use orc.settings.propose"));
        EXPECT(contains(r.log(), "palette 3 00FF00"));
        EXPECT(contains(r.log(), "modes nil bank nil"));   // not one ORC brings along
        std::string err;
        EXPECT(r.x->setSetting("mounts.2.ip", "192.168.1.50", err));
        EXPECT(r.x->setSetting("mounts.1.on", "1", err));
        EXPECT(!r.x->setSetting("mounts.4.ip", "192.168.1.51", err));   // no row 4
        EXPECT(!r.x->setSetting("mounts.2.nope", "x", err));
        EXPECT(!r.x->setSetting("mounts.2.target", "L9", err) && contains(err, "none of the options"));
        EXPECT(r.x->setSetting("mounts.2.target", "L2", err));
        EXPECT(r.x->setSetting("mounts.3.colour", "2", err));
        EXPECT(!r.x->setSetting("mounts.3.colour", "3", err));            // past the palette
        EXPECT(!r.x->setSetting("pot", "2", err));
        EXPECT(r.x->setSetting("pot", "1", err));
        EXPECT(r.x->pressButton("mounts.3.detect"));
        settle(*r.x);
        EXPECT(contains(r.log(), "detect 3"));
        EXPECT(contains(r.log(), "changed mounts.2.ip = 192.168.1.50"));
        fireAction(r.x->actions()[0]);
        settle(*r.x);
        EXPECT(contains(r.log(), "rows 3 ip2 192.168.1.50 on1 true colour3 2 target2 L2"));
        EXPECT(contains(r.log(), "cell 192.168.1.50 title Room"));
        const auto v = r.x->settingsView();
        EXPECT(v.status.count("mounts.2.status") && v.status.at("mounts.2.status") == "online");
        EXPECT(v.options.count("mounts.target") && v.options.at("mounts.target").size() == 2
               && v.options.at("mounts.target")[0].label == "Desk");
        EXPECT(v.values.count("title") && v.values.at("title") == "\"Room\"");
        setPalette({});
        if (g_fail) std::printf("%s", r.log().c_str());
    }
    {
        Run r("badlist", "orc.settings.schema { { type = 'list', key = 'l', label = 'L', rows = 2, fields = { { type = 'secret', key = 's', label = 'S' } } } }\n");
        EXPECT(r.x->state() == RunState::Failed && contains(r.x->reason(), "a list row has no secret"));
    }
    {
        Run r("badrows", "orc.settings.schema { { type = 'list', key = 'l', label = 'L', rows = 0, fields = { { type = 'text', key = 't', label = 'T' } } } }\n");
        EXPECT(r.x->state() == RunState::Failed && contains(r.x->reason(), "1 to 32 rows"));
    }

    // ── 5. actions and the port ───────────────────────────────────────────────
    {
        Run r("actions",
              "local on = false\n"
              "local count = 0\n"
              "orc.actions.add { id = 'go', name = 'Go', run = function() count = count + 1; orc.log('go ' .. count) end }\n"
              "orc.actions.add { id = 'mute', name = 'Mute', kind = 'toggle', run = function() on = not on end, state = function() return on end }\n"
              "orc.actions.add { id = 'free', name = 'Free', kind = 'toggle', run = function() end }\n");
        const auto& a = r.x->actions();
        EXPECT(a.size() == 3);
        if (a.size() == 3) {
            fireAction(a[0]);
            fireAction(a[0]);
            fireAction(a[1]);
            fireAction(a[2]);
            settle(*r.x);
            EXPECT(contains(r.log(), "go 2"));
            EXPECT(a[1]->on.load());    // from its state function
            EXPECT(a[2]->on.load());    // no state function: it switches itself
            fireAction(a[1]);
            fireAction(a[2]);
            settle(*r.x);
            EXPECT(!a[1]->on.load() && !a[2]->on.load());
            // Stopped: the port is closed, a press goes nowhere.
            auto port = a[0]->port;
            EXPECT(port->alive());
            r.x->stop();
            EXPECT(!port->alive());
            fireAction(a[0]);   // must not crash or reach the closed state
        }
    }
    {
        // A failing state function stops the extension like any other error.
        Run r("statefail",
              "orc.actions.add { id = 't', name = 'T', kind = 'toggle', run = function() end, state = function() error('boom') end }\n");
        EXPECT(r.x->state() == RunState::Failed && contains(r.x->reason(), "state of t"));
    }

    // ── 6. which surface shows which face ─────────────────────────────────────
    {
        std::string id;
        EXPECT(!takeShow(kSurfaceUf8, id));
        requestShow("a.b", kSurfaceUf8 | kSurfaceUf1);
        EXPECT(takeShow(kSurfaceUf8, id) && id == "a.b");
        EXPECT(!takeShow(kSurfaceUf8, id));
        EXPECT(takeShow(kSurfaceUf1, id) && id == "a.b");
        EXPECT(!takeShow(kSurfaceUc1, id));
        setShowing(kSurfaceUf8, "a.b");
        EXPECT(isShowing("a.b") && !isShowing("c.d"));
        setShowing(kSurfaceUf8, "");
        EXPECT(!isShowing("a.b"));
        EXPECT(inputSurface() == 0);
        setInputSurface(kSurfaceUf8);
        EXPECT(inputSurface() == kSurfaceUf8);
        std::thread([] { EXPECT(inputSurface() == 0); }).join();   // per thread
        EXPECT(surfaceBit("uf8") == kSurfaceUf8 && surfaceBit("uc1") == kSurfaceUc1 && surfaceBit("x") == 0);
    }

    // ── 7. the example extension that ships in the source ─────────────────────
    {
        Manifest m;
        std::string err;
        std::ifstream f(std::string(ORC_EXAMPLE_DIR) + "/extension.json");
        std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        EXPECT(parseManifest(text, ORC_VERSION, m, err));
        EXPECT(m.id == "ch.stoersender.example");
    }

    if (g_fail) {
        std::printf("ext_face: %d failed\n", g_fail);
        return 1;
    }
    std::printf("ext_face: all passed\n");
    return 0;
}
