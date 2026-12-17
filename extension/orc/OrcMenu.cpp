#include "OrcMenu.h"

#include "DawBridge.h"
#include "DawUf1.h"
#include "ExtHost.h"
#include "ExtMarket.h"
#include "OrcConfig.h"
#include "PhonesServer.h"
#include "Surface.h"

#if defined(_WIN32)
#include "WinUsbDriver.h"
#endif

namespace orc {

MenuLines menuLines(const Surface* surface)
{
    MenuLines m;
    m.uf1 = "UF1";
    m.uf8 = "UF8";
    m.uc1 = "UC1";
    if (surface) {
        const Status st = surface->status();
        // ⛔ The reason is repeated verbatim. libusb cannot tell an absent UF1
        // from one another program is holding, so ORC does not name a culprit
        // it cannot prove.
        m.uf1 = st.off ? std::string("UF1   off")
              : st.open ? "UF1   held by ORC, " + st.serial
                        : "UF1   not open: " + st.error;
        // The UF8, the same way. ⇨ A REAPER extension too old for the receipt
        // (a marker without "v2", OrcHandover.h) may never pick the UF8 up: it
        // tried once at its start, while ORC still held it. Say so rather than
        // leave the unit dark without a word (docs/orc-uf8-plan.md, section 5).
        const Uf8Status u8 = surface->uf8Status();
        if (u8.off)
            m.uf8 = "UF8   off";
        else if (u8.open)
            m.uf8 = "UF8   held by ORC, " + u8.serial;
        else if (reaperWantsUf1() && reaperMarkerVersion() == 1)
            m.uf8 = "UF8   REAPER cannot take it yet: update the REAPER extension";
        else
            m.uf8 = "UF8   not open: " + u8.error;
        // The UC1 (ORC DAW Bridge plan, block U, 04.12.2026), the same way.
        const Uc1Status c1 = surface->uc1Status();
        if (c1.off)
            m.uc1 = "UC1   off";
        else if (c1.open)
            m.uc1 = "UC1   held by ORC, " + c1.serial;
        else
            m.uc1 = "UC1   not open: " + c1.error;
    }
#if defined(_WIN32)
    // ⇨ PLUGGED IN, BUT SSL'S DRIVER HAS IT: libusb cannot open it, and "not open"
    // would leave the user without a clue. The menu is the place that asks; ⛔ never
    // the USB thread (WinUsbDriver.h).
    if (surface) {
        const Status st = surface->status();
        const Uf8Status u8 = surface->uf8Status();
        const Uc1Status c1 = surface->uc1Status();
        if ((!st.off && !st.open) || (!u8.off && !u8.open) || (!c1.off && !c1.open)) {
            const auto now = winusb::status({ { "VID_31E9&PID_0025", "UF1" }, { "VID_31E9&PID_0021", "UF8" },
                                              { "VID_31E9&PID_0023", "UC1" } });
            if (!st.off && !st.open && now[0].connected && !now[0].ready) m.uf1 = "UF1   needs the USB driver";
            if (!u8.off && !u8.open && now[1].connected && !now[1].ready) m.uf8 = "UF8   needs the USB driver";
            if (!c1.off && !c1.open && now[2].connected && !now[2].ready) m.uc1 = "UC1   needs the USB driver";
        }
    }
#endif
    m.mixer = "TotalMix   " + linkSummary();

    // ⇨ M9 (plan section 16): updates the sources offer, from their last answer.
    if (ext::kShipped) {
        if (ext::Market* mk = ext::Market::current()) {
            int n = 0;
            for (const auto& o : ext::offers(mk->sources(), orc::version(), ext::installedNow(orc::supportDir() + "/extensions")))
                if (o.update && o.removed.empty()) ++n;
            if (n) m.extUpdates = std::to_string(n) + (n == 1 ? " extension update…" : " extension updates…");
        }
    }

    namespace ph = phones;
    const ph::Status mm = ph::server().status();
    m.moreme    = "MoreMe   " + ph::summary(mm);
    m.deskShown = mm.enabled && mm.listening;
    if (m.deskShown) {
        m.address = ph::pageAddress(mm.port);
        if (!m.address.empty()) m.addressLine = m.address + "   PIN " + ph::server().pin();
    }
    return m;
}

std::vector<ShowMenu> showMenus(const Surface* surface)
{
    std::vector<ShowMenu> out;
    ext::Host* host = ext::Host::current();
    if (!surface) return out;
    struct Each { int bit; const char* title; bool open; };
    const Each each[] = {
        { ext::kSurfaceUf8, "Show on UF8", surface->uf8Status().open },
        { ext::kSurfaceUf1, "Show on UF1", surface->status().open },
        { ext::kSurfaceUc1, "Show on UC1", surface->uc1Status().open },
    };
    for (const auto& e : each) {
        if (!e.open) continue;
        ShowMenu menu;
        menu.title   = e.title;
        menu.surface = e.bit;
        const std::string now = ext::showingOn(e.bit);
        menu.choices.push_back({ std::string(), "TotalMix", now.empty() });
        // ⇨ THE DAW ON THE UF1 (DawUf1.h, Frank 15.12.2026) AND THE UC1 (DawUc1.h,
        // plan 20). Always listed, greyed while none is connected (Frank 17.12.2026:
        // "ja, immer zeigen"), so the way is there to see. The UF8 shows it anyway,
        // as its ground state.
        if ((e.bit == ext::kSurfaceUf1 || e.bit == ext::kSurfaceUc1) && daw::kShipped) {
            const bool on = daw::bridge().anyConnected();
            menu.choices.push_back({ daw::DawUf1::kId(), on ? "DAW" : "DAW (none connected)",
                                     on && now == daw::DawUf1::kId(), on });
        }
        if (host)
            for (ext::Extension* x : host->extensions()) {
                if (!x->waitLoaded(0) || x->state() != ext::RunState::Running) continue;
                if (!(x->faceSurfaces() & e.bit)) continue;
                menu.choices.push_back({ x->manifest().id, x->manifest().name, now == x->manifest().id });
            }
        if (menu.choices.size() > 1) out.push_back(std::move(menu));
    }
    return out;
}

void pickShow(int surface, const std::string& id)
{
    // Picking what already shows changes nothing: a show request for the face
    // showing would send the surface back (ExtFace.h, the show actions' rule).
    if (ext::showingOn(surface) == id) return;
    ext::requestShow(id, surface);
}

} // namespace orc
