// The Exchange pane of the web settings window: the server settings, the index
// of plug-ins, one plug-in's maps, and one map with its controls. What the
// ImGui pane shows (ExchangeView.cpp: drawSettings, drawList, drawPlugin,
// drawUf8Grids, drawMap), from the same state and the same requests
// (ExchangeTypes.h).
//
// ⇨ ONE DIFFERENCE IN ARRANGEMENT: a map's sections (its tables of control and
// parameter) stand as cards side by side instead of one under the other, so a
// map with ten sections fits a screen.
//
// ⛔ The device token is a secret: the page learns that one is set, never the
// token (Form::input's `secret`).
#include "WebUiForm.h"

#include "../ExchangeTypes.h"

#include <cstdio>
#include <string>

namespace uf8::webui {

namespace {

namespace ex = uf8::exchange;

// The ImGui pane's status colours as the page's tones: green good, red bad,
// orange a warning, anything else plain.
int tone(int rgba)
{
    switch (static_cast<unsigned>(rgba)) {
        case 0x44AA44FFu: return 1;
        case 0xCC4444FFu: return 2;
        case 0xCC8844FFu: return 3;
        default:          return 0;
    }
}

void status(Form& f, const std::string& text, int rgba, bool same)
{
    if (text.empty()) return;
    if (same) f.sameLine();
    f.toned(text, tone(rgba));
}

const char* orDash(const std::string& s) { return s.empty() ? "\xE2\x80\x94" : s.c_str(); }
std::string orBound(const std::string& param) { return param.empty() ? std::string("(bound)") : param; }

void settings(Form& f, const ex::Shown& v)
{
    f.text("Server");
    f.input("exch_url", "", v.apiUrl, "", [](const std::string& s) { ex::setApiUrl(s); });
    f.text("Device token (for uploads)");
    f.input("exch_token", "", v.hasToken ? std::string("set") : std::string(), "", [](const std::string& s) { ex::setToken(s); },
            nullptr, 0, false, 0, /*secret*/ true);

    // The extension cannot sign in: it shows a short code and collects the
    // token itself once a human has approved it in a browser.
    if (!v.linking) {
        f.button("exch_link", v.hasToken ? "Link this machine again\xE2\x80\xA6" : "Link this machine\xE2\x80\xA6", [] { ex::linkStart(); });
        f.sameLine();
        f.note("opens your browser \xE2\x80\x94 no copying");
    } else {
        f.text(v.linkUserCode.empty() ? std::string("Starting\xE2\x80\xA6") : "Code:  " + v.linkUserCode);
        if (v.linkCanReopen) f.button("exch_link_open", "Open the page again", [] { ex::linkReopen(); }, /*same*/ true);
        f.button("exch_link_cancel", "Cancel", [] { ex::linkCancel(); }, /*same*/ true);
    }
    status(f, v.linkStatus, v.linkColor, false);

    f.button("exch_test", v.healthBusy ? "Testing\xE2\x80\xA6" : "Test connection", [] { ex::testConnection(); });
    status(f, v.healthResult, v.healthColor, true);
}

void list(Form& f, const ex::Shown& v)
{
    f.input("exch_search", "", v.search, "", [](const std::string& s) { ex::setSearch(s); }, nullptr, 0, false, 260);
    f.button("exch_refresh", v.listBusy ? "Loading\xE2\x80\xA6" : "Refresh", [] { ex::refresh(); }, /*same*/ true);
    if (!v.listError.empty()) {
        f.toned(v.listError, 2);
        return;
    }
    if (v.plugins->empty()) {
        f.text(v.listBusy ? "Loading plug-ins\xE2\x80\xA6" : "No plug-ins found.");
        return;
    }
    // The headers sort: the same again turns the order. "Surfaces" does not.
    struct Hdr {
        const char* label;
        const char* key;
    };
    static const Hdr kHdr[5] = {{"Plug-in", "name"}, {"Vendor", "vendor"}, {"Maps", "maps"}, {"Surfaces", nullptr}, {"Coverage", "coverage"}};
    f.tableBegin();
    f.row(/*head*/ true);
    for (const Hdr& h : kHdr) {
        f.cell();
        if (!h.key) {
            f.text(h.label);
            continue;
        }
        const std::string key = h.key;
        const char* arrow = (v.sort == key) ? (v.sortAsc ? " ^" : " v") : "";
        f.link(("exch_hdr_" + key).c_str(), std::string(h.label) + arrow, [key] { ex::sortBy(key); });
    }
    for (const ex::PluginRow& p : *v.plugins) {
        const std::string slug = p.slug;
        f.row();
        f.cell();
        f.link(("exch_p_" + slug).c_str(), p.name, [slug] { ex::choosePlugin(slug); });
        f.cell();
        f.note(orDash(p.vendor));
        f.cell();
        f.text(std::to_string(p.mapCount));
        f.cell();
        f.text(orDash(p.surfaces));
        f.cell();
        f.text(p.bestParamCoverage < 0 ? std::string("\xE2\x80\x94") : std::to_string(p.bestParamCoverage) + "%");
    }
    f.tableEnd();
}

void backAnd(Form& f, const char* id, const std::string& name, const std::string& vendor)
{
    f.button(id, "< Back", [] { ex::back(); });
    f.text("   " + name + (vendor.empty() ? "" : "  \xE2\x80\x94  ") + vendor, 0, /*same*/ true);
}

void plugin(Form& f, const ex::Shown& v)
{
    backAnd(f, "exch_back", v.pluginName.empty() ? v.pluginSlug : v.pluginName, v.pluginVendor);
    if (!v.pluginError.empty()) {
        f.toned(v.pluginError, 2);
        return;
    }
    if (v.maps->empty()) {
        f.text(v.pluginBusy ? "Loading\xE2\x80\xA6" : "No maps for this plug-in.");
        return;
    }
    f.text("Click a mapping to see its controls and install it.");
    f.tableBegin({"Author", "Surface", "Coverage", "Works"});
    for (const ex::MapRow& m : *v.maps) {
        const int id = m.id;
        f.row();
        f.cell();
        f.link(("exch_m_" + std::to_string(id)).c_str(), orDash(m.author), [id] { ex::chooseMap(id); }, m.description);
        f.cell();
        f.text(m.surfaces);
        f.cell();
        f.text(m.paramD < 0 ? std::string("\xE2\x80\x94") : std::to_string(m.paramN) + "/" + std::to_string(m.paramD));
        f.cell();
        f.text(std::to_string(m.works));
    }
    f.tableEnd();
}

// A table of two columns, control and parameter, as a map's sections are.
void pairsBegin(Form& f) { f.tableBegin(); }
void pair(Form& f, const std::string& a, const std::string& b, bool dim = false)
{
    f.row();
    f.cell();
    if (dim) f.note(a);
    else     f.text(a);
    f.cell();
    if (dim) f.note(b);
    else     f.text(b);
}

void uf8Grids(Form& f, const ex::Shown& v)
{
    const ex::MapDetail& d = *v.map;
    const ex::Uf8Grid grid = ex::uf8Grid(d);
    if (!grid.has[0] && !grid.has[1]) return;
    // The selection stays on a bank that exists.
    const int fb = grid.has[v.uf8FaderSel == 1 ? 1 : 0] ? (v.uf8FaderSel == 1 ? 1 : 0) : (grid.has[0] ? 0 : 1);

    f.section("", nullptr, /*wide*/ true);
    // Only where both fader banks carry bindings.
    if (grid.has[0] && grid.has[1])
        f.radio("uf8fbsel", "", fb, {"Fader bank 1", "Fader bank 2"}, [](int i) { ex::setUf8FaderBank(i); });
    char h[96];
    snprintf(h, sizeof(h), "Fader bank %d   (strips %d\xE2\x80\x93%d)", fb + 1, fb * 8 + 1, fb * 8 + 8);
    f.text(h);

    static const char* const kKindLabel[4] = {"Fader", "Solo", "Mute", "Sel"};
    f.tableBegin();
    f.row(/*head*/ true);
    f.cell();
    for (int s = 0; s < 8; ++s) {
        f.cell();
        f.text("Strip " + std::to_string(fb * 8 + s + 1));
    }
    for (int k = 0; k < 4; ++k) {
        f.row();
        f.cell();
        f.text(kKindLabel[k]);
        for (int s = 0; s < 8; ++s) {
            f.cell();
            if (const ex::Uf8Strip* sb = grid.strip[fb][s][k]) f.text(orBound(sb->param));
        }
    }
    for (int vb = 0; vb < 8; ++vb) {
        bool any = false;
        for (int s = 0; s < 8 && !any; ++s) any = grid.vpot[fb][vb][s] != nullptr;
        if (!any) continue;
        f.row();
        f.cell();
        f.text("V-Pot B" + std::to_string(vb + 1));
        for (int s = 0; s < 8; ++s) {
            f.cell();
            const ex::Uf8Vpot* p = grid.vpot[fb][vb][s];
            if (!p) continue;
            f.text(orBound(p->param));
            f.sameLine();
            f.note(ex::vpotModeTag(p->mode));
        }
    }
    f.tableEnd();
}

void map(Form& f, const ex::Shown& v)
{
    const ex::MapDetail& d = *v.map;
    backAnd(f, "exch_map_back", d.pluginName, d.vendor);
    if (!v.mapError.empty()) {
        f.toned(v.mapError, 2);
        return;
    }
    if (v.mapBusy) {
        f.text("Loading\xE2\x80\xA6");
        return;
    }
    f.text(std::string("by ") + orDash(d.author) + "   \xC2\xB7   " + d.surfaces + "   \xC2\xB7   " + orDash(d.licence));
    if (!d.description.empty()) f.note(d.description);
    if (d.paramD >= 0) f.text("Coverage: " + std::to_string(d.paramN) + " of " + std::to_string(d.paramD) + " plug-in params");

    if (v.pendingClash) {
        status(f, v.installStatus, v.installColor, false);
        f.text("You already have a mapping for this plug-in. "
               "Replacing discards your version \xE2\x80\x94 there is no undo.");
        f.button("exch_replace", "Replace mine", [] { ex::resolveInstallClash(true); });
        f.button("exch_keep", "Keep mine", [] { ex::resolveInstallClash(false); }, /*same*/ true);
    } else {
        f.button("exch_map_inst", v.downloading ? "Installing\xE2\x80\xA6" : "Install this mapping", [] { ex::install(); });
        status(f, v.installStatus, v.installColor, true);
    }

    // "Works for me": the count everyone sees, and this account's own.
    if (d.works > 0) f.text("Works for " + std::to_string(d.works) + " " + (d.works == 1 ? "person" : "people"));
    else             f.text("Nobody has confirmed this yet");
    if (d.worksMine == 1) {
        f.button("exch_works", v.worksBusy ? "\xE2\x80\xA6" : "Withdraw my confirmation", [] { ex::worksToggle(); }, /*same*/ true);
    } else {
        f.button("exch_works", v.worksBusy ? "\xE2\x80\xA6" : "This works for me", [] { ex::worksToggle(); }, /*same*/ true);
        f.sameLine();
        f.input("exch_works_ver", "", v.worksVersion, "plug-in version", [](const std::string& s) { ex::setWorksVersion(s); }, nullptr, 0,
                false, 130);
    }
    status(f, v.worksStatus, v.worksColor, true);

    if (d.isUf8) {
        uf8Grids(f, v);
    } else {
        for (const ex::Section& s : d.sections) {
            f.section(s.name.c_str());
            pairsBegin(f);
            for (const ex::CtrlCell& c : s.cells)
                pair(f, c.control, c.bound ? orBound(c.param) : std::string("\xE2\x80\x94"), !c.bound);
            f.tableEnd();
        }
    }

    // The UF1 layer, page by page. Shown for every kind of map.
    if (!d.uf1Slots.empty()) {
        f.section("UF1 layer");
        int  lastPage = -1;
        bool open = false;
        for (const ex::Uf1Slot& u : d.uf1Slots) {
            if (u.page != lastPage) {
                if (open) f.tableEnd();
                lastPage = u.page;
                f.heading(("Page " + std::to_string(u.page + 1)).c_str());
                pairsBegin(f);
                open = true;
            }
            std::string cell = !u.label.empty() ? u.label : orBound(u.param);
            if (u.inverted) cell += "  (inverted)";
            pair(f, std::string(u.kind == "softkey" ? "Soft-key" : "V-Pot") + " " + std::to_string(u.idx + 1), cell);
        }
        if (open) f.tableEnd();
    }
    if (!d.alsoMapped.empty()) {
        f.section("Also mapped (no fixed control):");
        for (const auto& a : d.alsoMapped) f.text("    linkIdx " + std::to_string(a.first) + "  ->  " + orBound(a.second));
    }
    if (!d.modLayers.empty()) {
        struct Layer {
            const char* key;
            const char* title;
        };
        static const Layer kLayers[] = {{"option", "Option"}, {"control", "Control"}, {"ctrlOption", "Control + Option"}};
        f.section("Modifier layers");
        for (const Layer& L : kLayers) {
            int count = 0;
            for (const ex::ModBind& m : d.modLayers)
                if (m.layer == L.key) ++count;
            if (!count) continue;
            f.heading(L.title);
            pairsBegin(f);
            for (const ex::ModBind& m : d.modLayers)
                if (m.layer == L.key) pair(f, m.control, orBound(m.param));
            f.tableEnd();
        }
    }
    if (!d.extFuncs.empty()) {
        f.section("EXT FUNCS (UC1 hidden menu)");
        pairsBegin(f);
        for (const ex::ExtFunc& e : d.extFuncs) pair(f, e.name.empty() ? std::string("(unnamed)") : e.name, orBound(e.param));
        f.tableEnd();
    }
}

void describe(Form& f)
{
    // What the requests brought since the last state, once: not again for a message.
    if (!f.acting()) ex::pump();
    const ex::Shown v = ex::shown();

    f.section("Mapping Exchange", nullptr, /*wide*/ true);
    f.button("exch_cfg", v.showSettings ? "Hide server settings" : "Server settings", [] { ex::toggleSettings(); });
    if (v.showSettings) settings(f, v);
    if (f.done()) return;

    f.section("", nullptr, /*wide*/ true);
    if (v.view == 0)      list(f, v);
    else if (v.view == 1) plugin(f, v);
    else                  map(f, v);
}

} // namespace

UF8_WEBUI_FORM_MODEL(kExchangeModel, "exchange", describe)

} // namespace uf8::webui
