// The Sticky Pot pane of the web settings window. Control for control the ImGui
// pane (SettingsScreen::drawStickyPot), in its order and with its conditions.
//
// Every pin of the project, one line per pinned track. A line is addressed by
// the track's GUID, never by its place in the list: a Clear renumbers the lines
// under it, and a message of the page may arrive after one.
#include "WebUiForm.h"

#include <string>
#include <vector>

int  reasixty_stickyList(std::vector<std::string>& guids, std::vector<std::string>& trackNames,
                         std::vector<std::string>& fxNames, std::vector<std::string>& paramNames,
                         std::vector<std::string>& values, std::vector<std::string>& macroNames,
                         std::vector<double>& ratios);
bool reasixty_stickyActive();
void reasixty_setStickyActive(bool on);
void reasixty_stickyClearByGuid(const char* guid);
void reasixty_stickyClearMacroByGuid(const char* guid);
void reasixty_stickySetRatioByGuid(const char* guid, double ratio);
void reasixty_stickyArmSecond(const char* guid);   // "" or nullptr disarms
bool reasixty_stickyArmedSecond(std::string& guidOut);
bool reasixty_stickyArmedPairAny();                // armed from a surface key

namespace uf8::webui {

namespace {

void describe(Form& f)
{
    f.section("", nullptr, /*wide*/ true);
    f.text("One plug-in parameter pinned to a track's V-Pot. The pin travels with "
           "the track across banks.");
    f.text("Pins are made on the hardware: bind \"Sticky Pot: Get next touched "
           "Parameter\", fire it, touch the parameter.");
    f.toggle("active", "Sticky Pot active", reasixty_stickyActive(), [](bool v) { reasixty_setStickyActive(v); });

    std::vector<std::string> guids, trks, fxs, prms, vals, macros;
    std::vector<double>      ratios;
    const int rows = reasixty_stickyList(guids, trks, fxs, prms, vals, macros, ratios);

    std::string armedGuid;
    const bool  arming = reasixty_stickyArmedSecond(armedGuid);

    // The same pairing can be armed from a surface key, where no line was named.
    if (reasixty_stickyArmedPairAny())
        f.text("Pairing armed from the surface: touch the second parameter on a "
               "pinned track.");

    if (rows == 0) {
        f.text("No pins in this project.");
        return;
    }

    f.section("", nullptr, /*wide*/ true);
    f.tableBegin();
    for (int i = 0; i < rows; ++i) {
        const std::string guid    = guids[static_cast<size_t>(i)];
        const std::string macro   = macros[static_cast<size_t>(i)];
        const bool        hasMac  = !macro.empty();
        const bool        armedMe = arming && armedGuid == guid;
        f.row();
        f.cell();
        f.text(trks[static_cast<size_t>(i)]);
        f.cell();
        f.text(fxs[static_cast<size_t>(i)]);
        f.cell();
        f.text(prms[static_cast<size_t>(i)]);
        f.cell();
        f.text(vals[static_cast<size_t>(i)]);

        // The second parameter: the pairing button while there is none, its
        // name once there is. Arming shows on its own line only.
        f.cell();
        if (hasMac) {
            f.text(macro);
        } else if (armedMe) {
            f.button(("cancel:" + guid).c_str(), "Cancel", [] { reasixty_stickyArmSecond(nullptr); });
            f.text("touch it now", 0, /*same*/ true);
        } else {
            f.button(("pair:" + guid).c_str(), "Pair", [guid] { reasixty_stickyArmSecond(guid.c_str()); });
        }

        // How far the follower travels per unit of the pin, and which way.
        f.cell();
        if (hasMac)
            f.stepper(("ratio:" + guid).c_str(), "", ratios[static_cast<size_t>(i)], 0.05, 2, /*sign*/ false,
                      [guid](double v) { reasixty_stickySetRatioByGuid(guid.c_str(), v); });
        f.cell();
        if (hasMac) f.button(("unlink:" + guid).c_str(), "Unlink", [guid] { reasixty_stickyClearMacroByGuid(guid.c_str()); });
        f.cell();
        f.button(("clear:" + guid).c_str(), "Clear", [guid] { reasixty_stickyClearByGuid(guid.c_str()); });
    }
    f.tableEnd();

    f.text("Pair adds a second parameter on the same track to the same pot. Press "
           "it, then touch that parameter.");
    f.text("Both values are anchored at that moment, so pairing itself moves "
           "nothing \xe2\x80\x94 only the next turn does.");
    f.text("Ratio -1.00 is counter-running one to one, as an 1176 wants it. A "
           "positive ratio runs both the same way.");
    f.text("The follower stops at its end of travel; the pot itself never blocks. "
           "The surface keeps showing the first parameter.");
    f.text("Move either parameter by hand and the pot picks it up from there: the "
           "ratio stays, the zero point moves with you.");
    f.text("Pinning a new parameter to a track drops that track's pairing.");
}

} // namespace

UF8_WEBUI_FORM_MODEL(kStickyPotModel, "stickypot", describe)

} // namespace uf8::webui
