#pragma once
//
// ⇨ THE DAW ON THE UC1 (plan .local-docs/orc-extensions-plan.md, section 20; Frank
// 17.12.2026: "TOTALMIX IST NUR NOCH EINE EXTENSION - KEIN GERÄT IST NUR FÜR
// TOTALMIX!"). The active DAW slot as an ext::Uc1Source, so the one UC1 painter
// (ExtUc1Face.h) paints it as it paints an extension. Laid out after SSL's own
// UC1 with 360 Link (UC1 User Guide Rev12, pages 14-30):
//   - the selected track: its name, colour and number, the output pot is its
//     fader (FINE: finer), SOLO / CUT its solo and mute, CHANNEL IN its select,
//     SOLO CLEAR clears every solo, the output meter its level, the CHANNEL
//     encoder selects the next or the previous track;
//   - U-D2 (Frank 17.12.2026: "Ja, so"): the eight V-Pots of the DAW's
//     window on the eight EQ pots (HF gain, freq; HMF gain, freq, Q; LMF gain,
//     freq, Q), each with its ring and, while turned, the DAW's own name and
//     value; their assignment (Track, Send, Pan, Plug-in, EQ, Instrument) in the
//     menu behind BACK, as SSL's Extended Functions;
//   - TRANSPORT, as SSL's: a push of the second encoder; it is then the DAW's
//     jog, BACK stop, CONFIRM play;
//   - U-D3: a client inside the DAW that says what plug-in the UC1 works, by
//     name (Bridge's StripPart, ORC Link) comes first: every pot and key by its
//     role, the plug-in's names and values, its bypass on the IN keys, the GR
//     displays, the CHANNEL and the second encoder pick the instance.
// Who shows it (Frank 17.12.2026, as on the UF1): without TotalMix the UC1 shows
// the DAW while one is connected; with TotalMix the ORC menu "Show on UC1 ▸ DAW".

#include "ExtFace.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <string>

namespace orc::daw {

// The eight pots the V-Pots go on, V-Pot 1 first (plan 20, Q20b).
extern const std::uint8_t kUc1VpotKnobs[8];

class DawUc1 : public ext::Uc1Source {
  public:
    static const std::string& kId();   // "daw", as DawUf1's

    const std::string& id() const override { return kId(); }
    bool alive() const override;
    std::shared_ptr<const ext::Uc1Show> show() const override;

    void knob(std::uint8_t id, int steps) override;
    void button(std::uint8_t id, bool down) override;
    void leave() override;

  private:
    int strip_() const;                  // the selected track's strip, 0..7

    std::atomic<bool> fine_{false};
    std::atomic<bool> transport_{false};
    std::atomic<bool> menu_{false};      // the assignment list behind BACK
    std::atomic<int>  menuSel_{4};       // its row, EQ first
    // What the readout shows: the pot last turned and when (device thread
    // writes, loop thread reads).
    mutable std::mutex mx_;
    int                lastPot_ = -1;    // a V-Pot 0..7, 8 the level
    std::string        lastRole_;        // U-D3: the role last turned
    // ⇨ ORC LINK (plan .local-docs/orc-link-plan.md, sections 4 and 18): the menu
    // behind BACK (the plug-in's extra parameters, the output pot's PLUG-IN / DAW),
    // its row and whether the second encoder sets the value; the 0 dB notch's
    // count per role. Device thread writes, loop thread reads.
    std::atomic<bool>  xMenu_{false};
    std::atomic<int>   xSel_{0};
    std::atomic<bool>  xArmed_{false};
    std::map<std::string, int> notchAcc_;   // device thread only
    std::map<std::string, std::chrono::steady_clock::time_point> notchAt_;
    std::chrono::steady_clock::time_point lastAt_{};
};

} // namespace orc::daw
