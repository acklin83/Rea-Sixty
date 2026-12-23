#pragma once
//
// The Modes pane's tabs that live in files of their own. Model_Modes.cpp holds
// the tab bar and calls these.
//
#include "WebUiForm.h"

namespace uf8::webui {

// "Import from ORC": shown only where ORC keeps mode settings of its own. Takes
// Hue, OBS and DynaMount over at once. `id` tells the tabs' buttons apart.
void modesImportFromOrc(Form& f, const char* id);

void modesTabDyna(Form& f);
void modesTabHue(Form& f);
void modesTabObs(Form& f);

} // namespace uf8::webui
