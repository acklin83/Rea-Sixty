#include "DawHui.h"

#include "DawBridge.h"
#include "DawJson.h"
#include "DawMcu.h"
#include "JsonTree.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace orc::daw {

namespace {

const char* raw(const wdl_json_element* e, const char* name)
{
    return e ? e->get_string_by_name(name, true) : nullptr;
}
std::string strOf(const wdl_json_element* e, const char* name)
{
    const char* v = e ? e->get_string_by_name(name) : nullptr;
    return v ? std::string(v) : std::string();
}
std::string boolText(bool b) { return b ? "true" : "false"; }

constexpr int kFirstGlobalZone = 0x08;   // below are the strips

} // namespace

std::unique_ptr<DawClient> makeClient(const std::string& dialect, int slot, const std::string& daw)
{
    if (dialect == "hui") return std::make_unique<HuiClient>(slot, daw);
    return std::make_unique<McuClient>(slot, daw);
}

HuiClient::HuiClient(int slot, std::string daw) : want_(slot), daw_(std::move(daw))
{
    pan_.fill(0.5);
    for (auto& m : meterSent_) m.fill(-1);
}

int HuiClient::slot() const
{
    std::lock_guard<std::mutex> lk(mx_);
    return slot_;
}

void HuiClient::attach_()
{
    if (slot_ >= 0) return;
    // HUI carries no colours, sends or plug-ins, and the DAW moves its own window.
    const std::string hello = "{\"ev\":\"hello\",\"proto\":1,\"slot\":" + std::to_string(want_ + 1)
        + ",\"daw\":" + jsonString(daw_) + ",\"ver\":\"HUI\",\"banks\":\"daw\",\"dialect\":\"hui\""
        + ",\"owns\":[\"name\",\"fader\",\"pan\",\"mute\",\"solo\",\"sel\",\"arm\",\"meter\",\"transport\",\"actions\"]}";
    const Bridge::Result r = bridge().line(-1, hello);
    slot_ = r.slot;
    sent_ = {};
    for (auto& m : meterSent_) m.fill(-1);
    transportSent_ = -1;
    for (auto& z : lampSent_) z.fill(0);
}

void HuiClient::detach_()
{
    if (slot_ >= 0) bridge().detach(slot_);
    slot_ = -1;
}

std::vector<mcu::Bytes> HuiClient::fromDaw(const std::uint8_t* p, std::size_t n, std::int64_t nowMs)
{
    std::vector<mcu::Bytes> reply;
    std::lock_guard<std::mutex> lk(mx_);
    std::vector<mcu::Bytes> msgs;
    parser_.feed(p, n, msgs);
    for (const auto& m : msgs) hui::apply(sh_, m, nowMs, reply);
    // ⇨ THE DAW IS THERE WHILE IT PINGS (theageman: without a ping the surface goes
    // offline after ~2 s). Before the first ping nothing goes to the Bridge.
    if (!sh_.online) return reply;
    attach_();
    if (slot_ >= 0) push_();
    return reply;
}

bool HuiClient::ringIsPan_() const
{
    if (sh_.lit(hui::zone::Assign1, 2)) return true;
    for (int p = 0; p < hui::kPorts; ++p)
        if (sh_.lit(hui::zone::Assign1, p)) return false;   // a send, or input/output
    return true;
}

void HuiClient::push_()
{
    const bool pan = ringIsPan_();
    for (int s = 0; s < hui::kStrips; ++s) {
        Sent& was = sent_[static_cast<size_t>(s)];
        Sent now;
        now.known = true;
        now.name  = hui::trimRight(sh_.name[static_cast<size_t>(s)]);
        now.fader = sh_.faderKnown[static_cast<size_t>(s)] ? sh_.fader[static_cast<size_t>(s)] : -1;
        now.ring  = pan ? sh_.ring[static_cast<size_t>(s)] : was.ring;
        now.mute  = sh_.lit(s, hui::port::Mute);
        now.solo  = sh_.lit(s, hui::port::Solo);
        now.sel   = sh_.lit(s, hui::port::Select);
        now.arm   = sh_.lit(s, hui::port::RecRdy);

        std::string f;
        auto add = [&](const std::string& kv) { f += "," + kv; };
        if (!was.known || now.name != was.name) add("\"name\":" + jsonString(now.name));
        if (now.fader >= 0 && now.fader != was.fader) {
            char b[32];
            snprintf(b, sizeof(b), "%.5f", now.fader / static_cast<double>(hui::kFaderMax));
            add(std::string("\"fader\":") + b);
        }
        if (now.ring != was.ring && now.ring >= 0) {
            const double v = hui::panOfRing(static_cast<std::uint8_t>(now.ring));
            if (v >= 0.0) {
                pan_[static_cast<size_t>(s)] = v;
                char b[32];
                snprintf(b, sizeof(b), "%.4f", v);
                add(std::string("\"pan\":") + b);
            }
        }
        if (!was.known || now.mute != was.mute) add("\"mute\":" + boolText(now.mute));
        if (!was.known || now.solo != was.solo) add("\"solo\":" + boolText(now.solo));
        if (!was.known || now.sel  != was.sel)  add("\"sel\":"  + boolText(now.sel));
        if (!was.known || now.arm  != was.arm)  add("\"arm\":"  + boolText(now.arm));
        if (!f.empty())
            bridge().line(slot_, "{\"ev\":\"ch\",\"strip\":" + std::to_string(s) + f + "}");
        was = now;
    }
    // Every LED outside the strips, as a lamp by the id a profile key sends.
    for (int z = kFirstGlobalZone; z < hui::kZones; ++z)
        for (int p = 0; p < hui::kPorts; ++p) {
            const int v = sh_.lit(z, p) ? 1 : 0;
            int& was = lampSent_[static_cast<size_t>(z)][static_cast<size_t>(p)];
            if (v == was) continue;
            was = v;
            bridge().line(slot_, "{\"ev\":\"lamp\",\"id\":" + jsonString(huiId(z, p)) + ",\"v\":" + std::to_string(v) + "}");
        }
    const int tr = (sh_.lit(hui::zone::Transport, 4) ? 1 : 0) | (sh_.lit(hui::zone::Transport, 5) ? 2 : 0)
                 | (sh_.lit(hui::zone::Loop, 3) ? 4 : 0);
    if (tr != transportSent_) {
        transportSent_ = tr;
        bridge().line(slot_, "{\"ev\":\"transport\",\"play\":" + boolText(tr & 1) + ",\"rec\":"
                             + boolText(tr & 2) + ",\"cycle\":" + boolText(tr & 4) + "}");
    }
}

std::vector<mcu::Bytes> HuiClient::tick(std::int64_t nowMs)
{
    std::vector<mcu::Bytes> out;
    std::lock_guard<std::mutex> lk(mx_);
    if (slot_ < 0) return out;
    if (!bridge().connected(slot_)) { slot_ = -1; return out; }
    // The DAW stopped pinging: it quit or let go of the surface.
    if (hui::timedOut(sh_, nowMs)) {
        detach_();
        sh_.reset();
        parser_.reset();
        return out;
    }
    // Meters: HUI sends a level per side and holds it. Every 50 ms, when one moved.
    if (nowMs - meterAtMs_ >= 50) {
        meterAtMs_ = nowMs;
        if (sh_.meter != meterSent_) {
            meterSent_ = sh_.meter;
            std::string v;
            for (int s = 0; s < hui::kStrips; ++s)
                for (int side = 0; side < 2; ++side) {
                    char b[16];
                    snprintf(b, sizeof(b), "%.0f", hui::meterDb(sh_.meter[static_cast<size_t>(s)][static_cast<size_t>(side)]));
                    v += std::string(v.empty() ? "" : ",") + b;
                }
            bridge().line(slot_, "{\"ev\":\"m\",\"v\":[" + v + "]}");
        }
    }
    for (const std::string& line : bridge().takeOutgoing(slot_)) toHui_(line, out);
    return out;
}

void HuiClient::toHui_(const std::string& line, std::vector<mcu::Bytes>& out)
{
    wdl_json_parser jp;
    const wdl_json_element* root = jp.parse(line.c_str(), static_cast<int>(line.size()));
    JsonTreeGuard guard{jp, root};
    if (!root || !root->is_object()) return;
    const std::string ev = strOf(root, "ev");
    const char* st = raw(root, "strip");
    const int strip = st ? std::atoi(st) : -1;
    const bool stripOk = strip >= 0 && strip < hui::kStrips;
    auto put = [&](const std::vector<mcu::Bytes>& v) { out.insert(out.end(), v.begin(), v.end()); };

    if (ev == "set" && stripOk) {
        const std::string f = strOf(root, "f");
        const char* vs = raw(root, "v");
        const double v = vs ? std::atof(vs) : 0.0;
        if (f == "fader") {
            put(hui::faderMsg(strip, static_cast<int>(std::lround(std::clamp(v, 0.0, 1.0) * hui::kFaderMax))));
        } else if (f == "pan") {
            // The V-Pot is relative: the steps from where the DAW's pan is, at most
            // 63 per message.
            double& was = pan_[static_cast<size_t>(strip)];
            int steps = static_cast<int>(std::lround((v - was) * 100.0));
            while (steps != 0) {
                const int d = std::clamp(steps, -0x3F, 0x3F);
                out.push_back(hui::vpotMsg(strip, d));
                steps -= d;
            }
            was = v;
        }
    } else if (ev == "vpot" && stripOk) {
        int steps = (raw(root, "n") ? std::atoi(raw(root, "n")) : 0);
        while (steps != 0) {
            const int d = std::clamp(steps, -0x3F, 0x3F);
            out.push_back(hui::vpotMsg(strip, d));
            steps -= d;
        }
    } else if (ev == "touch" && stripOk) {
        const char* on = raw(root, "on");
        put(hui::touchMsg(strip, on && std::strcmp(on, "true") == 0));
    } else if (ev == "key" && stripOk) {
        const std::string k = strOf(root, "k");
        const auto z = static_cast<std::uint8_t>(strip);
        if (k == "mute")      put(hui::keyPress(z, hui::port::Mute));
        else if (k == "solo") put(hui::keyPress(z, hui::port::Solo));
        else if (k == "sel")  put(hui::keyPress(z, hui::port::Select));
        else if (k == "arm")  put(hui::keyPress(z, hui::port::RecRdy));
    } else if (ev == "bank") {
        const char* ds = raw(root, "d");
        int d = ds ? std::atoi(ds) : 0;
        // Whole banks as BANK, the rest as CHANNEL, as on a HUI (zone 0A).
        while (d >= hui::kStrips)  { put(hui::keyPress(hui::zone::Channel, 3)); d -= hui::kStrips; }
        while (d <= -hui::kStrips) { put(hui::keyPress(hui::zone::Channel, 1)); d += hui::kStrips; }
        for (; d > 0; --d) put(hui::keyPress(hui::zone::Channel, 2));
        for (; d < 0; ++d) put(hui::keyPress(hui::zone::Channel, 0));
    } else if (ev == "press") {
        const std::string id = strOf(root, "id");
        const char* dn = raw(root, "down");
        const bool down = dn && std::strcmp(dn, "true") == 0;
        const int h = huiOfId(id);
        if (h >= 0) {
            put(hui::keyMsg(static_cast<std::uint8_t>(h >> 3), static_cast<std::uint8_t>(h & 7), down));
        } else {
            // The UF8's V-Pot push comes as MCU's V-Select (Uf8Faces.cpp): HUI's
            // V-Sel on that strip.
            const int n = noteOfId(id);
            if (n >= mcu::note::VSelect && n < mcu::note::VSelect + hui::kStrips)
                put(hui::keyMsg(static_cast<std::uint8_t>(n - mcu::note::VSelect), hui::port::VSel, down));
        }
    } else if (ev == "jog") {
        const char* ds = raw(root, "d");
        const int d = ds ? std::atoi(ds) : 0;
        if (d) out.push_back(hui::jogMsg(d));
    } else if (ev == "action") {
        // "hui:<zone>.<port>": a key of the profile, pressed and let go.
        const int h = huiOfId(strOf(root, "id"));
        if (h >= 0) put(hui::keyPress(static_cast<std::uint8_t>(h >> 3), static_cast<std::uint8_t>(h & 7)));
    }
}

void HuiClient::close()
{
    std::lock_guard<std::mutex> lk(mx_);
    detach_();
    sh_.reset();
    parser_.reset();
}

} // namespace orc::daw
