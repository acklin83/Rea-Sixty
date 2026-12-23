// The FX Learn pane's dialogs: "New User Plug-in Map", "Delete learned FX",
// "Share Plug-in Mapping", "Mapping already exists", "GR meter parameter",
// "AutoLearn Setup" and "AutoLearn Preview". What the ImGui pane's modals show
// (SettingsScreen::drawFxLearn, drawFxLearnEditor_), in their order, through
// webui/FxLearnBackend.h.
//
// Which one is open is this window's own (fxLearnDialog()); only the open one
// names what is in it.
//
// ⇨ TWO DIFFERENCES FROM THE ImGui PANE:
//   - "UF8 strip layer: enabled (required for UF8-only)" is a line in the
//     dialog, where the ImGui pane has it as a tooltip on the mode's button.
//   - The three choices of "AutoLearn for:" stand side by side.
#include "Model_FxLearn.h"

#include "FxLearnBackend.h"

#include <cstdio>
#include <string>
#include <vector>

namespace uf8::webui {

namespace {

namespace bw = uf8::fxlweb;

// The filter of the parameter list that is folded out in the AutoLearn
// preview, and which list it belongs to: a list that opens starts unfiltered.
std::string g_alFilter, g_alFilterFor;

void closeDialog() { fxLearnDialog() = FxlDialog::None; }

// A dialog in front of the pane: its line, and whether it is the open one.
// dialogEnd() follows either way.
bool dialog(Form& f, FxlDialog which, const char* id, const char* title)
{
    const bool open = fxLearnDialog() == which;
    f.custom("dialog", id, [&](Json& o) { o.kv("v", open).kv("title", title); }, [](const Msg&) {});
    return open;
}

// The ImGui pane's status colours as the page's tones.
int tone(int rgba)
{
    switch (static_cast<unsigned>(rgba)) {
        case 0x44AA44FFu: return 1;
        case 0xCC4444FFu: return 2;
        case 0xCC8844FFu: return 3;
        default:          return 0;
    }
}

void newMap(Form& f)
{
    const bw::NewMap n = bw::newMap();
    f.text("Pick a plug-in:");
    char counter[64];
    snprintf(counter, sizeof(counter), "(%d installed)", n.installed);
    f.note(counter, 0, /*same*/ true);
    f.button("new_reload", "Reload", [] { bw::newMapReload(); }, /*same*/ true);
    f.input("new_filter", "", n.filter, "type to filter \xE2\x80\x94 e.g. 'fabfilter pro-q'", [](const std::string& s) { bw::newMapSetFilter(s); });
    // The installed plug-ins by vendor, in a box that scrolls (webui/fxlearn.js).
    f.custom("fxlpicker", "new_list",
             [&](Json& o) {
                 o.kv("open", n.filtering).key("vendors").arr();
                 for (const bw::NewMapVendor& v : n.vendors) {
                     o.obj().kv("n", v.name).key("p").arr();
                     for (const bw::InstalledFx& p : v.plugins) o.obj().kv("i", p.index).kv("t", p.name).kv("on", p.current).endObj();
                     o.endArr().endObj();
                 }
                 o.endArr();
             },
             [](const Msg& m) { bw::newMapPick(static_cast<int>(m.num)); });
    if (f.done()) return;

    f.text("Match (substring of FX name \xE2\x80\x94 auto-filled, editable):");
    f.input("new_match", "", n.match, "e.g. 'FabFilter Pro-Q 4'", [](const std::string& s) { bw::newMapSetMatch(s); });
    f.text("Display label (1..12 chars, scribble-strip zone):");
    f.input("new_short", "", n.shortLabel, "FFP4", [](const std::string& s) { bw::newMapSetShort(s); }, nullptr, 0, false, 200);
    f.text("Mode:");
    f.sameLine();
    f.radio("new_mode", "", n.mode - 1, {"Channel Strip", "Bus Comp", "UF8 only"}, [](int i) { bw::newMapSetMode(i + 1); });
    if (f.done()) return;
    // The UF8 layer is a choice for a Channel Strip or a Bus Comp only.
    if (n.mode == 3) f.note("UF8 strip layer: enabled (required for UF8-only)");
    else             f.toggle("new_uf8", "Enable UF8 strip layer", n.uf8Layer, [](bool on) { bw::newMapSetUf8Layer(on); });
    if (!n.error.empty()) f.toned(n.error, 2);

    auto create = [](bool alsoAutoLearn) {
        switch (bw::newMapCreate(alsoAutoLearn)) {
            case 1:  closeDialog(); break;
            // Straight to the proposals: the mode was asked here already.
            case 2:  fxLearnDialog() = FxlDialog::AutoLearnPreview; break;
            default: break;   // the dialog stays and says why
        }
    };
    f.button("new_ok", "Create", [create] { create(false); });
    f.button("new_ok_al", n.pluginInProject ? "Create + AutoLearn" : "Insert + AutoLearn", [create] { create(true); }, /*same*/ true);
    f.button("new_cancel", "Cancel", [] { closeDialog(); }, /*same*/ true);
}

void deleteMap(Form& f)
{
    f.text("match: " + bw::deleteMatch());
    f.text("Tracks hosting this plug-in fall back to no mapping, and any "
           "Channel Strip or Bus Comp favourite pointing at it is cleared: "
           "without a mapping it is not a strip any more, and switching to it "
           "would just add another copy of the plug-in.");
    f.button("del_ok", "Delete", [] {
        bw::deleteConfirm();
        closeDialog();
    });
    f.button("del_cancel", "Cancel", [] {
        bw::deleteCancel();
        closeDialog();
    }, /*same*/ true);
}

void share(Form& f)
{
    const bw::Share s = bw::share();
    if (s.none) {
        f.text("No mapping selected.");
        f.button("share_none", "Close", [] { closeDialog(); });
        return;
    }
    f.text(s.line);
    f.text("Vendor");
    f.input("share_vendor", "", s.vendor, "", [](const std::string& t) { bw::shareSetVendor(t); });
    f.text("Your name");
    f.input("share_author", "", s.author, "", [](const std::string& t) { bw::shareSetAuthor(t); });
    f.text("Description (optional)");
    // Several lines (webui/fxlearn.js).
    f.custom("fxltext", "share_desc", [&](Json& o) { o.kv("v", s.description).kv("h", 64); },
             [](const Msg& m) { bw::shareSetDescription(m.str); });
    f.toggle("share_cc0", "Release under CC0 \xE2\x80\x94 anyone may use and "
                          "redistribute this mapping",
             s.cc0, [](bool on) { bw::shareSetCc0(on); });
    if (f.done()) return;
    if (!s.error.empty()) f.toned(s.error, 2);

    f.button("share_ok", "Save file\xE2\x80\xA6", [] {
        if (bw::shareSaveFile()) closeDialog();
    });
    // While an upload runs the button says so and does nothing.
    fxlButton(f, "share_pub", s.uploading ? "Publishing\xE2\x80\xA6" : "Publish to exchange", [] { bw::sharePublish(); }, /*same*/ true, {},
              !s.uploading);
    f.button("share_cancel", "Cancel", [] {
        bw::shareCancel();
        closeDialog();
    }, /*same*/ true);
    if (!s.status.empty()) f.toned(s.status, tone(s.statusColor));
}

void clash(Form& f)
{
    const bw::Clash c = bw::clash();
    f.text("match: " + c.match);
    if (!c.author.empty()) f.text("by " + c.author);
    if (!c.description.empty()) f.text(c.description);
    f.text("You already have a mapping for this plug-in. Replacing it "
           "discards your version \xE2\x80\x94 there is no undo.");
    f.button("clash_ok", "Replace", [] {
        bw::clashReplace();
        closeDialog();
    });
    f.button("clash_cancel", "Keep mine", [] {
        bw::clashKeep();
        closeDialog();
    }, /*same*/ true);
}

void grMeter(Form& f, const std::string& k)
{
    const bw::GrMeter g = bw::grMeter();
    const std::string pid = k + "gr_param";
    if (f.popup(pid.c_str(), g.preview, "", {}, false, /*field*/ true)) {
        f.choice((pid + ":host").c_str(), "Host standard (GainReduction_dB)", g.param < 0, [] {
            bw::setGrParam(-1);
            openPopup().clear();
        });
        for (const bw::Choice& c : bw::grParamChoices()) {
            const int p = c.value;
            f.choice((pid + ":" + std::to_string(p)).c_str(), c.label, c.current, [p] {
                bw::setGrParam(p);
                openPopup().clear();
            });
        }
    }
    f.popupEnd();
    if (f.done()) return;
    f.slider((k + "gr_offset").c_str(), "Offset (dB)", g.offsetDb, bw::kGrOffsetMin, bw::kGrOffsetMax, 2,
             [](double db) { bw::setGrOffset(db); });
    fxlButton(f, k + "gr_offset_reset", "0 dB", [] { bw::setGrOffset(0.0); }, /*same*/ true,
              "Added before the sign is dropped. A plug-in that reports GR as\n"
              "a negative number needs a NEGATIVE offset to read higher.");
    // Only with a parameter set and a live instance.
    if (!g.live.empty()) f.toned(g.live, 3);
    f.button("gr_close", "Close", [] { closeDialog(); });
}

void autoLearnSetup(Form& f, const std::string& k)
{
    const bw::AutoLearnSetup s = bw::autoLearnSetup();
    f.text("AutoLearn for:");
    f.radio((k + "als_primary").c_str(), "", s.primary - 1, {"Channel Strip slots (CS)", "Bus Comp slots (BC)", "UF8-only"},
            [](int i) { bw::autoLearnSetPrimary(i + 1); });
    f.toggle((k + "als_vp").c_str(), "Suggest UF8 V-Pot banks", s.vpotBanks, [](bool on) { bw::autoLearnSetVpotBanks(on); });
    f.toggle((k + "als_pf").c_str(), "Suggest UF8 faders, one per param", s.paramFaders, [](bool on) { bw::autoLearnSetParamFaders(on); });
    if (f.done()) return;
    f.button("als_run", "Run", [] {
        bw::autoLearnRun();
        fxLearnDialog() = FxlDialog::AutoLearnPreview;
    });
    f.button("als_cancel", "Cancel", [] { closeDialog(); }, /*same*/ true);
}

// One of the preview's tables: a tick, the slot or position, the parameter,
// how sure AutoLearn is, and Learn.
void autoLearnTable(Form& f, const std::string& k, int table, const std::vector<bw::AutoLearnRow>& rows, const char* second)
{
    if (rows.empty()) return;
    static const char* const kTag[3] = {"slot", "strip", "vpot"};
    f.tableBegin({"", second, "Param", "Conf", "Learn"});
    for (int i = 0; i < static_cast<int>(rows.size()); ++i) {
        const bw::AutoLearnRow& r   = rows[static_cast<size_t>(i)];
        const std::string       rid = k + "al_" + kTag[table] + std::to_string(i) + "_";
        f.row();
        f.cell();
        // A row whose parameter another accepted row has too is marked (webui/fxlearn.js).
        f.custom("fxlrow", (rid + "mark").c_str(), [&](Json& o) { o.kv("on", r.conflict); }, [](const Msg&) {});
        f.sameLine();
        f.toggle((rid + "acc").c_str(), "", r.accepted, [table, i](bool on) { bw::autoLearnSetAccepted(table, i, on); });
        f.cell();
        // A slot takes a display label of its own; its name shows while there is none.
        if (table == bw::kAlSlots)
            f.input((rid + "label").c_str(), "", r.label, r.name.c_str(), [i](const std::string& s) { bw::autoLearnSetLabel(i, s); });
        else
            f.text(r.name);
        f.cell();
        const std::string pid = rid + "param";
        if (f.popup(pid.c_str(), r.paramText, "", {}, false, /*field*/ true)) {
            f.input("al_filter", "", g_alFilter, "filter\xE2\x80\xA6", [](const std::string& s) { g_alFilter = s; }, nullptr, 0, /*focus*/ true);
            f.choice((pid + ":none").c_str(), "(unmapped)", r.param < 0, [table, i] {
                bw::autoLearnSetParam(table, i, -1);
                openPopup().clear();
            });
            for (const bw::Choice& c : bw::autoLearnParamChoices(g_alFilter)) {
                const int p = c.value;
                f.choice((pid + ":" + std::to_string(p)).c_str(), c.label, p == r.param, [table, i, p] {
                    bw::autoLearnSetParam(table, i, p);
                    openPopup().clear();
                });
            }
        }
        f.popupEnd();
        f.cell();
        // The ImGui pane's four colours: the user's pick, sure, fairly sure, a guess.
        if (r.confLevel == 0) f.note(r.conf);
        else                  f.toned(r.conf, r.confLevel == 1 ? 1 : r.confLevel == 2 ? 3 : 2);
        f.cell();
        fxlButton(f, rid + "learn", r.listening ? "wiggle\xE2\x80\xA6" : "Learn", [table, i] { bw::autoLearnToggleLearn(table, i); }, false, {},
                  true, r.listening);
    }
    f.tableEnd();
}

void autoLearnPreview(Form& f, const std::string& k)
{
    // A list that opens starts unfiltered.
    if (openPopup() != g_alFilterFor) {
        g_alFilter.clear();
        g_alFilterFor = openPopup();
    }
    const bw::AutoLearnPreview p = bw::autoLearnPreview();
    f.text("AutoLearn results \xE2\x80\x94 " + p.domain + " map");
    char counts[200];
    snprintf(counts, sizeof(counts), "  %zu SSL slot \xC2\xB7 %zu UF8 Strip \xC2\xB7 %zu UF8 V-Pot suggestion(s)", p.rows[bw::kAlSlots].size(),
             p.rows[bw::kAlStrips].size(), p.rows[bw::kAlVpots].size());
    f.note(counts);
    if (p.conflicts > 0) {
        char warn[200];
        snprintf(warn, sizeof(warn),
                 "\xE2\x9A\xA0 %d param conflict(s) \xE2\x80\x94 two slots target the "
                 "same plug-in param. Repick or unmap to resolve.",
                 p.conflicts);
        f.toned(warn, 2);
    }
    autoLearnTable(f, k, bw::kAlSlots, p.rows[bw::kAlSlots], "SSL Slot");
    if (f.done()) return;
    autoLearnTable(f, k, bw::kAlStrips, p.rows[bw::kAlStrips], "Position");
    if (f.done()) return;
    autoLearnTable(f, k, bw::kAlVpots, p.rows[bw::kAlVpots], "Position");
    if (f.done()) return;

    f.button("al_apply", "Apply", [] {
        bw::autoLearnApply();
        closeDialog();
    });
    f.button("al_cancel", "Cancel", [] {
        bw::autoLearnCancel();
        closeDialog();
    }, /*same*/ true);
    f.button("al_all", "All", [] { bw::autoLearnAcceptAll(true); }, /*same*/ true);
    f.button("al_none", "None", [] { bw::autoLearnAcceptAll(false); }, /*same*/ true);
}

} // namespace

void fxLearnDialogs(Form& f, const std::string& match)
{
    const std::string k = "m:" + match + ":";
    // A dialog about the map the editor is on has nothing to stand on without one.
    if (match.empty() && fxLearnDialog() != FxlDialog::NewMap && fxLearnDialog() != FxlDialog::Clash) closeDialog();

    if (dialog(f, FxlDialog::NewMap, "dlg_new", "New User Plug-in Map")) newMap(f);
    f.dialogEnd();
    if (f.done()) return;
    if (dialog(f, FxlDialog::Delete, "dlg_delete", "Delete learned FX")) deleteMap(f);
    f.dialogEnd();
    if (f.done()) return;
    if (dialog(f, FxlDialog::Share, "dlg_share", "Share Plug-in Mapping")) share(f);
    f.dialogEnd();
    if (f.done()) return;
    if (dialog(f, FxlDialog::Clash, "dlg_clash", "Mapping already exists")) clash(f);
    f.dialogEnd();
    if (f.done()) return;
    if (dialog(f, FxlDialog::GrMeter, "dlg_gr", "GR meter parameter")) grMeter(f, k);
    f.dialogEnd();
    if (f.done()) return;
    if (dialog(f, FxlDialog::AutoLearnSetup, "dlg_alsetup", "AutoLearn Setup")) autoLearnSetup(f, k);
    f.dialogEnd();
    if (f.done()) return;
    if (dialog(f, FxlDialog::AutoLearnPreview, "dlg_alpreview", "AutoLearn Preview")) autoLearnPreview(f, k);
    f.dialogEnd();
}

} // namespace uf8::webui
