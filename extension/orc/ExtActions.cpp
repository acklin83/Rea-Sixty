#include "ExtActions.h"

#include "Bindings.h"
#include "ExtHost.h"

namespace orc::ext {

void registerBuiltins(Host& host)
{
    namespace bnd = uf8::bindings;
    for (Extension* x : host.extensions()) {
        if (!x->waitLoaded(0)) continue;
        const Manifest& m = x->manifest();

        for (const auto& a : x->actions()) {
            const std::string name = a->builtinName();
            std::shared_ptr<ActionLink> link = a;
            bnd::BuiltinDescriptor d;
            d.run = [link](bool firing, bool, int) {
                if (firing) fireAction(link);
            };
            if (a->toggle) d.stateOf = [link](int) { return link->on.load(); };
            d.displayName = m.name + ": " + a->name;
            d.deviceMask  = 0b111;
            bnd::registerBuiltin(name.c_str(), std::move(d));
            bnd::setBuiltinKind(name, a->toggle ? bnd::BuiltinKind::Switch : bnd::BuiltinKind::Once);
            // What a soft key shows when the user gave it no label (12 characters).
            bnd::setBuiltinShortLabel(name, a->label.empty() ? a->name : a->label);
        }

        // The face, called up from a key. Pressed again, the surface goes back to
        // what LAYER 1 shows, as a LAYER key does.
        const int faces = x->faceSurfaces();
        if (!faces) continue;
        const std::string id = m.id;
        auto showDesc = [id, faces](bool all) {
            bnd::BuiltinDescriptor d;
            d.run = [id, faces, all](bool firing, bool, int) {
                if (!firing) return;
                const int here = inputSurface();
                requestShow(id, all || !(here & faces) ? faces : here);
            };
            d.stateOf    = [id](int) { return isShowing(id); };
            d.deviceMask = 0b111;
            return d;
        };
        {
            auto d = showDesc(false);
            d.displayName = "Show " + m.name;
            bnd::registerBuiltin(showBuiltin(id).c_str(), std::move(d));
            bnd::setBuiltinShortLabel(showBuiltin(id), m.name);
        }
        // Only where "all" can mean more than "this one".
        if ((faces & (faces - 1)) != 0) {
            auto d = showDesc(true);
            d.displayName = "Show " + m.name + " on all surfaces";
            bnd::registerBuiltin(showAllBuiltin(id).c_str(), std::move(d));
            bnd::setBuiltinShortLabel(showAllBuiltin(id), m.name);
        }
    }
}

} // namespace orc::ext
