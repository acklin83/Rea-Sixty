// The DAW bridge's MIDI ports on Windows: Windows MIDI Services virtual devices
// (DawMidi.h, DAW Bridge plan block H).
//
// ⇨ ONE VIRTUAL DEVICE PER SLOT, "ORC DAW 1": its function block carries the same
// name, so a DAW using the MIDI 1.0 ports (WinMM, WinRT MIDI 1.0) sees one input
// and one output called "ORC DAW 1", as on the Mac (Microsoft, "How Windows MIDI
// Services generates MIDI 1.0 port names": a port name that repeats the endpoint
// name is used as it is; measured on the StoerPC 15.12.2026, M11). The device
// speaks UMP; DawUmp.h turns it into MCU or HUI bytes and back.
//
// ⛔ Only from Windows 11 25H2 (build 26200), Frank F2/F10 04.12.2026. ORC brings
// Microsoft's API (Windows.Devices.Midi2.dll + .pri, NuGet, preview with go-live
// terms) beside ORC.exe until Windows has it; C++/WinRT loads it from there when
// Windows has no registration, and Windows' own copy wins once it does. Below
// 25H2 nothing of it is touched and the DAW page says why.
//
// ⛔ A PORT IS NEVER TAKEN DOWN WHILE ORC RUNS (Frank 15.12.2026). On a Windows
// without Microsoft's fix (microsoft/MIDI #1047, #1236, #1348; the fix sits behind
// the gate Feature_Servicing_MIDI2VirtualDeviceOpenDuringTeardownDeadlock, switched
// on machine by machine, and Midi2.VirtualMidiTransport.dll stays 1.0.15.0 either
// way) taking a virtual device down hangs in DisconnectEndpointConnection, and the
// MIDI service then answers nobody, every program's MIDI included, until Windows
// restarts. Seen on the StoerPC 15.12.2026 on 26200.8875 and on 26200.10251. So a
// slot's port is made the first time the slot is wanted and stays until ORC quits:
// switched off it is silent and its slot is free, a new profile swaps the client
// behind it.
//
// ⛔ ORC NEVER WAITS FOR WINDOWS. keep() only says what is wanted; the worker makes
// and parks the ports. A worker that does not come back from Windows within 8 s
// marks the ports as not answering, and ORC goes on without them.
//
// ⇨ THE DAW QUIT: MCU and HUI have no goodbye. On the Mac ORC asks whether the
// profile's program still runs; here the device knows whether anyone has its port
// open (IsClientEndpointInUse), checked once a second.
//
// Threads: the worker owns every WinRT object (multithreaded apartment) and lives
// until the process ends. Packets from the DAW come on the service's threads and go
// to the slot's client under the pair's client mutex; sends go out under its send
// mutex.

#include "DawMidi.h"

#include "DawClient.h"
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

#include <array>
#include <atomic>
#include <chrono>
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
constexpr std::int64_t kApplyWaitMs = 8000;
constexpr const char* kStuck =
    "Windows MIDI Services does not answer, a fault in Windows that a Windows update fixes; "
    "the MIDI ports stay off until Windows and ORC restart";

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

std::string hexOf(std::uint32_t code)
{
    static const char* kHex = "0123456789ABCDEF";
    std::string hex = "0x";
    for (int k = 7; k >= 0; --k) hex.push_back(kHex[(code >> (k * 4)) & 0xF]);
    return hex;
}

// One slot's port. Made once, never freed: the receive callback points at it.
struct Pair {
    int                         slot = 0;
    std::mutex                  clientMx;          // client, dialect, profile
    std::unique_ptr<DawClient>  client;
    std::string                 dialect;
    Profile                     profile;
    m2v::MidiVirtualDevice      device{ nullptr };
    m2::MidiEndpointConnection  conn{ nullptr };
    std::mutex                  sendMx;
    std::atomic<bool>           live{ false };     // on: the DAW's bytes reach the client
    bool                        inUse = false;     // the worker's
    std::int64_t                useCheckMs = 0;
};

// MCU or HUI bytes out, one packet per call (a SysEx is several).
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

struct State {
    std::mutex                          mx;        // want, plan, gen, err, pairs (the pointers)
    bool                                want = false;
    PortPlan                            plan;
    std::uint64_t                       gen = 0;   // counts changes of want/plan
    std::string                         err;
    std::array<std::unique_ptr<Pair>, 3> pairs;    // by slot
    bool                                started = false;
    std::atomic<std::int64_t>           applyingSince{ 0 };   // 0: not inside Windows
    std::atomic<bool>                   stuck{ false };
    m2::MidiSession                     session{ nullptr };   // the worker's
    bool                                sessionFailed = false;
};

// Never destroyed: the worker and the service's callbacks point into it until
// the process ends.
State& st()
{
    static State* s = new State;
    return *s;
}

void setErr(State& s, const std::string& e)
{
    std::lock_guard<std::mutex> lk(s.mx);
    s.err = e;
}

// The worker's: the session, once.
bool session_(State& s)
{
    if (s.session) return true;
    if (s.sessionFailed) return false;
    s.sessionFailed = true;
    if (windowsBuild() < kFirstBuild) {
        setErr(s, "the DAW bridge's MIDI ports need Windows 11 25H2 or later");
        return false;
    }
    if (!m2::MidiApi::EnsureServiceAvailable()) { setErr(s, "the Windows MIDI service did not start"); return false; }
    if (!m2v::MidiVirtualDeviceManager::IsTransportAvailable()) {
        setErr(s, "Windows MIDI Services has no virtual devices here");
        return false;
    }
    s.session = m2::MidiSession::Create(L"ORC DAW Bridge");
    if (!s.session) { setErr(s, "no Windows MIDI session"); return false; }
    s.sessionFailed = false;
    return true;
}

// The worker's: a slot's device, made once. nullptr when Windows refused.
Pair* make_(State& s, int slot)
{
    auto pair = std::make_unique<Pair>();
    pair->slot = slot;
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
    m2v::MidiVirtualDeviceCreationConfig cfg(name, L"ORC DAW Bridge", L"Störsender", info);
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
    if (!pair->device) { setErr(s, "the virtual port " + portName(slot) + " could not be made"); return nullptr; }
    pair->conn = s.session.CreateEndpointConnection(pair->device.DeviceEndpointDeviceId());
    if (!pair->conn) { setErr(s, "no connection to " + portName(slot)); return nullptr; }
    Pair* raw = pair.get();
    pair->conn.MessageReceived(
        [raw](m2::IMidiMessageReceivedEventSource const&, m2::MidiMessageReceivedEventArgs const& a) {
            if (!raw->live.load()) return;
            std::uint32_t w[4] = { 0, 0, 0, 0 };
            const std::uint8_t n = a.FillWords(w[0], w[1], w[2], w[3]);
            std::vector<std::uint8_t> bytes;
            ump::toMidi1(w, n, bytes);
            if (bytes.empty()) return;
            std::vector<mcu::Bytes> reply;
            {
                std::lock_guard<std::mutex> lk(raw->clientMx);
                if (raw->client) reply = raw->client->fromDaw(bytes.data(), bytes.size(), nowMs());
            }
            send(*raw, reply);
        });
    // The device answers discovery on this connection: without it the port sends
    // and never receives (Microsoft's sample).
    if (pair->conn.AddMessageProcessingPlugin(pair->device) != m2::MidiMessageProcessingPluginAddResult::Succeeded) {
        setErr(s, "the virtual port " + portName(slot) + " did not take its connection");
        return nullptr;
    }
    if (!pair->conn.Open()) { setErr(s, "the virtual port " + portName(slot) + " did not open"); return nullptr; }
    std::lock_guard<std::mutex> lk(s.mx);
    s.pairs[static_cast<size_t>(slot)] = std::move(pair);
    return raw;
}

// The worker's: what keep() asked for, onto the ports. Nothing is taken down.
void apply_(State& s, bool want, const PortPlan& plan)
{
    for (int slot = 0; slot < static_cast<int>(plan.size()); ++slot) {
        const PortSlot& ps = plan[static_cast<size_t>(slot)];
        const bool on = want && ps.on;
        Pair* p = nullptr;
        {
            std::lock_guard<std::mutex> lk(s.mx);
            p = s.pairs[static_cast<size_t>(slot)].get();
        }
        if (!on) {
            if (p && p->live.exchange(false)) {
                std::lock_guard<std::mutex> lk(p->clientMx);
                if (p->client) p->client->close();
                orc::logLine("DAW: %s silent, its slot free (the port stays, ORC never takes one down)\n",
                             portName(slot).c_str());
            }
            continue;
        }
        if (!p) {
            try {
                if (!session_(s)) continue;
                p = make_(s, slot);
            } catch (const winrt::hresult_error& e) {
                setErr(s, "Windows MIDI Services failed (" + hexOf(static_cast<std::uint32_t>(e.code())) + ")");
                p = nullptr;
            } catch (...) {
                setErr(s, "Windows MIDI Services failed");
                p = nullptr;
            }
            if (!p) {
                std::string e;
                {
                    std::lock_guard<std::mutex> lk(s.mx);
                    e = s.err;
                }
                orc::logLine("DAW: %s not made: %s\n", portName(slot).c_str(), e.c_str());
                continue;
            }
        }
        // The client the profile asks for; a new profile or dialect, a new client.
        const auto known = findProfile(ps.profile);
        {
            std::lock_guard<std::mutex> lk(p->clientMx);
            if (!p->client || p->dialect != ps.dialect || p->profile.name != ps.profile) {
                if (p->client) p->client->close();
                p->profile = known ? *known : Profile{ ps.profile, "" };
                p->dialect = ps.dialect;
                p->client  = makeClient(ps.dialect, slot, p->profile.name);
            }
        }
        if (!p->live.exchange(true))
            orc::logLine("DAW: %s open (%s, %s)\n", portName(slot).c_str(), ps.profile.c_str(),
                         ps.dialect == "hui" ? "HUI" : "Mackie Control");
    }
}

void tick_(State& s)
{
    const std::int64_t t = nowMs();
    for (int slot = 0; slot < 3; ++slot) {
        Pair* p = nullptr;
        {
            std::lock_guard<std::mutex> lk(s.mx);
            p = s.pairs[static_cast<size_t>(slot)].get();
        }
        if (!p || !p->live.load()) continue;
        if (t - p->useCheckMs >= 1000) {
            p->useCheckMs = t;
            bool inUse = false;
            try { inUse = p->device && p->device.IsClientEndpointInUse(); } catch (...) {}
            if (p->inUse && !inUse) {
                std::lock_guard<std::mutex> lk(p->clientMx);
                if (p->client && p->client->slot() >= 0) {
                    p->client->close();
                    orc::logLine("DAW: %s closed %s, slot %d free\n", p->profile.name.c_str(),
                                 portName(slot).c_str(), slot + 1);
                }
            }
            p->inUse = inUse;
        }
        std::vector<mcu::Bytes> out;
        {
            std::lock_guard<std::mutex> lk(p->clientMx);
            if (p->client) out = p->client->tick(t);
        }
        send(*p, out);
    }
}

// Until the process ends: apply what changed, tick the clients.
void worker_(State& s)
{
    try { winrt::init_apartment(winrt::apartment_type::multi_threaded); } catch (...) {}
    std::uint64_t applied = ~std::uint64_t(0);
    for (;;) {
        std::uint64_t gen = 0;
        bool want = false;
        PortPlan plan;
        {
            std::lock_guard<std::mutex> lk(s.mx);
            gen = s.gen;
            want = s.want;
            plan = s.plan;
        }
        if (gen != applied) {
            applied = gen;
            s.applyingSince.store(nowMs());
            apply_(s, want, plan);
            s.applyingSince.store(0);
        }
        tick_(s);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
}

} // namespace

void MidiPorts::keep(bool want, const PortPlan& plan)
{
    State& s = st();
    if (s.stuck.load()) return;   // lastError() says why
    // A worker inside Windows for too long: the service does not answer.
    const std::int64_t since = s.applyingSince.load();
    if (since && nowMs() - since > kApplyWaitMs) {
        s.stuck.store(true);
        setErr(s, kStuck);
        orc::logLine("DAW: Windows MIDI Services hangs; MIDI ports off until Windows and ORC restart\n");
        return;
    }
    std::lock_guard<std::mutex> lk(s.mx);
    if (want == s.want && plan == s.plan) return;
    s.want = want;
    s.plan = plan;
    ++s.gen;
    if (want) s.err.clear();
    // The worker comes the first time a port is wanted, and stays.
    if (want && !s.started) {
        s.started = true;
        std::thread([&s] { worker_(s); }).detach();
    }
}

bool MidiPorts::running() const
{
    State& s = st();
    if (s.stuck.load()) return false;
    std::lock_guard<std::mutex> lk(s.mx);
    for (const auto& p : s.pairs) if (p && p->live.load()) return true;
    return false;
}

bool MidiPorts::open(int slot) const
{
    State& s = st();
    if (s.stuck.load() || slot < 0 || slot >= 3) return false;
    std::lock_guard<std::mutex> lk(s.mx);
    const auto& p = s.pairs[static_cast<size_t>(slot)];
    return p && p->live.load();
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
