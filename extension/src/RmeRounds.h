#pragma once
//
// ⇨ THE NAME ROUNDS ORC SHARES WITH REA-SIXTY (Frank 15.12.2026).
//
// TotalMix sends a remote no level meters while it answers that remote's /sendall
// (about 1.5 s per round, measured 15.12.2026), and it says nothing when a channel
// is hidden, so the rounds have to be asked somewhere (RmeManager.h, setRoundSink).
// ORC asks them on MoreMe's remote, which it keeps running while REAPER has the
// surfaces, and writes each finished round's names next to rme.json. Rea-Sixty, on
// the surfaces' remote, reads them instead of asking itself; a file older than
// kRoundsFreshMs (ORC not running) is not taken, and Rea-Sixty asks again.
//
//   {"ms":1797341234567,"in":[0,1,4],"pb":[0,2],"out":[0,1,2]}
//
// ms: wall clock (system_clock) when ORC wrote it, so another process can tell
// its age. Header only, no file access: the callers read and write.

#include "RmeState.h"

#include <cstdlib>
#include <set>
#include <string>

namespace reasixty::rme {

inline const char* roundsFileName() { return "rme-rounds.json"; }
constexpr long long kRoundsFreshMs = 10000;

inline std::string roundsToJson(const NameRound& r, long long wallMs)
{
    auto list = [](const std::set<int>& v) {
        std::string s = "[";
        for (const int i : v) s += (s.size() > 1 ? "," : "") + std::to_string(i);
        return s + "]";
    };
    return "{\"ms\":" + std::to_string(wallMs) + ",\"in\":" + list(r.inputs) + ",\"pb\":" + list(r.playbacks)
         + ",\"out\":" + list(r.outputs) + "}";
}

// False for anything that is not such a file (a half-written one included).
inline bool roundsFromJson(const std::string& s, NameRound& r, long long& wallMs)
{
    r = NameRound{};
    const std::size_t m = s.find("\"ms\":");
    if (m == std::string::npos) return false;
    char* end = nullptr;
    wallMs = std::strtoll(s.c_str() + m + 5, &end, 10);
    if (!end || end == s.c_str() + m + 5) return false;
    auto list = [&](const char* key, std::set<int>& out) {
        const std::string k = std::string("\"") + key + "\":[";
        const std::size_t at = s.find(k);
        if (at == std::string::npos) return false;
        const char* p = s.c_str() + at + k.size();
        for (;;) {
            while (*p == ' ' || *p == ',') ++p;
            if (*p == ']') return true;
            char* e = nullptr;
            const long v = std::strtol(p, &e, 10);
            if (!e || e == p || v < 0) return false;
            out.insert(static_cast<int>(v));
            p = e;
        }
    };
    return list("in", r.inputs) && list("pb", r.playbacks) && list("out", r.outputs);
}

} // namespace reasixty::rme
