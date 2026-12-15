// The DAW bridge's MIDI ports on Windows: Windows MIDI Services virtual devices
// (DawMidi.h, DAW Bridge plan block H).
//
// ⇨ ONE VIRTUAL DEVICE PER SLOT, "ORC DAW 1": its function block carries the same
// name, so a DAW using the MIDI 1.0 ports (WinMM, WinRT MIDI 1.0) sees one input
// and one output called "ORC DAW 1", as on the Mac (Microsoft, "How Windows MIDI
// Services generates MIDI 1.0 port names": a port name that repeats the endpoint
// name is used as it is). The device speaks UMP; DawUmp.h turns it into MCU bytes
// and back.
//
// ⛔ Only from Windows 11 25H2 (build 26200), Frank F2/F10 04.12.2026. ORC brings
// Microsoft's API (Windows.Devices.Midi2.dll + .pri, NuGet, preview with go-live
// terms) beside ORC.exe until Windows has it; C++/WinRT loads it from there when
// Windows has no registration, and Windows' own copy wins once it does. Below
// 25H2 nothing of it is touched and the DAW page says why.
//
// ⇨ THE DAW QUIT: MCU has no goodbye. On the Mac ORC asks whether the profile's
// program still runs; here the device knows whether anyone has its port open
// (IsClientEndpointInUse), checked once a second.
//
// Threads: one worker owns every WinRT object (multithreaded apartment); it makes
// the devices, ticks the clients and takes them down. Packets from the DAW come
// on the service's threads and go straight to the slot's McuClient (it has its own
// mutex); sends go out under the pair's send mutex.

#include "DawMidi.h"

#include "DawMcu.h"
#include "DawProfileStore.h"
#include "DawUmp.h"
#include "OrcLog.h"

#include <windows.h>
#include <unknwn.h>

#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Devices.Midi2.h>
#include <winrt/Windows.Devices.Midi2.Enumeration.h>
#include <winrt/Windows.Devices.Midi2.Transports.Virtual.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace orc::daw {

namespace {

namespace m2 = winrt::Windows::Devices::Midi2;
namespace m2e = winrt::Windows::Devices::Midi2::Enumeration;
namespace m2v = winrt::Windows::Devices::Midi2::Transports::Virtual;

constexpr DWORD kFirstBuild = 26200;   // Windows 11 25H2

std::int64_t nowMs()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}

// The real build number: GetVersionEx answers what the manifest allows.
DWORD windowsBuild()
{
    using Fn = LONG(WINAPI*)(OSVERSIONINFOW*);
    const HMODULE nt = ::GetModuleHandleW(L"ntdll.dll");
    const auto fn = nt ? reinterpret_cast<Fn>(reinterpret_cast<void*>(::GetProcAddress(nt, "RtlGetVersion"))) : nullptr;
    OSVERSIONINFOW v{};
    v.dwOSVersionInfoSize = sizeof(v);
    if (!fn || fn(&v) != 0) return 0;
    return v.dwBuildNumber;
}

winrt::hstring wide(const std::string& s)
{
    if (s.empty()) return {};
    const int n = ::MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(n), L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return winrt::hstring(w);
}

struct Pair {
    int                         slot = 0;
    std::unique_ptr<DawClient>  client;
    Profile                     profile;
    m2v::MidiVirtualDevice      device{ nullptr };
    m2::MidiEndpointConnection  conn{ nullptr };
    winrt::event_token          rx{};
    std::mutex                  sendMx;
    std::atomic<bool>           live{ false };
    bool                        inUse = false;
    std::int64_t                useCheckMs = 0;
};

// MCU bytes out, one packet per call (a SysEx is several).
void send(Pair& p, const std::vector<mcu::Bytes>& msgs)
{
    if (msgs.empty() || !p.live.load()) return;
    std::vector<std::uint32_t> words;
    for (const auto& m : msgs)
        if (!m.empty()) ump::fromMidi1(m.data(), m.size(), 0, words);
    std::lock_guard<std::mutex> lk(p.sendMx);
    if (!p.conn) return;
    const std::uint64_t now = m2::MidiClock::TimestampConstantSendImmediately();
    std::size_t i = 0;
    while (i < words.size()) {
        const int n = ump::packetWords(words[i]);
        if (i + static_cast<std::size_t>(n) > words.size()) break;
        p.conn.SendSingleMessageWordArray(now, static_cast<std::uint32_t>(i), static_cast<std::uint8_t>(n), words);
        i += static_cast<std::size_t>(n);
    }
}

// The worker tells how opening went and when it is done; shared, so a worker that
// hangs inside Windows (below) can outlive the wait for it.
struct Sync {
    std::mutex              m;
    std::condition_variable cv;
    bool                    opened = false, ok = false, finished = false;
};

// ⛔ A WINDOWS FAULT CAN HANG THE PORTS (microsoft/MIDI #1236, #1348, 15.12.2026 on
// the StoerPC, build 26200.8875): taking a virtual device down hangs in
// DisconnectEndpointConnection, and from then on the MIDI service answers nobody,
// so making a device hangs too. Microsoft's fix comes through Windows Update. ORC
// waits a few seconds, leaves the worker where it hangs, says why on the DAW page
// and keeps running; the ports stay off until ORC starts again.
constexpr auto kOpenWait = std::chrono::seconds(8);
constexpr auto kStopWait = std::chrono::seconds(3);
constexpr const char* kStuck =
    "Windows MIDI Services stopped answering, a fault in Windows that Windows Update fixes; "
    "the MIDI ports stay off until ORC starts again";

struct State {
    std::mutex                          mx;
    std::shared_ptr<Sync>               sync;
    bool                                stuck = false;   // a worker hangs inside Windows
    std::vector<std::unique_ptr<Pair>>  pairs;
    std::thread                         worker;
    std::atomic<bool>                   run{ false };
    PortPlan                            plan;
    bool                                failed = false;
    std::string                         err;
    m2::MidiSession                     session{ nullptr };
};

// Never destroyed: a worker left hanging inside Windows still points at it when
// ORC quits.
State& st()
{
    static State* s = new State;
    return *s;
}

// On the worker. Everything WinRT throws becomes `err`.
bool open_(State& s, const PortPlan& plan)
{
    if (windowsBuild() < kFirstBuild) {
        s.err = "the DAW bridge's MIDI ports need Windows 11 25H2 or later";
        return false;
    }
    try {
        if (!m2::MidiApi::EnsureServiceAvailable()) { s.err = "the Windows MIDI service did not start"; return false; }
        if (!m2v::MidiVirtualDeviceManager::IsTransportAvailable()) {
            s.err = "Windows MIDI Services has no virtual devices here";
            return false;
        }
        s.session = m2::MidiSession::Create(L"ORC DAW Bridge");
        if (!s.session) { s.err = "no Windows MIDI session"; return false; }
        for (int slot = 0; slot < static_cast<int>(plan.size()); ++slot) {
            const PortSlot& want = plan[static_cast<size_t>(slot)];
            if (!want.on) continue;
            // In the list at once: a port that fails half made is taken down by
            // close_ with the rest (its receive callback points at it).
            Pair* pair = nullptr;
            {
                auto made = std::make_unique<Pair>();
                pair = made.get();
                std::lock_guard<std::mutex> lk(s.mx);
                s.pairs.push_back(std::move(made));
            }
            pair->slot = slot;
            const auto known = findProfile(want.profile);
            pair->profile = known ? *known : Profile{ want.profile, "" };
            pair->client = makeClient(want.dialect, slot, pair->profile.name);

            const winrt::hstring name = wide(portName(slot));
            m2e::MidiDeclaredEndpointInfo info;
            info.Name(name);
            info.ProductInstanceId(wide("ORC-DAW-" + std::to_string(slot + 1)));   // fixed: the DAW finds it again
            info.SupportsMidi10Protocol(true);
            info.SupportsMidi20Protocol(false);
            info.SupportsReceivingJitterReductionTimestamps(false);
            info.SupportsSendingJitterReductionTimestamps(false);
            info.HasStaticFunctionBlocks(true);
            info.DeclaredFunctionBlockCount(1);
            info.SpecificationVersionMajor(1);
            info.SpecificationVersionMinor(1);
            m2v::MidiVirtualDeviceCreationConfig cfg(name, L"ORC DAW Bridge", L"St\u00f6rsender", info);
            cfg.CreateOnlyUmpEndpoints(false);   // MIDI 1.0 ports for the DAWs
            m2e::MidiFunctionBlock fb;
            fb.Number(0);
            fb.IsActive(true);
            fb.Name(name);
            fb.FirstGroup(m2::MidiGroup(static_cast<std::uint8_t>(0)));
            fb.GroupCount(1);
            fb.Direction(m2e::MidiFunctionBlockDirection::Bidirectional);
            fb.RepresentsMidi10Connection(m2e::MidiFunctionBlockRepresentsMidi10Connection::YesBandwidthUnrestricted);
            cfg.FunctionBlocks().Append(fb);

            pair->device = m2v::MidiVirtualDeviceManager::CreateVirtualDevice(cfg);
            if (!pair->device) { s.err = "the virtual port " + portName(slot) + " could not be made"; return false; }
            pair->conn = s.session.CreateEndpointConnection(pair->device.DeviceEndpointDeviceId());
            if (!pair->conn) { s.err = "no connection to " + portName(slot); return false; }
            Pair* raw = pair;
            pair->rx = pair->conn.MessageReceived(
                [raw](m2::IMidiMessageReceivedEventSource const&, m2::MidiMessageReceivedEventArgs const& a) {
                    if (!raw->live.load()) return;
                    std::uint32_t w[4] = { 0, 0, 0, 0 };
                    const std::uint8_t n = a.FillWords(w[0], w[1], w[2], w[3]);
                    std::vector<std::uint8_t> bytes;
                    ump::toMidi1(w, n, bytes);
                    if (bytes.empty()) return;
                    send(*raw, raw->client->fromDaw(bytes.data(), bytes.size(), nowMs()));
                });
            // The device answers discovery on this connection: without it the port
            // sends and never receives (Microsoft's sample).
            if (pair->conn.AddMessageProcessingPlugin(pair->device) != m2::MidiMessageProcessingPluginAddResult::Succeeded) {
                s.err = "the virtual port " + portName(slot) + " did not take its connection";
                return false;
            }
            pair->live.store(true);
            if (!pair->conn.Open()) { pair->live.store(false); s.err = "the virtual port " + portName(slot) + " did not open"; return false; }
        }
    } catch (const winrt::hresult_error& e) {
        static const char* kHex = "0123456789ABCDEF";
        const auto code = static_cast<std::uint32_t>(e.code());
        std::string hex = "0x";
        for (int k = 7; k >= 0; --k) hex.push_back(kHex[(code >> (k * 4)) & 0xF]);
        s.err = "Windows MIDI Services failed (" + hex + ")";
        return false;
    } catch (...) {
        s.err = "Windows MIDI Services failed";
        return false;
    }
    return true;
}

// On the worker, the same thread that made them.
void close_(State& s)
{
    std::vector<std::unique_ptr<Pair>> pairs;
    {
        std::lock_guard<std::mutex> lk(s.mx);
        pairs.swap(s.pairs);
    }
    try {
        for (auto& p : pairs) {
            p->live.store(false);
            if (p->conn) {
                if (p->rx) p->conn.MessageReceived(p->rx);
                if (s.session) s.session.DisconnectEndpointConnection(p->conn.ConnectionId());
            }
            {
                std::lock_guard<std::mutex> lk(p->sendMx);
                p->conn = nullptr;
            }
            p->device = nullptr;
            if (p->client) p->client->close();
        }
        if (s.session) s.session.Close();
    } catch (...) {
    }
    s.session = nullptr;
}

void tick_(State& s)
{
    const std::int64_t t = nowMs();
    std::lock_guard<std::mutex> lk(s.mx);
    for (auto& p : s.pairs) {
        if (t - p->useCheckMs >= 1000) {
            p->useCheckMs = t;
            bool inUse = false;
            try { inUse = p->device && p->device.IsClientEndpointInUse(); } catch (...) {}
            if (p->inUse && !inUse && p->client->slot() >= 0) {
                p->client->close();
                orc::logLine("DAW: %s closed %s, slot %d free\n", p->profile.name.c_str(),
                             portName(p->slot).c_str(), p->slot + 1);
            }
            p->inUse = inUse;
        }
        send(*p, p->client->tick(t));
    }
}

// The worker: makes the ports, says how it went, ticks until told to stop, takes
// them down.
void giveUp_(State& s, const char* when)
{
    s.worker.detach();
    s.stuck = true;
    {
        std::lock_guard<std::mutex> lk(s.mx);
        s.err = kStuck;
    }
    orc::logLine("DAW: Windows MIDI Services hangs %s; MIDI ports off until ORC restarts\n", when);
}

bool start_(State& s, const PortPlan& plan)
{
    auto sync = std::make_shared<Sync>();
    s.sync = sync;
    s.run.store(true);
    s.worker = std::thread([&s, plan, sync] {
        try { winrt::init_apartment(winrt::apartment_type::multi_threaded); } catch (...) {}
        const bool good = open_(s, plan);
        if (!good) close_(s);
        {
            std::lock_guard<std::mutex> lk(sync->m);
            sync->ok = good;
            sync->opened = true;
        }
        sync->cv.notify_all();
        if (good)
            while (s.run.load()) {
                tick_(s);
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
        if (good) close_(s);
        winrt::uninit_apartment();
        {
            std::lock_guard<std::mutex> lk(sync->m);
            sync->finished = true;
        }
        sync->cv.notify_all();
    });
    bool opened = false, ok = false;
    {
        std::unique_lock<std::mutex> lk(sync->m);
        opened = sync->cv.wait_for(lk, kOpenWait, [&] { return sync->opened; });
        ok = sync->ok;
    }
    if (!opened) {
        s.run.store(false);
        giveUp_(s, "making the ports");
        return false;
    }
    return ok;
}

void stop_(State& s)
{
    s.run.store(false);
    if (!s.worker.joinable()) return;
    bool finished = false;
    {
        std::unique_lock<std::mutex> lk(s.sync->m);
        finished = s.sync->cv.wait_for(lk, kStopWait, [&] { return s.sync->finished; });
    }
    if (finished) s.worker.join();
    else giveUp_(s, "taking the ports down");
}

} // namespace

void MidiPorts::keep(bool want, const PortPlan& plan)
{
    State& s = st();
    if (s.stuck) return;   // lastError() says why
    const bool on = s.run.load();
    if (want && on && plan != s.plan) {
        stop_(s);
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
        s.plan = plan;
        if (start_(s, plan)) {
            std::string names;
            {
                std::lock_guard<std::mutex> lk(s.mx);
                for (const auto& p : s.pairs)
                    names += (names.empty() ? "" : ", ") + portName(p->slot) + " (" + p->profile.name + ")";
            }
            orc::logLine("DAW: MIDI ports open: %s\n", names.empty() ? "none, no slot is on" : names.c_str());
        } else {
            stop_(s);
            std::string err;
            {
                std::lock_guard<std::mutex> lk(s.mx);
                err = s.err;
            }
            orc::logLine("DAW: MIDI ports not open: %s\n", err.c_str());
            s.failed = true;
        }
    } else {
        stop_(s);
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

// The profiles name Mac programs (bundle identifiers); on Windows the port tells
// when the DAW went (above), and there is no program to choose.
bool appRunning(const std::string&) { return true; }
std::vector<std::pair<std::string, std::string>> runningApps() { return {}; }

} // namespace orc::daw
