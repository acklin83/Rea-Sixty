// Unit tests for the RME Global OSC codec and the TotalMix state cache.
//
// The bytes and values here are not invented: they come from a live dump taken
// on 2026-09-19 from TotalMix FX 2.10 alpha 8 on OSC Remote 1 (UDP 7001 in,
// 7002 back), answering /sendall with 3595 addresses. What is pinned:
//
//   · a round trip through the encoder, because a wrong pad byte is silent
//   · BUNDLES, because every TotalMix packet is one and a decoder without them
//     sees nothing at all
//   · the three-valued snapshot echo (0 off / 2 active / 3 changed)
//   · ⛔ that a ROLE pointing at a channel this remote cannot see is a STATE,
//     which is the one thing on Frank's rig that would otherwise read as a bug
//
#include "RmeManager.h"
#include "RmeNames.h"
#include "RmeOsc.h"
#include "RmeRounds.h"
#include "RmeState.h"
#include "RmeUf1.h"
#include "Uf1EqCurve.h"
#include "RmeStrip.h"
#include "RmeUf1.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <functional>
#include <span>
#include <thread>
#if !defined(_WIN32)
#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif
#include <cmath>

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace reasixty::rme;

static int g_fail = 0;
static void check(bool ok, const char* what)
{
    if (!ok) { std::printf("FAIL: %s\n", what); ++g_fail; }
}

static std::vector<std::uint8_t> bundleOf(
    const std::vector<std::vector<std::uint8_t>>& msgs)
{
    std::vector<std::uint8_t> b;
    const char* hdr = "#bundle";
    b.insert(b.end(), hdr, hdr + 8);            // includes the NUL
    for (int i = 0; i < 8; ++i) b.push_back(0); // time tag
    for (const auto& m : msgs) {
        const std::uint32_t n = static_cast<std::uint32_t>(m.size());
        b.push_back(static_cast<std::uint8_t>((n >> 24) & 0xFF));
        b.push_back(static_cast<std::uint8_t>((n >> 16) & 0xFF));
        b.push_back(static_cast<std::uint8_t>((n >> 8) & 0xFF));
        b.push_back(static_cast<std::uint8_t>(n & 0xFF));
        b.insert(b.end(), m.begin(), m.end());
    }
    return b;
}

int main()
{
    // ── encode / decode round trip ──────────────────────────────────────────
    {
        const auto wire = encode("/mix/in/38/6/fader",
                                 { Arg::fromFloat(-12.5f) });
        check(wire.size() % 4 == 0, "an encoded message is 4-byte aligned");
        std::vector<Message> got;
        const std::size_t n = forEachMessage(wire, [&](const Message& m) { got.push_back(m); });
        check(n == 1 && got.size() == 1, "a bare message decodes");
        check(got[0].address == "/mix/in/38/6/fader", "address survives");
        check(got[0].args.size() == 1 && got[0].args[0].number() < -12.4
              && got[0].args[0].number() > -12.6, "float survives");
    }
    {
        // An address whose length is an exact multiple of 4 needs a FULL pad
        // word, not zero bytes. This is the classic off-by-one in OSC encoders.
        const auto wire = encode("/dim", { Arg::fromFloat(1.0f) });
        std::vector<Message> got;
        forEachMessage(wire, [&](const Message& m) { got.push_back(m); });
        check(got.size() == 1 && got[0].address == "/dim",
              "a 4-byte address keeps its terminator");
    }
    {
        const auto wire = encode("/status/device", { Arg::fromString("Fireface UFX+") });
        std::vector<Message> got;
        forEachMessage(wire, [&](const Message& m) { got.push_back(m); });
        check(got.size() == 1 && got[0].args.size() == 1
              && got[0].args[0].type == Arg::Type::String
              && got[0].args[0].s == "Fireface UFX+", "string argument survives");
    }

    // ── bundles, which is how TotalMix actually speaks ──────────────────────
    {
        const auto pkt = bundleOf({
            encodeFloat("/controlroom/dim", 1.0f),
            encodeFloat("/controlroom/mainmono", 0.0f),
            encode("/output/8/name", { Arg::fromString("Phones 1") }),
        });
        std::vector<Message> got;
        const std::size_t n = forEachMessage(pkt, [&](const Message& m) { got.push_back(m); });
        check(n == 3 && got.size() == 3, "a bundle yields every message in it");
        check(got[2].address == "/output/8/name", "…in order");
    }
    {
        const auto inner = bundleOf({ encodeFloat("/controlroom/talkback", 1.0f) });
        const auto outer = bundleOf({ inner, encodeFloat("/globalmute", 1.0f) });
        std::size_t n = 0;
        forEachMessage(outer, [&](const Message&) { ++n; });
        check(n == 2, "a bundle inside a bundle is walked too");
    }
    {
        const std::vector<std::uint8_t> junk{ 0x01, 0x02, 0x03 };
        check(forEachMessage(junk, [](const Message&) {}) == 0,
              "garbage yields nothing and does not crash");
    }

    // ── the state cache, with Frank's own values ────────────────────────────
    State st;
    auto feed = [&](const std::string& addr, float v) {
        Message m; m.address = addr; m.args.push_back(Arg::fromFloat(v));
        ingest(st, m);
    };
    auto feedStr = [&](const std::string& addr, const std::string& v) {
        Message m; m.address = addr; m.args.push_back(Arg::fromString(v));
        ingest(st, m);
    };

    feed("/controlroom/mainout", 0.0f);
    feed("/controlroom/mainoutb", 6.0f);
    feed("/controlroom/phones1", 8.0f);
    feed("/controlroom/phones2", 10.0f);
    feed("/controlroom/phones3", 2.0f);     // hidden on this remote
    feed("/controlroom/phones4", -1.0f);    // unassigned
    feed("/controlroom/dimreduction", -20.0f);
    feed("/controlroom/dim", 0.0f);
    feed("/controlroom/linkab", 1.0f);
    feedStr("/output/0/name", "Main");
    feedStr("/output/6/name", "Speaker B");
    feedStr("/output/8/name", "Phones 1");
    feedStr("/output/10/name", "Phones 2");
    feed("/output/8/volume", -16.23f);

    check(st.mainOut == 0 && st.mainOutB == 6, "the main roles land");
    check(st.dimReduction < -19.9 && st.dimReduction > -20.1, "dim reduction is dB");
    check(st.linkAB, "link A/B is a flag");
    check(st.outputForRole(st.phones[0]) != nullptr
          && st.outputForRole(st.phones[0])->name == "Phones 1",
          "phones 1 resolves to its channel");
    check(st.outputForRole(st.phones[0])->volume < -16.2, "…with its volume");

    // ⛔ The two "no channel" answers are DIFFERENT and the surface has to tell
    // them apart: phones 4 was never assigned, phones 3 is assigned to a channel
    // this remote is not allowed to see.
    check(!State::roleAssigned(st.phones[3]), "phones 4 is unassigned");
    check(!st.roleHidden(st.phones[3]), "…which is not the same as hidden");
    check(State::roleAssigned(st.phones[2]), "phones 3 IS assigned");
    check(st.roleHidden(st.phones[2]), "…but points at a channel we never see");

    // ── ⛔ A RIGHT HALF IS NOT A CHANNEL ────────────────────────────────────
    // Per-side parameters (phase, delay, gain, every room-EQ band) are
    // addressed on index + 1. A first pass that marked a channel seen on ANY
    // message counted 94 outputs on Frank's rig where TotalMix shows 5, and the
    // role resolver would have handed one of those phantoms back as visible.
    feed("/output/9/phase", 0.0f);
    check(st.outputs.count(9) == 1, "the right half is still tracked");
    check(!st.outputs[9].seen, "…but it is NOT a strip: no name, no identity");
    check(st.outputForRole(9) == nullptr, "…and a role can never resolve to it");
    {
        std::size_t strips = 0;
        for (const auto& kv : st.outputs) if (kv.second.seen) ++strips;
        check(strips == 4, "only the named outputs count as channels");
    }

    // ── snapshots come back three-valued ────────────────────────────────────
    feed("/snapshot/load/1", 0.0f);
    feed("/snapshot/load/5", 3.0f);
    feed("/snapshot/load/6", 2.0f);
    check(st.snapshot[0] == SnapshotState::Off, "slot 1 is off");
    check(st.snapshot[4] == SnapshotState::Changed, "slot 5 is CHANGED, not on");
    check(st.snapshot[5] == SnapshotState::Active, "slot 6 is active");
    // Our own load (value 1, folded in by Manager::send): that slot is the
    // active one at once, every other is off, a changed one included.
    feed("/snapshot/load/3", 1.0f);
    check(st.snapshot[2] == SnapshotState::Active, "a slot we load is active at once");
    check(st.snapshot[4] == SnapshotState::Off && st.snapshot[5] == SnapshotState::Off,
          "...and the others, changed or active, are off");
    // Layouts have no answer, so the state holds the one we sent, 1-based on the wire.
    check(st.lastLayout == -1, "no layout until one is sent");
    feed("/layout/load/4", 1.0f);
    check(st.lastLayout == 3, "the layout last sent, 0-based");
    feed("/layout/load/7", 1.0f);
    check(st.lastLayout == 3, "TotalMix has six layouts");

    // ── colour index 0 means hidden, and it is an INDEX, not RGB ────────────
    feed("/input/0/color", 0.0f);
    feed("/input/1/color", 5.0f);
    check(st.inputs[0].colour == 0, "colour 0 is the hidden marker");
    check(st.inputs[1].colour == 5, "colour is a palette index");

    // ── levels only arrive with Send Peak Level on; empty is the normal state
    check(st.levelOut.empty(), "no levels until the mixer is told to send them");
    feed("/level/out/8", -6.5f);
    check(st.levelOut.count(8) == 1 && st.levelOut[8] < -6.4, "a level lands on its bus");

    // ── the fader curve, measured 2026-09-21 on /mix/pb/0/10 ────────────────
    auto near = [](double a, double b, double tol) { return std::fabs(a - b) <= tol; };
    check(faderlinToDb(0.0) == kDbOff, "faderlin 0 is OFF");
    check(near(faderlinToDb(0.3), -27.584, 0.001), "0.3 = -27.584 dB (outputs and nodes)");
    check(near(faderlinToDb(0.5), -12.1254, 0.001), "0.5 = -12.13 dB");
    check(near(faderlinToDb(1.0), 6.0, 0.001), "1.0 = +6 dB, playbacks included");
    {
        // The 21 points measured on Frank's rig before RME's formula was at
        // hand (/mix/pb/0/10, 2026-09-21). The formula has to hit every one.
        const double measured[21] = {
            kDbOff,   -57.5783, -50.6309, -44.1578, -38.1589, -32.6343, -27.584,
            -23.0079, -18.9061, -15.2786, -12.1254, -9.44641, -7.24171, -5.48824,
            -3.84706, -2.20588, -0.564707, 1.07647, 2.71764, 4.35882, 6.0 };
        bool all = faderlinToDb(0.0) == kDbOff;
        for (int i = 1; i <= 20; ++i)
            if (!near(faderlinToDb(i * 0.05), measured[i], 0.01)) all = false;
        check(all, "RME's formula lands on all 21 measured points");
    }
    check(dbToFaderlin(kDbOff) == 0.0, "OFF maps back to 0");
    check(dbToFaderlin(20.0) == 1.0, "above +6 clamps to the top");
    {
        bool ok = true, mono = true;
        double prev = -1e9;
        for (int i = 1; i <= 100; ++i) {
            const double x  = i / 100.0;
            const double db = faderlinToDb(x);
            if (db <= prev) mono = false;
            prev = db;
            if (!near(dbToFaderlin(db), x, 1e-6)) ok = false;
        }
        check(mono, "the curve only ever rises");
        check(ok, "faderlin -> dB -> faderlin comes back, both directions");
    }

    // ── ⛔ TotalMix does not echo our own writes, so we fold them in ourselves
    {
        const Message e = localEcho("/output/10/faderlin", 0.3f);
        check(e.address == "/output/10/volume", "an output's faderlin echoes as volume");
        check(!e.args.empty() && near(e.args[0].number(), -27.584, 0.01),
              "…in dB, on TotalMix' curve");
        const Message n = localEcho("/mix/in/0/10/faderlin", 0.3f);
        check(n.address == "/mix/in/0/10/fader", "a node's faderlin echoes as fader");
        const Message d = localEcho("/controlroom/dim", 1.0f);
        check(d.address == "/controlroom/dim" && !d.args.empty()
              && d.args[0].number() == 1.0, "anything else echoes as itself");
        State s2;
        ingest(s2, localEcho("/output/10/faderlin", 0.3f));
        check(near(s2.outputs[10].volume, -27.584, 0.01), "and the state takes the echo");
    }

    // ── rme.json ─────────────────────────────────────────────────────────────
    {
        Config c;
        check(!c.enabled && c.sendPort == 7005 && c.recvPort == 7006,
              "defaults: off, Remote 3 (7005 out, 7006 back)");
        c.enabled = true; c.host = "192.168.177.83"; c.sendPort = 7007; c.recvPort = 7008;
        Config r;
        check(configFromJson(configToJson(c), r), "what we write, we read");
        check(r.enabled && r.host == c.host && r.sendPort == 7007 && r.recvPort == 7008,
              "round trip keeps every field");
        Config keep; keep.host = "10.0.0.1";
        check(!configFromJson("not json", keep) && keep.host == "10.0.0.1",
              "a broken file changes nothing");
        Config extra;
        check(configFromJson("{\"future\": {\"a\": 1}, \"connection\": {\"send\": 7005}}", extra)
              && extra.sendPort == 7005, "unknown fields are not an error");
        Config bad;
        configFromJson("{\"connection\": {\"send\": 99999, \"receive\": 0}}", bad);
        check(bad.sendPort == 7005 && bad.recvPort == 7006, "impossible ports fall back");
    }

    // ── the DAW bridge: off, 49910, kept (ORC DAW Bridge plan) ──────────────
    {
        Config c;
        check(!c.dawEnabled && c.dawPort == 49910, "daw: off out of the box, port 49910");
        check(c.uc1Enabled, "uc1: on out of the box");
        Config u; u.uc1Enabled = false;
        Config ur;
        check(configFromJson(configToJson(u), ur) && !ur.uc1Enabled, "uc1: off survives the round trip");
        c.dawEnabled = true; c.dawPort = 50000;
        Config r;
        check(configFromJson(configToJson(c), r) && r.dawEnabled && r.dawPort == 50000,
              "daw: round trip");
        Config bad;
        configFromJson("{\"daw\": {\"enabled\": true, \"port\": 0}}", bad);
        check(bad.dawEnabled && bad.dawPort == 49910, "daw: an impossible port falls back");
        // The three slots: slot 1 Logic from the factory, the rest off; kept.
        check(c.dawSlots[0].on && c.dawSlots[0].profile == "Logic" && !c.dawSlots[1].on
              && c.dawSlots[2].dialect == "mcu", "daw: slot 1 on with Logic out of the box");
        c.dawSlots[1].on = true; c.dawSlots[1].profile = "Logic \"Frank\"";
        c.dawSlots[0].on = false;
        Config rs;
        check(configFromJson(configToJson(c), rs) && !rs.dawSlots[0].on && rs.dawSlots[1].on
              && rs.dawSlots[1].profile == "Logic Frank", "daw: slots round trip, quotes dropped");
        check(bad.dawSlots[0].on && bad.dawSlots[0].profile == "Logic", "daw: a file without slots keeps the factory");
        // ORC's six LAYER places (Frank 17.12.2026): the factory is what the keys did.
        check(c.layerKeys[0] == "ground" && c.layerKeys[1] == "ch.stoersender.hue"
              && c.layerKeys[2] == "ch.stoersender.dynamount" && c.layerKeys[3] == "daw_next"
              && c.layerKeys[4].empty() && c.layerKeys[5].empty(), "layer keys: the factory set");
        c.layerKeys[4] = "ch.test.meter";
        c.layerKeys[1] = "";
        Config rl;
        check(configFromJson(configToJson(c), rl) && rl.layerKeys[4] == "ch.test.meter" && rl.layerKeys[1].empty()
              && rl.layerKeys[2] == "ch.stoersender.dynamount", "layer keys: round trip, an empty place kept");
        check(bad.layerKeys[1] == "ch.stoersender.hue", "layer keys: a file without them keeps the factory");
    }

    // ── each surface switched on its own (Frank 30.10.2026) ─────────────────
    {
        Config c;
        check(c.uf1Enabled && c.uf8Enabled, "surfaces: both on out of the box");
        c.uf8Enabled = false;
        Config r;
        configFromJson(configToJson(c), r);
        check(r.uf1Enabled && !r.uf8Enabled, "surfaces: round trip keeps the switches");
        Config old;
        configFromJson("{\"version\": 6}", old);
        check(old.uf1Enabled && old.uf8Enabled, "surfaces: a file without them keeps both on");
    }

    // ── V-Pot speed per surface (Frank 30.10.2026) ──────────────────────────
    {
        Config c;
        check(c.uf1PotSpeed == 1.0 && c.uf8PotSpeed == 1.0, "speed: 1.0 out of the box");
        c.uf1PotSpeed = 0.5; c.uf8PotSpeed = 1.75;
        Config r;
        configFromJson(configToJson(c), r);
        check(std::fabs(r.uf1PotSpeed - 0.5) < 1e-9 && std::fabs(r.uf8PotSpeed - 1.75) < 1e-9,
              "speed: round trip keeps both");
        Config bad;
        configFromJson("{\"steps\": {\"uf1Speed\": 0, \"uf8Speed\": 9}}", bad);
        check(bad.uf1PotSpeed == 1.0 && bad.uf8PotSpeed == 1.0, "speed: out of range falls back");
        Config old;
        configFromJson("{\"steps\": {\"vpotDb\": 1.0}}", old);
        check(old.uf1PotSpeed == 1.0 && old.vpotStepDb == 1.0, "speed: a file without it keeps 1.0");
    }

    // ── rme.json carries the whole side-car layout ──────────────────────────
    {
        Config c;
        check(c.vpots[0].target == "phones1" && c.vpots[3].target == "phones4"
              && c.vpots[0].push == "submix" && c.jogTarget == "main",
              "defaults: Phones 1-4 on the pots, push picks the submix, Main on the jog");
        // A v1 file wrote the old default "select" for every pot. Frank: a push
        // on Phones 1-4 must not move the fader. v1 could not mean it on purpose.
        Config v1;
        configFromJson("{\"version\": 1, \"vpots\": [{\"target\": \"phones1\", "
                       "\"push\": \"select\"}, {\"push\": \"mute\"}]}", v1);
        check(v1.vpots[0].push == "submix" && v1.vpots[1].push == "mute",
              "v1 'select' becomes 'submix', anything else stays");
        Config v2;
        configFromJson("{\"version\": 2, \"vpots\": [{\"push\": \"select\"}]}", v2);
        check(v2.vpots[0].push == "select", "from v2 on, 'select' is a choice and stays");
        c.vpots[2].target = "input:30"; c.vpots[2].push = "mute";
        c.jogTarget = "phones2"; c.jogStepDb = 1.0; c.colourMap[4] = 0x09;
        Config r;
        check(configFromJson(configToJson(c), r), "layout round trip parses");
        check(r.vpots[2].target == "input:30" && r.vpots[2].push == "mute"
              && r.jogTarget == "phones2" && r.jogStepDb == 1.0 && r.colourMap[4] == 0x09,
              "…and keeps every pot, the jog and the colours");
        // Two banks (Frank 21.09.): Phones 1-4, then Main B / Main (TotalMix'
        // order, Frank 27.09.) and two empty.
        check(c.vpots[4].target == "mainB" && c.vpots[5].target == "main"
              && c.vpots[6].target.empty() && c.vpots[7].target.empty(),
              "bank 2 defaults: Main B, Main, two empty pots");
        check(r.vpots[6].target.empty() && r.vpots[5].target == "main",
              "an empty pot survives the round trip as empty");
        // A v2 file has four pots: they stay bank 1, bank 2 keeps its defaults.
        Config v2b;
        configFromJson("{\"version\": 2, \"vpots\": [{\"target\": \"output:4\"}, {}, {}, {}]}", v2b);
        check(v2b.vpots[0].target == "output:4" && v2b.vpots[4].target == "mainB"
              && v2b.vpots[5].target == "main", "a v2 file fills bank 1 only");
        Config a, b = a;
        b.vpots[1].target = "output:4";
        check(a.sameConnection(b), "moving a pot is not a reconnect");
        b.recvPort = 7010;
        check(!a.sameConnection(b), "moving a port is");
    }

    // ── a stereo pair linked and unlinked (Frank 30.10.2026) ────────────────
    // Linked: the right half leaves the surfaces' list, though it keeps the
    // name it had while mono. A flip of a known /stereo is counted (the Manager
    // asks /sendall on it); the first report is not.
    {
        namespace u = reasixty::rme::uf1;
        State sp;
        auto put = [&](const char* addr, float v) {
            Message m; m.address = addr; m.args.push_back(Arg::fromFloat(v)); ingest(sp, m);
        };
        auto name = [&](const char* addr, const char* n) {
            Message m; m.address = addr; m.args.push_back(Arg::fromString(n)); ingest(sp, m);
        };
        name("/input/30/name", "Kik");   put("/input/30/color", 1); put("/input/30/stereo", 0);
        name("/input/31/name", "Snare"); put("/input/31/color", 1); put("/input/31/stereo", 0);
        name("/input/33/name", "Tom");   put("/input/33/color", 1);
        check(sp.stereoFlips == 0, "stereo: the first report is no flip");
        auto ins = u::visibleChannels(sp, u::Row::Input);
        check(ins.size() == 3, "stereo: mono pair shows both channels");

        put("/input/30/stereo", 1);
        check(sp.stereoFlips == 1, "stereo: linking is a flip");
        ins = u::visibleChannels(sp, u::Row::Input);
        check(ins.size() == 2 && ins[0] == 30 && ins[1] == 33, "stereo: the right half is gone");
        check(u::channelOf(sp, u::Row::Input, 31) != nullptr, "stereo: its leaves stay readable");

        put("/input/31/stereo", 1);   // a right half reporting stereo hides nothing
        ins = u::visibleChannels(sp, u::Row::Input);
        check(ins.size() == 2 && ins[1] == 33, "stereo: an odd channel never hides the next");

        put("/input/30/stereo", 0);
        check(sp.stereoFlips == 3, "stereo: unlinking is a flip");   // 31 flipped too
        ins = u::visibleChannels(sp, u::Row::Input);
        check(ins.size() == 3 && ins[1] == 31, "stereo: unlinked, both channels again");
        put("/input/30/stereo", 0);
        check(sp.stereoFlips == 3, "stereo: the same value again is no flip");
    }

    // ── the UF1 side-car's view of TotalMix (RmeUf1) ────────────────────────
    {
        namespace u = reasixty::rme::uf1;
        State s3;
        auto put = [&](const char* addr, float v) {
            Message m; m.address = addr; m.args.push_back(Arg::fromFloat(v)); ingest(s3, m);
        };
        auto name = [&](const char* addr, const char* n) {
            Message m; m.address = addr; m.args.push_back(Arg::fromString(n)); ingest(s3, m);
        };
        name("/output/0/name", "Main");      put("/output/0/color", 1);  put("/output/0/volume", -20.0f);
        name("/output/8/name", "Phones 1");  put("/output/8/color", 1);  put("/output/8/volume", -16.0f);
        name("/output/10/name", "Phones 2"); put("/output/10/color", 1);
        name("/input/0/name", "Voc 1");      put("/input/0/color", 8);
        name("/input/2/name", "Git");        put("/input/2/color", 0);   // hidden
        name("/input/6/name", "Bass");       put("/input/6/color", 5);
        name("/playback/0/name", "AN 1/2");  put("/playback/0/color", 1);
        put("/controlroom/mainout", 0); put("/controlroom/phones1", 8);
        put("/controlroom/phones2", 10); put("/controlroom/phones3", 2);
        put("/mix/in/0/10/fader", -3.7f);
        put("/mix/pb/0/10/fader", -4.1f);

        const auto ins = u::visibleChannels(s3, u::Row::Input);
        check(ins.size() == 2 && ins[0] == 0 && ins[1] == 6,
              "a row walks the VISIBLE channels only (colour 0 skipped)");
        check(u::stepChannel(ins, 0, 1) == 6 && u::stepChannel(ins, 6, 1) == 6
              && u::stepChannel(ins, 6, -5) == 0, "stepping clamps at both ends");
        check(u::stepChannel(ins, 2, 1) == 6 && u::stepChannel(ins, 2, -1) == 0,
              "from a channel that vanished, one detent still moves");

        // ⇨ Outputs (Frank 27.09.): the control room first, Phones 1-4, Speaker
        // B, Main as TotalMix shows them, found by role; then the rest by number.
        {
            State s4;
            auto put4 = [&](const char* addr, float v) {
                Message m; m.address = addr; m.args.push_back(Arg::fromFloat(v)); ingest(s4, m);
            };
            auto out4 = [&](int ch, const char* n) {
                const std::string a = "/output/" + std::to_string(ch);
                Message m; m.address = a + "/name"; m.args.push_back(Arg::fromString(n)); ingest(s4, m);
                put4((a + "/color").c_str(), 1);
            };
            out4(0, "AN 1/2"); out4(2, "AN 3/4"); out4(4, "AN 5/6"); out4(6, "AN 7/8");
            out4(8, "PH 9/10"); out4(10, "PH 11/12"); out4(12, "ADAT 1/2");
            put4("/controlroom/mainout", 4); put4("/controlroom/mainoutb", 6);
            put4("/controlroom/phones1", 0); put4("/controlroom/phones2", 2);
            put4("/controlroom/phones3", 8); put4("/controlroom/phones4", 10);
            const auto outs = u::visibleChannels(s4, u::Row::Output);
            const std::vector<int> want = { 0, 2, 8, 10, 6, 4, 12 };
            check(outs == want, "outputs: Phones 1-4, Speaker B, Main, then the rest");
            const auto key = [&](int ch) { return u::orderKey(s4, u::Row::Output, ch); };
            check(u::stepChannel(outs, 10, 1, key) == 6 && u::stepChannel(outs, 6, 1, key) == 4
                  && u::stepChannel(outs, 4, 1, key) == 12,
                  "the encoder walks the control room in that order, then the rest");
            // Phones 3 hidden meanwhile: one detent on lands on Phones 4, back on Phones 2.
            std::vector<int> gap = outs;
            gap.erase(std::find(gap.begin(), gap.end(), 8));
            check(u::stepChannel(gap, 8, 1, key) == 10 && u::stepChannel(gap, 8, -1, key) == 2,
                  "from a vanished control-room channel, one detent moves by TotalMix' order");
            const auto ins4 = u::visibleChannels(s4, u::Row::Input);
            check(ins4.empty(), "no inputs sent, none listed");
        }

        // A menu lists an output with a role once, as the role (Frank 03.11.2026:
        // Phones 1 twice under one name). A fixed spec on it shows as the role.
        {
            State sm;
            auto putm = [&](const std::string& a, float v) {
                Message m; m.address = a; m.args.push_back(Arg::fromFloat(v)); ingest(sm, m);
            };
            auto namem = [&](const std::string& a, const char* n) {
                Message m; m.address = a; m.args.push_back(Arg::fromString(n)); ingest(sm, m);
            };
            for (int ch : {0, 2, 6, 8}) {
                namem("/output/" + std::to_string(ch) + "/name", "AN");
                putm("/output/" + std::to_string(ch) + "/color", 1);
                putm("/output/" + std::to_string(ch) + "/stereo", 0);
            }
            sm.mainOut = 0; sm.mainOutB = -1;
            sm.phones[0] = 6; sm.phones[1] = -1; sm.phones[2] = -1; sm.phones[3] = -1;
            check(u::roleSpecOf(sm, 0) == "main" && u::roleSpecOf(sm, 6) == "phones1"
                  && u::roleSpecOf(sm, 2).empty() && u::roleSpecOf(sm, -1).empty(),
                  "menu: role word of an output");
            check(u::outputsWithoutRole(sm) == std::vector<int>{2, 8},
                  "menu: outputs with a role are not listed again");
            check(u::menuSpec(sm, "output:6") == "phones1", "menu: a fixed output now a role");
            check(u::menuSpec(sm, "output:2") == "output:2", "menu: a fixed output stays");
            check(u::menuSpec(sm, "phones1") == "phones1" && u::menuSpec(sm, "input:6") == "input:6",
                  "menu: other specs pass through");
        }
        const auto p1 = u::resolveTarget(s3, "phones1");
        check(p1.row == u::Row::Output && p1.ch == 8 && p1.visible, "phones1 is the role");
        const auto p3 = u::resolveTarget(s3, "phones3");
        check(p3.assigned && !p3.visible, "a role on a channel this remote cannot see");
        const auto p4 = u::resolveTarget(s3, "phones4");
        check(!p4.assigned, "a role TotalMix never named");
        const auto fx = u::resolveTarget(s3, "input:6");
        check(fx.row == u::Row::Input && fx.ch == 6 && fx.visible, "a fixed channel");

        check(u::effectiveSubmix(s3, 10) == 10, "a visible output is the submix");
        check(u::effectiveSubmix(s3, 4) == 0, "an unknown one falls back to Main");

        bool known = false;
        check(u::levelDb(s3, u::Row::Input, 0, 10, known) < -3.6 && known,
              "an input's level is its node in the submix");
        u::levelDb(s3, u::Row::Input, 6, 10, known);
        check(!known, "a node TotalMix never sent is unknown, not off");
        check(u::levelAddress(u::Row::Input, 0, 10, true) == "/mix/in/0/10/faderlin"
              && u::levelAddress(u::Row::Playback, 0, 10, false) == "/mix/pb/0/10/fader"
              && u::levelAddress(u::Row::Output, 8, 0, true) == "/output/8/faderlin",
              "level addresses");

        // EQ: off is flat; on gives three bands; the low cut takes its slope.
        check(!u::eqModel(s3, u::Row::Output, 8).on, "no EQ reported = flat");
        put("/output/8/eq/enable", 1); put("/output/8/eq/band1type", 1);
        put("/output/8/eq/band3type", 1); put("/output/8/eq/band1gain", 3);
        put("/output/8/lowcut/enable", 1); put("/output/8/lowcut/freq", 80);
        put("/output/8/lowcut/slope", 3);
        const auto em = u::eqModel(s3, u::Row::Output, 8);
        check(em.on && em.bands.size() == 4, "EQ on: three bands and the low cut");
        check(em.bands[0].kind == uf1eq::Band::Kind::LowShelf
              && em.bands[2].kind == uf1eq::Band::Kind::HighShelf,
              "Shelve is low on band 1 and high on band 3");
        check(em.bands[3].kind == uf1eq::Band::Kind::HighPass && em.bands[3].order == 4
              && em.bands[3].freq == 80.0, "slope index 3 draws 24 dB/oct");
        put("/playback/0/eq/enable", 1);
        check(!u::eqModel(s3, u::Row::Playback, 0).on, "a playback never has an EQ");

        name("/output/2/name", "MADI 49/50"); put("/output/2/color", 1);
        check(u::displayName(s3, u::Row::Output, 2) == "Phones 3",
              "an output with a role is shown by the role, not its strip name");
        check(u::displayName(s3, u::Row::Output, 0) == "Main", "Main by role");
        check(u::displayName(s3, u::Row::Input, 6) == "Bass", "an input by its name");
        put("/input/6/stereo", 1);
        check(s3.inputs[6].stereo && !s3.inputs[0].stereo, "the stereo flag lands per strip");
        check(u::nudgeDb(kDbOff, 1, 0.5) == -64.5, "off climbs to TotalMix' floor first");
        check(u::nudgeDb(kDbOff, 3, 0.5) == -63.5, "and steps on from there");
        check(u::nudgeDb(-60.0, -1, 0.5) == -60.5 && u::nudgeDb(5.8, 2, 0.5) == 6.0,
              "nudges in steps, clamps at +6");
        // TotalMix stops at -64.5 on every channel, and the next step down is
        // off (Frank 25.09.).
        check(u::nudgeDb(-64.3, -1, 0.5) == -64.5, "clamps at -64.5");
        check(u::nudgeDb(-63.0, -10, 0.5) == -64.5, "a big step lands on the floor, not off");
        check(u::nudgeDb(-64.5, -1, 0.5) == kDbOff, "one step below the floor is off");
        check(u::nudgeDb(kDbOff, -1, 0.5) == kDbOff, "off turned down stays off");

        // SOLO sits on the routing, CUT on the strip (side-car, 21.09.).
        check(u::muteAddress(u::Row::Input, 6) == "/input/6/mute"
              && u::muteAddress(u::Row::Playback, 0) == "/playback/0/mute"
              && u::muteAddress(u::Row::Output, 8) == "/output/8/mute",
              "mute is per strip, in all three rows");
        check(u::soloAddress(u::Row::Input, 6, 10) == "/mix/in/6/10/solo"
              && u::soloAddress(u::Row::Playback, 0, 10) == "/mix/pb/0/10/solo",
              "solo goes into the submix");
        check(u::soloAddress(u::Row::Output, 8, 10).empty()
              && u::soloAddress(u::Row::Input, 6, -1).empty(),
              "no solo on an output, none without a submix");
        check(!u::soloed(s3, u::Row::Input, 6, 10), "solo is off until TotalMix says so");
        put("/mix/in/6/10/solo", 1);
        check(u::soloed(s3, u::Row::Input, 6, 10) && !u::soloed(s3, u::Row::Input, 6, 8),
              "solo lands per node, not per strip");
        check(u::panAddress(u::Row::Input, 6, 10) == "/mix/in/6/10/balpan"
              && u::panAddress(u::Row::Output, 8, 10) == "/output/8/balpan"
              && u::panAddress(u::Row::Input, 6, -1).empty(),
              "pan: an input pans into the submix, an output pans itself");
        bool pk = true;
        u::panValue(s3, u::Row::Input, 6, 10, pk);
        check(!pk, "pan unknown until TotalMix says so");
        put("/mix/in/6/10/balpan", -0.5f);
        check(u::panValue(s3, u::Row::Input, 6, 10, pk) == -0.5 && pk,
              "a node's pan lands per submix");
        put("/output/8/balpan", 0.25f);
        check(u::panValue(s3, u::Row::Output, 8, -1, pk) == 0.25 && pk,
              "an output's pan is its own strip leaf");
        put("/mix/in/6/10/solo", 0);
        check(!u::soloed(s3, u::Row::Input, 6, 10), "and turns off again");
    }

    // ── the channel view (RmeStrip), 21.09. ─────────────────────────────────
    {
        namespace sp = reasixty::rme::strip;
        using Row = reasixty::rme::uf1::Row;
        State s;
        auto put = [&](const char* addr, float v) {
            Message m; m.address = addr; m.args.push_back(Arg::fromFloat(v)); ingest(s, m);
        };
        auto name = [&](const char* addr, const char* n) {
            Message m; m.address = addr; m.args.push_back(Arg::fromString(n)); ingest(s, m);
        };
        // Input 8 is a mono mic channel, input 30 a stereo pair (31 = right half).
        name("/input/8/name", "Kick"); put("/input/8/gain", 30); put("/input/8/48v", 1);
        put("/input/8/phase", 0); put("/input/8/eq/band1gain", 2);
        put("/input/8/dynamics/compthres", -20);
        name("/input/30/name", "Keys"); put("/input/30/stereo", 1);
        put("/input/30/gain", 10); put("/input/30/width", 1); put("/input/30/msproc", 0);
        put("/input/30/phase", 0); put("/input/31/phase", 1);

        check(s.inputs[8].leaf("gain") && *s.inputs[8].leaf("gain") == 30.0,
              "every numeric leaf lands in the channel");
        check(!s.inputs[8].leaf("name"), "a name is not a leaf");
        State copy = s;
        put("/input/8/gain", 31);
        check(*copy.inputs[8].leaf("gain") == 30.0 && *s.inputs[8].leaf("gain") == 31.0,
              "a snapshot keeps its values when the live state moves on");

        const sp::Param* width  = sp::find("width");
        const sp::Param* phaseR = sp::find("phaseR");
        const sp::Param* gain   = sp::find("gain");
        check(width && phaseR && gain && !sp::find("nope") && !sp::find(""),
              "catalogue finds known ids, and only those");
        check(!sp::available(s, Row::Input, 8, *width) && sp::available(s, Row::Input, 30, *width),
              "width only on a stereo strip");
        check(!sp::available(s, Row::Input, 8, *phaseR) && sp::available(s, Row::Input, 30, *phaseR),
              "Phase R only on a stereo strip");
        double v = 0;
        check(sp::value(s, Row::Input, 30, *phaseR, v) && v == 1.0,
              "Phase R reads the right half, index + 1");
        check(sp::label(s, Row::Input, 8, *sp::find("phase")) == "Phase"
              && sp::label(s, Row::Input, 30, *sp::find("phase")) == "Phase L",
              "a mono strip's phase has no L");

        const auto pages = reasixty::rme::defaultStripPages();
        const auto mono = sp::views(s, Row::Input, 8, pages);
        std::vector<std::string> names;
        for (const auto& v : mono) names.push_back(v.name);
        check(names == std::vector<std::string>{ "Input", "EQ 1", "Dyn" },
              "pages follow what TotalMix reported: Input, EQ 1, Dyn");
        check(mono[1].graph && !mono[0].graph && !mono[2].graph,
              "a view draws the graph when it carries EQ or low cut");

        // ⇨ Input and Input 2 are packed (Frank 27.09.). The stereo pair: pots
        // Gain, Width; keys Phase L, Phase R, M/S from Input 2, and Stereo in
        // its one place, the fourth key (Frank 29.10.).
        const auto st2 = sp::views(s, Row::Input, 30, pages);
        check(!st2.empty() && st2[0].name == "Input" && st2[0].id == 0
              && st2[0].pots[0] == gain && st2[0].pots[1] == width && !st2[0].pots[2]
              && st2[0].keys[0] == sp::find("phase") && st2[0].keys[1] == phaseR
              && st2[0].keys[2] == sp::find("msproc") && st2[0].keys[3] == sp::find("stereo")
              && st2.size() == 1,
              "a stereo strip's Input 2 moves up into Input's empty slots");

        // Frank's T2: a mono line input with FX Send, Phase and Stereo only.
        // Two pages before, each nearly empty; one now.
        name("/input/2/name", "T2"); put("/input/2/fxsend", -10);
        put("/input/2/phase", 0); put("/input/2/stereo", 0);
        const auto t2 = sp::views(s, Row::Input, 2, pages);
        check(t2.size() == 1 && t2[0].name == "Input"
              && t2[0].pots[0] == sp::find("fxsend") && !t2[0].pots[1]
              && t2[0].keys[0] == sp::find("phase") && !t2[0].keys[1] && !t2[0].keys[2]
              && t2[0].keys[3] == sp::find("stereo"),
              "T2 gets one page: FX Send, Phase, and Stereo on the fourth key");

        // More than four keys spill onto a second view, named after Input 2.
        name("/input/12/name", "Mic"); put("/input/12/gain", 20);
        put("/input/12/48v", 0); put("/input/12/pad", 0); put("/input/12/phase", 0);
        put("/input/12/stereo", 0); put("/input/12/instrument", 0); put("/input/12/autoset", 0);
        const auto mic = sp::views(s, Row::Input, 12, pages);
        check(mic.size() == 2 && mic[0].name == "Input" && mic[1].name == "Input 2"
              && mic[1].id == 1 && mic[0].keys[3] == sp::find("stereo")
              && mic[1].keys[0] == sp::find("instrument") && mic[1].keys[1] == sp::find("autoset")
              && mic[0].pots[0] == gain && !mic[1].pots[0],
              "the fifth key opens Input 2, in page order");

        // A stereo mic pair: 48V, Pad, Phase L, Phase R and Stereo want the first
        // view. Stereo keeps the fourth key, Phase R moves on (Frank 29.10.:
        // Stereo was on the second view, "fehlt").
        name("/input/40/name", "OH"); put("/input/40/stereo", 1); put("/input/40/gain", 30);
        put("/input/40/48v", 1); put("/input/40/pad", 0); put("/input/40/phase", 0);
        put("/input/41/phase", 0); put("/input/40/msproc", 0);
        const auto oh = sp::views(s, Row::Input, 40, pages);
        check(oh.size() == 2 && oh[0].keys[0] == sp::find("48v") && oh[0].keys[1] == sp::find("pad")
              && oh[0].keys[2] == sp::find("phase") && oh[0].keys[3] == sp::find("stereo")
              && oh[1].keys[0] == phaseR && oh[1].keys[1] == sp::find("msproc"),
              "a stereo mic pair has Stereo on the fourth key too");

        // A page on its own stays as written, slot for slot: an output with Pan
        // and Delay but no crossfeed keeps Delay on pot 2.
        name("/output/4/name", "Out"); put("/output/4/balpan", 0); put("/output/4/delay", 1);
        const auto out = sp::views(s, Row::Output, 4, pages);
        check(out.size() == 1 && out[0].name == "Output" && out[0].id == 9 * 8
              && out[0].pots[1] == sp::find("delay") && out[0].pots[0] == sp::find("crossfeed"),
              "a lone page keeps its slots");

        // ⇨ PAN OFF THE OUTPUT PAGE, FX RET ON IT (Frank 01.10.2026): Pan rides
        // the V-Pot above the fader, so an output with all five gets ONE view,
        // Xfeed, Delay, Ref Lvl, FX Ret, and no page of its own for FX Ret.
        name("/output/6/name", "Full"); put("/output/6/balpan", 0); put("/output/6/crossfeed", 0);
        put("/output/6/delay", 0); put("/output/6/reflevel", 1); put("/output/6/fxreturn", -10);
        const auto full = sp::views(s, Row::Output, 6, pages);
        const sp::View* v9 = full.empty() ? nullptr : &full.back();
        bool anyPan = false;
        for (const auto& v : full)
            for (const auto* q : v.pots) if (q == sp::find("balpan")) anyPan = true;
        check(v9 && v9->name == "Output" && v9->pots[0] == sp::find("crossfeed")
              && v9->pots[2] == sp::find("reflevel") && v9->pots[3] == sp::find("fxreturn")
              && !anyPan,
              "FX Ret after Xfeed, Delay, Ref Lvl on the Output page, no Pan on a page");
        check(sp::nudge(s, Row::Output, 6, *sp::find("fxreturn"), 2).at(0).first
                  == "/output/6/fxreturn",
              "FX Ret writes the output's own fxreturn");
        check(sp::pageShowsGraph(pages[3]) && sp::pageShowsGraph(pages[2])
              && !sp::pageShowsGraph(pages[0]) && !sp::pageShowsGraph(pages[6]),
              "EQ and Low Cut pages draw the graph, the rest do not");
        check(!sp::pageAllowsRow(pages[0], Row::Output) && sp::pageAllowsRow(pages[0], Row::Playback)
              && sp::pageAllowsRow(pages[9], Row::Output) && !sp::pageAllowsRow(pages[9], Row::Input),
              "Input pages are in/pb, the Output page is out");

        auto w = sp::nudge(s, Row::Input, 8, *gain, 3);
        check(w.size() == 1 && w[0].first == "/input/8/gain" && w[0].second == 34.0f,
              "gain moves in whole dB on a mono strip");
        w = sp::nudge(s, Row::Input, 30, *gain, -2);
        check(w.size() == 2 && w[0].first == "/input/30/gain" && w[1].first == "/input/31/gain"
              && w[1].second == 8.0f, "gain goes to both halves of a stereo pair");
        w = sp::nudge(s, Row::Input, 8, *gain, -100);
        check(w.size() == 1 && w[0].second == 0.0f, "clamped at the bottom");
        w = sp::press(s, Row::Input, 30, *phaseR);
        check(w.size() == 1 && w[0].first == "/input/31/phase" && w[0].second == 0.0f,
              "Phase R toggles the right half only");
        w = sp::press(s, Row::Input, 8, *sp::find("48v"));
        check(w.size() == 1 && w[0].second == 0.0f, "a key toggles");
        put("/input/8/eq/band1type", 3);
        w = sp::press(s, Row::Input, 8, *sp::find("b1type"));
        check(w.size() == 1 && w[0].second == 0.0f, "a list key wraps round");
        put("/input/8/eq/band1freq", 1000);
        w = sp::nudge(s, Row::Input, 8, *sp::find("b1freq"), 12);
        check(w.size() == 1 && std::fabs(w[0].second - 2000.0f) < 0.5f,
              "twelve detents are one octave");
        check(sp::nudge(s, Row::Input, 8, *width, 1).empty(), "nothing to nudge where it is absent");
        put("/input/8/eq/band1gain", 2);
        w = sp::nudge(s, Row::Input, 8, *sp::find("b1gain"), 1, 0.25);
        check(w.size() == 1 && std::fabs(w[0].second - 2.125f) < 1e-4f,
              "Fine quarters a continuous step");
        put("/input/8/eq/band1type", 0);
        w = sp::nudge(s, Row::Input, 8, *sp::find("b1type"), 1, 0.25);
        check(w.size() == 1 && w[0].second == 1.0f, "Fine leaves a list step whole");
        check(sp::stepsWhole(*sp::find("b1type")) && sp::stepsWhole(*sp::find("crossfeed"))
              && !sp::stepsWhole(*sp::find("b1gain")), "lists and numbers step per detent");
        put("/input/30/width", 0.0f);
        w = sp::nudge(s, Row::Input, 30, *width, -100);
        check(w.size() == 1 && w[0].second == -1.0f, "width reaches -1 (swapped)");

        check(sp::format(*sp::find("b1freq"), Row::Input, 1200) == "1.20 kHz"
              && sp::format(*sp::find("compratio"), Row::Input, 4) == "4.0:1"
              && sp::format(*sp::find("balpan"), Row::Output, -0.5) == "L50"
              && sp::format(*sp::find("reflevel"), Row::Output, 1) == "+4 dBu"
              && sp::format(*sp::find("reflevel"), Row::Input, 1) == "LoGain",
              "values read as TotalMix shows them");
        check(sp::format(*sp::find("fxsend"), Row::Input, -65.0) == "-",
              "an FX send that is off reads \"-\", as in TotalMix (25.09.)");
        check(sp::sendChanAddress(Row::Playback, 4) == "/sendchan/playback/4", "sendchan");
        // V-Pot push = neutral (22.09.): 0 dB where the range holds it, width 1,
        // pan centre; nothing where no default is belegt.
        put("/input/8/eq/band1gain", 4.5f);
        w = sp::resetWrites(s, Row::Input, 8, *sp::find("b1gain"));
        check(w.size() == 1 && w[0].first == "/input/8/eq/band1gain" && w[0].second == 0.0f,
              "push resets an EQ gain to 0 dB");
        w = sp::resetWrites(s, Row::Input, 30, *gain);
        check(w.size() == 2 && w[0].second == 0.0f, "preamp gain to 0 dB, both halves");
        put("/input/30/width", 0.3f);
        w = sp::resetWrites(s, Row::Input, 30, *width);
        check(w.size() == 1 && w[0].second == 1.0f, "width back to stereo");
        put("/input/8/eq/band1freq", 250); put("/input/8/eq/band1type", 0);
        w = sp::resetWrites(s, Row::Input, 8, *sp::find("b1freq"));
        check(w.size() == 1 && w[0].second == 80.0f, "band 1 back to 80 Hz");
        w = sp::resetWrites(s, Row::Input, 8, *sp::find("b1type"));
        check(w.size() == 1 && w[0].second == 1.0f, "band 1 back to Shelf");
        w = sp::resetWrites(s, Row::Input, 8, *sp::find("compthres"));
        check(w.size() == 1 && w[0].second == -30.0f, "Frank's threshold wins over 0 dB");

        // rme.json carries the pages, and a v3 file without them keeps the factory set.
        Config c;
        c.stripPages[0].pots[3] = "fxsend";
        c.stripPages.push_back({ "Mine", "out", { "delay", "", "", "" }, { "", "", "", "" } });
        Config r;
        check(configFromJson(configToJson(c), r) && r.stripPages.size() == c.stripPages.size()
              && r.stripPages[0].pots[3] == "fxsend" && r.stripPages.back().name == "Mine"
              && r.stripPages.back().rows == "out" && r.stripPages.back().pots[1].empty(),
              "strip pages survive the round trip, empty slots included");
        Config v3;
        configFromJson("{\"version\": 3}", v3);
        check(v3.stripPages.size() == pages.size(), "a file without pages keeps the factory set");
    }


    // ── snapshot and layout names (TotalMix' state file, not OSC) ────────────
    // Lines 70-86 of Frank's last.FirefaceUFX+23802132.xml, 2026-09-22, bytes
    // as they are on disk: the file is LATIN-1, so "\xF6" is one byte there.
    {
        const std::string xml =
            "\t\t\t<val e=\"SnapshotName 0\" v=\"Mix\"/>\n"
            "\t\t\t<val e=\"LayoutName 0\" v=\"All\"/>\n"
            "\t\t\t<val e=\"SnapshotName 3\" v=\"Uncr\xF6wned\"/>\n"
            "\t\t\t<val e=\"LayoutName 3\" v=\"Tracking\"/>\n"
            "\t\t\t<val e=\"SnapshotName 6\" v=\"Drums &amp; Bass\"/>\n"
            "\t\t\t<val e=\"SnapshotName 7\" v=\"\"/>\n"
            "\t\t\t<val e=\"LastLayoutPrest\" v=\"3\"/>\n";
        Names n;
        check(parseNames(xml, n), "a state file with names parses");
        check(n.snapshot[0] == "Mix" && n.layout[3] == "Tracking", "names by slot, 0-based");
        check(n.snapshot[3] == "Uncr\xC3\xB6wned", "Latin-1 byte F6 arrives as UTF-8 C3 B6");
        check(n.snapshot[6] == "Drums & Bass", "XML entities unescaped");
        check(snapshotName(n, 7) == "Snapshot 8" && layoutName(n, 1) == "Layout 2",
              "an empty or missing name falls back to the 1-based number");
        Names u;
        parseNames("<val e=\"SnapshotName 1\" v=\"Gr\xC3\xBCn\"/>", u);
        check(u.snapshot[1] == "Gr\xC3\xBCn", "a value that already is UTF-8 is left alone");
        Names none;
        check(!parseNames("<General/>", none), "no names, no parse");
    }

    // ── which state file: the device TotalMix shows (forum, 24.11.2026) ──────
    // rme.totalmix.default.xml line 331 on Frank's Mac, 2026-11-25.
    {
        check(stateFileKey("Fireface UFX+ (23802132)") == "FirefaceUFX+23802132",
              "the device name without spaces and brackets is the file's");
        check(stateFileKey("Fireface UFX III (12345678)") == "FirefaceUFXIII12345678",
              "a UFX III's name as its file has it (forum)");
        const std::string def =
            "\t<Default0>\n\t\t<Cache0>\n"
            "\t\t\t<val e=\"TwoRowLower\" v=\"0\"/>\n"
            "\t\t\t<val e=\"DeviceName\" v=\"Fireface UFX III (12345678)\"/>\n"
            "\t\t</Cache0>\n\t</Default0>\n";
        check(shownDevice(def) == "Fireface UFX III (12345678)", "DeviceName read");
        check(shownDevice("<Default0/>").empty(), "no DeviceName, no device");
        // Two UFX III after a warranty swap, the old one's file written last.
        const std::vector<StateFile> two = {
            { "last.FirefaceUFXIII12345678.xml", 100 },
            { "last.FirefaceUFXIII87654321.xml", 200 },
            { "last.Fireface80098765.xml", 50 },
        };
        check(pickStateFile(two, "Fireface UFX III (12345678)") == "last.FirefaceUFXIII12345678.xml",
              "the shown device's file wins over a newer one");
        check(pickStateFile(two, "") == "last.FirefaceUFXIII87654321.xml",
              "without a device name: the newest, as before");
        check(pickStateFile(two, "Babyface Pro (1)") == "last.FirefaceUFXIII87654321.xml",
              "a device without a file: the newest");
        check(pickStateFile({}, "Fireface UFX III (12345678)").empty(), "no files, nothing");
    }

        // ⛔ Band 1 and band 3 do not share indices 2 and 3. Frank measured both at
    // the mixer on 2026-09-25 after the surface offered a high-pass and set a
    // low-pass: index 2 is "the pass filter of this band", and the bands sit at
    // opposite ends. The note this replaced said "both the same", which had read
    // band 1 and assumed band 3 mirrored it, and the same wrong order had been
    // copied into two sources and three documents.
    {
        using K = uf1eq::Band::Kind;
        auto kindAt = [](reasixty::rme::uf1::Row row, int type) {
            reasixty::rme::State st;
            auto& m = (row == reasixty::rme::uf1::Row::Output) ? st.outputs : st.inputs;
            auto& ch = m[0];
            ch.name = "ch";
            ch.seen = true;
            ch.eq.seen = true;
            ch.eq.on   = true;
            ch.eq.type1 = type;
            ch.eq.type3 = type;
            const auto mod = reasixty::rme::uf1::eqModel(st, row, 0);
            return mod;
        };
        const auto r = reasixty::rme::uf1::Row::Output;
        const auto t2 = kindAt(r, 2);
        const auto t3 = kindAt(r, 3);
        check(t2.bands.size() >= 3, "eq: three bands modelled");
        if (t2.bands.size() >= 3) {
            check(t2.bands[0].kind == K::HighPass, "band 1 type 2 is a high-pass");
            check(t2.bands[2].kind == K::LowPass,  "band 3 type 2 is a LOW-pass");
        }
        if (t3.bands.size() >= 3) {
            check(t3.bands[0].kind == K::LowPass,  "band 1 type 3 is a low-pass");
            check(t3.bands[2].kind == K::HighPass, "band 3 type 3 is a HIGH-pass");
        }
    }

    // ── the FX row: Reverb and Echo (29.09.2026) ────────────────────────────
    // Values are what TotalMix reported and took on 29.09. (plan section
    // "Gemessen"). Every "Output or the rest" helper gets its FX branch pinned.
    {
        namespace u  = reasixty::rme::uf1;
        namespace sp = reasixty::rme::strip;
        using Row = u::Row;
        State s;
        auto put = [&](const char* a, float v) {
            Message m; m.address = a; m.args.push_back(Arg::fromFloat(v)); ingest(s, m);
        };
        for (const auto& [a, v] : std::vector<std::pair<const char*, float>>{
                 {"/reverb/enable", 1}, {"/reverb/type", 2}, {"/reverb/predelay", 20},
                 {"/reverb/lowcut", 20}, {"/reverb/highcut", 18000}, {"/reverb/attack", 100},
                 {"/reverb/hold", 80}, {"/reverb/release", 200}, {"/reverb/roomscale", 1},
                 {"/reverb/time", 3}, {"/reverb/highdamp", 18000}, {"/reverb/smooth", 100},
                 {"/reverb/volume", -3}, {"/reverb/width", 0.6f},
                 {"/echo/enable", 0}, {"/echo/type", 0}, {"/echo/delay", 0.6f},
                 {"/echo/feedback", 20}, {"/echo/highcut", 0}, {"/echo/volume", -3},
                 {"/echo/width", 0.6f}})
            put(a, v);

        // State and the row helpers.
        check(s.fx.size() == 2 && s.fx[0].leaves->size() == 14 && s.fx[1].leaves->size() == 7,
              "fx: 14 reverb and 7 echo fields land as leaves");
        check(u::visibleChannels(s, Row::Fx) == std::vector<int>{0, 1}
              && u::displayName(s, Row::Fx, 0) == "Reverb" && u::displayName(s, Row::Fx, 1) == "Echo",
              "fx: two visible channels, Reverb then Echo");
        check(u::visibleChannels(s, Row::Output).empty() && s.inputs.empty() && s.playbacks.empty(),
              "fx: nothing leaks into the mixer rows");
        check(std::string(u::rowName(Row::Fx)) == "FX" && u::rowAt(9) == Row::Fx
              && u::rowAt(-1) == Row::Input && u::kRowCount == 4 && u::kMixerRowCount == 3,
              "fx: fourth row, clamped into range");
        bool k = false;
        check(u::levelDb(s, Row::Fx, 1, -1, k) == -3.0 && k, "fx: the fader reads volume");
        check(u::levelAddress(Row::Fx, 0, -1, true) == "/reverb/volume"
              && u::levelAddress(Row::Fx, 1, 10, false) == "/echo/volume"
              && !u::levelTakesFaderlin(Row::Fx) && u::levelTakesFaderlin(Row::Output),
              "fx: volume is dB only, whatever faderlin asks for");
        check(u::muteAddress(Row::Fx, 0) == "/reverb/enable"
              && !u::muted(s, Row::Fx, 0) && u::muted(s, Row::Fx, 1),
              "fx: muted means switched off");
        const auto mt0 = u::muteToggle(s, Row::Fx, 0), mt1 = u::muteToggle(s, Row::Fx, 1);
        check(mt0.first == "/reverb/enable" && mt0.second == 0.0f
              && mt1.first == "/echo/enable" && mt1.second == 1.0f,
              "fx: CUT writes enable, inverted");
        check(u::soloAddress(Row::Fx, 0, 10).empty() && !u::soloed(s, Row::Fx, 0, 10),
              "fx: no solo");
        check(u::panAddress(Row::Fx, 1, -1) == "/echo/width" && u::panIsWidth(Row::Fx)
              && !u::panIsWidth(Row::Output), "fx: the pan pot is the width");
        k = false;
        check(std::fabs(u::panValue(s, Row::Fx, 0, -1, k) - 0.6) < 1e-6 && k, "fx: width value");
        check(!u::eqModel(s, Row::Fx, 0).on, "fx: no EQ graph");
        check(sp::sendChanAddress(Row::Fx, 0).empty(), "fx: no /sendchan");

        // The channel view: what shows depends on the channel and the type.
        const auto pages = reasixty::rme::defaultStripPages();
        auto idsOf = [&](int ch) {
            std::vector<std::string> ids;
            for (const auto& v : sp::views(s, Row::Fx, ch, pages))
                for (const sp::Param* p : v.pots) if (p) ids.push_back(p->id);
            return ids;
        };
        auto names = [&](int ch) {
            std::vector<std::string> n;
            for (const auto& v : sp::views(s, Row::Fx, ch, pages)) n.push_back(v.name);
            return n;
        };
        // Large Room: Type, PreDelay, Room Scale, Low Cut, High Cut, Smooth.
        check(idsOf(0) == std::vector<std::string>{"rev_type", "rev_predelay", "rev_roomscale",
                                                   "rev_lowcut", "rev_highcut", "rev_smooth",
                                                   "rev_width"}
              && names(0) == std::vector<std::string>{"Reverb", "Reverb 2"},
              "fx: Large Room shows Room Scale and High Cut, in TotalMix' order");
        put("/reverb/type", 12);   // Envelope
        check(idsOf(0) == std::vector<std::string>{"rev_type", "rev_predelay", "rev_lowcut",
                                                   "rev_highcut", "rev_smooth", "rev_width",
                                                   "rev_attack", "rev_hold", "rev_release"},
              "fx: Envelope adds Attack, Hold, Release, drops Room Scale");
        put("/reverb/type", 13);   // Gated
        const auto gated = idsOf(0);
        check(std::find(gated.begin(), gated.end(), "rev_attack") == gated.end()
              && std::find(gated.begin(), gated.end(), "rev_hold") != gated.end()
              && std::find(gated.begin(), gated.end(), "rev_release") != gated.end(),
              "fx: Gated has Hold and Release, no Attack (TotalMix, not the manual)");
        put("/reverb/type", 14);   // Space
        check(idsOf(0) == std::vector<std::string>{"rev_type", "rev_predelay", "rev_time",
                                                   "rev_lowcut", "rev_highdamp", "rev_smooth",
                                                   "rev_width"},
              "fx: Space has Time and High Damp, no High Cut, no Room Scale");
        put("/reverb/type", 4);    // Shorty
        check(idsOf(0).size() == 7 && idsOf(0)[2] == "rev_roomscale",
              "fx: Shorty is room-like");
        check(idsOf(1) == std::vector<std::string>{"echo_type", "echo_delay", "echo_bpm",
                                                   "echo_feedback", "echo_width", "echo_highcut"}
              && names(1) == std::vector<std::string>{"Echo", "Echo 2"},
              "fx: Echo in TotalMix' order: Delay, BPM, Feedback, Width, High Cut");
        const auto ev = sp::views(s, Row::Fx, 1, pages);
        check(ev.size() == 2 && ev[0].keys[0] == sp::find("echo_on"), "fx: Echo's key is on/off");

        // ⇨ BPM IS THE DELAY, SEEN AS A TEMPO (Frank 29.09.). 0.6 s = 100 bpm; one
        // detent up is 101 bpm, written back as seconds; the delay pot moves it too.
        double bpm = 0;
        check(sp::value(s, Row::Fx, 1, *sp::find("echo_bpm"), bpm) && std::fabs(bpm - 100.0) < 1e-3
              && sp::format(*sp::find("echo_bpm"), Row::Fx, bpm) == "100 bpm",
              "fx: 0.6 s reads 100 bpm");
        auto bw = sp::nudge(s, Row::Fx, 1, *sp::find("echo_bpm"), 1);
        check(bw.size() == 1 && bw[0].first == "/echo/delay"
              && std::fabs(bw[0].second - 60.0f / 101.0f) < 1e-5f,
              "fx: a bpm detent writes the delay in seconds");
        ingest(s, localEcho("/echo/delay", 0.25f));
        check(sp::value(s, Row::Fx, 1, *sp::find("echo_bpm"), bpm) && std::fabs(bpm - 240.0) < 1e-3,
              "fx: moving the delay moves the bpm");
        bw = sp::nudge(s, Row::Fx, 1, *sp::find("echo_bpm"), -1000);
        check(bw.size() == 1 && std::fabs(bw[0].second - 2.0f) < 1e-5f,
              "fx: bpm stops at 30, the delay's 2.0 s");
        ingest(s, localEcho("/echo/delay", 0.6f));
        check(sp::format(*sp::find("rev_width"), Row::Fx, 0.6) == "+0.60"
              && sp::resetWrites(s, Row::Fx, 0, *sp::find("rev_width")).at(0).second == 1.0f
              && sp::nudge(s, Row::Fx, 1, *sp::find("echo_width"), 1).at(0).first == "/echo/width",
              "fx: width in the STRIP, +0.60 as TotalMix writes it, push = stereo");
        check(!sp::available(s, Row::Fx, 1, *sp::find("rev_predelay"))
              && !sp::available(s, Row::Fx, 0, *sp::find("echo_type"))
              && !sp::available(s, Row::Input, 0, *sp::find("rev_type")),
              "fx: reverb and echo controls stay on their own channel");

        // Writes and text.
        auto w = sp::nudge(s, Row::Fx, 0, *sp::find("rev_predelay"), 5);
        check(w.size() == 1 && w[0].first == "/reverb/predelay" && w[0].second == 25.0f,
              "fx: a pot writes /reverb/<leaf>");
        w = sp::nudge(s, Row::Fx, 0, *sp::find("rev_type"), 1);
        check(w.size() == 2 && w[0].first == "/reverb/type" && w[0].second == 5.0f
              && w[1].first == "/sendall",
              "fx: a reverb type asks for everything again (it loads its own values)");
        w = sp::nudge(s, Row::Fx, 0, *sp::find("rev_type"), 100);
        check(!w.empty() && w[0].second == 14.0f, "fx: the type stops at Space, never past 14");
        w = sp::nudge(s, Row::Fx, 1, *sp::find("echo_type"), 1);
        check(w.size() == 1 && w[0].first == "/echo/type", "fx: the echo type does not");
        w = sp::press(s, Row::Fx, 1, *sp::find("echo_on"));
        check(w.size() == 1 && w[0].first == "/echo/enable" && w[0].second == 1.0f,
              "fx: the Echo key switches it on");
        check(sp::format(*sp::find("rev_smooth"), Row::Fx, 100) == "100%"
              && sp::format(*sp::find("rev_roomscale"), Row::Fx, 1.5) == "1.50"
              && sp::format(*sp::find("echo_delay"), Row::Fx, 0.25) == "0.25 s"
              && sp::format(*sp::find("rev_time"), Row::Fx, 3) == "3.0 s"
              && sp::format(*sp::find("risetime"), Row::Input, 5) == "5.0 s"
              && sp::format(*sp::find("rev_type"), Row::Fx, 7) == "OldSchl"
              && sp::format(*sp::find("echo_highcut"), Row::Fx, 3) == "8k",
              "fx: values read like TotalMix");
        for (const char* id : { "rev_on", "rev_type", "rev_predelay", "rev_roomscale", "rev_time",
                                "rev_lowcut", "rev_highcut", "rev_highdamp", "rev_smooth",
                                "rev_attack", "rev_hold", "rev_release", "echo_on", "echo_type",
                                "echo_delay", "echo_feedback", "echo_highcut", "fxreturn",
                                "rev_width", "echo_width", "echo_bpm" }) {
            const sp::Param* p = sp::find(id);
            check(p && std::strlen(p->label) <= 8, id);
        }

        // Our own write comes back into the state (TotalMix does not echo it).
        ingest(s, localEcho("/reverb/predelay", 42.0f));
        check(*s.fx[0].leaf("predelay") == 42.0, "fx: localEcho folds a write in");
        {
            Message m; m.address = "/reverb/type"; m.args.push_back(Arg::fromString("Large"));
            check(!ingest(s, m) && *s.fx[0].leaf("type") == 4.0,
                  "fx: a text value is not a number and changes nothing");
            Message bare; bare.address = "/echo/"; bare.args.push_back(Arg::fromFloat(1));
            check(!ingest(s, bare) && s.fx[1].leaves->size() == 7, "fx: no field, no leaf");
        }
    }

    // ── rme.json v5 + v6: the FX pages reach existing files, FX Ret moves onto
    // the Output page and Pan leaves it ───────────────────────────────────────
    {
        using reasixty::rme::StripPage;
        const std::string oldOut[4] = { "balpan", "crossfeed", "delay", "reflevel" };
        auto names = [](const std::vector<StripPage>& v) {
            std::vector<std::string> n;
            for (const auto& p : v) n.push_back(p.name);
            return n;
        };
        auto outPots = [](const std::vector<StripPage>& v) {
            for (const auto& p : v)
                if (p.name == "Output")
                    return p.pots[0] + "," + p.pots[1] + "," + p.pots[2] + "," + p.pots[3];
            return std::string();
        };
        const std::string newOutPots = "crossfeed,delay,reflevel,fxreturn";

        // A v4 list: the factory pages up to "Output" with the old pots, nothing after.
        std::vector<StripPage> v4 = reasixty::rme::defaultStripPages();
        v4.erase(std::remove_if(v4.begin(), v4.end(), [](const StripPage& p) {
                     return p.name == "Reverb" || p.name == "Reverb 2" || p.name == "Reverb 3"
                         || p.name == "Echo" || p.name == "Echo 2"; }),
                 v4.end());
        for (auto& p : v4) if (p.name == "Output") std::copy(oldOut, oldOut + 4, p.pots);
        check(v4.size() == 10 && v4.back().name == "Output", "v4 list as an old file has it");
        auto up = v4;
        reasixty::rme::upgradeStripPagesToV5(up);
        auto n = names(up);
        check(up.size() == 15 && n[9] == "Output" && n[10] == "Reverb" && n[14] == "Echo 2",
              "v5: FX pages at the end, no Output 2 any more");
        reasixty::rme::upgradeStripPagesToV6(up);
        check(up.size() == 15 && outPots(up) == newOutPots, "v6 on a v4 list: FX Ret, no Pan");
        auto twice = up;
        reasixty::rme::upgradeStripPagesToV5(twice);
        reasixty::rme::upgradeStripPagesToV6(twice);
        check(names(twice) == names(up) && outPots(twice) == newOutPots,
              "v5 + v6: running them again changes nothing");

        // Frank's v5 file: Output with Pan, Output 2 with FX Ret alone, FX pages.
        std::vector<StripPage> v5 = v4;
        {
            StripPage o2; o2.name = "Output 2"; o2.rows = "out"; o2.pots[0] = "fxreturn";
            v5.push_back(o2);
            reasixty::rme::upgradeStripPagesToV5(v5);        // the FX pages after it
        }
        check(v5.size() == 16 && names(v5)[10] == "Output 2", "v5 list as Frank's file has it");
        auto v5up = v5;
        reasixty::rme::upgradeStripPagesToV6(v5up);
        n = names(v5up);
        check(v5up.size() == 15 && outPots(v5up) == newOutPots
              && std::find(n.begin(), n.end(), "Output 2") == n.end(),
              "v6: Output 2 goes, FX Ret moves onto the Output page");

        // Pages the user arranged stay as they are.
        auto ownO2 = v5;
        for (auto& p : ownO2) if (p.name == "Output 2") p.pots[1] = "delay";
        reasixty::rme::upgradeStripPagesToV6(ownO2);
        check(ownO2.size() == 16 && outPots(ownO2) == "balpan,crossfeed,delay,reflevel",
              "v6: an Output 2 of the user's own keeps everything");
        auto ownOut = v5;
        for (auto& p : ownOut) if (p.name == "Output") p.pots[0] = "delay";
        reasixty::rme::upgradeStripPagesToV6(ownOut);
        check(ownOut.size() == 16 && outPots(ownOut) == "delay,crossfeed,delay,reflevel",
              "v6: an Output page of the user's own keeps everything");

        // Through the file.
        Config c;
        std::string j = configToJson(c);
        check(j.find("\"version\": 6") != std::string::npos, "rme.json is written as v6");
        auto withVersion = [](std::string js, const char* ver) {
            const auto a = js.find("\"version\": 6");
            js.replace(a, 12, std::string("\"version\": ") + ver);
            return js;
        };
        Config franks; franks.stripPages = v5;
        Config fromV5;
        check(configFromJson(withVersion(configToJson(franks), "5"), fromV5)
              && fromV5.stripPages.size() == 15 && outPots(fromV5.stripPages) == newOutPots,
              "v5 file: Output 2 folded into the Output page on load");
        Config fromV6;
        check(configFromJson(configToJson(franks), fromV6) && fromV6.stripPages.size() == 16,
              "v6 file: pages are taken as written");
        auto noFx = [](std::string js) {
            for (const char* nm : { "Reverb 3", "Reverb 2", "Reverb", "Echo 2", "Echo" }) {
                const std::string key = std::string("{ \"name\": \"") + nm + "\"";
                const auto s0 = js.find(key);
                if (s0 == std::string::npos) continue;
                auto e = js.find('\n', s0);
                js.erase(s0, e - s0 + 1);
            }
            if (const auto tc = js.find(",\n  ]"); tc != std::string::npos) js.erase(tc, 1);
            return js;
        };
        Config fromV4;
        check(configFromJson(withVersion(noFx(j), "4"), fromV4) && fromV4.stripPages.size() == 15,
              "v4 file: the upgrade adds the five FX pages");
        Config fromV5NoFx;
        check(configFromJson(withVersion(noFx(j), "5"), fromV5NoFx)
              && fromV5NoFx.stripPages.size() == 10,
              "v5 file: pages the user removed stay removed");
    }

    // ── a channel that leaves the layout leaves the surfaces ────────────────
    {
        State st;
        ingest(st, Message{ "/output/1/name", { Arg::fromString("Main") } });
        ingest(st, Message{ "/output/3/name", { Arg::fromString("Phones") } });
        ingest(st, Message{ "/input/1/name",  { Arg::fromString("Vox") } });
        NameRound r;
        check(noteRoundName(r, "/output/1/name"), "a strip's name counts for the round");
        check(!noteRoundName(r, "/output/3/volume"), "...its volume does not");
        check(noteRoundName(r, "/input/1/name"), "inputs count");
        check(!applyNameRound(st, r) && st.outputs[3].seen, "missing once: still there, a packet can get lost");
        check(applyNameRound(st, r) && !st.outputs[3].seen, "missing twice: gone");
        check(st.outputs[1].seen && st.inputs[1].seen, "the named ones stay");
        check(st.outputForRole(3) == nullptr, "a role on it now reads as not visible");
        ingest(st, Message{ "/output/3/name", { Arg::fromString("Phones") } });
        check(st.outputs[3].seen, "it names itself again: back at once");
        check(!applyNameRound(st, NameRound{}) && st.outputs[3].seen, "an empty round says nothing");
        // Missing, heard, missing: not two in a row.
        check(!applyNameRound(st, r), "one miss");
        NameRound all = r;
        noteRoundName(all, "/output/3/name");
        applyNameRound(st, all);
        check(!applyNameRound(st, r) && st.outputs[3].seen, "a round in between starts the count over");
        // After a layout loaded from here one round is enough.
        ingest(st, Message{ "/output/3/name", { Arg::fromString("Phones") } });
        applyNameRound(st, all);
        check(applyNameRound(st, r, 1) && !st.outputs[3].seen, "one round when asked for one");
    }

    // The rounds ORC writes for Rea-Sixty (RmeRounds.h), both ways.
    {
        NameRound r;
        r.inputs = { 0, 4, 31 };
        r.outputs = { 0, 1 };
        const std::string j = roundsToJson(r, 1797341234567LL);
        check(j == "{\"ms\":1797341234567,\"in\":[0,4,31],\"pb\":[],\"out\":[0,1]}", "rounds file: the text");
        NameRound back;
        long long ms = 0;
        check(roundsFromJson(j, back, ms) && ms == 1797341234567LL && back.inputs == r.inputs
              && back.playbacks.empty() && back.outputs == r.outputs, "rounds file: read back");
        check(!roundsFromJson("{\"ms\":5,\"in\":[1,2", back, ms), "rounds file: a half-written one is no round");
        check(!roundsFromJson("", back, ms), "rounds file: an empty one neither");
    }
#if !defined(_WIN32)
    // The link end to end, against a fake TotalMix on a port from the system.
    {
        const int fd = ::socket(AF_INET, SOCK_DGRAM, 0);
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        ::bind(fd, reinterpret_cast<sockaddr*>(&a), sizeof(a));
        socklen_t alen = sizeof(a);
        ::getsockname(fd, reinterpret_cast<sockaddr*>(&a), &alen);
        const int rxFd = ::socket(AF_INET, SOCK_DGRAM, 0);
        sockaddr_in b{};
        b.sin_family = AF_INET;
        b.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        ::bind(rxFd, reinterpret_cast<sockaddr*>(&b), sizeof(b));
        alen = sizeof(b);
        ::getsockname(rxFd, reinterpret_cast<sockaddr*>(&b), &alen);
        const int recvPort = ntohs(b.sin_port);
        ::close(rxFd);

        std::atomic<bool> run{true}, showThree{true}, staleVolume{false}, lateVolume{false};
        std::atomic<int>  asks{0};
        // Asks by who sent them (a link sends from its receive port): the second
        // remote's link, and everyone else.
        std::atomic<int>  layoutPort{-1}, asksLayout{0}, asksOther{0};
        std::thread fake([&] {
            while (run.load()) {
                pollfd p{ fd, POLLIN, 0 };
                if (::poll(&p, 1, 20) <= 0) continue;
                unsigned char buf[2048];
                sockaddr_in from{};
                socklen_t l = sizeof(from);
                const auto n = ::recvfrom(fd, buf, sizeof(buf), 0, reinterpret_cast<sockaddr*>(&from), &l);
                if (n <= 0) continue;
                bool ask = false;
                forEachMessage(std::span<const std::uint8_t>(buf, static_cast<std::size_t>(n)),
                               [&](const Message& m) { ask = ask || m.address == "/sendall"; });
                if (!ask) continue;
                ++asks;
                if (ntohs(from.sin_port) == layoutPort.load()) ++asksLayout;
                else ++asksOther;
                const auto say = [&](const std::vector<std::uint8_t>& pkt) {
                    ::sendto(fd, pkt.data(), pkt.size(), 0, reinterpret_cast<sockaddr*>(&from), sizeof(from));
                };
                say(encode("/output/1/name", { Arg::fromString("Main") }));
                if (showThree.load()) say(encode("/output/3/name", { Arg::fromString("Phones") }));
                if (staleVolume.load()) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(150));
                    say(encodeFloat("/output/1/volume", -40.0f));
                }
                // One round whose old volume comes late, after the next ask has gone out.
                if (lateVolume.exchange(false)) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(300));
                    say(encodeFloat("/output/1/volume", -40.0f));
                }
            }
        });
        const auto waitFor = [](const std::function<bool()>& ok, int ms) {
            for (int i = 0; i < ms / 20; ++i) {
                if (ok()) return true;
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
            }
            return ok();
        };
        {
            Manager mgr;
            mgr.setRounds(700);
            Config c = mgr.config();
            c.enabled  = true;
            c.host     = "127.0.0.1";
            c.sendPort = ntohs(a.sin_port);
            c.recvPort = recvPort;
            mgr.setConfig(c);
            mgr.start();
            const auto seenThree = [&] {
                const State st = mgr.snapshot();
                const auto it = st.outputs.find(3);
                return it != st.outputs.end() && it->second.seen;
            };
            check(waitFor(seenThree, 3000), "the link sees output 3");
            showThree.store(false);
            check(waitFor([&] { return !seenThree(); }, 5000), "layout without it: gone after two rounds");
            check(mgr.snapshot().outputs[1].seen, "output 1 stays");
            showThree.store(true);
            check(waitFor(seenThree, 3000), "layout with it again: back");
            // A layout loaded from here: one round decides, and it starts at once,
            // so long before the next round would (forum 04.11.2026).
            mgr.setRounds(60000);
            std::this_thread::sleep_for(std::chrono::milliseconds(800));   // the round under way ends
            showThree.store(false);
            mgr.send("/layout/load/2", 1.0f);
            check(waitFor([&] { return !seenThree(); }, 2000), "own layout load: gone after one round, at once");
            check(mgr.snapshot().outputs[1].seen, "output 1 stays");
            mgr.setRounds(700);
            showThree.store(true);
            check(waitFor(seenThree, 3000), "and back with the next one");

            // Writing: no round starts under a moving fader.
            const int before = asks.load();
            for (int i = 0; i < 30; ++i) {
                mgr.send("/output/1/volume", -6.0f);
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
            }
            check(asks.load() - before <= 1, "no rounds while writing");
            // A round already under way cannot take a write back.
            staleVolume.store(true);
            const int now = asks.load();
            check(waitFor([&] { return asks.load() > now; }, 3000), "the next round comes once the writing stopped");
            mgr.send("/output/1/volume", -6.0f);
            std::this_thread::sleep_for(std::chrono::milliseconds(400));
            check(mgr.snapshot().outputs[1].volume == -6.0, "a late round value does not overwrite the write");
            // ⛔ Nor does a second ask while that round still runs (the follow-ups after
            // connecting, a stereo flip, a layout load): it used to clear the guard, and
            // the round's late packet moved the fader back (CI macos-x86_64, 05.11.2026).
            staleVolume.store(false);
            lateVolume.store(true);
            const int then = asks.load();
            check(waitFor([&] { return asks.load() > then; }, 3000), "a round to write into");
            mgr.send("/output/1/volume", -6.0f);
            mgr.refresh();
            std::this_thread::sleep_for(std::chrono::milliseconds(700));
            check(asks.load() - then >= 2, "the second ask went out");
            check(mgr.snapshot().outputs[1].volume == -6.0, "a second ask does not lift the guard of the round under way");
            mgr.stop();
        }
        // ⇨ ROUNDS ON ANOTHER REMOTE (RmeManager.h, setRoundSink; Frank 15.12.2026):
        // TotalMix sends a remote no meters while it answers its /sendall, so ORC
        // asks on MoreMe's remote and hands the names over. The surfaces' link
        // asks nothing while those come, and asks again when they stop.
        {
            const int lfd = ::socket(AF_INET, SOCK_DGRAM, 0);
            sockaddr_in lb{};
            lb.sin_family = AF_INET;
            lb.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
            ::bind(lfd, reinterpret_cast<sockaddr*>(&lb), sizeof(lb));
            socklen_t llen = sizeof(lb);
            ::getsockname(lfd, reinterpret_cast<sockaddr*>(&lb), &llen);
            const int layoutRecv = ntohs(lb.sin_port);
            ::close(lfd);
            layoutPort.store(layoutRecv);
            showThree.store(true);
            Manager surfaces, layout;
            surfaces.setRounds(700);
            layout.setRounds(700);
            layout.setRoundSink([&](const NameRound& r) { surfaces.applyNameRoundFrom(r); });
            Config c = surfaces.config();
            c.enabled  = true;
            c.host     = "127.0.0.1";
            c.sendPort = ntohs(a.sin_port);
            c.recvPort = recvPort;
            surfaces.setConfig(c);
            c.recvPort = layoutRecv;
            layout.setConfig(c);
            layout.start();
            surfaces.start();
            const auto started = std::chrono::steady_clock::now();
            const auto seenThree = [&] {
                const State st = surfaces.snapshot();
                const auto it = st.outputs.find(3);
                return it != st.outputs.end() && it->second.seen;
            };
            check(waitFor(seenThree, 3000), "two links: the surfaces' sees output 3");
            check(waitFor([&] { return surfaces.externalRoundMs() != 0; }, 3000), "the other link's rounds arrive");
            // Between its two follow-ups after connecting (3 s and 10 s, kept: TotalMix
            // can answer before it has loaded), with rounds every 700 ms it would ask
            // three or four times here.
            std::this_thread::sleep_until(started + std::chrono::milliseconds(3600));
            const int own = asksOther.load(), theirs = asksLayout.load();
            std::this_thread::sleep_for(std::chrono::milliseconds(2800));
            check(asksOther.load() == own, "the surfaces' link asks no round while the other's come");
            check(asksLayout.load() > theirs, "the other link keeps asking");
            showThree.store(false);
            check(waitFor([&] { return !seenThree(); }, 5000), "hidden: gone from the other link's rounds");
            // Shown again: TotalMix sends this remote nothing with a name then (only
            // the colour, measured 15.12.2026), so the other link's round brings it.
            showThree.store(true);
            check(waitFor(seenThree, 3000), "shown again: back from the other link's round");
            layout.stop();
            const int before = asksOther.load();
            check(waitFor([&] { return asksOther.load() > before; }, Manager::kExternalRoundsMs + 3000),
                  "without them the surfaces' link asks again");
            surfaces.stop();
        }
        run.store(false);
        fake.join();
        ::close(fd);
    }
#endif

// At the very end: before, it said "all checks passed" above a FAIL from the
// sections below it (CI macos-x86_64, 05.11.2026).
if (g_fail == 0) std::printf("test_rme_osc: all checks passed\n");
return g_fail == 0 ? 0 : 1;
}
