#pragma once
//
// RmeSoftKeys — the RME side-car's four display soft keys: which bank, which
// half, what each key says and what a press does.
//
// ⇨ ONE ANSWER FOR BOTH PROGRAMS (25.09.2026). Until then the extension built
// these cells in main.cpp and ORC built its own, static only: TotalMix'
// snapshot and layout banks were resolved in main.cpp alone, so in ORC the
// banks were there and the keys were dead. Now both call this.
//
// ⇨ A BANK HAS TWO HALVES (Frank 25.09.: "Bank 1: dim, mono, speaker b,
// talkback und dann über 5-8 ext in, main auf fader, totalmix fenster"), and
// since 27.09. Bank ◄ picks the first and Bank ► the second; 5-8 did it for the
// two days in between. A static bank's second half is its Shift set; SHIFT
// itself does not pick it (Frank 28.09.). A snapshot or layout bank's second
// half is items 5 to 8.
//
// No REAPER here. What the extension adds on top (the MODE menu owning the
// keys, the bank name on the time field) stays with the host.

#include "Bindings.h"
#include "RmeInput.h"
#include "Uf1Spread.h"
#include "Uf8Rme.h"

#include <array>
#include <functional>
#include <string>

namespace reasixty::rme::softkeys {

// The half on the keys: 0 = keys 1-4, 1 = keys 5-8. Picked by Bank ◄ ►
// (State::skHalf) and nothing else.
int half(const input::State& s);

// The bank (absolute) has something on its second half: a TotalMix bank always
// (eight items), a static bank when its Shift set names a key. Without one,
// Bank ► does nothing and its lamp is dark.
bool hasSecondHalf(int bank);

// Put `half` on the keys of `bank`. The second half only where there is one.
void pickHalf(input::State& s, int bank, int half);

// ⇨ THE OVERVIEW'S PAGING KEYS, for both programs (Frank 27.09.): < > step the
// bank within the set (no wrap, the lamps say whether there is more), Bank ◄ ►
// pick the half. 5-8 is the V-Pot bank's (RmeInput::button). In STRIP < > are the page's (RmeInput::stripSoftKey, called
// first) and Bank ◄ ► do nothing. `bankIdx` is the host's bank within the set,
// `base` the set's first absolute bank, `count` the banks in use. True = used.
bool stepKey(input::State& s, std::atomic<int>& bankIdx, int base, int count,
             const ::uf1::InputEvent& ev);

// The bank's kind, when it is one of TotalMix' two; None for a static bank. Any
// other dynamic kind (FX, favourites, ...) has no meaning without REAPER and is
// treated as an empty static bank.
uf8::bindings::DynamicBankKind rmeKind(int bank);

// One TotalMix snapshot or layout slot, 0..7. `led` 0 dark (no link), 1 dim,
// 2 lit (the active snapshot, changed or not, and the last layout loaded).
// Layout slots 6 and 7 are empty: TotalMix has six (kLayoutSlots).
// ⛔ Reads TotalMix' names from disk (RmeNames): one thread per program.
struct DynSlot {
    std::string label;
    int         led = 0;
};
DynSlot dynSlot(uf8::bindings::DynamicBankKind kind, int slot);

// ⇨ WHO FILLS THE "OBS SCENES" KIND: Rea-Sixty and ORC without extensions the
// ObsManager (roomcells::obsScene); ORC with extensions the OBS extension
// (.local-docs/orc-extensions-plan.md section 15), set once in ORC's main before
// the surfaces start. Unset or empty functions: the ObsManager.
struct ObsBank {
    std::function<DynSlot(int slot)> slot;
    std::function<bool(int slot)>    press;
};
void setObsBank(ObsBank b);

// ⇨ A SNAPSHOT OR LAYOUT KEY'S LAMP (Frank 02.10.2026: colours per key, as on
// every other soft key). The colours live where a static key keeps them, on the
// bank slot's set for that half (ActionSlot::led, Active / Inactive), so ORC's
// Soft Keys page sets them the same way. Nothing set = white, lit when active and
// dim otherwise, as before. `led` is DynSlot::led; 0 (no link) is dark whatever
// the colour. Brightness Off is dark too.
struct KeyLamp {
    std::uint32_t rgb    = 0;
    bool          bright = false;
};
KeyLamp dynKeyLamp(const uf8::bindings::Binding& slot, int half, int led);

// Load snapshot / layout `slot` (0..7). False when there is no link or no such
// layout, and then nothing is sent. Thread-safe (the manager has its own lock).
bool loadDyn(uf8::bindings::DynamicBankKind kind, int slot);

// ⇨ A SUBMIX BANK'S KEY (DynamicBankKind::RmeSubmixes): item 0..7, its output a
// target as in rme.json (RmeUf1.h), "" for a dark key. Kept in the slot of that
// half, ActionSlot::textParam, so it goes where the bank goes: orc.json, which
// Rea-Sixty reads. The action only makes the serialiser keep the slot; nothing
// fires it, a dynamic bank's slots do not dispatch.
inline constexpr const char* kSubmixSlotAction = "rme_submix";
std::string submixSpec(int bank, int item);
void setSubmixSpec(int bank, int item, const std::string& spec);

// The four cells of `bank` (absolute) on `half`. `in` says which submix is in
// play on a submix bank; the other kinds do not read it.
std::array<uf1spread::SkCell, 4> row(int bank, int half, const input::State* in = nullptr);

// A press of key `slot` (0..3). A static bank fires its slot on that half
// through the bindings engine, with the engine's long press and behaviour. A
// TotalMix bank loads on the press edge: through `load` when the host has to
// move it to another thread (the extension, which also flashes the name), else
// loadDyn right here (ORC).
using DynLoad = std::function<void(uf8::bindings::DynamicBankKind kind, int slot)>;
// A submix bank acts right here on the press edge, on any thread (the manager
// has its own lock, the selection is atomic): `in` is the selection it moves,
// `shift` makes the press a cue.
void press(int bank, int half, int slot, bool pressed, const DynLoad& load = {},
           input::State* in = nullptr, bool shift = false);

// The UF8's eight soft keys in the TotalMix side-car: bank `bankAbs`, both
// halves at once (keys 1-4 the first, 5-8 the second). ORC and Rea-Sixty.
std::array<uf8side::SoftCell, 8> uf8Row(int bankAbs, const input::State* in = nullptr);

} // namespace reasixty::rme::softkeys
