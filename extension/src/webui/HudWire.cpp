// What the extension publishes for a HUD, read back and parsed
// (webui/HudBackend.h). The publishers are publishHud_ and the hud* builders it
// calls (main.cpp, SettingsScreen.cpp), which say beside each payload how it is
// laid out; the Lua companion that was the HUD before read the same payloads
// (scripts/rea_sixty_assignment_hud_imgui.lua in commit 47aa82e3, readState …
// readUf8StripCols), and a line or a field that script tolerated is tolerated
// here.
//
// No REAPER but ExtState: tools/webui_demo and the pane test run this file as
// it is, against payloads their stand-ins write.
#include "HudBackend.h"

#include "reaper_plugin.h"
#include "reaper_plugin_functions.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace uf8::hudweb {

namespace {

std::string raw(const char* key)
{
    const char* v = GetExtState ? GetExtState("rea_sixty", key) : nullptr;
    return v ? std::string(v) : std::string();
}
void tell(const char* key, const std::string& v)
{
    if (!SetExtState) return;
    // Only what changes is written: every write wakes whoever watches the key.
    if (raw(key) != v) SetExtState("rea_sixty", key, v.c_str(), false);
}

// `text` cut at `sep`. `most` > 0: the last piece takes what is left, so a name
// that carries the separator stays whole.
std::vector<std::string> split(const std::string& text, char sep, size_t most = 0)
{
    std::vector<std::string> out;
    size_t at = 0;
    for (;;) {
        const size_t next = (most && out.size() + 1 == most) ? std::string::npos : text.find(sep, at);
        if (next == std::string::npos) {
            out.push_back(text.substr(at));
            return out;
        }
        out.push_back(text.substr(at, next - at));
        at = next + 1;
    }
}
// The lines of a payload, the empty ones left out.
std::vector<std::string> lines(const std::string& text)
{
    std::vector<std::string> out;
    for (std::string& l : split(text, '\n'))
        if (!l.empty()) out.push_back(std::move(l));
    return out;
}
bool isInt(const std::string& s)
{
    if (s.empty()) return false;
    size_t i = (s[0] == '-') ? 1 : 0;
    if (i == s.size()) return false;
    for (; i < s.size(); ++i)
        if (s[i] < '0' || s[i] > '9') return false;
    return true;
}
int toInt(const std::string& s, int fallback = 0)
{
    return isInt(s) ? std::atoi(s.c_str()) : fallback;
}

// "t0:v0,t1:v1,…"
std::vector<std::pair<double, double>> curveOf(const std::string& csv)
{
    std::vector<std::pair<double, double>> out;
    if (csv.empty()) return out;
    for (const std::string& pt : split(csv, ',')) {
        const size_t colon = pt.find(':');
        if (colon == std::string::npos) continue;
        out.emplace_back(atof(pt.substr(0, colon).c_str()), atof(pt.substr(colon + 1).c_str()));
    }
    return out;
}

// One line of a detail payload: `lead` fields before the tuning (the key, and
// for the UF1 its row), then pol;rmin;rmax;sens;dn;stepped;nsteps, for the UF8
// the V-Pot's mode, and the curve last.
std::map<int, Detail> details(const char* key, size_t lead, bool withMode)
{
    std::map<int, Detail> out;
    const size_t fields = lead + 7 + (withMode ? 1 : 0) + 1;
    for (const std::string& line : lines(raw(key))) {
        const std::vector<std::string> f = split(line, ';', fields);
        if (f.size() != fields || !isInt(f[0])) continue;
        Detail d;
        d.pol     = toInt(f[lead]);
        d.rmin    = atof(f[lead + 1].c_str());
        d.rmax    = atof(f[lead + 2].c_str());
        d.sens    = atof(f[lead + 3].c_str());
        d.dn      = atof(f[lead + 4].c_str());
        d.stepped = f[lead + 5] == "1";
        d.nsteps  = toInt(f[lead + 6]);
        if (withMode) d.mode = toInt(f[lead + 7]);
        d.curve   = curveOf(f.back());
        out[toInt(f[0])] = std::move(d);
    }
    return out;
}

// A step list's payload: the key's line, "S;" lines, "P;" lines.
Push pushOf(const std::string& text)
{
    Push pd;
    bool first = true;
    for (const std::string& line : lines(text)) {
        if (first) {
            pd.key = toInt(line, -1);
            first = false;
        } else if (line.compare(0, 2, "S;") == 0) {
            const std::vector<std::string> f = split(line, ';', 6);
            if (f.size() != 6 || !isInt(f[1])) continue;
            pd.steps.push_back({toInt(f[1]), atof(f[2].c_str()), f[3] == "1", f[4] == "1", f[5]});
        } else if (line.compare(0, 2, "P;") == 0) {
            const std::vector<std::string> f = split(line, ';', 4);
            if (f.size() != 4 || !isInt(f[1])) continue;
            PushParam p;
            p.param = toInt(f[1]);
            p.name  = f[2];
            for (const std::string& o : split(f[3], '|')) {
                const size_t tilde = o.find('~');
                if (tilde == std::string::npos) continue;
                p.options.push_back({atof(o.substr(0, tilde).c_str()), o.substr(tilde + 1)});
            }
            pd.params.push_back(std::move(p));
        }
    }
    return pd;
}

int hexOf(const std::string& s, int fallback)
{
    if (s.empty()) return fallback;
    char* end = nullptr;
    const long v = std::strtol(s.c_str(), &end, 16);
    return (end && *end == 0) ? static_cast<int>(v & 0xFFFFFF) : fallback;
}

} // namespace

State state()
{
    State st;
    const std::vector<std::string> f = split(raw("hud_state"), ';', 7);
    if (f.size() != 7) return st;
    st.csPresent = f[1] == "1";
    st.bcPresent = f[2] == "1";
    st.focusDom  = f[3].empty() ? 'n' : f[3][0];
    st.layer     = toInt(f[4]);
    st.csShort   = f[5];
    st.bcShort   = f[6];
    return st;
}

const std::vector<Uc1Control>& uc1Controls()
{
    // Static while the extension runs: parsed once per payload.
    static std::string             s_raw;
    static std::vector<Uc1Control> s_list;
    const std::string text = raw("hud_geom_uc1");
    if (text == s_raw) return s_list;
    s_raw = text;
    s_list.clear();
    bool first = true;
    for (const std::string& line : lines(text)) {
        if (first) { first = false; continue; }   // "UC1;<w>;<h>"
        // idx;shape;cx;cy;r;w;h;dom;label;section;cap;legend
        const std::vector<std::string> f = split(line, ';');
        if (f.size() < 10 || !isInt(f[0]) || f[7].empty()) continue;
        Uc1Control c;
        c.idx     = toInt(f[0]);
        c.knob    = toInt(f[1]) == 0;
        c.dom     = f[7][0];
        c.label   = f[8];
        c.section = f[9];
        s_list.push_back(std::move(c));
    }
    return s_list;
}

std::map<int, Assign> uc1Assign()
{
    std::map<int, Assign> out;
    for (const std::string& line : lines(raw("hud_assign"))) {
        const std::vector<std::string> f = split(line, ';');
        if (f.size() != 3 || !isInt(f[0])) continue;
        out[toInt(f[0])] = {f[1], f[2] == "1"};
    }
    return out;
}

std::map<int, Detail> uc1Detail() { return details("hud_detail", 1, false); }
std::map<int, Detail> uf8Detail() { return details("hud_uf8_detail", 1, true); }
std::map<int, Detail> uf1Detail() { return details("hud_uf1_detail", 2, false); }

Learn uc1Learn()
{
    // "idx;layer", or the older "idx".
    Learn l;
    const std::vector<std::string> f = split(raw("hud_learn"), ';');
    if (f.empty() || !isInt(f[0])) return l;
    l.idx = toInt(f[0], -1);
    if (f.size() > 1) l.layer = toInt(f[1]);
    return l;
}
int uf8Learn() { return toInt(raw("hud_uf8_learn"), -1); }
int uf1Learn() { return toInt(raw("hud_uf1_learn"), -1); }
int extLearn() { return toInt(raw("hud_ext_learn"), -1); }

Boot boot()
{
    // "1;<track>;<fx>;<short>"; the older "1;<short>" is still read.
    Boot b;
    const std::string text = raw("hud_boot");
    if (text.compare(0, 2, "1;") != 0) return b;
    b.active = true;
    const std::vector<std::string> f = split(text, ';', 4);
    b.name = (f.size() == 4 && isInt(f[1]) && isInt(f[2])) ? f[3] : text.substr(2);
    return b;
}

Lcd lcd()
{
    Lcd l;
    const std::string text = raw("hud_lcd");
    const std::vector<std::string> f = split(text, ';', 4);
    if (text.empty() || f.size() != 4) return l;
    l.has = true;
    l.seg = f[0]; l.line1 = f[1]; l.line2 = f[2]; l.line3 = f[3];
    return l;
}

Shorts shorts()
{
    // "<cs>;<bc>;<uf8>;<uf1>"; a payload from before the UF1's field has three.
    Shorts s;
    const std::vector<std::string> f = split(raw("hud_short"), ';', 4);
    if (f.size() < 3) return s;
    s.cs = f[0]; s.bc = f[1]; s.uf8 = f[2];
    if (f.size() > 3) s.uf1 = f[3];
    return s;
}

Fav fav(bool busComp)
{
    Fav out;
    bool first = true;
    for (const std::string& line : lines(raw(busComp ? "hud_bc_fav" : "hud_cs_fav"))) {
        const std::vector<std::string> f = split(line, ';', 3);
        if (first) {
            first = false;
            if (f.size() < 2 || !isInt(f[0])) continue;
            out.cur = toInt(f[0], -1);
            out.has = f[1] == "1";
            if (f.size() > 2) out.source = f[2];
        } else if (f.size() == 3 && isInt(f[0])) {
            const int i = toInt(f[0]);
            if (i >= 0 && i < 8) out.slots[i] = {f[1] == "1", f[2]};
        }
    }
    return out;
}

std::vector<FeelPreset> feel()
{
    std::vector<FeelPreset> out(10);
    for (const std::string& line : lines(raw("hud_feel"))) {
        const std::vector<std::string> f = split(line, ';', 3);
        if (f.size() != 3 || !isInt(f[0])) continue;
        const int i = toInt(f[0]);
        if (i >= 0 && i < static_cast<int>(out.size())) out[static_cast<size_t>(i)] = {f[1] == "1", f[2]};
    }
    return out;
}

std::set<int> pushButtons()
{
    // Every run of digits is a control, whatever stands between them.
    std::set<int> out;
    const std::string text = raw("hud_pushbtns");
    for (size_t i = 0; i < text.size();) {
        if (text[i] < '0' || text[i] > '9') { ++i; continue; }
        int n = 0;
        for (; i < text.size() && text[i] >= '0' && text[i] <= '9'; ++i) n = n * 10 + (text[i] - '0');
        out.insert(n);
    }
    return out;
}

const Push* push(int device)
{
    // ⛔ Parsed once per payload, not once per state: it carries every
    // parameter a step can be added from, with all its options.
    static std::string s_raw[3];
    static Push        s_push[3];
    if (device < 0 || device > 2) return nullptr;
    static const char* const kKeys[3] = {"hud_push", "hud_uf8_push", "hud_uf1_push"};
    const std::string text = raw(kKeys[device]);
    if (text.empty()) return nullptr;
    if (text != s_raw[device]) {
        s_raw[device]  = text;
        s_push[device] = pushOf(text);
    }
    return s_push[device].key >= 0 ? &s_push[device] : nullptr;
}

Uf8State uf8State()
{
    // "UF8;<present>;<faderBank>;<vpotBank>;<boot>;<focus>;<plugNames>;<short>"
    Uf8State st;
    const std::vector<std::string> f = split(raw("hud_uf8_state"), ';', 8);
    if (f.size() != 8) return st;
    st.present   = f[1] == "1";
    st.faderBank = toInt(f[2]);
    st.vpotBank  = toInt(f[3]);
    st.boot      = f[4] == "1";
    st.focus     = f[5] == "1";
    st.pluginNames = f[6] == "1";
    st.shortName = f[7];
    return st;
}

std::map<int, Uf8Cell> uf8Assign()
{
    // "<strip>;<kind>;<paramName>;<inv>;<mode>"; the older form has no mode.
    std::map<int, Uf8Cell> out;
    for (const std::string& line : lines(raw("hud_uf8_assign"))) {
        const std::vector<std::string> f = split(line, ';');
        if ((f.size() != 5 && f.size() != 4) || !isInt(f[0]) || !isInt(f[1])) continue;
        out[toInt(f[1]) * 8 + toInt(f[0])] = {f[2], f[3] == "1", f.size() == 5 ? toInt(f[4]) : 0};
    }
    return out;
}

std::vector<Uf8Bank> uf8Banks()
{
    // "label0;RRGGBB0;label1;RRGGBB1;…"
    std::vector<Uf8Bank> out(8);
    const std::vector<std::string> f = split(raw("hud_uf8_banks"), ';');
    for (size_t b = 0; b < out.size(); ++b) {
        if (b * 2 < f.size()) out[b].label = f[b * 2];
        if (b * 2 + 1 < f.size()) out[b].colour = hexOf(f[b * 2 + 1], -1);
    }
    return out;
}

std::vector<int> uf8StripColours()
{
    std::vector<int> out(8, 0);
    const std::vector<std::string> f = split(raw("hud_uf8_stripcols"), ';');
    for (size_t s = 0; s < out.size() && s < f.size(); ++s) out[s] = hexOf(f[s], 0);
    return out;
}

Uf1 uf1()
{
    Uf1 u;
    const std::string text = raw("hud_uf1_assign");
    if (text.empty()) return u;
    u.has = true;
    for (const std::string& line : lines(text)) {
        if (line.compare(0, 2, "P;") == 0) {
            // "P;<pages>;<page>;<hasMap>;<isBc>;<factory>;<eqGraph>;<linked>;<name>"
            const std::vector<std::string> f = split(line, ';', 9);
            if (f.size() < 3) continue;
            u.pages = toInt(f[1], 1);
            u.page  = toInt(f[2]);
            if (f.size() == 9) {
                u.mapped  = f[3] != "0";
                u.isBc    = f[4] == "1";
                u.factory = f[5] == "1";
                // Packed: the map's own mode times two, plus what it comes to now.
                const int e = toInt(f[6]);
                u.eqMode  = e / 2;
                u.eqOn    = (e % 2) == 1;
                u.linked  = f[7] == "1";
                u.name    = f[8];
            }
        } else {
            // "<pos>;<sk>;<param>;<inv>;<ledRgb>;<inherited>;<label>"
            const std::vector<std::string> f = split(line, ';', 7);
            if (f.size() != 7 || !isInt(f[0]) || !isInt(f[1]) || !isInt(f[2])) continue;
            Uf1Cell c;
            c.param     = toInt(f[2], -1);
            c.inv       = f[3] == "1";
            c.led       = toInt(f[4]) & 0xFFFFFF;
            c.inherited = f[5] == "1";
            c.label     = f[6];
            (toInt(f[1]) == 1 ? u.softKeys : u.vpots)[toInt(f[0])] = std::move(c);
        }
    }
    return u;
}

Uc1Slots uf1Uc1Slots()
{
    Uc1Slots out;
    const std::string text = raw("hud_uf1_uc1slots");
    if (text.empty()) return out;
    out.has = true;
    if (text[0] == 'N') {
        out.noDomain = true;
        return out;
    }
    for (const std::string& line : lines(text)) {
        const std::vector<std::string> f = split(line, ';', 4);
        if (f.size() != 4 || !isInt(f[0]) || !isInt(f[1])) continue;
        out.slots.push_back({toInt(f[0]), toInt(f[1]), f[2], f[3]});
    }
    return out;
}

std::map<int, std::string> usedBy(char scope)
{
    // "<scope>\t<param>\t<label>", joined by ";"
    std::map<int, std::string> out;
    for (const std::string& rec : split(raw("hud_usedby"), ';')) {
        const std::vector<std::string> f = split(rec, '\t', 3);
        if (f.size() != 3 || f[0].size() != 1 || f[0][0] != scope || !isInt(f[1])) continue;
        out[toInt(f[1])] = f[2];
    }
    return out;
}

std::vector<ExtFunc> extFuncs()
{
    // "<slot>\t<param>\t<name>\t<paramName>", joined by ";"
    std::vector<ExtFunc> out;
    const std::string text = raw("hud_extfuncs");
    if (text.empty()) return out;
    for (const std::string& rec : split(text, ';')) {
        const std::vector<std::string> f = split(rec, '\t', 4);
        if (f.size() != 4 || !isInt(f[0]) || !isInt(f[1])) continue;
        out.push_back({toInt(f[0]), toInt(f[1], -1), f[2], f[3]});
    }
    return out;
}

std::vector<AlRow> autoLearn()
{
    std::vector<AlRow> out;
    char buf[96];
    for (const std::string& rec : split(raw("hud_al"), ';')) {
        if (rec.empty()) continue;
        const std::vector<std::string> f = split(rec, '\t');
        AlRow r;
        r.key = rec;
        if (f[0] == "c" && f.size() >= 6) {
            r.kind = 'c'; r.spec = "c:" + f[1] + ":" + f[2];
            r.param = f[3]; r.target = f[4]; r.conf = toInt(f[5]);
        } else if (f[0] == "u" && f.size() >= 3) {
            // Matched nothing: listed, with nothing to accept.
            r.kind = 'u'; r.param = f[2]; r.conf = -1;
        } else if (f[0] == "s" && f.size() >= 7) {
            static const char* const kKinds[4] = {"Fader", "Cut", "Solo", "Sel"};
            const int kind = toInt(f[1], -1);
            r.kind = 's'; r.spec = "s:" + f[1] + ":" + f[2] + ":" + f[3] + ":" + f[4];
            r.param = f[5]; r.conf = toInt(f[6]);
            snprintf(buf, sizeof(buf), "%s %d.%d", (kind >= 0 && kind < 4) ? kKinds[kind] : "?", toInt(f[2]) + 1, toInt(f[3]) + 1);
            r.target = buf;
        } else if (f[0] == "8" && f.size() >= 7) {
            r.kind = '8'; r.spec = "8:" + f[1] + ":" + f[2] + ":" + f[3] + ":" + f[4];
            r.param = f[5]; r.conf = toInt(f[6]);
            snprintf(buf, sizeof(buf), "V-Pot %d.%d.%d", toInt(f[1]) + 1, toInt(f[2]) + 1, toInt(f[3]) + 1);
            r.target = buf;
        } else {
            continue;
        }
        out.push_back(std::move(r));
    }
    return out;
}

std::string takeHint()
{
    const std::string hint = raw("hud_hint");
    if (!hint.empty() && SetExtState) SetExtState("rea_sixty", "hud_hint", "", false);
    return hint;
}

void tellTab(const std::string& tab)
{
    tell("hud_uf8_tab", tab == "uf8" ? "1" : "0");
    tell("hud_uf1_tab", tab == "uf1" ? "1" : "0");
}
void askAutoLearn(const std::string& tab) { tell("hud_al_req", tab); }
void askPush(int device, int key)
{
    static const char* const kKeys[3] = {"hud_push_req", "hud_uf8_push_req", "hud_uf1_push_req"};
    if (device < 0 || device > 2) return;
    tell(kKeys[device], key >= 0 ? std::to_string(key) : std::string());
}
void askUc1Slots(int layer) { tell("hud_uf1_uc1_req", layer >= 0 ? std::to_string(layer) : std::string()); }
void holdLayer(int layer) { tell("hud_ctx_layer", std::to_string(layer >= 0 ? layer : -1)); }

} // namespace uf8::hudweb
