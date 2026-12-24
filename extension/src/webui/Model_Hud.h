#pragma once
//
// The Learn-HUD's page in two files: Model_Hud.cpp holds the window's bars, its
// four tabs, the parameter drawer and the EXT FUNCS strip; Model_Hud_Menus.cpp
// the menus and the two dialogs. This is what they share.
//
#include "HudBackend.h"
#include "WebUiForm.h"

#include <set>
#include <string>

namespace uf8::webui::hud {

namespace hw = uf8::hudweb;

enum class Tab { Cs, Bc, Uf8, Uf1 };
// "cs", "bc", "uf8", "uf1": the script's own names of the tabs.
const char* tabId(Tab t);

// The menu at the pointer.
enum class Menu { None, Main, Uc1, Uf8Cell, Uf8Bank, BarOne, BarAll, Uf1, Ext };
// The dialog in front.
enum class Dialog { None, Prompt, Curve };
// What the dialog that asks for a text is for.
enum class Ask { Name, Control, Feel, Bank, Ext };

// What the window remembers between two states: the script's own variables.
// It starts anew each time the window opens (hudweb::session).
struct Ui {
    int  session = -1;
    Tab  tab = Tab::Cs;
    char lastFocus = 'n';              // the focus the tab last followed: 'c', 'b', 'u', 'n'
    // The parameter picked in the drawer: the next click on a control binds it.
    int         picked = -1;
    std::string pickedName;
    std::string filter;                // the drawer's "Type to filter…"
    std::set<std::string> alTicks;     // AutoLearn's rows that are ticked, each by what it says
    // The UF1 tab: the page shown, the device's page it last followed, and the
    // spare page while it is the one shown.
    int uf1Page = 0, uf1Hw = -1, uf1Spare = -1;
    // A line shown once, for so many states.
    std::string hint;
    int         hintStates = 0;

    Menu menu = Menu::None;
    int  ctxIdx = -1, ctxLayer = 0;    // a UC1 control, and the layer held when its menu opened
    int  ctxKind = -1, ctxStrip = -1;  // a UF8 cell
    int  ctxBank = -1;                 // a UF8 V-Pot bank
    int  ctxBar = -1;                  // a UF8 colour bar's strip
    bool ctxUf1Sk = false;             // a UF1 cell, and the layer "Send to UC1" lands on
    int  ctxUf1Pos = -1, ctxUf1Layer = 0;
    int  ctxExt = -1;                  // an EXT FUNCS slot

    Dialog dialog = Dialog::None;
    Ask    ask = Ask::Name;
    int    askA = 0, askB = 0, askC = 0, askDevice = 0;   // what the text is for (openPrompt says which is which)
    std::string askText;
    hw::CurveTarget curve;
};
Ui& ui();

// ExtState of section rea_sixty: the HUD's own settings live there, under the
// script's keys, so the window opened as the script was left.
std::string ext(const char* key);
void        setExt(const char* key, const std::string& value, bool persist);
bool        extOn(const char* key);

// printf, into a text.
std::string fmt(const char* format, ...);
// "Text size (list)": 0.75 (XS) to 1.45 (XL), Medium = 1.
double fontScale();
// The view of the Channel Strip, Bus Comp and UF8 tabs: the device's drawing,
// or the list.
bool mockupView();

// The id of the menu at the pointer.
extern const char* const kMenuId;
// Opens `m` at the pointer.
void openMenu(Menu m);
// A line shown once, as the script's hintText / hintFrames.
void showHint(const std::string& text, int states);
// The names of the UF8's five kinds of cell: "V-Pot", "Fader", "Solo", "Cut", "Sel".
const char* uf8KindName(int kind);
// The drawing's name of a UF8 cell ("vpot_3") and of a UF1 cell ("sk_2").
std::string uf8Slot(int kind, int strip);
std::string uf1Slot(bool softKeys, int pos);

// The menus and the dialogs, named last (Model_Hud_Menus.cpp).
void floating(Form& f);

} // namespace uf8::webui::hud
