// The "Control Surface Info" text a plug-in hands over (src/PluginStripInfo.h).
// The strings here are the ones TRAPS' own SurfaceInfoTest expects to write.
#include "PluginStripInfo.h"

#include <cmath>
#include <cstdio>

#define EXPECT(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); return 1; } } while (0)

int main()
{
    using namespace uf8;
    const auto k = parsePluginStripInfo("Kick #E94560");
    EXPECT(k.name == "Kick" && k.rgb == 0xE94560u);
    const auto s = parsePluginStripInfo("Snare Top #0000FF");
    EXPECT(s.name == "Snare Top" && s.rgb == 0x0000FFu);
    EXPECT(parsePluginStripInfo("Tom #2 #00bcd4").name == "Tom #2");
    // Nothing to show: the plug-in's own "-", an empty text, a bare value.
    EXPECT(parsePluginStripInfo("-").name.empty());
    EXPECT(parsePluginStripInfo("").name.empty());
    EXPECT(parsePluginStripInfo("17").name.empty());
    EXPECT(parsePluginStripInfo(" #E94560").name.empty());
    EXPECT(parsePluginStripInfo("Kick #E9456G").name.empty());
    // The index survives the trip through a normalised float.
    for (int i = 0; i <= kPluginInfoMaxIndex; ++i)
        EXPECT(std::lround(static_cast<float>(pluginInfoNorm(i)) * 255.0f) == i);
    std::printf("test_plugin_strip_info: all passed\n");
    return 0;
}
