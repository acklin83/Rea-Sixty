#include "ExtFace.h"

#include "lua.h"

#include <algorithm>
#include <map>

namespace orc::ext {

// ── the UF8's input, on the device thread ────────────────────────────────────

void Uf8Link::fader(int s, double pos)
{
    if (s < 0 || s >= kUf8Strips || !refs_.onFader) return;
    faderPos_[static_cast<size_t>(s)].store(std::clamp(pos, 0.0, 1.0));
    if (faderQueued_[static_cast<size_t>(s)].exchange(true)) return;   // a job is waiting, it takes the latest
    const int ref = refs_.onFader;
    port_->post([this, s, ref](lua_State* T) {
        faderQueued_[static_cast<size_t>(s)].store(false);
        lua_getref(T, ref);
        lua_pushinteger(T, s + 1);
        lua_pushnumber(T, faderPos_[static_cast<size_t>(s)].load());
        return 2;
    });
}

void Uf8Link::touch(int s, bool down)
{
    if (s < 0 || s >= kUf8Strips || !refs_.onTouch) return;
    const int ref = refs_.onTouch;
    port_->post([s, down, ref](lua_State* T) {
        lua_getref(T, ref);
        lua_pushinteger(T, s + 1);
        lua_pushboolean(T, down);
        return 2;
    });
}

void Uf8Link::vpot(int p, int steps)
{
    if (p < 0 || p >= kUf8Strips || !refs_.onVpot || steps == 0) return;
    potSteps_[static_cast<size_t>(p)].fetch_add(steps);
    if (potQueued_[static_cast<size_t>(p)].exchange(true)) return;
    const int ref = refs_.onVpot;
    port_->post([this, p, ref](lua_State* T) {
        potQueued_[static_cast<size_t>(p)].store(false);
        const int n = potSteps_[static_cast<size_t>(p)].exchange(0);
        if (n == 0) return -1;
        lua_getref(T, ref);
        lua_pushinteger(T, p + 1);
        lua_pushinteger(T, n);
        return 2;
    });
}

void Uf8Link::softKey(int k, bool down)
{
    if (k < 0 || k >= kUf8Strips || !refs_.onSoftKey) return;
    const int ref = refs_.onSoftKey;
    port_->post([k, down, ref](lua_State* T) {
        lua_getref(T, ref);
        lua_pushinteger(T, k + 1);
        lua_pushboolean(T, down);
        return 2;
    });
}

void Uf8Link::key(int s, StripKey which)
{
    if (s < 0 || s >= kUf8Strips || !refs_.onKey) return;
    const int ref = refs_.onKey;
    port_->post([s, which, ref](lua_State* T) {
        lua_getref(T, ref);
        lua_pushinteger(T, s + 1);
        lua_pushstring(T, stripKeyName(which));
        return 2;
    });
}

void Uf8Link::channel(int steps)
{
    if (!refs_.onChannel || steps == 0) return;
    chanSteps_.fetch_add(steps);
    if (chanQueued_.exchange(true)) return;
    const int ref = refs_.onChannel;
    port_->post([this, ref](lua_State* T) {
        chanQueued_.store(false);
        const int n = chanSteps_.exchange(0);
        if (n == 0) return -1;
        lua_getref(T, ref);
        lua_pushinteger(T, n);
        return 1;
    });
}

void Uf8Link::button(std::uint8_t id, bool down)
{
    const char* name = uf8KeyName(id);
    if (!name || !refs_.onButton) return;
    const int ref = refs_.onButton;
    port_->post([name, down, ref](lua_State* T) {
        lua_getref(T, ref);
        lua_pushstring(T, name);
        lua_pushboolean(T, down);
        return 2;
    });
}

void Uf8Link::leave()
{
    if (!refs_.onLeave) return;
    const int ref = refs_.onLeave;
    port_->post([ref](lua_State* T) {
        lua_getref(T, ref);
        return 0;
    });
}

// ── the UF8's keys by name ───────────────────────────────────────────────────
// The ids are the device's (Bindings.cpp fromUf8DeviceId, Uf8Faces.h uf8key).

namespace {
const std::pair<std::uint8_t, const char*> kUf8Keys[] = {
    { 0x00, "foot1" },      { 0x01, "foot2" },
    { 0x43, "quick1" },     { 0x44, "quick2" },     { 0x45, "quick3" },
    { 0x48, "sendPlugin1" }, { 0x49, "sendPlugin2" }, { 0x4A, "sendPlugin3" }, { 0x4B, "sendPlugin4" },
    { 0x4C, "sendPlugin5" }, { 0x4D, "sendPlugin6" }, { 0x4E, "sendPlugin7" }, { 0x4F, "sendPlugin8" },
    { 0x50, "plugin" },     { 0x51, "channel" },
    { 0x52, "pageLeft" },   { 0x53, "pageRight" },  { 0x54, "flip" },
    { 0x58, "autoOff" },    { 0x59, "autoRead" },   { 0x5A, "autoWrite" },
    { 0x5B, "autoTrim" },   { 0x5C, "autoLatch" },  { 0x5D, "autoTouch" },
    { 0x68, "vpotBank" },   { 0x69, "bank1" },      { 0x6A, "bank2" },      { 0x6B, "bank3" },
    { 0x6C, "bank4" },      { 0x6D, "bank5" },
    { 0x6E, "pan" },        { 0x6F, "fine" },
    { 0x70, "norm" },       { 0x71, "rec" },        { 0x72, "auto" },
    { 0x73, "nav" },        { 0x74, "nudge" },      { 0x75, "focus" },      { 0x76, "channelPush" },
    { 0x78, "bankLeft" },   { 0x79, "bankRight" },
    { 0x7A, "up" },         { 0x7B, "left" },       { 0x7C, "centre" },     { 0x7D, "right" }, { 0x7E, "down" },
};
} // namespace

const char* uf8KeyName(std::uint8_t id)
{
    for (const auto& [k, n] : kUf8Keys)
        if (k == id) return n;
    return nullptr;
}

int uf8KeyId(const std::string& name)
{
    for (const auto& [k, n] : kUf8Keys)
        if (name == n) return k;
    return -1;
}

// ── actions ──────────────────────────────────────────────────────────────────

void fireAction(const std::shared_ptr<ActionLink>& a)
{
    if (!a || !a->port) return;
    std::shared_ptr<ActionLink> keep = a;
    a->port->post([keep](lua_State* T) {
        if (keep->toggle && !keep->stateRef) keep->on.store(!keep->on.load());
        lua_getref(T, keep->runRef);
        return 0;
    });
}

// ── the settings page's field types ─────────────────────────────────────────

namespace {
const std::pair<FieldType, const char*> kFieldTypes[] = {
    { FieldType::Text, "text" },     { FieldType::Number, "number" }, { FieldType::Toggle, "toggle" },
    { FieldType::Choice, "choice" }, { FieldType::Address, "address" }, { FieldType::Secret, "secret" },
    { FieldType::Button, "button" }, { FieldType::Status, "status" }, { FieldType::Note, "note" },
};
} // namespace

const char* fieldTypeName(FieldType t)
{
    for (const auto& [k, n] : kFieldTypes)
        if (k == t) return n;
    return "text";
}

bool fieldTypeFrom(const std::string& s, FieldType& out)
{
    for (const auto& [k, n] : kFieldTypes)
        if (s == n) { out = k; return true; }
    return false;
}

// ── which surface calls up which face ────────────────────────────────────────

namespace {
std::mutex                       g_showMu;
std::map<int, std::string>       g_show;      // surface bit -> extension id, asked for
std::map<int, std::string>       g_showing;   // surface bit -> extension id, showing
thread_local int                 t_inputSurface = 0;
} // namespace

void requestShow(const std::string& id, int surfaces)
{
    std::lock_guard<std::mutex> lk(g_showMu);
    for (int bit : { kSurfaceUf8, kSurfaceUf1, kSurfaceUc1 })
        if (surfaces & bit) g_show[bit] = id;
}

bool takeShow(int surface, std::string& id)
{
    std::lock_guard<std::mutex> lk(g_showMu);
    auto it = g_show.find(surface);
    if (it == g_show.end()) return false;
    id = std::move(it->second);
    g_show.erase(it);
    return true;
}

void setShowing(int surface, const std::string& id)
{
    std::lock_guard<std::mutex> lk(g_showMu);
    if (id.empty()) g_showing.erase(surface);
    else            g_showing[surface] = id;
}

bool isShowing(const std::string& id)
{
    std::lock_guard<std::mutex> lk(g_showMu);
    for (const auto& [s, who] : g_showing)
        if (who == id) return true;
    return false;
}

int  inputSurface()          { return t_inputSurface; }
void setInputSurface(int s)  { t_inputSurface = s; }

int surfaceBit(const std::string& name)
{
    if (name == "uf8") return kSurfaceUf8;
    if (name == "uf1") return kSurfaceUf1;
    if (name == "uc1") return kSurfaceUc1;
    return 0;
}

} // namespace orc::ext
