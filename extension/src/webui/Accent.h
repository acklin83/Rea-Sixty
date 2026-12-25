// The one accent of the web windows (settings and Learn-HUD), from the colour the
// user picked in Appearance: the colour itself, the writing on it, and the colour
// writing takes on a card. The last two are worked out here, so that whatever is
// picked can be read; the page only sets them.
#pragma once

#include <cmath>

namespace uf8::webui {

constexpr int kAccentDefault = 0xF2C94C;   // the yellow of extension/webui/app.css, --acc

struct Accent {
    int on;        // writing on the accent
    int ink;       // the accent as writing on a card of the theme
    int inkDark;   // the same on a display of the hardware, dark in both themes
};

// Relative luminance and contrast as WCAG 2 defines them.
inline double accentLuminance(int rgb)
{
    double sum = 0;
    const double weight[3] = {0.2126, 0.7152, 0.0722};
    for (int i = 0; i < 3; ++i) {
        const double c = ((rgb >> (16 - 8 * i)) & 0xFF) / 255.0;
        sum += weight[i] * (c <= 0.03928 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4));
    }
    return sum;
}
inline double accentContrast(int a, int b)
{
    const double x = accentLuminance(a), y = accentLuminance(b);
    return ((x > y ? x : y) + 0.05) / ((x > y ? y : x) + 0.05);
}
// `rgb` moved towards white (dark ground) or black (light ground) as far as it
// takes to be read on `ground`, 4.5 : 1.
inline int accentInk(int rgb, int ground, bool towardsWhite)
{
    const int to = towardsWhite ? 255 : 0;
    int out = rgb;
    for (int step = 0; step <= 20; ++step) {
        out = 0;
        for (int i = 0; i < 3; ++i) {
            const int c = (rgb >> (16 - 8 * i)) & 0xFF;
            out = (out << 8) | static_cast<int>(std::lround(c + (to - c) * step / 20.0));
        }
        if (accentContrast(out, ground) >= 4.5) break;
    }
    return out;
}
inline Accent accentFor(int rgb, bool light)
{
    const int dark = 0x000000, white = 0xFFFFFF;   // one of the two always reaches 4.5 : 1
    Accent a;
    a.on      = accentContrast(rgb, dark) >= accentContrast(rgb, white) ? dark : white;
    a.inkDark = accentInk(rgb, 0x24262C, true);
    a.ink     = light ? accentInk(rgb, 0xF1F2F4, false) : a.inkDark;
    return a;
}

} // namespace uf8::webui
