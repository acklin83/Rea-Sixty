// The Bindings pane around its key editor: the UF8's layer row, the MIDI CC
// layer's editor in place of the drawing, the rows "View:", "Encoder mode:" and
// "Jog Mode:" above the editor, the jog wheel's page, the menu of a control and
// what a drag on the drawing reports.
//
// Every value, list, text that depends on something and every rule comes from
// the ImGui pane's own functions through webui/BindingsBackend_Layers.h. The
// arrangement follows the mockup Frank approved (23.12.2026).
//
// ⇨ WHERE IT DIFFERS FROM THE MOCKUP'S ARRANGEMENT:
//   - "Encoder mode:" and "Jog Mode:" are lists that fold out with a tick per
//     mode (visible on the device) beside its name, as the ImGui lists have;
//     the mockup draws a plain list.
//   - The rows above the editor stand in a card of their own over the editor's,
//     not inside it.
#include "Model_Bindings.h"

#include "BindingsBackend_Layers.h"

#include <cstdio>
#include <functional>
#include <string>
#include <vector>

namespace uf8::webui {

namespace {

namespace bw = uf8::bindweb;

// The menu a right click on a control opens, and the dialog "Save as" opens.
const char* const kTileMenuId   = "tilemenu";
const char* const kSaveAsDialog = "cc:saveasdlg";
// What is typed into the dialog's name field.
std::string g_presetName;

// A row of cells one of which is picked: the controls of a CC page, its pages'
// colours. `swatch`: the cell is its colour and has no text.
struct Cell {
    std::string text;
    bool        on = false;
    int         tint = -1;   // 0xRRGGBB, -1 = none
    bool        swatch = false;
};
void cells(Form& f, const std::string& id, const std::vector<Cell>& list, const std::function<void(int)>& pick)
{
    const int n = static_cast<int>(list.size());
    f.custom("cells", id.c_str(),
             [&list](Json& o) {
                 o.key("cells").arr();
                 for (const Cell& c : list) o.obj().kv("t", c.text).kv("on", c.on).kv("tint", c.tint).kv("sw", c.swatch).endObj();
                 o.endArr();
             },
             [pick, n](const Msg& m) {
                 const int i = static_cast<int>(m.num);
                 if (i >= 0 && i < n) pick(i);
             });
}

// One of a few, side by side, where the entries are only known at run time
// (Form::radio takes them written out).
void radioOf(Form& f, const char* id, int v, const std::vector<std::string>& options, const std::function<void(int)>& set)
{
    const int n = static_cast<int>(options.size());
    f.custom("radio", id,
             [&options, v](Json& o) {
                 o.kv("label", "").kv("tip", "").kv("indent", 0).kv("v", v).key("options").arr();
                 for (const std::string& s : options) o.str(s);
                 o.endArr();
             },
             [set, n](const Msg& m) {
                 const int i = static_cast<int>(m.num);
                 if (i >= 0 && i < n) set(i);
             });
}

// A list that folds out with, per mode, a tick (the mode is visible on the
// device) and its name to pick: "Encoder mode:" and "Jog Mode:".
void modeList(Form& f, const std::string& id, const std::string& shown, int width, const std::vector<bw::ModeEntry>& modes,
              const std::function<void(int, bool)>& setVisible, const std::function<void(int)>& pick)
{
    f.sameLine();
    if (f.popup(id.c_str(), shown, "", {}, false, /*field*/ true, width)) {
        for (const bw::ModeEntry& m : modes) {
            const int         mode = m.mode;
            const std::string mid  = id + ":" + std::to_string(mode);
            f.toggle((mid + ":vis").c_str(), "", m.visible, [setVisible, mode](bool on) { setVisible(mode, on); });
            f.sameLine();
            f.choice((mid + ":pick").c_str(), m.name, m.current, [pick, mode] {
                pick(mode);
                openPopup().clear();
            });
        }
    }
    f.popupEnd();
}

} // namespace

bool bindingsLayerRow(Form& f)
{
    const bw::LayerRow r = bw::layerRow();
    f.text("Editing: Layer " + std::to_string(r.layer + 1));
    f.sameLine();
    f.radio("layertype", "   Layer type", r.cc ? 1 : 0, {"REAPER", "MIDI CC"}, [](int i) { bw::setLayerCc(i == 1); },
            "MIDI CC: faders, V-Pots and keys send MIDI on this layer.");
    if (!r.cc) return false;
    // On a CC layer the drawing is not there, so the layer keys are here.
    for (int l = 0; l < 3; ++l)
        f.button(("layergo" + std::to_string(l)).c_str(), ("Layer " + std::to_string(l + 1)).c_str(), [l] { bw::pressLayerKey(l); },
                 /*same*/ true);
    return true;
}

void bindingsCcLayer(Form& f)
{
    const bw::CcEditor e = bw::ccEditor();
    const int kLabel = 110;   // the labels' column, as the grid's row names

    // The layer block: where the MIDI goes, where it comes back from, presets.
    f.section("", nullptr, /*wide*/ true);
    f.text("Output", 0, false, kLabel);
    for (size_t i = 0; i < e.outputs.size(); ++i) {
        const bw::CcOutput& o    = e.outputs[i];
        const std::string   name = o.name;
        // Named by the device: the list changes with what is plugged in.
        f.toggle(("cc:out:" + name).c_str(), o.label.c_str(), o.on, [name](bool on) { bw::ccSetOutput(name, on); },
                 o.tip.empty() ? nullptr : o.tip.c_str(), 0, /*same*/ true);
    }
    if (f.done()) return;

    f.text("Input", 0, false, kLabel);
    {
        std::vector<Form::Option> options;
        std::vector<std::string>  names;
        int cur = -1;
        for (const bw::CcInput& in : e.inputs) {
            if (in.name == e.input && cur < 0) cur = static_cast<int>(options.size());
            options.push_back({in.label});
            names.push_back(in.name);
        }
        // A stored device REAPER does not list any more stands in the field, not to pick.
        if (cur < 0) {
            options.push_back({e.input, /*off*/ true});
            cur = static_cast<int>(options.size()) - 1;
        }
        f.combo("cc:input", "", cur, options, [names](int i) { bw::ccSetInput(names[static_cast<size_t>(i)]); },
                "Where the hardware reports its controls back. The faders follow it.", 0, /*same*/ true);
    }
    if (!e.inputStatus.empty()) f.note(e.inputStatus, 0, /*same*/ true);
    f.toggle("cc:follow", "Follow CC in REAPER", e.follow, [](bool on) { bw::ccSetFollow(on); },
             "Faders follow the CC lanes of the selected track while REAPER plays.");
    f.text("Default channel", 0, false, kLabel);
    f.number("cc:defch", "", e.defaultChannel, 0, [](double v) { bw::ccSetDefaultChannel(static_cast<int>(v)); }, nullptr, nullptr, 0,
             /*same*/ true);
    if (f.done()) return;

    f.text("CC preset", 0, false, kLabel);
    {
        std::vector<Form::Option> options;
        for (const std::string& p : e.presets) options.push_back({p});
        int cur = e.preset;
        if (cur < 0) {
            options.push_back({"(choose)", /*off*/ true});
            cur = static_cast<int>(options.size()) - 1;
        }
        f.combo("cc:preset", "", cur, options, [](int i) { bw::ccPickPreset(i); }, nullptr, 0, /*same*/ true);
    }
    if (e.preset >= 0) {
        f.button("cc:load", "Load", [] { bw::ccLoadPreset(); }, /*same*/ true, "Replaces this layer's CC set with the preset.");
        f.button("cc:save", "Save", [] { bw::ccSavePreset(); }, /*same*/ true, "Overwrites the preset with this layer's CC set.");
    }
    f.button("cc:saveas", "Save as", [] {
        g_presetName.clear();
        openPopup() = kSaveAsDialog;
    }, /*same*/ true);
    if (e.preset >= 0) f.button("cc:delete", "Delete", [] { bw::ccDeletePreset(); }, /*same*/ true);
    f.button("cc:default", "Default", [] { bw::ccDefault(); }, /*same*/ true, "Back to the factory CC set. Output and input stay.");
    if (f.dialog(kSaveAsDialog, "Save CC preset")) {
        f.input("cc:presetname", "Name", g_presetName, "e.g. 'Strings'", [](const std::string& s) { g_presetName = s; }, nullptr, 0,
                /*focus*/ true, 280, false, bw::kCcPresetMaxBytes);
        // "Save" is there to press once a name is.
        f.button("cc:saveasok", "Save", [] {
            bw::ccSavePresetAs(g_presetName);
            openPopup().clear();
        }, false, nullptr, 0, bw::ccPresetNameOk(g_presetName));
        f.button("cc:saveascancel", "Cancel", [] { openPopup().clear(); }, /*same*/ true);
    }
    f.dialogEnd();
    if (f.done()) return;

    // The pages and the grid of the shown one.
    f.section("", nullptr, /*wide*/ true);
    f.text("Page", 0, false, kLabel);
    f.sameLine();
    radioOf(f, "cc:page", e.page, e.pages, [](int p) { bw::ccSetPage(p); });
    f.note("   on the UF8: soft-key bank keys V-POT and 1 to 5, PAGE < >", 0, /*same*/ true);
    if (f.done()) return;
    for (const bw::CcRow& r : e.rows) {
        f.text(r.name, 0, false, kLabel);
        std::vector<Cell> list;
        for (const bw::CcCell& c : r.cells) list.push_back({c.label, c.selected, c.tint, false});
        const int kind = r.kind;
        f.sameLine();
        cells(f, "cc:row" + std::to_string(kind), list, [kind](int i) { bw::ccPickCell(kind, i); });
        if (f.done()) return;
    }
    f.note("FINE, the channel encoder and its keys, the zoom pad, the automation row, FLIP,\n"
           "the layer keys and 360 work as on Layer 1. SOLO, CUT, SEL, BANK, Quick and the\n"
           "other keys have no function on this layer.");

    // The picked control. Its fields' ids carry which one it is.
    const std::string cp = "cc:p" + std::to_string(e.page) + "k" + std::to_string(e.pickedKind) + "i" + std::to_string(e.pickedIndex) + ":";
    f.section(e.header.c_str(), nullptr, /*wide*/ true);
    f.text("Channel", 0, false, kLabel);
    f.number((cp + "ch").c_str(), "", e.channel, 0, [](double v) { bw::ccSetChannel(static_cast<int>(v)); }, "0 = the layer's default channel.",
             nullptr, 0, /*same*/ true);
    f.text(e.numberLabel, 0, false, kLabel);
    f.number((cp + "num").c_str(), "", e.number, 0, [](double v) { bw::ccSetNumber(static_cast<int>(v)); },
             "0 to 127. -1 = this control does nothing.", nullptr, 0, /*same*/ true);
    if (e.hiRes == 1)
        f.toggle((cp + "hires").c_str(), e.hiResText.c_str(), e.hiResOn, [](bool on) { bw::ccSetHiRes(on); },
                 "16384 steps instead of 128. The receiver has to read the pair.");
    else if (e.hiRes == 2)
        f.note(e.hiResText);
    if (e.behaviourShown) {
        f.text("Behaviour", 0, false, kLabel);
        f.combo((cp + "behaviour").c_str(), "", e.behaviour, {{"Toggle"}, {"Hold"}}, [](int b) { bw::ccSetBehaviour(b); }, e.behaviourTip.c_str(), 0,
                /*same*/ true);
    }
    f.text("Name", 0, false, kLabel);
    f.sameLine();
    f.input((cp + "name").c_str(), "", e.name, "", [](const std::string& s) { bw::ccSetName(s); },
            "8 characters, as the UF8 shows them. Empty = the CC number.", 0, false, 120, false, bw::kCcNameMaxBytes);
    if (e.colourShown) {
        f.text("Colour", 0, false, kLabel, e.colourTip.empty() ? nullptr : e.colourTip.c_str());
        std::vector<Cell> list;
        for (size_t i = 0; i < e.colours.size(); ++i) list.push_back({"", static_cast<int>(i) == e.colour, e.colours[i], true});
        f.sameLine();
        cells(f, cp + "colour", list, [](int i) { bw::ccSetColour(i); });
    }
}

bool bindingsSurfaceAct(const std::string& what)
{
    // "ctx:<slot>", and "ctx:<slot>:dial" for a right click on a dial.
    if (what.compare(0, 4, "ctx:") == 0) {
        std::string slot = what.substr(4);
        bool        dial = false;
        if (const size_t colon = slot.find(':'); colon != std::string::npos) {
            dial = slot.compare(colon, std::string::npos, ":dial") == 0;
            slot.resize(colon);
        }
        if (bw::openTileMenu(slot, dial)) openPopup() = kTileMenuId;
        return true;
    }
    // "drop:<from>:<to>:<modifiers>", a letter per modifier held: m meta, a alt.
    if (what.compare(0, 5, "drop:") == 0) {
        const size_t a = what.find(':', 5);
        const size_t b = a == std::string::npos ? a : what.find(':', a + 1);
        if (b == std::string::npos) return true;
        const std::string mods = what.substr(b + 1);
        bw::dropTile(what.substr(5, a - 5), what.substr(a + 1, b - a - 1), mods.find('m') != std::string::npos,
                     mods.find('a') != std::string::npos);
        return true;
    }
    return false;
}

void bindingsSurfaceDrag(Json& o)
{
    const bw::DragInfo d = bw::dragInfo();
    o.key("drag").obj().kv("copyMod", d.copyWithMeta ? "meta" : "alt").key("tiles").obj();
    for (const bw::DragTile& t : d.tiles)
        o.key(t.slot.c_str()).obj().kv("fam", t.family).kv("from", t.canStart).kv("move", t.moveText).kv("copy", t.copyText).endObj();
    o.endObj().endObj();
}

void bindingsTileMenu(Form& f)
{
    if (f.menu(kTileMenuId)) {
        const bw::TileMenu m = bw::tileMenu();
        // The entries carry the name of the control the menu is for.
        const std::string p = "tm:" + m.control + ":";
        f.menuItem((p + "copy").c_str(), "Copy binding", [] { bw::tileMenuCopy(); }, m.valid);
        f.menuItem((p + "paste").c_str(), "Paste binding", [] { bw::tileMenuPaste(); }, m.pasteEnabled);
        f.separator();
        f.menuItem((p + "reset").c_str(), "Reset binding to factory default", [] { bw::tileMenuReset(); }, m.resetEnabled);
    }
    f.menuEnd();
}

void bindingsModeRows(Form& f)
{
    const bw::ModeRows r = bw::modeRows();
    if (!r.viewShown && !r.encShown && !r.jogShown) return;
    // The rows' ids carry the name of the control they are shown for.
    const std::string p = "rows:" + r.control + ":";
    f.section("", nullptr, /*wide*/ true);
    if (r.viewShown) {
        std::vector<Form::Option> options;
        std::vector<int>          values;
        int cur = 0;
        for (const bw::Choice& c : r.views) {
            if (c.value == r.view) cur = static_cast<int>(options.size());
            options.push_back({c.label});
            values.push_back(c.value);
        }
        f.text("View:");
        f.combo((p + "view").c_str(), "", cur, options, [values](int i) { bw::setUf1View(values[static_cast<size_t>(i)]); }, nullptr, 0, /*same*/ true);
    }
    if (r.encShown) {
        f.text("Encoder mode:", 0, false, 0, r.encTip.c_str());
        modeList(f, p + "enc", r.encName, 190, r.encModes, [](int m, bool on) { bw::setUf8EncoderModeVisible(m, on); },
                 [](int m) { bw::setUf8EncoderMode(m); });
    }
    if (r.jogShown) {
        f.text("Jog Mode:");
        modeList(f, p + "jog", r.jogName, 170, r.jogModes, [](int m, bool on) { bw::setUf1JogModeVisible(m, on); },
                 [](int m) { bw::setUf1JogMode(m); });
    }
}

void bindingsJogEditor(Form& f)
{
    const bw::JogEditor j = bw::jogEditor();
    if (!j.shown) return;
    f.section(j.header.c_str(), nullptr, /*wide*/ true);
    f.heading("JOG WHEEL \xE2\x80\x94 Jog Mode");

    // Order and visibility of the modes, and what the fader moves in each.
    f.tableBegin();
    f.row(/*head*/ true);
    f.cell();
    f.text("Show", 0, false, 0, "Ticked modes are in the picker. The picker walks this order.");
    f.cell();
    f.text("Order");
    f.cell();
    f.text("Mode");
    f.cell();
    f.text("Fader", 0, false, 0,
           "What the fader moves in this mode. Item and take volume "
           "move every selected item and keep their differences.");
    std::vector<Form::Option> targets;
    for (const std::string& t : j.faderTargets) targets.push_back({t});
    const int n = static_cast<int>(j.modes.size());
    for (int pos = 0; pos < n; ++pos) {
        const bw::JogModeRow& m    = j.modes[static_cast<size_t>(pos)];
        const int             mode = m.mode;
        const std::string     rid  = "jog:m" + std::to_string(mode) + ":";
        f.row();
        f.cell();
        f.toggle((rid + "show").c_str(), "", m.visible, [mode](bool on) { bw::setUf1JogModeVisible(mode, on); });
        f.cell();
        // An arrow with nowhere to go is there, dimmed and dead.
        f.button((rid + "up").c_str(), "\xE2\x96\xB2", [pos] { bw::moveJogMode(pos, -1); }, false, nullptr, 0, pos > 0);
        f.button((rid + "down").c_str(), "\xE2\x96\xBC", [pos] { bw::moveJogMode(pos, +1); }, /*same*/ true, nullptr, 0, pos < n - 1);
        f.cell();
        if (m.user)
            f.input((rid + "name").c_str(), "", m.userName, m.hint.c_str(), [mode](const std::string& s) { bw::setJogUserName(mode, s); },
                    nullptr, 0, false, 96, false, bw::kJogUserNameMaxBytes);
        else
            f.text(m.name);
        f.cell();
        f.combo((rid + "fader").c_str(), "", m.fader, targets, [mode](int t) { bw::setJogFaderTarget(mode, t); });
        if (f.done()) return;
    }
    f.tableEnd();

    // The wheel's own three, in every mode.
    f.number("jog:pick", "Picker speed", j.pickSpeed, 1, [](double v) { bw::setJogPickSpeed(v); });
    f.number("jog:fine", "Shift fine div", j.fineDiv, 1, [](double v) { bw::setJogFineDiv(v); }, nullptr, nullptr, 0, /*same*/ true);
    f.number("jog:dead", "Deadzone (0=off)", j.deadzone, 1, [](double v) { bw::setJogDeadzone(v); }, nullptr, nullptr, 0, /*same*/ true);
    if (f.done()) return;

    // Only what the mode the surface is in uses.
    if (j.itemsShown) f.number("jog:items", "Items vert. step (Ctrl)", j.itemsStep, 1, [](double v) { bw::setJogItemsStep(v); });
    if (j.envelopeShown) f.number("jog:env", "Envelope value step", j.envelopeStep, 4, [](double v) { bw::setJogEnvelopeStep(v); });
    if (j.fadesShown) {
        f.number("jog:fadecurve", "Fade curve step (Ctrl)", j.fadeCurveStep, 3, [](double v) { bw::setJogFadeCurveStep(v); });
        f.toggle("jog:fadefollow", "Follow the fade with the view", j.fadeFollow, [](bool on) { bw::setJogFadeFollow(on); });
        if (j.fadeFollow)
            f.number("jog:fademin", "Closest view (s)", j.fadeClosestView, 2, [](double v) { bw::setJogFadeClosestView(v); });
        f.toggle("jog:xfade", "Show REAPER's crossfade editor", j.fadeXfadeEditor, [](bool on) { bw::setJogFadeXfadeEditor(on); },
                 "Empty with nothing selected.");
    }
    if (j.lanesShown)
        f.number("jog:laneloop", "Loop around the cut (s)", j.laneLoop, 1, [](double v) { bw::setJogLaneLoop(v); },
                 "SHIFT + left loops this long, centred on the cut nearest the cursor.\n"
                 "The UF8's Lanes cross uses it too.");
    if (f.done()) return;

    // One of the user's own modes: its kind, its divider, the way to its turns.
    if (j.userShown) {
        const char* const kKindTip =
            "Left / right: each detent fires the left or the right action.\n"
            "One action with direction: the action gets the detents with their "
            "direction, for REAPER actions marked MIDI CC relative (scroll, zoom, "
            "scrub) and Rea-Sixty actions that step.";
        f.heading(j.userHeader.c_str());
        if (j.relativeLocked) {
            // The second kind is there to read and cannot be picked.
            f.radio("jog:kind", "", 0, {"Left / right"}, [](int) { bw::setJogUserRelative(false); }, kKindTip);
            f.note("One action with direction", 0, /*same*/ true);
        } else {
            f.radio("jog:kind", "", j.userRelative ? 1 : 0, {"Left / right", "One action with direction"},
                    [](int i) { bw::setJogUserRelative(i == 1); }, kKindTip);
        }
        if (!j.relativeNotice.empty()) f.note(j.relativeNotice);
        f.number("jog:divider", "Detents per step", j.divider, 0, [](double v) { bw::setJogUserDivider(static_cast<int>(v)); },
                 "SHIFT without an action of its own makes it finer, by Shift fine div.");
        if (j.userRelative) {
            f.button("jog:act", "Action...", [] { bw::editJogTurn(true); });
            f.note(j.rightAction, 0, /*same*/ true);
        } else {
            f.button("jog:left", "Turn left...", [] { bw::editJogTurn(false); });
            f.note(j.leftAction, 0, /*same*/ true);
            f.button("jog:right", "Turn right...", [] { bw::editJogTurn(true); });
            f.note(j.rightAction, 0, /*same*/ true);
        }
        if (j.hiddenNote) f.note("Hidden: tick it in the list above to reach it with SCRUB + jog.");
    }
    if (f.done()) return;

    // A built-in mode with a time axis: the unit a detent counts in, and how much.
    if (j.unitShown) {
        // Stored 0 Seconds, 1 Zoom, 2 Grid; shown Zoom, Grid, Seconds.
        f.text(j.unitMode);
        f.sameLine();
        f.radio("jog:unit", "", j.unit == 1 ? 0 : j.unit == 2 ? 1 : 2, {"Zoom", "Grid", "Seconds"},
                [](int i) { bw::setJogUnit(i == 0 ? 1 : i == 1 ? 2 : 0); });
        f.number("jog:amount", "amount", j.amount, j.amountDecimals, [](double v) { bw::setJogAmount(v); }, nullptr, j.amountUnit.c_str(), 0,
                 /*same*/ true);
    }
}

} // namespace uf8::webui
