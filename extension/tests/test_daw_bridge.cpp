// ORC's DAW bridge, stage 2 (orc/DawBridge.h, DawServer.h, the DAW face in
// Uf8Faces.cpp; plan .local-docs/orc-daw-bridge-plan.md).
//
// Three parts, none of them needs a device or a DAW:
//   1. the bridge alone: slots, hello, the owner rule, the window, the lines out;
//   2. the socket: a client on loopback says hello, sends a strip, gets a fader;
//   3. the DAW face painted through the real strip painter into Uf8Sim, the UF8
//      in software from the fork, so the name is read back off the "glass".
// Ports: the system picks one (0), never the bridge's 49910.

#include "OrcSock.h"   // ⛔ first: before anything that brings windows.h in

#include "Bindings.h"
#include "BindingsHost.h"
#include "DawBridge.h"
#include "DawPeer.h"
#include "DawHui.h"
#include "DawUf1.h"
#include "DawUc1.h"
#include "UC1Protocol.h"
#include "DawMcu.h"
#include "DawProfileStore.h"
#include "DawServer.h"
#include "Uf8Faces.h"
#include "Uf8Sim.h"
#include "Uf8Strips.h"

#include <chrono>
#include <cstdio>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "TestScratch.h"

namespace daw = orc::daw;
namespace bnd = uf8::bindings;

static int g_fail = 0;
#define EXPECT(cond) do { if (!(cond)) { \
    std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); ++g_fail; } } while (0)

static bool contains(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }
static bool anyContains(const std::vector<std::string>& v, const std::string& part)
{
    for (const auto& s : v) if (contains(s, part)) return true;
    return false;
}

// ── a client on loopback ─────────────────────────────────────────────────────
struct Client {
    orc::sock::sock_t fd = orc::sock::kNone;
    std::string       in;
    bool connect(int port)
    {
        orc::sock::startup();
        fd = ::socket(AF_INET, SOCK_STREAM, 0);
        if (fd == orc::sock::kNone) return false;
        sockaddr_in a{};
        a.sin_family      = AF_INET;
        a.sin_port        = htons(static_cast<std::uint16_t>(port));
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        return ::connect(fd, reinterpret_cast<sockaddr*>(&a), sizeof(a)) == 0;
    }
    void send(const std::string& line)
    {
        const std::string l = line + "\n";
        orc::sock::sendSome(fd, l.data(), l.size());
    }
    // The next line, waiting up to `ms`; "" if none came.
    std::string next(int ms = 2000)
    {
        const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
        for (;;) {
            if (const auto nl = in.find('\n'); nl != std::string::npos) {
                std::string l = in.substr(0, nl);
                in.erase(0, nl + 1);
                return l;
            }
            if (std::chrono::steady_clock::now() > end) return {};
            std::vector<pollfd> p{ pollfd{ fd, POLLIN, 0 } };
            if (orc::sock::pollAll(p, 20) > 0 && (p[0].revents & POLLIN)) {
                char b[4096];
                const long n = orc::sock::recvSome(fd, b, sizeof(b));
                if (n <= 0) return {};
                in.append(b, static_cast<std::size_t>(n));
            }
        }
    }
    void close() { if (fd != orc::sock::kNone) orc::sock::closeSock(fd); fd = orc::sock::kNone; }
};

template <class F> static bool waitFor(F f, int ms = 2000)
{
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    while (std::chrono::steady_clock::now() < end) {
        if (f()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return f();
}

int main()
{
    auto& br = daw::bridge();

    // ── 1. the bridge alone ──────────────────────────────────────────────────
    {
        br.reset();
        EXPECT(!br.anyConnected());

        // Nothing before hello.
        auto r = br.line(-1, "{\"ev\":\"ch\",\"strip\":0,\"name\":\"Kick\"}");
        EXPECT(r.slot == -1 && anyContains(r.reply, "say hello first"));
        r = br.line(-1, "not json");
        EXPECT(anyContains(r.reply, "\"ev\":\"error\""));
        r = br.line(-1, "{\"ev\":\"ping\"}");
        EXPECT(anyContains(r.reply, "\"ev\":\"pong\""));

        // A client that names no fields owns them all; the first slot is free.
        r = br.line(-1, "{\"ev\":\"hello\",\"proto\":1,\"daw\":\"Sim\",\"ver\":\"1.0\"}");
        EXPECT(r.slot == 0 && !r.close);
        EXPECT(anyContains(r.reply, "\"ev\":\"hello\"") && anyContains(r.reply, "\"slot\":1"));
        EXPECT(br.connected(0) && br.active() == 0);
        const int a = r.slot;
        br.line(a, "{\"ev\":\"ch\",\"strip\":0,\"name\":\"Kick\",\"rgb\":\"C8321E\",\"fader\":0.71,"
                   "\"ft\":\"-3.2\",\"pan\":0.25,\"pt\":\"25L\",\"mute\":false,\"solo\":true}");
        br.line(a, "{\"ev\":\"m\",\"v\":[-6,-12]}");
        daw::Slot s = br.snapshot(a);
        EXPECT(s.daw == "Sim" && s.ver == "1.0" && s.owns == daw::kAllFields);
        EXPECT(s.ch[0].present && s.ch[0].name == "Kick" && s.ch[0].hasRgb && s.ch[0].rgb == 0xC8321Eu);
        EXPECT(s.ch[0].fader > 0.709 && s.ch[0].fader < 0.711 && s.ch[0].faderText == "-3.2");
        EXPECT(s.ch[0].pan == 0.25 && s.ch[0].panText == "25L" && s.ch[0].solo && !s.ch[0].mute);
        EXPECT(s.ch[0].meterL == -6.0 && s.ch[0].meterR == -12.0);
        EXPECT(!s.ch[1].present);

        // A second client asks for slot 3 and owns only names and meters.
        r = br.line(-1, "{\"ev\":\"hello\",\"daw\":\"Names\",\"slot\":3,\"owns\":[\"name\",\"meter\"]}");
        EXPECT(r.slot == 2);
        const int b = r.slot;
        br.line(b, "{\"ev\":\"ch\",\"strip\":1,\"name\":\"Snare\",\"fader\":0.5}");
        s = br.snapshot(b);
        EXPECT(s.ch[1].name == "Snare" && s.ch[1].fader == 0.0);   // the fader is not its own
        EXPECT(s.dropped == 1 && contains(s.lastError, "fader"));
        EXPECT(br.active() == 0);                                   // the first stays on the UF8

        // A third takes the free one, a fourth is turned away.
        r = br.line(-1, "{\"ev\":\"hello\",\"daw\":\"Third\",\"slot\":3}");   // 3 is taken: the free one
        EXPECT(r.slot == 1);
        r = br.line(-1, "{\"ev\":\"hello\",\"daw\":\"Fourth\"}");
        EXPECT(r.slot == -1 && r.close && anyContains(r.reply, "all three"));
        r = br.line(-1, "{\"ev\":\"hello\",\"proto\":2}");
        EXPECT(r.close && anyContains(r.reply, "proto"));

        // The surface's input reaches the client that owns the field, and only it.
        br.setFader(0, 0.4);
        br.setPan(0, 0.5);
        br.touch(0, true);
        br.key(0, daw::Field::Mute);
        auto out = br.takeOutgoing(a);
        EXPECT(anyContains(out, "{\"ev\":\"set\",\"strip\":0,\"f\":\"fader\",\"v\":0.4}"));
        EXPECT(anyContains(out, "\"f\":\"pan\",\"v\":0.5"));
        EXPECT(anyContains(out, "{\"ev\":\"touch\",\"strip\":0,\"on\":true}"));
        EXPECT(anyContains(out, "{\"ev\":\"key\",\"strip\":0,\"k\":\"mute\"}"));
        EXPECT(br.snapshot(a).ch[0].mute);              // the lamp follows at once
        EXPECT(br.takeOutgoing(a).empty());             // taken once

        EXPECT(br.select(2) && br.active() == 2);
        br.setFader(1, 0.9);                            // slot 3 does not own faders
        EXPECT(br.takeOutgoing(2).empty() && br.snapshot(2).ch[1].fader == 0.0);
        EXPECT(!br.select(-1) && br.active() == 2);

        // The window: ORC decides, clamped to what the DAW has.
        EXPECT(br.select(0));
        br.line(a, "{\"ev\":\"total\",\"n\":20}");
        br.moveWindow(+8);
        EXPECT(br.snapshot(a).first == 8 && !br.snapshot(a).ch[0].present);   // old strips gone
        br.moveWindow(+8);
        EXPECT(br.snapshot(a).first == 12);                                  // 20 - 8
        br.moveWindow(+8);
        out = br.takeOutgoing(a);
        EXPECT(out.size() == 2 && anyContains(out, "\"first\":8") && anyContains(out, "\"first\":12"));
        br.moveWindow(-100);
        EXPECT(br.snapshot(a).first == 0);

        // Cycle: to the next connected slot.
        EXPECT(br.cycle() && br.active() == 1);
        EXPECT(br.cycle() && br.active() == 2);
        EXPECT(br.cycle() && br.active() == 0);

        // The active slot goes: the next connected one takes the UF8.
        br.detach(0);
        EXPECT(!br.connected(0) && br.active() == 1);
        br.detach(1);
        br.detach(2);
        EXPECT(!br.anyConnected());

        // ASCII only out, \u for the rest.
        EXPECT(daw::jsonString("Gr\xC3\xBC\xC3\x9F" "e") == "\"Gr\\u00fc\\u00dfe\"");
        EXPECT(daw::jsonString("\xF0\x9F\x8E\xB8") == "\"\\ud83c\\udfb8\"");
        EXPECT(daw::jsonString("a\"b\\c\n") == "\"a\\\"b\\\\c\\n\"");
        EXPECT(daw::jsonString("\xC3") == "\"\\ufffd\"");
    }

    // ── 2. the socket ────────────────────────────────────────────────────────
    {
        br.reset();
        daw::Server srv;
        std::string err;
        EXPECT(srv.start(0, err) && err.empty() && srv.port() > 0);
        Client c;
        EXPECT(c.connect(srv.port()));
        c.send("{\"ev\":\"hello\",\"proto\":1,\"daw\":\"Sim\"}");
        const std::string hello = c.next();
        EXPECT(contains(hello, "\"ev\":\"hello\"") && contains(hello, "\"app\":\"ORC\""));
        c.send("{\"ev\":\"ch\",\"strip\":0,\"name\":\"Kick\",\"fader\":0.5}");
        EXPECT(waitFor([&] { return br.snapshot(0).ch[0].name == "Kick"; }));
        br.setFader(0, 0.75);
        EXPECT(contains(c.next(), "\"f\":\"fader\",\"v\":0.75"));
        c.send("{\"ev\":\"bogus\"}");
        EXPECT(contains(c.next(), "unknown ev"));
        // Two lines in one write, and a line split over two.
        c.send("{\"ev\":\"ping\"}\n{\"ev\":\"ping\"}");
        EXPECT(contains(c.next(), "pong") && contains(c.next(), "pong"));
        const std::string half = "{\"ev\":\"ch\",\"strip\":1,";
        orc::sock::sendSome(c.fd, half.data(), half.size());
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
        c.send("\"name\":\"Snare\"}");
        EXPECT(waitFor([&] { return br.snapshot(0).ch[1].name == "Snare"; }));
        // Gone: the slot empties.
        c.close();
        EXPECT(waitFor([&] { return !br.connected(0); }));
        // A second server on the same port is refused, and says so.
        daw::Server two;
        EXPECT(!two.start(srv.port(), err) && !err.empty());
        srv.stop();
        EXPECT(!srv.running());
    }

    // ── 2a. orc.daw's side (plan 19, F2/F3): "ext" lines, sendExt, the counter, JSON ──
    {
        struct FakeExt final : daw::ExtRouter {
            std::vector<std::string> got;
            bool message(const std::string& id, int slot, const std::string& json) override
            {
                if (id != "ch.test.pin") return false;
                got.push_back(std::to_string(slot) + " " + json);
                return true;
            }
        } er;
        br.reset();
        auto r = br.line(-1, "{\"ev\":\"hello\",\"daw\":\"Sim\"}");
        const int a = r.slot;
        // Without a router every ext line is refused.
        r = br.line(a, "{\"ev\":\"ext\",\"ext\":\"ch.test.pin\",\"data\":1}");
        EXPECT(anyContains(r.reply, "no running extension ch.test.pin"));
        daw::setExtRouter(&er);
        r = br.line(a, "{\"ev\":\"ext\",\"ext\":\"ch.test.pin\",\"data\":{\"markers\":[{\"n\":\"Verse\",\"t\":12.5}],\"on\":true,\"x\":null}}");
        EXPECT(r.reply.empty() && er.got.size() == 1);
        EXPECT(er.got.size() == 1 && er.got[0] == "0 {\"markers\":[{\"n\":\"Verse\",\"t\":12.5}],\"on\":true,\"x\":null}");
        r = br.line(a, "{\"ev\":\"ext\",\"ext\":\"ch.test.other\",\"data\":1}");
        EXPECT(anyContains(r.reply, "no running extension ch.test.other"));
        daw::setExtRouter(nullptr);
        // And back: one ext line to the client.
        EXPECT(br.sendExt(a, "ch.test.pin", "{\"go\":2}") && !br.sendExt(1, "ch.test.pin", "1"));
        const auto out = br.takeOutgoing(a);
        EXPECT(anyContains(out, "{\"ev\":\"ext\",\"ext\":\"ch.test.pin\",\"data\":{\"go\":2}}"));
        // The counter moves for a strip, not for the meters.
        const auto g0 = br.generation();
        br.line(a, "{\"ev\":\"m\",\"v\":[-6,-6]}");
        EXPECT(br.generation() == g0);
        br.line(a, "{\"ev\":\"ch\",\"strip\":2,\"name\":\"Bass\",\"rgb\":\"00FF00\"}");
        EXPECT(br.generation() > g0);
        // What orc.daw.slot and .slots read: strips and slots from 1.
        const std::string one = daw::slotJson(br, a);
        EXPECT(contains(one, "\"slot\":1") && contains(one, "\"name\":\"Bass\"") && contains(one, "\"colour\":\"00FF00\""));
        EXPECT(daw::slotJson(br, 1).empty());
        EXPECT(contains(daw::slotsJson(br), "{\"slot\":1,\"connected\":true,\"active\":true,\"daw\":\"Sim\""));
        // What orc.daw's hands do: the same as a hand on the UF8.
        EXPECT(daw::act(br, "fader", 2, 0.25, "") && br.snapshot(a).ch[2].fader == 0.25);
        EXPECT(daw::act(br, "key", 2, 0, "mute") && !daw::act(br, "key", 2, 0, "nope") && !daw::act(br, "fly", 0, 0, ""));
        br.reset();
        EXPECT(!daw::act(br, "fader", 0, 0.5, ""));   // no DAW: nothing
    }

    // ── 2b. extensions' app parts on the same socket (extensions plan, 3.8) ──
    {
        struct FakeRouter final : daw::PeerRouter {
            std::mutex mu;
            std::vector<std::string> events, out;
            std::uint64_t conn = 0;
            bool accepts(const std::string& id) override { return id == "ch.test.lights"; }
            void connected(const std::string& id, std::uint64_t c, const std::string& ver) override
            {
                std::lock_guard<std::mutex> lk(mu);
                conn = c;
                events.push_back("connect " + id + " " + ver);
            }
            void line(const std::string& id, std::uint64_t c, const std::string& text) override
            {
                std::lock_guard<std::mutex> lk(mu);
                events.push_back("line " + id + " " + std::to_string(c == conn) + " " + text);
            }
            void disconnected(const std::string& id, std::uint64_t c) override
            {
                std::lock_guard<std::mutex> lk(mu);
                events.push_back("gone " + id + " " + std::to_string(c == conn));
            }
            std::vector<std::string> takeOutgoing(const std::string&, std::uint64_t c) override
            {
                std::lock_guard<std::mutex> lk(mu);
                std::vector<std::string> v;
                if (c == conn) v.swap(out);
                return v;
            }
            bool saw(const std::string& e)
            {
                std::lock_guard<std::mutex> lk(mu);
                for (const auto& x : events) if (x == e) return true;
                return false;
            }
        } router;
        br.reset();
        daw::setPeerRouter(&router);
        daw::Server srv;
        std::string err;
        EXPECT(srv.start(0, err));

        // An app part: no slot, its lines go to the extension and back.
        Client a;
        EXPECT(a.connect(srv.port()));
        a.send("{\"ev\":\"hello\",\"proto\":1,\"ext\":\"ch.test.lights\",\"ver\":\"0.3\"}");
        EXPECT(contains(a.next(), "\"ext\":\"ch.test.lights\""));
        EXPECT(waitFor([&] { return router.saw("connect ch.test.lights 0.3"); }));
        EXPECT(!br.anyConnected());                       // LP2: no DAW slot taken
        a.send("{\"ev\":\"level\",\"v\":0.5}");
        EXPECT(waitFor([&] { return router.saw("line ch.test.lights 1 {\"ev\":\"level\",\"v\":0.5}"); }));
        { std::lock_guard<std::mutex> lk(router.mu); router.out.push_back("{\"ev\":\"scene\",\"n\":2}"); }
        EXPECT(contains(a.next(), "\"scene\""));

        // A newer one replaces it; the old one hears why and is closed.
        Client b;
        EXPECT(b.connect(srv.port()));
        b.send("{\"ev\":\"hello\",\"proto\":1,\"ext\":\"ch.test.lights\",\"ver\":\"0.4\"}");
        EXPECT(contains(b.next(), "\"ext\""));
        EXPECT(contains(a.next(), "another app part"));
        EXPECT(waitFor([&] { return router.saw("connect ch.test.lights 0.4"); }));
        EXPECT(waitFor([&] { return router.saw("gone ch.test.lights 0"); }));   // the old one, not current

        // An id nobody takes: refused and closed.
        Client c;
        EXPECT(c.connect(srv.port()));
        c.send("{\"ev\":\"hello\",\"proto\":1,\"ext\":\"ch.test.nobody\"}");
        EXPECT(contains(c.next(), "no running extension"));

        // LP1: the socket runs for extensions alone; a DAW is refused.
        br.setSlotsOpen(false);
        Client d;
        EXPECT(d.connect(srv.port()));
        d.send("{\"ev\":\"hello\",\"proto\":1,\"daw\":\"Sim\"}");
        EXPECT(contains(d.next(), "the DAW bridge is off"));
        EXPECT(!br.anyConnected());
        br.setSlotsOpen(true);

        b.close();
        EXPECT(waitFor([&] { return router.saw("gone ch.test.lights 1"); }));
        srv.stop();
        daw::setPeerRouter(nullptr);
        br.reset();
    }

    // ── 3. the DAW face, on the glass ────────────────────────────────────────
    {
        const std::string dir = testscratch::makeDir("rs_dawbridge");
        bnd::Host h;
        h.configDir  = [dir] { return dir; };
        h.configFile = [] { return std::string("orc.json"); };
        bnd::setHost(std::move(h));
        bnd::load();

        br.reset();
        const int a = br.line(-1, "{\"ev\":\"hello\",\"daw\":\"Cubase\"}").slot;
        br.line(a, "{\"ev\":\"total\",\"n\":16}");
        br.line(a, "{\"ev\":\"ch\",\"strip\":0,\"name\":\"Kick In\",\"rgb\":\"C8321E\",\"fader\":0.5,"
                   "\"ft\":\"-6.0\",\"pan\":0.5,\"pt\":\"C\",\"sel\":true,\"solo\":true}");
        br.line(a, "{\"ev\":\"m\",\"v\":[0,0]}");

        reasixty::rme::input::State in;
        std::atomic<int>  scBank{0};
        reasixty::rme::uf8side::Side side;
        std::atomic<bool> flip{false}, fine{false};
        orc::Uf8FaceCtx ctx{ in, scBank, side, flip, fine,
                             [] { return false; }, [] { return std::int64_t(0); }, 0.25 };
        auto face = orc::makeDawFace(ctx);

        orc::Uf8FaceFrame fr;
        face->frame(fr);
        EXPECT(fr.views[0].upper == "Kick In" && fr.views[0].csType == "Cubase");
        EXPECT(fr.views[0].chanNum == "1" && fr.views[0].faderText == "-6.0");
        EXPECT(fr.views[0].ringMode == 0x01 && fr.views[0].drive && fr.views[0].sel && fr.views[0].solo);
        EXPECT(fr.colour[0] != 0 && fr.vu[0] > 0 && fr.vu[1] > 0);
        EXPECT(fr.views[1].ringMode == 0x03 && fr.views[1].upper.empty());   // nothing sent: dark

        // Through the strip painter the surface uses, into the UF8 in software.
        uf8sim::Uf8 sim;
        std::string cUpper[8], cCs[8], cChan[8], cFt[8], cFu[8], cVl[8], cSl[8];
        std::int32_t cTop[8]; std::int8_t cSel[8], cCut[8], cSolo[8]; std::uint16_t cPb[8];
        for (int s = 0; s < 8; ++s) {
            cUpper[s] = cCs[s] = cChan[s] = cFt[s] = cFu[s] = cVl[s] = cSl[s] = std::string(1, '\x01');
            cTop[s] = -1; cSel[s] = cCut[s] = cSolo[s] = -1; cPb[s] = 0xFFFF;
            bool engaged = false;
            uf8strips::paintStrip(
                uf8strips::Cells{ cUpper[s], cCs[s], cChan[s], cFt[s], cFu[s], cVl[s], cSl[s],
                                  cTop[s], cSel[s], cCut[s], cSolo[s], cPb[s] },
                fr.views[static_cast<size_t>(s)], static_cast<std::uint8_t>(s), false, engaged,
                [&sim](std::vector<std::uint8_t> f) { sim.feed(f); },
                [&sim](uf8::LedColourFrames f) { sim.feed(f.ff38); sim.feed(f.ff39); sim.feed(f.legacy); });
        }
        EXPECT(sim.badChecksum == 0);
        EXPECT(sim.upper[0] == "Kick In");
        EXPECT(sim.solo(0) == uf8sim::Lamp::On);
        EXPECT(sim.motorPb[0] >= 0);
        if (g_fail) std::printf("%s", sim.render().c_str());

        // The UF8's input goes to the DAW.
        face->faderTouched(0);
        face->faderMoved(0, 0.8);
        face->faderReleased(0);
        face->vpot(0, +10);
        face->button(0x21);       // strip 1's keys: SOLO 0x20, CUT 0x21, SEL 0x22
        face->button(0x79);       // BANK ▸
        auto out = br.takeOutgoing(a);
        EXPECT(anyContains(out, "\"ev\":\"touch\",\"strip\":0,\"on\":true"));
        EXPECT(anyContains(out, "\"f\":\"fader\",\"v\":0.8"));
        EXPECT(anyContains(out, "\"ev\":\"touch\",\"strip\":0,\"on\":false"));
        EXPECT(anyContains(out, "\"f\":\"pan\",\"v\":0.6"));       // 10 detents, 1 % each
        EXPECT(anyContains(out, "\"k\":\"mute\""));
        EXPECT(anyContains(out, "\"ev\":\"window\",\"first\":8"));

        orc::Uf8FaceLamps l;
        face->lamps(l);
        EXPECT(l.bank.left && !l.bank.right);                       // 8 of 16: at the end
        EXPECT(!l.panOffered && face->bankKeyLamp(0) == 0);

        // Builtins: slot 2 is not connected, slot 1 is and asks for the UF8.
        daw::registerBuiltins();
        EXPECT(bnd::builtinRegistered("daw_slot_1") && bnd::builtinRegistered("daw_slot_cycle"));
        EXPECT(std::string(bnd::builtinCategory("daw_slot_2")) == "DAW");
        (void)br.takeShowRequest();
        bnd::invokeBuiltin("daw_slot_2", 0);
        EXPECT(br.active() == 0 && !br.takeShowRequest());
        bnd::invokeBuiltin("daw_slot_1", 0);
        EXPECT(br.active() == 0 && br.takeShowRequest());
        br.reset();
    }

    // ── 4. MCU on a slot (stage 3, DawMcu.h): MCU in, the model, MCU out ─────
    {
        auto& br = daw::bridge();
        br.reset();
        using B = mcu::Bytes;
        auto feed = [](daw::McuClient& c, const B& b, int64_t t) { return c.fromDaw(b.data(), b.size(), t); };
        auto has = [](const std::vector<B>& v, const B& b) {
            for (const auto& x : v) if (x == b) return true;
            return false;
        };
        daw::McuClient mc(0, "Logic");
        EXPECT(mc.slot() < 0);

        // Logic's scan (M2): queries for five models. Only the Mackie Control
        // (0x14) is answered, and a query for another one takes no slot.
        EXPECT(feed(mc, B{0xF0, 0x00, 0x00, 0x66, 0x10, 0x00, 0xF7}, 900).empty());
        EXPECT(feed(mc, B{0xF0, 0x00, 0x00, 0x66, 0x15, 0x13, 0x00, 0xF7}, 900).empty());
        EXPECT(mc.slot() < 0 && !br.connected(0));

        // The device query is answered and takes the slot.
        const auto rep = feed(mc, B{0xF0, 0x00, 0x00, 0x66, 0x14, 0x00, 0xF7}, 1000);
        EXPECT(!rep.empty() && rep[0].size() > 6 && rep[0][5] == 0x01);
        EXPECT(mc.slot() == 0 && br.connected(0));
        daw::Slot s = br.snapshot(0);
        EXPECT(s.daw == "Logic" && s.dawBanks);

        // Name from the LCD, fader, mute, pan ring, play lamp.
        feed(mc, B{0xF0, 0x00, 0x00, 0x66, 0x14, 0x12, 0x00, 'K', 'i', 'c', 'k', ' ', ' ', ' ', 0xF7}, 1010);
        feed(mc, B{0xE0, 0x00, 0x40}, 1020);                        // 8192
        feed(mc, B{0x90, 0x10, 0x7F}, 1030);                        // mute, strip 1
        feed(mc, B{0xB0, 0x30, 0x0B}, 1040);                        // dot at the right end
        feed(mc, B{0x90, 0x5E, 0x7F}, 1050);                        // play
        feed(mc, B{0xD0, 0x0C}, 1060);                              // strip 1 at the top
        // Colours, X-Touch style (SysEx 0x72), as Logic sent them on 04.12.2026.
        feed(mc, B{0xF0, 0x00, 0x00, 0x66, 0x14, 0x72, 0x04, 0x05, 0x04, 0x07, 0x07, 0x07, 0x07, 0x07, 0xF7}, 1065);
        s = br.snapshot(0);
        EXPECT(s.ch[0].hasRgb && s.ch[0].rgb == 0x0000FFu);
        EXPECT(!s.ch[1].hasRgb);                                    // no name, no colour
        EXPECT(s.ch[0].name == "Kick");
        EXPECT(s.ch[0].fader > 0.49 && s.ch[0].fader < 0.51);
        EXPECT(s.ch[0].mute && !s.ch[0].solo);
        EXPECT(s.ch[0].pan > 0.99);
        EXPECT(s.play && !s.rec);
        (void)mc.tick(1070);
        EXPECT(br.snapshot(0).ch[0].meterL > -1.0);

        // The UF8 into MCU.
        EXPECT(br.select(0));
        br.setFader(0, 1.0);
        br.key(0, daw::Field::Mute);
        br.touch(1, true);
        br.setPan(0, 0.9);                                          // ten steps left of 1.0
        br.moveWindow(+8);
        br.moveWindow(-1);
        br.runAction("mcu:0x5E");
        const auto out = mc.tick(1200);
        EXPECT(has(out, B{0xE0, 0x7F, 0x7F}));
        EXPECT(has(out, B{0x90, 0x10, 0x7F}) && has(out, B{0x90, 0x10, 0x00}));
        EXPECT(has(out, B{0x90, 0x69, 0x7F}));                      // touch, strip 2
        EXPECT(has(out, B{0xB0, 0x10, 0x4A}));                      // V-Pot 1, -10
        EXPECT(has(out, B{0x90, 0x2F, 0x7F}));                      // BANK right
        EXPECT(has(out, B{0x90, 0x30, 0x7F}));                      // CHANNEL left
        EXPECT(has(out, B{0x90, 0x5E, 0x7F}));                      // the profile's PLAY
        EXPECT(br.snapshot(0).first == 0);                          // the DAW moves, not ORC

        // A hand on the strip: Logic writes "Lautstaerke" over the name row, into
        // the next cell too. Strip 1 was just moved, strip 2 is still touched:
        // both keep their names. After the hand, a new write is a name again.
        auto lcd = [](int off, const std::string& t) {
            B b{0xF0, 0x00, 0x00, 0x66, 0x14, 0x12, static_cast<uint8_t>(off)};
            b.insert(b.end(), t.begin(), t.end());
            b.push_back(0xF7);
            return b;
        };
        feed(mc, lcd(0, "Lautstaerke"), 1250);
        s = br.snapshot(0);
        EXPECT(s.ch[0].name == "Kick" && s.ch[1].name.empty());
        br.touch(1, false);
        (void)mc.tick(1300);
        feed(mc, lcd(0, "Kick   Snare  "), 3000);
        s = br.snapshot(0);
        EXPECT(s.ch[0].name == "Kick" && s.ch[1].name == "Snare");
        EXPECT(s.ch[1].hasRgb && s.ch[1].rgb == 0xFF00FFu);         // a name: its colour now
        EXPECT(daw::rgbOfColour(0).empty() && daw::rgbOfColour(7) == "FFFFFF" && daw::rgbOfColour(9).empty());

        // ⇨ THE LOGIC PROFILE ON THE UF8 (E2): the face sends the profile's MCU
        // keys, held and let go, and lights the global keys from the DAW's lamps.
        {
            (void)mc.tick(3100);                                    // drain
            reasixty::rme::input::State in;
            std::atomic<int>  scBank{0};
            reasixty::rme::uf8side::Side side;
            std::atomic<bool> flip{false}, fine{false};
            orc::Uf8FaceCtx ctx{ in, scBank, side, flip, fine,
                                 [] { return false; }, [] { return std::int64_t(0); }, 0.25 };
            auto face = orc::makeDawFace(ctx);
            namespace k = mcu::uf8key;
            EXPECT(face->key(k::Flip, true) && face->key(k::Flip, false));
            EXPECT(!face->key(k::Layer1, true) && !face->key(k::Btn360, true));   // ORC's, not the profile's
            face->softKey(3, true);                                 // V-POT bank, key 4: TRACK
            face->softKey(3, false);
            EXPECT(face->key(k::VPotBank + 1, true));               // bank 1: transport
            face->softKey(3, true);                                 // PLAY
            EXPECT(face->key(k::Rec, true));                        // SEL arms now
            EXPECT(face->key(k::StripFirst + 2, true));             // SEL of strip 1
            EXPECT(face->channelTurn(+2));                          // CHANNEL: two tracks right
            EXPECT(face->key(k::Nav, true) && face->channelTurn(-1));   // NAV: the jog
            EXPECT(face->key(k::Fine, true));                       // Cmd/Alt held
            const auto o = mc.tick(3200);
            EXPECT(has(o, B{0x90, 0x32, 0x7F}) && has(o, B{0x90, 0x32, 0x00}));   // FLIP, both edges
            EXPECT(has(o, B{0x90, 0x28, 0x7F}) && has(o, B{0x90, 0x28, 0x00}));   // TRACK
            EXPECT(has(o, B{0x90, 0x5E, 0x7F}) && !has(o, B{0x90, 0x5E, 0x00}));  // PLAY, still held
            EXPECT(has(o, B{0x90, 0x00, 0x7F}));                    // strip 1 armed (REC note)
            EXPECT(has(o, B{0x90, 0x31, 0x7F}));                    // CHANNEL right
            EXPECT(has(o, B{0xB0, 0x3C, 0x41}));                    // jog one to the left
            EXPECT(has(o, B{0x90, 0x49, 0x7F}));                    // Alt
            // Lamps: READ lit by Logic; NAV and REC are the face's own.
            feed(mc, B{0x90, 0x4A, 0x7F}, 3300);
            orc::Uf8FaceLamps l;
            face->lamps(l);
            EXPECT(l.key[k::AutoRead] == 2 && l.key[k::AutoWrite] == 1 && l.key[k::AutoOff] == 0);
            EXPECT(l.key[k::Nav] == 2 && l.key[k::Rec] == 2 && l.key[k::Norm] == 1);
            EXPECT(face->bankKeyLamp(1) == 2 && face->bankKeyLamp(0) == 1);
            orc::Uf8FaceFrame fr;
            face->frame(fr);
            EXPECT(fr.views[3].slotLabel == "PLAY" && fr.views[0].slotLabel == "REW");
            EXPECT(daw::findProfile("Logic") && !daw::findProfile("Cubase"));
        }

        // A second MCU port asks for slot 1 too and gets the next free one.
        daw::McuClient mc2(0, "Studio Pro");
        feed(mc2, B{0x90, 0x5E, 0x00}, 1300);
        EXPECT(mc2.slot() == 1 && br.connected(1));

        // Offline: the slot empties.
        feed(mc, B{0xF0, 0x00, 0x00, 0x66, 0x14, 0x0F, 0xF7}, 1400);
        EXPECT(mc.slot() < 0 && !br.connected(0));
        mc2.close();
        EXPECT(!br.connected(1));
        EXPECT(daw::panOfRing(0x00) < 0.0 && daw::panOfRing(0x16) > 0.49 && daw::panOfRing(0x16) < 0.51);
        br.reset();
    }

    // ── 4b. HUI on a slot (stage 4, DawHui.h): the ping, HUI in, HUI out ──────
    {
        auto& br = daw::bridge();
        br.reset();
        using B = mcu::Bytes;
        auto feed = [](daw::DawClient& c, const B& b, int64_t t) { return c.fromDaw(b.data(), b.size(), t); };
        auto has = [](const std::vector<B>& v, const B& b) {
            for (const auto& x : v) if (x == b) return true;
            return false;
        };
        auto hc = daw::makeClient("hui", 0, "Pro Tools");
        EXPECT(dynamic_cast<daw::HuiClient*>(hc.get()) && dynamic_cast<daw::McuClient*>(daw::makeClient("mcu", 0, "x").get()));
        EXPECT(hc->slot() < 0);
        // Nothing before the ping: an LED takes no slot.
        EXPECT(feed(*hc, B{0xB0, 0x0C, 0x00, 0xB0, 0x2C, 0x42}, 900).empty());
        EXPECT(hc->slot() < 0 && !br.connected(0));
        // The ping is answered and takes the slot.
        const auto rep = feed(*hc, B{0x90, 0x00, 0x00}, 1000);
        EXPECT(rep.size() == 1 && rep[0] == (B{0x90, 0x00, 0x7F}));
        EXPECT(hc->slot() == 0 && br.connected(0));
        daw::Slot s = br.snapshot(0);
        EXPECT(s.daw == "Pro Tools" && s.dawBanks && s.dialect == "hui");

        // Name, fader, the mute lit before the ping, solo, pan ring, play, meters.
        feed(*hc, B{0xF0, 0x00, 0x00, 0x66, 0x05, 0x00, 0x10, 0x00, 'K', 'i', 'c', 'k', 0xF7}, 1010);
        feed(*hc, B{0xB0, 0x00, 0x40, 0xB0, 0x20, 0x00}, 1020);    // 8192
        feed(*hc, B{0xB0, 0x0C, 0x01, 0xB0, 0x2C, 0x43}, 1030);    // strip 2 solo
        feed(*hc, B{0xB0, 0x10, 0x0B}, 1040);                      // strip 1: dot at the right end
        feed(*hc, B{0xB0, 0x0C, 0x0E, 0xB0, 0x2C, 0x44}, 1050);    // play
        feed(*hc, B{0xA0, 0x00, 0x0C, 0xA0, 0x00, 0x15}, 1060);    // strip 1: L clip, R -20
        s = br.snapshot(0);
        EXPECT(s.ch[0].name == "Kick" && !s.ch[0].hasRgb);
        EXPECT(s.ch[0].fader > 0.49 && s.ch[0].fader < 0.51);
        EXPECT(s.ch[0].mute && !s.ch[0].solo);
        EXPECT(s.ch[1].solo);
        EXPECT(s.ch[0].pan > 0.99);
        EXPECT(s.play && !s.rec);
        (void)hc->tick(1070);
        s = br.snapshot(0);
        EXPECT(s.ch[0].meterL > -1.0 && s.ch[0].meterR < -19.0 && s.ch[0].meterR > -21.0);
        // A send assignment lit: the ring shows the send, not the pan.
        feed(*hc, B{0xB0, 0x0C, 0x0B, 0xB0, 0x2C, 0x47, 0xB0, 0x10, 0x01}, 1080);
        EXPECT(br.snapshot(0).ch[0].pan > 0.99);

        // The UF8 into HUI.
        EXPECT(br.select(0));
        br.setFader(0, 1.0);
        br.key(0, daw::Field::Mute);
        br.touch(1, true);
        br.setPan(0, 0.9);                                          // ten steps left of 1.0
        br.moveWindow(+8);
        br.moveWindow(-1);
        br.runAction("hui:0E.4");
        const auto out = hc->tick(1200);
        EXPECT(has(out, B{0xB0, 0x00, 0x7F}) && has(out, B{0xB0, 0x20, 0x7F}));   // fader 1 at the top
        EXPECT(has(out, B{0xB0, 0x0F, 0x00}) && has(out, B{0xB0, 0x2F, 0x42}) && has(out, B{0xB0, 0x2F, 0x02}));
        EXPECT(has(out, B{0xB0, 0x0F, 0x01}) && has(out, B{0xB0, 0x2F, 0x40}));   // touch, strip 2
        EXPECT(has(out, B{0xB0, 0x40, 0x0A}));                      // V-Pot 1, -10
        EXPECT(has(out, B{0xB0, 0x0F, 0x0A}) && has(out, B{0xB0, 0x2F, 0x43}));   // BANK right
        EXPECT(has(out, B{0xB0, 0x2F, 0x40}));                      // CHANNEL left (zone 0A port 0)
        EXPECT(has(out, B{0xB0, 0x0F, 0x0E}) && has(out, B{0xB0, 0x2F, 0x44}));   // the profile's PLAY
        EXPECT(br.snapshot(0).first == 0);                          // the DAW moves, not ORC

        // ⇨ THE PRO TOOLS PROFILE ON THE UF8 (H4): the face sends its HUI keys as
        // zone/port pairs, held and let go, and lights them from the DAW's lamps.
        {
            (void)hc->tick(1250);                                   // drain
            const auto pt = daw::findProfile("Pro Tools");
            EXPECT(pt && pt->dialect == "hui" && pt->app == "com.avid.ProTools");
            EXPECT(daw::findProfile("HUI") && daw::findProfile("HUI")->dialect == "hui");
            EXPECT(daw::findProfile("Logic")->dialect == "mcu");
            reasixty::rme::input::State in;
            std::atomic<int>  scBank{0};
            reasixty::rme::uf8side::Side side;
            std::atomic<bool> flip{false}, fine{false};
            orc::Uf8FaceCtx ctx{ in, scBank, side, flip, fine,
                                 [] { return false; }, [] { return std::int64_t(0); }, 0.25 };
            auto face = orc::makeDawFace(ctx);
            namespace k = mcu::uf8key;
            EXPECT(face->key(k::VPotBank + 1, true));               // bank 1: transport
            face->softKey(3, true);                                 // PLAY, held
            EXPECT(face->key(k::Pan, true) && face->key(k::Pan, false));
            EXPECT(face->key(k::AutoWrite, true));
            const auto o = hc->tick(1260);
            EXPECT(has(o, B{0xB0, 0x0F, 0x0E}) && has(o, B{0xB0, 0x2F, 0x44}) && !has(o, B{0xB0, 0x2F, 0x04}));
            EXPECT(has(o, B{0xB0, 0x0F, 0x0B}) && has(o, B{0xB0, 0x2F, 0x42}) && has(o, B{0xB0, 0x2F, 0x02}));
            EXPECT(has(o, B{0xB0, 0x0F, 0x18}) && has(o, B{0xB0, 0x2F, 0x44}));
            // WRITE lit by Pro Tools (zone 18 port 4).
            feed(*hc, B{0x90, 0x00, 0x00, 0xB0, 0x0C, 0x18, 0xB0, 0x2C, 0x44}, 1270);
            orc::Uf8FaceLamps l;
            face->lamps(l);
            EXPECT(l.key[k::AutoWrite] == 2 && l.key[k::AutoRead] == 1);
            orc::Uf8FaceFrame fr;
            face->frame(fr);
            EXPECT(fr.views[3].slotLabel == "PLAY" && fr.views[0].slotLabel == "REWIND");
        }

        // No ping for more than 3 s: the slot empties.
        (void)hc->tick(1270 + hui::kOfflineMs);
        EXPECT(br.connected(0));
        (void)hc->tick(1271 + hui::kOfflineMs);
        EXPECT(hc->slot() < 0 && !br.connected(0));
        // A ping again: back on a slot.
        feed(*hc, B{0x90, 0x00, 0x00}, 9000);
        EXPECT(hc->slot() == 0 && br.connected(0));
        hc->close();
        EXPECT(!br.connected(0));
        EXPECT(daw::huiId(0x0E, 4) == "hui:0E.4" && daw::huiOfId("hui:0E.4") == (0x0E << 3 | 4));
        EXPECT(daw::huiOfId("hui:1E.0") < 0 && daw::huiOfId("hui:0E.8") < 0 && daw::huiOfId("mcu:0x5E") < 0);
        br.reset();
    }

    // ── 4c. the DAW on the UF1 (stage 5, DawUf1.h): what it shows, what it sends ─
    {
        auto& br = daw::bridge();
        br.reset();
        using B = mcu::Bytes;
        namespace ub = ::uf1::btn;
        auto feed = [](daw::McuClient& c, const B& b, int64_t t) { return c.fromDaw(b.data(), b.size(), t); };
        auto has = [](const std::vector<B>& v, const B& b) {
            for (const auto& x : v) if (x == b) return true;
            return false;
        };
        daw::DawUf1 d;
        EXPECT(d.id() == "daw" && !d.alive());
        daw::McuClient mc(0, "Logic");
        feed(mc, B{0xF0, 0x00, 0x00, 0x66, 0x14, 0x00, 0xF7}, 1000);   // the device query takes slot 1
        EXPECT(d.alive() == daw::kShipped);                        // a build without the bridge shows no DAW
        auto lcd = [](int off, const std::string& t) {
            B b{0xF0, 0x00, 0x00, 0x66, 0x14, 0x12, static_cast<uint8_t>(off)};
            b.insert(b.end(), t.begin(), t.end());
            b.push_back(0xF7);
            return b;
        };
        feed(mc, lcd(0, "Kick   Snare  Hat    Tom    "), 1010);
        feed(mc, B{0x90, 0x19, 0x7F}, 1020);                       // strip 2 selected
        feed(mc, B{0xE1, 0x00, 0x40}, 1030);                       // its fader in the middle
        (void)mc.tick(1040);

        // What it shows: the selected track on the left, four tracks from it on the pots.
        auto sh = d.show();
        EXPECT(sh->name == "Snare" && sh->number == "2" && sh->sel && sh->fader > 0.49 && sh->fader < 0.51);
        EXPECT(sh->pots[0].name == "Snare" && sh->pots[1].name == "Hat" && sh->pots[2].name == "Tom");
        EXPECT(sh->pots[3].name.empty() && sh->pots[3].ring < 0);   // strip 5 sent nothing
        EXPECT(sh->title == "Logic" && sh->subtitle == "DAW 1");
        EXPECT(sh->soft[0].label == "REW" && sh->soft[3].label == "PLAY" && sh->soft[3].lamp == 1);
        EXPECT(sh->keys[ub::kPlay].set && sh->keys[ub::kPlay].lamp == 1);
        feed(mc, B{0x90, 0x5E, 0x7F}, 1050);                       // Logic lights PLAY
        sh = d.show();
        EXPECT(sh->keys[ub::kPlay].lamp == 2 && sh->soft[3].lamp == 2);

        // What it sends, as MCU.
        d.button(ub::kPlay, true);
        d.button(ub::kPlay, false);
        d.button(ub::kSolo, true);
        d.turn(orc::ext::Uf1Turn::Pot2, +2);                       // Hat's volume, in a hand
        d.button(ub::kVpot1Push, true);                            // Snare's V-Pot push
        d.button(ub::kVpot1Push, false);
        d.turn(orc::ext::Uf1Turn::Jog, -1);
        auto o = mc.tick(1100);
        EXPECT(has(o, B{0x90, 0x5E, 0x7F}) && has(o, B{0x90, 0x5E, 0x00}));
        EXPECT(has(o, B{0x90, 0x09, 0x7F}));                       // SOLO of strip 2
        EXPECT(has(o, B{0x90, 0x6A, 0x7F}) && has(o, B{0x90, 0x6A, 0x00}));   // strip 3 touched and let go
        bool hatFader = false;
        for (const auto& x : o) hatFader |= x.size() == 3 && x[0] == 0xE2;
        EXPECT(hatFader);
        EXPECT(has(o, B{0x90, 0x21, 0x7F}) && has(o, B{0x90, 0x21, 0x00}));
        EXPECT(has(o, B{0xB0, 0x3C, 0x41}));                       // jog one to the left

        // SHIFT: the pots pan, the soft keys are 5-8; ◄ ► step the banks.
        d.button(ub::kShift, true);
        d.turn(orc::ext::Uf1Turn::Pot1, +3);
        sh = d.show();
        EXPECT(sh->soft[0].label == "REC" && sh->soft[1].label == "CYCLE");
        d.button(ub::kShift, false);
        o = mc.tick(1200);
        EXPECT(has(o, B{0xB0, 0x11, 0x03}));                       // V-Pot 2 (Snare) three right
        d.button(ub::kArrowRight, true);
        EXPECT(d.show()->soft[0].label == "CLICK");
        d.button(ub::k5to8, true);
        EXPECT(d.show()->pots[0].name.empty());                    // strips 6-9: none sent
        d.leave();
        mc.close();
        EXPECT(!d.alive());
        br.reset();
    }

    // ── 4d. the DAW on the UC1 (plan 20, DawUc1.h): the selected track, the eight
    //       V-Pots on the EQ pots, the assignment menu behind BACK, TRANSPORT ────
    {
        auto& br = daw::bridge();
        br.reset();
        using B = mcu::Bytes;
        namespace kb = ::uc1::knob;
        namespace kk = ::uc1::button;
        auto feed = [](daw::McuClient& c, const B& b, int64_t t) { return c.fromDaw(b.data(), b.size(), t); };
        auto has = [](const std::vector<B>& v, const B& b) {
            for (const auto& x : v) if (x == b) return true;
            return false;
        };
        daw::DawUc1 d;
        EXPECT(d.id() == "daw" && !d.alive());
        daw::McuClient mc(0, "Logic");
        feed(mc, B{0xF0, 0x00, 0x00, 0x66, 0x14, 0x00, 0xF7}, 1000);
        EXPECT(d.alive() == daw::kShipped);
        auto lcd = [](int off, const std::string& t) {
            B b{0xF0, 0x00, 0x00, 0x66, 0x14, 0x12, static_cast<uint8_t>(off)};
            b.insert(b.end(), t.begin(), t.end());
            b.push_back(0xF7);
            return b;
        };
        // Logic in the EQ assignment: the parameter names on top, the values below.
        feed(mc, lcd(0, "Freq   Gain   "), 1010);
        feed(mc, lcd(0x38, "2.4k   +3.0   "), 1011);
        feed(mc, B{0xB0, 0x30, 0x16}, 1012);                       // V-Pot 1: boost/cut, the centre
        feed(mc, B{0xB0, 0x31, 0x01}, 1013);                       // V-Pot 2: a dot at the left
        feed(mc, B{0x90, 0x2C, 0x7F}, 1014);                       // EQ lit
        feed(mc, B{0x90, 0x19, 0x7F}, 1020);                       // strip 2 selected
        feed(mc, B{0xE1, 0x00, 0x40}, 1030);                       // its fader in the middle
        (void)mc.tick(1040);

        auto sh = d.show();
        EXPECT(sh->title == "Logic EQ" && sh->left == "Gain" && sh->number == 2 && sh->info == "DAW 1");
        EXPECT(sh->rings[kb::kCSFaderLevel] > 0.49 && sh->rings[kb::kCSFaderLevel] < 0.51);
        EXPECT(sh->rings[daw::kUc1VpotKnobs[0]] > 0.49 && sh->rings[daw::kUc1VpotKnobs[0]] < 0.51);   // the centre
        EXPECT(sh->rings[daw::kUc1VpotKnobs[1]] >= 0 && sh->rings[daw::kUc1VpotKnobs[1]] < 0.01);
        EXPECT(sh->rings[daw::kUc1VpotKnobs[2]] < 0);              // strip 3: no ring
        EXPECT(sh->keys[kk::kChannelIn].lamp == 2 && sh->keys[kk::kSolo].lamp == 1);

        // What it sends, as MCU: a V-Pot, the level in a hand, SOLO.
        d.knob(kb::kCSHfGain, +2);
        EXPECT(d.show()->readout == "Freq 2.4k");                  // the DAW's name and value while turned
        d.knob(kb::kCSFaderLevel, +1);
        d.button(kk::kSolo, true);
        d.button(kk::kSolo, false);
        auto o = mc.tick(1100);
        EXPECT(has(o, B{0xB0, 0x10, 0x02}));                       // V-Pot 1 two right
        EXPECT(has(o, B{0x90, 0x69, 0x7F}) && has(o, B{0x90, 0x69, 0x00}));   // strip 2 touched and let go
        bool fader = false;
        for (const auto& x : o) fader |= x.size() == 3 && x[0] == 0xE1;
        EXPECT(fader);
        EXPECT(has(o, B{0x90, 0x09, 0x7F}));                       // SOLO of strip 2

        // BACK: the assignments, EQ in the middle; one on is Instrument, CONFIRM picks it.
        d.button(kk::kBack, true);
        sh = d.show();
        EXPECT(sh->screen == 2 && sh->rows[2] == "EQ" && sh->rows[1] == "Plug-in");
        d.knob(kb::kBcEncoder, +1);
        EXPECT(d.show()->rows[2] == "Instrument");
        d.button(kk::kConfirm, true);
        EXPECT(d.show()->screen == 0);
        o = mc.tick(1200);
        EXPECT(has(o, B{0x90, 0x2D, 0x7F}) && has(o, B{0x90, 0x2D, 0x00}));

        // TRANSPORT: a push of the second encoder; BACK stop, CONFIRM play, the encoder jogs.
        d.button(kk::kSecEncPush, true);
        d.button(kk::kBack, true);
        d.button(kk::kConfirm, true);
        d.knob(kb::kBcEncoder, -1);
        o = mc.tick(1300);
        EXPECT(has(o, B{0x90, 0x5D, 0x7F}) && has(o, B{0x90, 0x5E, 0x7F}) && has(o, B{0xB0, 0x3C, 0x41}));
        EXPECT(d.show()->right == "TRANSPORT");
        d.leave();
        mc.close();
        EXPECT(!d.alive());
        br.reset();
    }

    // ── 4e. the channel strip by name (plan 20, U-D3): a client in the DAW (ORC
    //       Link) says what plug-in the UC1 works; it comes before the V-Pots ────
    {
        auto& br = daw::bridge();
        br.reset();
        namespace kb = ::uc1::knob;
        namespace kk = ::uc1::button;
        auto out = [&](int slot, const std::string& what) {
            for (const auto& l : br.takeOutgoing(slot)) if (l.find(what) != std::string::npos) return true;
            return false;
        };
        // A client that does not own the strip: its lines are dropped.
        auto r = br.line(-1, "{\"ev\":\"hello\",\"proto\":1,\"daw\":\"Sim\",\"owns\":[\"name\",\"sel\",\"solo\",\"mute\",\"fader\"]}");
        const int a = r.slot;
        br.line(a, "{\"ev\":\"strip\",\"part\":\"cs\",\"track\":\"Vox\"}");
        EXPECT(!br.snapshot(a).cs.present && br.snapshot(a).dropped == 1);
        br.reset();
        r = br.line(-1, "{\"ev\":\"hello\",\"proto\":1,\"daw\":\"Sim\",\"owns\":[\"name\",\"sel\",\"solo\",\"mute\",\"fader\",\"strip\"]}");
        const int s = r.slot;
        EXPECT(s >= 0);
        br.line(s, "{\"ev\":\"ch\",\"strip\":0,\"name\":\"Vox\",\"sel\":true}");
        br.line(s, "{\"ev\":\"strip\",\"part\":\"cs\",\"track\":\"Vox\",\"plugin\":\"Channel EQ\",\"rgb\":\"FF8000\",\"n\":3}");
        br.line(s, "{\"ev\":\"sp\",\"part\":\"cs\",\"role\":\"hfGain\",\"v\":0.75,\"x\":\"+6.0 dB\",\"name\":\"High Gain\"}");
        br.line(s, "{\"ev\":\"sk\",\"part\":\"cs\",\"role\":\"eqIn\",\"on\":true}");
        br.line(s, "{\"ev\":\"strip\",\"part\":\"bc\",\"track\":\"Mix\",\"plugin\":\"Glue\",\"bypass\":true}");
        br.line(s, "{\"ev\":\"gr\",\"comp\":4,\"bus\":2.5}");
        r = br.line(s, "{\"ev\":\"sp\",\"part\":\"xx\",\"role\":\"hfGain\"}");
        EXPECT(anyContains(r.reply, "part is cs or bc"));

        daw::DawUc1 d;
        auto sh = d.show();
        EXPECT(sh->title == "Channel EQ" && sh->left == "Vox" && sh->right == "Mix" && sh->number == 3);
        EXPECT(sh->hasRgb && sh->rgb == 0xFF8000u);
        EXPECT(sh->rings[kb::kCSHfGain] > 0.74 && sh->rings[kb::kCSHfGain] < 0.76 && sh->rings[kb::kCSHmfGain] < 0);
        EXPECT(sh->keys[kk::kEqIn].set && sh->keys[kk::kEqIn].lamp == 2);
        EXPECT(sh->keys[kk::kChannelIn].lamp == 2 && sh->keys[kk::kBusCompIn].lamp == 1 && sh->busBypass == 1);
        EXPECT(sh->grComp == 4 && sh->grBus == 2.5);

        // What it sends: the role turned, a key by its role, the instance picked.
        d.knob(kb::kCSHfGain, +2);
        EXPECT(d.show()->readout == "High Gain +6.0 dB");
        d.knob(kb::kBCThreshold, -1);
        d.button(kk::kEqIn, true);
        d.knob(kb::kChannelEncoder, +1);
        d.knob(kb::kBcEncoder, -1);
        d.button(kk::kSolo, true);
        const auto lines = br.takeOutgoing(s);
        auto has = [&](const std::string& w) {
            for (const auto& l : lines) if (l.find(w) != std::string::npos) return true;
            return false;
        };
        EXPECT(has("\"ev\":\"sturn\",\"part\":\"cs\",\"role\":\"hfGain\",\"n\":2,\"fine\":false"));
        EXPECT(has("\"ev\":\"sturn\",\"part\":\"bc\",\"role\":\"bcThreshold\",\"n\":-1"));
        EXPECT(has("\"ev\":\"spress\",\"part\":\"cs\",\"role\":\"eqIn\",\"down\":true"));
        EXPECT(has("\"ev\":\"spick\",\"part\":\"cs\",\"d\":1") && has("\"ev\":\"spick\",\"part\":\"bc\",\"d\":-1"));
        EXPECT(has("\"ev\":\"spress\",\"part\":\"cs\",\"role\":\"solo\",\"down\":true"));   // SOLO: the plug-in's instance (ORC Link plan 3)
        (void)out;
        // The strip gone: back to the V-Pots.
        br.line(s, "{\"ev\":\"strip\",\"part\":\"cs\",\"none\":true}");
        br.line(s, "{\"ev\":\"strip\",\"part\":\"bc\",\"none\":true}");
        EXPECT(d.show()->title == "Sim");
        br.reset();
    }

    // ── 4f. ORC Link (plan .local-docs/orc-link-plan.md, sections 3, 4, 18): a hub
    //       joins its DAW's slot, ORC keeps the instances and the selection ───
    {
        auto& br = daw::bridge();
        br.reset();
        namespace kb = ::uc1::knob;
        namespace kk = ::uc1::button;
        auto has = [](const std::vector<std::string>& v, const std::string& w) {
            for (const auto& l : v) if (l.find(w) != std::string::npos) return true;
            return false;
        };
        // Mackie Control first: Logic, everything owned.
        auto r = br.line(-1, "{\"ev\":\"hello\",\"proto\":1,\"daw\":\"Logic\"}");
        const int mcu = r.slot;
        EXPECT(mcu == 0);
        // The hub: joins by the DAW's name, takes the strip; MCU keeps the rest.
        r = br.line(-1, "{\"ev\":\"hello\",\"proto\":1,\"daw\":\"ORC Link\",\"host\":\"Logic Pro\",\"group\":\"Logic Pro:4711\",\"join\":\"auto\",\"owns\":[\"strip\"]}");
        const int hub = r.slot;
        EXPECT(hub >= daw::Bridge::kJoinBase && br.slotOf(hub) == 0 && anyContains(r.reply, "\"slot\":1"));
        // The bus hub of the same process: same group, same slot.
        r = br.line(-1, "{\"ev\":\"hello\",\"proto\":1,\"group\":\"Logic Pro:4711\",\"owns\":[\"strip\"]}");
        const int bus = r.slot;
        EXPECT(bus > hub && br.slotOf(bus) == 0);
        // MCU's strip lines are dropped now, the hub's taken.
        br.line(mcu, "{\"ev\":\"strip\",\"part\":\"cs\",\"track\":\"x\"}");
        EXPECT(!br.snapshot(0).cs.present);

        // Instances: the first of a part is selected, its owner told.
        br.line(hub, "{\"ev\":\"inst\",\"part\":\"cs\",\"id\":\"h1.1\",\"track\":\"Kick\",\"plugin\":\"EQ\",\"order\":2}");
        br.line(hub, "{\"ev\":\"inst\",\"part\":\"cs\",\"id\":\"h1.2\",\"track\":\"Vox\",\"plugin\":\"Comp\",\"order\":5}");
        auto out = br.takeOutgoing(hub);
        EXPECT(has(out, "\"ev\":\"ssel\",\"part\":\"cs\",\"id\":\"h1.1\"") && br.snapshot(0).selCs == "h1.1");
        br.line(bus, "{\"ev\":\"inst\",\"part\":\"bc\",\"id\":\"b.1\",\"track\":\"Mix\",\"plugin\":\"Glue\",\"order\":1}");
        EXPECT(has(br.takeOutgoing(bus), "\"id\":\"b.1\""));
        // The owner speaks for its part; values, notch, meters, extras.
        br.line(hub, "{\"ev\":\"strip\",\"part\":\"cs\",\"track\":\"Kick\",\"plugin\":\"EQ\",\"daw_fader\":false}");
        br.line(hub, "{\"ev\":\"sp\",\"part\":\"cs\",\"role\":\"hfGain\",\"v\":0.5,\"x\":\"0.0 dB\",\"name\":\"High\",\"notch\":0.5}");
        br.line(hub, "{\"ev\":\"sm\",\"part\":\"cs\",\"in\":[-12,-11],\"out\":[0,-60]}");
        br.line(hub, "{\"ev\":\"sx\",\"part\":\"cs\",\"list\":[{\"id\":\"q1\",\"name\":\"Mix\",\"x\":\"100%\",\"v\":1}]}");
        daw::Slot sl = br.snapshot(0);
        EXPECT(sl.cs.present && sl.cs.params["hfGain"].notch == 0.5 && sl.cs.inL == -12 && sl.cs.extra.size() == 1 && sl.cs.dawFader == 0);
        // The bus hub cannot write the cs part it does not hold.
        br.line(bus, "{\"ev\":\"strip\",\"part\":\"cs\",\"track\":\"Wrong\"}");
        EXPECT(br.snapshot(0).cs.track == "Kick");

        daw::DawUc1 d;
        auto sh = d.show();
        EXPECT(sh->number == 1 && sh->left == "Kick" && sh->right == "Mix");
        EXPECT(sh->meterOutL > 0.99 && sh->meterOutR < 0.01);
        // The notch: sitting on 0 dB, two detents do nothing, the third goes.
        d.knob(kb::kCSHfGain, +1);
        d.knob(kb::kCSHfGain, +1);
        EXPECT(!has(br.takeOutgoing(hub), "sturn"));
        d.knob(kb::kCSHfGain, +1);
        EXPECT(has(br.takeOutgoing(hub), "\"role\":\"hfGain\",\"n\":3"));
        // SOLO goes to the instance's hub; CHANNEL selects in ORC: the old owner
        // let go of nothing (same hub), the part blanked, the new id told.
        d.button(kk::kSolo, true);
        EXPECT(has(br.takeOutgoing(hub), "\"role\":\"solo\""));
        d.knob(kb::kChannelEncoder, +1);
        sl = br.snapshot(0);
        EXPECT(sl.selCs == "h1.2" && !sl.cs.present);
        EXPECT(has(br.takeOutgoing(hub), "\"ev\":\"ssel\",\"part\":\"cs\",\"id\":\"h1.2\""));
        EXPECT(d.show()->number == 2 && d.show()->left == "Vox");   // from the instance until its strip comes
        // BACK: ORC's menu of the extras and the output pot; CONFIRM arms, the encoder sets.
        br.line(hub, "{\"ev\":\"sx\",\"part\":\"cs\",\"list\":[{\"id\":\"q1\",\"name\":\"Mix\",\"x\":\"100%\",\"v\":1}]}");
        br.line(hub, "{\"ev\":\"strip\",\"part\":\"cs\",\"track\":\"Vox\",\"daw_fader\":true}");
        d.button(kk::kBack, true);
        sh = d.show();
        EXPECT(sh->screen == 2 && sh->rows[2] == "Mix" && sh->rows[3] == "Output");
        d.button(kk::kConfirm, true);
        EXPECT(d.show()->screen == 1 && d.show()->value == "100%");
        d.knob(kb::kBcEncoder, -2);
        EXPECT(has(br.takeOutgoing(hub), "\"role\":\"x:q1\",\"n\":-2"));
        d.button(kk::kBack, true);   // disarm
        d.button(kk::kBack, true);   // close
        EXPECT(d.show()->screen == 0);
        // The selected instance gone: the next one is selected; the hub closing
        // takes its instances along and gives the strip back to MCU.
        br.line(hub, "{\"ev\":\"inst\",\"part\":\"cs\",\"id\":\"h1.2\",\"gone\":true}");
        EXPECT(br.snapshot(0).selCs == "h1.1");
        br.detach(hub);
        sl = br.snapshot(0);
        EXPECT(sl.selCs.empty() && sl.insts.size() == 1 && sl.selBc == "b.1");
        br.detach(bus);
        sl = br.snapshot(0);
        EXPECT(sl.insts.empty() && (sl.owns & (1u << static_cast<int>(daw::Field::Strip))));
        // MCU gone while a hub is joined: the slot stays the hub's.
        r = br.line(-1, "{\"ev\":\"hello\",\"proto\":1,\"host\":\"Logic\",\"join\":1}");
        const int hub2 = r.slot;
        br.detach(mcu);
        EXPECT(br.snapshot(0).connected && br.slotOf(hub2) == 0);
        br.reset();
    }

    // ── 5. own profiles (step C, DawProfileStore.h) ─────────────────────────────
    {
        namespace k = mcu::uf8key;
        const std::string dir  = testscratch::makeDir("rs_dawprofiles");
        const std::string file = dir + "/daw-profiles.json";
        daw::ProfileStore st;
        st.load(file);                                              // no file yet: factory only
        EXPECT(st.list().size() == daw::factoryProfiles().size() && !st.list()[0].own && st.find("Logic"));
        // Every factory key is one of its profile's own commands, and every label fits the UF8.
        for (const auto& f : daw::factoryProfiles()) {
            for (const auto& bank : f.soft)
                for (const auto& sk : bank) {
                    EXPECT(f.offers(sk.action));
                    EXPECT(sk.label.size() <= 8);
                    if (!f.offers(sk.action) || sk.label.size() > 8) std::printf("  %s: %s %s\n", f.name.c_str(), sk.action.c_str(), sk.label.c_str());
                }
            for (const auto& g : f.global) EXPECT(f.offers(g));
        }
        EXPECT(!st.setAction("Logic", "g84", "").empty());          // a factory profile does not change
        EXPECT(st.duplicate("Logic", "  Logic Frank ").empty());    // trimmed
        EXPECT(!st.duplicate("Logic", "Logic").empty());             // the name is taken
        auto p = st.find("Logic Frank");
        EXPECT(p && p->app == "com.apple.logic10" && p->global[k::Flip] == daw::mcuId(mcu::note::Flip));
        EXPECT(st.setAction("Logic Frank", "g" + std::to_string(k::Quick1), daw::mcuId(mcu::note::Play)).empty());
        EXPECT(!st.setAction("Logic Frank", "s1.6", "sleep_now").empty());     // ORC's, not Logic's MCU
        EXPECT(!st.setAction("Logic Frank", "s1.6", daw::mcuId(mcu::note::BankLeft)).empty());   // not in Logic's list
        EXPECT(st.setAction("Logic Frank", "s1.6", daw::mcuId(mcu::note::Scrub)).empty());
        EXPECT(st.setLabel("Logic Frank", "s1.6", "Sleeping long").empty());   // 8 characters at most
        EXPECT(!st.setAction("Logic Frank", "g64", "x").empty());   // LAYER 1 is ORC's, no profile key
        p = st.find("Logic Frank");
        EXPECT(p->global[k::Quick1] == daw::mcuId(mcu::note::Play));
        EXPECT(p->soft[1][6].action == daw::mcuId(mcu::note::Scrub) && p->soft[1][6].label == "Sleeping");
        EXPECT(st.changed("Logic Frank", "s1.6") && !st.changed("Logic Frank", "s1.0"));
        // The factory value again counts as no change.
        EXPECT(st.setAction("Logic Frank", "g84", "").empty() && st.changed("Logic Frank", "g84"));
        EXPECT(st.setAction("Logic Frank", "g84", daw::mcuId(mcu::note::Flip)).empty() && !st.changed("Logic Frank", "g84"));
        EXPECT(st.reset("Logic Frank", "s1.6").empty() && st.find("Logic Frank")->soft[1][6].action.empty());
        EXPECT(st.setApp("Logic Frank", "com.example.daw").empty());
        // The UF1's own keys (Frank 17.12.2026): none from the factory, "u0" to "u5".
        EXPECT(st.find("Logic")->uf1[0].empty() && std::string(daw::uf1KeyName(4)) == "MASTER");
        EXPECT(st.setAction("Logic Frank", "u0", daw::mcuId(mcu::note::Scrub)).empty() && st.changed("Logic Frank", "u0"));
        EXPECT(!st.setAction("Logic Frank", "u6", daw::mcuId(mcu::note::Scrub)).empty());   // there are six
        EXPECT(!st.setLabel("Logic Frank", "u0", "x").empty());     // no label: only a soft key has one
        EXPECT(st.find("Logic Frank")->uf1[0] == daw::mcuId(mcu::note::Scrub));
        // Kept in the file: a second store reads the same.
        daw::ProfileStore again;
        again.load(file);
        auto q = again.find("Logic Frank");
        EXPECT(q && q->app == "com.example.daw" && q->global[k::Quick1] == daw::mcuId(mcu::note::Play));
        EXPECT(q && q->uf1[0] == daw::mcuId(mcu::note::Scrub));
        EXPECT(again.base("Logic Frank") && again.base("Logic Frank")->name == "Logic");
        EXPECT(again.rename("Logic Frank", "Mine").empty() && again.find("Mine") && !again.find("Logic Frank"));
        EXPECT(again.duplicate("Mine", "Mine 2").empty() && again.find("Mine 2")->global[k::Quick1] == daw::mcuId(mcu::note::Play));
        EXPECT(again.remove("Mine").empty() && !again.find("Mine") && !again.remove("Logic").empty());
    }

    if (g_fail) { std::printf("%d failure(s)\n", g_fail); return 1; }
    std::printf("daw_bridge: all passed\n");
    return 0;
}
