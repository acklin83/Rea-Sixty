// The Learn-HUD as a web window of its own (.local-docs/gui-facelift/BAUPLAN.md,
// stage 5): it took the place of the companion script
// scripts/rea_sixty_assignment_hud_imgui.lua.
//
// ⇨ THIS IS THE HUD since stage 7 (24.12.2026): the HUD key, Shift+360, the
// action "Rea-Sixty: Toggle Learn-HUD" and the focused panel's button open it
// (main.cpp, reasixty_setAssignmentHud). The script is no longer in the build;
// where these files say "the script draws", "the script sends", read it as what
// the script did, in its last form (commit 47aa82e3).
//
// Text for text, condition for condition what the script draws: its tab row,
// its edit row, the four tabs in both views, the banners, the parameter drawer,
// AutoLearn's proposals in it and the EXT FUNCS strip. Nothing is decided here
// that the extension decides for the script: what is shown is what publishHud_
// publishes (webui/HudBackend.h, HudWire.cpp), and every click is one of the
// script's commands (hudweb::command). What the script works out for itself per
// frame (which tab follows the focus, the UF1 tab following the device's page,
// which banner wins) is worked out here, once per state.
//
// ⇨ ARRANGEMENT, where it is not the script's (the mockup Frank approved,
// 23.12.2026):
//   - The "Mockup" view of a tab is the device's drawing after the hardware
//     photos (webui/devices.js, learn mode), the one FX Learn and Bindings show.
//     So the UF8 and the UF1 are whole devices (the script draws eight strips,
//     and two rows of cells), and what the script writes into its own schematic
//     stands where the drawing has a place for it: a UF8 cell's parameter in
//     its hover text, a UF1 cell's text in the drawing's large display, a V-Pot
//     bank's name in the display over its strip.
//   - A control's state is how it is drawn (bound bright, unbound pale, the one
//     that listens marked and pulsing), never a coloured ring.
//   - The window does not grow. The parameter drawer takes its 240 px from the
//     tab's body and the EXT FUNCS strip its height; the drawing scales to what
//     is left, and a list that is longer than the window scrolls in its place.
//   - The EXT FUNCS strip stands on the Channel Strip tab only. The script
//     keeps its empty band on the other tabs so its window keeps its height.
//   - "Type to filter…" is a field in the drawer (the script takes the keys of
//     the whole window while the drawer is open).
//   - A text the script asks for in a dialog of REAPER's is asked for in a
//     dialog of the page, with the same title and caption.
//   - The UF1 tab's "inverted" is the drawing's letter "i"; a soft-key's LED
//     colour is the colour of its key and of its text.
//
// ⇨ ODDITIES OF THE SCRIPT, KEPT:
//   - The hint line (a red banner) is only shown on the Channel Strip and Bus
//     Comp tabs, and waits while a control listens.
//   - The UF8 tab's Mockup view says "Learning …" twice while a cell listens,
//     over the drawing with the cell's name and under it without.
//   - An EXT FUNCS cell clicked with a parameter picked keeps the parameter
//     picked; a control does not.
//   - ESC does not end a UF1 cell's listening; a click on it or beside it does.
//
// A control's id carries the tab it belongs to and what it stands for, so a
// message for a tab the HUD has left finds nothing.
#include "Model_Hud.h"

#include "Model_FxLearn.h"
#include "WebUiModel.h"

#include "reaper_plugin.h"
#include "reaper_plugin_functions.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <vector>

namespace uf8::webui {

namespace hud {

namespace bw = uf8::fxlweb;

const char* const kMenuId = "hud_menu";

const char* tabId(Tab t)
{
    return t == Tab::Bc ? "bc" : t == Tab::Uf8 ? "uf8" : t == Tab::Uf1 ? "uf1" : "cs";
}

Ui& ui()
{
    static Ui u;
    return u;
}

std::string ext(const char* key)
{
    const char* v = GetExtState ? GetExtState("rea_sixty", key) : nullptr;
    return v ? std::string(v) : std::string();
}
void setExt(const char* key, const std::string& value, bool persist)
{
    if (SetExtState) SetExtState("rea_sixty", key, value.c_str(), persist);
}
bool extOn(const char* key) { return ext(key) == "1"; }

void openMenu(Menu m)
{
    ui().menu = m;
    openPopup() = kMenuId;
}

void showHint(const std::string& text, int states)
{
    ui().hint       = text;
    ui().hintStates = states;
}

const char* uf8KindName(int kind)
{
    static const char* const kNames[5] = {"V-Pot", "Fader", "Solo", "Cut", "Sel"};
    return (kind >= 0 && kind < 5) ? kNames[kind] : "Cell";
}
std::string uf8Slot(int kind, int strip)
{
    static const char* const kSlots[5] = {"vpot_", "fader_", "solo_", "cut_", "sel_"};
    return (kind >= 0 && kind < 5) ? kSlots[kind] + std::to_string(strip + 1) : std::string();
}
std::string uf1Slot(bool softKeys, int pos)
{
    return (softKeys ? "sk_" : "vp_") + std::to_string(pos % 4 + 1);
}

std::string fmt(const char* format, ...)
{
    char buf[512];
    va_list ap;
    va_start(ap, format);
    vsnprintf(buf, sizeof(buf), format, ap);
    va_end(ap);
    return buf;
}

double fontScale()
{
    const std::string v = ext("hud_imgui_font");
    double s = v.empty() ? 1.0 : atof(v.c_str());
    if (s == 0.0) s = 1.0;
    if (s < 0.7) s = 0.7;
    if (s > 1.5) s = 1.5;
    return s;
}
bool mockupView() { return ext("hud_imgui_view") == "mockup"; }

namespace {

// The tabs' colours: the Channel Strip's and the Bus Comp's are the product's
// (the inserts overlay and the focused-track panel use the same two), the two
// devices' are the script's own.
constexpr int kUf8Accent = 0x4A90D8;
constexpr int kUf1Accent = 0x50C8A0;
int colourOf(const char* key, int fallback)
{
    const std::string v = ext(key);
    if (v.empty()) return fallback;
    char* end = nullptr;
    const double n = std::strtod(v.c_str(), &end);
    return (end && end != v.c_str()) ? (static_cast<int>(n) & 0xFFFFFF) : fallback;
}
int csRgb() { return colourOf("overlay_cs_col", 0xFFFF00); }
int bcRgb() { return colourOf("overlay_bc_col", 0xFF0000); }

bool drawerOpen() { return extOn("hud_imgui_params") || extOn("hud_imgui_al"); }

// What every tab's rows read once.
struct Shown {
    hw::State    st;
    hw::Uf8State ust;
    hw::Uf1      u1;
};

// ── Once per state: what the script does once a frame ────────────────────────

void perState(Ui& u, const Shown& v)
{
    // The parameter list shut: nothing stays picked.
    if (!extOn("hud_imgui_params")) u.picked = -1;

    // A line the extension wants shown.
    const std::string hint = hw::takeHint();
    if (!hint.empty()) showHint(hint, 90);

    // The tab follows the surface's focus: the Channel Strip and the Bus Comp
    // first, else a UF8 plug-in under the cursor. A tab picked by hand stays
    // until the focus next CHANGES.
    char focus = v.st.focusDom;
    if (focus != 'c' && focus != 'b' && v.ust.focus) focus = 'u';
    if (focus != u.lastFocus) {
        const bool follows = focus == 'c' || focus == 'b' || focus == 'u';
        const Tab  to = focus == 'c' ? Tab::Cs : focus == 'b' ? Tab::Bc : Tab::Uf8;
        if (follows && to != u.tab) {
            u.picked = -1;   // a parameter's number belongs to one plug-in
            u.tab    = to;
        }
        u.lastFocus = focus;
    }
    // The UF1 shows no plug-in at all: its tab is gone.
    if (u.tab == Tab::Uf1 && !v.u1.has) u.tab = Tab::Cs;

    // The extension hears which tab the HUD is on, and for which one AutoLearn
    // is to propose (none while its panel is shut: the matcher rests).
    hw::tellTab(tabId(u.tab));
    hw::askAutoLearn(extOn("hud_imgui_al") ? tabId(u.tab) : "");

    // The UF1 tab follows the device's page, when that CHANGES, so a page
    // clicked here is browsed freely until the UF1 pages itself.
    // ⛔ Only while the device shows this plug-in's pages (linked): in DAW,
    // Sends, Meter or a side-car its page is held at 0, and following that
    // threw every click back to page 1.
    if (u.tab == Tab::Uf1 && v.u1.has) {
        if (!v.u1.linked) {
            u.uf1Hw = -1;
        } else if (v.u1.page != u.uf1Hw) {
            u.uf1Hw   = v.u1.page;
            u.uf1Page = v.u1.page;
        }
        // One spare page beyond the last, the only way to start a new one. A
        // factory strip has fixed pages.
        const int shownPages = v.u1.pages + ((v.u1.factory || !v.u1.mapped) ? 0 : 1);
        if (u.uf1Page >= shownPages) u.uf1Page = shownPages - 1;
        if (u.uf1Page < 0) u.uf1Page = 0;
        // The spare stops being spare the moment something is bound on it:
        // from then on the page exists, and the device is sent there once.
        if (v.u1.linked && u.uf1Spare >= 0 && u.uf1Spare < v.u1.pages && u.uf1Page == u.uf1Spare) {
            hw::command("uf1page;" + std::to_string(u.uf1Page));
            u.uf1Hw = u.uf1Page;
        }
        u.uf1Spare = (u.uf1Page >= v.u1.pages) ? u.uf1Page : -1;
    }
}

// ── Kinds of the HUD's own (webui/hud.js) ────────────────────────────────────

// The colours and the text size the page draws the HUD's lists in.
void look(Form& f, const Ui& u)
{
    const int tabRgb = u.tab == Tab::Cs ? csRgb() : u.tab == Tab::Bc ? bcRgb() : kUf8Accent;
    f.custom("hudlook", "look",
             [&](Json& o) {
                 o.kv("fs", fontScale()).kv("tab", tabRgb).kv("white", extOn("hud_text_white"));
             },
             [](const Msg&) {});
}

// A banner over or under a tab's body. `tone`: which of the script's six it is
// (0 assigning, 1 Touch to Learn, 2 learning, 3 a hint, 4 map this plug-in,
// 5 no plug-in).
void banner(Form& f, const char* id, const std::string& text, int tone)
{
    f.custom("hudbanner", id, [&](Json& o) { o.kv("text", text).kv("tone", tone); }, [](const Msg&) {});
}

// ── The tab row ──────────────────────────────────────────────────────────────

void topBar(Form& f, Ui& u, const Shown& v)
{
    f.section("", nullptr, /*wide*/ true);
    look(f, u);
    struct TabDef {
        Tab         tab;
        const char* text;
        int         colour;
        bool        present;
    };
    std::vector<TabDef> tabs = {
        {Tab::Cs, "Channel Strip", csRgb(), v.st.csPresent},
        {Tab::Bc, "Bus Comp", bcRgb(), v.st.bcPresent},
        {Tab::Uf8, "UF8", kUf8Accent, v.ust.present},
    };
    // The UF1's tab is there while the UF1 shows a plug-in at all, mapped or not.
    if (v.u1.has) tabs.push_back({Tab::Uf1, "UF1", kUf1Accent, true});
    int cur = 0;
    for (size_t i = 0; i < tabs.size(); ++i)
        if (tabs[i].tab == u.tab) cur = static_cast<int>(i);
    f.custom("hudtabs", "tabs",
             [&](Json& o) {
                 o.kv("v", cur).key("tabs").arr();
                 for (const TabDef& t : tabs) o.obj().kv("t", t.text).kv("c", t.colour).kv("p", t.present).endObj();
                 o.endArr();
             },
             [&](const Msg& m) {
                 const int i = static_cast<int>(m.num);
                 if (i < 0 || i >= static_cast<int>(tabs.size())) return;
                 if (tabs[static_cast<size_t>(i)].tab != u.tab) u.picked = -1;
                 u.tab = tabs[static_cast<size_t>(i)].tab;
             });
    if (f.done()) return;

    const bool al = extOn("hud_imgui_al"), params = extOn("hud_imgui_params");
    // AutoLearn takes over the parameter drawer and does not open a second one:
    // on, it opens the drawer and claims it; off, it hands it back to the list.
    fxlButton(f, "al", "AutoLearn", [al] {
        setExt("hud_imgui_al", al ? "0" : "1", true);
        if (!al) setExt("hud_imgui_params", "1", true);
    }, /*same*/ true, {}, true, /*lit*/ al);
    // A Bus Compressor has no EXT FUNCS, and the two devices' tabs do not list them.
    if (u.tab == Tab::Cs) {
        const bool on = extOn("hud_imgui_ext");
        fxlButton(f, "ext", "EXT FUNCS", [on] { setExt("hud_imgui_ext", on ? "0" : "1", true); }, /*same*/ true, {}, true, /*lit*/ on);
    }
    // Lit = the content the drawer is SHOWING. While AutoLearn owns the drawer
    // this button means "give it back", not "close".
    fxlButton(f, "params", "Parameter List", [al, params] {
        if (al) setExt("hud_imgui_al", "0", true);
        else    setExt("hud_imgui_params", params ? "0" : "1", true);
    }, /*same*/ true, {}, true, /*lit*/ params && !al);
    const bool touch = extOn("hud_touch_learn");
    fxlButton(f, "touch", "Touch to Learn", [touch] { setExt("hud_touch_learn", touch ? "0" : "1", false); }, /*same*/ true, {}, true,
              /*lit*/ touch);
    // The modifier layer held. The UF8 and the UF1 have none.
    if (u.tab == Tab::Cs || u.tab == Tab::Bc) {
        const int layer = v.st.layer;
        const char* name = layer == 1 ? "OPT" : layer == 2 ? "CTRL" : layer == 3 ? "C+O" : "NORM";
        f.sameLine();
        f.custom("hudbadge", "badge", [&](Json& o) { o.kv("t", name).kv("layer", layer); }, [](const Msg&) {});
    }
}

// ── The edit row: the plug-in's short name, and its favourite slot ───────────

void favourite(Form& f, bool cs)
{
    const hw::Fav fav = hw::fav(!cs);
    // The favourite set of the focused track, "Base" when it has none.
    std::string source = fav.source.empty() ? "Base" : fav.source;
    if (source.size() > 12) source.resize(12);
    f.text(std::string(cs ? "CS Fav" : "BC Fav") + " \xC2\xB7 " + source + ":", 0, /*same*/ true);
    const char* id = cs ? "hud_fav_cs" : "hud_fav_bc";
    if (!fav.has) {
        f.button(id, cs ? "(no CS)" : "(no BC)", [] {}, /*same*/ true, nullptr, 0, /*enabled*/ false);
        return;
    }
    std::string shown = "None";
    if (fav.cur >= 0 && fav.cur < 8) {
        const std::string& label = fav.slots[fav.cur].label;
        shown = fmt("%d \xE2\x80\x94 %s", fav.cur + 1, label.empty() ? "?" : label.c_str());
    }
    const char* verb = cs ? "csfav;" : "bcfav;";
    if (f.popup(id, shown, "", {}, /*same*/ true, /*field*/ true, 160)) {
        f.choice((std::string(id) + ":none").c_str(), "None", fav.cur < 0, [verb] {
            hw::command(std::string(verb) + "-1");
            openPopup().clear();
        });
        f.separator();
        for (int i = 0; i < 8; ++i) {
            const std::string label = fav.slots[i].used ? fmt("%d  \xE2\x80\x94  %s", i + 1, fav.slots[i].label.c_str())
                                                        : fmt("%d  \xE2\x80\x94  (empty)", i + 1);
            f.choice((std::string(id) + ":" + std::to_string(i)).c_str(), label, fav.cur == i, [verb, i] {
                hw::command(std::string(verb) + std::to_string(i));
                openPopup().clear();
            });
        }
    }
    f.popupEnd();
}

void editRow(Form& f, Ui& u, const Shown& v)
{
    f.section("", nullptr, /*wide*/ true);
    // Each tab names its own plug-in: the UF1 can be on another track than the UC1.
    const hw::Shorts s = hw::shorts();
    const char dom = u.tab == Tab::Bc ? 'b' : u.tab == Tab::Uf8 ? 'u' : u.tab == Tab::Uf1 ? '1' : 'c';
    const std::string& name = dom == 'b' ? s.bc : dom == 'u' ? s.uf8 : dom == '1' ? s.uf1 : s.cs;
    f.text("Name:");
    f.sameLine();
    f.custom("hudfield", (std::string("name:") + tabId(u.tab)).c_str(),
             [&](Json& o) { o.kv("t", name.empty() ? "click to set\xE2\x80\xA6" : name).kv("empty", name.empty()); },
             [&](const Msg&) {
                 u.ask     = Ask::Name;
                 u.askA    = dom;
                 u.askText = name;
                 u.dialog  = Dialog::Prompt;
             });
    if (f.done()) return;
    // The Channel Strip's favourites on its tab, the Bus Comp's on its own; the
    // UF1's tab carries the same shared bank, whichever of the two it shows.
    // The UF8 has none.
    if (u.tab == Tab::Cs || u.tab == Tab::Bc) favourite(f, u.tab == Tab::Cs);
    else if (u.tab == Tab::Uf1 && v.u1.has)   favourite(f, !v.u1.isBc);
}

// ── Channel Strip / Bus Comp ─────────────────────────────────────────────────

// A click on a UC1 control: a parameter picked in the list is bound to it;
// else it listens, and the one that listens stops.
void uc1Click(Ui& u, int idx)
{
    if (u.picked >= 0) {
        hw::command("bind;" + std::to_string(idx) + ";" + std::to_string(u.picked));
        u.picked = -1;
    } else if (hw::uc1Learn().idx == idx) {
        hw::command("cancel");
    } else {
        hw::command("learn;" + std::to_string(idx));
    }
}
void uc1Menu(Ui& u, int idx, int layer)
{
    u.ctxIdx   = idx;
    // The layer held NOW, at the right click: the modifier is let go to walk
    // the menu, and a name typed for the control must land where it was opened.
    u.ctxLayer = layer;
    openMenu(Menu::Uc1);
}

// The whole UC1 with what each control is bound to: both parts, the one that is
// not the tab's dimmed.
void uc1Drawing(Form& f, Ui& u, const Shown& v, const std::map<int, hw::Assign>& asn)
{
    const std::vector<hw::Uc1Control>& controls = hw::uc1Controls();
    const std::map<int, hw::Detail> det = hw::uc1Detail();
    const int armed = hw::uc1Learn().idx;
    bw::Surface s;
    s.device = 0;
    s.part   = u.tab == Tab::Cs ? "cs" : "bc";
    std::map<std::string, int> idxOf;
    for (const hw::Uc1Control& c : controls) {
        bw::SurfaceCtl t;
        t.slot = hw::uc1Slot(c.idx);
        if (t.slot.empty()) continue;
        idxOf[t.slot] = c.idx;
        const auto a = asn.find(c.idx);
        const bool mapped = a != asn.end();
        t.state = c.idx == armed ? bw::kCtlListening : mapped ? bw::kCtlBound : bw::kCtlUnbound;
        // The hover text: the slot, and what it drives.
        t.tip = c.label;
        const auto d = det.find(c.idx);
        if (mapped) {
            t.tip += "  \xE2\x80\x94  " + a->second.name;
            if (a->second.inv) t.tip += "  (inverted)";
            // The sensitivity, where it is not the default 1.
            if (d != det.end() && std::fabs(d->second.sens - 1.0) > 0.001) t.tip += fmt("  \xC2\xB7  sens %.2g\xC3\x97", d->second.sens);
            t.inverted = a->second.inv;
            // A travel of its own: marks at Min and Max, a dot for a curve.
            if (d != det.end() && (d->second.rmin > 0.001 || d->second.rmax < 0.999 || !d->second.curve.empty())) {
                t.travel    = true;
                t.travelMin = d->second.rmin;
                t.travelMax = d->second.rmax;
                t.curve     = !d->second.curve.empty();
            }
        }
        s.controls.push_back(std::move(t));
    }
    // The displays: the focused track and the plug-in of the HUD's part.
    hw::Lcd lcd = hw::lcd();
    if (!lcd.has) lcd = hw::lcdFallback();
    const FxlSurfaceLcd shown{lcd.seg, {lcd.line1, lcd.line2, lcd.line3}};
    const int layer = v.st.layer;
    fxlSurfaceDrawing(f, std::string(tabId(u.tab)) + "_surf", s, [&u, idxOf, layer](const std::string& what) {
        const bool ctx = what.rfind("ctx:", 0) == 0;
        const auto at = idxOf.find(ctx ? what.substr(4) : what);
        if (at == idxOf.end()) return;
        if (ctx) uc1Menu(u, at->second, layer);
        else     uc1Click(u, at->second);
    }, &shown);
}

// The tab's controls as a list: sections in columns, per row the slot's name
// and the parameter it drives.
void uc1List(Form& f, Ui& u, const Shown& v, const std::map<int, hw::Assign>& asn)
{
    const bool cs = u.tab == Tab::Cs;
    const std::vector<hw::Uc1Control>& controls = hw::uc1Controls();
    const int armed = hw::uc1Learn().idx;
    // Which sections stand in which column; one the extension sends that is in
    // neither list goes under the last column, a control without one under "Other".
    static const std::vector<std::vector<std::string>> kCsColumns = {{"Filter", "EQ", "I/O & Channel"}, {"Dynamics", "Gate"}};
    static const std::vector<std::vector<std::string>> kBcColumns = {{"Bus Comp"}};
    std::vector<std::vector<std::string>> columns = cs ? kCsColumns : kBcColumns;
    std::map<std::string, std::vector<const hw::Uc1Control*>> by;
    std::vector<std::string> order;
    for (const hw::Uc1Control& c : controls) {
        if (c.dom != (cs ? 'c' : 'b')) continue;
        const std::string sec = c.section.empty() ? "Other" : c.section;
        if (!by.count(sec)) order.push_back(sec);
        by[sec].push_back(&c);
    }
    for (const std::string& sec : order) {
        bool placed = false;
        for (const auto& col : columns) placed = placed || std::find(col.begin(), col.end(), sec) != col.end();
        if (!placed) columns.back().push_back(sec);
    }
    const int layer = v.st.layer;
    f.custom("hudlist", (std::string(tabId(u.tab)) + "_list").c_str(),
             [&](Json& o) {
                 o.kv("present", cs ? v.st.csPresent : v.st.bcPresent).key("cols").arr();
                 for (const auto& col : columns) {
                     o.arr();
                     for (const std::string& sec : col) {
                         const auto rows = by.find(sec);
                         if (rows == by.end() || rows->second.empty()) continue;
                         o.obj().kv("h", sec).key("rows").arr();
                         for (const hw::Uc1Control* c : rows->second) {
                             const auto a = asn.find(c->idx);
                             const bool mapped = a != asn.end();
                             // st as the drawing's: 0 unbound, 1 bound, 3 it listens.
                             o.obj().kv("i", c->idx).kv("n", c->label)
                                 .kv("p", mapped ? a->second.name + (a->second.inv ? "  inv" : "") : std::string("\xE2\x80\x94"))
                                 .kv("st", c->idx == armed ? 3 : mapped ? 1 : 0).endObj();
                         }
                         o.endArr().endObj();
                     }
                     o.endArr();
                 }
                 o.endArr();
             },
             [&u, layer](const Msg& m) {
                 // "<idx>" a click on a row, "ctx:<idx>" a right click.
                 const bool ctx = m.str.rfind("ctx:", 0) == 0;
                 const int  idx = std::atoi(m.str.c_str() + (ctx ? 4 : 0));
                 if (hw::uc1Slot(idx).empty()) return;
                 if (ctx) uc1Menu(u, idx, layer);
                 else     uc1Click(u, idx);
             });
}

void uc1Body(Form& f, Ui& u, const Shown& v)
{
    const bool cs = u.tab == Tab::Cs;
    if (hw::uc1Controls().empty()) {
        f.note("Waiting for surface geometry\xE2\x80\xA6");
        return;
    }
    // One banner, the first that applies.
    const hw::Learn learn = hw::uc1Learn();
    const hw::Boot  boot  = hw::boot();
    const char*     bid   = cs ? "cs_banner" : "bc_banner";
    if (u.picked >= 0) {
        banner(f, bid, "Assigning " + u.pickedName + "  \xE2\x80\x94  click a control to bind it   (Esc to cancel)", 0);
    } else if (learn.idx < 0 && extOn("hud_touch_learn")) {
        banner(f, bid, "Touch to Learn  \xE2\x80\x94  move a UC1 control to arm it, "
                       "then wiggle a plug-in parameter", 1);
    } else if (learn.idx >= 0) {
        std::string label = "#" + std::to_string(learn.idx);
        for (const hw::Uc1Control& c : hw::uc1Controls())
            if (c.idx == learn.idx && !c.label.empty()) label = c.label;
        // The layer the bind will land on, latched when the control was armed.
        const char* mod = learn.layer == 1 ? "Opt+" : learn.layer == 2 ? "Ctrl+" : learn.layer == 3 ? "Ctrl+Opt+" : "";
        banner(f, bid, std::string("Learning ") + mod + label + "  \xE2\x80\x94  wiggle a plug-in parameter to bind it"
                                                                 "   (click again or Esc to cancel)", 2);
    } else if (u.hintStates > 0) {
        if (!f.acting()) --u.hintStates;
        banner(f, bid, u.hint, 3);
    } else if (boot.active) {
        // The surface points at a plug-in without a map: that one is the target.
        banner(f, bid, "Map " + boot.name + "  \xE2\x80\x94  click a control, then wiggle "
                       "its parameter (binds to " + (cs ? "Channel Strip" : "Bus Comp") + ")", 4);
    } else if (!(cs ? v.st.csPresent : v.st.bcPresent)) {
        banner(f, bid, std::string(cs ? "No Channel Strip" : "No Bus Comp") + " plug-in  \xE2\x80\x94  click a control, then wiggle a parameter "
                       "to create a map", 5);
    }
    // Both views are armable without a plug-in: a click, then a wiggle, and
    // the extension creates the map.
    const std::map<int, hw::Assign> asn = hw::uc1Assign();
    if (mockupView()) uc1Drawing(f, u, v, asn);
    else              uc1List(f, u, v, asn);
}

// ── UF8 ──────────────────────────────────────────────────────────────────────

void uf8CellClick(Ui& u, int kind, int strip)
{
    const std::string at = std::to_string(kind) + ";" + std::to_string(strip);
    if (u.picked >= 0) {
        hw::command("uf8bind;" + at + ";" + std::to_string(u.picked));
        u.picked = -1;
    } else if (hw::uf8Learn() == kind * 8 + strip) {
        hw::command("uf8cancel");
    } else {
        hw::command("uf8learn;" + at);
    }
}
void uf8CellMenu(Ui& u, int kind, int strip)
{
    u.ctxKind  = kind;
    u.ctxStrip = strip;
    openMenu(Menu::Uf8Cell);
}
void uf8BankMenu(Ui& u, int bank)
{
    u.ctxBank = bank;
    openMenu(Menu::Uf8Bank);
}
std::string bankText(const std::vector<hw::Uf8Bank>& banks, int b)
{
    return banks[static_cast<size_t>(b)].label.empty() ? std::to_string(b + 1) : banks[static_cast<size_t>(b)].label;
}

// The strip grid: the V-Pot banks, then five rows of eight cells.
void uf8Grid(Form& f, Ui& u, const hw::Uf8State& ust)
{
    const std::vector<hw::Uf8Bank>   banks = hw::uf8Banks();
    const std::map<int, hw::Uf8Cell> asn   = hw::uf8Assign();
    const int armed = hw::uf8Learn();
    // The eight V-Pot banks, the one shown lit; a named one shows its name.
    f.text("V-Pot Bank");
    f.sameLine();
    f.custom("hudbanks", "uf8_banks",
             [&](Json& o) {
                 o.kv("v", ust.vpotBank).key("banks").arr();
                 for (int b = 0; b < 8; ++b) o.str(bankText(banks, b));
                 o.endArr();
             },
             [&u](const Msg& m) {
                 // "<bank>" a click, "ctx:<bank>" a right click.
                 const bool ctx = m.str.rfind("ctx:", 0) == 0;
                 const int  b   = std::atoi(m.str.c_str() + (ctx ? 4 : 0));
                 if (b < 0 || b > 7) return;
                 if (ctx) uf8BankMenu(u, b);
                 else     hw::command("uf8bank;" + std::to_string(b));
             });
    if (f.done()) return;
    f.custom("hudgrid", "uf8_grid",
             [&](Json& o) {
                 o.key("rows").arr();
                 for (int kind = 0; kind < 5; ++kind) {
                     o.obj().kv("n", uf8KindName(kind)).key("cells").arr();
                     for (int s = 0; s < 8; ++s) {
                         const auto a = asn.find(kind * 8 + s);
                         const bool mapped = a != asn.end() && !a->second.name.empty();
                         o.obj().kv("t", mapped ? a->second.name : std::string("\xE2\x80\x94")).kv("inv", mapped && a->second.inv)
                             .kv("st", armed == kind * 8 + s ? 3 : mapped ? 1 : 0).endObj();
                     }
                     o.endArr().endObj();
                 }
                 o.endArr();
             },
             [&u](const Msg& m) {
                 // "<kind>:<strip>" a click on a cell, "ctx:<kind>:<strip>" a right click.
                 const bool ctx = m.str.rfind("ctx:", 0) == 0;
                 const std::string at = m.str.substr(ctx ? 4 : 0);
                 const size_t colon = at.find(':');
                 if (colon == std::string::npos) return;
                 const int kind = std::atoi(at.c_str()), strip = std::atoi(at.c_str() + colon + 1);
                 if (kind < 0 || kind > 4 || strip < 0 || strip > 7) return;
                 if (ctx) uf8CellMenu(u, kind, strip);
                 else     uf8CellClick(u, kind, strip);
             });
}

// The whole UF8: the soft-key over a strip picks its V-Pot bank, the bar in a
// strip's display is its colour, and V-Pot, SOLO, CUT, SEL and fader are learned.
void uf8Drawing(Form& f, Ui& u, const hw::Uf8State& ust)
{
    const std::vector<hw::Uf8Bank>   banks = hw::uf8Banks();
    const std::vector<int>           bars  = hw::uf8StripColours();
    const std::map<int, hw::Uf8Cell> asn   = hw::uf8Assign();
    const int armed = hw::uf8Learn();
    bw::Surface s;
    s.device = 1;
    for (int strip = 0; strip < 8; ++strip) {
        const std::string n = std::to_string(strip + 1);
        bw::SurfaceCtl key;
        key.slot   = "tsk_" + n;
        key.state  = bw::kCtlBound;
        key.text   = bankText(banks, strip);
        key.active = strip == ust.vpotBank;
        key.tint   = banks[static_cast<size_t>(strip)].colour;
        s.controls.push_back(std::move(key));
        bw::SurfaceCtl bar;
        bar.slot  = "bar_" + n;
        bar.state = bw::kCtlBound;
        bar.tint  = bars[static_cast<size_t>(strip)] ? bars[static_cast<size_t>(strip)] : -1;
        s.controls.push_back(std::move(bar));
        for (int kind = 0; kind < 5; ++kind) {
            const auto a = asn.find(kind * 8 + strip);
            const bool mapped = a != asn.end() && !a->second.name.empty();
            bw::SurfaceCtl c;
            c.slot  = uf8Slot(kind, strip);
            c.state = armed == kind * 8 + strip ? bw::kCtlListening : mapped ? bw::kCtlBound : bw::kCtlUnbound;
            // The cell and what it drives, as its menu's first line says it.
            c.tip   = std::string(uf8KindName(kind)) + " " + n;
            if (mapped) c.tip += "  \xE2\x86\x92  " + a->second.name;
            c.inverted = mapped && a->second.inv;
            s.controls.push_back(std::move(c));
        }
    }
    // BANK < >: the hardware's own keys page the fader bank; here they only show.
    for (const char* slot : {"bank_left", "bank_right"}) {
        bw::SurfaceCtl c;
        c.slot  = slot;
        c.state = bw::kCtlMissing;
        s.controls.push_back(std::move(c));
    }
    fxlSurfaceDrawing(f, "uf8_surf", s, [&u](const std::string& what) {
        const bool ctx = what.rfind("ctx:", 0) == 0;
        const std::string slot = ctx ? what.substr(4) : what;
        const size_t us = slot.find('_');
        if (us == std::string::npos) return;
        const std::string name = slot.substr(0, us);
        const int strip = std::atoi(slot.c_str() + us + 1) - 1;
        if (strip < 0 || strip > 7) return;
        if (name == "tsk") {
            if (ctx) uf8BankMenu(u, strip);
            else     hw::command("uf8bank;" + std::to_string(strip));
        } else if (name == "bar") {
            // A click: this strip's colours. A right click: all eight strips'.
            u.ctxBar = strip;
            openMenu(ctx ? Menu::BarAll : Menu::BarOne);
        } else {
            for (int kind = 0; kind < 5; ++kind) {
                if (uf8Slot(kind, strip) != slot) continue;
                if (ctx) uf8CellMenu(u, kind, strip);
                else     uf8CellClick(u, kind, strip);
            }
        }
    });
}

void uf8Body(Form& f, Ui& u, const Shown& v)
{
    const hw::Uf8State& ust    = v.ust;
    const bool          mockup = mockupView();
    // The line over the body: the plug-in and the fader bank, or what to do.
    if (!ust.present && !ust.boot) {
        f.note("No UF8 plug-in on the focused track");
        return;
    }
    if (ust.present) {
        f.note((ust.shortName.empty() ? (mockup ? "UF8" : "UF8 plug-in") : ust.shortName) + "      Fader Bank " + std::to_string(ust.faderBank + 1)
               + " / 2");
        fxlButton(f, "uf8_plugnames", kPluginNamesLabel,
                  [on = !ust.pluginNames] { hw::command(std::string("uf8plugnames;") + (on ? "1" : "0")); },
                  /*same*/ true, kPluginNamesHelp, true, /*lit*/ ust.pluginNames);
    } else if (mockup) {
        f.note("Map " + (ust.shortName.empty() ? std::string("plug-in") : ust.shortName)
               + "  \xE2\x80\x94  click a control, then wiggle a parameter");
    } else {
        f.note("Map " + (ust.shortName.empty() ? std::string("plug-in") : ust.shortName)
               + "  \xE2\x80\x94  click a cell, then wiggle a parameter to create a UF8 map");
    }
    const int armed = hw::uf8Learn();
    if (mockup) {
        if (armed >= 0)
            banner(f, "uf8_learning", std::string("Learning ") + uf8KindName(armed / 8) + " " + std::to_string(armed % 8 + 1)
                                          + "  \xE2\x80\x94  wiggle a plug-in parameter to bind it"
                                            "   (click again or Esc to cancel)", 2);
        uf8Drawing(f, u, ust);
    } else {
        uf8Grid(f, u, ust);
    }
    if (f.done()) return;
    // Under the body, so it never covers the plug-in's name and the bank row.
    if (u.picked >= 0) {
        banner(f, "uf8_banner", "Assigning " + u.pickedName + "  \xE2\x80\x94  click a UF8 control to bind it   (Esc to cancel)", 0);
    } else if (armed < 0 && extOn("hud_touch_learn")) {
        banner(f, "uf8_banner", "Touch to Learn  \xE2\x80\x94  move a UF8 control to arm it, "
                                "then wiggle a plug-in parameter", 1);
    } else if (armed >= 0) {
        banner(f, "uf8_banner", "Learning  \xE2\x80\x94  wiggle a plug-in parameter to bind it"
                                "   (click the cell again or Esc to cancel)", 2);
    }
}

// ── UF1 ──────────────────────────────────────────────────────────────────────

void uf1Body(Form& f, Ui& u, const Shown& v)
{
    const hw::Uf1& u1 = v.u1;
    if (!u1.has) {
        f.note("This plug-in has no UF1 layer \xE2\x80\x94 turn it on in Settings \xE2\x86\x92 FX Learn.");
        return;
    }
    // WHICH plug-in this is: the UF1 can be focused on another track, and a
    // factory strip (SSL's own pages) cannot be bound anew.
    if (!u1.name.empty()) {
        if (u1.factory)     f.note("Factory map \xE2\x80\x94 not editable: " + u1.name);
        else if (u1.mapped) f.toned("UF1 map: " + u1.name, 1);
        else                f.toned("No UF1 map yet: " + u1.name + " \xE2\x80\x94 click a control to create one", 3);
    }
    // The pages, and for a map of the user's one spare page beyond the last.
    const int shownPages = u1.pages + ((u1.factory || !u1.mapped) ? 0 : 1);
    std::vector<FxlSegOption> pages;
    for (int p = 0; p < shownPages; ++p) pages.push_back({p >= u1.pages ? std::string("+") : "Page " + std::to_string(p + 1), "", ""});
    const int  pageCount = u1.pages;
    const bool linked    = u1.linked;
    fxlSeg(f, "uf1_page", u.uf1Page, pages, [&u, pageCount, linked](int p) {
        u.uf1Page = p;
        // A real page moves the hardware too. Never the spare: the device has
        // no such page and would drag the view off it.
        if (linked && p < pageCount) {
            hw::command("uf1page;" + std::to_string(p));
            u.uf1Hw = p;
        }
    });
    if (f.done()) return;

    // The four soft-keys and the four V-Pots of the page shown.
    const int armed = hw::uf1Learn();
    bw::Surface s;
    s.device = 2;
    for (const bool sk : {true, false}) {
        for (int i = 0; i < 4; ++i) {
            const int   pos   = u.uf1Page * 4 + i;
            const auto& cells = sk ? u1.softKeys : u1.vpots;
            const auto  at    = cells.find(pos);
            const hw::Uf1Cell* cell = at != cells.end() ? &at->second : nullptr;
            const bool listens = armed >= 0 && (armed & 0xFF) == pos && ((armed & 0x100) != 0) == sk;
            bw::SurfaceCtl c;
            c.slot  = uf1Slot(sk, pos);
            // Taken from the plug-in's own map and not bound here: inherited.
            c.state = listens ? bw::kCtlListening : !cell ? bw::kCtlUnbound : cell->inherited ? bw::kCtlInherited : bw::kCtlBound;
            c.text  = listens ? "\xE2\x97\x8F listening\xE2\x80\xA6"
                    : cell ? (cell->label.empty() ? "param " + std::to_string(cell->param) : cell->label)
                    : std::string("\xE2\x80\x94");
            c.inverted = cell && cell->inv;
            // A soft-key carries its LED colour: the key is found by colour.
            if (cell && sk && cell->led != 0) c.tint = cell->led;
            s.controls.push_back(std::move(c));
        }
    }
    const int page  = u.uf1Page;
    const int layer = v.st.layer;
    fxlSurfaceDrawing(f, "uf1_surf", s, [&u, page, layer, armed](const std::string& what) {
        const bool ctx = what.rfind("ctx:", 0) == 0;
        const std::string slot = ctx ? what.substr(4) : what;
        const bool sk = slot.rfind("sk_", 0) == 0;
        if (!sk && slot.rfind("vp_", 0) != 0) return;
        const int i = std::atoi(slot.c_str() + 3) - 1;
        if (i < 0 || i > 3) return;
        const int pos = page * 4 + i;
        const std::string at = std::to_string(pos) + ";" + (sk ? "1" : "0");
        if (ctx) {
            u.ctxUf1Sk    = sk;
            u.ctxUf1Pos   = pos;
            u.ctxUf1Layer = layer;   // where "Send to UC1" lands, held at the right click
            openMenu(Menu::Uf1);
        } else if (u.picked >= 0) {
            hw::command("uf1bind;" + at + ";" + std::to_string(u.picked));
            u.picked = -1;
        } else if (armed >= 0 && (armed & 0xFF) == pos && ((armed & 0x100) != 0) == sk) {
            hw::command("uf1cancel");
        } else {
            hw::command("uf1learn;" + at);
        }
    });
    if (f.done()) return;
    f.note(u1.factory ? "SSL's own layout \xC2\xB7 learn a plug-in of your own to edit its UF1 page"
                      : "Click a control to learn it \xC2\xB7 click it again (or empty space)"
                        " to cancel \xC2\xB7 right-click to unbind or invert");
    // What acts on the whole map stands under the cells, not in a cell's menu.
    // A factory strip has no map to act on.
    if (u1.factory) return;
    fxlButton(f, "uf1_fill_replace", "Fill: Replace", [] { hw::command("uf1fill;1"); });
    fxlButton(f, "uf1_fill_append", "Fill: Append", [] { hw::command("uf1fill;0"); }, /*same*/ true);
    fxlButton(f, "uf1_fill_uc1", "Fill from UC1", [] { hw::command("uf1fill;2"); }, /*same*/ true);
    fxlButton(f, "uf1_unbind_all", "Unbind all", [] { hw::command("uf1fill;3"); }, /*same*/ true);
    // Follow the global switch, on, off; lit while the graph is on right now.
    static const char* const kEq[3] = {"EQ Graph: global", "EQ Graph: on", "EQ Graph: off"};
    const int mode = (u1.eqMode >= 0 && u1.eqMode < 3) ? u1.eqMode : 0;
    fxlButton(f, "uf1_eq", kEq[mode], [mode] { hw::command("uf1eqgraph;" + std::to_string((mode + 1) % 3)); }, /*same*/ true, {}, true,
              /*lit*/ u1.eqOn);
}

// ── The parameter drawer ─────────────────────────────────────────────────────

// AutoLearn's proposals, in the drawer: a tick per row, the target and how sure
// the match is; under them what matched nothing.
void autoLearn(Form& f, Ui& u)
{
    const std::vector<hw::AlRow> rows = hw::autoLearn();
    int proposals = 0, missed = 0;
    for (const hw::AlRow& r : rows) (r.kind == 'u' ? missed : proposals) += 1;
    f.text(fmt("AutoLearn \xE2\x80\x94 %d proposals, %d not matched", proposals, missed));
    if (rows.empty()) {
        f.note("No proposals for this plug-in.");
        return;
    }
    f.custom("hudal", (std::string(tabId(u.tab)) + "_al").c_str(),
             [&](Json& o) {
                 o.kv("miss", "not matched").key("rows").arr();
                 for (const hw::AlRow& r : rows) {
                     o.obj().kv("t", r.param).kv("u", r.kind == 'u');
                     if (r.kind != 'u') o.kv("g", r.target).kv("c", std::to_string(r.conf) + "%").kv("lv", r.conf >= 90 ? 2 : r.conf >= 75 ? 1 : 0)
                                            .kv("on", u.alTicks.count(r.key) != 0);
                     o.endObj();
                 }
                 o.endArr();
             },
             [&](const Msg& m) {
                 // A click on a row ticks it or takes the tick away. A tick is kept
                 // by what the row says, so it cannot move to another row.
                 const int i = static_cast<int>(m.num);
                 if (i < 0 || i >= static_cast<int>(rows.size()) || rows[static_cast<size_t>(i)].kind == 'u') return;
                 const std::string& key = rows[static_cast<size_t>(i)].key;
                 if (!u.alTicks.erase(key)) u.alTicks.insert(key);
             });
    if (f.done()) return;
    f.button("al_all", "All", [&] {
        for (const hw::AlRow& r : rows)
            if (r.kind != 'u') u.alTicks.insert(r.key);
    });
    f.button("al_none", "None", [&u] { u.alTicks.clear(); }, /*same*/ true);
    const Tab tab = u.tab;
    fxlButton(f, "al_apply", "Apply", [&u, rows, tab] {
        // The bindings themselves go out, not the rows' numbers: a map that
        // moved under the panel cannot shift what a tick meant.
        std::string spec;
        int n = 0;
        for (const hw::AlRow& r : rows) {
            if (!u.alTicks.count(r.key)) continue;
            spec += (n ? "," : "") + r.spec;
            ++n;
        }
        if (n > 0) {
            const int mode = tab == Tab::Bc ? 1 : tab == Tab::Uf8 ? 2 : tab == Tab::Uf1 ? 3 : 0;
            hw::command("alapply;" + std::to_string(mode) + ";" + spec);
            u.alTicks.clear();
            showHint(std::to_string(n) + " proposals applied", 90);
        } else {
            showHint("Tick a proposal first", 90);
        }
    }, /*same*/ true, {}, true, /*lit*/ true);
}

// Every parameter of the tab's plug-in, and where it is bound already. A click
// picks one; the next click on a control binds it.
void paramList(Form& f, Ui& u, const Shown& v)
{
    const hw::Params& list = hw::params(tabId(u.tab));
    if (!list.has) {
        f.note("No editable plug-in on the focused track");
        return;
    }
    f.text(list.fxName);
    f.input("filter", "", u.filter, "Type to filter\xE2\x80\xA6", [&u](const std::string& t) { u.filter = t; });
    if (f.done()) return;
    // WHERE a parameter is bound, not just that it is. The extension answers
    // for the UC1 and the UF8 (it holds every bank, the HUD sees the live ones
    // only); the UF1 tab's cells are all here.
    std::map<int, std::string> where;
    if (u.tab == Tab::Uf1) {
        for (const bool sk : {false, true})
            for (const auto& kv : sk ? v.u1.softKeys : v.u1.vpots) {
                if (kv.second.param < 0) continue;
                std::string& at = where[kv.second.param];
                if (at.empty()) at = fmt("%s p%d.%d", sk ? "Soft-key" : "V-Pot", kv.first / 4 + 1, kv.first % 4 + 1);
                else if (at.find("(+)") == std::string::npos) at += " (+)";
            }
    } else {
        where = hw::usedBy(u.tab == Tab::Uf8 ? '8' : u.tab == Tab::Bc ? 'b' : 'c');
    }
    std::string low = u.filter;
    for (char& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    f.custom("hudparams", (std::string(tabId(u.tab)) + "_params").c_str(),
             [&](Json& o) {
                 o.kv("pick", u.picked).key("rows").arr();
                 for (const hw::Param& p : list.rows) {
                     if (!low.empty()) {
                         std::string name = p.name;
                         for (char& c : name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                         if (name.find(low) == std::string::npos) continue;
                     }
                     const auto w = where.find(p.index);
                     o.obj().kv("p", p.index).kv("t", p.name).kv("w", w != where.end() ? w->second : std::string()).endObj();
                 }
                 o.endArr();
             },
             [&](const Msg& m) {
                 // A click on a row picks its parameter; on the picked one, lets it go.
                 const int p = static_cast<int>(m.num);
                 for (const hw::Param& row : list.rows) {
                     if (row.index != p) continue;
                     if (u.picked == p) u.picked = -1;
                     else { u.picked = p; u.pickedName = row.name; }
                 }
             });
}

void drawer(Form& f, Ui& u, const Shown& v)
{
    f.section("", nullptr, false, /*weight*/ 2);
    f.custom("hudpart", "part_drawer", [](Json& o) { o.kv("part", "drawer"); }, [](const Msg&) {});
    if (extOn("hud_imgui_al")) autoLearn(f, u);
    else                       paramList(f, u, v);
}

// ── UC1 EXT FUNCS ────────────────────────────────────────────────────────────
// Ten slots that exist only in the UC1's hidden BACK menu, so no drawing shows
// them. The same two steps as every control: pick a parameter and click a cell,
// or click a cell and move a parameter on the plug-in.

void extStrip(Form& f, Ui& u)
{
    f.section("", nullptr, /*wide*/ true);
    f.custom("hudpart", "part_ext", [](Json& o) { o.kv("part", "ext"); }, [](const Msg&) {});
    const std::vector<hw::ExtFunc> slots = hw::extFuncs();
    if (slots.empty()) {
        f.note("EXT FUNCS: the ten BACK-menu slots of a Channel-Strip map of your "
               "own. Nothing to show for the plug-in the CS tab is on.");
        return;
    }
    f.note(std::string("UC1 EXT FUNCS  \xE2\x80\x94  hidden BACK menu")
           + (u.picked >= 0 ? "   \xE2\x80\xA2  click a cell to assign " + u.pickedName
                            : std::string("   \xE2\x80\xA2  click a cell, then move a parameter on the plug-in")));
    const int armed = hw::extLearn();
    f.custom("hudext", "ext_cells",
             [&](Json& o) {
                 o.key("cells").arr();
                 for (const hw::ExtFunc& e : slots) {
                     const bool bound = e.param >= 0;
                     o.obj().kv("s", e.slot).kv("n", e.name.empty() ? "Slot " + std::to_string(e.slot + 1) : e.name)
                         .kv("p", bound ? e.paramName : std::string("\xE2\x80\x94")).kv("b", bound).kv("a", armed == e.slot).endObj();
                 }
                 o.endArr();
             },
             [&u, armed](const Msg& m) {
                 // "<slot>" a click on a cell, "ctx:<slot>" a right click.
                 const bool ctx  = m.str.rfind("ctx:", 0) == 0;
                 const int  slot = std::atoi(m.str.c_str() + (ctx ? 4 : 0));
                 if (slot < 0 || slot > 9) return;
                 if (ctx) {
                     u.ctxExt = slot;
                     openMenu(Menu::Ext);
                 } else if (u.picked >= 0) {
                     hw::command("extfunc;" + std::to_string(slot) + ";" + std::to_string(u.picked));
                     showHint("EXT " + std::to_string(slot + 1) + " \xE2\x86\x90 " + u.pickedName, 90);
                 } else if (armed == slot) {
                     // No parameter picked: it listens; a second click ends that.
                     hw::command("extlearn;-1");
                 } else {
                     hw::command("extlearn;" + std::to_string(slot));
                     showHint("EXT " + std::to_string(slot + 1) + ": move a parameter on the plug-in", 120);
                 }
             });
}

// ⇨ FOR LOOKING AT A BUILD FROM OUTSIDE (tools/webui_demo, the pane test): what
// ExtState rea_sixty / debug_hud names is opened once, as a click would open
// it; it is emptied as it is read.
//   tab:<cs|bc|uf8|uf1>     the tab                      pick:<param>          a parameter picked in the drawer
//   menu:main               the body's menu              menu:uc1:<idx>        a UC1 control's
//   menu:uf8:<kind>:<strip> a UF8 cell's                 menu:bank:<bank>      a V-Pot bank's
//   menu:bar:<strip>        a colour bar's colours       menu:barall           all eight bars'
//   menu:uf1:<sk>:<pos>     a UF1 cell's                 menu:ext:<slot>       an EXT FUNCS cell's
//   name                    "Plug-in name"               curve:uc1:<idx>       the curve editor on a UC1 knob,
//   curve:uf8:<strip>  curve:uf1:<pos>                   on a UF8 V-Pot, on a UF1 V-Pot
//   ask:control:<idx>  ask:feel:<idx>:<preset>  ask:bank:<bank>  ask:ext:<slot>   the other dialogs that ask for a name
//   none                    everything shut, nothing picked, no hint pending
void debugOpenOne(Ui& u, const Shown& v, const std::string& want)
{
    std::vector<std::string> p;
    for (size_t at = 0;;) {
        const size_t colon = want.find(':', at);
        p.push_back(want.substr(at, colon == std::string::npos ? std::string::npos : colon - at));
        if (colon == std::string::npos) break;
        at = colon + 1;
    }
    auto n = [&](size_t i) { return i < p.size() ? std::atoi(p[i].c_str()) : 0; };
    if (p[0] == "none") {
        u.menu = Menu::None;
        u.dialog = Dialog::None;
        u.picked = -1;
        u.hintStates = 0;
        u.filter.clear();
        u.alTicks.clear();
        openPopup().clear();
    } else if (p[0] == "tab" && p.size() > 1) {
        u.tab = p[1] == "bc" ? Tab::Bc : p[1] == "uf8" ? Tab::Uf8 : (p[1] == "uf1" && v.u1.has) ? Tab::Uf1 : Tab::Cs;
        // It stays: the focus it would follow has been followed.
        char focus = v.st.focusDom;
        if (focus != 'c' && focus != 'b' && v.ust.focus) focus = 'u';
        u.lastFocus = focus;
    } else if (p[0] == "pick" && p.size() > 1) {
        for (const hw::Param& row : hw::params(tabId(u.tab)).rows)
            if (row.index == n(1)) { u.picked = row.index; u.pickedName = row.name; }
    } else if (p[0] == "menu" && p.size() > 1) {
        if (p[1] == "main")        openMenu(Menu::Main);
        else if (p[1] == "uc1")    uc1Menu(u, n(2), v.st.layer);
        else if (p[1] == "uf8")    uf8CellMenu(u, n(2), n(3));
        else if (p[1] == "bank")   uf8BankMenu(u, n(2));
        else if (p[1] == "bar")    { u.ctxBar = n(2); openMenu(Menu::BarOne); }
        else if (p[1] == "barall") { u.ctxBar = 0; openMenu(Menu::BarAll); }
        else if (p[1] == "uf1")    { u.ctxUf1Sk = n(2) != 0; u.ctxUf1Pos = n(3); u.ctxUf1Layer = v.st.layer; openMenu(Menu::Uf1); }
        else if (p[1] == "ext")    { u.ctxExt = n(2); openMenu(Menu::Ext); }
    } else if (p[0] == "name") {
        u.ask = Ask::Name; u.askA = 'c'; u.askText = hw::shorts().cs; u.dialog = Dialog::Prompt;
    } else if (p[0] == "ask" && p.size() > 1) {
        u.ask = p[1] == "control" ? Ask::Control : p[1] == "feel" ? Ask::Feel : p[1] == "bank" ? Ask::Bank : Ask::Ext;
        u.askDevice = 0; u.askA = n(2); u.askB = 0; u.askC = n(3); u.askText.clear(); u.dialog = Dialog::Prompt;
    } else if (p[0] == "curve" && p.size() > 2) {
        u.curve  = {p[1] == "uf8" ? 1 : p[1] == "uf1" ? 2 : 0, n(2), p[1] == "uc1" ? v.st.layer : 0};
        u.dialog = Dialog::Curve;
    }
}
// Several of them, parted by commas, in their order: "tab:uf8,menu:uf8:0:2".
void debugOpenOnce(Ui& u, const Shown& v)
{
    const std::string all = ext("debug_hud");
    if (all.empty()) return;
    setExt("debug_hud", "", false);
    for (size_t at = 0; at <= all.size();) {
        const size_t comma = all.find(',', at);
        const std::string one = all.substr(at, comma == std::string::npos ? std::string::npos : comma - at);
        if (!one.empty()) debugOpenOne(u, v, one);
        if (comma == std::string::npos) break;
        at = comma + 1;
    }
}

void describe(Form& f)
{
    // ⇨ A PAGE LEFT BEHIND IS NO HUD. Under Linux the page is in a browser, and
    // its tab stays when the HUD is turned off (main.cpp, hudWebTick_). Nothing
    // clicked in it is acted on until the HUD is on again: not a command (a
    // learn armed now would be polled by nobody), not a key of its own
    // ("hud_touch_learn" is the surface's Touch to Learn).
    if (f.acting() && !hw::live()) return;
    Ui& u = ui();
    // A window opened anew starts as the script does.
    if (u.session != hw::session()) {
        u = Ui{};
        u.session = hw::session();
    }
    const Shown v{hw::state(), hw::uf8State(), hw::uf1()};
    if (!f.acting()) {
        if (hw::live()) perState(u, v);
        debugOpenOnce(u, v);
    }

    topBar(f, u, v);
    if (f.done()) return;
    editRow(f, u, v);
    if (f.done()) return;

    // The tab's body, beside it the drawer while it is open.
    const bool withDrawer = drawerOpen();
    f.section("", nullptr, /*wide*/ !withDrawer, /*weight*/ withDrawer ? 5 : 0);
    // What is not a control takes the clicks beside the controls: a right click
    // opens the body's menu, a click ends a listening (an easy way out).
    f.custom("hudpart", "part_body", [](Json& o) { o.kv("part", "body"); },
             [&u](const Msg& m) {
                 if (m.str == "ctx") {
                     openMenu(Menu::Main);
                 } else if (m.str == "bg") {
                     if (u.tab == Tab::Uf8)      { if (hw::uf8Learn() >= 0) hw::command("uf8cancel"); }
                     else if (u.tab == Tab::Uf1) { if (hw::uf1Learn() >= 0) hw::command("uf1cancel"); }
                     else if (hw::uc1Learn().idx >= 0 && u.picked < 0) hw::command("cancel");
                 }
             });
    if (f.done()) return;
    if (u.tab == Tab::Uf1)      uf1Body(f, u, v);
    else if (u.tab == Tab::Uf8) uf8Body(f, u, v);
    else                        uc1Body(f, u, v);
    if (f.done()) return;
    if (withDrawer) {
        drawer(f, u, v);
        if (f.done()) return;
    }
    if (u.tab == Tab::Cs && extOn("hud_imgui_ext")) {
        extStrip(f, u);
        if (f.done()) return;
    }
    // What floats over the page, in a part of its own.
    f.section("", nullptr, /*wide*/ true);
    f.custom("hudpart", "part_float", [](Json& o) { o.kv("part", "float"); }, [](const Msg&) {});
    floating(f);
}

} // namespace

} // namespace hud

namespace {
void describeHud(Form& f) { hud::describe(f); }
} // namespace

UF8_WEBUI_FORM_MODEL(kHudModel, "hud", describeHud)

} // namespace uf8::webui
