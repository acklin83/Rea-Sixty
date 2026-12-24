// The Learn-HUD's menus and its two dialogs (Model_Hud.cpp has the rest and
// says how the page is arranged).
//
// Entry for entry what the script's menus hold (drawContextMenu,
// drawControlContextMenu, drawUf8ControlContextMenu, drawUf8BankContextMenu,
// drawUf8StripColPopups, drawUf1ControlContextMenu, EXT.menu, drawPushCycle,
// drawCurveEditor), in their order and with their conditions. An entry sends
// the command the script sends.
//
// ⇨ WHERE A PART IS FX LEARN'S, IT IS FX LEARN'S HERE:
//   - A push / step cycle's lines are the page's one list of them
//     (Model_FxLearn.h, fxlStepRows): a line is dragged by its handle. The
//     script has an up and a down button per line, because a menu of its own
//     cannot drag. A drop n lines away sends n of the script's "move" commands.
//   - The curve editor's canvas is the page's one (fxlCurveCanvas), and where a
//     point lands and what Linear, Log, Exp and Reset all set is FX Learn's own
//     rule (hudweb::curve…, SettingsScreen.cpp), not a second copy of it. The
//     script has the same numbers a second time.
//   - The ten colours are the surfaces' key colours (fxlweb::ledPalette), one
//     click each.
//
// ⇨ NOT THE SCRIPT'S:
//   - A name is typed into a dialog of the page; the script opens REAPER's.
//     Title and caption are the script's.
//   - A V-Pot bank's menu marks the bank's colour among the ten; the script
//     shows it in a swatch of its own beside "Colour".
//   - A UF1 cell's "Display name" stands where a name can be kept (a cell
//     that drives a parameter bound here). The script shows the field on every
//     cell and drops what is typed on the others.
//   - "V-Pot mode" ticks what the V-Pot's tuning says (0, 1, 2). The script
//     reads the mode off the cell's assignment, which knows Toggle or not, so
//     it never ticks "Step cycle (turn)".
//   - While the curve editor is open on a UC1 knob, the extension keeps
//     publishing the layer the menu was opened on. The script lets go of it
//     with the menu, and then draws the Normal layer's curve while it edits
//     another layer's.
//
// ⇨ ODDITY OF THE SCRIPT, KEPT: "Reset feel to default" is the last entry
// inside "Feel presets" in the UC1's and the UF8's menu, and stands after it
// in the UF1's.
#include "Model_Hud.h"

#include "Model_FxLearn.h"
#include "WebUiModel.h"

#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace uf8::webui::hud {

namespace {

namespace bw = uf8::fxlweb;

bool menuOpen(const Ui& u, Menu m)
{
    return u.menu == m && openPopup() == kMenuId;
}

// A device's control as its commands name it: the UC1's by control and layer,
// the UF8's by strip, the UF1's by position and row.
struct Target {
    int device = 0;   // 0 UC1, 1 UF8, 2 UF1
    int a = -1, b = 0;
};
const char* prefixOf(const Target& t) { return t.device == 1 ? "uf8" : t.device == 2 ? "uf1" : ""; }
std::string atOf(const Target& t)
{
    return t.device == 1 ? std::to_string(t.a) : std::to_string(t.a) + ";" + std::to_string(t.b);
}
// "<prefix><verb>;<target>[;<rest>]": "field;12;0;1;0.250000", "uf8feelapply;3;2".
void send(const Target& t, const char* verb, const std::string& rest = {})
{
    hw::command(std::string(prefixOf(t)) + verb + ";" + atOf(t) + (rest.empty() ? "" : ";" + rest));
}
// One tuning field of a knob: 0 polarity, 1 Min, 2 Max, 4 the push reset value,
// 5 / 6 / 7 the value the parameter has now as Min / Max / push reset, 8 the
// range back to 0..1, 9 the feel back to its default, 10 this feel onto every
// mapping (SettingsScreen.cpp, hudSetField_).
void field(const Target& t, int which, double v)
{
    send(t, "field", fmt("%d;%.6f", which, v));
}

// ── What the menus of a knob share ───────────────────────────────────────────

void polarity(Form& f, const std::string& k, const Target& t, const hw::Detail& d)
{
    f.menuItem((k + "uni").c_str(), "Polarity: Unipolar (0 \xE2\x86\x92 1)", [t] { field(t, 0, 0); }, true, /*checked*/ d.pol == 0);
    f.menuItem((k + "bi").c_str(), "Polarity: Bipolar (\xE2\x88\x92 0.5 +)", [t] { field(t, 0, 1); }, true, /*checked*/ d.pol == 1);
}

// "Knob travel:" with Min, Max, their "Set" (the value the parameter has now)
// and "Reset range".
void travel(Form& f, const std::string& k, const Target& t, const hw::Detail& d)
{
    f.text("Knob travel:");
    f.slider((k + "min").c_str(), "Min", d.rmin, 0.0, 1.0, 3, [t](double v) { field(t, 1, v); });
    f.button((k + "minset").c_str(), "Set", [t] { field(t, 5, 0); }, /*same*/ true);
    f.slider((k + "max").c_str(), "Max", d.rmax, 0.0, 1.0, 3, [t](double v) { field(t, 2, v); });
    f.button((k + "maxset").c_str(), "Set", [t] { field(t, 6, 0); }, /*same*/ true);
    f.button((k + "rangereset").c_str(), "Reset range", [t] { field(t, 8, 0); });
    if (d.stepped) f.note(fmt("stepped \xE2\x80\xA2 %d values", d.nsteps), 0, /*same*/ true);
}

void pushReset(Form& f, const std::string& k, const Target& t, const hw::Detail& d, const char* heading)
{
    f.text(heading);
    f.slider((k + "dn").c_str(), "", d.dn, 0.0, 1.0, 3, [t](double v) { field(t, 4, v); });
    f.button((k + "dncapture").c_str(), "Capture", [t] { field(t, 7, 0); }, /*same*/ true);
    if (d.pol == 1) f.button((k + "dncentre").c_str(), "0.5", [t] { field(t, 4, 0.5); }, /*same*/ true);
}

void advanced(Form& f, const std::string& k, const Target& t)
{
    f.menuItem((k + "advanced").c_str(), "Advanced\xE2\x80\xA6 (curve + sensitivity)", [t] {
        ui().curve  = {t.device, t.a, t.b};
        ui().dialog = Dialog::Curve;
    });
}

// "Save feel to", "Apply feel from", "Clear preset": the ten presets are the
// same for every control.
void feelPresets(Form& f, const std::string& k, const Target& t)
{
    const std::vector<hw::FeelPreset> presets = hw::feel();
    if (f.subBegin("Save feel to")) {
        for (size_t s = 0; s < presets.size(); ++s) {
            const hw::FeelPreset& fp = presets[s];
            const std::string label = fmt("Slot %d%s", static_cast<int>(s) + 1, fp.used ? ("  \xE2\x80\xA2  " + fp.name).c_str() : "  (empty)");
            f.menuItem((k + "feelsave" + std::to_string(s)).c_str(), label, [t, s, fp] {
                Ui& u = ui();
                u.ask       = Ask::Feel;
                u.askDevice = t.device;
                u.askA      = t.a;
                u.askB      = t.b;
                u.askC      = static_cast<int>(s);
                u.askText   = fp.used ? fp.name : std::string();
                u.dialog    = Dialog::Prompt;
            });
        }
    }
    f.subEnd();
    bool any = false;
    for (const hw::FeelPreset& fp : presets) any = any || fp.used;
    if (f.subBegin("Apply feel from")) {
        for (size_t s = 0; s < presets.size(); ++s) {
            if (!presets[s].used) continue;
            f.menuItem((k + "feelapply" + std::to_string(s)).c_str(), fmt("Slot %d: %s", static_cast<int>(s) + 1, presets[s].name.c_str()),
                       [t, s] { send(t, "feelapply", std::to_string(s)); });
        }
        if (!any) f.menuItem((k + "feelapplynone").c_str(), "(no saved presets)", [] {}, /*enabled*/ false);
    }
    f.subEnd();
    // Clearing a preset is the same for every control: one verb.
    if (f.subBegin("Clear preset")) {
        for (size_t s = 0; s < presets.size(); ++s) {
            if (!presets[s].used) continue;
            f.menuItem((k + "feelclear" + std::to_string(s)).c_str(), fmt("Slot %d: %s", static_cast<int>(s) + 1, presets[s].name.c_str()),
                       [s] { hw::command("feelclear;" + std::to_string(s)); });
        }
        if (!any) f.menuItem((k + "feelclearnone").c_str(), "(none)", [] {}, /*enabled*/ false);
    }
    f.subEnd();
}

// A push / step cycle: the steps, with a tick each and an x for one added by
// hand, the button that takes the list back, and "+ Add step" with a menu per
// parameter that has options. `at`: the control as the push commands name it
// ("12;0", a strip, a position).
void pushCycle(Form& f, const std::string& k, int device, int key, const std::string& at, const char* resetLabel)
{
    const char* const verb = device == 1 ? "uf8push" : device == 2 ? "uf1push" : "push";
    const hw::Push* pd = hw::push(device);
    // The extension answers for the control that asked; until it has, or while
    // it still answers for another one: nothing to show yet.
    if (!pd || pd->key != key) {
        f.note("Loading\xE2\x80\xA6");
        return;
    }
    if (pd->steps.empty() && pd->params.empty()) {
        f.note("No discrete options on this plug-in");
        return;
    }
    if (!pd->steps.empty()) {
        f.note("Steps \xC2\xB7 untick to exclude:");
        std::vector<bw::StepRow> rows;
        std::vector<bool>        enabled;
        for (const hw::PushStep& s : pd->steps) {
            rows.push_back({s.label, s.enabled, s.foreign});
            enabled.push_back(s.enabled);
        }
        const std::string head = std::string(verb);
        fxlStepRows(f, k + "steps", rows, [head, at, enabled](char what, int a, int b) {
            if (what == 't') {
                // The command flips the tick: sent only where it is not as wanted.
                if (enabled[static_cast<size_t>(a)] != (b != 0)) hw::command(head + "toggle;" + at + ";" + std::to_string(a));
            } else if (what == 'x') {
                hw::command(head + "remove;" + at + ";" + std::to_string(a));
            } else if (what == 'm') {
                // The command moves a line by one: a drop further away is so many of them.
                const int dir = b > a ? 1 : -1;
                for (int cur = a; cur != b; cur += dir) hw::command(head + "move;" + at + ";" + std::to_string(cur) + ";" + std::to_string(dir));
            }
        });
        if (f.done()) return;
        f.button((k + "stepreset").c_str(), resetLabel, [head, at] { hw::command(head + "reset;" + at); });
        if (f.done()) return;
    }
    if (pd->params.empty()) return;
    f.separator();
    if (f.subBegin("+ Add step")) {
        for (const hw::PushParam& p : pd->params) {
            if (f.subBegin(p.name)) {
                for (size_t i = 0; i < p.options.size(); ++i) {
                    // A pick keeps the menu open: several steps are added in a row.
                    const std::string cmd = std::string(verb) + "add;" + at + ";" + std::to_string(p.param) + ";" + fmt("%.6f", p.options[i].norm);
                    f.choice((k + "stepadd:" + std::to_string(p.param) + ":" + std::to_string(i)).c_str(), p.options[i].label, false,
                             [cmd] { hw::command(cmd); });
                }
            }
            f.subEnd();
            if (f.done()) break;
        }
    }
    f.subEnd();
}

// The dialog that asks for a text.
void ask(Ask what, int a, int b, const std::string& seed)
{
    Ui& u = ui();
    u.ask     = what;
    u.askA    = a;
    u.askB    = b;
    u.askText = seed;
    u.dialog  = Dialog::Prompt;
}

// ── The body's menu ──────────────────────────────────────────────────────────

void favouriteRows(Form& f, const std::string& k, const hw::Fav& fav)
{
    f.menuItem((k + "favnone").c_str(), "None", [] { hw::command("csfav;-1"); }, true, /*checked*/ fav.cur < 0);
    f.separator();
    for (int i = 0; i < 8; ++i) {
        const std::string label = fav.slots[i].used ? fmt("%d  \xE2\x80\x94  %s", i + 1, fav.slots[i].label.c_str()) : fmt("%d  \xE2\x80\x94  (empty)", i + 1);
        f.menuItem((k + "fav" + std::to_string(i)).c_str(), label, [i] { hw::command("csfav;" + std::to_string(i)); }, true, /*checked*/ fav.cur == i);
    }
}

void mainMenu(Form& f, Ui& u)
{
    const std::string k = "mn:main:";
    const bool mockup = mockupView();
    if (f.subBegin("View")) {
        f.menuItem((k + "list").c_str(), "List", [] { setExt("hud_imgui_view", "list", true); }, true, /*checked*/ !mockup);
        f.menuItem((k + "mockup").c_str(), "Mockup", [] { setExt("hud_imgui_view", "mockup", true); }, true, /*checked*/ mockup);
    }
    f.subEnd();
    const bool params = extOn("hud_imgui_params"), extOpen = extOn("hud_imgui_ext"), touch = extOn("hud_touch_learn");
    f.menuItem((k + "params").c_str(), "Parameter List", [params] { setExt("hud_imgui_params", params ? "0" : "1", true); }, true, /*checked*/ params);
    f.menuItem((k + "ext").c_str(), "UC1 EXT FUNCS", [extOpen] { setExt("hud_imgui_ext", extOpen ? "0" : "1", true); }, true, /*checked*/ extOpen);
    // For this session only, so it never leaves the surface inert after a restart.
    f.menuItem((k + "touch").c_str(), "Touch to Learn", [touch] { setExt("hud_touch_learn", touch ? "0" : "1", false); }, true, /*checked*/ touch);
    if (f.done()) return;

    if (f.subBegin("Text size (list)")) {
        struct Size {
            const char* label;
            const char* value;
            double      scale;
        };
        static const Size kSizes[] = {{"XS", "0.75", 0.75}, {"S", "0.88", 0.88}, {"Medium", "1.0", 1.0}, {"L", "1.2", 1.2}, {"XL", "1.45", 1.45}};
        const double fs = fontScale();
        for (const Size& sz : kSizes)
            f.menuItem((k + "size" + sz.label).c_str(), sz.label, [sz] { setExt("hud_imgui_font", sz.value, true); }, true,
                       /*checked*/ std::fabs(fs - sz.scale) < 0.01);
    }
    f.subEnd();
    const bool white = extOn("hud_text_white");
    if (f.subBegin("Text colour")) {
        f.menuItem((k + "colourtab").c_str(), "CS / BC colour", [] { setExt("hud_text_white", "0", true); }, true, /*checked*/ !white);
        f.menuItem((k + "colourwhite").c_str(), "White", [] { setExt("hud_text_white", "1", true); }, true, /*checked*/ white);
    }
    f.subEnd();
    if (f.done()) return;
    // The focused track's Channel Strip into one of the eight favourite slots.
    // A Channel Strip's matter, so not on the UF8 tab; greyed without one.
    if (u.tab != Tab::Uf8) {
        const hw::Fav fav = hw::fav(false);
        if (f.subBegin("CS Favourite", fav.has)) favouriteRows(f, k, fav);
        f.subEnd();
        if (f.done()) return;
    }
    f.separator();
    f.menuItem((k + "close").c_str(), "Close HUD", [] { hw::close(); });
}

// ── A UC1 control's menu ─────────────────────────────────────────────────────

void uc1Menu(Form& f, Ui& u)
{
    const int idx = u.ctxIdx, layer = u.ctxLayer;
    const std::string slot = hw::uc1Slot(idx);
    if (slot.empty()) return;
    const Target t{0, idx, layer};
    const std::string k = "mn:" + slot + ":";
    const std::map<int, hw::Assign> asn = hw::uc1Assign();
    const auto a = asn.find(idx);
    const bool mapped = a != asn.end();
    // Its tuning is there while it is a knob bound on this layer, on a map of the user's.
    const std::map<int, hw::Detail> details = hw::uc1Detail();
    const auto d = details.find(idx);
    const bool knob = d != details.end();
    std::string title = "Control " + std::to_string(idx);
    for (const hw::Uc1Control& c : hw::uc1Controls())
        if (c.idx == idx) title = c.label;
    if (mapped) title += "  \xE2\x86\x92  " + a->second.name;
    f.note(title);
    f.separator();
    f.menuItem((k + "learn").c_str(), "Learn (wiggle a parameter)", [idx] { hw::command("learn;" + std::to_string(idx)); });
    // From here down to "Unbind" there is nothing to act on while it is unbound.
    f.menuItem((k + "inv").c_str(), "Invert", [t] { send(t, "invert"); }, mapped, /*checked*/ mapped && a->second.inv);
    if (f.done()) return;
    if (knob) {
        f.separator();
        polarity(f, k, t, d->second);
        f.separator();
        travel(f, k, t, d->second);
        if (f.done()) return;
        f.separator();
        pushReset(f, k, t, d->second, "Push reset value (UF8 mirror):");
        f.separator();
        advanced(f, k, t);
        if (f.done()) return;
    }
    f.separator();
    const std::string seed = mapped ? a->second.name : std::string();
    f.menuItem((k + "rename").c_str(), "Rename\xE2\x80\xA6 (display label)", [idx, layer, seed] { ask(Ask::Control, idx, layer, seed); }, mapped);
    if (f.done()) return;
    if (knob) {
        f.separator();
        if (f.subBegin("Feel presets")) {
            feelPresets(f, k, t);
            f.menuItem((k + "feelreset").c_str(), "Reset feel to default", [t] { field(t, 9, 0); });
            f.menuItem((k + "feelall").c_str(), "Apply this feel to all mappings", [t] { field(t, 10, 0); });
        }
        f.subEnd();
        if (f.done()) return;
    }
    f.separator();
    f.menuItem((k + "unbind").c_str(), "Unbind", [t] { send(t, "unbind"); }, mapped);
    if (f.done()) return;
    // A button that can step through a parameter's options. Not greyed while
    // unbound: a cycle can be built on a button that drives nothing yet.
    if (hw::pushButtons().count(idx)) {
        f.separator();
        if (f.subBegin("Push cycle")) pushCycle(f, k, 0, idx, atOf(t), "Reset (cycle all)");
        f.subEnd();
    }
}

// ── A UF8 cell's menu ────────────────────────────────────────────────────────

void uf8CellMenu(Form& f, Ui& u)
{
    const int kind = u.ctxKind, strip = u.ctxStrip;
    const std::string slot = uf8Slot(kind, strip);
    if (slot.empty() || strip < 0 || strip > 7) return;
    const Target t{1, strip, 0};
    const std::string k = "mn:" + slot + ":";
    const std::string at = std::to_string(kind) + ";" + std::to_string(strip);
    const std::map<int, hw::Uf8Cell> asn = hw::uf8Assign();
    const auto a = asn.find(kind * 8 + strip);
    const bool mapped = a != asn.end() && !a->second.name.empty();
    std::string title = std::string(uf8KindName(kind)) + " " + std::to_string(strip + 1);
    if (mapped) title += "  \xE2\x86\x92  " + a->second.name;
    f.note(title);
    f.separator();
    f.menuItem((k + "learn").c_str(), "Learn (wiggle a parameter)", [at] { hw::command("uf8learn;" + at); });
    f.menuItem((k + "inv").c_str(), "Invert", [at] { hw::command("uf8invert;" + at); }, mapped, /*checked*/ mapped && a->second.inv);
    if (f.done()) return;
    // The V-Pot's full tuning, while it is bound. Faders have none: a motor
    // fader fights a curve's echo.
    const std::map<int, hw::Detail> details = hw::uf8Detail();
    const auto d = kind == 0 ? details.find(strip) : details.end();
    const bool tuned = d != details.end();
    if (kind == 0) {
        const int mode = tuned ? d->second.mode : mapped ? a->second.mode : -1;
        if (f.subBegin("V-Pot mode", mapped)) {
            static const char* const kModes[3] = {"Value (continuous)", "Toggle (push on/off)", "Step cycle (turn)"};
            for (int m = 0; m < 3; ++m)
                f.menuItem((k + "mode" + std::to_string(m)).c_str(), kModes[m], [strip, m] {
                    hw::command("uf8vmode;" + std::to_string(strip) + ";" + std::to_string(m));
                }, true, /*checked*/ mode == m);
        }
        f.subEnd();
        if (f.done()) return;
    }
    if (tuned) {
        const bool value = d->second.mode == 0;
        // Polarity and the push reset value belong to a V-Pot that turns a value.
        if (value) {
            f.separator();
            polarity(f, k, t, d->second);
        }
        f.separator();
        travel(f, k, t, d->second);
        if (f.done()) return;
        if (value) {
            f.separator();
            pushReset(f, k, t, d->second, "Push reset value:");
        }
        f.separator();
        advanced(f, k, t);
        if (f.done()) return;
        f.separator();
        if (f.subBegin("Feel presets")) {
            feelPresets(f, k, t);
            f.menuItem((k + "feelreset").c_str(), "Reset feel to default", [t] { field(t, 9, 0); });
        }
        f.subEnd();
        if (f.done()) return;
    }
    // Binds the strips to the right of this one, parameter after parameter.
    f.menuItem((k + "fillseq").c_str(), "Fill sequential \xE2\x86\x92", [at] { hw::command("uf8fill;" + at); }, mapped && strip < 7);
    f.menuItem((k + "unbind").c_str(), "Unbind", [at] { hw::command("uf8unbind;" + at); }, mapped);
    if (f.done()) return;
    if (kind == 0) {
        f.separator();
        if (f.subBegin("Step cycle")) pushCycle(f, k, 1, strip, std::to_string(strip), "Clear steps");
        f.subEnd();
    }
}

// ── A UF8 V-Pot bank's menu, and a colour bar's colours ──────────────────────

// Where `rgb` stands among the key colours, -1 = it is none of them.
int paletteIndex(int rgb)
{
    const std::vector<int> colours = bw::ledPalette();
    for (size_t i = 0; i < colours.size(); ++i)
        if ((colours[i] & 0xFFFFFF) == (rgb & 0xFFFFFF)) return static_cast<int>(i);
    return -1;
}
std::string hex6(int rgb) { return fmt("%06X", rgb & 0xFFFFFF); }
int paletteRgb(int index)
{
    const std::vector<int> colours = bw::ledPalette();
    return (index >= 0 && index < static_cast<int>(colours.size())) ? colours[static_cast<size_t>(index)] : 0;
}

void uf8BankMenu(Form& f, Ui& u)
{
    const int bank = u.ctxBank;
    if (bank < 0 || bank > 7) return;
    const std::string k = "mn:tsk_" + std::to_string(bank + 1) + ":";
    const hw::Uf8Bank cur = hw::uf8Banks()[static_cast<size_t>(bank)];
    std::string title = "V-Pot Bank " + std::to_string(bank + 1);
    if (!cur.label.empty()) title += "  \xE2\x86\x92  " + cur.label;
    f.note(title);
    f.separator();
    f.menuItem((k + "rename").c_str(), "Rename\xE2\x80\xA6", [bank, cur] { ask(Ask::Bank, bank, 0, cur.label); });
    f.menuItem((k + "clearname").c_str(), "Clear name", [bank] { hw::command("uf8bankname;" + std::to_string(bank) + ";"); }, !cur.label.empty());
    if (f.done()) return;
    // The bank's colour: the LED of its soft-key.
    f.separator();
    f.text("Colour");
    fxlSwatches(f, k + "colour", cur.colour >= 0 ? paletteIndex(cur.colour) : -1, [bank](int i) {
        hw::command("uf8bankcolour;" + std::to_string(bank) + ";" + hex6(paletteRgb(i)));
        openPopup().clear();
    });
    if (f.done()) return;
    // ONE colour for the bar in the display of all eight strips of the bank shown.
    f.separator();
    f.text("Bar colour (all)");
    f.button((k + "bardefault").c_str(), "Default", [] {
        hw::command("uf8stripcolfill;000000");
        openPopup().clear();
    }, /*same*/ true);
    fxlSwatches(f, k + "barcolour", -1, [](int i) {
        hw::command("uf8stripcolfill;" + hex6(paletteRgb(i)));
        openPopup().clear();
    });
}

// A click on a strip's colour bar: this strip's colour. A right click: one
// colour for all eight. "Default" and "Clear all" take the colour away.
void uf8BarColours(Form& f, Ui& u, bool all)
{
    const int strip = u.ctxBar;
    if (strip < 0 || strip > 7) return;
    const std::string k = std::string(all ? "mn:barall_" : "mn:bar_") + std::to_string(strip + 1) + ":";
    const std::string verb = all ? std::string("uf8stripcolfill;") : "uf8stripcol;" + std::to_string(strip) + ";";
    f.note(all ? std::string("Fill all strips (this bank)") : "Strip " + std::to_string(strip + 1) + " bar colour");
    f.separator();
    f.button((k + "default").c_str(), all ? "Clear all" : "Default", [verb] {
        hw::command(verb + "000000");
        openPopup().clear();
    });
    const int now = all ? 0 : hw::uf8StripColours()[static_cast<size_t>(strip)];
    fxlSwatches(f, k + "pick", now ? paletteIndex(now) : -1, [verb](int i) {
        hw::command(verb + hex6(paletteRgb(i)));
        openPopup().clear();
    });
}

// ── A UF1 cell's menu ────────────────────────────────────────────────────────

void uf1Menu(Form& f, Ui& u)
{
    const bool sk = u.ctxUf1Sk;
    const int  pos = u.ctxUf1Pos, layer = u.ctxUf1Layer;
    if (pos < 0) return;
    const hw::Uf1 u1 = hw::uf1();
    const auto& cells = sk ? u1.softKeys : u1.vpots;
    const auto  at    = cells.find(pos);
    const hw::Uf1Cell* cell = at != cells.end() ? &at->second : nullptr;
    const Target t{2, pos, sk ? 1 : 0};
    const std::string arg = atOf(t);
    // The position in the id, not only the cell: the same cell of another page is another control.
    const std::string k = "mn:" + uf1Slot(sk, pos) + ":" + (pos >= 4 ? "p" + std::to_string(pos / 4) + ":" : "");
    std::string title = std::string(sk ? "Soft-key " : "V-Pot ") + std::to_string(pos % 4 + 1) + "  (page " + std::to_string(pos / 4 + 1) + ")";
    if (cell) title += "  \xE2\x86\x92  " + (cell->label.empty() ? "param " + std::to_string(cell->param) : cell->label);
    f.note(title);
    f.separator();
    // A factory strip has no map of the user's: nothing below can act on it,
    // and the menu does not promise what cannot happen.
    const bool can = !u1.factory;
    if (u1.factory) {
        f.note("Factory map \xE2\x80\x94 not editable");
        f.separator();
    }
    f.menuItem((k + "learn").c_str(), "Learn\xE2\x80\xA6", [arg] { hw::command("uf1learn;" + arg); }, can);
    if (f.done()) return;
    if (sk) {
        // A fixed action on the key, in place of a parameter.
        f.separator();
        if (f.subBegin("Action", can)) {
            static const struct { int special; const char* label; } kActions[] = {
                {0, "Plug-in parameter"}, {3, "SSL Strip Mode"}, {4, "SSL Strip Mode + GUI"}, {1, "HQ Mode"}, {2, "A/B compare"},
            };
            for (const auto& a : kActions)
                f.menuItem((k + "action" + std::to_string(a.special)).c_str(), a.label, [pos, special = a.special] {
                    hw::command("uf1special;" + std::to_string(pos) + ";" + std::to_string(special));
                });
        }
        f.subEnd();
        if (f.done()) return;
        // The key's LED colour. A V-Pot has no LED.
        f.separator();
        if (f.subBegin("LED colour", can)) {
            fxlSwatches(f, k + "led", cell && cell->led ? paletteIndex(cell->led) : -1,
                        [pos](int i) { hw::command("uf1ledcol;" + std::to_string(pos) + ";" + hex6(paletteRgb(i))); });
            f.separator();
            f.menuItem((k + "lednone").c_str(), "No colour (state only)", [pos] { hw::command("uf1ledcol;" + std::to_string(pos) + ";000000"); });
        }
        f.subEnd();
        if (f.done()) return;
        // A soft-key steps; a V-Pot turns.
        f.separator();
        if (f.subBegin("Push cycle", can)) pushCycle(f, k, 2, pos, std::to_string(pos), "Clear steps (plain toggle)");
        f.subEnd();
        if (f.done()) return;
    }
    if (cell) {
        f.menuItem((k + "invert").c_str(), "Invert", [arg] { hw::command("uf1invert;" + arg); }, can, /*checked*/ cell->inv);
        // The parameter is copied onto a UC1 slot the user picks, on the layer
        // held when this menu opened; it keeps its place on the UF1.
        if (f.subBegin("Send to UC1", can)) {
            const hw::Uc1Slots slots = hw::uf1Uc1Slots();
            if (!slots.has) {
                f.note("Loading\xE2\x80\xA6");
            } else if (slots.noDomain) {
                f.note("This map has no UC1 domain");
                f.note("(set one on the FX-Learn page)");
            } else {
                for (const hw::Uc1Slot& s : slots.slots) {
                    std::string label = s.name;
                    if (s.param >= 0) label += "  \xE2\x86\x92 " + (s.bound.empty() ? "param " + std::to_string(s.param) : s.bound);
                    f.menuItem((k + "touc1:" + std::to_string(s.linkIdx)).c_str(), label, [arg, linkIdx = s.linkIdx, layer] {
                        hw::command("uf1touc1;" + arg + ";" + std::to_string(linkIdx) + ";" + std::to_string(layer));
                    });
                }
            }
        }
        f.subEnd();
        if (f.done()) return;
        // A V-Pot's full tuning. The UF1's V-Pots do push, and the press writes
        // the push reset value.
        const std::map<int, hw::Detail> details = hw::uf1Detail();
        const auto d = sk ? details.end() : details.find(pos);
        if (d != details.end() && can) {
            f.separator();
            polarity(f, k, t, d->second);
            f.separator();
            travel(f, k, t, d->second);
            if (f.done()) return;
            f.separator();
            pushReset(f, k, t, d->second, "Push reset value:");
            f.separator();
            advanced(f, k, t);
            if (f.done()) return;
            f.separator();
            if (f.subBegin("Feel presets")) feelPresets(f, k, t);
            f.subEnd();
            f.menuItem((k + "feelreset").c_str(), "Reset feel to default", [t] { field(t, 9, 0); });
            if (f.done()) return;
        }
    }
    // The name is typed here, into the menu. As many characters as the UF1
    // shows before its value zone begins. It stands where a name can be kept:
    // on a cell that drives a parameter bound HERE (the extension keeps none
    // for an empty cell, for one the plug-in's own map fills, or for a key
    // with a fixed action).
    if (cell && cell->param >= 0 && !cell->inherited && can) {
        f.separator();
        f.text(sk ? "Display name (13 chars)" : "Display name (11 chars)");
        f.input((k + "name").c_str(), "", cell->label, "", [arg](const std::string& text) { hw::command("uf1rename;" + arg + ";" + text); },
                nullptr, 0, false, 160);
        if (f.done()) return;
    }
    if (cell) {
        f.separator();
        f.menuItem((k + "unbind").c_str(), "Unbind", [arg] { hw::command("uf1unbind;" + arg); }, can);
    }
}

// ── An EXT FUNCS cell's menu ─────────────────────────────────────────────────

void extMenu(Form& f, Ui& u)
{
    const int slot = u.ctxExt;
    if (slot < 0) return;
    const std::string k = "mn:ext_" + std::to_string(slot + 1) + ":";
    hw::ExtFunc cur;
    cur.slot = slot;
    for (const hw::ExtFunc& e : hw::extFuncs())
        if (e.slot == slot) cur = e;
    f.text("EXT FUNCS " + std::to_string(slot + 1));
    f.separator();
    // The name heads the UC1's display for the slot and, cut short, stands in
    // its carousel: an empty one is allowed.
    f.menuItem((k + "rename").c_str(), "Rename\xE2\x80\xA6", [slot, cur] { ask(Ask::Ext, slot, 0, cur.name); });
    f.menuItem((k + "clear").c_str(), "Clear parameter", [slot] { hw::command("extfunc;" + std::to_string(slot) + ";-1"); }, cur.param >= 0);
    f.separator();
    f.menuItem((k + "how").c_str(), "Pick a param in the list, then click a cell", [] {}, /*enabled*/ false);
}

// ── The dialogs ──────────────────────────────────────────────────────────────

// A dialog in front of the page: its line, and whether it is the open one.
// Form::dialogEnd() follows either way. Which one is open is the HUD's own
// (Ui::dialog), not openPopup(): that one is shared with the settings window,
// where a list folding out would close it.
bool dialogItem(Form& f, const char* id, bool open, const char* title)
{
    f.custom("dialog", id, [&](Json& o) { o.kv("v", open).kv("title", title); }, [](const Msg&) {});
    return open;
}

struct AskTexts {
    const char* title;
    const char* caption;
    int         maxLen;
};
AskTexts askTexts(Ask what)
{
    switch (what) {
        case Ask::Control: return {"Rename control", "Display name (empty = default):", 0};
        case Ask::Feel:    return {"Save feel preset", "Name:", 0};
        case Ask::Bank:    return {"Rename V-Pot bank", "Bank name (empty = number):", 0};
        case Ask::Ext:     return {"EXT FUNCS name", "Name (empty = none):", 0};
        case Ask::Name:    break;
    }
    return {"Plug-in name", "Short name (max 12)", 12};
}

// OK, or Enter: the text goes out as the command it was asked for.
void askCommit(Ui& u)
{
    // ';' parts a command's fields, and a line break ends it.
    std::string text = u.askText;
    for (char& c : text)
        if (c == ';' || c == '\n') c = ' ';
    switch (u.ask) {
        case Ask::Name: {
            // Twelve at most, and not half a character.
            if (text.size() > 12) {
                size_t cut = 12;
                while (cut > 0 && (static_cast<unsigned char>(text[cut]) & 0xC0) == 0x80) --cut;
                text.resize(cut);
            }
            hw::command(std::string("setshort;") + static_cast<char>(u.askA) + ";" + text);
        } break;
        case Ask::Control:
            hw::command("rename;" + std::to_string(u.askA) + ";" + std::to_string(u.askB) + ";" + text);
            break;
        case Ask::Feel:
            send(Target{u.askDevice, u.askA, u.askB}, "feelsave", std::to_string(u.askC) + ";" + text);
            break;
        case Ask::Bank:
            hw::command("uf8bankname;" + std::to_string(u.askA) + ";" + text);
            break;
        case Ask::Ext:
            hw::command("extfuncname;" + std::to_string(u.askA) + ";" + text);
            break;
    }
    u.dialog = Dialog::None;
}

void askDialog(Form& f, Ui& u)
{
    const AskTexts tx = askTexts(u.ask);
    if (dialogItem(f, "dlg_ask", u.dialog == Dialog::Prompt, tx.title)) {
        f.text(tx.caption);
        f.input("ask_text", "", u.askText, "", [&u](const std::string& text) { u.askText = text; }, nullptr, 0, /*focus*/ true, 260, false, tx.maxLen);
        f.button("ask_ok", "OK", [&u] { askCommit(u); });
        f.button("ask_cancel", "Cancel", [&u] { u.dialog = Dialog::None; }, /*same*/ true);
        fxlKeys(f, "ask_keys", false, /*enter*/ true, [&u](const std::string& key) {
            if (key == "enter" && u.dialog == Dialog::Prompt) askCommit(u);
        });
    }
    f.dialogEnd();
}

// "Curve editor": the sensitivity, and for a parameter without steps the knob's
// travel as a curve with points to set, move and take away.
void curveDialog(Form& f, Ui& u)
{
    const hw::CurveTarget t = u.curve;
    const std::map<int, hw::Detail> details = t.device == 1 ? hw::uf8Detail() : t.device == 2 ? hw::uf1Detail() : hw::uc1Detail();
    const auto at = details.find(t.a);
    // What it was opened for is gone (unbound, another plug-in): it closes.
    if (u.dialog == Dialog::Curve && at == details.end() && !f.acting()) u.dialog = Dialog::None;
    if (dialogItem(f, "dlg_curve", u.dialog == Dialog::Curve && at != details.end(), "Curve editor")) {
        const hw::Detail d = at->second;
        auto close = [&u] { u.dialog = Dialog::None; };
        f.text(d.stepped ? "Detent speed:" : "Sensitivity:");
        f.number("curve_sens", "", d.sens, 2, [t](double v) { hw::curveSetSensitivity(t, v); }, nullptr, "x", 0, /*same*/ true);
        f.button("curve_sens1", "1x", [t] { hw::curveSetSensitivity(t, 1.0); }, /*same*/ true);
        f.separator();
        if (!f.done() && d.stepped) {
            // A curve does not map onto steps.
            f.text(fmt("Stepped parameter \xE2\x80\x94 %d values. Curve disabled; "
                       "Min/Max snap to the step grid.", d.nsteps));
            f.separator();
            f.button("curve_close", "Close", close);
        } else if (!f.done()) {
            f.text("Knob travel curve:");
            fxlCurveCanvas(f, "curve_canvas", hw::curveShape(d), [t, d](char what, int point, double across, double up) {
                if (what == 'a')      hw::curveAddPoint(t, d, across, up);
                else if (what == 'm') hw::curveMovePoint(t, d, point, across, up);
                else if (what == 'r') hw::curveRemovePoint(t, d, point);
            });
            f.separator();
            f.button("curve_linear", "Linear", [t, d] { hw::curvePreset(t, d, 0); });
            f.button("curve_log", "Log", [t, d] { hw::curvePreset(t, d, 1); }, /*same*/ true);
            f.button("curve_exp", "Exp", [t, d] { hw::curvePreset(t, d, 2); }, /*same*/ true);
            f.button("curve_reset", "Reset all", [t, d] { hw::curvePreset(t, d, 3); }, /*same*/ true);
            f.note("Click empty: add point. Drag: move. Right-click: remove.");
            f.separator();
            f.button("curve_close", "Close", close);
        }
    }
    f.dialogEnd();
}

} // namespace

void floating(Form& f)
{
    Ui& u = ui();
    // What an open menu asks the extension for, as long as it is open: the step
    // list of its control, the UC1's slots for "Send to UC1", and the layer its
    // tuning is published for (the modifier is let go to walk the menu).
    if (!f.acting() && hw::live()) {
        const bool uc1 = menuOpen(u, Menu::Uc1), uf8 = menuOpen(u, Menu::Uf8Cell), uf1 = menuOpen(u, Menu::Uf1);
        hw::askPush(0, uc1 && hw::pushButtons().count(u.ctxIdx) ? u.ctxIdx : -1);
        hw::askPush(1, uf8 && u.ctxKind == 0 ? u.ctxStrip : -1);
        hw::askPush(2, uf1 && u.ctxUf1Sk ? u.ctxUf1Pos : -1);
        hw::askUc1Slots(uf1 ? u.ctxUf1Layer : -1);
        const bool curveOnUc1 = u.dialog == Dialog::Curve && u.curve.device == 0;
        hw::holdLayer(uc1 ? u.ctxLayer : curveOnUc1 ? u.curve.b : -1);
    }

    if (f.menu(kMenuId)) {
        switch (u.menu) {
            case Menu::Main:    mainMenu(f, u); break;
            case Menu::Uc1:     uc1Menu(f, u); break;
            case Menu::Uf8Cell: uf8CellMenu(f, u); break;
            case Menu::Uf8Bank: uf8BankMenu(f, u); break;
            case Menu::BarOne:  uf8BarColours(f, u, false); break;
            case Menu::BarAll:  uf8BarColours(f, u, true); break;
            case Menu::Uf1:     uf1Menu(f, u); break;
            case Menu::Ext:     extMenu(f, u); break;
            case Menu::None:    break;
        }
    }
    f.menuEnd();
    if (f.done()) return;

    askDialog(f, u);
    if (f.done()) return;
    curveDialog(f, u);
    if (f.done()) return;

    // ESC. The dialog in front goes first; then what listens (the line under a
    // listening control promises "Esc to cancel", so the listening goes before
    // a picked parameter and the filter), then the parameter picked, then the filter.
    const bool holds = u.dialog == Dialog::Curve || hw::uf8Learn() >= 0 || hw::uc1Learn().idx >= 0 || u.picked >= 0;
    fxlKeys(f, "keys", holds, false, [&u](const std::string& key) {
        if (key != "esc") return;
        if (u.dialog != Dialog::None)       u.dialog = Dialog::None;
        else if (hw::uf8Learn() >= 0)       hw::command("uf8cancel");
        else if (hw::uc1Learn().idx >= 0)   hw::command("cancel");
        else if (u.picked >= 0)             u.picked = -1;
        else if (!u.filter.empty())         u.filter.clear();
    });
}

} // namespace uf8::webui::hud
