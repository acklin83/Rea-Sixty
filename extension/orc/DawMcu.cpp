#include "DawMcu.h"

#include "DawBridge.h"
#include "DawJson.h"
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

bool lit(mcu::Led l) { return l != mcu::Led::Off; }

std::string boolText(bool b) { return b ? "true" : "false"; }

} // namespace

double panOfRing(std::uint8_t cc)
{
    const mcu::RingView v = mcu::ringView(cc);
    if (v.uf8Mode == 0x02) return (v.value + 1.0) / 2.0;   // boost/cut: -1..1
    if (v.uf8Mode == 0x01) return v.value;
    return -1.0;
}

std::string rgbOfColour(int c)
{
    static const char* const k[8] = { "", "FF0000", "00FF00", "FFFF00", "0000FF", "FF00FF", "00FFFF", "FFFFFF" };
    return (c >= 0 && c < 8) ? k[c] : "";
}

McuClient::McuClient(int slot, std::string daw) : want_(slot), daw_(std::move(daw))
{
    colour_.fill(0);
    pan_.fill(0.5);
    meterSent_.fill(-1);
}

int McuClient::slot() const
{
    std::lock_guard<std::mutex> lk(mx_);
    return slot_;
}

bool McuClient::transient_(int strip, std::int64_t nowMs) const
{
    auto busy = [&](int s) {
        return s >= 0 && (touched_[static_cast<size_t>(s)] || nowMs < quietUntil_[static_cast<size_t>(s)]);
    };
    return busy(strip) || busy(strip - 1);
}

void McuClient::attach_()
{
    if (slot_ >= 0) return;
    // MCU says nothing about colours, sends or plug-ins: the fields it does
    // carry, and the DAW moves its own window. "actions" is the profile's keys
    // ("mcu:<note>"), not a list from the DAW.
    const std::string hello = "{\"ev\":\"hello\",\"proto\":1,\"slot\":" + std::to_string(want_ + 1)
        + ",\"daw\":" + jsonString(daw_) + ",\"ver\":\"MCU\",\"banks\":\"daw\",\"dialect\":\"mcu\""
        + ",\"owns\":[\"name\",\"rgb\",\"fader\",\"pan\",\"mute\",\"solo\",\"sel\",\"arm\",\"meter\",\"transport\",\"actions\"]}";
    const Bridge::Result r = bridge().line(-1, hello);
    slot_ = r.slot;
    sent_ = {};
    nameDirty_.fill(true);
    meterSent_.fill(-1);
    transportSent_ = -1;
    lampSent_.fill(0);
}

std::vector<mcu::Bytes> McuClient::fromDaw(const std::uint8_t* p, std::size_t n, std::int64_t nowMs)
{
    std::vector<mcu::Bytes> reply;
    std::lock_guard<std::mutex> lk(mx_);
    std::vector<mcu::Bytes> msgs;
    parser_.feed(p, n, msgs);
    // ⇨ ORC IS ONE MACKIE CONTROL, MODEL 0x14 (M2, Logic 04.12.2026): a scan asks
    // the port for models 10, 11, 14, 15 and 17 at once. Answering every Mackie
    // model would make one port four devices, and a scan for other surfaces
    // would take the slot. SysEx for another model is not ours.
    std::size_t used = 0;
    for (const auto& m : msgs) {
        if (m.size() > 4 && m[0] == 0xF0 && m[4] != kModel) continue;
        // The cells of the name row this LCD write reaches: a name, unless the
        // strip is in a hand (transient_).
        if (m.size() >= 7 + mcu::kStrips && m[0] == 0xF0 && m[5] == 0x72) {
            for (int s = 0; s < mcu::kStrips; ++s) colour_[static_cast<size_t>(s)] = m[6 + s] & 0x07;
            ++used;
            continue;
        }
        if (m.size() > 7 && m[0] == 0xF0 && m[5] == 0x12) {
            const int from = m[6];
            const int len  = static_cast<int>(m.size()) - 8;   // after the offset, before F7
            for (int pos = from; pos < from + len && pos < mcu::kLcdCols; ++pos) {
                const int s = pos / mcu::kLcdCell;
                if (s < mcu::kStrips && !transient_(s, nowMs)) nameDirty_[static_cast<size_t>(s)] = true;
            }
        }
        mcu::apply(sh_, m, nowMs, id_, reply);
        ++used;
    }
    if (used == 0) return reply;
    // Offline (SysEx 0x0F) or a reset: the DAW let go of the surface.
    if (!sh_.online) {
        if (slot_ >= 0) { bridge().detach(slot_); slot_ = -1; }
        return reply;
    }
    attach_();
    if (slot_ >= 0) push_(nowMs);
    return reply;
}

void McuClient::push_(std::int64_t nowMs)
{
    (void)nowMs;
    for (int s = 0; s < mcu::kStrips; ++s) {
        Sent& was = sent_[static_cast<size_t>(s)];
        Sent now;
        now.known = true;
        // The name only from a write that reached this cell outside a hand.
        now.name  = nameDirty_[static_cast<size_t>(s)] ? mcu::trimRight(sh_.lcd.cell(0, s)) : was.name;
        nameDirty_[static_cast<size_t>(s)] = false;
        now.fader = sh_.faderKnown[static_cast<size_t>(s)] ? sh_.fader[static_cast<size_t>(s)] : -1;
        now.ring  = sh_.ring[static_cast<size_t>(s)];
        now.lower = mcu::trimRight(sh_.lcd.cell(1, s));
        now.mute  = lit(mcu::cutLed(sh_, s));
        now.solo  = lit(mcu::soloLed(sh_, s));
        now.sel   = lit(sh_.led[mcu::note::Select + s]);
        now.arm   = lit(sh_.led[mcu::note::Rec + s]);

        std::string f;
        auto add = [&](const std::string& kv) { f += "," + kv; };
        if (!was.known || now.name != was.name) add("\"name\":" + jsonString(now.name));
        // A strip without a track has no colour, whatever Logic sends for it (7).
        now.colour = now.name.empty() ? 0 : colour_[static_cast<size_t>(s)];
        if (!was.known || now.colour != was.colour) add("\"rgb\":" + jsonString(rgbOfColour(now.colour)));
        if (now.fader >= 0 && now.fader != was.fader) {
            char b[32];
            snprintf(b, sizeof(b), "%.5f", now.fader / static_cast<double>(mcu::kPbMax));
            add(std::string("\"fader\":") + b);
        }
        if (now.lower != was.lower || !was.known) add("\"lo\":" + jsonString(now.lower));
        if (now.ring != was.ring) {
            // The ring as it is, whatever the assignment (plan 20, U-D2).
            const mcu::RingView rv = mcu::ringView(static_cast<std::uint8_t>(now.ring < 0 ? 0 : now.ring));
            const int vs = rv.uf8Mode == 0x01 ? 1 : rv.uf8Mode == 0x02 ? 2 : 0;
            char vb[48];
            snprintf(vb, sizeof(vb), "\"vs\":%d,\"vp\":%.4f", vs, rv.value);
            add(vb);
            const double pan = panOfRing(static_cast<std::uint8_t>(now.ring));
            if (pan >= 0.0) {
                pan_[static_cast<size_t>(s)] = pan;
                char b[32];
                snprintf(b, sizeof(b), "%.4f", pan);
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
    // The global keys' LEDs (assignment, automation, transport, views, the
    // cursor's zoom ...): everything above the strips' own rows, as lamps by
    // the id a profile key sends.
    for (int n = mcu::note::Track; n < mcu::note::FaderTouch; ++n) {
        const mcu::Led l = sh_.led[static_cast<size_t>(n)];
        const int v = l == mcu::Led::On ? 1 : l == mcu::Led::Blink ? 2 : 0;
        if (v == lampSent_[static_cast<size_t>(n)]) continue;
        lampSent_[static_cast<size_t>(n)] = v;
        bridge().line(slot_, "{\"ev\":\"lamp\",\"id\":" + jsonString(mcuId(n)) + ",\"v\":" + std::to_string(v) + "}");
    }
    const int tr = (lit(sh_.led[mcu::note::Play]) ? 1 : 0) | (lit(sh_.led[mcu::note::Record]) ? 2 : 0)
                 | (lit(sh_.led[mcu::note::Cycle]) ? 4 : 0);
    if (tr != transportSent_) {
        transportSent_ = tr;
        bridge().line(slot_, "{\"ev\":\"transport\",\"play\":" + boolText(tr & 1) + ",\"rec\":"
                             + boolText(tr & 2) + ",\"cycle\":" + boolText(tr & 4) + "}");
    }
}

std::vector<mcu::Bytes> McuClient::tick(std::int64_t nowMs)
{
    std::vector<mcu::Bytes> out;
    std::lock_guard<std::mutex> lk(mx_);
    if (slot_ < 0) return out;
    // The slot went away under us (the Bridge was switched off and on).
    if (!bridge().connected(slot_)) { slot_ = -1; return out; }

    // Meters: MCU sends a level and lets the surface decay it. Every 50 ms, when
    // any strip's level moved.
    if (nowMs - meterAtMs_ >= 50) {
        meterAtMs_ = nowMs;
        bool moved = false;
        std::array<int, mcu::kStrips> lv{};
        for (int s = 0; s < mcu::kStrips; ++s) {
            lv[static_cast<size_t>(s)] = mcu::meterLevel(sh_.meter[static_cast<size_t>(s)], nowMs);
            moved |= lv[static_cast<size_t>(s)] != meterSent_[static_cast<size_t>(s)];
        }
        if (moved) {
            meterSent_ = lv;
            std::string v;
            for (int s = 0; s < mcu::kStrips; ++s) {
                char b[16];
                snprintf(b, sizeof(b), "%.0f", mcu::meterDb(lv[static_cast<size_t>(s)]));
                v += std::string(v.empty() ? "" : ",") + b + "," + b;   // MCU meters are mono
            }
            bridge().line(slot_, "{\"ev\":\"m\",\"v\":[" + v + "]}");
        }
    }
    for (const std::string& line : bridge().takeOutgoing(slot_)) toMcu_(line, out, nowMs);
    return out;
}

void McuClient::toMcu_(const std::string& line, std::vector<mcu::Bytes>& out, std::int64_t nowMs)
{
    wdl_json_parser jp;
    const wdl_json_element* root = jp.parse(line.c_str(), static_cast<int>(line.size()));
    JsonTreeGuard guard{jp, root};
    if (!root || !root->is_object()) return;
    const std::string ev = strOf(root, "ev");
    const char* st = raw(root, "strip");
    const int strip = st ? std::atoi(st) : -1;
    const bool stripOk = strip >= 0 && strip < mcu::kStrips;

    auto press = [&](std::uint8_t note) {
        out.push_back(mcu::noteMsg(note, true));
        out.push_back(mcu::noteMsg(note, false));
    };

    if (ev == "set" && stripOk) {
        quietUntil_[static_cast<size_t>(strip)] = nowMs + kNameQuietMs;
        const std::string f = strOf(root, "f");
        const char* vs = raw(root, "v");
        const double v = vs ? std::atof(vs) : 0.0;
        if (f == "fader") {
            const int pb = static_cast<int>(std::lround(std::clamp(v, 0.0, 1.0) * mcu::kPbMax));
            out.push_back({ static_cast<std::uint8_t>(0xE0 | strip),
                            static_cast<std::uint8_t>(pb & 0x7F),
                            static_cast<std::uint8_t>((pb >> 7) & 0x7F) });
        } else if (f == "pan") {
            // The V-Pot is relative: the steps from where the DAW's pan is.
            double& was = pan_[static_cast<size_t>(strip)];
            const int detents = static_cast<int>(std::lround((v - was) * 100.0));
            if (detents != 0) {
                out.push_back(mcu::vpotMsg(strip, detents));
                was = v;
            }
        }
    } else if (ev == "vpot" && stripOk) {
        const int d = (raw(root, "n") ? std::atoi(raw(root, "n")) : 0);
        if (d != 0) out.push_back(mcu::vpotMsg(strip, std::clamp(d, -0x3F, 0x3F)));
    } else if (ev == "touch" && stripOk) {
        const char* on = raw(root, "on");
        const bool t = on && std::strcmp(on, "true") == 0;
        touched_[static_cast<size_t>(strip)] = t;
        if (!t) quietUntil_[static_cast<size_t>(strip)] = nowMs + kNameQuietMs;
        out.push_back(mcu::touchMsg(strip, t));
    } else if (ev == "key" && stripOk) {
        const std::string k = strOf(root, "k");
        if (k == "mute")      press(static_cast<std::uint8_t>(mcu::note::Mute + strip));
        else if (k == "solo") press(static_cast<std::uint8_t>(mcu::note::Solo + strip));
        else if (k == "sel")  press(static_cast<std::uint8_t>(mcu::note::Select + strip));
        else if (k == "arm")  press(static_cast<std::uint8_t>(mcu::note::Rec + strip));
    } else if (ev == "bank") {
        const char* ds = raw(root, "d");
        int d = ds ? std::atoi(ds) : 0;
        // Whole banks as BANK, the rest as CHANNEL, as a Mackie Control does.
        while (d >= mcu::kStrips)  { press(mcu::note::BankRight); d -= mcu::kStrips; }
        while (d <= -mcu::kStrips) { press(mcu::note::BankLeft);  d += mcu::kStrips; }
        for (; d > 0; --d) press(mcu::note::ChannelRight);
        for (; d < 0; ++d) press(mcu::note::ChannelLeft);
    } else if (ev == "press") {
        const std::string id = strOf(root, "id");
        const char* dn = raw(root, "down");
        const int n = noteOfId(id);
        if (n >= 0) out.push_back(mcu::noteMsg(static_cast<std::uint8_t>(n), dn && std::strcmp(dn, "true") == 0));
    } else if (ev == "jog") {
        const char* ds = raw(root, "d");
        const int d = ds ? std::atoi(ds) : 0;
        if (d) out.push_back({ 0xB0, 0x3C, mcu::relByte(d) });
    } else if (ev == "action") {
        // "mcu:<note>": a key of the profile (block E1), pressed and let go.
        const int n = noteOfId(strOf(root, "id"));
        if (n >= 0) press(static_cast<std::uint8_t>(n));
    }
}

void McuClient::close()
{
    std::lock_guard<std::mutex> lk(mx_);
    if (slot_ >= 0) bridge().detach(slot_);
    slot_ = -1;
    sh_.reset();
    parser_.reset();
    touched_.fill(false);
    quietUntil_.fill(0);
    colour_.fill(0);
}

} // namespace orc::daw
