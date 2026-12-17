#pragma once
//
// ⇨ ORC's DAW BRIDGE: THE MODEL AND THE PROTOCOL (plan .local-docs/orc-daw-bridge-plan.md,
// stage 2, Frank 04.12.2026).
//
// Three DAW slots. Each has what a DAW can tell ORC about the eight strips it is
// showing (names, colours, faders, pan, keys, meters), its plug-in, sends,
// transport and actions, and one client at most. One slot is active and is what
// the UF8 paints (DawFace, Uf8Faces.cpp); the others keep running, so their DAW
// never sees the surface go away.
//
// The protocol is line-based JSON, ASCII only (anything else as \u), one object
// per line, the shape of StreamDeckBridge's ("ev", "hello" with "proto"). This
// file parses and builds the lines and keeps the model; DawServer.cpp moves them
// over the socket. No socket and no device here, so a test drives all of it.
//
// ⛔ ONE OWNER PER FIELD. A client names the fields it supplies in "owns" (all of
// them if it names none). A value for a field it does not own is dropped and
// counted, never written: two sources for one cell is the bug this project hit
// seventeen times (memory who-else-touches-this-value). MCU and HUI (stage 3)
// will own whatever the client leaves.
//
// Threads: the server's thread feeds lines in, the UF8's device thread calls the
// input side, the loop thread reads a slot to paint. One mutex for all of it,
// held only to copy or to change a few fields.

#include "DawJson.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <deque>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace orc::daw {

constexpr int kSlots  = 3;
constexpr int kStrips = 8;
constexpr int kProto  = 1;   // ⚠ provisional until a client we did not write has run

// The fields a source can own. Bit i of an owns mask = Field i.
enum class Field : int { Name, Rgb, Fader, Pan, Mute, Solo, Sel, Arm, Meter,
                         Focus, Sends, Transport, Actions, Strip, Count };
constexpr std::uint32_t kAllFields = (1u << static_cast<int>(Field::Count)) - 1u;
const char* fieldName(Field f);

struct Channel {
    bool          present = false;   // the DAW sent something for this strip
    std::string   id;                // the client's, stable across reordering
    std::string   name;              // UTF-8; the surface cuts it
    bool          hasRgb  = false;
    std::uint32_t rgb     = 0;
    double        fader   = 0.0;     // 0..1 in the DAW's own law
    std::string   faderText;         // as the DAW formats it, "-3.2"
    double        pan     = 0.5;     // 0 left, 0.5 centre, 1 right
    std::string   panText;
    bool          mute = false, solo = false, sel = false, arm = false;
    double        meterL = -150.0, meterR = -150.0;   // dBFS
    // ⇨ THE V-POT AS THE DAW SHOWS IT (plan 20, U-D2): in Mackie Control it is
    // the pan only in the pan assignment; in EQ, plug-in or send the DAW puts a
    // parameter there, its name in the scribble's top row (`name`) and its value
    // in the bottom row (`lower`). Its ring: style 0 off, 1 from the left (0..1),
    // 2 from the centre (-1..1). Owned with the pan.
    int           vpotStyle = 0;
    double        vpot = 0.0;
    std::string   lower;
};

struct Param  { std::string name, text; double value = 0.0; };

// ⇨ A CHANNEL STRIP BY NAME (plan 20, U-D3): what a client inside the DAW (ORC
// Link, Frank 17.12.2026) says about the plug-in the UC1 works. Two parts, as on
// SSL's UC1: "cs" the channel strip, "bc" the bus compressor. A parameter by its
// UC1 role, the names of ext::uc1KnobName / uc1ButtonName ("hfGain", "eqIn").
struct StripParam {
    double      value = -1.0;   // 0..1; -1 = the role has none (its pot dark)
    std::string text;           // as the plug-in prints it, "+3.0 dB"
    std::string name;           // as the plug-in names it, "HF Gain"
    double      notch = -1.0;   // the ring position that is 0 dB, -1 none (ORC Link plan 4.4)
};
// One entry of the menu behind BACK (Extended Functions / Quick Controls, ORC Link
// plan 4.5): set with the second encoder, sent back as sturn role "x:<id>".
struct StripExtra {
    std::string id, name, text;
    double      value = -1.0;
};
// A plug-in instance a client announced (ORC Link plan 4.2, section 18): ORC keeps
// the list and the selection; the connection that announced it owns it.
struct StripInst {
    std::string   id, part, track, plugin;
    bool          hasRgb = false;
    std::uint32_t rgb = 0;
    int           order = 0;
    int           conn = -1;
};
struct StripPart {
    bool          present = false;
    std::string   track, plugin;
    bool          hasRgb = false;
    std::uint32_t rgb = 0;
    int           number = 0;   // the instance's place, the UC1's segment display
    bool          bypass = false;
    std::map<std::string, StripParam> params;   // by knob role
    std::map<std::string, int>        keys;     // by key role: 0 off, 1 on
    // The instance's own meters in dBFS (sm, ORC Link plan 4.3), -150 = none.
    double        inL = -150, inR = -150, outL = -150, outR = -150;
    std::vector<StripExtra> extra;              // the menu behind BACK (sx)
    int           dawFader = -1;               // the output pot: 1 the DAW's fader, 0 the plug-in's, -1 not offered
};
struct Send   { std::string name, text; double level = 0.0; bool on = false; };
struct Action { std::string id, name; bool toggle = false, on = false; };

struct Slot {
    bool          connected = false;
    std::string   daw, ver;          // from "hello"
    std::uint32_t owns   = 0;        // the client's fields
    std::array<Channel, kStrips> ch{};
    int           first  = 0;        // the window: ORC decides it
    int           total  = 0;        // 0 = the client did not say
    // The DAW moves its own window (MCU, HUI: "banks":"daw" in hello). BANK and
    // PAGE then go to it as "bank" with the steps, and `first` stays 0.
    bool          dawBanks = false;
    // "mcu" for a slot an MCU port fills (DawMcu.h): the UF8's keys then follow
    // the slot's profile (DawProfiles.h). "" for a socket client.
    std::string   dialect;
    // Lamps by action id ("mcu:0x5E" = PLAY): 0 off, 1 on, 2 blinking.
    std::map<std::string, int> lamps;
    std::string   focusName;
    std::vector<Param>  params;
    std::vector<Send>   sends;
    std::vector<Action> actions;
    bool          play = false, rec = false, cycle = false;
    std::string   timecode;
    // The channel strip by name (Field::Strip, plan 20, U-D3).
    StripPart     cs, bc;
    // ⇨ ONE DAW, ONE SLOT (ORC Link plan section 3, Frank 17.12.2026): the hubs
    // of a DAW join its slot; the instances they announce and which one each part
    // works (section 18).
    std::string   group, host;
    std::vector<StripInst> insts;
    std::string   selCs, selBc;
    double        grComp = 0, grGate = 0, grBus = 0;   // dB, 0..20
    int           dropped = 0;       // values for fields the client does not own
    int           errors  = 0;       // "error" answers to its lines (daw_check counts them)
    std::string   lastError;
};

// ── the lines ────────────────────────────────────────────────────────────────

// jsonString: DawJson.h.

// What ORC sends.
std::string helloLine(int slot, int first, int count);
std::string windowLine(int first, int count);
std::string bankLine(int delta);                    // to a client with "banks":"daw"
std::string setLine(int strip, Field f, double v);
std::string touchLine(int strip, bool on);
std::string keyLine(int strip, const char* key);   // "mute", "solo", "sel", "arm"
std::string actionLine(const std::string& id);
std::string pressLine(const std::string& id, bool down);   // a key held, then let go
std::string jogLine(int delta);
std::string errorLine(const std::string& msg);
std::string pongLine();

// ── the bridge ───────────────────────────────────────────────────────────────

class Bridge {
  public:
    // A new connection: no slot until its "hello". The handle a hello gives back is
    // the slot (0-2) for the first connection of a slot, or kJoinBase and up for a
    // connection that joined a slot (ORC Link plan section 3); slotOf says which.
    // The answer to one line from a client. `slot` is -1 before "hello"; a
    // "hello" sets it (or refuses). `reply` collects lines for this client only;
    // `close` = drop the connection after sending them.
    // `ext`: the hello of an extension's app part (DawPeer.h); no slot, the server
    // routes the connection to the extension from now on. `extVer`: its version (LP7).
    struct Result { int slot = -1; std::vector<std::string> reply; bool close = false;
                    std::string ext, extVer; };
    Result line(int slot, const std::string& text);
  private:
    Result line_(int slot, const std::string& text);
  public:

    // ⇨ LP1: the socket may run for extensions alone. Then a DAW's hello is
    // refused and DAW clients are dropped (DawServer.cpp). Surface sets it every pass.
    void setSlotsOpen(bool open) { slotsOpen_.store(open); }
    bool slotsOpen() const { return slotsOpen_.load(); }
  private:
    std::atomic<bool> slotsOpen_{true};
  public:

    // The connection `slot` (a handle) went away. A slot's first connection: the
    // slot empties unless others joined it, and if it was the active one the next
    // connected slot takes over. A joined one: its fields go back, its instances go.
    void detach(int slot);
    static constexpr int kJoinBase = 100;
    int slotOf(int conn) const;

    // What the server sends to the client of `slot` (a handle), taken in order.
    std::vector<std::string> takeOutgoing(int slot);

    // ── the surface ──────────────────────────────────────────────────────────
    Slot snapshot(int slot) const;
    Slot activeSnapshot() const { return snapshot(active()); }
    int  active() const;
    bool connected(int slot) const;
    bool anyConnected() const;
    // The active slot: an unconnected one is refused (false).
    bool select(int slot);
    // The next connected slot after the active one; false if there is none.
    bool cycle();

    // Input from the UF8, for the active slot. Each goes to the client only if
    // it owns the field; the model follows at once, so the motor and the
    // readout do not wait for the round trip.
    void setFader(int strip, double v);
    void setPan(int strip, double v);
    void touch(int strip, bool on);
    void key(int strip, Field f);        // Mute, Solo, Sel, Arm: a press
    void moveWindow(int delta);           // BANK = 8, PAGE = 1
    void runAction(const std::string& id);
    // A key of the active slot's profile pressed or let go ("mcu:<note>"), for
    // keys that are held (modifiers, transport wind).
    void press(const std::string& id, bool down);
    // The DAW's jog wheel (the CHANNEL encoder in NAV), in detents.
    void jog(int delta);
    // A strip's V-Pot turned, in detents: whatever the DAW has on it now (plan 20,
    // U-D2). With the pan.
    void vpot(int strip, int detents);
    // The channel strip by name (plan 20, U-D3), to a client that owns "strip":
    // a pot turned (its role, the detents, FINE), a key pressed or let go, the
    // next or the previous instance. `part` "cs" or "bc".
    void stripTurn(const std::string& part, const std::string& role, int detents, bool fine);
    void stripPress(const std::string& part, const std::string& role, bool down);
    void stripPick(const std::string& part, int delta);

    // Everything back to nothing (tests, and ORC switching the bridge off).
    void reset();

    // ⇨ FOR orc.daw (plan 19, F2/F3). A number that moves when anything but the
    // meters changed, so ORC can tell the extensions (orc.on("daw")).
    std::uint64_t generation() const { return gen_.load(); }
    // A line {"ev":"ext","ext":<id>,"data":<json>} to the client of `slot`. False
    // when nothing is connected there.
    bool sendExt(int slot, const std::string& extId, const std::string& json);

    // An action asked for the DAW on the UF8 (daw_slot_*): the surface takes it
    // on its next pass (Uf8Surface::paint_), so the builtin need not know it.
    void requestShow() { showRequest_.store(true); }
    bool takeShowRequest() { return showRequest_.exchange(false); }
    // And on the UF1 (stage 5, DawUf1.h): a daw_slot_* key pressed on the UF1
    // shows the DAW there too; Surface's loop takes it.
    void requestShowUf1() { showUf1Request_.store(true); }
    bool takeShowUf1Request() { return showUf1Request_.exchange(false); }

  private:
    Slot&       s_(int slot) { return slots_[static_cast<size_t>(slot)]; }
    void        queue_(int slot, std::string line);
    bool        owns_(int slot, Field f) const;
    // ⇨ CONNECTIONS THAT JOINED A SLOT (ORC Link plan section 3).
    struct Join {
        int           slot = -1;
        std::uint32_t owns = 0, taken = 0;   // its fields, and those it took from the slot's first connection
        std::string   group, host;
        std::deque<std::string> out;
    };
    int           slotOf_(int conn) const;
    std::uint32_t ownsOf_(int conn) const;
    int           ownerOf_(int slot, Field f) const;   // the connection that owns f, -1 none
    void          queueTo_(int conn, std::string line);
    void          queueField_(int slot, Field f, std::string line);
    void          select_(int slot, const std::string& part, const std::string& id);
    void          dropInsts_(int slot, int conn);
    int           stripConn_(int slot, const std::string& part) const;
    std::map<int, Join> joins_;
    int                 nextJoin_ = kJoinBase;
    int         clampFirst_(const Slot& s, int first) const;

    mutable std::mutex                       mx_;
    std::array<Slot, kSlots>                 slots_{};
    std::array<std::deque<std::string>, kSlots> out_{};
    int                                      active_ = 0;
    std::atomic<bool>                        showRequest_{false};
    std::atomic<std::uint64_t>               gen_{0};
    std::atomic<bool>                        showUf1Request_{false};
};

// ⇨ SHIPPED OR NOT (Frank 04.12.2026): ORC 1.8.3 goes out without the bridge,
// it comes with ORC 2.0 (plan F9). The CMake option ORC_DAW_BRIDGE switches it on,
// for a development build now and for ORC 2.0; tools/orc-release.sh builds with it
// off until then. While false, ORC never starts the server
// (Surface.cpp), registers no daw_slot_* (Surface.cpp, orc_manual_dump.cpp) and
// its settings page has no DAW page (OrcSettingsModel.cpp sends no "daw").
// Without a client nothing is ever connected, so the UF8's DAW face, SHIFT +
// LAYER 1 and the ground state stay on TotalMix by themselves. The code, the
// tests and daw_sim stay as they are.
#ifdef ORC_DAW_BRIDGE
constexpr bool kShipped = true;
#else
constexpr bool kShipped = false;
#endif

// daw_slot_1 .. daw_slot_3 (that slot, if connected) and daw_slot_cycle (the
// next connected one), each also bringing the DAW onto the UF8. ORC only.
void registerBuiltins();

// The thread that runs a key's action is the UF1's (Surface::onEvent_ says so once
// on its device thread): a daw_slot_* key there shows the DAW on the UF1.
void setInputOnUf1(bool on);

// The one ORC has. The server feeds it, the UF8's DAW face reads it.
Bridge& bridge();

// ⇨ orc.daw's view (plan 19, F2): every slot in short, one slot in full, as JSON
// text for the script ("" for a slot with nothing connected). Slots and strips
// count from 1 there.
std::string slotsJson(const Bridge& b);
std::string slotJson(const Bridge& b, int slot);
// orc.daw's hands: the ops of the active slot, as the UF8 would do them. False
// when no DAW is connected or the op is unknown.
bool act(Bridge& b, const std::string& op, double a, double c, const std::string& s);

} // namespace orc::daw
