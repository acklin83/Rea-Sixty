// What a plug-in says about its own channels: name and colour per parameter.
//
// No plug-in format has a colour field for a parameter (VST3's ParameterInfo
// and CLAP's clap_param_info carry a name at most), so this is an agreement of
// our own, first spoken by TRAPS (2026-12-25, its src/util/SurfaceInfo.h):
//   - the plug-in has a parameter named kPluginInfoParamName
//   - its TEXT at the normalised value i / 255 describes parameter i
//   - "<name> #RRGGBB"; anything else means there is nothing to show
// Being a parameter of the instance, it always speaks for that instance.
#pragma once

#include <cstdint>
#include <string>

namespace uf8 {

inline constexpr const char* kPluginInfoParamName = "Control Surface Info";
inline constexpr int         kPluginInfoMaxIndex  = 255;

struct PluginStripInfo {
    std::string name;       // UTF-8; empty = the plug-in says nothing
    uint32_t    rgb = 0;    // 0xRRGGBB
};

inline double pluginInfoNorm(int param)
{
    return static_cast<double>(param) / kPluginInfoMaxIndex;
}

inline PluginStripInfo parsePluginStripInfo(const std::string& text)
{
    PluginStripInfo out;
    const size_t n = text.size();
    if (n < 9 || text[n - 8] != ' ' || text[n - 7] != '#') return out;
    uint32_t rgb = 0;
    for (size_t i = n - 6; i < n; ++i) {
        const char c = text[i];
        int d = -1;
        if (c >= '0' && c <= '9')      d = c - '0';
        else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
        else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
        if (d < 0) return out;
        rgb = (rgb << 4) | static_cast<uint32_t>(d);
    }
    out.name = text.substr(0, n - 8);
    out.rgb  = rgb;
    return out;
}

} // namespace uf8
