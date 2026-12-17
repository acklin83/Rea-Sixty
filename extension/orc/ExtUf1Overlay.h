#pragma once
//
// ⇨ OVERLAYS ON THE UF1 (plan .local-docs/orc-extensions-plan.md, section 19, F1).
//
// What is under an overlay on the UF1 is painted by two painters ORC does not
// want to cut open: TotalMix by RmeFace::paint, which Rea-Sixty's side-car runs
// too, and the DAW or a face by ExtUf1Face. So an overlay's cells are taken at
// the two places every frame of a pass goes through anyway:
//
//   · the GATE on the painter's sink drops the frames of the cells the overlay
//     owns: the small display's addresses, the motor, the lamps by key, the time
//     field; and it rewrites the four colour bars over the pots (one frame for
//     four cells), keeping what the painter under it wanted;
//   · the HOOKS ORC answers anyway (the V-Pot row, the soft-key row, the header
//     and the meters of the paced cycle) take the overlay's cells in before they
//     are emitted.
//
// Then Uf1OverPainter sends the overlay's own cells, with its own cache.
//
// ⛔ ONE OWNER PER CELL: Uf1OverMap is built once per pass (Surface::loop_) and
// every one of these reads it, the input too (Surface::onEvent_). A cell the
// overlay lets go is the painter's again only after it paints it again: the
// surface repaints everything once whenever the cells owned change (claims()).

#include "ExtFace.h"
#include "RmeFace.h"
#include "Uf1Spread.h"

#include <array>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace orc {

struct Uf1OverMap {
    std::vector<std::shared_ptr<ext::Uf1Overlay>>        ovs;
    std::vector<std::shared_ptr<const ext::Uf1OverShow>> shows;
    std::array<int, ext::kUf1Cells>       cell;
    std::array<int, 4>                    pot, soft;
    std::array<int, 64>                   key;
    std::array<int, ext::kUf1HeaderCells> header;
    int time = -1, jog = -1, channel = -1;
    Uf1OverMap()
    {
        cell.fill(-1); pot.fill(-1); soft.fill(-1); key.fill(-1); header.fill(-1);
    }
    bool empty() const { return ovs.empty(); }
    ext::Uf1Link* owner(int i) const { return i >= 0 ? &ovs[static_cast<size_t>(i)]->input() : nullptr; }
    const ext::Uf1Show* showOf(int i) const { return i >= 0 ? &shows[static_cast<size_t>(i)]->s : nullptr; }
    ext::Uf1Link* cellOwner(ext::Uf1Cell c) const { return owner(cell[static_cast<size_t>(c)]); }
    // Which cells are owned, by whom: a change means a full repaint of what is under.
    std::string claims() const;
};

// The overlays on what the UF1 shows now (ext::kUnderTotalMix, kUnderDaw,
// kUnderFaces), in the user's order, first come first served.
Uf1OverMap buildUf1OverMap(const std::vector<std::shared_ptr<ext::Uf1Overlay>>& all, int underBit);

// The gate on the painter's sink. Keeps the colour bars the painter wanted, so the
// overlay can put its own in without losing the others.
class Uf1Gate {
  public:
    // The frame as it may go out: unchanged, rewritten (the colour bars), or
    // empty = dropped.
    std::vector<std::uint8_t> filter(const Uf1OverMap& m, std::vector<std::uint8_t> f);
    const std::array<std::uint8_t, 4>& baseBars() const { return bars_; }

  private:
    std::array<std::uint8_t, 4> bars_{};
};

// The hooks: the overlay's cells into what ORC emits anyway.
void patchVpotRow(const Uf1OverMap& m, uf1spread::VpotRow& row);
void patchSoftKeys(const Uf1OverMap& m, std::array<uf1spread::SkCell, 4>& cells);
void patchCycle(const Uf1OverMap& m, std::vector<std::vector<std::uint8_t>>& meters,
                std::vector<std::vector<std::uint8_t>>& tail);

// The overlay's own cells. Loop thread, after the painter under it.
class Uf1OverPainter {
  public:
    // `force`: what is under was painted from scratch; send every owned cell again.
    void paint(const Uf1OverMap& m, const Uf1Gate& gate, const reasixty::rme::face::Out& o,
               const std::function<bool()>& faderTouched, bool force);

  private:
    std::string   name_ = "\x01", number_ = "\x01", info_ = "\x01", readout_ = "\x01", line_ = "\x01", chSoft_ = "\x01";
    int           palette_ = -1, bar_ = -1;
    int           motor_ = -1;
    int           solo_ = -1, cut_ = -1, sel_ = -1;
    std::array<std::uint8_t, 11> time_{};
    bool          timeSent_ = false;
    std::array<std::uint8_t, 4>  bars_{ 0xFF, 0xFF, 0xFF, 0xFF };
    std::array<int, 64>          lamp_{};
    std::chrono::steady_clock::time_point navSent_{};
};

} // namespace orc
