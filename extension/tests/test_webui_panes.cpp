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
#include "JsonTree.h"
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
    const wdl_json_element* data = root->get_item_by_name("data");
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
            }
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
int walkShown(Shell& sh, const std::string& pane, const std::string& skip)
{
    bool ok = false;
    std::set<std::string> known, twice;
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
        } else if (it.k == "radio" || it.k == "combo" || it.k == "palette") {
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
        } else if (it.k == "dialog" || it.k == "fxlrow") {
            // Nothing to press: a dialog's frame, a table row's mark.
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
    std::printf("fxlearn: the welcome view, four starts and %d dialogs checked\n", static_cast<int>(sizeof(kDialogs) / sizeof(kDialogs[0])));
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
    if (g_bad) {
        std::printf("FAILED: %d\n", g_bad);
        return 1;
    }
    std::printf("OK: %d panes\n", panes);
    return 0;
}
