// Measurement M11 (DAW Bridge plan, block H), Windows: do ORC's MIDI ports show
// up as MIDI 1.0 ports, under the name a DAW would pick?
//
// Opens the ports through the same code ORC uses (DawMidiWin.cpp), slot 1 with
// MCU, waits, lists every MIDI 1.0 input and output Windows reports (WinMM, the
// API most DAWs use), switches the slot off and ends. No device, no message sent.
//
//   daw_midi_probe [--secs N]     N seconds with the ports open (default 3)
//
// Exit code 0 when "ORC DAW 1" is there as an input and as an output.

#include "DawMidi.h"

#include <windows.h>
#include <mmsystem.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>

namespace {

std::string narrow(const wchar_t* w)
{
    const int n = ::WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    if (n <= 1) return {};
    std::string s(static_cast<size_t>(n - 1), '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), n, nullptr, nullptr);
    return s;
}

} // namespace

int main(int argc, char** argv)
{
    // Every line at once: a probe that hangs inside Windows still shows how far it got.
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    int secs = 3;
    for (int i = 1; i + 1 < argc; ++i)
        if (std::strcmp(argv[i], "--secs") == 0) secs = std::atoi(argv[i + 1]);

    orc::daw::PortPlan plan;
    plan[0] = { true, "mcu", "Mackie Control" };
    auto& ports = orc::daw::midiPorts();
    std::printf("opening slot 1 (MCU)\n");
    ports.keep(true, plan);
    // keep() only asks; the ports' worker makes the port (DawMidiWin.cpp).
    for (int i = 0; i < 120 && !ports.open(0) && ports.lastError().empty(); ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        ports.keep(true, plan);   // as Surface does every pass: notices a hang
    }
    std::printf("ports running: %s, slot 1 open: %s\n", ports.running() ? "yes" : "no", ports.open(0) ? "yes" : "no");
    if (!ports.lastError().empty()) std::printf("error: %s\n", ports.lastError().c_str());

    std::this_thread::sleep_for(std::chrono::seconds(secs));

    const std::string want = orc::daw::portName(0);
    bool in = false, out = false;
    const UINT nIn = ::midiInGetNumDevs();
    std::printf("MIDI 1.0 inputs (%u):\n", nIn);
    for (UINT i = 0; i < nIn; ++i) {
        MIDIINCAPSW c{};
        if (::midiInGetDevCapsW(i, &c, sizeof c) != MMSYSERR_NOERROR) continue;
        const std::string name = narrow(c.szPname);
        std::printf("  %u  %s\n", i, name.c_str());
        if (name == want) in = true;
    }
    const UINT nOut = ::midiOutGetNumDevs();
    std::printf("MIDI 1.0 outputs (%u):\n", nOut);
    for (UINT i = 0; i < nOut; ++i) {
        MIDIOUTCAPSW c{};
        if (::midiOutGetDevCapsW(i, &c, sizeof c) != MMSYSERR_NOERROR) continue;
        const std::string name = narrow(c.szPname);
        std::printf("  %u  %s\n", i, name.c_str());
        if (name == want) out = true;
    }

    // Off: the port goes silent and stays until the process ends (ORC never takes
    // one down). The second run of this probe tells whether the end of the process
    // left Windows' MIDI service answering.
    std::printf("switching off\n");
    ports.keep(false, {});
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    std::printf("slot 1 open after off: %s\n", ports.open(0) ? "yes" : "no");
    if (!ports.lastError().empty()) std::printf("error: %s\n", ports.lastError().c_str());
    std::printf("\"%s\" as input: %s, as output: %s\n", want.c_str(), in ? "yes" : "no", out ? "yes" : "no");
    return in && out ? 0 : 1;
}
