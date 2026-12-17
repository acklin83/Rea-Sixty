#include "DawBridge.h"
#include "DawPeer.h"

#include "JsonTree.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace orc::daw {

namespace {

constexpr const char* kFieldNames[] = { "name", "rgb", "fader", "pan", "mute", "solo", "sel",
                                        "arm", "meter", "focus", "sends", "transport", "actions", "strip" };
static_assert(sizeof(kFieldNames) / sizeof(kFieldNames[0]) == static_cast<size_t>(Field::Count),
              "a name per field");

constexpr std::uint32_t bit(Field f) { return 1u << static_cast<int>(f); }

std::string num(double v)
{
    char b[32];
    snprintf(b, sizeof(b), "%.4f", v);
    // "0.7100" → "0.71", "1.0000" → "1": shorter lines, same value.
    std::string s(b);
    if (s.find('.') != std::string::npos) {
        while (!s.empty() && s.back() == '0') s.pop_back();
        if (!s.empty() && s.back() == '.') s.pop_back();
    }
    return s;
}

// A value read from an element: the parser gives numbers and booleans unquoted.
const char* raw(const wdl_json_element* e, const char* name)
{
    return e ? e->get_string_by_name(name, true) : nullptr;
}
bool has(const wdl_json_element* e, const char* name) { return raw(e, name) != nullptr; }

// A parsed element as JSON text again (the "ext" line's data, passed on unread).
std::string toJson(const wdl_json_element* e)
{
    if (!e) return "null";
    if (e->is_object()) {
        std::string o = "{";
        for (int i = 0; const wdl_json_element* c = e->enum_item(i); ++i) {
            if (i) o += ",";
            o += jsonString(e->enum_item_name(i) ? e->enum_item_name(i) : "") + ":" + toJson(c);
        }
        return o + "}";
    }
    if (e->is_array()) {
        std::string o = "[";
        for (int i = 0; const wdl_json_element* c = e->enum_item(i); ++i) o += (i ? "," : "") + toJson(c);
        return o + "]";
    }
    if (const char* s = e->get_string_value()) return jsonString(s);
    const char* v = e->get_string_value(true);
    return v ? std::string(v) : std::string("null");
}
double numOf(const wdl_json_element* e, const char* name, double dflt = 0.0)
{
    const char* v = raw(e, name);
    return v ? std::atof(v) : dflt;
}
bool flagOf(const wdl_json_element* e, const char* name)
{
    const char* v = raw(e, name);
    return v && (std::strcmp(v, "true") == 0 || std::strcmp(v, "1") == 0);
}
std::string strOf(const wdl_json_element* e, const char* name)
{
    const char* v = e ? e->get_string_by_name(name) : nullptr;
    return v ? std::string(v) : std::string();
}
double clamp01(double v) { return v < 0.0 ? 0.0 : v > 1.0 ? 1.0 : v; }

} // namespace

const char* fieldName(Field f)
{
    const int i = static_cast<int>(f);
    return (i >= 0 && i < static_cast<int>(Field::Count)) ? kFieldNames[i] : "";
}

// ── lines out ────────────────────────────────────────────────────────────────

std::string helloLine(int slot, int first, int count)
{
    return "{\"ev\":\"hello\",\"app\":\"ORC\",\"proto\":" + std::to_string(kProto)
         + ",\"slot\":" + std::to_string(slot + 1)
         + ",\"first\":" + std::to_string(first) + ",\"count\":" + std::to_string(count) + "}";
}
std::string windowLine(int first, int count)
{
    return "{\"ev\":\"window\",\"first\":" + std::to_string(first) + ",\"count\":" + std::to_string(count) + "}";
}
std::string bankLine(int delta)
{
    return "{\"ev\":\"bank\",\"d\":" + std::to_string(delta) + "}";
}
std::string setLine(int strip, Field f, double v)
{
    return "{\"ev\":\"set\",\"strip\":" + std::to_string(strip) + ",\"f\":" + jsonString(fieldName(f))
         + ",\"v\":" + num(v) + "}";
}
std::string touchLine(int strip, bool on)
{
    return "{\"ev\":\"touch\",\"strip\":" + std::to_string(strip) + ",\"on\":" + (on ? "true" : "false") + "}";
}
std::string keyLine(int strip, const char* key)
{
    return "{\"ev\":\"key\",\"strip\":" + std::to_string(strip) + ",\"k\":" + jsonString(key) + "}";
}
std::string actionLine(const std::string& id)
{
    return "{\"ev\":\"action\",\"id\":" + jsonString(id) + "}";
}
std::string pressLine(const std::string& id, bool down)
{
    return "{\"ev\":\"press\",\"id\":" + jsonString(id) + ",\"down\":" + (down ? "true" : "false") + "}";
}
std::string jogLine(int delta)
{
    return "{\"ev\":\"jog\",\"d\":" + std::to_string(delta) + "}";
}
std::string errorLine(const std::string& msg)
{
    return "{\"ev\":\"error\",\"msg\":" + jsonString(msg) + "}";
}
std::string pongLine() { return "{\"ev\":\"pong\"}"; }

// ── the bridge ───────────────────────────────────────────────────────────────

// ⇨ THE ROUTERS (DawPeer.h), kept here and not with the socket, so the bridge is
// plain data and a tool can run it without one (tools/ext_sim, plan 19, F6).
namespace {
std::atomic<PeerRouter*> g_peerRouter{nullptr};
std::atomic<ExtRouter*>  g_extRouter{nullptr};
} // namespace
void        setPeerRouter(PeerRouter* r) { g_peerRouter.store(r); }
PeerRouter* peerRouter()                 { return g_peerRouter.load(); }
void        setExtRouter(ExtRouter* r)   { g_extRouter.store(r); }
ExtRouter*  extRouter()                  { return g_extRouter.load(); }

Bridge& bridge()
{
    static Bridge b;
    return b;
}

bool Bridge::owns_(int slot, Field f) const
{
    return (slots_[static_cast<size_t>(slot)].owns & bit(f)) != 0;
}

void Bridge::queue_(int slot, std::string line)
{
    auto& q = out_[static_cast<size_t>(slot)];
    // A client that stops reading must not grow ORC without end: the oldest go.
    if (q.size() >= 4096) q.pop_front();
    q.push_back(std::move(line));
}

int Bridge::clampFirst_(const Slot& s, int first) const
{
    if (first < 0) first = 0;
    if (s.total > 0) first = std::min(first, std::max(0, s.total - kStrips));
    return first;
}

// Every "error" answer to a slot's line is counted on the slot (daw_check).
Bridge::Result Bridge::line(int slot, const std::string& text)
{
    Result r = line_(slot, text);
    if (slot < 0 || slot >= kSlots) return r;
    for (const std::string& rep : r.reply) {
        if (rep.rfind("{\"ev\":\"error\"", 0) != 0) continue;
        std::lock_guard<std::mutex> lk(mx_);
        Slot& s = s_(slot);
        if (!s.connected) break;
        ++s.errors;
    }
    return r;
}

Bridge::Result Bridge::line_(int slot, const std::string& text)
{
    Result r;
    r.slot = slot;
    wdl_json_parser jp;
    const wdl_json_element* root = jp.parse(text.c_str(), static_cast<int>(text.size()));
    JsonTreeGuard rootGuard{jp, root};
    if (!root || !root->is_object()) {
        r.reply.push_back(errorLine("not a JSON object"));
        return r;
    }
    const std::string ev = strOf(root, "ev");
    if (ev == "ping") { r.reply.push_back(pongLine()); return r; }
    if (ev != "m") gen_.fetch_add(1);   // orc.on("daw"): anything but the meters

    std::lock_guard<std::mutex> lk(mx_);
    if (ev == "hello") {
        if (slot >= 0) { r.reply.push_back(errorLine("hello twice")); return r; }
        const int proto = has(root, "proto") ? std::atoi(raw(root, "proto")) : 1;
        if (proto < 1 || proto > kProto) {
            r.reply.push_back(errorLine("ORC speaks proto " + std::to_string(kProto)));
            r.close = true;
            return r;
        }
        // ⇨ An extension's app part (DawPeer.h): no slot, ever (LP2).
        if (has(root, "ext")) {
            const std::string id = strOf(root, "ext");
            PeerRouter* pr = peerRouter();
            if (id.empty() || !pr || !pr->accepts(id)) {
                r.reply.push_back(errorLine("no running extension " + id + " takes an app part"));
                r.close = true;
                return r;
            }
            r.ext = id;
            r.extVer = strOf(root, "ver");
            r.reply.push_back("{\"ev\":\"hello\",\"proto\":" + std::to_string(kProto) + ",\"ext\":" + jsonString(id) + "}");
            return r;
        }
        // LP1: the socket may be up for extensions only.
        if (!slotsOpen_.load()) {
            r.reply.push_back(errorLine("the DAW bridge is off"));
            r.close = true;
            return r;
        }
        // The slot asked for (1-3) if it is free, else the first free one.
        int want = has(root, "slot") ? std::atoi(raw(root, "slot")) - 1 : -1;
        if (want < 0 || want >= kSlots || slots_[static_cast<size_t>(want)].connected) {
            want = -1;
            for (int i = 0; i < kSlots; ++i)
                if (!slots_[static_cast<size_t>(i)].connected) { want = i; break; }
        }
        if (want < 0) {
            r.reply.push_back(errorLine("all three DAW slots are taken"));
            r.close = true;
            return r;
        }
        Slot& s = s_(want);
        s = Slot{};
        s.connected = true;
        s.daw = strOf(root, "daw");
        s.ver = strOf(root, "ver");
        s.dawBanks = strOf(root, "banks") == "daw";
        s.dialect  = strOf(root, "dialect");
        s.owns = kAllFields;
        if (const wdl_json_element* o = root->get_item_by_name("owns"); o && o->is_array()) {
            s.owns = 0;
            for (int i = 0; const wdl_json_element* e = o->enum_item(i); ++i) {
                const char* n = e->get_string_value();
                bool known = false;
                for (int f = 0; n && f < static_cast<int>(Field::Count); ++f)
                    if (std::strcmp(n, kFieldNames[f]) == 0) { s.owns |= 1u << f; known = true; }
                if (!known) s.lastError = std::string("unknown field in owns: ") + (n ? n : "?");
            }
        }
        out_[static_cast<size_t>(want)].clear();
        if (!slots_[static_cast<size_t>(active_)].connected) active_ = want;
        r.slot = want;
        r.reply.push_back(helloLine(want, s.first, kStrips));
        return r;
    }
    if (slot < 0 || slot >= kSlots || !slots_[static_cast<size_t>(slot)].connected) {
        r.reply.push_back(errorLine("say hello first"));
        return r;
    }
    Slot& s = s_(slot);
    // A value for a field this client does not own: dropped, counted.
    auto mine = [&](Field f, const wdl_json_element* e, const char* key) {
        if (!has(e, key)) return false;
        if (s.owns & bit(f)) return true;
        ++s.dropped;
        s.lastError = std::string("not owned: ") + fieldName(f);
        return false;
    };

    if (ev == "ch") {
        const int i = has(root, "strip") ? std::atoi(raw(root, "strip")) : -1;
        if (i < 0 || i >= kStrips) { r.reply.push_back(errorLine("strip is 0-7")); return r; }
        Channel& c = s.ch[static_cast<size_t>(i)];
        c.present = true;
        if (has(root, "id")) c.id = strOf(root, "id");
        if (mine(Field::Name, root, "name")) c.name = strOf(root, "name");
        if (mine(Field::Rgb, root, "rgb")) {
            const std::string v = strOf(root, "rgb");
            c.hasRgb = !v.empty();
            c.rgb = c.hasRgb ? static_cast<std::uint32_t>(std::strtoul(v.c_str(), nullptr, 16)) & 0xFFFFFFu : 0;
        }
        if (mine(Field::Fader, root, "fader")) c.fader = clamp01(numOf(root, "fader"));
        if (mine(Field::Fader, root, "ft"))    c.faderText = strOf(root, "ft");
        if (mine(Field::Pan, root, "pan"))     c.pan = clamp01(numOf(root, "pan", 0.5));
        if (mine(Field::Pan, root, "pt"))      c.panText = strOf(root, "pt");
        if (mine(Field::Pan, root, "vs"))      c.vpotStyle = std::clamp(std::atoi(raw(root, "vs")), 0, 2);
        if (mine(Field::Pan, root, "vp"))      c.vpot = std::clamp(numOf(root, "vp"), -1.0, 1.0);
        if (mine(Field::Name, root, "lo"))     c.lower = strOf(root, "lo");
        if (mine(Field::Mute, root, "mute"))   c.mute = flagOf(root, "mute");
        if (mine(Field::Solo, root, "solo"))   c.solo = flagOf(root, "solo");
        if (mine(Field::Sel, root, "sel"))     c.sel  = flagOf(root, "sel");
        if (mine(Field::Arm, root, "arm"))     c.arm  = flagOf(root, "arm");
        return r;
    }
    if (ev == "clear") {   // a strip with nothing on it (fewer tracks than strips)
        const int i = has(root, "strip") ? std::atoi(raw(root, "strip")) : -1;
        if (i >= 0 && i < kStrips) s.ch[static_cast<size_t>(i)] = Channel{};
        return r;
    }
    // ⇨ THE CHANNEL STRIP BY NAME (plan 20, U-D3).
    if (ev == "strip" || ev == "sp" || ev == "sk") {
        if (!(s.owns & bit(Field::Strip))) { ++s.dropped; s.lastError = "not owned: strip"; return r; }
        const std::string part = strOf(root, "part");
        if (part != "cs" && part != "bc") { r.reply.push_back(errorLine("part is cs or bc")); return r; }
        StripPart& p = part == "cs" ? s.cs : s.bc;
        if (ev == "strip") {
            if (flagOf(root, "none")) { p = StripPart{}; return r; }
            p.present = true;
            if (has(root, "track"))  p.track  = strOf(root, "track");
            if (has(root, "plugin")) p.plugin = strOf(root, "plugin");
            if (has(root, "rgb")) {
                const std::string v = strOf(root, "rgb");
                p.hasRgb = !v.empty();
                p.rgb = p.hasRgb ? static_cast<std::uint32_t>(std::strtoul(v.c_str(), nullptr, 16)) & 0xFFFFFFu : 0;
            }
            if (has(root, "n"))      p.number = std::max(0, std::atoi(raw(root, "n")));
            if (has(root, "bypass")) p.bypass = flagOf(root, "bypass");
            return r;
        }
        const std::string role = strOf(root, "role");
        if (role.empty()) { r.reply.push_back(errorLine("role is missing")); return r; }
        if (ev == "sp") {
            StripParam& q = p.params[role];
            q.value = has(root, "v") ? std::clamp(numOf(root, "v"), 0.0, 1.0) : -1.0;
            if (has(root, "x"))    q.text = strOf(root, "x");
            if (has(root, "name")) q.name = strOf(root, "name");
        } else {
            p.keys[role] = flagOf(root, "on") ? 1 : 0;
        }
        return r;
    }
    if (ev == "gr") {
        if (!(s.owns & bit(Field::Strip))) { ++s.dropped; s.lastError = "not owned: strip"; return r; }
        if (has(root, "comp")) s.grComp = std::clamp(numOf(root, "comp"), 0.0, 20.0);
        if (has(root, "gate")) s.grGate = std::clamp(numOf(root, "gate"), 0.0, 20.0);
        if (has(root, "bus"))  s.grBus  = std::clamp(numOf(root, "bus"), 0.0, 20.0);
        return r;
    }
    if (ev == "total") {
        s.total = std::max(0, std::atoi(raw(root, "n") ? raw(root, "n") : "0"));
        const int f = clampFirst_(s, s.first);
        if (f != s.first) { s.first = f; queue_(slot, windowLine(f, kStrips)); }
        return r;
    }
    if (ev == "m") {
        if (!(s.owns & bit(Field::Meter))) { ++s.dropped; s.lastError = "not owned: meter"; return r; }
        const wdl_json_element* v = root->get_item_by_name("v");
        if (!v || !v->is_array()) return r;
        for (int k = 0; k < kStrips * 2; ++k) {
            const wdl_json_element* e = v->enum_item(k);
            const char* t = e ? e->get_string_value(true) : nullptr;
            const double db = t ? std::atof(t) : -150.0;
            Channel& c = s.ch[static_cast<size_t>(k / 2)];
            (k % 2 ? c.meterR : c.meterL) = db;
        }
        return r;
    }
    if (ev == "focus") {
        if (!(s.owns & bit(Field::Focus))) { ++s.dropped; s.lastError = "not owned: focus"; return r; }
        s.focusName = strOf(root, "name");
        s.params.clear();
        if (const wdl_json_element* a = root->get_item_by_name("params"); a && a->is_array())
            for (int i = 0; const wdl_json_element* e = a->enum_item(i); ++i)
                s.params.push_back(Param{ strOf(e, "n"), strOf(e, "x"), clamp01(numOf(e, "v")) });
        return r;
    }
    if (ev == "sends") {
        if (!(s.owns & bit(Field::Sends))) { ++s.dropped; s.lastError = "not owned: sends"; return r; }
        s.sends.clear();
        if (const wdl_json_element* a = root->get_item_by_name("list"); a && a->is_array())
            for (int i = 0; const wdl_json_element* e = a->enum_item(i); ++i)
                s.sends.push_back(Send{ strOf(e, "n"), strOf(e, "x"), clamp01(numOf(e, "v")), flagOf(e, "on") });
        return r;
    }
    if (ev == "transport") {
        if (!(s.owns & bit(Field::Transport))) { ++s.dropped; s.lastError = "not owned: transport"; return r; }
        if (has(root, "play"))  s.play  = flagOf(root, "play");
        if (has(root, "rec"))   s.rec   = flagOf(root, "rec");
        if (has(root, "cycle")) s.cycle = flagOf(root, "cycle");
        if (has(root, "tc"))    s.timecode = strOf(root, "tc");
        return r;
    }
    if (ev == "actions") {
        if (!(s.owns & bit(Field::Actions))) { ++s.dropped; s.lastError = "not owned: actions"; return r; }
        s.actions.clear();
        if (const wdl_json_element* a = root->get_item_by_name("list"); a && a->is_array())
            for (int i = 0; const wdl_json_element* e = a->enum_item(i); ++i)
                s.actions.push_back(Action{ strOf(e, "id"), strOf(e, "name"), flagOf(e, "toggle"), false });
        return r;
    }
    if (ev == "lamp") {
        if (!(s.owns & bit(Field::Actions))) { ++s.dropped; s.lastError = "not owned: actions"; return r; }
        const std::string id = strOf(root, "id");
        const int v = has(root, "v") ? std::atoi(raw(root, "v")) : 0;
        if (v) s.lamps[id] = v;
        else   s.lamps.erase(id);
        return r;
    }
    if (ev == "state") {
        const std::string id = strOf(root, "id");
        for (auto& a : s.actions) if (a.id == id) a.on = flagOf(root, "on");
        return r;
    }
    if (ev == "ext") {
        // ⇨ A MESSAGE FOR AN EXTENSION (plan 19, F3), data passed on as it came.
        const std::string id = strOf(root, "ext");
        const wdl_json_element* d = root->get_item_by_name("data");
        const std::string json = d ? toJson(d) : std::string("null");
        ExtRouter* er = extRouter();
        if (id.empty() || !er || !er->message(id, slot, json))
            r.reply.push_back(errorLine("no running extension " + id + " takes DAW messages"));
        return r;
    }
    r.reply.push_back(errorLine("unknown ev: " + ev));
    return r;
}

bool Bridge::sendExt(int slot, const std::string& extId, const std::string& json)
{
    std::lock_guard<std::mutex> lk(mx_);
    if (slot < 0 || slot >= kSlots || !slots_[static_cast<size_t>(slot)].connected) return false;
    queue_(slot, "{\"ev\":\"ext\",\"ext\":" + jsonString(extId) + ",\"data\":" + json + "}");
    return true;
}

void Bridge::detach(int slot)
{
    if (slot < 0 || slot >= kSlots) return;
    gen_.fetch_add(1);
    std::lock_guard<std::mutex> lk(mx_);
    s_(slot) = Slot{};
    out_[static_cast<size_t>(slot)].clear();
    if (active_ == slot)
        for (int k = 1; k < kSlots; ++k) {
            const int n = (slot + k) % kSlots;
            if (slots_[static_cast<size_t>(n)].connected) { active_ = n; break; }
        }
}

std::vector<std::string> Bridge::takeOutgoing(int slot)
{
    std::vector<std::string> v;
    if (slot < 0 || slot >= kSlots) return v;
    std::lock_guard<std::mutex> lk(mx_);
    auto& q = out_[static_cast<size_t>(slot)];
    v.assign(std::make_move_iterator(q.begin()), std::make_move_iterator(q.end()));
    q.clear();
    return v;
}

Slot Bridge::snapshot(int slot) const
{
    std::lock_guard<std::mutex> lk(mx_);
    if (slot < 0 || slot >= kSlots) return Slot{};
    return slots_[static_cast<size_t>(slot)];
}

int Bridge::active() const
{
    std::lock_guard<std::mutex> lk(mx_);
    return active_;
}

bool Bridge::connected(int slot) const
{
    std::lock_guard<std::mutex> lk(mx_);
    return slot >= 0 && slot < kSlots && slots_[static_cast<size_t>(slot)].connected;
}

bool Bridge::anyConnected() const
{
    std::lock_guard<std::mutex> lk(mx_);
    for (const auto& s : slots_) if (s.connected) return true;
    return false;
}

bool Bridge::select(int slot)
{
    gen_.fetch_add(1);
    std::lock_guard<std::mutex> lk(mx_);
    if (slot < 0 || slot >= kSlots || !slots_[static_cast<size_t>(slot)].connected) return false;
    active_ = slot;
    return true;
}

bool Bridge::cycle()
{
    gen_.fetch_add(1);
    std::lock_guard<std::mutex> lk(mx_);
    for (int k = 1; k <= kSlots; ++k) {
        const int n = (active_ + k) % kSlots;
        if (slots_[static_cast<size_t>(n)].connected) {
            const bool moved = n != active_;
            active_ = n;
            return moved;
        }
    }
    return false;
}

void Bridge::setFader(int strip, double v)
{
    gen_.fetch_add(1);
    if (strip < 0 || strip >= kStrips) return;
    std::lock_guard<std::mutex> lk(mx_);
    Slot& s = s_(active_);
    if (!s.connected || !owns_(active_, Field::Fader)) return;
    s.ch[static_cast<size_t>(strip)].fader = clamp01(v);
    queue_(active_, setLine(strip, Field::Fader, clamp01(v)));
}

void Bridge::setPan(int strip, double v)
{
    gen_.fetch_add(1);
    if (strip < 0 || strip >= kStrips) return;
    std::lock_guard<std::mutex> lk(mx_);
    Slot& s = s_(active_);
    if (!s.connected || !owns_(active_, Field::Pan)) return;
    s.ch[static_cast<size_t>(strip)].pan = clamp01(v);
    queue_(active_, setLine(strip, Field::Pan, clamp01(v)));
}

void Bridge::touch(int strip, bool on)
{
    gen_.fetch_add(1);
    if (strip < 0 || strip >= kStrips) return;
    std::lock_guard<std::mutex> lk(mx_);
    if (!slots_[static_cast<size_t>(active_)].connected || !owns_(active_, Field::Fader)) return;
    queue_(active_, touchLine(strip, on));
}

void Bridge::key(int strip, Field f)
{
    gen_.fetch_add(1);
    if (strip < 0 || strip >= kStrips) return;
    if (f != Field::Mute && f != Field::Solo && f != Field::Sel && f != Field::Arm) return;
    std::lock_guard<std::mutex> lk(mx_);
    Slot& s = s_(active_);
    if (!s.connected || !owns_(active_, f)) return;
    // The lamp follows at once; the DAW's own answer corrects it if it said no.
    Channel& c = s.ch[static_cast<size_t>(strip)];
    bool& b = f == Field::Mute ? c.mute : f == Field::Solo ? c.solo : f == Field::Sel ? c.sel : c.arm;
    b = !b;
    queue_(active_, keyLine(strip, fieldName(f)));
}

void Bridge::moveWindow(int delta)
{
    gen_.fetch_add(1);
    std::lock_guard<std::mutex> lk(mx_);
    Slot& s = s_(active_);
    if (!s.connected || delta == 0) return;
    // MCU and HUI: the DAW knows where it is and answers with the new strips.
    if (s.dawBanks) { queue_(active_, bankLine(delta)); return; }
    const int f = clampFirst_(s, s.first + delta);
    if (f == s.first) return;
    s.first = f;
    // The strips' old contents belong to the old window; the client sends the new.
    for (auto& c : s.ch) c = Channel{};
    queue_(active_, windowLine(f, kStrips));
}

void Bridge::press(const std::string& id, bool down)
{
    std::lock_guard<std::mutex> lk(mx_);
    if (!slots_[static_cast<size_t>(active_)].connected || !owns_(active_, Field::Actions)) return;
    queue_(active_, pressLine(id, down));
}

void Bridge::jog(int delta)
{
    if (delta == 0) return;
    std::lock_guard<std::mutex> lk(mx_);
    if (!slots_[static_cast<size_t>(active_)].connected || !owns_(active_, Field::Transport)) return;
    queue_(active_, jogLine(delta));
}

void Bridge::vpot(int strip, int detents)
{
    if (detents == 0 || strip < 0 || strip >= kStrips) return;
    gen_.fetch_add(1);
    std::lock_guard<std::mutex> lk(mx_);
    if (!slots_[static_cast<size_t>(active_)].connected || !owns_(active_, Field::Pan)) return;
    queue_(active_, "{\"ev\":\"vpot\",\"strip\":" + std::to_string(strip) + ",\"n\":" + std::to_string(detents) + "}");
}

void Bridge::stripTurn(const std::string& part, const std::string& role, int detents, bool fine)
{
    if (detents == 0) return;
    gen_.fetch_add(1);
    std::lock_guard<std::mutex> lk(mx_);
    if (!slots_[static_cast<size_t>(active_)].connected || !owns_(active_, Field::Strip)) return;
    queue_(active_, "{\"ev\":\"sturn\",\"part\":" + jsonString(part) + ",\"role\":" + jsonString(role)
                    + ",\"n\":" + std::to_string(detents) + ",\"fine\":" + (fine ? "true" : "false") + "}");
}

void Bridge::stripPress(const std::string& part, const std::string& role, bool down)
{
    gen_.fetch_add(1);
    std::lock_guard<std::mutex> lk(mx_);
    if (!slots_[static_cast<size_t>(active_)].connected || !owns_(active_, Field::Strip)) return;
    queue_(active_, "{\"ev\":\"spress\",\"part\":" + jsonString(part) + ",\"role\":" + jsonString(role)
                    + ",\"down\":" + (down ? "true" : "false") + "}");
}

void Bridge::stripPick(const std::string& part, int delta)
{
    if (delta == 0) return;
    gen_.fetch_add(1);
    std::lock_guard<std::mutex> lk(mx_);
    if (!slots_[static_cast<size_t>(active_)].connected || !owns_(active_, Field::Strip)) return;
    queue_(active_, "{\"ev\":\"spick\",\"part\":" + jsonString(part) + ",\"d\":" + std::to_string(delta) + "}");
}

void Bridge::runAction(const std::string& id)
{
    std::lock_guard<std::mutex> lk(mx_);
    if (!slots_[static_cast<size_t>(active_)].connected || !owns_(active_, Field::Actions)) return;
    queue_(active_, actionLine(id));
}

void Bridge::reset()
{
    gen_.fetch_add(1);
    std::lock_guard<std::mutex> lk(mx_);
    for (auto& s : slots_) s = Slot{};
    for (auto& q : out_) q.clear();
    active_ = 0;
}

// ── orc.daw (plan 19, F2) ────────────────────────────────────────────────────

namespace {
std::string numJson(double v)
{
    char b[32];
    snprintf(b, sizeof b, "%.6g", v);
    return b;
}
std::string jbool(bool v) { return v ? "true" : "false"; }
std::string hexRgb(std::uint32_t rgb)
{
    char b[8];
    snprintf(b, sizeof b, "%06X", static_cast<unsigned>(rgb & 0xFFFFFFu));
    return b;
}
} // namespace

std::string slotsJson(const Bridge& b)
{
    const int act = b.active();
    std::string o = "[";
    for (int i = 0; i < kSlots; ++i) {
        const Slot s = b.snapshot(i);
        if (i) o += ",";
        o += "{\"slot\":" + std::to_string(i + 1) + ",\"connected\":" + jbool(s.connected)
           + ",\"active\":" + jbool(s.connected && i == act) + ",\"daw\":" + jsonString(s.daw)
           + ",\"dialect\":" + jsonString(s.dialect.empty() ? std::string("socket") : s.dialect) + "}";
    }
    return o + "]";
}

std::string slotJson(const Bridge& b, int slot)
{
    if (slot < 0 || slot >= kSlots) return {};
    const Slot s = b.snapshot(slot);
    if (!s.connected) return {};
    std::string o = "{\"slot\":" + std::to_string(slot + 1) + ",\"daw\":" + jsonString(s.daw)
                  + ",\"dialect\":" + jsonString(s.dialect.empty() ? std::string("socket") : s.dialect)
                  + ",\"active\":" + jbool(b.active() == slot)
                  + ",\"first\":" + std::to_string(s.first + 1) + ",\"total\":" + std::to_string(s.total)
                  + ",\"strips\":[";
    for (int i = 0; i < kStrips; ++i) {
        const Channel& c = s.ch[static_cast<size_t>(i)];
        if (i) o += ",";
        o += "{\"present\":" + jbool(c.present) + ",\"id\":" + jsonString(c.id) + ",\"name\":" + jsonString(c.name)
           + (c.hasRgb ? ",\"colour\":" + jsonString(hexRgb(c.rgb)) : std::string())
           + ",\"fader\":" + numJson(c.fader) + ",\"faderText\":" + jsonString(c.faderText)
           + ",\"pan\":" + numJson(c.pan) + ",\"panText\":" + jsonString(c.panText)
           + ",\"mute\":" + jbool(c.mute) + ",\"solo\":" + jbool(c.solo) + ",\"sel\":" + jbool(c.sel)
           + ",\"arm\":" + jbool(c.arm) + ",\"meterL\":" + numJson(c.meterL) + ",\"meterR\":" + numJson(c.meterR) + "}";
    }
    o += "],\"focus\":{\"name\":" + jsonString(s.focusName) + ",\"params\":[";
    for (std::size_t i = 0; i < s.params.size(); ++i)
        o += std::string(i ? "," : "") + "{\"name\":" + jsonString(s.params[i].name) + ",\"text\":"
           + jsonString(s.params[i].text) + ",\"value\":" + numJson(s.params[i].value) + "}";
    o += "]},\"sends\":[";
    for (std::size_t i = 0; i < s.sends.size(); ++i)
        o += std::string(i ? "," : "") + "{\"name\":" + jsonString(s.sends[i].name) + ",\"text\":"
           + jsonString(s.sends[i].text) + ",\"level\":" + numJson(s.sends[i].level) + ",\"on\":" + jbool(s.sends[i].on) + "}";
    o += "],\"transport\":{\"play\":" + jbool(s.play) + ",\"rec\":" + jbool(s.rec) + ",\"cycle\":" + jbool(s.cycle)
       + ",\"timecode\":" + jsonString(s.timecode) + "},\"actions\":[";
    for (std::size_t i = 0; i < s.actions.size(); ++i)
        o += std::string(i ? "," : "") + "{\"id\":" + jsonString(s.actions[i].id) + ",\"name\":"
           + jsonString(s.actions[i].name) + ",\"toggle\":" + jbool(s.actions[i].toggle) + ",\"on\":" + jbool(s.actions[i].on) + "}";
    o += "],\"lamps\":{";
    bool first = true;
    for (const auto& [id, v] : s.lamps) {
        o += std::string(first ? "" : ",") + jsonString(id) + ":" + std::to_string(v);
        first = false;
    }
    return o + "}}";
}

bool act(Bridge& b, const std::string& op, double a, double c, const std::string& s)
{
    if (!b.anyConnected()) return false;
    const int strip = static_cast<int>(a);
    if (op == "fader")  { if (strip < 0 || strip >= kStrips) return false; b.setFader(strip, std::clamp(c, 0.0, 1.0)); return true; }
    if (op == "pan")    { if (strip < 0 || strip >= kStrips) return false; b.setPan(strip, std::clamp(c, 0.0, 1.0)); return true; }
    if (op == "touch")  { if (strip < 0 || strip >= kStrips) return false; b.touch(strip, c != 0.0); return true; }
    if (op == "key") {
        if (strip < 0 || strip >= kStrips) return false;
        const Field f = s == "mute" ? Field::Mute : s == "solo" ? Field::Solo : s == "sel" ? Field::Sel
                      : s == "arm" ? Field::Arm : Field::Count;
        if (f == Field::Count) return false;
        b.key(strip, f);
        return true;
    }
    if (op == "window") { b.moveWindow(static_cast<int>(a)); return true; }
    if (op == "action") { b.runAction(s); return true; }
    if (op == "press")  { b.press(s, a != 0.0); return true; }
    if (op == "jog")    { b.jog(static_cast<int>(a)); return true; }
    return false;
}

} // namespace orc::daw
