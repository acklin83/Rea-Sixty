// The panes of the web settings window that are a list of controls
// (src/webui/WebUiForm.h), clicked through without REAPER: the real models
// against the stand-ins of tools/webui_demo_stubs.cpp.
//
// What it holds every such pane to:
//   - its state is JSON the page can read, after every message;
//   - no two controls of a pane share an id (the first would take the other's
//     messages, and the second could never be set);
//   - what the page sets comes back in the next state: a switch on and off, every
//     entry of a list, both ends of a slider, a typed number as it was shown.
//
// A switch is left ON, so the controls that only show while it is on are found
// and gone through too.
//
// A menu at the pointer and a dialog are open for one click only: an entry
// closes its menu, a button its dialog. What stands in one, and what a click in
// one brings out, is therefore reached again by sending what opened it once
// more (`paths` in walkShown), so every entry and every button gets its click.
//
// The Learn-HUD's page (src/webui/Model_Hud*.cpp) is a list of controls too,
// in a window of its own: hudPane() goes through it tab by tab, in both views
// and from every start its stand-ins have (tools/webui_demo_stubs_hud.cpp).
#include "JsonTree.h"
#include "webui/Accent.h"
#include "webui/WebUiPages.h"

#include "reaper_plugin.h"
#include "reaper_plugin_functions.h"

#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

using uf8::webui::Shell;

namespace {

int g_bad = 0;
// Where the form that is gone through stands in the state: "data" the shown
// pane's, "hud" the Learn-HUD's.
const char* g_formKey = "data";
// The last message sent, as it was sent: what brings back what it opened.
std::string g_sent;

struct Item {
    std::string       k, id, text;   // text: what a field holds
    double            v = 0, lo = 0, hi = 0, step = 0;
    bool              on = false;
    bool              secret = false, has = false;   // a password: never in the state, only that one is set
    std::vector<std::string> slots;                  // a surface: its controls,
    std::set<std::string>    lockedSlots;            // the ones that cannot be picked,
    std::string              selSlot;                // and the one marked as picked
    std::vector<bool> optionOff;   // radio and combo: one per entry
    int               maxLen = 0;  // a field: the most characters it takes, 0 = any
    std::vector<bool> cellOn;      // a row of cells: one per cell, the picked one true
    // A surface: the controls that drag, by slot, with their family and whether
    // one can be picked up.
    struct Drag {
        std::string slot;
        int         fam = 0;
        bool        from = false;
    };
    std::vector<Drag> drags;
    bool              inside = false;   // it stands in a menu at the pointer or in a dialog
    // The FX Learn surface views (webui/fxlearn.js): a learn drawing's controls
    // with their state (3 = it listens, 1 = bound) and whether a parameter can
    // be dropped on them; a step list's lines with whether each can be removed;
    // a curve's points.
    std::map<std::string, int> tileState;
    std::set<std::string>      takesParam;
    std::vector<bool>          rowRemovable;
    int                        points = 0;
};

std::string str(const wdl_json_element* o, const char* k)
{
    const wdl_json_element* e = o ? o->get_item_by_name(k) : nullptr;
    const char* s = e ? e->get_string_value(true) : nullptr;
    return s ? s : "";
}
double num(const wdl_json_element* o, const char* k) { return atof(str(o, k).c_str()); }

// The shown pane's controls. `ok` false: the state did not parse, or has no form.
std::vector<Item> controls(const Shell& sh, bool* ok, std::vector<std::string>* built = nullptr)
{
    std::vector<Item> out;
    const std::string text = uf8::webui::buildState(sh, "mac");
    wdl_json_parser p;
    wdl_json_element* root = p.parse(text.c_str(), static_cast<int>(text.size()));
    JsonTreeGuard guard{p, root};
    *ok = false;
    if (!root || !root->is_object()) return out;
    if (built) {
        const wdl_json_element* shell = root->get_item_by_name("shell");
        const wdl_json_element* rail  = shell ? shell->get_item_by_name("rail") : nullptr;
        for (int i = 0; rail && rail->enum_item(i); ++i)
            if (str(rail->enum_item(i), "built") == "true") built->push_back(str(rail->enum_item(i), "id"));
    }
    const wdl_json_element* data = root->get_item_by_name(g_formKey);
    const wdl_json_element* form = data ? data->get_item_by_name("form") : nullptr;
    if (!form || !form->is_array()) return out;
    *ok = true;
    int depth = 0;   // how many menus and dialogs the item stands in
    for (int i = 0; form->enum_item(i); ++i) {
        const wdl_json_element* e = form->enum_item(i);
        Item it;
        it.k  = str(e, "k");
        it.id = str(e, "id");
        if (it.k == "endctx" || it.k == "enddialog") --depth;
        it.inside = depth > 0;
        if (it.k == "ctx" || it.k == "dialog") ++depth;
        if (it.id.empty()) continue;
        it.v    = num(e, "v");
        it.text = str(e, "v");
        it.on   = str(e, "v") == "true";
        it.lo   = num(e, "min");
        it.hi   = num(e, "max");
        it.step = num(e, "step");
        it.secret = str(e, "secret") == "true";
        it.has    = str(e, "has") == "true";
        if (const wdl_json_element* opts = e->get_item_by_name("options"))
            for (int j = 0; opts->enum_item(j); ++j) it.optionOff.push_back(str(opts->enum_item(j), "off") == "true");
        if (const wdl_json_element* tiles = e->get_item_by_name("tiles"))
            for (int j = 0; tiles->enum_item(j); ++j) {
                const std::string slot = tiles->enum_item_name(j) ? tiles->enum_item_name(j) : "";
                it.slots.push_back(slot);
                if (str(tiles->enum_item(j), "locked") == "true") it.lockedSlots.insert(slot);
                if (str(tiles->enum_item(j), "sel") == "true") it.selSlot = slot;
                it.tileState[slot] = static_cast<int>(num(tiles->enum_item(j), "st"));
                if (str(tiles->enum_item(j), "pd") == "true") it.takesParam.insert(slot);
            }
        if (it.k == "fxlsteps")
            if (const wdl_json_element* rows = e->get_item_by_name("rows"))
                for (int j = 0; rows->enum_item(j); ++j) it.rowRemovable.push_back(str(rows->enum_item(j), "x") == "true");
        if (it.k == "fxlcurve")
            if (const wdl_json_element* pts = e->get_item_by_name("pts"))
                for (int j = 0; pts->enum_item(j); ++j) ++it.points;
        it.maxLen = static_cast<int>(num(e, "max"));
        if (const wdl_json_element* cells = e->get_item_by_name("cells"))
            for (int j = 0; cells->enum_item(j); ++j) it.cellOn.push_back(str(cells->enum_item(j), "on") == "true");
        if (const wdl_json_element* drag = e->get_item_by_name("drag"))
            if (const wdl_json_element* tiles = drag->get_item_by_name("tiles"))
                for (int j = 0; tiles->enum_item(j); ++j)
                    it.drags.push_back({tiles->enum_item_name(j) ? tiles->enum_item_name(j) : "",
                                        static_cast<int>(num(tiles->enum_item(j), "fam")), str(tiles->enum_item(j), "from") == "true"});
        // The FX Learn pane's lists (webui/fxlearn.js): the parameter list's rows,
        // and the installed plug-ins by vendor with the one that is marked.
        if (it.k == "fxlparams")
            if (const wdl_json_element* rows = e->get_item_by_name("rows"))
                for (int j = 0; rows->enum_item(j); ++j) it.slots.push_back(str(rows->enum_item(j), "p"));
        if (it.k == "fxlpicker")
            if (const wdl_json_element* vendors = e->get_item_by_name("vendors"))
                for (int j = 0; vendors->enum_item(j); ++j) {
                    const wdl_json_element* plugins = vendors->enum_item(j)->get_item_by_name("p");
                    for (int n = 0; plugins && plugins->enum_item(n); ++n) {
                        const std::string index = str(plugins->enum_item(n), "i");
                        it.slots.push_back(index);
                        if (str(plugins->enum_item(n), "on") == "true") it.selSlot = index;
                    }
                }
        // The Learn-HUD's kinds (webui/hud.js). Its tabs; a banner's and a
        // field's text; the rows of its list, the cells of its grid and of the
        // EXT FUNCS strip, each with its state (3 = it listens); the V-Pot
        // banks; the drawer's parameters with the one picked; AutoLearn's
        // rows (rowRemovable: one that can be ticked) with their ticks.
        if (it.k == "hudtabs")
            if (const wdl_json_element* tabs = e->get_item_by_name("tabs"))
                for (int j = 0; tabs->enum_item(j); ++j) it.optionOff.push_back(false);
        if (it.k == "hudbanner") it.text = str(e, "text");
        if (it.k == "hudfield") it.text = str(e, "t");
        if (it.k == "hudlist")
            if (const wdl_json_element* cols = e->get_item_by_name("cols"))
                for (int c = 0; cols->enum_item(c); ++c)
                    for (int sec = 0; cols->enum_item(c)->enum_item(sec); ++sec) {
                        const wdl_json_element* rows = cols->enum_item(c)->enum_item(sec)->get_item_by_name("rows");
                        for (int j = 0; rows && rows->enum_item(j); ++j) {
                            it.slots.push_back(str(rows->enum_item(j), "i"));
                            it.tileState[it.slots.back()] = static_cast<int>(num(rows->enum_item(j), "st"));
                        }
                    }
        if (it.k == "hudgrid")
            if (const wdl_json_element* rows = e->get_item_by_name("rows"))
                for (int r = 0; rows->enum_item(r); ++r) {
                    const wdl_json_element* cells = rows->enum_item(r)->get_item_by_name("cells");
                    for (int j = 0; cells && cells->enum_item(j); ++j) {
                        it.slots.push_back(std::to_string(r) + ":" + std::to_string(j));
                        it.tileState[it.slots.back()] = static_cast<int>(num(cells->enum_item(j), "st"));
                    }
                }
        if (it.k == "hudext")
            if (const wdl_json_element* cells = e->get_item_by_name("cells"))
                for (int j = 0; cells->enum_item(j); ++j) {
                    it.slots.push_back(str(cells->enum_item(j), "s"));
                    it.tileState[it.slots.back()] = str(cells->enum_item(j), "a") == "true" ? 3 : str(cells->enum_item(j), "b") == "true" ? 1 : 0;
                }
        if (it.k == "hudbanks")
            if (const wdl_json_element* banks = e->get_item_by_name("banks"))
                for (int j = 0; banks->enum_item(j); ++j) it.optionOff.push_back(false);
        if (it.k == "hudparams") {
            it.selSlot = str(e, "pick");
            if (const wdl_json_element* rows = e->get_item_by_name("rows"))
                for (int j = 0; rows->enum_item(j); ++j) it.slots.push_back(str(rows->enum_item(j), "p"));
        }
        if (it.k == "hudal")
            if (const wdl_json_element* rows = e->get_item_by_name("rows"))
                for (int j = 0; rows->enum_item(j); ++j) {
                    it.rowRemovable.push_back(str(rows->enum_item(j), "u") != "true");
                    it.cellOn.push_back(str(rows->enum_item(j), "on") == "true");
                }
        // A palette's colours are its entries, every one to choose.
        if (const wdl_json_element* cols = e->get_item_by_name("colors"))
            for (int j = 0; cols->enum_item(j); ++j) it.optionOff.push_back(false);
        out.push_back(it);
    }
    return out;
}

// A soft-key matrix of the Bindings pane (webui/softkeys.js draws it): what the
// state says of the UF8's sets and banks, or of the UF1's banks and keys.
struct Matrix {
    bool ok = false;
    int  set = 0, sets = 0;   // which of the two sets it shows, and how many there are
    struct Cell {
        std::string t;
        bool        here = false;
    };
    struct Row {
        int               n = 0;   // UF8: the set's number
        std::string       name;
        std::vector<Cell> cells;
    };
    std::vector<Row>         rows;
    std::vector<std::string> banks;   // UF1: the heads of the columns
    bool        renOn = false;
    int         renSet = 0, renBank = -1;
    std::string renText;
};
Matrix matrix(const Shell& sh, const std::string& id)
{
    Matrix m;
    const std::string text = uf8::webui::buildState(sh, "mac");
    wdl_json_parser p;
    wdl_json_element* root = p.parse(text.c_str(), static_cast<int>(text.size()));
    JsonTreeGuard guard{p, root};
    const wdl_json_element* data = root ? root->get_item_by_name("data") : nullptr;
    const wdl_json_element* form = data ? data->get_item_by_name("form") : nullptr;
    for (int i = 0; form && form->enum_item(i); ++i) {
        const wdl_json_element* e = form->enum_item(i);
        if (str(e, "id") != id) continue;
        m.ok  = true;
        m.set = static_cast<int>(num(e, "set"));
        if (const wdl_json_element* sets = e->get_item_by_name("sets"))
            while (sets->enum_item(m.sets)) ++m.sets;
        if (const wdl_json_element* banks = e->get_item_by_name("banks"))
            for (int b = 0; banks->enum_item(b); ++b) m.banks.push_back(str(banks->enum_item(b), "t"));
        if (const wdl_json_element* rows = e->get_item_by_name("rows"))
            for (int r = 0; rows->enum_item(r); ++r) {
                Matrix::Row row;
                row.n    = static_cast<int>(num(rows->enum_item(r), "n"));
                row.name = str(rows->enum_item(r), "name");
                if (const wdl_json_element* cells = rows->enum_item(r)->get_item_by_name("cells"))
                    for (int c = 0; cells->enum_item(c); ++c)
                        row.cells.push_back({str(cells->enum_item(c), "t"), str(cells->enum_item(c), "here") == "true"});
                m.rows.push_back(row);
            }
        if (const wdl_json_element* ren = e->get_item_by_name("ren")) {
            m.renOn   = str(ren, "on") == "true";
            m.renSet  = static_cast<int>(num(ren, "set"));
            m.renBank = static_cast<int>(num(ren, "bank"));
            m.renText = str(ren, "text");
        }
    }
    return m;
}

const Item* find(const std::vector<Item>& list, const std::string& id)
{
    for (const Item& it : list)
        if (it.id == id) return &it;
    return nullptr;
}

void fail(const std::string& pane, const std::string& id, const char* what)
{
    std::printf("  FAIL %s / %s: %s\n", pane.c_str(), id.c_str(), what);
    ++g_bad;
}

// Sends one text and hands back the pane's controls after it. The text is plain
// letters: the test builds the message by hand.
std::vector<Item> setText(Shell& sh, const std::string& pane, const std::string& id, const char* text)
{
    const std::string msg = std::string(R"({"t":"set","page":")") + pane + R"(","id":")" + id + R"(","v":")" + text + R"("})";
    g_sent = msg;
    uf8::webui::handleMessage(msg, sh);
    bool ok = false;
    std::vector<Item> now = controls(sh, &ok);
    if (!ok) fail(pane, id, "the state after this message is not a form the page can read");
    return now;
}

// Sends one value and hands back the pane's controls after it.
std::vector<Item> set(Shell& sh, const std::string& pane, const std::string& id, const char* t, double v, bool asBool)
{
    char msg[256];
    if (asBool) snprintf(msg, sizeof(msg), R"({"t":"%s","page":"%s","id":"%s","v":%s})", t, pane.c_str(), id.c_str(), v != 0 ? "true" : "false");
    else        snprintf(msg, sizeof(msg), R"({"t":"%s","page":"%s","id":"%s","v":%.9g})", t, pane.c_str(), id.c_str(), v);
    g_sent = msg;
    uf8::webui::handleMessage(msg, sh);
    bool ok = false;
    std::vector<Item> now = controls(sh, &ok);
    if (!ok) fail(pane, id, "the state after this message is not a form the page can read");
    return now;
}

bool about(double a, double b) { return std::fabs(a - b) < 1e-6; }

// Goes through every control of the pane as it stands in `sh`, and through what
// each one brings out: a switch its dependants, a list its entries, and every
// entry of a choice the controls that entry shows (a step's fields for each of
// the things a step can do). What comes out is gone through at once, while it
// is still there. `skip`: a control left alone (the tabs, which the caller
// turns). Hands back how many controls it went through.
// `seen`: controls gone through before, left alone now (only what an opening
// brought out is gone through).
int walkShown(Shell& sh, const std::string& pane, const std::string& skip, const std::set<std::string>* seen = nullptr)
{
    bool ok = false;
    std::set<std::string> known, twice;
    if (seen) known = *seen;
    // The menus of a learn drawing's controls that were gone through, by what is
    // in them (the ids without the control's name): a menu like one before is
    // opened and shut, not gone through again.
    std::set<std::string> menusDone;
    int count = 0;
    std::function<void(const std::string&)> visit;
    // What brings a control back that stands in a menu or a dialog, or that a
    // click in one brought out: the messages to send again, in their order.
    std::map<std::string, std::vector<std::string>> paths;
    // The controls of `list` not met before, each gone through now. `from`: the
    // control whose message brought them out ("" = none).
    auto learn = [&](const std::vector<Item>& list, const std::string& from = {}) {
        std::set<std::string>    inThisState;
        std::vector<std::string> fresh;
        const auto parent = paths.find(from);
        for (const Item& it : list) {
            if (!inThisState.insert(it.id).second && twice.insert(it.id).second)
                fail(pane, it.id, "two controls of the pane share this id");
            if (it.id == skip) continue;
            if (!known.insert(it.id).second) continue;
            fresh.push_back(it.id);
            if (from.empty() || (!it.inside && parent == paths.end())) continue;
            std::vector<std::string> how = parent != paths.end() ? parent->second : std::vector<std::string>();
            how.push_back(g_sent);
            paths[it.id] = how;
        }
        for (const std::string& id : fresh) visit(id);
    };
    visit = [&](const std::string& id) {
        std::vector<Item> list = controls(sh, &ok);
        const Item* p = find(list, id);
        if (!p) {
            // In a menu or a dialog that has closed since: open it again.
            const auto how = paths.find(id);
            if (how != paths.end()) {
                for (const std::string& msg : how->second) uf8::webui::handleMessage(msg, sh);
                list = controls(sh, &ok);
                p = find(list, id);
            }
            // Went with something set since, before its turn came: it is new again
            // when it shows again (a row's own tick, after another row was picked).
            if (!p) { known.erase(id); return; }
        }
        const Item it = *p;
        ++count;
        // WEBUI_PANES_LIST=1: every control as it is gone through, to see what a pane's walk reaches.
        if (std::getenv("WEBUI_PANES_LIST")) std::printf("    %s %s %s\n", pane.c_str(), it.k.c_str(), id.c_str());
        auto expect = [&](const std::vector<Item>& now, double want, const char* what) {
            const Item* q = find(now, id);
            if (q && !about(q->v, want)) {
                char line[160];
                snprintf(line, sizeof(line), "%s: set %.9g, the state says %.9g", what, want, q->v);
                fail(pane, id, line);
            }
        };
        if (it.k == "toggle" || it.k == "popup") {
            for (const bool want : {false, true}) {
                list = set(sh, pane, id, "set", want ? 1 : 0, true);
                const Item* q = find(list, id);
                if (q && q->on != want) fail(pane, id, want ? "switched on, the state says off" : "switched off, the state says on");
            }
            // A list that is folded out: its entries one by one, the list opened
            // anew for each, because picking one may fold it up again.
            if (it.k == "popup") {
                std::set<std::string> tried;
                for (;;) {
                    list = set(sh, pane, id, "set", 1, true);
                    std::string entry;
                    for (const Item& m : list)
                        if (m.id != skip && !known.count(m.id) && !tried.count(m.id)) { entry = m.id; break; }
                    if (entry.empty()) break;
                    tried.insert(entry);
                    known.insert(entry);
                    visit(entry);
                }
            }
        } else if (it.k == "radio" || it.k == "combo" || it.k == "palette" || it.k == "fxlseg") {
            for (size_t i = 0; i < it.optionOff.size(); ++i) {
                if (it.optionOff[i]) continue;
                list = set(sh, pane, id, "set", static_cast<double>(i), false);
                expect(list, static_cast<double>(i), "entry");
                learn(list, id);   // what this entry shows, while it is chosen
            }
            const size_t was = static_cast<size_t>(it.v);
            if (was < it.optionOff.size() && !it.optionOff[was]) list = set(sh, pane, id, "set", it.v, false);
        } else if (it.k == "slider") {
            list = set(sh, pane, id, "set", it.lo, false);
            expect(list, it.lo, "lower end");
            list = set(sh, pane, id, "set", it.hi, false);
            expect(list, it.hi, "upper end");
            list = set(sh, pane, id, "set", it.v, false);
        } else if (it.k == "number") {
            list = set(sh, pane, id, "set", it.v, false);
            expect(list, it.v, "the value as shown");
        } else if (it.k == "stepper") {
            list = set(sh, pane, id, "set", it.v + it.step, false);
            expect(list, it.v + it.step, "one step up");
            list = set(sh, pane, id, "set", it.v, false);
            expect(list, it.v, "back");
        } else if (it.k == "color") {
            list = set(sh, pane, id, "set", 0x123456, false);
            expect(list, 0x123456, "colour");
            list = set(sh, pane, id, "set", it.v, false);
        } else if (it.k == "input" || it.k == "fxltext") {
            // As much of it as the field takes.
            std::string typed = "Typed Name";
            if (it.maxLen > 0 && static_cast<int>(typed.size()) > it.maxLen) typed.resize(static_cast<size_t>(it.maxLen));
            list = setText(sh, pane, id, typed.c_str());
            const Item* q = find(list, id);
            if (it.secret) {
                // ⛔ A password must not come back to the page, only that one is set.
                if (q && !q->text.empty()) fail(pane, id, "a password is in the state the page gets");
                if (q && !q->has) fail(pane, id, "typed a password, the state says none is set");
                list = setText(sh, pane, id, "");
                q = find(list, id);
                if (q && q->has) fail(pane, id, "emptied the password, the state says one is set");
            } else {
                if (q && q->text != typed) fail(pane, id, "typed a text, the state says another");
                list = setText(sh, pane, id, it.text.c_str());
            }
        } else if (it.k == "surface") {
            // A device's drawing: every control of it can be picked, and the one
            // picked is the one the state then marks. What a pick shows (its
            // editor) is gone through while it is picked.
            for (const std::string& slot : it.slots) {
                if (it.lockedSlots.count(slot)) continue;
                list = setText(sh, pane, id, slot.c_str());
                const Item* q = find(list, id);
                if (q && q->selSlot != slot) fail(pane, id, ("picked " + slot + ", the state marks " + q->selSlot).c_str());
                learn(list, id);
                // Its menu: a right click opens it, and every entry is gone
                // through, the menu opened anew for each (a pick closes it).
                std::set<std::string> tried;
                for (;;) {
                    list = setText(sh, pane, id, ("ctx:" + slot).c_str());
                    std::string entry;
                    for (const Item& m : list)
                        if (m.k == "choice" && !known.count(m.id) && !tried.count(m.id)) { entry = m.id; break; }
                    if (entry.empty()) break;
                    tried.insert(entry);
                    known.insert(entry);
                    visit(entry);
                }
                // What the menu left open is closed again.
                for (const Item& m : controls(sh, &ok))
                    if (m.k == "ctx" && m.on) set(sh, pane, m.id, "set", 0, true);
            }
            // A control that can be picked up, dropped on each other one of its
            // family: the state stays readable, and the target is the one picked.
            for (const Item::Drag& a : it.drags) {
                if (!a.from) continue;
                for (const Item::Drag& b : it.drags) {
                    if (b.slot == a.slot || b.fam != a.fam) continue;
                    list = setText(sh, pane, id, ("drop:" + a.slot + ":" + b.slot + ":").c_str());
                    const Item* q = find(list, id);
                    if (q && q->selSlot != b.slot) fail(pane, id, ("dropped " + a.slot + " on " + b.slot + ", the state marks " + q->selSlot).c_str());
                }
            }
            // A drop outside a family does nothing.
            if (it.drags.size() > 1 && !it.selSlot.empty()) {
                list = setText(sh, pane, id, it.selSlot.c_str());
                for (const std::string& slot : it.slots) {
                    bool drags = false;
                    for (const Item::Drag& d : it.drags) drags = drags || d.slot == slot;
                    if (drags || it.lockedSlots.count(slot) || slot == it.selSlot) continue;
                    list = setText(sh, pane, id, ("drop:" + it.drags.front().slot + ":" + slot + ":").c_str());
                    const Item* q = find(list, id);
                    if (q && q->selSlot != it.selSlot) fail(pane, id, ("a drop on " + slot + ", which takes none, moved the pick").c_str());
                    break;
                }
            }
        } else if (it.k == "keycapture") {
            // A row records a key: the key the page hands over ends the recording.
            list = setText(sh, pane, id, "a\\nKeyA\\ncs");
            if (find(list, id)) fail(pane, id, "a key was handed over, the pane still records");
        } else if (it.k == "cells") {
            // A row of cells: each can be picked, and the one picked is the one
            // the state then marks. What a pick shows is gone through while it is.
            for (size_t i = 0; i < it.cellOn.size(); ++i) {
                list = set(sh, pane, id, "act", static_cast<double>(i), false);
                const Item* q = find(list, id);
                if (q && (i >= q->cellOn.size() || !q->cellOn[i])) fail(pane, id, "picked a cell, the state marks another");
                learn(list);
            }
        } else if (it.k == "ctx") {
            // A menu: what opens it goes through its entries (the surface's right
            // click above). Closing it from the page must leave it closed.
            list = set(sh, pane, id, "set", 0, true);
            const Item* q = find(list, id);
            if (q && q->on) fail(pane, id, "closed the menu, the state says it is open");
        } else if (it.k == "dialog") {
            // Opened and closed by buttons, which are gone through as they appear.
        } else if (it.k == "button" || it.k == "choice" || it.k == "link" || it.k == "confirm" || it.k == "fxlbtn") {
            list = set(sh, pane, id, "act", 0, false);
        } else if (it.k == "fxlpicker") {
            // The installed plug-ins: each can be picked, and the one picked is
            // the one the state then marks.
            for (const std::string& index : it.slots) {
                list = setText(sh, pane, id, index.c_str());
                const Item* q = find(list, id);
                if (q && q->selSlot != index) fail(pane, id, ("picked plug-in " + index + ", the state marks " + q->selSlot).c_str());
            }
        } else if (it.k == "fxlparams") {
            // The parameter list: a click on a row is taken, whatever it does
            // (it binds only while a control listens).
            for (size_t i = 0; i < it.slots.size() && i < 4; ++i) list = setText(sh, pane, id, it.slots[i].c_str());
        } else if (it.k == "dialog" || it.k == "fxlrow" || it.k == "note") {
            // Nothing to press: a dialog's frame, a table row's mark, a line that explains.
        } else if (it.k == "fxlsurface") {
            // A device's drawing in learn mode. A click on a control that takes
            // a parameter arms it, a second one disarms it.
            auto stateOf = [&](const std::vector<Item>& now, const std::string& slot) {
                const Item* q = find(now, id);
                const auto  at = q ? q->tileState.find(slot) : std::map<std::string, int>::const_iterator();
                return (q && at != q->tileState.end()) ? at->second : -1;
            };
            // A parameter of the list, if it has any.
            std::string param;
            for (const Item& m : list)
                if (m.k == "fxlparams" && !m.slots.empty()) param = m.slots.front();
            for (const std::string& slot : it.slots) {
                if (it.takesParam.count(slot)) {
                    list = setText(sh, pane, id, slot.c_str());
                    if (stateOf(list, slot) != 3) fail(pane, id, ("clicked " + slot + ", the state does not say it listens").c_str());
                    list = setText(sh, pane, id, slot.c_str());
                    if (stateOf(list, slot) == 3) fail(pane, id, ("clicked " + slot + " again, it still listens").c_str());
                    // A parameter of the list dropped on it binds it (the UF8's two
                    // bank keys take the drop and keep nothing).
                    if (!param.empty()) {
                        list = setText(sh, pane, id, ("param:" + param + ":" + slot).c_str());
                        if (slot.rfind("bank_", 0) != 0 && stateOf(list, slot) != 1)
                            fail(pane, id, ("dropped a parameter on " + slot + ", the state does not say it is bound").c_str());
                    }
                } else {
                    // A soft-key shows its bank, a colour bar opens its colours.
                    list = setText(sh, pane, id, slot.c_str());
                }
                learn(list);
                // Its menu: a right click opens it, and everything in it is gone
                // through, the menu opened anew for each (a pick closes it).
                std::set<std::string> tried;
                for (bool first = true;; first = false) {
                    list = setText(sh, pane, id, ("ctx:" + slot).c_str());
                    if (first) {
                        std::string shape;
                        for (const Item& m : list) {
                            const size_t at = m.id.find(":" + slot + ":");
                            if (at != std::string::npos) shape += m.k + m.id.substr(at + slot.size() + 1) + "|";
                        }
                        if (!shape.empty() && !menusDone.insert(shape).second) break;
                    }
                    std::string entry;
                    for (const Item& m : list)
                        if (!known.count(m.id) && !tried.count(m.id)) { entry = m.id; break; }
                    if (entry.empty()) break;
                    tried.insert(entry);
                    known.insert(entry);
                    visit(entry);
                }
                for (const Item& m : controls(sh, &ok))
                    if (m.k == "ctx" && m.on) set(sh, pane, m.id, "set", 0, true);
            }
            // A control that can be picked up, dropped on each other one of its
            // family: the two swap, so the target is bound afterwards.
            list = controls(sh, &ok);
            const Item* now = find(list, id);
            const std::vector<Item::Drag> drags = now ? now->drags : it.drags;
            int dropped = 0;
            for (const Item::Drag& a : drags) {
                if (!a.from || dropped >= 6) continue;
                for (const Item::Drag& b : drags) {
                    if (b.slot == a.slot || b.fam != a.fam || dropped >= 6) continue;
                    setText(sh, pane, id, ("grab:" + a.slot).c_str());
                    list = setText(sh, pane, id, ("drop:" + b.slot + ":").c_str());
                    if (stateOf(list, b.slot) != 1) fail(pane, id, ("dropped " + a.slot + " on " + b.slot + ", the state does not say it is bound").c_str());
                    setText(sh, pane, id, ("grab:" + b.slot).c_str());
                    list = setText(sh, pane, id, ("drop:" + a.slot + ":m").c_str());   // and copied back
                    if (stateOf(list, a.slot) != 1) fail(pane, id, ("copied " + b.slot + " onto " + a.slot + ", the state does not say it is bound").c_str());
                    ++dropped;
                    break;
                }
            }
            // A rest on a switch without a drag under way opens nothing.
            list = setText(sh, pane, id, "dwell:layer:2");
        } else if (it.k == "fxlsteps") {
            // A step list: a tick out and in again, the first line dropped on the
            // second, and a line that can go taken away.
            const size_t n = it.rowRemovable.size();
            for (size_t i = 0; i < n; ++i) {
                setText(sh, pane, id, ("t:" + std::to_string(i) + ":0").c_str());
                list = setText(sh, pane, id, ("t:" + std::to_string(i) + ":1").c_str());
            }
            if (n >= 2) list = setText(sh, pane, id, "m:0:1");
            for (size_t i = 0; i < n; ++i) {
                const std::vector<Item> before = controls(sh, &ok);
                const Item* q = find(before, id);
                if (!q || i >= q->rowRemovable.size() || !q->rowRemovable[i]) continue;
                list = setText(sh, pane, id, ("x:" + std::to_string(i)).c_str());
                const Item* after = find(list, id);
                if (after && after->rowRemovable.size() != q->rowRemovable.size() - 1) fail(pane, id, "removed a step, the list is as long as before");
                break;
            }
        } else if (it.k == "fxlcurve") {
            // The curve's canvas: a point set, moved and taken away again.
            list = setText(sh, pane, id, "a:0.3:0.4");
            const Item* q = find(list, id);
            if (q && q->points != it.points + 1) fail(pane, id, "set a point, the curve has as many as before");
            list = setText(sh, pane, id, "m:0:0.6:0.5");
            list = setText(sh, pane, id, "r:0");
            q = find(list, id);
            if (q && q->points != it.points) fail(pane, id, "took the point away, the curve does not have as many as before");
        } else if (it.k == "fxlswatches") {
            // A key's colours: any of them can be picked.
            if (!it.optionOff.empty()) list = set(sh, pane, id, "act", 0, false);
        } else if (it.k == "fxlkeys") {
            // The page's keys: a field takes and gives back the keyboard, Enter, ESC.
            setText(sh, pane, id, "busy:1");
            setText(sh, pane, id, "busy:0");
            setText(sh, pane, id, "enter");
            list = setText(sh, pane, id, "esc");
        } else if (it.k == "skmatrix" || it.k == "u1matrix") {
            // A soft-key matrix: the two sets, a name typed where a bank stands,
            // a drop, the menu of a bank, and every cell. What each brings out
            // is gone through while it is there.
            const bool uf1 = it.k == "u1matrix";
            auto say = [&](const std::string& what) { list = setText(sh, pane, id, what.c_str()); };
            const Matrix first = matrix(sh, id);
            if (!first.ok || first.rows.empty() || first.sets < 2) {
                fail(pane, id, "a matrix without rows or without its two sets");
                return;
            }
            for (int i = 0; i < first.sets; ++i) {
                say("mod:" + std::to_string(i));
                if (matrix(sh, id).set != i) fail(pane, id, "picked a set, the state shows the other");
                learn(list, id);
            }
            say("mod:0");
            // First what needs the banks as the stand-ins fill them: further down
            // every key is gone through, "Clear whole key" included.
            if (matrix(sh, id).ok) {
                // A name typed where the bank stands: Escape leaves it, Enter keeps it.
                const std::string begin = uf1 ? "ren:2" : "ren:" + std::to_string(first.rows[0].n) + ":2";
                say(begin);
                Matrix now = matrix(sh, id);
                const std::string was = now.renText;
                if (!now.renOn || now.renBank != 2) fail(pane, id, "asked for a bank's name field, the state has none");
                if (uf1) say("rentype:Typed");
                say("renesc");
                if (matrix(sh, id).renOn) fail(pane, id, "Escape, and the name field is still there");
                say(begin);
                say("renok:Typed Name");
                now = matrix(sh, id);
                const std::string shown = uf1 ? (now.banks.size() > 2 ? now.banks[2] : std::string())
                                              : (!now.rows.empty() && now.rows[0].cells.size() > 2 ? now.rows[0].cells[2].t : std::string());
                if (now.renOn || shown.find("Typed Name") == std::string::npos) fail(pane, id, "named a bank, the state does not show the name");
                say(begin);
                say("renok:" + was);
                // Something dropped on something else, and back: the state stays one the page can read.
                if (uf1) {
                    for (const char* drop : {"dropbank:0:1:", "dropbank:1:0:", "dropkey:0:1:1:2:m", "dropkey:1:2:0:1:"}) say(drop);
                } else if (first.rows.size() > 1) {
                    const std::string a = std::to_string(first.rows[0].n), b = std::to_string(first.rows[1].n);
                    for (const std::string& drop : {"dropbank:" + a + ":1:" + b + ":3:", "dropbank:" + b + ":3:" + a + ":1:",
                                                    "dropset:" + a + ":" + b + ":m", "dropset:" + b + ":" + a + ":"})
                        say(drop);
                }
                // The menu of a bank that holds something: a right click opens it.
                for (const std::string& ctx : uf1 ? std::vector<std::string>{"ctx:0:-1", "ctx:0:1"}
                                                  : std::vector<std::string>{"ctx:" + std::to_string(first.rows[0].n) + ":1"}) {
                    say(ctx);
                    bool open = false;
                    for (const Item& x : list) open = open || (x.k == "ctx" && x.on);
                    if (!open) fail(pane, id, "a right click on a bank, and no menu is open");
                    learn(list, id);
                }
            }
            for (size_t r = 0; r < first.rows.size(); ++r) {
                const Matrix::Row& row = first.rows[r];
                if (!uf1) {
                    // The set's name, typed into its row.
                    say("set:" + std::to_string(row.n) + ":Typed Name");
                    const Matrix now = matrix(sh, id);
                    if (r >= now.rows.size() || now.rows[r].name != "Typed Name") fail(pane, id, "typed a set's name, the state says another");
                    say("set:" + std::to_string(row.n) + ":" + row.name);
                }
                for (size_t c = 0; c < row.cells.size(); ++c) {
                    // UF8: the set's number and the bank. UF1: the bank and the key.
                    say("pick:" + (uf1 ? std::to_string(c) + ":" + std::to_string(r) : std::to_string(row.n) + ":" + std::to_string(c)));
                    const Matrix now = matrix(sh, id);
                    if (now.ok && (r >= now.rows.size() || c >= now.rows[r].cells.size() || !now.rows[r].cells[c].here))
                        fail(pane, id, "clicked a cell, the state does not mark it");
                    learn(list, id);
                }
            }
        } else if (it.k == "ctx" || it.k == "dialog" || it.k == "seg7") {
            // A menu and a dialog are opened by what stands before them and gone
            // through entry by entry; the time field's cells only show.
        } else if (it.k == "hudlook" || it.k == "hudbadge" || it.k == "hudbanner" || it.k == "hudtabs") {
            // The Learn-HUD: what only shows, and its tabs, which hudPane turns.
        } else if (it.k == "hudpart") {
            // A part of the HUD's window. Its body takes a click beside the
            // controls and a right click, which opens the body's menu: what is
            // in it is gone through as it appears.
            if (id == "part_body") {
                setText(sh, pane, id, "bg");
                list = setText(sh, pane, id, "ctx");
                bool open = false;
                for (const Item& x : list) open = open || (x.k == "ctx" && x.on);
                if (!open) fail(pane, id, "a right click beside the controls, and no menu is open");
            }
        } else if (it.k == "hudfield") {
            // A field that is clicked: its dialog opens, and is gone through.
            list = set(sh, pane, id, "act", 0, false);
        } else if (it.k == "hudlist" || it.k == "hudgrid" || it.k == "hudext") {
            // Rows and cells that are learned onto: a click and it listens, a
            // second one and it does not; a right click opens its menu, and
            // everything in it is gone through, the menu opened anew for each.
            auto stateOf = [&](const std::vector<Item>& now, const std::string& slot) {
                const Item* q = find(now, id);
                const auto  at = q ? q->tileState.find(slot) : std::map<std::string, int>::const_iterator();
                return (q && at != q->tileState.end()) ? at->second : -1;
            };
            for (const std::string& slot : it.slots) {
                list = setText(sh, pane, id, slot.c_str());
                if (stateOf(list, slot) != 3) fail(pane, id, ("clicked " + slot + ", the state does not say it listens").c_str());
                list = setText(sh, pane, id, slot.c_str());
                if (stateOf(list, slot) == 3) fail(pane, id, ("clicked " + slot + " again, it still listens").c_str());
                std::set<std::string> tried;
                for (;;) {
                    list = setText(sh, pane, id, ("ctx:" + slot).c_str());
                    bool open = false;
                    for (const Item& x : list) open = open || (x.k == "ctx" && x.on);
                    if (!open) { fail(pane, id, ("a right click on " + slot + ", and no menu is open").c_str()); break; }
                    std::string entry;
                    for (const Item& m : list)
                        if (!known.count(m.id) && !tried.count(m.id)) { entry = m.id; break; }
                    if (entry.empty()) break;
                    tried.insert(entry);
                    known.insert(entry);
                    visit(entry);
                }
                for (const Item& m : controls(sh, &ok))
                    if (m.k == "ctx" && m.on) set(sh, pane, m.id, "set", 0, true);
            }
        } else if (it.k == "hudbanks") {
            // The V-Pot banks: each can be shown, and has a menu.
            for (size_t i = 0; i < it.optionOff.size(); ++i) {
                list = setText(sh, pane, id, std::to_string(i).c_str());
                expect(list, static_cast<double>(i), "bank");
                list = setText(sh, pane, id, ("ctx:" + std::to_string(i)).c_str());
                learn(list, id);
            }
            list = setText(sh, pane, id, std::to_string(static_cast<int>(it.v)).c_str());
        } else if (it.k == "hudparams") {
            // The drawer's parameters: a click picks one, a second one lets it go.
            if (!it.slots.empty()) {
                list = setText(sh, pane, id, it.slots.front().c_str());
                const Item* q = find(list, id);
                if (q && q->selSlot != it.slots.front()) fail(pane, id, "picked a parameter, the state marks another");
                list = setText(sh, pane, id, it.slots.front().c_str());
                q = find(list, id);
                if (q && q->selSlot == it.slots.front()) fail(pane, id, "clicked the picked parameter, it is still picked");
            }
        } else if (it.k == "hudal") {
            // AutoLearn's rows: a click ticks one that can be ticked, a second one unticks it.
            for (size_t i = 0; i < it.rowRemovable.size(); ++i) {
                list = set(sh, pane, id, "act", static_cast<double>(i), false);
                const Item* q = find(list, id);
                const bool on = q && i < q->cellOn.size() && q->cellOn[i];
                if (on != it.rowRemovable[i]) fail(pane, id, it.rowRemovable[i] ? "ticked a proposal, the state does not show the tick"
                                                                              : "a row that matched nothing took a tick");
                list = set(sh, pane, id, "act", static_cast<double>(i), false);
            }
        } else {
            fail(pane, id, "a kind of control this test does not know");
        }
        learn(list, id);
    };
    learn(controls(sh, &ok));
    return count;
}

// A pane: as it opens, or tab by tab where it has tabs. -1: not a list of controls.
int walk(const std::string& pane)
{
    Shell sh;
    sh.page = pane;
    bool ok = false;
    const std::vector<Item> first = controls(sh, &ok);
    if (!ok) return -1;   // About
    const Item* tabs = nullptr;
    for (const Item& it : first)
        if (it.k == "tabs") tabs = &it;
    if (!tabs) return walkShown(sh, pane, "");

    const Item t = *tabs;
    int total = 0, opened = 0;
    for (size_t i = 0; i < t.optionOff.size(); ++i) {
        if (t.optionOff[i]) continue;
        const std::vector<Item> now = set(sh, pane, t.id, "set", static_cast<double>(i), false);
        const Item* q = find(now, t.id);
        if (!q || !about(q->v, static_cast<double>(i))) fail(pane, t.id, "opened a tab, the state shows another");
        const int n = walkShown(sh, pane, t.id);
        if (n == 0) fail(pane, t.id, "a tab without a control");
        total += n;
        ++opened;
    }
    if (opened == 0) fail(pane, t.id, "no tab can be opened");
    return total;
}

// The Manual pane: chapters, a chosen chapter with a body, and its search.
void manualPane()
{
    Shell sh;
    sh.page = "manual";
    struct Seen {
        bool   ok = false;
        int    toc = 0, body = 0, firstChapter = -1, secondChapter = -1;
        double scrollGen = 0;
        bool   searching = false;
    };
    auto look = [&] {
        Seen out;
        const std::string text = uf8::webui::buildState(sh, "mac");
        wdl_json_parser p;
        wdl_json_element* root = p.parse(text.c_str(), static_cast<int>(text.size()));
        JsonTreeGuard guard{p, root};
        const wdl_json_element* data = root ? root->get_item_by_name("data") : nullptr;
        const wdl_json_element* toc  = data ? data->get_item_by_name("toc") : nullptr;
        const wdl_json_element* body = data ? data->get_item_by_name("body") : nullptr;
        if (!toc || !body) return out;
        out.ok = true;
        for (int i = 0; toc->enum_item(i); ++i) {
            ++out.toc;
            if (i == 0) out.firstChapter = static_cast<int>(num(toc->enum_item(i), "chapter"));
            if (i == 1) out.secondChapter = static_cast<int>(num(toc->enum_item(i), "chapter"));
        }
        for (int i = 0; body->enum_item(i); ++i) ++out.body;
        out.scrollGen = num(data, "scrollGen");
        out.searching = str(data, "searching") == "true";
        return out;
    };
    auto say = [&](const char* id, const char* v) {
        const std::string msg = std::string(R"({"t":"act","page":"manual","id":")") + id + R"(","v":")" + v + R"("})";
        uf8::webui::handleMessage(msg, sh);
    };
    const Seen first = look();
    if (!first.ok) { fail("manual", "state", "the state is not one the page can read"); return; }
    if (first.toc < 2) fail("manual", "toc", "fewer than two chapters");
    if (first.body == 0) fail("manual", "body", "the chosen chapter has no blocks");
    say("chapter", "1");
    const Seen second = look();
    if (!second.ok || second.body == 0) fail("manual", "chapter", "the second chapter has no blocks");
    if (second.scrollGen == first.scrollGen) fail("manual", "chapter", "choosing a chapter asks for no scroll");
    // A word that is in the manual, and one that is not.
    say("search", "soft key");
    const Seen hits = look();
    if (!hits.ok || !hits.searching || hits.toc == 0) fail("manual", "search", "\"soft key\" finds no chapter");
    if (hits.toc >= first.toc) fail("manual", "search", "a search lists every chapter");
    say("search", "zzzqqqxxx");
    const Seen none = look();
    if (!none.ok || none.toc != 0) fail("manual", "search", "a word that is not in the manual finds a chapter");
    say("search", "");
    const Seen back = look();
    if (!back.ok || back.toc != first.toc) fail("manual", "search", "an emptied search does not list the chapters again");
    std::printf("manual: %d chapters, search and chapter choice checked\n", first.toc);
}

// The FX Learn pane beyond its first state: the stand-ins' other starts
// (tools/webui_demo_stubs_fxlearn.cpp) and every dialog, each opened the way
// its button opens it and gone through.
void fxLearnPane()
{
    const std::string pane = "fxlearn";
    // The control `id` of the pane as it stands, null if there is none.
    auto look = [&](Shell& sh, std::vector<Item>& list, const char* id) -> const Item* {
        bool ok = false;
        list = controls(sh, &ok);
        if (!ok) fail(pane, id, "the state is not a form the page can read");
        return find(list, id);
    };
    std::vector<Item> list;

    // The welcome view: no map, so no control of a map's editor.
    {
        SetExtState("rea_sixty", "fxl_demo", "welcome", false);
        Shell sh;
        sh.page = pane;
        if (!look(sh, list, "importmap")) fail(pane, "importmap", "the welcome view has no \"Import map\"");
        for (const Item& it : list)
            if (it.id.rfind("m:", 0) == 0) fail(pane, it.id, "the welcome view names a control of a map's editor");
        if (walkShown(sh, pane, "") == 0) fail(pane, "welcome", "the welcome view has no control");
    }
    // A map edited from its snapshot, one with nothing to list, and a control that listens.
    for (const char* start : {"nolive", "cold", "listen", "editor"}) {
        SetExtState("rea_sixty", "fxl_demo", start, false);
        Shell sh;
        sh.page = pane;
        bool ok = false;
        controls(sh, &ok);
        if (std::string(start) == "listen") {
            // A click on a free row binds it while a control listens: the row then says where.
            const std::string text = uf8::webui::buildState(sh, "mac");
            if (text.find("Listening for:") == std::string::npos) fail(pane, "params", "a control listens, the list's state line does not say so");
            std::vector<Item> now = controls(sh, &ok);
            std::string paramsId;
            for (const Item& it : now)
                if (it.k == "fxlparams") paramsId = it.id;
            if (paramsId.empty()) fail(pane, "params", "no parameter list");
            else {
                setText(sh, pane, paramsId, "0");
                const std::string after = uf8::webui::buildState(sh, "mac");
                if (after.find("Listening for:") != std::string::npos) fail(pane, paramsId, "a free row was clicked, the control still listens");
            }
        }
        if (walkShown(sh, pane, "") == 0) fail(pane, start, "a start of the pane without a control");
    }
    // Every dialog: open, its frame says so, and what is in it is gone through.
    struct Dlg {
        const char* open;    // ExtState rea_sixty / debug_fxl_dialog
        const char* frame;   // the dialog's id
        const char* inside;  // a control that is only there while it is open
    };
    static const Dlg kDialogs[] = {
        {"new", "dlg_new", "new_ok"},           {"delete", "dlg_delete", "del_ok"},       {"share", "dlg_share", "share_ok"},
        {"clash", "dlg_clash", "clash_ok"},     {"gr", "dlg_gr", "gr_close"},             {"alsetup", "dlg_alsetup", "als_run"},
        {"alpreview", "dlg_alpreview", "al_apply"},
    };
    for (const Dlg& d : kDialogs) {
        // From the editor on the first map, with no dialog left open by the walk before.
        SetExtState("rea_sixty", "fxl_demo", "editor", false);
        SetExtState("rea_sixty", "debug_fxl_dialog", "none", false);
        Shell sh;
        sh.page = pane;
        if (look(sh, list, d.inside)) {
            fail(pane, d.inside, "a dialog's control is named while the dialog is closed");
            continue;
        }
        SetExtState("rea_sixty", "debug_fxl_dialog", d.open, false);
        const Item* frame = look(sh, list, d.frame);
        if (!frame || !frame->on) fail(pane, d.frame, "asked to open, the dialog's frame says closed");
        if (!find(list, d.inside)) fail(pane, d.inside, "the open dialog does not name its controls");
        int open = 0;
        for (const Item& it : list)
            if (it.k == "dialog" && it.on) ++open;
        if (open != 1) fail(pane, d.frame, "not exactly one dialog is open");
        walkShown(sh, pane, "");
    }
    SetExtState("rea_sixty", "debug_fxl_dialog", "none", false);

    // The surface views: each device, and each menu and dialog on its controls,
    // opened once the way a click opens it and gone through.
    struct Open {
        const char* start;    // ExtState rea_sixty / fxl_demo
        const char* open;     // ExtState rea_sixty / debug_fxl_surface
        const char* kind;     // what is open then: a "ctx" menu or a "dialog"
        const char* inside;   // the end of the id of a control that is in it
    };
    static const Open kOpens[] = {
        {"editor", "none", "", "layer"},
        {"uf8", "none", "", "fbank"},
        {"uf1", "none", "", "page"},
        {"editor", "menu:cs_26", "ctx", ":cs_26:advanced"},       {"editor", "menu:cs_33", "ctx", ":cs_33:steps"},
        {"editor", "curve:cs_26", "dialog", "curve:canvas"},      {"editor", "feelname:cs_26", "ctx", "feelnametext"},
        {"editor", "unbind", "dialog", "unbind_ok"},              {"editor", "listen:cs_9", "", "surf"},
        {"uf8", "menu:tsk_1", "ctx", ":tsk_1:clearvpot"},         {"uf8", "menu:vpot_3", "ctx", ":vpot_3:steps"},
        {"uf8", "menu:cut_2", "ctx", ":cut_2:colour"},            {"uf8", "menu:fader_1", "ctx", ":fader_1:label"},
        {"uf8", "bar:bar_1", "ctx", "bar_1:pick"},                {"uf8", "menu:bar_2", "ctx", ":bar_2:fillall"},
        {"uf8", "fillall", "ctx", "fillallpick"},                 {"uf8", "unbind", "dialog", "unbind_ok"},
        {"uf1", "menu:sk_2", "ctx", ":sk_2:action"},              {"uf1", "menu:vp_1", "ctx", ":vp_1:travel"},
        {"uf1", "curve:vp_1", "dialog", "curve:canvas"},          {"uf1", "unbind", "dialog", "unbind_ok"},
    };
    auto endsWith = [](const std::string& text, const std::string& end) {
        return text.size() >= end.size() && text.compare(text.size() - end.size(), end.size(), end) == 0;
    };
    for (const Open& o : kOpens) {
        SetExtState("rea_sixty", "fxl_demo", o.start, false);
        SetExtState("rea_sixty", "debug_fxl_surface", "none", false);
        Shell sh;
        sh.page = pane;
        bool ok = false;
        // What is there before the opening has been gone through (the pane's
        // own walk, the starts above): only what it brings out is, here.
        std::set<std::string> before;
        for (const Item& it : controls(sh, &ok)) before.insert(it.id);
        SetExtState("rea_sixty", "debug_fxl_surface", o.open, false);
        const std::vector<Item> now = controls(sh, &ok);
        const std::string       what = std::string(o.start) + " " + o.open;
        bool inside = false;
        int  open = 0;
        for (const Item& it : now) {
            inside = inside || endsWith(it.id, o.inside);
            if (it.k == o.kind && it.on) ++open;
        }
        if (!inside) fail(pane, what, (std::string("opened, no control ends in ") + o.inside).c_str());
        if (*o.kind && open != 1) fail(pane, what, "not exactly one of its kind is open");
        if (std::string(o.open).rfind("listen:", 0) == 0 && uf8::webui::buildState(sh, "mac").find("Listening for:") == std::string::npos)
            fail(pane, what, "a control was clicked, the list's state line does not say it listens");
        if (*o.kind && walkShown(sh, pane, "", &before) == 0) fail(pane, what, "the opening brought nothing out to go through");
    }
    // Each device's view once in full: every control of the drawing, the rows
    // around it, and one menu of each make.
    for (const char* start : {"uf8", "uf1"}) {
        SetExtState("rea_sixty", "fxl_demo", start, false);
        SetExtState("rea_sixty", "debug_fxl_surface", "none", false);
        Shell sh;
        sh.page = pane;
        if (walkShown(sh, pane, "") == 0) fail(pane, start, "a start of the pane without a control");
    }
    SetExtState("rea_sixty", "debug_fxl_surface", "none", false);
    std::printf("fxlearn: the welcome view, four starts, %d dialogs and %d openings of the surface views checked\n",
                static_cast<int>(sizeof(kDialogs) / sizeof(kDialogs[0])), static_cast<int>(sizeof(kOpens) / sizeof(kOpens[0])));
}

// The Learn-HUD's page: every tab in both views with the drawer and the EXT
// FUNCS strip open, every other start of its stand-ins, and what the walk does
// not hold a control to by itself: a parameter picked and then bound, the
// banner that goes with each state, AutoLearn's Apply, the dialogs.
void hudPane()
{
    const std::string pane = "hud";
    g_formKey = "hud";
    Shell sh;
    sh.hud = true;
    auto ext = [](const char* key, const char* value) { SetExtState("rea_sixty", key, value, false); };
    bool ok = false;
    std::vector<Item> list;
    // The control `id` as the page stands.
    auto look = [&](const char* id) -> const Item* {
        list = controls(sh, &ok);
        if (!ok) fail(pane, id, "the state is not a form the page can read");
        return find(list, id);
    };
    // Whether the state the page gets says `text` anywhere.
    auto says = [&](const char* text) { return uf8::webui::buildState(sh, "mac").find(text) != std::string::npos; };
    // Another start, on `tab`, with everything shut.
    auto start = [&](const char* demo, const char* tab, const char* view) {
        ext("hud_demo", demo);
        ext("hud_imgui_view", view);
        for (const char* key : {"hud_imgui_params", "hud_imgui_al", "hud_imgui_ext", "hud_touch_learn"}) ext(key, "0");
        ext("debug_hud", (std::string("none,tab:") + tab).c_str());
        look("tabs");
    };

    // Every tab, as a list and as the device's drawing, with the drawer and the strip open.
    int total = 0, walks = 0;
    for (const char* view : {"list", "mockup"}) {
        for (const char* tab : {"cs", "bc", "uf8", "uf1"}) {
            start("mapped", tab, view);
            ext("hud_imgui_params", "1");
            ext("hud_imgui_ext", "1");
            const Item* tabs = look("tabs");
            if (!tabs || tabs->optionOff.size() != 4) fail(pane, "tabs", "a mapped plug-in on every device, and not four tabs");
            const int n = walkShown(sh, pane, "tabs");
            if (n == 0) fail(pane, tab, "a tab without a control");
            total += n;
            ++walks;
        }
    }
    // The other starts: no map, no plug-in, a factory strip on the UF1, a
    // control listening on every device, a modifier layer held.
    for (const char* demo : {"unmapped", "noplugin", "factory", "listen", "option"}) {
        for (const char* tab : {"cs", "uf8", "uf1"}) {
            start(demo, tab, "mockup");
            ext("hud_imgui_al", "1");
            ext("hud_imgui_params", "1");
            total += walkShown(sh, pane, "tabs");
            ++walks;
        }
    }

    // The tabs themselves: each one opens, and the state then shows it.
    start("mapped", "cs", "list");
    for (int i = 0; i < 4; ++i) {
        list = set(sh, pane, "tabs", "set", i, false);
        const Item* q = find(list, "tabs");
        if (!q || !about(q->v, i)) fail(pane, "tabs", "opened a tab, the state shows another");
    }
    // ⛔ The unmapped plug-in is the target: the banner offers to map it, the
    // drawer lists ITS parameters, and a control can be armed.
    start("unmapped", "cs", "list");
    ext("hud_imgui_params", "1");
    const Item* b = look("cs_banner");
    if (!b || b->text.find("Map Pro-Q 4") != 0) fail(pane, "cs_banner", "an unmapped plug-in under the cursor, and the banner does not offer to map it");
    const Item* params = find(list, "cs_params");
    if (!params || params->slots.empty()) fail(pane, "cs_params", "an unmapped plug-in under the cursor, and the drawer does not list its parameters");
    list = setText(sh, pane, "cs_list", "3");
    b = find(list, "cs_banner");
    if (!b || b->text.find("Learning HF Gain") != 0) fail(pane, "cs_banner", "a control was armed, the banner does not say which one listens");
    // ⛔ A page left behind is no HUD (under Linux its tab stays in the browser
    // when the HUD is turned off): a click in it arms nothing.
    start("unmapped", "cs", "list");
    ext("hud_demo_off", "1");
    list = setText(sh, pane, "cs_list", "3");
    b = find(list, "cs_banner");
    if (!b || b->text.find("Map Pro-Q 4") != 0) fail(pane, "cs_list", "the HUD is off, and a click in the page that stayed behind armed a control");
    ext("hud_demo_off", "");
    list = setText(sh, pane, "cs_list", "3");
    b = find(list, "cs_banner");
    if (!b || b->text.find("Learning HF Gain") != 0) fail(pane, "cs_list", "the HUD is on again, and a click in its page arms nothing");
    // No plug-in at all: the drawer says so, and the UF1's tab is gone.
    start("noplugin", "cs", "list");
    ext("hud_imgui_params", "1");
    const Item* tabs = look("tabs");
    if (!tabs || tabs->optionOff.size() != 3) fail(pane, "tabs", "the UF1 shows no plug-in, and its tab is there");
    if (!says("No editable plug-in on the focused track")) fail(pane, "cs_params", "no plug-in, and the drawer does not say so");
    if (!says("No Channel Strip plug-in")) fail(pane, "cs_banner", "no Channel Strip, and the banner does not say so");

    // A parameter picked in the drawer, then a click on a control: it is bound,
    // and nothing stays picked. The banner says what the click will do.
    start("mapped", "cs", "list");
    ext("hud_imgui_params", "1");
    look("cs_params");
    list = setText(sh, pane, "cs_params", "5");
    b = find(list, "cs_banner");
    if (!b || b->text.find("Assigning THD") != 0) fail(pane, "cs_banner", "a parameter is picked, the banner does not say it is being assigned");
    list = setText(sh, pane, "cs_list", "5");
    const Item* rows = find(list, "cs_list");
    if (!rows || rows->tileState.count("5") == 0 || rows->tileState.at("5") != 1) fail(pane, "cs_list", "a picked parameter and a click on a row, and the row is not bound");
    params = find(list, "cs_params");
    if (params && params->selSlot != "-1") fail(pane, "cs_params", "the parameter was bound, and it is still picked");
    // The same on the UF8's grid and on a UF1 cell.
    start("mapped", "uf8", "list");
    ext("hud_imgui_params", "1");
    look("uf8_params");
    setText(sh, pane, "uf8_params", "6");
    list = setText(sh, pane, "uf8_grid", "4:6");
    const Item* grid = find(list, "uf8_grid");
    if (!grid || grid->tileState.count("4:6") == 0 || grid->tileState.at("4:6") != 1) fail(pane, "uf8_grid", "a picked parameter and a click on a cell, and the cell is not bound");
    start("mapped", "uf1", "mockup");
    ext("hud_imgui_params", "1");
    look("uf1_params");
    setText(sh, pane, "uf1_params", "6");
    list = setText(sh, pane, "uf1_surf", "vp_4");
    const Item* surf = find(list, "uf1_surf");
    if (!surf || surf->tileState.count("vp_4") == 0 || surf->tileState.at("vp_4") != 1) fail(pane, "uf1_surf", "a picked parameter and a click on a cell, and the cell is not bound");

    // Touch to Learn, and a control that listens: each has its banner; ESC ends the listening.
    start("mapped", "cs", "mockup");
    list = set(sh, pane, "touch", "act", 0, false);
    b = find(list, "cs_banner");
    if (!b || b->text.find("Touch to Learn") != 0) fail(pane, "cs_banner", "Touch to Learn is on, the banner does not say so");
    list = setText(sh, pane, "cs_surf", "cs_26");
    surf = find(list, "cs_surf");
    if (!surf || surf->tileState.at("cs_26") != 3) fail(pane, "cs_surf", "clicked a knob of the drawing, the state does not say it listens");
    b = find(list, "cs_banner");
    if (!b || b->text.find("Learning Comp Ratio") != 0) fail(pane, "cs_banner", "a knob listens, the banner does not name it");
    list = setText(sh, pane, "keys", "esc");
    surf = find(list, "cs_surf");
    if (surf && surf->tileState.at("cs_26") == 3) fail(pane, "keys", "ESC, and the knob still listens");
    set(sh, pane, "touch", "act", 0, false);

    // AutoLearn: nothing ticked and Apply says so; "All" ticks what can be
    // ticked, Apply binds it, and the ticks are gone.
    start("mapped", "cs", "list");
    set(sh, pane, "al", "act", 0, false);
    // The extension answers a state later: the matcher runs when it is asked.
    if (!look("cs_al")) fail(pane, "al", "AutoLearn is on, and the drawer does not show its proposals");
    list = set(sh, pane, "al_apply", "act", 0, false);
    b = find(list, "cs_banner");
    if (!b || b->text != "Tick a proposal first") fail(pane, "al_apply", "Apply with nothing ticked, and no line says so");
    set(sh, pane, "al_all", "act", 0, false);
    list = set(sh, pane, "al_apply", "act", 0, false);
    b = find(list, "cs_banner");
    if (!b || b->text != "3 proposals applied") fail(pane, "al_apply", "three proposals ticked and applied, and the line does not say so");
    rows = find(list, "cs_list");
    if (!rows || rows->tileState.at("5") != 1 || rows->tileState.at("6") != 1 || rows->tileState.at("7") != 1) fail(pane, "al_apply", "the applied proposals are not bound");
    const Item* al = find(list, "cs_al");
    for (size_t i = 0; al && i < al->cellOn.size(); ++i)
        if (al->cellOn[i]) fail(pane, "cs_al", "applied, and a proposal is still ticked");
    // "Parameter List" gives the drawer back to the list without closing it.
    list = set(sh, pane, "params", "act", 0, false);
    if (find(list, "cs_al") || !find(list, "cs_params")) fail(pane, "params", "the drawer was handed back, and it does not show the parameter list");

    // The plug-in's short name: the field opens its dialog, OK sets what was typed.
    start("mapped", "cs", "list");
    look("name:cs");
    list = set(sh, pane, "name:cs", "act", 0, false);
    if (!find(list, "ask_text")) fail(pane, "name:cs", "clicked the name, and no dialog asks for it");
    setText(sh, pane, "ask_text", "Channel 12345678");
    list = set(sh, pane, "ask_ok", "act", 0, false);
    const Item* name = find(list, "name:cs");
    if (!name || name->text != "Channel 1234") fail(pane, "name:cs", "typed a name of sixteen, and the field does not show its first twelve");
    if (find(list, "ask_text")) fail(pane, "ask_ok", "OK, and the dialog is still open");

    // The curve editor, from a knob's menu: it opens, and Close shuts it.
    start("mapped", "cs", "mockup");
    look("cs_surf");
    list = setText(sh, pane, "cs_surf", "ctx:cs_26");
    if (!find(list, "mn:cs_26:advanced")) fail(pane, "cs_surf", "a bound knob's menu has no \"Advanced\"");
    list = set(sh, pane, "mn:cs_26:advanced", "act", 0, false);
    const Item* canvas = find(list, "curve_canvas");
    if (!canvas || canvas->points != 2) fail(pane, "curve_canvas", "the curve editor does not show the knob's two points");
    list = set(sh, pane, "curve_log", "act", 0, false);
    canvas = find(list, "curve_canvas");
    if (!canvas || canvas->points != 3) fail(pane, "curve_log", "\"Log\", and the curve does not have its three points");
    list = set(sh, pane, "curve_close", "act", 0, false);
    if (find(list, "curve_canvas")) fail(pane, "curve_close", "Close, and the curve editor is still open");

    ext("hud_demo", "mapped");
    g_formKey = "data";
    std::printf("hud: %d controls gone through in %d walks; the unmapped plug-in, pick and bind, the banners, AutoLearn and the dialogs checked\n", total, walks);
}

} // namespace

int main()
{
    // The panes that are still being moved are gone through as well.
    SetExtState("rea_sixty", "web_wip", "1", false);
    // The Bindings pane's stand-ins open on a soft-key, to look at. Here it opens
    // on a plain key, so the soft-keys' parts come out under a click and are
    // gone through with it.
    SetExtState("rea_sixty", "debug_bindings_pick", "0:flip", false);
    // With the settings window shut (the Learn-HUD open alone) no pane is asked
    // for its state: asking is what makes Bindings pin the surface.
    {
        Shell shut;
        shut.page = "bindings";
        shut.settings = false;
        if (uf8::webui::buildState(shut, "mac").find("\"data\":{}") == std::string::npos) {
            std::printf("FAIL: a pane's state was built with the settings window shut\n");
            return 1;
        }
    }
    Shell sh;
    bool ok = false;
    std::vector<std::string> built;
    controls(sh, &ok, &built);
    if (built.empty()) {
        std::printf("FAIL: the rail lists no pane that has moved\n");
        return 1;
    }
    int panes = 0;
    for (const std::string& pane : built) {
        const int n = walk(pane);
        if (n < 0) continue;
        ++panes;
        std::printf("%s: %d controls gone through\n", pane.c_str(), n);
        if (n == 0) {
            std::printf("  FAIL %s: a pane without a control\n", pane.c_str());
            ++g_bad;
        }
    }
    if (panes == 0) {
        std::printf("FAIL: no pane is a list of controls\n");
        return 1;
    }
    manualPane();
    fxLearnPane();
    hudPane();
    // ⛔ The state is a WebSocket text message: a byte that is not UTF-8 in it
    // ends the page's connection (seen in WebKit: the page stays empty). A
    // name in another encoding, or one cut inside a character, goes out as
    // U+FFFD instead.
    {
        uf8::webui::Json o;
        o.str("180\xB0 \xC3\xA4 \xE2\x80");
        if (o.text() != "\"180\xEF\xBF\xBD \xC3\xA4 \xEF\xBF\xBD\xEF\xBF\xBD\"") {
            std::printf("  FAIL json: a string that is not UTF-8 went into the state as it is\n");
            ++g_bad;
        }
    }
    // Whatever accent is picked, the writing on it and the accent as writing can
    // be read in both themes, and the yellow it comes with is left as it is.
    for (int i = 0; i < 9 * 9 * 9; ++i) {
        auto part = [](int n) { return n * 255 / 8; };
        const int rgb = part(i / 81) << 16 | part(i / 9 % 9) << 8 | part(i % 9);
        for (const bool light : {false, true}) {
            using uf8::webui::accentContrast;
            const auto a = uf8::webui::accentFor(rgb, light);
            if (accentContrast(a.on, rgb) < 4.5 || accentContrast(a.ink, light ? 0xF1F2F4 : 0x24262C) < 4.5
                || accentContrast(a.inkDark, 0x24262C) < 4.5) {
                std::printf("  FAIL accent %06X (%s): cannot be read\n", rgb, light ? "light" : "dark");
                ++g_bad;
            }
        }
    }
    if (uf8::webui::accentFor(uf8::webui::kAccentDefault, false).ink != uf8::webui::kAccentDefault) {
        std::printf("  FAIL accent: the yellow is changed on the dark theme\n");
        ++g_bad;
    }
    if (g_bad) {
        std::printf("FAILED: %d\n", g_bad);
        return 1;
    }
    std::printf("OK: %d panes\n", panes);
    return 0;
}
