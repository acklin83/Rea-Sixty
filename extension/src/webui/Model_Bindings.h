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

// ---- Model_Bindings_Layers.cpp ----
// The UF8's layer row ("Editing: Layer N", "Layer type"). Says whether the
// layer is a MIDI CC layer: then bindingsCcLayer stands in place of the drawing.
bool bindingsLayerRow(Form& f);
void bindingsCcLayer(Form& f);
// What the drawing reports besides a pick: a right click ("ctx:<slot>"), a drop
// ("drop:<from>:<to>:<modifiers>"). False: it is a pick.
bool bindingsSurfaceAct(const std::string& what);
// Into the drawing's state: which controls drag onto which.
void bindingsSurfaceDrag(Json& o);
// The menu a right click on a control opens.
void bindingsTileMenu(Form& f);
// "View:", "Encoder mode:", "Jog Mode:" above the editor, for the controls they govern.
void bindingsModeRows(Form& f);
// The jog wheel's page, where bindingsEditor has a key's editor.
void bindingsJogEditor(Form& f);

} // namespace uf8::webui
