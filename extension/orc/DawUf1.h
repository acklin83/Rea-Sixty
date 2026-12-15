#pragma once
//
// ⇨ THE DAW ON THE UF1 (ORC DAW Bridge plan, block K, stage 5; Frank 15.12.2026).
//
// The active DAW slot as an ext::Uf1Source, so the one UF1 painter (ExtUf1Face.h)
// paints it as it paints an extension. Laid out as Rea-Sixty's UF1 DAW view:
//   - the channel on the left: the track the DAW has selected (strip 1 of the
//     window when none is): name, colour, fader, pan on the pot above the fader,
//     SOLO / CUT / SEL, the meter;
//   - the four pots: the volume of four tracks from the selected one on (5-8 the
//     next four), with SHIFT their pan; a push is the strip's V-Pot push to the
//     DAW (where 0 dB is, only the DAW knows), SHIFT + push centres the pan;
//   - ◄ ► step the profile's soft-key banks, the four display soft keys are keys
//     1-4 of the bank (5-8 with SHIFT);
//   - BANK ◄ ► move the DAW by eight tracks, the channel encoder by one, the jog
//     is the DAW's jog; transport, NAV, FLIP and SCRUB as the profile's dialect
//     names them.
// Who shows it (Frank 15.12.2026, as extensions): without TotalMix the UF1 shows
// the DAW while one is connected; with TotalMix a daw_slot_* key on the UF1 or
// the ORC menu "Show on UF1 ▸ DAW" brings it.

#include "ExtFace.h"

#include <atomic>
#include <memory>
#include <string>

namespace orc::daw {

class DawUf1 : public ext::Uf1Source {
  public:
    static const std::string& kId();   // "daw", never an extension's id (those have dots)

    const std::string& id() const override { return kId(); }
    bool alive() const override;
    std::shared_ptr<const ext::Uf1Show> show() const override;

    void fader(double pos) override;
    void touch(bool down) override;
    void turn(ext::Uf1Turn what, int steps) override;
    void softKey(int key, bool down) override;
    void button(std::uint8_t id, bool down) override;
    void leave() override;

  private:
    int strip_() const;                       // the channel on the left, 0..7
    std::string softAction_(int key) const;   // the profile's action for display soft key `key`

    std::atomic<int>  bank_{1};      // the profile's soft-key bank, 0 V-POT, 1-5 (1: transport)
    std::atomic<int>  offset_{0};    // 0, or 4 with 5-8
    std::atomic<bool> shift_{false};
    std::atomic<bool> touched_{false};
};

} // namespace orc::daw
