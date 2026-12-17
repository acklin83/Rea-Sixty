#include "OrcModes.h"

#include "ModeSettings.h"
#include "ModeSync.h"
#include "OrcConfig.h"
#include "OrcFiles.h"
#include "OrcHandover.h"
#include "OrcLog.h"

#include <cstdlib>

namespace orc::modes {


std::string dir()
{
    const std::string d = orc::supportDir() + "/modes";
    orc_files::makeDir(d);
    return d;
}

std::string read(const char* key)
{
    std::string v = orc_handover::readFile(dir() + "/" + key);
    while (!v.empty() && (v.back() == '\n' || v.back() == '\r')) v.pop_back();
    return v;
}

long long stamp(const char* key)
{
    return std::atoll(orc_handover::readFile(dir() + "/" + key + ".stamp").c_str());
}

void write(const char* key, const std::string& value, long long st)
{
    // A newline would cut the value when Rea-Sixty imports it into ExtState.
    if (value.find('\n') != std::string::npos) return;
    if (value == read(key)) return;   // unchanged: no write, no new stamp
    orc_handover::writeFile(dir() + "/" + key, value);
    orc_handover::writeFile(dir() + "/" + key + ".stamp", std::to_string(st));
}

void write(const char* key, const std::string& value)
{
    write(key, value, modesync::nowMs());
}

int importFromReaper()
{
    const std::string reaper = orc_files::reaperFolder();
    if (reaper.empty()) return 0;
    const std::string ini = orc_handover::readFile(reaper + "/reaper-extstate.ini");
    if (ini.empty()) return 0;
    const auto vals = modesettings::parseIni(ini, "rea_sixty");
    int n = 0;
    for (const char* key : modesettings::kImportKeys) {
        const auto it = vals.find(key);
        if (it == vals.end() || it->second.empty()) continue;
        write(key, it->second);
        ++n;
    }
    orc::logLine("ORC: imported %d mode setting(s) from REAPER\n", n);
    return n;
}

std::string syncOut()
{
    return modesync::format(modesync::collect([](const char* k) { return read(k); },
                                              [](const char* k) { return stamp(k); }));
}

int syncIn(const std::string& returned)
{
    int n = 0;
    for (const auto& v : modesync::parse(returned)) {
        bool known = false;
        for (const char* k : modesettings::kImportKeys) known = known || v.key == k;
        if (!known) continue;
        if (!modesync::takeIncoming(stamp(v.key.c_str()), v.stamp, v.value, /*incomingIsOrc*/ false))
            continue;
        write(v.key.c_str(), v.value, v.stamp);
        ++n;
    }
    orc::logLine("ORC: took %d Hue/DynaMount/OBS value(s) from REAPER\n", n);
    return n;
}

} // namespace orc::modes
