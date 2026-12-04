// The DAW bridge's MIDI ports where ORC has none yet (Windows, until block H).
#include "DawMidi.h"

namespace orc::daw {

void MidiPorts::keep(bool, const PortPlan&) {}
bool MidiPorts::running() const { return false; }
bool MidiPorts::open(int) const { return false; }
std::string MidiPorts::lastError() const { return "MIDI ports come later on Windows"; }

MidiPorts& midiPorts()
{
    static MidiPorts p;
    return p;
}

std::string portName(int slot) { return "ORC DAW " + std::to_string(slot + 1); }

bool appRunning(const std::string&) { return true; }
std::vector<std::pair<std::string, std::string>> runningApps() { return {}; }

} // namespace orc::daw
