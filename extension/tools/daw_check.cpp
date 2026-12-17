// daw_check: checks a client of ORC's DAW bridge against the protocol (ORC DAW
// Bridge plan, block L, stage 6). For anyone writing a client: run this instead
// of ORC, point the client at its port, and read what it says.
//
// It runs the bridge's own server and model (DawServer, DawBridge), the code ORC
// runs, on its own port, so a running ORC is never in the way. It waits for one
// client, then:
//   FAIL  what the protocol forbids: no hello, a refused hello, an unknown field
//         in "owns", lines ORC answers with "error", values for fields the client
//         did not claim;
//   WARN  what a DAW should do and this one did not: no strips, a fader or a key
//         from the surface not taken on, a new window not filled.
//
//   daw_check [--port 49911] [--secs 10]
//
// Exit code 0 when nothing FAILed, 1 otherwise, 2 when no client came.

#include "OrcSock.h"   // ⛔ first: before anything that brings windows.h in

#include "DawBridge.h"
#include "DawServer.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <string>
#include <thread>

namespace daw = orc::daw;

namespace {

int g_fail = 0, g_warn = 0;

void ok(const std::string& what)   { std::printf("ok    %s\n", what.c_str()); }
void fail(const std::string& what) { std::printf("FAIL  %s\n", what.c_str()); ++g_fail; }
void warn(const std::string& what) { std::printf("WARN  %s\n", what.c_str()); ++g_warn; }

// Waits up to `ms` for `pred`, every 20 ms.
bool waitFor(const std::function<bool()>& pred, int ms)
{
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    while (std::chrono::steady_clock::now() < until) {
        if (pred()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    return pred();
}

int connectedSlot()
{
    for (int i = 0; i < daw::kSlots; ++i)
        if (daw::bridge().connected(i)) return i;
    return -1;
}

bool owns(const daw::Slot& s, daw::Field f) { return (s.owns >> static_cast<int>(f)) & 1u; }

} // namespace

int main(int argc, char** argv)
{
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    int port = 49911, secs = 10;
    for (int i = 1; i + 1 < argc; ++i) {
        if (!std::strcmp(argv[i], "--port"))      port = std::atoi(argv[i + 1]);
        else if (!std::strcmp(argv[i], "--secs")) secs = std::atoi(argv[i + 1]);
    }

    auto& br = daw::bridge();
    br.reset();
    br.setSlotsOpen(true);
    daw::Server srv;
    std::string err;
    if (!srv.start(port, err)) {
        std::printf("daw_check: port %d: %s\n", port, err.c_str());
        return 2;
    }
    std::printf("daw_check: waiting %d s for a client on 127.0.0.1:%d\n", secs, srv.port());

    // ── hello ─────────────────────────────────────────────────────────────────
    if (!waitFor([] { return connectedSlot() >= 0; }, secs * 1000)) {
        std::printf("daw_check: no client said hello\n");
        srv.stop();
        return 2;
    }
    const int slot = connectedSlot();
    br.select(slot);
    daw::Slot s = br.snapshot(slot);
    ok("hello: slot " + std::to_string(slot + 1) + ", \"" + s.daw + "\"" + (s.ver.empty() ? "" : " " + s.ver)
       + (s.dawBanks ? ", banks: daw" : ""));
    std::string list;
    for (int f = 0; f < static_cast<int>(daw::Field::Count); ++f)
        if (owns(s, static_cast<daw::Field>(f)))
            list += std::string(list.empty() ? "" : ", ") + daw::fieldName(static_cast<daw::Field>(f));
    if (s.lastError.rfind("unknown field in owns", 0) == 0) fail(s.lastError);
    else ok("owns: " + list);

    // ── a channel strip by name (ORC Link: strip, inst, sp ...) ─────────────────
    if (owns(s, daw::Field::Strip) && !owns(s, daw::Field::Name)) {
        // A hub that only speaks for plug-ins: its instances or a part, not strips.
        auto anyPart = [&] {
            const daw::Slot x = br.snapshot(slot);
            return !x.insts.empty() || x.cs.present || x.bc.present;
        };
        if (waitFor(anyPart, 3000)) {
            s = br.snapshot(slot);
            ok(std::to_string(s.insts.size()) + " instance(s) announced, cs " + (s.cs.present ? "sent" : "not sent")
               + ", bc " + (s.bc.present ? "sent" : "not sent"));
            if (!s.insts.empty() && !s.cs.present && !s.bc.present)
                warn("ORC selected an instance (ssel) and its part did not come within 3 s");
        } else {
            warn("no instance and no part within 3 s of the hello: the UC1 stays dark");
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        s = br.snapshot(slot);
        if (s.errors) fail(std::to_string(s.errors) + " line(s) answered with \"error\"");
        else ok("no line answered with \"error\"");
        if (s.dropped) fail(std::to_string(s.dropped) + " value(s) for fields not in owns, last: " + s.lastError);
        srv.stop();
        br.reset();
        std::printf("daw_check: %d FAIL, %d WARN\n", g_fail, g_warn);
        return g_fail ? 1 : 0;
    }

    // ── the strips ────────────────────────────────────────────────────────────
    auto anyStrip = [&] {
        const daw::Slot x = br.snapshot(slot);
        for (const auto& c : x.ch) if (c.present) return true;
        return false;
    };
    int first = -1;
    if (waitFor(anyStrip, 3000)) {
        s = br.snapshot(slot);
        int n = 0;
        for (int i = 0; i < daw::kStrips; ++i)
            if (s.ch[static_cast<size_t>(i)].present) { ++n; if (first < 0) first = i; }
        ok(std::to_string(n) + " strip(s) sent");
        for (int i = 0; i < daw::kStrips; ++i) {
            const auto& c = s.ch[static_cast<size_t>(i)];
            if (!c.present) continue;
            if (c.fader < 0.0 || c.fader > 1.0) fail("strip " + std::to_string(i) + ": fader outside 0..1");
            if (c.pan < 0.0 || c.pan > 1.0)     fail("strip " + std::to_string(i) + ": pan outside 0..1");
        }
    } else {
        warn("no strip within 3 s of the hello: the surface stays empty");
    }

    // ── what the surface sends ────────────────────────────────────────────────
    if (first >= 0 && owns(s, daw::Field::Fader)) {
        const double was = br.snapshot(slot).ch[static_cast<size_t>(first)].fader;
        const double want = was > 0.5 ? 0.25 : 0.75;
        br.touch(first, true);
        br.setFader(first, want);
        br.touch(first, false);
        const bool took = waitFor([&] {
            return std::fabs(br.snapshot(slot).ch[static_cast<size_t>(first)].fader - want) < 0.02;
        }, 2000);
        if (took) ok("a fader move from the surface came back");
        else      warn("a fader move from the surface did not come back within 2 s: the motor will jump back");
    }
    if (first >= 0 && owns(s, daw::Field::Mute)) {
        const bool was = br.snapshot(slot).ch[static_cast<size_t>(first)].mute;
        br.key(first, daw::Field::Mute);
        const bool took = waitFor([&] { return br.snapshot(slot).ch[static_cast<size_t>(first)].mute != was; }, 2000);
        if (took) {
            ok("CUT from the surface came back");
            br.key(first, daw::Field::Mute);   // and back as it was
        } else {
            warn("CUT from the surface did not come back within 2 s");
        }
    }
    if (first >= 0 && !s.dawBanks) {
        // ORC's window one bank on: its strips empty, the client sends the new
        // ones. A session of eight tracks or fewer ("total") has nowhere to go.
        const int f0 = br.snapshot(slot).first;
        br.moveWindow(daw::kStrips);
        const daw::Slot x = br.snapshot(slot);
        if (x.first == f0) {
            ok("one bank only (total " + std::to_string(x.total) + ")");
        } else {
            if (waitFor(anyStrip, 2000)) ok("the new window from track " + std::to_string(x.first + 1) + " was filled");
            else warn("the new window from track " + std::to_string(x.first + 1) + " was not filled within 2 s");
            br.moveWindow(-daw::kStrips);
            (void)waitFor(anyStrip, 2000);
        }
    }

    // ── what ORC refused ──────────────────────────────────────────────────────
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    s = br.snapshot(slot);
    if (s.errors) fail(std::to_string(s.errors) + " line(s) answered with \"error\"");
    else ok("no line answered with \"error\"");
    if (s.dropped) fail(std::to_string(s.dropped) + " value(s) for fields not in owns, last: " + s.lastError);
    else ok("no value for a field not in owns");
    if (!br.connected(slot)) warn("the client went away during the check");

    srv.stop();
    br.reset();
    std::printf("daw_check: %d FAIL, %d WARN\n", g_fail, g_warn);
    return g_fail ? 1 : 0;
}
