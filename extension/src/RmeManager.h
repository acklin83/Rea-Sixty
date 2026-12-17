#pragma once
//
// RmeManager — the TotalMix FX Global OSC link, running inside REAPER.
//
// One UDP socket on its own worker thread, the state cache from RmeState, and a
// send queue. No REAPER API anywhere in here, on purpose: the standalone ORC is
// meant to carry the same link without REAPER. Its settings (rme.json) belong
// to ORC since 25.09.2026: ORC writes ~/Library/Application Support/ORC/rme.json,
// the extension only reads it (reasixty_rmeConfigPath_ in main.cpp).
//
// ⇨ FOUR THINGS THAT WERE MEASURED, NOT ASSUMED (2026-09-21, Frank's rig):
//
//  · Ports. TotalMix has four OSC remotes. Remote 1 is TotalReaper (7001/7002),
//    Remote 2 is stoerme (7003/7004), so Rea-Sixty takes Remote 3: we SEND to
//    7005, TotalMix answers on 7006. Remote 3 answers /sendall exactly like 1.
//  · ⛔ TotalMix does NOT echo a change back to the remote that sent it. Only the
//    other remotes hear it. So every value we send is folded into our own state
//    here, the moment it is queued. Waiting for the echo would leave the fader
//    and the readout on the old value for good.
//  · A port someone else holds is a STATE, not an error: stoerme runs on the
//    same machine and holds 7004, and a second REAPER would hold 7006.
//  · TotalMix reports dB and accepts faderlin; the curve between the two is in
//    RmeState.h.
//
// Threading: the worker owns the socket. The main thread reads snapshots and
// queues sends; both go through one mutex. Nothing here blocks the main thread
// for longer than a copy of the state.
//
// ⛔ No select() (FD_SETSIZE killed REAPER once, see SslCoreImpersonator) and no
// SO_REUSEADDR (on Windows it lets a second socket steal a bound port).

#include "RmeState.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace reasixty::rme {

enum class LinkState {
    Off,        // switched off in Settings
    PortBusy,   // the receive port is held by another program
    Waiting,    // socket up, asked /sendall, nothing back yet
    Online,     // TotalMix answers
    Silent,     // it answered once and stopped (TotalMix quit, remote switched off)
};

// One V-Pot of the UF1 side-car. `target` is a role or a fixed channel (see
// RmeUf1.h), `turn` what rotating does, `push` what pressing does.
struct VpotSlot {
    std::string target = "phones1";
    std::string turn   = "volume";    // "volume" | "none"
    // "submix" (default since 21.09.: this output becomes the submix the
    // inputs and playbacks on the fader write into; the fader stays put),
    // "select" (this channel onto the fader), "mute", "none".
    std::string push   = "submix";
};

// One page of the channel view (STRIP): four pots and four soft keys, each a
// parameter id from RmeStrip.cpp's catalogue, "" for nothing. `rows` limits the
// page to input / playback / output strips ("in,pb,out"; empty = all), or to the
// FX row ("fx", or "reverb" / "echo" to keep the two effects' runs apart). Which of
// these a channel actually SHOWS is TotalMix' answer: a page appears only when
// the channel reported at least one of its parameters (RmeStrip.h).
struct StripPage {
    std::string name;
    std::string rows;
    std::string pots[4];
    std::string keys[4];
};
// The factory pages, docs/rme-strip-and-uf8-plan.md 3.2 (Frank 21.09.), plus
// FX Ret and the FX pages (docs/orc-reverb-echo-plan.md, 29.09.; FX Ret on the
// Output page since 01.10.).
std::vector<StripPage> defaultStripPages();
// rme.json v4 and older: add the FX pages at the end, each only if missing.
// v5 and older: Pan off a factory Output page, FX Ret onto it, a factory
// "Output 2" goes. Exposed for the test.
void upgradeStripPagesToV5(std::vector<StripPage>& pages);
void upgradeStripPagesToV6(std::vector<StripPage>& pages);

// A key's two lamp colours, as a soft key has them: RGB, and a brightness of
// 0 off, 1 dim, 2 bright. Active is the key's thing in play, Inactive the rest.
struct KeyColours {
    std::uint32_t on     = 0xFFFFFF;
    int           onBri  = 2;
    std::uint32_t off    = 0xFFFFFF;
    int           offBri = 1;
    bool operator==(const KeyColours& o) const
    {
        return on == o.on && onBri == o.onBri && off == o.off && offBri == o.offBri;
    }
};

struct Config {
    bool        enabled  = false;
    std::string host     = "127.0.0.1";
    int         sendPort = 7005;   // TotalMix listens here (its "Port incoming")
    int         recvPort = 7006;   // TotalMix answers here (its "Port outgoing")

    // ── the UF1 side-car, everything a user may move (Frank 21.09.: "Muss
    // ALLES customizeable sein, was wo erscheint"). Defaults: Phones 1-4 on the
    // four pots of bank 1, Main B and Main on bank 2 in TotalMix' order (Speaker
    // B left of Main, Frank 27.09.), Main on the jog.
    // Two banks of four, 5-8 switches (Frank 21.09.: the control room has at
    // most six outputs, Phones 1-4 and Main A/B). Fixed places: a role without
    // an output leaves its pot empty rather than letting the others move up,
    // because a snapshot can reassign roles under the hand. An empty target is
    // an empty pot.
    static constexpr int kVpotBanks = 2;
    static constexpr int kVpotSlots = 4 * kVpotBanks;
    VpotSlot    vpots[kVpotSlots] = { {"phones1"}, {"phones2"}, {"phones3"}, {"phones4"},
                                      {"mainB"},   {"main"},    {""},        {""} };
    std::string jogTarget  = "main";
    double      jogStepDb  = 0.5;
    double      vpotStepDb = 0.5;
    // ⇨ ORC's V-POT SPEED, one per surface (Frank 30.10.2026: "pro Gerät die
    // Geschwindigkeit"). Multiplies a pot's turn, fine on top; the UF1's jog and
    // the UF8's CHANNEL encoder keep their own step. 0.1 .. 2.0. Rea-Sixty keeps
    // its own in REAPER (Settings → General) and does not read these.
    static constexpr double kPotSpeedMin = 0.1, kPotSpeedMax = 2.0;
    double      uf1PotSpeed = 1.0;
    double      uf8PotSpeed = 1.0;
    // TotalMix colour index -> UF1 palette index for the colour bar. The nine
    // names are in RmeUf1.h (colourName), read off TotalMix' own menu on
    // 2026-09-25: hidden, white, grey, orange, red, blue, green, yellow, pink.
    // The defaults below are the nearest entry in Palette.cpp for each, which
    // is exact for orange, red, blue and green and an approximation for the
    // rest, because the surface palette has no white, no grey and no yellow.
    int         colourMap[9] = { 0x00, 0x01, 0x0C, 0x08, 0x02, 0x04, 0x03, 0x07, 0x0B };

    // The channel view's pages. Edited in rme.json for now (Frank 21.09., "a":
    // no Settings UI until the layout has proven itself on the device).
    std::vector<StripPage> stripPages = defaultStripPages();

    // ⇨ ORC's sleep (SurfaceSleep.h, Frank 02.10.2026): the UF1 goes dark after
    // this many minutes without a touch. ORC's own setting, in ORC's file;
    // Rea-Sixty has its own (Settings → Devices → Sleep) and reads past these.
    bool sleepEnabled = false;
    int  sleepMinutes = 15;
    // ⇨ THE UF8 SHOWS MAIN WHILE IT MOVES (Frank 29.10.2026, "Show Main Volume on
    // Change"): a turn of the UF8's CHANNEL encoder puts the jog target on strip
    // 8 for two seconds, in the TotalMix side-car (Uf8Rme). Rea-Sixty reads it
    // from here too.
    bool uf8ShowMainOnChange = true;
    // ⇨ THE UF8's SEND/PLUG-IN KEYS, ONE OUTPUT EACH (Frank 03.11.2026: "der beste
    // Live-Controller für TotalMix"). A role or a fixed output, as a pot's target
    // (RmeUf1.h), "" for a dark key. The factory is the control room in TotalMix'
    // order, which is what the keys were before they could be set. Rea-Sixty reads
    // these from here too.
    static constexpr int kUf8SubmixKeys = 8;
    std::string uf8SubmixKeys[kUf8SubmixKeys] = { "phones1", "phones2", "phones3", "phones4",
                                                  "mainB",   "main",    "",        "" };
    // ⇨ AND ONE COLOUR PAIR EACH (Frank 23.11.2026, forum: "selectable colors on
    // the SEND/PLUGIN submix selection buttons", as the soft keys' submix banks
    // have them). Active = the submix in play or its Link A/B partner, Inactive =
    // another output. The factory is what the keys were before: white, bright
    // and dim. The cue stays yellow over either. Rea-Sixty reads these too.
    KeyColours uf8SubmixLeds[kUf8SubmixKeys];
    // ⇨ ORC's BRIGHTNESS (Frank 29.10.2026), the steps of Brightness.h, 0 dark ..
    // 4 full, for the UF1 and the UF8 alike, set by the brightness_* actions.
    // Rea-Sixty keeps its own in REAPER and does not read these.
    int  brightLed = 4;
    int  brightLcd = 4;
    // ⇨ WHICH SURFACES ORC USES (Frank 30.10.2026: "alle 3 Teile separat ein
    // und ausschalten"). Off: ORC closes the unit and leaves it alone, free for
    // SSL 360 or anything else. MoreMe's switch is in moreme.json. Rea-Sixty
    // does not read these.
    bool uf1Enabled = true;
    bool uf8Enabled = true;
    // The UC1 too since 04.12.2026 (ORC DAW Bridge plan, block U): TotalMix on
    // the selected channel first. Rea-Sixty does not read it.
    bool uc1Enabled = true;
    // ⇨ ORC's DAW BRIDGE (plan .local-docs/orc-daw-bridge-plan.md, Frank
    // 04.12.2026): off from the factory, an open protocol on a loopback port,
    // 49910 unless changed. Rea-Sixty does not read these.
    static constexpr int kDawPortDefault = 49910;
    bool dawEnabled = false;
    int  dawPort    = kDawPortDefault;
    // The three DAW slots (Frank 04.12.2026): each on or off (its MIDI port
    // "ORC DAW n" exists only when on), its dialect ("mcu"; "hui" with stage
    // 4) and its profile by name (orc/DawProfiles.h). Slot 1 is on with Logic
    // from the factory, so the bridge does something the moment it is on.
    struct DawSlot {
        bool        on = false;
        std::string dialect = "mcu";
        std::string profile = "Logic";
        bool operator==(const DawSlot&) const = default;
    };
    static constexpr int kDawSlots = 3;
    std::array<DawSlot, kDawSlots> dawSlots = { DawSlot{ true }, DawSlot{}, DawSlot{} };

    // ⇨ THE UF8's LAYER KEYS IN ORC (Frank 17.12.2026: "frei wählbar ... und
    // vergiss den shift-layer nicht, dann haben wir 6 belegbare"): LAYER 1 to 3,
    // then SHIFT + LAYER 1 to 3. Each is "ground" (TotalMix, or the DAW while
    // one is connected), "daw_next" (the next DAW slot), an extension's id (its
    // UF8 face), or "" (nothing). The factory set is what the keys did before.
    // Rea-Sixty does not read these.
    static constexpr int kLayerKeys = 6;
    std::array<std::string, kLayerKeys> layerKeys = {
        "ground", "ch.stoersender.hue", "ch.stoersender.dynamount", "daw_next", "", "" };

    // Host and ports only. A pot or a colour changing must not drop the link.
    bool sameConnection(const Config& o) const
    {
        return enabled == o.enabled && host == o.host
            && sendPort == o.sendPort && recvPort == o.recvPort;
    }
};

// rme.json. Unknown fields are not an error; a file that does not parse leaves
// `out` untouched and returns false.
std::string configToJson(const Config& c);
bool        configFromJson(const std::string& json, Config& out);

class Manager {
  public:
    Manager() = default;
    ~Manager();
    Manager(const Manager&)            = delete;
    Manager& operator=(const Manager&) = delete;

    void start();
    void stop();

    Config config() const;
    void   setConfig(const Config& c);
    // True once after every config change, so the main thread knows to write
    // rme.json. The worker never writes files.
    bool   takeConfigDirty() { return cfgDirty_.exchange(false); }

    LinkState   link() const { return link_.load(); }
    std::string status() const;

    // A copy of the whole cache. Cheap enough per tick (a few hundred strips),
    // and callers that only care about change compare revision() first.
    State         snapshot() const;
    std::uint64_t revision() const { return rev_.load(); }

    // Queue one float for TotalMix and fold it into our own state at once.
    // `faderlin` addresses are folded as the dB value TotalMix would report,
    // because that is the only form the state knows.
    void send(const std::string& address, float value);

    // Ask TotalMix for everything again.
    void refresh() { refreshReq_.store(true); }

    // ⇨ ROUNDS, FOR ORC MOREME (docs/orc-phones-plan.md, section 4). TotalMix
    // sends nothing for a channel hidden on this remote, so the only way to
    // learn that a channel WAS hidden is to ask again and see who is missing.
    // With rounds on, the link asks /sendall every `everyMs` and counts the
    // inputs and playbacks that report a submix node until TotalMix has finished
    // answering: that set is visible() until the next round, and no new round
    // starts before. The same rounds tell a strip that left the
    // layout (applyNameRound), which the surfaces' remote needs too: ORC and
    // Rea-Sixty switch them on for it as well. Off by default.
    // ⛔ A round repeats every value, one of which can be older than a fader move
    // we just sent, and TotalMix sends the writer no correction. So no round starts
    // within kRoundQuietMs of a write, and a round cannot overwrite an address
    // written since it was asked.
    struct Visible {
        std::uint64_t    round = 0;   // rounds committed so far; 0 = none yet
        std::vector<int> in, pb;      // ascending
    };
    void    setRounds(int everyMs) { roundsMs_.store(everyMs > 0 ? everyMs : 0); }
    Visible visible() const;

    // ⇨ ROUNDS ON ANOTHER REMOTE (Frank 15.12.2026, measured on his TotalMix):
    // while TotalMix answers a /sendall it sends that remote no level meters, about
    // 1.5 s per round, so the surfaces' meters stood still half the time with a
    // round every 3 s. Another remote's rounds do not touch this one's meters. So
    // ORC asks the rounds on MoreMe's remote and hands each finished round's names
    // to the surfaces' link: setRoundSink on the asking link, applyNameRoundFrom
    // on the other. A link that got such a round within kExternalRoundsMs asks no
    // round of its own; without one (no second remote in TotalMix) it asks itself
    // again, stalls and all.
    static constexpr int kExternalRoundsMs = 10000;
    void setRoundSink(std::function<void(const NameRound&)> sink);
    void applyNameRoundFrom(const NameRound& round);
    // When the last round from another remote came, steady ms; 0 = never.
    std::int64_t externalRoundMs() const { return extRoundMs_.load(); }

    // The control-room switches, without copying the whole cache: surface LEDs
    // ask this every tick.
    struct ControlRoom {
        bool dim = false, mono = false, speakerB = false, talkback = false;
        int  mainOut = -1;
        bool externalIn = false;   // after mainOut: positional initialisers stay valid
        bool muteFx     = false;   // /controlroom/mutefx, the same reason
        bool linkAB     = false;   // /controlroom/linkab, Main B follows Main
    };
    ControlRoom controlRoom() const;

    // The snapshot and layout keys, same reason: eight LEDs per tick must not
    // copy the whole cache.
    struct Scenes {
        SnapshotState snapshot[8] = {};
        int           lastLayout  = -1;
    };
    Scenes scenes() const;

  private:
    void workerLoop();
    void setStatus(LinkState st, const std::string& text);

    std::thread       worker_;
    std::atomic<bool> run_{false};

    mutable std::mutex mx_;
    Config             cfg_;
    std::uint32_t      cfgGen_ = 0;
    State              state_;
    std::string        status_ = "off";
    std::vector<std::pair<std::string, float>> queue_;

    std::atomic<LinkState>     link_{LinkState::Off};
    std::atomic<std::uint64_t> rev_{0};
    std::atomic<bool>          cfgDirty_{false};
    std::atomic<bool>          refreshReq_{false};
    std::atomic<int>           roundsMs_{0};
    std::atomic<std::int64_t>  extRoundMs_{0};
    std::function<void(const NameRound&)> roundSink_;   // under mx_
    std::set<std::string> shownAgainAsked_;   // under mx_: applyNameRoundFrom's last ask
    // Rounds left in which one miss is enough, after a layout loaded from here.
    static constexpr int       kLayoutRounds = 2;
    std::atomic<int>           layoutRounds_{0};
    std::set<std::string>      writtenSinceAsk_;   // under mx_, only while rounds run
    Visible                    visible_;   // under mx_
};

Manager& manager();

// The message TotalMix would send back for a value we sent, in the form
// ingest() understands, or an empty address when there is none. Exposed for the
// test: this is the whole "no echo" workaround, and it is pure.
Message localEcho(const std::string& address, float value);

// Trace every OSC message out and in (not the level meters) to
// <log dir>/rme_osc_trace.log. Off by default.
void setOscTrace(bool on);

}  // namespace reasixty::rme
