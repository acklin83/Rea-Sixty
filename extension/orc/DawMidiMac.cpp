// The DAW bridge's MIDI ports on the Mac: CoreMIDI virtual endpoints (DawMidi.h).
#include "DawMidi.h"

#include "DawMcu.h"
#include "DawProfileStore.h"
#include "OrcLog.h"

#include <CoreFoundation/CoreFoundation.h>
#include <CoreMIDI/CoreMIDI.h>

#include <atomic>
#include <cstdio>
#include <chrono>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

// MIDISourceCreate and MIDIDestinationCreate are the MIDI 1.0 calls Apple marks
// deprecated since macOS 11; they still work, and MCU is MIDI 1.0. The probe
// (tools/mcu_port_probe.cpp) uses the same.
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"

namespace orc::daw {

namespace {

// Fixed per slot, so a DAW finds its port again after ORC restarts.
constexpr SInt32 kUidBase = 0x4F524344;   // "ORCD"


std::int64_t nowMs()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}

CFStringRef cfs(const std::string& s)
{
    return CFStringCreateWithCString(nullptr, s.c_str(), kCFStringEncodingUTF8);
}

struct Pair {
    int                           slot = 0;
    MIDIEndpointRef               src = 0, dst = 0;
    std::unique_ptr<DawClient>    client;
    Profile                       profile;
    std::int64_t                  appCheckMs = 0;
    // Whether the profile's program runs, once a second from the ticker. Read
    // on CoreMIDI's thread: a slot whose program does not run hears nothing.
    std::atomic<bool>             appUp{true};
};

void send(MIDIEndpointRef src, const std::vector<mcu::Bytes>& msgs)
{
    for (const auto& m : msgs) {
        if (m.empty()) continue;
        Byte buf[1024];
        auto* list = reinterpret_cast<MIDIPacketList*>(buf);
        MIDIPacket* p = MIDIPacketListInit(list);
        p = MIDIPacketListAdd(list, sizeof(buf), p, 0, m.size(), m.data());
        if (p) MIDIReceived(src, list);
    }
}

// ⇨ WHAT THE DAW SAYS IN SYSEX (Frank 04.12.2026: names lose their spaces, a
// touched fader shows "Lautsta", the UF8 stays on the DAW after Logic quits):
// every SysEx to /tmp/orc_mcu.log, LCD writes as text with their place, the rest
// as hex. No notes, faders or meters: those would fill it in seconds.
void traceSysex(const MIDIPacket* pkt)
{
    const Byte* d = pkt->data;
    const UInt16 n = pkt->length;
    if (n < 6 || d[0] != 0xF0) return;
    FILE* f = std::fopen("/tmp/orc_mcu.log", "a");
    if (!f) return;
    if (n >= 8 && d[3] == 0x66 && d[5] == 0x12) {
        std::string t;
        for (UInt16 i = 7; i < n && d[i] != 0xF7; ++i) t.push_back(d[i] >= 0x20 && d[i] < 0x7F ? char(d[i]) : '?');
        std::fprintf(f, "%lld LCD row %d col %2d |%s|\n", static_cast<long long>(nowMs()),
                     d[6] / 56 + 1, d[6] % 56, t.c_str());
    } else {
        std::fprintf(f, "%lld SYSEX", static_cast<long long>(nowMs()));
        for (UInt16 i = 0; i < n && i < 48; ++i) std::fprintf(f, " %02X", d[i]);
        std::fprintf(f, "\n");
    }
    std::fclose(f);
}

void readProc(const MIDIPacketList* list, void* refCon, void*)
{
    auto* pair = static_cast<Pair*>(refCon);
    const MIDIPacket* pkt = &list->packet[0];
    // ⇨ A PORT ANSWERS ONLY FOR ITS OWN PROGRAM (Frank 18.12.2026): Logic's
    // scan made a second Mackie Control on ORC DAW 2, the Studio Pro slot.
    // Answered, ORC took it for Studio Pro, found Studio Pro not running and
    // freed the slot once a second, the faders back at the bottom each time
    // (322 times in /tmp/orc.log). Unanswered, the scan finds no surface there.
    const bool up = pair->appUp.load();
    for (UInt32 i = 0; i < list->numPackets; ++i) {
        traceSysex(pkt);
        if (up) send(pair->src, pair->client->fromDaw(pkt->data, pkt->length, nowMs()));
        pkt = MIDIPacketNext(pkt);
    }
}

struct State {
    std::mutex             mx;
    MIDIClientRef          client = 0;
    std::vector<std::unique_ptr<Pair>> pairs;
    std::thread            ticker;
    std::atomic<bool>      run{false};
    PortPlan               plan;             // what the open ports were built from
    bool                   failed = false;   // keep(): tried, failed, not every pass again
    std::string            err;
};

State& st()
{
    static State s;
    return s;
}

bool open_(State& s, const PortPlan& plan)
{
    // ⛔ First: a failed open is remembered against this plan, or keep() would take
    // it for a new one and try (and log) again every pass (seen on Linux, 17.12.2026).
    s.plan = plan;
    if (!s.client) {
        CFStringRef n = cfs("ORC DAW Bridge");
        const OSStatus e = MIDIClientCreate(n, nullptr, nullptr, &s.client);
        CFRelease(n);
        if (e != noErr) { s.err = "MIDIClientCreate failed (" + std::to_string(e) + ")"; s.client = 0; return false; }
    }
    for (int slot = 0; slot < static_cast<int>(plan.size()); ++slot) {
        const PortSlot& want = plan[static_cast<size_t>(slot)];
        if (!want.on) continue;
        auto pair = std::make_unique<Pair>();
        pair->slot = slot;
        // A profile ORC does not have (renamed, from a newer ORC): its name, no keys.
        const auto known = findProfile(want.profile);
        pair->profile = known ? *known : Profile{ want.profile, "" };
        pair->client = makeClient(want.dialect, slot, pair->profile.name);
        pair->appUp.store(appRunning(pair->profile.app));
        CFStringRef n = cfs(portName(slot));
        const OSStatus e1 = MIDISourceCreate(s.client, n, &pair->src);
        const OSStatus e2 = MIDIDestinationCreate(s.client, n, readProc, pair.get(), &pair->dst);
        CFRelease(n);
        if (e1 != noErr || e2 != noErr) {
            if (pair->src) MIDIEndpointDispose(pair->src);
            if (pair->dst) MIDIEndpointDispose(pair->dst);
            s.err = "the virtual port " + portName(slot) + " could not be made";
            return false;
        }
        MIDIObjectSetIntegerProperty(pair->src, kMIDIPropertyUniqueID, kUidBase + slot * 2);
        MIDIObjectSetIntegerProperty(pair->dst, kMIDIPropertyUniqueID, kUidBase + slot * 2 + 1);
        CFStringRef man = cfs("Störsender");
        CFStringRef mod = cfs("ORC DAW Bridge");
        for (MIDIEndpointRef ep : { pair->src, pair->dst }) {
            MIDIObjectSetStringProperty(ep, kMIDIPropertyManufacturer, man);
            MIDIObjectSetStringProperty(ep, kMIDIPropertyModel, mod);
        }
        CFRelease(man);
        CFRelease(mod);
        s.pairs.push_back(std::move(pair));
    }
    s.run.store(true);
    s.ticker = std::thread([&s] {
        while (s.run.load()) {
            {
                std::lock_guard<std::mutex> lk(s.mx);
                const std::int64_t t = nowMs();
                for (auto& p : s.pairs) {
                    // ⇨ THE DAW QUIT (Frank 04.12.2026): MCU has no goodbye, Logic
                    // sends none (/tmp/orc_mcu.log). Once a second: is the
                    // profile's program still there? If not, the slot is free and
                    // the UF8 goes back to TotalMix.
                    if (t - p->appCheckMs >= 1000) {
                        p->appCheckMs = t;
                        const int slot = p->client->slot();
                        const bool up = appRunning(p->profile.app);
                        p->appUp.store(up);
                        if (slot >= 0 && !up) {
                            p->client->close();
                            orc::logLine("DAW: %s quit, slot %d free\n", p->profile.name.c_str(), slot + 1);
                        }
                    }
                    send(p->src, p->client->tick(t));
                }
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    });
    return true;
}

void close_(State& s)
{
    s.run.store(false);
    if (s.ticker.joinable()) s.ticker.join();
    std::lock_guard<std::mutex> lk(s.mx);
    for (auto& p : s.pairs) {
        // The destination first: no read callback into a client that is going.
        if (p->dst) MIDIEndpointDispose(p->dst);
        if (p->src) MIDIEndpointDispose(p->src);
        p->client->close();
    }
    s.pairs.clear();
}

} // namespace

void MidiPorts::keep(bool want, const PortPlan& plan)
{
    State& s = st();
    const bool on = s.run.load();
    // Another plan (a slot switched, another profile): the ports again.
    if (want && on && plan != s.plan) {
        close_(s);
        orc::logLine("DAW: MIDI ports rebuilt for the new slots\n");
        return keep(want, plan);
    }
    if (!want || plan != s.plan) s.failed = false;
    if (want == on || (want && s.failed)) return;
    if (want) {
        {
            std::lock_guard<std::mutex> lk(s.mx);
            s.err.clear();
        }
        if (open_(s, plan)) {
            std::string names;
            for (const auto& p : s.pairs)
                names += (names.empty() ? "" : ", ") + portName(p->slot) + " (" + p->profile.name + ")";
            orc::logLine("DAW: MIDI ports open: %s\n", names.empty() ? "none, no slot is on" : names.c_str());
        } else {
            orc::logLine("DAW: MIDI ports not open: %s\n", s.err.c_str());
            close_(s);
            s.failed = true;
        }
    } else {
        close_(s);
        orc::logLine("DAW: MIDI ports closed\n");
    }
}

bool MidiPorts::running() const { return st().run.load(); }

bool MidiPorts::open(int slot) const
{
    std::lock_guard<std::mutex> lk(st().mx);
    for (const auto& p : st().pairs) if (p->slot == slot) return true;
    return false;
}

std::string MidiPorts::lastError() const
{
    std::lock_guard<std::mutex> lk(st().mx);
    return st().err;
}

MidiPorts& midiPorts()
{
    static MidiPorts p;
    return p;
}

std::string portName(int slot) { return "ORC DAW " + std::to_string(slot + 1); }

} // namespace orc::daw

#pragma clang diagnostic pop
