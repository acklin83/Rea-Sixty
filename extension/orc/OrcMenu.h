#pragma once
//
// What ORC's menu says, for the menu bar and the taskbar alike. ⛔ The texts live
// here once: tools/orc_manual.py reads them from this file, and two menus with two
// copies would drift (Learning #51).

#include <string>
#include <vector>

namespace orc {

class Surface;

struct MenuLines {
    std::string uf1, uf8, uc1, mixer, moreme;
    bool        deskShown = false;   // Studio Control: only while the page is served
    std::string address;             // the page, empty while it is not served
    std::string addressLine;         // the address and the PIN, for the musicians
    // ⇨ M9 (plan section 16): "2 extension updates…", "" when there are none or no
    // extensions. Opens Extensions › Installed.
    std::string extUpdates;
};

// `surface` may be null: the first lines then stay as bare names.
MenuLines menuLines(const Surface* surface);

// ⇨ WHAT A SURFACE SHOWS, FROM THE MENU (Frank 12.12.2026: one submenu per
// surface). For each surface that is open and has more than TotalMix to show (an
// extension's face; on the UF1 and the UC1 always the DAW, greyed while none is
// connected): TotalMix first, the DAW, then the extensions, the one showing ticked.
struct ShowChoice {
    std::string id;      // the extension, "" = TotalMix
    std::string title;
    bool        on = false;
    bool        enabled = true;   // false: shown greyed, "DAW" with none connected
};
struct ShowMenu {
    std::string             title;   // "Show on UF8"
    int                     surface = 0;   // ext::kSurface* bit
    std::vector<ShowChoice> choices;
};
std::vector<ShowMenu> showMenus(const Surface* surface);
// The user picked one: the surface switches on its next pass.
void pickShow(int surface, const std::string& id);

} // namespace orc
