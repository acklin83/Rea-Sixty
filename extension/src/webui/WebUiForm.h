#pragma once
//
// A settings pane as a list of controls, written ONCE.
//
// A pane's describe() names its controls in the order the ImGui pane draws them,
// each with its current value and the function that sets it. Run with a Json it
// writes the pane's state; run with a message of the page it finds the control
// the message is for and calls its setter. So what the page shows and what a
// click does come from the same line, and a condition (`if (overlayOn)`) decides
// both at once: a control that is not shown cannot be set.
//
//     void describe(Form& f) {
//         f.section("Theme");
//         f.radio("theme", "", reasixty_theme(), {"Dark", "Light"}, [](int v) { reasixty_setTheme(v); });
//     }
//
#include "WebUiModel.h"

#include <functional>
#include <initializer_list>
#include <string>
#include <vector>

namespace uf8::webui {

class Form {
  public:
    // Writes the pane's state: one object, {"form":[...]}.
    explicit Form(Json& out) : out_(&out) { out.obj(); out.key("form").arr(); }
    // Applies one message of the page.
    explicit Form(const Msg& m) : msg_(&m) {}
    ~Form() { if (out_) out_->endArr().endObj(); }
    Form(const Form&)            = delete;
    Form& operator=(const Form&) = delete;

    // One entry of a list or one tab.
    struct Option {
        std::string text;
        bool        off = false;   // listed, but not to choose
    };

    // A card with this heading ("" = none); `help` explains the whole section.
    // `wide`: the card takes the page's whole width (a table), the others are
    // dealt into columns. `weight`: cards that follow each other with a weight
    // stand side by side, each as wide as its weight says (3 beside 2).
    void section(const char* title, const char* help = nullptr, bool wide = false, int weight = 0)
    {
        wellUsed_ = wellUsed_ || well_;
        if (!out_) return;
        item("section").kv("title", title).kv("help", help ? help : "").kv("wide", wide).kv("weight", weight).kv("in", well_).endObj();
    }
    // The sections named between the two stand in the device drawn before them
    // (webui/devices.js, its well), where that drawing has the room for it.
    void wellBegin() { well_ = true; }
    bool wellEmpty() const { return !wellUsed_; }   // no section was named in it
    void wellEnd() { well_ = false; }
    // The pane's tabs, in its heading. A tab that is `off` is listed and cannot
    // be opened (its part of the pane has not moved yet).
    void tabs(const char* id, int v, const std::vector<Option>& names, const std::function<void(int)>& set)
    {
        if (out_) {
            item("tabs").kv("id", id).kv("v", v).key("options").arr();
            for (const Option& o : names) out_->obj().kv("t", o.text).kv("off", o.off).endObj();
            out_->endArr().endObj();
            return;
        }
        if (!mine(id)) return;
        const int i = static_cast<int>(msg_->num);
        if (i >= 0 && i < static_cast<int>(names.size()) && !names[static_cast<size_t>(i)].off) set(i);
    }
    // At most this many columns of cards (the page takes up to three): a pane
    // whose cards hold tables wants them wider.
    void columns(int most)
    {
        if (!out_) return;
        item("cols").kv("n", most).endObj();
    }
    // A point in a list: a round mark and the text.
    void bullet(const std::string& text)
    {
        if (!out_) return;
        item("bullet").kv("text", text).endObj();
    }
    // A table: tableBegin, then per line row() and per field cell(); the
    // controls after a cell() stand in it. `head` may be empty.
    void tableBegin(std::initializer_list<const char*> head = {})
    {
        if (!out_) return;
        item("table").key("head").arr();
        for (const char* h : head) out_->str(h);
        out_->endArr().endObj();
    }
    // `head`: the line is the table's heading (its cells may hold links that sort).
    void row(bool head = false) { if (out_) item("tr").kv("head", head).endObj(); }
    void cell() { if (out_) item("td").endObj(); }
    void tableEnd() { if (out_) item("endtable").endObj(); }
    // A name with a light before it that is on for the one in use. `live`:
    // the one in use is running right now (a scene on air), shown as that.
    void marked(const std::string& text, bool on, bool live = false)
    {
        if (!out_) return;
        item("marked").kv("text", text).kv("on", on).kv("live", live).endObj();
    }
    // What a link is doing, a light and the words: 0 off, 1 trying, 2 up, 3 gave up.
    void status(int level, const std::string& text)
    {
        if (!out_) return;
        item("status").kv("level", level).kv("text", text).endObj();
    }
    // A line of text to type, its label after it. `hint` shows while it is
    // empty. `focus`: it takes the keyboard when it appears (a list's search
    // field). `width`: in px, 0 = what the line has.
    // ⛔ `secret`: a password. It is NEVER sent to the page: the page learns only
    // that one is set, shows that, and sends a new one when it is typed. (Under
    // Linux the page's address with its token is on the browser's command line,
    // where another user of the machine can read it.)
    // `maxLen`: the most characters the field takes (a name a display shows), 0 = any.
    void input(const char* id, const char* label, const std::string& v, const char* hint,
               const std::function<void(const std::string&)>& set, const char* tip = nullptr, int indent = 0,
               bool focus = false, int width = 0, bool secret = false, int maxLen = 0)
    {
        if (out_) {
            head("input", id, label, tip, indent).kv("v", secret ? std::string() : v).kv("hint", hint ? hint : "")
                .kv("focus", focus).kv("w", width).kv("secret", secret).kv("has", secret && !v.empty()).kv("max", maxLen)
                .endObj();
            return;
        }
        if (mine(id)) set(msg_->str);
    }
    // A part that folds: a line with `summary` that is clicked, and under it the
    // controls named up to foldEnd(). Whether it is open is the page's own to
    // remember, as a list's; `open` is how it starts, and `force` holds it open
    // (a search that found something inside).
    // ⇨ The controls inside are ALWAYS named, open or not: a message for one of
    // them must find it.
    void foldBegin(const char* id, const std::string& summary, bool open = false, bool force = false)
    {
        if (!out_) return;
        item("fold").kv("fid", id).kv("text", summary).kv("open", open).kv("force", force).endObj();
    }
    void foldEnd() { if (out_) item("endfold").endObj(); }
    // A button that asks before it acts: a dialog with `title`, `text` and the
    // two answers `ok` and Cancel. For what cannot be taken back.
    void confirm(const char* id, const char* label, const char* title, const std::string& text, const char* ok,
                 const std::function<void()>& press, bool same = false)
    {
        if (out_) {
            head("confirm", id, label, nullptr, 0).kv("same", same).kv("title", title).kv("text", text).kv("ok", ok).endObj();
            return;
        }
        if (mine(id)) press();
    }
    // A part of the pane the page draws with code of its own (a device with its
    // controls): the pane writes its state into the item, and takes the
    // messages the drawing sends under `id`.
    void custom(const char* kind, const char* id, const std::function<void(Json&)>& write,
                const std::function<void(const Msg&)>& take)
    {
        if (out_) {
            item(kind).kv("id", id);
            write(*out_);
            out_->endObj();
            return;
        }
        if (mine(id)) take(*msg_);
    }
    // Text that is pressed: a line of a list that opens, a heading that sorts.
    // `hover`: shown while the pointer rests on it.
    void link(const char* id, const std::string& label, const std::function<void()>& press, const std::string& hover = {})
    {
        if (out_) { head("link", id, label.c_str(), nullptr, 0).kv("hover", hover).endObj(); return; }
        if (mine(id)) press();
    }
    // One entry of a list that is folded out (popup). `on`: the one in use.
    // `hover`: shown while the pointer rests on it.
    void choice(const char* id, const std::string& label, bool on, const std::function<void()>& pick, const std::string& hover = {})
    {
        if (out_) { head("choice", id, label.c_str(), nullptr, 0).kv("v", on).kv("hover", hover).endObj(); return; }
        if (mine(id)) pick();
    }
    // While this is named, the page hands over every key that goes down, as the
    // browser names it (KeyboardEvent.key and .code) with the modifiers held:
    // for a field that records a key combination. The page keeps the key from
    // doing anything else.
    void keyCapture(const char* id, const std::function<void(const std::string& key, const std::string& code, bool ctrl, bool alt,
                                                             bool shift, bool meta)>& got)
    {
        if (out_) { item("keycapture").kv("id", id).endObj(); return; }
        if (!mine(id)) return;
        // "key\ncode\ncasm": the two names, then one letter per modifier held.
        const std::string& s  = msg_->str;
        const size_t       a  = s.find('\n');
        const size_t       b  = a == std::string::npos ? a : s.find('\n', a + 1);
        if (b == std::string::npos) return;
        const std::string mods = s.substr(b + 1);
        got(s.substr(0, a), s.substr(a + 1, b - a - 1), mods.find('c') != std::string::npos, mods.find('a') != std::string::npos,
            mods.find('s') != std::string::npos, mods.find('m') != std::string::npos);
    }
    // In message mode: the message has found its control. A pane whose later
    // lines read what a setter has just changed returns here.
    bool done() const { return done_; }
    // This run applies a message of the page (it does not write the state).
    bool acting() const { return msg_ != nullptr; }
    // A button that folds a list out under it. Says whether it is open: only
    // then the caller names the list's controls. popupEnd() follows either way.
    //     if (f.popup("grp", "Grp 1, 3", "A track in any ticked group…")) { f.toggle(…); }
    //     f.popupEnd();
    // `field`: it looks like a list to choose from (its label is what is chosen).
    // `width`: of such a field in px, 0 = what the line has.
    bool popup(const char* id, const std::string& label, const char* title, const std::string& tip = {},
               bool same = false, bool field = false, int width = 0)
    {
        const bool open = openPopup() == id;
        if (out_) {
            head("popup", id, label.c_str(), tip.c_str(), 0).kv("same", same).kv("v", open).kv("title", title ? title : "")
                .kv("field", field).kv("w", width).endObj();
            return open;
        }
        if (mine(id)) {
            if (msg_->on) openPopup() = id;
            else          openPopup().clear();
        }
        return open;
    }
    void popupEnd() { if (out_) item("endpopup").endObj(); }

    // ── A menu at the pointer (a right click) ──
    // Says whether it is open: only then the caller names its entries. What
    // opens it is the pane's own (a right click the page reports sets
    // openPopup() to `id`); the page closes it with a click beside it or Esc.
    //     if (f.menu("ctx")) { f.menuItem("copy", "Copy binding", …); f.separator(); … }
    //     f.menuEnd();
    bool menu(const char* id)
    {
        const bool open = openPopup() == id;
        if (out_) { item("ctx").kv("id", id).kv("v", open).endObj(); return open; }
        if (mine(id) && !msg_->on) openPopup().clear();
        return open;
    }
    void menuEnd() { if (out_) item("endctx").endObj(); }
    // An entry of a menu. A pick closes the menu, unless the pick opened
    // something else (a dialog). `checked`: the one in use, with a tick.
    void menuItem(const char* id, const std::string& label, const std::function<void()>& pick, bool enabled = true,
                  bool checked = false)
    {
        if (out_) { head("choice", id, label.c_str(), nullptr, 0).kv("v", checked).kv("off", !enabled).endObj(); return; }
        if (!mine(id) || !enabled) return;
        const std::string was = openPopup();
        pick();
        if (openPopup() == was) openPopup().clear();
    }
    // A line between two groups of entries.
    void separator() { if (out_) item("sep").endObj(); }
    // A menu inside a menu: its entries follow, up to subEnd(). Hands back
    // `enabled`; one that is not is shown and does not open, and the caller
    // names no entries for it.
    bool subBegin(const std::string& label, bool enabled = true)
    {
        if (out_) item("sub").kv("text", label).kv("off", !enabled).endObj();
        return enabled;
    }
    void subEnd() { if (out_) item("endsub").endObj(); }

    // ── A dialog in front of the pane ──
    // Says whether it is open: only then the caller names what is in it (text,
    // a field, its buttons). What opens it sets openPopup() to `id`; a button
    // in it closes it (closeDialog()), and nothing else does.
    //     if (f.dialog("clearbank", "Clear bank?")) { f.text(…); f.button("ok", "Clear", …); f.button("no", "Cancel", [] { openPopup().clear(); }, true); }
    //     f.dialogEnd();
    bool dialog(const char* id, const char* title)
    {
        const bool open = openPopup() == id;
        if (out_) item("dialog").kv("id", id).kv("v", open).kv("title", title).endObj();
        return open;
    }
    void dialogEnd() { if (out_) item("enddialog").endObj(); }
    // Grey text under a control (a status, a hint). `same`: on the line of the
    // control before it.
    void note(const std::string& text, int indent = 0, bool same = false)
    {
        if (!out_) return;
        item("note").kv("text", text).kv("indent", indent).kv("same", same).endObj();
    }
    // Plain text. `same`: on the line of the control before it. `width`: the
    // least it takes in px, so the texts of several lines form a column.
    // `tip`: what it explains, shown beside it.
    void text(const std::string& text, int indent = 0, bool same = false, int width = 0, const char* tip = nullptr)
    {
        if (!out_) return;
        item("text").kv("text", text).kv("indent", indent).kv("same", same).kv("w", width).kv("tip", tip ? tip : "").endObj();
    }
    // The control named next stands on the line of the one before it, whatever
    // its kind (ImGui's SameLine).
    void sameLine() { nextSame_ = true; }
    // Text in a tone: 1 = good (it resolves, it is there), 2 = bad (it does not).
    void toned(const std::string& text, int tone)
    {
        if (!out_) return;
        item("toned").kv("text", text).kv("tone", tone).endObj();
    }
    // Text that says something is wrong and can be put right.
    void warn(const std::string& text)
    {
        if (!out_) return;
        item("warn").kv("text", text).endObj();
    }
    // A heading inside a card. `tip`: what it explains, shown beside it.
    void heading(const char* title, const char* tip = nullptr)
    {
        if (!out_) return;
        item("heading").kv("text", title).kv("tip", tip ? tip : "").endObj();
    }
    // One surface: a light (on = connected), its name, its state in words and,
    // where known, its serial number. Its buttons follow with `same`.
    void device(const char* name, bool on, const char* status, const std::string& serial)
    {
        if (!out_) return;
        item("device").kv("name", name).kv("on", on).kv("text", status).kv("serial", serial).endObj();
    }
    // `same`: on the line of the control before it.
    void toggle(const char* id, const char* label, bool v, const std::function<void(bool)>& set,
                const char* tip = nullptr, int indent = 0, bool same = false)
    {
        if (out_) { head("toggle", id, label, tip, indent).kv("same", same).kv("v", v).endObj(); return; }
        if (mine(id)) set(msg_->on);
    }
    // 0xRRGGBB.
    void color(const char* id, const char* label, int rgb, const std::function<void(int)>& set, int indent = 0)
    {
        if (out_) { head("color", id, label, nullptr, indent).kv("v", rgb & 0xFFFFFF).endObj(); return; }
        if (mine(id)) set(static_cast<int>(msg_->num) & 0xFFFFFF);
    }
    // One of the surfaces' key colours: `v` is its place in `colours` (0xRRGGBB
    // each). `shown`: the colour the swatch shows while `v` is none of them (-1).
    void palette(const char* id, int v, const std::vector<int>& colours, const std::function<void(int)>& set, int shown = -1)
    {
        if (out_) {
            head("palette", id, "", nullptr, 0).kv("v", v).kv("shown", shown).key("colors").arr();
            for (const int c : colours) out_->num(c & 0xFFFFFF);
            out_->endArr().endObj();
            return;
        }
        if (!mine(id)) return;
        const int k = static_cast<int>(msg_->num);
        if (k >= 0 && k < static_cast<int>(colours.size())) set(k);
    }
    // A slider with its value field. `decimals` 0 = whole numbers.
    void slider(const char* id, const char* label, double v, double lo, double hi, int decimals,
                const std::function<void(double)>& set, const char* tip = nullptr, int indent = 0,
                const char* unit = nullptr)
    {
        if (out_) {
            head("slider", id, label, tip, indent).kv("v", v).kv("min", lo).kv("max", hi).kv("dec", decimals)
                .kv("unit", unit ? unit : "").endObj();
            return;
        }
        if (!mine(id)) return;
        double x = msg_->num;
        if (x < lo) x = lo;
        if (x > hi) x = hi;
        set(x);
    }
    // A number typed in. `decimals` as the slider's; -1 = as short as it goes
    // ("%g"). `same`: on the line of the control before it.
    void number(const char* id, const char* label, double v, int decimals, const std::function<void(double)>& set,
                const char* tip = nullptr, const char* unit = nullptr, int indent = 0, bool same = false)
    {
        if (out_) {
            head("number", id, label, tip, indent).kv("same", same).kv("v", v).kv("dec", decimals).kv("unit", unit ? unit : "")
                .endObj();
            return;
        }
        if (mine(id)) set(msg_->num);
    }
    // A number with a step down and a step up beside its field. `sign`: shown
    // with its sign ("+0.50"). `same`: on the line of the control before it.
    void stepper(const char* id, const char* label, double v, double step, int decimals, bool sign,
                 const std::function<void(double)>& set, const char* unit = nullptr, bool same = false,
                 const char* tip = nullptr, int indent = 0)
    {
        if (out_) {
            head("stepper", id, label, tip, indent).kv("same", same).kv("v", v).kv("step", step).kv("dec", decimals)
                .kv("sign", sign).kv("unit", unit ? unit : "").endObj();
            return;
        }
        if (mine(id)) set(msg_->num);
    }
    // One of a few, side by side. `label` may be "".
    void radio(const char* id, const char* label, int v, std::initializer_list<const char*> options,
               const std::function<void(int)>& set, const char* tip = nullptr, int indent = 0)
    {
        if (out_) {
            head("radio", id, label, tip, indent).kv("v", v).key("options").arr();
            for (const char* o : options) out_->str(o);
            out_->endArr().endObj();
            return;
        }
        if (mine(id) && msg_->num >= 0 && msg_->num < static_cast<double>(options.size())) set(static_cast<int>(msg_->num));
    }
    // One of a list, folded up.
    // `same`: on the line of the control before it.
    void combo(const char* id, const char* label, int v, const std::vector<Option>& options,
               const std::function<void(int)>& set, const char* tip = nullptr, int indent = 0, bool same = false)
    {
        if (out_) {
            head("combo", id, label, tip, indent).kv("same", same).kv("v", v).key("options").arr();
            for (const Option& o : options) out_->obj().kv("t", o.text).kv("off", o.off).endObj();
            out_->endArr().endObj();
            return;
        }
        if (!mine(id)) return;
        const int i = static_cast<int>(msg_->num);
        if (i >= 0 && i < static_cast<int>(options.size()) && !options[static_cast<size_t>(i)].off) set(i);
    }
    // `same`: on the line of the control before it.
    // `enabled`: one that is not is shown and cannot be pressed.
    void button(const char* id, const char* label, const std::function<void()>& press, bool same = false,
                const char* tip = nullptr, int indent = 0, bool enabled = true)
    {
        if (out_) { head("button", id, label, tip, indent).kv("same", same).kv("off", !enabled).endObj(); return; }
        if (mine(id) && enabled) press();
    }

  private:
    Json& item(const char* kind)
    {
        out_->obj().kv("k", kind);
        if (nextSame_) out_->kv("sl", true);
        nextSame_ = false;
        return *out_;
    }
    Json& head(const char* kind, const char* id, const char* label, const char* tip, int indent)
    {
        return item(kind).kv("id", id).kv("label", label ? label : "").kv("tip", tip ? tip : "").kv("indent", indent);
    }
    // The message is for this control, and nothing before it took it.
    bool mine(const char* id)
    {
        if (done_ || !msg_ || msg_->id != id) return false;
        done_ = true;
        return true;
    }

    Json*      out_  = nullptr;
    const Msg* msg_  = nullptr;
    bool       done_ = false;
    bool       nextSame_ = false;   // sameLine() was called for the next control
    bool wellUsed_ = false;
    bool well_ = false;       // the sections named now stand in the device's drawing
};

// A pane that is a Form: its model is these two lines.
#define UF8_WEBUI_FORM_MODEL(name, paneId, describeFn)                              \
    namespace {                                                                    \
    void name##State(Json& o) { Form f(o); describeFn(f); }                        \
    void name##Act(const Msg& m) { Form f(m); describeFn(f); }                     \
    }                                                                              \
    const PageModel name{paneId, name##State, name##Act};

} // namespace uf8::webui
