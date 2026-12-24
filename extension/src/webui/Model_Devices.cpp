// The Devices pane of the web settings window. Control for control the ImGui
// pane (SettingsScreen::drawDevices), with its conditions.
//
// ⇨ TWO DIFFERENCES, BOTH FROM THE MOCKUP FRANK APPROVED (23.12.2026): the
// surfaces stand together at the top of "Connected devices", the switches under
// them (the ImGui pane has "Second UF8" between the UF8 and the UC1); and the
// two brightness values are five named steps to pick, not a slider 0..4 with the
// name beside it.
#include "WebUiForm.h"

#include <cstdio>
#include <string>

bool        reasixty_settingsShowsDevice(int mask);
bool        reasixty_rmeAvailable();
bool        reasixty_uf8Connected();
bool        reasixty_uc1Connected();
bool        reasixty_uf1Connected();
bool        reasixty_uf8RightConnected();
const char* reasixty_uf8Serial();
const char* reasixty_uf8RightSerial();
const char* reasixty_uc1Serial();
const char* reasixty_uf1Serial();
bool        reasixty_uf8SecondUnit();
void        reasixty_setUf8SecondUnit(bool on);
void        reasixty_identifyUf8Unit(int unit);
void        reasixty_swapUf8Units();
void        reasixty_identifyUc1();
bool        reasixty_uf1TakeFromOrc();
void        reasixty_setUf1TakeFromOrc(bool on);
int         reasixty_devicesSeenMask();
bool        reasixty_showAbsentDeviceSettings();
void        reasixty_setShowAbsentDeviceSettings(bool on);
void        reasixty_forgetAbsentDevices();
int         reasixty_brightnessLevel();
void        reasixty_setBrightnessLevel(int level);
int         reasixty_scribbleBrightnessLevel();
void        reasixty_setScribbleBrightnessLevel(int level);
bool        reasixty_sleepEnabled();
void        reasixty_setSleepEnabled(bool on);
int         reasixty_sleepMinutes();
void        reasixty_setSleepMinutes(int minutes);
bool        reasixty_grAnyFx();
void        reasixty_setGrAnyFx(bool enabled);
bool        reasixty_grCombineUf8();
void        reasixty_setGrCombineUf8(bool on);
bool        reasixty_grCombineUc1();
void        reasixty_setGrCombineUc1(bool on);
int         reasixty_uf1BcGrLeds();
void        reasixty_setUf1BcGrLeds(int fullScaleDb);
int         reasixty_uf1BcGrSteps();
void        reasixty_setUf1BcGrSteps(int stepsPerLed);
double      reasixty_meterFall(int meterId);   // dB/s
void        reasixty_setMeterFall(int meterId, double v);
void        reasixty_copyMeter(int fromId, int toId);
bool        reasixty_shiftFineMode();
void        reasixty_setShiftFineMode(bool on);
bool        reasixty_jsfxGridFine();
void        reasixty_setJsfxGridFine(bool on);
double      reasixty_knobSpeedUf8();
void        reasixty_setKnobSpeedUf8(double v);
double      reasixty_fineFactorUf8();
void        reasixty_setFineFactorUf8(double v);
double      reasixty_knobSpeedUc1();
void        reasixty_setKnobSpeedUc1(double v);
double      reasixty_fineFactorUc1();
void        reasixty_setFineFactorUc1(double v);
double      reasixty_knobSpeedUf1();
void        reasixty_setKnobSpeedUf1(double v);
double      reasixty_fineFactorUf1();
void        reasixty_setFineFactorUf1(double v);
double      reasixty_notchZone();
void        reasixty_setNotchZone(double v);
double      reasixty_notchFineStep();
void        reasixty_setNotchFineStep(double v);
double      reasixty_notchHold();
void        reasixty_setNotchHold(double v);
int         reasixty_uc1CalCount(int section);
double      reasixty_uc1CalTickDb(int section, int idx);
double      reasixty_uc1CalGet(int section, int idx);
void        reasixty_uc1CalSet(int section, int idx, double newVal);
void        reasixty_uc1CalResetSection(int section);
int         reasixty_uc1CalActiveTest();
void        reasixty_uc1SetCalActiveTest(int enc);

namespace uf8::webui {

namespace {

// Same bit order as main.cpp's kSeenUf8/Uc1/Uf1 and the search index (SettingsRail.cpp).
constexpr int kDevUf8 = 0b001, kDevUc1 = 0b010, kDevUf1 = 0b100;
bool showsDev(int mask) { return reasixty_settingsShowsDevice(mask); }

void deviceLine(Form& f, const char* name, bool on, const char* serial)
{
    f.device(name, on, on ? "[connected]" : "[not connected]",
             (on && serial && *serial) ? std::string("SN ") + serial : std::string());
}

// A typed value as the ImGui pane's `field`: shown in `scale` times what is
// stored (the notch zone stores 0..0.05 and shows 0..5 %), kept inside [lo, hi].
void field(Form& f, const char* id, const char* label, double cur, double lo, double hi, double scale, int decimals,
           const char* unit, void (*setFn)(double))
{
    f.number(id, label, cur * scale, decimals,
             [=](double shown) {
                 double v = shown / scale;
                 if (v < lo) v = lo;
                 if (v > hi) v = hi;
                 setFn(v);
             },
             nullptr, unit);
}

// One block of the UC1 GR calibration. Tests: 0..5 = a BC tick, 100..104 = a CS tick.
void calSection(Form& f, const char* title, int section)
{
    f.heading(title);
    const int n          = reasixty_uc1CalCount(section);
    const int testActive = reasixty_uc1CalActiveTest();
    const int testBase   = (section == 0) ? 0 : 100;
    for (int i = 0; i < n; ++i) {
        const bool active = (testActive == testBase + i);
        const int  enc    = testBase + i;
        char tick[32], testId[32], inId[32];
        snprintf(tick, sizeof(tick), "%g dB", reasixty_uc1CalTickDb(section, i));
        snprintf(testId, sizeof(testId), "cal_test_%d_%d", section, i);
        snprintf(inId, sizeof(inId), "cal_in_%d_%d", section, i);
        f.text(tick, 0, false, 50);
        f.button(testId, active ? "Stop" : "Test", [=] { reasixty_uc1SetCalActiveTest(active ? -1 : enc); }, /*same*/ true);
        f.stepper(inId, "", reasixty_uc1CalGet(section, i), 0.1, 2, /*sign*/ true,
                  [=](double v) {
                      reasixty_uc1CalSet(section, i, v);
                      if (!active) reasixty_uc1SetCalActiveTest(enc);
                  },
                  "dB", /*same*/ true);
    }
    char resetId[32], stopId[32];
    snprintf(resetId, sizeof(resetId), "cal_reset_%d", section);
    snprintf(stopId, sizeof(stopId), "cal_stop_%d", section);
    f.button(resetId, "Reset all", [=] { reasixty_uc1CalResetSection(section); });
    const bool sectionTestActive = (section == 0 && testActive >= 0 && testActive < 6)
                                || (section == 1 && testActive >= 100 && testActive < 105);
    if (sectionTestActive) f.button(stopId, "Stop test", [] { reasixty_uc1SetCalActiveTest(-1); }, /*same*/ true);
}

void describe(Form& f)
{
    f.section("Connected devices");
    const bool uf8On = reasixty_uf8Connected();
    const bool uc1On = reasixty_uc1Connected();
    const bool uf1On = reasixty_uf1Connected();

    // One or two UF8s. With "Second UF8" off this is the one line it always was.
    // On: the left unit is "UF8 L", the right one "UF8 R", each with its own
    // Identify (that unit pulses), and Swap once both are there.
    const bool uf8ROn = reasixty_uf8RightConnected();
    const bool second = showsDev(kDevUf8) && reasixty_uf8SecondUnit();
    deviceLine(f, second ? "UF8 L" : "UF8", uf8On, reasixty_uf8Serial());
    if (uf8On) f.button("id_uf8", "Identify", [] { reasixty_identifyUf8Unit(0); }, /*same*/ true);
    if (second) {
        deviceLine(f, "UF8 R", uf8ROn, reasixty_uf8RightSerial());
        if (uf8ROn) {
            f.button("id_uf8r", "Identify", [] { reasixty_identifyUf8Unit(1); }, /*same*/ true);
            f.button("swap_uf8", "Swap", [] { reasixty_swapUf8Units(); }, /*same*/ true,
                     "Swaps which UF8 is left and which is right.");
        }
    }
    deviceLine(f, "UC1", uc1On, reasixty_uc1Serial());
    if (uc1On) f.button("id_uc1", "Identify", [] { reasixty_identifyUc1(); }, /*same*/ true);
    deviceLine(f, "UF1", uf1On, reasixty_uf1Serial());

    if (showsDev(kDevUf8))
        f.toggle("second", "Second UF8", reasixty_uf8SecondUnit(), [](bool v) { reasixty_setUf8SecondUnit(v); },
                 "A second UF8 to the right of the first: one surface of "
                 "16 strips. Off: Rea-Sixty uses one UF8 and does not look "
                 "for another.");
#if defined(__APPLE__) || defined(_WIN32)
    // ORC, the standalone, may hold the UF1 when REAPER starts. Only where ORC
    // is set up.
    if (reasixty_rmeAvailable())
        f.toggle("takeuf1", "Take the UF1 over from ORC", reasixty_uf1TakeFromOrc(),
                 [](bool v) { reasixty_setUf1TakeFromOrc(v); },
                 "If ORC holds the UF1, REAPER asks for it and ORC lets go. "
                 "ORC takes it back when REAPER quits.");
#endif
    // Settings for surfaces this machine has never had are hidden by default.
    // The way out only shows when it would change something.
    const int seenMask = reasixty_devicesSeenMask();
    if (seenMask != (kDevUf8 | kDevUc1 | kDevUf1))
        f.toggle("absent", "Show settings for devices you don't have", reasixty_showAbsentDeviceSettings(),
                 [](bool v) { reasixty_setShowAbsentDeviceSettings(v); });
    // Offered only when the inventory holds something that is not here.
    {
        const int liveMask = (uf8On ? kDevUf8 : 0) | (uc1On ? kDevUc1 : 0) | (uf1On ? kDevUf1 : 0);
        if ((seenMask & ~liveMask) != 0)
            f.button("forget", "Forget devices that aren't connected", [] { reasixty_forgetAbsentDevices(); });
    }

    f.section("Brightness");
    // Five steps, as SSL's. LEDs: buttons, V-Pot rings, UC1 LEDs. LCDs: the
    // scribble strips and the UC1's displays.
    f.radio("led", "LEDs", reasixty_brightnessLevel(), {"Dark", "Dim", "Half", "Bright", "Full"},
            [](int v) { reasixty_setBrightnessLevel(v); });
    f.radio("lcd", "LCDs", reasixty_scribbleBrightnessLevel(), {"Dark", "Dim", "Half", "Bright", "Full"},
            [](int v) { reasixty_setScribbleBrightnessLevel(v); });

    f.section("Sleep");
    const bool sleepOn = reasixty_sleepEnabled();
    f.toggle("sleep", "Sleep the surfaces when idle", sleepOn, [](bool v) { reasixty_setSleepEnabled(v); });
    if (sleepOn)
        f.slider("sleepmin", "After", reasixty_sleepMinutes(), 1, 99, 0,
                 [](double v) { reasixty_setSleepMinutes(static_cast<int>(v)); },
                 "Playing or recording counts as activity. Any key, fader or knob\n"
                 "wakes them, and that first touch only wakes.",
                 0, "min");

    f.section("Metering");
    f.combo("grsrc", "GR meter source", reasixty_grAnyFx() ? 1 : 0,
            {{"Only Show Channel Strip GR"}, {"Show any GR Data"}}, [](int v) { reasixty_setGrAnyFx(v == 1); });
    // Which plug-ins count is the list above; whether they are summed is these.
    if (showsDev(kDevUf8))
        f.toggle("cuf8", "Combine GR across plug-ins (UF8 strips)", reasixty_grCombineUf8(),
                 [](bool v) { reasixty_setGrCombineUf8(v); });
    if (showsDev(kDevUc1))
        f.toggle("cuc1", "Combine GR across plug-ins (UC1 Comp)", reasixty_grCombineUc1(),
                 [](bool v) { reasixty_setGrCombineUc1(v); });

    // UF1: the four display soft-key LEDs as a Bus-Compressor GR meter. The
    // preset sets range and resolution together; the two below stay free, and
    // the preset reads "Custom" when they match none.
    if (showsDev(kDevUf1)) {
        struct BcGrPreset {
            const char* label;
            int         fullDb;
            int         steps;
        };
        static const BcGrPreset kBcGrPresets[] = {
            {"Off", 0, 2},
            {"Fine \xE2\x80\x94 4 dB, 16 steps", 4, 4},
            {"Bus \xE2\x80\x94 8 dB, 16 steps", 8, 4},
            {"Calm \xE2\x80\x94 8 dB, 8 steps", 8, 2},
            {"Wide \xE2\x80\x94 12 dB, 16 steps", 12, 4},
            {"SSL VU \xE2\x80\x94 20 dB, 16 steps", 20, 4},
        };
        constexpr int kNBcGrPresets = static_cast<int>(sizeof(kBcGrPresets) / sizeof(kBcGrPresets[0]));
        const int fullDb = reasixty_uf1BcGrLeds();
        const int steps  = reasixty_uf1BcGrSteps();
        int cur = -1;
        for (int i = 0; i < kNBcGrPresets; ++i)
            if (kBcGrPresets[i].fullDb == fullDb && (fullDb == 0 || kBcGrPresets[i].steps == steps)) {
                cur = i;
                break;
            }
        std::vector<Form::Option> presets;
        for (const BcGrPreset& p : kBcGrPresets) presets.push_back({p.label});
        // Shown when the two below match no preset; not to pick.
        if (cur < 0) {
            presets.push_back({"Custom", /*off*/ true});
            cur = kNBcGrPresets;
        }
        f.combo("bcgr", "UF1 soft-key LEDs = BC gain reduction", cur, presets, [](int v) {
            reasixty_setUf1BcGrLeds(kBcGrPresets[v].fullDb);
            reasixty_setUf1BcGrSteps(kBcGrPresets[v].steps);
        });

        if (fullDb > 0) {
            static const int kFullDbs[4] = {4, 8, 12, 20};
            int fi = 1;
            for (int i = 0; i < 4; ++i)
                if (kFullDbs[i] == fullDb) fi = i;
            f.combo("bcgrfull", "Full scale", fi, {{"4 dB"}, {"8 dB"}, {"12 dB"}, {"20 dB"}},
                    [](int v) { reasixty_setUf1BcGrLeds(kFullDbs[v]); }, nullptr, 1);
            // The colour ramp: 2 = green, red; 4 adds yellow and orange between.
            f.combo("bcgrsteps", "Steps per LED", steps >= 4 ? 1 : 0,
                    {{"2 \xE2\x80\x94 green, red"}, {"4 \xE2\x80\x94 green to red"}},
                    [](int v) { reasixty_setUf1BcGrSteps(v == 1 ? 4 : 2); }, nullptr, 1);
            char res[64];
            snprintf(res, sizeof(res), "%.2f dB per step", static_cast<double>(fullDb) / (4.0 * (steps >= 4 ? 4 : 2)));
            f.note(res, 1);
        }
    }

    // Peak-meter fall rate, per meter (dB/s). 26.5 is REAPER's own.
    if (showsDev(kDevUc1)) {
        f.stepper("mf0", "UC1 Input", reasixty_meterFall(0), 1.0, 1, false, [](double v) { reasixty_setMeterFall(0, v); },
                  "dB/s");
        f.stepper("mf1", "UC1 Output", reasixty_meterFall(1), 1.0, 1, false, [](double v) { reasixty_setMeterFall(1, v); },
                  "dB/s");
    }
    if (showsDev(kDevUf8))
        f.stepper("mf2", "UF8 Strips", reasixty_meterFall(2), 1.0, 1, false, [](double v) { reasixty_setMeterFall(2, v); },
                  "dB/s");
    if (showsDev(kDevUc1)) {
        f.button("mfcopy", "Copy Input to Output", [] { reasixty_copyMeter(0, 1); });
        f.text("match both UC1 meters", 0, /*same*/ true);
    }

    f.section("V-Pot / encoder feel");
    f.toggle("shiftfine", "Shift activates Fine mode (V-Pots / encoders, not faders)", reasixty_shiftFineMode(),
             [](bool v) { reasixty_setShiftFineMode(v); });
    f.toggle("jsfxgrid", "Fine mode steps JSFX sliders by their native increment", reasixty_jsfxGridFine(),
             [](bool v) { reasixty_setJsfxGridFine(v); });
    // Speed scales every rotation (1.00 = default feel); the Fine factor is how
    // much it shrinks while Fine is on. Per surface. Faders are not touched.
    if (showsDev(kDevUf8)) {
        field(f, "spd_uf8", "UF8 V-Pot speed", reasixty_knobSpeedUf8(), 0.01, 2.0, 1.0, 2, "x", reasixty_setKnobSpeedUf8);
        field(f, "fine_uf8", "UF8 Fine factor", reasixty_fineFactorUf8(), 0.05, 0.50, 1.0, 2, "x", reasixty_setFineFactorUf8);
    }
    if (showsDev(kDevUc1)) {
        field(f, "spd_uc1", "UC1 encoder speed", reasixty_knobSpeedUc1(), 0.01, 2.0, 1.0, 2, "x", reasixty_setKnobSpeedUc1);
        field(f, "fine_uc1", "UC1 Fine factor", reasixty_fineFactorUc1(), 0.05, 0.50, 1.0, 2, "x", reasixty_setFineFactorUc1);
    }
    if (showsDev(kDevUf1)) {
        field(f, "spd_uf1", "UF1 V-Pot speed", reasixty_knobSpeedUf1(), 0.01, 2.0, 1.0, 2, "x", reasixty_setKnobSpeedUf1);
        field(f, "fine_uf1", "UF1 Fine factor", reasixty_fineFactorUf1(), 0.05, 0.50, 1.0, 2, "x", reasixty_setFineFactorUf1);
    }
    // Stored as a fraction (0..0.05, 0..0.10), shown in per cent.
    field(f, "notchzone", "Virtual notch zone", reasixty_notchZone(), 0.0, 0.05, 100.0, 1, "%", reasixty_setNotchZone);
    field(f, "notchfine", "Notch fine step", reasixty_notchFineStep(), 0.1, 1.0, 1.0, 2, "x", reasixty_setNotchFineStep);
    field(f, "notchhold", "Notch hold", reasixty_notchHold(), 0.0, 0.10, 100.0, 1, "%", reasixty_setNotchHold);

    // The last section, and the UC1's alone.
    if (!showsDev(kDevUc1)) return;
    f.section("UC1 GR calibration",
              "Hardware trim: per-tick offsets that nudge the UC1 to match its\n"
              "printed scale. Same workflow as SSL 360's BC VU calibration tool.\n"
              "\n"
              "Click \"Test\" on a row, then \xc2\xb1 until the UC1 lines up with\n"
              "the marking. Auto-saved. Stop test to resume normal GR.");
    calSection(f, "BC VU meter (0/4/8/12/16/20 dB)", 0);
    calSection(f, "CS DYN GR LEDs (3/6/10/14/20 dB)", 1);
}

} // namespace

UF8_WEBUI_FORM_MODEL(kDevicesModel, "devices", describe)

} // namespace uf8::webui
