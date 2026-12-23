#pragma once
//
// The Bindings pane's parts that live in files of their own. Model_Bindings.cpp
// holds the device, the rows under it and the row at the bottom, and calls these.
//
#include "WebUiForm.h"

namespace uf8::webui {

// The editor for the picked key (Model_Bindings_Editor.cpp). Nothing for a
// control that has another editor or none.
void bindingsEditor(Form& f);

} // namespace uf8::webui
