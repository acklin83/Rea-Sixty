// ⇨ THE DAW BRIDGE's MIDI PORTS ON LINUX (plan .local-docs/orc-extensions-plan.md,
// section 19, L5): one ALSA sequencer port per slot that is on, "ORC DAW 1" and so
// on, readable and writable, so a DAW (Bitwig, Ardour, Mixbus, Tracktion, ...) sets
// its Mackie Control or HUI to it. PipeWire offers the sequencer too.
//
// The same rules as DawMidiMac.cpp: the ports exist only while the bridge is on and
// ORC has the UF8, built again when the slots change.
//
// ⛔ ONE THREAD FOR THE HANDLE. An ALSA sequencer handle is not safe for two threads
// at once, so one thread reads what the DAWs sent (poll, 10 ms) and then sends what
// the clients have (tick), as the Mac's ticker does.
// Not here: whether the DAW still runs (appRunning). MCU has no goodbye; a slot
// stays until the bridge or ORC lets go (as on Windows).

#include "DawMidi.h"

#include "DawMcu.h"
#include "DawProfileStore.h"
#include "OrcLog.h"

#include <alsa/asoundlib.h>
#include <poll.h>

#include <atomic>
#include <chrono>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace orc::daw {

namespace {

std::int64_t nowMs()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}

struct Pair {
    int                        slot = 0;
    int                        port = -1;
    snd_midi_event_t*          enc = nullptr;   // bytes -> events
    snd_midi_event_t*          dec = nullptr;   // events -> bytes
    std::unique_ptr<DawClient> client;
    Profile                    profile;
};

struct State {
    std::mutex                         mx;
    snd_seq_t*                         seq = nullptr;
    std::vector<std::unique_ptr<Pair>> pairs;
    std::thread                        worker;
    std::atomic<bool>                  run{false};
    PortPlan                           plan;
    bool                               failed = false;
    std::string                        err;
};

State& st()
{
    static State s;
    return s;
}

void send(State& s, Pair& p, const std::vector<mcu::Bytes>& msgs)
{
    for (const auto& m : msgs) {
        if (m.empty()) continue;
        snd_midi_event_reset_encode(p.enc);
        std::size_t at = 0;
        while (at < m.size()) {
            snd_seq_event_t ev;
            snd_seq_ev_clear(&ev);
            const long used = snd_midi_event_encode(p.enc, m.data() + at, static_cast<long>(m.size() - at), &ev);
            if (used <= 0) break;
            at += static_cast<std::size_t>(used);
            if (ev.type == SND_SEQ_EVENT_NONE) continue;   // more bytes wanted
            snd_seq_ev_set_source(&ev, static_cast<unsigned char>(p.port));
            snd_seq_ev_set_subs(&ev);
            snd_seq_ev_set_direct(&ev);
            snd_seq_event_output_direct(s.seq, &ev);
        }
    }
}

Pair* pairOf(State& s, int port)
{
    for (auto& p : s.pairs) if (p->port == port) return p.get();
    return nullptr;
}

void loop(State& s)
{
    std::vector<pollfd> fds(static_cast<std::size_t>(snd_seq_poll_descriptors_count(s.seq, POLLIN)));
    snd_seq_poll_descriptors(s.seq, fds.data(), static_cast<unsigned>(fds.size()), POLLIN);
    std::vector<unsigned char> bytes(4096);
    while (s.run.load()) {
        ::poll(fds.data(), fds.size(), 10);
        std::lock_guard<std::mutex> lk(s.mx);
        // What the DAWs sent.
        while (snd_seq_event_input_pending(s.seq, 1) > 0) {
            snd_seq_event_t* ev = nullptr;
            if (snd_seq_event_input(s.seq, &ev) < 0 || !ev) break;
            Pair* p = pairOf(s, ev->dest.port);
            if (!p) continue;
            snd_midi_event_reset_decode(p->dec);
            const long n = snd_midi_event_decode(p->dec, bytes.data(), static_cast<long>(bytes.size()), ev);
            if (n > 0) send(s, *p, p->client->fromDaw(bytes.data(), static_cast<std::size_t>(n), nowMs()));
        }
        // What the clients have.
        const std::int64_t t = nowMs();
        for (auto& p : s.pairs) send(s, *p, p->client->tick(t));
    }
}

bool open_(State& s, const PortPlan& plan)
{
    // ⛔ First: a failed open is remembered against this plan, or keep() would take
    // it for a new one and try (and log) again every pass.
    s.plan = plan;
    if (!s.seq) {
        if (snd_seq_open(&s.seq, "default", SND_SEQ_OPEN_DUPLEX, SND_SEQ_NONBLOCK) < 0) {
            s.seq = nullptr;
            s.err = "the ALSA sequencer could not be opened";
            return false;
        }
        snd_seq_set_client_name(s.seq, "ORC DAW Bridge");
    }
    for (int slot = 0; slot < static_cast<int>(plan.size()); ++slot) {
        const PortSlot& want = plan[static_cast<size_t>(slot)];
        if (!want.on) continue;
        auto pair = std::make_unique<Pair>();
        pair->slot = slot;
        const auto known = findProfile(want.profile);
        pair->profile = known ? *known : Profile{ want.profile, "" };
        pair->client = makeClient(want.dialect, slot, pair->profile.name);
        pair->port = snd_seq_create_simple_port(s.seq, portName(slot).c_str(),
                                                SND_SEQ_PORT_CAP_READ | SND_SEQ_PORT_CAP_SUBS_READ
                                                    | SND_SEQ_PORT_CAP_WRITE | SND_SEQ_PORT_CAP_SUBS_WRITE,
                                                SND_SEQ_PORT_TYPE_MIDI_GENERIC | SND_SEQ_PORT_TYPE_APPLICATION);
        // A SysEx of the LCD fits in 1 KB with room (MCU: 7 + 112 + 1 bytes).
        if (pair->port < 0 || snd_midi_event_new(1024, &pair->enc) < 0 || snd_midi_event_new(1024, &pair->dec) < 0) {
            if (pair->port >= 0) snd_seq_delete_simple_port(s.seq, pair->port);
            if (pair->enc) snd_midi_event_free(pair->enc);
            if (pair->dec) snd_midi_event_free(pair->dec);
            s.err = "the port " + portName(slot) + " could not be made";
            return false;
        }
        snd_midi_event_no_status(pair->dec, 1);   // every message with its status byte
        s.pairs.push_back(std::move(pair));
    }
    s.run.store(true);
    s.worker = std::thread([&s] { loop(s); });
    return true;
}

void close_(State& s)
{
    s.run.store(false);
    if (s.worker.joinable()) s.worker.join();
    std::lock_guard<std::mutex> lk(s.mx);
    for (auto& p : s.pairs) {
        if (s.seq && p->port >= 0) snd_seq_delete_simple_port(s.seq, p->port);
        if (p->enc) snd_midi_event_free(p->enc);
        if (p->dec) snd_midi_event_free(p->dec);
        p->client->close();
    }
    s.pairs.clear();
}

} // namespace

void MidiPorts::keep(bool want, const PortPlan& plan)
{
    State& s = st();
    const bool on = s.run.load();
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

// Linux has no bundle identifiers: a profile's program cannot be watched.
bool appRunning(const std::string&) { return true; }
std::vector<std::pair<std::string, std::string>> runningApps() { return {}; }

} // namespace orc::daw
