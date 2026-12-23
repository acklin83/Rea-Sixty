#pragma once
//
// The FX Learn pane's parts that live in files of their own. Model_FxLearn.cpp
// holds the rows above the surface, the GR calibration and the parameter list,
// and calls these.
//
#include "WebUiForm.h"

#include <functional>
#include <string>

namespace uf8::fxlweb {
struct Shown;
}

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

// ⇨ HOOK FOR THE SURFACE VIEWS (Model_FxLearn_Surface.cpp, empty so far): the
// UC1 / UF8 / UF1 drawing of the map the editor is on with what stands around
// it in the ImGui pane ("Layer:", "Fader Bank 1", the UF1's pages and fills,
// the off-face list, EXT FUNCS, the EQ graph), its controls' menus and the
// "Unbind all?" dialogs. Called inside the left card, above the GR
// calibration, with `v` as the pane stands (v.mockup says which surface).
void fxLearnSurface(Form& f, const fxlweb::Shown& v);

// ── Controls the Form has no kind for, drawn by webui/fxlearn.js ──

// A button that can be off (shown, not to press), lit (it waits for
// something) and that says more while the pointer rests on it.
void fxlButton(Form& f, const std::string& id, const std::string& label, const std::function<void()>& press, bool same = false,
               const std::string& hover = {}, bool enabled = true, bool lit = false);

} // namespace uf8::webui
