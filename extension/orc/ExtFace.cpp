#include "ExtFace.h"

#include "ModeSettings.h"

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

void Uf8Link::key(int s, StripKey which, bool down)
{
    if (s < 0 || s >= kUf8Strips || !refs_.onKey) return;
    const int ref = refs_.onKey;
    port_->post([s, which, down, ref](lua_State* T) {
        lua_getref(T, ref);
        lua_pushinteger(T, s + 1);
        lua_pushstring(T, stripKeyName(which));
        lua_pushboolean(T, down);
        return 3;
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

// ── the UF1 ──────────────────────────────────────────────────────────────────
// The ids are the device's (UF1Protocol.h btn::, Bindings.cpp fromUf1DeviceId).

namespace {
const std::pair<std::uint8_t, const char*> kUf1Keys[] = {
    { 0x00, "foot1" },       { 0x01, "foot2" },
    { 0x08, "faderPotPush" }, { 0x09, "push1" }, { 0x0A, "push2" }, { 0x0B, "push3" }, { 0x0C, "push4" },
    { 0x0D, "channelPush" }, { 0x18, "channelSoftKey" },
    { 0x1D, "solo" },        { 0x1E, "cut" },        { 0x1F, "sel" },
    { 0x20, "mode" },        { 0x21, "bankLeft" },   { 0x22, "five8" },      { 0x23, "bankRight" },
    { 0x24, "arrowLeft" },   { 0x26, "arrowRight" }, { 0x27, "scrub" },
    { 0x28, "up" },          { 0x29, "left" },       { 0x2A, "centre" },     { 0x2B, "right" }, { 0x2C, "down" },
    { 0x30, "tLeft" },       { 0x31, "tRight" },     { 0x32, "cycle" },      { 0x33, "click" },
    { 0x34, "t1" },          { 0x35, "t2" },         { 0x36, "shift" },
    { 0x38, "flip" },        { 0x39, "master" },
    { 0x3A, "rwd" },         { 0x3B, "ffw" },        { 0x3C, "stop" },       { 0x3D, "play" },  { 0x3E, "rec" },
};
} // namespace

const char* uf1KeyName(std::uint8_t id)
{
    for (const auto& [k, n] : kUf1Keys)
        if (k == id) return n;
    return nullptr;
}

int uf1KeyId(const std::string& name)
{
    for (const auto& [k, n] : kUf1Keys)
        if (name == n) return k;
    return -1;
}

void Uf1Link::fader(double pos)
{
    if (!refs_.onFader) return;
    faderPos_.store(std::clamp(pos, 0.0, 1.0));
    if (faderQueued_.exchange(true)) return;
    const int ref = refs_.onFader;
    port_->post([this, ref](lua_State* T) {
        faderQueued_.store(false);
        lua_getref(T, ref);
        lua_pushnumber(T, faderPos_.load());
        return 1;
    });
}

void Uf1Link::touch(bool down)
{
    if (!refs_.onTouch) return;
    const int ref = refs_.onTouch;
    port_->post([down, ref](lua_State* T) {
        lua_getref(T, ref);
        lua_pushboolean(T, down);
        return 1;
    });
}

void Uf1Link::turn(Uf1Turn what, int steps)
{
    const auto i = static_cast<size_t>(what);
    if (i >= steps_.size() || steps == 0) return;
    const bool pot = what <= Uf1Turn::Pot4;
    const int ref = pot ? refs_.onVpot : what == Uf1Turn::FaderPot ? refs_.onFaderPot
                  : what == Uf1Turn::Jog ? refs_.onJog : refs_.onChannel;
    if (!ref) return;
    steps_[i].fetch_add(steps);
    if (queued_[i].exchange(true)) return;
    port_->post([this, i, pot, ref](lua_State* T) {
        queued_[i].store(false);
        const int n = steps_[i].exchange(0);
        if (n == 0) return -1;
        lua_getref(T, ref);
        if (pot) lua_pushinteger(T, static_cast<int>(i) + 1);
        lua_pushinteger(T, n);
        return pot ? 2 : 1;
    });
}

void Uf1Link::softKey(int k, bool down)
{
    if (k < 0 || k >= 4 || !refs_.onSoftKey) return;
    const int ref = refs_.onSoftKey;
    port_->post([k, down, ref](lua_State* T) {
        lua_getref(T, ref);
        lua_pushinteger(T, k + 1);
        lua_pushboolean(T, down);
        return 2;
    });
}

void Uf1Link::button(std::uint8_t id, bool down)
{
    const char* name = uf1KeyName(id);
    if (!name || !refs_.onButton) return;
    const int ref = refs_.onButton;
    port_->post([name, down, ref](lua_State* T) {
        lua_getref(T, ref);
        lua_pushstring(T, name);
        lua_pushboolean(T, down);
        return 2;
    });
}

void Uf1Link::leave()
{
    if (!refs_.onLeave) return;
    const int ref = refs_.onLeave;
    port_->post([ref](lua_State* T) {
        lua_getref(T, ref);
        return 0;
    });
}

// ── the UC1 ──────────────────────────────────────────────────────────────────
// The ids are the device's (UC1Protocol.h knob:: and button::).

namespace {
const std::pair<std::uint8_t, const char*> kUc1Knobs[] = {
    { 0x00, "lowPass" },   { 0x01, "highPass" },  { 0x02, "hfGain" },    { 0x03, "hfFreq" },
    { 0x04, "hmfGain" },   { 0x05, "hmfFreq" },   { 0x06, "hmfQ" },      { 0x07, "lmfGain" },
    { 0x08, "lmfFreq" },   { 0x09, "lmfQ" },      { 0x0A, "lfFreq" },    { 0x0B, "lfGain" },
    { 0x0C, "inputTrim" }, { 0x0D, "channel" },
    { 0x0E, "bcRatio" },   { 0x0F, "bcScHpf" },   { 0x10, "bcAttack" },  { 0x11, "bcRelease" },
    { 0x12, "bcThreshold" }, { 0x13, "bcMakeup" }, { 0x14, "bcMix" },    { 0x15, "bcEncoder" },
    { 0x16, "level" },
    { 0x17, "gateRelease" }, { 0x18, "gateHold" }, { 0x19, "gateThreshold" }, { 0x1A, "gateRange" },
    { 0x1B, "compRelease" }, { 0x1C, "compThreshold" }, { 0x1D, "compRatio" },
};
const std::pair<std::uint8_t, const char*> kUc1Buttons[] = {
    { 0x08, "hfBell" },     { 0x09, "eqType" },    { 0x0A, "eqIn" },      { 0x0B, "lfBell" },
    { 0x0C, "busCompIn" },  { 0x0D, "bcEncoderPush" },
    { 0x0E, "back" },       { 0x0F, "confirm" },   { 0x10, "routing" },   { 0x13, "magnifier" },
    { 0x14, "fastAttComp" }, { 0x15, "peak" },     { 0x16, "dynIn" },     { 0x17, "expand" },
    { 0x18, "fastAttGate" }, { 0x19, "polarity" }, { 0x1A, "scListen" },  { 0x1B, "soloClear" },
    { 0x1C, "solo" },       { 0x1D, "cut" },       { 0x1E, "channelIn" }, { 0x1F, "fine" },
};
template <std::size_t N>
const char* nameIn(const std::pair<std::uint8_t, const char*> (&t)[N], std::uint8_t id)
{
    for (const auto& [k, n] : t)
        if (k == id) return n;
    return nullptr;
}
template <std::size_t N>
int idIn(const std::pair<std::uint8_t, const char*> (&t)[N], const std::string& name)
{
    for (const auto& [k, n] : t)
        if (name == n) return k;
    return -1;
}
} // namespace

const char* uc1KnobName(std::uint8_t id)          { return nameIn(kUc1Knobs, id); }
int         uc1KnobId(const std::string& name)    { return idIn(kUc1Knobs, name); }
const char* uc1ButtonName(std::uint8_t id)        { return nameIn(kUc1Buttons, id); }
int         uc1ButtonId(const std::string& name)  { return idIn(kUc1Buttons, name); }

void Uc1Link::knob(std::uint8_t id, int steps)
{
    const char* name = uc1KnobName(id);
    if (!name || !refs_.onKnob || steps == 0 || id >= steps_.size()) return;
    steps_[id].fetch_add(steps);
    if (queued_[id].exchange(true)) return;
    const int ref = refs_.onKnob;
    port_->post([this, id, name, ref](lua_State* T) {
        queued_[id].store(false);
        const int n = steps_[id].exchange(0);
        if (n == 0) return -1;
        lua_getref(T, ref);
        lua_pushstring(T, name);
        lua_pushinteger(T, n);
        return 2;
    });
}

void Uc1Link::button(std::uint8_t id, bool down)
{
    const char* name = uc1ButtonName(id);
    if (!name || !refs_.onButton) return;
    const int ref = refs_.onButton;
    port_->post([name, down, ref](lua_State* T) {
        lua_getref(T, ref);
        lua_pushstring(T, name);
        lua_pushboolean(T, down);
        return 2;
    });
}

void Uc1Link::leave()
{
    if (!refs_.onLeave) return;
    const int ref = refs_.onLeave;
    port_->post([ref](lua_State* T) {
        lua_getref(T, ref);
        return 0;
    });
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

bool BankLink::press(int k) const
{
    if (k < 0 || k >= kBankKeys || !port_) return false;
    std::vector<int> hs;
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (!keys_[static_cast<size_t>(k)].present) return false;
        hs = handlers_;
    }
    if (hs.empty() || !port_->alive()) return false;
    for (int ref : hs)
        port_->post([ref, k](lua_State* T) {
            lua_getref(T, ref);
            lua_pushinteger(T, k + 1);
            return 1;
        });
    return true;
}

namespace {
std::mutex g_modesMu;
ModesStore g_modes;
} // namespace

namespace {
std::mutex g_runMu;
std::function<bool(const std::string&, bool, bool)> g_run;
} // namespace

void setActionRunner(std::function<bool(const std::string& name, bool firing, bool pressed)> f)
{
    std::lock_guard<std::mutex> lk(g_runMu);
    g_run = std::move(f);
}

bool runAction(const std::string& name, bool firing, bool pressed)
{
    if (name.rfind("ext_show", 0) == 0) return false;   // the way back is the user's
    std::function<bool(const std::string&, bool, bool)> f;
    {
        std::lock_guard<std::mutex> lk(g_runMu);
        f = g_run;
    }
    return f && f(name, firing, pressed);
}

namespace {
std::mutex g_dawMu;
DawAccess  g_daw;
} // namespace

void setDawAccess(DawAccess a)
{
    std::lock_guard<std::mutex> lk(g_dawMu);
    g_daw = std::move(a);
}

DawAccess dawAccess()
{
    std::lock_guard<std::mutex> lk(g_dawMu);
    return g_daw;
}

namespace {
std::mutex               g_ovOrderMu;
std::vector<std::string> g_ovOrder;
} // namespace

void setOverlayOrder(std::vector<std::string> ids)
{
    std::lock_guard<std::mutex> lk(g_ovOrderMu);
    g_ovOrder = std::move(ids);
}

std::vector<std::string> overlayOrder()
{
    std::lock_guard<std::mutex> lk(g_ovOrderMu);
    return g_ovOrder;
}

int overlayRank(const std::string& id)
{
    std::lock_guard<std::mutex> lk(g_ovOrderMu);
    for (std::size_t i = 0; i < g_ovOrder.size(); ++i)
        if (g_ovOrder[i] == id) return static_cast<int>(i);
    return 1 << 20;
}

namespace {
std::mutex                    g_modsMu;
std::function<Modifiers()>    g_mods;
} // namespace

void setModifiersSource(std::function<Modifiers()> f)
{
    std::lock_guard<std::mutex> lk(g_modsMu);
    g_mods = std::move(f);
}

Modifiers modifiers()
{
    std::function<Modifiers()> f;
    {
        std::lock_guard<std::mutex> lk(g_modsMu);
        f = g_mods;
    }
    return f ? f() : Modifiers{};
}

void setModesStore(ModesStore m)
{
    std::lock_guard<std::mutex> lk(g_modesMu);
    g_modes = std::move(m);
}

ModesStore modesStore()
{
    std::lock_guard<std::mutex> lk(g_modesMu);
    return g_modes;
}

bool modesKeyAllowed(const std::string& key)
{
    for (const char* k : modesettings::kImportKeys)
        if (key == k) return true;
    return key == "dynamount_state" || key == kPositionsOut || key == kPositionsIn;
}

// ── the settings page's field types ─────────────────────────────────────────

namespace {
const std::pair<FieldType, const char*> kFieldTypes[] = {
    { FieldType::Text, "text" },     { FieldType::Number, "number" }, { FieldType::Toggle, "toggle" },
    { FieldType::Choice, "choice" }, { FieldType::Address, "address" }, { FieldType::Secret, "secret" },
    { FieldType::Button, "button" }, { FieldType::Status, "status" }, { FieldType::Note, "note" },
    { FieldType::List, "list" },     { FieldType::Colour, "colour" },
};

std::mutex                 g_paletteMu;
std::vector<std::uint32_t> g_palette;
} // namespace

void setPalette(std::vector<std::uint32_t> rgb)
{
    std::lock_guard<std::mutex> lk(g_paletteMu);
    g_palette = std::move(rgb);
}

std::vector<std::uint32_t> palette()
{
    std::lock_guard<std::mutex> lk(g_paletteMu);
    return g_palette;
}

bool splitCell(const std::string& key, std::string& list, int& row, std::string& column)
{
    const std::size_t a = key.find('.');
    if (a == std::string::npos || a == 0) return false;
    const std::size_t b = key.find('.', a + 1);
    if (b == std::string::npos || b == a + 1 || b + 1 >= key.size()) return false;
    if (key.find('.', b + 1) != std::string::npos) return false;
    int r = 0;
    for (std::size_t i = a + 1; i < b; ++i) {
        if (key[i] < '0' || key[i] > '9' || r > 1000) return false;
        r = r * 10 + (key[i] - '0');
    }
    if (r < 1) return false;
    list   = key.substr(0, a);
    row    = r;
    column = key.substr(b + 1);
    return true;
}

std::string optionsKey(const std::string& key)
{
    std::string list, column;
    int row = 0;
    return splitCell(key, list, row, column) ? list + "." + column : key;
}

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

std::string showingOn(int surface)
{
    std::lock_guard<std::mutex> lk(g_showMu);
    auto it = g_showing.find(surface);
    return it == g_showing.end() ? std::string() : it->second;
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
