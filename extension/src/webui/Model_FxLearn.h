#pragma once
//
// The FX Learn pane's parts that live in files of their own. Model_FxLearn.cpp
// holds the rows above the surface, the GR calibration and the parameter list,
// and calls these.
//
#include "FxLearnBackend_Surface.h"
#include "WebUiForm.h"

#include <functional>
#include <string>
#include <vector>

namespace uf8::webui {

// The pane's dialogs: the six of the ImGui pane and its "GR meter" popup. One
// at a time, and which one is this window's own (as the ImGui window's popup
// stack is its own).
//
// ⇨ Not Form::dialog's openPopup(): a dialog here holds lists that fold out
// (a row's parameter in the AutoLearn preview), and openPopup() is one id for
// both, so the list would close its dialog.
enum class FxlDialog { None, NewMap, Delete, Share, Clash, GrMeter, AutoLearnSetup, AutoLearnPreview };
FxlDialog& fxLearnDialog();

// The dialogs' controls, the open one's only (Model_FxLearn_Dialogs.cpp).
// `match`: the map the editor is on, "" in the welcome view.
void fxLearnDialogs(Form& f, const std::string& match);

// ── The surface views (Model_FxLearn_Surface.cpp) ──
// The UC1 / UF8 / UF1 drawing of the map the editor is on with what stands
// around it in the ImGui pane ("Layer:", "Fader Bank 1", the UF1's pages and
// fills, the off-face list, EXT FUNCS, the EQ graph), the menus on its controls
// and the dialogs they open (the curve editor, "Unbind all?").
//
// ⇨ FOR MORE THAN ONE WINDOW (the settings pane today, the Learn-HUD's page
// next): nothing here knows which pane it stands in. The caller hands in
//   `device`  the surface shown (fxlweb::Shown::mockup: 0 UC1, 1 UF8, 2 UF1),
//   `prefix`  what every id of this part starts with, the caller's own, and
//   `ui`      this window's own state: which menu and which dialog stand open.
// Everything else comes through webui/FxLearnBackend_Surface.h, which acts on
// the map the editor is on.
struct FxlSurfaceUi {
    std::string menuSlot;        // the control the open menu belongs to
    int         menuKind = 0;    // what that menu is (Model_FxLearn_Surface.cpp)
    int         dialog = 0;      // the dialog in front, 0 = none
    std::string dialogSlot;      // the control it was opened for
    std::string feelSlot;        // the knob whose feel waits for a preset's name
};
// The part that takes the pane's whole width, in a card of its own: the UC1's
// "Layer:" row; the UF8's row with the drawing under it.
void fxLearnSurfaceWide(Form& f, int device, const std::string& prefix, FxlSurfaceUi& ui);
// The part that stands in the caller's card, beside the parameter list: the
// UC1's drawing with the off-face list and EXT FUNCS; the UF1's pages, drawing,
// fills and EQ graph settings. Nothing for the UF8.
void fxLearnSurfaceColumn(Form& f, int device, const std::string& prefix, FxlSurfaceUi& ui);
// What floats over the pane: the menus, the dialogs, and the page's keys (ESC
// ends a listen). Named last.
void fxLearnSurfaceFloating(Form& f, int device, const std::string& prefix, FxlSurfaceUi& ui);

// ── What a second window draws too ──
// The kinds of webui/fxlearn.js the surface views are made of, each written to
// the page and read back in ONE place. The surface views above call them with
// the FX Learn backend's verbs; the Learn-HUD's page (Model_Hud*.cpp) calls
// them with a HUD's commands, for the same drawing, the same list and the same
// canvas.

// A device's drawing in learn mode (webui/devices.js). `act` gets what the
// drawing reports: a slot that was clicked, "ctx:<slot>" for a right click,
// "param:<p>:<slot>", "grab:<slot>", "drop:<slot>:<mods>", "dwell:<key>".
// `lcd`: what the UC1's two displays show; none = the Bindings pane's stand-in.
struct FxlSurfaceLcd {
    std::string seg;
    std::string lines[3];
};
void fxlSurfaceDrawing(Form& f, const std::string& id, const uf8::fxlweb::Surface& s, const std::function<void(const std::string&)>& act,
                       const FxlSurfaceLcd* lcd = nullptr);
// One of a few, side by side, each with what it says while the pointer rests
// on it and what a control dragged over it and held opens.
struct FxlSegOption {
    std::string text, tip, dwell;
};
void fxlSeg(Form& f, const std::string& id, int v, const std::vector<FxlSegOption>& options, const std::function<void(int)>& set);
// The ten colours of a key, each a button: one click sets it. `current`: the
// one marked, -1 = none.
void fxlSwatches(Form& f, const std::string& id, int current, const std::function<void(int)>& pick);
// A push / step cycle's lines. `act`: 't' line a is ticked (b != 0) or
// unticked, 'x' line a is removed, 'm' line a is dropped on line b.
void fxlStepRows(Form& f, const std::string& id, const std::vector<uf8::fxlweb::StepRow>& rows,
                 const std::function<void(char what, int a, int b)>& act);
// The curve editor's canvas. `act`: 'a' a point is set at (across, up), 'm'
// `point` is moved there, 'r' `point` is removed.
void fxlCurveCanvas(Form& f, const std::string& id, const uf8::fxlweb::Curve& c,
                    const std::function<void(char what, int point, double across, double up)>& act);
// The page's keys while a part is shown: "esc", "enter" where `enter` asks for
// it, and "busy:1" / "busy:0" as a field takes and gives back the keyboard.
// `listening`: the page holds the keyboard, so the key reaches it.
void fxlKeys(Form& f, const std::string& id, bool listening, bool enter, const std::function<void(const std::string&)>& got);

// ── Controls the Form has no kind for, drawn by webui/fxlearn.js ──

// A button that can be off (shown, not to press), lit (it waits for
// something) and that says more while the pointer rests on it.
// "Use plug-in names and colours": one wording, in FX Learn and the Learn-HUD.
inline constexpr const char* kPluginNamesLabel = "Use plug-in names and colours";
inline constexpr const char* kPluginNamesHelp =
    "In UF8 Plug-in Mode the strips show what the plug-in says about its\n"
    "own channels. TRAPS hands over the name and colour of every channel.\n"
    "Any other plug-in shows its parameter names as they are right now,\n"
    "so a plug-in that renames its parameters is followed.\n"
    "A name or colour you set yourself always wins.";
void fxlButton(Form& f, const std::string& id, const std::string& label, const std::function<void()>& press, bool same = false,
               const std::string& hover = {}, bool enabled = true, bool lit = false);

} // namespace uf8::webui
