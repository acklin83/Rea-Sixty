#pragma once
//
// ⇨ ORC EXTENSIONS, WHAT A SCRIPT HANDS TO THE SURFACES (plan .local-docs/orc-extensions-plan.md,
// blocks A, B, E, F, stage 2).
//
// What crosses from an extension's thread to the rest of ORC, as plain data:
//   - the UF8 face: what the strips show (Uf8Show, a snapshot the script replaces
//     with face:show) and the controls' input going back (Uf8Link),
//   - the actions a key can run (ActionLink),
//   - the settings page (Field, the schema; values live in the extension).
//
// ⛔ NOTHING HERE KNOWS A DEVICE. No UF8 frame, no ORC surface type: the face that
// paints a Uf8Show lives in orc/ExtUf8Face.cpp, the builtins in orc/ExtActions.cpp.
// So the runtime stays loadable by Rea-Sixty later (F8).
//
// ⛔ THE SNAPSHOT IS THE ONLY WAY ACROSS. The loop thread paints the latest Uf8Show
// it finds; it never waits for a script and never calls one. Input goes the other
// way through Port::post, which only queues. A slow script shows older values, it
// never stalls a fader (plan A, risk "Luau im 60-Hz-Takt").

#include "Uc1Names.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

struct lua_State;

namespace orc::ext {

// Work for an extension's thread (Extension::post): pushes a function and its
// arguments onto T, returns how many arguments, -1 for nothing to call.
using Job = std::function<int(lua_State* T)>;

// The way into one extension's queue, shared by everything outside that holds on
// to it (a face, a builtin). Detached when the extension stops: post() does nothing
// after that, and alive() is false.
class Port {
  public:
    void post(Job j) const
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (sink_) sink_(std::move(j));
    }
    bool alive() const { return alive_.load(); }

    // The extension's side.
    void attach(std::function<void(Job)> sink)
    {
        std::lock_guard<std::mutex> lk(mu_);
        sink_ = std::move(sink);
        alive_.store(true);
    }
    void detach()
    {
        std::lock_guard<std::mutex> lk(mu_);
        sink_ = nullptr;
        alive_.store(false);
    }

  private:
    mutable std::mutex         mu_;
    std::function<void(Job)>   sink_;
    std::atomic<bool>          alive_{false};
};

// ── the UF8 ──────────────────────────────────────────────────────────────────

constexpr int kUf8Strips = 8;

// One strip as the script described it. Text is UTF-8 here; the face makes it
// Latin-1 and cuts it to the field (8 characters; the value line 19, as
// Rea-Sixty's own room strips, Uf8ModeViews.h).
struct Uf8Strip {
    bool          present = false;   // false: the strip is dark
    std::string   name;              // the scribble strip's top line
    std::string   value;             // the value line under it
    std::string   readout;           // the fader's readout: 6 characters, then `unit`; without a unit up to 8
    std::string   unit;              // the readout's unit cell, 2 characters ("dB", "Hz")
    std::string   type;              // the strip's kind over the name ("LAMP"); empty: the extension's name
    std::string   number;            // the strip's number ("3"); empty: none
    bool          hasRgb = false;
    std::uint32_t rgb = 0;           // colour bar and SEL's colour
    double        fader = -1;        // 0..1, -1: the motor stays where it is
    double        ring  = -1;        // 0..1 on the V-Pot ring, -1: ring dark
    bool          bipolar = false;   // ringStyle "bi": filled from the centre, 0.5 = centre
    double        meterL = 0, meterR = 0;   // 0..1, "meter" sets both
    double        grComp = 0, grGate = 0;   // gain reduction in dB, 0..20, 0 = row dark
    bool          solo = false, cut = false, sel = false;
    // The strip keys' colours. Without them SEL takes the colour bar's, SOLO and
    // CUT their usual yellow and red.
    bool          hasSelRgb = false, hasSoloRgb = false, hasCutRgb = false;
    std::uint32_t selRgb = 0, soloRgb = 0, cutRgb = 0;
};

struct Uf8SoftKey {
    std::string   label;             // over the key, 8 characters
    int           lamp = 0;          // 0 dark, 1 dim, 2 bright
    std::uint32_t rgb = 0xFFFFFF;
};

// A lamp a key without a strip of its own shows (show{ keys = { flip = "bright" } }).
struct KeyLamp {
    bool          set = false;       // false: dark (a user key: its binding's lamp)
    int           lamp = 0;          // 0 dark, 1 dim, 2 bright
    bool          hasRgb = false;
    std::uint32_t rgb = 0xFFFFFF;
};

struct Uf8Show {
    std::array<Uf8Strip, kUf8Strips>   strips{};
    std::array<Uf8SoftKey, kUf8Strips> soft{};
    std::array<KeyLamp, 128>           keys{};   // by UF8 key id
};

// ⇨ THE UF8's KEYS BY NAME, for onButton and show{ keys }: every key a face gets
// besides the strips' (onKey) and the soft keys (onSoftKey). Not here, so never
// an extension's: LAYER 1-3 and 360 (Frank 12.12.2026). nullptr / -1 = no such key.
const char* uf8KeyName(std::uint8_t id);
int         uf8KeyId(const std::string& name);

// The keys a strip hands to onKey, by name in the script.
enum class StripKey : int { Solo = 0, Cut = 1, Sel = 2, Push = 3 };
inline const char* stripKeyName(StripKey k)
{
    switch (k) {
        case StripKey::Solo: return "solo";
        case StripKey::Cut:  return "cut";
        case StripKey::Sel:  return "sel";
        default:             return "push";
    }
}

// The script's callbacks for its face (registry refs, 0 = none). Read on the
// extension's thread only.
struct Uf8Refs {
    int onFader = 0, onTouch = 0, onVpot = 0, onSoftKey = 0, onKey = 0, onLeave = 0;
    int onChannel = 0, onButton = 0;
};

// One extension's UF8 face. The surface paints show() and hands the controls in;
// strips, pots and keys are 0-based here and 1-based in the script.
//
// Fader moves and V-Pot turns are folded together while the script is busy: the
// script gets the latest position, and the sum of the steps, never a backlog.
class Uf8Link {
  public:
    Uf8Link(std::string id, std::string name, std::shared_ptr<Port> port, Uf8Refs refs)
        : id_(std::move(id)), name_(std::move(name)), port_(std::move(port)), refs_(refs),
          show_(std::make_shared<Uf8Show>())
    {
    }

    const std::string& id() const   { return id_; }
    const std::string& name() const { return name_; }
    bool alive() const              { return port_->alive(); }

    // Loop thread.
    std::shared_ptr<const Uf8Show> show() const
    {
        std::lock_guard<std::mutex> lk(mu_);
        return show_;
    }

    // The extension's thread (face:show).
    void setShow(std::shared_ptr<const Uf8Show> s)
    {
        std::lock_guard<std::mutex> lk(mu_);
        show_ = std::move(s);
    }

    // Device thread.
    void fader(int strip, double pos);
    void touch(int strip, bool down);
    void vpot(int pot, int steps);
    void softKey(int key, bool down);
    void key(int strip, StripKey which, bool down);   // pressed and let go
    void channel(int steps);                        // the CHANNEL encoder
    void button(std::uint8_t id, bool down);        // a key with a name (uf8KeyName)
    void leave();

  private:
    const std::string     id_, name_;
    std::shared_ptr<Port> port_;
    const Uf8Refs         refs_;
    mutable std::mutex    mu_;
    std::shared_ptr<const Uf8Show> show_;

    std::array<std::atomic<double>, kUf8Strips> faderPos_{};
    std::array<std::atomic<bool>, kUf8Strips>   faderQueued_{};
    std::array<std::atomic<int>, kUf8Strips>    potSteps_{};
    std::array<std::atomic<bool>, kUf8Strips>   potQueued_{};
    std::atomic<int>                            chanSteps_{0};
    std::atomic<bool>                           chanQueued_{false};
};

// ── the UF8's overlay (plan 19, F1) ──────────────────────────────────────────
// ⇨ A FEW CELLS OVER WHAT THE UF8 SHOWS ANYWAY. An overlay takes exactly the cells
// its script names in overlay:show; every other cell stays TotalMix', the DAW's or
// the face's under it. ⛔ ONE OWNER PER CELL: a cell's picture and its input go to
// one source only, decided once per pass (OverMap, ExtUf8Face.h), never by two
// checks at two places.

// What an overlay sits on: `under` in orc.uf8.overlay.
constexpr int kUnderTotalMix = 1, kUnderDaw = 2, kUnderFaces = 4;

// The parts of a strip an overlay can take. Each is a cell: its picture and its input.
enum class StripCell : int {
    Name = 0,   // name, type, number, colour bar
    Pot,        // ring, ring style, value line; the V-Pot's turn and push
    Fader,      // motor, readout, unit; touch and move
    Solo, Cut, Sel,
    Meter,      // the meter's halves and the GR rows
    Count
};
constexpr int kStripCells = static_cast<int>(StripCell::Count);

struct Uf8OverShow {
    std::array<std::array<bool, kStripCells>, kUf8Strips> own{};   // by strip and StripCell
    std::array<Uf8Strip, kUf8Strips>   strips{};
    std::array<bool, kUf8Strips>       softOwn{};
    std::array<Uf8SoftKey, kUf8Strips> soft{};
    std::array<bool, 128>              keyOwn{};   // by UF8 key id (uf8KeyName)
    std::array<KeyLamp, 128>           keys{};
    bool                               channel = false;   // the CHANNEL encoder's turns
};

// ⇨ WHICH OVERLAY KEEPS A CELL TWO WANT: the user's order on the Extensions page
// (Host::setOverlayOrder keeps it in <root>/overlays.txt). An id not in it comes
// after every one that is, in the order ORC started them. Any thread.
void setOverlayOrder(std::vector<std::string> ids);
std::vector<std::string> overlayOrder();
int  overlayRank(const std::string& id);   // its place in the order, a large number if none

class Uf8Overlay {
  public:
    Uf8Overlay(std::string id, int under, std::shared_ptr<Uf8Link> input)
        : id_(std::move(id)), under_(under), input_(std::move(input)), show_(std::make_shared<Uf8OverShow>())
    {
    }
    const std::string& id() const { return id_; }
    int  under() const            { return under_; }
    bool alive() const            { return input_->alive(); }
    // The controls of its cells go to the script through here, as a face's do.
    Uf8Link& input() const        { return *input_; }

    std::shared_ptr<const Uf8OverShow> show() const
    {
        std::lock_guard<std::mutex> lk(mu_);
        return show_;
    }
    void setShow(std::shared_ptr<const Uf8OverShow> s)
    {
        std::lock_guard<std::mutex> lk(mu_);
        show_ = std::move(s);
    }

  private:
    const std::string              id_;
    const int                      under_;
    std::shared_ptr<Uf8Link>       input_;
    mutable std::mutex             mu_;
    std::shared_ptr<const Uf8OverShow> show_;
};

// ── the UF1 (stage 2b) ───────────────────────────────────────────────────────
// Its left half is one channel (fader, small display, SOLO / CUT / SEL, the pot
// above the fader, the soft key over the channel), its right half four pots, four
// soft keys and the large screen in its overview layout.

struct Uf1Pot {
    std::string name;    // over the pot, 8 characters
    std::string value;   // under it, about 14
    double      ring = -1;           // 0..1 on its bar, -1: empty
    bool        bipolar = false;     // ringStyle "bi": from the centre (the EQ screen only)
    bool        hasRgb = false;      // the colour bar over the pot
    std::uint32_t rgb = 0;
};

// One band of the UF1's EQ graph (screen "eq"), as the script gives it. The face
// turns it into uf1eq::Band (Uf1EqCurve.h); here no device type.
struct EqBand {
    enum class Kind : std::uint8_t { Bell, LowShelf, HighShelf, HighPass, LowPass };
    Kind   kind = Kind::Bell;
    double freq = 1000.0, gainDb = 0.0, q = 0.7;
    int    order = 2;          // the filters: n x 6 dB/oct
    bool   rbj = false;        // shape "rbj": shelves and filters with Q (TotalMix' shapes)
};
constexpr int kEqBands = 16;

// ⇨ THE METER LAYOUT (screen "meter", plan 19 F5 (12)): SSL's four meter screens,
// drawn by the same code as Rea-Sixty's (src/Uf1Meter). The script hands in what
// it measured as numbers; ORC adds no ballistics and no holds of its own.
constexpr int kGonioDots   = 4096;   // gonio points per show
constexpr int kLoudHistory = 313;    // the Loudness plot's columns
struct Uf1MeterShow {
    enum class View : std::uint8_t { Overview = 0, Analogue = 1, Rta = 2, Loudness = 3 };
    View view = View::Overview;
    std::array<std::string, 6> readouts{};       // the header row's six fields (Overview, Analogue)
    // Overview: the bars in dBFS on the Digital Type's scale, the overload lamps,
    // the two widgets and the goniometer's dots (|x| + |y| <= 1, a 0..1).
    float rmsL = -120, rmsR = -120, peakL = -120, peakR = -120, holdL = -120, holdR = -120;
    int   scale = 0;                             // Digital Type 0..6 (uf1meter::barScaleFor)
    bool  overL = false, overR = false, latchL = false, latchR = false;
    bool  hasBalance = false, hasCorrelation = false;
    float balance = 0, correlation = 0;          // -1..1
    struct Dot { float x = 0, y = 0, a = 1; };
    std::vector<Dot> gonio;
    // Analogue: the needles and the max needles, VU units or (ppm) PPM marks.
    bool  ppm = false;
    float needleL = -20, needleR = -20, maxL = -20, maxR = -20;
    // RTA: 31 bands and their holds in dBFS, the scale, the selected band in Hz (0 none).
    std::array<float, 31> bands{}, bandHolds{};
    float  top = 0, bottom = -120;
    double bandHz = 0;
    // Loudness: four readouts, the plot (LUFS, oldest first, newest last).
    struct Readout { std::string value, unit, caption; };
    std::array<Readout, 4> loud{};
    std::vector<float> history;
    double target = -23;
    int    range = 0;                            // 0 -18..+9, 1 -36..+18, 2 -54..+27 LU
    bool   relative = false;                     // tick labels in LU instead of LUFS
    float  momentary = -150, shortTerm = -150;   // LUFS, the two marks
    Uf1MeterShow() { bands.fill(-150); bandHolds.fill(-150); }
};

struct Uf1Show {
    // The channel on the left.
    std::string   name, value, readout, number;
    std::string   info;              // the text in the colour bar, 12 characters
    std::string   softKey;           // the label of the soft key over the channel
    bool          hasRgb = false;
    std::uint32_t rgb = 0;
    double        fader = -1;        // 0..1, -1: the motor stays
    double        ring  = -1;        // the pot above the fader, 0..1, -1: empty
    bool          ringCentre = false; // ringStyle "bi": the bar's centre mark
    bool          dbUnit = false;    // unit "dB" after the readout
    double        meterL = 0, meterR = 0;   // 0..1, "meter" sets both
    double        grComp = 0, grGate = 0;   // gain reduction in dB, 0..20
    bool          solo = false, cut = false, sel = false;
    bool          hasSelRgb = false;
    std::uint32_t selRgb = 0xFFFFFF;  // SEL's colour while lit
    // The right half and the large screen.
    std::array<Uf1Pot, 4>     pots{};
    std::array<Uf8SoftKey, 4> soft{};
    std::string               title, subtitle;   // the header's first two rows (25)
    std::string               subtitle2;         // its third row (25)
    std::string               page;              // the page counter cell, "2/3" (24)
    std::string               fine;              // the FINE cell (3)
    std::string               time;              // the segment field, 10 characters
    // ⇨ THE LARGE SCREEN'S LAYER (plan 19, F5): false = the overview (Layout 1),
    // true = the EQ graph (Layout 3, the only one with the graph).
    bool                      eqScreen = false;
    bool                      eqOn = false;      // false: a flat line, the EQ is out
    std::vector<EqBand>       eqBands;
    // ... or the meter layout (screen "meter").
    bool                      meterScreen = false;
    Uf1MeterShow              meter;
    std::array<KeyLamp, 64>   keys{};            // by UF1 key id
};

// Keys by name, for onButton and show{ keys }: every key but the four display
// soft keys (onSoftKey) and 360 (ORC's). nullptr / -1 = no such key.
const char* uf1KeyName(std::uint8_t id);
int         uf1KeyId(const std::string& name);

struct Uf1Refs {
    int onFader = 0, onTouch = 0, onVpot = 0, onFaderPot = 0, onJog = 0, onChannel = 0;
    int onSoftKey = 0, onButton = 0, onLeave = 0;
};

// What turns: one pot, the pot above the fader, the jog, the channel encoder.
enum class Uf1Turn : int { Pot1 = 0, Pot2, Pot3, Pot4, FaderPot, Jog, Channel, Count };

// ⇨ WHAT THE UF1 PAINTER PAINTS FROM (ExtUf1Face.h): an extension's Uf1Link, or
// the DAW bridge's active slot (DawUf1.h, ORC DAW Bridge plan stage 5). One
// painter for both, so the screen keeps one owner.
class Uf1Source {
  public:
    virtual ~Uf1Source() = default;
    virtual const std::string& id() const = 0;
    virtual bool alive() const = 0;
    virtual std::shared_ptr<const Uf1Show> show() const = 0;
    // Device thread.
    virtual void fader(double pos) = 0;
    virtual void touch(bool down) = 0;
    virtual void turn(Uf1Turn what, int steps) = 0;
    virtual void softKey(int key, bool down) = 0;      // 0..3
    virtual void button(std::uint8_t id, bool down) = 0;
    virtual void leave() = 0;
};

class Uf1Link : public Uf1Source {
  public:
    Uf1Link(std::string id, std::string name, std::shared_ptr<Port> port, Uf1Refs refs)
        : id_(std::move(id)), name_(std::move(name)), port_(std::move(port)), refs_(refs),
          show_(std::make_shared<Uf1Show>())
    {
    }
    const std::string& id() const override { return id_; }
    const std::string& name() const        { return name_; }
    bool alive() const override            { return port_->alive(); }
    std::shared_ptr<const Uf1Show> show() const override
    {
        std::lock_guard<std::mutex> lk(mu_);
        return show_;
    }
    void setShow(std::shared_ptr<const Uf1Show> s)
    {
        std::lock_guard<std::mutex> lk(mu_);
        show_ = std::move(s);
    }

    // Device thread. Fader and turns are folded while the script is busy.
    void fader(double pos) override;
    void touch(bool down) override;
    void turn(Uf1Turn what, int steps) override;
    void softKey(int key, bool down) override;      // 0..3
    void button(std::uint8_t id, bool down) override;
    void leave() override;

  private:
    const std::string     id_, name_;
    std::shared_ptr<Port> port_;
    const Uf1Refs         refs_;
    mutable std::mutex    mu_;
    std::shared_ptr<const Uf1Show> show_;
    std::atomic<double> faderPos_{0};
    std::atomic<bool>   faderQueued_{false};
    std::array<std::atomic<int>, static_cast<size_t>(Uf1Turn::Count)>  steps_{};
    std::array<std::atomic<bool>, static_cast<size_t>(Uf1Turn::Count)> queued_{};
};

// ── the UF1's overlay (plan 19, F1) ──────────────────────────────────────────
// As the UF8's: the cells the show names, nothing else. The small display's cells,
// the four pots, the four soft keys, the keys, the jog, the channel encoder, the
// header's five cells and the time field. Never the large screen's layer.
enum class Uf1Cell : int {
    Name = 0,     // name, number, info (the colour bar's text), colour
    Fader,        // motor, readout, unit; touch and move
    FaderPot,     // the pot above the fader: its bar (ring, ringStyle), the value line; turn and push
    ChannelSoftKey,   // its label (softKey) and the key
    Solo, Cut, Sel,
    Meter,        // meter, meterL, meterR, grComp, grGate
    Count
};
constexpr int kUf1Cells = static_cast<int>(Uf1Cell::Count);
// The header's cells: title, subtitle, subtitle2, page, fine.
constexpr int kUf1HeaderCells = 5;

struct Uf1OverShow {
    Uf1Show                          s;               // the values, as a face's
    std::array<bool, kUf1Cells>      own{};
    std::array<bool, 4>              potOwn{};        // pots[i] named: name, value, ring, colour, its turn and push
    std::array<bool, 4>              softOwn{};
    std::array<bool, 64>             keyOwn{};        // by UF1 key id
    std::array<bool, kUf1HeaderCells> headerOwn{};
    bool                             timeOwn = false;
    bool                             jog = false, channel = false;
};

class Uf1Overlay {
  public:
    Uf1Overlay(std::string id, int under, std::shared_ptr<Uf1Link> input)
        : id_(std::move(id)), under_(under), input_(std::move(input)), show_(std::make_shared<Uf1OverShow>())
    {
    }
    const std::string& id() const { return id_; }
    int  under() const            { return under_; }
    bool alive() const            { return input_->alive(); }
    Uf1Link& input() const        { return *input_; }
    std::shared_ptr<const Uf1OverShow> show() const
    {
        std::lock_guard<std::mutex> lk(mu_);
        return show_;
    }
    void setShow(std::shared_ptr<const Uf1OverShow> s)
    {
        std::lock_guard<std::mutex> lk(mu_);
        show_ = std::move(s);
    }

  private:
    const std::string              id_;
    const int                      under_;
    std::shared_ptr<Uf1Link>       input_;
    mutable std::mutex             mu_;
    std::shared_ptr<const Uf1OverShow> show_;
};

// ── the UC1 (stage 2b) ───────────────────────────────────────────────────────
// A channel strip: the centre display (three names, the colour bar's text, a
// number, two readout lines), a ring on every pot, the keys' lamps, the input and
// output meters. ORC keeps 360 and PRESETS (Frank 12.12.2026).

struct Uc1Show {
    std::string   title, left, right;   // the three names, the middle one large
    std::string   info;                 // the colour bar's text, 12 characters
    bool          hasRgb = false;
    std::uint32_t rgb = 0;
    int           number = 0;           // the segment number, 0 = none
    std::string   readout, busReadout;  // the channel strip's and the bus compressor's line
    std::array<double, 32>  rings{};    // by knob id, 0..1; < 0 dark
    std::array<bool, 32>    dim{};      // by knob id: the ring dimmed (a bypassed section)
    std::array<KeyLamp, 32> keys{};     // by button id
    double meterInL = 0, meterInR = 0, meterOutL = 0, meterOutR = 0;   // 0..1, 1 = 0 dB
    // Gain reduction in dB, 0..20: the bus compressor's needle, the channel strip's
    // comp and gate ladders. 0 = at rest / dark.
    double grBus = 0, grComp = 0, grGate = 0;
    int    busBypass = -1;              // -1 not said, 0 in, 1 bypassed: the needle's pose on a change
    // ⇨ THE CENTRE SCREEN (plan 19, F5): 0 main, 1 "params" (a header over the three
    // names, a value, its unit and the yellow arc, as SSL's EXT FUNCS), 2 "list" (a
    // header, five rows with the middle one chosen, a sub-header, as its PRESETS).
    int    screen = 0;
    std::string header, subheader;      // params, list
    std::string value, unit;            // params: 8 and a few characters
    double arc = -1;                    // params: 0..1, -1 none
    bool   active = false;              // params: the middle name green, "adjusting"
    std::array<std::string, 5> rows{};  // list: 14 characters each, row 3 the chosen one
    Uc1Show() { rings.fill(-1); }
};

// The pots by name (onKnob, show{ knobs }) and the keys (onButton, show{ keys }).
// Not keys of an extension: 360 and PRESETS.
// uc1KnobName, uc1KnobId, uc1ButtonName, uc1ButtonId: Uc1Names.h (included above).

struct Uc1Refs { int onKnob = 0, onButton = 0, onLeave = 0; };

// ⇨ WHAT THE UC1 PAINTER PAINTS FROM (ExtUc1Face.h): an extension's Uc1Link, or
// the DAW bridge's active slot (DawUc1.h, plan 20). One painter for both, as on
// the UF1 (Uf1Source): TotalMix is one face among them, never the UC1's owner.
class Uc1Source {
  public:
    virtual ~Uc1Source() = default;
    virtual const std::string& id() const = 0;
    virtual bool alive() const = 0;
    virtual std::shared_ptr<const Uc1Show> show() const = 0;
    // Device thread.
    virtual void knob(std::uint8_t id, int steps) = 0;
    virtual void button(std::uint8_t id, bool down) = 0;
    virtual void leave() = 0;
};

class Uc1Link : public Uc1Source {
  public:
    Uc1Link(std::string id, std::string name, std::shared_ptr<Port> port, Uc1Refs refs)
        : id_(std::move(id)), name_(std::move(name)), port_(std::move(port)), refs_(refs),
          show_(std::make_shared<Uc1Show>())
    {
    }
    const std::string& id() const override { return id_; }
    const std::string& name() const        { return name_; }
    bool alive() const override            { return port_->alive(); }
    std::shared_ptr<const Uc1Show> show() const override
    {
        std::lock_guard<std::mutex> lk(mu_);
        return show_;
    }
    void setShow(std::shared_ptr<const Uc1Show> s)
    {
        std::lock_guard<std::mutex> lk(mu_);
        show_ = std::move(s);
    }

    // Device thread. Turns are folded per pot while the script is busy.
    void knob(std::uint8_t id, int steps) override;
    void button(std::uint8_t id, bool down) override;
    void leave() override;

  private:
    const std::string     id_, name_;
    std::shared_ptr<Port> port_;
    const Uc1Refs         refs_;
    mutable std::mutex    mu_;
    std::shared_ptr<const Uc1Show> show_;
    std::array<std::atomic<int>, 32>  steps_{};
    std::array<std::atomic<bool>, 32> queued_{};
};

// ── the UC1's overlay (plan 19, F1) ──────────────────────────────────────────
// The pots (ring and turns), the keys (lamp and presses), the meters, the three
// gain-reduction displays. The centre display stays with what is under it: a script
// that wants it shows a face.
struct Uc1OverShow {
    Uc1Show              s;
    std::array<bool, 32> knobOwn{};   // by knob id: knobs.<name> named
    std::array<bool, 32> keyOwn{};    // by button id: keys.<name> named
    bool meters = false, grBus = false, grComp = false, grGate = false;
};

class Uc1Overlay {
  public:
    Uc1Overlay(std::string id, int under, std::shared_ptr<Uc1Link> input)
        : id_(std::move(id)), under_(under), input_(std::move(input)), show_(std::make_shared<Uc1OverShow>())
    {
    }
    const std::string& id() const { return id_; }
    int  under() const            { return under_; }
    bool alive() const            { return input_->alive(); }
    Uc1Link& input() const        { return *input_; }
    std::shared_ptr<const Uc1OverShow> show() const
    {
        std::lock_guard<std::mutex> lk(mu_);
        return show_;
    }
    void setShow(std::shared_ptr<const Uc1OverShow> s)
    {
        std::lock_guard<std::mutex> lk(mu_);
        show_ = std::move(s);
    }

  private:
    const std::string              id_;
    const int                      under_;
    std::shared_ptr<Uc1Link>       input_;
    mutable std::mutex             mu_;
    std::shared_ptr<const Uc1OverShow> show_;
};

// ── actions ──────────────────────────────────────────────────────────────────

// One action of one extension (orc.actions.add). ORC registers it as the builtin
// builtinName() (ExtActions.cpp); a press posts `run`, the lamp reads `on`, which
// the extension's thread refreshes from `state` after each round of work.
struct ActionLink {
    std::string           extId, id, name;
    std::string           label;   // on a key, at most 12 characters; empty: the name, cut
    bool                  toggle = false;
    int                   runRef = 0, stateRef = 0;
    std::shared_ptr<Port> port;
    std::atomic<bool>     on{false};

    std::string builtinName() const { return actionBuiltin(extId, id); }
    static std::string actionBuiltin(const std::string& ext, const std::string& action)
    {
        return "ext:" + ext + ":" + action;
    }
};

// A press of the action (any thread): runs `run` on the extension's thread. A
// toggle without a `state` function switches its own lamp.
void fireAction(const std::shared_ptr<ActionLink>& a);

// ── what only the extensions ORC brings along get (plan section 15, LP10) ────

// ⇨ THE BANK KIND "OBS SCENES" ON THE TOTALMIX SOFT-KEY BANKS (Frank 29.10.2026:
// OBS is no mode, its scenes are a bank kind). The OBS extension fills eight keys
// (orc.bank.show) and gets the presses (orc.bank.on("press")); RmeSoftKeys asks
// through a hook ORC sets (main.cpp). Any thread.
constexpr int kBankKeys = 8;
struct BankKey {
    bool        present = false;   // false: the key is dark and does nothing
    std::string label;
    int         lamp = 0;          // 0 dark, 1 dim, 2 bright
};
class BankLink {
  public:
    explicit BankLink(std::shared_ptr<Port> port) : port_(std::move(port)) {}
    std::array<BankKey, kBankKeys> keys() const
    {
        std::lock_guard<std::mutex> lk(mu_);
        return keys_;
    }
    void setKeys(const std::array<BankKey, kBankKeys>& k)
    {
        std::lock_guard<std::mutex> lk(mu_);
        keys_ = k;
    }
    // A press of key `k` (0-based): the handlers get it from 1. False when the key
    // is dark or the extension is gone.
    bool press(int k) const;
    // The extension's side (its thread): handler refs of orc.bank.on("press").
    void addHandler(int ref)
    {
        std::lock_guard<std::mutex> lk(mu_);
        handlers_.push_back(ref);
    }

  private:
    std::shared_ptr<Port>          port_;
    mutable std::mutex             mu_;
    std::array<BankKey, kBankKeys> keys_{};
    std::vector<int>               handlers_;
};

// ⇨ THE VALUES REA-SIXTY READS AT THE HANDOVER (orc/OrcModes.h): one file per key
// in <supportDir>/modes, in Rea-Sixty's own format. orc.modes reaches them through
// here; ORC sets the store at start (main.cpp), a test its own map.
struct ModesStore {
    std::function<std::string(const std::string& key)>                     get;
    std::function<void(const std::string& key, const std::string& value)>  set;
};
void       setModesStore(ModesStore m);
ModesStore modesStore();
// The keys orc.modes may touch: Rea-Sixty's (modesettings::kImportKeys), the
// stands' positions by row (dynamount_state), and the positions by IP that ride
// beside them at the handover, out to REAPER and back from it.
bool modesKeyAllowed(const std::string& key);
constexpr const char* kPositionsOut = "dynamount_positions";
constexpr const char* kPositionsIn  = "dynamount_positions_in";

// ⇨ orc.modifiers() (plan 19, F5): the computer's modifier keys and the surfaces'
// Shift (a key bound to mod_shift). ORC sets the source at start (main.cpp); without
// one, everything reads false (a test, ext_sim, Rea-Sixty later). Any thread.
struct Modifiers {
    bool shift = false, cmd = false, ctrl = false, alt = false;   // the keyboard; cmd = the Windows key there
    bool surfaceShift = false;
};
void      setModifiersSource(std::function<Modifiers()> f);
Modifiers modifiers();

// ⇨ orc.daw (plan 19, F2/F3): ORC's DAW Bridge as the runtime sees it, plain text
// and numbers. ORC sets it at start (main.cpp, DawBridge.h slotsJson / slotJson /
// act / Bridge::sendExt); without it there is no DAW. Any thread.
struct DawAccess {
    std::function<std::string()>         slotsJson;   // every slot in short
    std::function<std::string(int slot)> slotJson;    // one, 0-based; "" when nothing is connected
    std::function<bool(const std::string& op, double a, double b, const std::string& s)> act;
    std::function<bool(int slot, const std::string& extId, const std::string& json)> send;
};
void      setDawAccess(DawAccess a);
DawAccess dawAccess();

// ⇨ orc.run (plan 19, F4): an ORC action by its name, both edges as a key gives
// them. ORC sets the runner at start (main.cpp, uf8::bindings::runBuiltin); none:
// nothing runs. Never the show actions: the way back is the user's. Any thread.
void setActionRunner(std::function<bool(const std::string& name, bool firing, bool pressed)> f);
bool runAction(const std::string& name, bool firing, bool pressed);

// What calls up an extension's face: ext_show:<id> switches the surface the key is
// on (every surface the extension has a face on, if it has none there),
// ext_show_all:<id> every surface the extension has a face on (LP11).
inline std::string showBuiltin(const std::string& ext)    { return "ext_show:" + ext; }
inline std::string showAllBuiltin(const std::string& ext) { return "ext_show_all:" + ext; }

// The surfaces as bits, for the manifest's "surfaces" and the show requests.
constexpr int kSurfaceUf8 = 1, kSurfaceUf1 = 2, kSurfaceUc1 = 4;
int surfaceBit(const std::string& name);   // "uf8" -> kSurfaceUf8, 0 unknown

// ⇨ A SHOW ACTION REACHES THE SURFACES THROUGH HERE (any thread in, loop threads
// out), as the DAW bridge's requestShow does. The latest request per surface wins.
void requestShow(const std::string& id, int surfaces);
bool takeShow(int surface, std::string& id);
// Which extension's face a surface shows ("" none), set by the surface's loop;
// lights the show actions' lamps.
void setShowing(int surface, const std::string& id);
bool isShowing(const std::string& id);
std::string showingOn(int surface);   // "" = TotalMix (or the DAW) shows

// The surface whose device thread this is, 0 when unknown (the main thread, a
// chain run later). Each surface sets it on its own input thread, so a builtin
// knows which surface's key fired it.
int  inputSurface();
void setInputSurface(int surface);

// ── the settings page (plan E, F2: only ORC's building blocks) ───────────────

enum class FieldType { Text, Number, Toggle, Choice, Address, Secret, Button, Status, Note, List, Colour };

// A choice's entry: what is stored and what the page shows.
struct Option {
    std::string value, label;
};

// ⇨ A LIST (stage 4, Hue and DynaMount): a fixed number of rows, each with the same
// columns. A cell is addressed as "<list>.<row>.<column>", rows from 1, and stored
// under that key like any other field; the column's Field says what it holds.
// Choice options set by the script (orc.settings.options) hold for a whole column,
// keyed "<list>.<column>".
struct Field {
    FieldType           type = FieldType::Text;
    std::string         key;
    std::string         label;
    std::string         hint;
    std::string         def;       // the default as JSON text, "" for none
    std::vector<Option> options;   // Choice (empty: the script fills them in)
    double              min = 0, max = 0;   // Number, max > min to check
    int                 runRef = 0;          // Button
    int                 rows = 0;            // List
    std::vector<Field>  columns;             // List
};

const char* fieldTypeName(FieldType t);
bool        fieldTypeFrom(const std::string& s, FieldType& out);
// A field the page writes and the script reads (not a button, status, note or a
// list, whose cells hold the values).
inline bool fieldHoldsValue(FieldType t)
{
    return t != FieldType::Button && t != FieldType::Status && t != FieldType::Note && t != FieldType::List;
}
// "slots.3.target" -> "slots", 3, "target". False for anything else.
bool splitCell(const std::string& key, std::string& list, int& row, std::string& column);
// The key a choice's options are kept under: "slots.3.target" -> "slots.target".
std::string optionsKey(const std::string& key);

// ⇨ THE PALETTE ORC'S PAGES PICK COLOURS FROM (Settings' swatches, 0xRRGGBB), for a
// colour field and orc.palette(). Set by ORC once at start; empty in a test.
void setPalette(std::vector<std::uint32_t> rgb);
std::vector<std::uint32_t> palette();

} // namespace orc::ext
