#include "PluginMap.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>          // std::floor — libstdc++/MSVC don't pull it in transitively
#include <string>
#include <vector>

#include "reaper_plugin_functions.h"
#include "UserPluginCatalog.h"
#include "SslCoreImpersonator.h"   // sslcore::fingerprintIds — one id list, shared
#include <cstring>
#include <cstdlib>

namespace uf8 {
namespace {

// ----- SSL 360 Link virtual channel-strip layout -----------------------------
//
// linkIdx / id / name / legend columns come from the "SSL 360 Link" VST3
// wrapper plugin, whose own VST3 param indices are the authoritative
// virtual-strip reference (and match every .factory XML in
// /Library/Application Support/SSL/SSLPlugins/SSL360Link/).
//
// Per-plugin tables below differ only in `vst3Param` / `inverted` — the
// metadata is duplicated rather than indirected, because the tables are
// tiny and the readability is worth it.
//
// Ordering of slots in each table is also the *page order* for that
// plugin: strip[s] renders slots[pageIdx] from the plugin on track[s].
// Pick an order that makes sense hands-on: essentials first, then EQ,
// then dynamics.

// linkIdx convention:
//   0..46  — SSL 360 Link's own VST3 param indices (authoritative virtual
//            strip). See docs/ssl-native-params/VST3__SSL_360_Link_(SSL).md.
//  100+    — extension-defined synthetic IDs for params NOT in SSL 360 Link
//            (External S/C, routing toggles, Legacy Cut/Solo, Width Mode,
//            Auto Make-up, etc.). Must stay stable across plug-in tables so
//            cross-plugin focused-param chase keeps working.
// Native SSL Channel Strip 2 (VST3: "SSL Native Channel Strip 2 (SSL)")
constexpr LinkSlot kCs2Slots[] = {
    {  0, "Bypass",             "Bypass",           "BYP",    0,  false },
    // FaderLevel (the strip's internal fader, = UC1 Out Gain knob + UF8 motor
    // fader in SSL Strip Mode). Built-in variants expose it at a hardcoded vst3
    // index (NOT via the SSL 360 Link slot) — present here so the value READOUT
    // resolves on both surfaces (findSlotByLinkIdx / slotIdxForVst3Param).
    // Frank 2026-06-24.
    {  1, "FaderLevel",         "Fader Level",      "FDR",   38,  false },
    {  4, "InputTrim",          "Input Trim",       "IN",     2,  false },
    {  7, "HighPassFreq",       "HPF",              "HPF",    5,  false, 0.0 },
    {  6, "LowPassFreq",        "LPF",              "LPF",    4,  false, 1.0 },
    { 15, "EqIn",               "EQ In",            "EQ",     6,  false },
    { 22, "DynamicsIn",         "Dynamics In",      "DYN",   20,  false },
    { 37, "OutputTrim",         "Out Trim",         "OUT",   39,  false },
    { 36, "Listen",             "S/C Listen",       "LST",   37,  false },
    // EQ HF
    { 10, "HighEqFreq",         "HF Freq",          "FREQ",  18,  false },
    {  9, "HighEqGain",         "HF Gain",          "GAIN",  19,  false },
    {  8, "HighEqBell",         "HF Type",          "BELL",  17,  false },
    // EQ HMF
    { 12, "HighMidEqFreq",      "HMF Freq",         "FREQ",  14,  false },
    { 11, "HighMidEqGain",      "HMF Gain",         "GAIN",  15,  false },
    { 13, "HighMidEqQ",         "HMF Q",            "Q",     16,  false },
    // EQ Type
    { 14, "EqType",             "EQ Type",          "TYPE",   7,  false },
    // EQ LMF
    { 17, "LowMidEqFreq",       "LMF Freq",         "FREQ",  11,  false },
    { 16, "LowMidEqGain",       "LMF Gain",         "GAIN",  12,  false },
    { 18, "LowMidEqQ",          "LMF Q",            "Q",     13,  false },
    // EQ LF
    { 19, "LowEqFreq",          "LF Freq",          "FREQ",   9,  false },
    { 20, "LowEqGain",          "LF Gain",          "GAIN",  10,  false },
    { 21, "LowEqBell",          "LF Type",          "BELL",   8,  false },
    // Compressor
    { 27, "CompThreshold",      "Comp Thr",   "THR",   24,  false, 1.0 },
    { 26, "CompRatio",          "Comp Ratio",       "RATIO", 23,  false },
    { 28, "CompRelease",        "Comp Rel",     "REL",   25,  false },
    { 24, "CompFastAttack",     "Comp F.Atk",    "F.ATK", 22,  false },
    { 25, "CompPeak",           "Comp Peak",        "PEAK",  21,  false },
    { 23, "CompMix",            "Comp Mix",         "MIX",   26,  false, 1.0 },
    // Gate
    { 30, "GateThreshold",      "Gate Thr",   "THR",   30,  false },
    { 29, "GateRange",          "Gate Range",       "RNG",   31,  false },
    { 31, "GateRelease",        "Gate Rel",     "REL",   32,  false },
    { 32, "GateHold",           "Gate Hold",        "HOLD",  29,  false },
    { 34, "GateAttack",         "Gate F.Atk",    "F.ATK", 28,  false },
    { 33, "GateExpander",       "Gate/Exp",    "G/E",   27,  false },
    // Routing / topology
    { ext::ExternalSC,     "ExternalSC",     "External S/C",   "EXT",    1,  false },
    {  5, "Phase",                            "Polarity",       "POL",    3,  false },
    { ext::FiltersIn,      "FiltersIn",      "Filters In",     "FILT",  46,  false },
    { ext::FiltersToInput, "FiltersToInput", "Filt To In",   "F-IN",  33,  false },
    { ext::FiltersToSC,    "FiltersToSC",    "Filt To S/C",  "F-SC",  35,  false },
    { ext::EqToSC,         "EqToSC",         "EQ To S/C",      "EQ-SC", 36,  false },
    { ext::DynamicsPreEq,  "DynamicsPreEq",  "Dyn Pre-EQ",     "D-EQ",  34,  false },
    // Compressor extension
    { ext::AutoMakeup,     "AutoMakeup",     "Auto Mkp",   "A.MU",  49,  false },
    { ext::AutoMakeupOff,  "AutoMakeupOff",  "A.M-up Off",     "A.MO",  50,  false },
    // Output stage
    {  2, "Width",                            "Width",          "WID",   40,  false },
    { ext::WidthMode,      "WidthMode",      "Width Mode",     "W.MOD", 47,  false },
    { ext::WidthFreq,      "WidthFreq",      "Width Freq",     "W.FRQ", 48,  false, 0.0 },
    {  3, "Pan",                              "Pan",            "PAN",   41,  false },
    { 46, "GroupSense",                       "GroupSense",     "GRP",   45,  false },
};

// 4K E — shares all CS-family slots except CompPeak; adds EQ Colour in
// place of EQ Type. VST3 param indices from docs/ssl-native-params.
constexpr LinkSlot k4kESlots[] = {
    {  0, "Bypass",             "Bypass",           "BYP",    0,  false },
    {  1, "FaderLevel",         "Fader Level",      "FDR",    6,  false },  // see CS 2 note
    {  4, "InputTrim",          "Input Trim",       "IN",     2,  false },
    {  7, "HighPassFreq",       "HPF",              "HPF",   14,  false, 0.0 },
    {  6, "LowPassFreq",        "LPF",              "LPF",   15,  false, 1.0 },
    { 15, "EqIn",               "EQ In",            "EQ",    18,  false },
    { 22, "DynamicsIn",         "Dynamics In",      "DYN",   33,  false },
    { 37, "OutputTrim",         "Out Trim",         "OUT",    8,  false },
    { 36, "Listen",             "S/C Listen",       "LST",   47,  false },
    { 10, "HighEqFreq",         "HF Freq",          "FREQ",  30,  false },
    {  9, "HighEqGain",         "HF Gain",          "GAIN",  31,  false },
    {  8, "HighEqBell",         "HF Type",          "BELL",  32,  false },
    { 12, "HighMidEqFreq",      "HMF Freq",         "FREQ",  27,  false },
    { 11, "HighMidEqGain",      "HMF Gain",         "GAIN",  28,  false },
    { 13, "HighMidEqQ",         "HMF Q",            "Q",     29,  false },
    { 14, "EqType",             "EQ Colour",        "COL",   19,  false },
    { 17, "LowMidEqFreq",       "LMF Freq",         "FREQ",  24,  false },
    { 16, "LowMidEqGain",       "LMF Gain",         "GAIN",  25,  false },
    { 18, "LowMidEqQ",          "LMF Q",            "Q",     26,  false },
    { 19, "LowEqFreq",          "LF Freq",          "FREQ",  21,  false },
    { 20, "LowEqGain",          "LF Gain",          "GAIN",  22,  false },
    { 21, "LowEqBell",          "LF Type",          "BELL",  23,  false },
    { 27, "CompThreshold",      "Comp Thr",   "THR",   36,  false, 1.0 },
    { 26, "CompRatio",          "Comp Ratio",       "RATIO", 35,  false },
    { 28, "CompRelease",        "Comp Rel",     "REL",   37,  false },
    { 24, "CompFastAttack",     "Comp F.Atk",    "F.ATK", 39,  false },
    { 23, "CompMix",            "Comp Mix",         "MIX",   38,  false, 1.0 },
    { 30, "GateThreshold",      "Gate Thr",   "THR",   43,  false },
    { 29, "GateRange",          "Gate Range",       "RNG",   42,  false },
    { 31, "GateRelease",        "Gate Rel",     "REL",   44,  false },
    { 34, "GateAttack",         "Gate F.Atk",    "F.ATK", 45,  false },
    { 33, "GateExpander",       "Gate/Exp",    "G/E",   46,  false },
    // Routing / topology
    { ext::ExternalSC,     "ExternalSC",     "External S/C",   "EXT",    1,  false },
    {  5, "Phase",                            "Polarity",       "POL",    5,  false },
    { ext::FiltersIn,      "FiltersIn",      "Filters In",     "FILT",  13,  false },
    { ext::FiltersToInput, "FiltersToInput", "Filt To In",   "F-IN",  16,  false },
    { ext::FiltersToSC,    "FiltersToSC",    "Filt To S/C",  "F-SC",  17,  false },
    { ext::EqToSC,         "EqToSC",         "EQ To S/C",      "EQ-SC", 20,  false },
    { ext::DynamicsPreEq,  "DynamicsPreEq",  "Dyn Pre-EQ",     "D-EQ",  34,  false },
    // Compressor extension
    { ext::AutoMakeup,     "AutoMakeup",     "Auto Mkp",   "A.MU",  40,  false },
    { ext::AutoMakeupOff,  "AutoMakeupOff",  "A.M-up Off",     "A.MO",  41,  false },
    // Preamp section
    { ext::Pre,            "Pre",            "Pre",            "PRE",    3,  false },
    { ext::MicDrive,       "MicDrive",       "Mic / Drive",    "MIC",    4,  false, 0.0 },
    // Output stage
    {  2, "Width",                            "Width",          "WID",    9,  false },
    { ext::WidthMode,      "WidthMode",      "Width Mode",     "W.MOD", 10,  false },
    { ext::WidthFreq,      "WidthFreq",      "Width Freq",     "W.FRQ", 11,  false, 0.0 },
    {  3, "Pan",                              "Pan",            "PAN",   12,  false },
    // Misc (no Legacy Cut/Solo/SoloSafe on 4K E)
    { 46, "GroupSense",                       "GroupSense",     "GRP",   48,  false },
};

// 4K B — no EQ Type toggle, no Fast-Attack / Gate-Hold / Gate-Attack /
// Comp-Peak (simpler 4000-series B-feature set).
constexpr LinkSlot k4kBSlots[] = {
    {  0, "Bypass",             "Bypass",           "BYP",    0,  false },
    {  1, "FaderLevel",         "Fader Level",      "FDR",    6,  false },  // see CS 2 note
    {  4, "InputTrim",          "Input Trim",       "IN",     2,  false },
    {  7, "HighPassFreq",       "HPF",              "HPF",   10,  false, 0.0 },
    {  6, "LowPassFreq",        "LPF",              "LPF",   11,  false, 1.0 },
    { 15, "EqIn",               "EQ In",            "EQ",    14,  false },
    { 22, "DynamicsIn",         "Dynamics In",      "DYN",   28,  false },
    { 37, "OutputTrim",         "Out Trim",         "OUT",    7,  false },
    { 36, "Listen",             "S/C Listen",       "LST",   41,  false },
    { 10, "HighEqFreq",         "HF Freq",          "FREQ",  25,  false },
    {  9, "HighEqGain",         "HF Gain",          "GAIN",  26,  false },
    {  8, "HighEqBell",         "HF Type",          "BELL",  27,  false },
    { 12, "HighMidEqFreq",      "HMF Freq",         "FREQ",  22,  false },
    { 11, "HighMidEqGain",      "HMF Gain",         "GAIN",  23,  false },
    { 13, "HighMidEqQ",         "HMF Q",            "Q",     24,  false },
    { 17, "LowMidEqFreq",       "LMF Freq",         "FREQ",  19,  false },
    { 16, "LowMidEqGain",       "LMF Gain",         "GAIN",  20,  false },
    { 18, "LowMidEqQ",          "LMF Q",            "Q",     21,  false },
    { 19, "LowEqFreq",          "LF Freq",          "FREQ",  16,  false },
    { 20, "LowEqGain",          "LF Gain",          "GAIN",  17,  false },
    { 21, "LowEqBell",          "LF Type",          "BELL",  18,  false },
    { 27, "CompThreshold",      "Comp Thr",   "THR",   31,  false, 1.0 },
    { 26, "CompRatio",          "Comp Ratio",       "RATIO", 30,  false },
    { 28, "CompRelease",        "Comp Rel",     "REL",   32,  false },
    { 23, "CompMix",            "Comp Mix",         "MIX",   33,  false, 1.0 },
    { 30, "GateThreshold",      "Gate Thr",   "THR",   35,  false },
    { 29, "GateRange",          "Gate Range",       "RNG",   34,  false },
    { 31, "GateRelease",        "Gate Rel",     "REL",   36,  false },
    { 33, "GateExpander",       "Gate/Exp",    "G/E",   37,  false },
    // Routing / topology
    { ext::ExternalSC,     "ExternalSC",     "External S/C",   "EXT",    1,  false },
    {  5, "Phase",                            "Polarity",       "POL",    5,  false },
    { ext::FiltersIn,      "FiltersIn",      "Filters In",     "FILT",  44,  false },
    { ext::FiltersToInput, "FiltersToInput", "Filt To In",   "F-IN",  12,  false },
    { ext::FiltersToSC,    "FiltersToSC",    "Filt To S/C",  "F-SC",  13,  false },
    { ext::EqToSC,         "EqToSC",         "EQ To S/C",      "EQ-SC", 15,  false },
    { ext::DynamicsPreEq,  "DynamicsPreEq",  "Dyn Pre-EQ",     "D-EQ",  29,  false },
    // Compressor extension
    { ext::AutoMakeup,     "AutoMakeup",     "Auto Mkp",   "A.MU",  47,  false },
    { ext::AutoMakeupOff,  "AutoMakeupOff",  "A.M-up Off",     "A.MO",  48,  false },
    // Preamp section (4K B-style)
    { ext::Pre,            "Pre",            "Pre",            "PRE",    3,  false },
    { ext::MicDrive,       "MicDrive",       "Mic / Drive",    "MIC",    4,  false, 0.0 },
    // Output stage
    {  2, "Width",                            "Width",          "WID",    8,  false },
    { ext::WidthMode,      "WidthMode",      "Width Mode",     "W.MOD", 45,  false },
    { ext::WidthFreq,      "WidthFreq",      "Width Freq",     "W.FRQ", 46,  false, 0.0 },
    {  3, "Pan",                              "Pan",            "PAN",    9,  false },
    { 46, "GroupSense",                       "GroupSense",     "GRP",   42,  false },
};

// Harrison 32Classic Channel Strip v2 — Rea-Sixty factory strip since
// 2026-09-11 (Frank: "die harrison 32c als ssl factory strip reinnehmen wie
// 4ke, 4kb"). VST3 indices from docs/ssl-native-params/
// VST3__Harrison_32Classic_Channel_Strip_(Harrison_Audio).md (68 params); the
// section layout SSL 360 2.1.12 gives it on the UF1/UC1 is in cap134/cap137.
// No LMF/HMF Q (proportional-Q EQ), no Fast Attack toggles (continuous
// Attack instead), Gate "Range" is the 32C's Gate Depth, S/C Listen is the
// compressor's. "Mic" on SSL's home page is read as the Saturator Drive: the
// only other input-stage dB param besides In Trim, which has its own V-Pot.
constexpr LinkSlot k32cSlots[] = {
    {  0, "Bypass",             "Bypass",           "BYP",   50,  false },
    {  1, "FaderLevel",         "Fader Level",      "FDR",   58,  false },
    {  4, "InputTrim",          "Input Trim",       "IN",     7,  false },
    {  7, "HighPassFreq",       "HPF",              "HPF",   46,  false, 0.0 },
    {  6, "LowPassFreq",        "LPF",              "LPF",   47,  false, 1.0 },
    { 15, "EqIn",               "EQ Bands In",      "EQ",    48,  false },
    { 22, "DynamicsIn",         "Dynamics In",      "DYN",   52,  false },
    { 37, "OutputTrim",         "Out Trim",         "OUT",    8,  false },
    { 36, "Listen",             "Comp SC Listen",   "LST",   57,  false },
    { 10, "HighEqFreq",         "Hi Freq",          "FREQ",  36,  false },
    {  9, "HighEqGain",         "Hi Gain",          "GAIN",  37,  false },
    {  8, "HighEqBell",         "Hi Bell",          "BELL",  44,  false },
    { 12, "HighMidEqFreq",      "Hi-Mid Freq",      "FREQ",  38,  false },
    { 11, "HighMidEqGain",      "Hi-Mid Gain",      "GAIN",  39,  false },
    { 17, "LowMidEqFreq",       "Low-Mid Freq",     "FREQ",  40,  false },
    { 16, "LowMidEqGain",       "Low-Mid Gain",     "GAIN",  41,  false },
    { 19, "LowEqFreq",          "Low Freq",         "FREQ",  42,  false },
    { 20, "LowEqGain",          "Low Gain",         "GAIN",  43,  false },
    { 21, "LowEqBell",          "Low Bell",         "BELL",  45,  false },
    { 27, "CompThreshold",      "Comp Thr",         "THR",   26,  false },
    { 26, "CompRatio",          "Comp Ratio",       "RATIO", 27,  false },
    { 28, "CompRelease",        "Comp Rel",         "REL",   29,  false },
    { 23, "CompMix",            "Comp Mix",         "MIX",   55,  false, 1.0 },
    { 30, "GateThreshold",      "Gate Thr",         "THR",   12,  false },
    { 29, "GateRange",          "Gate Depth",       "RNG",   13,  false },
    { 31, "GateRelease",        "Gate Rel",         "REL",   15,  false },
    { 32, "GateHold",           "Gate Hold",        "HOLD",  17,  false },
    { 34, "GateAttack",         "Gate Attack",      "ATK",   14,  false },
    { 33, "GateExpander",       "Gate/Exp",         "G/E",   20,  false },
    // 32C-only sections
    { ext::CompAttack,       "CompAttack",       "Comp Attack",     "ATK",   28,  false },
    { ext::CompMakeup,       "CompMakeup",       "Comp Makeup",     "MAKE",  32,  false, 0.0 },
    { ext::CompEmphasisFreq, "CompEmphasisFreq", "Comp Emph Freq",  "CEFQ",  30,  false },
    { ext::CompEmphasisIn,   "CompEmphasisIn",   "Comp Emph In",    "CEIN",  31,  false },
    { ext::GateScFilterFreq, "GateScFilterFreq", "Gate S/C Freq",   "GSFQ",  21,  false },
    { ext::GateScFilterIn,   "GateScFilterIn",   "Gate S/C Filt",   "GSFT",  22,  false },
    { ext::GateScListen,     "GateScListen",     "Gate S/C Lstn",   "GLST",  23,  false },
    { ext::GateHysteresis,   "GateHysteresis",   "Gate Hyst",       "HYST",  16,  false },
    { ext::GateExpRatio,     "GateExpRatio",     "Exp Ratio",       "XRAT",  18,  false },
    { ext::GateExpKnee,      "GateExpKnee",      "Exp Knee",        "XKNE",  19,  false },
    { ext::HqParam,          "HQ",               "HQ",              "HQ",    63,  false },
    // Routing / topology
    {  5, "Phase",                            "Polarity",       "POL",    6,  false },
    { ext::FiltersIn,      "FiltersIn",      "EQ Filters In",  "FILT",  49,  false },
    // Compressor extension
    { ext::AutoMakeup,     "AutoMakeup",     "Auto Mkp",       "A.MU",  56,  false },
    // Preamp section — see the note above on "Mic"
    { ext::MicDrive,       "MicDrive",       "Saturator Drive","DRV",   11,  false, 0.5 },
    // Output stage
    {  2, "Width",                            "Width",          "WID",   59,  false },
    { ext::WidthMode,      "WidthMode",      "Width Mode",     "W.MOD", 60,  false },
    { ext::WidthFreq,      "WidthFreq",      "Width Freq",     "W.FRQ", 61,  false, 0.0 },
    {  3, "Pan",                              "Pan",            "PAN",   62,  false },
    { 46, "GroupSense",                       "GroupSense",     "GRP",   64,  false },
};

// 4K G — full-featured G-series strip.
constexpr LinkSlot k4kGSlots[] = {
    {  0, "Bypass",             "Bypass",           "BYP",    0,  false },
    {  1, "FaderLevel",         "Fader Level",      "FDR",   12,  false },  // see CS 2 note
    {  4, "InputTrim",          "Input Trim",       "IN",     6,  false },
    {  7, "HighPassFreq",       "HPF",              "HPF",   20,  false, 0.0 },
    {  6, "LowPassFreq",        "LPF",              "LPF",   21,  false, 1.0 },
    { 15, "EqIn",               "EQ In",            "EQ",    22,  false },
    { 22, "DynamicsIn",         "Dynamics In",      "DYN",   38,  false },
    { 37, "OutputTrim",         "Out Trim",         "OUT",   14,  false },
    { 36, "Listen",             "S/C Listen",       "LST",   51,  false },
    { 10, "HighEqFreq",         "HF Freq",          "FREQ",  35,  false },
    {  9, "HighEqGain",         "HF Gain",          "GAIN",  36,  false },
    {  8, "HighEqBell",         "HF Type",          "BELL",  37,  false },
    { 12, "HighMidEqFreq",      "HMF Freq",         "FREQ",  32,  false },
    { 11, "HighMidEqGain",      "HMF Gain",         "GAIN",  33,  false },
    { 13, "HighMidEqQ",         "HMF Q",            "Q",     34,  false },
    { 14, "EqType",             "EQ Colour",        "COL",   23,  false },
    { 17, "LowMidEqFreq",       "LMF Freq",         "FREQ",  28,  false },
    { 16, "LowMidEqGain",       "LMF Gain",         "GAIN",  29,  false },
    { 18, "LowMidEqQ",          "LMF Q",            "Q",     30,  false },
    { 19, "LowEqFreq",          "LF Freq",          "FREQ",  24,  false },
    { 20, "LowEqGain",          "LF Gain",          "GAIN",  25,  false },
    { 21, "LowEqBell",          "LF Type",          "BELL",  26,  false },
    { 27, "CompThreshold",      "Comp Thr",   "THR",   40,  false, 1.0 },
    { 26, "CompRatio",          "Comp Ratio",       "RATIO", 39,  false },
    { 28, "CompRelease",        "Comp Rel",     "REL",   41,  false },
    { 24, "CompFastAttack",     "Comp F.Atk",    "F.ATK", 43,  false },
    { 23, "CompMix",            "Comp Mix",         "MIX",   42,  false, 1.0 },
    { 30, "GateThreshold",      "Gate Thr",   "THR",   47,  false },
    { 29, "GateRange",          "Gate Range",       "RNG",   46,  false },
    { 31, "GateRelease",        "Gate Rel",     "REL",   48,  false },
    { 34, "GateAttack",         "Gate F.Atk",    "F.ATK", 49,  false },
    { 33, "GateExpander",       "Gate/Exp",    "G/E",   50,  false },
    // Routing / topology
    { ext::ExternalSC,     "ExternalSC",     "External S/C",   "EXT",    1,  false },
    {  5, "Phase",                            "Polarity",       "POL",   11,  false },
    { ext::FiltersIn,      "FiltersIn",      "Filters In",     "FILT",  19,  false },
    { ext::FiltersToInput, "FiltersToInput", "Filt To In",   "F-IN",   2,  false },
    { ext::FiltersToSC,    "FiltersToSC",    "Filt To S/C",  "F-SC",   3,  false },
    { ext::EqToSC,         "EqToSC",         "EQ To S/C",      "EQ-SC",  4,  false },
    { ext::DynamicsPreEq,  "DynamicsPreEq",  "Dyn Pre-EQ",     "D-EQ",   5,  false },
    // Compressor extension
    { ext::AutoMakeup,     "AutoMakeup",     "Auto Mkp",   "A.MU",  44,  false },
    { ext::AutoMakeupOff,  "AutoMakeupOff",  "A.M-up Off",     "A.MO",  45,  false },
    // Preamp section (4K G adds variable input impedance)
    { ext::ImpedanceIn,    "ImpedanceIn",    "Imp In",         "IMPi",   7,  false },
    { ext::Impedance,      "Impedance",      "IMP",            "IMP",    8,  false },
    { ext::Pre,            "Pre",            "Pre",            "PRE",    9,  false },
    { ext::MicDrive,       "MicDrive",       "Mic / Drive",    "MIC",   10,  false, 0.0 },
    // Output stage
    {  2, "Width",                            "Width",          "WID",   15,  false },
    { ext::WidthMode,      "WidthMode",      "Width Mode",     "W.MOD", 16,  false },
    { ext::WidthFreq,      "WidthFreq",      "Width Freq",     "W.FRQ", 17,  false, 0.0 },
    {  3, "Pan",                              "Pan",            "PAN",   18,  false },
    // Misc (no Legacy Cut/Solo/SoloSafe on 4K G)
    { 46, "GroupSense",                       "GroupSense",     "GRP",   52,  false },
};

// SSL 360 Link (the "thin" CS wrapper that bridges a DAW track to the
// SSL 360° host application via shared memory). vst3Param == linkIdx
// for all 47 standard slots (0..46) — see
// docs/ssl-native-params/VST3__SSL_360_Link_(SSL).md. The wrapper does
// NOT expose CS Native 2's ext::* extras (External S/C, routing
// toggles, Auto Make-up, Pre/Mic, Width Mode/Freq), so those slots are
// absent here — features depending on them silently no-op on tracks
// that host the wrapper instead of the Native plug-in.
constexpr LinkSlot kSsl360LinkSlots[] = {
    {  0, "Bypass",             "Bypass",           "BYP",    0,  false },
    {  1, "FaderLevel",         "Fader Level",      "FDR",    1,  false },
    {  2, "Width",              "Width",            "WID",    2,  false },
    {  3, "Pan",                "Pan",              "PAN",    3,  false },
    {  4, "InputTrim",          "Input Trim",       "IN",     4,  false },
    {  5, "Phase",              "Polarity",         "POL",    5,  false },
    {  6, "LowPassFreq",        "LPF",              "LPF",    6,  false, 1.0 },
    {  7, "HighPassFreq",       "HPF",              "HPF",    7,  false, 0.0 },
    {  8, "HighEqBell",         "HF Type",          "BELL",   8,  false },
    {  9, "HighEqGain",         "HF Gain",          "GAIN",   9,  false },
    { 10, "HighEqFreq",         "HF Freq",          "FREQ",  10,  false },
    { 11, "HighMidEqGain",      "HMF Gain",         "GAIN",  11,  false },
    { 12, "HighMidEqFreq",      "HMF Freq",         "FREQ",  12,  false },
    { 13, "HighMidEqQ",         "HMF Q",            "Q",     13,  false },
    { 14, "EqType",             "EQ Type",          "TYPE",  14,  false },
    { 15, "EqIn",               "EQ In",            "EQ",    15,  false },
    { 16, "LowMidEqGain",       "LMF Gain",         "GAIN",  16,  false },
    { 17, "LowMidEqFreq",       "LMF Freq",         "FREQ",  17,  false },
    { 18, "LowMidEqQ",          "LMF Q",            "Q",     18,  false },
    { 19, "LowEqFreq",          "LF Freq",          "FREQ",  19,  false },
    { 20, "LowEqGain",          "LF Gain",          "GAIN",  20,  false },
    { 21, "LowEqBell",          "LF Type",          "BELL",  21,  false },
    { 22, "DynamicsIn",         "Dynamics In",      "DYN",   22,  false },
    { 23, "CompMix",            "Comp Mix",         "MIX",   23,  false, 1.0 },
    { 24, "CompFastAttack",     "Comp F.Atk",       "F.ATK", 24,  false },
    { 25, "CompPeak",           "Comp Peak",        "PEAK",  25,  false },
    { 26, "CompRatio",          "Comp Ratio",       "RATIO", 26,  false },
    { 27, "CompThreshold",      "Comp Thr",         "THR",   27,  false, 1.0 },
    { 28, "CompRelease",        "Comp Rel",         "REL",   28,  false },
    { 29, "GateRange",          "Gate Range",       "RNG",   29,  false },
    { 30, "GateThreshold",      "Gate Thr",         "THR",   30,  false },
    { 31, "GateRelease",        "Gate Rel",         "REL",   31,  false },
    { 32, "GateHold",           "Gate Hold",        "HOLD",  32,  false },
    { 33, "GateExpander",       "Gate/Exp",         "G/E",   33,  false },
    { 34, "GateAttack",         "Gate F.Atk",       "F.ATK", 34,  false },
    { 36, "Listen",             "S/C Listen",       "LST",   36,  false },
    { 37, "OutputTrim",         "Out Trim",         "OUT",   37,  false },
    // SSL 360 Link wrapper-specific params (no Native CS 2 equivalent).
    // linkIdx mirrors vst3 because the wrapper IS the linkIdx authority.
    { 38, "QuickAccess1",       "Quick 1",          "QA1",   38,  false },
    { 39, "QuickAccess2",       "Quick 2",          "QA2",   39,  false },
    { 40, "QuickAccess3",       "Quick 3",          "QA3",   40,  false },
    { 41, "QuickAccess4",       "Quick 4",          "QA4",   41,  false },
    { 42, "QuickAccess5",       "Quick 5",          "QA5",   42,  false },
    { 43, "QuickAccess6",       "Quick 6",          "QA6",   43,  false },
    { 44, "SaturationAmount",   "Saturation",       "SAT",   44,  false },
    { 45, "SaturationIn",       "Sat In",           "SAT.I", 45,  false },
    { 46, "GroupSense",         "GroupSense",       "GRP",   46,  false },
};

// SSL 360 Link Bus Compressor — the thin BC wrapper. 9 SSL params
// (vst3 0..8) plus REAPER's wrap params (Bypass/Wet/Delta at 9..11
// which we ignore). Mirror kBusComp2Slots's id/name/legend so soft-key
// banks and EXT_FUNCS resolve identically across BC variants.
constexpr LinkSlot kSsl360LinkBcSlots[] = {
    { 0, "CompBypass",   "Bypass",    "BYP",   0, false },
    { 1, "Threshold",    "Threshold", "THR",   1, false },
    { 2, "MakeupGain",   "Makeup",    "MAKE",  2, false },
    { 3, "Attack",       "Attack",    "ATK",   3, false },
    { 4, "Release",      "Release",   "REL",   4, false },
    { 5, "Ratio",        "Ratio",     "RATIO", 5, false },
    { 6, "SidechainHPF", "S/C HPF",   "HPF",   6, false },
    { 7, "DryWetMix",    "Mix",       "MIX",   7, false },
    { 46, "GroupSense",  "GroupSense","GRP",   8, false },
};

// Bus Compressor 2 — virtual strip has 7 slots (idx 1..7) plus a Bypass
// at linkIdx 0 (the BC 360 Link wrapper exposes "CompBypass" at vst3
// idx 0; on the standalone Native Bus Compressor 2 plug-in, the same
// param lives at vst3 idx 10 — REAPER's auto-injected wrap "Bypass"
// at idx 12 is NOT what we want).
constexpr LinkSlot kBusComp2Slots[] = {
    { 0, "CompBypass",   "Bypass",    "BYP",  10, false },
    { 1, "Threshold",    "Threshold", "THR",   2, false },
    { 2, "MakeupGain",   "Makeup",    "MAKE",  3, false },
    { 5, "Ratio",        "Ratio",     "RATIO", 6, false },
    { 3, "Attack",       "Attack",    "ATK",   4, false },
    { 4, "Release",      "Release",   "REL",   5, false },
    { 6, "SidechainHPF", "S/C HPF",   "HPF",   7, false },
    { 7, "DryWetMix",    "Mix",       "MIX",   8, false },
    // External S/C lives on the Native plug-in (vst3 0); the SSL 360 Link
    // BC wrapper has no equivalent. Reuses CS's ext::ExternalSC linkIdx
    // so cross-domain focus chasing stays consistent.
    { ext::ExternalSC, "ExternalSC", "External S/C", "EXT", 0, false },
};

// ----- registry ---------------------------------------------------------------
//
// Built-ins are found by plug-in key only (lookupBuiltinByKey).

// Plug-in keys per built-in (see pluginKeyFrom). VST3 class ids read live from
// REAPER's fx_ident on 2026-12-09 and identical in reaper-vstplugins_arm64.ini.
// ⛔ VST3 ONLY, ON PURPOSE. Every slot table below holds VST3 parameter indices.
// The AU of the same strip counts its parameters differently: with the name
// rule the AU 4K E got the VST3 table and every control drove the wrong
// parameter (Frank 2026-12-09). An AU key here would bring that back. The AU
// keys, for the record: 4K B "AU:1635083896 1395936066 1397967950", 4K E
// "AU:1635083896 1395936069 1397967950" (fx_ident/au_ids, read live). An AU
// strip is an ordinary plug-in: FX Learn maps it with its own indices.
constexpr const char* kKeys32c[]   = { "VST3:56535448636C636861727269736F6E20" };
constexpr const char* kKeysCs2[]   = { "VST3:5653544E43533273736C206E61746976" };
constexpr const char* kKeys4kG[]   = { "VST3:56535453344B4773736C20346B206700" };
constexpr const char* kKeys4kE[]   = { "VST3:56535453344B4573736C20346B206500" };
constexpr const char* kKeys4kB[]   = { "VST3:56535453344B4273736C20346B206200" };
constexpr const char* kKeysBc2[]   = { "VST3:5653544E42433273736C206E61746976" };
constexpr const char* kKeysLinkBc[]= { "VST3:5653543336304273736C20333630206C" };
constexpr const char* kKeysLink[]  = { "VST3:5653543336304C73736C20333630206C" };

// `match` is the plug-in's name for display only. Order no longer matters: a
// key belongs to exactly one entry.
constexpr PluginMap kMaps[] = {
    { "Harrison 32Classic Channel Strip", "32C", Domain::ChannelStrip, k32cSlots,   "32C CHANNEL",     kKeys32c    },
    { "SSL Native Channel Strip 2",  "CS 2",  Domain::ChannelStrip, kCs2Slots,          "CHANNEL STRIP 2", kKeysCs2    },
    { "SSL 4K G",                    "4K G",  Domain::ChannelStrip, k4kGSlots,          "4K G CHANNEL",    kKeys4kG    },
    { "4K E",                        "4K E",  Domain::ChannelStrip, k4kESlots,          "4K E CHANNEL",    kKeys4kE    },
    { "4K B",                        "4K B",  Domain::ChannelStrip, k4kBSlots,          "4K B CHANNEL",    kKeys4kB    },
    { "SSL Native Bus Compressor 2", "BC 2",  Domain::BusComp,      kBusComp2Slots,     "BUS COMP 2",      kKeysBc2    },
    { "SSL 360 Link Bus Compressor", "L-BC",  Domain::BusComp,      kSsl360LinkBcSlots, "LINK BUS COMP",   kKeysLinkBc },
    { "SSL 360 Link",                "Link",  Domain::ChannelStrip, kSsl360LinkSlots,   "LINK CS",         kKeysLink   },
};

} // namespace

const PluginMap* lookupBuiltinByKey(std::string_view key)
{
    if (key.empty()) return nullptr;
    for (const auto& m : kMaps)
        for (const char* k : m.keys)
            if (key == k) return &m;
    return nullptr;
}

const PluginMap* lookupPluginMapByKey(std::string_view key)
{
    // A key belongs to one plug-in. A built-in never shares one with a learned
    // map: learning refuses a built-in key, and a learned map adopted from an
    // old name match onto a built-in key is never consulted (built-ins first).
    if (const PluginMap* m = lookupBuiltinByKey(key)) return m;
    return user_plugins::lookupByKey(key);
}

const PluginMap* lookupPluginMapForFx(void* track, int fx)
{
    return lookupPluginMapByKey(fxPluginKey(track, fx));
}

const UserPluginMap* userMapForFx(void* track, int fx)
{
    return user_plugins::lookupOwnedByKey(fxPluginKey(track, fx));
}

// SSL Meter / Meter Pro, VST3 class ids from reaper-vstplugins_arm64.ini (the
// same file whose ids matched fx_ident for every built-in, 2026-12-09). Other
// formats by SSL's exact factory name with the vendor tag.
int sslMeterKind(void* track, int fx)
{
    const std::string key = fxPluginKey(track, fx);
    if (key == "VST3:5653544D54505273736C206D65746572") return 2;   // SSL Meter Pro
    if (key == "VST3:5653544D54524273736C206D65746572") return 1;   // SSL Meter
    char nm[512];
    if (!fxIdentityName(track, fx, nm, sizeof(nm)) || !nm[0]) return 0;
    if (std::strstr(nm, "SSL Meter Pro (SSL)")) return 2;
    if (std::strstr(nm, "SSL Meter (SSL)"))     return 1;
    return 0;
}

namespace {
// Factory name -> key, as seen on live instances this session (see
// notePluginInstance). Exact names only.
std::vector<std::pair<std::string, std::string>> g_nameKeys;
}

void notePluginInstance(std::string_view name, std::string_view key)
{
    if (name.empty() || key.empty()) return;
    for (auto& nk : g_nameKeys)
        if (nk.first == name) { if (nk.second != key) nk.second.assign(key); return; }
    g_nameKeys.emplace_back(std::string(name), std::string(key));
}

std::string pluginKeyForName(std::string_view name)
{
    if (name.empty()) return {};
    // 1. An instance seen with exactly this factory name.
    for (const auto& nk : g_nameKeys)
        if (nk.first == name) return nk.second;
    // 2. A learned map that carries exactly this name.
    for (const auto& m : user_plugins::get().maps) {
        if (m.pluginKey.empty()) continue;
        if (m.match == name || m.originalName == name) return m.pluginKey;
    }
    // 3. A built-in, by the name it is listed under today or the short one it
    //    was stored under before keys (favourites saved "4K E", "Channel Strip
    //    2", ...). Whole names only: a format prefix and the vendor tag are
    //    dropped, nothing else.
    std::string_view n = name;
    for (std::string_view p : { "VST3: ", "VST: ", "AU: ", "CLAP: ", "VST3i: ", "VSTi: ", "AUi: " })
        if (n.rfind(p, 0) == 0) { n.remove_prefix(p.size()); break; }
    if (const size_t par = n.find(" ("); par != std::string_view::npos) n = n.substr(0, par);
    static constexpr std::pair<const char*, const char*> kOldNames[] = {
        { "32Classic", "32C" }, { "Harrison 32Classic Channel Strip", "32C" },
        { "Channel Strip 2", "CS 2" }, { "4K G", "4K G" }, { "4K E", "4K E" },
        { "4K B", "4K B" }, { "Bus Compressor 2", "BC 2" },
    };
    for (const auto& m : kMaps) {
        bool hit = (n == m.match);
        for (const auto& on : kOldNames)
            if (!hit && n == on.first && std::strcmp(m.displayShort, on.second) == 0) hit = true;
        if (hit && !m.keys.empty()) return m.keys[0];
    }
    return {};
}

std::span<const PluginMap> allPluginMaps()
{
    return { kMaps, sizeof(kMaps) / sizeof(kMaps[0]) };
}

int slotIdxForVst3Param(const PluginMap& map, int vst3Param)
{
    for (const auto& s : map.slots) {
        if (s.vst3Param == vst3Param) return s.linkIdx;
    }
    return -1;
}

const LinkSlot* findSlotByLinkIdx(const PluginMap& map, int linkIdx)
{
    for (const auto& s : map.slots) {
        if (s.linkIdx == linkIdx) return &s;
    }
    return nullptr;
}

std::string pluginKeyFrom(std::string_view fxType, std::string_view fxIdent,
                          std::string_view auIds)
{
    auto trim = [](std::string_view s) {
        while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
        while (!s.empty() && (s.back()  == ' ' || s.back()  == '\t')) s.remove_suffix(1);
        return s;
    };
    std::string_view type = trim(fxType);
    // An instrument variant (VSTi, VST3i, AUi, CLAPi, LV2i) is the same plug-in.
    if (type.size() > 1 && type.back() == 'i') type.remove_suffix(1);
    const std::string_view ident = trim(fxIdent);
    std::string_view body;
    if (type == "AU") {
        body = trim(auIds);
        if (body.empty()) body = ident;
    } else if (type == "VST3") {
        const size_t b = ident.rfind('{');
        body = (b == std::string_view::npos) ? ident : ident.substr(b + 1);
        if (!body.empty() && body.back() == '}') body.remove_suffix(1);
    } else if (type == "JS" || type == "CLAP") {
        body = ident;
    } else {
        const size_t lt = ident.rfind('<');
        body = (lt == std::string_view::npos) ? ident : ident.substr(lt + 1);
    }
    if (type.empty() || body.empty()) return {};
    std::string key(type);
    key += ':';
    key += body;
    return key;
}

std::string fxPluginKey(void* trackOpaque, int fx)
{
    auto* tr = static_cast<MediaTrack*>(trackOpaque);
    if (!tr || fx < 0) return {};
    char type[64] = {0}, ident[2048] = {0}, au[128] = {0};
    if (!TrackFX_GetNamedConfigParm(tr, fx, "fx_type", type, sizeof(type))) return {};
    TrackFX_GetNamedConfigParm(tr, fx, "fx_ident", ident, sizeof(ident));
    if (std::string_view(type).rfind("AU", 0) == 0)
        TrackFX_GetNamedConfigParm(tr, fx, "au_ids", au, sizeof(au));
    return pluginKeyFrom(type, ident, au);
}

bool fxIdentityName(void* trackOpaque, int fx, char* buf, int bufSize)
{
    if (!buf || bufSize <= 0) return false;
    buf[0] = 0;
    auto* tr = static_cast<MediaTrack*>(trackOpaque);
    if (!tr || fx < 0) return false;
    // Prefer the factory name — survives REAPER's "Rename FX". Returns
    // false when the FX doesn't expose original_name (older REAPER, or
    // some non-VST plug-ins); fall through to GetFXName so identity
    // matching at least keeps working with today's renamed-name
    // semantics.
    if (TrackFX_GetNamedConfigParm(tr, fx, "original_name", buf, bufSize)
            && buf[0] != 0) {
        return true;
    }
    buf[0] = 0;
    if (TrackFX_GetFXName(tr, fx, buf, bufSize) && buf[0] != 0) {
        return true;
    }
    buf[0] = 0;
    return false;
}

bool fxIsAcustica(void* trackOpaque, int fx)
{
    auto* tr = static_cast<MediaTrack*>(trackOpaque);
    if (!tr || fx < 0) return false;

    auto hasVendorTag = [](const char* s) {
        if (!s || !s[0]) return false;
        std::string lower(s);
        std::transform(lower.begin(), lower.end(), lower.begin(),
                       [](unsigned char c) {
                           return static_cast<char>(std::tolower(c));
                       });
        return lower.find("acustica") != std::string::npos
            || lower.find("acqua")    != std::string::npos;
    };

    char buf[256];
    // Display name carries the "(Acustica…)" vendor tag — primary signal.
    buf[0] = 0;
    if (TrackFX_GetFXName(tr, fx, buf, sizeof(buf)) && hasVendorTag(buf)) {
        return true;
    }
    // Factory name rarely carries the vendor, but check it too in case a
    // future REAPER / wrapper variant exposes it there.
    buf[0] = 0;
    if (TrackFX_GetNamedConfigParm(tr, fx, "original_name", buf, sizeof(buf))
            && hasVendorTag(buf)) {
        return true;
    }
    // Install path / type-specific identifier — REAPER derives this from
    // the plug-in's registration (no call into Acqua's engine, so reading
    // it here is safe, same class as original_name). On Windows the VST3
    // lives under "...\VST3\Acustica\<Product>.vst3", so fx_ident carries
    // the "Acustica" folder even when the display-name vendor tag is
    // absent. Most reliable signal across the ever-growing catalogue of
    // arbitrary product names. Frank 2026-05-29 (TIGERMIX crash).
    buf[0] = 0;
    if (TrackFX_GetNamedConfigParm(tr, fx, "fx_ident", buf, sizeof(buf))
            && hasVendorTag(buf)) {
        return true;
    }
    return false;
}

// An SSL 360° plug-in is one that connects to SSL 360° Core. By name: it starts
// with "SSL " or "4K " once the format prefix is stripped (4K B / 4K E carry no
// "SSL" in their names at all, Frank HW 2026-07-29), or it is the Harrison
// 32Classic. That one is built on SSL's own plug-in library and connects to Core
// like a 4K: it declares "32CEQCurveData", announces its track and streams
// CompGain/GateGain (sslcore trace + rea_sixty.log, 2026-09-11). Without this arm
// its ordinal was -1 and every gate-GR reader (UC1, UF1, UF8) stayed dark on it.
// The match string is its PluginMap entry's. PluginChunkPatch::nextSslVstHead
// accepts the 32C too: its binary carries SSL's plug-in state strings
// (SSL_PLUGIN_STATE, StateASelected, HighQuality), same as the 4K E.
bool fxIsSsl360(void* trackOpaque, int fx)
{
    auto* tr = static_cast<MediaTrack*>(trackOpaque);
    if (!tr || fx < 0) return false;
    // ⛔ By key and by VENDOR, never by a word in the product name (Frank
    // 2026-12-09): "SSL " / "4K " at the start of a name also caught other
    // makers' SSL emulations. The built-ins are known by key (the 4K B / 4K E
    // carry no vendor at all, the 32C is Harrison's). Every other Core client is
    // SSL's own: REAPER's factory name ends in the vendor tag " (SSL)", for VST,
    // VST3, CLAP and AU alike ("(mono)" may follow it).
    if (lookupBuiltinByKey(fxPluginKey(tr, fx))) return true;
    char buf[512];
    if (!fxIdentityName(tr, fx, buf, sizeof(buf)) || !buf[0]) return false;
    return std::strstr(buf, " (SSL)") != nullptr;
}

// Read the FX's current settings for the ids the impersonator captures, so a
// meter stream can be matched to THIS plug-in rather than to a position in a
// list. Values come out of TrackFX_GetFormattedParamValue and are therefore in
// the parameter's real units — dB, Hz, ratio — which is exactly how the SSL
// plug-in streams them. The ids are the LinkSlot ids, which ARE the wire's
// short-ids, so no translation table exists to fall out of date.
// Returns how many entries were filled (<= maxOut); 0 = nothing usable.
int sslStripFingerprint(void* trackOpaque, int fx,
                        const char** ids, double* vals, int maxOut)
{
    auto* tr = static_cast<MediaTrack*>(trackOpaque);
    if (!tr || fx < 0 || !ids || !vals || maxOut <= 0) return 0;
    if (!ValidatePtr2(nullptr, tr, "MediaTrack*")) return 0;
    const PluginMap* map = lookupPluginMapByKey(fxPluginKey(tr, fx));
    if (!map) return 0;
    const char* const* want = nullptr;
    const int nWant = sslcore::fingerprintIds(want);
    int n = 0;
    for (int i = 0; i < nWant && n < maxOut; ++i) {
        const LinkSlot* slot = nullptr;
        for (const LinkSlot& s : map->slots)
            if (s.id && std::strcmp(s.id, want[i]) == 0) { slot = &s; break; }
        if (!slot || slot->vst3Param < 0) continue;
        char buf[64] = {0};
        if (!TrackFX_GetFormattedParamValue(tr, fx, slot->vst3Param,
                                            buf, sizeof(buf)) || !buf[0])
            continue;
        // "-6.3 dB" / "1.2 kHz" — atof takes the leading number and stops at the
        // unit. kHz would read as 1.2 against the wire's 1200, so those simply
        // fail to match and cost us one candidate id, never a wrong pick.
        ids[n]  = want[i];
        vals[n] = std::atof(buf);
        ++n;
    }
    return n;
}

// The Meter's own settings, for the ids the impersonator captures off ITS wire
// (sslcore::meterFingerprintIds). Two Meters on one track are separable by
// nothing else — the datagram carries no instance id and both announce the same
// track — so this is what tells the V-Pots which plug-in they are editing.
//
// The parameter indices in that table are the METER PRO's, read from its own
// 57-parameter dump. The plain SSL Meter has never been dumped, so it gets no
// fingerprint rather than a fingerprint read off the wrong indices — Pro-ness
// alone already separates a Pro from a plain one.
// Returns how many entries were filled (<= maxOut); 0 = nothing usable.
int sslMeterFingerprint(void* trackOpaque, int fx,
                        const char** ids, double* vals, int maxOut)
{
    auto* tr = static_cast<MediaTrack*>(trackOpaque);
    if (!tr || fx < 0 || !ids || !vals || maxOut <= 0) return 0;
    if (!ValidatePtr2(nullptr, tr, "MediaTrack*")) return 0;
    // The ids below are VST3 parameter indices: the AU counts its parameters
    // differently (Frank 2026-12-09, AU 4K E with the VST3 table: every control
    // on the wrong parameter), so only the VST3 Meter Pro has a fingerprint.
    if (fxPluginKey(tr, fx) != "VST3:5653544D54505273736C206D65746572") return 0;
    const sslcore::MeterParamId* want = nullptr;
    const int nWant = sslcore::meterFingerprintIds(want);
    int n = 0;
    for (int i = 0; i < nWant && n < maxOut; ++i) {
        double v = 0.0;
        if (want[i].steps >= 2) {
            // The wire sends the ENUM INDEX; rebuild it from the normalised
            // value the same way the plug-in must have derived it.
            double mn = 0.0, mx = 1.0;
            const double raw = TrackFX_GetParam(tr, fx, want[i].vst3Param, &mn, &mx);
            if (!(mx > mn)) continue;
            const double norm = (raw - mn) / (mx - mn);
            v = std::floor(norm * double(want[i].steps - 1) + 0.5);
        } else {
            // Real units — "500.0 ms" / "-18.0 dBFS": atof takes the leading
            // number and stops at the unit, exactly as the strip side does.
            char buf[64] = {0};
            if (!TrackFX_GetFormattedParamValue(tr, fx, want[i].vst3Param,
                                                buf, sizeof(buf)) || !buf[0])
                continue;
            v = std::atof(buf);
        }
        ids[n]  = want[i].wireId;
        vals[n] = v;
        ++n;
    }
    return n;
}

int sslCoreInstanceOrdinal(void* trackOpaque, int fx)
{
    auto* tr = static_cast<MediaTrack*>(trackOpaque);
    if (!tr || fx < 0) return -1;
    if (!ValidatePtr2(nullptr, tr, "MediaTrack*")) return -1;
    const int n = TrackFX_GetCount(tr);
    if (fx >= n) return -1;
    int seen = 0;
    for (int i = 0; i < n; ++i) {
        if (!fxIsSsl360(tr, i)) continue;
        if (i == fx) return seen;
        ++seen;
    }
    return -1;
}

bool fxIsJsfx(void* trackOpaque, int fx)
{
    auto* tr = static_cast<MediaTrack*>(trackOpaque);
    if (!tr || fx < 0) return false;
    // "fx_type" returns "JS" for JSFX, "VST"/"VST3"/"AU"/"CLAP"/… for the
    // rest. Reading it is a pure REAPER-registration lookup (no call into
    // the plug-in), so it's safe on the same thread as the surrounding
    // TrackFX_Get* probes.
    char buf[16] = {0};
    if (TrackFX_GetNamedConfigParm(tr, fx, "fx_type", buf, sizeof(buf)))
        return buf[0] == 'J' && buf[1] == 'S';
    return false;
}

bool jsfxStepClassify(void* trackOpaque, int fx, int param,
                      double rawStep, double& normStepOut, bool& continuousOut)
{
    if (!fxIsJsfx(trackOpaque, fx)) return false;
    auto* tr = static_cast<MediaTrack*>(trackOpaque);
    // TrackFX_GetParam hands back the slider's value-space min/max; rawStep is
    // in those same value units, so range = max - min normalises it.
    double mn = 0.0, mx = 0.0;
    TrackFX_GetParam(tr, fx, param, &mn, &mx);
    const double range = mx - mn;
    if (range <= 0.0 || rawStep <= 0.0) {
        // Degenerate grid (no usable range / step) — never trust it as a
        // discrete quantum, drive continuous so the encoder can't slam.
        normStepOut   = 0.0;
        continuousOut = true;
        return true;
    }
    normStepOut = rawStep / range;
    // Stop count = range/rawStep + 1. Above this many stops the slider is a
    // continuous fader (Output Gain, EQ gain, frequency …) — route it through
    // the analog acceleration path so fine moves resolve and fast flicks still
    // cover ground. At or below it the slider is a genuine small enum (EQ
    // model, shelf/bell …) the discrete branch can step with normStepOut.
    constexpr double kMaxDiscreteSteps = 32.0;
    const double stops = range / rawStep + 1.0;
    continuousOut = stops > kMaxDiscreteSteps;
    return true;
}

std::string fxGuidString(void* trackOpaque, int fx)
{
    auto* tr = static_cast<MediaTrack*>(trackOpaque);
    if (!tr || fx < 0) return {};
    const GUID* g = TrackFX_GetFXGUID(tr, fx);
    if (!g) return {};
    char buf[64] = {0};
    guidToString(g, buf);
    return std::string{buf};
}

int findFxIndexByGuid(void* trackOpaque, const std::string& guidStr)
{
    auto* tr = static_cast<MediaTrack*>(trackOpaque);
    if (!tr || guidStr.empty()) return -1;
    const int n = TrackFX_GetCount(tr);
    char buf[64];
    for (int fx = 0; fx < n; ++fx) {
        const GUID* g = TrackFX_GetFXGUID(tr, fx);
        if (!g) continue;
        buf[0] = 0;
        guidToString(g, buf);
        if (guidStr == buf) return fx;
    }
    return -1;
}

PluginMatch lookupPluginOnTrack(void* trackOpaque)
{
    auto* tr = static_cast<MediaTrack*>(trackOpaque);
    // Callers often pass a cached MediaTrack* (focusedTrack(), g_visibleTracks)
    // that can dangle after a track delete. TrackFX_GetCount on a freed track
    // returns garbage → the loop walks bogus FX indices → trap. Validate here,
    // the single chokepoint, so every caller is covered. ValidatePtr2 is
    // main-thread-only — same constraint TrackFX_GetCount already imposes.
    if (!tr || !ValidatePtr2(nullptr, tr, "MediaTrack*")) return { nullptr, -1 };
    const int n = TrackFX_GetCount(tr);
    for (int fx = 0; fx < n; ++fx) {
        if (const PluginMap* m = lookupPluginMapByKey(fxPluginKey(tr, fx))) {
            return { m, fx };
        }
    }
    return { nullptr, -1 };
}

namespace {
InstanceIdxFn g_instanceIdxFn = nullptr;
} // anonymous

void setInstanceIdxProvider(InstanceIdxFn fn) { g_instanceIdxFn = fn; }

PluginMatch lookupPluginOnTrack(void* trackOpaque, Domain domain)
{
    if (domain == Domain::None) return { nullptr, -1 };
    auto* tr = static_cast<MediaTrack*>(trackOpaque);
    // See the no-domain overload above: guard the cached pointer at the
    // chokepoint so a stale track can't drive TrackFX_GetCount into a
    // garbage count and runaway loop. Main-thread-only.
    if (!tr || !ValidatePtr2(nullptr, tr, "MediaTrack*")) return { nullptr, -1 };
    const int n = TrackFX_GetCount(tr);
    // Multi-instance: walk all matches in this domain and return the
    // one at the user's active instance index. Falls back to first hit
    // when no provider is installed (legacy behaviour). Clamps past-end
    // to the last-seen match so a deleted instance doesn't strand the
    // surface on a dangling pointer.
    const int wantIdx = g_instanceIdxFn
        ? g_instanceIdxFn(trackOpaque, domain) : 0;
    int seen = 0;
    PluginMatch lastSeen{nullptr, -1};
    for (int fx = 0; fx < n; ++fx) {
        const PluginMap* m = lookupPluginMapByKey(fxPluginKey(tr, fx));
        if (!m || m->domain != domain) continue;
        if (seen == wantIdx) return { m, fx };
        lastSeen = { m, fx };
        ++seen;
    }
    return lastSeen;
}

} // namespace uf8
