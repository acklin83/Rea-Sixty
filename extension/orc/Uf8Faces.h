#pragma once
//
// ⇨ WHO HAS THE UF8 IN ORC (ORC DAW Bridge plan, stage 1, 04.12.2026).
//
// Each mode the UF8 can be in is a Face: TotalMix, Hue, DynaMount, and since
// stage 2 the DAW (the bridge's active slot). Uf8Surface keeps what is the same in every mode (the device, the touch
// state, LAYER / FLIP / 360 / FINE / the user's keys, the CHANNEL encoder, the
// cache) and asks the face of the current mode for the rest: what the strips
// show, which lamps it lights, and what a fader, a V-Pot, a soft key or a strip
// key does. Before this, Uf8Surface.cpp asked `mode_` at twenty-three places.
//
// ⛔ ONE FACE PAINTS AT A TIME. The surface reads exactly one face per pass
// (Uf8Surface::face_), so a second source for the same strip cannot creep in.
//
// Threads, as Uf8Surface.h says: frame() / lamps() / bankKeyLamp() on the loop
// thread, the input calls on the UF8 device's worker thread. Between the two:
// atomics, and the managers' own locks. Nothing here blocks.

#include "RmeInput.h"
#include "Uf8Rme.h"
#include "Uf8Strips.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>

namespace orc {

// UF8 button ids (Bindings.cpp fromUf8DeviceId, Protocol.h), for the surface and
// the faces alike.
namespace uf8key {
constexpr std::uint8_t kVpotPush1   = 0x08;   // ..0x0F
constexpr std::uint8_t kTopSoft1    = 0x18;   // ..0x1F
constexpr std::uint8_t kSendPlugin1 = 0x48;   // ..0x4F: SEND/PLUG-IN, the submix
constexpr std::uint8_t kStripKeys   = 0x20;   // ..0x37: per strip SOLO, CUT, SEL
constexpr std::uint8_t kLayer1      = 0x40;
constexpr std::uint8_t kLayer2      = 0x41;
constexpr std::uint8_t kLayer3      = 0x42;
constexpr std::uint8_t kBtn360      = 0x46;
constexpr std::uint8_t kPlugin      = 0x50;
constexpr std::uint8_t kChannelPush = 0x76;   // a push on the CHANNEL encoder
constexpr std::uint8_t kPageLeft    = 0x52;
constexpr std::uint8_t kPageRight   = 0x53;
constexpr std::uint8_t kFlip        = 0x54;
constexpr std::uint8_t kVpotBank    = 0x68;   // V-POT, then 1-5 = 0x69..0x6D
constexpr std::uint8_t kPan         = 0x6E;
constexpr std::uint8_t kFine        = 0x6F;
constexpr std::uint8_t kBankLeft    = 0x78;
constexpr std::uint8_t kBankRight   = 0x79;
constexpr std::uint8_t kZoomUp      = 0x7A;
constexpr std::uint8_t kZoomLeft    = 0x7B;
constexpr std::uint8_t kZoomCenter  = 0x7C;
constexpr std::uint8_t kZoomRight   = 0x7D;
constexpr std::uint8_t kZoomDown    = 0x7E;
constexpr std::uint8_t kChannelEncoder = 0x08;   // V-Pot rotation id
} // namespace uf8key

// What every face shares with the surface. Owned by Uf8Surface, which outlives
// its faces; the faces hold this by reference.
struct Uf8FaceCtx {
    reasixty::rme::input::State&  in;        // the UF1's selection, one per program
    std::atomic<int>&             scBank;    // the side-car's soft-key bank
    reasixty::rme::uf8side::Side& side;      // TotalMix on the strips: window, STRIP view
    const std::atomic<bool>&      flip;
    const std::atomic<bool>&      fineHeld;
    std::function<bool()>         shiftNow;  // FINE, a key bound to mod_shift, or the keyboard
    std::function<std::int64_t()> nowMs;
    double                        fineFactor;
    double scale() const { return fineHeld.load() ? fineFactor : 1.0; }
};

// What the strips show this pass.
struct Uf8FaceFrame {
    std::array<uf8strips::View, 8> views{};
    std::array<int, 8>             colour{};   // colour-bar palette index, 0 = none
    std::array<std::uint8_t, 16>   vu{};
    // The gain-reduction rows, heartbeat bytes (uf8::grByteFromDb), 0 = dark. Only
    // an extension sets them; the surface writes them to the device every pass.
    std::array<std::uint8_t, 8>    grComp{}, grGate{};
};

// A lamp: state 0 dark, 1 dim, 2 bright, and its colour: an RGB, kLampTable for
// the key's own table colour, kLampCue for the cue's yellow.
constexpr std::int64_t kLampTable = -1, kLampCue = -2;
struct Uf8Lamp { int state = 0; std::int64_t col = kLampTable; };

// The lamps that belong to a face. Left at their defaults, they are dark.
struct Uf8FaceLamps {
    std::array<Uf8Lamp, 8>            sendPlugin{};   // SEND/PLUG-IN 1-8
    reasixty::rme::uf8side::PageLamps page{};         // PAGE ◄ ►
    reasixty::rme::uf8side::PageLamps bank{};         // BANK ◄ ►
    bool                              panOffered = false;   // PAN means something here
    bool                              navOffered = false;   // the nav cross does something here
    // A face that owns the global keys (the DAW profile) lights them itself, by
    // UF8 key id: 0 dark, 1 dim, 2 bright, -1 = the surface's usual lamp.
    std::array<int, 128>              key = [] { std::array<int, 128> a{}; a.fill(-1); return a; }();
    // Their colours, an RGB or kLampTable (the key's own); an extension sets them.
    std::array<std::int64_t, 128>     keyCol = [] { std::array<std::int64_t, 128> a{}; a.fill(kLampTable); return a; }();
    // An extension lights V-POT and 1-5, PAGE ◄ ► and BANK ◄ ► itself, dim and in
    // colour; every other face leaves `ownNav` false and they light as before
    // (bankKeyLamp with the TotalMix banks' colours, `page`, `bank`).
    bool                              ownNav = false;
    std::array<Uf8Lamp, 6>            bankKey{};      // V-POT, 1-5
    std::array<Uf8Lamp, 2>            pageKey{}, bankNav{};   // ◄ ►
};

class Uf8Face {
  public:
    virtual ~Uf8Face() = default;

    // Loop thread.
    virtual void frame(Uf8FaceFrame& out) = 0;
    virtual void lamps(Uf8FaceLamps& /*out*/) {}
    // V-POT, 1-5: 0 dark (no bank there), 1 another bank, 2 the bank showing.
    virtual int  bankKeyLamp(int /*idx*/) const { return 0; }

    // Device thread. `lin` 0..1 is the fader under the hand.
    virtual void faderMoved(int strip, double lin) = 0;
    virtual void faderTouched(int /*strip*/) {}
    virtual void faderReleased(int /*strip*/) {}
    virtual void vpot(int pot, int delta) = 0;       // pot 0..7, never the CHANNEL encoder
    virtual void softKey(int key, bool pressed) = 0; // the eight keys above the strips
    // A press (never a release) of a key the surface does not handle itself.
    virtual void button(std::uint8_t id) = 0;
    // A key the face takes for itself, pressed and let go: the DAW profile owns
    // every key but LAYER 1-3, 360 and the soft keys (softKey). False = the
    // surface's usual way.
    virtual bool key(std::uint8_t /*id*/, bool /*pressed*/) { return false; }
    // The CHANNEL encoder, if the face has it (the DAW profile). False = Main.
    virtual bool channelTurn(int /*delta*/) { return false; }

    // The surface switches to another face: drop what was half done.
    virtual void leave() {}
};

std::unique_ptr<Uf8Face> makeTotalMixFace(Uf8FaceCtx& ctx);
std::unique_ptr<Uf8Face> makeHueFace(Uf8FaceCtx& ctx);
std::unique_ptr<Uf8Face> makeDynaFace(Uf8FaceCtx& ctx);
// The DAW bridge's active slot (DawBridge.h). Stage 2: the strips, the meters,
// faders, pan on the V-Pots, SOLO / CUT / SEL, BANK and PAGE. The soft keys stay
// dark until the bindings seam (plan, block I).
std::unique_ptr<Uf8Face> makeDawFace(Uf8FaceCtx& ctx);

} // namespace orc
