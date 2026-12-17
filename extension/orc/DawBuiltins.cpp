// ⇨ THE DAW SLOTS ON A KEY (daw_slot_1..3, daw_slot_cycle): out of DawBridge.cpp
// on 17.12.2026 (plan 19, F6), so the bridge itself needs no bindings and a tool
// can link it alone (tools/ext_sim).

#include "DawBridge.h"

#include "Bindings.h"

namespace orc::daw {

namespace {
thread_local bool t_inputOnUf1 = false;
} // namespace

void setInputOnUf1(bool on) { t_inputOnUf1 = on; }

void registerBuiltins()
{
    namespace bnd = uf8::bindings;
    // Literal names, one call each: check_builtin_docs.py reads registerBuiltin("…").
    auto slotDesc = [](int slot) {
        return bnd::BuiltinDescriptor{
            [slot](bool firing, bool, int) {
                if (!firing) return;
                if (bridge().select(slot)) {
                    bridge().requestShow();
                    if (t_inputOnUf1) bridge().requestShowUf1();
                }
            },
            [slot](int) { return bridge().anyConnected() && bridge().active() == slot; },
            "", false };
    };
    { auto d = slotDesc(0); d.displayName = "DAW slot 1"; bnd::registerBuiltin("daw_slot_1", d); }
    { auto d = slotDesc(1); d.displayName = "DAW slot 2"; bnd::registerBuiltin("daw_slot_2", d); }
    { auto d = slotDesc(2); d.displayName = "DAW slot 3"; bnd::registerBuiltin("daw_slot_3", d); }
    bnd::registerBuiltin("daw_slot_cycle", bnd::BuiltinDescriptor{
        [](bool firing, bool, int) {
            if (!firing || !bridge().anyConnected()) return;
            bridge().cycle();
            bridge().requestShow();
            if (t_inputOnUf1) bridge().requestShowUf1();
        },
        nullptr, "DAW slot: next", false });
}

} // namespace orc::daw
