// The Bindings pane's editor for a key: what the ImGui pane's drawBindingEditor
// shows for the picked control, in its order, arranged as in the mockup Frank
// approved (23.12.2026): the short press, the long press, and a third column
// with the LED, "Clear binding" and the encoder's modes.
//
// ⇨ ONE DIFFERENCE, FROM THE MOCKUP: what a step does is picked from a list
// ("None (disabled)" … "MIDI Command"), not from five radio buttons.
//
// Every value, every list and every rule is the ImGui editor's own, through
// webui/BindingsBackend.h. A control's id carries the name of the key the
// editor is on, so a message for a key the editor has left finds nothing.
#include "Model_Bindings.h"

#include "BindingsBackend.h"

#include <cstdio>
#include <string>
#include <vector>

namespace uf8::webui {

namespace {

namespace bw = uf8::bindweb;

// The search text of the built-in list that is open, and which list it belongs
// to: a list that opens starts with an empty search.
std::string g_search, g_searchFor;
void freshSearch()
{
    if (openPopup() != g_searchFor) {
        g_search.clear();
        g_searchFor = openPopup();
    }
}

// A list of choices that carry a value. What is set may not be among them: then
// `preview` stands in the field, listed and not to pick.
void choiceCombo(Form& f, const std::string& id, const char* label, const std::vector<bw::Choice>& choices, int value,
                 const std::string& preview, const std::function<void(int)>& set, bool same = false)
{
    std::vector<Form::Option> options;
    std::vector<int>          values;
    int cur = -1;
    for (const bw::Choice& c : choices) {
        if (c.value == value && cur < 0) cur = static_cast<int>(options.size());
        options.push_back({c.label});
        values.push_back(c.value);
    }
    if (cur < 0) {
        options.push_back({preview, /*off*/ true});
        cur = static_cast<int>(options.size()) - 1;
    }
    f.combo(id.c_str(), label, cur, options, [values, set](int i) { set(values[static_cast<size_t>(i)]); }, nullptr, 0, same);
}

// A colour of the ten and how bright: the swatch, then Off / Dim / Bright.
void ledLook(Form& f, const std::string& id, const bw::LedLook& look, const std::vector<int>& palette,
             const std::function<void(int)>& setColor, const std::function<void(int)>& setBrightness)
{
    f.sameLine();
    f.palette((id + "col").c_str(), look.palette, palette, setColor, look.rgb);
    f.sameLine();
    f.radio((id + "bri").c_str(), "", look.brightness, {"Off", "Dim", "Bright"}, setBrightness);
}

// One step: the list of what it does, and the fields of that.
void step(Form& f, const bw::Slot& slot, int i, const std::string& sid)
{
    const bw::Step&    st = slot.steps[static_cast<size_t>(i)];
    const bw::SlotAddr at = slot.addr;

    f.combo((sid + "type").c_str(), "", st.type,
            {{"None (disabled)"}, {"REAPER Action"}, {"Keyboard macro"}, {"Native Action (Built-in)"}, {"MIDI Command"}},
            [at, i](int t) { bw::setStepType(at, i, t); });

    if (st.type == 1) {
        choiceCombo(f, sid + "section", "Section", st.sections, st.section, "", [at, i](int v) { bw::setActionSection(at, i, v); });
        f.input((sid + "action").c_str(), "Action ID", st.actionId, "40044  /  _RS123abc",
                [at, i](const std::string& s) { bw::setActionId(at, i, s); }, nullptr, 0, false, 200);
        f.button((sid + "browse").c_str(), st.browsing ? "Cancel Action Pick" : "Browse Action...", [at, i] { bw::browseAction(at, i); });
        f.button((sid + "script").c_str(), "Load ReaScript...", [at, i] { bw::loadReaScript(at, i); }, /*same*/ true);
        if (!st.actionName.empty()) f.note("  " + st.actionName);
        if (st.fireAgainOffered) {
            if (st.toggles) f.note("  Toggle action. Behavior Press keeps it on while held.");
            f.toggle((sid + "fireagain").c_str(), "Fire again on inactive", st.fireAgain, [at, i](bool on) { bw::setFireAgain(at, i, on); });
        }
    } else if (st.type == 2) {
        f.note("Delay (ms) before each key, then the combo:");
        bool listening = false;
        for (int r = 0; r < static_cast<int>(st.keys.size()); ++r) {
            const bw::KeyRow& k   = st.keys[static_cast<size_t>(r)];
            const std::string rid = sid + "k" + std::to_string(r);
            listening = listening || k.listening;
            f.number((rid + "delay").c_str(), "", k.delayMs, 0, [at, i, r](double v) { bw::setKeyDelay(at, i, r, static_cast<int>(v)); });
            f.sameLine();
            f.input((rid + "chord").c_str(), "", k.chord, "type or Capture", [at, i, r](const std::string& s) { bw::setKeyChord(at, i, r, s); },
                    nullptr, 0, false, 150);
            f.button((rid + "capture").c_str(), k.listening ? "Listening\xE2\x80\xA6" : "Capture", [at, i, r] { bw::toggleKeyCapture(at, i, r); },
                     /*same*/ true);
            f.button((rid + "remove").c_str(), "\xC3\x97", [at, i, r] { bw::removeKey(at, i, r); }, /*same*/ true);
        }
        f.button((sid + "addkey").c_str(), "+ Add key", [at, i] { bw::addKey(at, i); });
        // While a row listens, the page hands over the key that goes down.
        if (listening)
            f.keyCapture((sid + "keys").c_str(), [](const std::string& key, const std::string& code, bool ctrl, bool alt, bool shift, bool meta) {
                bw::captureKey(key, code, ctrl, alt, shift, meta);
            });
    } else if (st.type == 3) {
        // The built-ins by category, with a search field: asked for only while
        // the list is folded out.
        const std::string pid = sid + "builtin";
        if (f.popup(pid.c_str(), st.builtinName, "", {}, false, /*field*/ true)) {
            f.input("search", "", g_search, "Search actions\xE2\x80\xA6", [](const std::string& s) { g_search = s; }, nullptr, 0, /*focus*/ true);
            const std::vector<bw::BuiltinCategory> cats = bw::builtinCatalogue(g_search, at, i);
            for (size_t c = 0; c < cats.size(); ++c) {
                const bw::BuiltinCategory& cat = cats[c];
                f.foldBegin((pid + ":c:" + cat.name).c_str(), cat.name, cat.openByDefault || cat.holdsCurrent, cat.forcedOpen);
                for (const bw::BuiltinEntry& e : cat.entries) {
                    const std::string id = e.id;
                    f.choice((pid + ":" + id).c_str(), e.name, e.current, [at, i, id] {
                        bw::setBuiltin(at, i, id);
                        openPopup().clear();
                    }, e.description);
                }
                f.foldEnd();
            }
        }
        f.popupEnd();
        f.text("Built-in", 0, /*same*/ true);
        switch (st.paramField) {
            case 1:
                choiceCombo(f, sid + "param", "Channel", st.paramChoices, st.param, st.paramPreview, [at, i](int v) { bw::setParam(at, i, v); });
                break;
            case 2:
                choiceCombo(f, sid + "param", "Target slot", st.paramChoices, st.param, st.paramPreview, [at, i](int v) { bw::setParam(at, i, v); });
                break;
            case 3:
                f.toggle((sid + "param").c_str(), "Flip onto V-Pots (default: Faders)", st.param != 0, [at, i](bool on) { bw::setParam(at, i, on ? 1 : 0); });
                break;
            case 4:
                choiceCombo(f, sid + "param", "SSL function", st.paramChoices, st.param, st.paramPreview, [at, i](int v) { bw::setParam(at, i, v); });
                break;
            case 5:
                f.number((sid + "param").c_str(), "Param", st.param, 0, [at, i](double v) { bw::setParam(at, i, static_cast<int>(v)); });
                break;
            default: break;
        }
        if (st.stepOffered)
            f.slider((sid + "pstep").c_str(), "Step", st.paramStep, bw::kParamStepMin, bw::kParamStepMax, 3,
                     [at, i](double v) { bw::setParamStep(at, i, v); });
        if (st.wrapOffered) f.toggle((sid + "pwrap").c_str(), "Wrap at min/max", st.wrap, [at, i](bool on) { bw::setParamWrap(at, i, on); });
        if (st.scenesOffered) {
            // "(by number)", then the scenes OBS reports.
            std::vector<Form::Option> options = {{"(by number)"}};
            std::vector<std::string>  names   = {""};
            int cur = st.scenePreview == "(by number)" ? 0 : -1;
            for (const std::string& sc : st.scenes) {
                if (sc == st.scenePreview && cur < 0) cur = static_cast<int>(options.size());
                options.push_back({sc});
                names.push_back(sc);
            }
            if (cur < 0) {
                options.push_back({st.scenePreview, /*off*/ true});
                cur = static_cast<int>(options.size()) - 1;
            }
            f.combo((sid + "scene").c_str(), "Scene", cur, options, [at, i, names](int k) { bw::setObsScene(at, i, names[static_cast<size_t>(k)]); });
            if (st.scenes.empty()) f.note("OBS is not connected");
        }
        if (st.textOffered)
            f.input((sid + "text").c_str(), "Name", st.text, "", [at, i](const std::string& s) { bw::setText(at, i, s); },
                    "Empty = use the number above.", 0, false, 200);
    } else if (st.type == 4) {
        std::vector<Form::Option> options;
        std::vector<std::string>  names;
        int cur = 0;
        for (const bw::MidiOut& o : st.midiOuts) {
            if (o.current) cur = static_cast<int>(options.size());
            options.push_back({o.label});
            names.push_back(o.name);
        }
        f.combo((sid + "mididev").c_str(), "Device", cur, options, [at, i, names](int k) { bw::setMidiDevice(at, i, names[static_cast<size_t>(k)]); });
        f.number((sid + "midich").c_str(), "Channel", st.midiChannel, 0, [at, i](double v) { bw::setMidiChannel(at, i, static_cast<int>(v)); });
        choiceCombo(f, sid + "midimsg", "Message", st.midiMessages, st.midiMessage, "", [at, i](int v) { bw::setMidiMessage(at, i, v); });
        f.number((sid + "midid1").c_str(), "Note / CC ", st.midiData1, 0, [at, i](double v) { bw::setMidiData1(at, i, static_cast<int>(v)); });
        f.number((sid + "midid2").c_str(), "Velocity / Value", st.midiData2, 0, [at, i](double v) { bw::setMidiData2(at, i, static_cast<int>(v)); });
    }
}

// One slot: its chain of steps, "+ Add step", the LED override, the repeat.
void slot(Form& f, const bw::Slot& s, const std::string& prefix, const std::vector<int>& palette)
{
    const bw::SlotAddr at  = s.addr;
    const std::string  gid = prefix + "g" + std::to_string(at.gesture) + "m" + std::to_string(at.mod) + ":";
    const int          n   = static_cast<int>(s.steps.size());
    for (int i = 0; i < n; ++i) {
        const std::string sid = gid + "s" + std::to_string(i) + ":";
        if (n > 1) {
            f.text("Step " + std::to_string(i + 1));
            f.button((sid + "remove").c_str(), "Remove", [at, i] { bw::removeStep(at, i); }, /*same*/ true);
        }
        step(f, s, i, sid);
        if (i + 1 < n)
            f.number((sid + "wait").c_str(), "Wait ms after", s.steps[static_cast<size_t>(i)].waitMs, 0,
                     [at, i](double v) { bw::setWaitMs(at, i, static_cast<int>(v)); });
    }
    if (s.chain) f.button((gid + "addstep").c_str(), "+ Add step", [at] { bw::addStep(at); });

    if (s.ledOverrideOffered) {
        f.foldBegin((gid + "ledov").c_str(), "LED override");
        f.toggle((gid + "ova").c_str(), "Override Active", s.overrideActive, [at](bool on) { bw::setLedOverride(at, true, on); });
        if (s.overrideActive)
            ledLook(f, gid + "ova", s.active, palette, [at](int p) { bw::setLedOverrideColor(at, true, p); },
                    [at](int b) { bw::setLedOverrideBrightness(at, true, b); });
        f.toggle((gid + "ovi").c_str(), "Override Inactive", s.overrideInactive, [at](bool on) { bw::setLedOverride(at, false, on); });
        if (s.overrideInactive)
            ledLook(f, gid + "ovi", s.inactive, palette, [at](int p) { bw::setLedOverrideColor(at, false, p); },
                    [at](int b) { bw::setLedOverrideBrightness(at, false, b); });
        f.button((gid + "ovreset").c_str(), "Reset to binding default", [at] { bw::resetLedOverride(at); });
        f.foldEnd();
    }

    // The long press only: why it cannot repeat, or the tick and its interval.
    if (s.repeatState == 1 || s.repeatState == 2) {
        f.note(s.repeatNotice);
    } else if (s.repeatState == 3) {
        f.toggle((gid + "repeat").c_str(), "Repeat while held", s.repeat, [at](bool on) { bw::setRepeat(at, on); },
                 "The long press keeps firing until you let go.\n"
                 "The first one lands at the long-press threshold,\n"
                 "the rest at the interval below.");
        if (s.repeat)
            f.slider((gid + "repeatms").c_str(), "Interval", s.repeatMs, bw::kRepeatMsLo, bw::kRepeatMsHi, 0,
                     [at](double v) { bw::setRepeatMs(at, static_cast<int>(v)); }, nullptr, 0, "ms");
    }
}

// The plain slot under "(no modifier)", then each modifier's slot folded under
// its line; or the note that stands in their place on a key that is a modifier.
void slots(Form& f, const std::vector<bw::Slot>& list, const std::string& note, const std::string& prefix,
           const std::vector<int>& palette)
{
    for (size_t k = 0; k < list.size(); ++k) {
        const bw::Slot& s = list[k];
        if (k == 0) {
            f.text(s.name);
            slot(f, s, prefix, palette);
            if (f.done()) return;
            continue;
        }
        f.foldBegin((prefix + "fold:g" + std::to_string(s.addr.gesture) + "m" + std::to_string(s.addr.mod)).c_str(), s.summary);
        slot(f, s, prefix, palette);
        f.foldEnd();
        if (f.done()) return;
    }
    if (!note.empty()) f.note(note);
}

} // namespace

// For the editors of a soft-key (Model_Bindings_SoftKeys.cpp): the same slot,
// swatch and list as a key's.
void bindingsSlot(Form& f, const uf8::bindweb::Slot& s, const std::string& prefix, const std::vector<int>& palette)
{
    freshSearch();
    slot(f, s, prefix, palette);
}
void bindingsLedLook(Form& f, const std::string& id, const uf8::bindweb::LedLook& look, const std::vector<int>& palette,
                     const std::function<void(int)>& setColor, const std::function<void(int)>& setBrightness)
{
    ledLook(f, id, look, palette, setColor, setBrightness);
}
void bindingsChoiceCombo(Form& f, const std::string& id, const char* label, const std::vector<uf8::bindweb::Choice>& choices,
                         int value, const std::string& preview, const std::function<void(int)>& set, bool same)
{
    choiceCombo(f, id, label, choices, value, preview, set, same);
}

void bindingsEditor(Form& f)
{
    if (!f.acting()) bw::editorTick();
    const bw::Editor e = bw::editor();
    if (e.kind != 1) return;   // the soft-keys' editors are Model_Bindings_SoftKeys.cpp's
    freshSearch();
    const std::string ctl = e.control;
    const std::string p   = "e:" + ctl + ":";

    f.section(e.header.c_str(), nullptr, /*wide*/ true);
    if (e.backToJog) f.button((p + "backjog").c_str(), "Back to JOG WHEEL", [] { bw::backToJogWheel(); });
    if (e.labelShown)
        f.input((p + "label").c_str(), "Label", e.label, "shown on the surface", [ctl](const std::string& s) { bw::setLabel(ctl, s); },
                "Empty = follow the assigned action.", 0, false, 220);
    if (f.done()) return;

    // The left column: SEL has its own, every other control the short press.
    f.section("SHORT PRESS", nullptr, false, /*weight*/ 1);
    if (e.sel) {
        for (const std::string& line : e.selNotes) f.note(line);
        f.heading("DOUBLE PRESS");
        f.note(e.doubleNote);
        f.toggle((p + "double").c_str(), "Enable double-press", e.doublePress, [ctl](bool on) { bw::setDoublePress(ctl, on); });
        if (e.doublePress) slot(f, e.doubleSlot, p, e.palette);
    } else {
        if (e.behaviorOffered) {
            std::vector<Form::Option> options;
            for (const std::string& b : e.behaviors) options.push_back({b});
            f.combo((p + "behavior").c_str(), "", e.behavior, options, [ctl](int b) { bw::setBehavior(ctl, b); });
            f.text("Behavior", 0, /*same*/ true);
        }
        slots(f, e.shortSlots, e.modifierRowsNote, p, e.palette);
    }
    if (f.done()) return;

    f.section("LONG PRESS", nullptr, false, /*weight*/ 1);
    if (e.longNotice != 0) {
        f.note(e.longNoticeText);
    } else {
        f.toggle((p + "long").c_str(), "Enable long-press (held > 0.5 s)", e.longPress, [ctl](bool on) { bw::setLongPress(ctl, on); },
                 "With a long press, the short action waits for the release.");
        if (e.longPress) slots(f, e.longSlots, e.modifierRowsNote, p, e.palette);
    }
    if (f.done()) return;

    // The third column: the LED, "Clear binding", the encoder's modes.
    f.section(e.ledShown ? "LED" : "", nullptr, false, /*weight*/ 1);
    if (e.ledShown) {
        f.text("Active", 0, false, 56);
        ledLook(f, p + "leda", e.ledActive, e.palette, [ctl](int c) { bw::setLedColor(ctl, true, c); },
                [ctl](int b) { bw::setLedBrightness(ctl, true, b); });
        f.text("Inactive", 0, false, 56);
        ledLook(f, p + "ledi", e.ledInactive, e.palette, [ctl](int c) { bw::setLedColor(ctl, false, c); },
                [ctl](int b) { bw::setLedBrightness(ctl, false, b); });
        f.toggle((p + "ledempty").c_str(), "Show LED even when no action is assigned", e.ledShowWhenEmpty,
                 [ctl](bool on) { bw::setLedShowWhenEmpty(ctl, on); });
    }
    f.button((p + "clear").c_str(), "Clear binding (Do nothing)", [ctl] { bw::clearControl(ctl); });
    if (e.ring != 0) {
        f.heading(e.ringTitle.c_str(), e.ringTip.c_str());
        const int n = static_cast<int>(e.ringModes.size());
        for (int i = 0; i < n; ++i) {
            const bw::RingMode& m   = e.ringModes[static_cast<size_t>(i)];
            const int           id  = m.mode;
            const std::string   rid = p + "ring" + std::to_string(m.mode) + ":";
            f.toggle((rid + "show").c_str(), "", m.visible, [ctl, id](bool on) { bw::setRingModeVisible(ctl, id, on); });
            // Up and down; at an end the arrow is there and does nothing.
            if (i > 0) f.button((rid + "up").c_str(), "\xE2\x96\xB2", [ctl, i] { bw::moveRingMode(ctl, i, -1); }, /*same*/ true);
            else       f.note("\xE2\x96\xB2", 0, /*same*/ true);
            if (i + 1 < n) f.button((rid + "down").c_str(), "\xE2\x96\xBC", [ctl, i] { bw::moveRingMode(ctl, i, +1); }, /*same*/ true);
            else           f.note("\xE2\x96\xBC", 0, /*same*/ true);
            f.text(m.name, 0, /*same*/ true);
        }
    }
}

} // namespace uf8::webui
