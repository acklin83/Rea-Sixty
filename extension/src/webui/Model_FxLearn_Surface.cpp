// The FX Learn pane's surface views: the UC1, UF8 or UF1 of the map the editor
// is on, with its controls to click, to drop a parameter on and to right-click.
//
// ⇨ EMPTY SO FAR (BAUPLAN stage 4, a later step, after the device drawings of
// the Bindings pane have settled). What belongs here, from the ImGui pane
// (drawFxLearnEditor_, drawFxLearnSchematic_ and what they call):
//   - UC1: the "Layer:" row with "Copy from Normal" and "Unbind all", the
//     drawing, the off-face list, EXT FUNCS.
//   - UF8: "Fader Bank 1" / "Fader Bank 2", "Unbind all", the eight strips.
//   - UF1: the pages, the two rows of cells, the fills, "Unbind all", the EQ
//     graph's two settings.
//   - the menus on their controls (feel presets, knob travel, the curve
//     editor, step lists) and the three "Unbind all?" dialogs.
//   - a parameter dragged from the list onto a control: the list's rows carry
//     what a drag shows (FxLearnBackend.h, ParamRow::dragText), and
//     webui/fxlearn.js marks its rows as the place a drag starts.
#include "Model_FxLearn.h"

#include "FxLearnBackend.h"

namespace uf8::webui {

void fxLearnSurface(Form&, const fxlweb::Shown&) {}

} // namespace uf8::webui
