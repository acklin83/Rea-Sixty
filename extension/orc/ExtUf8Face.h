#pragma once
//
// ⇨ AN EXTENSION'S UF8 FACE (plan .local-docs/orc-extensions-plan.md, block F).
// A Uf8Face (Uf8Faces.h) that paints what the extension's script last showed and
// hands the controls back to it. One per extension with a face, made by
// Uf8Surface when it starts. Strips without a description stay dark; the keys the
// face has no use for (BANK, PAGE, the nav cross) do nothing.

#include "ExtFace.h"
#include "Uf8Faces.h"

#include <memory>

namespace orc {

std::unique_ptr<Uf8Face> makeExtensionFace(std::shared_ptr<ext::Uf8Link> link);

} // namespace orc
