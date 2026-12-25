// The Bindings pane's soft-keys: the UF8's "Soft-Key Sets" matrix and the UF1's
// "Soft-Key Banks" matrix, the menu a right click on a bank opens and the
// dialogs it leads to, and the editors of a UF8 soft-key, of a UF8 bank key and
// of a UF1 display soft-key. Arranged as in the mockup Frank approved
// (23.12.2026): the matrix in a card of its own, then the editor with the key on
// the left and its LED on the right.
//
// ⇨ WHERE THE ARRANGEMENT DIFFERS FROM THE ImGui PANE:
//   - The line an editor starts with ("Editing: Top Soft-Key 3 — …") heads its
//     card, as it does in the key editor. What the ImGui pane says ABOVE that
//     line on one of the SSL plug-in's pages stands under it here.
//   - What a step does is picked from a list (Model_Bindings_Editor.cpp).
//   - "Rename preset" is the dialog's title only; the ImGui dialog repeats it
//     as its first line.
//
// The matrices are drawn by the page (webui/softkeys.js) from what is written
// here; everything else is the form's own kinds. Every value, every list and
// every rule is the ImGui pane's own, through webui/BindingsBackend_SoftKeys.h.
// An id of a key's editor carries the key and where its slot is, so a message
// for a key or a bank the editor has left finds nothing.
#include "Model_Bindings.h"

#include "BindingsBackend_SoftKeys.h"

#include <cstdlib>
#include <string>
#include <vector>

namespace uf8::webui {

namespace {

namespace bw = uf8::bindweb;

// What a dialog of the bank menu is about: the preset or the factory bank that
// was picked in the menu, and the name typed into it so far.
int         g_index = -1;
std::string g_name;

// A message of a matrix: a word and what follows it, cut at ':' into at most `most`
// parts. The last part keeps the rest as it is (a typed name may hold a colon).
std::vector<std::string> parts(const std::string& s, size_t most)
{
    std::vector<std::string> out;
    size_t from = 0;
    while (out.size() + 1 < most) {
        const size_t at = s.find(':', from);
        if (at == std::string::npos) break;
        out.push_back(s.substr(from, at - from));
        from = at + 1;
    }
    out.push_back(s.substr(from));
    return out;
}
int num(const std::vector<std::string>& p, size_t i) { return i < p.size() ? std::atoi(p[i].c_str()) : -1; }
// The keys held as a drop lands, as the page names them: 'a' Alt, 'm' Cmd.
bool held(const std::vector<std::string>& p, size_t i, char key) { return i < p.size() && p[i].find(key) != std::string::npos; }

void writeDrag(Json& o, const bw::DragText& d) { o.kv("move", d.move).kv("copy", d.copy); }
void writeSets(Json& o, const bw::ModSets& sets, bool copyKeyIsCmd)
{
    o.key("sets").arr();
    for (const std::string& n : sets.names) o.str(n);
    o.endArr().kv("set", sets.current);
    // Which key the page watches while something is dragged.
    o.kv("copyKey", copyKeyIsCmd ? "meta" : "alt");
}
void writeRename(Json& o, const bw::Rename& r)
{
    o.key("ren").obj().kv("on", r.on).kv("set", r.set).kv("bank", r.bank).kv("text", r.text).kv("hint", r.hint).endObj();
}

// ---- the menu of a bank and its dialogs --------------------------------------
// `surface`: bw::kBanksUf8 or bw::kBanksUf1. Their ids start "skm:" / "u1m:".
const char* menuId(int surface) { return surface == bw::kBanksUf8 ? "skmenu" : "u1menu"; }
std::string dialogId(int surface, const char* which) { return std::string(surface == bw::kBanksUf8 ? "skd:" : "u1d:") + which; }

void bankMenu(Form& f, int surface)
{
    const std::string p = surface == bw::kBanksUf8 ? "skm:" : "u1m:";
    if (f.menu(menuId(surface))) {
        const bw::BankMenu m = bw::bankMenu(surface);
        // A dialog is opened by its entry; the menu itself then closes.
        auto opens = [surface](const char* which) { openPopup() = dialogId(surface, which); };
        f.note(m.title);
        f.separator();
        f.menuItem((p + "rename").c_str(), "Rename\xE2\x80\xA6", [surface] { bw::menuRename(surface); });
        f.separator();
        f.menuItem((p + "copy").c_str(), "Copy bank", [surface] { bw::menuCopy(surface); }, m.canCopy);
        f.menuItem((p + "cut").c_str(), "Cut bank", [surface] { bw::menuCut(surface); }, m.canCopy);
        f.menuItem((p + "paste").c_str(), m.pasteLabel, [surface] { bw::menuPaste(surface); }, m.canPaste);
        if (m.clipboardBothSets) f.note("The clipboard carries Plain and Shift.");
        f.menuItem((p + "clear").c_str(), "Clear bank", [opens] { opens("clear"); }, m.canClear);
        f.separator();

        if (f.subBegin("Dynamic bank", m.dynamicOffered)) {
            for (const bw::Choice& k : m.kinds) {
                const int kind = k.value;
                f.menuItem((p + "dyn" + std::to_string(kind)).c_str(), k.label, [surface, kind] { bw::menuSetDynamic(surface, kind); },
                           true, kind == m.kind);
            }
        }
        f.subEnd();
        if (!m.dynamicOffered) f.note("SSL owns a key on this page.");

        if (f.subBegin("Presets")) {
            if (m.presets.empty()) f.note("No presets saved yet.");
            const int n = static_cast<int>(m.presets.size());
            for (int i = 0; i < n; ++i)
                f.menuItem((p + "recall" + std::to_string(i)).c_str(), m.presets[static_cast<size_t>(i)].line, [opens, i] {
                    g_index = i;
                    opens("recall");
                });
            f.separator();
            f.menuItem((p + "saveas").c_str(), "Save this bank as\xE2\x80\xA6", [opens] {
                g_name.clear();
                opens("save");
            });
            if (n > 0) {
                if (f.subBegin("Rename preset"))
                    for (int i = 0; i < n; ++i)
                        f.menuItem((p + "rename" + std::to_string(i)).c_str(), m.presets[static_cast<size_t>(i)].name, [opens, surface, i] {
                            g_index = i;
                            g_name  = bw::presetName(surface, i);
                            opens("rename");
                        });
                f.subEnd();
                if (f.subBegin("Delete preset"))
                    for (int i = 0; i < n; ++i)
                        f.menuItem((p + "delete" + std::to_string(i)).c_str(), m.presets[static_cast<size_t>(i)].name, [opens, i] {
                            g_index = i;
                            opens("delete");
                        });
                f.subEnd();
            }
        }
        f.subEnd();

        if (f.subBegin("Rea-Sixty factory banks")) {
            const int n = static_cast<int>(m.factory.size());
            for (int i = 0; i < n; ++i)
                f.menuItem((p + "factory" + std::to_string(i)).c_str(), m.factory[static_cast<size_t>(i)], [opens, i] {
                    g_index = i;
                    opens("factory");
                });
            if (m.loadSetOffered) {
                f.separator();
                f.menuItem((p + "factoryset").c_str(), "Load the full set into Layer 1 / Quick 3", [opens] { opens("factoryset"); });
            }
        }
        f.subEnd();
    }
    f.menuEnd();
}

// A dialog that asks one question: the text, the button that acts and "Cancel".
void askDialog(Form& f, const std::string& id, const char* title, const std::function<std::string()>& text, const char* ok,
               const std::function<void()>& act)
{
    if (f.dialog(id.c_str(), title)) {
        f.text(text());
        f.button((id + ":ok").c_str(), ok, [act] {
            act();
            openPopup().clear();
        });
        f.button((id + ":cancel").c_str(), "Cancel", [] { openPopup().clear(); }, /*same*/ true);
    }
    f.dialogEnd();
}

void bankDialogs(Form& f, int surface)
{
    const bool uf8 = surface == bw::kBanksUf8;
    askDialog(f, dialogId(surface, "clear"), "Clear bank?", [surface] { return bw::menuClearText(surface); }, "Clear",
              [surface] { bw::menuClear(surface); });
    askDialog(f, dialogId(surface, "recall"), "Recall preset?", [surface] { return bw::presetRecallText(surface, g_index); }, "Recall",
              [surface] { bw::presetRecall(surface, g_index); });

    // The two with a name to type. What they say about the name is asked for
    // the name as it stands.
    const std::string save = dialogId(surface, "save");
    if (f.dialog(save.c_str(), "Save preset")) {
        const bw::NameDialog d = bw::presetSaveDialog(surface, g_name);
        f.text(d.heading);
        f.input((save + ":name").c_str(), "Name", g_name, uf8 ? "e.g. 'Drum compression'" : "e.g. 'Mix keys'",
                [](const std::string& s) { g_name = s; }, d.tip.c_str(), 0, /*focus*/ true, 280);
        if (!f.done()) {
            f.button((save + ":ok").c_str(), d.okLabel.c_str(), [surface] {
                bw::presetSave(surface, g_name);
                openPopup().clear();
            }, false, nullptr, 0, /*enabled*/ d.ok);
            f.button((save + ":cancel").c_str(), "Cancel", [] { openPopup().clear(); }, /*same*/ true);
        }
    }
    f.dialogEnd();
    const std::string rename = dialogId(surface, "rename");
    if (f.dialog(rename.c_str(), "Rename preset")) {
        const bw::NameDialog d = bw::presetRenameDialog(surface, g_index, g_name);
        f.input((rename + ":name").c_str(), "Name", g_name, "preset name", [](const std::string& s) { g_name = s; }, d.tip.c_str(), 0,
                /*focus*/ true, 280);
        if (!f.done()) {
            f.button((rename + ":ok").c_str(), d.okLabel.c_str(), [surface] {
                bw::presetRename(surface, g_index, g_name);
                openPopup().clear();
            }, false, nullptr, 0, /*enabled*/ d.ok);
            f.button((rename + ":cancel").c_str(), "Cancel", [] { openPopup().clear(); }, /*same*/ true);
        }
    }
    f.dialogEnd();

    askDialog(f, dialogId(surface, "delete"), "Delete preset?", [surface] { return bw::presetDeleteText(surface, g_index); }, "Delete",
              [surface] { bw::presetDelete(surface, g_index); });
    askDialog(f, dialogId(surface, "factory"), "Recall factory bank?", [surface] { return bw::factoryRecallText(surface, g_index); },
              "Recall", [surface] { bw::factoryRecall(surface, g_index); });
    if (uf8)
        askDialog(f, dialogId(surface, "factoryset"), "Load factory set?", [] { return bw::factoryLoadSetText(); }, "Load set",
                  [] { bw::factoryLoadSet(); });
}

// ---- the UF8's "Soft-Key Sets" ------------------------------------------------
void writeSetMatrix(Json& o, const bw::SetMatrix& m)
{
    writeSets(o, m.sets, m.copyKeyIsCmd);
    o.key("head").arr();
    for (const std::string& h : m.head) o.str(h);
    o.endArr();
    o.key("rows").arr();
    for (const bw::SetRow& r : m.rows) {
        o.obj().kv("n", r.number).kv("name", r.name).kv("hint", r.hint);
        writeDrag(o, r.drag);
        o.key("cells").arr();
        for (const bw::SetCell& c : r.cells) {
            o.obj().kv("t", c.text).kv("here", c.here).kv("drop", c.drop);
            writeDrag(o, c.drag);
            o.endObj();
        }
        o.endArr().endObj();
    }
    o.endArr();
    writeRename(o, m.rename);
}

// What the page says a matrix was asked for: a click, a double click, a right
// click, a name typed, something dropped.
void takeSetMatrix(const Msg& m)
{
    const std::vector<std::string> word = parts(m.str, 2);
    const std::string& rest = word.size() > 1 ? word[1] : std::string();
    if (word[0] == "mod") {
        bw::setModSet(std::atoi(rest.c_str()));
    } else if (word[0] == "pick" || word[0] == "ren" || word[0] == "ctx") {
        const std::vector<std::string> a = parts(rest, 2);
        if (word[0] == "pick")     bw::pickBank(num(a, 0), num(a, 1));
        else if (word[0] == "ren") bw::beginBankRename(num(a, 0), num(a, 1));
        else if (bw::openBankMenu(num(a, 0), num(a, 1))) openPopup() = menuId(bw::kBanksUf8);
    } else if (word[0] == "renok") {
        bw::endBankRename(/*commit*/ true, rest);
    } else if (word[0] == "renesc") {
        bw::endBankRename(/*commit*/ false, {});
    } else if (word[0] == "set") {
        const std::vector<std::string> a = parts(rest, 2);
        if (a.size() == 2) bw::setSetName(num(a, 0), a[1]);
    } else if (word[0] == "dropbank") {
        const std::vector<std::string> a = parts(rest, 5);
        bw::dropBankOn(num(a, 0), num(a, 1), num(a, 2), num(a, 3), held(a, 4, 'a'), held(a, 4, 'm'));
    } else if (word[0] == "dropset") {
        const std::vector<std::string> a = parts(rest, 3);
        bw::dropSetOn(num(a, 0), num(a, 1), held(a, 2, 'a'), held(a, 2, 'm'));
    }
}

void setMatrix(Form& f)
{
    const bw::SetMatrix m = bw::setMatrix();
    if (m.rows.empty()) return;   // no soft-key and no bank key is picked
    f.section("Soft-Key Sets", nullptr, /*wide*/ true);
    if (m.shown) {
        f.custom("skmatrix", "skmatrix", [&m](Json& o) { writeSetMatrix(o, m); }, takeSetMatrix);
        if (f.done()) return;
        bankMenu(f, bw::kBanksUf8);
        if (f.done()) return;
        bankDialogs(f, bw::kBanksUf8);
    }
    if (!m.notice.empty()) f.note(m.notice);
}

// ---- a dynamic bank's settings --------------------------------------------------
bool hasSettings(const bw::DynSettings& d)
{
    return d.pageWith || !d.leftoverWarning.empty() || d.gestures != 0 || !d.colours.empty() || !d.note.empty();
}

void dynSettings(Form& f, const bw::DynSettings& d, const std::string& p)
{
    if (d.pageWith) {
        std::vector<Form::Option> options;
        for (const std::string& c : d.pageControls) options.push_back({c});
        f.text("Page with", 0, false, 76);
        f.sameLine();
        f.combo((p + "pagewith").c_str(), "", d.pageControl, options, [](int i) { bw::setDynPageControl(i); },
                d.pageTip.empty() ? nullptr : d.pageTip.c_str());
    }
    if (!d.leftoverWarning.empty()) {
        f.warn(d.leftoverWarning);
        f.button((p + "clearmods").c_str(), "Clear the modifier slots on these 8 keys", [] { bw::clearLeftoverSlots(); });
    }
    if (d.gestures != 0) {
        const bool fx = d.gestures == 1;
        std::vector<Form::Option> ops;
        for (const std::string& o : d.gestureOps) ops.push_back({o});
        if (!d.gesturesNote.empty()) f.note(d.gesturesNote);
        const int n = static_cast<int>(d.gestureRows.size());
        for (int g = 0; g < n; ++g) {
            const bw::GestureRow& row = d.gestureRows[static_cast<size_t>(g)];
            if (!row.blocked.empty()) {
                f.note(row.blocked);
                continue;
            }
            // The group keys' two explanations: on the first row and on the last.
            const std::string& tip = g == 0 ? d.gesturesTip : g == n - 1 ? d.gesturesTipAfter : std::string();
            f.text(row.name, 0, false, 76);
            f.sameLine();
            f.combo((p + (fx ? "fx" : "pg") + std::to_string(g)).c_str(), "", row.op, ops, [fx, g](int op) {
                if (fx) bw::setFxGesture(g, op);
                else    bw::setGroupGesture(g, op);
            }, tip.empty() ? nullptr : tip.c_str());
        }
    }
    const int colours = static_cast<int>(d.colours.size());
    for (int i = 0; i < colours; ++i) {
        const bw::DynSettings::Colour& c = d.colours[static_cast<size_t>(i)];
        f.color((p + "colour" + std::to_string(i)).c_str(), "", c.rgb, [i](int rgb) { bw::setTrackColour(i, rgb); });
        f.sameLine();
        f.input((p + "colourname" + std::to_string(i)).c_str(), "", c.name, "", [i](const std::string& s) { bw::setTrackColourName(i, s); },
                nullptr, 0, false, 200);
    }
    if (!d.note.empty()) f.note(d.note);
}

// ---- a soft-key: the key on the left, its LED on the right -----------------------
// `p` starts every id and names the key and where its slot is. `uf1`: the UF1's
// editor, with its hint, its two explanations and "Show LED when empty".
void keyEditor(Form& f, const bw::KeyEdit& k, const std::string& p, bool uf1)
{
    const bw::SlotAddr at = k.slot.addr;

    f.section("", nullptr, false, /*weight*/ 3);
    f.input((p + "label").c_str(), "Label", k.label, uf1 ? "shown on the UF1 screen soft-key" : "shown on the top-soft-key LCD",
            [at](const std::string& s) { bw::setSoftKeyLabel(at, s); }, uf1 ? "Empty = follow the assigned action." : nullptr, 0, false, 240);
    if (f.done()) return;
    if (k.behaviorOffered) {
        std::vector<Form::Option> options;
        for (const std::string& b : k.behaviors) options.push_back({b});
        f.combo((p + "behavior").c_str(), "", k.behavior, options, [at](int b) { bw::setSoftKeyBehavior(at, b); });
        f.text("Behavior", 0, /*same*/ true);
    }
    bindingsSlot(f, k.slot, p, k.palette);
    if (f.done()) return;
    // The whole key, not the set that is shown: it asks first.
    const std::string clear = p + "clear";
    f.button(clear.c_str(), "Clear whole key", [clear] { openPopup() = clear + ":ask"; }, false,
             uf1 ? "Clears the label, behaviour, LED and both modifier sets." : nullptr);
    askDialog(f, clear + ":ask", "Clear whole key?",
              [] { return std::string("Clear this key: label, behaviour, LED and both modifier sets?"); }, "Clear",
              [at] { bw::clearSoftKey(at); });
    if (f.done()) return;

    f.section("LED", nullptr, false, /*weight*/ 2);
    if (uf1) f.note("Active = the bound action is engaged. Inactive = idle.");
    f.text("Active", 0, false, 56);
    bindingsLedLook(f, p + "leda", k.ledActive, k.palette, [at](int c) { bw::setSoftKeyLedColor(at, true, c); },
                    [at](int b) { bw::setSoftKeyLedBrightness(at, true, b); });
    f.text("Inactive", 0, false, 56);
    bindingsLedLook(f, p + "ledi", k.ledInactive, k.palette, [at](int c) { bw::setSoftKeyLedColor(at, false, c); },
                    [at](int b) { bw::setSoftKeyLedBrightness(at, false, b); });
    if (k.followOffered) f.button((p + "follow").c_str(), "Follow the key", [at] { bw::softKeyLedFollowKey(at); });
    if (uf1)
        f.toggle((p + "ledempty").c_str(), "Show LED when empty", k.showWhenEmpty, [at](bool on) { bw::setSoftKeyLedShowWhenEmpty(at, on); });
}

// The start of a key editor's ids: the key, and where its slot is.
std::string keyPrefix(const char* editor, const bw::SlotAddr& at)
{
    return std::string(editor) + at.control + ":" + std::to_string(at.layer) + "." + std::to_string(at.quick) + "."
         + std::to_string(at.bank) + "." + std::to_string(at.slot) + "." + std::to_string(at.mod) + ":";
}

// ---- the editor of a UF8 soft-key -------------------------------------------------
void softKeyEditor(Form& f)
{
    const bw::SoftKeyEditor e = bw::softKeyEditor();
    if (!e.shown) return;
    const std::string p = "sk:" + e.control + ":";

    // On a key the SSL plug-in fixes there is no "Editing:" line: its own heads the card.
    f.section(e.endsAtSsl ? e.sslHeader.c_str() : e.header.c_str(), nullptr, /*wide*/ true);
    if (!e.endsAtSsl && !e.sslHeader.empty()) f.text(e.sslHeader);
    if (!e.sslNote.empty()) f.note(e.sslNote);
    if (e.endsAtSsl) return;

    if (e.dynamic) {
        f.text(e.dynTitle);
        for (const std::string& n : e.dynNotes) f.note(n);
        bindingsChoiceCombo(f, p + "dynkind", "Dynamic bank", e.dynKinds, e.dynKind, "",
                            [](int kind) { bw::setBankDynamic(bw::kBanksUf8, kind); });
        if (f.done()) return;
        dynSettings(f, e.dyn, p);
        if (f.done() || e.endsAtDynamic) return;
    }
    keyEditor(f, e.key, keyPrefix("sk:", e.key.slot.addr), /*uf1*/ false);
}

// ---- the editor of a UF8 bank key -------------------------------------------------
void bankCellEditor(Form& f)
{
    const bw::BankCellEditor e = bw::bankCellEditor();
    if (!e.shown) return;
    const std::string ctl = e.control;
    const std::string p   = "bk:" + ctl + ":";

    // A DynaMount Presets bank has its gestures to explain and nothing to set.
    f.section(e.header.c_str(), e.dyn.tip.empty() ? nullptr : e.dyn.tip.c_str(), /*wide*/ true);
    if (!e.sslHeader.empty()) f.text(e.sslHeader);
    if (!e.sslNote.empty()) f.note(e.sslNote);

    if (hasSettings(e.dyn)) {
        f.section("", nullptr, false, /*weight*/ 3);
        dynSettings(f, e.dyn, p);
        if (f.done()) return;
    }

    f.section(e.ledHeader.c_str(), nullptr, false, /*weight*/ 2);
    if (e.shiftSet) f.note("Shift set. Inherits Plain until changed.");
    f.text("Active", 0, false, 56);
    bindingsLedLook(f, p + "leda", e.ledActive, e.palette, [ctl](int c) { bw::setBankLedColor(ctl, true, c); },
                    [ctl](int b) { bw::setBankLedBrightness(ctl, true, b); });
    f.text("Inactive", 0, false, 56);
    bindingsLedLook(f, p + "ledi", e.ledInactive, e.palette, [ctl](int c) { bw::setBankLedColor(ctl, false, c); },
                    [ctl](int b) { bw::setBankLedBrightness(ctl, false, b); });
    if (e.followOffered) f.button((p + "follow").c_str(), "Follow Plain", [ctl] { bw::bankLedFollowPlain(ctl); });
}

// ---- the UF1's "Soft-Key Banks" and the editor of a display soft-key ----------------
void writeUf1Matrix(Json& o, const bw::Uf1Matrix& m)
{
    writeSets(o, m.sets, m.copyKeyIsCmd);
    o.key("banks").arr();
    for (const bw::Uf1BankHead& b : m.banks) {
        o.obj().kv("t", b.text);
        writeDrag(o, b.drag);
        o.endObj();
    }
    o.endArr();
    o.key("rows").arr();
    for (size_t s = 0; s < m.rows.size(); ++s) {
        o.obj().kv("name", s < m.rowNames.size() ? m.rowNames[s] : std::string());
        o.key("cells").arr();
        for (const bw::Uf1KeyCell& c : m.rows[s]) {
            o.obj().kv("t", c.text).kv("here", c.here).kv("drop", c.drop);
            writeDrag(o, c.drag);
            o.endObj();
        }
        o.endArr().endObj();
    }
    o.endArr();
    writeRename(o, m.rename);
}

void takeUf1Matrix(const Msg& m)
{
    const std::vector<std::string> word = parts(m.str, 2);
    const std::string& rest = word.size() > 1 ? word[1] : std::string();
    if (word[0] == "mod") {
        bw::setModSet(std::atoi(rest.c_str()));
    } else if (word[0] == "pick") {
        const std::vector<std::string> a = parts(rest, 2);
        bw::pickUf1Key(num(a, 0), num(a, 1));
    } else if (word[0] == "ctx") {
        // On a column's head the key is -1.
        const std::vector<std::string> a = parts(rest, 2);
        if (bw::openUf1BankMenu(num(a, 0), num(a, 1))) openPopup() = menuId(bw::kBanksUf1);
    } else if (word[0] == "ren") {
        bw::beginUf1BankRename(std::atoi(rest.c_str()));
    } else if (word[0] == "rentype") {
        bw::typeUf1BankRename(rest);
    } else if (word[0] == "renok") {
        bw::endUf1BankRename(/*commit*/ true, rest);
    } else if (word[0] == "renesc") {
        bw::endUf1BankRename(/*commit*/ false, {});
    } else if (word[0] == "dropbank") {
        const std::vector<std::string> a = parts(rest, 3);
        bw::dropUf1BankOn(num(a, 0), num(a, 1), held(a, 2, 'a'), held(a, 2, 'm'));
    } else if (word[0] == "dropkey") {
        const std::vector<std::string> a = parts(rest, 5);
        bw::dropUf1KeyOn(num(a, 0), num(a, 1), num(a, 2), num(a, 3), held(a, 4, 'a'), held(a, 4, 'm'));
    }
}

void uf1Editor(Form& f)
{
    const bw::Uf1Editor e = bw::uf1Editor();
    if (!e.shown) return;
    const std::string p = "u1:";

    // What the bank is called on the UF1's time field, and whether it computes its keys.
    f.section("", nullptr, /*wide*/ true);
    if (e.previewShown) {
        f.note("On the UF1's time field:");
        f.custom("seg7", "u1seg7", [&e](Json& o) {
            o.key("cells").arr();
            for (const int c : e.previewCells) o.num(c);
            o.endArr();
        }, [](const Msg&) {});
    }
    f.text("Dynamic bank");
    f.sameLine();
    // Its closed text is the list's own wording, so it is a list that folds out.
    if (f.popup((p + "dynkind").c_str(), e.dynPreview, "", e.dynTip, false, /*field*/ true)) {
        for (const bw::Choice& k : e.dynKinds) {
            const int kind = k.value;
            f.choice((p + "dynkind:" + std::to_string(kind)).c_str(), k.label, kind == e.dynKind, [kind] {
                bw::setBankDynamic(bw::kBanksUf1, kind);
                openPopup().clear();
            });
        }
    }
    f.popupEnd();
    if (f.done()) return;
    dynSettings(f, e.dyn, p);
    if (f.done()) return;

    if (e.keyShown) {
        f.section(e.header.c_str(), nullptr, /*wide*/ true);
        keyEditor(f, e.key, keyPrefix("u1:", e.key.slot.addr), /*uf1*/ true);
        if (f.done()) return;
    }

    // The banks last: beside the UF1 there is the height for them too.
    f.section("Soft-Key Banks", nullptr, /*wide*/ true);
    f.custom("u1matrix", "u1matrix", [&e](Json& o) { writeUf1Matrix(o, e.matrix); }, takeUf1Matrix);
    if (f.done()) return;
    bankMenu(f, bw::kBanksUf1);
    if (f.done()) return;
    bankDialogs(f, bw::kBanksUf1);
    if (f.done()) return;
    if (!e.matrix.notice.empty()) f.note(e.matrix.notice);
}

} // namespace

void bindingsSoftKeys(Form& f)
{
    // What the pane does while it is shown: the surface's modifier picks the set.
    if (!f.acting()) bw::softKeysTick(pageTyping());
    // Each of these is there for its own kind of control and for no other: the
    // UF8's matrix with a soft-key or a bank key picked, then the editor of
    // whichever it is; the UF1's matrix and editor with a display soft-key.
    // The UF8's matrix stands under the device, all the rest in its drawing.
    setMatrix(f);
    if (f.done()) return;
    f.wellBegin();
    softKeyEditor(f);
    if (f.done()) return;
    bankCellEditor(f);
    if (f.done()) return;
    uf1Editor(f);
    f.wellEnd();
}

} // namespace uf8::webui
