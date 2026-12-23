#pragma once
//
// The Bindings pane's parts that live in files of their own. Model_Bindings.cpp
// holds the device, the rows under it and the row at the bottom, and calls these.
//
#include "BindingsBackend.h"
#include "WebUiForm.h"

#include <functional>
#include <string>
#include <vector>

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
// What that editor is built from, for the soft-keys' editors:
// one slot (its chain of steps with every field of a step, "+ Add step", and
// where the slot has them the LED override and the repeat); `prefix` starts
// every id of it.
void bindingsSlot(Form& f, const uf8::bindweb::Slot& s, const std::string& prefix, const std::vector<int>& palette);
// A colour of the ten and how bright, on the line of what stands before it: the
// swatch, then Off / Dim / Bright.
void bindingsLedLook(Form& f, const std::string& id, const uf8::bindweb::LedLook& look, const std::vector<int>& palette,
                     const std::function<void(int)>& setColor, const std::function<void(int)>& setBrightness);
// A list of choices that carry a value. What is set may not be among them: then
// `preview` stands in the field, listed and not to pick.
void bindingsChoiceCombo(Form& f, const std::string& id, const char* label, const std::vector<uf8::bindweb::Choice>& choices,
                         int value, const std::string& preview, const std::function<void(int)>& set, bool same = false);

// The soft-keys (Model_Bindings_SoftKeys.cpp): the UF8's "Soft-Key Sets" matrix
// and the UF1's "Soft-Key Banks" matrix with their menus and dialogs, and the
// editor of a UF8 soft-key, of a UF8 bank key and of a UF1 display soft-key.
// Nothing for any other control.
void bindingsSoftKeys(Form& f);

} // namespace uf8::webui
