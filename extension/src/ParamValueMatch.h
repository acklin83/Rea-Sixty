#pragma once
//
// Value match across DIFFERENT plug-ins (Frank 2026-12-10). A parameter
// group links the instances under the cursor whatever the strip, so a 4K E
// on one track and a 4K B on the other move together. Both run HF Gain from
// 0 to 15 dB, but along different curves: the same knob position read
// 9.1 dB on the 4K E and 8.5 dB on the 4K B. Between different plug-ins the
// group therefore carries the SHOWN value: the leader's text ("9.1 dB") is
// read, and the member's knob position that shows the same is searched with
// the member's own formatter (TrackFX_FormatParamValueNormalized, which
// formats without writing). The same plug-in on both sides keeps the 1:1
// position: identical curve, nothing to search.
//
// Pure and header-only so ctest pins it (tests/test_param_groups.cpp).
//

#include <cmath>
#include <string_view>

namespace uf8::value_match {

enum class Unit { None, Plain, dB, Hz, Percent, Seconds, Ratio };

struct Shown {
    bool   ok   = false;
    double v    = 0.0;
    Unit   unit = Unit::None;
};

// Read a plug-in's display text as number + unit. Only text that STARTS with
// the number counts ("L 50", "In", "Off", "C" are not numbers here, so a pan
// or a switch falls back to the position). Units are folded: "1.5k",
// "1.5 kHz" and "1500 Hz" are all 1500 Hz; "250 ms" is 0.25 s; "4:1" and
// "4.0 : 1" are ratio 4. "∞" (UTF-8) reads as a very large number with the
// sign in front of it ("-∞ dB", "∞:1").
inline Shown parseShown(std::string_view s)
{
    Shown r;
    size_t i = 0;
    auto skipSpace = [&] { while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) ++i; };
    skipSpace();
    bool neg = false;
    if (i < s.size() && (s[i] == '+' || s[i] == '-')) { neg = (s[i] == '-'); ++i; }
    skipSpace();
    double v = 0.0;
    bool digits = false;
    if (i + 3 <= s.size()
        && static_cast<unsigned char>(s[i])     == 0xE2
        && static_cast<unsigned char>(s[i + 1]) == 0x88
        && static_cast<unsigned char>(s[i + 2]) == 0x9E) {
        v = 1e9; digits = true; i += 3;
    } else {
        while (i < s.size() && s[i] >= '0' && s[i] <= '9') { v = v * 10 + (s[i] - '0'); ++i; digits = true; }
        if (i < s.size() && s[i] == '.') {
            ++i;
            double f = 0.1;
            while (i < s.size() && s[i] >= '0' && s[i] <= '9') { v += (s[i] - '0') * f; f *= 0.1; ++i; digits = true; }
        }
    }
    if (!digits) return r;
    if (neg) v = -v;
    skipSpace();
    std::string_view rest = s.substr(i);
    auto starts = [&](std::string_view p) {
        if (rest.size() < p.size()) return false;
        for (size_t k = 0; k < p.size(); ++k) {
            char a = rest[k], b = p[k];
            if (a >= 'A' && a <= 'Z') a = static_cast<char>(a - 'A' + 'a');
            if (a != b) return false;
        }
        return true;
    };
    r.ok = true;
    if (rest.empty())                         { r.unit = Unit::Plain; }
    else if (starts("db"))                    { r.unit = Unit::dB; }
    else if (starts("khz") || starts("k"))    { r.unit = Unit::Hz; v *= 1000.0; }
    else if (starts("hz"))                    { r.unit = Unit::Hz; }
    else if (starts("%"))                     { r.unit = Unit::Percent; }
    else if (starts("ms"))                    { r.unit = Unit::Seconds; v *= 0.001; }
    else if (starts("s"))                     { r.unit = Unit::Seconds; }
    else if (starts(":"))                     { r.unit = Unit::Ratio; }
    else                                      { r.ok = false; }
    r.v = v;
    return r;
}

// The member's knob position (0..1) that shows `target`. `shownAt(n)` formats
// the member's parameter at position n (without writing). Needs a readable
// number in the target's unit at both ends and at every probe, and the two
// ends must differ (a display that is the same at both ends cannot be
// searched). The shown value may rise or fall with the position. Outside the
// member's range: the nearer end. Stepped parameters land on the nearest
// step. `ok` false = use the position as before.
template <class ShownAt>
double findNormForShown(ShownAt shownAt, const Shown& target, bool& ok, int iters = 24)
{
    ok = false;
    if (!target.ok) return 0.0;
    const Shown s0 = shownAt(0.0), s1 = shownAt(1.0);
    if (!s0.ok || !s1.ok || s0.unit != target.unit || s1.unit != target.unit) return 0.0;
    if (s0.v == s1.v) return 0.0;
    const bool rising = s1.v > s0.v;
    const double lo_v = rising ? s0.v : s1.v, hi_v = rising ? s1.v : s0.v;
    ok = true;
    if (target.v <= lo_v) return rising ? 0.0 : 1.0;
    if (target.v >= hi_v) return rising ? 1.0 : 0.0;
    double lo = 0.0, hi = 1.0;
    double vLo = s0.v, vHi = s1.v;
    for (int k = 0; k < iters; ++k) {
        const double mid = 0.5 * (lo + hi);
        const Shown sm = shownAt(mid);
        if (!sm.ok || sm.unit != target.unit) { ok = false; return 0.0; }
        const bool below = rising ? (sm.v < target.v) : (sm.v > target.v);
        if (below) { lo = mid; vLo = sm.v; } else { hi = mid; vHi = sm.v; }
    }
    return (std::fabs(vLo - target.v) <= std::fabs(vHi - target.v)) ? lo : hi;
}

}  // namespace uf8::value_match
