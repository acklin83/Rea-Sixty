#pragma once
//
// ⇨ AN EXTENSION'S UF8 FACE (plan .local-docs/orc-extensions-plan.md, block F).
// A Uf8Face (Uf8Faces.h) that paints what the extension's script last showed and
// hands the controls back to it. One per extension with a face, made by
// Uf8Surface when it starts. Strips without a description stay dark; the keys the
// face has no use for (BANK, PAGE, the nav cross) do nothing.

#include "ExtFace.h"
#include "Uf8Faces.h"

#include <array>
#include <memory>
#include <vector>

namespace orc {

std::unique_ptr<Uf8Face> makeExtensionFace(std::shared_ptr<ext::Uf8Link> link);

// ⇨ WHO OWNS WHICH CELL THIS PASS (plan 19, F1): the overlays that sit on the
// surface's current face, in the host's order, first come first served. Built once
// per pass on the loop thread (Uf8Surface::paint_), read by the paint and, as one
// snapshot, by the input on the device thread. -1 = the face's.
struct Uf8OverMap {
    std::vector<std::shared_ptr<ext::Uf8Overlay>>      ovs;     // the active ones
    std::vector<std::shared_ptr<const ext::Uf8OverShow>> shows; // their pictures, this pass
    std::array<std::array<int, ext::kStripCells>, ext::kUf8Strips> strip;
    std::array<int, ext::kUf8Strips> soft;
    std::array<int, 128>             key;
    int                              channel = -1;
    Uf8OverMap()
    {
        for (auto& s : strip) s.fill(-1);
        soft.fill(-1);
        key.fill(-1);
    }
    // The overlay a cell's input goes to, nullptr = the face's.
    ext::Uf8Link* owner(int i) const { return i >= 0 ? &ovs[static_cast<size_t>(i)]->input() : nullptr; }
    ext::Uf8Link* stripOwner(int s, ext::StripCell c) const
    {
        return s >= 0 && s < ext::kUf8Strips ? owner(strip[static_cast<size_t>(s)][static_cast<size_t>(c)]) : nullptr;
    }
};
// `underBit`: what the surface shows now (ext::kUnderTotalMix, kUnderDaw, kUnderFaces).
Uf8OverMap buildOverMap(const std::vector<std::shared_ptr<ext::Uf8Overlay>>& all, int underBit);
// The overlays' cells over the face's frame.
void applyOverMap(const Uf8OverMap& m, Uf8FaceFrame& out);
// A key's lamp, if an overlay owns the key.
bool overLamp(const Uf8OverMap& m, std::uint8_t id, Uf8Lamp& out);

} // namespace orc
