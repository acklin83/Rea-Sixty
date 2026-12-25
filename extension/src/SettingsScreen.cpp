#include "SettingsScreen.h"

#include "commit_count.h"   // generated; defines REASIXTY_COMMIT_COUNT
#include "LogPath.h"        // uf8::logPath — /tmp vs %TEMP%

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdio>
#include "BindingsPick.h"
#include <cstring>
#include <ctime>
#include <functional>
#include <set>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

#include "Bindings.h"
#include "KeyMacro.h"
#include "DynaMountManager.h"
#include "HueManager.h"
#include "ObsManager.h"
#include "RmeManager.h"
#include "GrCalibration.h"
#include "KnobFeelPresets.h"
#include "ParameterGroups.h"
#include "AutoLearnEngine.h"
#include "PluginMap.h"
#include "UC1PluginMap.h"   // uc1::lookupBindingsByKey / hudParamForControl (Learn-HUD)
#include "Protocol.h"
#include "TrackName.h"      // abbreviateTrackName_ for AutoLearn's strip labels
#include "UserPluginCatalog.h"
#include "FavouriteNames.h"
#include "SearchMatch.h"
#include "webui/WebUi.h"
#include "webui/BindingsBackend.h"
#include "webui/BindingsBackend_Layers.h"
#include "webui/FxLearnBackend.h"
#include "webui/BindingsBackend_SoftKeys.h"
#include "webui/FxLearnBackend_Surface.h"
#include "webui/HudBackend.h"
#include "HttpClient.h"     // in-app "Publish to exchange" upload
#include "reaper_plugin_functions.h"

// Host-OS modifier read for Keyboard-macro capture. ReaImGui receives mac
// modifiers already SWELL-swapped (⌘ arrives as VK_CONTROL, ⌃ as VK_LWIN —
// swell-kb.mm:153/256), so ImGui's LeftCtrl/LeftSuper report Cmd/Ctrl swapped.
// Read the real flags from the OS instead, exactly like main.cpp's host*Held_.
#if defined(__APPLE__)
#  include <CoreGraphics/CoreGraphics.h>
#elif defined(_WIN32)
#  include <windows.h>
#endif

// Forward declarations of accessors defined in main.cpp. Same pattern as
// reasixty_followSelectedInMixer / reasixty_toggleMixerWindow — keeps the
// anonymous-namespace globals owned by main.cpp while letting the UI read
// runtime state. Called only from the main thread (via onTimer → ImGui).
bool reasixty_uf8Connected();
// REAPER's "renamed_name" of an FX instance, "" when not renamed (main.cpp).
// The surfaces show a rename since 2026-05-20; FX Learn and the Learn-HUD
// show it too wherever they name an INSTANCE (Frank 2026-12-09: "sonst macht
// umbenennen ja keinen sinn"). A MAP keeps the plug-in's factory name.
std::string reasixty_fxUserRename(void* tr, int fxIdx);
bool reasixty_uc1Connected();
// Device filter — "ever attached to this machine", not "connected right now".
// See main.cpp's g_devicesSeen.
bool reasixty_settingsShowsDevice(int mask);
bool reasixty_rmeAvailable();   // ORC is set up (its rme.json is there)
// SSL soft-key occupancy, so the editor asks the same question the input
// path does instead of keeping a second copy of the rule.
bool reasixty_sslSoftKeySlotOccupied(bool isBc, int bank, int slot);
bool reasixty_sslSoftKeyBankFullyFree(bool isBc, int bank);

// True while a V-Pot is armed for Touch-to-Learn step-capture (set by main.cpp
// via reasixty_setVpotCaptureActive). The UF8 learn tick reads it to route
// DISCRETE (button) param changes into the capture instead of binding the
// first one as a single param. File-scope so both the anon-namespace learn
// tick and the global setter below see it.
static std::atomic<bool> g_uf8CaptureActiveFlag{false};
void reasixty_setVpotCaptureActive(bool active)
{
    g_uf8CaptureActiveFlag.store(active);
}
// True when a V-Pot PRESS during learn flagged the pending bind as Toggle
// (defined in main.cpp; read by the UF8 bind paths). Frank 2026-06-20.
bool reasixty_uf8LearnAsToggle();
void reasixty_setUf8LearnAsToggle(bool v);
bool reasixty_uf1Connected();
const char* reasixty_uf8Serial();
const char* reasixty_uc1Serial();
const char* reasixty_uf1Serial();
// REAPER Action picker — Settings → Bindings editor uses these to drive
// REAPER's PromptForAction window and to resolve stored action strings
// to their human-readable names. Implemented in main.cpp; the poll runs
// off onTimer so the picker keeps working even if the user navigates
// away from the editor while the picker is open.
void reasixty_actionPickerStart(int layer, uf8::bindings::ButtonId id,
                                bool longPress, int modIdx = 0,
                                int stepIdx = 0);
bool reasixty_actionPickerActiveFor(int layer, uf8::bindings::ButtonId id,
                                    bool longPress, int modIdx = 0,
                                    int stepIdx = 0);
// User-Quick destination variant — picked action is stored into
// userQuicks[L].quicks[Q].subBanks[SB].slots[s], not into a layer
// binding. Layer-mode and User-Quick-mode share the picker session;
// only one can be open at a time.
void reasixty_actionPickerStartUserQuick(int uqLayer, int uqQuick,
                                         int uqSubBank, int uqSlot,
                                         int modIdx = 0, int stepIdx = 0);
bool reasixty_actionPickerActiveForUserQuick(int uqLayer, int uqQuick,
                                             int uqSubBank, int uqSlot,
                                             int modIdx = 0, int stepIdx = 0);
void reasixty_actionPickerStartUf1Bank(int bank, int slot,
                                       int modIdx = 0, int stepIdx = 0);
bool reasixty_actionPickerActiveForUf1Bank(int bank, int slot,
                                           int modIdx = 0, int stepIdx = 0);
// Double-press destination variant — the picked REAPER action is stored
// into the binding's doublePress[modIdx] slot (SEL only). Without this the
// short/long-keyed picker wrote a browsed action onto the SHORT slot
// (Frank 2026-08-03: "double press für Reaper Action belegt den short").
void reasixty_actionPickerStartDouble(int layer, uf8::bindings::ButtonId id,
                                      int modIdx = 0, int stepIdx = 0);
bool reasixty_actionPickerActiveForDouble(int layer, uf8::bindings::ButtonId id,
                                          int modIdx = 0, int stepIdx = 0);
void reasixty_actionPickerCancel();
// `section` is the action list section (uf8::bindings::kActionSection*).
std::string reasixty_resolveActionName(const std::string& action, int section = 0);
bool        reasixty_actionIsToggle(const std::string& action, int section = 0);
// The section the next action picker session opens in and stores.
void        reasixty_actionPickerSetSection(int section);
std::string reasixty_loadReaScript(int section = 0);
int  reasixty_brightnessLevel();
int  reasixty_scribbleBrightnessLevel();
void reasixty_setBrightnessLevel(int level);
void reasixty_setScribbleBrightnessLevel(int level);
int  reasixty_uf1SoftBank();
int  reasixty_uf1SideCarBank(int set);
void reasixty_setUf1SideCarBank(int set, int bank);
int  reasixty_uf1CsPage();                  // live plugin-mode page (◄ ►)
void reasixty_setUf1CsPage(int page);
// UF1 soft-key bank naming: the announced string for a bank, and the ten cells a
// text occupies on the time field (the panel's own encoder, so the preview in the
// editor is the same bytes rather than a second opinion).
void reasixty_uf1BankDisplayName(int bank, int mod, char* out, int outSz);
void reasixty_uf8BankDisplayName(int layer, int quick, int sub, int mod,
                                 char* out, int outSz);
void reasixty_uf8BankDisplayNameBare(int layer, int quick, int sub, int mod,
                                     char* out, int outSz);
bool reasixty_engageSoftKeyBank(int layer, int quick, int sub);
void reasixty_uf1Seg7Encode(const char* text, unsigned char out[10]);
void reasixty_uf1PreviewOnPanel(const char* text);
bool reasixty_uf1Connected();
const char* reasixty_uf1ShownMatch();       // map match the UF1 shows, "" = none
bool        reasixty_uf1ShowsStripPages();  // UF1 shows a strip's pages (PLUGIN view)
// Point the SURFACE's instance cursor at an FX — the same cursor Instance Cycle
// and FX Cycle write. Picking an instance in the FX-Learn combo used to be
// editor-only, so the editor could show Pro-C while the UF1 sat on a 4K E.
void reasixty_pointSurfaceAtFx(void* tr, int fxIdx);
// The param the UF1 would actually drive at a position — explicit UF1 map, else
// the learned CS/BC fill, else the built-in p188 table. -1 = nothing. The
// editors show INHERITED params through this, so they can't drift from the
// device the way a second resolver would.
int  reasixty_uf1EffectiveParam(void* tr, int fx, bool softKeys, int page, int idx);
// The p188 label at a position on a FACTORY strip that carries no parameter
// (PLUG-IN / SOLO SAFE / HQ MODE / A/B / S/C MODE). "" for learned plug-ins.
const char* reasixty_uf1FactoryLabel(void* tr, int fx, bool softKeys,
                                     int page, int idx);
// BC or CS? Learned plug-ins carry a domain; a factory strip only says so
// through its p188 type, which the catalog doesn't know.
bool reasixty_uf1TargetIsBc(void* tr, int fx);
void reasixty_setUf1SoftBank(int bank);
// UF1 channel-encoder mode ring (user-editable order + visibility) — defined in
// main.cpp at global scope. Rendered in the UF1 channel-encoder binding editor.
int         reasixty_uf1EncoderModeTotal();
int         reasixty_uf1EncoderSeqAt(int pos);
bool        reasixty_uf1EncoderModeVisible(int modeInt);
void        reasixty_setUf1EncoderModeVisible(int modeInt, bool on);
void        reasixty_uf1EncoderMoveSeq(int pos, int dir);
const char* reasixty_uf1EncoderModeName(int modeInt);
// UF1 held-track behaviour: does the UF8 "sends of focused track" follow the
// UF1 held member (defined in main.cpp).
bool        reasixty_uf1SendsFollowHeld();
void        reasixty_setUf1SendsFollowHeld(bool on);
// UF1 Extender (9th fader of the UF8 bank; defined in main.cpp).
bool        reasixty_uf1Extender();
void        reasixty_setUf1Extender(bool on);
int         reasixty_uf1ExtenderSide();       // 1 = right, 0 = left
void        reasixty_setUf1ExtenderSide(int side);
bool        reasixty_uf8RightConnected();
// Focus Set scope: 0 Both, 1 UF1-only, 2 UF8-only (defined in main.cpp).
int         reasixty_focusSetScope();
void        reasixty_setFocusSetScope(int scope);
// UF1 Jog Mode feel (defined in main.cpp).
double      reasixty_uf1JogPickSpeed();
void        reasixty_setUf1JogPickSpeed(double v);
double      reasixty_uf1JogFineDiv();
void        reasixty_setUf1JogFineDiv(double v);
double      reasixty_uf1JogTrackDiv();
void        reasixty_setUf1JogTrackDiv(double v);
double      reasixty_uf1JogDeadzone();
void        reasixty_setUf1JogDeadzone(double v);
double      reasixty_uf1JogEnvValueStep();
void        reasixty_setUf1JogEnvValueStep(double v);
double      reasixty_uf1JogFadeCurveStep();
void        reasixty_setUf1JogFadeCurveStep(double v);
bool        reasixty_uf1FadeFollow();
void        reasixty_setUf1FadeFollow(bool on);
bool        reasixty_uf1FadeXfadeEditor();
void        reasixty_setUf1FadeXfadeEditor(bool on);
double      reasixty_uf1FadeFollowMin();
void        reasixty_setUf1FadeFollowMin(double v);
double      reasixty_uf1JogStep(int mode);
double      reasixty_laneLoopAround();
void        reasixty_setLaneLoopAround(double v);
void        reasixty_setUf1JogStep(int mode, double v);
int         reasixty_uf1JogUnit(int mode);
void        reasixty_setUf1JogUnit(int mode, int unit);
const char* reasixty_uf1JogModeName(int mode);
bool        reasixty_uf1JogModeVisible(int mode);
void        reasixty_setUf1JogModeVisible(int mode, bool on);
int         reasixty_uf1JogModeCount();
int         reasixty_uf1JogFaderTargetCount();
const char* reasixty_uf1JogFaderTargetName(int t);
int         reasixty_uf1JogFaderTarget(int mode);
void        reasixty_setUf1JogFaderTarget(int mode, int t);
int         reasixty_uf1JogSeqAt(int pos);
void        reasixty_uf1JogMoveSeq(int pos, int dir);
// Live jog mode — the nav-cross editor follows it and switching there switches
// the surface, like clicking a Sub-Bank tile engages that bank.
int         reasixty_uf1JogMode();
// The UF1's live view (Plugin / DAW / Meter / Sends). Four keys carry a binding
// per view, and the editor follows the surface the way the jog picker does.
int         reasixty_uf1ViewMode();
void        reasixty_setUf1ViewMode(int view);
const char* reasixty_uf1ViewName(int view);
void        reasixty_setUf1JogMode(int mode);
// The UF8 encoder mode and its picker ring (ENC PUSH held + encoder). The zoom
// pad and ENC PUSH carry a binding per mode; the editor follows the live mode
// and switching there switches the surface, like the UF1 jog dropdown.
int         reasixty_uf8EncoderMode();
void        reasixty_setUf8EncoderMode(int mode);
int         reasixty_uf8EncoderSeqAt(int pos);
bool        reasixty_uf8EncoderModeVisible(int modeInt);
void        reasixty_setUf8EncoderModeVisible(int modeInt, bool on);
void        reasixty_uf8EncoderMoveSeq(int pos, int dir);
void reasixty_identifyUf8();
void reasixty_identifyUc1();
bool reasixty_selFollowsColor();
void reasixty_setSelFollowsColor(bool follow);
bool reasixty_grAnyFx();
void reasixty_setGrAnyFx(bool enabled);
bool reasixty_grCombineUf8();
void reasixty_setGrCombineUf8(bool on);
bool reasixty_csFav(int slot, std::string& addName, std::string& label);
int  reasixty_csFavSlotOf(const char* addName);
void reasixty_setCsFav(int slot, const char* addName, const char* label);
void reasixty_clearCsFavByName(const char* addName);
// Favourite slots whose plug-in no longer has a map. Returns the count; clears
// them only when `apply`. Lets the delete dialog say what it took with it, and
// the Favourites pane offer the same clean-up after the fact.
int  reasixty_pruneDanglingFavourites(bool apply);
int  reasixty_csFavSlotMatching(const char* addName);
bool reasixty_bcFav(int slot, std::string& addName, std::string& label);
void reasixty_setBcFav(int slot, const char* addName, const char* label);
void reasixty_clearBcFavByName(const char* addName);
int  reasixty_bcFavSlotMatching(const char* addName);
// Favourite resolvers — base bank (project/global) + full chain (named set).
bool baseCsFav(int slot, std::string& addName, std::string& label);
bool baseBcFav(int slot, std::string& addName, std::string& label);
bool resolveCsFav(int slot, std::string& addName, std::string& label);
bool resolveBcFav(int slot, std::string& addName, std::string& label);
void favSetCsFav(int slot, const char* addName, const char* label);
void favSetBcFav(int slot, const char* addName, const char* label);
void favClearCsFavByName(const char* addName);
void favClearBcFavByName(const char* addName);
bool reasixty_grCombineUc1();
void reasixty_setGrCombineUc1(bool on);
bool reasixty_insertMarkers();
void reasixty_setInsertMarkers(bool on);
int  reasixty_insertMarkerStyle();
void reasixty_setInsertMarkerStyle(int style);
bool reasixty_assignmentHud();
void reasixty_setAssignmentHud(bool on);
bool reasixty_assignmentHudRunning();
bool reasixty_focusedPanel();
void reasixty_setFocusedPanel(bool on);
bool reasixty_focusedPanelRunning();
bool reasixty_modeBanner();
void reasixty_setModeBanner(bool on);
bool reasixty_modeBannerRunning();
int    reasixty_overlayCsColor();
void   reasixty_setOverlayCsColor(int rgb);
int    reasixty_overlayBcColor();
void   reasixty_setOverlayBcColor(int rgb);
int    reasixty_overlaySelColor();
void   reasixty_setOverlaySelColor(int rgb);
// Dynamic-bank config: FX-bank gesture scheme + Track-Colours palette.
int      reasixty_fxBankOp(int gesture);
void     reasixty_setFxBankOp(int gesture, int op);
int      reasixty_pgBankOp(int gesture);
void     reasixty_setPgBankOp(int gesture, int op);
uint32_t reasixty_trackBankColour(int i);
void     reasixty_setTrackBankColour(int i, uint32_t rgb);
std::string reasixty_trackBankColourName(int i);
void     reasixty_setTrackBankColourName(int i, const char* name);
int      reasixty_dynBankCtrl(int kind);
void     reasixty_setDynBankCtrl(int kind, int ctrl);
double reasixty_overlayFillAlpha();
void   reasixty_setOverlayFillAlpha(double a);
double reasixty_overlayLineAlpha();
void   reasixty_setOverlayLineAlpha(double a);
int    reasixty_overlayRowHeight();
void   reasixty_setOverlayRowHeight(int px);
int    reasixty_overlayTopPad();
void   reasixty_setOverlayTopPad(int px);
bool   reasixty_toggleInsertsOverlay();
bool   reasixty_insertsOverlayRunning();
int    reasixty_uc1CalCount(int section);
double reasixty_uc1CalTickDb(int section, int idx);
double reasixty_uc1CalGet(int section, int idx);
// Factory baseline + user delta: what the DEVICE actually applies, so the
// FX-Learn live readout can show the same number the needle gets.
double reasixty_uc1CalEffective(int section, int idx);
void   reasixty_uc1CalSet(int section, int idx, double newVal);
void   reasixty_uc1CalResetSection(int section);
int    reasixty_uc1CalActiveTest();
void   reasixty_uc1SetCalActiveTest(int enc);
bool reasixty_trackSelFollowsParam();
void reasixty_setTrackSelFollowsParam(bool follow);
bool reasixty_touchSelectsChannel();
void reasixty_setTouchSelectsChannel(bool on);
bool reasixty_uc1ShowMasterAsTrack0();
void reasixty_setUc1ShowMasterAsTrack0(bool on);
bool reasixty_masterPinShift();
void reasixty_setMasterPinShift(bool shift);
bool reasixty_cycleEngagesUf8();
void reasixty_setCycleEngagesUf8(bool on);
void        reasixty_selsetRecallToggle(int slot);
bool reasixty_altDragSnapBack();
void reasixty_setAltDragSnapBack(bool on);
bool reasixty_hideOfflineFx();
void reasixty_setHideOfflineFx(bool on);
bool reasixty_wrapPluginCycle();
void reasixty_setWrapPluginCycle(bool on);
bool reasixty_jsfxGridFine();
void reasixty_setJsfxGridFine(bool on);
bool reasixty_uf1EqGraphLearned(); void reasixty_setUf1EqGraphLearned(bool on);
bool reasixty_paramSwitchesSoftKeyBank(); void reasixty_setParamSwitchesSoftKeyBank(bool on);
bool reasixty_layersQuicksOnly(); void reasixty_setLayersQuicksOnly(bool on);
bool reasixty_keyboardShiftModifier();
void reasixty_setKeyboardShiftModifier(bool on);
bool reasixty_keyboardCmdModifier();
void reasixty_setKeyboardCmdModifier(bool on);
bool reasixty_keyboardCtrlModifier();
void reasixty_setKeyboardCtrlModifier(bool on);
bool reasixty_fxLayerOptionEnable();
void reasixty_setFxLayerOptionEnable(bool on);
bool reasixty_fxLayerControlEnable();
void reasixty_setFxLayerControlEnable(bool on);
bool reasixty_fxLayerCtrlOptEnable();
void reasixty_setFxLayerCtrlOptEnable(bool on);
int  reasixty_fxLearnActiveLayer();   // current held-modifier layer (HUD badge)
bool reasixty_activeFocusedFx(int* outTrIdx, int* outFxIdx);  // surface's active FX
bool reasixty_shiftFineMode();
void reasixty_setShiftFineMode(bool on);
double reasixty_knobSpeedUf8();
void   reasixty_setKnobSpeedUf8(double v);
double reasixty_knobSpeedUc1();
void   reasixty_setKnobSpeedUc1(double v);
double reasixty_fineFactorUf8();
void   reasixty_setFineFactorUf8(double v);
double reasixty_fineFactorUc1();
void   reasixty_setFineFactorUc1(double v);
double reasixty_notchZone();
void   reasixty_setNotchZone(double v);
double reasixty_notchFineStep();
void   reasixty_setNotchFineStep(double v);
double reasixty_notchHold();
void   reasixty_setNotchHold(double v);
int  reasixty_theme();
void reasixty_setTheme(int t);
int  reasixty_fontScale();
void reasixty_setFontScale(int s);
bool reasixty_tcpFollowsSelection();
void reasixty_setTcpFollowsSelection(bool on);
bool reasixty_bankScrollByOne();
void reasixty_setBankScrollByOne(bool on);
bool reasixty_bankFollowsSelection();
void reasixty_setBankFollowsSelection(bool on);
int  reasixty_visibilityFollow();
void reasixty_setVisibilityFollow(int v);
bool reasixty_pinnedSurvivesBanking();
void reasixty_setPinnedSurvivesBanking(bool v);
int  reasixty_uiSpelling();
void reasixty_setUiSpelling(int v);
const char* reasixty_sp(const char* uk, const char* us);
bool reasixty_uf1Connected();
bool reasixty_stripFollowsFocusedFx();
void reasixty_setStripFollowsFocusedFx(bool follow);
bool reasixty_pluginGuiFollowsInstance();
bool reasixty_uf1StripKeyWithGui();
void reasixty_setUf1StripKeyWithGui(bool withGui);
void reasixty_setPluginGuiFollowsInstance(bool follow);
bool reasixty_pluginGuiPinPos();
void reasixty_setPluginGuiPinPos(bool on);
void reasixty_getPluginGuiPin(int* x, int* y);
bool reasixty_capturePluginGuiPin();
bool reasixty_pluginGuiPinCenter();
void reasixty_setPluginGuiPinCenter(bool on);
bool reasixty_fxChainPinPos();
void reasixty_setFxChainPinPos(bool on);
void reasixty_getFxChainPin(int* x, int* y);
bool reasixty_captureFxChainPin();
bool reasixty_fxChainPinCenter();
void reasixty_setFxChainPinCenter(bool on);
bool reasixty_folderMode();
void reasixty_setFolderMode(bool on);
bool reasixty_showOnlySelected();
void reasixty_setShowOnlySelected(bool on);
// Per-meter peak fall rate (meterId: 0 = UC1 In, 1 = UC1 Out, 2 = UF8 strips).
double reasixty_meterFall(int meterId);             // dB/s
void   reasixty_setMeterFall(int meterId, double v);
void   reasixty_copyMeter(int fromId, int toId);
int  reasixty_trackNameMode();
void reasixty_setTrackNameMode(int mode);
void reasixty_exportDiagnostic();  // shows confirmation dialog itself
// Stock SSL plug-in soft-key labels for the read-only tabs.
// domain: 0 = ChannelStrip, 1 = BusComp.
const char* const* reasixty_softkeyStockLabels(int domain, int bank);
int                reasixty_softkeyStockBankCount();
int                reasixty_focusedDomain();
int                reasixty_activeUserBank();
int                reasixty_activeQuickFor(int layer);
int                reasixty_activeSubBankFor(int layer);
int                reasixty_engagedQuickFor(int layer);
// Move the engaged bank from the EDITOR while UF8 Plugin Mode has the hardware
// builtins locked out (no-ops otherwise — the dispatch already did it).
void               reasixty_editorEngageQuickIfLocked(int layer, int quick);
void               reasixty_editorEngageSubBankIfLocked(int subBank);
// Pinned startup soft-key bank (fixed user-Quick engaged at boot).
bool               reasixty_startupBank(int* layer, int* quick, int* sub);
void               reasixty_setStartupBank(bool on, int layer, int quick, int sub);
const char*        reasixty_userBankSlotLabel(int bank, int slot);
// Currently active SSL soft-key PAGE bank — used by the schematic
// to highlight the matching V-POT/Bank tile and by the per-binding
// editor header to surface the live bank context.
int                reasixty_softkeyCurrentBank();
int                reasixty_softKeyBankRaw();
void               reasixty_setSoftKeyBank(int bank);
// Bindings save/load to user-chosen path. Both spawn a native file
// dialog and persist via uf8::bindings::exportLayerTo / importLayerFrom
// for the layer index passed in. Returns true on success, false on
// cancel or I/O error.
bool reasixty_exportLayerViaDialog(int layer);
std::string reasixty_fxLearnExportViaDialog(std::string* errOut);
bool reasixty_fxLearnImportViaDialog(std::string* errOut);
// Single shared mapping (.rea60map) — one map, never a setup bundle.
std::string reasixty_mapShareExportViaDialog(
    const uf8::user_plugins::MapShare& share, std::string* errOut);
bool reasixty_mapShareImportViaDialog(uf8::user_plugins::MapShare* out,
                                      std::string* errOut);
bool reasixty_importLayerViaDialog(int layer);
bool reasixty_exportUc1ViaDialog(int layer);
bool reasixty_importUc1ViaDialog(int layer);
void reasixty_onActiveLayerChanged();

// UF8 Plugin Mode fader-bank bridge (defined in main.cpp).
// reasixty_uf8FaderBank() returns the clamped live hardware value;
// reasixty_setUf8FaderBank(fb) writes it (clamped). FX-Learn editor's
// Fader Bank 1/2 tab uses both for bidirectional sync.
int  reasixty_uf8FaderBank();
void reasixty_setUf8FaderBank(int fb);

namespace uf8 {

namespace {
// Surface bits, same order as bindings::builtinDeviceMask() and main.cpp's
// kSeenUf8/Uc1/Uf1.
constexpr int kDevUf8 = 0b001;
constexpr int kDevUc1 = 0b010;
constexpr int kDevUf1 = 0b100;
inline bool showsDev(int mask) { return reasixty_settingsShowsDevice(mask); }
}  // namespace

// Scale a design-time pixel width by the active font-size ratio so
// fixed-width input fields, combos, and table columns still fit their
// text at the user's chosen Font Size (Appearance tab). Reference size
// is the "Normal" preset (14 px) that all hardcoded widths were tuned
// for. Frank 2026-05-22.
// ---- Additive search matching (shared by every Settings search field) -------
// The rule itself lives in SearchMatch.h, where the web settings window's
// panes use it too: every token of the query somewhere in the text, any order.
static std::vector<std::string> searchTokensLower_(const char* q)
{
    return uf8::search::tokensLower(q);
}
// Convenience: lowercases the haystack for you, then token-AND matches.
static bool searchAllTokensCI_(const std::vector<std::string>& toks,
                               const std::string& hay)
{
    return uf8::search::allTokensCI(toks, hay);
}

// ⇨ WHICH UF1 BANKS THE EDITOR IS ON: the DAW view's ten (0..9), or the ten of
// one side-car mode (uf1SideCarBankBase(set)..), all in the same store. Every
// place the editor used to ask reasixty_uf1SoftBank() for "the bank being
// edited" asks uf1EditLiveBank_() now, and gets the ABSOLUTE index.
// -1 = DAW, else a side-car set (Bindings.h, kUf1SideCarSet*).
static int g_uf1BankSet = -1;
static const char* uf1BankSetName_(int set)
{
    switch (set) {
        case uf8::bindings::kUf1SideCarSetRme:  return "Side-Car: RME";
        default:                                return "DAW";
    }
}
static int uf1EditBankBase_()
{
    return g_uf1BankSet < 0 ? 0 : uf8::bindings::uf1SideCarBankBase(g_uf1BankSet);
}
static int uf1EditLiveBank_()
{
    return g_uf1BankSet < 0 ? reasixty_uf1SoftBank()
                            : uf1EditBankBase_() + reasixty_uf1SideCarBank(g_uf1BankSet);
}
static void uf1EditSetLiveBank_(int absBank)
{
    if (g_uf1BankSet < 0) reasixty_setUf1SoftBank(absBank);
    else reasixty_setUf1SideCarBank(g_uf1BankSet, absBank - uf1EditBankBase_());
}

// ---- Bindings -------------------------------------------------------------
// Consolidates docs/bindings.md §"Config UI Sketch (ReaImGui)" + §"Binding
// Types" + §"Builtin Action Catalogue (v1)", augmented with SSL-equivalent
// rows from docs/ssl-360-settings-inventory.md.
//
// Persistence: ~/Library/Application Support/REAPER/rea_sixty/bindings.json
// Sections (single scroll):
//   - Per-strip buttons       (Select / Mute / Solo / Rec / V-Pot press)
//   - Transport               (Play / Stop / Rec / RW / FF — REAPER actions)
//   - Global buttons          (Bank L/R, Channel L/R, Flip, Layer cycle)
//   - 3 Quick Keys            (UF8 left-side QUICK row)
//   - 2 Foot-switches         (UF8 back-panel TRS jacks, ids 0x00 / 0x01)
//   - Layer-scoped soft-keys  (per active layer)
//   - Learn button (top right)
namespace {

using uf8::bindings::ButtonId;

// Short button-face label shown over the schematic (≈ what's printed on
// the physical UF8 silk-screen). Used by the editor header too.
const char* hwFaceLabel(ButtonId id)
{
    // A per-mode id wears its physical key's face. Folded here once instead of
    // a case per mode: the UF1 cross's Fades ids were missing from the list
    // below and showed their JSON names.
    if (ButtonId base; uf8::bindings::splitPerModeNavId(id, &base, nullptr)
                       || uf8::bindings::splitPerEncModeUf8Id(id, &base, nullptr))
        id = base;
    switch (id) {
        case ButtonId::BankLeft:    return "BANK \xE2\x97\x82";
        case ButtonId::BankRight:   return "BANK \xE2\x96\xB8";
        case ButtonId::PageLeft:    return "PAGE \xE2\x97\x82";
        case ButtonId::PageRight:   return "PAGE \xE2\x96\xB8";
        case ButtonId::Layer1:      return "1";
        case ButtonId::Layer2:      return "2";
        case ButtonId::Layer3:      return "3";
        case ButtonId::Quick1:      return "1";
        case ButtonId::Quick2:      return "2";
        case ButtonId::Quick3:      return "3";
        case ButtonId::PluginBtn:   return "PLUGIN";
        case ButtonId::Flip:        return "FLIP";
        case ButtonId::Pan:         return "PAN";
        case ButtonId::Fine:        return "FINE";
        case ButtonId::Btn360:      return "360\xC2\xB0";
        case ButtonId::AutoOff:     return "OFF";
        case ButtonId::AutoRead:    return "READ";
        case ButtonId::AutoWrite:   return "WRITE";
        case ButtonId::AutoTrim:    return "TRIM";
        case ButtonId::AutoLatch:   return "LATCH";
        case ButtonId::AutoTouch:   return "TOUCH";
        case ButtonId::ZoomUp:      return "\xE2\x96\xB2";
        case ButtonId::ZoomDown:    return "\xE2\x96\xBC";
        case ButtonId::ZoomLeft:    return "\xE2\x97\x82";
        case ButtonId::ZoomRight:   return "\xE2\x96\xB8";
        case ButtonId::ZoomCenter:  return "\xE2\x97\x8F";
        case ButtonId::Nav:         return "NAV";
        case ButtonId::Nudge:       return "NUDGE";
        case ButtonId::EncFocus:    return "FOCUS";
        case ButtonId::ChannelPush: return "ENC PUSH";
        case ButtonId::Channel:     return "CHANNEL";
        case ButtonId::SendPlugin1: return "S/P 1";
        case ButtonId::SendPlugin2: return "S/P 2";
        case ButtonId::SendPlugin3: return "S/P 3";
        case ButtonId::SendPlugin4: return "S/P 4";
        case ButtonId::SendPlugin5: return "S/P 5";
        case ButtonId::SendPlugin6: return "S/P 6";
        case ButtonId::SendPlugin7: return "S/P 7";
        case ButtonId::SendPlugin8: return "S/P 8";
        case ButtonId::TopSoftKey1: return "Soft-Key 1";
        case ButtonId::TopSoftKey2: return "Soft-Key 2";
        case ButtonId::TopSoftKey3: return "Soft-Key 3";
        case ButtonId::TopSoftKey4: return "Soft-Key 4";
        case ButtonId::TopSoftKey5: return "Soft-Key 5";
        case ButtonId::TopSoftKey6: return "Soft-Key 6";
        case ButtonId::TopSoftKey7: return "Soft-Key 7";
        case ButtonId::TopSoftKey8: return "Soft-Key 8";
        case ButtonId::VPotBank:     return "V-POT";
        case ButtonId::SoftKey1Bank: return "BANK 1";
        case ButtonId::SoftKey2Bank: return "BANK 2";
        case ButtonId::SoftKey3Bank: return "BANK 3";
        case ButtonId::SoftKey4Bank: return "BANK 4";
        case ButtonId::SoftKey5Bank: return "BANK 5";
        case ButtonId::Foot1:       return "FOOT 1";
        case ButtonId::Foot2:       return "FOOT 2";
        case ButtonId::SelectionNorm: return "NORM";
        case ButtonId::SelectionRec:  return "REC";
        case ButtonId::SelectionAuto: return "AUTO";
        case ButtonId::Uf8Select:     return "SEL";
        case ButtonId::ChannelEncoder: return "Channel Encoder";
        case ButtonId::Uc1Encoder1:    return "UC1 Encoder 1";
        case ButtonId::Uc1Encoder2:    return "UC1 Encoder 2";
        case ButtonId::Uc1Encoder2Push: return "UC1 Encoder 2 Push";
        // ---- UF1 ----
        case ButtonId::Uf1ChannelSoftKey: return "SOFT KEY";
        case ButtonId::Uf1DisplaySoft1: return "SOFT KEY 1";
        case ButtonId::Uf1DisplaySoft2: return "SOFT KEY 2";
        case ButtonId::Uf1DisplaySoft3: return "SOFT KEY 3";
        case ButtonId::Uf1DisplaySoft4: return "SOFT KEY 4";
        case ButtonId::Uf1Solo:        return "SOLO";
        case ButtonId::Uf1Cut:         return "CUT";
        case ButtonId::Uf1Sel:         return "SEL";
        case ButtonId::Uf1Flip:        return "FLIP";
        case ButtonId::Uf1Master:      return "MASTER";
        case ButtonId::Uf1Shift:       return "SHIFT";
        case ButtonId::Uf1Btn360:      return "360\xC2\xB0";
        case ButtonId::Uf1Scrub:       return "SCRUB";
        case ButtonId::Uf1FiveToEight: return "5-8";
        case ButtonId::Uf1BankLeft:    return "BANK \xE2\x97\x82";
        case ButtonId::Uf1BankRight:   return "BANK \xE2\x96\xB8";
        case ButtonId::Uf1ArrowLeft:   return "PAGE \xE2\x97\x82";
        case ButtonId::Uf1ArrowRight:  return "PAGE \xE2\x96\xB8";
        case ButtonId::Uf1NavUpPlayhead: case ButtonId::Uf1NavUpScrub:
        case ButtonId::Uf1NavUpItems:    case ButtonId::Uf1NavUpEnvelope:
        case ButtonId::Uf1NavUpRazor:
        case ButtonId::Uf1NavUp:       return "NAV \xE2\x96\xB2";
        case ButtonId::Uf1NavDownPlayhead: case ButtonId::Uf1NavDownScrub:
        case ButtonId::Uf1NavDownItems:    case ButtonId::Uf1NavDownEnvelope:
        case ButtonId::Uf1NavDownRazor:
        case ButtonId::Uf1NavDown:     return "NAV \xE2\x96\xBC";
        case ButtonId::Uf1NavLeftPlayhead: case ButtonId::Uf1NavLeftScrub:
        case ButtonId::Uf1NavLeftItems:    case ButtonId::Uf1NavLeftEnvelope:
        case ButtonId::Uf1NavLeftRazor:
        case ButtonId::Uf1NavLeft:     return "NAV \xE2\x97\x82";
        case ButtonId::Uf1NavRightPlayhead: case ButtonId::Uf1NavRightScrub:
        case ButtonId::Uf1NavRightItems:    case ButtonId::Uf1NavRightEnvelope:
        case ButtonId::Uf1NavRightRazor:
        case ButtonId::Uf1NavRight:    return "NAV \xE2\x96\xB8";
        case ButtonId::Uf1NavCentrePlayhead: case ButtonId::Uf1NavCentreScrub:
        case ButtonId::Uf1NavCentreItems:    case ButtonId::Uf1NavCentreEnvelope:
        case ButtonId::Uf1NavCentreRazor:
        case ButtonId::Uf1NavCentre:   return "NAV \xE2\x97\x8F";
        case ButtonId::Uf1Play:        return "PLAY";
        case ButtonId::Uf1Stop:        return "STOP";
        case ButtonId::Uf1Rec:         return "REC";
        case ButtonId::Uf1Rwd:         return "RWD";
        case ButtonId::Uf1Ffw:         return "FFW";
        case ButtonId::Uf1Cycle:       return "CYCLE";
        case ButtonId::Uf1Click:       return "CLICK";
        case ButtonId::Uf1SecLeft:     return "SEC \xE2\x97\x82";
        case ButtonId::Uf1SecRight:    return "SEC \xE2\x96\xB8";
        case ButtonId::Uf1SecKey1:     return "SEC 1";
        case ButtonId::Uf1SecKey2:     return "SEC 2";
        case ButtonId::Uf1VpotAbovePush: return "V-POT PUSH";
        case ButtonId::Uf1Vpot1Push:   return "V-POT 1 PUSH";
        case ButtonId::Uf1Vpot2Push:   return "V-POT 2 PUSH";
        case ButtonId::Uf1Vpot3Push:   return "V-POT 3 PUSH";
        case ButtonId::Uf1Vpot4Push:   return "V-POT 4 PUSH";
        case ButtonId::Uf1ChannelPush: return "ENC PUSH";
        case ButtonId::Uf1Jog:         return "JOG";
        case ButtonId::Uf1JogUser1Left: return "JOG User 1, turn left";
        case ButtonId::Uf1JogUser1Right: return "JOG User 1, turn right";
        case ButtonId::Uf1JogUser2Left: return "JOG User 2, turn left";
        case ButtonId::Uf1JogUser2Right: return "JOG User 2, turn right";
        case ButtonId::Uf1JogUser3Left: return "JOG User 3, turn left";
        case ButtonId::Uf1JogUser3Right: return "JOG User 3, turn right";
        case ButtonId::Uf1JogUser4Left: return "JOG User 4, turn left";
        case ButtonId::Uf1JogUser4Right: return "JOG User 4, turn right";
        case ButtonId::Uf1JogUser5Left: return "JOG User 5, turn left";
        case ButtonId::Uf1JogUser5Right: return "JOG User 5, turn right";
        case ButtonId::Uf1JogUser6Left: return "JOG User 6, turn left";
        case ButtonId::Uf1JogUser6Right: return "JOG User 6, turn right";
        case ButtonId::Uf1JogUser7Left: return "JOG User 7, turn left";
        case ButtonId::Uf1JogUser7Right: return "JOG User 7, turn right";
        case ButtonId::Uf1JogUser8Left: return "JOG User 8, turn left";
        case ButtonId::Uf1JogUser8Right: return "JOG User 8, turn right";
        case ButtonId::Uf1ChannelEncoder: return "Channel Encoder";
        case ButtonId::Uf1Foot1:       return "FOOT 1";
        case ButtonId::Uf1Foot2:       return "FOOT 2";
        default:                     return uf8::bindings::toName(id);
    }
}

// Right-click "Copy / Paste binding" clipboard, shared between the UF8
// and UC1 schematic tabs. Right-clicking a binding tile captures the
// Binding into s_bindingClipboard; pasting writes it to whichever
// tile was right-clicked next. Frank 2026-05-15. The Binding struct
// holds behavior, label, both LED state pairs, the 4×2 modifier
// action matrix (with extraSteps + per-slot LedOverride) and the
// ledShowWhenEmpty toggle — a full deep copy.
uf8::bindings::Binding  s_bindingClipboard;
bool                    s_bindingClipboardFull = false;

// ⇨ A SOFT-KEY DOES NOT LIVE IN THE LAYER MAP.
// Copy/Paste used getBinding/setBinding for every tile, which is right for an
// ordinary button and wrong for the two kinds of soft-key: the UF8 top-soft-keys
// live in the user-Quick store at (layer, quick, sub-bank, slot), the UF1 display
// soft-keys in the bank store at (bank, slot). So the menu was copying and
// pasting an empty layer binding nobody reads, and nothing appeared to happen
// (Frank 2026-08-18). These two route to the right store.
//
// The clipboard carries ONE modifier set, matching the presets: you see the
// Shift set, you copy the Shift set.
// Which modifier LAYER the soft-key editors are showing. A bank has four of
// them: Plain, Shift, Cmd, Ctrl. Picking one here points the eight (or four)
// scribble previews AND the slot editor at that layer, which is how the surface
// itself behaves when you hold the modifier.
//
// It belongs to the BANK, not to a key: you are looking at bank 1 and you switch
// it to its Shift layer, exactly as holding Shift on the hardware does (Frank
// 2026-08-18: he is on soft-key bank 1 seeing the labels without a modifier;
// pressing Shift shows him bank 1 with Shift. Same bank, other layer). An
// earlier cut put four radio buttons on every individual key; that was the same
// data seen through the wrong lens.
static int g_slotEditModIdx = 0;

// ---- Dragging in the soft-key matrices ------------------------------------
// Drop on a place and the two swap, so nothing is lost and an empty target is a
// plain move: this page has no undo. Cmd held at the drop (ALT on Windows) copies
// instead. The store side is uf8::bindings::dropBank and its siblings.
// What a drop does with these modifiers held, and the words for it while the
// drag is under way. The web page reports the modifiers its drop came with.
static uf8::bindings::SoftKeyDrop softKeyDropFor_(bool cmd, bool alt)
{
    using uf8::bindings::SoftKeyDrop;
#if defined(__APPLE__)
    (void)alt;
    return cmd ? SoftKeyDrop::Copy : SoftKeyDrop::Swap;
#else
    (void)cmd;
    return alt ? SoftKeyDrop::Copy : SoftKeyDrop::Swap;
#endif
}
static std::string softKeyDragTextFor_(uf8::bindings::SoftKeyDrop drop, const std::string& what)
{
    return (drop == uf8::bindings::SoftKeyDrop::Copy ? "Copy " : "Move ") + what;
}
// How long a drag rests on a page, layer or bank switch before the page
// switches there, so the drop lands on the page it opened (FX Learn, forum list
// 2026-12-14, #22). The web window's page waits this long (dwellMs).
constexpr double kDragDwellSeconds = 0.45;

// NOT called "layer" anywhere the user can see it — that word already means
// the surface layers 1-3 (Frank 2026-08-18). These are modifiers.
static const char* const kModifierName_[2] = { "Plain", "Shift" };

bool ctxIsSoftKey_(uf8::bindings::ButtonId id)
{
    using namespace uf8::bindings;
    return (id >= ButtonId::TopSoftKey1 && id <= ButtonId::TopSoftKey8)
        || (id >= ButtonId::Uf1DisplaySoft1 && id <= ButtonId::Uf1DisplaySoft4);
}
// ⛔ WHICH LAYER A KEY IS EDITED ON. Two answers, and the editor has to give
// the one the surface gives. A soft-key slot lives in a Quick's set, so it is
// on the Quick layer. Every other key follows dispatch (applyLayerOption):
// under "Layers switch Quicks only" that is Layer 1, except the layer's own
// selector keys (Quick 1-3, V-POT and Soft 1-5 Bank), which stay on the layer
// the surface is on. The editor took getActiveLayer for all of them, so on
// Layer 2 it wrote Quick 1 into Layer 1, and Layer 1's Quick 1 then jumped to
// Layer 2 (forum report 2026-10-12, since 19140df3).
int ctxSoftKeyLayer_()
{
    return uf8::bindings::getQuickLayer();
}
uf8::bindings::Binding ctxReadBinding_(uf8::bindings::ButtonId id,
                                       int quick, int subBank)
{
    using namespace uf8::bindings;
    if (id >= ButtonId::TopSoftKey1 && id <= ButtonId::TopSoftKey8) {
        const int slot = static_cast<int>(id) - static_cast<int>(ButtonId::TopSoftKey1);
        if (quick >= 0) return getUserQuickSlot(ctxSoftKeyLayer_(), quick, subBank, slot);
        return Binding{};
    }
    if (id >= ButtonId::Uf1DisplaySoft1 && id <= ButtonId::Uf1DisplaySoft4) {
        const int slot = static_cast<int>(id) - static_cast<int>(ButtonId::Uf1DisplaySoft1);
        return getUf1SoftBankSlot(uf1EditLiveBank_(), slot);
    }
    return getBinding(layerForButton(id), id);
}
void ctxWriteBinding_(uf8::bindings::ButtonId id,
                      int quick, int subBank, const uf8::bindings::Binding& bd)
{
    using namespace uf8::bindings;
    if (id >= ButtonId::TopSoftKey1 && id <= ButtonId::TopSoftKey8) {
        const int slot = static_cast<int>(id) - static_cast<int>(ButtonId::TopSoftKey1);
        if (quick >= 0) setUserQuickSlot(ctxSoftKeyLayer_(), quick, subBank, slot, bd);
        return;
    }
    if (id >= ButtonId::Uf1DisplaySoft1 && id <= ButtonId::Uf1DisplaySoft4) {
        const int slot = static_cast<int>(id) - static_cast<int>(ButtonId::Uf1DisplaySoft1);
        setUf1SoftBankSlot(uf1EditLiveBank_(), slot, bd);
        return;
    }
    setBinding(layerForButton(id), id, bd);
}

// ---- Dragging a key onto another in the Bindings schematics ---------------
// Frank 2026-12-14 (forum list #23): a key drags onto a key of the SAME family
// and the two bindings swap, so an empty target is a move; Cmd (Alt on Windows
// and Linux) copies. The families, per surface:
//   UF8: the automation row, the SEND / PLUGIN grid
//   UC1: the two encoder rotations, the keys (360, MAGNIFY, Encoder 2 push)
//   UF1: the six secondary keys, the transport, the foot-switches, the cross
// A key with a binding per view or per jog object swaps only the binding the
// schematic shows, because its tile carries that id. Hand-made like the
// soft-key drag in drawUf8Vector: the schematic is one item.
bool bindingHasAnyAction_(const uf8::bindings::Binding& bd);   // below
int bindDragFamily_(uf8::bindings::ButtonId id)
{
    using namespace uf8::bindings;
    auto in = [id](ButtonId a, ButtonId b) {
        return static_cast<int>(id) >= static_cast<int>(a)
            && static_cast<int>(id) <= static_cast<int>(b);
    };
    if (in(ButtonId::AutoOff, ButtonId::AutoTouch))          return 1;
    if (in(ButtonId::SendPlugin1, ButtonId::SendPlugin8))    return 2;
    if (id == ButtonId::Uc1Encoder1 || id == ButtonId::Uc1Encoder2) return 3;
    if (id == ButtonId::Uc1Magnifier || id == ButtonId::Uc1Btn360
     || id == ButtonId::Uc1Encoder2Push)                     return 4;
    if (id == ButtonId::Uf1SecLeft || id == ButtonId::Uf1SecRight
     || id == ButtonId::Uf1Cycle   || id == ButtonId::Uf1Click
     || id == ButtonId::Uf1SecKey1 || id == ButtonId::Uf1SecKey2) return 5;
    if (in(ButtonId::Uf1Rwd, ButtonId::Uf1Rec))              return 6;
    if (id == ButtonId::Uf1Foot1 || id == ButtonId::Uf1Foot2) return 7;
    if (in(ButtonId::Uf1NavUp, ButtonId::Uf1NavDown)
     || in(ButtonId::Uf1NavUpPlayhead, ButtonId::Uf1NavDownUser8)) return 8;
    return 0;
}
// A key that can be picked up: one of a family, and bound.
bool bindDragStarts_(uf8::bindings::ButtonId id)
{
    return bindDragFamily_(id) && bindingHasAnyAction_(ctxReadBinding_(id, -1, 0));
}
// `from` dropped on `over`: the two bindings swap, so an empty target is a
// move; a copy leaves `from` as it was.
void bindDragDrop_(uf8::bindings::ButtonId from, uf8::bindings::ButtonId over,
                   uf8::bindings::SoftKeyDrop drop)
{
    const auto a = ctxReadBinding_(from, -1, 0);
    const auto b = ctxReadBinding_(over, -1, 0);
    ctxWriteBinding_(over, -1, 0, a);
    if (drop != uf8::bindings::SoftKeyDrop::Copy)
        ctxWriteBinding_(from, -1, 0, b);
}
// What is being dragged, in the hint: "Move binding" / "Copy binding".
const char* const kBindDragWhat_ = "binding";

// ---- the tile menu's rules, for both settings windows ----------------------
// What "Copy binding", "Paste binding" and "Reset binding to factory default"
// do and when they can be picked. `quick` / `subBank`: the engaged bank a UF8
// soft-key's slot is read from (-1 / 0 on the UC1 and the UF1).
void ctxCopyBinding_(uf8::bindings::ButtonId id, int quick, int subBank)
{
    s_bindingClipboard = ctxReadBinding_(id, quick, subBank);
    // The clipboard keeps the WHOLE binding; Paste decides which set to take
    // from it. Stubbing it down to one set here meant pasting onto an
    // ordinary button wiped that button's colours and its other slots.
    s_bindingClipboardFull = true;
}
// ⇨ THE SUB-BANK CELLS TAKE NO PASTE.
// Their action is a hard invariant: upgradeSanitizeBankAndQuickActions_
// rewrites all six back to softkey_bank_select on every single load, which
// is what keeps a corrupted cell from leaving a bank dark (Frank 2026-05-13).
// So a paste onto one was accepted, saved, and silently undone at the next
// start. Refusing it says the same thing out loud, the way the dynamic-bank
// slot editor now refuses assignments that could never fire.
bool ctxPasteEnabled_(uf8::bindings::ButtonId id)
{
    using namespace uf8::bindings;
    const bool ctxIsBankCell = id == ButtonId::VPotBank
        || (id >= ButtonId::SoftKey1Bank && id <= ButtonId::SoftKey5Bank);
    return s_bindingClipboardFull && id != ButtonId::None && !ctxIsBankCell;
}
void ctxPasteBinding_(uf8::bindings::ButtonId id, int quick, int subBank)
{
    if (ctxIsSoftKey_(id)) {
        // Merge into the destination's set, leaving the other one alone.
        auto dst = ctxReadBinding_(id, quick, subBank);
        const int m = g_slotEditModIdx;
        dst.shortPress[m]  = s_bindingClipboard.shortPress[m];
        dst.longPress[m]   = s_bindingClipboard.longPress[m];
        dst.doublePress[m] = s_bindingClipboard.doublePress[m];
        if (m == 0) {
            // Everything that belongs to the KEY rather than to a set:
            // name, behaviour, LED. Dropping these made paste lose colours
            // and long presses it used to carry.
            dst.label          = s_bindingClipboard.label;
            dst.labelIsUserSet = s_bindingClipboard.labelIsUserSet;
            dst.behavior       = s_bindingClipboard.behavior;
            dst.hasLongPress   = s_bindingClipboard.hasLongPress;
            dst.hasDoublePress = s_bindingClipboard.hasDoublePress;
            dst.brightness         = s_bindingClipboard.brightness;
            dst.inactiveBrightness = s_bindingClipboard.inactiveBrightness;
            dst.ledShowWhenEmpty   = s_bindingClipboard.ledShowWhenEmpty;
            for (int c = 0; c < 3; ++c) {
                dst.color[c]         = s_bindingClipboard.color[c];
                dst.inactiveColor[c] = s_bindingClipboard.inactiveColor[c];
            }
        } else if (dst.shortPress[m].label.empty()) {
            dst.shortPress[m].label = s_bindingClipboard.label;
        }
        ctxWriteBinding_(id, quick, subBank, dst);
    } else {
        ctxWriteBinding_(id, quick, subBank, s_bindingClipboard);
    }
}
// Reset only the right-clicked binding to its factory default. Soft-keys are
// excluded: resetBindingToDefault works on the LAYER map, and a soft-key does
// not live there, so on those tiles it would have quietly done nothing to the
// slot and something to a binding nobody reads. They ship empty anyway, so
// "clear" is what a reset would mean, and that is the editor's Clear button.
bool ctxResetEnabled_(uf8::bindings::ButtonId id)
{
    return id != uf8::bindings::ButtonId::None && !ctxIsSoftKey_(id);
}
void ctxResetBinding_(uf8::bindings::ButtonId id)
{
    uf8::bindings::resetBindingToDefault(uf8::bindings::layerForButton(id), id);
}

// LED colour of one top-soft-key, as the hardware would light it, or 0 when the
// tile should stay the schematic's neutral grey. Four rules, all Frank's
// (2026-09-02):
//   • the ACTIVE colour, the one you see when the key is lit;
//   • it follows the modifier set the matrix is showing, because a key can be
//     red on Plain and blue on Shift — the override lives on the ActionSlot;
//   • white is "no colour": it is the factory default on every unset key, and
//     eight white tiles would be louder than the grey they replace;
//   • a DYNAMIC bank computes its colours from the focused track, which this
//     panel has no access to, so it colours nothing rather than guessing —
//     the same reason it draws the kind's name instead of stale labels.
static uint32_t softKeyLedTint_(int layer, int quick, int sub, int slotIdx,
                                int mod)
{
    using namespace uf8::bindings;
    if (layer < 0 || layer > 2 || quick < 0 || quick > 2) return 0;
    if (sub < 0 || sub >= kSubBanksPerQuick) return 0;
    if (mod < 0 || mod >= kSoftKeyModifierSets) return 0;
    bool dynOwnsSet = false;
    const auto kind = getSubBankDynamicFor(layer, quick, sub, mod, &dynOwnsSet);
    const Binding bd = getUserQuickSlot(layer, quick, sub, slotIdx);
    if (kind != DynamicBankKind::None
        && (dynOwnsSet || !setOwnsDynamicKey(bd, mod)))
        return 0;
    // ⇨ A KEY THAT DOES NOTHING SHOWS NOTHING. A colour sits on the Binding
    // whether or not anything is assigned, so reading it unconditionally
    // painted a red row across an unfinished bank (Frank 2026-09-02).
    // slotIsEmpty is the dispatch question, "does this key DO anything",
    // which is exactly the one worth colouring; the serialisation predicates
    // would say yes to a colour alone.
    if (slotIsEmpty(bd.shortPress[mod])) return 0;
    // ⇨ AND A KEY THAT IS NOT YOURS SHOWS NOTHING EITHER. On Plain, the keys
    // SSL's own rows fill belong to the plug-in, and the hardware lights them
    // from the plug-in's own state, not from this binding's colour. Reading it
    // anyway put four red tiles across SSL's first CS page — a colour that
    // exists in the store and never reaches the surface (Frank 2026-09-02).
    // Every free key there, and the whole Shift set, IS yours and is coloured.
    const int setNo = layerQuickToSoftKeySet(layer, quick);
    if ((setNo == 8 || setNo == 9) && mod == 0
        && reasixty_sslSoftKeySlotOccupied(setNo == 9, sub, slotIdx))
        return 0;
    uint8_t rgb[3] = { 0xFF, 0xFF, 0xFF };
    Brightness bri = Brightness::Bright;
    effectiveLedActive(bd, bd.shortPress[mod], rgb, bri);
    if (rgb[0] == 0xFF && rgb[1] == 0xFF && rgb[2] == 0xFF) return 0;
    // Dim is the hardware's half-lit state, so the tile halves its colour too.
    const int div = (bri == Brightness::Dim) ? 2 : 1;
    return (static_cast<uint32_t>(rgb[0] / div) << 24)
         | (static_cast<uint32_t>(rgb[1] / div) << 16)
         | (static_cast<uint32_t>(rgb[2] / div) << 8) | 0xFF;
}

// True when ANY of the binding's slots (any modifier, short or long)
// carries an action. Used by the schematic to tint bound vs empty tiles.
bool bindingHasAnyAction_(const uf8::bindings::Binding& bd)
{
    using namespace uf8::bindings;
    for (int m = 0; m < kModifierCount; ++m) {
        const auto& sp = bd.shortPress[m];
        if (sp.type != ActionType::Noop || !sp.action.empty()) return true;
        const auto& lp = bd.longPress[m];
        if (lp.type != ActionType::Noop || !lp.action.empty())  return true;
        const auto& dp = bd.doublePress[m];
        if (dp.type != ActionType::Noop || !dp.action.empty())  return true;
    }
    return false;
}

// One-line human description of an action step for the hover tooltip.
// Empty string = no action (Noop / unbound).
std::string describeActionStep_(const uf8::bindings::ActionStep& s)
{
    using namespace uf8::bindings;
    switch (s.type) {
        case ActionType::Noop:    return "";
        case ActionType::Builtin:
            return s.action.empty() ? "" : builtinDisplayName(s.action);
        case ActionType::Reaper:
            return "REAPER: " + (s.label.empty() ? s.action : s.label);
        case ActionType::Keyboard: {
            if (s.action.empty()) return "";
            const auto me = keymacro::parseMacro(s.action);
            if (me.empty()) return "";
            keymacro::KeyChord kc;
            std::string first = keymacro::parseChord(me.front().chord, kc)
                                    ? keymacro::formatChord(kc)
                                    : me.front().chord;
            std::string lbl = "Key: " + first;
            if (me.size() > 1) lbl += " +" + std::to_string(me.size() - 1);
            return lbl;
        }
        case ActionType::Midi:    return "MIDI";
    }
    return "";
}

// The name of a dynamic-bank kind, resolved at CALL time. There are three
// places that show it now (the UF8 Sub-Bank cell editor, the UF1 bank editor,
// and the UF8 slot editor's "this bank is computed" notice), and a shared table
// of `const char*` could not carry the British/American swap: reasixty_sp is a
// runtime lookup, so a `static` table freezes whichever spelling was live the
// first time it was built.
static const char* dynKindLabel_(uf8::bindings::DynamicBankKind k)
{
    using uf8::bindings::DynamicBankKind;
    switch (k) {
        case DynamicBankKind::FxBank:      return "FX (focused track)";
        case DynamicBankKind::ParamGroups: return "Parameter Groups";
        case DynamicBankKind::TrackColours:
            return reasixty_sp("Track Colours", "Track Colors");
        case DynamicBankKind::Favourites:  return "CS / BC Favourites";
        case DynamicBankKind::CsFavourites: return "CS Favourites";
        case DynamicBankKind::BcFavourites: return "BC Favourites";
        case DynamicBankKind::HueScenes:   return "Hue Scenes";
        case DynamicBankKind::DynaMountPresets: return "DynaMount Presets";
        case DynamicBankKind::ObsScenes:   return "OBS Scenes";
        case DynamicBankKind::RmeSnapshots: return "TotalMix Snapshots";
        case DynamicBankKind::RmeLayouts:  return "TotalMix Layouts";
        case DynamicBankKind::SelectionSets: return "Selection Sets";
        case DynamicBankKind::Lanes:       return "Lanes";
        default:                           return "Off (static slots)";
    }
}

// The same label, but "Off" reads differently on a modifier set: there it does
// not mean static slots, it means this set has no bank of its own and takes
// Plain's (getSubBankDynamicFor). Naming both "Off (static slots)" made the
// choice look like it turned the whole bank off.
// ⇨ THE TOTALMIX KINDS ONLY WHERE ORC IS SET UP (Frank 27.09.: nothing of the
// side-car without ORC). Without it there is no TotalMix link and no way to
// switch one on, so a snapshot key would show names and never do anything.
// `cur` stays offered, so a bank already set to one still reads as what it is.
// One answer for all four places that list the kinds.
static bool dynKindOffered_(uf8::bindings::DynamicBankKind k,
                            uf8::bindings::DynamicBankKind cur)
{
    using DK = uf8::bindings::DynamicBankKind;
    if (k != DK::RmeSnapshots && k != DK::RmeLayouts) return true;
    return k == cur || reasixty_rmeAvailable();
}

static const char* dynKindLabelForSet_(uf8::bindings::DynamicBankKind k,
                                       int modIdx)
{
    if (k == uf8::bindings::DynamicBankKind::None && modIdx != 0)
        return "Off (take Plain's bank)";
    return dynKindLabel_(k);
}

// Same, short enough for a scribble cell (the strip LCDs are ~72 px wide).
// The Selection Sets bank's fixed gestures (SelsetBank.h), shown in all three
// bank editors (UF8 bank cell, UF8 slot, UF1 bank). One string, so they agree.
// The Lanes bank's gestures (LaneModel.h lanes::bank), a hover box on the kind
// and paging controls, never a line of grey text (Frank 2026-09-10).
static const char* const kLaneBankGestures_ =
    "Key N is lane N of the selected track. Push plays the lane alone.\n"
    "Shift: the lane joins the lanes that play, or leaves them.\n"
    "Cmd: Comp here from this lane. On a track without lanes, key 1 turns them on.";
static const char* const kDynaPresetGestures_ =
    "Push drives the stands to the preset. Hold: store where they are now into "
    "an empty slot. Shift: store over. Ctrl: clear the slot.";
static const char* const kSelsetBankGestures_ =
    "Push recalls the set (press again to switch it off). Hold: store the "
    "REAPER selection into an empty slot. Shift: store over. Cmd: select "
    "the set's tracks. Ctrl: clear the slot.";

static const char* dynKindShort_(uf8::bindings::DynamicBankKind k)
{
    using uf8::bindings::DynamicBankKind;
    switch (k) {
        case DynamicBankKind::FxBank:      return "FX";
        case DynamicBankKind::ParamGroups: return "GROUPS";
        case DynamicBankKind::TrackColours:
            return reasixty_sp("COLOURS", "COLORS");
        case DynamicBankKind::Favourites:  return "FAVS";
        case DynamicBankKind::CsFavourites: return "CS FAVS";
        case DynamicBankKind::BcFavourites: return "BC FAVS";
        case DynamicBankKind::HueScenes:   return "HUE";
        case DynamicBankKind::DynaMountPresets: return "DYNA";
        case DynamicBankKind::ObsScenes:   return "OBS";
        case DynamicBankKind::RmeSnapshots: return "SNAPSHOTS";
        case DynamicBankKind::RmeLayouts:  return "LAYOUTS";
        case DynamicBankKind::SelectionSets: return "SETS";
        case DynamicBankKind::Lanes:       return "LANES";
        default:                           return "";
    }
}


// The Sub-Bank selector cell for a sub-bank index, and the reverse test.
// A sub-bank cell IS a bank, so the editor's selection may never sit on a
// different one than the engaged bank (see drawBindings).
bool isSubBankCellId_(uf8::bindings::ButtonId id)
{
    using namespace uf8::bindings;
    return id == ButtonId::VPotBank
        || (id >= ButtonId::SoftKey1Bank && id <= ButtonId::SoftKey5Bank);
}

uf8::bindings::ButtonId subBankCellId_(int sbIdx)
{
    using namespace uf8::bindings;
    switch (sbIdx) {
        case 1:  return ButtonId::SoftKey1Bank;
        case 2:  return ButtonId::SoftKey2Bank;
        case 3:  return ButtonId::SoftKey3Bank;
        case 4:  return ButtonId::SoftKey4Bank;
        case 5:  return ButtonId::SoftKey5Bank;
        default: return ButtonId::VPotBank;
    }
}

// Regular bindable button — one the user assigns actions to via the
// per-button binding editor (the getBinding path). Excludes Top-Soft-Keys
// (live labels, userQuicks path) and the structural Layer / Quick /
// Sub-Bank selectors. Gate for the assigned/empty tint + hover tooltip.
// Backlog Stream B scope (Frank 2026-06-22).
bool regularBindable_(ButtonId id)
{
    using namespace uf8::bindings;
    if (id == ButtonId::None) return false;
    if (id >= ButtonId::TopSoftKey1 && id <= ButtonId::TopSoftKey8)
        return false;
    switch (id) {
        // The UF1's four display soft-keys live in the uf1SoftBanks store, not
        // in the layer map, so getBinding always returns an empty Binding for
        // them: the tile could never tint as assigned and the tooltip would have
        // been blank (Frank 2026-08-18). Same exclusion the UF8 top-soft-keys
        // get above, and the mock LCD two rows below already shows their real
        // labels.
        case ButtonId::Uf1DisplaySoft1: case ButtonId::Uf1DisplaySoft2:
        case ButtonId::Uf1DisplaySoft3: case ButtonId::Uf1DisplaySoft4:
        case ButtonId::Layer1: case ButtonId::Layer2: case ButtonId::Layer3:
        case ButtonId::Quick1: case ButtonId::Quick2: case ButtonId::Quick3:
        case ButtonId::VPotBank:
        case ButtonId::SoftKey1Bank: case ButtonId::SoftKey2Bank:
        case ButtonId::SoftKey3Bank: case ButtonId::SoftKey4Bank:
        case ButtonId::SoftKey5Bank:
        case ButtonId::Uf1Jog:   // rotate-only, mode-driven — settings only, no action
            return false;
        default:
            return true;
    }
}

// Build the multi-line hover tooltip for a bound regular button: its
// label, the action on Plain / +Shift / +Cmd / +Ctrl (short press),
// optional long-press, and the behavior. Empty when the button is
// unbound (caller skips the tooltip).
std::string buildBindingTooltip_(int layer, ButtonId id, const char* label)
{
    using namespace uf8::bindings;
    const Binding bd = getBinding(layer, id);
    if (!bindingHasAnyAction_(bd)) return "";

    std::string out = (label && *label) ? label : "(button)";
    const char* modName[kModifierCount] =
        { "Plain", "+Shift", "+Cmd", "+Ctrl" };
    for (int m = 0; m < kModifierCount; ++m) {
        const std::string d = describeActionStep_(bd.shortPress[m]);
        if (d.empty()) continue;
        out += "\n  ";
        out += modName[m];
        out += ": ";
        out += d;
    }
    if (bd.hasLongPress) {
        for (int m = 0; m < kModifierCount; ++m) {
            const std::string d = describeActionStep_(bd.longPress[m]);
            if (d.empty()) continue;
            out += "\n  long";
            if (m > 0) { out += " "; out += modName[m]; }
            out += ": ";
            out += d;
        }
    }
    if (bd.hasDoublePress) {
        for (int m = 0; m < kModifierCount; ++m) {
            const std::string d = describeActionStep_(bd.doublePress[m]);
            if (d.empty()) continue;
            out += "\n  double";
            if (m > 0) { out += " "; out += modName[m]; }
            out += ": ";
            out += d;
        }
    }
    // The key's Press / Toggle, where it offers one (pressModeCombo_).
    if (offersPressChoice(bd, [](const std::string& a, int sec) { return reasixty_actionIsToggle(a, sec); })) {
        out += "\n  [";
        out += pressModeOf(bd) == PressMode::Press ? "Press" : "Toggle";
        out += "]";
    }
    return out;
}

// Render the full UF8 schematic. Click hit-test goes against the
// canvas-wide InvisibleButton; per-rect hits are computed by comparing
// the cached mouse-coords against each button's local rectangle.
// `sel` is updated on click. Layout follows SSL UF8 User Guide page 14
// (numbered controls).
// ⇨ A TILE THAT LEADS OFF THIS LAYER IS ONLY PICKED, NOT PRESSED. Quick and
// bank tiles run their binding on a click (hardware proxy). One that would take
// the surface to another layer is just selected, or the pane jumps with it and
// you edit the other layer's key: the same rule as a press on the hardware
// (BindingsPick.h, forum 2026-10-14).
static bool tileLeavesLayer_(ButtonId id, int activeLayer)
{
    using namespace uf8::bindings;
    const Binding bd = getBinding(layerForButton(id), id);
    const int to = layerTheSlotLeadsTo(
        bd.shortPress[static_cast<int>(currentModifierSnapshot())]);
    return to >= 0 && to != activeLayer;
}

// ⇨ WHAT THE SCRIBBLE STRIP OVER UF8 SOFT-KEY `i` SHOWS in the schematic, for the
// engaged (layer, Quick, sub-bank) and the modifier set the pane is editing
// (g_slotEditModIdx). One rule for the ImGui schematic and the web settings
// window's (the section "for the web settings window" at the end of this file).
static std::string uf8SoftKeyScribble_(int activeLayer, int editQuick, int editSubBank, int i)
{
    static constexpr ButtonId kStripTsk[8] = {
        ButtonId::TopSoftKey1, ButtonId::TopSoftKey2,
        ButtonId::TopSoftKey3, ButtonId::TopSoftKey4,
        ButtonId::TopSoftKey5, ButtonId::TopSoftKey6,
        ButtonId::TopSoftKey7, ButtonId::TopSoftKey8,
    };
    const int sslBank   = reasixty_softkeyCurrentBank();
    const int sslDomain = reasixty_focusedDomain();
    const char* const* sslLabels =
        reasixty_softkeyStockLabels(sslDomain, sslBank);
    const int activeUserBank = reasixty_activeUserBank();
    std::string scribble;
    const bool editIsSslCsBc = (activeLayer == 0 && editQuick <= 1);
    // A DYNAMIC Sub-Bank computes all 8 keys from the focused track, so the
    // stored slot labels below are dead text. Showing them made this panel
    // lie about what the hardware would display (Frank 2026-08-18) — worse
    // than showing nothing, because the labels look plausible. Name the kind
    // instead; the live labels need track context this panel does not have.
    bool editDynOwnsSet = false;
    const auto editDynKind =
        (!editIsSslCsBc && editQuick >= 0 && editQuick <= 2
         && editSubBank >= 0 && editSubBank <= 5)
            ? uf8::bindings::getSubBankDynamicFor(activeLayer, editQuick,
                                                  editSubBank,
                                                  g_slotEditModIdx,
                                                  &editDynOwnsSet)
            : uf8::bindings::DynamicBankKind::None;
    // ⛔ AND THE ASSIGNED KEY IN THE HELD SET WINS HERE TOO. The surface has
    // obeyed that since 1a602ba; this panel did not, so a sub-bank switched
    // to a dynamic kind drew the kind's name on all eight keys while the
    // hardware went on firing whatever the old bank had left on Shift. Frank
    // read "HUE" across the row, pressed, and got a favourite — and the
    // panel was the reason he could not see why (2026-08-27).
    const bool editSetOwnsKey =
        editDynKind != uf8::bindings::DynamicBankKind::None
        && !editDynOwnsSet
        && uf8::bindings::setOwnsDynamicKey(
               uf8::bindings::getUserQuickSlot(activeLayer, editQuick,
                                               editSubBank, i),
               g_slotEditModIdx);
    if (editDynKind != uf8::bindings::DynamicBankKind::None
        && !editSetOwnsKey) {
        scribble = dynKindShort_(editDynKind);
    } else if (!editIsSslCsBc
        && editQuick >= 0 && editQuick <= 2
        && editSubBank >= 0 && editSubBank <= 5) {
        const auto slot = uf8::bindings::getUserQuickSlot(
            activeLayer, editQuick, editSubBank, i);
        // Preview the LAYER the picker is on, and resolve it the way the
        // surface does: the modifier layer's own label, else (Plain only)
        // the key's name, else the action. An empty modifier layer previews
        // blank, because that is what the hardware will show.
        const auto& sp = slot.shortPress[g_slotEditModIdx];
        const bool plainLayer = (g_slotEditModIdx == 0);
        if (!sp.label.empty()) {
            scribble = sp.label;
        } else if (plainLayer && !slot.label.empty()) {
            scribble = slot.label;
        } else if (sp.type != uf8::bindings::ActionType::Noop
                   || !sp.action.empty()) {
            scribble = uf8::bindings::softKeyFallbackLabel(sp);
        }
    } else if (editIsSslCsBc) {
        // SSL CS (Q1) / BC (Q2) preview — derive the param labels from
        // the EDIT domain + EDIT sub-bank (page), not the live focused
        // domain / bank. So switching Q1/Q2 + V-POT/Soft 1-5 in the
        // editor previews every CS/BC page, not just the live one
        // (Frank 2026-06-23: "funktioniert nur bei CS Bank Page 1").
        const int editDomain = (editQuick == 1) ? 1 : 0;   // Q2=BC
        const char* const* el =
            reasixty_softkeyStockLabels(editDomain, editSubBank);
        const char* stock = (el && el[i]) ? el[i] : "";
        if (stock && *stock && g_slotEditModIdx == 0) {
            // SSL-occupied slot on PLAIN: per-binding override wins, else
            // the stock parameter name. This is the plug-in's own key.
            const auto bd =
                uf8::bindings::getBinding(activeLayer, kStripTsk[i]);
            const auto& sp = bd.shortPress[
                static_cast<int>(uf8::bindings::Modifier::Plain)];
            scribble = !sp.label.empty() ? sp.label : std::string(stock);
        } else {
            // ⇨ Occupied OR free, once a modifier set is picked this is a
            // user slot and the preview has to say so. It showed the stock
            // SSL name on every set, so choosing Shift changed nothing on
            // screen and the whole feature looked absent (Frank 2026-08-25:
            // "bei SSL Banks weiterhin kein Shift möglich"). The device and
            // the dispatcher were already set-aware; this panel was the last
            // one reading Plain outright.
            // The user's own action at (L0, editQuick, editSubBank, i),
            // which is what the runtime dispatches here (2026-06-23 for the
            // free slots, 2026-08-25 for the modifier sets on every slot).
            const auto slot = uf8::bindings::getUserQuickSlot(
                0, editQuick, editSubBank, i);
            // Free SSL slots carry the modifier sets too, so preview the
            // one the picker is on, like the user-Quick branch above.
            const auto& sp = slot.shortPress[g_slotEditModIdx];
            if (!sp.label.empty()) {
                scribble = sp.label;
            } else if (g_slotEditModIdx == 0 && !slot.label.empty()) {
                scribble = slot.label;
            } else if (sp.type != uf8::bindings::ActionType::Noop
                       || !sp.action.empty()) {
                scribble = uf8::bindings::softKeyFallbackLabel(sp);
            }
        }
    } else {
        const auto bd =
            uf8::bindings::getBinding(activeLayer, kStripTsk[i]);
        const auto& sp = bd.shortPress[
            static_cast<int>(uf8::bindings::Modifier::Plain)];
        const bool isSslSoftkey =
            sp.type == uf8::bindings::ActionType::Builtin &&
            sp.action == "ssl_softkey";
        // Resolution order mirrors pushZonesForVisibleSlots:
        //   1. Per-binding user label (Plain slot)
        //   2. Active user bank slot label (overrides plug-in)
        //   3. SSL plug-in's softkey label for live (domain, bank)
        //      — only when the binding is ssl_softkey, so an
        //      unrelated action doesn't borrow an SSL label.
        if (!sp.label.empty()) {
            scribble = sp.label;
        } else if (activeUserBank >= 0) {
            if (const char* ub =
                    reasixty_userBankSlotLabel(activeUserBank, i)) {
                scribble = ub;
            }
        } else if (isSslSoftkey
                   && sslLabels && sslLabels[i] && *sslLabels[i]) {
            scribble = sslLabels[i];
        }
    }
    if (scribble.size() > 12) scribble.resize(12);
    return scribble;
}

// ⇨ DRAGGING A UF8 SOFT-KEY ONTO ANOTHER, in the engaged bank and the set the
// pane shows: which keys take a drop, and which can be picked up. For both
// settings windows.
struct SoftKeyDragKey_ {
    bool keyFree  = false;   // the key is the user's: a drop can land on it
    bool canStart = false;   // and it holds something to drag
};
static SoftKeyDragKey_ uf8SoftKeyDrag_(int activeLayer, int editQuick, int editSubBank, int i)
{
    // Layer 1 Q1/Q2 are SSL CS/BC (plug-in driven); everything else is a
    // user-fillable Quick.
    const bool editIsSslCsBc = (activeLayer == 0 && editQuick <= 1);
    // A DYNAMIC Sub-Bank computes all 8 keys from the focused track, so its
    // stored slots sit idle.
    bool editDynOwnsSet = false;
    const auto editDynKind =
        (!editIsSslCsBc && editQuick >= 0 && editQuick <= 2
         && editSubBank >= 0 && editSubBank <= 5)
            ? uf8::bindings::getSubBankDynamicFor(activeLayer, editQuick,
                                                  editSubBank,
                                                  g_slotEditModIdx,
                                                  &editDynOwnsSet)
            : uf8::bindings::DynamicBankKind::None;
    // ⛔ AND THE ASSIGNED KEY IN THE HELD SET WINS HERE TOO. The surface has
    // obeyed that since 1a602ba: a set looking at Plain's dynamic bank fires
    // the key it has assigned (2026-08-27).
    const bool editSetOwnsKey =
        editDynKind != uf8::bindings::DynamicBankKind::None
        && !editDynOwnsSet
        && uf8::bindings::setOwnsDynamicKey(
               uf8::bindings::getUserQuickSlot(activeLayer, editQuick,
                                               editSubBank, i),
               g_slotEditModIdx);
    // A key can be dragged where it is the user's: not one the SSL plug-in
    // fills, and not a computed one, whose stored slot sits idle. A set
    // looking at Plain's dynamic bank takes a key, as its editor does.
    const char* const* sslEl = (editIsSslCsBc && editQuick >= 0)
        ? reasixty_softkeyStockLabels(editQuick == 1 ? 1 : 0, editSubBank)
        : nullptr;
    const bool sslOwnsKey = sslEl && sslEl[i] && sslEl[i][0];
    const bool dynIdle =
        editDynKind != uf8::bindings::DynamicBankKind::None
        && (g_slotEditModIdx == 0 || editDynOwnsSet);
    SoftKeyDragKey_ k;
    k.keyFree = editQuick >= 0 && editQuick <= 2
        && editSubBank >= 0 && editSubBank <= 5
        && !sslOwnsKey && !dynIdle;
    k.canStart = k.keyFree
        && uf8::bindings::softKeyHasContent(
               uf8::bindings::getUserQuickSlot(activeLayer, editQuick,
                                               editSubBank, i),
               g_slotEditModIdx)
        && (editDynKind == uf8::bindings::DynamicBankKind::None
            || editSetOwnsKey);
    return k;
}
// What is being dragged, in the hint: "Move Soft-Key 3" / "Copy Soft-Key 3".
static std::string uf8SoftKeyDragWhat_(int i)
{
    char what[24];
    snprintf(what, sizeof(what), "Soft-Key %d", i + 1);
    return what;
}

// ⇨ WHAT THE UF1'S LARGE DISPLAY SHOWS OVER SOFT-KEY `i` in the schematic: a
// dynamic bank its short kind name on all four; otherwise the edited set's own
// label, else (Plain only) the key's name, else the action's fallback label; an
// empty slot "SOFT n" on Plain and nothing on Shift. And the line under them.
// One rule for the ImGui schematic and the web settings window's.
static std::string uf1SoftKeyLcdLabel_(int i)
{
    using namespace uf8::bindings;
    const int uf1Bank = uf1EditLiveBank_();
    const auto uf1DynKind =
        getUf1SoftBankDynamicFor(uf1Bank, g_slotEditModIdx);
    std::string lbl;
    if (uf1DynKind != DynamicBankKind::None) {
        lbl = dynKindShort_(uf1DynKind);
    } else {
        const Binding sb = getUf1SoftBankSlot(uf1Bank, i);
        const auto& sp = sb.shortPress[g_slotEditModIdx];
        const bool plainLayer = (g_slotEditModIdx == 0);
        if (!sp.label.empty()) {
            lbl = sp.label;
        } else if (plainLayer && !sb.label.empty()) {
            lbl = sb.label;
        } else if (!sp.action.empty()) {
            lbl = softKeyFallbackLabel(sp);
        }
        if (lbl.empty() && plainLayer) {
            char h[8]; snprintf(h, sizeof h, "SOFT %d", i + 1);
            lbl = h;
        }
    }
    if (lbl.size() > 12) lbl.resize(12);
    return lbl;
}
static std::string uf1BankLine_()
{
    char bk[16];
    snprintf(bk, sizeof bk, g_uf1BankSet >= 0 ? "SIDE %d/%d" : "BANK %d/%d",
                  uf1EditLiveBank_() - uf1EditBankBase_() + 1, uf8::bindings::kUf1SoftBankCount);
    return bk;
}

// Mutable refs into a Binding so the same picker code drives the
// primary action AND the long-press secondary action — the underlying
// fields differ but the widget tree is identical.
struct ActionFieldsRef {
    uf8::bindings::ActionType*  type;
    std::string*                action;
    int*                        param;
    std::string*                label;
    std::string*                midiDevice;
    int*                        midiChannel;
    int*                        midiMsgType;
    int*                        midiData1;
    int*                        midiData2;
    bool*                       fireOnInactive = nullptr;  // optional — REAPER actions only
    // REAPER actions only: the action list section. Optional; without it the
    // editor offers Main alone.
    int*                        section        = nullptr;
    // Step-aware builtin fields (fx_param_inc / fx_param_dec). Optional
    // — older call sites that don't touch stepped builtins leave these
    // null; the picker hides the step/wrap widgets in that case.
    float*                      stepValue      = nullptr;
    bool*                       wrap           = nullptr;
    // A NAME instead of a number, for the builtins that ask for one
    // (builtinUsesText). Optional like the two above.
    std::string*                textParam      = nullptr;
};

// ---- Keyboard-macro capture ------------------------------------------------
// Only one capture is armed at a time across the whole editor, keyed by the
// step's unique prefix. While armed, the next non-modifier key press (read from
// the focused Settings window) is combined with the held modifiers into a
// neutral chord string. ESC cancels. A manual text field stays available as a
// fallback for hand-tweaks or combos the window would otherwise swallow.
static std::string g_kbCapturePrefix;

// The keys capturedKeyName_ reads straight from the OS, or nullptr. No ImGui
// context in it, so the web settings window's capture asks it too.
static const char* osCapturedKeyName_()
{
#if defined(__APPLE__)
    struct OsKey { int kc; const char* name; };  // Carbon virtual key codes
    static const OsKey osk[] = {
        {49, "space"}, {53, "escape"}, {36, "enter"}, {48, "tab"},
        {51, "backspace"}, {117, "delete"},
    };
    for (const auto& k : osk)
        if (CGEventSourceKeyState(kCGEventSourceStateCombinedSessionState,
                                  static_cast<CGKeyCode>(k.kc)))
            return k.name;
#elif defined(_WIN32)
    struct OsKey { int vk; const char* name; };
    static const OsKey osk[] = {
        {VK_SPACE, "space"}, {VK_ESCAPE, "escape"}, {VK_RETURN, "enter"},
        {VK_TAB, "tab"}, {VK_BACK, "backspace"}, {VK_DELETE, "delete"},
    };
    for (const auto& k : osk)
        if (GetAsyncKeyState(k.vk) & 0x8000) return k.name;
#endif
    return nullptr;
}

// Read the currently-held modifiers straight from the OS. Used by the live
// chord capture for the keys it reads from the OS itself (osCapturedKeyName_,
// which knows none under Linux, so nobody asks there).
#if defined(__APPLE__) || defined(_WIN32)
static void captureHeldMods_(bool& ctrl, bool& alt, bool& shift, bool& cmd)
{
    ctrl = alt = shift = cmd = false;
#if defined(__APPLE__)
    const CGEventFlags fl =
        CGEventSourceFlagsState(kCGEventSourceStateCombinedSessionState);
    cmd   = (fl & kCGEventFlagMaskCommand)   != 0;   // ⌘
    ctrl  = (fl & kCGEventFlagMaskControl)   != 0;   // ⌃ (kept distinct)
    alt   = (fl & kCGEventFlagMaskAlternate) != 0;
    shift = (fl & kCGEventFlagMaskShift)     != 0;
#else
    ctrl  = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
    alt   = (GetAsyncKeyState(VK_MENU)    & 0x8000) != 0;
    shift = (GetAsyncKeyState(VK_SHIFT)   & 0x8000) != 0;
    cmd   = ((GetAsyncKeyState(VK_LWIN) | GetAsyncKeyState(VK_RWIN)) & 0x8000) != 0;
#endif
}
#endif

// A captured key with the modifiers held, as the macro stores it:
// "ctrl + alt + shift + cmd + <key>".
static std::string composeChord_(const char* nm, bool ctrl, bool alt, bool shift, bool cmd)
{
    std::string chord;
    auto addt = [&](const char* t) {
        if (!chord.empty()) chord += " + ";
        chord += t;
    };
    if (ctrl)  addt("ctrl");
    if (alt)   addt("alt");
    if (shift) addt("shift");
    if (cmd)   addt("cmd");
    addt(nm);
    return chord;
}

// The rows the keyboard macro editor shows for a stored macro: its entries, and
// one empty row when there is none.
static std::vector<keymacro::MacroEntry> macroRows_(const std::string& action)
{
    std::vector<keymacro::MacroEntry> entries = keymacro::parseMacro(action);
    if (entries.empty()) entries.push_back(keymacro::MacroEntry{});   // show one row
    return entries;
}

// The ranges of the editor's number fields (webui/BindingsBackend.h names them
// for the web window).
static int clampWaitMs_(int ms) { return std::clamp(ms, 0, bindweb::kWaitMsMax); }
static int clampMidiChannel_(int ch) { return std::clamp(ch, bindweb::kMidiChannelMin, bindweb::kMidiChannelMax); }
static int clampMidiData_(int v) { return std::clamp(v, 0, bindweb::kMidiDataMax); }

// What a key should CALL ITSELF when its owner hasn't named it: the display
// name of the action bound to its plain short press. Built-ins carry one in the
// registry; REAPER actions resolve through kbd_getTextFromCmd. Keyboard macros
// and MIDI have no useful name — leave those alone rather than printing a chord
// on the surface.
//
// This is the automatic half of forum 4.2: the UF1's SOFT key shipped as Pin Set
// with the label "PIN SET", and rebinding it left that word on the display for
// an action the key no longer fired. Binding::labelIsUserSet is the other half —
// it decides whether this ever gets to speak.
static std::string autoLabelForAction_(const uf8::bindings::ActionSlot& sp)
{
    using namespace uf8::bindings;
    switch (sp.type) {
        case ActionType::Builtin: {
            if (sp.action.empty()) return {};
            // ⇨ THE CURATED SHORT NAME FIRST. builtinDisplayName is the picker's
            // sentence ("Encoder Mode → Nudge") and it does not fit a key: the
            // surface caps labels at twelve, so it arrived cut mid-word. Every
            // builtin has a twelve-character name in kBuiltinLabels for exactly
            // this moment (Frank 2026-09-02). The long name stays as the
            // fallback for anything the table has not caught up with yet.
            if (const char* sh = builtinShortLabel(sp.action); sh && *sh)
                return sh;
            std::string d = builtinDisplayName(sp.action);
            if (d.size() > 12) d.resize(12);
            return d;
        }
        case ActionType::Reaper: {
            std::string n = reasixty_resolveActionName(sp.action, sp.section);
            // Both sentinels are worse than saying nothing on a hardware label.
            if (n == "(unresolved)" || n == "(no name)") return {};
            return n;
        }
        default:
            return {};
    }
}

// Identity of the action a label would be derived from. Comparing this before
// and after the editor's widgets answers "did the ACTION change?" — which is the
// only edit that may refresh an auto label. A colour or behaviour change must
// not (Frank's factory wording, e.g. "FLIP", would jump to the registry's longer
// display name on an unrelated edit).
static std::string actionIdentity_(const uf8::bindings::ActionSlot& sp)
{
    return std::to_string(static_cast<int>(sp.type)) + "\x1f" + sp.action
         + "\x1f" + std::to_string(sp.param) + "\x1f" + std::to_string(sp.section);
}

// Apply the precedence in one place: a label the user typed is untouchable;
// otherwise the label follows the action. Call with the pre-edit identity.
static void refreshAutoLabel_(uf8::bindings::Binding& bd,
                              const std::string& identityBefore)
{
    using namespace uf8::bindings;
    const auto& sp = bd.shortPress[static_cast<int>(Modifier::Plain)];
    if (bd.labelIsUserSet)                       return;
    if (actionIdentity_(sp) == identityBefore)   return;
    bd.label = autoLabelForAction_(sp);
}

// ⇨ IT FOLLOWS THE HARDWARE, like the Quick and Sub-Bank pickers do.
// Hold FINE and the editor shows that modifier's bank. It does NOT snap back on
// release: you cannot hold a key on the surface and drive the mouse at the same
// time, so releasing leaves the picker where you put it and you edit in peace
// (Frank 2026-08-18). Click a radio to go back to Plain.
//
// TOGGLE on the rising edge, the same gesture the FX-Learn editor has used since
// 2026-07-21: press SHIFT to jump to the Shift set, press it again to come back.
// Rising edge only, so releasing never moves the picker.
// Typing does not reach this at all: main.cpp's keyboard-modifier mirror stands
// down while this window owns the keyboard, so the surface AND this picker stay
// put. Two earlier attempts patched readers here instead and could never have
// covered the LEDs, which is where Frank was actually seeing it (2026-08-25).
// The busy check stays as the second guard, for holding the SURFACE's own SHIFT
// while a field has focus — that flag never passes through the mirror. The edge
// is still TRACKED, so a suppressed press leaves no stale "held" behind.
//
// ⛔ ONCE PER FRAME, AT THE TOP OF THE PANE — NOT INSIDE THE RADIO ROW.
// It used to live in the Plain/Shift radio row, which is only drawn once a
// soft-key or a bank cell is selected. With anything else selected the surface's
// FINE moved the hardware and nothing else: the schematic above went on
// previewing Plain until you clicked a bank and the row (and with it the
// tracker) came back (Frank 2026-08-25: "die anzeige im UI scheint erst zu
// funktionieren, nachdem nochmals eine soft-key bank gewählt wurde"). Both
// matrices carry those radios in their header now; this stays where it is.
// `busy`: somebody is typing or dragging in the window that asks. ONE tracker
// for both settings windows (the ImGui pane and the web window's Bindings pane),
// so a press seen by both toggles once.
static void bankModifierEdge_(bool busy, int* modIdx)
{
    using namespace uf8::bindings;
    // heldBankModifier, NOT bankModifierSnapshot: while this pane pins the set
    // for the surface, the snapshot IS the pin, so its own edge would never fire
    // again and FINE could not toggle the picker back.
    static int s_lastHeld = 0;
    const int held = static_cast<int>(heldBankModifier());
    if (held != s_lastHeld && held != 0 && !busy)
        *modIdx = (*modIdx == held) ? 0 : held;
    s_lastHeld = held;
    if (*modIdx < 0 || *modIdx >= kSoftKeyModifierSets) *modIdx = 0;
}


// ⇨ TWO CHOICES, AND ONLY WHERE THEY MEAN SOMETHING (Frank 2026-09-28: "wieso
// haben wir überhaupt mehr optionen als einfach press und toggle?"). There used
// to be three here (Momentary, Toggle, Hold), and a second menu, Mode, for the
// modifiers; Momentary and Toggle did the same thing for every action, Hold ran
// a one-shot twice, and on a modifier only Mode counted. What the key does is
// in Bindings.h (PressMode, BuiltinKind). One combo for all three editors, so
// they cannot drift. Order IS the PressMode enum.
static const char* const kPressModeLabels_[2] = {
    "Toggle (each press switches)",
    "Press (on while held)"
};

// Whether the key offers the choice at all (Bindings.h: offersPressChoice).
static bool bindingOffersPressChoice_(const uf8::bindings::Binding& bd)
{
    return uf8::bindings::offersPressChoice(
        bd, [](const std::string& a, int sec) { return reasixty_actionIsToggle(a, sec); });
}

// Which UF1 keys actually print their name — see uf8::bindings for the reasoning;
// the action picker in main.cpp asks the same question, so the rule lives there.
// The 10x4 DAW bank slots have their own field in their own editor.
static bool uf1ControlShowsLabel_(uf8::bindings::ButtonId id)
{
    return uf8::bindings::uf1ControlShowsLabel(id);
}

// ---- the action picker's rules, for both settings windows -------------------
// What drawActionPicker decides and does, as functions. The ImGui picker below
// calls them from its widgets; the web settings window calls the same ones from
// its messages (the section "for the web settings window" further down).

// A step's fields as the picker takes them.
static ActionFieldsRef stepFields_(uf8::bindings::ActionStep& st, bool withLabel)
{
    return ActionFieldsRef{
        &st.type, &st.action, &st.param, withLabel ? &st.label : nullptr,
        &st.midiDevice, &st.midiChannel, &st.midiMsgType,
        &st.midiData1, &st.midiData2,
        &st.fireOnInactive, &st.section,
        &st.stepValue, &st.wrap, &st.textParam,
    };
}

// One of the five type radios.
static void setActionType_(const ActionFieldsRef& f, uf8::bindings::ActionType t)
{
    using namespace uf8::bindings;
    // Switching action type — clear payload that doesn't transfer
    // across types. A REAPER action ID is meaningless as a Native
    // builtin name (and vice versa), and the integer param's
    // semantics differ per type. Frank 2026-05-14: dropping the
    // old value avoids the "preview blank but stale ID under it"
    // state that left a hidden action sitting in the binding
    // after a type swap. MIDI fields stay (they're MIDI-only
    // anyway and won't fire unless type == Midi).
    if (*f.type != t) {
        f.action->clear();
        *f.param = 0;
        if (f.section) *f.section = kActionSectionMain;
    }
    *f.type = t;
}

// REAPER's action list sections, as the "Section" list offers them.
struct ActionSectionItem_ { int id; const char* name; };
static const ActionSectionItem_ kActionSections_[] = {
    { uf8::bindings::kActionSectionMain,          "Main" },
    { uf8::bindings::kActionSectionMidiEditor,    "MIDI Editor" },
    { uf8::bindings::kActionSectionMidiEventList, "MIDI Event List" },
    { uf8::bindings::kActionSectionCrossfade,     "Crossfade Editor" },
};

// Another section: the number means another action there, so it goes.
static void setActionSection_(const ActionFieldsRef& f, int sectionId)
{
    *f.section = sectionId;
    f.action->clear();
}

// Where "Browse Action..." puts what REAPER's action list returns: a control's
// binding (short, long or double press), a UF8 soft-key slot (uqLayer >= 0) or
// a UF1 bank slot (uf1Bank >= 0).
struct ActionPickDest_ {
    int      layer = -1;
    ButtonId id = ButtonId::None;
    bool     isLongPress = false;
    int      modIdx = 0, stepIdx = 0;
    int      uqLayer = -1, uqQuick = -1, uqSubBank = -1, uqSlot = -1;
    int      uf1Bank = -1, uf1Slot = -1;
    bool     isDoublePress = false;
};

// REAPER's action list is open for exactly this step.
static bool actionPickerOpenFor_(const ActionPickDest_& d)
{
    return (d.uqLayer >= 0)
                ? reasixty_actionPickerActiveForUserQuick(
                    d.uqLayer, d.uqQuick, d.uqSubBank, d.uqSlot, d.modIdx, d.stepIdx)
         : (d.uf1Bank >= 0)
                ? reasixty_actionPickerActiveForUf1Bank(
                    d.uf1Bank, d.uf1Slot, d.modIdx, d.stepIdx)
         : d.isDoublePress
                ? reasixty_actionPickerActiveForDouble(
                    d.layer, d.id, d.modIdx, d.stepIdx)
                : reasixty_actionPickerActiveFor(
                    d.layer, d.id, d.isLongPress, d.modIdx, d.stepIdx);
}

// The button: "Browse Action..." opens REAPER's action list for the step,
// "Cancel Action Pick" (it is open for this step) closes it.
static void toggleActionPicker_(const ActionPickDest_& d, int curSection)
{
    const bool pickerOpen = actionPickerOpenFor_(d);
    if (!pickerOpen) reasixty_actionPickerSetSection(curSection);
    if (pickerOpen) {
        reasixty_actionPickerCancel();
    } else if (d.uqLayer >= 0) {
        reasixty_actionPickerStartUserQuick(
            d.uqLayer, d.uqQuick, d.uqSubBank, d.uqSlot, d.modIdx, d.stepIdx);
    } else if (d.uf1Bank >= 0) {
        reasixty_actionPickerStartUf1Bank(
            d.uf1Bank, d.uf1Slot, d.modIdx, d.stepIdx);
    } else if (d.isDoublePress) {
        reasixty_actionPickerStartDouble(d.layer, d.id, d.modIdx, d.stepIdx);
    } else {
        reasixty_actionPickerStart(d.layer, d.id,
                                   d.isLongPress,
                                   d.modIdx, d.stepIdx);
    }
}

// Whether the "Built-in" list offers this action for control `id` at all,
// whatever is searched.
static bool builtinOfferedFor_(const std::string& n, ButtonId id)
{
    const char* cat = uf8::bindings::builtinCategory(n);
    if (!cat || !*cat) return false;
    // ⇨ THE RME ACTIONS ARE ORC'S TO BIND (25.09.2026): the side-car's
    // banks and its transport keys come from orc.json and are edited
    // in ORC. They stay registered, so what is bound keeps working;
    // they are just not offered here any more.
    if (std::strcmp(cat, "RME") == 0) return false;
    // Device scoping: a UF1-only action never appears in the UF8/UC1
    // picker, and vice versa (Frank 2026-07-31). `id` is the control
    // being edited → its surface decides which builtins are offered.
    return uf8::bindings::builtinShownForId(n, id);
}

// What the "Built-in" list holds: the categories in their order, each with its
// actions sorted by display name, cut down to control `id` and to the search.
// Empty categories are left out. *filtering = something is searched (every
// category shown is then forced open).
struct BuiltinCat_ {
    const char*              name = "";
    std::vector<std::string> names;
    bool                     openByDefault = false;   // one of the first three
    bool                     holdsCurrent  = false;   // `current` is one of this category's
};
static std::vector<BuiltinCat_> builtinCatalogueFor_(const char* search, ButtonId id,
                                                     const std::string& current,
                                                     bool* filteringOut)
{
    using namespace uf8::bindings;
    const bool filtering = search && *search;
    if (filteringOut) *filteringOut = filtering;

    // Additive search: every whitespace-separated token must appear (in
    // any order) in the display name or key. So "favo focu" finds
    // "Switch to Favourite N (Focused Domain)". Shared helper so all
    // Settings search fields behave identically (Frank 2026-06-26).
    const auto filterTokens = searchTokensLower_(search ? search : "");
    // The DESCRIPTION is searched too, so "faders" finds the routing
    // actions that take the faders over even though not one of their
    // names says so (forum 2026-08-25).
    auto matches = [&](const std::string& key) -> bool {
        if (!filtering) return true;
        return searchAllTokensCI_(filterTokens,
            builtinDisplayName(key) + ' ' + key + ' '
            + uf8::bindings::builtinDescription(key));
    };

    // ---- Category buckets -------------------------------------
    // Buckets are tuned 2026-05-15 to put the most-used cycle and
    // mode actions at the top; the long tail (Bank / Page,
    // Automation, Zoom, …) lives further down. Internals starting
    // with "__" are hidden. New builtins must be added here
    // explicitly or they will not show in the picker.
    // Category grouping now lives in one place — uf8::bindings — so
    // the picker and the Stream Deck bridge can never drift. See
    // Bindings.cpp builtinCategory() / builtinCategoryOrder().
    auto categoryFor = [](const std::string& n) -> const char* {
        return uf8::bindings::builtinCategory(n);
    };
    const auto& kCatsVec = uf8::bindings::builtinCategoryOrder();

    std::unordered_map<std::string, std::vector<std::string>> bucket;
    for (auto& n : builtinNames()) {
        if (!builtinOfferedFor_(n, id)) continue;
        if (!matches(n)) continue;
        bucket[categoryFor(n)].emplace_back(n);
    }
    // ⇨ SORTED BY WHAT THE USER READS, NOT BY THE INTERNAL NAME.
    // The bucket used to sort on the action id, which is why the
    // Soft-Key Bank group read 8, 9, 1, 2, 3, 4, 5, 6, 7: the ids run
    // softkey_bank_1..9 by COORDINATE and Layer 1's Q1/Q2 are Sets 8
    // and 9 (Frank 2026-09-04). The display name is the only order a
    // reader can predict.
    for (auto& v : bucket)
        std::sort(v.second.begin(), v.second.end(),
                  [](const std::string& a, const std::string& b) {
                      const std::string da = builtinDisplayName(a);
                      const std::string db = builtinDisplayName(b);
                      if (da != db) return da < db;
                      return a < b;
                  });

    // Default-open: when not filtering, the top three categories
    // (Cycle Actions / V-Pot Sel-Modes / Encoder Modes) open so
    // the user lands on the common stuff. Filtering force-opens
    // every category with matches so hits are visible without
    // an extra click.
    // Category that holds the currently-bound action — force it
    // open on the frame the popup appears so the active entry is
    // actually rendered (and SetScrollHereY can centre it). Without
    // this, a binding whose action lives outside the three default-
    // open categories opened to a collapsed tree with nothing
    // selected/visible (Frank 2026-06-23).
    const char* activeCat = !current.empty() ? categoryFor(current) : "";

    std::vector<BuiltinCat_> out;
    for (size_t ci = 0; ci < kCatsVec.size(); ++ci) {
        const char* cat = kCatsVec[ci];
        auto it = bucket.find(cat);
        if (it == bucket.end() || it->second.empty()) continue;
        BuiltinCat_ c;
        c.name          = cat;
        c.names         = std::move(it->second);
        c.openByDefault = ci < 3;
        c.holdsCurrent  = activeCat && *activeCat && std::strcmp(cat, activeCat) == 0;
        out.push_back(std::move(c));
    }
    return out;
}

// Which parameter field a built-in gets under the "Built-in" list.
enum class ParamKind_ {
    None,        // it reads no param
    PanelSide,   // "Channel": the UF1 panel half
    Modifier,    // no field: a modifier's Press / Toggle is the key's Behavior
    FxParam,     // "Target slot", "Step", "Wrap at min/max"
    Flip,        // "Flip onto V-Pots (default: Faders)"
    SslFunction, // "SSL function"
    Plain,       // "Param"
};
struct BuiltinParamField_ {
    ParamKind_ kind = ParamKind_::None;
    int sslBankIdx       = -1;   // -1 = no bank-tied combo / auto-fill
    int sslBankComboOnly = -1;   // show combo only, no label fill
    int sslComboBank     = -1;   // the bank whose labels the combo lists
};
static BuiltinParamField_ builtinParamField_(const std::string& action)
{
    BuiltinParamField_ pf;
    if (!uf8::bindings::builtinUsesParam(action)) return pf;
    // Modifier builtins use param as a Momentary/Toggle mode
    // selector — show a friendlier combo instead of the raw int.
    const bool isMod = (action == "mod_shift"
                     || action == "mod_cmd"
                     || action == "mod_ctrl");
    // These use param as the UF1 PANEL HALF they address. A raw 0/1 says
    // nothing about which track that is, and picking the wrong one is
    // invisible until the Extender is on, so the two choices are named.
    const bool isUf1PanelSide =
        (action == "focus_set_toggle_uf1_channel"
      || action == "uf1_above_vpot_push");
    // Send/receive routing builtins use param as a Flip flag
    // (0 = Faders default, 1 = V-Pots).
    const bool isRouting =
        action.rfind("send_all_", 0) == 0
     || action.rfind("recv_all_", 0) == 0
     || action == "send_this"
     || action == "recv_this";
    // SSL Soft-Key builtins use param as the slot index 0..7.
    // Show a combo listing the actual function names from the
    // SSL plug-in's bank (e.g. "BYPASS / IN TRIM / PHASE …").
    // ssl_softkey follows the current PAGE bank (we use V-POT
    // labels as the picker hint since they're the most useful
    // generic set); ssl_bank_* address a specific bank.
    // ssl_softkey is bank-aware — its slot's meaning changes
    // with the live PAGE bank, so auto-filling a single label
    // from one bank would be wrong on every other bank
    // (incident 2026-05-02: sp.label "BYPASS" persisting onto
    // Bank 1's slot 0 = WIDTH). Limit the slot picker + label
    // auto-fill to the explicit-bank ssl_bank_* actions.
    if (action == "ssl_softkey") {
        pf.sslBankComboOnly = 0;     // V-POT labels as a hint for the combo
    } else if (action == "ssl_bank_vpot") {
        pf.sslBankIdx = 0;
    } else if (action.rfind("ssl_bank_", 0) == 0
            && action.size() == 10) {
        const char d = action[9];
        if (d >= '1' && d <= '5') pf.sslBankIdx = d - '0';
    }
    pf.sslComboBank = (pf.sslBankIdx >= 0) ? pf.sslBankIdx : pf.sslBankComboOnly;
    const bool isFxParamStep =
        (action == "fx_param_inc" || action == "fx_param_dec");
    // The order the picker tests them in.
    pf.kind = isUf1PanelSide ? ParamKind_::PanelSide
            : isMod          ? ParamKind_::Modifier
            : isFxParamStep  ? ParamKind_::FxParam
            : isRouting      ? ParamKind_::Flip
            : (pf.sslBankIdx >= 0 || pf.sslBankComboOnly >= 0) ? ParamKind_::SslFunction
            : ParamKind_::Plain;
    return pf;
}

// "Channel": the two halves of the UF1 panel.
static const char* const kUf1PanelSideLabels_[2] = {
    "Fader side (the channel the UF1 shows)",
    "Display side (the focused channel)"
};

// "Target slot" of fx_param_inc / fx_param_dec.
// Build a stable linkIdx → name table from the built-in
// maps. First-hit wins; linkIds present in multiple maps
// (most are) take their name from the first kMaps entry
// that defines them. Cached statically so we don't
// rebuild it on every popup tick.
struct FxParamLink_ { int linkIdx; const char* name; };
static const std::vector<FxParamLink_>& fxParamLinkTable_()
{
    static std::vector<FxParamLink_> s_linkTbl;
    if (s_linkTbl.empty()) {
        auto all = uf8::allPluginMaps();
        std::unordered_map<int, const char*> seen;
        for (const auto& m : all) {
            for (const auto& slot : m.slots) {
                if (seen.find(slot.linkIdx) != seen.end())
                    continue;
                seen[slot.linkIdx] =
                    (slot.name && *slot.name) ? slot.name
                                              : "(slot)";
            }
        }
        s_linkTbl.reserve(seen.size());
        for (auto& kv : seen)
            s_linkTbl.push_back({kv.first, kv.second});
        std::sort(s_linkTbl.begin(), s_linkTbl.end(),
                  [](auto& a, auto& b) {
                      return a.linkIdx < b.linkIdx;
                  });
    }
    return s_linkTbl;
}
static const char* fxParamSlotName_(int linkIdx)
{
    for (const auto& e : fxParamLinkTable_())
        if (e.linkIdx == linkIdx) return e.name;
    return "(custom)";
}
// The "Step" the slider shows: a step never set reads as 0.05.
static double fxParamStepShown_(float stored)
{
    double step = static_cast<double>(stored);
    if (step <= 0.0) step = 0.05;
    return step;
}

// "SSL function": a position of the bank, by the plug-in's own name for it.
static const char* sslSlotLabel_(const char* const* labels, int i)
{
    return (labels && labels[i] && *labels[i])
        ? labels[i] : "(empty)";
}
// While the picker shows an explicit-bank SSL action whose step has no label,
// the label becomes the function's name. True when it wrote one.
static bool sslBankAutoLabel_(const ActionFieldsRef& f, int sslBankIdx,
                              const char* const* labels)
{
    if (sslBankIdx >= 0 && f.label && f.label->empty()
        && labels) {
        const int curSlot = std::clamp(*f.param, 0, 7);
        if (labels[curSlot] && *labels[curSlot]) {
            *f.label = labels[curSlot];
            return true;
        }
    }
    return false;
}
// A pick in "SSL function".
static void setSslSlot_(const ActionFieldsRef& f, int slot, int sslBankIdx,
                        const char* const* labels)
{
    *f.param = slot;
    // Auto-fill the slot's display label only for
    // explicit-bank SSL actions. ssl_softkey is
    // bank-aware so freezing one slot's name into
    // sp.label would mis-display on every other bank.
    if (sslBankIdx >= 0 && f.label && labels) {
        const char* prevName =
            labels[std::clamp(slot, 0, 7)];
        // Detect "previously auto-filled with an SSL
        // name" by comparing against any of this
        // bank's labels. User-typed labels survive.
        bool wasAutoFilled = f.label->empty();
        for (int j = 0; !wasAutoFilled && j < 8; ++j) {
            if (labels[j] && *labels[j]
                && *f.label == labels[j]) {
                wasAutoFilled = true;
            }
        }
        if (wasAutoFilled && prevName && *prevName) {
            *f.label = prevName;
        }
    }
}

// REAPER's MIDI outputs that have a name, with their number.
struct MidiOutput_ { int index; std::string name; };
static std::vector<MidiOutput_> midiOutputs_()
{
    std::vector<MidiOutput_> out;
    const int nOut = GetNumMIDIOutputs();
    for (int i = 0; i < nOut; ++i) {
        char nm[256] = {0};
        if (!GetMIDIOutputName(i, nm, sizeof(nm))) continue;
        if (!*nm) continue;
        out.push_back({i, nm});
    }
    return out;
}

// "Message". Order IS MidiMsgType.
static const char* const kMidiMsgNames_[] = {
    "Note On", "Note Off", "Control Change", "Program Change"
};
constexpr int kMidiMsgCount_ =
    sizeof(kMidiMsgNames_) / sizeof(kMidiMsgNames_[0]);

// What the picker's closed lists read, and the lines that are not a stored value.
static std::string builtinPreview_(const std::string& action)
{
    return action.empty()
        ? std::string("<pick one>")
        : uf8::bindings::builtinDisplayName(action);
}
static std::string fxParamSlotText_(int linkIdx, const char* name)
{
    char text[96];
    snprintf(text, sizeof(text), "%d  %s", linkIdx, name);
    return text;
}
static std::string fxParamSlotPreview_(int param)
{
    if (param < 0) return "(unset)";
    return fxParamSlotText_(param, fxParamSlotName_(param));
}
static const char* const kObsSceneByNumber_ = "(by number)";
static std::string obsScenePreview_(const std::string& textParam)
{
    return textParam.empty() ? std::string(kObsSceneByNumber_) : textParam;
}
static const char* const kMidiAllOutputs_ = "(all enabled outputs)";
static std::string midiDevicePreview_(const std::string& device)
{
    return device.empty()
        ? std::string(kMidiAllOutputs_)
        : device;
}
// A stored output that REAPER does not list right now.
static std::string midiOfflineLabel_(const std::string& device)
{
    return device + " (offline)";
}

// ---- the slot picker's rules, for both settings windows ----------------------
// "Remove" on a step of a chain.
static void removeStep_(uf8::bindings::ActionSlot& s, int removeIdx)
{
    using namespace uf8::bindings;
    if (removeIdx == 0) {
        // Promote step 1 into the slot's inline step; if there was
        // only step 0, fall back to a default Noop step.
        if (!s.extraSteps.empty()) {
            static_cast<ActionStep&>(s) = std::move(s.extraSteps.front());
            s.extraSteps.erase(s.extraSteps.begin());
        } else {
            static_cast<ActionStep&>(s) = ActionStep{};
        }
    } else {
        s.extraSteps.erase(s.extraSteps.begin() + (removeIdx - 1));
    }
}

// Whether a slot of `steps` steps has the "LED override" block.
// Stream C1 (Frank 2026-06-22): the plain, single-step, short-press
// slot's LED is the common case and is fully covered by the binding-
// level Active/Inactive appearance at the bottom of the editor — the
// per-slot override there was redundant + confusing. Show it ONLY for
// multi-step push-cycles (steps>1), modifier slots (Shift/Cmd/Ctrl),
// and long-press slots, which genuinely need a distinct per-slot LED.
static bool slotOffersLedOverride_(int steps, int modIdx, bool isLongPress, bool withLedOverride)
{
    const bool plainSingleShort = (steps == 1 && modIdx == 0 && !isLongPress);
    return withLedOverride && !plainSingleShort;
}

// "Repeat while held" on a long-press slot: nothing to repeat, an action that
// would flip back and forth, or the tick.
constexpr int kRepeatEmpty_ = 0, kRepeatStateful_ = 1, kRepeatOffered_ = 2;
static const char* const kRepeatNotices_[2] = {
    "Repeat while held: assign an action first.",
    "Repeat while held: not for an action that toggles.",
};
static int repeatState_(const uf8::bindings::ActionSlot& s)
{
    using namespace uf8::bindings;
    // Zustand: bei einem Builtin sagt es der Deskriptor, bei einer
    // REAPER-Aktion ihr eigener Toggle-Zustand (-1 = kein Umschalter).
    bool stateful = (s.type == ActionType::Builtin && builtinHasState(s.action));
    if (!stateful && s.type == ActionType::Reaper && !s.action.empty())
        stateful = reasixty_actionIsToggle(s.action, s.section);
    const bool empty = s.type == ActionType::Noop || s.action.empty();
    return empty ? kRepeatEmpty_ : stateful ? kRepeatStateful_ : kRepeatOffered_;
}
// A slot that may not repeat does not: the editor takes the tick away while it
// shows the slot. True when it did.
static bool settleRepeat_(uf8::bindings::ActionSlot& s)
{
    if (!s.repeat || repeatState_(s) == kRepeatOffered_) return false;
    s.repeat = false;
    return true;
}

// ---- the binding editor's rules, for both settings windows -------------------
// What drawBindingEditor and drawBindings decide, as functions: the ImGui pane
// calls them where it draws, the web settings window where it builds its state
// and takes its messages.

// UC1 has no user-facing layer concept — hide the "Layer N" breadcrumb
// and the LED block for its controls (Frank 2026-07-02).
static bool idIsUc1_(ButtonId id)
{
    return id == ButtonId::Uc1Encoder1 || id == ButtonId::Uc1Encoder2
        || id == ButtonId::Uc1Encoder2Push || id == ButtonId::Uc1Magnifier
        || id == ButtonId::Uc1Btn360;
}
// UF1 shares the Layer map but has NO UF8 "Quick" concept — skip the
// Layer/Quick breadcrumb (same as UC1) so the UF1 page reads as UF1,
// not UF8 (Frank 2026-07-30). One contiguous ButtonId block.
// UF1 ButtonIds are one contiguous block at the tail of the enum
// (Bindings.h: Uf1VpotAbovePush … Uf1Rec) — range-test covers them all.
static bool idIsUf1_(ButtonId id)
{
    return id >= ButtonId::Uf1VpotAbovePush && id <= ButtonId::Uf1Jog;
}
// UF1 encoders + V-Pot pushes have NO physical button LED (they are rotary
// controls), so hide the LED block for them like the UC1 encoders (Frank
// 2026-07-31: "LED optionen wo sie keinen Sinn machen, z.B. auf Encoder").
// These 6 ids sit contiguously at the head of the UF1 block.
static bool idIsUf1NoLed_(ButtonId id)
{
    return (id >= ButtonId::Uf1VpotAbovePush && id <= ButtonId::Uf1ChannelPush)
        || id == ButtonId::Uf1Jog            // jog is rotary — no physical LED
        || uf8::bindings::isUf1JogTurnId(id) // …and so are its user modes' turns
        || id == ButtonId::Uf1ChannelEncoder;  // …and so is the CHANNEL rotation
}
// The encoder rotate gesture (no press/hold concept on a rotation).
static bool idIsRotation_(ButtonId id)
{
    return id == ButtonId::ChannelEncoder
        || id == ButtonId::Uc1Encoder1
        || id == ButtonId::Uc1Encoder2
        || id == ButtonId::Uf1ChannelEncoder
        || uf8::bindings::isUf1JogTurnId(id);
}
// ⇨ THE UF8 PUSH HAS NO LONG PRESS: holding it picks the encoder mode, and
// letting go unturned is a change of mind (Frank 02.10.2026). Every mode's
// own PUSH too.
static bool idIsUf8Push_(ButtonId id)
{
    ButtonId pushBase = ButtonId::None;
    return id == ButtonId::ChannelPush
        || (uf8::bindings::splitPerEncModeUf8Id(id, &pushBase, nullptr)
            && pushBase == ButtonId::ChannelPush);
}
static bool idIsSel_(ButtonId id)
{
    return id == ButtonId::Uf8Select || id == ButtonId::Uf1Sel;
}
// True when the binding's plain short slot maps a button to a
// Modifier role. Combining a modifier with itself is undefined, so
// we hide the modifier rows + long press for these bindings.
static bool plainIsModifier_(const uf8::bindings::Binding& bd)
{
    using namespace uf8::bindings;
    auto& shortPlain = bd.shortPress[static_cast<int>(Modifier::Plain)];
    return shortPlain.type == ActionType::Builtin
        && (shortPlain.action == "mod_shift"
         || shortPlain.action == "mod_cmd"
         || shortPlain.action == "mod_ctrl");
}

// Whether the key has a LONG PRESS column, and if not, which line stands in it.
// Long-press: hidden only when this button IS itself a modifier (the
// modifier slots make no sense for a modifier binding) OR when it's the
// encoder rotate gesture (no press/hold concept on a rotation). All
// three behaviours (Momentary / Toggle / Hold) support long-press —
// Momentary picks short OR long on release; Toggle / Hold fire primary
// on press then long additively on hold-and-release past threshold.
constexpr int kLongPressOk_ = 0, kLongPressRotation_ = 1, kLongPressUf8Push_ = 2, kLongPressModifier_ = 3;
static const char* const kLongPressNotices_[4] = {
    "",
    "Long-press doesn't apply to encoder rotation.",
    "Holding the push picks the encoder mode.",
    "Long-press disabled — this button IS a modifier.",
};
static int longPressNotice_(const uf8::bindings::Binding& bd, ButtonId id)
{
    if (idIsRotation_(id))    return kLongPressRotation_;
    if (idIsUf8Push_(id))     return kLongPressUf8Push_;
    if (plainIsModifier_(bd)) return kLongPressModifier_;
    return kLongPressOk_;
}

// Whether the editor has the LED block for this control.
// LED appearance is UF8-only — the UC1's encoders / 360 / MAGNIFY
// don't expose user-settable RGB, so hide the whole LED block on the
// UC1 bindings page. Also hide it for the UF8
// Channel Encoder ROTATE + PUSH (idNoLed) and the UF1 rotary controls
// (encoders + V-Pot pushes, idIsUf1NoLed_) — none expose a button LED.
// SEL (idIsSel_) is also hidden: its LED follows the REAPER track colour
// natively (SEL-follows-track-colour), not the binding, so an LED editor
// there would be a dead control (Frank 2026-08-03).
static bool editorShowsLedBlock_(ButtonId id)
{
    // Controls with no addressable button LED → hide the LED-appearance block.
    // The rotate-gesture encoders (isEncoder) PLUS the channel-encoder PUSH —
    // a real button (so it KEEPS long-press, hence not in isEncoder) but with
    // no LED of its own (Frank 2026-07-31: "dreh weg, bei push nicht"). UC1
    // controls are covered separately by idIsUc1.
    const bool idNoLed = idIsRotation_(id) || id == ButtonId::ChannelPush;
    return !idIsUc1_(id) && !idNoLed && !idIsUf1NoLed_(id) && !idIsSel_(id);
}

// The editor's first line. `face` is the control's name in it: the ImGui editor
// passes hwFaceLabel(id).
static std::string bindingEditorHeader_(int layer, ButtonId id, const char* face)
{
    char header[200];
    // Header reads left-to-right with broadest context first
    // ("Editing: Layer 2, Quick 1, FLIP") — Frank 2026-05-13.
    // Layer / Quick buttons are self-identifying, so their header
    // skips the redundant "1" face label entirely.
    const bool idIsLayer =
        id == ButtonId::Layer1 || id == ButtonId::Layer2
     || id == ButtonId::Layer3;
    const bool idIsQuick =
        id == ButtonId::Quick1 || id == ButtonId::Quick2
     || id == ButtonId::Quick3;
    const int  quickNum =
        (id == ButtonId::Quick1) ? 1
      : (id == ButtonId::Quick2) ? 2
      : (id == ButtonId::Quick3) ? 3 : 0;

    if (idIsUc1_(id) || idIsUf1_(id)) {
        // No layer/Quick breadcrumb for UC1 / UF1 — just the control face.
        snprintf(header, sizeof(header), "Editing: %s", face);
    } else if (idIsLayer) {
        snprintf(header, sizeof(header),
                      "Editing: Layer %d", layer + 1);
    } else if (idIsQuick) {
        snprintf(header, sizeof(header),
                      "Editing: Layer %d, Quick %d", layer + 1, quickNum);
    } else {
        // Generic button: layer + (engaged Quick) breadcrumb, then face.
        const int liveQ = reasixty_activeQuickFor(layer);
        if (liveQ >= 0) {
            snprintf(header, sizeof(header),
                          "Editing: Layer %d, Quick %d, %s",
                          layer + 1, liveQ + 1, face);
        } else {
            snprintf(header, sizeof(header),
                          "Editing: Layer %d, %s",
                          layer + 1, face);
        }
    }
    return header;
}

// The "Label" field of a UF1 key that prints its name: what was typed.
static void applyKeyLabel_(int layer, ButtonId id, uf8::bindings::Binding& bd, const char* text)
{
    using namespace uf8::bindings;
    bd.label = text;
    // Typing claims the name; emptying the field hands it back to the
    // action, and refills it right away so the field always shows what
    // the surface will show.
    bd.labelIsUserSet = !bd.label.empty();
    if (!bd.labelIsUserSet) {
        bd.label = autoLabelForAction_(
            bd.shortPress[static_cast<int>(Modifier::Plain)]);
    }
    uf8::bindings::setBinding(layer, id, bd);
    uf8::bindings::save();
}

// "Enable long-press (held > 0.5 s)".
static void setLongPressEnabled_(uf8::bindings::Binding& bd, bool en)
{
    using namespace uf8::bindings;
    ActionSlot* slots = bd.longPress;
    bd.hasLongPress = en;
    if (en && slots[0].type == ActionType::Noop) {
        slots[0].type = ActionType::Builtin;
    }
    // Auto-coerce to Momentary so short and long are
    // mutually exclusive (defer-and-choose). Otherwise
    // a Toggle / Hold binding fires the short action on
    // press-edge AND the long action on release-after-
    // threshold — almost never what the user wants
    // when they attach a long-press (Frank 2026-05-14:
    // folder_mode on PAN long-press also flipped pan
    // mode). Override by re-picking Toggle / Hold in
    // the Behavior combo above.
    if (en && bd.behavior != Behavior::Momentary) {
        bd.behavior = Behavior::Momentary;
    }
}
// "Enable double-press" (SEL).
static void setDoublePressEnabled_(uf8::bindings::Binding& bd, bool en)
{
    using namespace uf8::bindings;
    bd.hasDoublePress = en;
    if (en && bd.doublePress[0].type == ActionType::Noop)
        bd.doublePress[0].type = ActionType::Builtin;
}

// The four slots of a column, by modifier.
static const char* const kModifierSlotNames_[] = { "(no modifier)", "+ Shift / Fine",
                                                   "+ Cmd",  "+ Ctrl" };
static const char* const kModifierRowsHiddenNote_ =
    "(Modifier rows hidden — this button IS a modifier.)";
// The folded line of a modifier's slot: its name and what it fires.
static std::string modifierSlotSummary_(int m, const uf8::bindings::ActionSlot& slot)
{
    using namespace uf8::bindings;
    if (slot.type != ActionType::Noop && !slot.action.empty()) {
        // Resolve to the user-facing label so builtins
        // appear under their friendly name (e.g.
        // "Nav Mode: Regions only (no drill)" instead
        // of "marker_overlay_regions_only_toggle"
        // Frank 2026-05-19). Non-builtins fall through
        // to the raw action string (REAPER actions
        // already use their `_` id, MIDI commands
        // ditto).
        const std::string disp =
            (slot.type == ActionType::Builtin)
            ? builtinDisplayName(slot.action)
            : slot.action;
        return std::string(kModifierSlotNames_[m]) + "   \xE2\x86\x92  " + disp;
    }
    return std::string(kModifierSlotNames_[m]) + "   (empty)";
}

// SEL's left column.
static const char* const kSelNotes_[3] = {
    "Selects the track (built-in).",
    "Shift + SEL extends the selection.",
    "In REC / REC + MON it arms the track.",
};
static const char* const kDoublePressNote_ = "2nd tap < 0.4 s, on top of the select";

// What the editor's widgets changed, into the store.
static void commitBindingEdit_(int layer, ButtonId id, uf8::bindings::Binding& bd,
                               const std::string& labelActionBefore)
{
    // UF1 only, because the UF1 is the only surface where this editor
    // offers a Label at all. The UF8's top-soft-key LCD has its own
    // per-slot label with its own fallback, and pushing a full REAPER
    // action name into an 8-character cell would be a downgrade there.
    if (idIsUf1_(id)) refreshAutoLabel_(bd, labelActionBefore);
    uf8::bindings::setBinding(layer, id, bd);
}

// The encoder-mode ring under an encoder's push, and whose it is.
constexpr int kRingNone_ = 0, kRingUf1_ = 1, kRingUf8_ = 2;
static int encoderRingOf_(ButtonId id)
{
    if (id == ButtonId::Uf1ChannelPush) return kRingUf1_;
    if (ButtonId pb; id == ButtonId::ChannelPush
        || (uf8::bindings::splitPerEncModeUf8Id(id, &pb, nullptr)
            && pb == ButtonId::ChannelPush))
        return kRingUf8_;
    return kRingNone_;
}
struct EncoderRing_ {
    int  (*seqAt)(int);
    bool (*visible)(int);
    void (*setVisible)(int, bool);
    void (*moveSeq)(int, int);
    const char* title;
    const char* tip;
};
static EncoderRing_ encoderRing_(bool uf8)
{
    EncoderRing_ r;
    r.seqAt      = uf8 ? reasixty_uf8EncoderSeqAt : reasixty_uf1EncoderSeqAt;
    r.visible    = uf8 ? reasixty_uf8EncoderModeVisible
                       : reasixty_uf1EncoderModeVisible;
    r.setVisible = uf8 ? reasixty_setUf8EncoderModeVisible
                       : reasixty_setUf1EncoderModeVisible;
    r.moveSeq    = uf8 ? reasixty_uf8EncoderMoveSeq : reasixty_uf1EncoderMoveSeq;
    r.title = uf8 ? "Channel encoder modes (UF8)" : "Channel encoder modes";
    r.tip   = uf8 ? "Order + visibility of the modes the channel encoder cycles "
                    "(hold ENC PUSH + turn)."
                  : "Order + visibility of the modes the channel encoder cycles "
                    "(hold MODE + turn).";
    return r;
}

// The control the editor under the device is on: the pane's selection, cut down
// to the open device tab (0 UF8, 1 UC1, 2 UF1). The selection persists across
// the tabs, but each tab only edits its own device's controls.
static ButtonId editSelectionFor_(ButtonId selected, int deviceTab, int editLayer)
{
    const bool selIsUc1 = idIsUc1_(selected);
    const bool selIsUf1 = idIsUf1_(selected);
    // A MIDI CC layer has its own editor above; the key editor stays away.
    const bool ccEditUf8 = deviceTab == 0
        && uf8::bindings::layerKind(editLayer) == uf8::bindings::LayerKind::MidiCc;
    return
        (deviceTab == 2) ? (selIsUf1 ? selected : ButtonId::None) : // UF1 tab: UF1 only
        (deviceTab == 1) ? (selIsUc1 ? selected : ButtonId::None) : // UC1 tab: UC1 only
        (ccEditUf8 || selIsUc1 || selIsUf1) ? ButtonId::None : selected; // UF8 tab: neither
}

// Which editor that control gets.
constexpr int kEditNone_ = 0, kEditKey_ = 1, kEditJog_ = 2, kEditSoftKey_ = 3,
              kEditBankCell_ = 4, kEditUf1Soft_ = 5;
static int editorKindFor_(ButtonId editSel)
{
    if (editSel == ButtonId::None) return kEditNone_;
    if (editSel >= ButtonId::TopSoftKey1
        && editSel <= ButtonId::TopSoftKey8)
        return kEditSoftKey_;
    if (editSel == ButtonId::VPotBank
     || editSel == ButtonId::SoftKey1Bank
     || editSel == ButtonId::SoftKey2Bank
     || editSel == ButtonId::SoftKey3Bank
     || editSel == ButtonId::SoftKey4Bank
     || editSel == ButtonId::SoftKey5Bank)
        return kEditBankCell_;
    if (editSel >= ButtonId::Uf1DisplaySoft1
        && editSel <= ButtonId::Uf1DisplaySoft4)
        return kEditUf1Soft_;
    // The jog wheel is drawBindingEditor's too, as a page of its own.
    return editSel == ButtonId::Uf1Jog ? kEditJog_ : kEditKey_;
}

// The rows above the editor, each for the keys it governs: "View:" for the four
// keys a UF1 view owns, "Encoder mode:" for the UF8's zoom pad and ENC PUSH,
// "Jog Mode:" for the UF1's nav cross and its jog wheel. `deviceTab` 0 UF8,
// 1 UC1, 2 UF1; `editSel` is the control the editor is on.
static bool editorShowsUf1ViewRow_(int deviceTab, ButtonId editSel)
{
    ButtonId vBase = ButtonId::None;
    return deviceTab == 2 && uf8::bindings::splitPerViewUf1Id(editSel, &vBase, nullptr);
}
static bool editorShowsUf8EncModeRow_(int deviceTab, ButtonId editSel)
{
    return deviceTab == 0 && uf8::bindings::splitPerEncModeUf8Id(editSel, nullptr, nullptr);
}
static bool editorShowsUf1JogModeRow_(int deviceTab, ButtonId editSel)
{
    const bool jogModeRelevant =
        editSel == ButtonId::Uf1Jog
        || uf8::bindings::splitPerModeNavId(editSel, nullptr, nullptr);
    return deviceTab == 2 && jogModeRelevant;
}
static const char* const kEncModeRowTip_ =
    "The zoom pad and ENC PUSH have their own bindings in every "
    "encoder mode. Switching here switches the UF8.";
// A click on a mode's name in the "Jog Mode:" list. A mode that is ticked off
// can be ticked back on, not selected: the device could not reach it.
static void pickUf1JogModeFromList_(int mode)
{
    if (reasixty_uf1JogModeVisible(mode)) reasixty_setUf1JogMode(mode);
}

// ---- the jog wheel's page: its rules, for both settings windows --------------
// Which of the built-in jog modes has fields of its own on the page.
constexpr int kJogModeItems_ = 2, kJogModeEnvelope_ = 3, kJogModeRazor_ = 4,
              kJogModeFades_ = 5, kJogModeLanes_ = 6;
// The user's own mode a jog mode is (0-based), or -1 for a built-in one.
static int jogUserSlotOf_(int jogMode)
{
    const int slot = jogMode - uf8::bindings::kUf1JogFirstUserMode;
    return (slot >= 0 && slot < uf8::bindings::kUf1JogUserModes) ? slot : -1;
}
// What a user mode's name field shows while it is empty.
static std::string jogUserNameHint_(int slot)
{
    char hint[16];
    snprintf(hint, sizeof(hint), "User %d", slot + 1);
    return hint;
}
static std::string jogUserHeader_(int slot, int jogMode)
{
    char hdr[48];
    snprintf(hdr, sizeof(hdr), "Own jog mode %d: %s", slot + 1,
             reasixty_uf1JogModeName(jogMode));
    return hdr;
}
// ⛔ Main only. REAPER hands a value only to a Main action
// (KBD_OnMainActionEx); a MIDI Editor action runs, but without one,
// so the dispatch fires nothing for it in this kind. The binding
// with direction is the Turn right one.
static bool jogUserRelOutsideMain_(int layer, int slot)
{
    namespace bnd = uf8::bindings;
    const bnd::Binding     turn  = bnd::getBinding(layer, bnd::uf1JogUserTurnId(slot, true));
    const bnd::ActionSlot& relSl = turn.shortPress[static_cast<int>(bnd::Modifier::Plain)];
    return relSl.type == bnd::ActionType::Reaper
        && relSl.section != bnd::kActionSectionMain;
}
// The line under the two kinds while the stored action is not a Main action.
static const char* jogUserRelNotice_(bool relative)
{
    return relative
        ? "This action is not a Main action and does nothing here. Use Left / right."
        : "One action with direction takes Main actions only.";
}
static int jogUserDividerClamped_(int divider)
{
    return std::clamp(divider, 1, uf8::bindings::kUf1JogUserDividerMax);
}
// What stands beside "Turn left...", "Turn right..." and "Action...": the
// action that turn fires.
static std::string jogTurnActionText_(int layer, ButtonId tid)
{
    namespace bnd = uf8::bindings;
    const bnd::Binding b = bnd::getBinding(layer, tid);
    const bnd::ActionSlot& pl = b.shortPress[static_cast<int>(bnd::Modifier::Plain)];
    if (pl.action.empty())                   return "(no action)";
    if (pl.type == bnd::ActionType::Reaper)  return reasixty_resolveActionName(pl.action, pl.section);
    if (pl.type == bnd::ActionType::Builtin) return bnd::builtinDisplayName(pl.action);
    return pl.action;
}
// Per-mode TIME axis unit + amount, for the live mode only. Razor (4)
// has no time axis at the wheel, so it shows none of this; Lanes (6)
// steps lanes, at the picker's rate, so neither does it, and the
// user's own modes count detents.
static bool jogModeHasTimeAxis_(int jogMode)
{
    return jogMode != kJogModeRazor_ && jogMode != kJogModeLanes_
        && jogMode < uf8::bindings::kUf1JogFirstUserMode;
}
// How the amount is written in a unit (0 seconds, 1 zoom, 2 grid): the ImGui
// field's format, and the same as decimals and a unit for the web field.
struct JogAmountFormat_ {
    const char* fmt;
    int         decimals;
    const char* unit;
};
static JogAmountFormat_ jogAmountFormat_(int unit)
{
    if (unit == 0) return {"%.4f s", 4, "s"};
    if (unit == 2) return {"%.2f grid", 2, "grid"};
    return {"%.4f view", 4, "view"};
}

} // namespace

// ---- the soft-key editors' rules, for both settings windows -------------------
// What the editors of a soft-key and of its bank decide and say
// (drawUserQuickSlotEditor_, drawUf1SoftBankSlotEditor_, drawSubBankCellEditor_,
// drawDynamicBankSettings_), as functions: the ImGui pane calls them where it
// draws, the web settings window where it builds its state and takes its
// messages (webui/BindingsBackend_SoftKeys.h, the section further down).

// The six banks of a set, as the matrix and every header name them.
static const char* const kBankSbName_[6] = { "V-POT", "Soft 1", "Soft 2",
                                             "Soft 3", "Soft 4", "Soft 5" };

// Layer 1 Q1/Q2 = SSL CS/BC focus: what the slot editor says above its header
// there. Slots the SSL plug-in occupies on this page are fixed (not
// user-editable); slots SSL leaves EMPTY (every BC bank 2-5, plus the gaps in
// the populated banks) fall through to the user-Quick store at
// (L0, Q1/Q2, page, slot) so the user can assign their own actions there
// (Frank 2026-06-23).
struct Uf8SlotSsl_ {
    std::string header;           // "" = no line
    const char* note = nullptr;   // nullptr = not one of SSL's pages
    bool        ends = false;     // nothing more to edit under the note
};
static Uf8SlotSsl_ uf8SlotSsl_(int layer, int quick, int subBank, int slot, int mod)
{
    Uf8SlotSsl_ v;
    if (!(layer == 0 && quick <= 1)) return v;
    const int domain = (quick == 1) ? 1 : 0;        // Q2 = BC
    const char* const* el = reasixty_softkeyStockLabels(domain, subBank);
    const char* stock = (el && el[slot]) ? el[slot] : "";
    if (stock && *stock) {
        char hdr[200];
        snprintf(hdr, sizeof(hdr),
                      "Top Soft-Key %d — %s   (Layer 1, %s)",
                      slot + 1, stock,
                      quick == 0 ? "Q1 = SSL CS" : "Q2 = SSL BC");
        v.header = hdr;
        // ⇨ PLAIN IS THE PLUG-IN'S, EVERY OTHER SET IS YOURS.
        // The whole key used to be refused here, which left the eight
        // occupied CS keys with no second set at all (Frank 2026-08-25:
        // "shift als mod für ALLE bänke öffnen (auch die SSL Factory)").
        // The Plain slot stays the plug-in parameter, unchanged and
        // uneditable; hold the modifier and the same key is a free slot.
        // The modifier switch is in the matrix above, so switching sets is
        // one click away from this message.
        if (mod == 0) {
            v.note = "Plain is fixed by the SSL plug-in on this page. Switch the "
                     "Modifier above to Shift and this key is yours: the plug-in "
                     "keeps the unmodified press, your action fires with FINE "
                     "held.";
            v.ends = true;
        } else {
            v.note = "The plug-in owns the unmodified press on this key. This set is "
                     "yours.";
        }
    } else {
        // Empty SSL slot → editable on every set, Plain included.
        v.note = "Free SSL slot — unused by the plug-in on this page. Assign any "
                 "action; it fires when this Top Soft-Key is pressed in this "
                 "CS/BC page.";
    }
    return v;
}

// Full breadcrumb. Frank 2026-05-13: "selbstverständlich" that the
// header carries every coordinate that defines what this slot is.
static std::string uf8SlotEditorHeader_(int layer, int quick, int subBank, int slot)
{
    static const char* const qLabels[3] = { "Q1", "Q2", "Q3" };
    char hdr[200];
    snprintf(hdr, sizeof(hdr),
                  "Editing: Top Soft-Key %d — %s   (Layer %d, %s)",
                  slot + 1, kBankSbName_[subBank], layer + 1, qLabels[quick]);
    return hdr;
}

// The kinds of dynamic bank, in the two orders the pane lists them: the slot
// editor's "Dynamic bank", and the matrices' menus with the UF1's list. Only
// the ORDER lives here; the wording is dynKindLabelForSet_'s and what is left
// out is dynKindOffered_'s.
static const uf8::bindings::DynamicBankKind kSlotEditorDynKinds_[] = {
    uf8::bindings::DynamicBankKind::None,        uf8::bindings::DynamicBankKind::FxBank,
    uf8::bindings::DynamicBankKind::ParamGroups, uf8::bindings::DynamicBankKind::TrackColours,
    uf8::bindings::DynamicBankKind::Favourites,  uf8::bindings::DynamicBankKind::HueScenes,
    uf8::bindings::DynamicBankKind::DynaMountPresets,
    uf8::bindings::DynamicBankKind::CsFavourites, uf8::bindings::DynamicBankKind::BcFavourites,
    uf8::bindings::DynamicBankKind::ObsScenes,
    uf8::bindings::DynamicBankKind::RmeSnapshots, uf8::bindings::DynamicBankKind::RmeLayouts,
    uf8::bindings::DynamicBankKind::SelectionSets, uf8::bindings::DynamicBankKind::Lanes,
};
static const uf8::bindings::DynamicBankKind kBankMenuDynKinds_[] = {
    uf8::bindings::DynamicBankKind::None,         uf8::bindings::DynamicBankKind::FxBank,
    uf8::bindings::DynamicBankKind::ParamGroups,  uf8::bindings::DynamicBankKind::TrackColours,
    uf8::bindings::DynamicBankKind::Favourites,   uf8::bindings::DynamicBankKind::CsFavourites,
    uf8::bindings::DynamicBankKind::BcFavourites, uf8::bindings::DynamicBankKind::HueScenes,
    uf8::bindings::DynamicBankKind::DynaMountPresets,
    uf8::bindings::DynamicBankKind::ObsScenes,
    uf8::bindings::DynamicBankKind::RmeSnapshots, uf8::bindings::DynamicBankKind::RmeLayouts,
    uf8::bindings::DynamicBankKind::SelectionSets, uf8::bindings::DynamicBankKind::Lanes,
};

// ⇨ A DYNAMIC SUB-BANK HAS NO STATIC SLOTS TO EDIT. Without this the editor
// happily took assignments for all 8 keys and none of them could ever fire —
// the only hint was hidden one click away, on the Sub-Bank cell (Frank
// 2026-08-18). What the slot editor says over a dynamic bank, and whether it
// ends after the bank's settings.
struct Uf8SlotDyn_ {
    // TWO answers, both needed: what the surface will DO on the set being
    // edited (own kind, else Plain's), and what this set owns ITSELF, which
    // is what the list edits. Showing the inherited kind in the list would
    // make "Off" look like a no-op.
    uf8::bindings::DynamicBankKind effective = uf8::bindings::DynamicBankKind::None;
    uf8::bindings::DynamicBankKind own       = uf8::bindings::DynamicBankKind::None;
    std::string title;                                     // "This soft-key bank is dynamic: FX (focused track)."
    const char* notes[2] = { nullptr, nullptr };           // the grey lines under it
    int         noteCount = 0;
    // ⇨ THE SLOTS ARE ONLY DEAD WHERE THE BANK IS THIS SET'S OWN.
    // A set that merely inherits Plain's bank still fires what you put
    // in it (setOwnsDynamicKey_), so hiding its editor would hide the
    // only place to put it.
    bool        ends = false;
};
static Uf8SlotDyn_ uf8SlotDyn_(int layer, int quick, int subBank, int mod)
{
    using namespace uf8::bindings;
    Uf8SlotDyn_ v;
    bool dynOwn = false;
    v.effective = getSubBankDynamicFor(layer, quick, subBank, mod, &dynOwn);
    v.own       = getSubBankDynamic(layer, quick, subBank, mod);
    if (v.effective == DynamicBankKind::None) return v;
    char note[200];
    snprintf(note, sizeof(note),
                  "This soft-key bank is dynamic: %s.",
                  dynKindLabel_(v.effective));
    v.title = note;
    if (mod == 0) {
        v.notes[v.noteCount++] =
            "All 8 keys come from the focused track, so this slot "
            "never fires. Its assignment is kept for when you switch "
            "back.";
        if (v.effective == DynamicBankKind::FxBank) {
            v.notes[v.noteCount++] =
                "Shift / Cmd / Ctrl / long-press run the FX-key "
                "gestures instead. They are set on the bank cell.";
        }
        if (v.effective == DynamicBankKind::SelectionSets) {
            v.notes[v.noteCount++] = kSelsetBankGestures_;
        }
    } else if (dynOwn) {
        v.notes[v.noteCount++] =
            "This set has a bank of its own, so its 8 keys come from "
            "the focused track too and this slot never fires.";
    } else {
        // Since 1a602ba a set is not dead over a dynamic bank: what you
        // put here fires instead of that key's gesture, and what you
        // leave empty keeps it. The old wording said the slot never
        // fires, which is now only true of Plain.
        v.notes[v.noteCount++] =
            "Inherited from Plain. What you assign in this set fires "
            "instead of this key's FX gesture; leave it empty and the "
            "gesture runs as before.";
    }
    v.ends = (mod == 0 || dynOwn);
    return v;
}

// A soft-key's "Label". The name belongs to the set on screen: Binding::label
// is the key's Plain name; a modifier set carries its own in ActionSlot::label,
// which is what the surface reads for it.
static const std::string& softKeyLabelShown_(const uf8::bindings::Binding& bd, int mod)
{
    return (mod == 0) ? bd.label : bd.shortPress[mod].label;
}
// What was typed into it. `autoWhenEmpty` (the UF1's keys): an emptied Plain
// name is filled from the action at once, so the field shows what the screen
// will show.
static void setSoftKeyLabel_(uf8::bindings::Binding& bd, int mod, const char* text, bool autoWhenEmpty)
{
    using namespace uf8::bindings;
    if (mod == 0) {
        bd.label = text;
        // The flag has to be honest: the async action browser reads it, and
        // a name typed here is a name the user chose.
        bd.labelIsUserSet = !bd.label.empty();
        if (autoWhenEmpty && !bd.labelIsUserSet)
            bd.label = autoLabelForAction_(
                bd.shortPress[static_cast<int>(Modifier::Plain)]);
    } else {
        bd.shortPress[mod].label = text;
    }
}

// ⇨ A MODIFIER SET HAS ITS OWN LED, like everything else about it.
// On Plain the two rows edit the KEY's colour (Binding::color); on a modifier
// set they edit that set's override (ActionSlot::led), which the painters
// resolve through effectiveLed*. Without this the Shift set could never look
// different from Plain: you set a colour, and it landed on the key
// (Frank 2026-08-18). The rows start out showing the colour the set paints
// right now, which is the key's until the set claims one of its own.
struct SoftKeyLed_ {
    uint8_t                   act[3] = {0, 0, 0}, ina[3] = {0, 0, 0};
    uf8::bindings::Brightness actBri = uf8::bindings::Brightness::Bright;
    uf8::bindings::Brightness inaBri = uf8::bindings::Brightness::Dim;
};
// What the "Active" and "Inactive" rows show.
static SoftKeyLed_ softKeyLedShown_(const uf8::bindings::Binding& bd, int mod)
{
    using namespace uf8::bindings;
    SoftKeyLed_ v;
    const auto& lsp = bd.shortPress[mod];
    effectiveLedActive  (bd, lsp, v.act, v.actBri);
    effectiveLedInactive(bd, lsp, v.ina, v.inaBri);
    // On Plain the rows show and write the key's own fields, so what the
    // editor offers is what it can store. On a set they show what the set
    // paints (its override, else the key's) and the first edit writes the
    // override.
    if (mod == 0) {
        for (int c = 0; c < 3; ++c) {
            v.act[c] = bd.color[c];
            v.ina[c] = bd.inactiveColor[c];
        }
        v.actBri = bd.brightness;
        v.inaBri = bd.inactiveBrightness;
    }
    return v;
}
// The rows as they stand after an edit, into the key or into the set's override.
static void storeSoftKeyLed_(uf8::bindings::Binding& bd, int mod, const SoftKeyLed_& led)
{
    if (mod == 0) {
        for (int c = 0; c < 3; ++c) {
            bd.color[c]         = led.act[c];
            bd.inactiveColor[c] = led.ina[c];
        }
        bd.brightness         = led.actBri;
        bd.inactiveBrightness = led.inaBri;
        return;
    }
    // An edit on this set writes the override; from here the set
    // stops following the key.
    auto& lsp = bd.shortPress[mod];
    for (int c = 0; c < 3; ++c) {
        lsp.led.color[c]         = led.act[c];
        lsp.led.inactiveColor[c] = led.ina[c];
    }
    lsp.led.brightness         = led.actBri;
    lsp.led.inactiveBrightness = led.inaBri;
    lsp.led.hasActive   = true;
    lsp.led.hasInactive = true;
}
// "Follow the key" is there: a modifier set that has claimed a colour.
static bool softKeyLedIsOwn_(const uf8::bindings::Binding& bd, int mod)
{
    return mod != 0 && (bd.shortPress[mod].led.hasActive || bd.shortPress[mod].led.hasInactive);
}

// The UF1 slot editor's header.
static std::string uf1SlotEditorHeader_(int bank, int slot)
{
    using namespace uf8::bindings;
    char hdr[120];
    if (const int set = uf1BankSideCarSet(bank); set >= 0)
        snprintf(hdr, sizeof(hdr), "Editing: Soft-Key %d  (%s, bank %d / %d)",
                 slot + 1, uf1BankSetName_(set),
                 bank - uf1SideCarBankBase(set) + 1, kUf1SideCarBankCount);
    else
        snprintf(hdr, sizeof(hdr), "Editing: Soft-Key %d  (Bank %d / %d)",
                 slot + 1, bank + 1, kUf1SoftBankCount);
    return hdr;
}
// What the UF1 slot editor's widgets changed, into the store. `labelActionBefore`
// is the Plain slot's action as it was (actionIdentity_): only a change of that
// refreshes a name the user has not typed.
static void commitUf1SoftKey_(int bank, int slot, uf8::bindings::Binding& bd,
                              const std::string& labelActionBefore)
{
    refreshAutoLabel_(bd, labelActionBefore);
    uf8::bindings::setUf1SoftBankSlot(bank, slot, bd);
}

// -- a dynamic bank's settings (drawDynamicBankSettings_, and the UF1's under its matrix)

// "Page with": the FX bank pages 1-8 / 9-16 / … via a chosen control, and so
// does the Lanes bank (fourteen takes are two pages).
static const char* const kDynPageCtrlNames_[5] = {
    "(no paging — stays on 1-8)", "UF8 encoder",
    "UC1 Encoder 1", "UC1 Encoder 2", "UF8 Bank ◄ ►",
};
static bool dynKindPages_(uf8::bindings::DynamicBankKind k)
{
    return k == uf8::bindings::DynamicBankKind::FxBank || k == uf8::bindings::DynamicBankKind::Lanes;
}

// ⛔ THE LEFTOVERS THAT NOTHING USED TO MENTION. A sub-bank switched to a
// dynamic kind keeps whatever static slots it already had, and any of
// them stored under a HELD MODIFIER still beats the computed key. So an
// old favourites bank turned into a Hue Scenes bank went on firing
// switch_bc_* under Shift, and both the labels and the press followed it
// — which reads as the new bank being broken (Frank 2026-08-27: "mit
// Shift kommt IRGENDWAS (Favorites?) obwohl auf Shift ebene gar nichts
// ist!"). It was there; nothing showed it.
//
// Named, not deleted: those slots are the user's, and the same overlay is
// a feature when it is deliberate. The button is the tidy-up, and it
// clears ONLY the modifier layers — Plain stays, because a dynamic bank
// ignores it anyway and switching the kind back off must find the bank
// as it was.
// How many of the bank's 8 keys carry such a slot; 0 over a bank that is not
// dynamic.
static int dynShadowedKeys_(int layer, int quick, int sub, int mod)
{
    using namespace uf8::bindings;
    // ⛔ THE EFFECTIVE KIND, not the set's own. On a modifier set the own kind
    // is None (the set inherits Plain's bank), so keying the warning on it hid
    // it from the exact screen where the leftovers bite.
    if (getSubBankDynamicFor(layer, quick, sub, mod) == DynamicBankKind::None) return 0;
    int shadowed = 0;
    for (int s = 0; s < 8; ++s) {
        const auto bd = getUserQuickSlot(layer, quick, sub, s);
        for (int m = 1; m < kModifierCount; ++m) {
            const auto& sp = bd.shortPress[m];
            if (sp.type != ActionType::Noop
                || !sp.action.empty()) { ++shadowed; break; }
        }
    }
    return shadowed;
}
static std::string dynShadowedWarning_(int shadowed)
{
    char msg[220];
    snprintf(msg, sizeof(msg),
        "%d of the 8 keys still carry a stored action under a held "
        "modifier. Those win over the computed key, label and press "
        "both, so holding Shift here shows the old bank, "
        "not this one.", shadowed);
    return msg;
}
// "Clear the modifier slots on these 8 keys".
static void clearDynShadowedSlots_(int layer, int quick, int sub)
{
    for (int s = 0; s < 8; ++s) {
        auto bd = uf8::bindings::getUserQuickSlot(layer, quick, sub, s);
        for (int m = 1; m < uf8::bindings::kModifierCount; ++m)
            bd.shortPress[m] = uf8::bindings::ActionSlot{};
        uf8::bindings::setUserQuickSlot(layer, quick, sub, s, bd);
    }
}

// The five gestures of a key of an FX bank and of a Parameter Groups bank, and
// what each can do. GLOBAL (g_fxBankOp drives every FX bank on every surface),
// so both bank editors show the same five lists rather than one surface
// silently inheriting settings it never displays.
static const char* const kBankGestureNames_[5] = {
    "Push", "+Shift", "+Cmd", "+Ctrl", "Long-press",
};
static const char* const kFxBankOpNames_[9] = {
    "(nothing)", "Focus FX (surface follows)",
    "Float/close FX window", "Bypass toggle",
    "FX solo (bypass others)", "Offline toggle",
    "Delete FX", "Move FX up", "Move FX down",
};
static const char* const kPgBankOpNames_[3] = {
    "(nothing)",
    "Join / leave the group",
    "Group on / off",
};
static const char* const kFxBankGesturesNote_ =
    "FX-key gestures (global — applies to every FX bank):";
static const char* const kPgBankGesturesTip_ =
    "Group-key gestures (global). The keys are the eight groups; a\n"
    "lit key means the focused track is in that one.";
static const char* const kPgBankGesturesTipAfter_ =
    "Join / leave applies to every selected track. Names,\n"
    "membership and the on/off flag are in Settings, Parameter\n"
    "Groups.";
// setOwnsThisBank: the bank being edited belongs to a MODIFIER SET, so that
// modifier is spent getting here and the press fires the bank's plain push
// (dispatchDynamicPress_ forces gesture 0). shiftSetIsItsOwn: we are editing
// Plain and the Shift set of the same bank carries its own dynamic kind, so
// Shift switches banks instead of reaching this one. Either way the row would
// promise something the surface cannot do, so it says so instead.
struct BankGestureFlags_ {
    bool setOwnsThisBank  = false;
    bool shiftSetIsItsOwn = false;
};
static BankGestureFlags_ uf8BankGestureFlags_(int layer, int quick, int sub, int mod)
{
    using namespace uf8::bindings;
    BankGestureFlags_ f;
    f.setOwnsThisBank  = mod != 0 && getSubBankDynamic(layer, quick, sub, mod) != DynamicBankKind::None;
    f.shiftSetIsItsOwn = mod == 0 && getSubBankDynamic(layer, quick, sub, 1) != DynamicBankKind::None;
    return f;
}
static BankGestureFlags_ uf1BankGestureFlags_(int bank, int mod)
{
    using namespace uf8::bindings;
    BankGestureFlags_ f;
    f.setOwnsThisBank  = mod != 0 && getUf1SoftBankDynamic(bank, mod) != DynamicBankKind::None;
    f.shiftSetIsItsOwn = mod == 0 && getUf1SoftBankDynamic(bank, 1) != DynamicBankKind::None;
    return f;
}
// The line that stands in place of gesture `g`'s list, "" where the list is.
static std::string bankGestureBlocked_(int g, const BankGestureFlags_& f)
{
    const char* why = nullptr;
    if (f.setOwnsThisBank && g >= 1 && g <= 3)
        why = "the modifier already got you to this bank";
    else if (f.shiftSetIsItsOwn && g == 1)
        why = "this bank's Shift set is a bank of its own";
    if (!why) return {};
    char line[160];
    snprintf(line, sizeof(line), "%s   not on this bank: %s",
                  kBankGestureNames_[g], why);
    return line;
}

// -- the bank cell's editor (drawSubBankCellEditor_)

// Which of the six banks a bank key is, -1 for any other control.
static int subBankIndexOf_(uf8::bindings::ButtonId id)
{
    using uf8::bindings::ButtonId;
    switch (id) {
        case ButtonId::VPotBank:     return 0;
        case ButtonId::SoftKey1Bank: return 1;
        case ButtonId::SoftKey2Bank: return 2;
        case ButtonId::SoftKey3Bank: return 3;
        case ButtonId::SoftKey4Bank: return 4;
        case ButtonId::SoftKey5Bank: return 5;
        default: return -1;
    }
}
// ⇨ LAYER 1 Q1/Q2 ARE SSL'S ROWS ONLY WHERE SSL PUT SOMETHING.
// This used to bail out for the whole Quick, which was wrong: the input
// path has dispatched the free slots of those rows to user bindings since
// 2026-06-23 and the painter lights them, so the capability was there with
// no way to configure it (Frank 2026-08-25). Now only the OCCUPIED slots
// stay SSL's; a page SSL leaves entirely empty (BC banks 2-5, and the gaps
// elsewhere) is a normal user Sub-Bank. What the editor says above its
// header on those two Quicks; both empty anywhere else.
struct BankCellSsl_ {
    std::string header, note;
};
static BankCellSsl_ bankCellSsl_(int layer, int quick, int sbIdx)
{
    BankCellSsl_ v;
    const bool sslRow  = (layer == 0 && quick <= 1);
    const bool sslIsBc = (quick == 1);
    if (!sslRow) return v;
    char hdr[200];
    snprintf(hdr, sizeof(hdr), "%s   (Layer 1, %s)", kBankSbName_[sbIdx],
                  sslIsBc ? "Q2 = SSL BC" : "Q1 = SSL CS");
    v.header = hdr;
    int occupied = 0;
    for (int s = 0; s < 8; ++s)
        if (reasixty_sslSoftKeySlotOccupied(sslIsBc, sbIdx, s)) ++occupied;
    if (occupied == 8) {
        v.note =
            "Every key on this page carries an SSL parameter. Only the "
            "Shift set is yours here; the Plain set stays plug-in-driven.";
    } else if (occupied > 0) {
        char note[220];
        snprintf(note, sizeof(note),
                 "%d of 8 keys carry an SSL parameter and stay "
                 "plug-in-driven on Plain. The other %d are yours, and the "
                 "Shift set is yours on all of them.",
                 occupied, 8 - occupied);
        v.note = note;
    } else {
        v.note =
            "SSL leaves this whole page empty, so all eight keys are "
            "yours, dynamic banks included.";
    }
    return v;
}
static std::string bankCellEditorHeader_(int layer, int quick, int sbIdx, int mod)
{
    char hdr[160];
    snprintf(hdr, sizeof(hdr),
                  "Editing: soft-key bank %s, %s   (Layer %d, Quick %d)",
                  kBankSbName_[sbIdx], kModifierName_[mod],
                  layer + 1, quick + 1);
    return hdr;
}
static std::string bankCellLedHeader_(int layer, int quick, int sbIdx)
{
    char ledHdr[160];
    snprintf(ledHdr, sizeof(ledHdr),
                  reasixty_sp("LED colours for soft-key bank %s on (Layer %d, Quick %d)",
                              "LED colors for soft-key bank %s on (Layer %d, Quick %d)"),
                  kBankSbName_[sbIdx], layer + 1, quick + 1);
    return ledHdr;
}

// ⇨ THE SURFACE SHOWS THE SET YOU ARE EDITING, AND FIRES IT.
// The picker latches so you can let FINE go and reach for the mouse, but the
// hardware kept following the physically held key and fell back to Plain the
// moment you released — editor on Shift, surface on Plain (Frank 2026-08-25).
// Pinning the shared soft-key modifier takes labels, LEDs and the dispatch with
// it in one move, because all three read bankModifierSnapshot; Frank's call was
// display AND press, so the key you see under Shift is the key that fires.
// Published by main.cpp's tick EVERY tick (reasixty_publishSettingsModifierPin),
// including the ticks on which no window shows the pane — otherwise closing the
// window mid-edit would leave the surface pinned to a set with no way back.
// ⚠ "On screen" means the pane ASKED FOR ITS STATE since the last tick
// (bindweb::shownTick), not "the rail is on this entry": only then does the
// edge tracker run, without which FINE could not move the pin and the surface
// would sit on a set with no way back to Plain.

// ⇨ PRESS-TO-PICK (Frank 22.09.): while the Bindings pane is on screen, a
// press on a surface selects that button here instead of running it. The
// surfaces read the flag on their input threads and post the pick; the pane
// (bindweb::shown) takes it on the main thread. Pick = (tab << 16) | ButtonId,
// -1 = none.
static std::atomic<bool> g_bindingsPaneLive{false};
static std::atomic<int>  g_bindingsPick{-1};
// Settings → Behaviour → Bindings, "Press on a surface selects it" (Frank
// 22.09.: an option to switch the whole thing off). Default on. Read and
// written on the main thread only; the surfaces see it through g_bindingsPaneLive.
static bool g_bindingsPressPick       = true;
static bool g_bindingsPressPickLoaded = false;
bool reasixty_bindingsPressPick()
{
    if (!g_bindingsPressPickLoaded) {
        g_bindingsPressPickLoaded = true;
        const char* v = GetExtState("rea_sixty", "bindings_press_pick");
        if (v && *v) g_bindingsPressPick = (std::atoi(v) != 0);
    }
    return g_bindingsPressPick;
}
void reasixty_setBindingsPressPick(bool on)
{
    g_bindingsPressPickLoaded = true;
    g_bindingsPressPick = on;
    SetExtState("rea_sixty", "bindings_press_pick", on ? "1" : "0", true);
}
bool reasixty_bindingsPaneLive() { return g_bindingsPaneLive.load(); }
void reasixty_bindingsPick(int tab, int buttonId)
{
    g_bindingsPick.store(((tab & 0xFF) << 16) | (buttonId & 0xFFFF));
}

static bool takeWebBindingsDrew_();   // takes and clears it; defined with the web section
void reasixty_publishSettingsModifierPin()
{
    // The web window asked for the pane's state since the last tick
    // (bindweb::shownTick, further down).
    const bool shown = takeWebBindingsDrew_();
    uf8::bindings::setBankModifierPin(shown ? g_slotEditModIdx : -1);
    // The same test: a pane that is not shown must not eat presses. And only
    // while the option is on.
    g_bindingsPaneLive.store(shown && reasixty_bindingsPressPick());
}

// ---- the soft-key matrices' rules, for both settings windows ------------------
// What the two matrices, their right-click menus and the dialogs those open
// decide and say, as functions: the ImGui pane calls them where it draws, the
// web settings window where it builds its state and takes its messages
// (webui/BindingsBackend_SoftKeys.h, the section further down).

// "Set 4, Soft 2" / "Set 4, Soft 2 (Shift)" — the cell, said the way the matrix
// says it. Every dialog below names its target with this, so a menu opened on
// the wrong cell is obvious before anything is overwritten.
static std::string bankCellLabel_(int setNo, int sb, int mod)
{
    char b[96];
    snprintf(b, sizeof(b), "Set %d, %s%s", setNo,
             kBankSbName_[(sb < 0 || sb > 5) ? 0 : sb],
             mod == 0 ? "" : " (Shift)");
    return std::string(b);
}

// Turn "Favourites" into "Favorites" for the American spelling, the same way
// the factory list did when it lived under the matrix.
static std::string bankFacDisplay_(std::string n)
{
    if (std::string(reasixty_sp("u", "a")) == "a")
        for (size_t q; (q = n.find("Favourite")) != std::string::npos;)
            n.replace(q, 9, "Favorite");
    return n;
}

// "Bank 3" / "Bank 3 (Shift)" — the UF1's bank, said the way its matrix says it.
static std::string uf1BankCellLabel_(int bank, int mod)
{
    char b[64];
    snprintf(b, sizeof(b), "Bank %d%s", bank + 1, mod == 0 ? "" : " (Shift)");
    return std::string(b);
}

// Is there anything here to copy or clear? On Plain that includes a filled
// Shift set, because copying Plain takes Shift along (copyUf1BankToClipboard).
static bool uf1BankMenuFilled_(int bank, int mod)
{
    using namespace uf8::bindings;
    return uf1BankSetHasContent(bank, mod)
        || (mod == 0 && uf1BankSetHasContent(bank, 1));
}

// -- the UF8's "Soft-Key Sets" matrix

// ⇨ THE NUMBER IS ALSO THE HANDLE: drag it onto another number and the two
// sets trade places. SSL's two rows stay put.
static bool softKeySetMovable_(int setNo) { return setNo < 8; }
// "Set 3": the hint of a set's name field, and what a dragged set is called.
static std::string softKeySetLabel_(int setNo)
{
    char what[24];
    snprintf(what, sizeof(what), "Set %d", setNo);
    return what;
}
// The hint of the field a bank's cell turns into while it is renamed.
static const char* const kBankRenameHint_ = "name this bank";
// What heads the column of the sets' numbers and names.
static const char* const kSetMatrixSetHead_ = "Set";

// One bank's cell.
struct SetMatrixCell_ {
    std::string text;          // the bank's name, or the dash
    bool filled    = false;    // it holds something in the set shown (the menu's Copy / Cut / Clear)
    bool sslSet    = false;    // a page the SSL plug-in fills
    bool here      = false;    // the bank the surface is on
    bool draggable = false;
};
static SetMatrixCell_ setMatrixCell_(int setNo, int sl, int sq, int c, int mod,
                                     int editLayer, int editQuick, int editSubBank)
{
    SetMatrixCell_ v;
    char cell[80] = {0};
    // The row's first column IS the set, so the cell says
    // the bank half only.
    reasixty_uf8BankDisplayNameBare(sl, sq, c, mod, cell, sizeof(cell));
    // An unnamed, empty bank reads as its own coordinates,
    // which in a matrix that already says both is noise. Show
    // a dash there and let the eye find what is filled.
    // ⇨ SSL'S SIX PAGES ARE NEVER EMPTY. subBankHasContent
    // answers for the USER store, and on Sets 8/9 that store
    // holds only the free-slot overrides — so the two rows
    // came up as five dashes and one cell, in whichever page
    // happened to carry an override, while the pages the
    // plug-in actually fills read as nothing at all
    // (Frank 2026-09-02). Those six exist by definition.
    // ⚠ Only the pages the plug-in FILLS are always there.
    // The bus comp fills two of its six and leaves four
    // empty; those four are ordinary user banks and show a
    // dash until something is in them, like anywhere else.
    v.sslSet = (setNo == 8 || setNo == 9)
        && !reasixty_sslSoftKeyBankFullyFree(setNo == 9, c);
    v.filled = v.sslSet
        || uf8::bindings::subBankHasContent(sl, sq, c, mod);
    v.text = v.filled ? std::string(cell) : std::string("\xE2\x80\x94");
    v.here = (sl == editLayer && sq == editQuick && c == editSubBank);
    // ⇨ DRAG A CELL ONTO A CELL. Not a page the plug-in
    // fills: the store only holds its free slots.
    v.draggable = !v.sslSet
        && (mod == 0 ? v.filled
                     : uf8::bindings::subBankSetHasContent(sl, sq, c, mod));
    return v;
}
// A bank dropped on a bank: it is now in the cell it was dropped on, and that
// is the bank the pane and the surface go to, like a click on it.
static void dropBankAndEngage_(int fromL, int fromQ, int fromSb, int toL, int toQ, int toSb,
                               int mod, uf8::bindings::SoftKeyDrop how)
{
    if (uf8::bindings::dropBank(fromL, fromQ, fromSb, toL, toQ, toSb, mod, how))
        reasixty_engageSoftKeyBank(toL, toQ, toSb);
}
// ⇨ A DYNAMIC BANK HAS SETS TOO, and used to have the row taken away.
// The reasoning was that the modifiers over a dynamic bank already run
// the FX-key gestures, which is true and is not the whole picture: the
// gesture only exists where you left the set EMPTY. Assign something to
// the Shift slot and it fires; leave it empty and the gesture runs, as
// it always has. Nobody loses a gesture they were using, and the sets
// stop being unreachable (Frank 2026-08-25: "wenn dynamic bank
// zugewiesen auch kein shift möglich. muss doch möglich sein?").
// The three non-FX kinds (colours, groups, favourites) never had
// gestures on Shift in the first place, so there the set is simply free.
// The line under the matrix that says which of the two it is; nullptr on Plain
// and over a bank that is not dynamic.
static const char* uf8MatrixDynNotice_(int editLayer, int editQuick, int editSubBank, int mod)
{
    bool dynOwn = false;
    const bool isDyn =
        editQuick >= 0
        && uf8::bindings::getSubBankDynamicFor(
               editLayer, editQuick, editSubBank, mod, &dynOwn)
           != uf8::bindings::DynamicBankKind::None;
    if (!isDyn || mod == 0) return nullptr;
    return dynOwn
        ? "This set is a dynamic bank of its own. Its 8 keys come from "
          "the focused track and the slots below are idle."
        : "This bank is dynamic on Plain and this set takes it. A key "
          "you assign in this set fires instead of that key's FX "
          "gesture; one you leave empty keeps the gesture. Give the "
          "set a bank of its own in the slot editor below.";
}

// -- the UF1's "Soft-Key Banks" matrix

static std::string uf1BankDisplayName_(int b, int mod)
{
    char nm[64] = {0};
    reasixty_uf1BankDisplayName(b, mod, nm, sizeof(nm));
    return nm;
}
// The head of a bank's column (`col`: its place among the ten).
// ⇨ THE NUMBER IS ALWAYS THERE, the name only when there is
// one to say. reasixty_uf1BankDisplayName falls back to
// "SOFT n" for an unnamed static bank, which in a column
// already headed by its number says nothing twice — so the
// two questions it answers are asked here directly: did the
// user name it, and is it dynamic. Everywhere it is neither,
// the header is the bare number.
static std::string uf1BankHeaderText_(int b, int col, int mod)
{
    using namespace uf8::bindings;
    const bool named = !getUf1SoftBankName(b, mod).empty();
    const bool dyn   = getUf1SoftBankDynamicFor(b, mod) != DynamicBankKind::None;
    char hdr[96];
    if (named || dyn)
        snprintf(hdr, sizeof(hdr), "%d %s", col + 1, uf1BankDisplayName_(b, mod).c_str());
    else
        snprintf(hdr, sizeof(hdr), "%d", col + 1);
    return hdr;
}
// One key's cell.
struct Uf1MatrixCell_ {
    std::string text;
    bool dynamic    = false;   // the bank computes its keys: the column carries the kind
    bool hasContent = false;   // there is something on the key to drag
};
static Uf1MatrixCell_ uf1MatrixCell_(int b, int s, int mod)
{
    using namespace uf8::bindings;
    Uf1MatrixCell_ v;
    // What the cell says, by the surface's own label rule
    // (the same cascade the mock LCD above uses): the set's
    // own name, Plain's key name on Plain, else the action's
    // fallback label. A dynamic bank computes all four keys,
    // so its stored slots are dead text and the column
    // carries the kind instead.
    const DynamicBankKind kind = getUf1SoftBankDynamicFor(b, mod);
    if (kind != DynamicBankKind::None) {
        v.dynamic = true;
        v.text    = dynKindShort_(kind);
    } else {
        const Binding sb = getUf1SoftBankSlot(b, s);
        v.hasContent = softKeyHasContent(sb, mod);
        const auto& sp = sb.shortPress[mod];
        if (!sp.label.empty())
            v.text = sp.label;
        else if (mod == 0 && !sb.label.empty())
            v.text = sb.label;
        else if (!sp.action.empty())
            v.text = softKeyFallbackLabel(sp);
    }
    if (v.text.size() > 12) v.text.resize(12);
    // ⇨ AN EMPTY SLOT IS A DASH, NOT "SOFT n". The mock LCD
    // shows what the hardware will show and so fills that in;
    // this table answers "where is anything", and a grid of
    // forty placeholder names answers it the wrong way. Same
    // dash the UF8 matrix uses for an empty bank.
    if (v.text.empty()) v.text = "\xE2\x80\x94";
    return v;
}
static std::string uf1MatrixRowName_(int s)
{
    char rowName[24];
    snprintf(rowName, sizeof(rowName), "Soft-Key %d", s + 1);
    return rowName;
}
// What a dragged key is called: "Bank 3, Soft-Key 2".
static std::string uf1KeyDragLabel_(int b, int s, int mod)
{
    char what[64];
    snprintf(what, sizeof(what), "%s, Soft-Key %d",
             uf1BankCellLabel_(b, mod).c_str(), s + 1);
    return what;
}
// ⇨ THE PANEL SHOWS THE NAME FOR AS LONG AS IT IS BEING TYPED. What is typed
// is what the glass will show, seven-segment approximations included; an empty
// box previews the fallback name, which is what the hint says too.
static void previewUf1BankName_(int b, int mod, const char* typed)
{
    if (!reasixty_uf1Connected()) return;
    reasixty_uf1PreviewOnPanel((typed && typed[0]) ? typed : uf1BankDisplayName_(b, mod).c_str());
}
// The typed name becomes the bank's.
static void commitUf1BankName_(int b, int mod, const char* typed)
{
    uf8::bindings::setUf1SoftBankName(b, mod, typed);
    // ⇨ AND THE PANEL SHOWS WHAT IT WILL SHOW. Five
    // letters have no shape on seven segments (K M V W
    // X) and the font approximates them without saying
    // so, which is why the field previews on the
    // panel while you type. The committed name goes to the
    // glass the same way.
    if (reasixty_uf1Connected())
        reasixty_uf1PreviewOnPanel(uf1BankDisplayName_(b, mod).c_str());
}
// A bank dropped on a bank, a key on a key: what was dragged is now where it
// was dropped, and that is what the pane and the surface go to. True: it moved.
static bool dropUf1BankAndEngage_(int from, int to, int mod, uf8::bindings::SoftKeyDrop how)
{
    if (!uf8::bindings::dropUf1Bank(from, to, mod, how)) return false;
    uf1EditSetLiveBank_(to);
    return true;
}
static bool dropUf1KeyAndEngage_(int fromBank, int fromSlot, int toBank, int toSlot, int mod,
                                 uf8::bindings::SoftKeyDrop how)
{
    if (!uf8::bindings::dropUf1Key(fromBank, fromSlot, toBank, toSlot, mod, how)) return false;
    uf1EditSetLiveBank_(toBank);
    return true;
}
// ⇨ A DYNAMIC BANK HAS SETS TOO — the same correction the UF8 side got
// in 1a602ba, which this one did not (Frank 2026-08-25: "ja, UF1 auch
// nachziehen"). The line under the matrix; nullptr on Plain and over a bank
// that is not dynamic.
static const char* uf1MatrixDynNotice_(int bank, int mod)
{
    bool dynOwn = false;
    const bool isDyn =
        uf8::bindings::getUf1SoftBankDynamicFor(bank, mod, &dynOwn)
        != uf8::bindings::DynamicBankKind::None;
    if (!isDyn || mod == 0) return nullptr;
    return dynOwn
        ? "This set is a dynamic bank of its own. Its 4 keys come from "
          "the focused track and the slots below are idle."
        : "This bank is dynamic on Plain and this set takes it. A key "
          "you assign in this set fires instead of that key's FX "
          "gesture; one you leave empty keeps the gesture.";
}
// What the UF1's "Dynamic bank" list reads while it is closed. Its entries are
// dynKindLabelForSet_'s; this is the closed list's own wording.
static const char* uf1DynComboPreview_(uf8::bindings::DynamicBankKind curKind, int mod)
{
    using uf8::bindings::DynamicBankKind;
    struct DynOpt { DynamicBankKind kind; const char* label; };
    static const DynOpt kUf1DynOpts[] = {
        { DynamicBankKind::None,         "Off (static slots)" },
        { DynamicBankKind::FxBank,       "FX (focused track)" },
        { DynamicBankKind::ParamGroups,  "Parameter Groups" },
        { DynamicBankKind::TrackColours,
      reasixty_sp("Track Colours", "Track Colors") },
        { DynamicBankKind::Favourites,   "CS / BC Favourites (follows focus)" },
        { DynamicBankKind::CsFavourites, "CS Favourites" },
        { DynamicBankKind::BcFavourites, "BC Favourites" },
        { DynamicBankKind::HueScenes,    "Hue Scenes" },
    { DynamicBankKind::DynaMountPresets, "DynaMount Presets" },
        { DynamicBankKind::ObsScenes,    "OBS Scenes" },
        { DynamicBankKind::RmeSnapshots, "TotalMix Snapshots" },
        { DynamicBankKind::RmeLayouts,   "TotalMix Layouts" },
        { DynamicBankKind::SelectionSets, "Selection Sets" },
        { DynamicBankKind::Lanes,        "Lanes" },
    };
    const char* curLabel = dynKindLabelForSet_(DynamicBankKind::None, mod);
    for (const auto& o : kUf1DynOpts)
        if (o.kind == curKind) curLabel = o.label;
    if (curKind == DynamicBankKind::None)
        curLabel = dynKindLabelForSet_(curKind, mod);
    return curLabel;
}

// -- the matrices' right-click menus and the dialogs they open

// "Paste bank", with what is on the clipboard where it has a name.
static std::string bankPasteLabel_(const std::string& clip)
{
    char pasteLbl[160];
    if (clip.empty()) snprintf(pasteLbl, sizeof(pasteLbl), "Paste bank");
    else              snprintf(pasteLbl, sizeof(pasteLbl), "Paste bank (%s)",
                               clip.c_str());
    return pasteLbl;
}
// "Cut bank": onto the clipboard, then emptied; with Shift where the clipboard
// took Shift along.
static void cutBank_(int l, int q, int sb, int mod, const std::string& here)
{
    using namespace uf8::bindings;
    if (copyBankToClipboard(l, q, sb, mod, here))
        clearBank(l, q, sb, mod, /*bothSets*/ bankClipboardHasShift());
}
static void cutUf1Bank_(int b, int mod, const std::string& here)
{
    using namespace uf8::bindings;
    if (copyUf1BankToClipboard(b, mod, here))
        clearUf1Bank(b, mod, /*bothSets*/ uf1BankClipboardHasShift());
}
// A dynamic bank computes all eight keys, so it is only offered where SSL
// claims none of them.
static bool bankOffersDynamic_(int l, int q, int sb)
{
    const bool sslRow  = (l == 0 && q <= 1);
    const bool sslIsBc = (q == 1);
    return !sslRow || reasixty_sslSoftKeyBankFullyFree(sslIsBc, sb);
}
// A preset's or a factory bank's line in the menu.
static std::string bankPresetMenuLabel_(const std::string& name, bool spills)
{
    return name + (spills ? "  (Plain + Shift)" : "");
}
// A typed preset name without the blanks around it.
static std::string trimmedName_(const char* typed)
{
    std::string t = typed ? typed : "";
    while (!t.empty() && t.back()  == ' ') t.pop_back();
    while (!t.empty() && t.front() == ' ') t.erase(t.begin());
    return t;
}
// What the dialogs ask. Everything here can overwrite slots that have no undo,
// so each one names the cell (`here`) and says when both sets go. `keys`: 8 on
// the UF8, 4 on the UF1.
static std::string bankClearText_(const std::string& here, int keys)
{
    return (keys == 8 ? "Clear the 8 slots of " : "Clear the 4 keys of ") + here + "?";
}
static std::string bankPresetRecallText_(const std::string& here, const std::string& preset,
                                         bool bothSets, int keys)
{
    char line[320];
    if (bothSets)
        snprintf(line, sizeof(line),
            "Overwrite BOTH sets of %s with preset '%s'? It was saved with "
            "a Shift bank, so Plain and Shift are both replaced.",
            here.c_str(), preset.c_str());
    else
        snprintf(line, sizeof(line),
            "Overwrite the %d slots of %s with preset '%s'?",
            keys, here.c_str(), preset.c_str());
    return line;
}
// Saving from Plain takes the Shift set along when it holds anything,
// so the line has to say which of the two it is.
static std::string bankPresetSaveHeading_(const std::string& here, bool willTakeShift, int keys)
{
    char hdr[160];
    if (willTakeShift)
        snprintf(hdr, sizeof(hdr), "Save %s as a preset, Plain and Shift", here.c_str());
    else
        snprintf(hdr, sizeof(hdr), "Save the %d slots of %s as a preset", keys, here.c_str());
    return hdr;
}
// What a name dialog says about the name typed so far, and its OK button:
// `okLabel` is pressed while `ok`, and stands there greyed while not.
struct PresetNameCheck_ {
    const char* tip     = "";
    const char* okLabel = "";
    bool        ok      = false;
};
// "Save preset". `existing`: the preset that has this name already, -1 = none.
// ⚠ ONE of the three tips, not all three. This carried the whole set of
// alternatives glued together ("Enter a name.A preset with that name
// exists…New preset."), which is what a three-way conditional looks
// like after its conditions are dropped. The button picks between Save and
// Save (overwrite) from the same two facts.
static PresetNameCheck_ bankPresetSaveCheck_(bool nameOk, int existing)
{
    PresetNameCheck_ c;
    c.ok  = nameOk;
    c.tip = !nameOk
        ? "Enter a name."
        : (existing >= 0
               ? "A preset with that name exists — Save will overwrite it."
               : "New preset.");
    c.okLabel = (nameOk && existing >= 0) ? "Save (overwrite)" : "Save";
    return c;
}
// "Rename preset". `dup`: the preset that has this name already, `idx`: the one renamed.
static PresetNameCheck_ bankPresetRenameCheck_(bool nameOk, int dup, int idx)
{
    PresetNameCheck_ c;
    c.ok  = nameOk && (dup < 0 || dup == idx);
    c.tip = !nameOk ? "Enter a name."
                    : (c.ok ? "Rename it."
                            : "Another preset already has that name.");
    c.okLabel = "Rename";
    return c;
}
static std::string bankPresetDeleteText_(const std::string& preset)
{
    char line[256];
    snprintf(line, sizeof(line), "Delete preset '%s'? This cannot be undone.",
             preset.c_str());
    return line;
}
// ⛔ SAY WHICH SETS. A bank with more than eight entries fills Plain AND
// Shift, so it overwrites sixteen slots and not the eight you are
// looking at. The last time a dialog undercounted what a recall touched
// it cost a Shift set nobody had been warned about (2026-08-18).
static std::string uf8FactoryRecallText_(const std::string& here, const std::string& bank, bool spills)
{
    char line[360];
    if (spills)
        snprintf(line, sizeof(line),
            "Factory bank '%s' has more than eight entries, so it fills "
            "BOTH sets of %s: Plain and Shift, 16 slots. Overwrite them?",
            bank.c_str(), here.c_str());
    else
        snprintf(line, sizeof(line),
            "Overwrite the 8 slots of %s with factory bank '%s'?",
            here.c_str(), bank.c_str());
    return line;
}
// A UF1 factory bank owns both sets whether or not it fills both, so the
// line says so rather than only naming the four slots on screen.
static std::string uf1FactoryRecallText_(const std::string& here, const std::string& bank, bool spills)
{
    char line[320];
    if (spills)
        snprintf(line, sizeof(line),
            "Overwrite BOTH sets of %s with the factory bank '%s'? It has "
            "more than four keys, so Plain and Shift are both replaced.",
            here.c_str(), bank.c_str());
    else
        snprintf(line, sizeof(line),
            "Overwrite %s with the factory bank '%s'? Its Shift set is "
            "cleared: a curated bank is the whole bank.",
            here.c_str(), bank.c_str());
    return line;
}
// ⇨ SEVEN BANKS, SIX SUB-BANKS. A Quick holds six, so the set loads the
// first six and the seventh stays behind. Said only while it is true.
static std::string factoryLoadSetText_()
{
    using namespace uf8::bindings;
    char q[280];
    bool anySpill = false;
    for (int i = 0; i < factoryBankPresetCount(); ++i)
        if (factoryBankSpills(i)) { anySpill = true; break; }
    snprintf(q, sizeof(q), "Overwrite Layer 1 / Quick 3?%s%s",
        anySpill ? " Banks with more than eight entries fill both sets, "
                   "Plain and Shift, so this touches more than the 48 slots "
                   "of one set."
                 : " That is 48 slots on the selected modifier set.",
        (factoryBankPresetCount() > kSubBanksPerQuick)
            ? " A set holds six soft-key banks, so the last factory bank is "
              "not part of this." : "");
    return q;
}


// What the pane's selection becomes when the surface moved on: a sub-bank cell
// follows the bank, a nav-cross tile the jog mode, the zoom pad and ENC PUSH the
// encoder mode, a view-owned key the view. For the ImGui pane and the web window's.
static void selectionFollowsSurface_(ButtonId& sel, int editSubBank)
{
    // ⇨ AND THE SELECTION FOLLOWS IT TOO.
    // A sub-bank cell is not an ordinary button, it IS a bank. Leaving the blue
    // "selected" fill on cell 1 while the green ring sat on cell 2 put the two
    // competing answers back on screen that 9e1e8be removed — and worse than
    // cosmetically: drawSubBankCellEditor_ takes its sub-bank from the SELECTION
    // while its Quick comes from the ENGAGED bank, so the LED and preset editor
    // was working on a bank the surface was not on (Frank 2026-08-18 asked why the
    // blue highlight was still sitting there). Only sub-bank cells are pulled along;
    // any other selected button keeps its selection.
    if (isSubBankCellId_(sel)) sel = subBankCellId_(editSubBank);

    // ⇨ AND THE NAV CROSS FOLLOWS THE JOG MODE, for the same reason.
    // A cross tile carries the id of one mode. Change the mode on the device and
    // a stale selection would leave the editor on the old mode's binding while
    // the tiles already show the new one — the two-answers-on-screen bug again,
    // one object further along.
    if (uf8::bindings::ButtonId navBase;
        uf8::bindings::splitPerModeNavId(sel, &navBase, nullptr)) {
        sel = uf8::bindings::perModeNavId(navBase, reasixty_uf1JogMode());
    }

    // ⇨ AND THE UF8 ZOOM PAD AND ENC PUSH FOLLOW THE ENCODER MODE, for the same
    // reason. The physical id too: a hardware pick lands on it when that mode's
    // slot is empty, and the tile the user then edits is the mode's own.
    if (uf8::bindings::ButtonId encBase;
        uf8::bindings::splitPerEncModeUf8Id(sel, &encBase, nullptr)
        || (uf8::bindings::followsUf8EncMode(sel) && ((encBase = sel), true))) {
        sel = uf8::bindings::perEncModeUf8Id(encBase, reasixty_uf8EncoderMode());
    }

    // ⇨ AND THE FOUR VIEW-OWNED KEYS FOLLOW THE VIEW, for the same reason: a
    // stale selection would leave the editor on the view you left while the
    // schematic already shows the one you are in.
    if (uf8::bindings::ButtonId viewBase;
        uf8::bindings::splitPerViewUf1Id(sel, &viewBase, nullptr)) {
        sel = uf8::bindings::perViewUf1Id(viewBase, reasixty_uf1ViewMode());
    }
}

// ---- for the web settings window (webui/BindingsBackend.h) ------------------
// The Bindings pane's state as plain values, and what the page may ask for. The
// rules are the ImGui pane's own functions above: what counts as bound, the
// hover text, the LED tint, what the displays show, where the selection goes
// when the surface moves on.
static bool g_webBindingsDrew = false;   // the web pane asked for its state this tick
static bool takeWebBindingsDrew_()
{
    const bool was = g_webBindingsDrew;
    g_webBindingsDrew = false;
    return was;
}

namespace bindweb {

namespace {

ButtonId    g_sel    = ButtonId::None;
int         g_device = -1;   // -1: not read from the ExtState yet
std::string g_status;

int deviceTab()
{
    if (g_device < 0) {
        const char* saved = GetExtState("rea_sixty", "bindings_device_tab");
        g_device = (saved && *saved) ? std::atoi(saved) : 0;
        if (g_device < 0 || g_device > 2) g_device = 0;
    }
    // A tab that is not offered cannot be the open one.
    const bool shows[3] = {showsDev(kDevUf8), showsDev(kDevUc1), showsDev(kDevUf1)};
    if (!shows[g_device])
        for (int i = 0; i < 3; ++i)
            if (shows[i]) { g_device = i; break; }
    return g_device;
}

// The tile of a regular control: `id` is the id the surface is on right now
// (the mode's own for a per-mode key), `base` names the slot.
Tile tile(ButtonId base, ButtonId id, const char* legend)
{
    using namespace uf8::bindings;
    Tile t;
    t.slot = toName(base);
    t.sel  = (id == g_sel);
    const int layer = layerForButton(id);
    t.bound = regularBindable_(id) && bindingHasAnyAction_(getBinding(layer, id));
    if (t.bound) t.tip = buildBindingTooltip_(layer, id, legend);
    return t;
}
Tile tile(ButtonId id, const char* legend) { return tile(id, id, legend); }
// A dial picks its PUSH; it is bound when the push has an action.
Tile dial(ButtonId pushId, const char* legend)
{
    using namespace uf8::bindings;
    Tile t;
    t.slot = toName(pushId);
    t.sel  = (pushId == g_sel);
    const int layer = layerForButton(pushId);
    t.bound = bindingHasAnyAction_(getBinding(layer, pushId));
    if (t.bound) t.tip = buildBindingTooltip_(layer, pushId, legend);
    return t;
}
Tile fixed(const char* slot, const char* tip)
{
    Tile t;
    t.slot   = slot;
    t.locked = true;
    t.tip    = tip;
    return t;
}

void uf8Tiles(Shown& v, int editQuick, int editSubBank)
{
    using namespace uf8::bindings;
    const int activeLayer = getQuickLayer();
    const int engagedQuick = (activeLayer >= 0 && activeLayer <= 2) ? reasixty_engagedQuickFor(activeLayer) : -1;
    auto add = [&](ButtonId id, const char* legend) { v.tiles.push_back(tile(id, legend)); };

    static constexpr ButtonId kLayers[3] = {ButtonId::Layer1, ButtonId::Layer2, ButtonId::Layer3};
    static constexpr ButtonId kQuicks[3] = {ButtonId::Quick1, ButtonId::Quick2, ButtonId::Quick3};
    for (int i = 0; i < 3; ++i) {
        Tile l = tile(kLayers[i], hwFaceLabel(kLayers[i]));
        l.live = (i == activeLayer);
        v.tiles.push_back(l);
        Tile q = tile(kQuicks[i], hwFaceLabel(kQuicks[i]));
        q.live = (i == engagedQuick);
        q.edit = (i == editQuick);
        v.tiles.push_back(q);
    }
    for (const ButtonId id : {ButtonId::Btn360, ButtonId::SendPlugin1, ButtonId::SendPlugin2, ButtonId::SendPlugin3,
                              ButtonId::SendPlugin4, ButtonId::SendPlugin5, ButtonId::SendPlugin6, ButtonId::SendPlugin7,
                              ButtonId::SendPlugin8, ButtonId::PluginBtn, ButtonId::Channel, ButtonId::PageLeft,
                              ButtonId::PageRight, ButtonId::Flip, ButtonId::AutoOff, ButtonId::AutoRead, ButtonId::AutoWrite,
                              ButtonId::AutoTrim, ButtonId::AutoLatch, ButtonId::AutoTouch, ButtonId::Foot1, ButtonId::Foot2,
                              ButtonId::Uf8Select, ButtonId::Pan, ButtonId::Fine, ButtonId::SelectionNorm,
                              ButtonId::SelectionRec, ButtonId::SelectionAuto, ButtonId::ChannelEncoder, ButtonId::Nav,
                              ButtonId::Nudge, ButtonId::EncFocus, ButtonId::BankLeft, ButtonId::BankRight})
        add(id, hwFaceLabel(id));

    // The eight soft-keys: never "bound" (a slot of the engaged bank, not a
    // binding of the key), but lit in the colour the hardware would light them.
    static constexpr ButtonId kTsk[8] = {ButtonId::TopSoftKey1, ButtonId::TopSoftKey2, ButtonId::TopSoftKey3,
                                         ButtonId::TopSoftKey4, ButtonId::TopSoftKey5, ButtonId::TopSoftKey6,
                                         ButtonId::TopSoftKey7, ButtonId::TopSoftKey8};
    for (int i = 0; i < 8; ++i) {
        Tile t = tile(kTsk[i], hwFaceLabel(kTsk[i]));
        if (const uint32_t rgba = softKeyLedTint_(activeLayer, editQuick, editSubBank, i, g_slotEditModIdx))
            t.tint = static_cast<int>(rgba >> 8);
        v.tiles.push_back(t);
        v.uf8Lcd.push_back(uf8SoftKeyScribble_(activeLayer, editQuick, editSubBank, i));
    }

    // The six bank keys: the one the hardware is on, and which are dynamic in
    // the set the pane edits.
    static constexpr ButtonId kBanks[6] = {ButtonId::VPotBank, ButtonId::SoftKey1Bank, ButtonId::SoftKey2Bank,
                                           ButtonId::SoftKey3Bank, ButtonId::SoftKey4Bank, ButtonId::SoftKey5Bank};
    const int activeBank = reasixty_softkeyCurrentBank();
    for (int i = 0; i < 6; ++i) {
        Tile t = tile(kBanks[i], hwFaceLabel(kBanks[i]));
        t.live = (i == activeBank);
        t.dyn  = getSubBankDynamicFor(activeLayer, editQuick, i, g_slotEditModIdx) != DynamicBankKind::None;
        v.tiles.push_back(t);
    }

    // The zoom pad and the encoder's push have a binding per encoder mode: the
    // tile is the mode's the UF8 is in.
    const int encMode = reasixty_uf8EncoderMode();
    for (const ButtonId base : {ButtonId::ChannelPush, ButtonId::ZoomUp, ButtonId::ZoomDown, ButtonId::ZoomLeft,
                                ButtonId::ZoomRight, ButtonId::ZoomCenter})
        v.tiles.push_back(tile(base, perEncModeUf8Id(base, encMode), hwFaceLabel(base)));
}

void uc1Tiles(Shown& v)
{
    v.tiles.push_back(tile(ButtonId::Uc1Btn360, "360"));
    v.tiles.push_back(tile(ButtonId::Uc1Magnifier, "MAGNIFY"));
    v.tiles.push_back(tile(ButtonId::Uc1Encoder1, hwFaceLabel(ButtonId::Uc1Encoder1)));
    v.tiles.push_back(tile(ButtonId::Uc1Encoder2, hwFaceLabel(ButtonId::Uc1Encoder2)));
    v.tiles.push_back(tile(ButtonId::Uc1Encoder2Push, hwFaceLabel(ButtonId::Uc1Encoder2Push)));
}

void uf1Tiles(Shown& v)
{
    using namespace uf8::bindings;
    const int view = reasixty_uf1ViewMode();
    const int jog  = reasixty_uf1JogMode();
    auto add = [&](ButtonId id) { v.tiles.push_back(tile(id, hwFaceLabel(id))); };

    // The four keys each view has its own binding for.
    for (const ButtonId base : {ButtonId::Uf1ChannelSoftKey, ButtonId::Uf1FiveToEight, ButtonId::Uf1ArrowLeft,
                                ButtonId::Uf1ArrowRight})
        v.tiles.push_back(tile(base, perViewUf1Id(base, view), hwFaceLabel(base)));
    // The nav cross, per jog mode.
    for (const ButtonId base : {ButtonId::Uf1NavUp, ButtonId::Uf1NavLeft, ButtonId::Uf1NavCentre, ButtonId::Uf1NavRight,
                                ButtonId::Uf1NavDown})
        v.tiles.push_back(tile(base, perModeNavId(base, jog), hwFaceLabel(base)));
    for (const ButtonId id : {ButtonId::Uf1Sel, ButtonId::Uf1Flip, ButtonId::Uf1Master, ButtonId::Uf1Foot1, ButtonId::Uf1Foot2,
                              ButtonId::Uf1ChannelEncoder, ButtonId::Uf1BankLeft, ButtonId::Uf1BankRight, ButtonId::Uf1Btn360,
                              ButtonId::Uf1SecLeft, ButtonId::Uf1SecRight, ButtonId::Uf1Cycle, ButtonId::Uf1Click,
                              ButtonId::Uf1SecKey1, ButtonId::Uf1SecKey2, ButtonId::Uf1Shift, ButtonId::Uf1Rwd, ButtonId::Uf1Ffw,
                              ButtonId::Uf1Stop, ButtonId::Uf1Play, ButtonId::Uf1Rec})
        add(id);
    for (const ButtonId push : {ButtonId::Uf1VpotAbovePush, ButtonId::Uf1Vpot1Push, ButtonId::Uf1Vpot2Push, ButtonId::Uf1Vpot3Push,
                                ButtonId::Uf1Vpot4Push, ButtonId::Uf1ChannelPush})
        v.tiles.push_back(dial(push, hwFaceLabel(push)));
    // The four display soft-keys (slots of the bank, never "bound") and the jog
    // wheel (selectable, no action of its own).
    static constexpr ButtonId kSoft[4] = {ButtonId::Uf1DisplaySoft1, ButtonId::Uf1DisplaySoft2, ButtonId::Uf1DisplaySoft3,
                                          ButtonId::Uf1DisplaySoft4};
    for (int i = 0; i < 4; ++i) {
        add(kSoft[i]);
        v.uf1Soft.push_back(uf1SoftKeyLcdLabel_(i));
    }
    v.uf1Bank = uf1BankLine_();
    add(ButtonId::Uf1Jog);
    v.tiles.push_back(fixed("uf1_mode_fixed", "MODE picks the UF1 view: hold it and press a display soft-key.\nNot bindable."));
    v.tiles.push_back(fixed(toName(ButtonId::Uf1Scrub), "SCRUB picks the Jog Mode: hold it and turn the jog wheel.\nNot bindable."));
}

// The slot a page names, as the id the surface is on.
ButtonId idForSlot(const std::string& slot)
{
    using namespace uf8::bindings;
    const ButtonId base = fromName(slot.c_str());
    if (base == ButtonId::None) return base;
    if (followsUf8EncMode(base)) return perEncModeUf8Id(base, reasixty_uf8EncoderMode());
    for (const ButtonId b : {ButtonId::Uf1ChannelSoftKey, ButtonId::Uf1FiveToEight, ButtonId::Uf1ArrowLeft, ButtonId::Uf1ArrowRight})
        if (base == b) return perViewUf1Id(base, reasixty_uf1ViewMode());
    for (const ButtonId b : {ButtonId::Uf1NavUp, ButtonId::Uf1NavLeft, ButtonId::Uf1NavCentre, ButtonId::Uf1NavRight, ButtonId::Uf1NavDown})
        if (base == b) return perModeNavId(base, reasixty_uf1JogMode());
    return base;
}

} // namespace

// ==== webui/BindingsBackend_Layers.h =========================================
// The rows above the editor, the jog wheel's page, the menu of a control and
// dragging one control onto another, as plain values for the web settings
// window. (The layer row and the MIDI CC editor are in SettingsScreen_MidiCc.cpp.)
// Every rule is a function the ImGui pane calls too: "the rows above the
// editor", "the jog wheel's page", "the tile menu's rules", bindDragFamily_ and
// its neighbours, uf8SoftKeyDrag_.
static_assert(kJogUserNameMaxBytes == uf8::bindings::kUf1JogUserNameMax,
              "webui/BindingsBackend_Layers.h names the length of a jog mode's name for the page");

namespace {

// With the editor's helpers, below.
std::string fieldText(const std::string& text, int maxBytes);
const char* webFaceLabel(ButtonId id);

// The control the editor is on, cut down to the open device as drawBindings does.
ButtonId editSel() { return editSelectionFor_(g_sel, deviceTab(), uf8::bindings::getQuickLayer()); }
// Which device a control belongs to: 0 UF8, 1 UC1, 2 UF1.
int deviceOf(ButtonId id) { return idIsUc1_(id) ? 1 : idIsUf1_(id) ? 2 : 0; }
// The open device's drawing is on the page: not on a MIDI CC layer of the UF8,
// whose editor stands in its place.
bool drawingShown()
{
    using namespace uf8::bindings;
    return deviceTab() != 0 || layerKind(getQuickLayer()) != LayerKind::MidiCc;
}
// The bank a UF8 soft-key's slot is in: what drawBindings hands drawUf8Vector.
struct EngagedBank {
    int layer = 0, quick = -1, subBank = 0;
};
EngagedBank engagedBank()
{
    EngagedBank b;
    b.layer   = uf8::bindings::getQuickLayer();
    b.quick   = (b.layer >= 0 && b.layer <= 2) ? reasixty_engagedQuickFor(b.layer) : -1;
    b.subBank = reasixty_softkeyCurrentBank();
    return b;
}
// A UF8 soft-key's place in its row, -1 for any other control.
int softKeyIndex(ButtonId id)
{
    return (id >= ButtonId::TopSoftKey1 && id <= ButtonId::TopSoftKey8)
        ? static_cast<int>(id) - static_cast<int>(ButtonId::TopSoftKey1) : -1;
}
// The family the UF8's soft-keys form among themselves; bindDragFamily_ counts
// the keys' from 1.
constexpr int kSoftKeyDragFamily = 100;

// The control the menu is open for.
ButtonId g_menuBtn = ButtonId::None;

// Which controls of the drawings have the menu, as the three schematics arm
// it: every key tile and the UF1's dials (for their push). Not a locked key,
// not the jog wheel, and not the dial of the UF8's or a UC1's encoder, which
// the schematics give no right click.
bool tileHasMenu(ButtonId id, bool dial)
{
    if (id == ButtonId::None || id == ButtonId::Uf1Jog || id == ButtonId::Uf1Scrub) return false;
    if (dial && deviceOf(id) != 2) return false;
    return true;
}

// The jog wheel's page is what the editor shows.
bool onJogWheel() { return editorKindFor_(editSel()) == kEditJog_; }
// The layer the jog wheel's bindings are read on, as drawBindings hands it.
int jogLayer() { return uf8::bindings::layerForButton(ButtonId::Uf1Jog); }
// The user's own mode the surface is in while the page is shown, -1 = none.
int jogLiveUserSlot() { return onJogWheel() ? jogUserSlotOf_(reasixty_uf1JogMode()) : -1; }
// One of the jog modes, by its number.
bool isJogMode(int mode)
{
    const int n = reasixty_uf1JogModeCount();
    for (int pos = 0; pos < n; ++pos)
        if (reasixty_uf1JogSeqAt(pos) == mode) return true;
    return false;
}
bool isUf8EncoderMode(int mode)
{
    const int n = reasixty_uf1EncoderModeTotal();
    for (int pos = 0; pos < n; ++pos)
        if (reasixty_uf8EncoderSeqAt(pos) == mode) return true;
    return false;
}

} // namespace

// What a text field of the page may hold, for the backend's other file.
std::string pageFieldText(const std::string& text, int maxBytes) { return fieldText(text, maxBytes); }

// ---- the rows above the editor ----
ModeRows modeRows()
{
    ModeRows r;
    const int      tab = deviceTab();
    const ButtonId sel = editSel();
    r.control = uf8::bindings::toName(sel);
    if (editorShowsUf1ViewRow_(tab, sel)) {
        r.viewShown = true;
        r.view      = reasixty_uf1ViewMode();
        for (int v = 0; v < uf8::bindings::kUf1ViewCountForKeys; ++v) r.views.push_back({reasixty_uf1ViewName(v), v});
    }
    if (editorShowsUf8EncModeRow_(tab, sel)) {
        r.encShown = true;
        r.encTip   = kEncModeRowTip_;
        const int live  = reasixty_uf8EncoderMode();
        const int total = reasixty_uf1EncoderModeTotal();
        r.encName = reasixty_uf1EncoderModeName(live);
        for (int pos = 0; pos < total; ++pos) {
            const int m = reasixty_uf8EncoderSeqAt(pos);
            r.encModes.push_back({m, reasixty_uf1EncoderModeName(m), reasixty_uf8EncoderModeVisible(m), m == live});
        }
    }
    if (editorShowsUf1JogModeRow_(tab, sel)) {
        r.jogShown = true;
        const int live = reasixty_uf1JogMode();
        const int jn   = reasixty_uf1JogModeCount();
        r.jogName = reasixty_uf1JogModeName(live);
        for (int pos = 0; pos < jn; ++pos) {
            const int m = reasixty_uf1JogSeqAt(pos);
            r.jogModes.push_back({m, reasixty_uf1JogModeName(m), reasixty_uf1JogModeVisible(m), m == live});
        }
    }
    return r;
}

void setUf1View(int view)
{
    if (!editorShowsUf1ViewRow_(deviceTab(), editSel())) return;
    if (view >= 0 && view < uf8::bindings::kUf1ViewCountForKeys) reasixty_setUf1ViewMode(view);
}

void setUf8EncoderMode(int mode)
{
    if (editorShowsUf8EncModeRow_(deviceTab(), editSel()) && isUf8EncoderMode(mode)) reasixty_setUf8EncoderMode(mode);
}

void setUf8EncoderModeVisible(int mode, bool on)
{
    if (editorShowsUf8EncModeRow_(deviceTab(), editSel()) && isUf8EncoderMode(mode)) reasixty_setUf8EncoderModeVisible(mode, on);
}

void setUf1JogMode(int mode)
{
    if (editorShowsUf1JogModeRow_(deviceTab(), editSel()) && isJogMode(mode)) pickUf1JogModeFromList_(mode);
}

void setUf1JogModeVisible(int mode, bool on)
{
    // The tick of the "Jog Mode:" list and "Show" of the jog wheel's page: one setting.
    if (editorShowsUf1JogModeRow_(deviceTab(), editSel()) && isJogMode(mode)) reasixty_setUf1JogModeVisible(mode, on);
}

// ---- the jog wheel's page ----
JogEditor jogEditor()
{
    namespace bnd = uf8::bindings;
    JogEditor e;
    if (!onJogWheel()) return e;
    e.shown  = true;
    e.header = bindingEditorHeader_(jogLayer(), ButtonId::Uf1Jog, webFaceLabel(ButtonId::Uf1Jog));
    const int jn = reasixty_uf1JogModeCount();
    for (int pos = 0; pos < jn; ++pos) {
        const int m = reasixty_uf1JogSeqAt(pos);
        JogModeRow row;
        row.mode    = m;
        row.visible = reasixty_uf1JogModeVisible(m);
        row.name    = reasixty_uf1JogModeName(m);
        if (const int uslot = jogUserSlotOf_(m); uslot >= 0) {
            row.user     = true;
            row.userName = bnd::getUf1JogUser(uslot).name;
            row.hint     = jogUserNameHint_(uslot);
        }
        row.fader = reasixty_uf1JogFaderTarget(m);
        e.modes.push_back(row);
    }
    for (int t = 0; t < reasixty_uf1JogFaderTargetCount(); ++t) e.faderTargets.push_back(reasixty_uf1JogFaderTargetName(t));

    e.pickSpeed = reasixty_uf1JogPickSpeed();
    e.fineDiv   = reasixty_uf1JogFineDiv();
    e.deadzone  = reasixty_uf1JogDeadzone();

    const int liveJm = reasixty_uf1JogMode();
    if (liveJm == kJogModeItems_) {
        e.itemsShown = true;
        e.itemsStep  = reasixty_uf1JogTrackDiv();
    }
    if (liveJm == kJogModeEnvelope_) {
        e.envelopeShown = true;
        e.envelopeStep  = reasixty_uf1JogEnvValueStep();
    }
    if (liveJm == kJogModeFades_) {
        e.fadesShown      = true;
        e.fadeCurveStep   = reasixty_uf1JogFadeCurveStep();
        e.fadeFollow      = reasixty_uf1FadeFollow();
        e.fadeClosestView = reasixty_uf1FadeFollowMin();
        e.fadeXfadeEditor = reasixty_uf1FadeXfadeEditor();
    }
    if (liveJm == kJogModeLanes_) {
        e.lanesShown = true;
        e.laneLoop   = reasixty_laneLoopAround();
    }
    if (const int slot = jogUserSlotOf_(liveJm); slot >= 0) {
        const bnd::Uf1JogUserMode um = bnd::getUf1JogUser(slot);
        const int  layer = jogLayer();
        const bool relOutsideMain = jogUserRelOutsideMain_(layer, slot);
        e.userShown      = true;
        e.userHeader     = jogUserHeader_(slot, liveJm);
        e.userRelative   = um.relative;
        e.relativeLocked = relOutsideMain && !um.relative;
        if (relOutsideMain) e.relativeNotice = jogUserRelNotice_(um.relative);
        e.divider     = um.divider;
        e.dividerMax  = bnd::kUf1JogUserDividerMax;
        e.leftAction  = jogTurnActionText_(layer, bnd::uf1JogUserTurnId(slot, false));
        e.rightAction = jogTurnActionText_(layer, bnd::uf1JogUserTurnId(slot, true));
        e.hiddenNote  = !reasixty_uf1JogModeVisible(liveJm);
    }
    if (jogModeHasTimeAxis_(liveJm)) {
        e.unitShown = true;
        e.unitMode  = reasixty_uf1JogModeName(liveJm);
        e.unit      = reasixty_uf1JogUnit(liveJm);
        e.amount    = reasixty_uf1JogStep(liveJm);
        const JogAmountFormat_ fmt = jogAmountFormat_(e.unit);
        e.amountDecimals = fmt.decimals;
        e.amountUnit     = fmt.unit;
    }
    return e;
}

void moveJogMode(int pos, int dir)
{
    if (!onJogWheel() || (dir != -1 && dir != 1)) return;
    const int to = pos + dir;
    const int jn = reasixty_uf1JogModeCount();
    if (pos < 0 || pos >= jn || to < 0 || to >= jn) return;
    reasixty_uf1JogMoveSeq(pos, dir);
}

void setJogUserName(int mode, const std::string& name)
{
    namespace bnd = uf8::bindings;
    const int uslot = jogUserSlotOf_(mode);
    if (!onJogWheel() || uslot < 0) return;
    bnd::Uf1JogUserMode um = bnd::getUf1JogUser(uslot);
    um.name = fieldText(name, bnd::kUf1JogUserNameMax);
    bnd::setUf1JogUser(uslot, um);
}

void setJogFaderTarget(int mode, int target)
{
    if (!onJogWheel() || !isJogMode(mode) || target < 0 || target >= reasixty_uf1JogFaderTargetCount()) return;
    if (target != reasixty_uf1JogFaderTarget(mode)) reasixty_setUf1JogFaderTarget(mode, target);
}

void setJogPickSpeed(double v) { if (onJogWheel()) reasixty_setUf1JogPickSpeed(v); }
void setJogFineDiv(double v) { if (onJogWheel()) reasixty_setUf1JogFineDiv(v); }
void setJogDeadzone(double v) { if (onJogWheel()) reasixty_setUf1JogDeadzone(v); }
void setJogItemsStep(double v) { if (onJogWheel() && reasixty_uf1JogMode() == kJogModeItems_) reasixty_setUf1JogTrackDiv(v); }
void setJogEnvelopeStep(double v) { if (onJogWheel() && reasixty_uf1JogMode() == kJogModeEnvelope_) reasixty_setUf1JogEnvValueStep(v); }
void setJogFadeCurveStep(double v) { if (onJogWheel() && reasixty_uf1JogMode() == kJogModeFades_) reasixty_setUf1JogFadeCurveStep(v); }
void setJogFadeFollow(bool on) { if (onJogWheel() && reasixty_uf1JogMode() == kJogModeFades_) reasixty_setUf1FadeFollow(on); }
void setJogFadeClosestView(double v)
{
    // The field is there while "Follow the fade with the view" is ticked.
    if (onJogWheel() && reasixty_uf1JogMode() == kJogModeFades_ && reasixty_uf1FadeFollow()) reasixty_setUf1FadeFollowMin(v);
}
void setJogFadeXfadeEditor(bool on) { if (onJogWheel() && reasixty_uf1JogMode() == kJogModeFades_) reasixty_setUf1FadeXfadeEditor(on); }
void setJogLaneLoop(double v) { if (onJogWheel() && reasixty_uf1JogMode() == kJogModeLanes_) reasixty_setLaneLoopAround(v); }

void setJogUserRelative(bool relative)
{
    namespace bnd = uf8::bindings;
    const int slot = jogLiveUserSlot();
    if (slot < 0) return;
    bnd::Uf1JogUserMode um = bnd::getUf1JogUser(slot);
    if (um.relative == relative) return;
    // Locked while the stored action is not a Main action.
    if (relative && jogUserRelOutsideMain_(jogLayer(), slot)) return;
    um.relative = relative;
    bnd::setUf1JogUser(slot, um);
}

void setJogUserDivider(int divider)
{
    namespace bnd = uf8::bindings;
    const int slot = jogLiveUserSlot();
    if (slot < 0) return;
    bnd::Uf1JogUserMode um = bnd::getUf1JogUser(slot);
    um.divider = jogUserDividerClamped_(divider);
    bnd::setUf1JogUser(slot, um);
}

void editJogTurn(bool right)
{
    namespace bnd = uf8::bindings;
    const int slot = jogLiveUserSlot();
    if (slot < 0) return;
    // "One action with direction" has the one button, for the Turn right binding.
    if (!right && bnd::getUf1JogUser(slot).relative) return;
    // The ImGui button hands its pane the selection through g_jogPendingSelect;
    // this window's selection is its own.
    g_sel = bnd::uf1JogUserTurnId(slot, right);
}

void setJogUnit(int unit)
{
    const int m = reasixty_uf1JogMode();
    if (onJogWheel() && jogModeHasTimeAxis_(m) && unit >= 0 && unit <= 2) reasixty_setUf1JogUnit(m, unit);
}

void setJogAmount(double v)
{
    const int m = reasixty_uf1JogMode();
    if (onJogWheel() && jogModeHasTimeAxis_(m)) reasixty_setUf1JogStep(m, v);
}

// ---- the menu of a control ----
bool openTileMenu(const std::string& slot, bool dial)
{
    g_menuBtn = ButtonId::None;
    if (!drawingShown()) return false;
    const ButtonId id = idForSlot(slot);
    if (!tileHasMenu(id, dial) || deviceOf(id) != deviceTab()) return false;
    g_menuBtn = id;
    return true;
}

TileMenu tileMenu()
{
    TileMenu m;
    if (g_menuBtn == ButtonId::None || !drawingShown() || deviceOf(g_menuBtn) != deviceTab()) return m;
    m.valid        = true;
    m.control      = uf8::bindings::toName(g_menuBtn);
    m.pasteEnabled = ctxPasteEnabled_(g_menuBtn);
    m.resetEnabled = ctxResetEnabled_(g_menuBtn);
    return m;
}

void tileMenuCopy()
{
    if (!tileMenu().valid) return;
    const EngagedBank b = engagedBank();
    ctxCopyBinding_(g_menuBtn, deviceTab() == 0 ? b.quick : -1, deviceTab() == 0 ? b.subBank : 0);
}

void tileMenuPaste()
{
    if (!tileMenu().pasteEnabled) return;
    const EngagedBank b = engagedBank();
    ctxPasteBinding_(g_menuBtn, deviceTab() == 0 ? b.quick : -1, deviceTab() == 0 ? b.subBank : 0);
}

void tileMenuReset()
{
    if (tileMenu().resetEnabled) ctxResetBinding_(g_menuBtn);
}

// ---- dragging one control onto another ----
DragInfo dragInfo()
{
    using uf8::bindings::SoftKeyDrop;
    DragInfo d;
    d.copyWithMeta = softKeyDropFor_(/*cmd*/ true, /*alt*/ false) == SoftKeyDrop::Copy;
    if (!drawingShown()) return d;
    const int tab = deviceTab();
    auto add = [&](ButtonId base, int family, bool canStart, const std::string& what) {
        DragTile t;
        t.slot     = uf8::bindings::toName(base);
        t.family   = family;
        t.canStart = canStart;
        t.moveText = softKeyDragTextFor_(SoftKeyDrop::Swap, what);
        t.copyText = softKeyDragTextFor_(SoftKeyDrop::Copy, what);
        d.tiles.push_back(t);
    };
    // Every key of a family, under the name of its tile: the id the surface is
    // on for a key that has a binding per mode or view.
    for (int v = 1; v <= static_cast<int>(ButtonId::Uf1Jog); ++v) {
        const ButtonId base = static_cast<ButtonId>(v);
        const int      fam  = bindDragFamily_(base);
        // A key of the nav cross is one tile, whatever jog mode's binding it shows.
        if (!fam || deviceOf(base) != tab || uf8::bindings::splitPerModeNavId(base, nullptr, nullptr)) continue;
        add(base, fam, bindDragStarts_(idForSlot(uf8::bindings::toName(base))), kBindDragWhat_);
    }
    if (tab == 0) {
        const EngagedBank b = engagedBank();
        for (int i = 0; i < 8; ++i) {
            const SoftKeyDragKey_ k = uf8SoftKeyDrag_(b.layer, b.quick, b.subBank, i);
            if (!k.keyFree) continue;
            add(static_cast<ButtonId>(static_cast<int>(ButtonId::TopSoftKey1) + i), kSoftKeyDragFamily, k.canStart,
                uf8SoftKeyDragWhat_(i));
        }
    }
    return d;
}

void dropTile(const std::string& from, const std::string& to, bool meta, bool alt)
{
    using uf8::bindings::SoftKeyDrop;
    if (!drawingShown()) return;
    const ButtonId a = idForSlot(from), b = idForSlot(to);
    const int tab = deviceTab();
    if (a == ButtonId::None || b == ButtonId::None || a == b || deviceOf(a) != tab || deviceOf(b) != tab) return;
    const SoftKeyDrop drop = softKeyDropFor_(/*cmd*/ meta, alt);
    if (const int i = softKeyIndex(a), j = softKeyIndex(b); i >= 0 || j >= 0) {
        // A soft-key drops on a soft-key only, in the engaged bank and the set the pane shows.
        if (i < 0 || j < 0) return;
        const EngagedBank e = engagedBank();
        if (!uf8SoftKeyDrag_(e.layer, e.quick, e.subBank, i).canStart) return;
        if (!uf8SoftKeyDrag_(e.layer, e.quick, e.subBank, j).keyFree) return;
        if (uf8::bindings::dropUf8Key(e.layer, e.quick, e.subBank, i, j, g_slotEditModIdx, drop)) g_sel = b;
        return;
    }
    const int fam = bindDragFamily_(a);
    if (!fam || fam != bindDragFamily_(b) || !bindDragStarts_(a)) return;
    bindDragDrop_(a, b, drop);
    g_sel = b;
}
// ==== end of webui/BindingsBackend_Layers.h ==================================

void shownTick() { g_webBindingsDrew = true; }

Shown shown()
{
    using namespace uf8::bindings;
    Shown v;
    v.showUf8 = showsDev(kDevUf8);
    v.showUc1 = showsDev(kDevUc1);
    v.showUf1 = showsDev(kDevUf1);
    v.device  = deviceTab();
    v.editLayer = getQuickLayer();
    v.bindLayer = getActiveLayer();
    v.ccLayer   = layerKind(v.editLayer) == LayerKind::MidiCc;

    const int editQuick   = (v.editLayer >= 0 && v.editLayer <= 2) ? reasixty_engagedQuickFor(v.editLayer) : -1;
    const int editSubBank = reasixty_softkeyCurrentBank();
    // A press on a surface picked a control: select it and open its tab.
    if (const int pick = g_bindingsPick.exchange(-1); pick >= 0) {
        g_sel = static_cast<ButtonId>(pick & 0xFFFF);
        setDevice(std::clamp((pick >> 16) & 0xFF, 0, 2));
        v.device = deviceTab();
    }
    selectionFollowsSurface_(g_sel, editSubBank);

    if (v.device == 0)      uf8Tiles(v, editQuick, editSubBank);
    else if (v.device == 1) uc1Tiles(v);
    else                    uf1Tiles(v);

    v.scrollByOne          = reasixty_bankScrollByOne();
    v.bankFollowsSelection = reasixty_bankFollowsSelection();
    v.layersQuicksOnly     = reasixty_layersQuicksOnly();
    v.uf1SendsFollowHeld   = reasixty_uf1SendsFollowHeld();
    v.focusSetScope        = reasixty_focusSetScope();
    v.uf1Extender          = reasixty_uf1Extender();
    v.uf1ExtenderSide      = reasixty_uf1ExtenderSide();
    v.middleOffered        = reasixty_uf8RightConnected() || v.uf1ExtenderSide == 2;
    v.status               = g_status;
    return v;
}

void setDevice(int device)
{
    if (device < 0 || device > 2) return;
    deviceTab();
    if (device == g_device) return;
    g_device = device;
    char buf[8];
    snprintf(buf, sizeof(buf), "%d", device);
    SetExtState("rea_sixty", "bindings_device_tab", buf, true);
}

void pick(const std::string& slot)
{
    using namespace uf8::bindings;
    const ButtonId id = idForSlot(slot);
    if (id == ButtonId::None) return;
    g_sel = id;
    // Layer, Quick and bank keys switch the hardware too, as a real press would;
    // a Quick or bank key whose binding would leave the layer does not.
    const int activeLayer = getQuickLayer();
    auto press = [&] {
        dispatch(id, /*pressed*/ true);
        dispatch(id, /*pressed*/ false);
    };
    switch (id) {
        case ButtonId::Layer1: case ButtonId::Layer2: case ButtonId::Layer3:
            press();
            break;
        case ButtonId::Quick1: case ButtonId::Quick2: case ButtonId::Quick3:
            if (!tileLeavesLayer_(id, activeLayer)) press();
            reasixty_editorEngageQuickIfLocked(activeLayer, static_cast<int>(id) - static_cast<int>(ButtonId::Quick1));
            break;
        case ButtonId::VPotBank: case ButtonId::SoftKey1Bank: case ButtonId::SoftKey2Bank:
        case ButtonId::SoftKey3Bank: case ButtonId::SoftKey4Bank: case ButtonId::SoftKey5Bank: {
            static constexpr ButtonId kBanks[6] = {ButtonId::VPotBank, ButtonId::SoftKey1Bank, ButtonId::SoftKey2Bank,
                                                   ButtonId::SoftKey3Bank, ButtonId::SoftKey4Bank, ButtonId::SoftKey5Bank};
            int idx = 0;
            for (int i = 0; i < 6; ++i)
                if (kBanks[i] == id) idx = i;
            if (!tileLeavesLayer_(id, activeLayer)) press();
            reasixty_editorEngageSubBankIfLocked(idx);
            break;
        }
        default: break;
    }
}

void setScrollByOne(bool byOne) { reasixty_setBankScrollByOne(byOne); }
void setBankFollowsSelection(bool on) { reasixty_setBankFollowsSelection(on); }
void setLayersQuicksOnly(bool on) { reasixty_setLayersQuicksOnly(on); }
void setUf1SendsFollowHeld(bool on) { reasixty_setUf1SendsFollowHeld(on); }
void setFocusSetScope(int scope) { if (scope >= 0 && scope <= 2) reasixty_setFocusSetScope(scope); }
void setUf1Extender(bool on) { reasixty_setUf1Extender(on); }
void setUf1ExtenderSide(int side) { if (side >= 0 && side <= 2) reasixty_setUf1ExtenderSide(side); }

void resetLayer() { uf8::bindings::resetLayerToDefaults(uf8::bindings::getActiveLayer()); }
void exportLayer()
{
    g_status = reasixty_exportLayerViaDialog(uf8::bindings::getActiveLayer()) ? "Layer exported." : "Export cancelled or failed.";
}
void importLayer()
{
    g_status = reasixty_importLayerViaDialog(uf8::bindings::getActiveLayer()) ? "Layer imported." : "Import cancelled or failed.";
}
void exportUc1()
{
    g_status = reasixty_exportUc1ViaDialog(uf8::bindings::getActiveLayer()) ? "UC1 bindings exported." : "Export cancelled or failed.";
}
void importUc1()
{
    g_status = reasixty_importUc1ViaDialog(uf8::bindings::getActiveLayer()) ? "UC1 bindings imported." : "Import cancelled or failed.";
}

// ---- the editor under the device ----------------------------------------------
// drawBindingEditor as plain values, and its widgets as functions. Every rule is
// one of the functions the ImGui editor calls too ("the binding editor's rules",
// "the slot picker's rules", "the action picker's rules" above).
static_assert(kRepeatMsLo == uf8::bindings::kRepeatMsMin && kRepeatMsHi == uf8::bindings::kRepeatMsMax,
              "webui/BindingsBackend.h names the repeat interval's range for the page");

namespace {

// The control the editor is on, and which editor that is: what drawBindings
// derives from its selection, from the web window's.
struct EditCtx {
    int      kind  = kEditNone_;
    ButtonId id    = ButtonId::None;
    int      layer = 0;
};
EditCtx editCtx()
{
    using namespace uf8::bindings;
    EditCtx c;
    c.id   = editSelectionFor_(g_sel, deviceTab(), getQuickLayer());
    c.kind = editorKindFor_(c.id);
    // Per key, as drawBindings asks: the selector keys stay on the layer the
    // surface is on.
    if (c.id != ButtonId::None) c.layer = layerForButton(c.id);
    return c;
}

// The control's name in the web editor's header. Where hwFaceLabel has no name
// and gives the id's internal one (the UC1's 360 and MAGNIFY, a UF1 key that
// has a binding per view), the web header names the key: the drawing's legend,
// the base key's face. The ImGui header is not changed.
const char* webFaceLabel(ButtonId id)
{
    if (id == ButtonId::Uc1Btn360)    return "360";
    if (id == ButtonId::Uc1Magnifier) return "MAGNIFY";
    if (ButtonId base; uf8::bindings::splitPerViewUf1Id(id, &base, nullptr)) return hwFaceLabel(base);
    return hwFaceLabel(id);
}

// What a text field of the page may hold: no control characters, and no longer
// than the ImGui field's buffer (cut between characters).
std::string fieldText(const std::string& text, int maxBytes)
{
    std::string out;
    for (const char ch : text)
        if (static_cast<unsigned char>(ch) >= 0x20 && ch != 0x7F) out += ch;
    if (static_cast<int>(out.size()) > maxBytes) {
        size_t cut = static_cast<size_t>(maxBytes);
        while (cut > 0 && (static_cast<unsigned char>(out[cut]) & 0xC0) == 0x80) --cut;
        out.resize(cut);
    }
    return out;
}

// ---- LEDs ----
LedLook look(const uint8_t rgb[3], uf8::bindings::Brightness bri)
{
    LedLook l;
    l.rgb        = (int(rgb[0]) << 16) | (int(rgb[1]) << 8) | int(rgb[2]);
    l.brightness = static_cast<int>(bri);
    int n = 0;
    const uf8::PaletteRgb* palette = uf8::selPaletteRgb(&n);
    for (int i = 0; i < n; ++i)
        if (palette[i].r == rgb[0] && palette[i].g == rgb[1] && palette[i].b == rgb[2]) { l.palette = i; break; }
    return l;
}
// A swatch of the palette popup, into a colour. False: no such place.
bool paletteInto(int place, uint8_t (&rgb)[3])
{
    int n = 0;
    const uf8::PaletteRgb* palette = uf8::selPaletteRgb(&n);
    if (place < 0 || place >= n) return false;
    rgb[0] = palette[place].r;
    rgb[1] = palette[place].g;
    rgb[2] = palette[place].b;
    return true;
}
bool brightnessInto(int value, uf8::bindings::Brightness& bri)
{
    if (value < 0 || value > 2) return false;
    bri = static_cast<uf8::bindings::Brightness>(value);
    return true;
}

// ---- the key capture of a macro row ----
// One capture is armed at a time across BOTH windows: g_kbCapturePrefix is the
// ImGui editor's row while that listens, kWebCapture while a row of the web
// editor does (no ImGui row has that name: theirs all hold a '#'). Arming here
// disarms there and the other way round, and each window only takes a key for
// its own row.
const char* const kWebCapture = "web";
struct WebCapture {
    ButtonId id = ButtonId::None;
    int layer = 0, gesture = 0, mod = 0, step = 0, row = 0;
    SlotAddr at;   // the row's slot as the page named it: a soft-key's slot is found by this
};
WebCapture g_capture;
// The same place in the store a later step adds (a soft-key's slot); always for store 0.
bool sameSoftPlace(const SlotAddr& a, const SlotAddr& b)
{
    return a.store == b.store && a.layer == b.layer && a.quick == b.quick && a.bank == b.bank && a.slot == b.slot;
}
bool captureIs(const EditCtx& c, const SlotAddr& at, int step, int row)
{
    return g_kbCapturePrefix == kWebCapture && g_capture.id == c.id && g_capture.layer == c.layer
        && g_capture.gesture == at.gesture && g_capture.mod == at.mod && g_capture.step == step && g_capture.row == row
        && sameSoftPlace(g_capture.at, at);
}

// A soft-key's slot (SlotAddr::store 1 and 2) is not in a control's binding: it
// is reached through these (webui/BindingsBackend_SoftKeys.h, the section after
// this one). editSoftSlot: `fn` gets the slot and says whether it changed it.
bool editSoftSlot(const SlotAddr& at, const std::function<bool(uf8::bindings::ActionSlot&, const EditCtx&)>& fn);
bool readSoftStep(const SlotAddr& at, int step, uf8::bindings::ActionStep& out, EditCtx& c);
bool softSlotShown(const SlotAddr& at);

// ---- which slots the editor shows ----
// The slot an address names, or nullptr when the editor does not show it for
// this binding: no SHORT column on SEL, no modifier slots on a key that is a
// modifier, the long slots only where there is a LONG PRESS column and it is
// on, the double press on SEL only.
uf8::bindings::ActionSlot* slotAt(uf8::bindings::Binding& bd, ButtonId id, const SlotAddr& at)
{
    using namespace uf8::bindings;
    if (at.store != 0 || at.mod < 0 || at.mod >= kModifierCount) return nullptr;
    if (at.mod > 0 && plainIsModifier_(bd)) return nullptr;
    const bool sel = idIsSel_(id);
    switch (at.gesture) {
        case 0: return sel ? nullptr : &bd.shortPress[at.mod];
        case 1:
            if (!bd.hasLongPress) return nullptr;
            if (!sel && longPressNotice_(bd, id) != kLongPressOk_) return nullptr;
            return &bd.longPress[at.mod];
        case 2: return (sel && at.mod == 0 && bd.hasDoublePress) ? &bd.doublePress[0] : nullptr;
        default: return nullptr;
    }
}
// SEL's double press is one step, drawn without the chain.
bool isChain(const SlotAddr& at) { return at.gesture != 2; }
int  stepsShown(const uf8::bindings::ActionSlot& s, const SlotAddr& at)
{
    return isChain(at) ? uf8::bindings::stepCount(s) : 1;
}
ActionPickDest_ pickDest(const EditCtx& c, const SlotAddr& at, int step)
{
    ActionPickDest_ d;
    d.layer         = c.layer;
    d.id            = c.id;
    d.isLongPress   = at.gesture == 1;
    d.modIdx        = at.mod;
    d.stepIdx       = step;
    d.isDoublePress = at.gesture == 2;
    // A soft-key's slot: what REAPER's action list returns goes to its store.
    if (at.store == 1) {
        d.uqLayer   = at.layer;
        d.uqQuick   = at.quick;
        d.uqSubBank = at.bank;
        d.uqSlot    = at.slot;
    } else if (at.store == 2) {
        d.uf1Bank = at.bank;
        d.uf1Slot = at.slot;
    }
    return d;
}
const char* const* sslLabels(const BuiltinParamField_& pf)
{
    return reasixty_softkeyStockLabels(reasixty_focusedDomain(), pf.sslComboBank);
}

// What the ImGui editor corrects while it draws a binding, for everything the
// web editor shows of it: a long press where the key has none, a repeat on a
// slot that may not repeat, the label of an explicit-bank SSL step. True when
// something changed.
bool settle(uf8::bindings::Binding& bd, ButtonId id)
{
    using namespace uf8::bindings;
    bool changed = false;
    const bool sel   = idIsSel_(id);
    const int  mods  = plainIsModifier_(bd) ? 1 : kModifierCount;
    const int  lpWhy = longPressNotice_(bd, id);
    auto steps = [&](ActionSlot& s, int n) {
        for (int i = 0; i < n; ++i) {
            ActionStep& st = stepAt(s, i);
            if (st.type != ActionType::Builtin) continue;
            const BuiltinParamField_ pf = builtinParamField_(st.action);
            if (pf.kind != ParamKind_::SslFunction) continue;
            if (sslBankAutoLabel_(stepFields_(st, /*withLabel*/ true), pf.sslBankIdx, sslLabels(pf))) changed = true;
        }
    };
    if (!sel) {
        for (int m = 0; m < mods; ++m) steps(bd.shortPress[m], stepCount(bd.shortPress[m]));
        if (lpWhy != kLongPressOk_ && bd.hasLongPress) { bd.hasLongPress = false; changed = true; }
    } else if (bd.hasDoublePress) {
        steps(bd.doublePress[0], 1);
    }
    if ((sel || lpWhy == kLongPressOk_) && bd.hasLongPress)
        for (int m = 0; m < mods; ++m) {
            steps(bd.longPress[m], stepCount(bd.longPress[m]));
            if (settleRepeat_(bd.longPress[m])) changed = true;
        }
    return changed;
}

// ---- a message, into the binding ----
// `fn` gets the editor's binding and says whether it changed it; a change goes
// the way the ImGui editor's goes (commitBindingEdit_). Nothing happens while
// the editor is not the key editor, or is on another control than the message
// was written for.
template <class Fn>
void editBinding(const std::string& control, Fn&& fn)
{
    using namespace uf8::bindings;
    const EditCtx c = editCtx();
    if (c.kind != kEditKey_ || control != toName(c.id)) return;
    Binding bd = getBinding(c.layer, c.id);
    const std::string labelActionBefore = actionIdentity_(bd.shortPress[static_cast<int>(Modifier::Plain)]);
    if (!fn(bd, c)) return;
    settle(bd, c.id);
    commitBindingEdit_(c.layer, c.id, bd, labelActionBefore);
}
template <class Fn>
void editSlot(const SlotAddr& at, Fn&& fn)
{
    if (at.store != 0) {
        editSoftSlot(at, fn);
        return;
    }
    editBinding(at.control, [&](uf8::bindings::Binding& bd, const EditCtx& c) {
        uf8::bindings::ActionSlot* s = slotAt(bd, c.id, at);
        return s && fn(*s, c);
    });
}
template <class Fn>
void editStep(const SlotAddr& at, int step, Fn&& fn)
{
    editSlot(at, [&](uf8::bindings::ActionSlot& s, const EditCtx& c) {
        if (step < 0 || step >= stepsShown(s, at)) return false;
        uf8::bindings::ActionStep& st = uf8::bindings::stepAt(s, step);
        // A soft-key carries ONE label for the whole key, above its picker.
        return fn(st, stepFields_(st, /*withLabel*/ at.store == 0), c);
    });
}
template <class Fn>
void editStepOfType(const SlotAddr& at, int step, uf8::bindings::ActionType type, Fn&& fn)
{
    editStep(at, step, [&](uf8::bindings::ActionStep& st, const ActionFieldsRef& f, const EditCtx& c) {
        return st.type == type && fn(st, f, c);
    });
}
// The rows of a keyboard macro step.
template <class Fn>
void editKeys(const SlotAddr& at, int step, Fn&& fn)
{
    editStepOfType(at, step, uf8::bindings::ActionType::Keyboard,
                   [&](uf8::bindings::ActionStep& st, const ActionFieldsRef&, const EditCtx&) {
        std::vector<keymacro::MacroEntry> rows = macroRows_(st.action);
        if (!fn(rows)) return false;
        st.action = keymacro::formatMacro(rows);
        return true;
    });
}
// The slot's "LED override" block, where the slot has one.
template <class Fn>
void editLedOverride(const SlotAddr& at, Fn&& fn)
{
    editSlot(at, [&](uf8::bindings::ActionSlot& s, const EditCtx&) {
        if (!isChain(at)) return false;
        // Never on a soft-key's slot: its editor has the LED rows of its own.
        if (!slotOffersLedOverride_(uf8::bindings::stepCount(s), at.mod, at.gesture == 1, /*withLedOverride*/ at.store == 0))
            return false;
        return fn(s.led);
    });
}
// A step without changing it: for what opens a window instead of storing.
bool readStep(const SlotAddr& at, int step, uf8::bindings::ActionStep& out, EditCtx& c)
{
    using namespace uf8::bindings;
    if (at.store != 0) return readSoftStep(at, step, out, c);
    c = editCtx();
    if (c.kind != kEditKey_ || at.control != toName(c.id)) return false;
    Binding bd = getBinding(c.layer, c.id);
    const ActionSlot* s = slotAt(bd, c.id, at);
    if (!s || step < 0 || step >= stepsShown(*s, at)) return false;
    out = stepAt(*s, step);
    return true;
}

// The key a browser reports, by the name a macro stores it under: the keys the
// ImGui capture knows (capturedKeyName_), "" for any other. The character first,
// as the ImGui keys are; the key's place on the board where the character is
// not a plain letter or digit (Shift + 1, Alt + a letter on a Mac).
std::string macroKeyName(const std::string& domKey, const std::string& domCode)
{
    auto alnum = [](char ch) { return (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9'); };
    if (domKey.size() == 1) {
        const char ch = static_cast<char>(std::tolower(static_cast<unsigned char>(domKey[0])));
        if (alnum(ch)) return std::string(1, ch);
        if (ch == ' ') return "space";
    }
    static const struct { const char* dom; const char* name; } kNamed[] = {
        {"Tab", "tab"}, {"Enter", "enter"}, {"Escape", "escape"}, {"Backspace", "backspace"}, {"Delete", "delete"},
        {"Insert", "insert"}, {"Home", "home"}, {"End", "end"}, {"PageUp", "pageup"}, {"PageDown", "pagedown"},
        {"ArrowLeft", "left"}, {"ArrowRight", "right"}, {"ArrowUp", "up"}, {"ArrowDown", "down"},
    };
    for (const auto& k : kNamed)
        if (domKey == k.dom) return k.name;
    if ((domKey.size() == 2 || domKey.size() == 3) && domKey[0] == 'F') {
        const int n = std::atoi(domKey.c_str() + 1);
        if (n >= 1 && n <= 12 && domKey == "F" + std::to_string(n)) return "f" + std::to_string(n);
    }
    if (domCode.size() == 4 && domCode.compare(0, 3, "Key") == 0 && domCode[3] >= 'A' && domCode[3] <= 'Z')
        return std::string(1, static_cast<char>(domCode[3] - 'A' + 'a'));
    if (domCode.size() == 6 && domCode.compare(0, 5, "Digit") == 0 && domCode[5] >= '0' && domCode[5] <= '9')
        return std::string(1, domCode[5]);
    return {};
}

// A key arrived for the row that listens: it becomes the row's chord and the
// capture ends, as in drawKeyboardChordField. Only while the editor shows that
// row; else the capture stays armed for when it does.
void landCapturedKey(const char* nm, bool ctrl, bool alt, bool shift, bool cmd)
{
    using namespace uf8::bindings;
    if (g_kbCapturePrefix != kWebCapture) return;
    const WebCapture cap = g_capture;
    SlotAddr at;
    if (cap.at.store != 0) {
        // A soft-key's row: while its editor shows that slot.
        if (!softSlotShown(cap.at)) return;
        at = cap.at;
    } else {
        const EditCtx c = editCtx();
        if (c.kind != kEditKey_ || c.id != g_capture.id || c.layer != g_capture.layer) return;
        at.control = toName(c.id);
        at.gesture = cap.gesture;
        at.mod     = cap.mod;
    }
    g_kbCapturePrefix.clear();
    editKeys(at, cap.step, [&](std::vector<keymacro::MacroEntry>& rows) {
        if (cap.row < 0 || cap.row >= static_cast<int>(rows.size())) return false;
        rows[static_cast<size_t>(cap.row)].chord = composeChord_(nm, ctrl, alt, shift, cmd);
        return true;
    });
}

// ---- the state ----
Step stepView(const uf8::bindings::ActionStep& st, const EditCtx& c, const SlotAddr& at, int stepIdx)
{
    using namespace uf8::bindings;
    Step v;
    v.type   = static_cast<int>(st.type);   // the radios are in the enum's order
    v.waitMs = st.wait_ms;
    switch (st.type) {
        case ActionType::Noop: break;
        case ActionType::Reaper: {
            for (const ActionSectionItem_& it : kActionSections_) v.sections.push_back({it.name, it.id});
            v.section    = st.section;
            v.actionId   = st.action;
            v.browsing   = actionPickerOpenFor_(pickDest(c, at, stepIdx));
            v.actionName = reasixty_resolveActionName(st.action, st.section);
            v.fireAgainOffered = !st.action.empty();
            v.toggles    = v.fireAgainOffered && reasixty_actionIsToggle(st.action, st.section);
            v.fireAgain  = st.fireOnInactive;
            break;
        }
        case ActionType::Keyboard: {
            const std::vector<keymacro::MacroEntry> rows = macroRows_(st.action);
            for (size_t r = 0; r < rows.size(); ++r)
                v.keys.push_back({rows[r].delayMs, rows[r].chord, captureIs(c, at, stepIdx, static_cast<int>(r))});
            break;
        }
        case ActionType::Builtin: {
            v.builtin     = st.action;
            v.builtinName = builtinPreview_(st.action);
            const BuiltinParamField_ pf = builtinParamField_(st.action);
            switch (pf.kind) {
                case ParamKind_::None:
                case ParamKind_::Modifier: break;
                case ParamKind_::PanelSide:
                    v.paramField = 1;
                    v.param      = (st.param == 1) ? 1 : 0;
                    for (int i = 0; i < 2; ++i) v.paramChoices.push_back({kUf1PanelSideLabels_[i], i});
                    v.paramPreview = kUf1PanelSideLabels_[v.param];
                    break;
                case ParamKind_::FxParam:
                    v.paramField = 2;
                    v.param      = st.param;
                    for (const FxParamLink_& e : fxParamLinkTable_())
                        v.paramChoices.push_back({fxParamSlotText_(e.linkIdx, e.name), e.linkIdx});
                    v.paramPreview = fxParamSlotPreview_(st.param);
                    v.stepOffered  = true;
                    v.paramStep    = fxParamStepShown_(st.stepValue);
                    v.wrapOffered  = true;
                    v.wrap         = st.wrap;
                    break;
                case ParamKind_::Flip:
                    v.paramField = 3;
                    v.param      = (st.param == 1) ? 1 : 0;
                    break;
                case ParamKind_::SslFunction: {
                    v.paramField = 4;
                    v.param      = std::clamp(st.param, 0, 7);
                    const char* const* labels = sslLabels(pf);
                    for (int i = 0; i < 8; ++i) v.paramChoices.push_back({sslSlotLabel_(labels, i), i});
                    v.paramPreview = sslSlotLabel_(labels, v.param);
                    break;
                }
                case ParamKind_::Plain:
                    v.paramField = 5;
                    v.param      = st.param;
                    break;
            }
            if (builtinUsesText(st.action)) {
                v.textOffered = true;
                v.text        = st.textParam;
                if (st.action == "obs_scene_recall") {
                    v.scenesOffered = true;
                    v.scenes        = reasixty::obs::manager().scenes();
                    v.scenePreview  = obsScenePreview_(st.textParam);
                }
            }
            break;
        }
        case ActionType::Midi: {
            v.midiDevice = midiDevicePreview_(st.midiDevice);
            v.midiOuts.push_back({kMidiAllOutputs_, "", st.midiDevice.empty()});
            bool sawCurrent = st.midiDevice.empty();
            for (const MidiOutput_& out : midiOutputs_()) {
                const bool cur = (st.midiDevice == out.name);
                if (cur) sawCurrent = true;
                v.midiOuts.push_back({out.name, out.name, cur});
            }
            if (!sawCurrent) v.midiOuts.push_back({midiOfflineLabel_(st.midiDevice), st.midiDevice, true});
            v.midiChannel = st.midiChannel;
            for (int i = 0; i < kMidiMsgCount_; ++i) v.midiMessages.push_back({kMidiMsgNames_[i], i});
            v.midiMessage = std::clamp(st.midiMsgType, 0, kMidiMsgCount_ - 1);
            v.midiData1   = st.midiData1;
            v.midiData2   = st.midiData2;
            break;
        }
    }
    return v;
}

Slot slotView(const uf8::bindings::ActionSlot& s, const EditCtx& c, int gesture, int mod)
{
    using namespace uf8::bindings;
    Slot v;
    v.addr.control = toName(c.id);
    v.addr.gesture = gesture;
    v.addr.mod     = mod;
    v.name    = kModifierSlotNames_[mod];
    v.empty   = (s.type == ActionType::Noop || s.action.empty());
    v.summary = modifierSlotSummary_(mod, s);
    v.chain   = isChain(v.addr);
    const int n = stepsShown(s, v.addr);
    for (int i = 0; i < n; ++i) v.steps.push_back(stepView(stepAt(s, i), c, v.addr, i));
    if (v.chain && slotOffersLedOverride_(stepCount(s), mod, gesture == 1, /*withLedOverride*/ true)) {
        v.ledOverrideOffered = true;
        v.overrideActive     = s.led.hasActive;
        v.active             = look(s.led.color, s.led.brightness);
        v.overrideInactive   = s.led.hasInactive;
        v.inactive           = look(s.led.inactiveColor, s.led.inactiveBrightness);
    }
    if (gesture == 1) {
        const int state = repeatState_(s);
        v.repeatState = state + 1;
        if (state != kRepeatOffered_) v.repeatNotice = kRepeatNotices_[state];
        v.repeat   = s.repeat;
        v.repeatMs = std::clamp<int>(s.repeatMs, kRepeatMsMin, kRepeatMsMax);
    }
    return v;
}

} // namespace

void editorTick()
{
    using namespace uf8::bindings;
    const EditCtx c = editCtx();
    // A key's editor, or one of the two that edit a soft-key's slot.
    if (c.kind != kEditKey_ && c.kind != kEditSoftKey_ && c.kind != kEditUf1Soft_) return;
    // The capture's poll: the keys drawKeyboardChordField gets from the OS, with
    // the modifiers the OS has down. Every other key comes from the page
    // (captureKey), whose own modifiers go with it.
    if (g_kbCapturePrefix == kWebCapture) {
        if (const char* nm = osCapturedKeyName_()) {
            bool ctrl = false, alt = false, shift = false, cmd = false;
#if defined(__APPLE__) || defined(_WIN32)
            captureHeldMods_(ctrl, alt, shift, cmd);
#endif
            landCapturedKey(nm, ctrl, alt, shift, cmd);
        }
    }
    if (c.kind != kEditKey_) return;
    Binding bd = getBinding(c.layer, c.id);
    const std::string labelActionBefore = actionIdentity_(bd.shortPress[static_cast<int>(Modifier::Plain)]);
    if (settle(bd, c.id)) commitBindingEdit_(c.layer, c.id, bd, labelActionBefore);
}

Editor editor()
{
    using namespace uf8::bindings;
    const EditCtx c = editCtx();
    Editor e;
    e.kind = c.kind;
    if (c.kind == kEditNone_) return e;
    e.control = toName(c.id);
    if (c.kind != kEditKey_ && c.kind != kEditJog_) return e;
    e.header = bindingEditorHeader_(c.layer, c.id, webFaceLabel(c.id));
    if (c.kind == kEditJog_) return e;

    const Binding bd = getBinding(c.layer, c.id);
    e.backToJog  = isUf1JogTurnId(c.id);
    e.labelShown = uf1ControlShowsLabel_(c.id);
    e.label      = bd.label;

    const bool plainMod = plainIsModifier_(bd);
    if (plainMod) e.modifierRowsNote = kModifierRowsHiddenNote_;
    auto column = [&](const ActionSlot* slots, int gesture) {
        std::vector<Slot> out;
        const int mods = plainMod ? 1 : kModifierCount;
        for (int m = 0; m < mods; ++m) out.push_back(slotView(slots[m], c, gesture, m));
        return out;
    };

    e.sel = idIsSel_(c.id);
    for (const char* label : kPressModeLabels_) e.behaviors.push_back(label);
    e.behavior = static_cast<int>(pressModeOf(bd));
    if (!e.sel) {
        e.behaviorOffered = bindingOffersPressChoice_(bd);
        e.shortSlots      = column(bd.shortPress, 0);
        e.longNotice      = longPressNotice_(bd, c.id);
        e.longNoticeText  = kLongPressNotices_[e.longNotice];
    } else {
        for (const char* note : kSelNotes_) e.selNotes.push_back(note);
        e.doubleNote  = kDoublePressNote_;
        e.doublePress = bd.hasDoublePress;
        if (bd.hasDoublePress) e.doubleSlot = slotView(bd.doublePress[0], c, 2, 0);
    }
    if (e.longNotice == kLongPressOk_) {
        e.longPress = bd.hasLongPress;
        if (bd.hasLongPress) e.longSlots = column(bd.longPress, 1);
    }

    e.ledShown         = editorShowsLedBlock_(c.id);
    e.ledActive        = look(bd.color, bd.brightness);
    e.ledInactive      = look(bd.inactiveColor, bd.inactiveBrightness);
    e.ledShowWhenEmpty = bd.ledShowWhenEmpty;
    {
        int n = 0;
        const uf8::PaletteRgb* palette = uf8::selPaletteRgb(&n);
        for (int i = 0; i < n; ++i) e.palette.push_back((int(palette[i].r) << 16) | (int(palette[i].g) << 8) | int(palette[i].b));
    }

    e.ring = encoderRingOf_(c.id);
    if (e.ring != kRingNone_) {
        const EncoderRing_ ring = encoderRing_(e.ring == kRingUf8_);
        e.ringTitle = ring.title;
        e.ringTip   = ring.tip;
        const int total = reasixty_uf1EncoderModeTotal();
        for (int pos = 0; pos < total; ++pos) {
            const int mode = ring.seqAt(pos);
            e.ringModes.push_back({mode, ring.visible(mode), reasixty_uf1EncoderModeName(mode)});
        }
    }
    return e;
}

std::vector<BuiltinCategory> builtinCatalogue(const std::string& search, const SlotAddr& at, int step)
{
    using namespace uf8::bindings;
    std::vector<BuiltinCategory> out;
    EditCtx    c;
    ActionStep st;
    if (!readStep(at, step, st, c) || st.type != ActionType::Builtin) return out;
    // The ImGui field holds 127 bytes.
    const std::string needle = fieldText(search, 127);
    bool filtering = false;
    for (BuiltinCat_& cat : builtinCatalogueFor_(needle.c_str(), c.id, st.action, &filtering)) {
        BuiltinCategory v;
        v.name          = cat.name;
        v.openByDefault = cat.openByDefault && !filtering;
        v.forcedOpen    = filtering;
        v.holdsCurrent  = cat.holdsCurrent;
        for (const std::string& n : cat.names) {
            const char* d = builtinDescription(n);
            v.entries.push_back({n, builtinDisplayName(n), (d && *d) ? d : "", n == st.action});
        }
        out.push_back(std::move(v));
    }
    return out;
}

// -- the binding as a whole --
void setLabel(const std::string& control, const std::string& text)
{
    using namespace uf8::bindings;
    const EditCtx c = editCtx();
    if (c.kind != kEditKey_ || control != toName(c.id) || !uf1ControlShowsLabel_(c.id)) return;
    Binding bd = getBinding(c.layer, c.id);
    applyKeyLabel_(c.layer, c.id, bd, fieldText(text, kLabelMaxBytes).c_str());
}

void setBehavior(const std::string& control, int behavior)
{
    using namespace uf8::bindings;
    if (behavior != 0 && behavior != 1) return;
    editBinding(control, [&](Binding& bd, const EditCtx& c) {
        if (idIsSel_(c.id) || !bindingOffersPressChoice_(bd)) return false;
        if (behavior == static_cast<int>(pressModeOf(bd))) return false;
        setPressMode(bd, static_cast<PressMode>(behavior));
        return true;
    });
}

void setLongPress(const std::string& control, bool on)
{
    editBinding(control, [&](uf8::bindings::Binding& bd, const EditCtx& c) {
        if (!idIsSel_(c.id) && longPressNotice_(bd, c.id) != kLongPressOk_) return false;
        if (bd.hasLongPress == on) return false;
        setLongPressEnabled_(bd, on);
        return true;
    });
}

void setDoublePress(const std::string& control, bool on)
{
    editBinding(control, [&](uf8::bindings::Binding& bd, const EditCtx& c) {
        if (!idIsSel_(c.id) || bd.hasDoublePress == on) return false;
        setDoublePressEnabled_(bd, on);
        return true;
    });
}

void setLedColor(const std::string& control, bool active, int palette)
{
    editBinding(control, [&](uf8::bindings::Binding& bd, const EditCtx& c) {
        return editorShowsLedBlock_(c.id) && paletteInto(palette, active ? bd.color : bd.inactiveColor);
    });
}

void setLedBrightness(const std::string& control, bool active, int brightness)
{
    editBinding(control, [&](uf8::bindings::Binding& bd, const EditCtx& c) {
        return editorShowsLedBlock_(c.id) && brightnessInto(brightness, active ? bd.brightness : bd.inactiveBrightness);
    });
}

void setLedShowWhenEmpty(const std::string& control, bool on)
{
    editBinding(control, [&](uf8::bindings::Binding& bd, const EditCtx& c) {
        if (!editorShowsLedBlock_(c.id) || bd.ledShowWhenEmpty == on) return false;
        bd.ledShowWhenEmpty = on;
        return true;
    });
}

void clearControl(const std::string& control)
{
    const EditCtx c = editCtx();
    if (c.kind != kEditKey_ || control != uf8::bindings::toName(c.id)) return;
    uf8::bindings::clearBinding(c.layer, c.id);
}

void backToJogWheel()
{
    // The ImGui button hands its pane the selection through g_jogPendingSelect;
    // this window's selection is its own.
    if (uf8::bindings::isUf1JogTurnId(editCtx().id)) g_sel = ButtonId::Uf1Jog;
}

void setRingModeVisible(const std::string& control, int mode, bool on)
{
    const EditCtx c = editCtx();
    if (c.kind != kEditKey_ || control != uf8::bindings::toName(c.id)) return;
    const int which = encoderRingOf_(c.id);
    if (which == kRingNone_) return;
    const EncoderRing_ ring = encoderRing_(which == kRingUf8_);
    const int total = reasixty_uf1EncoderModeTotal();
    for (int pos = 0; pos < total; ++pos)
        if (ring.seqAt(pos) == mode) { ring.setVisible(mode, on); return; }
}

void moveRingMode(const std::string& control, int pos, int dir)
{
    const EditCtx c = editCtx();
    if (c.kind != kEditKey_ || control != uf8::bindings::toName(c.id)) return;
    const int which = encoderRingOf_(c.id);
    if (which == kRingNone_) return;
    const int total = reasixty_uf1EncoderModeTotal();
    if (pos < 0 || pos >= total) return;
    // No button on the first row's up and the last row's down.
    if (!((dir == -1 && pos > 0) || (dir == 1 && pos < total - 1))) return;
    encoderRing_(which == kRingUf8_).moveSeq(pos, dir);
}

// -- a slot --
void addStep(const SlotAddr& at)
{
    editSlot(at, [&](uf8::bindings::ActionSlot& s, const EditCtx&) {
        if (!isChain(at)) return false;
        s.extraSteps.emplace_back();
        return true;
    });
}

void removeStep(const SlotAddr& at, int step)
{
    editSlot(at, [&](uf8::bindings::ActionSlot& s, const EditCtx&) {
        // "Remove" is only there with more than one step.
        const int n = uf8::bindings::stepCount(s);
        if (!isChain(at) || n < 2 || step < 0 || step >= n) return false;
        removeStep_(s, step);
        return true;
    });
}

void setWaitMs(const SlotAddr& at, int step, int ms)
{
    editSlot(at, [&](uf8::bindings::ActionSlot& s, const EditCtx&) {
        // The field is under every step but the last.
        if (!isChain(at) || step < 0 || step >= uf8::bindings::stepCount(s) - 1) return false;
        uf8::bindings::stepAt(s, step).wait_ms = clampWaitMs_(ms);
        return true;
    });
}

void setLedOverride(const SlotAddr& at, bool active, bool on)
{
    editLedOverride(at, [&](uf8::bindings::LedOverride& led) {
        bool& has = active ? led.hasActive : led.hasInactive;
        if (has == on) return false;
        has = on;
        return true;
    });
}

void setLedOverrideColor(const SlotAddr& at, bool active, int palette)
{
    editLedOverride(at, [&](uf8::bindings::LedOverride& led) {
        // The swatch is only there while the override is ticked.
        if (!(active ? led.hasActive : led.hasInactive)) return false;
        return paletteInto(palette, active ? led.color : led.inactiveColor);
    });
}

void setLedOverrideBrightness(const SlotAddr& at, bool active, int brightness)
{
    editLedOverride(at, [&](uf8::bindings::LedOverride& led) {
        if (!(active ? led.hasActive : led.hasInactive)) return false;
        return brightnessInto(brightness, active ? led.brightness : led.inactiveBrightness);
    });
}

void resetLedOverride(const SlotAddr& at)
{
    editLedOverride(at, [&](uf8::bindings::LedOverride& led) {
        led = uf8::bindings::LedOverride{};
        return true;
    });
}

void setRepeat(const SlotAddr& at, bool on)
{
    editSlot(at, [&](uf8::bindings::ActionSlot& s, const EditCtx&) {
        if (at.gesture != 1 || repeatState_(s) != kRepeatOffered_ || s.repeat == on) return false;
        s.repeat = on;
        return true;
    });
}

void setRepeatMs(const SlotAddr& at, int ms)
{
    using namespace uf8::bindings;
    editSlot(at, [&](ActionSlot& s, const EditCtx&) {
        // "Interval" is only there while the repeat is ticked.
        if (at.gesture != 1 || repeatState_(s) != kRepeatOffered_ || !s.repeat) return false;
        s.repeatMs = static_cast<std::uint16_t>(std::clamp<int>(ms, kRepeatMsMin, kRepeatMsMax));
        return true;
    });
}

// -- a step --
void setStepType(const SlotAddr& at, int step, int type)
{
    using namespace uf8::bindings;
    if (type < 0 || type > static_cast<int>(ActionType::Midi)) return;
    editStep(at, step, [&](ActionStep&, const ActionFieldsRef& f, const EditCtx&) {
        // A click on the radio that is on already stores too, as the ImGui radio's does.
        setActionType_(f, static_cast<ActionType>(type));
        return true;
    });
}

void setActionSection(const SlotAddr& at, int step, int section)
{
    using namespace uf8::bindings;
    bool listed = false;
    for (const ActionSectionItem_& it : kActionSections_) listed = listed || it.id == section;
    if (!listed) return;
    editStepOfType(at, step, ActionType::Reaper, [&](ActionStep& st, const ActionFieldsRef& f, const EditCtx&) {
        if (st.section == section) return false;
        setActionSection_(f, section);
        return true;
    });
}

void setActionId(const SlotAddr& at, int step, const std::string& id)
{
    using namespace uf8::bindings;
    editStepOfType(at, step, ActionType::Reaper, [&](ActionStep& st, const ActionFieldsRef&, const EditCtx&) {
        st.action = fieldText(id, kActionIdMaxBytes);
        return true;
    });
}

void browseAction(const SlotAddr& at, int step)
{
    using namespace uf8::bindings;
    EditCtx    c;
    ActionStep st;
    if (!readStep(at, step, st, c) || st.type != ActionType::Reaper) return;
    // What REAPER's action list returns is stored by main.cpp's own poll
    // (reasixty_actionPickerPoll), whichever window asked.
    toggleActionPicker_(pickDest(c, at, step), st.section);
}

void loadReaScript(const SlotAddr& at, int step)
{
    using namespace uf8::bindings;
    EditCtx    c;
    ActionStep st;
    if (!readStep(at, step, st, c) || st.type != ActionType::Reaper) return;
    // The file dialog first, the binding after it: REAPER goes on running while
    // the dialog is up.
    const std::string picked = reasixty_loadReaScript(st.section);
    if (picked.empty()) return;
    editStepOfType(at, step, ActionType::Reaper, [&](ActionStep& now, const ActionFieldsRef&, const EditCtx&) {
        now.action = picked;
        return true;
    });
}

void setFireAgain(const SlotAddr& at, int step, bool on)
{
    using namespace uf8::bindings;
    editStepOfType(at, step, ActionType::Reaper, [&](ActionStep& st, const ActionFieldsRef&, const EditCtx&) {
        // The tick is only there once an action is set.
        if (st.action.empty() || st.fireOnInactive == on) return false;
        st.fireOnInactive = on;
        return true;
    });
}

void setKeyDelay(const SlotAddr& at, int step, int row, int ms)
{
    editKeys(at, step, [&](std::vector<keymacro::MacroEntry>& rows) {
        if (row < 0 || row >= static_cast<int>(rows.size())) return false;
        rows[static_cast<size_t>(row)].delayMs = clampWaitMs_(ms);
        return true;
    });
}

void setKeyChord(const SlotAddr& at, int step, int row, const std::string& chord)
{
    editKeys(at, step, [&](std::vector<keymacro::MacroEntry>& rows) {
        if (row < 0 || row >= static_cast<int>(rows.size())) return false;
        rows[static_cast<size_t>(row)].chord = fieldText(chord, kChordMaxBytes);
        return true;
    });
}

void toggleKeyCapture(const SlotAddr& at, int step, int row)
{
    using namespace uf8::bindings;
    EditCtx    c;
    ActionStep st;
    if (!readStep(at, step, st, c) || st.type != ActionType::Keyboard) return;
    if (row < 0 || row >= static_cast<int>(macroRows_(st.action).size())) return;
    if (captureIs(c, at, step, row)) {
        g_kbCapturePrefix.clear();
        return;
    }
    g_capture.id      = c.id;
    g_capture.layer   = c.layer;
    g_capture.gesture = at.gesture;
    g_capture.mod     = at.mod;
    g_capture.step    = step;
    g_capture.row     = row;
    g_capture.at      = at;
    g_kbCapturePrefix = kWebCapture;
}

void removeKey(const SlotAddr& at, int step, int row)
{
    editKeys(at, step, [&](std::vector<keymacro::MacroEntry>& rows) {
        if (row < 0 || row >= static_cast<int>(rows.size())) return false;
        rows.erase(rows.begin() + row);
        return true;
    });
}

void addKey(const SlotAddr& at, int step)
{
    editKeys(at, step, [&](std::vector<keymacro::MacroEntry>& rows) {
        rows.push_back(keymacro::MacroEntry{});
        return true;
    });
}

void captureKey(const std::string& domKey, const std::string& domCode, bool ctrl, bool alt, bool shift, bool meta)
{
    if (g_kbCapturePrefix != kWebCapture) return;
    const std::string nm = macroKeyName(domKey, domCode);
    if (nm.empty()) return;   // a modifier on its own, or a key a macro does not hold
    landCapturedKey(nm.c_str(), ctrl, alt, shift, meta);
}

void setBuiltin(const SlotAddr& at, int step, const std::string& id)
{
    using namespace uf8::bindings;
    editStepOfType(at, step, ActionType::Builtin, [&](ActionStep& st, const ActionFieldsRef&, const EditCtx& c) {
        // Only what the list offers for this control: a registered action that
        // is not an internal one, of this device, in a category.
        if (!builtinOfferedFor_(id, c.id)) return false;
        const std::vector<std::string> names = builtinNames();
        if (std::find(names.begin(), names.end(), id) == names.end()) return false;
        st.action = id;
        return true;
    });
}

void setParam(const SlotAddr& at, int step, int value)
{
    using namespace uf8::bindings;
    editStepOfType(at, step, ActionType::Builtin, [&](ActionStep& st, const ActionFieldsRef& f, const EditCtx&) {
        const BuiltinParamField_ pf = builtinParamField_(st.action);
        switch (pf.kind) {
            case ParamKind_::PanelSide:
            case ParamKind_::Flip:
                if (value != 0 && value != 1) return false;
                st.param = value;
                return true;
            case ParamKind_::FxParam:
                for (const FxParamLink_& e : fxParamLinkTable_())
                    if (e.linkIdx == value) { st.param = value; return true; }
                return false;
            case ParamKind_::SslFunction:
                if (value < 0 || value > 7) return false;
                setSslSlot_(f, value, pf.sslBankIdx, sslLabels(pf));
                return true;
            case ParamKind_::Plain:
                st.param = value;
                return true;
            case ParamKind_::None:
            case ParamKind_::Modifier: return false;
        }
        return false;
    });
}

void setParamStep(const SlotAddr& at, int step, double value)
{
    using namespace uf8::bindings;
    if (!(value == value)) return;   // not a number
    editStepOfType(at, step, ActionType::Builtin, [&](ActionStep& st, const ActionFieldsRef&, const EditCtx&) {
        if (builtinParamField_(st.action).kind != ParamKind_::FxParam) return false;
        st.stepValue = static_cast<float>(std::clamp(value, kParamStepMin, kParamStepMax));
        return true;
    });
}

void setParamWrap(const SlotAddr& at, int step, bool on)
{
    using namespace uf8::bindings;
    editStepOfType(at, step, ActionType::Builtin, [&](ActionStep& st, const ActionFieldsRef&, const EditCtx&) {
        if (builtinParamField_(st.action).kind != ParamKind_::FxParam || st.wrap == on) return false;
        st.wrap = on;
        return true;
    });
}

void setText(const SlotAddr& at, int step, const std::string& text)
{
    using namespace uf8::bindings;
    editStepOfType(at, step, ActionType::Builtin, [&](ActionStep& st, const ActionFieldsRef&, const EditCtx&) {
        if (!builtinUsesText(st.action)) return false;
        st.textParam = fieldText(text, kTextParamMaxBytes);
        return true;
    });
}

void setObsScene(const SlotAddr& at, int step, const std::string& scene)
{
    using namespace uf8::bindings;
    editStepOfType(at, step, ActionType::Builtin, [&](ActionStep& st, const ActionFieldsRef&, const EditCtx&) {
        if (!builtinUsesText(st.action) || st.action != "obs_scene_recall") return false;
        if (scene.empty()) {
            st.textParam.clear();
            return true;
        }
        // Only a scene OBS reports; any other name is typed into "Name".
        const std::vector<std::string> scenes = reasixty::obs::manager().scenes();
        if (std::find(scenes.begin(), scenes.end(), scene) == scenes.end()) return false;
        st.textParam = scene;
        return true;
    });
}

void setMidiDevice(const SlotAddr& at, int step, const std::string& name)
{
    using namespace uf8::bindings;
    editStepOfType(at, step, ActionType::Midi, [&](ActionStep& st, const ActionFieldsRef&, const EditCtx&) {
        if (name.empty()) {
            st.midiDevice.clear();
            return true;
        }
        // An output REAPER lists. The stored one that is offline is a line of the
        // list too, and picking it changes nothing.
        for (const MidiOutput_& out : midiOutputs_())
            if (out.name == name) { st.midiDevice = name; return true; }
        return false;
    });
}

void setMidiChannel(const SlotAddr& at, int step, int channel)
{
    using namespace uf8::bindings;
    editStepOfType(at, step, ActionType::Midi, [&](ActionStep& st, const ActionFieldsRef&, const EditCtx&) {
        st.midiChannel = clampMidiChannel_(channel);
        return true;
    });
}

void setMidiMessage(const SlotAddr& at, int step, int message)
{
    using namespace uf8::bindings;
    if (message < 0 || message >= kMidiMsgCount_) return;
    editStepOfType(at, step, ActionType::Midi, [&](ActionStep& st, const ActionFieldsRef&, const EditCtx&) {
        st.midiMsgType = message;
        return true;
    });
}

void setMidiData1(const SlotAddr& at, int step, int value)
{
    using namespace uf8::bindings;
    editStepOfType(at, step, ActionType::Midi, [&](ActionStep& st, const ActionFieldsRef&, const EditCtx&) {
        st.midiData1 = clampMidiData_(value);
        return true;
    });
}

void setMidiData2(const SlotAddr& at, int step, int value)
{
    using namespace uf8::bindings;
    editStepOfType(at, step, ActionType::Midi, [&](ActionStep& st, const ActionFieldsRef&, const EditCtx&) {
        st.midiData2 = clampMidiData_(value);
        return true;
    });
}

} // namespace bindweb

// ---- for the web settings window: the soft-keys (webui/BindingsBackend_SoftKeys.h) ----
// The two soft-key matrices, their right-click menus with the dialogs those
// open, and the three editors of a soft-key and its bank, as plain values and
// as one function per thing a widget does. Every rule is one of the functions
// the ImGui pane calls too ("the soft-key editors' rules", "the soft-key
// matrices' rules" above). A soft-key's ACTION goes through the section above:
// its slot is a SlotAddr of store 1 or 2 (editSoftSlot, readSoftStep).
static_assert(uf8::bindweb::kBankNameMaxBytes == uf8::bindweb::kLabelMaxBytes,
              "the ImGui fields of a bank's, a set's and a preset's name hold 63 bytes, as a label's");

namespace bindweb {

namespace {

// Where the pane's soft-key parts are: the control the editor is on, and the
// bank the surface is on, which is the bank that is edited.
struct SoftPlace {
    int      kind  = kEditNone_;
    ButtonId id    = ButtonId::None;
    int      mod   = 0;                 // the set that is edited
    int      layer = -1, quick = -1;    // UF8: the set the surface is on, as layer and Quick
    int      sub   = -1;                // UF8: the bank the surface is on
    int      cell  = -1;                // UF8: the bank of the picked bank key (the bank cell's editor)
    int      bank  = -1;                // UF1: the bank the surface is on, as the store counts it
    int      slot  = -1;                // the picked key: 0-7 of a UF8 bank, 0-3 of a UF1 bank
};
SoftPlace softPlace()
{
    using namespace uf8::bindings;
    SoftPlace p;
    const EditCtx c = editCtx();
    p.kind  = c.kind;
    p.id    = c.id;
    p.mod   = g_slotEditModIdx;
    // What drawBindings derives: the Quick layer, its engaged Quick, the bank.
    p.layer = getQuickLayer();
    p.quick = (p.layer >= 0 && p.layer <= 2) ? reasixty_engagedQuickFor(p.layer) : -1;
    p.sub   = reasixty_softkeyCurrentBank();
    p.bank  = uf1EditLiveBank_();
    if (c.kind == kEditSoftKey_)       p.slot = static_cast<int>(c.id) - static_cast<int>(ButtonId::TopSoftKey1);
    else if (c.kind == kEditBankCell_) p.cell = subBankIndexOf_(c.id);
    else if (c.kind == kEditUf1Soft_)  p.slot = static_cast<int>(c.id) - static_cast<int>(ButtonId::Uf1DisplaySoft1);
    return p;
}
bool uf8SetOk(const SoftPlace& p) { return p.layer >= 0 && p.layer <= 2 && p.quick >= 0 && p.quick <= 2; }
// The bank whose settings a UF8 editor shows: the bank key's own, else the one
// the surface is on.
int settingsBank(const SoftPlace& p) { return p.kind == kEditBankCell_ ? p.cell : p.sub; }
bool uf8EditorOk(const SoftPlace& p)
{
    if (p.kind != kEditSoftKey_ && p.kind != kEditBankCell_) return false;
    const int sb = settingsBank(p);
    return uf8SetOk(p) && sb >= 0 && sb <= 5;
}

// The UF8 slot editor gets as far as the key: not on a key the SSL plug-in
// fixes, and not over a bank that computes its keys.
bool uf8KeyShown(const SoftPlace& p)
{
    using namespace uf8::bindings;
    if (p.kind != kEditSoftKey_ || !uf8EditorOk(p) || p.slot < 0 || p.slot >= kSlotsPerSubBank) return false;
    if (uf8SlotSsl_(p.layer, p.quick, p.sub, p.slot, p.mod).ends) return false;
    const Uf8SlotDyn_ dyn = uf8SlotDyn_(p.layer, p.quick, p.sub, p.mod);
    return !(dyn.effective != DynamicBankKind::None && dyn.ends);
}
bool uf1PlaceOk(const SoftPlace& p)
{
    using namespace uf8::bindings;
    return p.kind == kEditUf1Soft_ && p.bank >= 0 && p.bank < kUf1SoftBankStore && p.slot >= 0 && p.slot < kUf1SoftBankSlots;
}
// ⇨ THE SLOTS ARE DEAD ONLY WHERE THIS SET IS ITSELF THE BANK: the set's OWN
// kind, so "this set takes Plain's bank" still has its key editor.
bool uf1KeyShown(const SoftPlace& p)
{
    using namespace uf8::bindings;
    return uf1PlaceOk(p) && getUf1SoftBankDynamic(p.bank, p.mod) == DynamicBankKind::None;
}
// The picked key's slot in the set that is edited, as the page names it.
SlotAddr softAddr(const SoftPlace& p)
{
    SlotAddr at;
    at.control = uf8::bindings::toName(p.id);
    at.gesture = 0;
    at.mod     = p.mod;
    if (p.kind == kEditSoftKey_) {
        at.store = 1;
        at.layer = p.layer;
        at.quick = p.quick;
        at.bank  = p.sub;
        at.slot  = p.slot;
    } else {
        at.store = 2;
        at.bank  = p.bank;
        at.slot  = p.slot;
    }
    return at;
}
// The pane shows the key editor for exactly this slot. A message for any other
// is dropped: a press on a surface may have moved the bank, the key or the set
// since the page built it.
bool placeShows(const SoftPlace& p, const SlotAddr& at)
{
    if (at.store == 1 ? !uf8KeyShown(p) : at.store == 2 ? !uf1KeyShown(p) : true) return false;
    const SlotAddr now = softAddr(p);
    return at.control == now.control && at.gesture == now.gesture && at.mod == now.mod && sameSoftPlace(at, now);
}
// What the section above takes for "the control": the id the ImGui slot editors
// hand their picker. None for a UF8 soft-key (builtinDeviceForId(None) is the
// UF8), a UF1 key for a UF1 one, so its uf1_* built-ins are offered.
EditCtx softEditCtx(const SoftPlace& p)
{
    EditCtx c;
    c.kind  = p.kind;
    c.layer = -1;
    c.id    = (p.kind == kEditUf1Soft_) ? ButtonId::Uf1DisplaySoft1 : ButtonId::None;
    return c;
}

// `fn` gets the key's binding and says whether it changed it; a change is
// stored the way its ImGui editor stores it.
template <class Fn>
void editSoftKey(const SlotAddr& at, Fn&& fn)
{
    using namespace uf8::bindings;
    const SoftPlace p = softPlace();
    if (!placeShows(p, at)) return;
    if (at.store == 1) {
        Binding bd = getUserQuickSlot(p.layer, p.quick, p.sub, p.slot);
        if (!fn(bd, p)) return;
        setUserQuickSlot(p.layer, p.quick, p.sub, p.slot, bd);
    } else {
        Binding bd = getUf1SoftBankSlot(p.bank, p.slot);
        // The label follows the PLAIN slot's action and nothing else.
        const std::string labelActionBefore = actionIdentity_(bd.shortPress[static_cast<int>(Modifier::Plain)]);
        if (!fn(bd, p)) return;
        commitUf1SoftKey_(p.bank, p.slot, bd, labelActionBefore);
    }
}
bool editSoftSlot(const SlotAddr& at, const std::function<bool(uf8::bindings::ActionSlot&, const EditCtx&)>& fn)
{
    bool changed = false;
    editSoftKey(at, [&](uf8::bindings::Binding& bd, const SoftPlace& p) {
        changed = fn(bd.shortPress[p.mod], softEditCtx(p));
        return changed;
    });
    return changed;
}
bool readSoftStep(const SlotAddr& at, int step, uf8::bindings::ActionStep& out, EditCtx& c)
{
    using namespace uf8::bindings;
    const SoftPlace p = softPlace();
    if (!placeShows(p, at)) return false;
    const Binding bd = (at.store == 1) ? getUserQuickSlot(p.layer, p.quick, p.sub, p.slot)
                                       : getUf1SoftBankSlot(p.bank, p.slot);
    const ActionSlot& s = bd.shortPress[p.mod];
    if (step < 0 || step >= stepCount(s)) return false;
    out = stepAt(s, step);
    c   = softEditCtx(p);
    return true;
}
bool softSlotShown(const SlotAddr& at) { return placeShows(softPlace(), at); }

// ---- small views ----
ModSets modSets()
{
    ModSets v;
    for (const char* name : kModifierName_) v.names.push_back(name);
    v.current = g_slotEditModIdx;
    return v;
}
DragText dragText(const std::string& what)
{
    using uf8::bindings::SoftKeyDrop;
    return {softKeyDragTextFor_(SoftKeyDrop::Swap, what), softKeyDragTextFor_(SoftKeyDrop::Copy, what)};
}
bool copyKeyIsCmd() { return softKeyDropFor_(/*cmd*/ true, /*alt*/ false) == uf8::bindings::SoftKeyDrop::Copy; }
std::vector<int> ledPalette()
{
    std::vector<int> out;
    int n = 0;
    const uf8::PaletteRgb* palette = uf8::selPaletteRgb(&n);
    for (int i = 0; i < n; ++i) out.push_back((int(palette[i].r) << 16) | (int(palette[i].g) << 8) | int(palette[i].b));
    return out;
}

// ---- what the web window keeps for itself ----
// As the ImGui pane's statics (s_bankRen*, s_bankCtx*, s_uf1BankRen*,
// s_uf1BankCtx*): which bank's name is being typed and which bank the menu is
// about. Its own, so the two windows do not move each other's menu.
struct {
    int l = -1, q = -1, sb = -1, mod = -1, set = 0;
    std::string text;
} g_bankRename;
struct {
    int bank = -1, mod = -1;
    std::string text;
} g_uf1Rename;
struct {
    int  l = -1, q = -1, sb = -1, set = 0;
    bool filled = false;
} g_bankMenu;
struct {
    int  bank = -1, mod = 0;
    bool filled = false;
} g_uf1Menu;

// The set a UF8 menu or dialog works on is the one shown now; the UF1's is the
// one the menu was opened on.
int menuMod(int surface) { return surface == kBanksUf8 ? g_slotEditModIdx : g_uf1Menu.mod; }
bool menuValid(int surface)
{
    return surface == kBanksUf8 ? g_bankMenu.l >= 0 : surface == kBanksUf1 ? g_uf1Menu.bank >= 0 : false;
}
std::string menuHere(int surface)
{
    return surface == kBanksUf8 ? bankCellLabel_(g_bankMenu.set, g_bankMenu.sb, g_slotEditModIdx)
                                : uf1BankCellLabel_(g_uf1Menu.bank, g_uf1Menu.mod);
}
int presetCount(int surface)
{
    return surface == kBanksUf8 ? uf8::bindings::bankPresetCount() : uf8::bindings::uf1BankPresetCount();
}
bool presetOk(int surface, int preset) { return menuValid(surface) && preset >= 0 && preset < presetCount(surface); }
int factoryCount(int surface)
{
    return surface == kBanksUf8 ? uf8::bindings::factoryBankPresetCount() : uf8::bindings::factoryUf1BankPresetCount();
}
bool factoryOk(int surface, int bank) { return menuValid(surface) && bank >= 0 && bank < factoryCount(surface); }
int findPreset(int surface, const std::string& name)
{
    return surface == kBanksUf8 ? uf8::bindings::findBankPreset(name) : uf8::bindings::findUf1BankPreset(name);
}
template <size_t N>
bool kindListed(const uf8::bindings::DynamicBankKind (&list)[N], uf8::bindings::DynamicBankKind k)
{
    for (const auto e : list)
        if (e == k) return true;
    return false;
}

// ---- a dynamic bank's settings ----
// The part every surface has: the gestures, the colours, the Selection Sets' line.
void kindSettings(DynSettings& v, uf8::bindings::DynamicBankKind cur, const BankGestureFlags_& flags)
{
    using uf8::bindings::DynamicBankKind;
    auto rows = [&](int (*opOf)(int), int ops) {
        for (int g = 0; g < 5; ++g) {
            const int op = opOf(g);
            v.gestureRows.push_back({kBankGestureNames_[g], bankGestureBlocked_(g, flags), (op >= 0 && op < ops) ? op : 0});
        }
    };
    if (cur == DynamicBankKind::FxBank) {
        v.gestures     = 1;
        v.gesturesNote = kFxBankGesturesNote_;
        for (const char* op : kFxBankOpNames_) v.gestureOps.push_back(op);
        rows(reasixty_fxBankOp, 9);
    } else if (cur == DynamicBankKind::ParamGroups) {
        v.gestures         = 2;
        v.gesturesTip      = kPgBankGesturesTip_;
        v.gesturesTipAfter = kPgBankGesturesTipAfter_;
        for (const char* op : kPgBankOpNames_) v.gestureOps.push_back(op);
        rows(reasixty_pgBankOp, 3);
    } else if (cur == DynamicBankKind::TrackColours) {
        for (int i = 0; i < 8; ++i)
            v.colours.push_back({static_cast<int>(reasixty_trackBankColour(i) & 0xFFFFFFu), reasixty_trackBankColourName(i)});
    } else if (cur == DynamicBankKind::SelectionSets) {
        v.note = kSelsetBankGestures_;
    }
}
// drawDynamicBankSettings_ for a UF8 bank.
DynSettings uf8DynSettings(int layer, int quick, int sub, int mod)
{
    using namespace uf8::bindings;
    DynSettings v;
    const DynamicBankKind cur = getSubBankDynamic(layer, quick, sub, mod);
    if (dynKindPages_(cur)) {
        v.pageWith = true;
        for (const char* name : kDynPageCtrlNames_) v.pageControls.push_back(name);
        const int ctrl = reasixty_dynBankCtrl(static_cast<int>(cur));
        v.pageControl = (ctrl >= 0 && ctrl < 5) ? ctrl : 0;
        if (cur == DynamicBankKind::Lanes) v.pageTip = kLaneBankGestures_;
    }
    if (const int shadowed = dynShadowedKeys_(layer, quick, sub, mod); shadowed > 0)
        v.leftoverWarning = dynShadowedWarning_(shadowed);
    kindSettings(v, cur, uf8BankGestureFlags_(layer, quick, sub, mod));
    if (cur == DynamicBankKind::DynaMountPresets) v.tip = kDynaPresetGestures_;
    return v;
}

// ---- a soft-key ----
// A soft-key's slot: the chain of steps and nothing else (no LED override, no
// repeat; the slot editors pass withLedOverride = false).
Slot softSlotView(const uf8::bindings::ActionSlot& s, const SoftPlace& p)
{
    using namespace uf8::bindings;
    Slot v;
    v.addr  = softAddr(p);
    v.empty = (s.type == ActionType::Noop || s.action.empty());
    v.chain = true;
    const EditCtx c = softEditCtx(p);
    const int n = stepCount(s);
    for (int i = 0; i < n; ++i) v.steps.push_back(stepView(stepAt(s, i), c, v.addr, i));
    return v;
}
KeyEdit keyView(const uf8::bindings::Binding& bd, const SoftPlace& p)
{
    using namespace uf8::bindings;
    KeyEdit k;
    k.label           = softKeyLabelShown_(bd, p.mod);
    k.behaviorOffered = bindingOffersPressChoice_(bd);
    for (const char* label : kPressModeLabels_) k.behaviors.push_back(label);
    k.behavior = static_cast<int>(pressModeOf(bd));
    k.slot     = softSlotView(bd.shortPress[p.mod], p);
    const SoftKeyLed_ led = softKeyLedShown_(bd, p.mod);
    k.ledActive     = look(led.act, led.actBri);
    k.ledInactive   = look(led.ina, led.inaBri);
    k.followOffered = softKeyLedIsOwn_(bd, p.mod);
    k.showWhenEmpty = bd.ledShowWhenEmpty;
    k.palette       = ledPalette();
    return k;
}

} // namespace

// ---- the two sets ----
void softKeysTick(bool typing)
{
    // The surface's modifier moves the edit set wherever you are in the pane.
    bankModifierEdge_(typing, &g_slotEditModIdx);
    // A UF1 bank that is being renamed shows on the panel for as long as its
    // field is there.
    if (g_uf1Rename.bank >= 0 && g_uf1Rename.mod == g_slotEditModIdx && editCtx().kind == kEditUf1Soft_)
        previewUf1BankName_(g_uf1Rename.bank, g_uf1Rename.mod, g_uf1Rename.text.c_str());
}

void setModSet(int set)
{
    if (set >= 0 && set < uf8::bindings::kSoftKeyModifierSets) g_slotEditModIdx = set;
}

// ---- the UF8's matrix ----
SetMatrix setMatrix()
{
    using namespace uf8::bindings;
    SetMatrix v;
    const SoftPlace p = softPlace();
    if (p.kind != kEditSoftKey_ && p.kind != kEditBankCell_) return v;
    // Only on the UF8's tab; the line under it goes with the picked key.
    v.shown = deviceTab() == 0;
    v.sets  = modSets();
    v.copyKeyIsCmd = copyKeyIsCmd();
    v.head.push_back(kSetMatrixSetHead_);
    for (const char* name : kBankSbName_) v.head.push_back(name);
    for (int setNo = 1; setNo <= kSoftKeySetCount; ++setNo) {
        int sl = 0, sq = 0;
        if (!softKeySetToLayerQuick(setNo, sl, sq)) continue;
        SetRow row;
        row.number = setNo;
        row.name   = getSoftKeySetName(setNo);
        row.hint   = softKeySetLabel_(setNo);
        if (softKeySetMovable_(setNo)) row.drag = dragText(softKeySetLabel_(setNo));
        for (int c = 0; c < 6; ++c) {
            const SetMatrixCell_ cell = setMatrixCell_(setNo, sl, sq, c, p.mod, p.layer, p.quick, p.sub);
            SetCell out;
            out.text = cell.text;
            out.here = cell.here;
            out.drop = !cell.sslSet;
            if (cell.draggable) out.drag = dragText(bankCellLabel_(setNo, c, p.mod));
            row.cells.push_back(out);
        }
        v.rows.push_back(row);
    }
    // The field is there while the set it was opened on is the one shown.
    if (g_bankRename.l >= 0 && g_bankRename.mod == p.mod) {
        v.rename.on   = true;
        v.rename.set  = g_bankRename.set;
        v.rename.bank = g_bankRename.sb;
        v.rename.text = g_bankRename.text;
        v.rename.hint = kBankRenameHint_;
    }
    if (const char* notice = uf8MatrixDynNotice_(p.layer, p.quick, p.sub, p.mod)) v.notice = notice;
    return v;
}

void setSetName(int set, const std::string& name)
{
    if (set < 1 || set > uf8::bindings::kSoftKeySetCount) return;
    uf8::bindings::setSoftKeySetName(set, fieldText(name, kBankNameMaxBytes));
}

void pickBank(int set, int bank)
{
    int l = 0, q = 0;
    if (!uf8::bindings::softKeySetToLayerQuick(set, l, q) || bank < 0 || bank > 5) return;
    reasixty_engageSoftKeyBank(l, q, bank);
}

void beginBankRename(int set, int bank)
{
    int l = 0, q = 0;
    if (!uf8::bindings::softKeySetToLayerQuick(set, l, q) || bank < 0 || bank > 5) return;
    g_bankRename.l   = l;
    g_bankRename.q   = q;
    g_bankRename.sb  = bank;
    g_bankRename.mod = g_slotEditModIdx;
    g_bankRename.set = set;
    // The bank's OWN name: empty means unnamed.
    g_bankRename.text = uf8::bindings::getSubBankName(l, q, bank, g_slotEditModIdx);
}

void endBankRename(bool commit, const std::string& text)
{
    if (g_bankRename.l < 0) return;
    // Empty puts the default name back, which is also how you undo a name.
    if (commit && g_bankRename.mod == g_slotEditModIdx)
        uf8::bindings::setSubBankName(g_bankRename.l, g_bankRename.q, g_bankRename.sb, g_slotEditModIdx,
                                      fieldText(text, kBankNameMaxBytes));
    g_bankRename.l = g_bankRename.q = g_bankRename.sb = -1;
}

void dropBankOn(int fromSet, int fromBank, int toSet, int toBank, bool alt, bool cmd)
{
    using namespace uf8::bindings;
    int fl = 0, fq = 0, tl = 0, tq = 0;
    if (!softKeySetToLayerQuick(fromSet, fl, fq) || !softKeySetToLayerQuick(toSet, tl, tq)) return;
    if (fromBank < 0 || fromBank > 5 || toBank < 0 || toBank > 5) return;
    const SoftPlace p = softPlace();
    // What can be dragged, and where it can land, is the cell's own answer.
    if (!setMatrixCell_(fromSet, fl, fq, fromBank, p.mod, p.layer, p.quick, p.sub).draggable) return;
    if (setMatrixCell_(toSet, tl, tq, toBank, p.mod, p.layer, p.quick, p.sub).sslSet) return;
    dropBankAndEngage_(fl, fq, fromBank, tl, tq, toBank, p.mod, softKeyDropFor_(cmd, alt));
}

void dropSetOn(int fromSet, int toSet, bool alt, bool cmd)
{
    using namespace uf8::bindings;
    if (fromSet < 1 || fromSet > kSoftKeySetCount || toSet < 1 || toSet > kSoftKeySetCount) return;
    if (!softKeySetMovable_(fromSet) || !softKeySetMovable_(toSet)) return;
    dropSoftKeySet(fromSet, toSet, softKeyDropFor_(cmd, alt));
}

bool openBankMenu(int set, int bank)
{
    int l = 0, q = 0;
    if (!uf8::bindings::softKeySetToLayerQuick(set, l, q) || bank < 0 || bank > 5) return false;
    const SoftPlace p = softPlace();
    const bool filled = setMatrixCell_(set, l, q, bank, p.mod, p.layer, p.quick, p.sub).filled;
    // ⇨ THE RIGHT-CLICK ENGAGES THE CELL FIRST, so the bank you are working on
    // is the bank the surface is showing.
    reasixty_engageSoftKeyBank(l, q, bank);
    g_bankMenu.l      = l;
    g_bankMenu.q      = q;
    g_bankMenu.sb     = bank;
    g_bankMenu.set    = set;
    g_bankMenu.filled = filled;
    return true;
}

// ---- the UF1's matrix ----
void pickUf1Key(int bank, int slot)
{
    using namespace uf8::bindings;
    if (bank < 0 || bank >= kUf1SoftBankCount || slot < 0 || slot >= kUf1SoftBankSlots) return;
    uf1EditSetLiveBank_(uf1EditBankBase_() + bank);
    g_sel = static_cast<ButtonId>(static_cast<int>(ButtonId::Uf1DisplaySoft1) + slot);
}

void beginUf1BankRename(int bank)
{
    using namespace uf8::bindings;
    if (bank < 0 || bank >= kUf1SoftBankCount) return;
    const int b = uf1EditBankBase_() + bank;
    // The double-click ENGAGES the bank first, so the panel and the editor are
    // talking about the bank being typed into.
    uf1EditSetLiveBank_(b);
    g_uf1Rename.bank = b;
    g_uf1Rename.mod  = g_slotEditModIdx;
    // The bank's OWN name, not the display name: empty means unnamed.
    g_uf1Rename.text = getUf1SoftBankName(b, g_slotEditModIdx);
}

void typeUf1BankRename(const std::string& text)
{
    if (g_uf1Rename.bank < 0 || g_uf1Rename.mod != g_slotEditModIdx) return;
    g_uf1Rename.text = fieldText(text, kBankNameMaxBytes);
    previewUf1BankName_(g_uf1Rename.bank, g_uf1Rename.mod, g_uf1Rename.text.c_str());
}

void endUf1BankRename(bool commit, const std::string& text)
{
    if (g_uf1Rename.bank < 0) return;
    if (commit && g_uf1Rename.mod == g_slotEditModIdx)
        commitUf1BankName_(g_uf1Rename.bank, g_slotEditModIdx, fieldText(text, kBankNameMaxBytes).c_str());
    g_uf1Rename.bank = -1;
}

void dropUf1BankOn(int fromBank, int toBank, bool alt, bool cmd)
{
    using namespace uf8::bindings;
    if (fromBank < 0 || fromBank >= kUf1SoftBankCount || toBank < 0 || toBank >= kUf1SoftBankCount) return;
    const int from = uf1EditBankBase_() + fromBank, to = uf1EditBankBase_() + toBank;
    if (!uf1BankMenuFilled_(from, g_slotEditModIdx)) return;
    dropUf1BankAndEngage_(from, to, g_slotEditModIdx, softKeyDropFor_(cmd, alt));
}

void dropUf1KeyOn(int fromBank, int fromSlot, int toBank, int toSlot, bool alt, bool cmd)
{
    using namespace uf8::bindings;
    if (fromBank < 0 || fromBank >= kUf1SoftBankCount || toBank < 0 || toBank >= kUf1SoftBankCount) return;
    if (fromSlot < 0 || fromSlot >= kUf1SoftBankSlots || toSlot < 0 || toSlot >= kUf1SoftBankSlots) return;
    const int from = uf1EditBankBase_() + fromBank, to = uf1EditBankBase_() + toBank;
    const int mod  = g_slotEditModIdx;
    // A computed bank has no key to move and none to land on.
    const Uf1MatrixCell_ src = uf1MatrixCell_(from, fromSlot, mod);
    if (src.dynamic || !src.hasContent || uf1MatrixCell_(to, toSlot, mod).dynamic) return;
    if (dropUf1KeyAndEngage_(from, fromSlot, to, toSlot, mod, softKeyDropFor_(cmd, alt)))
        g_sel = static_cast<ButtonId>(static_cast<int>(ButtonId::Uf1DisplaySoft1) + toSlot);
}

bool openUf1BankMenu(int bank, int slot)
{
    using namespace uf8::bindings;
    if (bank < 0 || bank >= kUf1SoftBankCount || slot < -1 || slot >= kUf1SoftBankSlots) return false;
    const int b = uf1EditBankBase_() + bank;
    // ⇨ THE RIGHT-CLICK ENGAGES THE BANK FIRST; on a cell it picks the key too,
    // which keeps the editor below pointing at what was clicked.
    uf1EditSetLiveBank_(b);
    if (slot >= 0) g_sel = static_cast<ButtonId>(static_cast<int>(ButtonId::Uf1DisplaySoft1) + slot);
    g_uf1Menu.bank   = b;
    g_uf1Menu.mod    = g_slotEditModIdx;
    g_uf1Menu.filled = uf1BankMenuFilled_(b, g_slotEditModIdx);
    return true;
}

// ---- the menu of a bank ----
BankMenu bankMenu(int surface)
{
    using namespace uf8::bindings;
    BankMenu m;
    if (!menuValid(surface)) return m;
    const int mod = menuMod(surface);
    m.valid = true;
    m.title = menuHere(surface);
    DynamicBankKind cur = DynamicBankKind::None;
    if (surface == kBanksUf8) {
        m.canCopy = m.canClear = g_bankMenu.filled;
        m.pasteLabel        = bankPasteLabel_(bankClipboardLabel());
        m.canPaste          = bankClipboardFull();
        m.clipboardBothSets = bankClipboardHasShift();
        m.dynamicOffered    = bankOffersDynamic_(g_bankMenu.l, g_bankMenu.q, g_bankMenu.sb);
        cur = getSubBankDynamic(g_bankMenu.l, g_bankMenu.q, g_bankMenu.sb, mod);
        for (int i = 0; i < bankPresetCount(); ++i) {
            const SoftKeyBankPreset p = bankPresetAt(i);
            m.presets.push_back({p.name, bankPresetMenuLabel_(p.name, bankPresetSpills(i))});
        }
        for (int i = 0; i < factoryBankPresetCount(); ++i)
            m.factory.push_back(bankPresetMenuLabel_(bankFacDisplay_(factoryBankPresetAt(i).name), factoryBankSpills(i)));
        m.loadSetOffered = true;
    } else {
        m.canCopy = m.canClear = g_uf1Menu.filled;
        m.pasteLabel        = bankPasteLabel_(uf1BankClipboardLabel());
        m.canPaste          = uf1BankClipboardFull();
        m.clipboardBothSets = uf1BankClipboardHasShift();
        cur = getUf1SoftBankDynamic(g_uf1Menu.bank, mod);
        for (int i = 0; i < uf1BankPresetCount(); ++i) {
            const Uf1BankPreset p = uf1BankPresetAt(i);
            m.presets.push_back({p.name, bankPresetMenuLabel_(p.name, uf1BankPresetSpills(i))});
        }
        for (int i = 0; i < factoryUf1BankPresetCount(); ++i)
            m.factory.push_back(bankPresetMenuLabel_(factoryUf1BankPresetAt(i).name, factoryUf1BankSpills(i)));
    }
    m.kind = static_cast<int>(cur);
    if (m.dynamicOffered)
        for (const auto k : kBankMenuDynKinds_)
            if (dynKindOffered_(k, cur)) m.kinds.push_back({dynKindLabelForSet_(k, mod), static_cast<int>(k)});
    return m;
}

void menuRename(int surface)
{
    using namespace uf8::bindings;
    if (!menuValid(surface)) return;
    if (surface == kBanksUf8) {
        g_bankRename.l    = g_bankMenu.l;
        g_bankRename.q    = g_bankMenu.q;
        g_bankRename.sb   = g_bankMenu.sb;
        g_bankRename.set  = g_bankMenu.set;
        g_bankRename.mod  = g_slotEditModIdx;
        g_bankRename.text = getSubBankName(g_bankMenu.l, g_bankMenu.q, g_bankMenu.sb, g_slotEditModIdx);
    } else {
        g_uf1Rename.bank = g_uf1Menu.bank;
        g_uf1Rename.mod  = g_uf1Menu.mod;
        g_uf1Rename.text = getUf1SoftBankName(g_uf1Menu.bank, g_uf1Menu.mod);
    }
}

void menuCopy(int surface)
{
    using namespace uf8::bindings;
    if (!menuValid(surface)) return;
    if (surface == kBanksUf8) {
        if (g_bankMenu.filled) copyBankToClipboard(g_bankMenu.l, g_bankMenu.q, g_bankMenu.sb, menuMod(surface), menuHere(surface));
    } else if (g_uf1Menu.filled) {
        copyUf1BankToClipboard(g_uf1Menu.bank, g_uf1Menu.mod, menuHere(surface));
    }
}

void menuCut(int surface)
{
    if (!menuValid(surface)) return;
    if (surface == kBanksUf8) {
        if (g_bankMenu.filled) cutBank_(g_bankMenu.l, g_bankMenu.q, g_bankMenu.sb, menuMod(surface), menuHere(surface));
    } else if (g_uf1Menu.filled) {
        cutUf1Bank_(g_uf1Menu.bank, g_uf1Menu.mod, menuHere(surface));
    }
}

void menuPaste(int surface)
{
    using namespace uf8::bindings;
    if (!menuValid(surface)) return;
    if (surface == kBanksUf8) {
        if (bankClipboardFull()) pasteBankFromClipboard(g_bankMenu.l, g_bankMenu.q, g_bankMenu.sb, menuMod(surface));
    } else if (uf1BankClipboardFull()) {
        pasteUf1BankFromClipboard(g_uf1Menu.bank, g_uf1Menu.mod);
    }
}

void menuSetDynamic(int surface, int kind)
{
    using namespace uf8::bindings;
    if (!menuValid(surface)) return;
    const auto k   = static_cast<DynamicBankKind>(kind);
    const int  mod = menuMod(surface);
    if (!kindListed(kBankMenuDynKinds_, k)) return;
    if (surface == kBanksUf8) {
        if (!bankOffersDynamic_(g_bankMenu.l, g_bankMenu.q, g_bankMenu.sb)) return;
        if (!dynKindOffered_(k, getSubBankDynamic(g_bankMenu.l, g_bankMenu.q, g_bankMenu.sb, mod))) return;
        setSubBankDynamic(g_bankMenu.l, g_bankMenu.q, g_bankMenu.sb, mod, k);
    } else {
        if (!dynKindOffered_(k, getUf1SoftBankDynamic(g_uf1Menu.bank, mod))) return;
        setUf1SoftBankDynamic(g_uf1Menu.bank, mod, k);
    }
}

// ---- the dialogs ----
std::string menuClearText(int surface)
{
    return menuValid(surface) ? bankClearText_(menuHere(surface), surface == kBanksUf8 ? 8 : 4) : std::string();
}

void menuClear(int surface)
{
    using namespace uf8::bindings;
    if (!menuValid(surface)) return;
    if (surface == kBanksUf8) clearBank(g_bankMenu.l, g_bankMenu.q, g_bankMenu.sb, menuMod(surface), /*bothSets*/ false);
    else                      clearUf1Bank(g_uf1Menu.bank, g_uf1Menu.mod, /*bothSets*/ false);
}

std::string presetName(int surface, int preset)
{
    using namespace uf8::bindings;
    if (!presetOk(surface, preset)) return {};
    return surface == kBanksUf8 ? bankPresetAt(preset).name : uf1BankPresetAt(preset).name;
}

std::string presetRecallText(int surface, int preset)
{
    using namespace uf8::bindings;
    if (!presetOk(surface, preset)) return {};
    return surface == kBanksUf8
        ? bankPresetRecallText_(menuHere(surface), bankPresetAt(preset).name, bankPresetSpills(preset), 8)
        : bankPresetRecallText_(menuHere(surface), uf1BankPresetAt(preset).name, uf1BankPresetSpills(preset), 4);
}

void presetRecall(int surface, int preset)
{
    using namespace uf8::bindings;
    if (!presetOk(surface, preset)) return;
    if (surface == kBanksUf8) recallBankPreset(preset, g_bankMenu.l, g_bankMenu.q, g_bankMenu.sb, menuMod(surface));
    else                      recallUf1BankPreset(preset, g_uf1Menu.bank, g_uf1Menu.mod);
}

std::string presetDeleteText(int surface, int preset)
{
    return presetOk(surface, preset) ? bankPresetDeleteText_(presetName(surface, preset)) : std::string();
}

void presetDelete(int surface, int preset)
{
    if (!presetOk(surface, preset)) return;
    if (surface == kBanksUf8) uf8::bindings::deleteBankPreset(preset);
    else                      uf8::bindings::deleteUf1BankPreset(preset);
}

std::string factoryRecallText(int surface, int bank)
{
    using namespace uf8::bindings;
    if (!factoryOk(surface, bank)) return {};
    return surface == kBanksUf8
        ? uf8FactoryRecallText_(menuHere(surface), factoryBankPresetAt(bank).name, factoryBankSpills(bank))
        : uf1FactoryRecallText_(menuHere(surface), factoryUf1BankPresetAt(bank).name, factoryUf1BankSpills(bank));
}

void factoryRecall(int surface, int bank)
{
    using namespace uf8::bindings;
    if (!factoryOk(surface, bank)) return;
    if (surface == kBanksUf8) recallFactoryBankPreset(bank, g_bankMenu.l, g_bankMenu.q, g_bankMenu.sb, menuMod(surface));
    else                      recallFactoryUf1BankPreset(bank, g_uf1Menu.bank, g_uf1Menu.mod);
}

std::string factoryLoadSetText() { return menuValid(kBanksUf8) ? factoryLoadSetText_() : std::string(); }

void factoryLoadSet()
{
    if (!menuValid(kBanksUf8)) return;
    uf8::bindings::loadFactoryReaSixtySet(/*layer*/ 0, /*quick*/ 2, g_slotEditModIdx);
}

NameDialog presetSaveDialog(int surface, const std::string& name)
{
    using namespace uf8::bindings;
    NameDialog d;
    if (!menuValid(surface)) return d;
    const int mod = menuMod(surface);
    // Saving from Plain takes the Shift set along when it holds anything.
    const bool willTakeShift = (mod == 0)
        && (surface == kBanksUf8 ? subBankSetHasContent(g_bankMenu.l, g_bankMenu.q, g_bankMenu.sb, 1)
                                 : uf1BankSetHasContent(g_uf1Menu.bank, 1));
    d.heading = bankPresetSaveHeading_(menuHere(surface), willTakeShift, surface == kBanksUf8 ? 8 : 4);
    const std::string nm = trimmedName_(name.c_str());
    const PresetNameCheck_ check = bankPresetSaveCheck_(!nm.empty(), nm.empty() ? -1 : findPreset(surface, nm));
    d.tip     = check.tip;
    d.okLabel = check.okLabel;
    d.ok      = check.ok;
    return d;
}

void presetSave(int surface, const std::string& name)
{
    using namespace uf8::bindings;
    if (!menuValid(surface)) return;
    const std::string nm = trimmedName_(fieldText(name, kBankNameMaxBytes).c_str());
    if (nm.empty()) return;
    if (surface == kBanksUf8) saveBankPreset(nm, g_bankMenu.l, g_bankMenu.q, g_bankMenu.sb, menuMod(surface));
    else                      saveUf1BankPreset(nm, g_uf1Menu.bank, g_uf1Menu.mod);
}

NameDialog presetRenameDialog(int surface, int preset, const std::string& name)
{
    NameDialog d;
    if (!presetOk(surface, preset)) return d;
    const std::string nm = trimmedName_(name.c_str());
    const PresetNameCheck_ check = bankPresetRenameCheck_(!nm.empty(), nm.empty() ? -1 : findPreset(surface, nm), preset);
    d.tip     = check.tip;
    d.okLabel = check.okLabel;
    d.ok      = check.ok;
    return d;
}

void presetRename(int surface, int preset, const std::string& name)
{
    if (!presetOk(surface, preset)) return;
    const std::string nm = trimmedName_(fieldText(name, kBankNameMaxBytes).c_str());
    if (!bankPresetRenameCheck_(!nm.empty(), nm.empty() ? -1 : findPreset(surface, nm), preset).ok) return;
    if (surface == kBanksUf8) uf8::bindings::renameBankPreset(preset, nm);
    else                      uf8::bindings::renameUf1BankPreset(preset, nm);
}

// ---- a dynamic bank's settings ----
void setDynPageControl(int control)
{
    using namespace uf8::bindings;
    const SoftPlace p = softPlace();
    if (!uf8EditorOk(p) || control < 0 || control > 4) return;
    const DynamicBankKind cur = getSubBankDynamic(p.layer, p.quick, settingsBank(p), p.mod);
    if (!dynKindPages_(cur)) return;
    reasixty_setDynBankCtrl(static_cast<int>(cur), control);
}

void clearLeftoverSlots()
{
    const SoftPlace p = softPlace();
    if (!uf8EditorOk(p)) return;
    // The button is only there with the warning.
    if (dynShadowedKeys_(p.layer, p.quick, settingsBank(p), p.mod) <= 0) return;
    clearDynShadowedSlots_(p.layer, p.quick, settingsBank(p));
}

void setFxGesture(int gesture, int op)
{
    if (gesture < 0 || gesture > 4 || op < 0 || op > 8) return;
    reasixty_setFxBankOp(gesture, op);
}

void setGroupGesture(int gesture, int op)
{
    if (gesture < 0 || gesture > 4 || op < 0 || op > 2) return;
    reasixty_setPgBankOp(gesture, op);
}

void setTrackColour(int index, int rgb)
{
    if (index < 0 || index > 7) return;
    reasixty_setTrackBankColour(index, static_cast<uint32_t>(rgb) & 0xFFFFFFu);
}

void setTrackColourName(int index, const std::string& name)
{
    if (index < 0 || index > 7) return;
    reasixty_setTrackBankColourName(index, fieldText(name, kBankNameMaxBytes).c_str());
}

// ---- a soft-key ----
void setSoftKeyLabel(const SlotAddr& at, const std::string& text)
{
    editSoftKey(at, [&](uf8::bindings::Binding& bd, const SoftPlace& p) {
        // The UF1's key shows its name on the screen: an emptied one is filled
        // from the action at once.
        setSoftKeyLabel_(bd, p.mod, fieldText(text, kLabelMaxBytes).c_str(), /*autoWhenEmpty*/ at.store == 2);
        return true;
    });
}

void setSoftKeyBehavior(const SlotAddr& at, int behavior)
{
    using namespace uf8::bindings;
    if (behavior != 0 && behavior != 1) return;
    editSoftKey(at, [&](Binding& bd, const SoftPlace&) {
        if (!bindingOffersPressChoice_(bd) || behavior == static_cast<int>(pressModeOf(bd))) return false;
        setPressMode(bd, static_cast<PressMode>(behavior));
        return true;
    });
}

void clearSoftKey(const SlotAddr& at)
{
    editSoftKey(at, [&](uf8::bindings::Binding& bd, const SoftPlace&) {
        // The WHOLE key, not the set that is shown: label, behaviour, LED and
        // both modifier sets.
        bd = uf8::bindings::Binding{};
        return true;
    });
}

void setSoftKeyLedColor(const SlotAddr& at, bool active, int palette)
{
    editSoftKey(at, [&](uf8::bindings::Binding& bd, const SoftPlace& p) {
        SoftKeyLed_ led = softKeyLedShown_(bd, p.mod);
        if (!paletteInto(palette, active ? led.act : led.ina)) return false;
        storeSoftKeyLed_(bd, p.mod, led);
        return true;
    });
}

void setSoftKeyLedBrightness(const SlotAddr& at, bool active, int brightness)
{
    editSoftKey(at, [&](uf8::bindings::Binding& bd, const SoftPlace& p) {
        SoftKeyLed_ led = softKeyLedShown_(bd, p.mod);
        if (!brightnessInto(brightness, active ? led.actBri : led.inaBri)) return false;
        storeSoftKeyLed_(bd, p.mod, led);
        return true;
    });
}

void softKeyLedFollowKey(const SlotAddr& at)
{
    editSoftKey(at, [&](uf8::bindings::Binding& bd, const SoftPlace& p) {
        if (!softKeyLedIsOwn_(bd, p.mod)) return false;
        bd.shortPress[p.mod].led = uf8::bindings::LedOverride{};
        return true;
    });
}

void setSoftKeyLedShowWhenEmpty(const SlotAddr& at, bool on)
{
    if (at.store != 2) return;   // the UF1's editor only
    editSoftKey(at, [&](uf8::bindings::Binding& bd, const SoftPlace&) {
        if (bd.ledShowWhenEmpty == on) return false;
        bd.ledShowWhenEmpty = on;
        return true;
    });
}

// ---- the editor of a UF8 soft-key ----
SoftKeyEditor softKeyEditor()
{
    using namespace uf8::bindings;
    SoftKeyEditor e;
    const SoftPlace p = softPlace();
    if (p.kind != kEditSoftKey_) return e;
    e.control = toName(p.id);
    // No Quick is engaged: drawUserQuickSlotEditor_ draws nothing.
    if (!uf8EditorOk(p) || p.slot < 0 || p.slot >= kSlotsPerSubBank) return e;
    e.shown = true;

    const Uf8SlotSsl_ ssl = uf8SlotSsl_(p.layer, p.quick, p.sub, p.slot, p.mod);
    e.sslHeader = ssl.header;
    e.sslNote   = ssl.note ? ssl.note : "";
    e.endsAtSsl = ssl.ends;
    if (ssl.ends) return e;

    e.header = uf8SlotEditorHeader_(p.layer, p.quick, p.sub, p.slot);
    const Uf8SlotDyn_ dyn = uf8SlotDyn_(p.layer, p.quick, p.sub, p.mod);
    if (dyn.effective != DynamicBankKind::None) {
        e.dynamic  = true;
        e.dynTitle = dyn.title;
        for (int i = 0; i < dyn.noteCount; ++i) e.dynNotes.push_back(dyn.notes[i]);
        for (const auto k : kSlotEditorDynKinds_)
            if (dynKindOffered_(k, dyn.own)) e.dynKinds.push_back({dynKindLabelForSet_(k, p.mod), static_cast<int>(k)});
        e.dynKind       = static_cast<int>(dyn.own);
        e.dyn           = uf8DynSettings(p.layer, p.quick, p.sub, p.mod);
        e.endsAtDynamic = dyn.ends;
        if (dyn.ends) return e;
    }
    e.key = keyView(getUserQuickSlot(p.layer, p.quick, p.sub, p.slot), p);
    return e;
}

void setBankDynamic(int surface, int kind)
{
    using namespace uf8::bindings;
    const SoftPlace p = softPlace();
    const auto k = static_cast<DynamicBankKind>(kind);
    if (surface == kBanksUf8) {
        if (p.kind != kEditSoftKey_ || !uf8EditorOk(p)) return;
        // The slot editor has the list only over a bank that is dynamic.
        const Uf8SlotDyn_ dyn = uf8SlotDyn_(p.layer, p.quick, p.sub, p.mod);
        if (dyn.effective == DynamicBankKind::None) return;
        if (!kindListed(kSlotEditorDynKinds_, k) || !dynKindOffered_(k, dyn.own)) return;
        setSubBankDynamic(p.layer, p.quick, p.sub, p.mod, k);
    } else if (surface == kBanksUf1) {
        if (!uf1PlaceOk(p)) return;
        if (!kindListed(kBankMenuDynKinds_, k) || !dynKindOffered_(k, getUf1SoftBankDynamic(p.bank, p.mod))) return;
        setUf1SoftBankDynamic(p.bank, p.mod, k);
    }
}

// ---- the editor of a UF8 bank key ----
BankCellEditor bankCellEditor()
{
    using namespace uf8::bindings;
    BankCellEditor e;
    const SoftPlace p = softPlace();
    if (p.kind != kEditBankCell_) return e;
    e.control = toName(p.id);
    if (!uf8EditorOk(p)) return e;
    e.shown = true;
    const int sb = p.cell;

    const BankCellSsl_ ssl = bankCellSsl_(p.layer, p.quick, sb);
    e.sslHeader = ssl.header;
    e.sslNote   = ssl.note;
    e.header    = bankCellEditorHeader_(p.layer, p.quick, sb, p.mod);
    e.dyn       = uf8DynSettings(p.layer, p.quick, sb, p.mod);
    e.ledHeader = bankCellLedHeader_(p.layer, p.quick, sb);
    e.shiftSet  = p.mod != 0;
    const SubBankLed app = getSubBankLed(p.layer, p.quick, sb, p.mod);
    e.ledActive     = look(app.color, app.brightness);
    e.ledInactive   = look(app.inactiveColor, app.inactiveBrightness);
    e.followOffered = p.mod != 0 && app.isSet;
    e.palette       = ledPalette();
    return e;
}

namespace {
// The bank key's LED for the set that is edited, changed by `fn`.
template <class Fn>
void editBankLed(const std::string& control, Fn&& fn)
{
    using namespace uf8::bindings;
    const SoftPlace p = softPlace();
    if (p.kind != kEditBankCell_ || !uf8EditorOk(p) || control != toName(p.id)) return;
    SubBankLed app = getSubBankLed(p.layer, p.quick, p.cell, p.mod);
    if (fn(app)) setSubBankLed(p.layer, p.quick, p.cell, p.mod, app);
}
} // namespace

void setBankLedColor(const std::string& control, bool active, int palette)
{
    editBankLed(control, [&](uf8::bindings::SubBankLed& app) {
        return paletteInto(palette, active ? app.color : app.inactiveColor);
    });
}

void setBankLedBrightness(const std::string& control, bool active, int brightness)
{
    editBankLed(control, [&](uf8::bindings::SubBankLed& app) {
        return brightnessInto(brightness, active ? app.brightness : app.inactiveBrightness);
    });
}

void bankLedFollowPlain(const std::string& control)
{
    using namespace uf8::bindings;
    const SoftPlace p = softPlace();
    if (p.kind != kEditBankCell_ || !uf8EditorOk(p) || control != toName(p.id)) return;
    // The button is there on a set that has claimed its own.
    if (p.mod == 0 || !getSubBankLed(p.layer, p.quick, p.cell, p.mod).isSet) return;
    resetSubBankLed(p.layer, p.quick, p.cell, p.mod);
}

// ---- the editor of a UF1 display soft-key ----
Uf1Editor uf1Editor()
{
    using namespace uf8::bindings;
    Uf1Editor e;
    const SoftPlace p = softPlace();
    if (p.kind != kEditUf1Soft_) return e;
    e.control = toName(p.id);
    e.shown   = true;
    const int mod = p.mod;

    Uf1Matrix& m = e.matrix;
    m.sets         = modSets();
    m.copyKeyIsCmd = copyKeyIsCmd();
    for (int col = 0; col < kUf1SoftBankCount; ++col) {
        const int b = uf1EditBankBase_() + col;   // index into the store
        Uf1BankHead head;
        head.text = uf1BankHeaderText_(b, col, mod);
        // ⇨ THE HEADER IS THE BANK, SO IT IS WHAT YOU DRAG.
        if (uf1BankMenuFilled_(b, mod)) head.drag = dragText(uf1BankCellLabel_(b, mod));
        m.banks.push_back(head);
    }
    for (int s = 0; s < kUf1SoftBankSlots; ++s) {
        m.rowNames.push_back(uf1MatrixRowName_(s));
        std::vector<Uf1KeyCell> row;
        for (int col = 0; col < kUf1SoftBankCount; ++col) {
            const int b = uf1EditBankBase_() + col;
            const Uf1MatrixCell_ cell = uf1MatrixCell_(b, s, mod);
            Uf1KeyCell out;
            out.text = cell.text;
            out.here = (b == p.bank && s == p.slot);
            out.drop = !cell.dynamic;
            if (!cell.dynamic && cell.hasContent) out.drag = dragText(uf1KeyDragLabel_(b, s, mod));
            row.push_back(out);
        }
        m.rows.push_back(row);
    }
    if (g_uf1Rename.bank >= 0 && g_uf1Rename.mod == mod) {
        m.rename.on   = true;
        m.rename.bank = g_uf1Rename.bank - uf1EditBankBase_();
        m.rename.text = g_uf1Rename.text;
        // The hint is the name the bank already answers to, so an empty box
        // still says what the panel will show.
        m.rename.hint = uf1BankDisplayName_(g_uf1Rename.bank, mod);
    }
    if (const char* notice = uf1MatrixDynNotice_(p.bank, mod)) m.notice = notice;

    // What the SEVEN-SEGMENT field will make of the bank's name, where no UF1
    // is there to show it.
    if (!reasixty_uf1Connected()) {
        e.previewShown = true;
        unsigned char cells[10] = {0};
        reasixty_uf1Seg7Encode(uf1BankDisplayName_(p.bank, mod).c_str(), cells);
        for (const unsigned char c : cells) e.previewCells.push_back(c);
    }

    // This set's OWN kind: "Off" on a set means "take Plain's bank".
    const DynamicBankKind cur = getUf1SoftBankDynamic(p.bank, mod);
    for (const auto k : kBankMenuDynKinds_)
        if (dynKindOffered_(k, cur)) e.dynKinds.push_back({dynKindLabelForSet_(k, mod), static_cast<int>(k)});
    e.dynKind    = static_cast<int>(cur);
    e.dynPreview = uf1DynComboPreview_(cur, mod);
    if (cur == DynamicBankKind::Lanes)            e.dynTip = kLaneBankGestures_;
    if (cur == DynamicBankKind::DynaMountPresets) e.dynTip = kDynaPresetGestures_;
    kindSettings(e.dyn, cur, uf1BankGestureFlags_(p.bank, mod));

    e.keyShown = uf1KeyShown(p);
    if (e.keyShown) {
        e.header = uf1SlotEditorHeader_(p.bank, p.slot);
        e.key    = keyView(getUf1SoftBankSlot(p.bank, p.slot), p);
    }
    return e;
}

} // namespace bindweb
// ---- end of: for the web settings window: the soft-keys (webui/BindingsBackend_SoftKeys.h) ----


// ---- FX Learn -------------------------------------------------------------
// Phase 2.5d-A Step 3: Master-View + Editor-View.
//   3a Master-View — table of UserPluginMaps with CRUD.
//   3b Editor-View — slot list (canonical SSL 360 Link topology) on the
//      left, FX-param list on the right, click-to-listen + click-param
//      to bind. Drag-and-drop and vector schematic come in 3c.
// See: docs/plan-fx-learn-and-multi-instance.md §"Editor-View"
namespace {

// Inline form state for "+ New" / per-row error reporting. File-scope
// statics — same pattern as the bindings editor's transient buffers.
// The active plug-in when it has NO user map — shown as a banner on the FX-Learn
// page so the editor never silently pretends the map it is on is the one you are
// looking at. Empty = the active FX is mapped, or there is none.
std::string g_activeUnmappedFx;
// …and the instance it was found on, so creating its map can snapshot the live
// parameter list and point the cursor at it without going looking again.
MediaTrack* g_activeUnmappedTr    = nullptr;
int         g_activeUnmappedFxIdx = -1;
// Make a map for that plug-in and put the editor on it — the three answers the
// +New dialog asks for, derived instead of typed. Defined further down, where
// the snapshot and cursor helpers live.
bool mapActiveUnmappedFx_();
// Same plug-in, but it already has a FACTORY map. Kept apart so the banner can
// say which of the two it is instead of calling both "no map yet".
std::string g_activeFactoryFx;
char        g_newMatch[128]      = {};
char        g_newDisplay[16]     = {};   // up to 12 chars + NUL + slack
// Mode picker for the "+ New" popup. 1=CS-primary, 2=BC-primary,
// 3=UF8-only. Default 1 matches the old CS default. The UF8 checkbox is
// stored separately so toggling mode doesn't lose it.
int         g_newPrimaryMode     = 1;
bool        g_newUf8Mode         = false;
std::string g_newError;                  // transient inline error text
std::string g_pendingDeleteMatch;        // populated when the confirm popup is open
std::string g_lastSaveError;             // last persistence note, sticky until next save
// ⛔ THIS LINE IS NOT ALWAYS AN ERROR. Both render sites hardcoded red, so an
// "Exported to …" success was drawn in the failure colour and read as a crash
// (forum report 2026-08-17, item 4.8: "it seems like a code error"). The flag
// says which it is; it defaults to false, and every assignment below clears it
// explicitly so a stale success cannot tint a later failure green.
bool        g_lastSaveOk = false;

// ⛔ ONE NOTE, ONCE PER FRAME, AND IT GOES AWAY BY ITSELF.
// drawFxLearnEditor_ has THREE render sites for g_lastSaveError — under the
// header buttons, further down past the instance combo, and inside the
// no-map-selected branch — and at least two of them draw on the same frame. So
// one export produced two identical "Exported to …" lines, which reads like the
// file was written twice (forum report 2026-08-25). The sites are all in
// sensible places on their own; what was missing is that they are the same note.
// The frame guard lets the FIRST one that draws win and silences the rest, so
// neither site has to know about the others, and a fourth one added later is
// free. The 5 s expiry answers the second half of the same report: the string
// was "sticky until next save", so a success stood there for the rest of the
// session and started reading like current state.
constexpr double kSaveNoteSeconds = 5.0;
// The note as it stands right now: g_lastSaveError, emptied once its five
// seconds are over. Both settings windows ask here, so the clock is not a
// window's own.
static bool saveNoteCurrent_()
{
    if (g_lastSaveError.empty()) return false;
    static std::string s_shown;      // the text whose clock is running
    static std::chrono::steady_clock::time_point s_since;
    const auto now = std::chrono::steady_clock::now();
    if (g_lastSaveError != s_shown) { s_shown = g_lastSaveError; s_since = now; }
    if (std::chrono::duration<double>(now - s_since).count() > kSaveNoteSeconds) { g_lastSaveError.clear(); return false; }
    return true;
}

// ⛔ An exception that escapes an editor button KILLS REAPER. Frank 2026-08-14:
// "Fill: Replace" on a Pro-C UF1 mapping aborted the whole application. The crash
// report is useless on its own — the throw site is unwound away, so thread 0 shows
// only terminate/abort, and the only real evidence was register x22 holding the
// "CLNGC++" ABI marker, which at least proves it was a C++ exception rather than
// an NSException. macOS logged no reason.
//
// We run inside REAPER's run loop; the host has no handler for our exceptions and
// treats one as fatal. So the boundary between an editor action and the host is
// OUR job to seal. This wraps the action, keeps REAPER alive, and records what()
// where we can read it next time.
//
// Deliberately NOT wrapped around a whole ImGui frame: unwinding out of the middle
// of one leaves Begin/End unpaired, which is its own window-teardown class of bug
// (learnings #31). Only around plain action handlers, which nest nothing.
template <class F>
static void guardedEditorAction_(const char* what, F&& fn)
{
    auto note = [&](const std::string& msg) {
        g_lastSaveOk = false; g_lastSaveError = std::string("\"") + what + "\" failed: " + msg;
        if (FILE* f = std::fopen(uf8::logPath("rea_sixty.log").c_str(), "a")) {
            std::fprintf(f, "[fxlearn] EXCEPTION in %s: %s\n", what, msg.c_str());
            std::fflush(f);
            std::fclose(f);
        }
    };
    try                             { fn(); }
    catch (const std::exception& e) { note(e.what()); }
    catch (...)                     { note("unknown exception"); }
}

// Single-mapping sharing (.rea60map). The Share popup collects the metadata
// the exchange needs before writing the file; the import staging area holds a
// loaded map until the user resolves a name clash. Both follow the delete/mode
// pattern above — staged here, opened/closed at the outer scope so the popup
// ID-stack matches BeginPopupModal. See docs/mapping-exchange-plan.md.
char        g_shareVendor[128] = {0};
char        g_shareAuthor[128] = {0};
char        g_shareDesc[512]   = {0};
bool        g_shareCc0         = false;  // must be ticked to write the file
std::string g_shareError;
uf8::user_plugins::MapShare g_pendingImport;      // loaded, not yet applied

// In-app "Publish to exchange" — POST the same envelope the file Share writes
// to api.reasixty.com, using the device token from the Exchange tab. One
// upload in flight at a time.
uint64_t    g_uploadReq   = 0;
std::string g_uploadStatus;
int         g_uploadColor = 0;

// Cached list of installed FX populated lazily on first "+ New" open.
// REAPER's EnumInstalledFX walks the entire plugin catalog (can be
// 5000+ entries with FabFilter / Waves bundles), so we cache it for
// the session and only refresh on explicit "Reload" click.
struct InstalledFx {
    std::string name;   // human-readable, e.g. "VST3: SSL Native Channel Strip 2 (SSL)"
    std::string ident;  // identifier, e.g. "ssl_nativechannelstrip2.vst3"
};
std::vector<InstalledFx> g_installedFx;
char g_pickerFilter[64] = {};
int  g_pickerSelectedIdx = -1;   // index into g_installedFx (filtered or full)

// Vendor grouping for the "+New" picker, mirroring the main FX-Learn map
// dropdown (vendors alphabetical, plug-ins alphabetical within each vendor).
// Built once per load/reload of g_installedFx — NOT per render — because
// the catalog can be thousands of entries and vendor extraction is linear.
std::vector<std::string> g_pickerDevOrder;                       // sorted vendors
std::unordered_map<std::string, std::vector<size_t>> g_pickerBuckets; // vendor -> indices into g_installedFx

// Best-effort developer/vendor lookup for the FX-Learn master list.
// Returns the vendor parsed from the trailing "(Vendor)" of either the
// map's match string (which the user often pastes already including
// "(Vendor)") or, failing that, the first installed FX whose name
// contains the match. Empty when no parens vendor can be inferred.
//
// Subtleties (Frank 2026-05-24 — SSL Delta showed up under "Other"):
//   * VST3 names often carry a TRAILING channel-format parens after the
//     vendor, e.g. "SSL Delta Control 16 (SSL) (mono)". The previous
//     rfind(" (") implementation returned "mono". We now strip
//     channel-format trailers (mono / stereo / Nch / N.M) and retry.
//   * Vendors themselves can contain parens, e.g. "Universal Audio
//     (UADx)". Naïve rfind would clip the closing paren and return
//     "UADx)". We balance-match the outer parens by counting depth
//     from the right so nested vendor parens come through intact.
// Parse the vendor from the trailing "(Vendor)" of a plug-in name, skipping the
// channel-format trailer REAPER appends to VST3 names ("… (SSL) (mono)" → "SSL").
// Balance-matches nested parens from the right so a vendor that itself contains
// parens ("Universal Audio (UADx)") survives. Empty when there is no parens
// vendor (AU "Vendor: Name" and JSFX are the server's job, from original_name).
std::string tailVendorOf_(std::string name)
{
    // Channel-format markers REAPER appends after the vendor on VST3 names:
    // "mono" / "stereo" / "quad" plus the "Nch" / "N.M" family (5.1, 7.1, 8ch…).
    auto isChannelMarker = [](const std::string& s) {
        if (s == "mono" || s == "stereo" || s == "quad") return true;
        bool hasDigit = false;
        for (char c : s) {
            if (std::isdigit(static_cast<unsigned char>(c))) { hasDigit = true; continue; }
            if (c == '.' || c == 'c' || c == 'h') continue;
            return false;
        }
        return hasDigit;
    };
    // Walk parens from the right with depth balancing. Skip a trailing channel-
    // format parens and retry on the remainder. Up to 4 tries (defensive —
    // REAPER never tacks on more than one format marker).
    for (int tries = 0; tries < 4; ++tries) {
        const auto end = name.rfind(')');
        if (end == std::string::npos) break;
        int depth = 1;
        ptrdiff_t i = static_cast<ptrdiff_t>(end) - 1;
        while (i >= 0) {
            if      (name[i] == ')') ++depth;
            else if (name[i] == '(') { if (--depth == 0) break; }
            --i;
        }
        if (i < 1 || name[i - 1] != ' ') break;
        const size_t open = static_cast<size_t>(i);
        std::string content = name.substr(open + 1, end - open - 1);
        if (isChannelMarker(content)) {
            name.resize(open - 1);   // strip " (marker)" suffix
            continue;
        }
        return content;
    }
    return {};
}

std::string fxlMasterDeveloperFor_(const std::string& match)
{
    if (match.empty()) return {};

    auto extractTailVendor = [](const std::string& name) { return tailVendorOf_(name); };

    // 1) Try the match string itself — many user maps were captured
    //    with the trailing "(Vendor)" already baked in (the picker
    //    auto-fills from the REAPER FX name, which often includes it).
    if (auto v = extractTailVendor(match); !v.empty()) return v;

    // 2) Otherwise look up the first installed FX whose displayed name
    //    contains the match substring and extract from there.
    if (g_installedFx.empty()) return {};
    for (const auto& fx : g_installedFx) {
        if (fx.name.find(match) == std::string::npos) continue;
        return extractTailVendor(fx.name);
    }
    return {};
}

// Bucket g_installedFx by vendor for the "+New" picker. Same scheme as the
// main FX-Learn map dropdown: vendor parsed from the trailing "(Vendor)" of
// the FX name (empty → "Other"), vendors sorted alphabetically, plug-ins
// sorted alphabetically by display name within each vendor.
void rebuildPickerBuckets_()
{
    g_pickerDevOrder.clear();
    g_pickerBuckets.clear();
    for (size_t i = 0; i < g_installedFx.size(); ++i) {
        std::string dev = fxlMasterDeveloperFor_(g_installedFx[i].name);
        if (dev.empty()) dev = "Other";
        auto it = g_pickerBuckets.find(dev);
        if (it == g_pickerBuckets.end()) {
            g_pickerDevOrder.push_back(dev);
            it = g_pickerBuckets.emplace(dev, std::vector<size_t>{}).first;
        }
        it->second.push_back(i);
    }
    std::sort(g_pickerDevOrder.begin(), g_pickerDevOrder.end());
    for (auto& kv : g_pickerBuckets) {
        std::sort(kv.second.begin(), kv.second.end(),
            [](size_t a, size_t b) {
                return g_installedFx[a].name < g_installedFx[b].name;
            });
    }
}

void loadInstalledFx_()
{
    g_installedFx.clear();
    int idx = 0;
    const char* name = nullptr;
    const char* ident = nullptr;
    while (EnumInstalledFX(idx, &name, &ident)) {
        InstalledFx e;
        if (name)  e.name  = name;
        if (ident) e.ident = ident;
        if (!e.name.empty()) g_installedFx.push_back(std::move(e));
        ++idx;
        // Defensive cap so a bug in EnumInstalledFX can't lock us up.
        if (idx > 20000) break;
    }
    rebuildPickerBuckets_();
}

// Clean match root from a full FX name: strips the "VSTn: " / "AU: "
// prefix and the trailing vendor " (...)" parens, then trims. Result is a
// stable substring that matches every instance of the plug-in regardless of
// wrapper (e.g. "VST3: Pro-Q 4 (FabFilter)" → "Pro-Q 4"). Used to pre-fill
// the Quick-Learn match field and as the skip-list key.
std::string deriveMatchRoot_(const std::string& fxName)
{
    std::string s = fxName;
    auto colon = s.find(": ");
    if (colon != std::string::npos && colon < 8) s = s.substr(colon + 2);
    auto paren = s.rfind(" (");
    if (paren != std::string::npos) s = s.substr(0, paren);
    while (!s.empty() && s.front() == ' ') s.erase(s.begin());
    while (!s.empty() && s.back()  == ' ') s.pop_back();
    return s;
}

// Heuristic: build a displayShort from a full FX name. Same cleaning as
// deriveMatchRoot_, then takes the first 12 chars (UF8 / UC1 colour-bar
// zone width, HW-confirmed 2026-08-12 — hudShortLabel_ already used 12).
std::string deriveShortLabel_(const std::string& fxName)
{
    std::string s = deriveMatchRoot_(fxName);
    if (s.size() > 12) s.resize(12);
    return s;
}

// Editor-View state. `g_editingMatch` is the current map's `match`
// substring; empty = master-view. `g_listeningLinkIdx == -1` means no
// slot is awaiting a param bind. Param-list filter is sticky between
// renders so the search query survives a tab switch.
std::string g_editingMatch;
int         g_listeningLinkIdx = -1;
// EXT FUNCS listen (22.09.): the slot 0..9 waiting for a wiggle, -1 = none.
// EXT FUNCS have no link index, so they cannot share g_listeningLinkIdx.
int         g_listeningExt = -1;
char        g_paramFilter[64]  = {};
// FX-Learn modifier-layer being EDITED in the schematic (uf8::FxLayer:
// 0=Normal, 1=Option, 2=Control). Driven by the modifier tab-bar above the
// schematic. All the per-slot mutators/readers below operate on this layer of
// the slot, so binding a param while the Option tab is active writes the
// Option overlay, not the Normal mapping. Independent of the runtime active
// layer (which follows the held keyboard modifier).
int         g_fxLearnEditLayer = 0;

// The SlotLayer of `s` for the layer currently being edited.
inline uf8::SlotLayer& editLayerRef_(uf8::UserLinkSlot& s) {
    return uf8::fxLayerOf(s, g_fxLearnEditLayer);
}
inline const uf8::SlotLayer& editLayerRef_(const uf8::UserLinkSlot& s) {
    return uf8::fxLayerOf(s, g_fxLearnEditLayer);
}

// Curve-editor popup target abstraction. The per-slot / per-binding
// context menus build a CurveEditorTarget and call openCurveEditor_();
// the next frame the editor sees `requestOpen` and starts driving the
// popup off `active`. The popup lives inside the long-lived Settings
// ctx (BeginPopupModal) — standalone Begin() windows are broken for
// keyboard input in this ReaImGui build.
//
// A target is identified by `idSuffix` (used for ImGui IDs so the modal
// reseats correctly when re-opened against a different binding) and
// provides callbacks to read the current KnobTravel snapshot + to
// persist each of the four fields. Sensitivity may be disabled (faders
// use absolute position, sensitivity would just compress throw); we
// hide the slider when `supportsSensitivity` is false.
struct CurveEditorTarget {
    std::string idSuffix;        // ImGui ID disambiguator
    std::string titleSuffix;     // shown in popup title bar
    bool        supportsSensitivity = true;
    std::function<bool(uf8::KnobTravel&)> read;
    std::function<void(float)>            setRangeMin;
    std::function<void(float)>            setRangeMax;
    std::function<void(float)>            setSensitivity;
    std::function<void(std::vector<std::pair<float, float>>)>
                                          setCurvePoints;
    // Predicate: should Log/Exp presets be generated as bipolar
    // (mirrored around 0.5)? Read at button-click time so a polarity
    // change in the parent context menu takes effect immediately.
    // Default (unset) treated as unipolar.
    std::function<bool()> isBipolar;
    // Stepped-param probe — populated by curveTargetForSlot_ /
    // curveTargetForUf8VPot_ when the resolved param has a non-zero
    // pStep. Returns true if stepped (and writes pStep + numSteps);
    // false otherwise. Drives the popup UI swap (curve hidden, label
    // change). Optional — unset = treat as continuous.
    std::function<bool(double& pStep, int& numSteps)> fetchSteppedInfo;
    bool valid() const { return static_cast<bool>(read); }
};
CurveEditorTarget g_curveEditorTarget{};

// (GR-meter picker uses an inline combo dropdown; no listening flag.)

// Click-and-turn state: when a slot is in listening mode we poll
// REAPER's GetLastTouchedFX every frame so wiggling the actual
// plugin-GUI control binds the touched param to the listening slot.
// We snapshot the current GetLastTouchedFX value at the moment the
// listen begins (or jumps to the next slot) so a stale prior touch
// doesn't auto-bind on entry.
int g_listeningPrevIdx     = -1;
int g_lastTouchedTr        = -2;   // -2 = uninitialised; -1 = no last touch
int g_lastTouchedFx        = -1;
int g_lastTouchedParam     = -1;

// AutoLearn Preview per-row wiggle. g_alListenRow = the g_autoLearnSlots
// index whose "Learn" button is armed (-1 = none). Same GetLastTouchedFX
// mechanism as the editor listen above, but it writes into the PREVIEW row
// (vst3Param / paramName / confidence=User / accepted) rather than the
// catalog — Apply still commits everything. Baseline snapshotted on arm.
int g_alListenRow          = -1;
// Which preview table the armed Learn button belongs to (0 = SSL slots,
// 1 = UF8 Strips, 2 = UF8 V-Pots). g_alListenRow indexes that table.
enum { kAlTblSlot = 0, kAlTblStrip = 1, kAlTblVpot = 2 };
int g_alListenKind         = kAlTblSlot;
int g_alPrevTr             = -2;
int g_alPrevFx             = -1;
int g_alPrevParam          = -1;
// Plugin-selector key — "trackIdx:fxIdx" of the FX instance whose param
// list the editor reads from. -1 trackIdx = master. Empty string = pick
// first match (auto). Cleared whenever the editing map changes so the
// selector doesn't outlive its scope.
std::string g_fxSelectorKey;
std::string g_fxSelectorScope;   // editing match for which the key is valid

std::vector<uf8::autolearn::Suggestion>    g_autoLearnSlots;
std::vector<uf8::autolearn::Uf8Suggestion> g_autoLearnUf8;
std::vector<uf8::autolearn::Uf8StripSuggestion> g_autoLearnUf8Strips;

bool g_autoLearnSetupPending     = false;   // armed by "Create + AutoLearn"
int  g_autoLearnSetupPrimary     = 1;   // 1=CS, 2=BC, 3=UF8-only
bool g_autoLearnSetupVpots       = true;
bool g_autoLearnSetupParamFaders = false;  // generic params → 8 faders;
                                           // defaults on when V-Pots is off

// Combined mode label for the new domain structure: shows CS / BC / UF8 /
// CS+UF8 / BC+UF8 depending on which surfaces the map drives.
const char* modeLabel_(uf8::Domain d, bool uf8Mode)
{
    if (d == uf8::Domain::ChannelStrip) return uf8Mode ? "CS+UF8" : "CS";
    if (d == uf8::Domain::BusComp)      return uf8Mode ? "BC+UF8" : "BC";
    return uf8Mode ? "UF8" : "—";
}

// ⇨ MARKS, DOES NOT WRITE. Every editor change came through here and wrote the
// whole catalog — a step ticked, a slider dragged, once per frame while the
// mouse moved. The write is deferred to the timer now (saveFlush), which does
// it once the edits stop; reasixty_flushCatalogSave() below is the one that
// reports what happened.
void persistAndReport_()
{
    uf8::user_plugins::saveSoon();
}

// Called from the timer. Writes when the edits have been quiet, and carries the
// outcome into the same two globals the pane already shows.
void flushCatalogSave_(bool force)
{
    using uf8::user_plugins::SaveResult;
    if (!uf8::user_plugins::savePending()) return;
    const auto res = uf8::user_plugins::saveFlush(force);
    if (uf8::user_plugins::savePending()) return;   // nothing written yet
    g_lastSaveOk = true; g_lastSaveError.clear();
    switch (res) {
        case SaveResult::Ok:        g_lastSaveOk = true; break;
        case SaveResult::IoError:   g_lastSaveOk = false; g_lastSaveError = "Save failed: could not write user_plugins.json (see "
                                                      + uf8::logPath("rea_sixty.log") + ")."; break;
    }
}

// ---- Editor helpers --------------------------------------------------------

// Pick the canonical slot topology for a domain. The SSL 360 Link CS map
// has the broadest CS slot coverage (input/EQ/dyn/output incl. ext::*
// extension slots); the SSL 360 Link Bus Compressor map covers BC.
// Falling back to the first map of that domain keeps the editor
// renderable even if the Link maps are renamed in future.
const uf8::PluginMap* canonicalTopology_(uf8::Domain d)
{
    const uf8::PluginMap* fallback = nullptr;
    for (const auto& m : uf8::allPluginMaps()) {
        if (m.domain != d) continue;
        if (!fallback) fallback = &m;
        if (d == uf8::Domain::ChannelStrip &&
            std::strcmp(m.displayShort, "Link") == 0) return &m;
        if (d == uf8::Domain::BusComp &&
            std::strcmp(m.displayShort, "L-BC") == 0) return &m;
    }
    return fallback;
}

// All FX instances (across all tracks + master) whose name contains the
// user map's match substring. The plugin-selector dropdown lets the user
// pick which one the editor reads its param list from; the schematic +
// param list bind to whichever instance the user picks. Returns the
// instances in the order they're discovered (master first, then tracks
// 1..N), so the auto-pick (g_fxSelectorKey empty) maps to the same
// instance findEditingFx_ used to return pre-selector.
struct EditingFx { MediaTrack* tr = nullptr; int fxIdx = -1; bool ok = false; };

struct EditingFxInstance {
    MediaTrack* tr;
    int         trIdx;     // -1 = master
    int         fxIdx;
    std::string label;     // human-readable for the combo
    std::string key;       // "trIdx:fxIdx" for the selector
};

static const UserPluginMap* userMapAdopting_(MediaTrack* tr, int fx,
                                            std::string* keyOut = nullptr);
// ⛔ "Is this FX instance the plug-in of the map named `match`?" By plug-in key,
// never a substring of its name (Frank 2026-12-09): the instance's own map
// (after any older map took its key) must be that map.
static bool fxIsMapNamed_(MediaTrack* tr, int fx, const std::string& match)
{
    if (!tr || fx < 0 || match.empty()) return false;
    const UserPluginMap* um = userMapAdopting_(tr, fx, nullptr);
    return um && um->match == match;
}

std::vector<EditingFxInstance> findEditingFxAll_(const std::string& match)
{
    std::vector<EditingFxInstance> out;
    if (match.empty()) return out;
    char buf[512];

    auto scan = [&](MediaTrack* tr, int trIdx) {
        if (!tr) return;
        const int n = TrackFX_GetCount(tr);
        for (int i = 0; i < n; ++i) {
            if (!uf8::fxIdentityName(tr, i, buf, sizeof(buf))) continue;
            if (!fxIsMapNamed_(tr, i, match)) continue;
            if (const std::string rn = reasixty_fxUserRename(tr, i); !rn.empty())
                snprintf(buf, sizeof(buf), "%s", rn.c_str());
            // Track name (best-effort; empty for unnamed tracks).
            char trName[128] = {};
            if (trIdx >= 0) {
                GetTrackName(tr, trName, sizeof(trName));
            }
            char lbl[700];
            if (trIdx < 0) {
                snprintf(lbl, sizeof(lbl),
                    "Master / FX %d  '%s'", i + 1, buf);
            } else if (trName[0]) {
                snprintf(lbl, sizeof(lbl),
                    "Track %d '%s' / FX %d  '%s'",
                    trIdx + 1, trName, i + 1, buf);
            } else {
                snprintf(lbl, sizeof(lbl),
                    "Track %d / FX %d  '%s'",
                    trIdx + 1, i + 1, buf);
            }
            char keybuf[32];
            snprintf(keybuf, sizeof(keybuf), "%d:%d", trIdx, i);
            out.push_back({ tr, trIdx, i, std::string(lbl), std::string(keybuf) });
        }
    };

    scan(GetMasterTrack(nullptr), -1);
    const int trackCount = CountTracks(nullptr);
    for (int t = 0; t < trackCount; ++t) scan(GetTrack(nullptr, t), t);
    return out;
}

// Resolve the user's selector choice (or auto-pick) to an EditingFx.
EditingFx pickEditingFx_(const std::vector<EditingFxInstance>& list)
{
    if (list.empty()) return {};
    if (!g_fxSelectorKey.empty()) {
        for (const auto& e : list) {
            if (e.key == g_fxSelectorKey) return { e.tr, e.fxIdx, true };
        }
    }
    // Auto-pick = first hit (master before tracks; preserves pre-selector
    // behaviour when nothing's been selected explicitly).
    return { list[0].tr, list[0].fxIdx, true };
}

// Find the existing vst3Param (if any) bound to `linkIdx` for the map
// currently being edited. Returns -1 when not yet mapped.
int mappedVst3For_(int linkIdx)
{
    for (const auto& m : uf8::user_plugins::get().maps) {
        if (m.match != g_editingMatch) continue;
        for (const auto& s : m.slots) {
            if (s.linkIdx == linkIdx) return editLayerRef_(s).vst3Param;
        }
        break;
    }
    return -1;
}

// vst3Param bound to `linkIdx` on the NORMAL layer specifically (regardless of
// the layer being edited). Used by the schematic to show the inherited mapping
// as a ghost when an Option/Control tab is active but that control has no
// overlay of its own.
int mappedVst3Normal_(int linkIdx)
{
    for (const auto& m : uf8::user_plugins::get().maps) {
        if (m.match != g_editingMatch) continue;
        for (const auto& s : m.slots) {
            if (s.linkIdx == linkIdx) return s.vst3Param;   // base == Normal
        }
        break;
    }
    return -1;
}

// "Push cycle → + Add step" picker state. Only one context popup is open at
// a time, so a single set of globals suffices; reset when the active button
// (linkIdx) changes. g_fxlAddParam is the chosen plugin param (-1 = none
// yet); g_fxlAddNorm the value for non-stepped params; g_fxlAddFilter the
// param-list search text.
int   g_fxlAddLinkIdx = -1;
int   g_fxlAddParam   = -1;
float g_fxlAddNorm    = 0.5f;
char  g_fxlAddFilter[64] = {};

// Drag one UC1 control's layer onto another (forum list 2026-12-14, #22),
// across the modifier layers too: the two layers swap whole (param, invert,
// label, travel, push cycle), an empty target is a move, `copy` keeps the
// source. The caller only offers knob onto knob and button onto button.
void dropUc1Layer_(int linkFrom, int layerFrom, int linkTo, int layerTo, bool copy)
{
    if (g_editingMatch.empty() || linkFrom < 0 || linkTo < 0) return;
    if (linkFrom == linkTo && layerFrom == layerTo) return;
    auto cat = uf8::user_plugins::get();   // copy
    for (auto& m : cat.maps) {
        if (m.match != g_editingMatch) continue;
        auto slotFor = [&](int li) -> uf8::UserLinkSlot& {
            for (auto& s : m.slots) if (s.linkIdx == li) return s;
            uf8::UserLinkSlot ns{};
            ns.linkIdx = li;
            m.slots.push_back(ns);
            return m.slots.back();
        };
        slotFor(linkFrom);                 // create both first: push_back moves
        slotFor(linkTo);
        uf8::SlotLayer& a = uf8::fxLayerOf(slotFor(linkFrom), layerFrom);
        uf8::SlotLayer& b = uf8::fxLayerOf(slotFor(linkTo), layerTo);
        if (copy) b = a;
        else      std::swap(a, b);
        uf8::user_plugins::upsert(m);
        persistAndReport_();
        break;
    }
}

void bindSlot_(int linkIdx, int vst3Param)
{
    // ⇨ THE FIRST ASSIGNMENT MAKES THE MAP, like the first touch does in the
    // Learn-HUD — but only when the editor is on no map at all. With one open
    // it would hijack the map the user is working on, which the HUD cannot do
    // because it only ever shows the plug-in in front of you (Frank 2026-09-16).
    if (g_editingMatch.empty() && !g_activeUnmappedFx.empty())
        mapActiveUnmappedFx_();
    if (g_editingMatch.empty() || linkIdx < 0 || vst3Param < 0) return;

    auto cat = uf8::user_plugins::get();   // copy
    bool changed = false;
    for (auto& m : cat.maps) {
        if (m.match != g_editingMatch) continue;
        bool replaced = false;
        for (auto& s : m.slots) {
            if (s.linkIdx == linkIdx) {
                uf8::SlotLayer& lay = editLayerRef_(s);
                // Binding to a different param invalidates a custom label
                // (it named the old param) — clear it so the display falls
                // back to the new param's name and the editor field matches.
                if (lay.vst3Param != vst3Param && !lay.customLabel.empty()) {
                    lay.customLabel.clear();
                }
                lay.vst3Param = vst3Param;
                // Same fresh-learn reset the HUD does (hudLearnBindMatch_):
                // a re-learn hands back a plain continuous binding, invert
                // off and no step-cycle (Frank 2026-06-23). The two paths
                // learn the same control; they may not disagree about what
                // learning means.
                lay.inverted  = false;
                lay.pushSteps.clear();
                replaced = true;
                break;
            }
        }
        if (!replaced) {
            uf8::UserLinkSlot s{};
            s.linkIdx   = linkIdx;
            // Write the param into whichever layer is being edited (the base
            // is the Normal layer). editLayerRef_ resolves that.
            uf8::SlotLayer& lay = editLayerRef_(s);
            lay.vst3Param = vst3Param;
            lay.inverted  = false;
            m.slots.push_back(s);
        }
        uf8::user_plugins::upsert(m);
        changed = true;
        break;
    }
    if (changed) persistAndReport_();
}

// Bind / clear / re-offset the GR-meter VST3 param on the editing map.
// Independent of regular slot bindings — the metering struct is its own
// field on UserPluginMap. All three persist via upsert + persistAndReport_.
void bindGrMeter_(int vst3Param)
{
    if (g_editingMatch.empty() || vst3Param < 0) return;
    auto cat = uf8::user_plugins::get();
    for (auto& m : cat.maps) {
        if (m.match != g_editingMatch) continue;
        m.metering.grVst3Param = vst3Param;
        uf8::user_plugins::upsert(m);
        persistAndReport_();
        break;
    }
}

void clearGrMeter_()
{
    if (g_editingMatch.empty()) return;
    auto cat = uf8::user_plugins::get();
    for (auto& m : cat.maps) {
        if (m.match != g_editingMatch) continue;
        if (m.metering.grVst3Param < 0) return;   // nothing to clear
        m.metering.grVst3Param = -1;
        uf8::user_plugins::upsert(m);
        persistAndReport_();
        break;
    }
}

void setGrOffset_(double offsetDb)
{
    if (g_editingMatch.empty()) return;
    auto cat = uf8::user_plugins::get();
    for (auto& m : cat.maps) {
        if (m.match != g_editingMatch) continue;
        if (m.metering.grOffsetDb == offsetDb) return;  // no-op
        m.metering.grOffsetDb = offsetDb;
        uf8::user_plugins::upsert(m);
        persistAndReport_();
        break;
    }
}

// Per-breakpoint GR calibration mutators (v5 schema). `which` selects
// the table: 0 = BC VU motor (6 points at 0/4/8/12/16/20 dB),
// 1 = DYN GR LEDs + UF8 GR row (5 points at 3/6/10/14/20 dB).
// `idx` is the index inside that table. Absolute set (not delta) —
// the field feeds the final value after its own +/-/typing.
// Clamped to ±20 dB hard cap so a misclick can't dial the meter off
// scale (full hardware range is 20 dB; ±20 is enough headroom for
// any practical correction).
// Capture one calibration point from the live reading (v18). `rawDb` is what
// the plug-in is reporting right now, after offset and |abs| — the exact number
// the renderer is about to correct. The tick is what the user says the plug-in
// is SHOWING, so the pair reads "when it reports rawDb, display the tick".
//
// This exists because typing could not express that pair. The columns correct
// the reading AT the tick, so on a plug-in whose needle and host reading
// disagree the correction landed at a dB value the user was never looking at,
// and the number they had to type was a fraction of the error (Frank
// 2026-09-09: needle at 4, reported 2.2, +4.10 typed to move it 1.8).
void captureGrCal_(int which, int idx, double rawDb)
{
    if (g_editingMatch.empty()) return;
    const int n = (which == 0) ? 6 : 5;
    if (idx < 0 || idx >= n) return;
    if (rawDb < 0.0) rawDb = 0.0;
    const double tick = (which == 0) ? uf8::kBcVuBpDb[idx] : uf8::kLedsBpDb[idx];
    auto cat = uf8::user_plugins::get();
    for (auto& m : cat.maps) {
        if (m.match != g_editingMatch) continue;
        double* off = (which == 0) ? m.metering.grBcVuCalDb : m.metering.grLedsCalDb;
        double* raw = (which == 0) ? m.metering.grBcVuRawDb : m.metering.grLedsRawDb;
        raw[idx] = rawDb;
        // The offsets are DERIVED from the captured pairs (grResolveCalibration)
        // the moment any capture exists, so the stored ones would be dead
        // numbers that still show up in the file. Clear them on the first
        // capture: measuring replaces whatever was typed, which is also the
        // only thing that can be meant once the typing fields are gone.
        for (int i = 0; i < n; ++i) off[i] = 0.0;
        (void)tick;
        uf8::user_plugins::upsert(m);
        persistAndReport_();
        break;
    }
}

// Drop a captured point back to "at the tick", offset included. Clearing the
// pair rather than only the offset is the point: a stale capture with a zero
// offset still moves the curve.
void clearGrCapture_(int which, int idx)
{
    if (g_editingMatch.empty()) return;
    const int n = (which == 0) ? 6 : 5;
    if (idx < 0 || idx >= n) return;
    auto cat = uf8::user_plugins::get();
    for (auto& m : cat.maps) {
        if (m.match != g_editingMatch) continue;
        double* off = (which == 0) ? m.metering.grBcVuCalDb : m.metering.grLedsCalDb;
        double* raw = (which == 0) ? m.metering.grBcVuRawDb : m.metering.grLedsRawDb;
        if (raw[idx] < 0.0 && off[idx] == 0.0) return;
        raw[idx] = -1.0;
        off[idx] = 0.0;
        uf8::user_plugins::upsert(m);
        persistAndReport_();
        break;
    }
}

void resetGrCal_(int which)
{
    if (g_editingMatch.empty()) return;
    auto cat = uf8::user_plugins::get();
    for (auto& m : cat.maps) {
        if (m.match != g_editingMatch) continue;
        const int n = (which == 0) ? 6 : 5;
        double* arr = (which == 0) ? m.metering.grBcVuCalDb
                                    : m.metering.grLedsCalDb;
        double* raw = (which == 0) ? m.metering.grBcVuRawDb
                                    : m.metering.grLedsRawDb;
        bool dirty = false;
        for (int i = 0; i < n; ++i) {
            if (arr[i] != 0.0) { arr[i] = 0.0; dirty = true; }
            if (raw[i] >= 0.0) { raw[i] = -1.0; dirty = true; }
        }
        if (!dirty) return;
        uf8::user_plugins::upsert(m);
        persistAndReport_();
        break;
    }
}

// Set one UC1 EXT FUNCS slot on the currently-edited user map (CS mode).
// `name` is the user label, `vst3Param` the assigned param (-1 = clear).
// Persists immediately; no-op when nothing changed. Mirrors setGrCal_'s
// catalog-copy → upsert pattern so it's safe to call from inside the
// fxl_slots child (upsert replaces the map in place — no realloc).
void setExtFunc_(int slot, const std::string& name, int vst3Param)
{
    if (g_editingMatch.empty()) return;
    if (slot < 0 || slot >= uf8::kUserExtFuncsCount) return;
    auto cat = uf8::user_plugins::get();
    for (auto& m : cat.maps) {
        if (m.match != g_editingMatch) continue;
        auto& e = m.extFuncs[slot];
        if (e.name == name && e.vst3Param == vst3Param) return;
        e.name      = name;
        e.vst3Param = vst3Param;
        uf8::user_plugins::upsert(m);
        persistAndReport_();
        break;
    }
}

// Snapshot every VST3 param on `fx` into the user map identified by
// `match` so subsequent edits can render the param list / V-Pot picker /
// GR-meter picker even when no live instance is loaded. Overwrites any
// previous snapshot. Persists immediately.
// REAPER appends a fixed block of MIDI-learn params to every VST3's
// parameter list — "MIDI CC 0|0" … "MIDI CC 0|127", "MIDI Pitch",
// "MIDI Program", "MIDI Channel Pressure", etc. They're never real
// plug-in controls; skip them so they can't poison AutoLearn matching
// (e.g. an "Input" param stealing a slot) and don't clutter the
// param-picker dropdown. (Frank 2026-05-29.)
inline bool isReaperMidiParam_(const char* name)
{
    return name && std::strncmp(name, "MIDI ", 5) == 0;
}

// A parameter REAPER can automate (VST3 kCanAutomate). `param.N.automatable`
// via GetNamedConfigParm returns "1"/"0"; older REAPER (< v7.62) doesn't know
// the key, in which case we assume automatable rather than over-filter.
inline bool isParamAutomatable_(MediaTrack* tr, int fx, int p)
{
    char key[40], buf[16] = {0};
    snprintf(key, sizeof(key), "param.%d.automatable", p);
    if (TrackFX_GetNamedConfigParm(tr, fx, key, buf, sizeof(buf)))
        return buf[0] != '0';
    return true;
}

// REAPER's own wrapper params (:bypass, :wet, :delta) have colon-prefixed
// idents; the plug-in's real params return a numeric ident. Not the plug-in's
// function, so they don't count toward parameter coverage.
inline bool isWrapperParam_(MediaTrack* tr, int fx, int p)
{
    char id[64] = {0};
    if (TrackFX_GetParamIdent(tr, fx, p, id, sizeof(id))) return id[0] == ':';
    return false;
}

// Count a plug-in's FUNCTIONAL parameters — the denominator for parameter
// coverage. Walks all params, excluding MIDI-learn junk, non-automatable and
// wrapper params. Runs against the live FX at snapshot time.
inline int countFunctionalParams_(MediaTrack* tr, int fx)
{
    const int n = TrackFX_GetNumParams(tr, fx);
    char name[256];
    int functional = 0;
    for (int p = 0; p < n; ++p) {
        name[0] = 0;
        TrackFX_GetParamName(tr, fx, p, name, sizeof(name));
        if (isReaperMidiParam_(name)) continue;
        if (isWrapperParam_(tr, fx, p)) continue;
        if (!isParamAutomatable_(tr, fx, p)) continue;
        ++functional;
    }
    return functional;
}

// ⛔ ONE PLAN FOR BOTH PANELS. Which passes AutoLearn runs was written out
// twice — the FX-Learn page seeded its Setup modal from the map, the Learn-HUD
// decided from the tab — and the two drifted apart twice in one day: a mapped
// UF8 map got the UC1 channel-strip pass in the HUD, and before that the HUD
// copied the page's rule and proposed UF8 faders while you stood on the Channel
// Strip tab. One function, one place to change, both panels reading it.
//
// `tab`: -1 = the FX-Learn page (it has no tabs, the map's own domain rules),
// 0 = Channel Strip, 1 = Bus Comp, 2 = UF8, 3 = UF1.
// A plug-in that is still a blank sheet (no map, no snapshot) has no domain to
// read, so there the TAB is the statement of intent — and the UF8 passes stay
// out of it, because a UF8 layout needs a map that says it wants one.
struct AutoLearnPlan {
    uf8::Domain slotDom     = uf8::Domain::None;  // None = no UC1 slot pass
    bool        vpotBanks   = false;              // UF8 V-Pot bank pass
    bool        chStrips    = false;              // CH<N> fader / cut / solo pass
    bool        paramFaders = false;              // generic params → faders
};

AutoLearnPlan autoLearnPlan_(const UserPluginMap* m, int tab)
{
    AutoLearnPlan pl;
    const bool virginPlugin = (!m || m->paramSnapshot.empty());
    if (virginPlugin) {
        // ⛔ AND THE TAB DECIDES HERE TOO, all four of them. This read the tab
        // for Bus Comp and handed back the UC1 channel strip for everything
        // else, so an unmapped plug-in proposed UC1 slots on the UF8 tab and
        // kept the V-Pot pass switched off: Frank's Delta 16, whose map he had
        // just deleted, showed the same "Pan 1 → Pan" list on both tabs and
        // changing tab changed nothing (2026-09-16). The old note said a UF8
        // layout needs a map that says it wants one, and standing on the UF8
        // tab IS that statement — applying a row creates the map, which is the
        // same bootstrap the CS tab has had since 2026-09-03.
        if (tab == 2 || tab == 3) {
            pl.slotDom     = uf8::Domain::None;
            pl.vpotBanks   = (tab == 2);
            pl.chStrips    = (tab == 2);
            pl.paramFaders = false;      // never pre-ticked — see below
            return pl;
        }
        pl.slotDom = (tab == 1) ? uf8::Domain::BusComp : uf8::Domain::ChannelStrip;
        return pl;                       // UC1 slots only — see above
    }
    if (tab < 0) {
        // The page: the map says what it is. No tabs here, so the CH<N> pass
        // has nothing to contradict and selects itself — on a channel matrix it
        // is the layout, on anything else it comes back empty.
        pl.slotDom     = m->domain;
        pl.vpotBanks   = m->uf8Mode;
        pl.chStrips    = true;
        // ⛔ NEVER PRE-TICKED. This read `!m->uf8Mode`, so the ABSENCE of a UF8
        // layer switched it on: a Channel Strip map that had deliberately never
        // been given one opened the dialog already offering to put every param
        // onto the faders — building exactly the layer the map does not have,
        // out of the same params the UC1 pass proposes one line above. My first
        // correction only moved the tick to UF8-only maps. Frank 2026-09-18:
        // take the default tick out, full stop. It is an extra pass over the
        // whole plug-in; whoever wants it can say so, and nobody has to notice a
        // box that was ticked for them.
        pl.paramFaders = false;
        return pl;
    }
    // The HUD: the tab you are standing on is the statement of intent.
    const bool deviceTab = (tab == 2 || tab == 3);
    pl.slotDom     = deviceTab ? uf8::Domain::None : m->domain;
    pl.vpotBanks   = (tab == 2);
    pl.chStrips    = (tab == 2);
    pl.paramFaders = false;              // never pre-ticked, as above
    return pl;
}

// ⛔ ONE SOURCE FOR BOTH PANELS. AutoLearn is offered in two places, and they
// fed the matcher different parameter lists: the FX-Learn page always handed it
// the map's paramSnapshot, the Learn-HUD read the LIVE instance whenever the
// snapshot was missing. A snapshot can be older than the plug-in in front of
// you — an imported Exchange map carries the author's, which on Frank's Delta 16
// ends at 112 parameters where the installed build has 132 — so the page could
// not see Trim 1-16 at all while the HUD proposed it (Frank 2026-09-16: "die
// müssen exakt gleich mappen").
// The live instance is the truth when there is one; the snapshot is what keeps
// the editor usable with nothing loaded. Same filters the HUD used: REAPER's
// MIDI-learn tail and the wrapper params are not the plug-in's own controls.
const std::vector<UserParamInfo>& autoLearnSource_(
    const UserPluginMap* m, const EditingFx& fx,
    std::vector<UserParamInfo>& storage)
{
    static const std::vector<UserParamInfo> kEmpty;
    storage.clear();
    if (fx.ok && fx.tr && fx.fxIdx >= 0) {
        const int np = TrackFX_GetNumParams(fx.tr, fx.fxIdx);
        char pn[256];
        for (int i = 0; i < np; ++i) {
            pn[0] = 0;
            if (!TrackFX_GetParamName(fx.tr, fx.fxIdx, i, pn, sizeof(pn))) continue;
            if (isReaperMidiParam_(pn)) continue;
            if (isWrapperParam_(fx.tr, fx.fxIdx, i)) continue;
            UserParamInfo pi{};
            pi.vst3Param = i;
            pi.name      = pn;
            double mn = 0, mx = 1, def = 0;
            TrackFX_GetParamEx(fx.tr, fx.fxIdx, i, &mn, &mx, &def);
            const double range = mx - mn;
            pi.defaultNorm = (range > 1e-9) ? (def - mn) / range : 0.5;
            // ⛔ NOT `small` / `large`: MSVC's rpcndr.h defines `small` as char,
            // so those names compile here and fail on Windows with "type 'char'
            // unexpected" (CI, 2026-09-16 — same family as the min/max macro
            // trap). The snapshot writer next door already spells them out.
            double step = 0, smallStep = 0, largeStep = 0;
            bool isToggle = false;
            TrackFX_GetParameterStepSizes(fx.tr, fx.fxIdx, i,
                                          &step, &smallStep, &largeStep,
                                          &isToggle);
            pi.wasEnum = isToggle || step >= 0.5;
            storage.push_back(std::move(pi));
        }
        if (!storage.empty()) return storage;
    }
    return m ? m->paramSnapshot : kEmpty;
}

void snapshotParamsFor_(const std::string& match, const EditingFx& fx)
{
    if (match.empty() || !fx.ok) return;
    auto cat = uf8::user_plugins::get();
    for (auto& m : cat.maps) {
        if (m.match != match) continue;
        const int n = TrackFX_GetNumParams(fx.tr, fx.fxIdx);
        m.paramSnapshot.clear();
        m.paramSnapshot.reserve(static_cast<size_t>(n));
        char name[256];
        for (int p = 0; p < n; ++p) {
            uf8::UserParamInfo pi{};
            pi.vst3Param = p;
            if (TrackFX_GetParamName(fx.tr, fx.fxIdx, p, name, sizeof(name)))
                pi.name = name;
            // Drop REAPER's injected MIDI-learn params (vst3Param index
            // is preserved on the real controls, so this only trims the
            // noise tail).
            if (isReaperMidiParam_(pi.name.c_str())) continue;
            double mn = 0, mx = 1, def = 0;
            TrackFX_GetParamEx(fx.tr, fx.fxIdx, p, &mn, &mx, &def);
            const double range = mx - mn;
            pi.defaultNorm = (range > 1e-9) ? (def - mn) / range : 0.5;
            double step = 0, smallStep = 0, largeStep = 0;
            bool isToggle = false;
            TrackFX_GetParameterStepSizes(fx.tr, fx.fxIdx, p,
                &step, &smallStep, &largeStep, &isToggle);
            pi.wasEnum = isToggle || step >= 0.5;
            m.paramSnapshot.push_back(std::move(pi));
        }
        m.functionalParamCount = countFunctionalParams_(fx.tr, fx.fxIdx);
        m.snapshotTakenAt = static_cast<int64_t>(std::time(nullptr));
        uf8::user_plugins::upsert(m);
        persistAndReport_();
        break;
    }
}

// Resolve a param name. Prefer live FX (always current), fall back to the
// persisted snapshot when no instance is loaded. Returns false if neither
// source has a name for this index.
bool paramNameFor_(const UserPluginMap& map, const EditingFx& fx,
                   int p, char* out, int outSize)
{
    if (outSize <= 0) return false;
    out[0] = '\0';
    if (fx.ok) {
        return TrackFX_GetParamName(fx.tr, fx.fxIdx, p, out, outSize);
    }
    // ⛔ THE SNAPSHOT PATH IS INDEXED, BECAUSE THE CALLER IS A LOOP. The
    // FX-Learn parameter list calls this once per parameter on every frame, and
    // a linear scan per call makes that quadratic: six hundred parameters is
    // 360,000 comparisons per frame, which is what "FX Learn is slow on a
    // Pro-Q" turned out to be while editing from a stored snapshot. Built once
    // per map and rebuilt when the catalog changes.
    {
        static std::string s_forMatch;
        static int         s_forGen = -1;
        static std::unordered_map<int, std::string> s_idx;
        const int gen = user_plugins::generation();
        if (s_forMatch != map.match || s_forGen != gen) {
            s_forMatch = map.match;
            s_forGen   = gen;
            s_idx.clear();
            s_idx.reserve(map.paramSnapshot.size());
            for (const auto& pi : map.paramSnapshot)
                s_idx.emplace(pi.vst3Param, pi.name);
        }
        const auto it = s_idx.find(p);
        if (it == s_idx.end()) return false;
        std::strncpy(out, it->second.c_str(), outSize - 1);
        out[outSize - 1] = '\0';
        return true;
    }
}

// ⇨ ALL THE NAMES AT ONCE, FOR THE LISTS THAT DRAW ALL OF THEM. The parameter
// list and the GR picker ask for every parameter on every frame; on a live
// six-hundred-parameter plug-in that is six hundred REAPER calls per frame just
// to fill a list whose contents change when the plug-in does. Cached per
// (track, FX, count, map, catalog generation), and re-read every two seconds so
// a plug-in that renames its parameters under us still catches up.
static const std::vector<std::string>&
paramNamesFor_(const UserPluginMap& map, const EditingFx& fx, int pcount)
{
    static MediaTrack* s_tr = nullptr;
    static int         s_fx = -1, s_pc = -1, s_gen = -1;
    static std::string s_match;
    static int64_t     s_at = 0;
    static std::vector<std::string> s_names;
    // ⚠ The catalog generation belongs in the key ONLY on the snapshot path.
    // A live plug-in's parameter names have nothing to do with our catalog, and
    // keying on the generation there meant every push-cycle tick — which saves
    // the catalog and bumps it — threw away six hundred names and read them
    // again. That was the hitch left after a radio button (Frank 2026-09-04).
    const int     gen = fx.ok ? -1 : user_plugins::generation();
    const int64_t now = static_cast<int64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count());
    if (s_tr == (fx.ok ? fx.tr : nullptr) && s_fx == (fx.ok ? fx.fxIdx : -1)
        && s_pc == pcount && s_gen == gen && s_match == map.match
        && (now - s_at) < 2000)
        return s_names;
    s_tr = fx.ok ? fx.tr : nullptr; s_fx = fx.ok ? fx.fxIdx : -1;
    s_pc = pcount; s_gen = gen; s_match = map.match; s_at = now;
    s_names.assign(static_cast<size_t>(pcount < 0 ? 0 : pcount), std::string());
    char nm[128];
    for (int p = 0; p < pcount; ++p) {
        nm[0] = 0;
        paramNameFor_(map, fx, p, nm, sizeof(nm));
        s_names[static_cast<size_t>(p)] = nm;
    }
    return s_names;
}


// ⇨ AN AUTOLEARN PROPOSAL CARRIES MORE THAN A PARAMETER NUMBER. Two things the
// two apply paths used to leave on the floor, both of them visible the moment
// you touch the surface (Frank 2026-09-16, comparing his own Delta 16 map with
// the proposal):
//   · A two-state parameter wants Toggle, so a PUSH flips it. Written as Value,
//     MixA and MixB sat on a pot that can only be hard left or hard right and
//     the push did nothing. The type comes from the snapshot's wasEnum, which is
//     REAPER's own answer (isToggle, or a step of half the range or more).
//   · A V-Pot bank in a matrix map IS a stem — "Pan", "MixA" — and the top
//     soft-key that selects it can say so instead of showing nothing. The stem
//     is the parameter name without its channel number.
// Never overwrites: a mode the user already chose and a bank name already typed
// both stand. Main-thread only, like every catalog mutation here.
// The fader half of the same job. ⛔ THE CHANNEL NUMBER IS THE HALF THAT
// MATTERS. This label used to be cut with substr(0, 7), so every strip of a
// sixteen-channel map read "Volume" and nothing told you which one you were
// holding (Frank 2026-09-16: "strips heissen auf allen autolearned strips nur
// Volume ohne nummer" and "UF8 hat 8 characters, wieso geht der auf 7
// runter?"). The scribble is kUf8ScribbleChars = 8 wide, and SmartAbbrev is
// what the surface uses everywhere else: it drops separators and vowels and
// keeps the digits, so "Volume 12" arrives as a name that still names a
// channel. Never overwrites a label the user typed.
void applyAutoLearnFaderSlot_(UserPluginMap& m, int fb, int st, int param)
{
    auto& sb = m.uf8.strips[fb][st];
    sb.faderVst3Param = param;
    if (!sb.faderLabel.empty()) return;
    for (const auto& e : m.paramSnapshot) {
        if (e.vst3Param != param) continue;
        sb.faderLabel = abbreviateTrackName_(
            e.name, static_cast<int>(uf8::kUf8ScribbleChars),
            TNM_SmartAbbrev, /*foldLatin1*/ false);
        return;
    }
}

void applyAutoLearnVpotSlot_(UserPluginMap& m, int fb, int vb, int st, int param)
{
    auto& bs = m.uf8.banks.banks[fb][vb][st];
    bs.vst3Param = param;

    const UserParamInfo* pi = nullptr;
    for (const auto& e : m.paramSnapshot)
        if (e.vst3Param == param) { pi = &e; break; }
    if (!pi) return;

    // The slot's own name. The page wrote it and the HUD did not, so the same
    // proposal produced two different maps depending on which panel you applied
    // it from (audit 2026-09-16).
    if (bs.label.empty()) bs.label = pi->name;

    if (pi->wasEnum && bs.vpotMode == uf8::VPotMode::Value)
        bs.vpotMode = uf8::VPotMode::Toggle;

    if (vb >= 0 && vb < kUserUf8VpotBankCount
        && m.uf8.topSoftKeyLeds[vb].label.empty()) {
        std::string stem = pi->name;
        while (!stem.empty()
               && std::isdigit(static_cast<unsigned char>(stem.back())))
            stem.pop_back();
        while (!stem.empty()
               && (stem.back() == ' ' || stem.back() == '_' || stem.back() == '-'))
            stem.pop_back();
        if (!stem.empty()) m.uf8.topSoftKeyLeds[vb].label = stem;
    }
}

int paramCountFor_(const UserPluginMap& map, const EditingFx& fx)
{
    if (fx.ok) return TrackFX_GetNumParams(fx.tr, fx.fxIdx);
    return static_cast<int>(map.paramSnapshot.size());
}

// Remove a slot binding from the editing map. When a modifier layer is being
// edited, this clears only that layer's overlay (resetting it to default), and
// erases the whole slot only if nothing — neither the Normal mapping nor any
// other overlay — remains. On the Normal layer it removes the entire slot, as
// before (which also drops any overlays — clearing the base mapping retires
// the control entirely).
void unbindSlot_(int linkIdx)
{
    if (g_editingMatch.empty() || linkIdx < 0) return;
    auto cat = uf8::user_plugins::get();
    for (auto& m : cat.maps) {
        if (m.match != g_editingMatch) continue;
        bool changed = false;
        if (g_fxLearnEditLayer != uf8::FxLayer::Normal) {
            for (auto& s : m.slots) {
                if (s.linkIdx != linkIdx) continue;
                editLayerRef_(s) = uf8::SlotLayer{};   // reset this overlay
                changed = true;
                break;
            }
            // Drop the slot if it now carries no mapping on any layer.
            auto before = m.slots.size();
            m.slots.erase(
                std::remove_if(m.slots.begin(), m.slots.end(),
                    [&](const uf8::UserLinkSlot& s) {
                        return s.linkIdx == linkIdx
                            && !uf8::fxLayerMapped(s)
                            && !uf8::hasAnyModLayer(s);
                    }),
                m.slots.end());
            if (m.slots.size() != before) changed = true;
        } else {
            auto before = m.slots.size();
            m.slots.erase(
                std::remove_if(m.slots.begin(), m.slots.end(),
                    [&](const uf8::UserLinkSlot& s) { return s.linkIdx == linkIdx; }),
                m.slots.end());
            if (m.slots.size() != before) changed = true;
        }
        if (changed) {
            uf8::user_plugins::upsert(m);
            persistAndReport_();
        }
        break;
    }
}

bool linkIdxOnUc1Face_(uf8::Domain d, int linkIdx);   // after kUc1Controls

// Move listening to the next still-unmapped slot in topology order, or
// clear when nothing else needs binding. Used after a click-bind to
// support quick mass mapping without an extra click per slot.
// ⛔ ONLY ONTO SLOTS WITH A CONTROL ON THE UC1 FACE. It walked the whole SSL 360
// Link topology, so after the last knob it kept listening on Out Trim, Quick 1,
// Quick 2 … — slots with no control anywhere (Quick 1-6 are wrapper-only). And
// the listen binds every change of REAPER's last-touched param, including the
// ones our own surfaces cause: turning HF Gain / HF Freq on the UF1 while
// recording the video bound them to Out Trim, Quick 1 and Quick 2 on Frank's
// bx 9000 J (22.09.). An off-face slot is still learnable by clicking it.
void autoAdvanceListening_(const uf8::PluginMap& topo)
{
    if (g_listeningLinkIdx < 0) return;
    bool past = false;
    for (const auto& s : topo.slots) {
        if (!past) {
            if (s.linkIdx == g_listeningLinkIdx) past = true;
            continue;
        }
        if (!linkIdxOnUc1Face_(topo.domain, s.linkIdx)) continue;
        if (mappedVst3For_(s.linkIdx) < 0) {
            g_listeningLinkIdx = s.linkIdx;
            return;
        }
    }
    g_listeningLinkIdx = -1;
}

// Set or clear the display label for a UC1 slot. Names the PARAMETER, not just
// this control (v13) — the same name then shows on the UF8 and the UF1. The
// slot's own customLabel is cleared so it can't shadow the shared one.
// ⛔ ON A MODIFIER LAYER TOO. This used to keep an Option/Control name
// slot-local, on the grounds that the overlay is a different BINDING of the same
// control — but it is still the same PARAMETER, and the Learn-HUD's rename never
// drew that distinction, so the two panels disagreed about how far a rename
// reaches. Frank 2026-09-16, extending his rule of the same morning: a parameter
// is called the same thing everywhere.
void setCustomLabel_(int linkIdx, const std::string& label)
{
    if (g_editingMatch.empty() || linkIdx < 0) return;
    auto cat = uf8::user_plugins::get();
    for (auto& m : cat.maps) {
        if (m.match != g_editingMatch) continue;
        for (auto& s : m.slots) {
            if (s.linkIdx == linkIdx) {
                uf8::SlotLayer& lay = editLayerRef_(s);
                if (lay.vst3Param >= 0) {
                    uf8::user_plugins::setParamLabel(m, lay.vst3Param, label);
                    lay.customLabel.clear();
                } else {
                    // Macro-only slot: no parameter to name, so the label has
                    // nowhere to live but the slot.
                    lay.customLabel = label;
                }
                uf8::user_plugins::upsert(m);
                persistAndReport_();
                return;
            }
        }
        break;
    }
}

// UC1 POL button: per-plugin "use REAPER track polarity (B_PHASE)" flag.
// Default true = current behaviour; false = POL drives its FX-Learned param.
bool getUseTrackPolarity_()
{
    if (g_editingMatch.empty()) return true;
    for (const auto& m : uf8::user_plugins::get().maps)
        if (m.match == g_editingMatch) return m.useReaperTrackPolarity;
    return true;
}
void setUseTrackPolarity_(bool v)
{
    if (g_editingMatch.empty()) return;
    auto cat = uf8::user_plugins::get();
    for (auto& m : cat.maps) {
        if (m.match != g_editingMatch) continue;
        if (m.useReaperTrackPolarity == v) return;
        m.useReaperTrackPolarity = v;
        uf8::user_plugins::upsert(m);
        persistAndReport_();
        return;
    }
}

// Toggle the inverted-flag on a mapped slot.
void toggleInverted_(int linkIdx)
{
    if (g_editingMatch.empty() || linkIdx < 0) return;
    auto cat = uf8::user_plugins::get();
    for (auto& m : cat.maps) {
        if (m.match != g_editingMatch) continue;
        for (auto& s : m.slots) {
            if (s.linkIdx == linkIdx) {
                uf8::SlotLayer& lay = editLayerRef_(s);
                lay.inverted = !lay.inverted;
                uf8::user_plugins::upsert(m);
                persistAndReport_();
                return;
            }
        }
        break;
    }
}

// Knob-travel mutators. All four share the same find-slot-and-write
// pattern as setCustomLabel_ / toggleInverted_ above. Persist on every
// change so the user's edits survive an unexpected close — same UX
// contract as the label editor. The mutator runs against the layer being
// edited (Normal/Option/Control), so curves are per-layer.
template <class Mut>
void mutateSlot_(int linkIdx, Mut&& mut)
{
    if (g_editingMatch.empty() || linkIdx < 0) return;
    auto cat = uf8::user_plugins::get();
    for (auto& m : cat.maps) {
        if (m.match != g_editingMatch) continue;
        for (auto& s : m.slots) {
            if (s.linkIdx == linkIdx) {
                mut(editLayerRef_(s));
                uf8::user_plugins::upsert(m);
                persistAndReport_();
                return;
            }
        }
        break;
    }
}

void setSlotRangeMin_(int linkIdx, float v)
{
    if (v < 0.0f) v = 0.0f; else if (v > 1.0f) v = 1.0f;
    mutateSlot_(linkIdx, [v](uf8::SlotLayer& s) {
        s.rangeMin = v;
        if (s.rangeMax < v) s.rangeMax = v;
    });
}

void setSlotRangeMax_(int linkIdx, float v)
{
    if (v < 0.0f) v = 0.0f; else if (v > 1.0f) v = 1.0f;
    mutateSlot_(linkIdx, [v](uf8::SlotLayer& s) {
        s.rangeMax = v;
        if (s.rangeMin > v) s.rangeMin = v;
    });
}

void setSlotSensitivity_(int linkIdx, float v)
{
    if (v < 0.01f) v = 0.01f; else if (v > 4.0f) v = 4.0f;
    mutateSlot_(linkIdx, [v](uf8::SlotLayer& s) {
        s.sensitivity = v;
    });
}

void setSlotCurvePoints_(int linkIdx,
                         std::vector<std::pair<float, float>> pts)
{
    mutateSlot_(linkIdx,
        [pts = std::move(pts)](uf8::SlotLayer& s) {
            s.curvePoints = pts;
        });
}

// Polarity (Unipolar/Bipolar) — same semantic as UF8 V-Pot polarity but
// stored on UserLinkSlot. Drives the curve-editor Log/Exp preset shape;
// UC1 LED ring has no bipolar mode so it stays L→R on the hardware.
void setSlotPolarity_(int linkIdx, uf8::VPotPolarity p)
{
    mutateSlot_(linkIdx, [p](uf8::SlotLayer& s) {
        s.polarity = p;
    });
}

uf8::VPotPolarity getSlotPolarity_(int linkIdx)
{
    if (g_editingMatch.empty() || linkIdx < 0)
        return uf8::VPotPolarity::Unipolar;
    for (const auto& m : uf8::user_plugins::get().maps) {
        if (m.match != g_editingMatch) continue;
        for (const auto& s : m.slots) {
            if (s.linkIdx == linkIdx) return editLayerRef_(s).polarity;
        }
        break;
    }
    return uf8::VPotPolarity::Unipolar;
}

// Push-reset target. UC1 has no push; stored for symmetry with the UF8
// V-Pot menu + so a UF8 V-Pot mirroring this slot can pick the value
// up downstream.
void setSlotDefaultNorm_(int linkIdx, double v)
{
    if (v < 0.0) v = 0.0; else if (v > 1.0) v = 1.0;
    mutateSlot_(linkIdx, [v](uf8::SlotLayer& s) {
        s.defaultNorm = v;
    });
}

// ---- Per-button push-cycle steps -----------------------------------------
//
// A button's push-cycle is an ordered list of (param, value) steps. Empty +
// a bound param = the shipped auto-cycle-all-options behaviour; a non-empty
// list overrides it with a curated subset of one param's options OR a
// multi-param macro. See UserLinkSlot::pushSteps + the UC1Surface runtime.

// Current push-cycle for a slot (empty when the slot has none / doesn't
// exist). Returns a copy for safe rendering.
std::vector<uf8::PushStep> slotPushSteps_(int linkIdx)
{
    if (g_editingMatch.empty() || linkIdx < 0) return {};
    for (const auto& m : uf8::user_plugins::get().maps) {
        if (m.match != g_editingMatch) continue;
        for (const auto& s : m.slots)
            if (s.linkIdx == linkIdx) return editLayerRef_(s).pushSteps;
        break;
    }
    return {};
}

// True when a slot exists for this linkIdx and carries a real bound param
// (vst3Param >= 0). Distinguishes a curated-subset slot (keep the param,
// auto-cycle restored when steps cleared) from a macro slot (drop entirely
// when steps cleared).
bool slotHasBoundParam_(int linkIdx)
{
    if (g_editingMatch.empty() || linkIdx < 0) return false;
    for (const auto& m : uf8::user_plugins::get().maps) {
        if (m.match != g_editingMatch) continue;
        for (const auto& s : m.slots)
            if (s.linkIdx == linkIdx) return editLayerRef_(s).vst3Param >= 0;
        break;
    }
    return false;
}

// Like mutateSlot_ but creates a macro slot (vst3Param = -1) when none
// exists, so push-cycle steps can attach to an otherwise-unmapped button.
template <class Mut>
void mutateOrCreateSlot_(int linkIdx, Mut&& mut)
{
    if (g_editingMatch.empty() || linkIdx < 0) return;
    auto cat = uf8::user_plugins::get();
    for (auto& m : cat.maps) {
        if (m.match != g_editingMatch) continue;
        uf8::UserLinkSlot* slot = nullptr;
        for (auto& s : m.slots)
            if (s.linkIdx == linkIdx) { slot = &s; break; }
        if (!slot) {
            uf8::UserLinkSlot ns{};
            ns.linkIdx   = linkIdx;
            ns.vst3Param = -1;   // macro slot — no primary param
            m.slots.push_back(ns);
            slot = &m.slots.back();
        }
        mut(editLayerRef_(*slot));
        uf8::user_plugins::upsert(m);
        persistAndReport_();
        return;
    }
}

// Single writer for the push-cycle. An empty list drops a macro slot
// entirely (button back to unmapped) but only clears the list on a param-
// bound slot (auto-cycle restored). All add/remove/reorder edits route a
// freshly-built vector through here.
void setSlotPushSteps_(int linkIdx, std::vector<uf8::PushStep> steps)
{
    if (steps.empty() && !slotHasBoundParam_(linkIdx)) {
        unbindSlot_(linkIdx);
        return;
    }
    mutateOrCreateSlot_(linkIdx,
        [steps = std::move(steps)](uf8::SlotLayer& s) {
            s.pushSteps = steps;
        });
}

// ---- UF8 V-Pot / Fader knob-travel mutators ------------------------------
//
// Forward-declared so the curve-editor target factories below can capture
// them. They share the editing-map / persist plumbing with the existing
// per-slot helpers but address `editing->uf8.{strips,banks}` instead of
// `editing->slots[]`. Frank 2026-05-26: per (faderBank, vpotBank, strip)
// — each binding can carry its own curve, and Fill Sequential carries
// the curve along with the rest of the strip attributes.
void setUf8VPotRangeMin_(int strip, int bank, float v);
void setUf8VPotRangeMax_(int strip, int bank, float v);
void setUf8VPotSensitivity_(int strip, int bank, float v);
void setUf8VPotCurvePoints_(int strip, int bank,
                            std::vector<std::pair<float, float>> pts);
bool fetchUf8VPotTravel_(int strip, int bank, uf8::KnobTravel& out);
uf8::VPotPolarity getUf8VPotPolarity_(int strip, int bank);
void setUf8VPotPolarity_(int strip, int bank, uf8::VPotPolarity p);

// Snapshot the active slot's full state into a UserLinkSlot copy.
// Returns false when no slot matches — caller bails the popup. Lives
// next to the mutators because read + write share the same map walk.
bool fetchSlotSnapshot_(int linkIdx, uf8::UserLinkSlot& out)
{
    if (g_editingMatch.empty() || linkIdx < 0) return false;
    for (const auto& m : uf8::user_plugins::get().maps) {
        if (m.match != g_editingMatch) continue;
        for (const auto& s : m.slots) {
            if (s.linkIdx == linkIdx) {
                out = s;
                return true;
            }
        }
        break;
    }
    return false;
}

// UF1 map helpers — defined with the other UF1 mutators further down, but the
// curve target below needs them here.
template <class F> void mutateUf1_(F&& fn);
const std::vector<uf8::UserUf1Slot>* uf1EditStream_(bool softKeys);
uf8::UserUf1Slot& uf1SlotRef_(uf8::UserUf1Map& u, bool softKeys, int pos);
int  mappedVst3ForUf1_(bool softKeys, int pos);

// Build a target wrapping a UF1 V-Pot position (v11). The UF1 map is layer-free,
// so no editLayerRef_ here — the slot IS the layer. Everything else is the same
// contract, which means the existing Advanced popup gives the UF1 range,
// sensitivity and the curve editor without a second implementation.
CurveEditorTarget curveTargetForUf1_(bool softKeys, int pos, const char* displayName)
{
    CurveEditorTarget t;
    char suf[40]; snprintf(suf, sizeof(suf), "uf1_%d_%d", softKeys ? 1 : 0, pos);
    t.idSuffix    = suf;
    t.titleSuffix = displayName ? displayName : "UF1";
    t.supportsSensitivity = true;
    t.read = [softKeys, pos](uf8::KnobTravel& out) -> bool {
        const auto* v = uf1EditStream_(softKeys);
        if (!v) return false;
        const uf8::UserUf1Slot* s = uf8::uf1SlotAt(*v, pos);
        if (!s) return false;
        out.rangeMin    = s->rangeMin;
        out.rangeMax    = s->rangeMax;
        out.sensitivity = s->sensitivity;
        out.curvePoints = s->curvePoints;
        return true;
    };
    auto mut = [softKeys, pos](std::function<void(uf8::UserUf1Slot&)> fn) {
        mutateUf1_([&](uf8::UserUf1Map& u) { fn(uf1SlotRef_(u, softKeys, pos)); });
    };
    t.setRangeMin    = [mut](float v) { mut([v](uf8::UserUf1Slot& s) { s.rangeMin = v; }); };
    t.setRangeMax    = [mut](float v) { mut([v](uf8::UserUf1Slot& s) { s.rangeMax = v; }); };
    t.setSensitivity = [mut](float v) { mut([v](uf8::UserUf1Slot& s) { s.sensitivity = v; }); };
    t.setCurvePoints = [mut](std::vector<std::pair<float, float>> pts) {
        mut([&pts](uf8::UserUf1Slot& s) { s.curvePoints = pts; });
    };
    t.isBipolar = [softKeys, pos]() {
        const auto* v = uf1EditStream_(softKeys);
        const uf8::UserUf1Slot* s = v ? uf8::uf1SlotAt(*v, pos) : nullptr;
        return s && s->polarity == uf8::VPotPolarity::Bipolar;
    };
    t.fetchSteppedInfo = [softKeys, pos](double& pStep, int& numSteps) -> bool {
        const int mapped = mappedVst3ForUf1_(softKeys, pos);
        if (mapped < 0) return false;
        auto list = findEditingFxAll_(g_editingMatch);
        if (list.empty()) return false;
        auto fx = pickEditingFx_(list);
        if (!fx.ok) return false;
        double pS = 0.0, pSm = 0.0, pL = 0.0; bool isT = false;
        if (!TrackFX_GetParameterStepSizes(fx.tr, fx.fxIdx, mapped, &pS, &pSm, &pL, &isT))
            return false;
        if (!(pS > 0.0)) return false;
        pStep = pS;
        numSteps = static_cast<int>(1.0 / pS + 0.5) + 1;
        return true;
    };
    return t;
}

// Build a target wrapping a UserLinkSlot (FX-Learn schematic).
CurveEditorTarget curveTargetForSlot_(int linkIdx, const char* displayName)
{
    CurveEditorTarget t;
    char suf[32]; snprintf(suf, sizeof(suf), "slot_%d", linkIdx);
    t.idSuffix    = suf;
    t.titleSuffix = displayName ? displayName : "slot";
    t.supportsSensitivity = true;
    t.read = [linkIdx](uf8::KnobTravel& out) -> bool {
        uf8::UserLinkSlot sl{};
        if (!fetchSlotSnapshot_(linkIdx, sl)) return false;
        const uf8::SlotLayer& lay = editLayerRef_(sl);
        out.rangeMin    = lay.rangeMin;
        out.rangeMax    = lay.rangeMax;
        out.sensitivity = lay.sensitivity;
        out.curvePoints = lay.curvePoints;
        return true;
    };
    t.setRangeMin    = [linkIdx](float v) { setSlotRangeMin_(linkIdx, v); };
    t.setRangeMax    = [linkIdx](float v) { setSlotRangeMax_(linkIdx, v); };
    t.setSensitivity = [linkIdx](float v) { setSlotSensitivity_(linkIdx, v); };
    t.setCurvePoints = [linkIdx](std::vector<std::pair<float, float>> pts) {
        setSlotCurvePoints_(linkIdx, std::move(pts));
    };
    t.isBipolar = [linkIdx]() {
        return getSlotPolarity_(linkIdx) == uf8::VPotPolarity::Bipolar;
    };
    // Stepped-param probe — resolves the live (track, fxIdx, paramIdx)
    // at call-time so a mid-session FX swap (different instance picked
    // in the editor's FX selector) is honoured.
    t.fetchSteppedInfo = [linkIdx](double& pStep, int& numSteps) -> bool {
        const int mapped = mappedVst3For_(linkIdx);
        if (mapped < 0) return false;
        auto list = findEditingFxAll_(g_editingMatch);
        if (list.empty()) return false;
        auto fx = pickEditingFx_(list);
        if (!fx.ok) return false;
        double pS=0.0, pSm=0.0, pL=0.0; bool isT=false;
        if (!TrackFX_GetParameterStepSizes(fx.tr, fx.fxIdx, mapped,
                &pS, &pSm, &pL, &isT)) return false;
        if (isT || pS <= 0.0) return false;
        // JSFX value-unit steps: continuous → not stepped; small enum → use
        // the normalised step so the editor count matches the live grid.
        double jn = 0.0; bool jc = false;
        if (uf8::jsfxStepClassify(fx.tr, fx.fxIdx, mapped, pS, jn, jc)) {
            if (jc) return false;
            pS = jn;
        }
        pStep    = pS;
        numSteps = uf8::numStepsFor(static_cast<float>(pS));
        return true;
    };
    return t;
}

// Build a target wrapping a UF8 V-Pot binding at (strip, vpotBank).
// Forward — defined further down in the UF8 helpers section.
int mappedVst3ForUf8_(int kind, int strip, int bank);

CurveEditorTarget curveTargetForUf8VPot_(int strip, int bank,
                                         const char* displayName)
{
    CurveEditorTarget t;
    char suf[40]; snprintf(suf, sizeof(suf), "uf8vp_%d_%d", strip, bank);
    t.idSuffix    = suf;
    t.titleSuffix = displayName ? displayName : "V-Pot";
    t.supportsSensitivity = true;
    t.read = [strip, bank](uf8::KnobTravel& out) -> bool {
        return fetchUf8VPotTravel_(strip, bank, out);
    };
    t.setRangeMin    = [strip, bank](float v) { setUf8VPotRangeMin_(strip, bank, v); };
    t.setRangeMax    = [strip, bank](float v) { setUf8VPotRangeMax_(strip, bank, v); };
    t.setSensitivity = [strip, bank](float v) { setUf8VPotSensitivity_(strip, bank, v); };
    t.setCurvePoints = [strip, bank](std::vector<std::pair<float, float>> pts) {
        setUf8VPotCurvePoints_(strip, bank, std::move(pts));
    };
    t.isBipolar = [strip, bank]() {
        return getUf8VPotPolarity_(strip, bank)
               == uf8::VPotPolarity::Bipolar;
    };
    t.fetchSteppedInfo = [strip, bank](double& pStep, int& numSteps) -> bool {
        const int mapped = mappedVst3ForUf8_(1 /*VPot*/, strip, bank);
        if (mapped < 0) return false;
        auto list = findEditingFxAll_(g_editingMatch);
        if (list.empty()) return false;
        auto fx = pickEditingFx_(list);
        if (!fx.ok) return false;
        double pS=0.0, pSm=0.0, pL=0.0; bool isT=false;
        if (!TrackFX_GetParameterStepSizes(fx.tr, fx.fxIdx, mapped,
                &pS, &pSm, &pL, &isT)) return false;
        if (isT || pS <= 0.0) return false;
        // JSFX value-unit steps: continuous → not stepped; small enum → use
        // the normalised step so the editor count matches the live grid.
        double jn = 0.0; bool jc = false;
        if (uf8::jsfxStepClassify(fx.tr, fx.fxIdx, mapped, pS, jn, jc)) {
            if (jc) return false;
            pS = jn;
        }
        pStep    = pS;
        numSteps = uf8::numStepsFor(static_cast<float>(pS));
        return true;
    };
    return t;
}

// ---- FX Learn's surface views: rules both settings windows share ---------------
// Declared here because the ImGui views below draw from them; they stand with
// the rest in the section "what FX Learn shows and does, for both settings
// windows" before drawFxLearnEditor_. The web window's pane calls the same
// (webui/FxLearnBackend_Surface.h).
void fxlUc1UnbindAll_();
void fxlUf8UnbindAll_();
void fxlUf1UnbindAll_();
// The curve editor ("Advanced…" / "Knob travel…"), on the target openCurveEditor_ set.
void        fxlCurveSetSensitivity_(double sens);
std::string fxlCurveSteppedText_(int numSteps, double pStep);
float       fxlCurveCanvasNorm_(const uf8::KnobTravel& sl, float v);
void        fxlCurveAddPoint_(const uf8::KnobTravel& sl, float t, float vNorm);
int         fxlCurveMovePoint_(const uf8::KnobTravel& sl, int idx, float t, float vNorm);
void        fxlCurveRemovePoint_(const uf8::KnobTravel& sl, int idx);
enum { kFxlCurveLinear = 0, kFxlCurveLog, kFxlCurveExp, kFxlCurveResetAll };
void        fxlCurvePreset_(const uf8::KnobTravel& sl, int which);
// The feel presets' menu.
std::string fxlFeelSlotLabel_(int i);
bool        fxlFeelSave_(int i, const feel_presets::KnobFeel& current);
bool        fxlFeelNameCommit_();
// "Knob travel:" of a menu (UC1 knob, UF8 V-Pot).
struct FxlTravel {
    bool        stepped = false;   // the parameter has steps: Min and Max snap to them
    double      pStep   = 0.0;
    std::string note;              // beside "Reset": "• curve + custom sens" / "• custom sens" / ""
    std::string reach;             // "~3 steps reachable in this range", "" = not stepped
};
FxlTravel   fxlTravel_(const EditingFx& fx, int mapped, float rangeMin, float rangeMax, bool hasCurve, bool customSens);
float       fxlTravelSnap_(const FxlTravel& t, float v);
// "0.5" beside a push reset value: a bipolar parameter that does not rest in the middle.
bool        fxlShowCentre_(bool bipolar, double defaultNorm);
// A push / step cycle as its editor lists it (UC1 knob and button, UF8 V-Pot, UF1 soft-key).
struct FxlStepList {
    int    boundParam = -1;     // the control's own parameter, -1 = none
    bool   uc1 = false;         // the UC1's list: empty means "cycle all options", and it has no ceiling on options
    bool   stored = false;      // steps are stored (the list shown may be the options made up)
    std::vector<uf8::PushStep> view;   // what is listed
    int    boundOpts = 0;
    double boundStep = 1.0;
    bool   boundDiscrete = false;
};
int         fxlStepOptionCount_(const EditingFx& fx, const UserPluginMap* editing, int p, double& pStepOut, bool ceiling);
FxlStepList fxlStepList_(const EditingFx& fx, const UserPluginMap* editing, int boundParam, bool uc1,
                         std::vector<uf8::PushStep> stored);
std::vector<uf8::PushStep> fxlStepCommit_(const FxlStepList& l, std::vector<uf8::PushStep> v);
std::string fxlStepRowText_(const EditingFx& fx, const UserPluginMap* editing, const FxlStepList& l,
                            const uf8::PushStep& st, bool* foreign);
bool        fxlStepRemovable_(const FxlStepList& l, bool foreign);
std::vector<uf8::PushStep> fxlStepMoved_(const std::vector<uf8::PushStep>& view, int dragFrom, int dragTo);
const char* fxlStepResetLabel_(const FxlStepList& l);
void        fxlStepAddFor_(int addKey);
std::string fxlStepAddPreview_(const EditingFx& fx, const UserPluginMap* editing);
std::vector<std::pair<int, std::string>> fxlStepAddParams_(const EditingFx& fx, const UserPluginMap* editing);
// What "+ Add step" offers for the parameter picked.
struct FxlStepAddOpts {
    std::vector<std::pair<float, std::string>> options;   // a stepped parameter: value and its text
    bool        current = false;                          // a stepless one with a live plug-in: the value it has now
    float       currentNorm = 0.0f;
    std::string currentText;                              // "Add current value (-3.0 dB)"
};
FxlStepAddOpts fxlStepAddOpts_(const EditingFx& fx, const UserPluginMap* editing, bool ceiling);
// ---- end of the declarations ---------------------------------------------------

// ---- UF8 helpers (Phase 3) ------------------------------------------------
//
// Mirror the UC1 helpers above but address `editing->uf8.{strips,banks}`.
// Listen state is a separate (kind, strip, bank) tuple stored in
// g_listeningUf8 — mutually exclusive with g_listeningLinkIdx.

// Forward-declares for the Uf8Control struct that lives further down with
// the schematic painter. Defined in the same anonymous namespace so the
// helpers below can reference it; the actual struct definition stays
// local to the painter file region.
struct Uf8Control;

struct Uf8ListenSlot {
    int kind  = -1;     // -1 = none; otherwise Uf8Control::Kind
    int strip = 0;
    int bank  = 0;      // bank index 0..7 — all kinds now bank-aware
                        // (Frank 2026-05-16, was VPot/TopSoftKey only).
    bool active() const { return kind >= 0; }
    void clear() { kind = -1; strip = 0; bank = 0; }
    bool matches(int k, int s, int b) const {
        return kind == k && strip == s && bank == b;
    }
};
Uf8ListenSlot g_listeningUf8;

// UF1 listen state (v11) — the third arm target beside g_listeningLinkIdx
// (UC1) and g_listeningUf8. All three are mutually exclusive: arming one
// clears the others. A UF1 position is just (stream, flat pos), so this is
// the simplest of the three.
struct Uf1ListenSlot {
    int  pos      = -1;      // -1 = none; else page*4 + idx
    bool softKeys = false;
    bool active() const { return pos >= 0; }
    void clear() { pos = -1; softKeys = false; }
    bool matches(bool sk, int p) const { return pos == p && softKeys == sk; }
};
Uf1ListenSlot g_listeningUf1;

// Bank index currently shown on the UF8 mockup — drives which
// banks.banks[fb][bank][s] entries are visible/editable.
int g_uf8EditingBank = 0;

// Fader bank currently shown on the UF8 mockup (Frank 2026-05-17).
// 0 → strips 1-8 of the logical 16-strip plug-in; 1 → strips 9-16.
// Drives which (faderBank, vpotBank, slot) the editor mutates, AND
// which strips[faderBank][slot] entries the Fader/Solo/Cut/Sel row
// references. Bidirectional sync with hardware g_uf8FaderBank.
int g_uf8EditingFaderBank = 0;

// Mutator helpers. Each takes a copy of the catalog, mutates the editing
// map's uf8 field, and pushes back via upsert. Callers should already
// have validated kind/strip/bank ranges.
template <class F>
void mutateUf8_(F&& fn)
{
    if (g_editingMatch.empty()) return;
    auto cat = uf8::user_plugins::get();
    for (auto& m : cat.maps) {
        if (m.match != g_editingMatch) continue;
        fn(m.uf8);
        uf8::user_plugins::upsert(m);
        persistAndReport_();
        break;
    }
}

// ---- UF1 plugin-mode map (v11) -------------------------------------------
// Same shape as mutateUf8_, one field over. The UF1 map is layer-free by
// design (see UserUf1Map), so there is no editLayerRef_ equivalent here.
template <class F>
void mutateUf1_(F&& fn)
{
    if (g_editingMatch.empty()) return;
    auto cat = uf8::user_plugins::get();
    for (auto& m : cat.maps) {
        if (m.match != g_editingMatch) continue;
        fn(m.uf1);
        uf8::user_plugins::upsert(m);
        persistAndReport_();
        break;
    }
}
// Which UF1 page the editor shows. Streams share the page cursor exactly like
// the hardware (g_uf1CsPage), so one selector drives both rows.
int g_uf1EditingPage = 0;
// The editing map's UF1 stream for `softKeys` (else the V-Pot stream), or
// nullptr when there is no editing map. Read-only.
const std::vector<uf8::UserUf1Slot>* uf1EditStream_(bool softKeys)
{
    if (g_editingMatch.empty()) return nullptr;
    const auto& cat = uf8::user_plugins::get();
    for (const auto& m : cat.maps)
        if (m.match == g_editingMatch)
            return softKeys ? &m.uf1.softKeys : &m.uf1.vpots;
    return nullptr;
}
// Mutable slot at a flat position, creating it when absent. Only valid inside
// a mutateUf1_ callback.
uf8::UserUf1Slot& uf1SlotRef_(uf8::UserUf1Map& u, bool softKeys, int pos)
{
    auto& v = softKeys ? u.softKeys : u.vpots;
    for (auto& s : v) if (s.pos == pos) return s;
    uf8::UserUf1Slot ns{}; ns.pos = pos;
    v.push_back(std::move(ns));
    return v.back();
}
int  mappedVst3ForUf1_(bool softKeys, int pos)
{
    const auto* v = uf1EditStream_(softKeys);
    if (!v) return -1;
    const uf8::UserUf1Slot* s = uf8::uf1SlotAt(*v, pos);
    return s ? s->vst3Param : -1;
}
// The UC1's display label for `vst3Param` on the map being edited, or "" when
// the param isn't on the UC1 or carries no custom name. The UF1's value line is
// only 19 characters wide and the label shares it with the value, so a plug-in's
// own param name is usually far too long — if the user already shortened it on
// the UC1, that is the name they want here too (Frank 2026-08-09).
std::string uc1LabelForParam_(int vst3Param)
{
    if (g_editingMatch.empty() || vst3Param < 0) return {};
    for (const auto& m : uf8::user_plugins::get().maps) {
        if (m.match != g_editingMatch) continue;
        for (const auto& s : m.slots)
            if (s.vst3Param == vst3Param && !s.customLabel.empty())
                return s.customLabel;
        break;
    }
    return {};
}

void bindUf1_(bool softKeys, int pos, int vst3Param)
{
    if (vst3Param < 0 || pos < 0) return;
    const std::string inherited = uc1LabelForParam_(vst3Param);
    mutateUf1_([&](uf8::UserUf1Map& u) {
        auto& s = uf1SlotRef_(u, softKeys, pos);
        s.vst3Param = vst3Param;
        // Never overwrite a name the user typed on the UF1 itself.
        if (s.customLabel.empty() && !inherited.empty())
            s.customLabel = inherited;
    });
}
// Drop the whole slot (not just the param) so label/invert/travel reset with
// the binding — same semantic as unbindUf8_ for a V-Pot.
void unbindUf1_(bool softKeys, int pos)
{
    mutateUf1_([&](uf8::UserUf1Map& u) {
        auto& v = softKeys ? u.softKeys : u.vpots;
        for (size_t i = 0; i < v.size(); ++i)
            if (v[i].pos == pos) { v.erase(v.begin() + i); return; }
    });
}
void toggleUf1Inverted_(bool softKeys, int pos)
{
    mutateUf1_([&](uf8::UserUf1Map& u) {
        auto& s = uf1SlotRef_(u, softKeys, pos);
        s.inverted = !s.inverted;
    });
}
// Read the SHARED per-parameter name (v13) off the map being edited.
std::string sharedParamLabel_(const std::string& match, int vst3Param)
{
    if (match.empty() || vst3Param < 0) return {};
    for (const auto& m : uf8::user_plugins::get().maps) {
        if (m.match != match) continue;
        for (const auto& pl : m.paramLabels)
            if (pl.vst3Param == vst3Param) return pl.label;
        break;
    }
    return {};
}

// Write the SHARED per-parameter name (v13) for `vst3Param` on the map `match`,
// so the rename shows up on the UC1, the UF8 and the UF1 alike. Empty clears it.
bool setSharedParamLabel_(const std::string& match, int vst3Param,
                          const std::string& label)
{
    if (match.empty() || vst3Param < 0) return false;
    auto cat = uf8::user_plugins::get();          // copy
    for (auto& m : cat.maps) {
        if (m.match != match) continue;
        if (!uf8::user_plugins::setParamLabel(m, vst3Param, label)) return false;
        uf8::user_plugins::upsert(m);   // NOT setAll — see setUf1CustomLabel_
        persistAndReport_();
        return true;
    }
    return false;
}

// The UF1 cell's "Display name". Renaming here names the PARAMETER, not just
// this control (Frank 2026-08-09: "ein Name pro Parameter, den alle drei Geräte
// lesen"), so the slot-local override is cleared at the same time — otherwise it
// would keep shadowing the shared name on this one control.
void setUf1CustomLabel_(bool softKeys, int pos, const char* label)
{
    const int param = mappedVst3ForUf1_(softKeys, pos);
    if (param < 0 || g_editingMatch.empty()) return;   // nothing bound to name
    const std::string text = label ? label : "";
    // ONE catalog write for both halves. The first cut did two (setParamLabel
    // then a separate mutateUf1_) and ran uf1SlotRef_, which CREATES a slot when
    // none exists — two rewrites plus a save per keystroke, on a position that
    // might not exist. Do it in a single pass and never create anything here.
    auto cat = uf8::user_plugins::get();          // copy
    for (auto& m : cat.maps) {
        if (m.match != g_editingMatch) continue;
        uf8::user_plugins::setParamLabel(m, param, text);
        auto& v = softKeys ? m.uf1.softKeys : m.uf1.vpots;
        for (auto& s : v)
            if (s.pos == pos) { s.customLabel.clear(); break; }  // no shadowing
        // ⚠ upsert, NOT setAll: setAll does g_catalog = std::move(c), replacing
        // the whole catalog — every pointer the FX-Learn frame is holding into
        // it dies mid-draw, which is the rename crash. upsert assigns the one
        // map in place, which is why every other editor mutator uses it.
        uf8::user_plugins::upsert(m);
        persistAndReport_();
        return;
    }
}
// Soft-key push cycle — the curated step list the UF1 runtime already honours
// (applyUf1ChannelSoftKey_): each press advances to the next ENABLED step and
// writes only that step's param. An empty list is the plain binary toggle,
// which is what every unedited soft-key does — so unlike the UC1, storing the
// full option list is NOT equivalent to storing nothing here.
std::vector<uf8::PushStep> uf1PushSteps_(bool softKeys, int pos)
{
    const auto* v = uf1EditStream_(softKeys);
    const uf8::UserUf1Slot* s = v ? uf8::uf1SlotAt(*v, pos) : nullptr;
    return s ? s->pushSteps : std::vector<uf8::PushStep>{};
}
void setUf1PushSteps_(bool softKeys, int pos, std::vector<uf8::PushStep> steps)
{
    mutateUf1_([steps = std::move(steps), softKeys, pos]
               (uf8::UserUf1Map& u) mutable {
        uf1SlotRef_(u, softKeys, pos).pushSteps = std::move(steps);
    });
}
// Per-soft-key LED colour (v12). 0 clears the override. Soft-keys only — a UF1
// V-Pot is drawn on the screen and has no LED to colour.
void setUf1LedRgb_(int pos, uint32_t rgb)
{
    mutateUf1_([&](uf8::UserUf1Map& u) {
        uf1SlotRef_(u, /*softKeys*/true, pos).ledRgb = rgb;
    });
}
// Drag one UF1 slot onto another (forum list 2026-12-14, #22): the two swap,
// so an empty target is a move; `copy` leaves the source where it was. The
// whole slot goes, parameter, label, colours, travel and push cycle; only the
// position stays with the place.
void dropUf1Slot_(bool softKeys, int from, int to, bool copy)
{
    if (from == to || from < 0 || to < 0) return;
    mutateUf1_([&](uf8::UserUf1Map& u) {
        auto& v = softKeys ? u.softKeys : u.vpots;
        auto find = [&](int pos) -> int {
            for (size_t i = 0; i < v.size(); ++i)
                if (v[i].pos == pos) return static_cast<int>(i);
            return -1;
        };
        const int a = find(from), b = find(to);
        uf8::UserUf1Slot sa = (a >= 0) ? v[static_cast<size_t>(a)] : uf8::UserUf1Slot{};
        uf8::UserUf1Slot sb = (b >= 0) ? v[static_cast<size_t>(b)] : uf8::UserUf1Slot{};
        sa.pos = to;
        sb.pos = from;
        std::vector<uf8::UserUf1Slot> keep;
        for (size_t i = 0; i < v.size(); ++i)
            if (static_cast<int>(i) != b && (copy || static_cast<int>(i) != a))
                keep.push_back(v[i]);
        keep.push_back(sa);
        if (!copy && b >= 0) keep.push_back(sb);
        v = std::move(keep);
    });
}

// One step's colour (2026-12-14, #13). 0 clears it; trailing empty steps are
// dropped so a key with no step colours stores nothing.
void setUf1StepRgb_(int pos, int step, uint32_t rgb)
{
    if (step < 0 || step >= uf8::kUf1MaxStepColours) return;
    mutateUf1_([&](uf8::UserUf1Map& u) {
        auto& v = uf1SlotRef_(u, /*softKeys*/true, pos).stepRgb;
        if (static_cast<int>(v.size()) <= step) v.resize(static_cast<size_t>(step) + 1, 0);
        v[static_cast<size_t>(step)] = rgb;
        while (!v.empty() && v.back() == 0) v.pop_back();
    });
}
// The UC1's ENGRAVED slot name for a parameter of the map being edited — the
// same bridge uf1CanonicalParamName_ builds on the device side. The UC1 and the
// UF8 print the slot's name ("HF Gain" is engraved on the panel); the UF1 has no
// engraved slots, so without this the editor and the HUD showed the plug-in's
// own wording where the hardware showed the UC1's (Frank 2026-08-09: "auch die
// Namen vom UC1 nehmen, ausser User-defined name"). Empty when the param sits on
// no UC1 slot. Resolved through the plug-in's OWN map — never by substring
// against a built-in one, which is the "bx_4K G → 4K E" trap.
std::string canonicalSlotNameForParam_(const std::string& match, int vst3Param)
{
    if (match.empty() || vst3Param < 0) return {};
    auto slotName = [](uf8::Domain d, int linkIdx) -> const char* {
        const uf8::PluginMap* topo = canonicalTopology_(d);
        if (!topo) return nullptr;
        const uf8::LinkSlot* sl = uf8::findSlotByLinkIdx(*topo, linkIdx);
        return (sl && sl->name && *sl->name) ? sl->name : nullptr;
    };
    for (const auto& m : uf8::user_plugins::get().maps) {
        if (m.match != match) continue;
        for (const auto& s : m.slots) {
            if (s.vst3Param != vst3Param) continue;
            if (const char* cn = slotName(m.domain, s.linkIdx)) return cn;
            break;
        }
        return {};
    }
    // Built-in strip: its own LinkSlot table already carries the names. Here
    // `match` is the plug-in KEY (callers with no learned map pass that).
    if (const uf8::PluginMap* bm = uf8::lookupBuiltinByKey(match)) {
        for (const uf8::LinkSlot& sl : bm->slots)
            if (sl.vst3Param == vst3Param && sl.name && *sl.name) return sl.name;
    }
    return {};
}

// Fixed non-parameter soft-key action (v14). The p188 pages weld PLUG-IN to
// soft-key 4 of page 1 and HQ / A/B to page 2; this puts them on any soft-key
// the user wants (Frank 2026-08-09). 0 = none → plug-in param, as before.
void setUf1Special_(int pos, uint8_t special)
{
    mutateUf1_([&](uf8::UserUf1Map& u) {
        uf1SlotRef_(u, /*softKeys*/true, pos).special = special;
    });
}
// The five choices, in picker order. Index 0 is "no special action".
struct Uf1SpecialChoice { uint8_t v; const char* label; };
constexpr Uf1SpecialChoice kUf1Specials[] = {
    { uint8_t(uf8::Uf1SkSpecial::None),         "Plug-in parameter"      },
    { uint8_t(uf8::Uf1SkSpecial::StripMode),    "SSL Strip Mode"         },
    { uint8_t(uf8::Uf1SkSpecial::StripModeGui), "SSL Strip Mode + GUI"   },
    { uint8_t(uf8::Uf1SkSpecial::HQ),           "HQ Mode"                },
    { uint8_t(uf8::Uf1SkSpecial::AB),           "A/B compare"            },
};
// What a special-action key calls itself in the editor — the picker's wording,
// so the cell, its tooltip and the menu all say the same thing. (The HARDWARE
// prints SSL's shorter p188 word instead; see uf1SkSpecialLabel_ in main.cpp.)
const char* uf1SpecialLabel_(uint8_t special)
{
    for (const auto& c : kUf1Specials)
        if (c.v == special) return c.label;
    return "";
}
// Push-to-default target. Unlike the UC1 (whose knobs have no push), the UF1
// V-Pots DO push — applyUf1ChannelVpotPush_ reads this very field for an
// explicit slot, so the value is live, not a mirror-only hint.
void setUf1DefaultNorm_(bool softKeys, int pos, double v)
{
    if (v < 0.0) v = 0.0;
    if (v > 1.0) v = 1.0;
    mutateUf1_([&](uf8::UserUf1Map& u) {
        uf1SlotRef_(u, softKeys, pos).defaultNorm = v;
    });
}

// Resolve mutable pointers to the {param, invert} fields of a UF8 control for
// the UF8 control's base binding. (UF8 FX-Learn modifier layers were removed —
// UC1-only feature — so this always targets the Normal/base struct.)
struct Uf8EditFieldPtrs { int* param = nullptr; bool* invert = nullptr; };
inline Uf8EditFieldPtrs uf8EditFieldPtrs_(uf8::UserUf8Map& u, int kind,
                                          int strip, int bank)
{
    if (kind == 1 || kind == 2) {                 // V-Pot / TopSoftKey
        auto& s = u.banks.banks[g_uf8EditingFaderBank][bank][strip];
        return { &s.vst3Param, &s.inverted };
    }
    auto& st = u.strips[g_uf8EditingFaderBank][strip];
    switch (kind) {
        case 0: return { &st.faderVst3Param, &st.faderInverted };
        case 3: return { &st.soloVst3Param,  &st.soloInvert };
        case 4: return { &st.cutVst3Param,   &st.cutInvert };
        case 5: return { &st.selVst3Param,   &st.selInvert };
    }
    return {};
}
// Read-only {param, invert} for the edited layer of a UF8 control. Returns
// param=-1 / invert=false for an unknown kind or missing map.
struct Uf8EditFieldVals { int param = -1; bool invert = false; };
inline Uf8EditFieldVals uf8EditFieldVals_(int kind, int strip, int bank)
{
    if (g_editingMatch.empty()) return {};
    for (const auto& m : uf8::user_plugins::get().maps) {
        if (m.match != g_editingMatch) continue;
        // const_cast is safe — uf8EditFieldPtrs_ only dereferences for reads
        // here and we copy the values out immediately.
        auto p = uf8EditFieldPtrs_(const_cast<uf8::UserUf8Map&>(m.uf8),
                                   kind, strip, bank);
        Uf8EditFieldVals v;
        if (p.param)  v.param  = *p.param;
        if (p.invert) v.invert = *p.invert;
        return v;
    }
    return {};
}

// Read the current vst3Param for any UF8 control on the edited layer. Returns
// -1 if unmapped or editing map missing.
int mappedVst3ForUf8_(int kind, int strip, int bank)
{
    return uf8EditFieldVals_(kind, strip, bank).param;
}
void bindUf8_(int kind, int strip, int bank, int vst3Param, bool asToggle = false)
{
    if (vst3Param < 0) return;
    // Same first-assignment rule as bindSlot_ — see the note there.
    if (g_editingMatch.empty() && !g_activeUnmappedFx.empty())
        mapActiveUnmappedFx_();
    if (g_editingMatch.empty()) return;
    mutateUf8_([&](uf8::UserUf8Map& u) {
        auto p = uf8EditFieldPtrs_(u, kind, strip, bank);
        if (p.param) *p.param = vst3Param;
        // A fresh learn hands the cell back plain, invert off — the same reset
        // hudUf8BindMatch_ does and the same one bindSlot_ does for the UC1
        // slots. This was the one learn path of the four that kept it, so a
        // cell you had reversed ran the NEW parameter backwards, on the fader,
        // the knob, or the Cut/Solo/Sel lamp (the sweep, 2026-09-16).
        if (p.invert) *p.invert = false;
        // V-Pot PRESS during learn → Toggle (push flips 0↔1). Settings kind
        // encoding: 1 = VPot, 2 = TopSoftKey (both bank-scoped) — matches
        // unbindUf8_. p.param being set means the indices are validated.
        if (asToggle && p.param && (kind == 1 || kind == 2))
            u.banks.banks[g_uf8EditingFaderBank][bank][strip].vpotMode
                = uf8::VPotMode::Toggle;
    });
}

// Drag one UF8 V-Pot slot onto another (forum list 2026-12-14, #22), across
// V-Pot banks and fader banks: the two whole slots swap (param, label, mode,
// colour, travel, step cycle), an empty target is a move, `copy` keeps the
// source. Faders and the Solo/Cut/Sel keys are not part of it.
void dropUf8VpotSlot_(int fbFrom, int bankFrom, int stripFrom,
                      int fbTo, int bankTo, int stripTo, bool copy)
{
    auto ok = [](int fb, int bk, int st) {
        return fb >= 0 && fb < uf8::kUserUf8FaderBankCount
            && bk >= 0 && bk < uf8::kUserUf8VpotBankCount && st >= 0 && st < 8;
    };
    if (!ok(fbFrom, bankFrom, stripFrom) || !ok(fbTo, bankTo, stripTo)) return;
    if (fbFrom == fbTo && bankFrom == bankTo && stripFrom == stripTo) return;
    mutateUf8_([&](uf8::UserUf8Map& u) {
        auto& a = u.banks.banks[fbFrom][bankFrom][stripFrom];
        auto& b = u.banks.banks[fbTo][bankTo][stripTo];
        if (copy) b = a;
        else      std::swap(a, b);
    });
}

void unbindUf8_(int kind, int strip, int bank)
{
    mutateUf8_([&](uf8::UserUf8Map& u) {
        // V-Pot: clear the whole slot so label/colour/travel reset with the
        // binding, matching the pre-layer behaviour.
        if (kind == 1 || kind == 2) {
            u.banks.banks[g_uf8EditingFaderBank][bank][strip] = uf8::UserUf8BankSlot{};
            return;
        }
        auto p = uf8EditFieldPtrs_(u, kind, strip, bank);
        if (p.param)  *p.param  = -1;
        if (p.invert) *p.invert = false;
    });
}

// Step a user-entered scribble label's first digit run by `delta` so a Fill
// carries the LABEL sequentially too, not just the param ("Ch 1"→"Ch 2",
// "CH01"→"CH02"; Frank 2026-07-21). The original digit width is kept where the
// stepped number still fits. A label with NO digit run is returned verbatim (the
// pre-2026-07-21 behaviour — the same label is copied to every overflow strip).
// Result is capped at the 12-char scribble limit, matching setUf8FaderLabel_/
// setUf8Label_ so a Fill can never store a longer label than a manual rename.
std::string bumpLabelDigits_(const std::string& label, int delta)
{
    if (label.empty() || delta == 0) return label;
    size_t ds = std::string::npos, de = 0;
    for (size_t i = 0; i < label.size(); ++i) {
        if (std::isdigit(static_cast<unsigned char>(label[i]))) {
            ds = i; de = i + 1;
            while (de < label.size() &&
                   std::isdigit(static_cast<unsigned char>(label[de]))) ++de;
            break;
        }
    }
    if (ds == std::string::npos) return label;   // no number → leave unchanged
    int next = std::atoi(label.substr(ds, de - ds).c_str()) + delta;
    if (next < 0) next = 0;
    char numBuf[16];
    snprintf(numBuf, sizeof(numBuf), "%0*d", static_cast<int>(de - ds), next);
    std::string out = label.substr(0, ds) + numBuf + label.substr(de);
    if (out.size() > 12) out.resize(12);
    return out;
}

// "Fill sequential" — when a UF8 control is mapped to a parameter whose
// name carries a digit run (e.g. "CH1 Volume"), populate strips to the
// right with params whose names match the same pattern at successive
// numbers ("CH2 Volume", "CH3 Volume", ...). Width is preserved so
// "CH01" steps to "CH02", not "CH2". Strips with no matching param
// are left untouched. One atomic save. Returns strips bound.
int fillSequentialUf8_(int kind, int strip, int bank,
                       int curParam, const EditingFx& fx)
{
    if (curParam < 0 || strip < 0 || strip > 7) return 0;
    if (g_editingMatch.empty()) return 0;

    // Fill overflows past strip 7 onto the NEXT FADER bank: with 8 strips per
    // fader bank and kUserUf8FaderBankCount banks, params 9-16 land on Fader
    // Bank 2, etc. EVERY control kind (Fader / V-Pot / Solo / Cut / Sel) shares
    // this fader-bank dimension (strips[faderBank][…] / banks[faderBank][…]),
    // so all overflow the same way (Frank 2026-06-20 — V-Pots are NOT special;
    // an earlier cut wrongly overflowed the V-Pot soft-key layer instead). For
    // V-Pots the V-Pot layer (`bank`) stays fixed; only the fader bank advances.
    // srcGlobal/lastGlobal flatten (faderBank, strip).
    const int srcGlobal  = g_uf8EditingFaderBank * 8 + strip;
    const int lastGlobal = uf8::kUserUf8FaderBankCount * 8 - 1;
    if (srcGlobal >= lastGlobal) return 0;   // no strip right / no later fader bank

    auto cat = uf8::user_plugins::get();
    UserPluginMap* editing = nullptr;
    for (auto& m : cat.maps) {
        if (m.match == g_editingMatch) { editing = &m; break; }
    }
    if (!editing) return 0;

    char curName[256] = {};
    if (!paramNameFor_(*editing, fx, curParam, curName, sizeof(curName)))
        return 0;
    const std::string base(curName);

    size_t ds = std::string::npos, de = 0;
    for (size_t i = 0; i < base.size(); ++i) {
        if (std::isdigit(static_cast<unsigned char>(base[i]))) {
            ds = i; de = i + 1;
            while (de < base.size() &&
                   std::isdigit(static_cast<unsigned char>(base[de]))) ++de;
            break;
        }
    }
    if (ds == std::string::npos) return 0;

    const int curNum = std::atoi(base.substr(ds, de - ds).c_str());
    const int width  = static_cast<int>(de - ds);
    const std::string prefix = base.substr(0, ds);
    const std::string suffix = base.substr(de);

    const int total = paramCountFor_(*editing, fx);
    if (total <= 0) return 0;

    // Snapshot the FULL source binding so a Fill carries EVERY property, not just
    // the param (Frank 2026-06-25: "ALLE eigenschaften nachziehen"). V-Pots copy
    // the whole bank-slot — V-Pot mode (Value/Toggle/StepCycle) + the StepCycle
    // step list + feel/range/curve/polarity/default/colour/label. The strip struct
    // holds all four kinds, so only the active kind's fields are taken there
    // (incl. its scribble label / LED colour / reverse flag).
    const auto& srcS = editing->uf8.strips[g_uf8EditingFaderBank][strip];
    const uf8::UserUf8BankSlot srcVpotSlot =
        editing->uf8.banks.banks[g_uf8EditingFaderBank][bank][strip];
    const bool         srcFaderInverted = srcS.faderInverted;
    const std::string  srcFaderLabel    = srcS.faderLabel;
    const uint32_t     srcSoloColour    = srcS.soloColour;
    const uint32_t     srcCutColour     = srcS.cutColour;
    const uint32_t     srcSelColour     = srcS.selColour;
    const bool         srcSoloInvert    = srcS.soloInvert;
    const bool         srcCutInvert     = srcS.cutInvert;
    const bool         srcSelInvert     = srcS.selInvert;

    int filled = 0;
    for (int g = srcGlobal + 1; g <= lastGlobal; ++g) {
        const int targetNum = curNum + (g - srcGlobal);
        const int curFb     = g / 8;   // fader bank the overflow position lands on
        const int s         = g % 8;   // strip within that fader bank
        char numBuf[16];
        snprintf(numBuf, sizeof(numBuf), "%0*d", width, targetNum);
        const std::string target = prefix + numBuf + suffix;

        int found = -1;
        char nm[256];
        for (int p = 0; p < total; ++p) {
            if (!paramNameFor_(*editing, fx, p, nm, sizeof(nm))) continue;
            if (target == nm) { found = p; break; }
        }
        if (found < 0) continue;

        auto& u = editing->uf8;
        switch (kind) {
            case 0:
                u.strips[curFb][s].faderVst3Param = found;
                u.strips[curFb][s].faderInverted  = srcFaderInverted;
                // Step the scribble label too (Ch 1 → Ch 2 …), not copy verbatim.
                u.strips[curFb][s].faderLabel     =
                    bumpLabelDigits_(srcFaderLabel, g - srcGlobal);
                break;
            case 3:
                u.strips[curFb][s].soloVst3Param  = found;
                u.strips[curFb][s].soloColour     = srcSoloColour;
                u.strips[curFb][s].soloInvert     = srcSoloInvert;
                break;
            case 4:
                u.strips[curFb][s].cutVst3Param   = found;
                u.strips[curFb][s].cutColour      = srcCutColour;
                u.strips[curFb][s].cutInvert      = srcCutInvert;
                break;
            case 5:
                u.strips[curFb][s].selVst3Param   = found;
                u.strips[curFb][s].selColour      = srcSelColour;
                u.strips[curFb][s].selInvert      = srcSelInvert;
                break;
            case 1:
            case 2: {
                // Whole-slot copy → carries mode + step-cycle list + feel/range/
                // curve/polarity/default/colour/label. Only the bound param and
                // the stepped scribble label (V1 → V2 …) differ.
                auto& bs = u.banks.banks[curFb][bank][s];
                bs = srcVpotSlot;
                bs.vst3Param = found;
                bs.label = bumpLabelDigits_(srcVpotSlot.label, g - srcGlobal);
                break;
            }
            default: continue;
        }
        ++filled;
    }
    if (filled > 0) {
        uf8::user_plugins::upsert(*editing);
        persistAndReport_();
    }
    return filled;
}

bool uf8Inverted_(int kind, int strip, int bank)
{
    return uf8EditFieldVals_(kind, strip, bank).invert;
}

void toggleUf8Inverted_(int kind, int strip, int bank)
{
    mutateUf8_([&](uf8::UserUf8Map& u) {
        auto p = uf8EditFieldPtrs_(u, kind, strip, bank);
        if (p.invert) *p.invert = !*p.invert;
    });
}

void setUf8VPotMode_(int strip, int bank, uf8::VPotMode mode)
{
    mutateUf8_([&](uf8::UserUf8Map& u) {
        u.banks.banks[g_uf8EditingFaderBank][bank][strip].vpotMode = mode;
    });
}

// Rotary step-cycle list for a UF8 V-Pot (VPotMode::StepCycle). Reader +
// single-writer, mirroring slotPushSteps_/setSlotPushSteps_ for UC1 buttons.
std::vector<uf8::PushStep> uf8VpotSteps_(int strip, int bank)
{
    if (g_editingMatch.empty()) return {};
    for (const auto& m : uf8::user_plugins::get().maps) {
        if (m.match != g_editingMatch) continue;
        return m.uf8.banks.banks[g_uf8EditingFaderBank][bank][strip].vpotSteps;
    }
    return {};
}

void setUf8VpotSteps_(int strip, int bank, std::vector<uf8::PushStep> steps)
{
    mutateUf8_([steps = std::move(steps), strip, bank]
               (uf8::UserUf8Map& u) mutable {
        u.banks.banks[g_uf8EditingFaderBank][bank][strip].vpotSteps =
            std::move(steps);
    });
}

// ---- Shared push / step-cycle list editor ---------------------------------
// One implementation for every surface that curates a PushStep list: the UF8
// V-Pot step cycle and the UF1 soft-key push cycle both draw this. (The UC1
// button editor predates it and keeps its own copy — it has the extra
// "canonical list ⇒ store nothing" rule, where an empty list means auto-cycle;
// on UF8/UF1 an empty list means something else entirely, so the rule can't be
// shared.) `idScope` uniquifies the widget ids AND the drag-drop payload,
// `addKey` keys the "+ Add step" picker state so switching controls resets it,
// `boundParam` (-1 = none) is the control's own param — its discrete options
// are materialised as the starting list so the cycle is visible and orderable
// from the first frame. read/write own the persistence.
// ⇨ THE DISCRETE-PARAM LIST IS BUILT ONCE, NOT PER FRAME. "+ Add step" walked
// every parameter of the plug-in on every single frame the menu was open, asking
// REAPER for each one's name and step sizes. On a FabFilter Pro-Q that is six
// hundred parameters times two API calls, sixty times a second, and the whole
// window went to treacle while the menu stood open — plus a visible wait the
// first time it opened (Frank 2026-09-04: "alles wird total unresponsive").
// Cached per (track, FX, parameter count, map), which covers every way the
// answer can change: another plug-in, another instance, a reloaded map.
struct AddStepCatalog_ {
    MediaTrack* tr     = nullptr;
    int         fxIdx  = -1;
    int         pcount = -1;
    std::string match;
    bool        live   = false;
    std::vector<std::pair<int, std::string>> params;   // with names
};
static AddStepCatalog_ g_addStepCatalog;

// ⇨ STEPLESS PARAMETERS TOO, WITH A LIVE PLUG-IN (Frank 22.12.2026, creal's
// Pro-Q 4 "Slope"): a parameter REAPER reports as continuous can still take a
// step, the value it has now in the plug-in ("Add current value"). Without a
// live instance there is no value to take, so the snapshot keeps to options.
static const std::vector<std::pair<int, std::string>>&
stepParamsFor_(const EditingFx& fx, const uf8::UserPluginMap* editing,
               int pcount)
{
    const std::string match = editing ? editing->match : std::string();
    if (g_addStepCatalog.tr == (fx.ok ? fx.tr : nullptr)
        && g_addStepCatalog.fxIdx  == (fx.ok ? fx.fxIdx : -1)
        && g_addStepCatalog.pcount == pcount
        && g_addStepCatalog.live   == fx.ok
        && g_addStepCatalog.match  == match)
        return g_addStepCatalog.params;

    g_addStepCatalog.tr     = fx.ok ? fx.tr : nullptr;
    g_addStepCatalog.fxIdx  = fx.ok ? fx.fxIdx : -1;
    g_addStepCatalog.pcount = pcount;
    g_addStepCatalog.live   = fx.ok;
    g_addStepCatalog.match  = match;
    g_addStepCatalog.params.clear();
    for (int p = 0; p < pcount; ++p) {
        int opts = 0;
        if (fx.ok) {
            double sz = 0.0, a = 0.0, b = 0.0; bool isT = false;
            if (TrackFX_GetParameterStepSizes(fx.tr, fx.fxIdx, p,
                                              &sz, &a, &b, &isT)) {
                if (isT)                        opts = 2;
                else if (sz > 0.0 && sz < 1.0) {
                    opts = uf8::numStepsFor((float)sz);
                    if (opts > 64) opts = 0;    // continuous, not an option list
                }
            }
        } else if (editing) {
            for (const auto& pi : editing->paramSnapshot)
                if (pi.vst3Param == p) { opts = pi.wasEnum ? 2 : 0; break; }
        }
        if (opts < 2 && !fx.ok) continue;
        char pn[96] = {0};
        if (editing) paramNameFor_(*editing, fx, p, pn, sizeof(pn));
        if (isReaperMidiParam_(pn)) continue;
        g_addStepCatalog.params.emplace_back(p, pn[0] ? pn : "(param)");
    }
    return g_addStepCatalog.params;
}

uf8::VPotPolarity getUf8VPotPolarity_(int strip, int bank)
{
    if (g_editingMatch.empty()) return uf8::VPotPolarity::Unipolar;
    for (const auto& m : uf8::user_plugins::get().maps) {
        if (m.match != g_editingMatch) continue;
        return m.uf8.banks.banks[g_uf8EditingFaderBank][bank][strip].polarity;
    }
    return uf8::VPotPolarity::Unipolar;
}

void setUf8VPotPolarity_(int strip, int bank, uf8::VPotPolarity p)
{
    mutateUf8_([&](uf8::UserUf8Map& u) {
        u.banks.banks[g_uf8EditingFaderBank][bank][strip].polarity = p;
    });
}

void setUf8DefaultNorm_(int strip, int bank, double norm)
{
    if (norm < 0.0) norm = 0.0; if (norm > 1.0) norm = 1.0;
    mutateUf8_([&](uf8::UserUf8Map& u) {
        u.banks.banks[g_uf8EditingFaderBank][bank][strip].defaultNorm = norm;
    });
}

// Names the PARAMETER, not just this V-Pot (v13) — the same name then shows on
// the UC1 and the UF1. The cell's own label is cleared so it can't shadow the
// shared one. Unbound cell → nothing to name, keep the old slot-local behaviour.
void setUf8Label_(int strip, int bank, const std::string& label)
{
    std::string trimmed = label;
    // 12, the HW-confirmed zone width (52ac0dd). This writes the SHARED
    // per-parameter name, so a 7 here cut a name that the UF1's own field
    // happily takes at 11/13 — the same string, two different limits.
    if (trimmed.size() > 12) trimmed.resize(12);
    int param = -1;
    if (!g_editingMatch.empty()) {
        for (const auto& m : uf8::user_plugins::get().maps) {
            if (m.match != g_editingMatch) continue;
            param = m.uf8.banks.banks[g_uf8EditingFaderBank][bank][strip].vst3Param;
            break;
        }
    }
    if (param < 0) {
        mutateUf8_([&](uf8::UserUf8Map& u) {
            u.banks.banks[g_uf8EditingFaderBank][bank][strip].label = trimmed;
        });
        return;
    }
    auto cat = uf8::user_plugins::get();          // copy
    for (auto& m : cat.maps) {
        if (m.match != g_editingMatch) continue;
        uf8::user_plugins::setParamLabel(m, param, trimmed);
        m.uf8.banks.banks[g_uf8EditingFaderBank][bank][strip].label.clear();
        uf8::user_plugins::upsert(m);   // NOT setAll — see setUf1CustomLabel_
        persistAndReport_();
        return;
    }
}

void setUf8FaderLabel_(int strip, const std::string& label)
{
    std::string trimmed = label;
    if (trimmed.size() > 12) trimmed.resize(12);
    mutateUf8_([&](uf8::UserUf8Map& u) {
        u.strips[g_uf8EditingFaderBank][strip].faderLabel = trimmed;
    });
}

// ---- UF8 V-Pot knob-travel mutators -----------------------------------
// Range clamps both ways so Min ≤ Max always holds. Sensitivity clamps
// to [0.1, 4.0] like the FX-Learn slot path.
void setUf8VPotRangeMin_(int strip, int bank, float v)
{
    if (v < 0.0f) v = 0.0f; else if (v > 1.0f) v = 1.0f;
    mutateUf8_([&](uf8::UserUf8Map& u) {
        auto& bs = u.banks.banks[g_uf8EditingFaderBank][bank][strip];
        bs.travel.rangeMin = v;
        if (bs.travel.rangeMax < v) bs.travel.rangeMax = v;
    });
}

void setUf8VPotRangeMax_(int strip, int bank, float v)
{
    if (v < 0.0f) v = 0.0f; else if (v > 1.0f) v = 1.0f;
    mutateUf8_([&](uf8::UserUf8Map& u) {
        auto& bs = u.banks.banks[g_uf8EditingFaderBank][bank][strip];
        bs.travel.rangeMax = v;
        if (bs.travel.rangeMin > v) bs.travel.rangeMin = v;
    });
}

void setUf8VPotSensitivity_(int strip, int bank, float v)
{
    if (v < 0.01f) v = 0.01f; else if (v > 4.0f) v = 4.0f;
    mutateUf8_([&](uf8::UserUf8Map& u) {
        auto& bs = u.banks.banks[g_uf8EditingFaderBank][bank][strip];
        bs.travel.sensitivity = v;
    });
}

void setUf8VPotCurvePoints_(int strip, int bank,
                            std::vector<std::pair<float, float>> pts)
{
    mutateUf8_([pts = std::move(pts), strip, bank](uf8::UserUf8Map& u) {
        auto& bs = u.banks.banks[g_uf8EditingFaderBank][bank][strip];
        bs.travel.curvePoints = pts;
    });
}

bool fetchUf8VPotTravel_(int strip, int bank, uf8::KnobTravel& out)
{
    if (g_editingMatch.empty()) return false;
    for (const auto& m : uf8::user_plugins::get().maps) {
        if (m.match != g_editingMatch) continue;
        out = m.uf8.banks.banks[g_uf8EditingFaderBank][bank][strip].travel;
        return true;
    }
    return false;
}

// ---- Knob "feel" presets (FX-Learn right-click) --------------------------
// Five named, globally-persisted bundles of the per-slot tuning fields
// (invert / range / sensitivity / curve / polarity / push-reset), reusable
// across knobs + plug-ins (KnobFeelPresets). UC1 knob adapters here; the
// shared menu + name modal are surface-neutral. UF8 V-Pot adapters live next
// to the UF8 popup. Frank 2026-06-02.

feel_presets::KnobFeel feelFromLinkSlot_(int linkIdx)
{
    feel_presets::KnobFeel f;
    uf8::UserLinkSlot s{};
    if (fetchSlotSnapshot_(linkIdx, s)) {
        const uf8::SlotLayer& lay = editLayerRef_(s);
        f.inverted    = lay.inverted;
        f.rangeMin    = lay.rangeMin;
        f.rangeMax    = lay.rangeMax;
        f.sensitivity = lay.sensitivity;
        f.curvePoints = lay.curvePoints;
        f.polarity    = lay.polarity;
        f.defaultNorm = lay.defaultNorm;
    }
    return f;
}

void applyFeelToLinkSlot_(int linkIdx, const feel_presets::KnobFeel& f)
{
    if (g_editingMatch.empty() || linkIdx < 0) return;
    auto cat = uf8::user_plugins::get();
    for (auto& m : cat.maps) {
        if (m.match != g_editingMatch) continue;
        for (auto& s : m.slots) {
            if (s.linkIdx == linkIdx) {
                uf8::SlotLayer& lay = editLayerRef_(s);
                lay.inverted    = f.inverted;
                lay.rangeMin    = f.rangeMin;
                lay.rangeMax    = f.rangeMax;
                lay.sensitivity = f.sensitivity;
                lay.curvePoints = f.curvePoints;
                lay.polarity    = f.polarity;
                lay.defaultNorm = f.defaultNorm;
                uf8::user_plugins::upsert(m);
                persistAndReport_();
                return;
            }
        }
        break;
    }
}

// Apply one feel bundle to EVERY mapped slot in the current FX-learn map, on the
// layer being edited. Frank 2026-08-02: "apply current feel to all" — unify the
// whole map's knob feel from the current mapping in one action. Returns the slot
// count touched. One upsert + persist for the whole map (not per slot).
int applyFeelToAllSlots_(const feel_presets::KnobFeel& f)
{
    if (g_editingMatch.empty()) return 0;
    auto cat = uf8::user_plugins::get();
    int n = 0;
    for (auto& m : cat.maps) {
        if (m.match != g_editingMatch) continue;
        for (auto& s : m.slots) {
            uf8::SlotLayer& lay = editLayerRef_(s);
            lay.inverted    = f.inverted;
            lay.rangeMin    = f.rangeMin;
            lay.rangeMax    = f.rangeMax;
            lay.sensitivity = f.sensitivity;
            lay.curvePoints = f.curvePoints;
            lay.polarity    = f.polarity;
            lay.defaultNorm = f.defaultNorm;
            ++n;
        }
        uf8::user_plugins::upsert(m);
        persistAndReport_();
        break;
    }
    return n;
}

// Copy the Normal-layer mapping of every slot into the layer currently being
// edited (Option/Control). Lets the user seed an overlay from the Normal set
// and then tweak only the controls that differ. No-op on the Normal tab.
void copyNormalToEditLayer_()
{
    if (g_editingMatch.empty() || g_fxLearnEditLayer == uf8::FxLayer::Normal)
        return;
    auto cat = uf8::user_plugins::get();
    for (auto& m : cat.maps) {
        if (m.match != g_editingMatch) continue;
        for (auto& s : m.slots) {
            uf8::SlotLayer base = s;   // slice-copy the Normal/base layer
            editLayerRef_(s) = base;
        }
        uf8::user_plugins::upsert(m);
        persistAndReport_();
        break;
    }
}

// UF8 V-Pot adapters — same feel bundle, addressed by (strip, bank) under the
// current editing fader bank. Read via the existing travel/polarity getters +
// a direct walk for invert/push-reset; write via the existing per-field
// setters + mutateUf8_ for invert.
feel_presets::KnobFeel feelFromUf8VPot_(int strip, int bank)
{
    feel_presets::KnobFeel f;
    uf8::KnobTravel t{};
    if (fetchUf8VPotTravel_(strip, bank, t)) {
        f.rangeMin    = t.rangeMin;
        f.rangeMax    = t.rangeMax;
        f.sensitivity = t.sensitivity;
        f.curvePoints = t.curvePoints;
    }
    f.polarity = getUf8VPotPolarity_(strip, bank);
    if (!g_editingMatch.empty()) {
        for (const auto& m : uf8::user_plugins::get().maps) {
            if (m.match != g_editingMatch) continue;
            const auto& bs =
                m.uf8.banks.banks[g_uf8EditingFaderBank][bank][strip];
            f.inverted    = bs.inverted;
            f.defaultNorm = bs.defaultNorm;
            break;
        }
    }
    return f;
}

void applyFeelToUf8VPot_(int strip, int bank, const feel_presets::KnobFeel& f)
{
    // One direct mutate (not the per-field setters): setUf8VPotRangeMin_
    // clamp-reorders rangeMax, so chaining the setters could leave the range
    // wrong and partially overwrite an existing feel. Assign every field
    // outright, mirroring applyFeelToLinkSlot_.
    mutateUf8_([&](uf8::UserUf8Map& u) {
        auto& s = u.banks.banks[g_uf8EditingFaderBank][bank][strip];
        s.inverted           = f.inverted;
        s.defaultNorm        = f.defaultNorm;
        s.polarity           = f.polarity;
        s.travel.rangeMin    = f.rangeMin;
        s.travel.rangeMax    = f.rangeMax;
        s.travel.sensitivity = f.sensitivity;
        s.travel.curvePoints = f.curvePoints;
    });
}

// UF1 V-Pot adapters — same feel bundle, addressed by (softKeys, pos) in the
// map being edited. The UF1 map is layer-free, so the slot IS the layer: no
// editLayerRef_, no bank. Reading a position that carries no slot yields the
// default-constructed bundle, which is exactly "untouched feel".
// Slot-level pair — used by the Settings adapters below AND by the HUD's
// match-based mutators, which cannot go through g_editingMatch.
feel_presets::KnobFeel feelFromUf1Slot_(const uf8::UserUf1Slot& s)
{
    feel_presets::KnobFeel f;
    f.inverted    = s.inverted;
    f.rangeMin    = s.rangeMin;
    f.rangeMax    = s.rangeMax;
    f.sensitivity = s.sensitivity;
    f.curvePoints = s.curvePoints;
    f.polarity    = s.polarity;
    f.defaultNorm = s.defaultNorm;
    return f;
}
void applyFeelToUf1Slot_(uf8::UserUf1Slot& s, const feel_presets::KnobFeel& f)
{
    // Assign every field outright, like applyFeelToUf8VPot_ — chaining the
    // per-field setters lets a clamp reorder the range mid-apply.
    s.inverted    = f.inverted;
    s.rangeMin    = f.rangeMin;
    s.rangeMax    = f.rangeMax;
    s.sensitivity = f.sensitivity;
    s.curvePoints = f.curvePoints;
    s.polarity    = f.polarity;
    s.defaultNorm = f.defaultNorm;
}

feel_presets::KnobFeel feelFromUf1_(bool softKeys, int pos)
{
    const auto* v = uf1EditStream_(softKeys);
    const uf8::UserUf1Slot* s = v ? uf8::uf1SlotAt(*v, pos) : nullptr;
    return s ? feelFromUf1Slot_(*s) : feel_presets::KnobFeel{};
}

void applyFeelToUf1_(bool softKeys, int pos, const feel_presets::KnobFeel& f)
{
    mutateUf1_([&](uf8::UserUf1Map& u) {
        applyFeelToUf1Slot_(uf1SlotRef_(u, softKeys, pos), f);
    });
}

// Deferred name-entry modal for "Save feel to → slot". Staged like the curve
// editor (openCurveEditor_) so the right-click popup closes cleanly first.
struct FeelNamePrompt {
    bool                   requestOpen = false;
    bool                   focusNext   = false;
    int                    slot        = -1;
    char                   buf[48]     = {};
    feel_presets::KnobFeel pending{};
};
FeelNamePrompt g_feelNamePrompt;

void requestFeelSave_(int slot, const feel_presets::KnobFeel& feel,
                      const char* seedName)
{
    g_feelNamePrompt.slot    = slot;
    g_feelNamePrompt.pending = feel;
    std::strncpy(g_feelNamePrompt.buf, seedName ? seedName : "",
                 sizeof(g_feelNamePrompt.buf) - 1);
    g_feelNamePrompt.buf[sizeof(g_feelNamePrompt.buf) - 1] = '\0';
    g_feelNamePrompt.requestOpen = true;
}

// Fader knob-travel helpers intentionally absent — see comment on
// UserUf8StripBinding for the rationale (reverted 2026-05-26).

// Per-binding colour read / write. V-Pot no longer carries a colour
// (Frank 2026-05-13: "V-Pot Farbe raus, bringt nichts.") — the LCD
// strip-colour-bar uses stripColour read via getUf8StripColour_ below.
// Frank 2026-05-16: Solo/Cut/Sel become bank-aware along with the rest
// of the strip controls, so colours are now per (bank, strip) too.
// 0 = no override (LED uses class default).
uint32_t getUf8Colour_(int kind, int strip, int bank)
{
    if (g_editingMatch.empty()) return 0;
    for (const auto& m : uf8::user_plugins::get().maps) {
        if (m.match != g_editingMatch) continue;
        const auto& u = m.uf8;
        switch (kind) {
            case 3 /*SoloBtn*/: return u.strips[g_uf8EditingFaderBank][strip].soloColour;
            case 4 /*CutBtn*/:  return u.strips[g_uf8EditingFaderBank][strip].cutColour;
            case 5 /*SelBtn*/:  return u.strips[g_uf8EditingFaderBank][strip].selColour;
            // Cases 6/7 (BankLeft/BankRight) removed 2026-05-17.
            default: return 0;
        }
    }
    return 0;
}

void setUf8Colour_(int kind, int strip, int bank, uint32_t rgb)
{
    rgb &= 0x00FFFFFFu;
    mutateUf8_([&](uf8::UserUf8Map& u) {
        switch (kind) {
            case 3: u.strips[g_uf8EditingFaderBank][strip].soloColour = rgb; break;
            case 4: u.strips[g_uf8EditingFaderBank][strip].cutColour  = rgb; break;
            case 5: u.strips[g_uf8EditingFaderBank][strip].selColour  = rgb; break;
        }
    });
}

// Strip colour bar — per (bank, strip). Drives the LCD's coloured
// stripe under the V-Pot (Frank 2026-05-13: "Farbe für Farbbalken auf
// UF8 Display"). 0 = no override (falls back to bank-track colour).
uint32_t getUf8StripColour_(int strip, int bank)
{
    if (g_editingMatch.empty()) return 0;
    for (const auto& m : uf8::user_plugins::get().maps) {
        if (m.match != g_editingMatch) continue;
        return m.uf8.banks.banks[g_uf8EditingFaderBank][bank][strip].stripColour & 0x00FFFFFFu;
    }
    return 0;
}
void setUf8StripColour_(int strip, int bank, uint32_t rgb)
{
    rgb &= 0x00FFFFFFu;
    mutateUf8_([&](uf8::UserUf8Map& u) {
        u.banks.banks[g_uf8EditingFaderBank][bank][strip].stripColour = rgb;
    });
}

// Per-bank TopSoftKey LED appearance. Plugin Mode reads these to
// drive bank-N's TopSoftKey-N selector LED (active = Bright, inactive
// = Dim, both fixed; only the colour and label are user-set).
uint32_t getUf8TopSoftKeyColour_(int bank)
{
    if (g_editingMatch.empty()) return 0xFFFFFFu;
    for (const auto& m : uf8::user_plugins::get().maps) {
        if (m.match != g_editingMatch) continue;
        return m.uf8.topSoftKeyLeds[bank].colour & 0x00FFFFFFu;
    }
    return 0xFFFFFFu;
}
std::string getUf8TopSoftKeyLabel_(int bank)
{
    if (g_editingMatch.empty()) return {};
    for (const auto& m : uf8::user_plugins::get().maps) {
        if (m.match != g_editingMatch) continue;
        return m.uf8.topSoftKeyLeds[bank].label;
    }
    return {};
}
void setUf8TopSoftKeyColour_(int bank, uint32_t rgb)
{
    rgb &= 0x00FFFFFFu;
    mutateUf8_([&](uf8::UserUf8Map& u) {
        u.topSoftKeyLeds[bank].colour = rgb;
    });
}
void setUf8TopSoftKeyLabel_(int bank, std::string lbl)
{
    if (lbl.size() > 16) lbl.resize(16);
    mutateUf8_([&](uf8::UserUf8Map& u) {
        u.topSoftKeyLeds[bank].label = std::move(lbl);
    });
}

// Fill all 8 strips' colour bars in the given bank with a single
// colour (Frank 2026-05-13: "rechtsklickmenu -> fill all").
void fillAllStripColours_(int bank, uint32_t rgb)
{
    rgb &= 0x00FFFFFFu;
    mutateUf8_([&](uf8::UserUf8Map& u) {
        for (int s = 0; s < 8; ++s) {
            u.banks.banks[g_uf8EditingFaderBank][bank][s].stripColour = rgb;
        }
    });
}

// ---- UC1 mockup as the FX-Learn schematic --------------------------------
//
// Each entry binds a position on the UC1 face to an SSL 360 Link slot.
// Coordinates match drawUc1Face_ exactly (cx/cy in canvas-local coords;
// for knobs use the centre + radius, for toggles/btns use top-left + w/h).
//
// Domain tags drive the dim mask: when the user is editing a CS map,
// Domain::ChannelStrip controls render in their full state-aware colour,
// Domain::BusComp controls disappear under a 30 % alpha overlay and
// register no hits (their per-control InvisibleButton is skipped).
//
// linkIdx values cross-reference kSsl360LinkSlots (CS) and
// kSsl360LinkBcSlots (BC) — same indices used by the canonical built-in
// PluginMap and by the now-obsolete kCsPads/kBcPads tables below.
//
// Slots without a UC1 control (Fader, Pan, Width, Output Trim, Bypass,
// QA1..6, SAT, SAT.I, GRP for CS; Bypass, GRP for BC) are out of scope
// for this commit. They can still be edited via the master view's text
// fields; a future "extras tray" can add them as small tiles.
struct Uc1Control {
    enum Kind : uint8_t { Knob, Toggle, DynBtn };
    Kind        kind;
    int         linkIdx;
    uf8::Domain domain;
    float       cx, cy;        // knob centre; toggle/btn top-left
    float       r;             // knob radius (0 for toggle/btn)
    float       w, h;          // toggle/btn box (0 for knob)
    uint32_t    cap;           // accent colour (RedHF / GreenHMF / …)
    const char* label;         // 4-char overlay; "" to skip
};

// Colour palette mirrors drawUc1Face_'s constants.
constexpr uint32_t kCapRed   = 0xC03038FF;  // HF Gain
constexpr uint32_t kCapGreen = 0x408840FF;  // HMF Gain + Q
constexpr uint32_t kCapBlue  = 0x4070C0FF;  // LMF Gain + Q
constexpr uint32_t kCapGrey  = 0x6A707CFF;  // filters + dynamics
constexpr uint32_t kCapBlack = 0x101418FF;  // LF Gain + Freq
constexpr uint32_t kCapBC    = 0x2A4870FF;  // Bus-Comp section

// Coords match drawUc1Face_ — see the function for the layout reasoning.
// Column anchors: kColLx=12, kColCx=250, kColRx=618. BC knobs c1x=370,
// c2x=490; cInL=310, cInR=550.
constexpr Uc1Control kUc1Controls[] = {
    // ---- LEFT COLUMN — CS Filters + EQ ----------------------------------
    // 2026-05-22: EQ knobs shifted inward (col1 60→70 / col2 170→162) and
    // BELL/TYPE/IN toggles enlarged (28×14 → 34×18); coordinates here
    // mirror drawUc1Face_'s new layout so the green overlay rings line
    // up with the painted controls.
    // 2026-06-16: two clean EQ columns matching the Learn-HUD face — col1
    // (GAIN/Q) cx=82, col2 (FREQ+Hi-Pass+BELL+IN/TYPE) cx=162. Toggles 34×18
    // centred on col2 (bx=145). Upper EQ (HF/HMF) spread so HF↔HMF = LMF↔LF.
    // Filters
    { Uc1Control::Knob,    6, uf8::Domain::ChannelStrip,
      82, 44,  20, 0, 0, kCapGrey,  "LPF" },
    { Uc1Control::Knob,    7, uf8::Domain::ChannelStrip,
      162, 70, 20, 0, 0, kCapGrey,  "HPF" },

    // HF band (red caps)
    { Uc1Control::Toggle,  8, uf8::Domain::ChannelStrip,
      145, 140, 0, 34, 18, 0, "HFBL" },
    { Uc1Control::Knob,    9, uf8::Domain::ChannelStrip,
      82,  160, 20, 0, 0, kCapRed,  "HFGN" },
    { Uc1Control::Knob,   10, uf8::Domain::ChannelStrip,
      162, 188, 20, 0, 0, kCapRed,  "HFFQ" },

    // HMF band (green caps)
    { Uc1Control::Knob,   11, uf8::Domain::ChannelStrip,
      82,  260, 20, 0, 0, kCapGreen, "HMFG" },
    { Uc1Control::Knob,   12, uf8::Domain::ChannelStrip,
      162, 288, 20, 0, 0, kCapGreen, "HMFF" },
    { Uc1Control::Knob,   13, uf8::Domain::ChannelStrip,
      82,  328, 20, 0, 0, kCapGreen, "HMFQ" },

    // EQ Type / EQ In toggles (side by side at the HMF|LMF divider; IN on col2)
    { Uc1Control::Toggle, 14, uf8::Domain::ChannelStrip,
      183, 370, 0, 34, 18, 0, "EQTY" },
    { Uc1Control::Toggle, 15, uf8::Domain::ChannelStrip,
      145, 370, 0, 34, 18, 0, "EQIN" },

    // LMF band (blue caps)
    { Uc1Control::Knob,   16, uf8::Domain::ChannelStrip,
      82,  430, 20, 0, 0, kCapBlue,  "LMFG" },
    { Uc1Control::Knob,   17, uf8::Domain::ChannelStrip,
      162, 458, 20, 0, 0, kCapBlue,  "LMFF" },
    { Uc1Control::Knob,   18, uf8::Domain::ChannelStrip,
      82,  498, 20, 0, 0, kCapBlue,  "LMFQ" },

    // LF band (black caps)
    { Uc1Control::Knob,   19, uf8::Domain::ChannelStrip,
      162, 558, 20, 0, 0, kCapBlack, "LFFQ" },
    { Uc1Control::Knob,   20, uf8::Domain::ChannelStrip,
      82,  598, 20, 0, 0, kCapBlack, "LFGN" },
    { Uc1Control::Toggle, 21, uf8::Domain::ChannelStrip,
      145, 620, 0, 34, 18, 0, "LFBL" },

    // ---- CENTRE COLUMN — Input/Output Gain (CS, physically on BC strip) -
    // Input-Gain knob (UC1 0x0C) → CS Input Trim slot (linkIdx 4). Same
    // slot as the Channel-IN button on the right column — clicking either
    // binds the same param; the ImGui ID is uniquified via cx/cy in
    // drawUc1Control_ so they don't collide.
    // Output-Gain knob (UC1 0x16) → CS Fader Level slot (linkIdx 1). Only
    // exists on the SSL 360 Link CS canonical topology; user-CS maps that
    // omit this slot will render it as ghost (off-domain). Coordinates
    // mirror drawUc1Face_'s kInOutCxL/kInOutCxR/kInOutY (310/550, 358).
    { Uc1Control::Knob,    4, uf8::Domain::ChannelStrip,
      310, 376, 20, 0, 0, kCapGrey, "IN G" },
    { Uc1Control::Knob,    1, uf8::Domain::ChannelStrip,
      550, 376, 20, 0, 0, kCapGrey, "OUT G" },

    // ---- CENTRE COLUMN — BC ---------------------------------------------
    // Threshold, Make-Up, Attack, Release, Ratio, S/C HPF, Mix.
    // Row spacing 62→68 px per drawUc1Face_ 2026-05-22.
    { Uc1Control::Knob,    1, uf8::Domain::BusComp,
      370, 172, 20, 0, 0, kCapBC, "THR" },
    { Uc1Control::Knob,    2, uf8::Domain::BusComp,
      490, 172, 20, 0, 0, kCapBC, "MAKE" },
    { Uc1Control::Knob,    3, uf8::Domain::BusComp,
      370, 240, 20, 0, 0, kCapBC, "ATK" },
    { Uc1Control::Knob,    4, uf8::Domain::BusComp,
      490, 240, 20, 0, 0, kCapBC, "REL" },
    { Uc1Control::Knob,    5, uf8::Domain::BusComp,
      370, 308, 20, 0, 0, kCapBC, "RAT" },
    // BC IN = compressor in/out toggle = BC linkIdx 0 (Bypass). 40×40 like the
    // CS channel IN, centred on c2x (490) at the RATIO row.
    { Uc1Control::Toggle,  0, uf8::Domain::BusComp,
      470, 288, 0, 40, 40, 0, "IN" },
    { Uc1Control::Knob,    6, uf8::Domain::BusComp,
      370, 376, 20, 0, 0, kCapBC, "S/C" },
    { Uc1Control::Knob,    7, uf8::Domain::BusComp,
      490, 376, 20, 0, 0, kCapBC, "MIX" },

    // ---- RIGHT COLUMN — CS Comp + Gate + Channel ------------------------
    // Comp section
    { Uc1Control::DynBtn, 24, uf8::Domain::ChannelStrip,
      772, 24,  0, 66, 22, 0, "C ATK" },     // FAST ATK
    { Uc1Control::DynBtn, 25, uf8::Domain::ChannelStrip,
      772, 50,  0, 66, 22, 0, "C PK" },      // PEAK
    // 2026-06-16: two columns like the EQ — col1 (rc1=678) Ratio/Release/IN/
    // Range/Release/Expand/Fast, col2 (rc2=774) Threshold/Threshold/Hold + GR
    // LEDs. DYN(IN) + LEDs centred between Comp Release and Gate Range.
    { Uc1Control::Knob,   26, uf8::Domain::ChannelStrip,
      678, 100, 20, 0, 0, kCapGrey, "C RAT" },
    { Uc1Control::Knob,   27, uf8::Domain::ChannelStrip,
      774, 128, 20, 0, 0, kCapGrey, "C THR" },
    { Uc1Control::Knob,   28, uf8::Domain::ChannelStrip,
      678, 168, 20, 0, 0, kCapGrey, "C REL" },

    // DYN IN toggle → col1 (34×22, centred y=246)
    { Uc1Control::Toggle, 22, uf8::Domain::ChannelStrip,
      661, 235, 0, 34, 22, 0, "DYN" },

    // Gate section
    { Uc1Control::Knob,   29, uf8::Domain::ChannelStrip,
      678, 324, 20, 0, 0, kCapGrey, "G RNG" },
    { Uc1Control::Knob,   30, uf8::Domain::ChannelStrip,
      774, 352, 20, 0, 0, kCapGrey, "G THR" },
    { Uc1Control::Knob,   31, uf8::Domain::ChannelStrip,
      678, 392, 20, 0, 0, kCapGrey, "G REL" },
    { Uc1Control::Knob,   32, uf8::Domain::ChannelStrip,
      774, 420, 20, 0, 0, kCapGrey, "G HLD" },
    { Uc1Control::DynBtn, 33, uf8::Domain::ChannelStrip,
      645, 462, 0, 66, 22, 0, "G/E" },       // EXPAND → col1
    { Uc1Control::DynBtn, 34, uf8::Domain::ChannelStrip,
      645, 488, 0, 66, 22, 0, "G ATK" },     // GATE FAST ATK → col1

    // Channel section — Polarity, S/C Listen, Channel-IN (de-crowded, 96×26)
    { Uc1Control::DynBtn,  5, uf8::Domain::ChannelStrip,
      632, 540, 0, 96, 26, 0, "POL" },        // Polarity (Ø)
    { Uc1Control::DynBtn, 36, uf8::Domain::ChannelStrip,
      632, 574, 0, 96, 26, 0, "S/C L" },     // S/C Listen
    // Channel-IN = CS in/out toggle = CS Bypass slot (linkIdx 0). 40×40.
    { Uc1Control::Toggle,  0, uf8::Domain::ChannelStrip,
      776.0f, 547.0f, 0, 40, 40, 0, "IN" },  // Channel In → Bypass
};

// Does this Link slot have a control on the UC1 face (for this domain)? The one
// answer for the "Also mapped — off-face" list and for the listen auto-advance,
// read from the same table the schematic draws.
bool linkIdxOnUc1Face_(uf8::Domain d, int linkIdx)
{
    for (const auto& c : kUc1Controls)
        if (c.domain == d && c.linkIdx == linkIdx) return true;
    return false;
}

constexpr int kUc1ControlsCount =
    sizeof(kUc1Controls) / sizeof(kUc1Controls[0]);

// ---- Learn-HUD publishers (read-only milestone) -----------------------
// Section a UC1 control belongs to — used by the HUD's grouped text list. The
// schematic groups controls by source order + comment banners; this mirrors
// those banners by silk label so the grouping is a single, compact source of
// truth (no per-row struct field to keep in sync). BusComp is one group.
const char* hudSectionFor_(const Uc1Control& c)
{
    if (c.domain == uf8::Domain::BusComp) return "Bus Comp";
    const char* L = c.label ? c.label : "";
    auto eq = [&](const char* s) { return std::strcmp(L, s) == 0; };
    if (eq("LPF") || eq("HPF")) return "Filter";
    if (eq("C ATK") || eq("C PK") || eq("C RAT") || eq("C THR") ||
        eq("C REL") || eq("DYN")) return "Dynamics";
    if (eq("G RNG") || eq("G THR") || eq("G REL") || eq("G HLD") ||
        eq("G/E")   || eq("G ATK")) return "Gate";
    if (eq("IN G") || eq("OUT G") || eq("POL") || eq("S/C L") || eq("IN"))
        return "I/O & Channel";
    return "EQ";   // all remaining CS controls are EQ bands / Type / EQ-In
}

// Build the static UC1 control geometry the companion HUD renders. Header line
// "UC1;<W>;<H>" then one line per control:
//   "<idx>;<shape>;<cx>;<cy>;<r>;<w>;<h>;<dom>;<label>;<section>;<cap>;<legend>"
// Coords are pixels in the schematic's WxH space; the Lua normalises by W/H so
// it scales to any window size. shape 0=knob 1=toggle 2=dynbtn; dom 'c'=Channel
// Strip 'b'=Bus Comp; section groups controls for the HUD's text list; cap = SSL
// accent colour RGBA (0 for toggles/btns); legend = short scribble label. Static —
// published once when the HUD turns on; reads kUc1Controls so the HUD geometry
// never drifts from the Settings schematic.
// Internal helper (lives in the anon namespace beside kUc1Controls); exported
// through the reasixty_hudGeometryUc1 trampoline at file end.
std::string hudGeometryUc1_()
{
    std::string s = "UC1;860;660\n";
    // Left-column label = the canonical SSL 360 Link slot name ("HF Gain",
    // "Comp Ratio", "Gate Range") — exactly what the mockup / FX-Learn param
    // list show. The kUc1Controls `.label` field carries terse silk-style
    // abbreviations that don't appear anywhere on the real surface, so we
    // resolve the proper name from the canonical topology and fall back to the
    // control's own label only if a slot is missing.
    const uf8::PluginMap* csTopo = canonicalTopology_(uf8::Domain::ChannelStrip);
    const uf8::PluginMap* bcTopo = canonicalTopology_(uf8::Domain::BusComp);
    char buf[200];
    for (int i = 0; i < kUc1ControlsCount; ++i) {
        const Uc1Control& c = kUc1Controls[i];
        const int shape = (c.kind == Uc1Control::Knob)   ? 0
                        : (c.kind == Uc1Control::Toggle) ? 1 : 2;
        const bool isBc = (c.domain == uf8::Domain::BusComp);
        const char dom = isBc ? 'b' : 'c';
        const char* lbl = c.label ? c.label : "";
        const char* leg = c.label ? c.label : "";   // short scribble legend
        if (const uf8::PluginMap* topo = isBc ? bcTopo : csTopo) {
            if (const uf8::LinkSlot* sl = uf8::findSlotByLinkIdx(*topo, c.linkIdx)) {
                if (sl->name   && sl->name[0])   lbl = sl->name;
                if (sl->legend && sl->legend[0]) leg = sl->legend;
            }
        }
        // Trailing ;<cap>;<legend> (cap = SSL accent RGBA, 0 for toggles/btns;
        // legend = short scribble label "GAIN"/"FREQ"/"Q"). Appended AFTER
        // section so older parsers that read section greedily still work if they
        // stop at the first ';' — the HUD mockup reads cap (knob colour) + legend
        // (compact fixed label) to mirror the colour-coded hardware face.
        snprintf(buf, sizeof(buf),
                      "%d;%d;%.1f;%.1f;%.1f;%.1f;%.1f;%c;%s;%s;%u;%s\n",
                      i, shape, c.cx, c.cy, c.r, c.w, c.h, dom,
                      lbl, hudSectionFor_(c),
                      static_cast<unsigned>(c.cap), leg);
        s += buf;
    }
    return s;
}

// Display name for a HUD control — IDENTICAL to what the FX-Learn editor shows
// (its paramNameFor_ → TrackFX_GetParamName), so the two windows never disagree:
//   1. the per-layer user custom label ("Display label"), if set, else
//   2. the plug-in's own VST3 parameter name for the bound param.
// `layer` (0/1/2) makes both follow the held modifier — the custom label is read
// from the layer that actually drives the control (overlay, or Normal fallback),
// and `vst3Param` is already that layer's effective param. Main-thread-only.
std::string hudDisplayName_(MediaTrack* tr, int fx, const char* fxName,
                            int linkIdx, int layer, int vst3Param)
{
    (void)fxName;   // the plug-in is found by its key, not its name
    if (tr && fx >= 0) {
        if (const UserLinkSlot* us =
                user_plugins::lookupOwnedSlotByKey(uf8::fxPluginKey(tr, fx), linkIdx)) {
            const SlotLayer& eff = fxEffectiveLayer(*us, layer);
            if (!eff.customLabel.empty()) return eff.customLabel;
        }
    }
    char pn[256] = {0};
    if (tr && vst3Param >= 0) TrackFX_GetParamName(tr, fx, vst3Param, pn, sizeof(pn));
    return pn[0] ? std::string(pn) : std::string();
}

// Fill the dynamic HUD payloads for the active CS/BC plug-ins on the surface.
//   stateOut : "UC1;<csPresent>;<bcPresent>;<fdom>;<layer>;<csShort>;<bcShort>"
//   assignOut: one line per MAPPED control "<idx>;<paramName>;<inv>"
// Resolves params by FX identity name via uc1::lookupBindingsByName (covers
// built-in SSL maps AND user FX-Learn maps, on the active modifier layer) +
// uc1::hudParamForControl — independent of the Settings g_editingMatch editor.
// Internal helper; exported through the reasixty_hudPublishUc1 trampoline.
// focusDom: 0=none 1=CS 2=BC — the surface's focused-param domain, so the HUD
// can auto-switch its active tab to follow focus.
void hudPublishUc1_(void* csTrV, int csFx, void* bcTrV, int bcFx, int focusDom,
                    std::string& stateOut, std::string& assignOut)
{
    auto* csTr = static_cast<MediaTrack*>(csTrV);
    auto* bcTr = static_cast<MediaTrack*>(bcTrV);
    // Domain-correct resolution — mirror the UC1 surface / colour field exactly:
    // lookupBindingsOnTrack returns the CS plug-in via channelMap and the BC
    // plug-in via busCompMap (each respecting its own instance-cycle ordinal),
    // and NEVER crosses domains. The previous name-based lookupBindingsByName (now lookupBindingsByKey)
    // was domain-BLIND: for the BC target it could return a CS-mapped binding
    // (a CS user-map whose match substring also hit, or the first cache match),
    // so every BC control resolved to kParamNone → the BC the user picked with
    // the BC-encoder vanished from the mockup, and CS params bled onto BC and
    // vice versa. Resolve per-domain instead. Frank 2026-06-16.
    const bool csValid = csTr && ValidatePtr2(nullptr, csTr, "MediaTrack*");
    const bool bcValid = bcTr && ValidatePtr2(nullptr, bcTr, "MediaTrack*");
    const uc1::UC1Bindings csBind = csValid ? uc1::lookupBindingsOnTrack(csTr)
                                            : uc1::UC1Bindings{};
    const uc1::UC1Bindings bcBind = bcValid ? uc1::lookupBindingsOnTrack(bcTr)
                                            : uc1::UC1Bindings{};
    const uc1::PluginBindings* csB = csBind.channelMap;
    const uc1::PluginBindings* bcB = bcBind.busCompMap;
    const int csFxR = csBind.channelFxIdx;   // domain-correct CS fx index
    const int bcFxR = bcBind.busCompFxIdx;   // domain-correct BC fx index
    (void)csFx; (void)bcFx;                  // superseded by the per-domain idx
    char csName[512] = {0}, bcName[512] = {0};
    if (csB && csFxR >= 0) uf8::fxIdentityName(csTr, csFxR, csName, sizeof(csName));
    if (bcB && bcFxR >= 0) uf8::fxIdentityName(bcTr, bcFxR, bcName, sizeof(bcName));

    // A renamed instance shows its rename, as on the UC1 itself.
    const std::string csRn = (csB && csFxR >= 0) ? reasixty_fxUserRename(csTr, csFxR) : std::string();
    const std::string bcRn = (bcB && bcFxR >= 0) ? reasixty_fxUserRename(bcTr, bcFxR) : std::string();
    std::string csShortS = !csRn.empty() ? csRn : (csB && csB->shortName) ? csB->shortName : "";
    std::string bcShortS = !bcRn.empty() ? bcRn : (bcB && bcB->shortName) ? bcB->shortName : "";
    // ';' separates the header fields.
    for (char& c : csShortS) if (c == ';' || c == '\n') c = ' ';
    for (char& c : bcShortS) if (c == ';' || c == '\n') c = ' ';
    const char* csShort = csShortS.c_str();
    const char* bcShort = bcShortS.c_str();
    const char  fdom = (focusDom == 2) ? 'b' : (focusDom == 1) ? 'c' : 'n';
    // Held-modifier layer (0=Normal 1=Option 2=Control 3=Control+Option) — the
    // HUD shows it as a badge so a changed param list reads as "this is the
    // Option overlay", not the plug-in's own mapping. Same source the
    // display/learn resolve with.
    int layer = reasixty_fxLearnActiveLayer();
    if (layer < 0 || layer >= kNumFxLayers) layer = FxLayer::Normal;
    char head[400];
    snprintf(head, sizeof(head), "UC1;%d;%d;%c;%d;%s;%s",
                  csB ? 1 : 0, bcB ? 1 : 0, fdom, layer, csShort, bcShort);
    stateOut = head;

    assignOut.clear();
    char line[256];
    for (int i = 0; i < kUc1ControlsCount; ++i) {
        const Uc1Control& c = kUc1Controls[i];
        const bool isBc = (c.domain == uf8::Domain::BusComp);
        const uc1::PluginBindings* b = isBc ? bcB : csB;
        if (!b) continue;
        MediaTrack* tr = isBc ? bcTr : csTr;
        const int   fx = isBc ? bcFxR : csFxR;
        const bool  isButton = (c.kind != Uc1Control::Knob);
        bool inv = false;
        const int p = uc1::hudParamForControl(b, isBc, c.linkIdx, isButton, &inv);
        if (p < 0) continue;
        // On a modifier layer (Option/Control) show ONLY controls explicitly
        // overlaid on that layer — inherited fall-through-to-Normal controls
        // render unmapped, so the HUD distinguishes layer overlays from the
        // base map instead of lighting everything (b carries the active layer).
        if (!uc1::hudControlExplicitOnLayer(b, c.linkIdx)) continue;
        char pname[128] = {0};
        if (c.linkIdx == 0 && isButton) {
            snprintf(pname, sizeof(pname), "In / Bypass");
        } else {
            const char* fxn = isBc ? bcName : csName;
            const std::string nm = hudDisplayName_(tr, fx, fxn, c.linkIdx, layer, p);
            snprintf(pname, sizeof(pname), "%s", nm.c_str());
        }
        // Sanitise the field separators out of the param name.
        for (char* q = pname; *q; ++q) if (*q == ';' || *q == '\n') *q = ' ';
        snprintf(line, sizeof(line), "%d;%s;%d\n", i, pname, inv ? 1 : 0);
        assignOut += line;
    }
}

// ---- UF8 strip-grid HUD publisher (read-only) ------------------------------
// Fills the HUD's UF8 device tab. UF8 is eight uniform strips, so the HUD draws
// a strip-grid (8 columns × {V-Pot, Fader, Solo, Cut, Sel} rows) rather than an
// irregular schematic — no static geometry export needed; the Lua lays the grid
// out itself. Unlike UC1 there are NO modifier layers (removed from UF8), so no
// layer field / explicit-overlay filtering.
//
// Resolution mirrors the runtime strip dispatch (userVpotSlot_/userStripBinding_
// in main.cpp): it reads the UserUf8Map straight off the active plug-in's map —
// NOT the g_editingMatch Settings-editor state — so it works with Settings
// closed and won't hijack an open editor. faderBank/vpotBank are the live
// hardware banks the caller read from g_uf8FaderBank / g_softKeyBank. Param
// names come from TrackFX_GetParamName (identical to what the FX-Learn face +
// editor show, so the two windows never disagree). Main-thread-only.
//   stateOut : "UF8;<present>;<faderBank>;<vpotBank>;<short>"
//   assignOut: one line per MAPPED control "<strip>;<kind>;<paramName>;<inv>"
//              kind 0=V-Pot 1=Fader 2=Solo 3=Cut 4=Sel; strip 0..7.
// bootShort: when no uf8Mode map is present but a virgin FX is under the cursor,
// the caller passes its short name so the grid renders armable em-dash cells +
// a "Map <name>" banner (the CS/BC-style bootstrap). Empty = nothing to map.
// focus: the cursor IS the shown UF8 plug-in → the HUD auto-switches to the UF8
// tab. State: "UF8;<present>;<faderBank>;<vpotBank>;<boot>;<focus>;<plugNames>;<short>".
void hudPublishUf8_(void* trV, int fxIdx, const void* mapV,
                    int faderBank, int vpotBank, const char* bootShort, bool focus,
                    std::string& stateOut, std::string& assignOut, std::string& banksOut,
                    std::string& stripColsOut)
{
    auto*       tr = static_cast<MediaTrack*>(trV);
    const auto* um = static_cast<const uf8::UserPluginMap*>(mapV);
    const bool valid = um && tr && fxIdx >= 0
                     && ValidatePtr2(nullptr, tr, "MediaTrack*");
    const int fb = std::clamp(faderBank, 0, uf8::kUserUf8FaderBankCount - 1);
    const int vb = std::clamp(vpotBank,  0, uf8::kUserUf8VpotBankCount  - 1);
    // Display colour-bar colours for the active (fb,vb) bank's 8 strips —
    // "RRGGBB;..." so the HUD mockup can paint the bars (Frank 2026-06-17).
    stripColsOut.clear();
    if (valid) {
        for (int s = 0; s < 8; ++s) {
            char c[8];
            snprintf(c, sizeof(c), "%06X",
                          um->uf8.banks.banks[fb][vb][s].stripColour & 0x00FFFFFFu);
            stripColsOut += c;
            if (s < 7) stripColsOut += ';';
        }
    }
    const bool  boot = !valid && bootShort && bootShort[0];
    const char* shortNm = valid
                        ? (um->displayShort.empty() ? "" : um->displayShort.c_str())
                        : (boot ? bootShort : "");
    char head[224];
    snprintf(head, sizeof(head), "UF8;%d;%d;%d;%d;%d;%d;%s",
                  valid ? 1 : 0, fb, vb, boot ? 1 : 0,
                  (valid && focus) ? 1 : 0,
                  (valid && um->usePluginNames) ? 1 : 0, shortNm);
    stateOut = head;

    assignOut.clear();
    if (!valid) return;

    // line: "<strip>;<kind>;<paramName>;<inv>;<mode>"  (mode: V-Pot only —
    // 0=Value 1=Toggle; 0 for the strip kinds).
    auto emit = [&](int strip, int kind, int vst3Param, bool inv, int mode) {
        if (vst3Param < 0) return;
        char pn[256] = {0};
        TrackFX_GetParamName(tr, fxIdx, vst3Param, pn, sizeof(pn));
        for (char* q = pn; *q; ++q) if (*q == ';' || *q == '\n') *q = ' ';
        char line[320];
        snprintf(line, sizeof(line), "%d;%d;%s;%d;%d\n",
                      strip, kind, pn, inv ? 1 : 0, mode);
        assignOut += line;
    };

    for (int s = 0; s < 8; ++s) {
        const uf8::UserUf8BankSlot&     vp = um->uf8.banks.banks[fb][vb][s];
        const uf8::UserUf8StripBinding& st = um->uf8.strips[fb][s];
        emit(s, 0, vp.vst3Param,      vp.inverted,
             vp.vpotMode == uf8::VPotMode::Toggle ? 1 : 0);
        emit(s, 1, st.faderVst3Param, st.faderInverted, 0);
        emit(s, 2, st.soloVst3Param,  st.soloInvert,    0);
        emit(s, 3, st.cutVst3Param,   st.cutInvert,     0);
        emit(s, 4, st.selVst3Param,   st.selInvert,     0);
    }

    // V-Pot bank labels (per Top-Soft-Key bank; NOT fader-bank-scoped). 8 fields,
    // ';'-separated, sanitized — empty where no name was given.
    // Interleaved "label;RRGGBB" per bank so the HUD can show the bank colour
    // swatch (right-click → colour picker) alongside the name. The Lua splits
    // it back into label + colour tables; the label consumers still read a
    // plain string. Frank 2026-06-17.
    banksOut.clear();
    for (int b = 0; b < uf8::kUserUf8VpotBankCount; ++b) {
        std::string lbl = um->uf8.topSoftKeyLeds[b].label;
        for (char& c : lbl) if (c == ';' || c == '\n') c = ' ';
        char col[8];
        snprintf(col, sizeof(col), "%06X",
                      um->uf8.topSoftKeyLeds[b].colour & 0x00FFFFFFu);
        banksOut += lbl;
        banksOut += ';';
        banksOut += col;
        if (b + 1 < uf8::kUserUf8VpotBankCount) banksOut += ';';
    }
}

// ===== UF8 device-tab interactivity (Phase 2) ============================
// Learn / unbind / invert / fill-sequential against the LIVE UF8 plug-in map
// on the focused track, decoupled from g_editingMatch (Settings state) —
// mirrors the UC1 hud* family but targets UserUf8Map. UF8 has NO modifier
// layers (fxEffectiveVpot/Strip are identity shims).
//
// IMPORTANT: `kind` here is the HUD / publisher encoding (the same one
// hudPublishUf8_ emits + the Lua grid rows use), NOT the Settings
// Uf8Control::Kind enum:  0 = V-Pot  1 = Fader  2 = Solo  3 = Cut  4 = Sel.
//
// Banks: V-Pot is (faderBank, vpotBank, strip); Fader/Solo/Cut/Sel are only
// (faderBank, strip). The caller (onTimer) reads fb/vb live from
// g_uf8FaderBank / g_softKeyBank so the target follows Bank ←/→ + Top-Soft-Key.
// Only EXISTING UF8 (uf8Mode) maps are mutable — there is no virgin-create
// bootstrap here (the publisher only marks present=1 when a UF8 map exists).
struct Uf8HudFieldPtrs { int* param = nullptr; bool* invert = nullptr; };
static Uf8HudFieldPtrs uf8HudFieldPtrs_(uf8::UserUf8Map& u, int kind,
                                        int fb, int vb, int strip)
{
    if (fb < 0 || fb >= uf8::kUserUf8FaderBankCount) return {};
    if (strip < 0 || strip >= 8) return {};
    if (kind == 0) {                                  // V-Pot — bank-scoped
        if (vb < 0 || vb >= uf8::kUserUf8VpotBankCount) return {};
        auto& s = u.banks.banks[fb][vb][strip];
        return { &s.vst3Param, &s.inverted };
    }
    auto& st = u.strips[fb][strip];
    switch (kind) {
        case 1: return { &st.faderVst3Param, &st.faderInverted };
        case 2: return { &st.soloVst3Param,  &st.soloInvert };
        case 3: return { &st.cutVst3Param,   &st.cutInvert };
        case 4: return { &st.selVst3Param,   &st.selInvert };
    }
    return {};
}

std::string hudShortLabel_(const char* name);   // defined later in namespace uf8

// Armed UF8 learn — independent of the UC1 g_hudLearn* set (only one tab is
// active at a time, but keeping them separate avoids cross-talk).
bool        g_hudUf8LearnActive = false;
int         g_hudUf8LearnKind   = -1;
int         g_hudUf8LearnStrip  = -1;
int         g_hudUf8LearnFb     = 0;
int         g_hudUf8LearnVb     = 0;
std::string g_hudUf8LearnMatch;
int         g_hudUf8LearnTicks  = 0;
int         g_hudUf8LearnTr     = -2;
int         g_hudUf8LearnFx     = -1;
int         g_hudUf8LearnParam  = -1;
double      g_hudUf8LearnVal    = 0.0;  // that param's value when the cell armed

// ⛔ A SECOND TOUCH OF THE SAME PARAM IS A TOUCH. GetLastTouchedFX names a
// parameter, not an event, so a learn poll that watches only (track, fx, param)
// cannot see the gesture the user makes most: re-learning a control onto the
// parameter it ALREADY carries. Arming re-reads the baseline, so once a param is
// the last-touched one it can never be learned again until something else is
// touched in between (Frank 2026-09-17: "wenn ich in touch to learn eine bereits
// gelernte control an der hardware anfasse und ich sie demselben paramter
// zuweisen will, wo sie schon drauf ist, dann geht das nicht. das muss gehen.").
// The VALUE is the missing half: same param, moved knob = a fresh touch.
// ONE helper, because the identity line sat verbatim in all three surfaces'
// polls (UF8 / UF1 / UC1) and a fix in one of them would have been a fix in one
// of them — the 2026-09-16 failure class, one decision in three copies.
// ⚠ A touch that does not MOVE the parameter stays invisible. The API offers
// no touch counter, only the value.
double learnTouchedValue_(int t, int f, int p)
{
    if (f < 0 || p < 0) return 0.0;
    MediaTrack* tr = (t == 0) ? GetMasterTrack(nullptr)
                   : (t > 0)  ? GetTrack(nullptr, t - 1) : nullptr;
    if (!tr || !ValidatePtr2(nullptr, tr, "MediaTrack*")) return 0.0;
    return TrackFX_GetParamNormalized(tr, f, p);
}
bool learnTouchIsFresh_(int t, int f, int p, double val,
                        int bt, int bf, int bp, double bval)
{
    if (t != bt || f != bf || p != bp) return true;
    return std::fabs(val - bval) > 1e-6;
}
// CREATE-NEW mode: armed on a UF8 tab where no uf8Mode map exists for the
// focused track but a virgin FX is under the cursor. The wiggled FX defines the
// plug-in; a fresh UF8-only map (domain=None, uf8Mode=true) is created + bound.
// Mirrors the CS/BC g_hudLearnCreateDom bootstrap.
bool        g_hudUf8LearnCreate = false;
// Set when a fresh UF8-only map is bootstrapped (hudUf8CreateAndBind_). main.cpp
// consumes it to focus the None domain so the hardware surfaces the new map
// immediately — without it the user had to FX-cycle first (Frank 2026-06-17).
bool        g_hudUf8DidBootstrap = false;

void hudUf8CancelLearn_()
{
    g_hudUf8LearnActive = false;
    g_hudUf8LearnKind = -1; g_hudUf8LearnStrip = -1;
    g_hudUf8LearnFb = 0;    g_hudUf8LearnVb = 0;
    g_hudUf8LearnMatch.clear();
    g_hudUf8LearnTicks = 0;
    g_hudUf8LearnCreate = false;
}

// Resolve the live UF8 target (tr+fx) to the owning USER-map match. UF8 maps
// are always user maps (uf8Mode opt-in), so a missing map = nothing to do.
// ⛔ PLUG-IN BY KEY (Frank 2026-12-09). The learned map for this instance, after
// handing it an older map that is still waiting for its key (see
// UserPluginMap::legacyMatch). Every create path asks this first, so an older
// map is taken over, never shadowed by a fresh one. `keyOut` gets the key.
static const UserPluginMap* userMapAdopting_(MediaTrack* tr, int fx,
                                            std::string* keyOut)
{
    std::string key = uf8::fxPluginKey(tr, fx);
    if (keyOut) *keyOut = key;
    if (key.empty()) return nullptr;
    if (!user_plugins::lookupOwnedByKey(key)) {
        char nm[512] = {0};
        if (fxIdentityName(tr, fx, nm, sizeof(nm)) && nm[0])
            user_plugins::adoptForInstance(key, nm);
    }
    return user_plugins::lookupOwnedByKey(key);
}

static bool hudUf8ResolveMatch_(void* trV, int fx, std::string& outMatch)
{
    auto* tr = static_cast<MediaTrack*>(trV);
    if (!tr || fx < 0 || !ValidatePtr2(nullptr, tr, "MediaTrack*")) return false;
    char name[512] = {0};
    if (!fxIdentityName(tr, fx, name, sizeof(name))) return false;
    const uf8::UserPluginMap* um = uf8::userMapForFx(tr, fx);
    if (!um) return false;
    outMatch = um->match;
    return true;
}

// Write vst3Param onto the (kind, fb, vb, strip) field of the user map `match`.
// upsert + save so the binding sticks + the runtime cache reloads. Apply=true.
bool hudUf8BindMatch_(const std::string& match, int kind, int fb, int vb,
                      int strip, int vst3Param, bool asToggle = false)
{
    if (match.empty() || vst3Param < 0) return false;
    auto cat = uf8::user_plugins::get();   // copy
    for (auto& m : cat.maps) {
        if (m.match != match) continue;
        auto p = uf8HudFieldPtrs_(m.uf8, kind, fb, vb, strip);
        if (!p.param) return false;
        *p.param = vst3Param;
        if (p.invert) *p.invert = false;
        // V-Pot PRESS during learn → bind as Toggle (push flips 0↔1). kind 0 is
        // the HUD V-Pot encoding; indices are already validated by p.param.
        if (kind == 0 && asToggle)
            m.uf8.banks.banks[fb][vb][strip].vpotMode = uf8::VPotMode::Toggle;
        // ⛔ AND THE UF8 LAYER GOES ON. Writing into m.uf8 while uf8Mode stays
        // off produces a binding nothing can reach: resolveFocusedUf8Target_
        // tests exactly that flag, so the next touch falls through the same gap
        // again and the write sits there dead. Every caller of this function is
        // binding a UF8 control, so this is what the gesture means. Maps that
        // already carry the layer are unaffected.
        m.uf8Mode = true;
        uf8::user_plugins::upsert(m);
        uf8::user_plugins::save();
        return true;
    }
    return false;
}

// Arm a UF8 learn for cell (kind, strip) at the live banks (fb, vb). trV/fx are
// the active UF8 target the caller resolved via resolveFocusedUf8Target_. When
// `create` is true the focused track has no uf8Mode map and the wiggle will
// bootstrap one (the FX is defined by the wiggle, like the CS/BC create path).
void hudUf8ArmLearn_(int kind, int strip, int fb, int vb, void* trV, int fx,
                     bool create)
{
    hudUf8CancelLearn_();
    if (create) {
        g_hudUf8LearnActive = true;
        g_hudUf8LearnCreate = true;
        g_hudUf8LearnKind   = kind;
        g_hudUf8LearnStrip  = strip;
        g_hudUf8LearnFb     = fb;
        g_hudUf8LearnVb     = vb;
        g_hudUf8LearnMatch.clear();
        g_hudUf8LearnTicks  = 600;
        int t = -1, f = -1, p = -1;
        if (GetLastTouchedFX(&t, &f, &p)) { g_hudUf8LearnTr = t; g_hudUf8LearnFx = f; g_hudUf8LearnParam = p; }
        else                              { g_hudUf8LearnTr = -1; g_hudUf8LearnFx = -1; g_hudUf8LearnParam = -1; }
        g_hudUf8LearnVal = learnTouchedValue_(g_hudUf8LearnTr, g_hudUf8LearnFx,
                                              g_hudUf8LearnParam);
        return;
    }
    std::string match;
    if (!hudUf8ResolveMatch_(trV, fx, match)) return;   // no UF8 map → no-op
    g_hudUf8LearnActive = true;
    g_hudUf8LearnKind   = kind;
    g_hudUf8LearnStrip  = strip;
    g_hudUf8LearnFb     = fb;
    g_hudUf8LearnVb     = vb;
    g_hudUf8LearnMatch  = match;
    g_hudUf8LearnTicks  = 600;          // ~20 s at the 30 Hz onTimer rate
    int t = -1, f = -1, p = -1;
    if (GetLastTouchedFX(&t, &f, &p)) { g_hudUf8LearnTr = t; g_hudUf8LearnFx = f; g_hudUf8LearnParam = p; }
    else                              { g_hudUf8LearnTr = -1; g_hudUf8LearnFx = -1; g_hudUf8LearnParam = -1; }
    g_hudUf8LearnVal = learnTouchedValue_(g_hudUf8LearnTr, g_hudUf8LearnFx,
                                          g_hudUf8LearnParam);
}

// CREATE-NEW bind for the UF8 tab: the user armed a cell on a track with no
// uf8Mode map and wiggled a param on a virgin plug-in. Build a fresh UF8-only
// map (domain=None, uf8Mode=true) for the wiggled FX with a param snapshot, bind
// the param onto the cell, upsert + save. Mirrors hudLearnCreateAndBind_ (CS/BC)
// but writes the UserUf8Map field instead of a Link slot.
bool hudUf8CreateAndBind_(MediaTrack* tr, int fx, int kind, int fb, int vb,
                          int strip, int vst3Param, bool asToggle = false)
{
    if (!tr || fx < 0 || vst3Param < 0) return false;
    if (!ValidatePtr2(nullptr, tr, "MediaTrack*")) return false;
    char name[512] = {0};
    if (!fxIdentityName(tr, fx, name, sizeof(name)) || !name[0]) return false;
    std::string key;
    // Race / double-fire, or an older map taken over: just bind.
    if (const UserPluginMap* ex = userMapAdopting_(tr, fx, &key))
        return hudUf8BindMatch_(ex->match, kind, fb, vb, strip, vst3Param, asToggle);
    if (key.empty() || uf8::lookupBuiltinByKey(key)) return false;   // SSL built-in
    const std::string match = user_plugins::uniqueMatch(name);

    UserPluginMap m;
    m.match        = match;
    m.pluginKey    = key;
    m.displayShort = hudShortLabel_(name);
    m.domain       = uf8::Domain::None;   // UF8-only strip-mode map
    m.uf8Mode      = true;
    m.isDefault    = false;

    if (!uf8::fxIsAcustica(tr, fx)) {
        const int n = TrackFX_GetNumParams(tr, fx);
        m.paramSnapshot.reserve(static_cast<size_t>(n));
        char pn[256];
        for (int p = 0; p < n; ++p) {
            UserParamInfo pi{};
            pi.vst3Param = p;
            if (TrackFX_GetParamName(tr, fx, p, pn, sizeof(pn))) pi.name = pn;
            if (isReaperMidiParam_(pi.name.c_str())) continue;
            double mn = 0, mx = 1, def = 0;
            TrackFX_GetParamEx(tr, fx, p, &mn, &mx, &def);
            const double range = mx - mn;
            pi.defaultNorm = (range > 1e-9) ? (def - mn) / range : 0.5;
            double step = 0, smallStep = 0, largeStep = 0; bool isToggle = false;
            TrackFX_GetParameterStepSizes(tr, fx, p, &step, &smallStep,
                                          &largeStep, &isToggle);
            pi.wasEnum = isToggle || step >= 0.5;
            m.paramSnapshot.push_back(std::move(pi));
        }
        m.functionalParamCount = countFunctionalParams_(tr, fx);
        m.snapshotTakenAt = static_cast<int64_t>(std::time(nullptr));
    }

    auto fp = uf8HudFieldPtrs_(m.uf8, kind, fb, vb, strip);
    if (!fp.param) return false;
    *fp.param = vst3Param;
    if (fp.invert) *fp.invert = false;
    // V-Pot PRESS during learn → Toggle (HUD V-Pot encoding = kind 0).
    if (kind == 0 && asToggle)
        m.uf8.banks.banks[fb][vb][strip].vpotMode = uf8::VPotMode::Toggle;

    user_plugins::upsert(std::move(m));
    user_plugins::save();
    g_hudUf8DidBootstrap = true;   // tell main.cpp to focus the new UF8-only domain
    return true;
}

// Software bind for the UF8 Parameter List: the user picked a param in the
// drawer, then clicked a cell — no wiggle. Bind it straight onto (kind, fb, vb,
// strip). If the focused track already carries a UF8 map → write into it;
// otherwise bootstrap a fresh UF8-only map for the target FX (like the wiggle
// create path). Returns true when the binding changed.
bool hudUf8BindParam_(int kind, int strip, int fb, int vb, int vst3Param,
                      void* trV, int fx)
{
    if (vst3Param < 0) return false;
    std::string match;
    if (hudUf8ResolveMatch_(trV, fx, match))
        return hudUf8BindMatch_(match, kind, fb, vb, strip, vst3Param);
    return hudUf8CreateAndBind_(static_cast<MediaTrack*>(trV), fx,
                                kind, fb, vb, strip, vst3Param);
}

// Poll for the wiggle. Returns true the tick a bind lands. Mirrors hudLearnTick_
// but for the UF8 cell. The wiggled FX must match the armed plug-in identity.
bool hudUf8LearnTick_()
{
    if (!g_hudUf8LearnActive) return false;
    if (--g_hudUf8LearnTicks <= 0) { hudUf8CancelLearn_(); return false; }
    int t = -1, f = -1, p = -1;
    if (!GetLastTouchedFX(&t, &f, &p)) return false;
    const double v = learnTouchedValue_(t, f, p);
    if (!learnTouchIsFresh_(t, f, p, v, g_hudUf8LearnTr, g_hudUf8LearnFx,
                            g_hudUf8LearnParam, g_hudUf8LearnVal)) return false;
    g_hudUf8LearnTr = t; g_hudUf8LearnFx = f; g_hudUf8LearnParam = p;
    g_hudUf8LearnVal = v;
    MediaTrack* tr = (t == 0) ? GetMasterTrack(nullptr)
                   : (t > 0)  ? GetTrack(nullptr, t - 1) : nullptr;
    if (!tr) return false;
    char name[512] = {0};
    if (!fxIdentityName(tr, f, name, sizeof(name))) return false;
    // CREATE-NEW mode: any wiggled FX defines the (virgin) plug-in — build a
    // fresh UF8-only map for it, no match filter.
    const bool asToggle = reasixty_uf8LearnAsToggle();
    if (g_hudUf8LearnCreate) {
        if (hudUf8CreateAndBind_(tr, f, g_hudUf8LearnKind, g_hudUf8LearnFb,
                                 g_hudUf8LearnVb, g_hudUf8LearnStrip, p, asToggle)) {
            hudUf8CancelLearn_();
            return true;
        }
        return false;
    }
    if (!fxIsMapNamed_(tr, f, g_hudUf8LearnMatch)) return false;
    if (hudUf8BindMatch_(g_hudUf8LearnMatch, g_hudUf8LearnKind, g_hudUf8LearnFb,
                         g_hudUf8LearnVb, g_hudUf8LearnStrip, p, asToggle)) {
        hudUf8CancelLearn_();
        return true;
    }
    return false;
}

// ---- UF1 hardware learn (Touch-to-Learn / HUD), v11 -----------------------
// Separate from the editor's g_listeningUf1: this one must work with the
// Settings window CLOSED (the editor's polling only runs while the FX-Learn
// page draws) and it times out. Same shape as the UF8 block above.
bool        g_hudUf1LearnActive = false;
bool        g_hudUf1LearnCreate = false;   // armed on a plug-in with NO map yet
bool        g_hudUf1LearnSk     = false;
int         g_hudUf1LearnPos    = -1;
std::string g_hudUf1LearnMatch;
int         g_hudUf1LearnTicks  = 0;
int         g_hudUf1LearnTr = -1, g_hudUf1LearnFx = -1, g_hudUf1LearnParam = -1;
double      g_hudUf1LearnVal = 0.0;   // see learnTouchIsFresh_

void hudUf1CancelLearn_()
{
    g_hudUf1LearnActive = false;
    g_hudUf1LearnCreate = false;
    g_hudUf1LearnPos    = -1;
    g_hudUf1LearnTicks  = 0;
    g_hudUf1LearnMatch.clear();
}
// Resolve the plug-in identity at (tr,fx) IF it carries a UF1 layer. No UF1
// layer → no-op: unlike UF8 there is no create-new path, because a UF1 map only
// makes sense next to an existing learned plug-in (or an explicitly enabled
// UF1-only map), and silently inventing one on a hardware touch would surprise.
bool hudUf1ResolveMatch_(void* trV, int fx, std::string& out)
{
    MediaTrack* tr = static_cast<MediaTrack*>(trV);
    if (!tr || fx < 0 || !ValidatePtr2(nullptr, tr, "MediaTrack*")) return false;
    char name[512] = {0};
    if (!fxIdentityName(tr, fx, name, sizeof(name)) || !name[0]) return false;
    const auto* um = uf8::userMapForFx(tr, fx);
    if (!um || !um->uf1Mode) return false;
    out = um->match;
    return true;
}
// Same, but ENABLES the layer first when the plug-in is learned and simply has
// no UF1 layer yet. Enabling seeds the map from the sequential fallback, so the
// UF1 keeps showing what it showed a moment ago and the user never has to
// "create a UF1 map" as a separate act (Frank 2026-08-08: "Zuerst eine UF1 map
// anlegen wäre umständlich"). Used by the LEARN paths only — read-only paths
// keep using hudUf1ResolveMatch_ so merely looking at a plug-in creates nothing.
bool hudUf1ResolveOrCreate_(void* trV, int fx, std::string& out)
{
    if (hudUf1ResolveMatch_(trV, fx, out)) return true;
    MediaTrack* tr = static_cast<MediaTrack*>(trV);
    if (!tr || fx < 0 || !ValidatePtr2(nullptr, tr, "MediaTrack*")) return false;
    char name[512] = {0};
    if (!fxIdentityName(tr, fx, name, sizeof(name)) || !name[0]) return false;
    const auto* um = uf8::userMapForFx(tr, fx);
    if (!um) return false;                       // not learned at all → nothing to seed
    const std::string match = um->match;
    user_plugins::enableUf1Layer(match);
    out = match;
    return true;
}
// Bind a param onto a UF1 position of the map named `match`. upsert + save.
bool hudUf1BindMatch_(const std::string& match, bool softKeys, int pos, int vst3Param)
{
    if (match.empty() || pos < 0 || vst3Param < 0) return false;
    auto cat = user_plugins::get();                 // copy
    for (auto& m : cat.maps) {
        if (m.match != match) continue;
        // Inherit the UC1's display label for the same param — the UF1's value
        // line is 19 chars shared between label and value, so a name the user
        // already shortened on the UC1 is the one they want here too (Frank
        // 2026-08-09). Same rule as the Settings-side bindUf1_, resolved here
        // against `match` because the HUD has no g_editingMatch.
        std::string inherited;
        for (const auto& s : m.slots)
            if (s.vst3Param == vst3Param && !s.customLabel.empty()) {
                inherited = s.customLabel;
                break;
            }
        auto& v = softKeys ? m.uf1.softKeys : m.uf1.vpots;
        bool done = false;
        for (auto& s : v) if (s.pos == pos) {
            s.vst3Param = vst3Param;
            if (s.customLabel.empty()) s.customLabel = inherited;   // never overwrite
            done = true; break;
        }
        if (!done) { UserUf1Slot ns{}; ns.pos = pos; ns.vst3Param = vst3Param;
                     ns.customLabel = inherited;
                     v.push_back(std::move(ns)); }
        user_plugins::upsert(m);           // never setAll from an editor frame
        persistAndReport_();
        return true;
    }
    return false;
}
// CREATE-NEW: the touched plug-in has no map at all. Build a fresh UF1-ONLY map
// (domain None, uf8Mode false, uf1Mode true) with a param snapshot and bind the
// wiggled param onto the armed position. Mirrors hudUf8CreateAndBind_ — the UF8
// tab has done exactly this for a virgin plug-in since day one, and without it a
// UF1 owner with no UC1 had to visit Settings before the hardware would do
// anything (Frank 2026-08-08).
bool hudUf1CreateAndBind_(MediaTrack* tr, int fx, bool softKeys, int pos, int vst3Param)
{
    if (!tr || fx < 0 || pos < 0 || vst3Param < 0) return false;
    if (!ValidatePtr2(nullptr, tr, "MediaTrack*")) return false;
    char name[512] = {0};
    if (!fxIdentityName(tr, fx, name, sizeof(name)) || !name[0]) return false;
    std::string key;
    // Raced with another create (or the plug-in gained a map meanwhile, or an
    // older map was taken over)? Bind into it instead of shadowing it.
    if (const UserPluginMap* ex = userMapAdopting_(tr, fx, &key)) {
        const std::string em = ex->match;
        user_plugins::enableUf1Layer(em);
        return hudUf1BindMatch_(em, softKeys, pos, vst3Param);
    }
    if (key.empty() || uf8::lookupBuiltinByKey(key)) return false;   // SSL built-in
    const std::string match = user_plugins::uniqueMatch(name);

    UserPluginMap m;
    m.match        = match;
    m.pluginKey    = key;
    m.displayShort = hudShortLabel_(name);
    m.domain       = uf8::Domain::None;    // no UC1 domain — UF1-only map
    m.uf8Mode      = false;
    m.uf1Mode      = true;
    m.isDefault    = false;

    if (!uf8::fxIsAcustica(tr, fx)) {
        const int n = TrackFX_GetNumParams(tr, fx);
        m.paramSnapshot.reserve(static_cast<size_t>(n));
        char pn[256];
        for (int p = 0; p < n; ++p) {
            UserParamInfo pi{};
            pi.vst3Param = p;
            if (TrackFX_GetParamName(tr, fx, p, pn, sizeof(pn))) pi.name = pn;
            if (isReaperMidiParam_(pi.name.c_str())) continue;
            double mn = 0, mx = 1, def = 0;
            TrackFX_GetParamEx(tr, fx, p, &mn, &mx, &def);
            const double range = mx - mn;
            pi.defaultNorm = (range > 1e-9) ? (def - mn) / range : 0.5;
            double step = 0, smallStep = 0, largeStep = 0; bool isToggle = false;
            TrackFX_GetParameterStepSizes(tr, fx, p, &step, &smallStep,
                                          &largeStep, &isToggle);
            pi.wasEnum = isToggle || step >= 0.5;
            m.paramSnapshot.push_back(std::move(pi));
        }
        m.functionalParamCount = countFunctionalParams_(tr, fx);
        m.snapshotTakenAt = static_cast<int64_t>(std::time(nullptr));
    }

    UserUf1Slot ns{};
    ns.pos = pos; ns.vst3Param = vst3Param;
    (softKeys ? m.uf1.softKeys : m.uf1.vpots).push_back(std::move(ns));
    user_plugins::upsert(std::move(m));
    persistAndReport_();
    return true;
}

void hudUf1ArmLearn_(bool softKeys, int pos, void* trV, int fx)
{
    hudUf1CancelLearn_();
    std::string match;
    // Arming CREATES the layer (seeded) when the plug-in is learned but has none
    // yet — the first touch is the gesture that makes the UF1 editable.
    if (!hudUf1ResolveOrCreate_(trV, fx, match)) {
        // No map at all → arm in CREATE mode: whatever param gets wiggled next
        // defines a brand-new UF1-only map for the touched plug-in.
        MediaTrack* tr = static_cast<MediaTrack*>(trV);
        if (!tr || fx < 0 || !ValidatePtr2(nullptr, tr, "MediaTrack*")) return;
        char nm[512] = {0};
        if (!fxIdentityName(tr, fx, nm, sizeof(nm)) || !nm[0]) return;
        if ((uf8::lookupBuiltinByKey(uf8::fxPluginKey(tr, fx)) != nullptr)) return;   // SSL built-in → no
        g_hudUf1LearnActive = true;
        g_hudUf1LearnCreate = true;
        g_hudUf1LearnSk     = softKeys;
        g_hudUf1LearnPos    = pos;
        g_hudUf1LearnMatch.clear();
        g_hudUf1LearnTicks  = 600;
        int t0 = -1, f0 = -1, p0 = -1;
        if (GetLastTouchedFX(&t0, &f0, &p0)) { g_hudUf1LearnTr = t0; g_hudUf1LearnFx = f0; g_hudUf1LearnParam = p0; }
        else                                 { g_hudUf1LearnTr = -1; g_hudUf1LearnFx = -1; g_hudUf1LearnParam = -1; }
        g_hudUf1LearnVal = learnTouchedValue_(g_hudUf1LearnTr, g_hudUf1LearnFx,
                                              g_hudUf1LearnParam);
        return;
    }
    g_hudUf1LearnActive = true;
    g_hudUf1LearnSk     = softKeys;
    g_hudUf1LearnPos    = pos;
    g_hudUf1LearnMatch  = match;
    g_hudUf1LearnTicks  = 600;                            // ~20 s at 30 Hz
    int t = -1, f = -1, p = -1;
    if (GetLastTouchedFX(&t, &f, &p)) { g_hudUf1LearnTr = t; g_hudUf1LearnFx = f; g_hudUf1LearnParam = p; }
    else                              { g_hudUf1LearnTr = -1; g_hudUf1LearnFx = -1; g_hudUf1LearnParam = -1; }
    g_hudUf1LearnVal = learnTouchedValue_(g_hudUf1LearnTr, g_hudUf1LearnFx,
                                          g_hudUf1LearnParam);
}
// Poll for the wiggle. True the tick a bind lands. Mirrors hudUf8LearnTick_.
bool hudUf1LearnTick_()
{
    if (!g_hudUf1LearnActive) return false;
    if (--g_hudUf1LearnTicks <= 0) { hudUf1CancelLearn_(); return false; }
    int t = -1, f = -1, p = -1;
    if (!GetLastTouchedFX(&t, &f, &p)) return false;
    const double v = learnTouchedValue_(t, f, p);
    if (!learnTouchIsFresh_(t, f, p, v, g_hudUf1LearnTr, g_hudUf1LearnFx,
                            g_hudUf1LearnParam, g_hudUf1LearnVal)) return false;
    g_hudUf1LearnTr = t; g_hudUf1LearnFx = f; g_hudUf1LearnParam = p;
    g_hudUf1LearnVal = v;
    MediaTrack* tr = (t == 0) ? GetMasterTrack(nullptr)
                   : (t > 0)  ? GetTrack(nullptr, t - 1) : nullptr;
    if (!tr) return false;
    char name[512] = {0};
    if (!fxIdentityName(tr, f, name, sizeof(name))) return false;
    // CREATE mode: any wiggled FX defines the (virgin) plug-in — build a fresh
    // UF1-only map for it, no match filter (mirrors the UF8 create-new branch).
    if (g_hudUf1LearnCreate) {
        if (hudUf1CreateAndBind_(tr, f, g_hudUf1LearnSk, g_hudUf1LearnPos, p)) {
            hudUf1CancelLearn_();
            return true;
        }
        return false;
    }
    // Is the wiggled FX the plug-in we armed on? Ask the CATALOG by plug-in key,
    // never compare names (Frank 2026-08-09: "touch to learn registriert keine
    // plugin änderungen"; 2026-12-09: keys).
    {
        const auto* um = userMapAdopting_(tr, f);
        if (!um || um->match != g_hudUf1LearnMatch) return false;
    }
    if (hudUf1BindMatch_(g_hudUf1LearnMatch, g_hudUf1LearnSk, g_hudUf1LearnPos, p)) {
        hudUf1CancelLearn_();
        return true;
    }
    return false;
}
// ---- UF1 HUD publish + match-based mutators (v11) --------------------------
// The HUD addresses a UF1 position by (pos, softKeys) and resolves the map from
// the live UF1 target, so these take a match rather than leaning on
// g_editingMatch — no swap-and-restore bridge needed (the UF1 map is layer-free,
// which is what makes the UF8/UC1 bridge dance unnecessary here).
template <class F>
bool hudUf1MutateMatch_(const std::string& match, bool softKeys, int pos, F&& fn)
{
    if (match.empty() || pos < 0) return false;
    auto cat = user_plugins::get();                 // copy
    for (auto& m : cat.maps) {
        if (m.match != match) continue;
        auto& v = softKeys ? m.uf1.softKeys : m.uf1.vpots;
        for (size_t i = 0; i < v.size(); ++i)
            if (v[i].pos == pos) {
                fn(v, i);
                user_plugins::upsert(m);   // never setAll from an editor frame
                persistAndReport_();
                return true;
            }
        return false;
    }
    return false;
}
bool hudUf1UnbindMatch_(const std::string& match, bool softKeys, int pos)
{
    return hudUf1MutateMatch_(match, softKeys, pos,
        [](std::vector<UserUf1Slot>& v, size_t i) { v.erase(v.begin() + i); });
}
bool hudUf1InvertMatch_(const std::string& match, bool softKeys, int pos)
{
    return hudUf1MutateMatch_(match, softKeys, pos,
        [](std::vector<UserUf1Slot>& v, size_t i) { v[i].inverted = !v[i].inverted; });
}
// Renaming from the HUD names the PARAMETER too (v13) — same rule as the
// Settings field, so a name typed here reaches the UC1 and the UF8 as well.
bool hudUf1LabelMatch_(const std::string& match, bool softKeys, int pos,
                       const std::string& label)
{
    int param = -1;
    for (const auto& m : user_plugins::get().maps) {
        if (m.match != match) continue;
        const auto& v = softKeys ? m.uf1.softKeys : m.uf1.vpots;
        if (const UserUf1Slot* s = uf8::uf1SlotAt(v, pos)) param = s->vst3Param;
        break;
    }
    bool changed = false;
    if (param >= 0) changed = setSharedParamLabel_(match, param, label);
    // Drop the slot-local override so it can't shadow the shared name.
    changed |= hudUf1MutateMatch_(match, softKeys, pos,
        [](std::vector<UserUf1Slot>& v, size_t i) { v[i].customLabel.clear(); });
    return changed;
}
// Per-soft-key LED colour from the HUD (v12); 0 clears the override.
bool hudUf1LedRgbMatch_(const std::string& match, int pos, uint32_t rgb)
{
    return hudUf1MutateMatch_(match, /*softKeys*/true, pos,
        [&](std::vector<UserUf1Slot>& v, size_t i) { v[i].ledRgb = rgb; });
}
// Fixed non-parameter soft-key action from the HUD (v14); 0 = plug-in param.
bool hudUf1SpecialMatch_(const std::string& match, int pos, uint8_t special)
{
    return hudUf1MutateMatch_(match, /*softKeys*/true, pos,
        [&](std::vector<UserUf1Slot>& v, size_t i) { v[i].special = special; });
}

// ---- UF1 tab full parity — tuning + feel ----------------------------------
// [[feedback-fx-learn-changes-mirror-to-hud]] is a hard rule: what the FX-Learn
// UF1 cell menu can do, the HUD's must do too. Same field ids as the UC1/UF8
// verbs, so the Lua's editors stay one implementation.
//
// Build hud_uf1_detail: one line per MAPPED V-Pot —
//   pos;sk;pol;rmin;rmax;sens;dn;stepped;nsteps;t0:v0,…
// V-Pots ONLY (`sk` rides along for symmetry with hud_uf1_assign and is always
// 0): a soft-key is a press, so travel/curve have nothing to act on — the same
// rule that keeps UF8 faders out of the UF8 tab's tuning menu.
std::string hudBuildUf1Detail_(void* trV, int fx)
{
    std::string match;
    if (!hudUf1ResolveMatch_(trV, fx, match)) return {};
    auto* tr = static_cast<MediaTrack*>(trV);
    const bool liveFx = tr && fx >= 0 && ValidatePtr2(nullptr, tr, "MediaTrack*");
    std::string out;
    for (const auto& m : user_plugins::get().maps) {
        if (m.match != match) continue;
        for (const auto& s : m.uf1.vpots) {
            if (s.vst3Param < 0) continue;
            // Stepped probe on the live param so the curve editor can disable
            // the canvas + snap Min/Max, exactly like the UC1/UF8 detail rows.
            int stepped = 0, nsteps = 0;
            if (liveFx) {
                double pS = 0, pSm = 0, pL = 0; bool isT = false;
                if (TrackFX_GetParameterStepSizes(tr, fx, s.vst3Param,
                        &pS, &pSm, &pL, &isT) && !isT && pS > 0.0) {
                    stepped = 1;
                    nsteps  = uf8::numStepsFor(static_cast<float>(pS));
                }
            }
            char head[176];
            snprintf(head, sizeof(head),
                "%d;0;%d;%.4f;%.4f;%.3f;%.4f;%d;%d;",
                s.pos,
                (s.polarity == uf8::VPotPolarity::Bipolar) ? 1 : 0,
                s.rangeMin, s.rangeMax, s.sensitivity, s.defaultNorm,
                stepped, nsteps);
            out += head;
            for (size_t k = 0; k < s.curvePoints.size(); ++k) {
                char pc[48];
                snprintf(pc, sizeof(pc), "%s%.4f:%.4f", k ? "," : "",
                              s.curvePoints[k].first, s.curvePoints[k].second);
                out += pc;
            }
            out += '\n';
        }
        break;
    }
    return out;
}

// Field ids match hudSetField_ / hudUf8SetField_: 0 polarity, 1 rangeMin,
// 2 rangeMax, 3 sensitivity, 4 defaultNorm, 5/6/7 capture the live value into
// rangeMin/rangeMax/defaultNorm, 8 reset range, 9 reset feel.
bool hudUf1SetFieldMatch_(const std::string& match, bool softKeys, int pos,
                          int field, double v, void* trV, int fx)
{
    return hudUf1MutateMatch_(match, softKeys, pos,
        [&](std::vector<UserUf1Slot>& vec, size_t i) {
            auto& s = vec[i];
            const auto clamp01 = [](double x) {
                return x < 0.0 ? 0.0 : (x > 1.0 ? 1.0 : x);
            };
            switch (field) {
                case 0: s.polarity = (v != 0.0) ? uf8::VPotPolarity::Bipolar
                                                : uf8::VPotPolarity::Unipolar; break;
                case 1: s.rangeMin    = static_cast<float>(clamp01(v)); break;
                case 2: s.rangeMax    = static_cast<float>(clamp01(v)); break;
                case 3: s.sensitivity = static_cast<float>(v);          break;
                case 4: s.defaultNorm = clamp01(v);                     break;
                case 8: s.rangeMin = 0.0f; s.rangeMax = 1.0f;           break;
                case 9: applyFeelToUf1Slot_(s, feel_presets::KnobFeel{}); break;
                case 5: case 6: case 7: {
                    auto* tr = static_cast<MediaTrack*>(trV);
                    if (!tr || fx < 0 || s.vst3Param < 0
                        || !ValidatePtr2(nullptr, tr, "MediaTrack*")) break;
                    const double cur =
                        TrackFX_GetParamNormalized(tr, fx, s.vst3Param);
                    if (field == 5)      s.rangeMin = static_cast<float>(cur);
                    else if (field == 6) s.rangeMax = static_cast<float>(cur);
                    else                 s.defaultNorm = cur;
                } break;
            }
        });
}

// Parse "t:v,t:v,…" → curve breakpoints on the UF1 slot (empty = linear).
bool hudUf1SetCurveMatch_(const std::string& match, bool softKeys, int pos,
                          const char* csv)
{
    std::vector<std::pair<float, float>> pts;
    if (csv) {
        const char* p = csv;
        while (*p) {
            float t = 0, vv = 0;
            if (std::sscanf(p, "%f:%f", &t, &vv) == 2) pts.emplace_back(t, vv);
            const char* comma = std::strchr(p, ',');
            if (!comma) break;
            p = comma + 1;
        }
        std::sort(pts.begin(), pts.end(),
                  [](const auto& a, const auto& b) { return a.first < b.first; });
    }
    return hudUf1MutateMatch_(match, softKeys, pos,
        [&](std::vector<UserUf1Slot>& v, size_t i) { v[i].curvePoints = pts; });
}

// Saving a feel READS the slot — it must not go through hudUf1MutateMatch_,
// which would re-save the whole catalog for an edit that never happened.
bool hudUf1FeelSaveMatch_(const std::string& match, bool softKeys, int pos,
                          int slot, const char* name)
{
    if (slot < 0 || slot >= feel_presets::kCount || match.empty()) return false;
    for (const auto& m : user_plugins::get().maps) {
        if (m.match != match) continue;
        const auto& v = softKeys ? m.uf1.softKeys : m.uf1.vpots;
        const UserUf1Slot* s = uf8::uf1SlotAt(v, pos);
        if (!s) return false;
        feel_presets::KnobFeel f = feelFromUf1Slot_(*s);
        f.name = name ? name : "";
        feel_presets::set(slot, f);
        return true;
    }
    return false;
}
bool hudUf1FeelApplyMatch_(const std::string& match, bool softKeys, int pos,
                           int slot)
{
    if (slot < 0 || slot >= feel_presets::kCount) return false;
    return hudUf1MutateMatch_(match, softKeys, pos,
        [&](std::vector<UserUf1Slot>& v, size_t i) {
            const auto& arr = feel_presets::get();
            if (arr[slot].used) applyFeelToUf1Slot_(v[i], arr[slot]);
        });
}
// ---- "Send to UF1" (Frank 2026-08-08) --------------------------------------
// Put `vst3Param` on the next FREE V-Pot position of `match`'s UF1 map,
// enabling + seeding the layer first if it has none. This is the answer to
// "the param has no room on the UC1" — you are already in the UC1 map when you
// notice, so the shortcut lives there rather than making you go build a UF1 map.
// Returns the position used, or -1.
// Copy the TUNING of one SlotLayer onto another: everything that makes a
// control feel the way it does, minus the identity (vst3Param) and position.
// Both UC1 slots and UF1 slots derive from SlotLayer, so a param moved between
// the surfaces keeps its range, curve, sensitivity, polarity, invert, label and
// push-cycle instead of arriving as a bare parameter (Frank 2026-08-08: "schau
// dass bei kopieren eines parameters vom uc1 auf den uf1 die ganze feel/button
// geschichte auch mitwandert").
void copySlotFeel_(const uf8::SlotLayer& src, uf8::SlotLayer& dst)
{
    dst.inverted    = src.inverted;
    dst.rangeMin    = src.rangeMin;
    dst.rangeMax    = src.rangeMax;
    dst.sensitivity = src.sensitivity;
    dst.curvePoints = src.curvePoints;
    dst.polarity    = src.polarity;
    dst.defaultNorm = src.defaultNorm;
    dst.pushSteps   = src.pushSteps;      // the multi-param button cycle
    if (!src.customLabel.empty()) dst.customLabel = src.customLabel;
}

// `src` carries the tuning to bring along (the UC1 slot layer the user is
// looking at); null for sources that have none, like an EXT FUNCS entry.
int sendToUf1_(const std::string& match, int vst3Param, const std::string& label,
               const uf8::SlotLayer* src = nullptr)
{
    if (match.empty() || vst3Param < 0) return -1;
    user_plugins::enableUf1Layer(match);          // seeds when empty; no-op after
    auto cat = user_plugins::get();               // copy
    for (auto& m : cat.maps) {
        if (m.match != match) continue;
        // Already on the UF1? Don't duplicate — report where it sits.
        for (const auto& s : m.uf1.vpots)
            if (s.vst3Param == vst3Param) return s.pos;
        int pos = 0;
        for (;; ++pos) {
            bool taken = false;
            for (const auto& s : m.uf1.vpots) if (s.pos == pos) { taken = true; break; }
            if (!taken) break;
        }
        UserUf1Slot ns{};
        ns.pos = pos; ns.vst3Param = vst3Param; ns.customLabel = label;
        if (src) copySlotFeel_(*src, ns);     // range/curve/sens/polarity/push…
        m.uf1.vpots.push_back(std::move(ns));
        m.uf1Mode = true;
        user_plugins::setAll(std::move(cat));
        persistAndReport_();
        return pos;
    }
    return -1;
}
// ---- "Send to UC1" — the reverse direction (Frank 2026-08-08) -------------
// NOT symmetric with sendToUf1_: the UC1 has NAMED, FINITE slots, so "next free
// position" has no meaning here — the caller PICKS a linkIdx from the domain's
// canonical topology (Frank's decision: a submenu, not a guess). The param
// lands on `layer` (the layer being edited, matching the outbound direction)
// and brings its whole feel. The UF1 slot is KEPT — this copies, it doesn't
// move, so the param then sits on both surfaces.
// `match` + `layer` are explicit because the HUD cannot lean on g_editingMatch /
// g_fxLearnEditLayer; the swap-and-restore below is the same idiom
// hudBridgeSlot_ uses, so editLayerRef_ keeps being the single layer accessor.
bool sendToUc1_(const std::string& match, int linkIdx, int layer,
                const uf8::SlotLayer& src)
{
    if (match.empty() || linkIdx < 0 || src.vst3Param < 0) return false;
    const std::string savedMatch = g_editingMatch;
    const int         savedLayer = g_fxLearnEditLayer;
    g_editingMatch     = match;
    g_fxLearnEditLayer = (layer >= 0 && layer < kNumFxLayers)
                             ? layer : uf8::FxLayer::Normal;
    bool ok = false;
    auto cat = uf8::user_plugins::get();       // copy
    for (auto& m : cat.maps) {
        if (m.match != match) continue;
        uf8::UserLinkSlot* target = nullptr;
        for (auto& s : m.slots) if (s.linkIdx == linkIdx) { target = &s; break; }
        if (!target) {
            uf8::UserLinkSlot ns{};
            ns.linkIdx = linkIdx;
            m.slots.push_back(std::move(ns));
            target = &m.slots.back();
        }
        uf8::SlotLayer& lay = editLayerRef_(*target);
        lay.vst3Param = src.vst3Param;
        copySlotFeel_(src, lay);               // range/curve/sens/polarity/push
        uf8::user_plugins::upsert(m);
        persistAndReport_();
        ok = true;
        break;
    }
    g_editingMatch     = savedMatch;
    g_fxLearnEditLayer = savedLayer;
    return ok;
}

// Pack every functional param that is NOT already on the UC1 (Normal layer) or
// the UF1 onto the free UF1 V-Pot positions, in paramSnapshot order. Turns the
// UF1 into the overflow surface in one action. Returns how many were added.
// Fill the UF1's free positions with everything the UC1 doesn't already carry.
// `tr`/`fxIdx` are a LIVE instance when one is available: a switch belongs on a
// soft-key and a continuous parameter on a V-Pot, and REAPER answers that
// exactly (TrackFX_GetParameterStepSizes' isToggle). Frank 2026-08-09: "soft-
// keys auch füllen, nicht nur v-pots! wir wissen ja, was buttons und was potis
// sind in plugins". With no instance the snapshot's `wasEnum` stands in — it is
// `isToggle || step >= 0.5`, i.e. coarse-stepped counts as a switch, which is
// the right way to be wrong here (a stepped param on a soft-key still cycles).
// "Show EQ Graph" (v15) — draw our EQ curve on the UF1 for this LEARNED CS by
// resolving the EQ parameters through its UC1 link slots. Built-in SSL strips
// get the curve from their own parameter names and ignore this.
// v16: `mode` is the tri-state — 0 follow the global switch, 1 on, 2 off.
void setUf1EqGraph_(const std::string& match, int mode)
{
    if (match.empty() || mode < 0 || mode > 2) return;
    const auto want = UserPluginMap::Uf1EqGraph(mode);
    auto cat = user_plugins::get();
    for (auto& m : cat.maps) {
        if (m.match != match) continue;
        if (m.uf1EqGraph == want) return;
        m.uf1EqGraph = want;
        user_plugins::upsert(m);        // never setAll from an editor frame
        persistAndReport_();
        return;
    }
}
// The map's own setting, NOT the resolved answer — the editor needs to show
// "Follow" as its own state, or the user cannot tell an override from the
// global agreeing with it.
int uf1EqGraphMode_(const std::string& match)
{
    for (const auto& m : user_plugins::get().maps)
        if (m.match == match) return int(m.uf1EqGraph);
    return int(UserPluginMap::Uf1EqGraph::Follow);
}
// What actually happens for this map right now — mode resolved against the
// global. Used for the HUD's lit/unlit state.
bool uf1EqGraphOn_(const std::string& match)
{
    const int mode = uf1EqGraphMode_(match);
    if (mode == int(UserPluginMap::Uf1EqGraph::On))  return true;
    if (mode == int(UserPluginMap::Uf1EqGraph::Off)) return false;
    return ::reasixty_uf1EqGraphLearned();
}

// Empty the UF1 layer. Returns how many bindings went. The layer flag stays on:
// an empty explicit map is a deliberate state ("this plug-in shows nothing on
// the UF1"), not the same as never having had one.
int uf1ClearAll_(const std::string& match)
{
    if (match.empty()) return 0;
    auto cat = user_plugins::get();
    for (auto& m : cat.maps) {
        if (m.match != match) continue;
        const int had = int(m.uf1.vpots.size() + m.uf1.softKeys.size());
        if (!had) return 0;
        m.uf1.vpots.clear();
        m.uf1.softKeys.clear();
        user_plugins::upsert(m);        // never setAll from an editor frame
        persistAndReport_();
        return had;
    }
    return 0;
}

// Empty the UF8 layer, every fader bank: bindings, labels, colours. The layer
// flag stays on, like the UF1's (Frank 2026-12-23, forum #654).
int uf8ClearAll_(const std::string& match)
{
    if (match.empty()) return 0;
    auto cat = user_plugins::get();
    for (auto& m : cat.maps) {
        if (m.match != match) continue;
        m.uf8 = UserUf8Map{};
        user_plugins::upsert(m);        // never setAll from an editor frame
        persistAndReport_();
        return 1;
    }
    return 0;
}

// Empty the UC1 layer open in the editor, the way "Clear binding" empties one
// control (unbindSlot_), for every control at once (Frank 2026-12-23, forum
// #654). On Option / Control / Ctrl+Opt only that overlay goes. On Normal every
// control is retired with its overlays, exactly as a single Clear binding on
// Normal does. Returns how many controls changed.
int uc1ClearLayer_(const std::string& match)
{
    if (match.empty()) return 0;
    auto cat = user_plugins::get();
    for (auto& m : cat.maps) {
        if (m.match != match) continue;
        int n = 0;
        if (g_fxLearnEditLayer == uf8::FxLayer::Normal) {
            n = int(m.slots.size());
            m.slots.clear();
        } else {
            for (auto& sl : m.slots) {
                uf8::SlotLayer& lay = editLayerRef_(sl);
                if (!uf8::fxLayerNonDefault(lay)) continue;
                lay = uf8::SlotLayer{};
                ++n;
            }
            m.slots.erase(
                std::remove_if(m.slots.begin(), m.slots.end(),
                    [](const uf8::UserLinkSlot& sl) {
                        return !uf8::fxLayerMapped(sl) && !uf8::hasAnyModLayer(sl);
                    }),
                m.slots.end());
        }
        if (!n) return 0;
        user_plugins::upsert(m);
        persistAndReport_();
        return n;
    }
    return 0;
}

// Mirror the UC1 mapping onto the UF1 — the state the UF1 starts in before any
// UF1 editing, made explicit. Splits the same way the implicit fill does: a
// linkIdx driven by a UC1 BUTTON goes to the soft-keys, everything else to the
// V-Pots, both in linkIdx (SSL reading) order. Replaces what the UF1 held.
int fillUf1FromUc1_(const std::string& match)
{
    if (match.empty()) return 0;
    user_plugins::enableUf1Layer(match);
    auto cat = user_plugins::get();
    for (auto& m : cat.maps) {
        if (m.match != match) continue;
        const bool busComp = (m.domain == Domain::BusComp);
        std::vector<const UserLinkSlot*> ordered;
        for (const auto& s : m.slots)
            if (s.vst3Param >= 0) ordered.push_back(&s);
        std::sort(ordered.begin(), ordered.end(),
                  [](const UserLinkSlot* a, const UserLinkSlot* b) {
                      return a->linkIdx < b->linkIdx;
                  });
        m.uf1.vpots.clear();
        m.uf1.softKeys.clear();
        int added = 0;
        for (const UserLinkSlot* s : ordered) {
            UserUf1Slot ns{};
            ns.vst3Param = s->vst3Param;
            auto& dst = uc1::linkIdxIsButton(s->linkIdx, busComp) ? m.uf1.softKeys
                                                                  : m.uf1.vpots;
            ns.pos = int(dst.size());
            dst.push_back(std::move(ns));
            ++added;
        }
        m.uf1Mode = true;
        user_plugins::upsert(m);
        persistAndReport_();
        return added;
    }
    return 0;
}

int fillUf1WithRest_(const std::string& match, MediaTrack* tr, int fxIdx,
                     bool replace)
{
    if (match.empty()) return 0;
    user_plugins::enableUf1Layer(match);
    auto cat = user_plugins::get();
    const bool live = tr && fxIdx >= 0 && ValidatePtr2(nullptr, tr, "MediaTrack*");
    for (auto& m : cat.maps) {
        if (m.match != match) continue;
        // Replace = start from an empty UF1 and take only what the UC1 lacks;
        // append = keep what is there and add to the end.
        if (replace) { m.uf1.vpots.clear(); m.uf1.softKeys.clear(); }
        std::set<int> used;
        for (const auto& s : m.slots)       if (s.vst3Param >= 0) used.insert(s.vst3Param);
        for (const auto& s : m.uf1.vpots)   if (s.vst3Param >= 0) used.insert(s.vst3Param);
        for (const auto& s : m.uf1.softKeys)if (s.vst3Param >= 0) used.insert(s.vst3Param);
        int vPos = 0, kPos = 0, added = 0, dropped = 0;
        // Each stream fills its OWN positions — they are separate rows on the
        // hardware and share only the page cursor.
        // Returns -1 once the stream is full: the search is BOUNDED now. It used
        // to be `for (;; ++cur)`, which happily handed out position 700 on a
        // plug-in with 700 parameters and is what made the editor draw 175 page
        // buttons in one row (see kUserUf1MaxPos).
        auto nextFree = [](const std::vector<UserUf1Slot>& v, int& cur) {
            for (; cur <= uf8::kUserUf1MaxPos; ++cur) {
                bool taken = false;
                for (const auto& s : v) if (s.pos == cur) { taken = true; break; }
                if (!taken) return cur;
            }
            return -1;
        };
        for (const auto& p : m.paramSnapshot) {
            if (p.vst3Param < 0 || used.count(p.vst3Param)) continue;
            bool isSwitch = p.wasEnum;
            if (live) {
                double st = 0, sm = 0, lg = 0;
                bool   tg = false;
                if (TrackFX_GetParameterStepSizes(tr, fxIdx, p.vst3Param,
                                                  &st, &sm, &lg, &tg))
                    isSwitch = tg || st >= 0.5;
            }
            UserUf1Slot ns{};
            ns.vst3Param = p.vst3Param;
            // Stream full → count it and carry on; the OTHER stream may still have
            // room (switches and continuous params fill separate rows), so this
            // does not break out of the loop.
            const int pos = isSwitch ? nextFree(m.uf1.softKeys, kPos)
                                     : nextFree(m.uf1.vpots,    vPos);
            if (pos < 0) { ++dropped; continue; }
            ns.pos = pos;
            if (isSwitch) m.uf1.softKeys.push_back(std::move(ns));
            else          m.uf1.vpots.push_back(std::move(ns));
            used.insert(p.vst3Param);
            ++added;
        }
        // Never cap silently. A user who fills a 700-parameter plug-in and gets 128
        // slots has to be told, or the missing parameters look like a bug.
        if (dropped > 0) {
            char msg[160];
            snprintf(msg, sizeof(msg),
                     "Added %d; %d more did not fit. The UF1 layer holds %d pages "
                     "(%d V-Pots + %d soft-keys). Map the rest by hand if needed.",
                     added, dropped, uf8::kUserUf1MaxPages,
                     uf8::kUserUf1MaxPos + 1, uf8::kUserUf1MaxPos + 1);
            g_lastSaveOk = false; g_lastSaveError = msg;
        }
        if (added > 0) {
            m.uf1Mode = true;
            // ⚠ upsert, NOT setAll: this runs from an editor frame (the FX-Learn
            // button), and setAll does g_catalog = std::move(c), which kills every
            // pointer the frame holds into the catalog — the rename crash.
            user_plugins::upsert(m);
            persistAndReport_();
        }
        return added;
    }
    return 0;
}

// Build the HUD's UF1 payload for the plug-in at (tr,fx):
//   "P;<pages>;<curPage>" then one "\n<pos>;<sk>;<param>;<inv>;<label>" per
// mapped position. Empty when the plug-in has no UF1 layer, which the Lua reads
// as "no UF1 tab content".
void hudPublishUf1_(void* trV, int fx, int page, std::string& out)
{
    out.clear();
    MediaTrack* tr = static_cast<MediaTrack*>(trV);
    if (!tr || fx < 0 || !ValidatePtr2(nullptr, tr, "MediaTrack*")) return;
    char name[512] = {0};
    if (!fxIdentityName(tr, fx, name, sizeof(name)) || !name[0]) return;
    const auto* um = uf8::userMapForFx(tr, fx);
    // An UNMAPPED plug-in still gets a header, so the tab draws its empty grid
    // and the user can learn / touch-to-learn right there — the same thing the
    // FX-Learn UF1 schematic does (Frank 2026-08-09: "UF1 tab erscheint beim HUD
    // gar nicht wenn nicht gemappt"). Before this the payload stayed empty and
    // the Lua read that as "no tab".
    const bool haveMap = um && um->uf1Mode;
    // The header carries WHICH plug-in this grid belongs to. The HUD's Name
    // field is the shared edit row (the CS/BC plug-in), and the UF1 can be on a
    // different track than the UC1/UF8 — so an unmapped UF1 target rendered as
    // an empty grid under someone else's name, which reads as "my map is gone"
    // (Frank 2026-08-09). Name rides LAST: a plug-in name may contain ';'.
    std::string shortName = name;
    for (std::string_view p : { "VST3: ", "VST: ", "AU: ", "CLAP: ", "AUi: " })
        if (shortName.rfind(p, 0) == 0) { shortName.erase(0, p.size()); break; }
    if (const auto par = shortName.rfind(" ("); par != std::string::npos)
        shortName.erase(par);                      // drop the vendor tail
    // A renamed instance shows its rename, as on the UF1 itself.
    if (std::string rn = reasixty_fxUserRename(tr, fx); !rn.empty()) shortName = std::move(rn);
    for (char& c : shortName) if (c == ';' || c == '\n') c = ' ';
    // Domain rides along so the tab can offer the right favourite bank — the
    // UF1 shows a Channel Strip or a Bus Comp, and the favourite is the SAME
    // shared base bank the UC1 uses, never a UF1-local one (Frank 2026-08-09
    // "geteilt mit UC1 — immer gleich!").
    const int isBc = reasixty_uf1TargetIsBc(tr, fx) ? 1 : 0;
    // A FACTORY strip (SSL's own Channel Strip 2 / 4K B/E/G / Link / BC2) drives
    // the UF1 from the built-in p188 table, and user_plugins refuses to create a
    // map that collides with a built-in — which is exactly why arming a learn on
    // one silently did nothing. Say so instead (Frank 2026-08-09).
    const int factory = uf8::lookupBuiltinByKey(uf8::fxPluginKey(tr, fx)) ? 1 : 0;
    // v16: the menu needs BOTH — the map's own mode (so it can cycle
    // Follow → On → Off) and whether it is on right now (so the button lights
    // correctly while following a global that is on). Packed as mode*2+lit to
    // keep the header field count unchanged.
    const int eqMode = um ? int(um->uf1EqGraph) : 0;
    const int eqLit  = (um && uf1EqGraphOn_(um->match)) ? 1 : 0;
    const int eqg    = eqMode * 2 + eqLit;
    char hdr[600];
    // `linked`: the UF1 shows this strip's pages right now, so the HUD may
    // follow its page and page it. Off in DAW / Sends / Meter / side-car, where
    // the device's page is clamped to 0 and following it undid every click
    // (Frank 22.09.). Before the name, which stays last.
    const int linked = reasixty_uf1ShowsStripPages() ? 1 : 0;
    snprintf(hdr, sizeof(hdr), "P;%d;%d;%d;%d;%d;%d;%d;%s",
                  haveMap ? uf1MapPageCount(um->uf1) : 1, page,
                  haveMap ? 1 : 0, isBc, factory, eqg, linked, shortName.c_str());
    out = hdr;
    auto emit = [&](const std::vector<UserUf1Slot>& v, int sk) {
        for (const auto& s : v) {
            // v14: an action-only soft-key has no param but IS a binding.
            if (s.vst3Param < 0 && !s.special) continue;
            // Same order the surfaces use: slot override → shared param name →
            // the UC1's engraved slot name → the plug-in's own. The canonical
            // step used to be device-side only, so the tab said "EQ High Gain"
            // where the UC1 and the UF1 said "HF Gain" (Frank 2026-08-09).
            std::string label = s.customLabel;
            if (label.empty() && s.special)
                label = uf1SpecialLabel_(s.special);
            if (label.empty()) label = user_plugins::paramLabelForKey(uf8::fxPluginKey(tr, fx), s.vst3Param);
            // Keyed by the MAP's match: that is the editor's key for the map.
            if (label.empty()) label = canonicalSlotNameForParam_(um->match, s.vst3Param);
            if (label.empty()) {
                char pn[64] = {0};
                TrackFX_GetParamName(tr, fx, s.vst3Param, pn, sizeof(pn));
                label = pn;
            }
            // The label rides last so a stray ';' in a param name can't shift
            // the numeric fields — the Lua splits the leading numerics, rest =
            // label. `ledRgb` (v12) and the inherited flag join them as numbers.
            char row[320];
            snprintf(row, sizeof(row), "\n%d;%d;%d;%d;%u;0;%s",
                          s.pos, sk, s.vst3Param, s.inverted ? 1 : 0,
                          s.ledRgb, label.c_str());
            out += row;
        }
    };
    if (haveMap) {
        emit(um->uf1.vpots,    0);
        emit(um->uf1.softKeys, 1);
    }
    // INHERITED positions on the shown page: what the UF1 actually drives where
    // this map binds nothing — the plug-in's learned CS/BC fill, or a built-in
    // strip's p188 slot. Same resolver the hardware runs
    // (reasixty_uf1EffectiveParam), so the tab cannot describe a different
    // layout than the device. Without these the tab drew "—" across a plug-in
    // whose UC1 map the UF1 was happily using (Frank 2026-08-09).
    for (int sk = 0; sk <= 1; ++sk) {
        const auto& v = haveMap ? (sk ? um->uf1.softKeys : um->uf1.vpots)
                                : std::vector<UserUf1Slot>{};
        for (int i = 0; i < kUserUf1PerPage; ++i) {
            const int flat = page * kUserUf1PerPage + i;
            if (haveMap) {
                const UserUf1Slot* s = uf1SlotAt(v, flat);
                if (s && (s->vst3Param >= 0 || s->special)) continue;  // explicit wins
            }
            const int p = reasixty_uf1EffectiveParam(tr, fx, sk != 0, page, i);
            std::string label;
            if (p < 0) {
                // No parameter — but a FACTORY strip still paints something
                // there: PLUG-IN, SOLO SAFE, HQ MODE, A/B, S/C MODE are label-
                // only actions. Listing positions by their param alone dropped
                // them from both editors while the hardware showed them.
                label = reasixty_uf1FactoryLabel(tr, fx, sk != 0, page, i);
                if (label.empty()) continue;
            } else {
                label = user_plugins::paramLabelForKey(uf8::fxPluginKey(tr, fx), p);
                if (label.empty())
                    label = canonicalSlotNameForParam_(um ? um->match : uf8::fxPluginKey(tr, fx), p);
                if (label.empty()) {
                    char pn[64] = {0};
                    TrackFX_GetParamName(tr, fx, p, pn, sizeof(pn));
                    label = pn;
                }
            }
            char row[320];
            snprintf(row, sizeof(row), "\n%d;%d;%d;0;0;1;%s",
                          flat, sk, p, label.c_str());
            out += row;
        }
    }
}

// Armed position for the surface highlight: pos | (softKeys << 8); -1 = none.
int hudUf1LearnArmed_()
{
    if (!g_hudUf1LearnActive) return -1;
    return g_hudUf1LearnPos | (g_hudUf1LearnSk ? 0x100 : 0);
}

// Armed cell encoded for the companion highlight (kind*8 + strip), -1 = none.
int hudUf8LearnArmed_()
{
    if (!g_hudUf8LearnActive) return -1;
    return g_hudUf8LearnKind * 8 + g_hudUf8LearnStrip;
}

// Clear the cell's mapping. V-Pot clears the whole slot (label/colour/travel
// reset with the binding, matching the Settings unbindUf8_); the strip kinds
// clear just {param, invert}. upsert + save. Returns true when changed.
bool hudUf8UnbindMatch_(const std::string& match, int kind, int fb, int vb, int strip)
{
    if (match.empty()) return false;
    auto cat = uf8::user_plugins::get();   // copy
    for (auto& m : cat.maps) {
        if (m.match != match) continue;
        if (kind == 0) {
            if (fb < 0 || fb >= uf8::kUserUf8FaderBankCount
             || vb < 0 || vb >= uf8::kUserUf8VpotBankCount
             || strip < 0 || strip >= 8) return false;
            m.uf8.banks.banks[fb][vb][strip] = uf8::UserUf8BankSlot{};
            uf8::user_plugins::upsert(m);
            uf8::user_plugins::save();
            return true;
        }
        auto p = uf8HudFieldPtrs_(m.uf8, kind, fb, vb, strip);
        if (!p.param) return false;
        *p.param = -1;
        if (p.invert) *p.invert = false;
        uf8::user_plugins::upsert(m);
        uf8::user_plugins::save();
        return true;
    }
    return false;
}

// Toggle the cell's invert flag. No-op when the cell isn't mapped.
bool hudUf8InvertMatch_(const std::string& match, int kind, int fb, int vb, int strip)
{
    if (match.empty()) return false;
    auto cat = uf8::user_plugins::get();   // copy
    for (auto& m : cat.maps) {
        if (m.match != match) continue;
        auto p = uf8HudFieldPtrs_(m.uf8, kind, fb, vb, strip);
        if (!p.param || !p.invert || *p.param < 0) return false;
        *p.invert = !*p.invert;
        uf8::user_plugins::upsert(m);
        uf8::user_plugins::save();
        return true;
    }
    return false;
}

bool hudUf8Unbind_(int kind, int strip, int fb, int vb, void* trV, int fx)
{
    std::string match;
    if (!hudUf8ResolveMatch_(trV, fx, match)) return false;
    return hudUf8UnbindMatch_(match, kind, fb, vb, strip);
}
bool hudUf8Invert_(int kind, int strip, int fb, int vb, void* trV, int fx)
{
    std::string match;
    if (!hudUf8ResolveMatch_(trV, fx, match)) return false;
    return hudUf8InvertMatch_(match, kind, fb, vb, strip);
}

// Set a V-Pot cell's mode (0 = Value/continuous, 1 = Toggle/binary push,
// 2 = StepCycle/rotary step-cycle). No-op for an unmapped cell or out-of-range
// banks. V-Pot only (kind 0). For StepCycle, materialise the bound param's
// discrete options if the list is empty so the V-Pot scrubs immediately.
bool hudUf8SetVpotModeMatch_(const std::string& match, int fb, int vb,
                             int strip, int mode, MediaTrack* tr, int fx)
{
    if (match.empty()) return false;
    if (fb < 0 || fb >= uf8::kUserUf8FaderBankCount
     || vb < 0 || vb >= uf8::kUserUf8VpotBankCount
     || strip < 0 || strip >= 8) return false;
    auto cat = uf8::user_plugins::get();   // copy
    for (auto& m : cat.maps) {
        if (m.match != match) continue;
        auto& s = m.uf8.banks.banks[fb][vb][strip];
        if (s.vst3Param < 0) return false;   // unmapped V-Pot → nothing to set
        s.vpotMode = (mode == 2) ? uf8::VPotMode::StepCycle
                   : (mode == 1) ? uf8::VPotMode::Toggle
                                 : uf8::VPotMode::Value;
        if (mode == 2 && s.vpotSteps.empty()
            && tr && fx >= 0 && ValidatePtr2(nullptr, tr, "MediaTrack*")) {
            double ss = 0, aa = 0, bb = 0; bool isT = false;
            int n = 0; double step = 1.0;
            if (TrackFX_GetParameterStepSizes(tr, fx, s.vst3Param,
                    &ss, &aa, &bb, &isT)) {
                if (isT) { n = 2; step = 1.0; }
                else if (ss > 0.0 && ss < 1.0) {
                    n = uf8::numStepsFor((float)ss); step = ss;
                }
            }
            for (int i = 0; i < n; ++i) {
                float nrm = (float)(i * step); if (nrm > 1.0f) nrm = 1.0f;
                s.vpotSteps.push_back(uf8::PushStep{s.vst3Param, nrm, true});
            }
        }
        uf8::user_plugins::upsert(m);
        uf8::user_plugins::save();
        return true;
    }
    return false;
}
bool hudUf8VpotMode_(int strip, int fb, int vb, int mode, void* trV, int fx)
{
    std::string match;
    if (!hudUf8ResolveMatch_(trV, fx, match)) return false;
    return hudUf8SetVpotModeMatch_(match, fb, vb, strip, mode,
                                   static_cast<MediaTrack*>(trV), fx);
}

// Set a V-Pot bank's display name (Top-Soft-Key label). Per V-Pot bank (0..7),
// NOT fader-bank-scoped. Empty label clears it. Shown on the hardware Top-Soft-
// Key LCD + in the HUD bank row.
bool hudUf8SetBankLabelMatch_(const std::string& match, int bank, const std::string& label)
{
    if (match.empty() || bank < 0 || bank >= uf8::kUserUf8VpotBankCount) return false;
    auto cat = uf8::user_plugins::get();   // copy
    for (auto& m : cat.maps) {
        if (m.match != match) continue;
        m.uf8.topSoftKeyLeds[bank].label = label;
        uf8::user_plugins::upsert(m);
        uf8::user_plugins::save();
        return true;
    }
    return false;
}
bool hudUf8BankLabel_(int bank, const char* label, void* trV, int fx)
{
    std::string match;
    if (!hudUf8ResolveMatch_(trV, fx, match)) return false;
    return hudUf8SetBankLabelMatch_(match, bank, label ? label : "");
}
bool hudUf8SetBankColourMatch_(const std::string& match, int bank, uint32_t rgb)
{
    if (match.empty() || bank < 0 || bank >= uf8::kUserUf8VpotBankCount) return false;
    rgb &= 0x00FFFFFFu;
    auto cat = uf8::user_plugins::get();   // copy
    for (auto& m : cat.maps) {
        if (m.match != match) continue;
        m.uf8.topSoftKeyLeds[bank].colour = rgb;
        uf8::user_plugins::upsert(m);
        uf8::user_plugins::save();
        return true;
    }
    return false;
}
bool hudUf8BankColour_(int bank, uint32_t rgb, void* trV, int fx)
{
    std::string match;
    if (!hudUf8ResolveMatch_(trV, fx, match)) return false;
    return hudUf8SetBankColourMatch_(match, bank, rgb);
}
// "Use plug-in names and colours" (UF8 Plug-in Mode), one flag per map. Both
// windows set it here.
bool uf8SetPluginNames_(const std::string& match, bool on)
{
    auto cat = user_plugins::get();   // copy
    for (auto& m : cat.maps) {
        if (m.match != match) continue;
        if (m.usePluginNames == on) return true;
        m.usePluginNames = on;
        user_plugins::upsert(m);
        persistAndReport_();
        return true;
    }
    return false;
}
bool hudUf8SetPluginNames_(bool on, void* trV, int fx)
{
    std::string match;
    return hudUf8ResolveMatch_(trV, fx, match) && uf8SetPluginNames_(match, on);
}
// Display colour-bar "fill all" — one colour for all 8 strips of the active
// (fb,vb) bank. Mirrors FX-Learn fillAllStripColours_ but targets the focused
// map (not g_editingMatch). rgb 0 = clear (back to track-colour fallback).
bool hudUf8FillStripColours_(uint32_t rgb, int fb, int vb, void* trV, int fx)
{
    std::string match;
    if (!hudUf8ResolveMatch_(trV, fx, match)) return false;
    if (fb < 0 || fb >= uf8::kUserUf8FaderBankCount) return false;
    if (vb < 0 || vb >= uf8::kUserUf8VpotBankCount)  return false;
    rgb &= 0x00FFFFFFu;
    auto cat = uf8::user_plugins::get();   // copy
    for (auto& m : cat.maps) {
        if (m.match != match) continue;
        for (int s = 0; s < 8; ++s)
            m.uf8.banks.banks[fb][vb][s].stripColour = rgb;
        uf8::user_plugins::upsert(m);
        uf8::user_plugins::save();
        return true;
    }
    return false;
}
// Display colour-bar single-strip setter — the HUD colour bar's left-click
// destination (right-click fills all via hudUf8FillStripColours_). Mirrors the
// FX-Learn per-strip picker (setUf8StripColour_) but targets the focused map.
bool hudUf8SetStripColour_(int strip, uint32_t rgb, int fb, int vb,
                           void* trV, int fx)
{
    std::string match;
    if (!hudUf8ResolveMatch_(trV, fx, match)) return false;
    if (strip < 0 || strip > 7) return false;
    if (fb < 0 || fb >= uf8::kUserUf8FaderBankCount) return false;
    if (vb < 0 || vb >= uf8::kUserUf8VpotBankCount)  return false;
    rgb &= 0x00FFFFFFu;
    auto cat = uf8::user_plugins::get();   // copy
    for (auto& m : cat.maps) {
        if (m.match != match) continue;
        m.uf8.banks.banks[fb][vb][strip].stripColour = rgb;
        uf8::user_plugins::upsert(m);
        uf8::user_plugins::save();
        return true;
    }
    return false;
}

// "Fill sequential" for a UF8 row — when cell (kind, strip) is mapped to a
// param whose name carries a digit run ("CH1 Volume"), bind strips to the right
// to "CH2 Volume", "CH3 Volume", … (width-preserving). Decoupled from the
// Settings fillSequentialUf8_ + g_editingMatch: param names come live from
// TrackFX_GetParamName on the resolved target. Propagates the source cell's
// invert flag (the simpler subset of the Settings version, which also carried
// colour/travel — those aren't surfaced in the HUD). Returns strips bound.
int hudUf8FillSeq_(int kind, int strip, int fb, int vb, void* trV, int fx)
{
    auto* tr = static_cast<MediaTrack*>(trV);
    if (!tr || fx < 0 || strip < 0 || strip > 7) return 0;
    if (!ValidatePtr2(nullptr, tr, "MediaTrack*")) return 0;
    std::string match;
    if (!hudUf8ResolveMatch_(trV, fx, match)) return 0;

    // Fill overflows past strip 7 onto the NEXT FADER bank (params 9-16 → fader
    // bank 2, …), mirroring Settings fillSequentialUf8_. EVERY kind shares the
    // fader-bank dimension; for V-Pots the V-Pot layer (vb) stays fixed and only
    // the fader bank advances. srcGlobal/lastGlobal flatten (faderBank, strip).
    const int srcGlobal  = fb * 8 + strip;
    const int lastGlobal = uf8::kUserUf8FaderBankCount * 8 - 1;
    if (srcGlobal >= lastGlobal) return 0;

    int curParam = -1;
    for (const auto& m : uf8::user_plugins::get().maps) {
        if (m.match != match) continue;
        auto p = uf8HudFieldPtrs_(const_cast<uf8::UserUf8Map&>(m.uf8),
                                  kind, fb, vb, strip);
        if (p.param) curParam = *p.param;
        break;
    }
    if (curParam < 0) return 0;

    char curName[256] = {0};
    if (!TrackFX_GetParamName(tr, fx, curParam, curName, sizeof(curName))) return 0;
    const std::string base(curName);

    size_t ds = std::string::npos, de = 0;
    for (size_t i = 0; i < base.size(); ++i) {
        if (std::isdigit(static_cast<unsigned char>(base[i]))) {
            ds = i; de = i + 1;
            while (de < base.size() &&
                   std::isdigit(static_cast<unsigned char>(base[de]))) ++de;
            break;
        }
    }
    if (ds == std::string::npos) return 0;
    const int curNum = std::atoi(base.substr(ds, de - ds).c_str());
    const int width  = static_cast<int>(de - ds);
    const std::string prefix = base.substr(0, ds);
    const std::string suffix = base.substr(de);

    const int total = TrackFX_GetNumParams(tr, fx);
    if (total <= 0) return 0;

    auto cat = uf8::user_plugins::get();   // copy
    uf8::UserPluginMap* editing = nullptr;
    for (auto& m : cat.maps) if (m.match == match) { editing = &m; break; }
    if (!editing) return 0;

    // Snapshot the FULL source binding so the Fill carries EVERY property — not
    // just param+invert as before (Frank 2026-06-25: V-Pot mode/StepCycle steps
    // + feel/range/curve/colour/label all propagate). V-Pot = whole bank-slot;
    // the strip struct holds all kinds so only the active one's fields are taken.
    const uf8::UserUf8BankSlot     srcVpotSlot =
        (kind == 0) ? editing->uf8.banks.banks[fb][vb][strip] : uf8::UserUf8BankSlot{};
    const uf8::UserUf8StripBinding srcStripB = editing->uf8.strips[fb][strip];

    int  filled = 0;
    char nm[256];
    for (int g = srcGlobal + 1; g <= lastGlobal; ++g) {
        const int targetNum = curNum + (g - srcGlobal);
        const int curFb     = g / 8;   // fader bank the overflow lands on
        const int s         = g % 8;   // strip within that fader bank
        char numBuf[16];
        snprintf(numBuf, sizeof(numBuf), "%0*d", width, targetNum);
        const std::string target = prefix + numBuf + suffix;
        int found = -1;
        for (int p = 0; p < total; ++p)
            if (TrackFX_GetParamName(tr, fx, p, nm, sizeof(nm)) && target == nm) { found = p; break; }
        if (found < 0) continue;
        // Copy ALL properties from the source to this overflow position (HUD kind
        // encoding: V-Pot 0, Fader 1, Solo 2, Cut 3, Sel 4).
        switch (kind) {
            case 0: { auto& bs = editing->uf8.banks.banks[curFb][vb][s];
                      bs = srcVpotSlot; bs.vst3Param = found;
                      bs.label = bumpLabelDigits_(srcVpotSlot.label, g - srcGlobal);
                      break; }
            case 1: { auto& ds = editing->uf8.strips[curFb][s];
                      ds.faderVst3Param = found; ds.faderInverted = srcStripB.faderInverted;
                      ds.faderLabel = bumpLabelDigits_(srcStripB.faderLabel, g - srcGlobal);
                      break; }
            case 2: { auto& ds = editing->uf8.strips[curFb][s];
                      ds.soloVst3Param = found; ds.soloColour = srcStripB.soloColour;
                      ds.soloInvert = srcStripB.soloInvert; break; }
            case 3: { auto& ds = editing->uf8.strips[curFb][s];
                      ds.cutVst3Param = found; ds.cutColour = srcStripB.cutColour;
                      ds.cutInvert = srcStripB.cutInvert; break; }
            case 4: { auto& ds = editing->uf8.strips[curFb][s];
                      ds.selVst3Param = found; ds.selColour = srcStripB.selColour;
                      ds.selInvert = srcStripB.selInvert; break; }
            default: continue;
        }
        ++filled;
    }
    if (filled > 0) {
        uf8::user_plugins::upsert(*editing);
        uf8::user_plugins::save();
    }
    return filled;
}

// ---- Learn-HUD interactivity: click-a-control + wiggle-to-learn -----
//
// The Learn-HUD arms a control with its command "learn;<controlIdx>"; main.cpp's
// hudRunCommand_ calls reasixty_hudArmLearn() with the *active* CS/BC targets resolved by
// activeCsBcTargets_. We then poll GetLastTouchedFX (reasixty_hudLearnTick,
// called every tick from onTimer) and, when the user wiggles a param of the
// active plug-in, bind it to that control on the active modifier layer.
//
// Crucially this is decoupled from g_editingMatch / g_fxLearnEditLayer (the
// Settings editor state): it targets the live focused plug-in by FX-identity
// name, so it works with Settings closed and won't hijack an open editor.
// Only USER maps are mutable — built-in SSL CS/BC maps are factory-fixed, so
// arming on one is refused (a hint is published instead).
int         g_hudLearnIdx     = -1;   // armed HUD control idx (-1 = none)
std::string g_hudLearnMatch;          // owning user-map match to bind into
int         g_hudLearnLinkIdx = -1;   // SSL 360 Link slot of the armed control
int         g_hudLearnTicks   = 0;    // arm timeout countdown (onTimer ticks)
int         g_hudLearnTr      = -2;   // GetLastTouchedFX baseline
int         g_hudLearnFx      = -1;
int         g_hudLearnParam   = -1;
double      g_hudLearnVal     = 0.0;  // see learnTouchIsFresh_
// CREATE-NEW mode: armed on an EMPTY CS/BC tab where no plug-in is recognised
// for the domain. -1 = bind into the existing g_hudLearnMatch; else the Domain
// value (ChannelStrip/BusComp) — the wiggled FX defines the plug-in and a fresh
// user map with this domain is created on bind (see hudLearnCreateAndBind_).
int         g_hudLearnCreateDom = -1;
// FX-Learn layer (Normal/Option/Control) captured AT ARM TIME — the modifier
// held when the control was touched/clicked, NOT when the param is wiggled.
// The wiggle needs the mouse on the plug-in GUI, which forces the modifier to
// be released (on macOS Control+mouse is even a right-click), so reading the
// live layer at bind always collapsed to Normal. You pick the layer by holding
// the modifier as you select the control; then release and wiggle freely.
// Frank 2026-06-16 (log-confirmed: arm layer=2 ctrlHeld=1 → bind layer=0).
int         g_hudLearnLayer = FxLayer::Normal;

void hudCancelLearn_()
{
    g_hudLearnIdx = -1;
    g_hudLearnMatch.clear();
    g_hudLearnLinkIdx = -1;
    g_hudLearnTicks = 0;
    g_hudLearnCreateDom = -1;
    g_hudLearnLayer = FxLayer::Normal;
}

// Find the user map that owns the active plug-in and write vst3Param onto the
// armed control's slot at `layer` (create the slot if absent). upsert + save
// so the binding sticks + the runtime cache reloads it. Returns true on apply.
bool hudLearnBindMatch_(const std::string& match, int linkIdx, int layer,
                        int vst3Param)
{
    if (match.empty() || linkIdx < 0 || vst3Param < 0) return false;
    if (layer < 0 || layer >= kNumFxLayers) layer = FxLayer::Normal;
    auto cat = user_plugins::get();   // copy
    for (auto& m : cat.maps) {
        if (m.match != match) continue;
        bool replaced = false;
        for (auto& s : m.slots) {
            if (s.linkIdx != linkIdx) continue;
            SlotLayer& lay = fxLayerOf(s, layer);
            // Re-binding to a different param invalidates a custom label.
            if (lay.vst3Param != vst3Param && !lay.customLabel.empty())
                lay.customLabel.clear();
            lay.vst3Param = vst3Param;
            lay.inverted  = false;
            // A fresh learn resets the control to a plain continuous/value
            // binding — clear any step-cycle so re-learning a knob that picked
            // up stray captured steps makes it a normal pot again (Frank
            // 2026-06-23). Curate a new cycle via the editor afterwards.
            lay.pushSteps.clear();
            replaced = true;
            break;
        }
        if (!replaced) {
            UserLinkSlot s{};
            s.linkIdx = linkIdx;
            SlotLayer& lay = fxLayerOf(s, layer);
            lay.vst3Param = vst3Param;
            lay.inverted  = false;
            m.slots.push_back(s);
        }
        user_plugins::upsert(m);
        user_plugins::save();
        return true;
    }
    return false;
}

// Domain-correct FX index for HUD control `idx`. The csFx/bcFx the onTimer drain
// passes come from activeCsBcTargets_, whose per-domain FX index is domain-BLIND
// — it can point CS↔BC at the wrong plug-in (Frank 2026-06-16). The DISPLAY
// (hudPublishUc1_) already re-resolves via lookupBindingsOnTrack; the EDIT path
// must do the same or a user-mapped plug-in resolves to the factory map and the
// HUD reports "Factory map — not editable" (Frank 2026-06-20). Returns the SAME
// (tr, fx) the display used so edit + display always agree. The passed csFx/bcFx
// are now ignored — they remain in the signatures only for call-site stability.
static bool hudDomainTarget_(int idx, void* csTrV, void* bcTrV,
                             MediaTrack*& trOut, int& fxOut)
{
    if (idx < 0 || idx >= kUc1ControlsCount) return false;
    const bool isBc = (kUc1Controls[idx].domain == Domain::BusComp);
    MediaTrack* tr = static_cast<MediaTrack*>(isBc ? bcTrV : csTrV);
    if (!tr || !ValidatePtr2(nullptr, tr, "MediaTrack*")) return false;
    const uc1::UC1Bindings b = uc1::lookupBindingsOnTrack(tr);
    const int fx = isBc ? b.busCompFxIdx : b.channelFxIdx;
    if (fx < 0) return false;
    trOut = tr; fxOut = fx;
    return true;
}

// Arm learn for HUD control `idx`. csTr/bcTr + fx are the active targets the
// caller (onTimer) resolved via activeCsBcTargets_; we pick the one matching
// the control's domain, confirm it's a USER-mapped plug-in, and arm.
void hudArmLearn_(int idx, void* csTrV, int csFx, void* bcTrV, int bcFx)
{
    hudCancelLearn_();
    if (idx < 0 || idx >= kUc1ControlsCount) return;
    const Uc1Control& c = kUc1Controls[idx];
    (void)csFx; (void)bcFx;   // superseded by the domain-correct index
    MediaTrack*  tr = nullptr; int fx = -1;
    hudDomainTarget_(idx, csTrV, bcTrV, tr, fx);

    // Capture the held-modifier layer NOW (arm time). The bind later reads this,
    // not the live layer, so releasing the modifier to wiggle the plug-in keeps
    // the chosen layer. (See g_hudLearnLayer.)
    g_hudLearnLayer = reasixty_fxLearnActiveLayer();
    if (g_hudLearnLayer < 0 || g_hudLearnLayer >= kNumFxLayers)
        g_hudLearnLayer = FxLayer::Normal;

    auto seedBaseline = [&] {
        int t = -1, f = -1, p = -1;
        if (GetLastTouchedFX(&t, &f, &p)) { g_hudLearnTr = t; g_hudLearnFx = f; g_hudLearnParam = p; }
        else                              { g_hudLearnTr = -1; g_hudLearnFx = -1; g_hudLearnParam = -1; }
        g_hudLearnVal = learnTouchedValue_(g_hudLearnTr, g_hudLearnFx, g_hudLearnParam);
    };

    // Existing-plug-in path: a CS/BC plug-in IS recognised on the focused track.
    if (tr && fx >= 0 && ValidatePtr2(nullptr, tr, "MediaTrack*")) {
        char name[512] = {0};
        if (fxIdentityName(tr, fx, name, sizeof(name))) {
            if (const UserPluginMap* um = uf8::userMapForFx(tr, fx)) {
                g_hudLearnIdx       = idx;
                g_hudLearnMatch     = um->match;
                g_hudLearnLinkIdx   = c.linkIdx;
                g_hudLearnCreateDom = -1;          // bind into the existing map
                g_hudLearnTicks     = 600;         // ~20 s at the 30 Hz onTimer rate
                seedBaseline();
                return;
            }
            // Recognised but no USER map = SSL built-in → factory-fixed.
            SetExtState("rea_sixty", "hud_hint", "Factory map \xE2\x80\x94 not editable", false);
            return;
        }
    }

    // No plug-in recognised for this domain (empty CS/BC tab) → CREATE-NEW mode:
    // the plug-in is unknown until the wiggle. We arm with an empty match and the
    // control's domain; on the wiggle hudLearnCreateAndBind_ builds a fresh user
    // map for the touched FX and binds. Lets the HUD bootstrap a virgin plug-in
    // without a Settings detour.
    g_hudLearnIdx       = idx;
    g_hudLearnMatch.clear();
    g_hudLearnLinkIdx   = c.linkIdx;
    g_hudLearnCreateDom = static_cast<int>(c.domain);
    g_hudLearnTicks     = 600;
    seedBaseline();
}

// Direct param assign from the HUD param list (no wiggle). `idx` is the armed
// HUD control, `vst3Param` the param picked in the list. Resolves the domain
// target exactly like hudArmLearn_, confirms a USER map owns it, and binds the
// param onto `layer` straight away. Returns true on apply.
bool hudBindParam_(int idx, int vst3Param, int layer,
                   void* csTrV, int csFx, void* bcTrV, int bcFx)
{
    if (idx < 0 || idx >= kUc1ControlsCount || vst3Param < 0) return false;
    const Uc1Control& c = kUc1Controls[idx];
    (void)csFx; (void)bcFx;   // superseded by the domain-correct index
    MediaTrack* tr = nullptr; int fx = -1;
    if (!hudDomainTarget_(idx, csTrV, bcTrV, tr, fx)) return false;
    char name[512] = {0};
    if (!fxIdentityName(tr, fx, name, sizeof(name))) return false;
    const UserPluginMap* um = uf8::userMapForFx(tr, fx);
    if (!um) {   // built-in SSL / no user map → factory-fixed, not editable
        SetExtState("rea_sixty", "hud_hint", "Factory map \xE2\x80\x94 not editable", false);
        return false;
    }
    return hudLearnBindMatch_(um->match, c.linkIdx, layer, vst3Param);
}

// Resolve HUD control `idx` → owning USER-map match + its SSL linkIdx using the
// active CS/BC targets (same domain pick as hudArmLearn_/hudBindParam_). Returns
// false for built-in / unmapped plug-ins (publishes the factory-fixed hint).
bool hudResolveControlMatch_(int idx, void* csTrV, int csFx, void* bcTrV, int bcFx,
                             std::string& outMatch, int& outLinkIdx)
{
    if (idx < 0 || idx >= kUc1ControlsCount) return false;
    const Uc1Control& c = kUc1Controls[idx];
    (void)csFx; (void)bcFx;   // superseded by the domain-correct index
    MediaTrack* tr = nullptr; int fx = -1;
    if (!hudDomainTarget_(idx, csTrV, bcTrV, tr, fx)) return false;
    char name[512] = {0};
    if (!fxIdentityName(tr, fx, name, sizeof(name))) return false;
    const UserPluginMap* um = uf8::userMapForFx(tr, fx);
    if (!um) {
        SetExtState("rea_sixty", "hud_hint", "Factory map \xE2\x80\x94 not editable", false);
        return false;
    }
    outMatch = um->match; outLinkIdx = c.linkIdx;
    return true;
}

// Clear the control's mapping on `layer`. Mirrors unbindSlot_ on the bindings
// page — clearing the Normal layer RETIRES THE CONTROL, so the whole slot goes
// including the Option/Control overlays; an overlay left behind would keep the
// control alive under a modifier with nothing underneath it. A modifier layer
// clears only that overlay, and the slot goes only once no layer holds
// anything. upsert+save. Returns true when something changed.
bool hudUnbindMatch_(const std::string& match, int linkIdx, int layer)
{
    if (match.empty() || linkIdx < 0) return false;
    if (layer < 0 || layer >= kNumFxLayers) layer = FxLayer::Normal;
    auto cat = user_plugins::get();   // copy
    for (auto& m : cat.maps) {
        if (m.match != match) continue;
        bool changed = false;
        if (layer == FxLayer::Normal) {
            const auto before = m.slots.size();
            m.slots.erase(
                std::remove_if(m.slots.begin(), m.slots.end(),
                    [&](const UserLinkSlot& s) { return s.linkIdx == linkIdx; }),
                m.slots.end());
            changed = (m.slots.size() != before);
        } else {
            for (auto& s : m.slots) {
                if (s.linkIdx != linkIdx) continue;
                SlotLayer& lay = fxLayerOf(s, layer);
                if (lay.vst3Param >= 0 || !lay.pushSteps.empty()
                    || !lay.customLabel.empty() || lay.inverted) {
                    lay = SlotLayer{};
                    changed = true;
                }
                break;
            }
            // Drop the slot once nothing is mapped on any layer.
            const auto before = m.slots.size();
            m.slots.erase(
                std::remove_if(m.slots.begin(), m.slots.end(),
                    [&](const UserLinkSlot& s) {
                        return s.linkIdx == linkIdx
                            && !fxLayerMapped(s)
                            && !hasAnyModLayer(s);
                    }),
                m.slots.end());
            if (m.slots.size() != before) changed = true;
        }
        if (!changed) return false;
        user_plugins::upsert(m);
        user_plugins::save();
        return true;
    }
    return false;
}

// Toggle the invert flag for the control on `layer`. Operates on the slot's
// layer-specific SlotLayer; no-op when the control isn't mapped on that layer.
bool hudInvertMatch_(const std::string& match, int linkIdx, int layer)
{
    if (match.empty() || linkIdx < 0) return false;
    if (layer < 0 || layer >= kNumFxLayers) layer = FxLayer::Normal;
    auto cat = user_plugins::get();   // copy
    for (auto& m : cat.maps) {
        if (m.match != match) continue;
        for (auto& s : m.slots) {
            if (s.linkIdx != linkIdx) continue;
            SlotLayer& lay = fxLayerOf(s, layer);
            if (lay.vst3Param < 0 && lay.pushSteps.empty()) return false;
            lay.inverted = !lay.inverted;
            user_plugins::upsert(m);
            user_plugins::save();
            return true;
        }
        return false;
    }
    return false;
}

// Set the per-control display override (customLabel) on `layer`. Empty label
// reverts to the default name. No-op when the control isn't mapped on the layer.
bool hudRenameMatch_(const std::string& match, int linkIdx, int layer,
                     const std::string& label)
{
    if (match.empty() || linkIdx < 0) return false;
    if (layer < 0 || layer >= kNumFxLayers) layer = FxLayer::Normal;
    // ⇨ A PARAMETER HAS ONE NAME, EVERYWHERE (Frank 2026-09-16). This wrote the
    // SLOT's own customLabel while the FX-Learn page writes the shared
    // per-parameter name (v13), so the same rename landed in two different
    // places depending on which panel you typed it in — and the surfaces read
    // the slot label FIRST, so a HUD rename stayed local while a page rename
    // travelled to the UC1, the UF8 and the UF1 alike. Write the shared name,
    // and clear the slot-local one so it cannot shadow what you just typed.
    int param = -1;
    for (const auto& m : user_plugins::get().maps) {
        if (m.match != match) continue;
        for (const auto& s : m.slots) {
            if (s.linkIdx != linkIdx) continue;
            const SlotLayer& lay = fxLayerOf(const_cast<UserLinkSlot&>(s), layer);
            if (lay.vst3Param < 0 && lay.pushSteps.empty()) return false;
            param = lay.vst3Param;
            break;
        }
        break;
    }
    auto cat = user_plugins::get();   // copy
    bool touched = false;
    for (auto& m : cat.maps) {
        if (m.match != match) continue;
        for (auto& s : m.slots) {
            if (s.linkIdx != linkIdx) continue;
            SlotLayer& lay = fxLayerOf(s, layer);
            if (lay.vst3Param < 0 && lay.pushSteps.empty()) return false;
            if (!lay.customLabel.empty()) { lay.customLabel.clear(); touched = true; }
            break;
        }
        break;
    }
    if (touched) {
        for (auto& m : cat.maps) {
            if (m.match != match) continue;
            user_plugins::upsert(m);
            break;
        }
        user_plugins::save();
    }
    // A step-cycle slot has no single parameter to name; its label stays local.
    if (param < 0) return touched;
    return setSharedParamLabel_(match, param, label) || touched;
}

// Unbind / invert / rename the HUD control `idx` on `layer`. Resolve the owning
// user map from the active CS/BC targets, then mutate. Returns true on apply.
bool hudUnbind_(int idx, int layer, void* csTrV, int csFx, void* bcTrV, int bcFx)
{
    std::string match; int linkIdx = -1;
    if (!hudResolveControlMatch_(idx, csTrV, csFx, bcTrV, bcFx, match, linkIdx))
        return false;
    return hudUnbindMatch_(match, linkIdx, layer);
}
bool hudInvert_(int idx, int layer, void* csTrV, int csFx, void* bcTrV, int bcFx)
{
    std::string match; int linkIdx = -1;
    if (!hudResolveControlMatch_(idx, csTrV, csFx, bcTrV, bcFx, match, linkIdx))
        return false;
    return hudInvertMatch_(match, linkIdx, layer);
}
bool hudRename_(int idx, int layer, const char* label,
                void* csTrV, int csFx, void* bcTrV, int bcFx)
{
    std::string match; int linkIdx = -1;
    if (!hudResolveControlMatch_(idx, csTrV, csFx, bcTrV, bcFx, match, linkIdx))
        return false;
    return hudRenameMatch_(match, linkIdx, layer, label ? label : "");
}

// Short (<=7 ASCII) zone label derived from an FX identity name — seeds a new
// user map's displayShort (editable later in Settings). Strips a leading
// "VST3:"/"VST:"/"AU:"/"JS:" source prefix, then takes the first printable run.
std::string hudShortLabel_(const char* name)
{
    const char* q = name ? name : "";
    for (const char* pfx : { "VST3:", "VST2:", "VST:", "AU:", "JS:", "CLAP:" }) {
        const size_t n = std::strlen(pfx);
        if (std::strncmp(q, pfx, n) == 0) { q += n; break; }
    }
    while (*q == ' ') ++q;
    std::string s;
    for (; *q && s.size() < 12; ++q)
        if (static_cast<unsigned char>(*q) > 32 &&
            static_cast<unsigned char>(*q) < 127) s += *q;
    if (s.empty()) s = "FX";
    return s;
}

// CREATE-NEW bind: the user armed a control on an empty CS/BC tab and then
// wiggled a param on a not-yet-mapped plug-in. Build a fresh user map for the
// wiggled FX (match = its full identity name, domain = the armed control's
// domain) with a param snapshot, bind the param onto the control's slot, then
// upsert + save. Mirrors the Settings "+New" create path + snapshotParamsFor_.
// Refuses SSL/built-in collisions and Acustica (whose engine faults under
// param enumeration — [[acustica-crash-setdefaultdlldirectories]]).
// ⇨ AND STAY ON WHAT YOU JUST MAPPED. The moment a plug-in gets a map it stops
// being "the unmapped one under the cursor", the HUD's bootstrap ends, and the
// CS/BC target falls back to the track's instance cursor — which still points at
// whatever was mapped before. Map a Pro-Q on a track that also carries a 4K E
// and the panel jumps to the 4K E the instant the work lands (Frank 2026-09-04:
// "nach dem mapping schaltet er gleich auf das 4k e. muss manuel zurück auf
// pro-q4"). Moving the cursor onto the new instance is the whole fix, and it is
// the same cursor Instance Cycle writes, so nothing else has to learn about it.
static void pointInstanceCursorAt_(MediaTrack* tr, int fx, uf8::Domain dom)
{
    if (!tr || fx < 0 || !ValidatePtr2(nullptr, tr, "MediaTrack*")) return;
    const int ord = uc1::instanceIndexForFx(tr, fx);
    if (ord < 0) return;                       // not a recognised CS/BC binding
    if      (dom == uf8::Domain::ChannelStrip) uc1::setCsInstanceIndex(tr, ord);
    else if (dom == uf8::Domain::BusComp)      uc1::setBcInstanceIndex(tr, ord);
}

// ⇨ NO DIALOG FOR A PLUG-IN THAT IS ALREADY IN FRONT OF YOU. A map needs three
// answers — the match substring, the short label and the mode — and the +New
// dialog asks for all three. The Learn-HUD never asks: accepting an AutoLearn
// proposal or touching the first control derives them (match root from the FX
// name, short label from the same, domain from the tab) and the map is born
// (see the AutoLearn apply path). The editor knew the plug-in from its banner
// and still sent the user through the dialog (Frank 2026-09-16: "ich bin schon
// im gewünschten Modus, sollte das Plugin nicht einfach sofort Map-bar sein?").
// Same derivation here, with the MOCKUP standing in for the HUD's tab, and
// everything it decided stays editable in the fields right below the banner.
// Returns true when the editor is now on a map for that plug-in.
bool mapActiveUnmappedFx_()
{
    if (g_activeUnmappedFx.empty()) return false;
    // ⛔ The plug-in is the live instance the banner found, by KEY (Frank
    // 2026-12-09). The banner's text is the instance's display name (a rename
    // shows as the user wrote it); the map is named after the factory name,
    // because it serves every instance of the plug-in.
    if (!g_activeUnmappedTr || g_activeUnmappedFxIdx < 0
        || !ValidatePtr2(nullptr, g_activeUnmappedTr, "MediaTrack*")) return false;

    auto switchTo = [&](const std::string& mt) {
        g_editingMatch     = mt;
        g_listeningLinkIdx = -1;
        SetExtState("ReaSixty", "fxLearnLastMatch", mt.c_str(), true);
    };
    // Someone got there first (a second click, an import, the dialog, an older
    // map taken over): go to it.
    std::string key;
    if (const UserPluginMap* ex = userMapAdopting_(g_activeUnmappedTr,
                                                   g_activeUnmappedFxIdx, &key)) {
        switchTo(ex->match);
        return true;
    }
    // A factory plug-in is not ours to shadow.
    if (key.empty() || uf8::lookupBuiltinByKey(key)) return false;
    char factoryNm[512] = {0};
    if (!fxIdentityName(g_activeUnmappedTr, g_activeUnmappedFxIdx,
                        factoryNm, sizeof(factoryNm)) || !factoryNm[0]) return false;
    const std::string match = user_plugins::uniqueMatch(deriveMatchRoot_(factoryNm));
    if (match.empty()) return false;

    // The mockup is the editor's equivalent of the HUD tab: UC1 → channel strip,
    // UF8 → UF8-only, UF1 → UF1-only. Read from ExtState because the radio lives
    // in a static local of the draw function.
    int mock = 1;
    if (const char* v = GetExtState("ReaSixty", "fxLearnMockup"); v && *v)
        mock = std::atoi(v);
    UserPluginMap m{};
    m.match        = match;
    m.pluginKey    = key;
    m.originalName = factoryNm;
    m.displayShort = deriveShortLabel_(factoryNm);
    if (mock == 2)      { m.domain = Domain::None; m.uf1Mode = true; }
    else if (mock == 1) { m.domain = Domain::None; m.uf8Mode = true; }
    else                { m.domain = Domain::ChannelStrip; }
    const Domain createdDom = m.domain;
    user_plugins::upsert(std::move(m));
    persistAndReport_();
    if (!g_lastSaveError.empty()) return false;
    switchTo(match);
    // The banner has just been answered: it asked for a map and there is one.
    // The follow-detector would catch up on the next frame via the catalog
    // generation, but the button and the banner sit in the same frame and a
    // stale "no map yet" under a freshly created map reads like a failure.
    g_activeUnmappedFx.clear();

    // The live instance the banner found: snapshot its parameters so the editor
    // stays usable with no instance loaded, and leave the cursor on it.
    if (g_activeUnmappedTr && g_activeUnmappedFxIdx >= 0
        && ValidatePtr2(nullptr, g_activeUnmappedTr, "MediaTrack*")) {
        EditingFx efx{ g_activeUnmappedTr, g_activeUnmappedFxIdx, true };
        snapshotParamsFor_(match, efx);
        pointInstanceCursorAt_(g_activeUnmappedTr, g_activeUnmappedFxIdx,
                               createdDom);
    }
    return true;
}

bool hudLearnCreateAndBind_(MediaTrack* tr, int fx, uf8::Domain domain,
                            int linkIdx, int layer, int vst3Param)
{
    if (!tr || fx < 0 || linkIdx < 0 || vst3Param < 0) return false;
    if (!ValidatePtr2(nullptr, tr, "MediaTrack*")) return false;
    char name[512] = {0};
    if (!fxIdentityName(tr, fx, name, sizeof(name)) || !name[0]) return false;
    std::string key;
    // Race / double-fire, or an older map taken over: just bind.
    if (const UserPluginMap* ex = userMapAdopting_(tr, fx, &key))
        return hudLearnBindMatch_(ex->match, linkIdx, layer, vst3Param);
    if (key.empty() || uf8::lookupBuiltinByKey(key)) return false;   // SSL built-in
    const std::string match = user_plugins::uniqueMatch(name);
    if (layer < 0 || layer >= kNumFxLayers) layer = FxLayer::Normal;

    UserPluginMap m;
    m.match        = match;
    m.pluginKey    = key;
    m.displayShort = hudShortLabel_(name);
    m.domain       = domain;
    m.uf8Mode      = false;        // CS/BC map; UF8 strip mode opt-in stays off
    m.isDefault    = false;

    // Param snapshot (so the param list works later) — skipped for Acustica.
    if (!uf8::fxIsAcustica(tr, fx)) {
        const int n = TrackFX_GetNumParams(tr, fx);
        m.paramSnapshot.reserve(static_cast<size_t>(n));
        char pn[256];
        for (int p = 0; p < n; ++p) {
            UserParamInfo pi{};
            pi.vst3Param = p;
            if (TrackFX_GetParamName(tr, fx, p, pn, sizeof(pn))) pi.name = pn;
            if (isReaperMidiParam_(pi.name.c_str())) continue;
            double mn = 0, mx = 1, def = 0;
            TrackFX_GetParamEx(tr, fx, p, &mn, &mx, &def);
            const double range = mx - mn;
            pi.defaultNorm = (range > 1e-9) ? (def - mn) / range : 0.5;
            double step = 0, smallStep = 0, largeStep = 0; bool isToggle = false;
            TrackFX_GetParameterStepSizes(tr, fx, p, &step, &smallStep,
                                          &largeStep, &isToggle);
            pi.wasEnum = isToggle || step >= 0.5;
            m.paramSnapshot.push_back(std::move(pi));
        }
        m.functionalParamCount = countFunctionalParams_(tr, fx);
        m.snapshotTakenAt = static_cast<int64_t>(std::time(nullptr));
    }

    // Bind the wiggled param onto the armed control's slot.
    UserLinkSlot sl{};
    sl.linkIdx = linkIdx;
    SlotLayer& lay = fxLayerOf(sl, layer);
    lay.vst3Param = vst3Param;
    lay.inverted  = false;
    m.slots.push_back(std::move(sl));

    const uf8::Domain createdDom = m.domain;
    user_plugins::upsert(std::move(m));
    user_plugins::save();
    pointInstanceCursorAt_(tr, fx, createdDom);
    return true;
}

// Poll for the wiggle. Returns true the tick a bind lands (caller refreshes
// the published assignments). The bind uses g_hudLearnLayer (captured at ARM
// time), NOT the live `activeLayer` — see g_hudLearnLayer. `activeLayer` is
// kept in the signature for the caller but deliberately unused here.
bool hudLearnTick_(int activeLayer)
{
    (void)activeLayer;
    if (g_hudLearnIdx < 0) return false;
    if (--g_hudLearnTicks <= 0) { hudCancelLearn_(); return false; }
    int t = -1, f = -1, p = -1;
    if (!GetLastTouchedFX(&t, &f, &p)) return false;
    const double v = learnTouchedValue_(t, f, p);
    if (!learnTouchIsFresh_(t, f, p, v, g_hudLearnTr, g_hudLearnFx,
                            g_hudLearnParam, g_hudLearnVal)) return false;
    g_hudLearnTr = t; g_hudLearnFx = f; g_hudLearnParam = p;
    g_hudLearnVal = v;
    MediaTrack* tr = (t == 0) ? GetMasterTrack(nullptr)
                   : (t > 0)  ? GetTrack(nullptr, t - 1) : nullptr;
    if (!tr) return false;
    char name[512] = {0};
    if (!fxIdentityName(tr, f, name, sizeof(name))) return false;
    // CREATE-NEW mode: any wiggled FX defines the (virgin) plug-in — build a
    // fresh map for it in the armed domain, no match filter.
    if (g_hudLearnCreateDom >= 0) {
        const auto dom = static_cast<uf8::Domain>(g_hudLearnCreateDom);
        if (hudLearnCreateAndBind_(tr, f, dom, g_hudLearnLinkIdx, g_hudLearnLayer, p)) {
            hudCancelLearn_();
            return true;
        }
        return false;
    }
    if (!fxIsMapNamed_(tr, f, g_hudLearnMatch)) return false;
    if (hudLearnBindMatch_(g_hudLearnMatch, g_hudLearnLinkIdx, g_hudLearnLayer, p)) {
        hudCancelLearn_();
        return true;
    }
    return false;
}

// ---- the UC1 view's rules, for both settings windows ----------------------------
// Defined in the section "what FX Learn shows and does, for both settings
// windows"; declared here, where the ImGui view that stood below called them.
// A control of the UC1 view as it stands on the layer being edited.
struct FxlUc1Ctl {
    const uf8::LinkSlot* slot = nullptr;   // null: the map's layout has no such slot, the control takes nothing
    int  mapped   = -1;                    // the parameter on the layer being edited
    bool isMapped = false, isListen = false, exists = false;
    bool isPushCycleKnob = false;          // a knob: its list is a "Step cycle (turn)"
    bool isStepCycleCtrl = false;          // it can carry a push / step cycle (all but the two IN toggles)
    bool hasPushSteps    = false;
    bool inheritsNormal  = false;          // nothing of its own on this layer, bound on Normal
    // The marks of a bound control. ⇨ Read from the slot's base (the Normal
    // layer) on every layer, as the view always has; the menu reads the layer
    // being edited.
    bool  inverted = false;
    float rangeMin = 0.0f, rangeMax = 1.0f, sens = 1.0f;
    bool  hasCurve = false, knobCustom = false;
};
enum { kFxlCtlMissing = 0, kFxlCtlListening, kFxlCtlBound, kFxlCtlSteps, kFxlCtlInherited, kFxlCtlUnbound };
FxlUc1Ctl   fxlUc1Ctl_(const Uc1Control& ctrl, const uf8::PluginMap& topo);
int         fxlUc1State_(const FxlUc1Ctl& c);
std::string fxlUc1Tip_(const FxlUc1Ctl& c, const EditingFx& fx);
void        fxlUc1Click_(const Uc1Control& ctrl, const FxlUc1Ctl& c);
inline int  fxlUc1Class_(const Uc1Control& ctrl) { return (ctrl.kind == Uc1Control::Knob) ? 0 : 1; }
// A bound control drags onto another of its kind; one that listens does not.
inline bool fxlUc1Draggable_(const FxlUc1Ctl& c) { return c.exists && c.isMapped && !c.isListen; }
// A bound knob with a travel of its own shows it: marks at Min and Max, and one for a curve.
inline bool fxlUc1ShowsTravel_(const Uc1Control& ctrl, const FxlUc1Ctl& c)
{
    return c.isMapped && ctrl.kind == Uc1Control::Knob && c.knobCustom;
}
void        fxlUc1DropParam_(const Uc1Control& ctrl, const uf8::PluginMap& topo, int p);
void        fxlUc1DropControl_(int linkFrom, int layerFrom, int classFrom, const Uc1Control& to, bool copy);
bool        fxlUc1HasMenu_(const FxlUc1Ctl& c);
std::string fxlUc1MenuTitle_(const FxlUc1Ctl& c, const EditingFx& fx);
// What the menu reads from the layer being edited.
struct FxlUc1MenuVals {
    bool        inverted = false;
    std::string label;
    float       rangeMin = 0.0f, rangeMax = 1.0f, sensitivity = 1.0f;
    bool        hasCurve = false;
    uf8::VPotPolarity polarity = uf8::VPotPolarity::Unipolar;
    double      defaultNorm = 0.5;
};
FxlUc1MenuVals fxlUc1MenuVals_(int linkIdx);
bool        fxlUc1HasTrackPolarity_(const Uc1Control& ctrl);
void        fxlUc1SendToUf1_(int linkIdx);
void        fxlUc1Clear_(int linkIdx);
// ---- end of the declarations ---------------------------------------------------

// ===========================================================================
// Learn-HUD full-parity bridge (Frank 2026-06-20).
//
// The Learn HUD (Lua companion) talks to the extension over ExtState string
// channels. To give its right-click menu the SAME knob-tuning power as the
// FX-Learn page — polarity, knob travel (min/max), push-reset, sensitivity,
// curve editor, and feel presets — we (a) PUBLISH each mapped UC1 knob's
// per-layer tuning state (hud_detail) + the global feel-preset list
// (hud_feel), and (b) accept commands that mutate those fields.
//
// The mutators reuse the exact FX-Learn setters (setSlot* / feel*) by
// temporarily pointing g_editingMatch + g_fxLearnEditLayer at the HUD's
// resolved map + captured layer, then restoring. Safe because a HUD command
// (hudRunCommand_) and the FX-Learn render never interleave on the main thread.
// ---------------------------------------------------------------------------

// Read a slot's layer-specific tuning fields straight from the catalog (no
// dependence on g_editingMatch). Returns false when the slot isn't found.
bool hudReadSlotLayer_(const std::string& match, int linkIdx, int layer,
                       uf8::SlotLayer& out)
{
    if (match.empty() || linkIdx < 0) return false;
    if (layer < 0 || layer >= kNumFxLayers) layer = FxLayer::Normal;
    for (const auto& m : user_plugins::get().maps) {
        if (m.match != match) continue;
        for (const auto& s : m.slots)
            if (s.linkIdx == linkIdx) { out = uf8::fxLayerOf(s, layer); return true; }
        break;
    }
    return false;
}

// Build hud_detail: one line per MAPPED UC1 knob on `layer`. Fields:
//   idx;pol;rmin;rmax;sens;dn;stepped;nsteps;t0:v0,t1:v1,...
// pol 0=Unipolar 1=Bipolar. Curve CSV omitted (trailing field empty) when
// the knob has no breakpoints. Only knobs that resolve to an editable USER
// map are listed (factory maps carry no tuning state).
std::string hudBuildDetail_(void* csTrV, int csFx, void* bcTrV, int bcFx,
                            int layer)
{
    (void)csFx; (void)bcFx;   // superseded by hudDomainTarget_'s index
    std::string out;
    char head[128];
    for (int i = 0; i < kUc1ControlsCount; ++i) {
        const Uc1Control& c = kUc1Controls[i];
        if (c.kind != Uc1Control::Knob) continue;
        // Resolve WITHOUT hudResolveControlMatch_ — that one publishes the
        // "Factory map" hint as a side effect, and running it for every knob
        // each tick spammed the banner permanently (Frank 2026-06-20). Resolve
        // quietly here; an unresolved / factory control just gets no detail row.
        MediaTrack* tr = nullptr; int fx = -1;
        if (!hudDomainTarget_(i, csTrV, bcTrV, tr, fx)) continue;
        char nm[512] = {0};
        if (!fxIdentityName(tr, fx, nm, sizeof(nm))) continue;
        const UserPluginMap* um = uf8::userMapForFx(tr, fx);
        if (!um) continue;
        const std::string match = um->match;
        const int linkIdx = c.linkIdx;
        uf8::SlotLayer lay;
        if (!hudReadSlotLayer_(match, linkIdx, layer, lay)) continue;
        if (lay.vst3Param < 0) continue;   // not mapped on this layer
        // Stepped probe on the live param so the curve editor can disable the
        // canvas + snap Min/Max — mirrors the FX-Learn page.
        int stepped = 0, nsteps = 0;
        {
            double pS = 0, pSm = 0, pL = 0; bool isT = false;
            if (TrackFX_GetParameterStepSizes(tr, fx, lay.vst3Param,
                    &pS, &pSm, &pL, &isT) && !isT && pS > 0.0) {
                stepped = 1;
                nsteps  = uf8::numStepsFor(static_cast<float>(pS));
            }
        }
        snprintf(head, sizeof(head), "%d;%d;%.4f;%.4f;%.3f;%.4f;%d;%d;",
            i,
            (lay.polarity == uf8::VPotPolarity::Bipolar) ? 1 : 0,
            lay.rangeMin, lay.rangeMax, lay.sensitivity, lay.defaultNorm,
            stepped, nsteps);
        out += head;
        for (size_t k = 0; k < lay.curvePoints.size(); ++k) {
            char pc[48];
            snprintf(pc, sizeof(pc), "%s%.4f:%.4f",
                          k ? "," : "",
                          lay.curvePoints[k].first, lay.curvePoints[k].second);
            out += pc;
        }
        out += '\n';
    }
    return out;
}

// Build hud_feel: the ten global feel-preset slots — "slot;used;name" per line.
// ⇨ WHERE IS THIS PARAM USED — the complete answer, which the HUD cannot work
// out for itself. Its param list used to tint bound rows green by matching
// param NAMES against the assign payloads, and those payloads only describe the
// banks that are LIVE: of the 64 V-Pot places (2 fader banks x 8 V-Pot banks x
// 8 strips) it could see eight, so a param bound on any other bank read as
// free. EXT FUNCS it never saw at all — the same defect the FX-Learn page had
// until 2026-07-21, where curated EXT params showed as free and got bound twice.
//
// So the extension answers instead: it holds the whole map. Keyed by PARAM
// INDEX (exact) rather than by name (a guess), one record per binding:
//
//   <scope>\t<param>\t<label>   scope: 'c' CS target, 'b' BC, '8' UF8
//
// records joined by ';'. The label vocabulary is the FX-Learn page's, shortened
// for a 240 px drawer: the canonical slot name on the UC1 ("Fader Level"),
// "V-Pot fb.bk.str", "Fader fb.str", "EXT: <name>". A param bound more than
// once keeps the FIRST label and gains " (+)", as in Settings.
//
// ⛔ NO NEWLINES, and the separators are scrubbed out of user-typed EXT FUNCS
// names: this travels through ExtState, where a newline truncates the value at
// the first line and the rest is silently lost.
// The UF1 tab is deliberately absent — the HUD has the complete UF1 cell list
// already and builds those labels itself.
std::string hudBuildUsedBy_(void* csTrV, int csFx, void* bcTrV, int bcFx,
                            void* u8TrV, int u8Fx)
{
    std::string out;
    auto scrub = [](std::string v) {
        for (char& ch : v) if (ch == ';' || ch == '\t' || ch == '\n') ch = ' ';
        return v;
    };
    auto emitMap = [&](char scope, MediaTrack* tr, int fx) {
        if (!tr || fx < 0) return;
        char nm[512] = {0};
        if (!fxIdentityName(tr, fx, nm, sizeof(nm))) return;
        const UserPluginMap* m = uf8::userMapForFx(tr, fx);
        if (!m) return;
        // Insertion-ordered on purpose: the payload is diff-guarded against the
        // last publish, and an unordered container would reshuffle it between
        // ticks and re-send an identical map forever. Sizes here are dozens, so
        // the linear find costs nothing.
        std::vector<std::pair<int, std::string>> used;
        auto note = [&](int vp, std::string lbl) {
            if (vp < 0) return;
            for (auto& kv : used) {
                if (kv.first != vp) continue;
                if (kv.second.find("(+)") == std::string::npos)
                    kv.second += " (+)";
                return;
            }
            used.emplace_back(vp, std::move(lbl));
        };
        // UC1 slots — canonical name from the map's own domain topology.
        if (const PluginMap* topo = canonicalTopology_(m->domain)) {
            for (const auto& sl : m->slots) {
                const LinkSlot* bs = findSlotByLinkIdx(*topo, sl.linkIdx);
                note(sl.vst3Param, bs && bs->name ? bs->name : "(slot)");
            }
        }
        char buf[64];
        for (int fb = 0; fb < kUserUf8FaderBankCount; ++fb) {
            for (int vb = 0; vb < kUserUf8VpotBankCount; ++vb) {
                for (int st = 0; st < 8; ++st) {
                    const auto& bs = m->uf8.banks.banks[fb][vb][st];
                    if (bs.vst3Param < 0) continue;
                    snprintf(buf, sizeof(buf), "V-Pot %d.%d.%d",
                                  fb + 1, vb + 1, st + 1);
                    note(bs.vst3Param, buf);
                }
            }
        }
        for (int fb = 0; fb < kUserUf8FaderBankCount; ++fb) {
            for (int st = 0; st < 8; ++st) {
                const auto& sb = m->uf8.strips[fb][st];
                snprintf(buf, sizeof(buf), "Fader %d.%d", fb + 1, st + 1);
                note(sb.faderVst3Param, buf);
                snprintf(buf, sizeof(buf), "Solo %d.%d",  fb + 1, st + 1);
                note(sb.soloVst3Param, buf);
                snprintf(buf, sizeof(buf), "Cut %d.%d",   fb + 1, st + 1);
                note(sb.cutVst3Param,  buf);
                snprintf(buf, sizeof(buf), "Sel %d.%d",   fb + 1, st + 1);
                note(sb.selVst3Param,  buf);
            }
        }
        // EXT FUNCS — decoupled from `slots`, so nothing above covers them.
        for (const auto& e : m->extFuncs) {
            if (e.vst3Param < 0) continue;
            note(e.vst3Param, e.name.empty() ? std::string("EXT FUNCS")
                                             : ("EXT: " + scrub(e.name)));
        }
        for (const auto& kv : used) {
            if (!out.empty()) out += ';';
            out += scope;
            out += '\t';
            out += std::to_string(kv.first);
            out += '\t';
            out += kv.second;
        }
    };
    emitMap('c', static_cast<MediaTrack*>(csTrV), csFx);
    emitMap('b', static_cast<MediaTrack*>(bcTrV), bcFx);
    emitMap('8', static_cast<MediaTrack*>(u8TrV), u8Fx);
    return out;
}

// ⇨ THE EXT FUNCS ARE TEN CONTROLS WITH NO KNOB. They live only in the UC1's
// hidden BACK menu, so nothing on any mockup draws them — which is exactly why
// they need to be visible somewhere, and until now that somewhere was the
// Settings page alone. Published so the HUD can draw and edit them the way it
// draws every other control (Frank 2026-09-03: "die ext func müssten doch
// zuweisbar sein wie die pots und buttons und dementsprechend sichtbar").
//
//   record: <slot>\t<param>\t<name>\t<paramName>   joined by ';'
//
// Empty when the CS target has no user map or the map is not a Channel Strip —
// EXT FUNCS are a CS-mode thing, the same gate the Settings grid uses. `param`
// is -1 for an empty slot; every one of the ten is emitted so the HUD can draw
// the full grid without inventing the gaps. paramName is resolved from the map's
// snapshot so the grid reads even with no live instance, exactly like the
// Settings combo. ⛔ Separators scrubbed, no newlines: ExtState truncates a
// value at the first line break and loses the rest without a word.
std::string hudBuildExtFuncs_(void* csTrV, int csFx)
{
    MediaTrack* tr = static_cast<MediaTrack*>(csTrV);
    if (!tr || csFx < 0) return {};
    char nm[512] = {0};
    if (!fxIdentityName(tr, csFx, nm, sizeof(nm))) return {};
    const UserPluginMap* m = uf8::userMapForFx(tr, csFx);
    if (!m || m->domain != Domain::ChannelStrip) return {};
    auto scrub = [](std::string v) {
        for (char& ch : v) if (ch == ';' || ch == '\t' || ch == '\n') ch = ' ';
        return v;
    };
    std::string out;
    for (int slot = 0; slot < kUserExtFuncsCount; ++slot) {
        const auto& e = m->extFuncs[slot];
        std::string pn;
        if (e.vst3Param >= 0) {
            for (const auto& pi : m->paramSnapshot)
                if (pi.vst3Param == e.vst3Param) { pn = pi.name; break; }
            if (pn.empty()) pn = "#" + std::to_string(e.vst3Param);
        }
        if (!out.empty()) out += ';';
        out += std::to_string(slot);
        out += '\t';
        out += std::to_string(e.vst3Param);
        out += '\t';
        out += scrub(e.name);
        out += '\t';
        out += scrub(pn);
    }
    return out;
}

// Write one EXT FUNCS slot from the HUD. Unlike setExtFunc_ this does NOT go
// through g_editingMatch — the HUD edits whatever the CS target resolves to,
// with no Settings window in the picture. `name` nullptr = leave the name alone,

bool hudSetExtFunc_(void* csTrV, int csFx, int slot, int param, const char* name)
{
    MediaTrack* tr = static_cast<MediaTrack*>(csTrV);
    if (!tr || csFx < 0) return false;
    if (slot < 0 || slot >= kUserExtFuncsCount) return false;
    char nm[512] = {0};
    if (!fxIdentityName(tr, csFx, nm, sizeof(nm))) return false;
    const UserPluginMap* om = uf8::userMapForFx(tr, csFx);
    if (!om || om->domain != Domain::ChannelStrip) return false;
    const std::string match = om->match;
    auto cat = user_plugins::get();
    for (auto& m : cat.maps) {
        if (m.match != match) continue;
        auto& e = m.extFuncs[slot];
        const std::string newName = name ? std::string(name) : e.name;
        const int newParam = (param == -2) ? e.vst3Param : param;
        if (e.name == newName && e.vst3Param == newParam) return true;
        e.name      = newName;
        e.vst3Param = newParam;
        user_plugins::upsert(m);
        user_plugins::save();
        return true;
    }
    return false;
}

// ⇨ EXT FUNCS, CLICK AND WIGGLE IN THE HUD (Frank 22.09.: "wie die andern Potis
// und Buttons auch"). A cell click with no param picked arms its slot on the CS
// target's map; the next fresh touch on that plug-in binds, one slot per click,
// 20 s like the other learns. An empty name takes the parameter's name.
static int         g_hudExtLearnSlot  = -1;
static std::string g_hudExtLearnMatch;
static int         g_hudExtLearnTicks = 0;
static int         g_hudExtLearnTr = -1, g_hudExtLearnFx = -1, g_hudExtLearnParam = -1;
static double      g_hudExtLearnVal = 0.0;
void hudExtArmLearn_(void* csTrV, int csFx, int slot)
{
    g_hudExtLearnSlot = -1;
    if (slot < 0 || slot >= kUserExtFuncsCount) return;          // cancel
    MediaTrack* tr = static_cast<MediaTrack*>(csTrV);
    char nm[512] = {0};
    const UserPluginMap* om = (tr && csFx >= 0 && fxIdentityName(tr, csFx, nm, sizeof(nm)))
        ? uf8::userMapForFx(tr, csFx) : nullptr;
    if (!om || om->domain != Domain::ChannelStrip) {
        SetExtState("rea_sixty", "hud_hint",
                    "EXT FUNCS belong to a Channel-Strip map of your own", false);
        return;
    }
    g_hudExtLearnSlot  = slot;
    g_hudExtLearnMatch = om->match;
    g_hudExtLearnTicks = 600;                                      // ~20 s at 30 Hz
    int t = -1, f = -1, p = -1;
    if (GetLastTouchedFX(&t, &f, &p)) { g_hudExtLearnTr = t; g_hudExtLearnFx = f; g_hudExtLearnParam = p; }
    else                              { g_hudExtLearnTr = -1; g_hudExtLearnFx = -1; g_hudExtLearnParam = -1; }
    g_hudExtLearnVal = learnTouchedValue_(g_hudExtLearnTr, g_hudExtLearnFx, g_hudExtLearnParam);
}
bool hudExtLearnTick_()
{
    if (g_hudExtLearnSlot < 0) return false;
    if (--g_hudExtLearnTicks <= 0) { g_hudExtLearnSlot = -1; return false; }
    int t = -1, f = -1, p = -1;
    if (!GetLastTouchedFX(&t, &f, &p)) return false;
    const double v = learnTouchedValue_(t, f, p);
    if (!learnTouchIsFresh_(t, f, p, v, g_hudExtLearnTr, g_hudExtLearnFx,
                            g_hudExtLearnParam, g_hudExtLearnVal)) return false;
    g_hudExtLearnTr = t; g_hudExtLearnFx = f; g_hudExtLearnParam = p; g_hudExtLearnVal = v;
    MediaTrack* tr = (t == 0) ? GetMasterTrack(nullptr)
                   : (t > 0)  ? GetTrack(nullptr, t - 1) : nullptr;
    char name[512] = {0};
    if (!tr || !fxIdentityName(tr, f, name, sizeof(name))) return false;
    const auto* um = uf8::userMapForFx(tr, f);
    if (!um || um->match != g_hudExtLearnMatch) return false;      // another plug-in
    const int slot = g_hudExtLearnSlot;
    auto cat = user_plugins::get();
    for (auto& m : cat.maps) {
        if (m.match != g_hudExtLearnMatch) continue;
        auto& e = m.extFuncs[slot];
        if (e.name.empty()) {
            char pn[256] = {0};
            TrackFX_GetParamName(tr, f, p, pn, sizeof(pn));
            e.name = pn;
        }
        e.vst3Param = p;
        user_plugins::upsert(m);
        user_plugins::save();
        break;
    }
    g_hudExtLearnSlot = -1;
    return true;
}
int hudExtLearnArmed_() { return g_hudExtLearnSlot; }

// ⇨ AUTOLEARN'S PROPOSALS, FOR THE HUD. The engine is C++ and the map lives
// here, so the HUD cannot run it; it asks (hud_al_req) and this answers. Kept
// behind that request flag on purpose — the matcher walks the dictionary against
// every parameter, which is nothing to do 30 times a second for a panel nobody
// has open.
//
//   c\t<linkIdx>\t<param>\t<paramName>\t<slotName>\t<confidence 0..100>
//   8\t<fb>\t<vb>\t<strip>\t<param>\t<paramName>\t<confidence 0..100>
//   s\t<kind 0=Fader 1=Cut 2=Solo 3=Sel>\t<fb>\t<strip>\t<param>\t<paramName>\t<conf>
//   u\t<param>\t<paramName>          — matched NOTHING; listed so the user can
//                                      see what the pass leaves out (Frank
//                                      2026-09-03: "woher will ich sonst wissen
//                                      was er auslässt?"). Not tickable: there
//                                      is nothing to accept, it is a report.
//
// The kind travels as a NUMBER, not a letter, so the apply spec stays entirely
// numeric after its leading kind char and the parser has one job.
//
// Confidence travels as an INTEGER PERCENT, not a float: the value is only ever
// shown as "82%", and a decimal point that follows the machine's locale is a
// bug waiting for a German REAPER to find it.
// Fed from the map's paramSnapshot, exactly like the FX-Learn page, so the
// proposals work with no live instance loaded.
// `mode`: 0 = Channel Strip, 1 = Bus Comp, 2 = UF8, 3 = UF1.
// ⇨ THE UF1 NEEDS NO PASS OF ITS OWN. It fills itself sequentially from the UC1
// `slots` unless the map carries an explicit UF1 layer, so proposing UC1 slots
// IS proposing for the UF1 (Frank 2026-09-03: "UF1 muss ich nicht separat
// erwähnen oder?"). The mode exists only so the panel resolves the plug-in the
// UF1 tab is actually showing, which can be a different track than the UC1's. ⛔ THE PANEL BUILDS FOR THE
// TAB YOU ARE ON. It used to build from the CS target whatever tab was open, so
// on the Bus Comp tab it proposed for the channel strip and on the UF8 tab for a
// plug-in that was not even the one being shown (Frank 2026-09-03: "was passiert,
// wenn ich auf UF8 mappen will? … und für BC muss das natürlich auch gehen").
// The HUD says which one it wants in hud_al_req; the caller resolves the target
// that goes with it.
// Forward: the builder itself, wrapped by the cache below.
static std::string hudBuildAutoLearnUncached_(void* csTrV, int csFx, int mode);

// ⛔ ONCE PER ANSWER, NOT ONCE PER TICK. "hud_al_req" is sticky like
// "hud_push_req": while the drawer is open the builder runs on EVERY timer
// tick, and it is the most expensive thing in this file — the whole matcher
// over every parameter of the plug-in, three dictionary passes each, plus a row
// for every parameter it did not match. On a Pro-Q that is six hundred
// parameters per tick, the tick stops keeping time, and the user meets it as a
// surface that has stopped answering (Frank 2026-09-04).
// The answer depends on the plug-in, the tab, and the catalog the dictionary
// learns from, so those are the key. Applying a proposal bumps the catalog
// generation and invalidates this by itself.
// ⚠ The cache wraps the builder rather than sitting inside it: that function
// has several early returns, and a cache that covers only the last one is a
// cache that lies (learnings #34).
std::string hudBuildAutoLearn_(void* csTrV, int csFx, int mode)
{
    MediaTrack* tr = static_cast<MediaTrack*>(csTrV);
    if (!tr || csFx < 0) return {};
    static MediaTrack* s_tr   = nullptr;
    static int         s_fx   = -1;
    static int         s_mode = -99;
    static int         s_gen  = -1;
    static int         s_pc   = -1;
    static std::string s_cached;
    const int gen = user_plugins::generation();
    const int pc  = TrackFX_GetNumParams(tr, csFx);
    if (s_tr == tr && s_fx == csFx && s_mode == mode
        && s_gen == gen && s_pc == pc)
        return s_cached;
    s_cached = hudBuildAutoLearnUncached_(csTrV, csFx, mode);
    s_tr = tr; s_fx = csFx; s_mode = mode; s_gen = gen; s_pc = pc;
    return s_cached;
}

static std::string hudBuildAutoLearnUncached_(void* csTrV, int csFx, int mode)
{
    MediaTrack* tr = static_cast<MediaTrack*>(csTrV);
    if (!tr || csFx < 0) return {};
    char nm[512] = {0};
    if (!fxIdentityName(tr, csFx, nm, sizeof(nm))) return {};
    const UserPluginMap* m = uf8::userMapForFx(tr, csFx);
    // ⛔ NOT ONTO A FACTORY STRIP, and that has to be decided HERE, not only at
    // Apply. hudApplyAutoLearn_ has refused a built-in since 2026-09-04 — a user
    // map born there would carry the same identity as the factory one and
    // quietly take over the UC1's layout for SSL's own strip — but the proposal
    // builder never learned the same rule, so a 32C offered a full list that
    // nothing could accept (Frank 2026-09-17, on a factory 32C). The FX-Learn
    // page has said "factory map, not editable" and offered nothing since
    // 2026-09-07; this is that answer, on the panel that was still missing it.
    // Same test as the apply guard, so the two cannot drift again.
    if (!m && uf8::lookupPluginMapForFx(tr, csFx)) {
        SetExtState("rea_sixty", "hud_hint",
                    "Factory map \xE2\x80\x94 not editable", false);
        return {};
    }
    // ⇨ A PLUG-IN WITH NO MAP IS THE CASE THAT NEEDS AUTOLEARN MOST, and until
    // 2026-09-03 it was the one case it could not serve: the matcher feeds on a
    // map's paramSnapshot, and a plug-in nobody has mapped has neither. Frank,
    // looking at a bx_console 4000 E while his catalog held the 4000 G: "macht
    // ja nicht wirklich sinn wenn ungemappte plugins nicht per autolearn
    // gemappt werden können, oder?"
    // So read the parameters off the LIVE instance instead. The proposals are
    // UC1 slots only — this is the Channel Strip tab bootstrapping a strip, and
    // UF8 banks would need a UF8 map, which is a different act. Applying such a
    // row creates the map (see hudApplyAutoLearn_).
    // Same source, same precedence as the FX-Learn page — see autoLearnSource_.
    // (It reads the live instance whenever there is one, so a map whose snapshot
    // predates the installed build no longer hides parameters from one panel
    // while the other proposes them.)
    std::vector<UserParamInfo> live;
    const EditingFx efxSrc{ tr, csFx, true };
    const std::vector<UserParamInfo>& src = autoLearnSource_(m, efxSrc, live);
    if (src.empty()) return {};
    // With a map, its own domain rules. Without one, THE TAB DECIDES — and only
    // the tab. An earlier cut let the matrix detector overrule it, so a fresh
    // Delta 16 got UF8 proposals even from the Channel Strip tab. Frank: "wenn
    // ich im CS Tab bin, dann will ich offensichtlich für die UC1 den CS part
    // mappen." Standing on a tab is a statement of intent; a heuristic does not
    // get to overrule one. The matrix rule still does its work where it belongs,
    // inside the UF8 suggestors, so mapping that same plug-in from the UF8 tab
    // lays it out as a matrix.
    // ⛔ "IS THIS PLUG-IN STILL A BLANK SHEET", not "did we read live params".
    // These two were the same thing until autoLearnSource_ arrived: `live` was
    // filled ONLY for a plug-in with no map and no snapshot, so testing it was a
    // way of asking whether anything is known about this plug-in yet. The shared
    // source fills `live` whenever an instance is running, and the test then read
    // as "a live instance means the tab decides" — so a mapped UF8-only plug-in
    // got the UC1 channel-strip pass on top of its matrix, and the list opened
    // with "Pan 1 → Pan", "Cut 10 → HPF", "MixA 3 → Comp Mix" (Frank 2026-09-16:
    // "Was ist da los mit Pan1? Und WIESO macht es FX Learn richtig?" — the page
    // gates on the map's domain, which is None for a UF8-only map, so it never
    // ran that pass). Ask the question that was always meant.
    const AutoLearnPlan plan = autoLearnPlan_(m, mode);
    const Domain srcDom = plan.slotDom;
    auto scrub = [](std::string v) {
        for (char& ch : v) if (ch == ';' || ch == '\t' || ch == '\n') ch = ' ';
        return v;
    };
    auto pct = [](float c) {
        int v = static_cast<int>(c * 100.0f + 0.5f);
        return std::to_string(v < 0 ? 0 : (v > 100 ? 100 : v));
    };
    std::string out;
    std::vector<int> usedParams;   // every param a row already speaks for
    auto used = [&](int p) { usedParams.push_back(p); };
    if (srcDom != Domain::None) {
        for (const auto& sg : autolearn::suggestSlots(src, srcDom)) {
            if (sg.vst3Param < 0) continue;
            if (!out.empty()) out += ';';
            out += "c\t" + std::to_string(sg.linkIdx)
                 + "\t" + std::to_string(sg.vst3Param)
                 + "\t" + scrub(sg.paramName)
                 + "\t" + scrub(sg.slotName)
                 + "\t" + pct(sg.confidence);
            used(sg.vst3Param);
        }
    }
    // ⛔ THE PASSES ARE OPT-IN, and this must mirror the FX-Learn page or the two
    // disagree about the same plug-in. Settings defaults to V-Pots for a UF8 map
    // and the generic params-onto-faders pass for one without a UF8 layer
    // (g_autoLearnSetupVpots / …ParamFaders, SettingsScreen.cpp ~18096); the
    // CH<N> strip pass is off unless asked for. Running all three unconditionally
    // put every parameter of a reverb on a fader AND on a V-Pot — measured
    // against Frank's ValhallaPlate and EchoBoy maps, 2026-09-03.
    // No map yet → UC1 slots only (see above); the UF8 passes need a map that
    // says it wants a UF8 layer.
    // ⛔ THE TAB DECIDES, for a mapped plug-in exactly as for a virgin one. This
    // copied the FX-Learn page's gating at first (V-Pots for a UF8 map, generic
    // param-faders for one without) — and that page has no tabs, so on the
    // Channel Strip tab it proposed UF8 faders for a channel strip (Frank
    // 2026-09-03: "wieso will AutoLearn Sachen auf UF8 Fader mappen wenn ich im
    // Channel Strip bin?"). Standing on the CS tab means the UC1's channel
    // strip; the UF8 passes belong to the UF8 tab and nowhere else.
    const bool uf8Tab     = (mode == 2);
    const bool wantVpots  = plan.vpotBanks;
    // The generic params-onto-faders pass is a FALLBACK, not a partner: it lays
    // every usable param on a fader, and the V-Pot pass has just laid the same
    // ones on knobs. Measured on ValhallaPlate and EchoBoy — every parameter
    // twice. So it runs only when the V-Pot pass came back empty.
    bool anyVpot = false;
    for (const auto& u : wantVpots
             ? autolearn::suggestUf8Banks(src, 1)
             : std::vector<autolearn::Uf8Suggestion>{}) {
        anyVpot = true;
        if (u.vst3Param < 0) continue;
        if (!out.empty()) out += ';';
        out += "8\t" + std::to_string(u.faderBank)
             + "\t" + std::to_string(u.vpotBank)
             + "\t" + std::to_string(u.strip)
             + "\t" + std::to_string(u.vst3Param)
             + "\t" + scrub(u.paramName)
             + "\t" + pct(u.confidence);
        used(u.vst3Param);
    }
    // Per-strip controls. The CH<N> pass first, then the generic
    // params-onto-faders pass with the faders that pass already claimed removed
    // — the same merge the FX-Learn page does, so the two never fight over one
    // physical fader.
    {
        using StKind = autolearn::Uf8StripSuggestion::Kind;
        // ⛔ AND THIS PASS OBEYS THE TAB. It used to run on every tab, on the
        // grounds that it finds nothing outside a channel matrix — but ON one it
        // finds sixty-four rows, and those landed in the Channel Strip tab's
        // list next to five UC1 proposals (Frank 2026-09-16, a Delta 16 on the
        // CS tab: "69 proposals"). The UF8 passes belong to the UF8 tab, this
        // one included. The FX-Learn page has no tabs, so there the plan still
        // says yes.
        auto strips = plan.chStrips
            ? autolearn::suggestUf8Strips(src, kUserUf8FaderBankCount)
            : std::vector<autolearn::Uf8StripSuggestion>{};
        bool takenFader[2][8] = {};
        for (const auto& sg : strips)
            if (sg.kind == StKind::Fader && sg.faderBank >= 0 && sg.faderBank < 2
                && sg.strip >= 0 && sg.strip < 8)
                takenFader[sg.faderBank][sg.strip] = true;
        const bool fadersAsFallback = uf8Tab && !anyVpot;
        for (const auto& sg : fadersAsFallback
                 ? autolearn::suggestUf8ParamFaders(src, kUserUf8FaderBankCount)
                 : std::vector<autolearn::Uf8StripSuggestion>{}) {
            if (sg.faderBank < 0 || sg.faderBank >= 2) continue;
            if (sg.strip < 0 || sg.strip >= 8) continue;
            if (takenFader[sg.faderBank][sg.strip]) continue;
            strips.push_back(sg);
        }
        for (const auto& sg : strips) {
            if (sg.vst3Param < 0) continue;
            const int kind = (sg.kind == StKind::Fader) ? 0
                           : (sg.kind == StKind::Cut)   ? 1
                           : (sg.kind == StKind::Solo)  ? 2 : 3;
            if (!out.empty()) out += ';';
            out += "s\t" + std::to_string(kind)
                 + "\t" + std::to_string(sg.faderBank)
                 + "\t" + std::to_string(sg.strip)
                 + "\t" + std::to_string(sg.vst3Param)
                 + "\t" + scrub(sg.paramName)
                 + "\t" + pct(sg.confidence);
            used(sg.vst3Param);
        }
    }
    // What the pass did NOT touch. A proposal list that only shows its hits
    // reads as complete when it is not — and the parameters it drops are
    // exactly the ones you then have to find by hand.
    for (const auto& pi : src) {
        if (std::find(usedParams.begin(), usedParams.end(), pi.vst3Param)
            != usedParams.end()) continue;
        if (!out.empty()) out += ';';
        out += "u\t" + std::to_string(pi.vst3Param) + "\t" + scrub(pi.name);
    }
    return out;
}

// Apply the rows the user ticked. The HUD sends the BINDINGS, not row indices
// into the list it was shown: the engine is deterministic, but a map that
// changed under the panel would silently shift what index 7 means, and this is
// the one place where being off by one writes to the wrong knob.
//   spec: c:<linkIdx>:<param>,8:<fb>:<vb>:<strip>:<param>,…
// ⛔ Slots are updated IN PLACE — never erased and re-pushed — so a control's
// Option / Control / Ctrl+Opt overlays and its push-cycle survive. That was a
// real defect in the Settings Apply until 2026-09-03; do not reintroduce it here.
bool hudApplyAutoLearn_(void* csTrV, int csFx, int mode, const char* spec)
{
    MediaTrack* tr = static_cast<MediaTrack*>(csTrV);
    if (!tr || csFx < 0 || !spec || !*spec) return false;
    char nm[512] = {0};
    if (!fxIdentityName(tr, csFx, nm, sizeof(nm))) return false;
    std::string key;
    const UserPluginMap* om = userMapAdopting_(tr, csFx, &key);
    if (key.empty()) return false;
    // ⛔ NOT ONTO A FACTORY STRIP. hudArmLearn_ has refused this since it was
    // written — "recognised but no USER map = SSL built-in → factory-fixed" —
    // and this path, which arrived later, never got the same guard. So the one
    // gesture that writes eight controls at once was also the one way past it
    // (Frank 2026-09-04: "apply über autolearn GEHT auf factory plugins!").
    // A user map created here would carry the same identity as the built-in and
    // quietly take over the UC1's layout for SSL's own strip.
    if (!om && uf8::lookupPluginMapForFx(tr, csFx)) {
        SetExtState("rea_sixty", "hud_hint",
                    "Factory map \xE2\x80\x94 not editable", false);
        return false;
    }
    // No map yet: accepting a proposal is what creates it. Same shape the +New
    // dialog builds — match root from the FX name, a short label, the domain the
    // proposals were made for, and a snapshot of the live parameter list so the
    // editor stays usable with no instance loaded.
    std::string match;
    if (!om) {
        // Named after the FACTORY name, keyed by the plug-in: a renamed
        // instance used to hand its rename to the new map, which then matched
        // nothing (2026-12-09).
        UserPluginMap fresh{};
        fresh.match        = user_plugins::uniqueMatch(deriveMatchRoot_(nm));
        fresh.pluginKey    = key;
        fresh.originalName = nm;
        fresh.displayShort = deriveShortLabel_(nm);
        // The map is born as the TAB asked for. A UF8 map is (domain None,
        // uf8Mode true) per the encoding in UserPluginCatalog.h — domain None
        // with uf8Mode false is the invalid combination the loader drops, so
        // this must set both.
        const bool uf8Map = (mode == 2);
        fresh.domain  = uf8Map ? Domain::None
                      : (mode == 1 ? Domain::BusComp : Domain::ChannelStrip);
        fresh.uf8Mode = uf8Map;
        if (fresh.match.empty()) return false;
        user_plugins::upsert(fresh);
        match = fresh.match;
        EditingFx efx{ tr, csFx, true };
        snapshotParamsFor_(match, efx);
        // Stay on the plug-in the proposals were for, same reason as the learn
        // path: the bootstrap ends the moment this map exists.
        pointInstanceCursorAt_(tr, csFx, fresh.domain);
    } else {
        match = om->match;
    }
    auto cat = user_plugins::get();
    bool any = false;
    for (auto& m : cat.maps) {
        if (m.match != match) continue;
        std::string sp(spec);
        size_t pos = 0;
        while (pos <= sp.size()) {
            const size_t comma = sp.find(',', pos);
            std::string rec = sp.substr(pos, comma == std::string::npos
                                            ? std::string::npos : comma - pos);
            pos = (comma == std::string::npos) ? sp.size() + 1 : comma + 1;
            if (rec.empty()) continue;
            // Plain split on ':' after the kind char. Written straight rather
            // than clever: this is the one path that decides which knob gets
            // written, and an off-by-one here is silent.
            std::vector<int> f;
            for (size_t q = rec.find(':'); q != std::string::npos; ) {
                const size_t nxt = rec.find(':', q + 1);
                f.push_back(std::atoi(rec.substr(q + 1,
                    nxt == std::string::npos ? std::string::npos : nxt - q - 1)
                    .c_str()));
                q = nxt;
            }
            if (rec[0] == 'c' && f.size() >= 2) {
                const int linkIdx = f[0], param = f[1];
                auto it = std::find_if(m.slots.begin(), m.slots.end(),
                    [&](const UserLinkSlot& us) { return us.linkIdx == linkIdx; });
                if (it == m.slots.end()) {
                    uf8::UserLinkSlot ns{};
                    ns.linkIdx = linkIdx;
                    m.slots.push_back(std::move(ns));
                    it = m.slots.end() - 1;
                }
                it->vst3Param = param;
                it->inverted  = false;
                any = true;
            } else if (rec[0] == 's' && f.size() >= 4) {
                const int kind = f[0];
                const int fb = std::clamp(f[1], 0, kUserUf8FaderBankCount - 1);
                const int st = std::clamp(f[2], 0, 7);
                auto& sb = m.uf8.strips[fb][st];
                switch (kind) {
                    case 0: applyAutoLearnFaderSlot_(m, fb, st, f[3]); break;
                    case 1: sb.cutVst3Param   = f[3]; break;
                    case 2: sb.soloVst3Param  = f[3]; break;
                    default: sb.selVst3Param  = f[3]; break;
                }
                any = true;
            } else if (rec[0] == '8' && f.size() >= 4) {
                const int fb = std::clamp(f[0], 0, kUserUf8FaderBankCount - 1);
                const int vb = std::clamp(f[1], 0, kUserUf8VpotBankCount - 1);
                const int st = std::clamp(f[2], 0, 7);
                applyAutoLearnVpotSlot_(m, fb, vb, st, f[3]);
                any = true;
            }
        }
        if (any) {
            user_plugins::upsert(m);
            user_plugins::save();
        }
        break;
    }
    return any;
}

std::string hudBuildFeel_()
{
    std::string out;
    const auto& arr = feel_presets::get();
    for (int i = 0; i < feel_presets::kCount; ++i) {
        std::string nm = arr[i].name;
        for (char& ch : nm) if (ch == ';' || ch == '\n') ch = ' ';
        char line[160];
        snprintf(line, sizeof(line), "%d;%d;%s\n",
                      i, arr[i].used ? 1 : 0, nm.c_str());
        out += line;
    }
    return out;
}

// Run `fn(linkIdx)` with g_editingMatch + g_fxLearnEditLayer pointed at the
// HUD control's resolved map + layer, then restore. Returns false when the
// control resolves to no editable user map.
template <class F>
bool hudBridgeSlot_(int idx, int layer, void* csTrV, int csFx,
                    void* bcTrV, int bcFx, F&& fn)
{
    std::string match; int linkIdx = -1;
    if (!hudResolveControlMatch_(idx, csTrV, csFx, bcTrV, bcFx, match, linkIdx))
        return false;
    const std::string savedMatch = g_editingMatch;
    const int         savedLayer = g_fxLearnEditLayer;
    g_editingMatch     = match;
    g_fxLearnEditLayer = (layer >= 0 && layer < kNumFxLayers)
                             ? layer : FxLayer::Normal;
    fn(linkIdx);
    g_editingMatch     = savedMatch;
    g_fxLearnEditLayer = savedLayer;
    return true;
}

// Set one tuning field on the HUD control's slot. `field`:
//   0 polarity (v!=0 => Bipolar)   1 rangeMin     2 rangeMax
//   3 sensitivity                  4 defaultNorm  5 rangeMin = live value
//   6 rangeMax = live value        7 defaultNorm = live value
//   8 reset range (0..1)           9 reset feel to default
//  10 apply THIS slot's feel to every mapped slot in the map (current layer)
bool hudSetField_(int idx, int layer, int field, double v,
                  void* csTrV, int csFx, void* bcTrV, int bcFx)
{
    return hudBridgeSlot_(idx, layer, csTrV, csFx, bcTrV, bcFx,
        [&](int li) {
            switch (field) {
                case 0: setSlotPolarity_(li, v != 0.0
                            ? uf8::VPotPolarity::Bipolar
                            : uf8::VPotPolarity::Unipolar); break;
                case 1: setSlotRangeMin_(li, static_cast<float>(v)); break;
                case 2: setSlotRangeMax_(li, static_cast<float>(v)); break;
                case 3: setSlotSensitivity_(li, static_cast<float>(v)); break;
                case 4: setSlotDefaultNorm_(li, v); break;
                case 8: setSlotRangeMin_(li, 0.0f);
                        setSlotRangeMax_(li, 1.0f); break;
                case 9: applyFeelToLinkSlot_(li, feel_presets::KnobFeel{});
                        break;
                case 10: applyFeelToAllSlots_(feelFromLinkSlot_(li)); break;
                case 5: case 6: case 7: {
                    const int p = mappedVst3For_(li);
                    if (p < 0) break;
                    const bool isBc = (kUc1Controls[idx].domain
                                       == Domain::BusComp);
                    MediaTrack* tr = static_cast<MediaTrack*>(
                        isBc ? bcTrV : csTrV);
                    const int fx = isBc ? bcFx : csFx;
                    if (!tr || fx < 0
                        || !ValidatePtr2(nullptr, tr, "MediaTrack*")) break;
                    const double cur = TrackFX_GetParamNormalized(tr, fx, p);
                    if (field == 5)      setSlotRangeMin_(li,
                                             static_cast<float>(cur));
                    else if (field == 6) setSlotRangeMax_(li,
                                             static_cast<float>(cur));
                    else                 setSlotDefaultNorm_(li, cur);
                } break;
            }
        });
}

// Parse "t:v,t:v,…" → curve points; set them on the HUD control's slot.
bool hudSetCurve_(int idx, int layer, const char* csv,
                  void* csTrV, int csFx, void* bcTrV, int bcFx)
{
    std::vector<std::pair<float, float>> pts;
    if (csv) {
        const char* p = csv;
        while (*p) {
            float t = 0, vv = 0;
            if (std::sscanf(p, "%f:%f", &t, &vv) == 2)
                pts.emplace_back(t, vv);
            const char* comma = std::strchr(p, ',');
            if (!comma) break;
            p = comma + 1;
        }
        std::sort(pts.begin(), pts.end(),
                  [](const auto& a, const auto& b) { return a.first < b.first; });
    }
    return hudBridgeSlot_(idx, layer, csTrV, csFx, bcTrV, bcFx,
        [&](int li) { setSlotCurvePoints_(li, pts); });
}

// Feel presets — save the control's current feel into slot, apply slot onto
// the control, or clear a slot.
bool hudFeelSave_(int idx, int layer, int slot, const char* name,
                  void* csTrV, int csFx, void* bcTrV, int bcFx)
{
    if (slot < 0 || slot >= feel_presets::kCount) return false;
    return hudBridgeSlot_(idx, layer, csTrV, csFx, bcTrV, bcFx,
        [&](int li) {
            feel_presets::KnobFeel f = feelFromLinkSlot_(li);
            f.name = name ? name : "";
            feel_presets::set(slot, f);
        });
}
bool hudFeelApply_(int idx, int layer, int slot,
                   void* csTrV, int csFx, void* bcTrV, int bcFx)
{
    if (slot < 0 || slot >= feel_presets::kCount) return false;
    return hudBridgeSlot_(idx, layer, csTrV, csFx, bcTrV, bcFx,
        [&](int li) {
            const auto& arr = feel_presets::get();
            if (arr[slot].used) applyFeelToLinkSlot_(li, arr[slot]);
        });
}
bool hudFeelClear_(int slot)
{
    if (slot < 0 || slot >= feel_presets::kCount) return false;
    feel_presets::clear(slot);
    return true;
}

// ---------------------------------------------------------------------------
// UF8-tab full-parity bridge — same idea as the UC1 block above, but the rich
// tuning is V-Pot ONLY (faders are deliberately excluded from curve/travel in
// the FX-Learn page — absolute motor faders fight the inverse-curve echo). The
// setters key off g_editingMatch + g_uf8EditingFaderBank, so the bridge points
// those at the live UF8 target + fader bank, then restores. Frank 2026-06-20.
// ---------------------------------------------------------------------------

// Build hud_uf8_detail: one line per MAPPED V-Pot on the live (fb, vb) banks —
//   strip;pol;rmin;rmax;sens;dn;stepped;nsteps;vpotMode;t0:v0,…
std::string hudBuildUf8Detail_(void* trV, int fx, int fb, int vb)
{
    std::string match;
    if (!hudUf8ResolveMatch_(trV, fx, match)) return {};
    auto* tr = static_cast<MediaTrack*>(trV);
    std::string out;
    char head[160];
    for (const auto& m : user_plugins::get().maps) {
        if (m.match != match) continue;
        for (int strip = 0; strip < 8; ++strip) {
            const auto& bs = m.uf8.banks.banks[fb][vb][strip];
            if (bs.vst3Param < 0) continue;   // unmapped V-Pot
            int stepped = 0, nsteps = 0;
            if (tr && fx >= 0 && ValidatePtr2(nullptr, tr, "MediaTrack*")) {
                double pS = 0, pSm = 0, pL = 0; bool isT = false;
                if (TrackFX_GetParameterStepSizes(tr, fx, bs.vst3Param,
                        &pS, &pSm, &pL, &isT) && !isT && pS > 0.0) {
                    stepped = 1;
                    nsteps  = uf8::numStepsFor(static_cast<float>(pS));
                }
            }
            snprintf(head, sizeof(head),
                "%d;%d;%.4f;%.4f;%.3f;%.4f;%d;%d;%d;",
                strip,
                (bs.polarity == uf8::VPotPolarity::Bipolar) ? 1 : 0,
                bs.travel.rangeMin, bs.travel.rangeMax, bs.travel.sensitivity,
                bs.defaultNorm, stepped, nsteps,
                static_cast<int>(bs.vpotMode));
            out += head;
            for (size_t k = 0; k < bs.travel.curvePoints.size(); ++k) {
                char pc[48];
                snprintf(pc, sizeof(pc), "%s%.4f:%.4f", k ? "," : "",
                              bs.travel.curvePoints[k].first,
                              bs.travel.curvePoints[k].second);
                out += pc;
            }
            out += '\n';
        }
        break;
    }
    return out;
}

template <class F>
bool hudUf8BridgeVPot_(int fb, int vb, void* trV, int fx, F&& fn)
{
    std::string match;
    if (!hudUf8ResolveMatch_(trV, fx, match)) return false;
    const std::string savedMatch = g_editingMatch;
    const int         savedFb    = g_uf8EditingFaderBank;
    g_editingMatch        = match;
    g_uf8EditingFaderBank = fb;
    fn(vb);
    g_editingMatch        = savedMatch;
    g_uf8EditingFaderBank = savedFb;
    return true;
}

// Field ids match hudSetField_ (0 pol, 1 rmin, 2 rmax, 3 sens, 4 dn,
// 5/6/7 capture-live, 8 reset-range, 9 reset-feel).
bool hudUf8SetField_(int strip, int fb, int vb, int field, double v,
                     void* trV, int fx)
{
    return hudUf8BridgeVPot_(fb, vb, trV, fx, [&](int bank) {
        switch (field) {
            case 0: setUf8VPotPolarity_(strip, bank, v != 0.0
                        ? uf8::VPotPolarity::Bipolar
                        : uf8::VPotPolarity::Unipolar); break;
            case 1: setUf8VPotRangeMin_(strip, bank, static_cast<float>(v)); break;
            case 2: setUf8VPotRangeMax_(strip, bank, static_cast<float>(v)); break;
            case 3: setUf8VPotSensitivity_(strip, bank, static_cast<float>(v)); break;
            case 4: setUf8DefaultNorm_(strip, bank, v); break;
            case 8: setUf8VPotRangeMin_(strip, bank, 0.0f);
                    setUf8VPotRangeMax_(strip, bank, 1.0f); break;
            case 9: applyFeelToUf8VPot_(strip, bank,
                        feel_presets::KnobFeel{}); break;
            case 5: case 6: case 7: {
                int p = -1;
                for (const auto& m : user_plugins::get().maps)
                    if (m.match == g_editingMatch) {
                        p = m.uf8.banks.banks[g_uf8EditingFaderBank][bank][strip]
                                .vst3Param;
                        break;
                    }
                if (p < 0) break;
                auto* tr = static_cast<MediaTrack*>(trV);
                if (!tr || fx < 0
                    || !ValidatePtr2(nullptr, tr, "MediaTrack*")) break;
                const double cur = TrackFX_GetParamNormalized(tr, fx, p);
                if (field == 5)      setUf8VPotRangeMin_(strip, bank,
                                         static_cast<float>(cur));
                else if (field == 6) setUf8VPotRangeMax_(strip, bank,
                                         static_cast<float>(cur));
                else                 setUf8DefaultNorm_(strip, bank, cur);
            } break;
        }
    });
}

bool hudUf8SetCurve_(int strip, int fb, int vb, const char* csv,
                     void* trV, int fx)
{
    std::vector<std::pair<float, float>> pts;
    if (csv) {
        const char* p = csv;
        while (*p) {
            float t = 0, vv = 0;
            if (std::sscanf(p, "%f:%f", &t, &vv) == 2) pts.emplace_back(t, vv);
            const char* comma = std::strchr(p, ',');
            if (!comma) break;
            p = comma + 1;
        }
        std::sort(pts.begin(), pts.end(),
                  [](const auto& a, const auto& b) { return a.first < b.first; });
    }
    return hudUf8BridgeVPot_(fb, vb, trV, fx,
        [&](int bank) { setUf8VPotCurvePoints_(strip, bank, pts); });
}

bool hudUf8FeelSave_(int strip, int fb, int vb, int slot, const char* name,
                     void* trV, int fx)
{
    if (slot < 0 || slot >= feel_presets::kCount) return false;
    return hudUf8BridgeVPot_(fb, vb, trV, fx, [&](int bank) {
        feel_presets::KnobFeel f = feelFromUf8VPot_(strip, bank);
        f.name = name ? name : "";
        feel_presets::set(slot, f);
    });
}
bool hudUf8FeelApply_(int strip, int fb, int vb, int slot, void* trV, int fx)
{
    if (slot < 0 || slot >= feel_presets::kCount) return false;
    return hudUf8BridgeVPot_(fb, vb, trV, fx, [&](int bank) {
        const auto& arr = feel_presets::get();
        if (arr[slot].used) applyFeelToUf8VPot_(strip, bank, arr[slot]);
    });
}

// ---------------------------------------------------------------------------
// HUD button push-cycle editor (Frank 2026-06-20: "alles machen" — the FX-Learn
// page's button push-cycle belongs in the HUD too). Curate which discrete
// options a button steps through, reorder (▲▼ here vs the page's drag-drop),
// exclude, remove macro steps, build macros via "+ Add step". Request/response:
// the HUD writes the focused button idx to ExtState "hud_push_req"; we publish
// that button's data (steps + discrete-param catalog) to "hud_push". Edits come
// via the HUD's commands (pushtoggle / pushmove / pushremove / pushreset / pushadd).
// ---------------------------------------------------------------------------

bool hudIsPushCycleBtn_(int idx)
{
    if (idx < 0 || idx >= kUc1ControlsCount) return false;
    const Uc1Control& c = kUc1Controls[idx];
    // Buttons step the list on PRESS; KNOBS scrub it on TURN (rotary
    // step-cycle). Both carry the list on UserLinkSlot::pushSteps, so the
    // entire HUD push-cycle bridge below is linkIdx-generic and works for
    // either. linkIdx 0 (bypass) excluded.
    return (c.kind == Uc1Control::DynBtn || c.kind == Uc1Control::Toggle
            || c.kind == Uc1Control::Knob)
        && c.linkIdx != 0;
}

// Discrete option count (>=2) + normalised step for a live param. 0 = not
// discrete. Mirrors optionCountFor in drawUc1Control_.
// ⛔ A THOUSAND "OPTIONS" IS NOT AN OPTION LIST. REAPER reports a step size for
// plenty of CONTINUOUS parameters — a Pro-Q frequency comes back as 0.001, which
// numStepsFor turns into 1001 discrete values. Every one of them was then
// formatted through the plug-in, on every timer tick, for a submenu nobody could
// use with a thousand entries: that is the 787 ms this function was measured at
// (Frank 2026-09-04, "2s bis der haken da ist"). A step cycle is a curated list
// of a handful of modes; anything past kMaxOpts is a continuous control and is
// reported as having no options at all.
static constexpr int kMaxPushOptions_ = 64;

int hudParamOptions_(MediaTrack* tr, int fx, int param, double& stepOut)
{
    stepOut = 1.0;
    if (!tr || fx < 0 || param < 0) return 0;
    double s = 0, a = 0, b = 0; bool isT = false;
    if (!TrackFX_GetParameterStepSizes(tr, fx, param, &s, &a, &b, &isT))
        return 0;
    if (isT) { stepOut = 1.0; return 2; }
    if (s > 0.0 && s < 1.0) {
        const int n = uf8::numStepsFor((float)s);
        if (n > kMaxPushOptions_) return 0;
        stepOut = s;
        return n;
    }
    return 0;
}

// Effective push-cycle view: stored steps, or all bound-param options
// synthesised when empty + discrete (so they're visible/orderable from the
// start). Mirrors the `view` in drawUc1Control_.
std::vector<uf8::PushStep> hudComputePushView_(MediaTrack* tr, int fx,
        const std::string& match, int linkIdx, int layer, int& boundParamOut)
{
    boundParamOut = -1;
    std::vector<uf8::PushStep> view;
    uf8::SlotLayer lay;
    if (hudReadSlotLayer_(match, linkIdx, layer, lay)) {
        view = lay.pushSteps;
        boundParamOut = lay.vst3Param;
    }
    if (view.empty() && boundParamOut >= 0) {
        double step = 1.0;
        const int n = hudParamOptions_(tr, fx, boundParamOut, step);
        for (int i = 0; i < n; ++i) {
            float nrm = (float)(i * step); if (nrm > 1.0f) nrm = 1.0f;
            view.push_back(uf8::PushStep{boundParamOut, nrm, true});
        }
    }
    return view;
}

bool hudPushResolve_(int idx, void* csTrV, void* bcTrV, int layer,
                     MediaTrack*& tr, int& fx, std::string& match,
                     int& linkIdx, int& boundParam,
                     std::vector<uf8::PushStep>& view)
{
    if (!hudIsPushCycleBtn_(idx)) return false;
    if (!hudDomainTarget_(idx, csTrV, bcTrV, tr, fx)) return false;
    char nm[512] = {0};
    if (!fxIdentityName(tr, fx, nm, sizeof(nm))) return false;
    const UserPluginMap* um = uf8::userMapForFx(tr, fx);
    if (!um) return false;
    match = um->match;
    linkIdx = kUc1Controls[idx].linkIdx;
    view = hudComputePushView_(tr, fx, match, linkIdx, layer, boundParam);
    return true;
}

// Comma-list of control idxs that are push-cycle buttons (static — published
// once so the HUD knows where to offer the "Push cycle" submenu).
std::string hudBuildPushBtns_()
{
    std::string out;
    for (int i = 0; i < kUc1ControlsCount; ++i)
        if (hudIsPushCycleBtn_(i)) {
            if (!out.empty()) out += ',';
            out += std::to_string(i);
        }
    return out;
}

std::string hudBuildPush_(int idx, void* csTrV, void* bcTrV, int layer)
{
    MediaTrack* tr = nullptr; int fx = -1; std::string match; int linkIdx = -1;
    int boundParam = -1; std::vector<uf8::PushStep> view;
    if (!hudPushResolve_(idx, csTrV, bcTrV, layer, tr, fx, match, linkIdx,
                         boundParam, view))
        return {};
    auto sanitize = [](std::string s) {
        for (char& c : s) if (c == ';' || c == '|' || c == '~' || c == '\n')
            c = ' ';
        return s;
    };
    std::string out = std::to_string(idx) + "\n";
    char vb[80], pn[128];
    for (const auto& st : view) {
        vb[0] = 0;
        TrackFX_FormatParamValueNormalized(tr, fx, st.vst3Param, st.norm,
                                           vb, sizeof(vb));
        const bool foreign = (st.vst3Param != boundParam);
        std::string label;
        if (foreign) {
            pn[0] = 0;
            TrackFX_GetParamName(tr, fx, st.vst3Param, pn, sizeof(pn));
            label = std::string(pn[0] ? pn : "param") + " = "
                  + (vb[0] ? vb : "?");
        } else {
            label = vb[0] ? vb : "(option)";
        }
        char line[256];
        snprintf(line, sizeof(line), "S;%d;%.5f;%d;%d;%s\n",
            st.vst3Param, st.norm, st.enabled ? 1 : 0, foreign ? 1 : 0,
            sanitize(label).c_str());
        out += line;
    }
    // Discrete-param catalog for "+ Add step" — skipped for Acustica (param
    // enumeration faults its engine; [[acustica-crash-setdefaultdlldirectories]]).
    // ⛔ AND CACHED, BECAUSE THIS RUNS ON THE TIMER. "hud_push_req" is sticky:
    // once the HUD has asked for a button's catalog this function is called on
    // EVERY tick, and the loop below walks every parameter of the plug-in and
    // formats every option of every discrete one. On a FabFilter Pro-Q that is
    // six hundred parameters and thousands of REAPER calls per tick — the tick
    // measured 794 ms and the log filled with "onTimer GAP 2519 ms", which a
    // user meets as a surface whose keys have stopped answering rather than as
    // a slow menu (Frank 2026-09-04: "kann ich meine soft-key banks und sets
    // nicht mehr über q1-3 und die soft-keys ändern"). The catalog only changes
    // when the plug-in does, so it is built once per (track, FX, parameter
    // count); the step list above stays live and is rebuilt on every call.
    if (tr && fx >= 0 && !uf8::fxIsAcustica(tr, fx)) {
        const int pcount = TrackFX_GetNumParams(tr, fx);
        static MediaTrack* s_catTr    = nullptr;
        static int         s_catFx    = -1;
        static int         s_catCount = -1;
        static std::string s_catCached;
        if (s_catTr == tr && s_catFx == fx && s_catCount == pcount)
            return out + s_catCached;
        std::string cat;
        for (int p = 0; p < pcount; ++p) {
            double step = 1.0;
            const int n = hudParamOptions_(tr, fx, p, step);
            if (n < 2) continue;
            pn[0] = 0;
            TrackFX_GetParamName(tr, fx, p, pn, sizeof(pn));
            if (isReaperMidiParam_(pn)) continue;
            std::string line = "P;" + std::to_string(p) + ";"
                             + sanitize(pn[0] ? pn : "param") + ";";
            for (int i = 0; i < n; ++i) {
                float nrm = (float)(i * step); if (nrm > 1.0f) nrm = 1.0f;
                vb[0] = 0;
                TrackFX_FormatParamValueNormalized(tr, fx, p, nrm,
                                                   vb, sizeof(vb));
                char opt[112];
                snprintf(opt, sizeof(opt), "%s%.5f~%s", i ? "|" : "",
                         nrm, sanitize(vb[0] ? vb : "?").c_str());
                line += opt;
            }
            cat += line + "\n";
        }
        s_catTr     = tr;
        s_catFx     = fx;
        s_catCount  = pcount;
        s_catCached = cat;
        out += cat;
    }
    return out;
}

// Apply a freshly-built step list to the button (bridge g_editingMatch + layer).
void hudPushSet_(const std::string& match, int layer, int linkIdx,
                 std::vector<uf8::PushStep> v)
{
    const std::string sm = g_editingMatch; const int sl = g_fxLearnEditLayer;
    g_editingMatch     = match;
    g_fxLearnEditLayer = (layer >= 0 && layer < kNumFxLayers)
                             ? layer : FxLayer::Normal;
    setSlotPushSteps_(linkIdx, std::move(v));
    g_editingMatch     = sm; g_fxLearnEditLayer = sl;
}

bool hudPushToggle_(int idx, int layer, int stepIdx, void* csTr, void* bcTr)
{
    MediaTrack* tr; int fx; std::string match; int linkIdx, boundParam;
    std::vector<uf8::PushStep> v;
    if (!hudPushResolve_(idx, csTr, bcTr, layer, tr, fx, match, linkIdx,
                         boundParam, v)) return false;
    if (stepIdx < 0 || stepIdx >= (int)v.size()) return false;
    v[stepIdx].enabled = !v[stepIdx].enabled;
    hudPushSet_(match, layer, linkIdx, v);
    return true;
}
bool hudPushMove_(int idx, int layer, int stepIdx, int dir,
                  void* csTr, void* bcTr)
{
    MediaTrack* tr; int fx; std::string match; int linkIdx, boundParam;
    std::vector<uf8::PushStep> v;
    if (!hudPushResolve_(idx, csTr, bcTr, layer, tr, fx, match, linkIdx,
                         boundParam, v)) return false;
    const int dst = stepIdx + dir;
    if (stepIdx < 0 || stepIdx >= (int)v.size()
        || dst < 0 || dst >= (int)v.size()) return false;
    std::swap(v[stepIdx], v[dst]);
    hudPushSet_(match, layer, linkIdx, v);
    return true;
}
bool hudPushRemove_(int idx, int layer, int stepIdx, void* csTr, void* bcTr)
{
    MediaTrack* tr; int fx; std::string match; int linkIdx, boundParam;
    std::vector<uf8::PushStep> v;
    if (!hudPushResolve_(idx, csTr, bcTr, layer, tr, fx, match, linkIdx,
                         boundParam, v)) return false;
    if (stepIdx < 0 || stepIdx >= (int)v.size()) return false;
    v.erase(v.begin() + stepIdx);
    hudPushSet_(match, layer, linkIdx, v);
    return true;
}
bool hudPushReset_(int idx, int layer, void* csTr, void* bcTr)
{
    MediaTrack* tr; int fx; std::string match; int linkIdx, boundParam;
    std::vector<uf8::PushStep> v;
    if (!hudPushResolve_(idx, csTr, bcTr, layer, tr, fx, match, linkIdx,
                         boundParam, v)) return false;
    hudPushSet_(match, layer, linkIdx, {});
    return true;
}
bool hudPushAdd_(int idx, int layer, int param, double norm,
                 void* csTr, void* bcTr)
{
    MediaTrack* tr; int fx; std::string match; int linkIdx, boundParam;
    std::vector<uf8::PushStep> v;
    if (!hudPushResolve_(idx, csTr, bcTr, layer, tr, fx, match, linkIdx,
                         boundParam, v)) return false;
    if (param < 0) return false;
    v.push_back(uf8::PushStep{param, (float)norm, true});
    hudPushSet_(match, layer, linkIdx, v);
    return true;
}

// ---------------------------------------------------------------------------
// UF8 V-Pot rotary step-cycle — HUD bridge. Mirror of the UC1 push-cycle above,
// but on UserUf8BankSlot::vpotSteps. Resolves the live (fb, vb) banks + focused
// FX like hudUf8SetField_. Commands carry the strip only; fb/vb/tr/fx come from
// the publish-side resolver. ------------------------------------------------

// Shared body of a hud_*_push payload: the ordered step lines, then the
// discrete-param catalog the "+ Add step" picker offers. The caller prepends
// its own header line (strip / position), which is the only difference between
// the UF8 and UF1 channels.
std::string hudPushStepsPayload_(MediaTrack* tr, int fx,
                                 const std::vector<uf8::PushStep>& view,
                                 int boundParam)
{
    auto sanitize = [](std::string s) {
        for (char& c : s) if (c == ';' || c == '|' || c == '~' || c == '\n')
            c = ' ';
        return s;
    };
    std::string out;
    char vbuf[80], pn[128];
    for (const auto& st : view) {
        vbuf[0] = 0;
        if (tr && fx >= 0)
            TrackFX_FormatParamValueNormalized(tr, fx, st.vst3Param, st.norm,
                                               vbuf, sizeof(vbuf));
        const bool foreign = (st.vst3Param != boundParam);
        std::string label;
        if (foreign) {
            pn[0] = 0;
            if (tr && fx >= 0)
                TrackFX_GetParamName(tr, fx, st.vst3Param, pn, sizeof(pn));
            label = std::string(pn[0] ? pn : "param") + " = "
                  + (vbuf[0] ? vbuf : "?");
        } else {
            label = vbuf[0] ? vbuf : "(option)";
        }
        char line[256];
        snprintf(line, sizeof(line), "S;%d;%.5f;%d;%d;%s\n",
            st.vst3Param, st.norm, st.enabled ? 1 : 0, foreign ? 1 : 0,
            sanitize(label).c_str());
        out += line;
    }
    if (tr && fx >= 0 && !uf8::fxIsAcustica(tr, fx)) {
        const int pcount = TrackFX_GetNumParams(tr, fx);
        for (int p = 0; p < pcount; ++p) {
            double step = 1.0;
            const int n = hudParamOptions_(tr, fx, p, step);
            if (n < 2) continue;
            pn[0] = 0;
            TrackFX_GetParamName(tr, fx, p, pn, sizeof(pn));
            if (isReaperMidiParam_(pn)) continue;
            std::string line = "P;" + std::to_string(p) + ";"
                             + sanitize(pn[0] ? pn : "param") + ";";
            for (int i = 0; i < n; ++i) {
                float nrm = (float)(i * step); if (nrm > 1.0f) nrm = 1.0f;
                vbuf[0] = 0;
                TrackFX_FormatParamValueNormalized(tr, fx, p, nrm,
                                                   vbuf, sizeof(vbuf));
                char opt[112];
                snprintf(opt, sizeof(opt), "%s%.5f~%s", i ? "|" : "",
                         nrm, sanitize(vbuf[0] ? vbuf : "?").c_str());
                line += opt;
            }
            out += line + "\n";
        }
    }
    return out;
}

std::vector<uf8::PushStep> hudUf8ComputePushView_(MediaTrack* tr, int fx,
        const std::string& match, int fb, int vb, int strip, int& boundParamOut)
{
    boundParamOut = -1;
    std::vector<uf8::PushStep> view;
    for (const auto& m : user_plugins::get().maps) {
        if (m.match != match) continue;
        const auto& bs = m.uf8.banks.banks[fb][vb][strip];
        view = bs.vpotSteps;
        boundParamOut = bs.vst3Param;
        break;
    }
    if (view.empty() && boundParamOut >= 0) {
        double step = 1.0;
        const int n = hudParamOptions_(tr, fx, boundParamOut, step);
        for (int i = 0; i < n; ++i) {
            float nrm = (float)(i * step); if (nrm > 1.0f) nrm = 1.0f;
            view.push_back(uf8::PushStep{boundParamOut, nrm, true});
        }
    }
    return view;
}

bool hudUf8PushResolve_(int strip, int fb, int vb, void* trV, int fx,
                        MediaTrack*& tr, std::string& match, int& boundParam,
                        std::vector<uf8::PushStep>& view)
{
    if (strip < 0 || strip > 7) return false;
    if (!hudUf8ResolveMatch_(trV, fx, match)) return false;
    tr = static_cast<MediaTrack*>(trV);
    view = hudUf8ComputePushView_(tr, fx, match, fb, vb, strip, boundParam);
    return true;
}

std::string hudUf8BuildPush_(int strip, int fb, int vb, void* trV, int fx)
{
    MediaTrack* tr = nullptr; std::string match; int boundParam = -1;
    std::vector<uf8::PushStep> view;
    if (!hudUf8PushResolve_(strip, fb, vb, trV, fx, tr, match, boundParam, view))
        return {};
    return std::to_string(strip) + "\n"
         + hudPushStepsPayload_(tr, fx, view, boundParam);
}

// Apply a step list and keep vpotMode coherent: non-empty list ⇒ StepCycle,
// empty ⇒ back to Value (so clearing the list restores a normal V-Pot).
void hudUf8PushSet_(int strip, int fb, int vb, void* trV, int fx,
                    std::vector<uf8::PushStep> v)
{
    const bool empty = v.empty();
    hudUf8BridgeVPot_(fb, vb, trV, fx, [&](int bank) {
        setUf8VpotSteps_(strip, bank, v);
        setUf8VPotMode_(strip, bank,
            empty ? uf8::VPotMode::Value : uf8::VPotMode::StepCycle);
    });
}

bool hudUf8PushToggle_(int strip, int fb, int vb, int stepIdx,
                       void* trV, int fx)
{
    MediaTrack* tr; std::string match; int bp;
    std::vector<uf8::PushStep> v;
    if (!hudUf8PushResolve_(strip, fb, vb, trV, fx, tr, match, bp, v))
        return false;
    if (stepIdx < 0 || stepIdx >= (int)v.size()) return false;
    v[stepIdx].enabled = !v[stepIdx].enabled;
    hudUf8PushSet_(strip, fb, vb, trV, fx, v);
    return true;
}
bool hudUf8PushMove_(int strip, int fb, int vb, int stepIdx, int dir,
                     void* trV, int fx)
{
    MediaTrack* tr; std::string match; int bp;
    std::vector<uf8::PushStep> v;
    if (!hudUf8PushResolve_(strip, fb, vb, trV, fx, tr, match, bp, v))
        return false;
    const int dst = stepIdx + dir;
    if (stepIdx < 0 || stepIdx >= (int)v.size()
        || dst < 0 || dst >= (int)v.size()) return false;
    std::swap(v[stepIdx], v[dst]);
    hudUf8PushSet_(strip, fb, vb, trV, fx, v);
    return true;
}
bool hudUf8PushRemove_(int strip, int fb, int vb, int stepIdx,
                       void* trV, int fx)
{
    MediaTrack* tr; std::string match; int bp;
    std::vector<uf8::PushStep> v;
    if (!hudUf8PushResolve_(strip, fb, vb, trV, fx, tr, match, bp, v))
        return false;
    if (stepIdx < 0 || stepIdx >= (int)v.size()) return false;
    v.erase(v.begin() + stepIdx);
    hudUf8PushSet_(strip, fb, vb, trV, fx, v);
    return true;
}
bool hudUf8PushReset_(int strip, int fb, int vb, void* trV, int fx)
{
    MediaTrack* tr; std::string match; int bp;
    std::vector<uf8::PushStep> v;
    if (!hudUf8PushResolve_(strip, fb, vb, trV, fx, tr, match, bp, v))
        return false;
    hudUf8PushSet_(strip, fb, vb, trV, fx, {});
    return true;
}
bool hudUf8PushAdd_(int strip, int fb, int vb, int param, double norm,
                    void* trV, int fx)
{
    MediaTrack* tr; std::string match; int bp;
    std::vector<uf8::PushStep> v;
    if (!hudUf8PushResolve_(strip, fb, vb, trV, fx, tr, match, bp, v))
        return false;
    if (param < 0) return false;
    v.push_back(uf8::PushStep{param, (float)norm, true});
    hudUf8PushSet_(strip, fb, vb, trV, fx, v);
    return true;
}

// ---- "Send to UC1" for the HUD --------------------------------------------
// The submenu needs the UC1's NAMED slots, so the list is published rather than
// guessed Lua-side. Request/response like the push editor: the Lua writes the
// layer it wants to "hud_uf1_uc1_req" only while the submenu is open.
//   first line "N"  → the plug-in's map has no UC1 domain (UF1-only)
//   else one line per slot: "<linkIdx>;<boundParam>;<slotName>;<boundName>"
// Both names are sanitised of ';' so the field order can't shift.
std::string hudUf1Uc1Slots_(void* trV, int fx, int layer)
{
    std::string match;
    if (!hudUf1ResolveMatch_(trV, fx, match)) return {};
    auto* tr = static_cast<MediaTrack*>(trV);
    const bool liveFx = tr && fx >= 0 && ValidatePtr2(nullptr, tr, "MediaTrack*");
    auto sanitize = [](std::string s) {
        for (char& c : s) if (c == ';' || c == '\n') c = ' ';
        return s;
    };
    for (const auto& m : user_plugins::get().maps) {
        if (m.match != match) continue;
        if (m.domain == uf8::Domain::None) return "N";
        const uf8::PluginMap* topo = canonicalTopology_(m.domain);
        if (!topo) return "N";
        const int lay = (layer >= 0 && layer < kNumFxLayers)
                            ? layer : uf8::FxLayer::Normal;
        std::string out;
        for (const auto& ls : topo->slots) {
            int boundParam = -1;
            for (const auto& s : m.slots)
                if (s.linkIdx == ls.linkIdx) {
                    boundParam = uf8::fxEffectiveLayer(s, lay).vst3Param;
                    break;
                }
            char bn[64] = {0};
            if (boundParam >= 0 && liveFx)
                TrackFX_GetParamName(tr, fx, boundParam, bn, sizeof(bn));
            char line[224];
            snprintf(line, sizeof(line), "%d;%d;%s;%s\n",
                          ls.linkIdx, boundParam,
                          sanitize(ls.name ? ls.name : "(slot)").c_str(),
                          sanitize(bn).c_str());
            out += line;
        }
        return out;
    }
    return {};
}

// ---------------------------------------------------------------------------
// UF1 soft-key push cycle — HUD bridge. Same request/response shape as the UF8
// one, addressed by the flat soft-key position; the plug-in comes from the live
// UF1 target, so nothing about it rides in the command. No layer and no
// swap-and-restore bridge — the UF1 map is layer-free, so the mutators go
// through hudUf1MutateMatch_ like the rest of the UF1 verbs.
// ---------------------------------------------------------------------------

std::vector<uf8::PushStep> hudUf1ComputePushView_(MediaTrack* tr, int fx,
        const std::string& match, int pos, int& boundParamOut)
{
    boundParamOut = -1;
    std::vector<uf8::PushStep> view;
    for (const auto& m : user_plugins::get().maps) {
        if (m.match != match) continue;
        if (const UserUf1Slot* s = uf8::uf1SlotAt(m.uf1.softKeys, pos)) {
            view          = s->pushSteps;
            boundParamOut = s->vst3Param;
        }
        break;
    }
    // Nothing stored yet but the bound param is discrete → show all its options
    // as the starting list, exactly like the Settings editor does.
    if (view.empty() && boundParamOut >= 0) {
        double step = 1.0;
        const int n = hudParamOptions_(tr, fx, boundParamOut, step);
        for (int i = 0; i < n; ++i) {
            float nrm = (float)(i * step); if (nrm > 1.0f) nrm = 1.0f;
            view.push_back(uf8::PushStep{boundParamOut, nrm, true});
        }
    }
    return view;
}

bool hudUf1PushResolve_(int pos, void* trV, int fx, MediaTrack*& tr,
                        std::string& match, int& boundParam,
                        std::vector<uf8::PushStep>& view)
{
    if (pos < 0) return false;
    if (!hudUf1ResolveMatch_(trV, fx, match)) return false;
    tr = static_cast<MediaTrack*>(trV);
    view = hudUf1ComputePushView_(tr, fx, match, pos, boundParam);
    return true;
}

std::string hudUf1BuildPush_(int pos, void* trV, int fx)
{
    MediaTrack* tr = nullptr; std::string match; int boundParam = -1;
    std::vector<uf8::PushStep> view;
    if (!hudUf1PushResolve_(pos, trV, fx, tr, match, boundParam, view))
        return {};
    return std::to_string(pos) + "\n"
         + hudPushStepsPayload_(tr, fx, view, boundParam);
}

bool hudUf1PushSet_(const std::string& match, int pos,
                    std::vector<uf8::PushStep> v)
{
    return hudUf1MutateMatch_(match, /*softKeys*/true, pos,
        [&](std::vector<UserUf1Slot>& vec, size_t i) {
            vec[i].pushSteps = v;
        });
}

bool hudUf1PushToggle_(int pos, int stepIdx, void* trV, int fx)
{
    MediaTrack* tr; std::string match; int bp;
    std::vector<uf8::PushStep> v;
    if (!hudUf1PushResolve_(pos, trV, fx, tr, match, bp, v)) return false;
    if (stepIdx < 0 || stepIdx >= (int)v.size()) return false;
    v[stepIdx].enabled = !v[stepIdx].enabled;
    return hudUf1PushSet_(match, pos, std::move(v));
}
bool hudUf1PushMove_(int pos, int stepIdx, int dir, void* trV, int fx)
{
    MediaTrack* tr; std::string match; int bp;
    std::vector<uf8::PushStep> v;
    if (!hudUf1PushResolve_(pos, trV, fx, tr, match, bp, v)) return false;
    const int dst = stepIdx + dir;
    if (stepIdx < 0 || stepIdx >= (int)v.size()
        || dst < 0 || dst >= (int)v.size()) return false;
    std::swap(v[stepIdx], v[dst]);
    return hudUf1PushSet_(match, pos, std::move(v));
}
bool hudUf1PushRemove_(int pos, int stepIdx, void* trV, int fx)
{
    MediaTrack* tr; std::string match; int bp;
    std::vector<uf8::PushStep> v;
    if (!hudUf1PushResolve_(pos, trV, fx, tr, match, bp, v)) return false;
    if (stepIdx < 0 || stepIdx >= (int)v.size()) return false;
    v.erase(v.begin() + stepIdx);
    return hudUf1PushSet_(match, pos, std::move(v));
}
// Clearing the list restores the plain binary toggle (the UF1 runtime's
// no-pushSteps behaviour) — there is no "cycle all" default to fall back to.
bool hudUf1PushReset_(int pos, void* trV, int fx)
{
    MediaTrack* tr; std::string match; int bp;
    std::vector<uf8::PushStep> v;
    if (!hudUf1PushResolve_(pos, trV, fx, tr, match, bp, v)) return false;
    return hudUf1PushSet_(match, pos, {});
}
bool hudUf1PushAdd_(int pos, int param, double norm, void* trV, int fx)
{
    MediaTrack* tr; std::string match; int bp;
    std::vector<uf8::PushStep> v;
    if (!hudUf1PushResolve_(pos, trV, fx, tr, match, bp, v)) return false;
    if (param < 0) return false;
    v.push_back(uf8::PushStep{param, (float)norm, true});
    return hudUf1PushSet_(match, pos, std::move(v));
}

// ---------------------------------------------------------------------------
// UF8 face — Phase 2 read-only mockup.
//
// Geometry mirrors drawUf8Vector's strip layout (kStripW=80, kStripGap=7)
// for hardware fidelity. Width matches the UC1 mockup (860). Solo/Cut/Sel
// stacked vertically per real UF8 hardware. Bank-selector + bank-pick UI
// lives outside this canvas (Phase 3 adds it as a normal ImGui combo).
// ---------------------------------------------------------------------------

namespace {

constexpr float kUf8StripW      = 80;
constexpr float kUf8StripGap    = 7;
// Centre 8 strips:  8*80 + 7*7 = 689.  ox = (860 - 689) / 2 = 85.5
constexpr float kUf8StripsOx    = 86;

constexpr float kUf8TopSoftKeyY = 12;
constexpr float kUf8TopSoftKeyH = 22;
constexpr float kUf8VPotCy      = 124;
constexpr float kUf8VPotR       = 18;
constexpr float kUf8SoloY       = 152;
constexpr float kUf8CutY        = 172;
constexpr float kUf8SelY        = 192;
constexpr float kUf8SCSBtnH     = 16;
constexpr float kUf8FaderRailY  = 216;
constexpr float kUf8FaderRailH  = 240;
constexpr float kUf8FaderRailW  = 22;

// Bank L/R buttons (FX-Learn mockup only — no native position on the
// UF8 hardware face). Placed below the strip area, centred.
constexpr float kUf8BankBtnY    = 482;
constexpr float kUf8BankBtnH    = 18;
constexpr float kUf8BankBtnW    = 60;

inline float uf8StripCx_(int strip)
{
    return kUf8StripsOx + strip * (kUf8StripW + kUf8StripGap)
         + kUf8StripW / 2.0f;
}

// Centred between strip 4 and 5 so the pair sits visually centred.
inline float uf8BankBtnX_(bool right) {
    const float cx = (uf8StripCx_(3) + uf8StripCx_(4)) / 2.0f;
    return right ? cx + 4 : cx - 4 - kUf8BankBtnW;
}

} // namespace

// ---------------------------------------------------------------------------
// kUf8Controls[] — interactive overlay positions for the UF8 face.
// Used by Phase 3+ for drag-drop / listen / right-click context. Phase 2
// only paints the face above; this table is included now so the layout
// is in one place when interactivity is wired.
// ---------------------------------------------------------------------------

struct Uf8Control {
    enum Kind : uint8_t {
        Fader,           // strip 0..7 → uf8.strips[bank][s].faderVst3Param
        VPot,            // strip 0..7 → uf8.banks.banks[bank][s]
        TopSoftKey,      // strip 0..7 → uf8.banks.banks[bank][s] (label)
        SoloBtn,         // strip 0..7 → uf8.strips[bank][s].soloVst3Param
        CutBtn,
        SelBtn,
        BankLeftBtn,     // global (strip ignored) → uf8.bankLeft
        BankRightBtn,    // global (strip ignored) → uf8.bankRight
    };
    Kind  kind;
    int   strip;     // 0..7 (ignored for BankLeftBtn / BankRightBtn)
    float cx, cy;    // top-left of bbox
    float w, h;
};

// Build the table programmatically — UF8 strips are uniform unlike the UC1
// face. Lives in a function-local static so initialisation order is sane.
// 6 strip-kinds × 8 strips + 2 global Bank L/R = 50 entries.
const Uf8Control* uf8Controls_(int* outCount)
{
    static Uf8Control tbl[50];
    static int count = 0;
    if (count == 0) {
        int n = 0;
        for (int s = 0; s < 8; ++s) {
            const float cx   = uf8StripCx_(s);
            const float colX = cx - kUf8StripW / 2.0f;

            tbl[n++] = { Uf8Control::TopSoftKey, s,
                         colX + 6, kUf8TopSoftKeyY,
                         kUf8StripW - 12, kUf8TopSoftKeyH };

            // V-Pot bbox = circumscribed square
            tbl[n++] = { Uf8Control::VPot, s,
                         cx - kUf8VPotR,
                         kUf8VPotCy - kUf8VPotR,
                         2 * kUf8VPotR, 2 * kUf8VPotR };

            tbl[n++] = { Uf8Control::SoloBtn, s,
                         colX + 8, kUf8SoloY,
                         kUf8StripW - 16, kUf8SCSBtnH };
            tbl[n++] = { Uf8Control::CutBtn, s,
                         colX + 8, kUf8CutY,
                         kUf8StripW - 16, kUf8SCSBtnH };
            tbl[n++] = { Uf8Control::SelBtn, s,
                         colX + 8, kUf8SelY,
                         kUf8StripW - 16, kUf8SCSBtnH };

            tbl[n++] = { Uf8Control::Fader, s,
                         cx - kUf8FaderRailW / 2.0f, kUf8FaderRailY,
                         kUf8FaderRailW, kUf8FaderRailH };
        }
        // Bank L / Bank R — single global controls (strip ignored).
        tbl[n++] = { Uf8Control::BankLeftBtn,  0,
                     uf8BankBtnX_(false), kUf8BankBtnY,
                     kUf8BankBtnW, kUf8BankBtnH };
        tbl[n++] = { Uf8Control::BankRightBtn, 0,
                     uf8BankBtnX_(true),  kUf8BankBtnY,
                     kUf8BankBtnW, kUf8BankBtnH };
        count = n;
    }
    if (outCount) *outCount = count;
    return tbl;
}

// ---- the UF8 view's rules, for both settings windows ----------------------------
// Defined in the section "what FX Learn shows and does, for both settings
// windows"; declared here, where the ImGui view that stood below called them.
// A control of the UF8 view as it stands in the fader bank and the V-Pot bank
// the hardware is on.
struct FxlUf8Ctl {
    int  bank = 0;            // the V-Pot bank shown (the hardware's soft-key bank)
    int  mapped = -1;
    bool isMapped = false, isListen = false;
};
FxlUf8Ctl   fxlUf8Ctl_(const Uf8Control& ctrl);
int         fxlUf8State_(const FxlUf8Ctl& c);
std::string fxlUf8SoftKeyText_(int strip);
bool        fxlUf8SoftKeyActive_(int strip);
std::string fxlUf8SoftKeyMenuTitle_(int strip);
bool        fxlUf8CanFillSeq_(int strip, int mapped, const EditingFx& fx);
void        fxlUf8Click_(const Uf8Control& ctrl, const FxlUf8Ctl& c);
// A bound V-Pot drags onto another V-Pot, also in another bank; one that listens does not.
inline bool fxlUf8Draggable_(const Uf8Control& ctrl, const FxlUf8Ctl& c)
{
    return ctrl.kind == Uf8Control::VPot && c.isMapped && !c.isListen;
}
bool        fxlUf8ShowsInverted_(const Uf8Control& ctrl, const FxlUf8Ctl& c);
std::string fxlUf8Tip_(const Uf8Control& ctrl, const FxlUf8Ctl& c, const EditingFx& fx);
void        fxlUf8DropParam_(const Uf8Control& ctrl, const FxlUf8Ctl& c, int p);
void        fxlUf8DropVpot_(int fbFrom, int bankFrom, int stripFrom, const Uf8Control& to, const FxlUf8Ctl& c, bool copy);
std::string fxlUf8DragName_(int strip);
std::string fxlUf8MenuTitle_(const Uf8Control& ctrl, const FxlUf8Ctl& c, const EditingFx& fx);
std::string fxlUf8FaderLabel_(int strip);
// What a V-Pot's menu reads.
struct FxlUf8VpotVals {
    uf8::VPotMode mode = uf8::VPotMode::Value;
    std::string   label;
    double        deflt = 0.5;
};
FxlUf8VpotVals fxlUf8VpotVals_(int strip, int bank);
void        fxlUf8SetStepCycle_(int strip, int bank, int mapped, const EditingFx& fx);
int         fxlUf8StepAddKey_(int strip, int bank);
void        fxlUf8Clear_(const Uf8Control& ctrl, const FxlUf8Ctl& c);
std::string fxlUf8BarTip_(int strip, int bank);
void        fxlUf8SetFaderBank_(int fb);
// ---- end of the declarations ---------------------------------------------------

// ---- UF1 plugin-mode schematic (v11) --------------------------------------
// Deliberately NOT a hardware face. In plugin mode the UF1 surfaces exactly 4
// V-Pots and 4 soft-keys at a time, so the useful picture is the PAGE: two rows
// of four, with a page selector. A face drawing would add chrome without
// telling the user anything the two rows don't.
// Interaction mirrors the UF8 cells: drop a param from the list to bind,
// right-click for unbind/invert/rename. The UF1 map is layer-free, so there is
// no layer tab and no inherited-Normal ghost.
// ---- the UF1 view's rules, for both settings windows ----------------------------
// Defined in the section "what FX Learn shows and does, for both settings
// windows"; declared here, where the ImGui view that stood below called them.
// A cell of the page shown: soft-key or V-Pot `idx` (0..3).
struct FxlUf1Cell {
    int  pos = -1;                 // page * 4 + idx
    int  mapped = -1;              // the parameter it drives: bound here, else inherited
    bool isMapped = false;         // bound here
    bool isInherited = false;      // nothing here, the UF1 takes it from the plug-in's map
    bool isListen = false;
    uint8_t  special = 0;          // a fixed action (soft-keys), 0 = none
    bool     inverted = false;
    uint32_t ledRgb = 0;           // a soft-key's LED colour, 0 = none
    bool     tintText = false;     // the text is drawn in that colour
    std::string shown;             // what the cell says while it does not listen
};
FxlUf1Cell  fxlUf1Cell_(const EditingFx& fx, bool softKeys, int idx);
const char* fxlUf1ListeningText_();
std::string fxlUf1CellTip_(const FxlUf1Cell& c, bool softKeys, int idx);
void        fxlUf1Arm_(bool softKeys, int pos);
// A bound cell drags onto another of its kind; one that listens does not.
inline bool fxlUf1Draggable_(const FxlUf1Cell& c) { return c.isMapped && !c.isListen; }
void        fxlUf1Click_(const FxlUf1Cell& c, bool softKeys);
void        fxlUf1DropParam_(const FxlUf1Cell& c, bool softKeys, int p);
void        fxlUf1DropCell_(bool fromSoftKeys, int from, bool softKeys, int pos, bool copy);
std::string fxlUf1MenuHeader_(const FxlUf1Cell& c, bool softKeys, int idx);
uf8::UserUf1Slot fxlUf1Snap_(bool softKeys, int pos);
void        fxlUf1SetBipolar_(bool softKeys, int pos, bool bip);
int         fxlUf1SpecialIndex_(uint8_t special);
// "Step colours" of a soft-key: a colour per step of a stepped parameter.
struct FxlUf1StepColours {
    bool        show = false;      // the parameter has two or more steps
    std::string tooMany;           // more steps than colours: this line instead of the rows
    struct Row { uint32_t rgb = 0; std::string text; };
    std::vector<Row> rows;
};
FxlUf1StepColours fxlUf1StepColours_(const EditingFx& fx, int pos, int mapped);
int         fxlUf1StepAddKey_(int pos);
// "Send to UC1": the slots of the map's domain a cell's parameter can go to.
struct FxlUf1Uc1Targets {
    int state = 0;                 // 0 the list, 1 the map has no UC1 domain, 2 its domain has no layout
    struct Item { int linkIdx = -1; std::string label; };
    std::vector<Item> items;
};
FxlUf1Uc1Targets fxlUf1Uc1Targets_(const EditingFx& fx);
void        fxlUf1SendToUc1_(bool softKeys, int pos, int linkIdx);
const char* fxlUf1NameCaption_(bool softKeys);
std::string fxlUf1NameSeed_(bool softKeys, int pos, int mapped);
bool        fxlUf1NameClearable_(bool softKeys, int pos, int mapped);
// The pages of the map and the one shown, settled once per pass.
struct FxlUf1Pages {
    int  pages = 1;                // the pages the map has
    int  shownPages = 2;           // with the spare one
    bool linked = false;           // the UF1 shows this plug-in: its page and the view's follow each other
};
FxlUf1Pages fxlUf1PagesTick_();
bool        fxlUf1PageIsSpare_(const FxlUf1Pages& pg, int p);
std::string fxlUf1PageLabel_(const FxlUf1Pages& pg, int p);
void        fxlUf1PickPage_(const FxlUf1Pages& pg, int p);
void        fxlUf1Fill_(int which, const EditingFx& fx);
std::string fxlUf1EqFollowLabel_(bool globalOn);
// ---- end of the declarations ---------------------------------------------------

// Capture original_name for a map by finding a live loaded FX that resolves to
// it. The FX-Learn focus-follow captures only when the user actively changes
// focus to a mapped FX; a map restored from ExtState (the common case at Share
// time) never triggers that, so its originalName stays empty. Sharing is the
// natural second chance: the plug-in is almost always loaded when you export
// its map. Scans all FX (not just open ones) on the master and every track,
// stops at the first match. No-op when the plug-in is not currently loaded, in
// which case the exchange falls back to `match`.
static void captureOriginalNameForMatch_(const std::string& match)
{
    if (match.empty()) return;
    auto scanTrack = [&](MediaTrack* tr) -> bool {
        if (!tr) return false;
        const int n = TrackFX_GetCount(tr);
        for (int i = 0; i < n; ++i) {
            char nm[512] = {0};
            if (!uf8::fxIdentityName(tr, i, nm, sizeof(nm)) || !nm[0]) continue;
            const auto* um = uf8::userMapForFx(tr, i);
            if (um && um->match == match) {
                uf8::user_plugins::captureOriginalName(match, nm);
                // Also record the v3 functional-param count while the plug-in is
                // in hand — else a map learned before v3 (or never re-snapshotted)
                // ships functionalParamCount == -1 and the exchange shows NO
                // parameter coverage, even though it maps plenty of params.
                uf8::user_plugins::captureFunctionalParamCount(
                    match, countFunctionalParams_(tr, i));
                return true;
            }
        }
        return false;
    };
    if (scanTrack(GetMasterTrack(nullptr))) return;
    const int tc = CountTracks(nullptr);
    for (int ti = 0; ti < tc; ++ti)
        if (scanTrack(GetTrack(nullptr, ti))) return;
}

// Exchange server URL + device token, persisted by the Exchange tab
// (ExchangeView.cpp) under the same ExtState keys.
static std::string exchangeBaseUrl_() {
    const char* u = GetExtState("rea_sixty", "exchange_api_url");
    // Same production default as ExchangeView's kDefaultApiUrl — a shipped user
    // who never opened the URL field still uploads to the live server, not a
    // dev loopback. Frank overrides with 127.0.0.1:8010 in ExtState for testing.
    std::string s = (u && *u) ? u : "https://api.reasixty.com";
    while (!s.empty() && s.back() == '/') s.pop_back();
    return s;
}
static std::string exchangeToken_() {
    const char* t = GetExtState("rea_sixty", "exchange_token");
    return t ? std::string(t) : std::string();
}

// Poll an in-flight "Publish to exchange" upload; stash the outcome for the
// Share popup to show.
static void pumpUpload_() {
    if (!g_uploadReq) return;
    reasixty::http::Response r;
    if (!reasixty::http::poll(g_uploadReq, r)) return;
    g_uploadReq = 0;
    if (!r.error.empty()) {
        g_uploadStatus = "Upload failed: " + r.error;
        g_uploadColor  = 0xCC4444FF;
    } else if (r.status == 201) {
        g_uploadStatus = "Published to the exchange.";
        g_uploadColor  = 0x44AA44FF;
    } else if (r.status == 401) {
        g_uploadStatus = "Rejected — bad or missing device token "
                         "(set it in the Exchange tab).";
        g_uploadColor  = 0xCC4444FF;
    } else if (r.status == 409) {
        g_uploadStatus = "Identical mapping already exists on the exchange.";
        g_uploadColor  = 0xCC8844FF;
    } else {
        g_uploadStatus = "Upload failed: HTTP " + std::to_string(r.status);
        g_uploadColor  = 0xCC8844FF;
    }
}

// ---- Undo / Redo in FX Learn (Frank 2026-12-23) ---------------------------
// ⛔ ASKED FOR, NOT DONE, UNTIL THE NEXT FRAME BEGINS. Undo puts a whole new
// catalog in place, and the editor holds pointers into the old one for the rest
// of the frame (`editing` and every `const UserLinkSlot*` it hands out). So the
// button only records the wish; drawFxLearn carries it out first thing, before
// anything resolves a map. +1 = undo, -1 = redo.
// ⛔ NO Cmd+Z. ReaImGui passes a key the window does not use on to REAPER, so
// Cmd+Z here would also undo the project. Buttons only.
int g_fxlUndoReq = 0;

void applyFxLearnUndoReq_()
{
    const int req = g_fxlUndoReq;
    g_fxlUndoReq = 0;
    if (!req) return;
    const bool done = (req > 0) ? uf8::user_plugins::undo() : uf8::user_plugins::redo();
    if (!done) return;
    // A listen armed on a control may point at a binding that is gone now.
    g_listeningLinkIdx = -1;
    g_listeningUf8.clear();
    g_listeningUf1.clear();
    g_listeningExt = -1;
    g_lastSaveOk = true; g_lastSaveError.clear();
}

// ---- what FX Learn shows and does, for both settings windows -----------------
// The ImGui pane (drawFxLearnEditor_ and drawFxLearn below) and the web
// window's pane (the section "for the web settings window
// (webui/FxLearnBackend.h)" after drawFxLearn) both go through these, so a rule
// is here once: what a button does, which lines a list has, what a line says.

// "+ New": an empty form, and the installed plug-ins read once.
void fxlOpenNewMapForm_()
{
    std::memset(g_newMatch,   0, sizeof(g_newMatch));
    std::memset(g_newDisplay, 0, sizeof(g_newDisplay));
    g_newPrimaryMode = 1;
    g_newUf8Mode     = false;
    g_newError.clear();
    std::memset(g_pickerFilter, 0, sizeof(g_pickerFilter));
    g_pickerSelectedIdx = -1;
    if (g_installedFx.empty()) loadInstalledFx_();
}

// "Export" / "Import": the whole catalog, through the system's file dialog.
void fxlExportCatalog_()
{
    std::string err;
    const std::string chosen = reasixty_fxLearnExportViaDialog(&err);
    if (chosen.empty()) {
        if (!err.empty()) g_lastSaveOk = false; g_lastSaveError = "Export failed: " + err;
    } else {
        g_lastSaveError = "Exported to " + chosen; g_lastSaveOk = true;
    }
}
void fxlImportCatalog_()
{
    std::string err;
    if (reasixty_fxLearnImportViaDialog(&err)) {
        g_lastSaveOk = false; g_lastSaveError.clear();
        if (!err.empty()) g_lastSaveOk = false; g_lastSaveError = err;
    } else if (!err.empty()) {
        g_lastSaveOk = false; g_lastSaveError = "Import failed: " + err;
    }
}

// "Share…": the dialog's fields for the map the editor is on.
void fxlPrepareShare_()
{
    g_shareError.clear();
    g_shareCc0 = false;
    // Grab the live plug-in factory name now (v2 original_name), so the
    // export carries it even when the map was restored from ExtState and
    // never focus-followed this session. No-op if the plug-in isn't loaded.
    captureOriginalNameForMatch_(g_editingMatch);
    // Author is typed once and reused — it is the attribution that
    // travels with every map this user shares.
    const char* prevAuthor = GetExtState("ReaSixty", "shareAuthor");
    snprintf(g_shareAuthor, sizeof(g_shareAuthor), "%s",
             prevAuthor ? prevAuthor : "");
    // Vendor: prefill from THIS plug-in's factory name (original_name, just
    // captured above), which is exactly what the server derives it from — so
    // the common VST3/CLAP case shows the vendor already ("SSL" for Delta
    // Control 16) instead of an empty field the user is left wondering about
    // (Frank 2026-07-21). Parsed per-map, never carried over from the last
    // share. Stays empty for AU "Vendor: Name" / JSFX names with no trailing
    // "(Vendor)" — the server derives those from original_name too.
    std::memset(g_shareVendor, 0, sizeof(g_shareVendor));
    for (const auto& m : user_plugins::get().maps) {
        if (m.match != g_editingMatch) continue;
        const std::string v = tailVendorOf_(
            m.originalName.empty() ? m.match : m.originalName);
        if (!v.empty())
            snprintf(g_shareVendor, sizeof(g_shareVendor), "%s", v.c_str());
        break;
    }
    std::memset(g_shareDesc, 0, sizeof(g_shareDesc));
}

// "Import map…": one .rea60map through the system's file dialog. Clash: the
// user has a map for that plug-in, the file's is staged in g_pendingImport and
// the caller asks. Done: it is in the catalog and the editor is on it.
enum { kFxlImportNothing = 0, kFxlImportClash, kFxlImportDone };
int fxlImportSharedMap_()
{
    std::string err;
    uf8::user_plugins::MapShare in;
    if (reasixty_mapShareImportViaDialog(&in, &err)) {
        // A map for one of SSL's own strips is never ours to replace. Files
        // from before plug-in keys carry none; their old name rule never
        // hands them a built-in (user_plugins::adoptForInstance).
        if (uf8::lookupBuiltinByKey(in.map.pluginKey)) {
            g_lastSaveOk = false; g_lastSaveError = "Import refused: \"" + in.map.match
                            + "\" is a built-in plug-in map.";
        } else {
            // One map per plug-in: a file for a plug-in you already mapped
            // is an overwrite of THAT map, whatever its name.
            if (const UserPluginMap* ex = user_plugins::lookupOwnedByKey(in.map.pluginKey))
                in.map.match = ex->match;
            bool exists = false;
            for (const auto& m : user_plugins::get().maps) {
                if (m.match == in.map.match) { exists = true; break; }
            }
            if (exists) {
                g_pendingImport = std::move(in);
                return kFxlImportClash;
            }
            g_editingMatch = in.map.match;
            SetExtState("ReaSixty", "fxLearnLastMatch",
                        g_editingMatch.c_str(), true);
            user_plugins::upsert(std::move(in.map));
            persistAndReport_();
            return kFxlImportDone;
        }
    } else if (!err.empty()) {
        g_lastSaveOk = false; g_lastSaveError = "Import failed: " + err;
    }
    return kFxlImportNothing;
}

// Default toggle. One-of-per-primary-mode is enforced inside
// user_plugins::upsert.
void fxlToggleDefault_(const UserPluginMap* editing)
{
    UserPluginMap copy = *editing;
    copy.isDefault = !copy.isDefault;
    user_plugins::upsert(std::move(copy));
    persistAndReport_();
}

// The short label: the 12-char colour-bar zone of UF8 and UC1.
constexpr size_t kFxlShortMax = 12;
void fxlSetShortLabel_(const UserPluginMap* editing, const char* text)
{
    UserPluginMap copy = *editing;
    copy.displayShort = text;
    if (copy.displayShort.size() > kFxlShortMax)
        copy.displayShort.resize(kFxlShortMax);
    user_plugins::upsert(std::move(copy));
    persistAndReport_();
}

// The map picker's closed text and a line of its list.
std::string fxlMapPickerPreview_(const UserPluginMap* editing)
{
    char preview[200];
    snprintf(preview, sizeof(preview), "  %s  [%s]",
                  editing->match.c_str(),
                  modeLabel_(editing->domain, editing->uf8Mode));
    return preview;
}
std::string fxlMapRowLabel_(const UserPluginMap& m)
{
    return m.match + "  [" + modeLabel_(m.domain, m.uf8Mode) + "]";
}

// The map picker's list: every user map under its developer, the developers
// and the maps under each sorted, and only what `search` leaves (each word of
// it in the map's name, its short label or the developer). The pointers are
// into the catalog: good until it changes.
struct FxlMapPickerRows {
    std::vector<std::string> devOrder;
    std::unordered_map<std::string, std::vector<const uf8::UserPluginMap*>> bucket;
    bool filtering = false;
};
FxlMapPickerRows fxlMapPickerRows_(const char* search)
{
    FxlMapPickerRows r;
    const auto filterTokens = searchTokensLower_(search);
    r.filtering = !filterTokens.empty();
    // Empty developer string collapses into "Other" so the entry is still
    // reachable. fxlMasterDeveloperFor_ falls back to the installed-FX list to
    // recover the vendor for maps whose match string has it stripped (i.e. all
    // non-SSL maps) — so the list MUST be loaded before the bucket loop, else
    // only SSL (vendor baked into its match) gets a developer and everything
    // else collapses to "Other".
    if (g_installedFx.empty()) loadInstalledFx_();
    for (const auto& m : uf8::user_plugins::get().maps) {
        if (m.match.empty()) continue;
        std::string dev = fxlMasterDeveloperFor_(m.match);
        if (dev.empty()) dev = "Other";
        // Additive: each token may match the match-string, the short
        // name, or the developer — but every token must be present.
        if (r.filtering
            && !searchAllTokensCI_(filterTokens,
                   m.match + ' ' + m.displayShort + ' ' + dev))
            continue;
        if (r.bucket.find(dev) == r.bucket.end()) r.devOrder.push_back(dev);
        r.bucket[dev].push_back(&m);
    }
    for (auto& kv : r.bucket) {
        std::sort(kv.second.begin(), kv.second.end(),
            [](const uf8::UserPluginMap* a,
               const uf8::UserPluginMap* b) {
                return a->match < b->match;
            });
    }
    std::sort(r.devOrder.begin(), r.devOrder.end());
    return r;
}
const char* fxlMapPickerEmpty_(bool filtering)
{
    return filtering ? "(no maps match the filter)" : "(no user maps yet)";
}
// A pick in the list puts the editor on that map. A listen does not survive it.
void fxlPickMap_(const std::string& match)
{
    if (match != g_editingMatch) {
        g_editingMatch     = match;
        g_listeningLinkIdx = -1;
        g_listeningUf8.clear();
        SetExtState("ReaSixty",
            "fxLearnLastMatch",
            g_editingMatch.c_str(), true);
    }
}

// The map's mode as the "Mode:" row names it: 1 CS, 2 BC, 3 UF8 only,
// 4 = UF1 only (v11): domain None, no UF8 layer, UF1 layer on.
int fxlPrimaryOf_(const UserPluginMap* editing)
{
    return (editing->domain == uf8::Domain::ChannelStrip) ? 1 :
           (editing->domain == uf8::Domain::BusComp)      ? 2 :
           (!editing->uf8Mode && editing->uf1Mode)        ? 4 : 3;
}
void fxlApplyPrimary_(const UserPluginMap* editing, int newPrimary)
{
    if (newPrimary == fxlPrimaryOf_(editing)) return;
    // All switches are non-destructive: the outgoing domain's
    // slot bindings stash to csSlotCache / bcSlotCache and the
    // incoming domain restores from its cache. Flip back any
    // time to recover. UF8 bank / strip bindings are domain-
    // independent and stay intact. (Frank 2026-05-24 — the
    // confirm dialog was a leftover from when slots were
    // wiped on switch; the cache mechanism makes it unneeded.)
    UserPluginMap copy = *editing;
    const uf8::Domain newDom =
        (newPrimary == 1) ? uf8::Domain::ChannelStrip
      : (newPrimary == 2) ? uf8::Domain::BusComp
      :                      uf8::Domain::None;
    // ⛔ "UF1 ONLY" SWITCHES THE UF1 LAYER ON, SO IT SEEDS IT FIRST, from
    // the slots it is about to stash — the rule the "UF1 layer" checkbox
    // (enableUf1Layer) has followed since 2026-08-08. This path flipped
    // uf1Mode on over an EMPTY layer, and an empty layer that is on means
    // "show nothing on the UF1" (uf1ExplicitMap_). So CS -> UF1 only -> CS
    // left a fully learned strip with nothing on the UF1 (Frank 22.09.,
    // bx 9000 J via AutoLearn, video script says the UF1 maps itself).
    if (newPrimary == 4 && !copy.uf1Mode) user_plugins::seedUf1FromSlots(copy);
    // Stash outgoing slots into the matching cache.
    if (copy.domain == uf8::Domain::ChannelStrip) {
        copy.csSlotCache = copy.slots;
    } else if (copy.domain == uf8::Domain::BusComp) {
        copy.bcSlotCache = copy.slots;
    }
    // Restore incoming domain's previously-stashed slots, if any.
    if (newDom == uf8::Domain::ChannelStrip) {
        copy.slots = copy.csSlotCache;
    } else if (newDom == uf8::Domain::BusComp) {
        copy.slots = copy.bcSlotCache;
    } else {
        copy.slots.clear();
    }
    copy.domain  = newDom;
    // domain None needs SOME surface layer or the map is meaningless and
    // the load filter drops it. "UF8 only" forces UF8; "UF1 only" (4)
    // forces UF1 and clears UF8 — otherwise the two would both be on and
    // the mode would read back as UF8-only next frame.
    if (newPrimary == 4)      { copy.uf8Mode = false; copy.uf1Mode = true; }
    else if (newDom == uf8::Domain::None) copy.uf8Mode = true;
    uf8::user_plugins::upsert(std::move(copy));
    persistAndReport_();
}
void fxlSetUf8Layer_(const UserPluginMap* editing, bool on)
{
    UserPluginMap copy = *editing;
    copy.uf8Mode = on;
    uf8::user_plugins::upsert(std::move(copy));
    persistAndReport_();
}
void fxlSetUf1Layer_(const UserPluginMap* editing, bool on)
{
    if (on) {
        // SEED on enable so the UF1 keeps showing exactly what it
        // showed a second ago — the sequential layout simply becomes
        // editable. Enabling into a blank grid would trade a working
        // layout for an empty one (Frank 2026-08-08).
        uf8::user_plugins::enableUf1Layer(editing->match);
    } else {
        UserPluginMap copy = *editing;
        copy.uf1Mode = false;
        uf8::user_plugins::upsert(std::move(copy));
        persistAndReport_();
    }
}

// The header row put the editor on another map: an arm must not survive a map
// switch (v11).
void fxlDropListens_()
{
    g_listeningLinkIdx = -1;
    g_listeningUf8.clear();
    g_listeningUf1.clear();
}

// ---- CS-Switch / BC-Switch favourite slot (CS and BC maps only) --------------
// Assign this plug-in to one of the 8 favourite slots that the
// "Switch to CS N" / "CS Cycle" actions step through. One plug-in ↔ one
// slot: picking a slot already in use rewrites it to this plug-in and
// frees the slot this plug-in held. The plug-in name shows next to each
// taken slot. Frank 2026-06-20. `bc`: the Bus Comp's eight, the exact analog.
std::string fxlFavLabel_(bool bc)
{
    char label[48];
    snprintf(label, sizeof(label), "%s %s:", bc ? "BC" : "CS", reasixty_sp("Favourite", "Favorite"));
    return label;
}
int fxlFavSlot_(const UserPluginMap* editing, bool bc)
{
    return bc ? reasixty_bcFavSlotMatching(editing->match.c_str())
              : reasixty_csFavSlotMatching(editing->match.c_str());
}
std::string fxlFavPreview_(int curSlot)
{
    char preview[64];
    if (curSlot >= 0) snprintf(preview, sizeof(preview), "%d", curSlot + 1);
    else              snprintf(preview, sizeof(preview), "None");
    return preview;
}
std::string fxlFavOption_(bool bc, int i)
{
    std::string a, l;
    const bool taken = bc ? baseBcFav(i, a, l) : baseCsFav(i, a, l);
    char item[128];
    if (taken) {
        // Show the plug-in SHORT name, not the raw identity that
        // is stored as the favourite's label (Frank 2026-06-23).
        std::string disp = l;
        if (const auto* pb = uc1::lookupBindingsByKey(uf8::pluginKeyForName(a));
            pb && pb->shortName && *pb->shortName) {
            disp = pb->shortName;
        }
        snprintf(item, sizeof(item), "%d  —  %s", i + 1, disp.c_str());
    } else {
        snprintf(item, sizeof(item), "%d  —  (empty)", i + 1);
    }
    return item;
}
// `slot` -1: "None".
void fxlSetFavourite_(const UserPluginMap* editing, bool bc, int slot)
{
    const char* match = editing->match.c_str();
    if (slot < 0) {
        if (bc) favClearBcFavByName(match);
        else    favClearCsFavByName(match);
    } else if (bc) {
        favSetBcFav(slot, match, match);
    } else {
        favSetCsFav(slot, match, match);
    }
}

// UC1 / UF8 / UF1 mockup picker. Lifted to ExtState so the choice survives
// REAPER restart. 0 UC1, 1 UF8, 2 = UF1 (v11); -1 = not read yet.
int g_fxlMockup = -1;
void fxlSetMockup_(int m)
{
    g_fxlMockup = m;
    char v[2] = { char('0' + m), 0 };
    SetExtState("ReaSixty", "fxLearnMockup", v, true);
}
// The mockup shown for this map: the one picked, coerced to a surface the map
// actually has. Written as "if the current pick is unavailable, fall to the
// first available one" so adding UF1 didn't need a new case per combination.
int fxlMockupFor_(const UserPluginMap* editing)
{
    if (g_fxlMockup < 0) {
        const char* v = GetExtState("ReaSixty", "fxLearnMockup");
        g_fxlMockup = (v && *v == '1') ? 1 : (v && *v == '2') ? 2 : 0;   // 2 = UF1 (v11)
    }
    const bool hasUc1 = (editing->domain != uf8::Domain::None);
    const bool hasUf8 = editing->uf8Mode;
    const bool hasUf1 = editing->uf1Mode;          // v11
    auto haveMockup = [&](int m) {
        return (m == 0) ? hasUc1 : (m == 1) ? hasUf8 : hasUf1;
    };
    if (!haveMockup(g_fxlMockup)) {
        const int fallback = hasUc1 ? 0 : hasUf8 ? 1 : hasUf1 ? 2 : 0;
        if (g_fxlMockup != fallback) fxlSetMockup_(fallback);
    }
    return g_fxlMockup;
}

// `editing` again after the catalog changed under it (an upsert).
void fxlReresolve_(const UserPluginMap*& editing)
{
    for (const auto& m : user_plugins::get().maps) {
        if (m.match == g_editingMatch) { editing = &m; break; }
    }
}

// Every FX instance of the map's plug-in (`fxList`, for the instance list) and
// the one the editor reads from.
EditingFx fxlResolveInstance_(const UserPluginMap*& editing, std::vector<EditingFxInstance>& fxList)
{
    // Reset the FX-selector key when the editing map changes — the old
    // key (track:fx pair) means nothing for a different map.
    if (g_fxSelectorScope != editing->match) {
        g_fxSelectorKey.clear();
        g_fxSelectorScope = editing->match;
    }
    fxList = findEditingFxAll_(editing->match);
    const EditingFx fx = pickEditingFx_(fxList);

    // Auto-snapshot: when a live FX is available AND we don't have a
    // persisted param list yet, capture one now so the editor can keep
    // serving param names even after the FX is removed. Subsequent
    // sessions / projects without an instance still see the param list.
    if (fx.ok && editing->paramSnapshot.empty()) {
        snapshotParamsFor_(editing->match, fx);
        // upsert above invalidated `editing` — re-resolve so subsequent
        // code reads from the new (snapshotted) copy.
        fxlReresolve_(editing);
    }
    return fx;
}

// "Snapshot params": explicit re-capture.
void fxlSnapshotNow_(const UserPluginMap*& editing, const EditingFx& fx)
{
    snapshotParamsFor_(editing->match, fx);
    fxlReresolve_(editing);
}

// "AutoLearn…": the setup's answers as the map suggests them. Defaults from
// the shared plan — the page's tab is "none".
void fxlSeedAutoLearnSetup_(const UserPluginMap* editing)
{
    const AutoLearnPlan pl = autoLearnPlan_(editing, -1);
    g_autoLearnSetupPrimary =
        (editing->domain == uf8::Domain::ChannelStrip) ? 1 :
        (editing->domain == uf8::Domain::BusComp)      ? 2 : 3;
    g_autoLearnSetupVpots       = pl.vpotBanks;
    g_autoLearnSetupParamFaders = pl.paramFaders;
}

// A parameter as a line of a list: "[  12] Output Gain".
struct FxlParamChoice {
    int         param = -1;
    std::string label;
};

// ---- "GR meter" ---------------------------------------------------------------
// The list's closed text.
std::string fxlGrPreview_(const UserPluginMap* editing, const EditingFx& fx)
{
    const int curGrParam = editing->metering.grVst3Param;
    char grPreview[160];
    if (curGrParam < 0) {
        snprintf(grPreview, sizeof(grPreview),
                      "Host standard (GainReduction_dB)");
    } else {
        char pname[128] = {0};
        paramNameFor_(*editing, fx, curGrParam, pname, sizeof(pname));
        snprintf(grPreview, sizeof(grPreview),
                      "[%d] %s",
                      curGrParam,
                      pname[0] ? pname : "(param)");
    }
    return grPreview;
}
// The list's lines after "Host standard (GainReduction_dB)".
std::vector<FxlParamChoice> fxlGrParamRows_(const UserPluginMap* editing, const EditingFx& fx)
{
    std::vector<FxlParamChoice> rows;
    const int paramCount = paramCountFor_(*editing, fx);
    // Same rule as the parameter picker: REAPER's MIDI-learn
    // pseudo-params are not the plug-in's meter and never will be, so
    // they stay out of the list, and the thousand is a cap on ROWS
    // DRAWN rather than on the index (Frank 2026-09-16). Ask for the
    // FULL name list while we are at it: the cache is one static keyed
    // on the count, so two callers asking for different counts would
    // evict each other every frame.
    const int kMaxRows = 1024;
    const auto& grNames = paramNamesFor_(*editing, fx, paramCount);
    int grShown = 0;
    for (int p = 0; p < paramCount && grShown < kMaxRows; ++p) {
        const char* pname = (p < (int)grNames.size())
                          ? grNames[(size_t)p].c_str() : "";
        if (isReaperMidiParam_(pname)) continue;
        ++grShown;
        char rowLbl[200];
        snprintf(rowLbl, sizeof(rowLbl), "[%4d] %s", p, pname);
        rows.push_back({p, rowLbl});
    }
    return rows;
}
// Live readout — only meaningful when a live FX is present and
// a manual param is set. Helps verify the override is reading
// the expected value before the user closes the popup. "" = no line.
std::string fxlGrPopupLive_(const UserPluginMap* editing, const EditingFx& fx)
{
    const int curGrParam = editing->metering.grVst3Param;
    if (curGrParam >= 0 && fx.ok) {
        double mn = 0.0, mx = 0.0;
        const double raw = TrackFX_GetParam(
            fx.tr, fx.fxIdx, curGrParam, &mn, &mx);
        const double abs = (raw < 0.0) ? -raw : raw;
        char liveBuf[96];
        snprintf(liveBuf, sizeof(liveBuf),
                      "raw %+.2f  →  |abs| %.2f dB",
                      raw, abs);
        return liveBuf;
    }
    return {};
}

// ---- no instance in the project: the insert button ---------------------------------
// Pick target: first selected track, else first track in project, else master.
MediaTrack* fxlInsertTarget_(const char** labelOut)
{
    MediaTrack* target = GetSelectedTrack(nullptr, 0);
    const char* targetLabel = "selected track";
    if (!target) {
        target = GetTrack(nullptr, 0);
        targetLabel = "first track";
    }
    if (!target) {
        target = GetMasterTrack(nullptr);
        targetLabel = "master track";
    }
    *labelOut = targetLabel;
    return target;
}
void fxlInsertInstance_(const UserPluginMap* editing, MediaTrack* target)
{
    // TrackFX_AddByName matches partial / fuzzy. instantiate=-1
    // means "always add a new instance".
    // The factory name when known: the map's name is only a label now
    // and may carry a " (2)" suffix REAPER would not recognise.
    const std::string addNm = !editing->originalName.empty()
                            ? editing->originalName : editing->match;
    const int idx = TrackFX_AddByName(target, addNm.c_str(),
                                      /*recFX*/ false,
                                      /*instantiate*/ -1);
    if (idx >= 0) {
        // 3 = show floating window so the user can wiggle controls
        // and the GetLastTouchedFX poll picks them up.
        TrackFX_Show(target, idx, 3);
    } else {
        g_lastSaveError =
            "Insert failed — REAPER couldn't find a plug-in matching "
            "the match string. Edit the match in the master view to "
            "match an installed plug-in name.";
    }
}

// ---- the instance list ---------------------------------------------------------
// Its closed text: the active instance's label, the first one's on "Auto".
const char* fxlInstancePreview_(const std::vector<EditingFxInstance>& fxList)
{
    const char* preview = nullptr;
    for (const auto& e : fxList) {
        if (e.key == g_fxSelectorKey) { preview = e.label.c_str(); break; }
    }
    if (!preview) preview = fxList[0].label.c_str();
    return preview;
}
void fxlPickInstance_(const EditingFxInstance& e)
{
    g_fxSelectorKey = e.key;
    // Point the SURFACE here too, not just the editor. Picking an
    // instance and having the UF1 keep showing a different plug-in
    // is the bug Frank hit; it also silently broke hardware paging,
    // which is gated on the device showing the edited map.
    reasixty_pointSurfaceAtFx(e.tr, e.fxIdx);
}

// ---- AutoLearn ----------------------------------------------------------------
// ⇨ RUN: builds the proposals (g_autoLearnSlots, g_autoLearnUf8,
// g_autoLearnUf8Strips) from the Setup's three answers. The Setup's button,
// "Create + AutoLearn" and the web window's all call this; showing the Preview
// afterwards is the caller's.
void fxlBuildAutoLearn_(const UserPluginMap*& editing, const EditingFx& fx)
{
    // Apply domain switch via the same cache-swap logic
    // applyPrimary uses. UF8-only forces uf8Mode=true; CS/BC
    // turning on UF8 layers also sets uf8Mode=true so the runtime
    // accepts the strip bindings.
    const uf8::Domain newDom =
        (g_autoLearnSetupPrimary == 1) ? uf8::Domain::ChannelStrip
      : (g_autoLearnSetupPrimary == 2) ? uf8::Domain::BusComp
      :                                   uf8::Domain::None;
    // ⛔ BY VALUE. autoLearnSource_ can hand back a reference into the
    // map's own paramSnapshot, and the upsert below moves the catalog
    // out from under it. One source for both panels, same function the
    // Learn-HUD calls.
    std::vector<uf8::UserParamInfo> alSrcStore;
    const std::vector<uf8::UserParamInfo> alSrc =
        autoLearnSource_(editing, fx, alSrcStore);
    // ⛔ THE CH<N> PASS IS NOT A QUESTION. On a channel matrix it IS
    // the layout, on anything else it comes back empty, so it used to be
    // a checkbox that could not even come up ticked: the plan field
    // seeding it was never assigned. Half of Frank's Delta 16 (the
    // faders and Cut/Solo/Sel; the V-Pot pass carries the other half)
    // stayed unmapped here while the HUD proposed it. Through the shared
    // plan, so the HUD's tab rule and the page's "no tabs here" are one
    // decision in one place. Built before the domain switch because
    // whether it found anything decides whether the map needs a UF8
    // layer at all.
    g_autoLearnUf8Strips = autoLearnPlan_(editing, -1).chStrips
        ? uf8::autolearn::suggestUf8Strips(alSrc, /* faderBankCount */ 2)
        : std::vector<uf8::autolearn::Uf8StripSuggestion>{};
    // ⛔ RUN MAY NOT GIVE THE MAP A SURFACE LAYER. It used to turn
    // uf8Mode on whenever a UF8 pass was merely GOING TO BE OFFERED —
    // and "Map all params to UF8 Faders" is seeded ON for any map
    // without a UF8 layer, so pressing Run on a channel strip gave it
    // one before a single proposal was on screen, and Cancel did not
    // take it back. Frank's FG-S is a CS map he learned by hand and it
    // kept turning up on the UF8 (2026-09-16). A proposal is not an
    // acceptance: the layer now goes on where it is earned, in Apply,
    // when a UF8 row is actually accepted. Here only "UF8 only" forces
    // it, because that mode is meaningless without it.
    const bool wantUf8 = (newDom == uf8::Domain::None)
                      || editing->uf8Mode;
    if (editing->domain != newDom || editing->uf8Mode != wantUf8) {
        UserPluginMap copy = *editing;
        // Stash outgoing slots.
        if (copy.domain == uf8::Domain::ChannelStrip)
            copy.csSlotCache = copy.slots;
        else if (copy.domain == uf8::Domain::BusComp)
            copy.bcSlotCache = copy.slots;
        // Restore incoming slots from cache.
        if (newDom == uf8::Domain::ChannelStrip)
            copy.slots = copy.csSlotCache;
        else if (newDom == uf8::Domain::BusComp)
            copy.slots = copy.bcSlotCache;
        else
            copy.slots.clear();
        copy.domain  = newDom;
        copy.uf8Mode = (newDom == uf8::Domain::None) ? true : wantUf8;
        uf8::user_plugins::upsert(std::move(copy));
        persistAndReport_();
        // Re-resolve editing pointer for the just-upserted copy.
        for (const auto& m : user_plugins::get().maps) {
            if (m.match == g_editingMatch) { editing = &m; break; }
        }
    }
    // Now build the suggestion vectors against the (possibly new)
    // domain. UC1 slots only when the new domain isn't UF8-only.
    // For UC1: expand the engine's hit-list into ONE row per
    // topology slot so the preview shows every editable slot,
    // not only the ones AutoLearn matched (Frank 2026-05-24:
    // "die gehen wir ja eh alle durch, immer alle anzeigen").
    // Each row carries:
    //   - engine vst3Param/paramName/conf when matched, else
    //     vst3Param=-1, conf<0 (rendered as "—" / unmapped)
    //   - existing customLabel from editing->slots if present
    if (newDom != uf8::Domain::None) {
        auto engineHits = uf8::autolearn::suggestSlots(alSrc, newDom);
        std::unordered_map<int, const uf8::autolearn::Suggestion*>
            hitByLink;
        for (const auto& h : engineHits)
            hitByLink[h.linkIdx] = &h;
        // Also index existing user-map bindings + customLabels
        // so rows pre-populate with the current catalog state.
        std::unordered_map<int, const uf8::UserLinkSlot*>
            existingByLink;
        for (const auto& us : editing->slots)
            existingByLink[us.linkIdx] = &us;
        // Param-name lookup table for fallback when an existing
        // binding's vst3Param isn't in the engine hit set.
        std::unordered_map<int, std::string> paramNameByIdx;
        for (const auto& pi : editing->paramSnapshot)
            paramNameByIdx[pi.vst3Param] = pi.name;
        g_autoLearnSlots.clear();
        if (const uf8::PluginMap* topo = canonicalTopology_(newDom)) {
            for (const auto& slot : topo->slots) {
                if (!slot.name) continue;
                // SSL 360 Link "Quick Access" slots (QuickAccess1..6)
                // are wrapper-only params with no UF8/UC1 hardware
                // control — drop them from the suggestion list so they
                // don't show as dead, un-mappable rows. Frank
                // 2026-06-02.
                if (slot.id &&
                    std::strncmp(slot.id, "QuickAccess", 11) == 0)
                    continue;
                uf8::autolearn::Suggestion row{};
                row.linkIdx  = slot.linkIdx;
                row.slotName = slot.name;
                // Priority: engine hit > existing binding > empty
                auto it = hitByLink.find(slot.linkIdx);
                auto eit = existingByLink.find(slot.linkIdx);
                if (it != hitByLink.end()) {
                    row.vst3Param  = it->second->vst3Param;
                    row.paramName  = it->second->paramName;
                    row.confidence = it->second->confidence;
                    row.accepted   = true;
                } else if (eit != existingByLink.end() &&
                           eit->second->vst3Param >= 0) {
                    row.vst3Param  = eit->second->vst3Param;
                    auto pn = paramNameByIdx.find(row.vst3Param);
                    row.paramName  = (pn != paramNameByIdx.end())
                        ? pn->second : std::string();
                    row.confidence = -1.0f;  // existing, not AL
                    row.accepted   = true;
                } else {
                    row.vst3Param  = -1;
                    row.confidence = -1.0f;
                    row.accepted   = false;
                }
                if (eit != existingByLink.end())
                    row.customLabel = eit->second->customLabel;
                g_autoLearnSlots.push_back(std::move(row));
            }
        } else {
            g_autoLearnSlots = std::move(engineHits);
        }
    } else {
        g_autoLearnSlots.clear();
    }
    if (g_autoLearnSetupVpots) {
        g_autoLearnUf8 = uf8::autolearn::suggestUf8Banks(
            alSrc, /* faderBankCount */ 1);
    } else {
        g_autoLearnUf8.clear();
    }
    // Generic params → faders. Appended to the same strip list so
    // it shares the preview table + apply path. Skip any fader
    // strip the CH<N> pass (above) already claimed so the two
    // don't fight over the same physical fader.
    if (g_autoLearnSetupParamFaders) {
        using StKind = uf8::autolearn::Uf8StripSuggestion::Kind;
        // ⛔ AND NOT A PARAM THE UC1 PASS IS ALREADY PROPOSING. The two
        // passes read the same param list and never compared notes, so
        // running with a CS primary offered the same parameter twice —
        // once on a UC1 slot, once on a fader — and accepting the preview
        // wholesale bound it in both places. The fader pass already skips
        // a fader the CH<N> pass claimed; this is that same courtesy one
        // level up, on the param instead of the physical control.
        std::set<int> uc1Params;
        for (const auto& r : g_autoLearnSlots)
            if (r.vst3Param >= 0) uc1Params.insert(r.vst3Param);
        bool takenFader[2][8] = {};   // [faderBank][strip]
        for (const auto& s : g_autoLearnUf8Strips)
            if (s.kind == StKind::Fader &&
                s.faderBank >= 0 && s.faderBank < 2 &&
                s.strip >= 0 && s.strip < 8)
                takenFader[s.faderBank][s.strip] = true;
        auto pf = uf8::autolearn::suggestUf8ParamFaders(
            alSrc, /* faderBankCount */ 2);
        for (auto& s : pf) {
            if (s.faderBank >= 0 && s.faderBank < 2 &&
                s.strip >= 0 && s.strip < 8 &&
                takenFader[s.faderBank][s.strip]) continue;
            if (s.vst3Param >= 0 && uc1Params.count(s.vst3Param)) continue;
            g_autoLearnUf8Strips.push_back(std::move(s));
        }
    }
}

// The Preview's heading names the map's kind.
const char* fxlAutoLearnDomain_(const UserPluginMap* editing)
{
    return (editing->domain == uf8::Domain::ChannelStrip) ? "Channel Strip" :
           (editing->domain == uf8::Domain::BusComp)      ? "Bus Comp"      :
                                                             "UF8-only";
}

// A row's key in g_alListenRow: the slot rows' is their place in the table,
// the other two tables' are set apart from it.
inline int fxlAlRowKey_(int kind, int i)
{
    return kind == kAlTblStrip ? 1000 + i : kind == kAlTblVpot ? 2000 + i : i;
}
bool fxlAlListening_(int kind, int rowKey)
{
    return g_alListenRow == rowKey && g_alListenKind == kind;
}
// A row's "Learn": arms a per-row wiggle capture (fxlAutoLearnListenPoll_), or
// takes the arm back.
void fxlAlToggleLearn_(int kind, int rowKey)
{
    if (fxlAlListening_(kind, rowKey)) {
        g_alListenRow = -1;       // toggle off
        return;
    }
    g_alListenRow  = rowKey;
    g_alListenKind = kind;
    // Baseline the current touch so a stale
    // prior wiggle doesn't bind instantly.
    int t = -1, f = -1, p = -1;
    if (GetLastTouchedFX(&t, &f, &p)) {
        g_alPrevTr = t; g_alPrevFx = f; g_alPrevParam = p;
    } else {
        g_alPrevTr = -1; g_alPrevFx = -1; g_alPrevParam = -1;
    }
}

// Per-row wiggle learn. While a row's "Learn" button is armed
// (g_alListenRow), poll GetLastTouchedFX for a fresh touch on an
// FX matching this map and bind the moved param into the PREVIEW
// row. Once per pass while the Preview is shown.
void fxlAutoLearnListenPoll_(const UserPluginMap* editing)
{
    if (g_alListenRow >= 0) {
        // Resolve the armed row's bindable fields in whichever preview
        // table it lives in — all three row types share vst3Param /
        // paramName / confidence / accepted.
        int*         rowParam = nullptr;
        std::string* rowName  = nullptr;
        float*       rowConf  = nullptr;
        bool*        rowAcc   = nullptr;
        auto pick = [&](auto& vec) {
            if (g_alListenRow < static_cast<int>(vec.size())) {
                auto& r = vec[g_alListenRow];
                rowParam = &r.vst3Param; rowName = &r.paramName;
                rowConf  = &r.confidence; rowAcc = &r.accepted;
            }
        };
        if (g_alListenKind == kAlTblStrip)      pick(g_autoLearnUf8Strips);
        else if (g_alListenKind == kAlTblVpot)  pick(g_autoLearnUf8);
        else                                    pick(g_autoLearnSlots);

        if (!rowParam) {
            g_alListenRow = -1;
        } else {
            int t = -1, f = -1, p = -1;
            if (GetLastTouchedFX(&t, &f, &p)) {
                const bool changed = (t != g_alPrevTr || f != g_alPrevFx
                                   || p != g_alPrevParam);
                if (changed) {
                    MediaTrack* tr = (t == 0) ? GetMasterTrack(nullptr)
                                   : (t > 0)  ? GetTrack(nullptr, t - 1)
                                              : nullptr;
                    char fxName[256] = {};
                    if (tr && uf8::fxIdentityName(tr, f, fxName, sizeof(fxName))
                        && fxIsMapNamed_(tr, f, editing->match))
                    {
                        *rowParam = p;
                        rowName->clear();
                        for (const auto& pi : editing->paramSnapshot)
                            if (pi.vst3Param == p) { *rowName = pi.name; break; }
                        if (rowName->empty()) {
                            char pn[128] = {};
                            if (TrackFX_GetParamName(tr, f, p, pn, sizeof(pn)))
                                *rowName = pn;
                        }
                        *rowConf = -1.0f;  // user
                        *rowAcc  = true;
                        g_alListenRow = -1;   // captured — disarm
                    }
                    g_alPrevTr = t; g_alPrevFx = f; g_alPrevParam = p;
                }
            }
        }
    } else {
        g_alListenRow = -1;
    }
}

// A row's parameter list after "(unmapped)": the snapshot's parameters that
// `filter` leaves. The pointers are into the map: good until the catalog changes.
struct FxlAlParamRow {
    const UserParamInfo* pi = nullptr;
    std::string          label;   // "[  12] Output Gain"
};
std::vector<FxlAlParamRow> fxlAlParamRows_(const UserPluginMap* editing, const char* filter)
{
    std::vector<FxlAlParamRow> rows;
    const auto fltToks = searchTokensLower_(filter);
    for (const auto& pi : editing->paramSnapshot) {
        if (!searchAllTokensCI_(fltToks, pi.name)) continue;
        char lbl[300];
        snprintf(lbl, sizeof(lbl), "[%4d] %s", pi.vst3Param, pi.name.c_str());
        rows.push_back({&pi, lbl});
    }
    return rows;
}
// The closed text of a row's parameter list.
const char* fxlAlParamPreview_(int vst3Param, const std::string& paramName)
{
    return (vst3Param < 0) ? "(unmapped)" : paramName.c_str();
}
// A pick in a row's parameter list writes the row's fields. `pi` null:
// "(unmapped)", which clears the row. A manual pick flips confidence to "User"
// and auto-accepts: picking a param implicitly opts the row in.
void fxlAlPickParam_(int& vst3Param, std::string& paramName, float& confidence, bool& accepted,
                     const UserParamInfo* pi)
{
    if (!pi) {
        vst3Param = -1; paramName.clear();
        confidence = -1.0f; accepted = false;
        return;
    }
    if (vst3Param != pi->vst3Param) {
        vst3Param = pi->vst3Param; paramName = pi->name;
        confidence = -1.0f; accepted = true;
    }
}

// Conf — original AutoLearn strength, OR "User" when the row is the user's
// own pick. Hands back the colour the ImGui pane writes it in.
int fxlAlConf_(float confidence, char* buf, size_t size)
{
    if (confidence < 0.0f) {
        snprintf(buf, size, "User");
        return static_cast<int>(0xC0C0FFFFu);
    }
    snprintf(buf, size, "%.0f%%", static_cast<double>(confidence) * 100.0);
    if (confidence >= 0.9f) return static_cast<int>(0x80FF80FFu);
    if (confidence >= 0.7f) return static_cast<int>(0xFFFF80FFu);
    return static_cast<int>(0xFF8080FFu);
}

// Param duplicates among the accepted slot rows — two SSL slots both bound to
// the same VST3 param, almost always unintended. Unmapped rows
// (vst3Param < 0) are skipped so the count isn't inflated by every empty row.
std::unordered_map<int, int> fxlAlParamHits_()
{
    std::unordered_map<int, int> paramHits;
    for (const auto& s : g_autoLearnSlots) {
        if (!s.accepted) continue;
        if (s.vst3Param >= 0) ++paramHits[s.vst3Param];
    }
    return paramHits;
}
int fxlAlConflicts_(const std::unordered_map<int, int>& paramHits)
{
    int paramConflicts = 0;
    for (const auto& [_, n] : paramHits)
        if (n > 1) ++paramConflicts;
    return paramConflicts;
}
bool fxlAlRowConflict_(const uf8::autolearn::Suggestion& s, std::unordered_map<int, int>& paramHits)
{
    return s.accepted &&
        s.vst3Param >= 0 &&
        paramHits[s.vst3Param] > 1;
}

// A slot row's custom display label (ends up on the scribble strip).
constexpr size_t kFxlSlotLabelMax = 12;
void fxlAlSetSlotLabel_(uf8::autolearn::Suggestion& s, const char* text)
{
    s.customLabel = text;
    if (s.customLabel.size() > kFxlSlotLabelMax)
        s.customLabel.resize(kFxlSlotLabelMax);
}

// Where a UF8 proposal goes, as the Preview's "Position" column names it.
std::string fxlAlStripPos_(const uf8::autolearn::Uf8StripSuggestion& s)
{
    using Kind = uf8::autolearn::Uf8StripSuggestion::Kind;
    auto kindStr = [](Kind k) {
        switch (k) {
            case Kind::Fader: return "Fader";
            case Kind::Cut:   return "Mute";
            case Kind::Solo:  return "Solo";
            case Kind::Sel:   return "Sel";
        }
        return "?";
    };
    char posBuf[64];
    snprintf(posBuf, sizeof(posBuf),
        "Bank %d - %s %d",
        s.faderBank + 1, kindStr(s.kind), s.strip + 1);
    return posBuf;
}
// "Bank N - V-Pot M" using V-Pot bank (Top-Soft-Key 1..8) for `Bank` and strip
// (1..8) for the V-Pot index. Fader-bank prefix only appears when AutoLearn
// populated bank B (≥9-control plug-ins); for normal 1-fader-bank maps the
// prefix stays hidden — Frank 2026-05-24.
std::string fxlAlVpotPos_(const uf8::autolearn::Uf8Suggestion& u)
{
    char posBuf[64];
    if (u.faderBank > 0) {
        snprintf(posBuf, sizeof(posBuf),
            "FB %c · Bank %d - V-Pot %d",
            (char)('A' + u.faderBank),
            u.vpotBank + 1, u.strip + 1);
    } else {
        snprintf(posBuf, sizeof(posBuf),
            "Bank %d - V-Pot %d",
            u.vpotBank + 1, u.strip + 1);
    }
    return posBuf;
}

// "Apply": the accepted rows go into the map. `editing` is the new copy after.
void fxlApplyAutoLearn_(const UserPluginMap*& editing)
{
    // Write accepted UC1 slot suggestions into the map.
    UserPluginMap copy = *editing;
    for (const auto& s : g_autoLearnSlots) {
        // Skip empty / unchecked rows. customLabel-only edits
        // without a param binding have nothing to anchor to on
        // the scribble strip, so we drop them too.
        if (!s.accepted || s.vst3Param < 0) continue;
        // ⛔ UPDATE THE SLOT, DO NOT REPLACE IT. A UserLinkSlot carries
        // `modLayers` (Option / Control / Ctrl+Opt) and `pushSteps`
        // besides its Normal binding. The old code erased the whole slot
        // and pushed a fresh, value-initialised one — so accepting a
        // suggestion for a control you had hand-tuned on a modifier
        // layer silently threw that layer away, and nothing said so
        // (Frank 2026-09-03). AutoLearn only ever proposes for the
        // NORMAL layer, so that is the only thing it is entitled to
        // write. Touch the three base fields and leave the rest of the
        // slot exactly as the user built it.
        auto it = std::find_if(copy.slots.begin(), copy.slots.end(),
            [&](const UserLinkSlot& us) { return us.linkIdx == s.linkIdx; });
        if (it == copy.slots.end()) {
            uf8::UserLinkSlot ns{};
            ns.linkIdx = s.linkIdx;
            copy.slots.push_back(std::move(ns));
            it = copy.slots.end() - 1;
        }
        it->vst3Param   = s.vst3Param;
        it->inverted    = false;
        it->customLabel = s.customLabel;
    }
    // Write accepted UF8 V-Pot bank suggestions.
    for (const auto& u : g_autoLearnUf8) {
        if (!u.accepted) continue;
        const int fb = std::clamp(u.faderBank, 0,
            uf8::kUserUf8FaderBankCount - 1);
        const int vb = std::clamp(u.vpotBank, 0,
            uf8::kUserUf8VpotBankCount - 1);
        const int st = std::clamp(u.strip, 0, 7);
        applyAutoLearnVpotSlot_(copy, fb, vb, st, u.vst3Param);
    }
    // Write accepted UF8 strip-control suggestions.
    using StKind = uf8::autolearn::Uf8StripSuggestion::Kind;
    for (const auto& s : g_autoLearnUf8Strips) {
        if (!s.accepted) continue;
        const int fb = std::clamp(s.faderBank, 0,
            uf8::kUserUf8FaderBankCount - 1);
        const int st = std::clamp(s.strip, 0, 7);
        auto& sb = copy.uf8.strips[fb][st];
        switch (s.kind) {
            case StKind::Fader:
                applyAutoLearnFaderSlot_(copy, fb, st, s.vst3Param);
                break;
            case StKind::Cut:  sb.cutVst3Param  = s.vst3Param; break;
            case StKind::Solo: sb.soloVst3Param = s.vst3Param; break;
            case StKind::Sel:  sb.selVst3Param  = s.vst3Param; break;
        }
    }
    // The UF8 layer is earned HERE, by an accepted UF8 row — not by
    // the Setup dialog offering one (see the note on wantUf8 in Run).
    for (const auto& u : g_autoLearnUf8)
        if (u.accepted) { copy.uf8Mode = true; break; }
    if (!copy.uf8Mode)
        for (const auto& sg : g_autoLearnUf8Strips)
            if (sg.accepted) { copy.uf8Mode = true; break; }
    uf8::user_plugins::upsert(std::move(copy));
    persistAndReport_();
    // Re-resolve editing pointer after upsert.
    for (const auto& m : user_plugins::get().maps) {
        if (m.match == g_editingMatch) { editing = &m; break; }
    }

}
// "All" / "None".
void fxlAlAcceptAll_(bool on)
{
    for (auto& s : g_autoLearnSlots) s.accepted = on;
    for (auto& u : g_autoLearnUf8) u.accepted = on;
    for (auto& s : g_autoLearnUf8Strips) s.accepted = on;
}

// ---- "GR Cal" / "VU Cal" ----------------------------------------------------------
// Which of the two tables the map has, and its arrays: 0 = the BC VU motor (6
// points), 1 = the DYN GR LEDs and the UF8 GR row (5 points).
struct FxlGrCalTable {
    bool          isBc  = false;
    int           which = 1;
    const double* bp    = nullptr;   // the ticks, in dB
    int           n     = 0;
    const double* cur   = nullptr;   // the stored offsets
    const double* raw   = nullptr;   // the captured readings, < 0 = none
};
FxlGrCalTable fxlGrCalTable_(const UserPluginMap* editing)
{
    FxlGrCalTable t;
    t.isBc  = (editing->domain == uf8::Domain::BusComp);
    t.which = t.isBc ? 0 : 1;
    t.bp    = t.isBc ? uf8::kBcVuBpDb  : uf8::kLedsBpDb;
    t.n     = t.isBc ? uf8::kBcVuBpCount : uf8::kLedsBpCount;
    t.cur   = t.isBc ? editing->metering.grBcVuCalDb
                     : editing->metering.grLedsCalDb;
    t.raw   = t.isBc ? editing->metering.grBcVuRawDb
                     : editing->metering.grLedsRawDb;
    return t;
}

// Live reading, smoothed, for the capture buttons. The value
// the plug-in reports is the INSTANTANEOUS one (the PreSonus
// interface says the host must not add ballistics), so a single
// sample at the moment of the click is noise. A short running mean
// over the passes the pane makes anyway costs nothing and
// makes the captured point repeatable. -1 = nothing to read.
double      g_grSmooth = -1.0;
std::string g_grSmoothMatch;
void fxlGrSmoothTick_(const UserPluginMap* editing, const EditingFx& fx)
{
    double& s_grSmooth = g_grSmooth;
    std::string& s_grSmoothMatch = g_grSmoothMatch;
    double liveRaw = -1.0;
    {
        bool  haveRaw = false;
        double rawDb  = 0.0;
        const int grParam = editing->metering.grVst3Param;
        if (fx.ok && grParam >= 0) {
            char fbuf[64] = {0};
            if (TrackFX_GetFormattedParamValue(fx.tr, fx.fxIdx, grParam,
                                               fbuf, sizeof(fbuf))
                && fbuf[0]) rawDb = std::atof(fbuf);
            else {
                double mn = 0.0, mx = 0.0;
                rawDb = TrackFX_GetParam(fx.tr, fx.fxIdx, grParam, &mn, &mx);
            }
            haveRaw = true;
        } else if (fx.ok) {
            char buf[64] = {0};
            if (TrackFX_GetNamedConfigParm(fx.tr, fx.fxIdx,
                    "GainReduction_dB", buf, sizeof(buf))) {
                rawDb = std::atof(buf);
                haveRaw = true;
            }
        }
        if (haveRaw) {
            const double shifted = rawDb + editing->metering.grOffsetDb;
            liveRaw = (shifted < 0) ? -shifted : shifted;
            // Restart the mean when the edited map changes, or the
            // first capture on a new plug-in inherits the old one's.
            if (s_grSmoothMatch != g_editingMatch || s_grSmooth < 0.0) {
                s_grSmoothMatch = g_editingMatch;
                s_grSmooth = liveRaw;
            } else {
                s_grSmooth += (liveRaw - s_grSmooth) * 0.15;
            }
        } else {
            s_grSmooth = -1.0;
        }
    }
    (void)liveRaw;
}

std::string fxlGrCalHead_(double bpDb)
{
    char hdrLbl[32];
    snprintf(hdrLbl, sizeof(hdrLbl), "%g dB", bpDb);
    return hdrLbl;
}
// What "Set" says while the pointer rests on it.
std::string fxlGrCalSetTip_(double bpDb, double smooth)
{
    char tip[240];
    snprintf(tip, sizeof(tip),
        "Press while the plug-in's own meter shows "
        "%g dB.\nIt is reporting %.2f dB right now.",
        bpDb, smooth);
    return tip;
}
// Where the column sits, measured here or following another column.
std::string fxlGrCalAt_(double effBp)
{
    char stateTxt[48];
    snprintf(stateTxt, sizeof(stateTxt), "at %.2f", effBp);
    return stateTxt;
}

// Live readout — what we read from the plug-in and what the
// renderer is handed. `isReading`: the line shows numbers.
//
// ⛔ IT HAS TO BE THE SAME ARITHMETIC AS THE DEVICE, or it is worse
// than no readout: the user calibrates against it. It claimed to be
// "the same path as UC1Surface::readGr" and was not — it skipped
// grOffsetDb, skipped a learned GR parameter (always reading the
// host extension), and skipped the device-level UC1 calibration
// that rides on top. So the Offset slider moved and this line did
// not, which reads as a dead control (Frank 2026-09-09). Mirrors
// readGr step for step now: source, +offset, |abs|, per-plug-in
// cal, then the device table.
std::string fxlGrCalLive_(const UserPluginMap* editing, const EditingFx& fx, bool* isReading)
{
    *isReading = false;
    const FxlGrCalTable tb = fxlGrCalTable_(editing);
    const bool    isBc   = tb.isBc;
    const double* bp     = tb.bp;
    const int     nCal   = tb.n;
    const double* curArr = tb.cur;
    if (fx.ok) {
        bool  haveRaw = false;
        double rawDb  = 0.0;
        const int grParam = editing->metering.grVst3Param;
        if (grParam >= 0) {
            char fbuf[64] = {0};
            if (TrackFX_GetFormattedParamValue(fx.tr, fx.fxIdx, grParam,
                                               fbuf, sizeof(fbuf))
                && fbuf[0]) {
                rawDb = std::atof(fbuf);
            } else {
                double mn = 0.0, mx = 0.0;
                rawDb = TrackFX_GetParam(fx.tr, fx.fxIdx, grParam, &mn, &mx);
            }
            haveRaw = true;
        } else {
            char buf[64] = {0};
            if (TrackFX_GetNamedConfigParm(fx.tr, fx.fxIdx,
                    "GainReduction_dB", buf, sizeof(buf))) {
                rawDb = std::atof(buf);
                haveRaw = true;
            }
        }
        if (haveRaw) {
            const double offDb = editing->metering.grOffsetDb;
            const double shifted = rawDb + offDb;
            const double absV  = (shifted < 0) ? -shifted : shifted;
            // Resolved exactly as the device cache resolves it, both
            // halves together — the whole point of this line is that it
            // agrees with the hardware.
            double effBp[6], effOff[6];
            uf8::grResolveCalibration(
                bp,
                isBc ? editing->metering.grBcVuRawDb
                     : editing->metering.grLedsRawDb,
                curArr, nCal, effBp, effOff);
            const double calV  = uf8::applyGrCalibration(
                absV, effBp, effOff, nCal);
            // The device table applies to the BC needle only; the LED /
            // UF8-row scale has its own, on the other section.
            double devCal[6];
            const int devSec = isBc ? 0 : 1;
            for (int i = 0; i < nCal; ++i)
                devCal[i] = reasixty_uc1CalEffective(devSec, i);
            const double outV = uf8::applyGrCalibration(
                calV, bp, devCal, nCal);   // device table is at the ticks
            char liveBuf[240];
            snprintf(liveBuf, sizeof(liveBuf),
                "Live:  plug-in %+.2f  %s|abs| %.2f  ->  map cal %.2f  "
                "->  on-device %.2f dB",
                rawDb,
                (offDb != 0.0) ? "-> offset " : "-> ",
                absV, calV, outV);
            *isReading = true;
            return liveBuf;
        } else {
            // ⛔ NAME THE INSTANCE WE ASKED. "Doesn't expose the host
            // extension" is a claim about the PLUG-IN, and we are in no
            // position to make it: the editor reads whichever instance
            // the selector points at, which is the FIRST match on the
            // master or any track, not necessarily the one whose window
            // is open. Frank 2026-09-09 had REAPER's own meter showing
            // gain reduction in yellow while this line said the plug-in
            // had none, and the message gave him nothing to go on.
            char where[256] = {};
            const int trNo = static_cast<int>(
                GetMediaTrackInfo_Value(fx.tr, "IP_TRACKNUMBER"));
            if (trNo > 0) {
                char trName[128] = {};
                GetTrackName(fx.tr, trName, sizeof(trName));
                if (trName[0])
                    snprintf(where, sizeof(where), "Track %d '%s'",
                             trNo, trName);
                else
                    snprintf(where, sizeof(where), "Track %d", trNo);
            } else {
                snprintf(where, sizeof(where), "Master");
            }
            char fxName[512] = {};
            uf8::fxIdentityName(fx.tr, fx.fxIdx, fxName, sizeof(fxName));
            if (const std::string rn = reasixty_fxUserRename(fx.tr, fx.fxIdx); !rn.empty())
                snprintf(fxName, sizeof(fxName), "%s", rn.c_str());
            // An OFFLINE or bypassed FX has no live instance to ask, so
            // the host extension answers nothing — indistinguishable
            // from "this plug-in cannot do GR" unless we say so.
            const char* state =
                TrackFX_GetOffline(fx.tr, fx.fxIdx)  ? " It is OFFLINE."
              : !TrackFX_GetEnabled(fx.tr, fx.fxIdx) ? " It is bypassed."
              :                                        "";
            char msg[1000];
            snprintf(msg, sizeof(msg),
                "Live: no GR reading from %s / FX %d  '%s'.%s "
                "That instance answers no GainReduction_dB; if the one "
                "you are watching is elsewhere, pick it in the instance "
                "selector above.",
                where, fx.fxIdx + 1, fxName, state);
            return msg;
        }
    }
    return "Live: insert a matching plug-in to see the reading.";
}

// ---- the parameter list ---------------------------------------------------------
// The state line over the list: what listens, or how to start. `lit`: a UC1
// or UF8 control listens.
std::string fxlListenHint_(const PluginMap* topo, bool* lit)
{
    *lit = false;
    char hint[256];
    if (g_listeningLinkIdx >= 0 && topo) {
        const LinkSlot* listenSlot =
            findSlotByLinkIdx(*topo, g_listeningLinkIdx);
        snprintf(hint, sizeof(hint),
            "Listening for: %s\n"
            "  - click a parameter below, OR\n"
            "  - wiggle the control in the plug-in window",
            listenSlot ? listenSlot->name : "(slot)");
        *lit = true;
        return hint;
    } else if (g_listeningUf8.active()) {
        const char* kindLbl = "?";
        switch (g_listeningUf8.kind) {
            case 0 /*Fader*/:      kindLbl = "Fader";      break;
            case 1 /*VPot*/:       kindLbl = "V-Pot";      break;
            case 3 /*SoloBtn*/:    kindLbl = "Solo";       break;
            case 4 /*CutBtn*/:     kindLbl = "Cut";        break;
            case 5 /*SelBtn*/:     kindLbl = "Sel";        break;
            default: break;
        }
        snprintf(hint, sizeof(hint),
            "Listening for UF8 %s strip %d\n"
            "  - click a parameter below, OR\n"
            "  - wiggle the control in the plug-in window",
            kindLbl, g_listeningUf8.strip + 1);
        *lit = true;
        return hint;
    }
    return "Drag a param onto a slot, or click a slot to start "
           "listening.";
}

// A reverse-map: vst3Param -> human-readable label of
// where it's already bound. Covers BOTH the SSL 360 Link
// slots (UC1 mockup) AND the UF8 strip-mode bindings (banks
// + per-strip Fader / Solo / Cut / Sel). Already-bound
// params render as Disabled in the list (Frank 2026-05-09:
// greys-out so the user sees what's free to grab) and the
// suffix tells them where it's currently mapped. `mockup`: the surface shown.
std::unordered_map<int, std::string> fxlParamUsedBy_(const UserPluginMap* editing, const PluginMap* topo, int mockup)
{
    std::unordered_map<int, std::string> usedBy;
    auto noteUse_ = [&](int vp, std::string lbl) {
        if (vp < 0) return;
        auto it = usedBy.find(vp);
        if (it == usedBy.end()) {
            usedBy.emplace(vp, std::move(lbl));
        } else {
            // Multi-bound param: keep first label, append "+" so
            // the user knows there's more than one binding.
            if (it->second.find('+') == std::string::npos)
                it->second += " (+)";
        }
    };
    // In the UF1 view the list must describe the UF1, not the UC1: it
    // showed (and DISABLED) every param bound on the UC1 while the user
    // was mapping the UF1, which both named the wrong device and blocked
    // params that are free on this surface. The HUD's UF1 list already
    // marks only UF1 bindings — match it (Frank 2026-08-09).
    if (mockup == 2) {
        auto noteUf1_ = [&](const std::vector<uf8::UserUf1Slot>& v,
                            const char* what) {
            for (const auto& sl : v) {
                if (sl.vst3Param < 0 || sl.pos < 0) continue;
                char buf[64];
                snprintf(buf, sizeof(buf), "UF1 %s p%d.%d", what,
                         sl.pos / uf8::kUserUf1PerPage + 1,
                         sl.pos % uf8::kUserUf1PerPage + 1);
                noteUse_(sl.vst3Param, buf);
            }
        };
        noteUf1_(editing->uf1.vpots,    "V-Pot");
        noteUf1_(editing->uf1.softKeys, "Soft-key");
    } else {
    // Slot list is empty for UF8-only maps (no schematic).
    if (topo) {
        for (const auto& slt : editing->slots) {
            const LinkSlot* bs = findSlotByLinkIdx(*topo, slt.linkIdx);
            noteUse_(slt.vst3Param,
                     bs && bs->name ? bs->name : "(slot)");
        }
    }
    // ⇨ EIN FORMAT FÜR BEIDE LISTEN. Diese Spalte und die des Learn-HUD
    // beantworten dieselbe Frage, also lesen sie sich gleich:
    // "V-Pot fb.bank.strip", "Fader fb.strip" (hudBuildUsedBy_,
    // SettingsScreen.cpp:14028). Vorher stand hier "UF8 Fader fb 1 str 1"
    // und im HUD "Fader 1.1" — zwei Schreibweisen für eine Sache, an zwei
    // Fenstern desselben Features (Frank 2026-09-04: "KONSISTENZ").
    // Wer eine der beiden anfasst, fasst die andere mit an.
    for (int fb = 0; fb < uf8::kUserUf8FaderBankCount; ++fb) {
        for (int vb = 0; vb < uf8::kUserUf8VpotBankCount; ++vb) {
            for (int s = 0; s < 8; ++s) {
                const auto& bs =
                    editing->uf8.banks.banks[fb][vb][s];
                if (bs.vst3Param < 0) continue;
                char buf[64];
                snprintf(buf, sizeof(buf), "V-Pot %d.%d.%d",
                              fb + 1, vb + 1, s + 1);
                noteUse_(bs.vst3Param, buf);
            }
        }
    }
    for (int fb = 0; fb < uf8::kUserUf8FaderBankCount; ++fb) {
        for (int s = 0; s < 8; ++s) {
            const auto& sb = editing->uf8.strips[fb][s];
            char buf[64];
            snprintf(buf, sizeof(buf), "Fader %d.%d", fb + 1, s + 1);
            noteUse_(sb.faderVst3Param, buf);
            snprintf(buf, sizeof(buf), "Solo %d.%d",  fb + 1, s + 1);
            noteUse_(sb.soloVst3Param, buf);
            snprintf(buf, sizeof(buf), "Cut %d.%d",   fb + 1, s + 1);
            noteUse_(sb.cutVst3Param,  buf);
            snprintf(buf, sizeof(buf), "Sel %d.%d",   fb + 1, s + 1);
            noteUse_(sb.selVst3Param,  buf);
        }
    }
    // UC1 EXT FUNCS (v8, CS mode) — the hidden BACK-menu slots. Stored
    // in `extFuncs`, DECOUPLED from `slots` (an EXT FUNCS param need not
    // be on any physical control, UserPluginCatalog.h:505), so they were
    // missing from this reverse-map and their params showed as free in
    // the list even when curated (Frank 2026-07-21). Empty array on a
    // non-CS map, so the guard alone skips it there.
    for (const auto& e : editing->extFuncs) {
        if (e.vst3Param < 0) continue;
        std::string lbl = e.name.empty() ? "EXT FUNCS"
                                          : ("EXT: " + e.name);
        noteUse_(e.vst3Param, std::move(lbl));
    }
    }   // end of the non-UF1 (UC1 / UF8) reverse-map
    return usedBy;
}

// The list's rows, for both windows: every parameter but REAPER's injected
// MIDI-learn ones that `filter` leaves, a thousand at most. `row(p, name)` is
// called for each one shown.
// ⛔ THE CAP COUNTS ROWS, NOT INDICES, and so does the line at the
// bottom. It used to cap the INDEX at 1024 and then report
// "showing first 1024 of <TrackFX_GetNumParams>" — a number that
// includes REAPER's MIDI-learn pseudo-params, which this list hides.
// Nolly X therefore claimed "first 1024 of 2244" under a list that
// ended at 160, because 2083 of those 2244 are "MIDI CC …" rows
// nobody draws (Frank 2026-09-16). Walk them all, show at most a
// thousand, and count only what the list could actually show.
template <class F>
void fxlForEachParamRow_(const UserPluginMap* editing, const EditingFx& fx, const char* filter,
                         int& shownRows, int& matchingRows, F&& row)
{
    const int paramCount = paramCountFor_(*editing, fx);
    const int kMaxRows = 1024;
    // Additive, case-insensitive — so "out gain" finds "Output Gain"
    // and "out" alone still finds it (every token must be present).
    const auto fltToks = searchTokensLower_(filter);
    const auto& plNames = paramNamesFor_(*editing, fx, paramCount);
    char pname[128];
    shownRows = 0;
    matchingRows = 0;
    for (int p = 0; p < paramCount; ++p) {
        snprintf(pname, sizeof(pname), "%s",
                 (p < (int)plNames.size()) ? plNames[(size_t)p].c_str()
                                           : "");

        // Hide REAPER's injected MIDI-learn params (MIDI CC … /
        // Pitch / Program / Channel Pressure) — never real
        // controls, just clutter in the picker. (Frank 2026-05-29.)
        if (isReaperMidiParam_(pname)) continue;

        if (!searchAllTokensCI_(fltToks, pname)) continue;

        // Everything past this point is a row the user could click, so
        // it counts even when the cap stops us showing it.
        ++matchingRows;
        if (shownRows >= kMaxRows) continue;
        ++shownRows;
        row(p, static_cast<const char*>(pname));
    }
}
std::string fxlParamRowLabel_(int p, const char* pname)
{
    char rowLbl[256];
    snprintf(rowLbl, sizeof(rowLbl), "  [%4d] %s", p, pname);
    return rowLbl;
}
// What a drag of a row shows. Every row is a drag source, bound ones too: a
// parameter may sit on several controls.
std::string fxlParamDragText_(int p, const char* pname)
{
    char preview[160];
    snprintf(preview, sizeof(preview),
        "param %d  %s", p, pname);
    return preview;
}
// The binding column of a row that is bound already.
std::string fxlParamWhere_(const std::string& usedBy)
{
    char bindBuf[160];
    snprintf(bindBuf, sizeof(bindBuf),
        "-> %s", usedBy.c_str());
    return bindBuf;
}
std::string fxlParamOverflow_(int shownRows, int matchingRows)
{
    char overflow[96];
    snprintf(overflow, sizeof(overflow),
        "(showing first %d of %d parameters — use the filter)",
        shownRows, matchingRows);
    return overflow;
}
// A click on a row that is bound nowhere yet: binds while a UC1 or UF8
// control listens. Already-mapped rows do not come here, so listening mode
// cannot re-bind one by accident.
void fxlParamRowClick_(int p, const PluginMap* topo)
{
    if (g_listeningLinkIdx >= 0 && topo) {
        bindSlot_(g_listeningLinkIdx, p);
        autoAdvanceListening_(*topo);
    } else if (g_listeningUf8.active()) {
        bindUf8_(g_listeningUf8.kind,
                 g_listeningUf8.strip,
                 g_listeningUf8.bank, p,
                 reasixty_uf8LearnAsToggle());
        g_listeningUf8.clear();
    }
}

// ---- the UC1 view: a control ---------------------------------------------------
FxlUc1Ctl fxlUc1Ctl_(const Uc1Control& ctrl, const uf8::PluginMap& topo)
{
    FxlUc1Ctl c;
    c.slot     = findSlotByLinkIdx(topo, ctrl.linkIdx);
    c.mapped   = mappedVst3For_(ctrl.linkIdx);
    c.isMapped = (c.mapped >= 0);
    c.isListen = (g_listeningLinkIdx == ctrl.linkIdx);
    c.exists   = (c.slot != nullptr);
    // Push-cycle applies to the discrete channel-strip buttons (EQ Type,
    // HF/LF Bell, Fast Attack, Peak, Expand, Gate Attack, …) — any button-
    // kind control except the plug-in-bypass IN toggles (linkIdx 0). A
    // macro slot has steps but no bound param, so track that separately
    // from isMapped for the ring colour + popup gate.
    const bool isButtonCtrl = (ctrl.kind == Uc1Control::DynBtn
                               || ctrl.kind == Uc1Control::Toggle);
    const bool isPushCycleBtn = isButtonCtrl && ctrl.linkIdx != 0;
    // A UC1 KNOB can also carry a step-cycle (turn scrubs the option list) —
    // same pushSteps model, just driven by rotation. linkIdx 0 (bypass) excl.
    c.isPushCycleKnob = (ctrl.kind == Uc1Control::Knob)
                        && ctrl.linkIdx != 0;
    c.isStepCycleCtrl = isPushCycleBtn || c.isPushCycleKnob;
    c.hasPushSteps    = c.isStepCycleCtrl
                     && !slotPushSteps_(ctrl.linkIdx).empty();
    // When an Option/Control tab is active and this control has no overlay of
    // its own, it inherits its Normal mapping at runtime — show that as a
    // dim "ghost" ring so the user can tell which controls they've actually
    // remapped on this layer vs. which pass through.
    const bool editingOverlay = (g_fxLearnEditLayer != uf8::FxLayer::Normal);
    c.inheritsNormal = editingOverlay && !c.isMapped && !c.hasPushSteps
                    && mappedVst3Normal_(ctrl.linkIdx) >= 0;
    // "i" inverted-flag indicator and the knob-travel fields, so the view can
    // show customised range / curve on the ring (single map walk for both).
    if (c.isMapped) {
        for (const auto& m : uf8::user_plugins::get().maps) {
            if (m.match != g_editingMatch) continue;
            for (const auto& s : m.slots) {
                if (s.linkIdx == ctrl.linkIdx) {
                    c.inverted   = s.inverted;
                    c.rangeMin   = s.rangeMin;
                    c.rangeMax   = s.rangeMax;
                    c.sens       = s.sensitivity;   // shown in the hover tooltip when != 1
                    c.hasCurve   = !s.curvePoints.empty();
                    c.knobCustom = c.hasCurve
                                || c.rangeMin != 0.0f
                                || c.rangeMax != 1.0f
                                || s.sensitivity != 1.0f;
                    break;
                }
            }
            break;
        }
    }
    return c;
}
// Which of its looks the control has: the first that applies.
int fxlUc1State_(const FxlUc1Ctl& c)
{
    if (!c.exists)        return kFxlCtlMissing;
    if (c.isListen)       return kFxlCtlListening;
    if (c.isMapped)       return kFxlCtlBound;
    if (c.hasPushSteps)   return kFxlCtlSteps;
    if (c.inheritsNormal) return kFxlCtlInherited;
    return kFxlCtlUnbound;
}
// The hover text of a control the layout has (`c.exists`).
std::string fxlUc1Tip_(const FxlUc1Ctl& c, const EditingFx& fx)
{
    const LinkSlot* slot = c.slot;
    const int mapped = c.mapped;
    char tip[256];
    if (c.isMapped) {
        char pname[128] = {};
        if (fx.ok) {
            TrackFX_GetParamName(fx.tr, fx.fxIdx, mapped,
                                 pname, sizeof(pname));
        } else {
            // Snapshot fallback so the tooltip stays meaningful when
            // no instance is loaded.
            for (const auto& um : user_plugins::get().maps) {
                if (um.match != g_editingMatch) continue;
                for (const auto& pi : um.paramSnapshot) {
                    if (pi.vst3Param == mapped) {
                        std::strncpy(pname, pi.name.c_str(),
                                     sizeof(pname) - 1);
                        break;
                    }
                }
                break;
            }
        }
        char sensStr[40] = {};
        if (c.sens != 1.0f)
            snprintf(sensStr, sizeof(sensStr), "\n  sensitivity x%.2g", c.sens);
        snprintf(tip, sizeof(tip),
            "%s\n  -> param %d  '%s'%s",
            slot->name ? slot->name : "(slot)", mapped, pname, sensStr);
    } else {
        snprintf(tip, sizeof(tip),
            "%s\n  unmapped — drag a param here or click to listen",
            slot->name ? slot->name : "(slot)");
    }
    return tip;
}
// A click arms the control, a second one disarms it.
// ⇨ As it always was: this ends a UF1 and an EXT FUNCS listen, not a UF8 one.
void fxlUc1Click_(const Uc1Control& ctrl, const FxlUc1Ctl& c)
{
    g_listeningLinkIdx = c.isListen ? -1 : ctrl.linkIdx;
    g_listeningUf1.clear();          // all three listens are exclusive (v11)
    g_listeningExt = -1;
}
// A parameter of the list dropped on it. While it listens, the listen moves on.
void fxlUc1DropParam_(const Uc1Control& ctrl, const uf8::PluginMap& topo, int p)
{
    if (p >= 0) {
        bindSlot_(ctrl.linkIdx, p);
        if (g_listeningLinkIdx == ctrl.linkIdx)
            autoAdvanceListening_(topo);
    }
}
// Another control dropped on it, from the layer it was picked up on: knob onto
// knob, button onto button, never across.
void fxlUc1DropControl_(int linkFrom, int layerFrom, int classFrom, const Uc1Control& to, bool copy)
{
    if (classFrom == fxlUc1Class_(to))
        dropUc1Layer_(linkFrom, layerFrom, to.linkIdx, g_fxLearnEditLayer, copy);
}
// Its menu opens for mapped controls and for the discrete push-cycle
// buttons even when unmapped, so an unmapped button can host the
// "Push cycle" builder (right-click → pick params/values to step).
bool fxlUc1HasMenu_(const FxlUc1Ctl& c)
{
    return c.exists && (c.isMapped || c.isStepCycleCtrl);
}
std::string fxlUc1MenuTitle_(const FxlUc1Ctl& c, const EditingFx& fx)
{
    const LinkSlot* slot = c.slot;
    const int mapped = c.mapped;
    char title[200];
    char pname[128] = {0};
    const UserPluginMap* editing = nullptr;
    for (const auto& m : uf8::user_plugins::get().maps) {
        if (m.match == g_editingMatch) { editing = &m; break; }
    }
    if (editing) {
        paramNameFor_(*editing, fx, mapped, pname, sizeof(pname));
    }
    if (pname[0]) {
        snprintf(title, sizeof(title),
            "%s  ->  %s",
            slot->name ? slot->name : "(slot)", pname);
    } else if (mapped >= 0) {
        snprintf(title, sizeof(title),
            "%s  ->  param %d",
            slot->name ? slot->name : "(slot)", mapped);
    } else if (c.hasPushSteps) {
        snprintf(title, sizeof(title),
            "%s  ->  push cycle",
            slot->name ? slot->name : "(slot)");
    } else {
        snprintf(title, sizeof(title),
            "%s  ->  unmapped",
            slot->name ? slot->name : "(slot)");
    }
    return title;
}
FxlUc1MenuVals fxlUc1MenuVals_(int linkIdx)
{
    FxlUc1MenuVals v;
    for (const auto& m : uf8::user_plugins::get().maps) {
        if (m.match != g_editingMatch) continue;
        for (const auto& s : m.slots) {
            if (s.linkIdx == linkIdx) {
                // Read the layer currently being edited (Normal /
                // Option / Control), matching the mutators which all
                // write editLayerRef_. Reading base `s` showed the
                // Normal values even on an overlay tab, so the Display
                // label (and invert / range / curve) didn't follow a
                // layer switch — Frank 2026-06-15.
                const uf8::SlotLayer& lay = editLayerRef_(s);
                v.inverted     = lay.inverted;
                v.label        = lay.customLabel;
                v.rangeMin     = lay.rangeMin;
                v.rangeMax     = lay.rangeMax;
                v.sensitivity  = lay.sensitivity;
                v.hasCurve     = !lay.curvePoints.empty();
                v.polarity     = lay.polarity;
                v.defaultNorm  = lay.defaultNorm;
                break;
            }
        }
        break;
    }
    return v;
}
// POL button special case: ticked (default) = the Polarity button
// toggles REAPER's per-track phase (B_PHASE); unticked = it drives
// the param FX-Learned onto this slot, like any other button.
// Only on the CS Polarity slot (linkIdx 5). Frank 2026-06-02.
bool fxlUc1HasTrackPolarity_(const Uc1Control& ctrl)
{
    return ctrl.linkIdx == 5 && ctrl.domain == uf8::Domain::ChannelStrip;
}
// "Send to UF1" (v11): put this slot's param on the next free UF1
// V-Pot, creating + seeding the UF1 layer if there is none. Keeps the UC1
// binding; the param simply exists on both surfaces. Offered while the slot
// has a parameter on the layer being edited.
void fxlUc1SendToUf1_(int lid)
{
    const int cur = mappedVst3For_(lid);
    if (cur < 0) return;
    // Carry the tuning of the layer being EDITED, not the
    // Normal one: `cur` already came from editLayerRef_, so
    // sending from a Ctrl/Opt overlay must bring that
    // overlay's feel — which is the whole point of moving an
    // overlay param onto the (layer-free) UF1.
    uf8::UserLinkSlot snap{};
    const bool haveSnap = fetchSlotSnapshot_(lid, snap);
    sendToUf1_(g_editingMatch, cur, std::string(),
               haveSnap ? &editLayerRef_(snap) : nullptr);
}
// "Clear binding".
void fxlUc1Clear_(int linkIdx)
{
    if (g_listeningLinkIdx == linkIdx)
        g_listeningLinkIdx = -1;
    unbindSlot_(linkIdx);
}

// ---- the UF8 view: a control ---------------------------------------------------
// Live-follow hardware: bank index is the current g_softKeyBank,
// so a hardware TopSoftKey press immediately re-renders the mockup
// and a mockup TopSoftKey click writes back via the same global
// (Frank 2026-05-13: "Soll Live bei Soft-Key press umschalten").
// Use the raw accessor — reasixty_softkeyCurrentBank() returns the
// user-Quick activeSubBank (0..5) when a Quick is engaged, which
// would clip the 8-bank range; FX-Learn always wants g_softKeyBank.
// ⇨ Also sets g_uf8EditingBank, as the view did with every control it drew.
FxlUf8Ctl fxlUf8Ctl_(const Uf8Control& ctrl)
{
    FxlUf8Ctl c;
    c.bank           = reasixty_softKeyBankRaw();
    g_uf8EditingBank = c.bank;
    c.mapped         = mappedVst3ForUf8_(ctrl.kind, ctrl.strip, c.bank);
    c.isMapped       = (c.mapped >= 0);
    c.isListen       = g_listeningUf8.matches(ctrl.kind, ctrl.strip, c.bank);
    return c;
}
int fxlUf8State_(const FxlUf8Ctl& c)
{
    if (c.isListen) return kFxlCtlListening;
    if (c.isMapped) return kFxlCtlBound;
    return kFxlCtlUnbound;
}
// A top soft-key's text. The label is bank-N's fixed text (Frank 2026-05-13:
// soft-key press doesn't rewrite the other soft-keys), so it reads from
// topSoftKeyLeds[strip] regardless of the currently active bank.
std::string fxlUf8SoftKeyText_(int strip)
{
    std::string label = getUf8TopSoftKeyLabel_(strip);
    if (label.size() > 8) label.resize(8);
    return label;
}
// The soft-key whose V-Pot bank is the one shown.
bool fxlUf8SoftKeyActive_(int strip)
{
    return strip == reasixty_softKeyBankRaw();
}
std::string fxlUf8SoftKeyMenuTitle_(int strip)
{
    const int softKeyBank = strip;  // TopSoftKey N → bank N
    char title[160];
    snprintf(title, sizeof(title),
        "TopSoftKey %d — Bank %d",
        strip + 1, softKeyBank + 1);
    return title;
}
// "Fill sequential (right)": fill the strips to the right with
// sequentially-numbered params derived from the current mapping's name (e.g.
// "CH1 Volume" → "CH2 Volume"..."CH8 Volume"). Offered when the bound param's
// name carries a digit run, while there's a position to the right OR a later
// fader bank to overflow into (Frank 2026-06-20).
bool fxlUf8CanFillSeq_(int strip, int mapped, const EditingFx& fx)
{
    if (!(g_uf8EditingFaderBank * 8 + strip
              < uf8::kUserUf8FaderBankCount * 8 - 1))
        return false;
    const UserPluginMap* editing = nullptr;
    for (const auto& m : uf8::user_plugins::get().maps) {
        if (m.match == g_editingMatch) { editing = &m; break; }
    }
    bool hasDigits = false;
    if (editing) {
        char nm[256];
        if (paramNameFor_(*editing, fx, mapped,
                          nm, sizeof(nm))) {
            for (size_t i = 0; nm[i]; ++i) {
                if (std::isdigit(
                        static_cast<unsigned char>(nm[i])))
                {
                    hasDigits = true; break;
                }
            }
        }
    }
    return hasDigits;
}
// The letter "i": a bound fader or V-Pot that is inverted. It conveys a distinct
// binary state the outline can't.
bool fxlUf8ShowsInverted_(const Uf8Control& ctrl, const FxlUf8Ctl& c)
{
    return c.isMapped
        && (ctrl.kind == Uf8Control::Fader || ctrl.kind == Uf8Control::VPot)
        && uf8Inverted_(ctrl.kind, ctrl.strip, c.bank);
}
// A click arms the control (V-Pot, fader, Solo, Cut, Sel, and the two bank
// keys), a second one disarms it.
void fxlUf8Click_(const Uf8Control& ctrl, const FxlUf8Ctl& c)
{
    if (c.isListen) {
        g_listeningUf8.clear();
    } else {
        g_listeningUf8.kind  = ctrl.kind;
        g_listeningUf8.strip = ctrl.strip;
        g_listeningUf8.bank  = c.bank;
        g_listeningLinkIdx   = -1;   // mutually exclusive with UC1 listen
        g_listeningExt       = -1;
        g_listeningUf1.clear();      // …and with the UF1 listen (v11)
        // Fresh GUI listen → default continuous; a HW V-Pot PRESS while this
        // slot listens flags the bind Toggle instead (Frank 2026-06-20).
        reasixty_setUf8LearnAsToggle(false);
    }
}
std::string fxlUf8Tip_(const Uf8Control& ctrl, const FxlUf8Ctl& c, const EditingFx& fx)
{
    const int bank = c.bank, mapped = c.mapped;
    const char* kindLabel = "?";
    switch (ctrl.kind) {
        case Uf8Control::Fader:        kindLabel = "Fader";    break;
        case Uf8Control::VPot:         kindLabel = "V-Pot";    break;
        case Uf8Control::SoloBtn:      kindLabel = "Solo";     break;
        case Uf8Control::CutBtn:       kindLabel = "Cut";      break;
        case Uf8Control::SelBtn:       kindLabel = "Sel";      break;
        case Uf8Control::BankLeftBtn:  kindLabel = "Bank \xE2\x97\x82"; break;
        case Uf8Control::BankRightBtn: kindLabel = "Bank \xE2\x96\xB8"; break;
        default: break;
    }
    const bool isNav = (ctrl.kind == Uf8Control::BankLeftBtn ||
                        ctrl.kind == Uf8Control::BankRightBtn);
    char tip[256];
    if (c.isMapped) {
        char pname[128] = {};
        if (fx.ok) {
            TrackFX_GetParamName(fx.tr, fx.fxIdx, mapped,
                                 pname, sizeof(pname));
        } else {
            for (const auto& um : uf8::user_plugins::get().maps) {
                if (um.match != g_editingMatch) continue;
                for (const auto& pi : um.paramSnapshot) {
                    if (pi.vst3Param == mapped) {
                        std::strncpy(pname, pi.name.c_str(),
                                     sizeof(pname) - 1);
                        break;
                    }
                }
                break;
            }
        }
        // Bank suffix — every strip control is bank-scoped now
        // (Frank 2026-05-16). Nav buttons are global → no suffix.
        char bankSuffix[32] = {0};
        if (!isNav) {
            snprintf(bankSuffix, sizeof(bankSuffix),
                          "  Soft-Key %d", bank + 1);
        }
        // Sensitivity factor (V-Pots only — discrete buttons have none),
        // shown when it isn't the default 1.0. Frank 2026-06-25.
        char sensStr[40] = {};
        if (ctrl.kind == Uf8Control::VPot) {
            uf8::KnobTravel tr{};
            if (fetchUf8VPotTravel_(ctrl.strip, bank, tr)
                && tr.sensitivity != 1.0f)
                snprintf(sensStr, sizeof(sensStr),
                         "\n  sensitivity x%.2g", tr.sensitivity);
        }
        if (isNav) {
            snprintf(tip, sizeof(tip),
                "%s%s\n  -> param %d  '%s'%s",
                kindLabel, bankSuffix, mapped, pname, sensStr);
        } else {
            snprintf(tip, sizeof(tip),
                "%s strip %d%s\n  -> param %d  '%s'%s",
                kindLabel, ctrl.strip + 1, bankSuffix,
                mapped, pname, sensStr);
        }
    } else if (isNav) {
        snprintf(tip, sizeof(tip),
            "%s (global)\n  default: bank %s8 — "
            "drag a param here to override",
            kindLabel,
            ctrl.kind == Uf8Control::BankLeftBtn ? "-" : "+");
    } else {
        snprintf(tip, sizeof(tip),
            "%s strip %d\n  unmapped — drag a param here or click to listen",
            kindLabel, ctrl.strip + 1);
    }
    return tip;
}
// A parameter of the list dropped on it.
void fxlUf8DropParam_(const Uf8Control& ctrl, const FxlUf8Ctl& c, int p)
{
    if (p >= 0) {
        bindUf8_(ctrl.kind, ctrl.strip, c.bank, p);
        if (c.isListen) g_listeningUf8.clear();
    }
}
// A V-Pot dropped on this V-Pot, from the fader bank and V-Pot bank it was
// picked up in.
void fxlUf8DropVpot_(int fbFrom, int bankFrom, int stripFrom, const Uf8Control& to, const FxlUf8Ctl& c, bool copy)
{
    if (to.kind != Uf8Control::VPot) return;
    dropUf8VpotSlot_(fbFrom, bankFrom, stripFrom, g_uf8EditingFaderBank, c.bank,
        to.strip, copy);
}
// What a dragged V-Pot is called ("Move V-Pot 3").
std::string fxlUf8DragName_(int strip)
{
    char nm[48];
    snprintf(nm, sizeof(nm), "V-Pot %d", strip + 1);
    return nm;
}
// The title of a bound control's menu.
std::string fxlUf8MenuTitle_(const Uf8Control& ctrl, const FxlUf8Ctl& c, const EditingFx& fx)
{
    const int mapped = c.mapped;
    const bool isNav = (ctrl.kind == Uf8Control::BankLeftBtn ||
                        ctrl.kind == Uf8Control::BankRightBtn);
    char title[200];
    char pname[128] = {0};
    const UserPluginMap* editingForTitle = nullptr;
    for (const auto& m : uf8::user_plugins::get().maps) {
        if (m.match == g_editingMatch) {
            editingForTitle = &m; break;
        }
    }
    if (editingForTitle) {
        paramNameFor_(*editingForTitle, fx, mapped,
                      pname, sizeof(pname));
    }
    const char* nm = pname[0] ? pname : nullptr;
    if (isNav) {
        if (nm) {
            snprintf(title, sizeof(title),
                "Bank %s  ->  %s",
                ctrl.kind == Uf8Control::BankLeftBtn
                    ? "\xE2\x97\x82" : "\xE2\x96\xB8",
                nm);
        } else {
            snprintf(title, sizeof(title),
                "Bank %s  ->  param %d",
                ctrl.kind == Uf8Control::BankLeftBtn
                    ? "\xE2\x97\x82" : "\xE2\x96\xB8",
                mapped);
        }
    } else {
        if (nm) {
            snprintf(title, sizeof(title),
                "strip %d  ->  %s",
                ctrl.strip + 1, nm);
        } else {
            snprintf(title, sizeof(title),
                "strip %d  ->  param %d",
                ctrl.strip + 1, mapped);
        }
    }
    return title;
}
// A fader's display label: stored per fader bank, NOT per V-Pot bank.
std::string fxlUf8FaderLabel_(int strip)
{
    std::string curFLabel;
    for (const auto& m : uf8::user_plugins::get().maps) {
        if (m.match != g_editingMatch) continue;
        curFLabel = m.uf8.strips[g_uf8EditingFaderBank]
                                [strip].faderLabel;
        break;
    }
    return curFLabel;
}
FxlUf8VpotVals fxlUf8VpotVals_(int strip, int bank)
{
    FxlUf8VpotVals v;
    for (const auto& m : uf8::user_plugins::get().maps) {
        if (m.match != g_editingMatch) continue;
        const auto& bs = m.uf8.banks.banks[g_uf8EditingFaderBank][bank][strip];
        v.mode  = bs.vpotMode;
        v.label = bs.label;
        // ⛔ READ WHAT THE WRITER WROTE. setUf8Label_ stores the
        // SHARED per-parameter name (v13) and CLEARS the cell's own
        // label, so reading bs.label alone showed an empty field the
        // moment the user pressed Enter — the name was saved and on
        // the surface, and the box he had just typed into went blank
        // (Frank 2026-09-16, mapping Nolly X). The cell label is the
        // fallback for an unbound slot, which is the only case
        // setUf8Label_ still writes it in.
        if (v.label.empty())
            v.label = sharedParamLabel_(g_editingMatch, bs.vst3Param);
        v.deflt = bs.defaultNorm;
        break;
    }
    return v;
}
// "V-Pot mode: Step cycle (turn)".
void fxlUf8SetStepCycle_(int strip, int bank, int mapped, const EditingFx& fx)
{
    setUf8VPotMode_(strip, bank, uf8::VPotMode::StepCycle);
    // Materialise the bound param's discrete options as a
    // starting list so the V-Pot scrubs immediately (a
    // StepCycle slot with no steps is inert). Needs a live FX
    // instance to read the option grid; offline the user adds
    // steps via the editor below.
    // ⇨ No ceiling on the options here, unlike the list's own probe.
    if (uf8VpotSteps_(strip, bank).empty()
        && fx.ok && mapped >= 0) {
        double s=0.0, a=0.0, b=0.0; bool isT=false;
        int opts = 0; double step = 1.0;
        if (TrackFX_GetParameterStepSizes(fx.tr, fx.fxIdx,
                mapped, &s, &a, &b, &isT)) {
            if (isT) { opts = 2; step = 1.0; }
            else if (s > 0.0 && s < 1.0) {
                opts = uf8::numStepsFor(static_cast<float>(s));
                step = s;
            }
        }
        if (opts >= 2) {
            std::vector<uf8::PushStep> v;
            for (int i = 0; i < opts; ++i) {
                float nrm = static_cast<float>(i * step);
                if (nrm > 1.0f) nrm = 1.0f;
                v.push_back(uf8::PushStep{mapped, nrm, true});
            }
            setUf8VpotSteps_(strip, bank, std::move(v));
        }
    }
}
// +Add picker state — keyed on a synthetic id distinct
// from any UC1 linkIdx so switching popups resets it.
int fxlUf8StepAddKey_(int strip, int bank)
{
    return -(1000 + g_uf8EditingFaderBank * 64
             + bank * 8 + strip);
}
// "Clear binding".
void fxlUf8Clear_(const Uf8Control& ctrl, const FxlUf8Ctl& c)
{
    if (c.isListen) g_listeningUf8.clear();
    unbindUf8_(ctrl.kind, ctrl.strip, c.bank);
}
// The hover text of a strip's colour bar.
std::string fxlUf8BarTip_(int strip, int bank)
{
    char tip[128];
    snprintf(tip, sizeof(tip),
        reasixty_sp("Strip %d colour bar (bank %d)\n"
                    "  left-click: pick this strip\n"
                    "  right-click: fill all 8 strips",
                    "Strip %d color bar (bank %d)\n"
                    "  left-click: pick this strip\n"
                    "  right-click: fill all 8 strips"),
        strip + 1, bank + 1);
    return tip;
}
// "Fader Bank 1" / "Fader Bank 2": the hardware goes there with the view.
void fxlUf8SetFaderBank_(int fb)
{
    ::reasixty_setUf8FaderBank(fb);
    g_uf8EditingFaderBank = fb;
}

// ---- the UF1 view: a cell, the pages, the fills -----------------------------------
FxlUf1Cell fxlUf1Cell_(const EditingFx& fx, bool softKeys, int idx)
{
    FxlUf1Cell c;
    const int pos = g_uf1EditingPage * uf8::kUserUf1PerPage + idx;
    c.pos = pos;
    const int explicitParam = mappedVst3ForUf1_(softKeys, pos);
    // INHERITED: what the UF1 actually drives here when this position carries no
    // explicit binding — the plug-in's learned CS/BC map filled sequentially, or
    // a built-in strip's p188 slot. The editor used to draw "—" for those while
    // the hardware was moving the parameter (Frank 2026-08-09).
    const int inherited = (explicitParam >= 0) ? -1
        : reasixty_uf1EffectiveParam(fx.tr, fx.fxIdx, softKeys,
                                     g_uf1EditingPage, idx);
    const int mapped = (explicitParam >= 0) ? explicitParam : inherited;
    c.mapped      = mapped;
    c.isMapped    = (explicitParam >= 0);
    c.isInherited = (explicitParam < 0 && inherited >= 0);
    c.isListen    = g_listeningUf1.matches(softKeys, pos);

    // Label: custom name if the user set one, else the plug-in's param name.
    char shown[96];
    const uf8::UserUf1Slot* slot = nullptr;
    if (const auto* v = uf1EditStream_(softKeys)) slot = uf8::uf1SlotAt(*v, pos);
    const uint8_t special = slot ? slot->special : 0;
    c.special  = special;
    c.inverted = slot && slot->inverted;
    c.ledRgb   = slot ? slot->ledRgb : 0;
    if (slot && !slot->customLabel.empty()) {
        snprintf(shown, sizeof(shown), "%s", slot->customLabel.c_str());
    } else if (special) {
        // A fixed action (v14) names itself — the parameter underneath is
        // ignored, so showing its name here was a lie (Frank 2026-08-09
        // "mouse-over zeigt immer noch alten parameter").
        snprintf(shown, sizeof(shown), "%s", uf1SpecialLabel_(special));
    } else if (mapped >= 0) {
        // Same order the devices and the HUD use: slot override → the shared
        // per-parameter name → the UC1's engraved slot name → the plug-in's own.
        // Without the middle steps the editor showed "Out Gain" where the HUD
        // and the UF1 showed "Out" (Frank 2026-08-09).
        const std::string shared = sharedParamLabel_(g_editingMatch, mapped);
        if (!shared.empty()) {
            snprintf(shown, sizeof(shown), "%s", shared.c_str());
        } else if (const std::string canon =
                       canonicalSlotNameForParam_(g_editingMatch, mapped);
                   !canon.empty()) {
            snprintf(shown, sizeof(shown), "%s", canon.c_str());
        } else {
            const UserPluginMap* editing = nullptr;
            for (const auto& m : uf8::user_plugins::get().maps)
                if (m.match == g_editingMatch) { editing = &m; break; }
            char pn[64] = {};
            if (!editing || !paramNameFor_(*editing, fx, mapped, pn, sizeof(pn)))
                snprintf(pn, sizeof(pn), "param %d", mapped);
            snprintf(shown, sizeof(shown), "%s", pn);
        }
    } else {
        snprintf(shown, sizeof(shown), "—");
    }
    c.shown = shown;
    // Soft-key labels carry their LED colour (v12) so the editor reads like the
    // hardware does — you find the key by its colour, not by counting positions
    // (Frank 2026-08-09). Not while listening: amber owns the cell then.
    c.tintText = softKeys && slot && slot->ledRgb && !c.isListen;
    return c;
}
// What a cell says while it listens.
const char* fxlUf1ListeningText_()
{
    return "\xE2\x97\x8F listening\xE2\x80\xA6";
}
std::string fxlUf1CellTip_(const FxlUf1Cell& c, bool softKeys, int idx)
{
    const char* const shown = c.shown.c_str();
    char tip[288];
    const char* what = softKeys ? "Soft-key" : "V-Pot";
    if (c.isListen)
        snprintf(tip, sizeof(tip), "%s %d  (page %d)\n"
                 "  listening — touch a parameter to bind it\n"
                 "  click again to cancel",
                 what, idx + 1, g_uf1EditingPage + 1);
    else if (c.special)
        // The action IS the binding here — naming the parameter would
        // describe something the key no longer fires.
        snprintf(tip, sizeof(tip), "%s %d  (page %d)\n  %s\n"
                 "  right-click \xE2\x86\x92 Action to change it",
                 what, idx + 1, g_uf1EditingPage + 1,
                 uf1SpecialLabel_(c.special));
    else if (c.isMapped)
        snprintf(tip, sizeof(tip), "%s %d  (page %d)\n  %s%s\n"
                 "  click to re-learn \xC2\xB7 right-click for options",
                 what, idx + 1, g_uf1EditingPage + 1, shown,
                 c.inverted ? "   [inverted]" : "");
    else if (c.isInherited)
        snprintf(tip, sizeof(tip), "%s %d  (page %d)\n  %s\n"
                 "  inherited from this plug-in's map \xE2\x80\x94 live on the UF1\n"
                 "  click to bind something else here",
                 what, idx + 1, g_uf1EditingPage + 1, shown);
    else
        snprintf(tip, sizeof(tip), "%s %d  (page %d)\n"
                 "  unmapped — click to listen, or drag a parameter here",
                 what, idx + 1, g_uf1EditingPage + 1);
    return tip;
}
// Arms the cell (click-and-turn learn), like the UC1/UF8 controls: arm, then
// touch the parameter in the plug-in GUI or on the hardware. Arming clears the
// other listen states — all are mutually exclusive.
void fxlUf1Arm_(bool softKeys, int pos)
{
    g_listeningUf1.pos      = pos;
    g_listeningUf1.softKeys = softKeys;
    g_listeningLinkIdx      = -1;
    g_listeningExt          = -1;
    g_listeningUf8.clear();
}
// A click arms the cell; clicking the armed cell again disarms.
void fxlUf1Click_(const FxlUf1Cell& c, bool softKeys)
{
    if (c.isListen) g_listeningUf1.clear();
    else            fxlUf1Arm_(softKeys, c.pos);
}
// A parameter of the list dropped on it.
void fxlUf1DropParam_(const FxlUf1Cell& c, bool softKeys, int p)
{
    if (p >= 0) {
        bindUf1_(softKeys, c.pos, p);
        if (c.isListen) g_listeningUf1.clear();
    }
}
// Another cell dropped on it: same kind only, a V-Pot never lands on a soft-key.
void fxlUf1DropCell_(bool fromSoftKeys, int from, bool softKeys, int pos, bool copy)
{
    if (fromSoftKeys == softKeys)
        dropUf1Slot_(softKeys, from, pos, copy);
}
// The first line of a cell's menu.
std::string fxlUf1MenuHeader_(const FxlUf1Cell& c, bool softKeys, int idx)
{
    char hdr[160];
    snprintf(hdr, sizeof(hdr), "%s %d  (page %d)%s%s",
             softKeys ? "Soft-key" : "V-Pot", idx + 1,
             g_uf1EditingPage + 1, (c.mapped >= 0) ? "   \xE2\x86\x92  " : "",
             (c.mapped >= 0) ? c.shown.c_str() : "");
    return hdr;
}
// The slot by value: every mutator re-upserts the map, which REPLACES the slot
// vectors in the catalog, so a pointer into them dangles from the first edit.
uf8::UserUf1Slot fxlUf1Snap_(bool softKeys, int pos)
{
    uf8::UserUf1Slot s{};
    if (const auto* v = uf1EditStream_(softKeys))
        if (const uf8::UserUf1Slot* p = uf8::uf1SlotAt(*v, pos)) s = *p;
    return s;
}
// "Bipolar (centre detent)".
void fxlUf1SetBipolar_(bool softKeys, int pos, bool bip)
{
    mutateUf1_([&](uf8::UserUf1Map& u) {
        auto& s = uf1SlotRef_(u, softKeys, pos);
        s.polarity = bip ? uf8::VPotPolarity::Bipolar
                         : uf8::VPotPolarity::Unipolar;
    });
}
// The place of a soft-key's fixed action in the "Action:" list (kUf1Specials).
int fxlUf1SpecialIndex_(uint8_t special)
{
    int curIdx = 0;
    for (int i = 0; i < int(std::size(kUf1Specials)); ++i)
        if (kUf1Specials[i].v == special) { curIdx = i; break; }
    return curIdx;
}
// Step colours (Frank 2026-12-14, forum list #13): one colour per
// step of a stepped parameter, up to kUf1MaxStepColours. The steps
// are the key's own Push cycle if it has one, else the ones REAPER
// reports; uf1SlotStepIndex_ in main.cpp reads them the same way.
FxlUf1StepColours fxlUf1StepColours_(const EditingFx& fx, int pos, int mapped)
{
    FxlUf1StepColours out;
    const uf8::UserUf1Slot snap = fxlUf1Snap_(/*softKeys*/ true, pos);
    std::vector<double> stepNorms;
    for (const auto& ps : snap.pushSteps)
        if (ps.vst3Param == mapped && ps.enabled)
            stepNorms.push_back(ps.norm);
    if (stepNorms.empty() && fx.ok && mapped >= 0) {
        double st = 0.0, sm = 0.0, lg = 0.0; bool tog = false;
        if (TrackFX_GetParameterStepSizes(fx.tr, fx.fxIdx, mapped,
                                          &st, &sm, &lg, &tog)) {
            if (tog) stepNorms = { 0.0, 1.0 };
            else if (st > 0.0 && st < 1.0) {
                const int n = uf8::numStepsFor(static_cast<float>(st));
                for (int k = 0; k < n && k <= uf8::kUf1MaxStepColours; ++k)
                    stepNorms.push_back(k * st > 1.0 ? 1.0 : k * st);
            }
        }
    }
    if (stepNorms.size() < 2) return out;
    out.show = true;
    if (static_cast<int>(stepNorms.size()) > uf8::kUf1MaxStepColours) {
        char t[96];
        snprintf(t, sizeof(t), "More than %d steps: the LED colour "
                 "above applies.", uf8::kUf1MaxStepColours);
        out.tooMany = t;
        return out;
    }
    const std::vector<uint32_t> cur = snap.stepRgb;
    for (size_t k = 0; k < stepNorms.size(); ++k) {
        FxlUf1StepColours::Row row;
        row.rgb = (k < cur.size()) ? cur[k] : 0;
        char val[64] = {0};
        if (!(fx.ok && TrackFX_FormatParamValueNormalized(
                fx.tr, fx.fxIdx, mapped, stepNorms[k], val,
                static_cast<int>(sizeof(val)))) || !val[0])
            snprintf(val, sizeof(val), "Step %zu", k + 1);
        row.text = val;
        out.rows.push_back(row);
    }
    return out;
}
// +Add picker key: distinct from any UC1 linkIdx and from the UF8
// step-cycle keys (which live around -1000).
int fxlUf1StepAddKey_(int pos)
{
    return -(5000 + pos);
}
// Send to UC1 — the reverse of the UC1 menu's "Send to UF1". The UC1's
// slots are named and finite, so the user PICKS one (Frank 2026-08-08)
// rather than the code guessing a "next free" that means nothing here.
FxlUf1Uc1Targets fxlUf1Uc1Targets_(const EditingFx& fx)
{
    FxlUf1Uc1Targets out;
    const UserPluginMap* em = nullptr;
    for (const auto& m : uf8::user_plugins::get().maps)
        if (m.match == g_editingMatch) { em = &m; break; }
    const uf8::PluginMap* topo =
        em ? canonicalTopology_(em->domain) : nullptr;
    if (!em || em->domain == uf8::Domain::None) {
        out.state = 1;
    } else if (!topo) {
        out.state = 2;
    } else {
        for (const auto& ls : topo->slots) {
            // Show what each slot currently holds on the layer being
            // edited, so overwriting is a decision, not an accident.
            char cur[80] = {0};
            uf8::UserLinkSlot snapSlot{};
            if (fetchSlotSnapshot_(ls.linkIdx, snapSlot)) {
                const uf8::SlotLayer& lay = editLayerRef_(snapSlot);
                if (lay.vst3Param >= 0) {
                    char pn[64] = {};
                    if (!paramNameFor_(*em, fx, lay.vst3Param, pn, sizeof(pn)))
                        snprintf(pn, sizeof(pn), "param %d", lay.vst3Param);
                    snprintf(cur, sizeof(cur), "  \xE2\x86\x92 %s", pn);
                }
            }
            char item[160];
            snprintf(item, sizeof(item), "%s%s",
                     ls.name ? ls.name : "(slot)", cur);
            out.items.push_back({ls.linkIdx, item});
        }
    }
    return out;
}
// The param is COPIED: it keeps its UF1 position too.
void fxlUf1SendToUc1_(bool softKeys, int pos, int linkIdx)
{
    const uf8::UserUf1Slot s = fxlUf1Snap_(softKeys, pos);
    sendToUc1_(g_editingMatch, linkIdx,
               g_fxLearnEditLayer, s);
}
// The UF1 shows 11 characters of label before the yellow value zone
// starts (measured on the hardware, Frank 2026-08-09), so name the
// limit instead of letting the user discover it on the hardware.
// Keep in step with kUf1LabelChars (main.cpp) and the HUD's UF1 cell.
const char* fxlUf1NameCaption_(bool softKeys)
{
    return softKeys ? "Display name (13 chars)"
                    : "Display name (11 chars)";
}
// What the name field starts with: the slot override if one survives from
// before v13, else the shared per-parameter name.
std::string fxlUf1NameSeed_(bool softKeys, int pos, int mapped)
{
    std::string seed = fxlUf1Snap_(softKeys, pos).customLabel;
    if (seed.empty())
        seed = sharedParamLabel_(g_editingMatch, mapped);
    return seed;
}
// "X" beside the field: there is a name to take away.
bool fxlUf1NameClearable_(bool softKeys, int pos, int mapped)
{
    return !fxlUf1Snap_(softKeys, pos).customLabel.empty()
        || !sharedParamLabel_(g_editingMatch, mapped).empty();
}
// The device's page as last seen while it was linked, and the spare page the
// view stood on: file-wide because a click on a page writes the first.
std::string g_uf1LinkedMatch;
int         g_uf1HwPageSeen = -1;
int         g_uf1SpareWas   = -1;
FxlUf1Pages fxlUf1PagesTick_()
{
    FxlUf1Pages pg;
    // Page selector. Pages exist as far as the highest mapped position, plus
    // one spare so the user can always start a new page — the hardware page
    // count follows the map (uf1MapPageCount), so a page that ends up empty
    // simply stops existing again.
    int pages = 1;
    if (!g_editingMatch.empty()) {
        const auto& cat = uf8::user_plugins::get();
        for (const auto& m : cat.maps)
            if (m.match == g_editingMatch) { pages = uf8::uf1MapPageCount(m.uf1); break; }
    }
    // Clamp BOTH ends. `pages` comes from the highest mapped position, and a map
    // written by an older build can still carry positions past the ceiling, so the
    // editor must survive one rather than trusting the fill to have capped it.
    if (pages > uf8::kUserUf1MaxPages) pages = uf8::kUserUf1MaxPages;
    const int shownPages = std::min(pages + 1, uf8::kUserUf1MaxPages);  // one spare
    if (g_uf1EditingPage >= shownPages) g_uf1EditingPage = shownPages - 1;
    if (g_uf1EditingPage < 0)           g_uf1EditingPage = 0;
    // Page follows the HARDWARE and vice versa (Frank 2026-08-09), so paging
    // ◄ ► on the UF1 moves the editor and clicking a page here moves the UF1.
    // Gated on the device actually showing THIS map — otherwise editing one
    // plug-in would silently page the hardware away from another.
    const char* shownMatch = reasixty_uf1ShownMatch();
    const bool  pageLinked = shownMatch && *shownMatch
                          && g_editingMatch == shownMatch;
    // ⇨ FOLLOW THE DEVICE'S MOVE, NOT THE MERE DIFFERENCE. Comparing the two
    // positions every frame made the directions fight on exactly one page: the
    // spare. A click parks the editor on it, we deliberately never send the device
    // to a page it does not have (the painter clamps g_uf1CsPage to the map's page
    // count anyway, main.cpp), and so the very next frame this pulled the editor
    // back onto the device's page. "+" therefore looked dead whenever the UF1
    // happened to be showing the plug-in being edited, and worked perfectly on any
    // plug-in it was not — which is what made it read as a per-plug-in bug (Frank
    // 2026-08-26: nothing on Pro-Q 4 and ValhallaVV, fine on Pro-C 3).
    // ★ The Learn-HUD had this right from the start and says why in one line:
    // "Only when it CHANGES, so clicking a page here still browses freely until the
    // UF1 pages itself" (rea_sixty_assignment_hud_imgui.lua, renderUf1Tab; the
    // script went with stage 7 of the GUI rebuild, the HUD's web window keeps
    // the rule in webui/Model_Hud.cpp). Two renderers, one rule — the other one
    // was the reference all along.
    std::string& s_linkedMatch = g_uf1LinkedMatch;
    int&         s_hwPageSeen  = g_uf1HwPageSeen;
    if (!pageLinked) {
        s_linkedMatch.clear();
        s_hwPageSeen = -1;
    } else {
        const int hw = reasixty_uf1CsPage();
        // Adopted on the linking edge as well, so opening the editor on the plug-in
        // the UF1 is showing still lands on the page it is showing.
        if (s_linkedMatch != g_editingMatch || hw != s_hwPageSeen) {
            s_linkedMatch = g_editingMatch;
            s_hwPageSeen  = hw;
            if (hw >= 0 && hw < shownPages) g_uf1EditingPage = hw;   // device → editor
        }
    }
    // The spare stops being spare the moment something is bound on it. From then
    // on the page really exists, so the device is sent to it ONCE — otherwise the
    // editor would sit on a page the hardware has and is not showing, which is the
    // split this row exists to prevent. The Learn-HUD does the same on the same
    // trigger (Frank 2026-08-26: "hud und learn gleich!").
    int& s_spareWas = g_uf1SpareWas;
    if (pageLinked && s_spareWas >= 0 && s_spareWas < pages
        && g_uf1EditingPage == s_spareWas) {
        reasixty_setUf1CsPage(s_spareWas);
        s_hwPageSeen = s_spareWas;
    }
    s_spareWas = (g_uf1EditingPage >= pages) ? g_uf1EditingPage : -1;

    pg.pages      = pages;
    pg.shownPages = shownPages;
    pg.linked     = pageLinked;
    return pg;
}
// The LAST entry is the spare page — it does not exist on the hardware
// or in the HUD tab (both follow uf1MapPageCount), so labelling it
// "Page N" made the editor claim a page the other two didn't have
// (Frank 2026-08-09). It becomes a page as soon as something is bound.
bool fxlUf1PageIsSpare_(const FxlUf1Pages& pg, int p)
{
    return p == pg.shownPages - 1 && p >= pg.pages;
}
std::string fxlUf1PageLabel_(const FxlUf1Pages& pg, int p)
{
    char lbl[24];
    if (fxlUf1PageIsSpare_(pg, p))
        snprintf(lbl, sizeof(lbl), "+");
    else
        snprintf(lbl, sizeof(lbl), "Page %d", p + 1);
    return lbl;
}
// A click on a page, and a cell dragged over it and held.
void fxlUf1PickPage_(const FxlUf1Pages& pg, int p)
{
    g_uf1EditingPage = p;
    // Never page the hardware onto the spare — it has no such page, and the
    // painter clamps it straight back. The edge tracker keeps its previous
    // reading then, so the device standing still is not read as a move.
    if (pg.linked && !fxlUf1PageIsSpare_(pg, p)) {
        reasixty_setUf1CsPage(p);
        g_uf1HwPageSeen = p;
    }
}
// The whole-layer actions. "The rest" = every functional param not
// already on the UC1 — that is what makes the UF1 an EXTENSION of the UC1
// rather than a second copy of it (Frank 2026-08-08/09). Same four sit in
// the HUD's right-click menu; both drive the same functions.
// `which`: 0 "Fill: Replace", 1 "Fill: Append", 2 "Fill from UC1".
void fxlUf1Fill_(int which, const EditingFx& fx)
{
    if (which == 0)
        guardedEditorAction_("Fill: Replace", [&] {
            fillUf1WithRest_(g_editingMatch, fx.tr, fx.fxIdx, /*replace*/true); });
    else if (which == 1)
        guardedEditorAction_("Fill: Append", [&] {
            fillUf1WithRest_(g_editingMatch, fx.tr, fx.fxIdx, /*replace*/false); });
    else if (which == 2)
        guardedEditorAction_("Fill from UC1", [&] {
            fillUf1FromUc1_(g_editingMatch); });
}
// The first line of "EQ Graph on the UF1": what following the global switch
// comes to right now.
std::string fxlUf1EqFollowLabel_(bool globalOn)
{
    char follow[64];
    snprintf(follow, sizeof(follow), "Follow global (%s)",
                  globalOn ? "on" : "off");
    return follow;
}

// ---- "Knob travel:" and a push reset value, in a menu -------------------------
// Probe stepped-info up front so the Min / Max setters can snap to the step
// grid and the reachable-step-count hint can be shown below the table.
FxlTravel fxlTravel_(const EditingFx& fx, int mapped, float rangeMin, float rangeMax, bool hasCurve, bool customSens)
{
    FxlTravel t;
    if (fx.ok) {
        double pSm=0.0, pL=0.0; bool isT=false;
        if (TrackFX_GetParameterStepSizes(fx.tr, fx.fxIdx, mapped,
                &t.pStep, &pSm, &pL, &isT)
            && !isT && t.pStep > 0.0)
        {
            t.stepped = true;
        }
    }
    if (hasCurve || customSens)
        t.note = hasCurve ? "• curve + custom sens"
                          : "• custom sens";
    // Stepped-param hint — count of reachable steps in the
    // current Min..Max window. The +1 in the count comes
    // from inclusive endpoints (e.g. Min=0.0, Max=1.0 with
    // pStep=1/9 → 10 steps).
    if (t.stepped) {
        const double span = static_cast<double>(rangeMax)
                          - static_cast<double>(rangeMin);
        int reach = static_cast<int>(std::floor(
            span / t.pStep + 0.5)) + 1;
        if (reach < 1) reach = 1;
        char hint[64];
        snprintf(hint, sizeof(hint),
            "~%d step%s reachable in this range",
            reach, reach == 1 ? "" : "s");
        t.reach = hint;
    }
    return t;
}
float fxlTravelSnap_(const FxlTravel& t, float v)
{
    if (t.stepped) {
        v = uf8::snapToStep(v,
            static_cast<float>(t.pStep));
    }
    return v;
}
// Bipolar hint — non-binding nudge toward 0.5.
bool fxlShowCentre_(bool bipolar, double defaultNorm)
{
    return bipolar && std::abs(defaultNorm - 0.5) > 0.01;
}

// ---- the curve editor ("Advanced…" / "Knob travel…") -------------------------------
// It works on the target openCurveEditor_ was handed (g_curveEditorTarget): a
// UC1 slot, a UF8 V-Pot or a UF1 V-Pot.
// Range 0.01..4.0 so a JSFX param can be dialled right down for ultra-fine control.
void fxlCurveSetSensitivity_(double sens)
{
    if (sens < 0.01) sens = 0.01; else if (sens > 4.0) sens = 4.0;
    g_curveEditorTarget.setSensitivity(static_cast<float>(sens));
}
std::string fxlCurveSteppedText_(int numSteps, double pStep)
{
    char info[160];
    snprintf(info, sizeof(info),
        "Stepped parameter — %d values (~%.3f per step). "
        "Curve disabled; Min/Max snap to the step grid.",
        numSteps, pStep);
    return info;
}
// Where a value stands on the canvas, bottom 0 to top 1: within the slot's
// [rangeMin..rangeMax] envelope. Without this rescale a tight range (e.g.
// Min=0, Max=0.5) would paint Linear as a flat-ish shallow line instead of the
// 45° diagonal users expect.
float fxlCurveCanvasNorm_(const uf8::KnobTravel& sl, float v)
{
    const float kSpan = sl.rangeMax - sl.rangeMin;
    const bool  kSpanOk = (kSpan > 1e-6f);
    if (!kSpanOk) return 0.5f;
    return (v - sl.rangeMin) / kSpan;
}
namespace {
// A place on the canvas as a point of the curve. `t` across, `vNorm` up, both
// 0..1. v is stored in absolute param-space [0..1] but DISPLAYED normalised
// within [rangeMin..rangeMax]: the canvas top edge is rangeMax, the bottom edge
// rangeMin. X is clamped away from 0/1 so the endpoints stay implicit.
std::pair<float, float> fxlCurvePointAt_(const uf8::KnobTravel& sl, float t, float vNorm)
{
    if (t < 0.01f)    t = 0.01f;
    if (t > 0.99f)    t = 0.99f;
    if (vNorm < 0.0f) vNorm = 0.0f;
    if (vNorm > 1.0f) vNorm = 1.0f;
    const float kSpan = sl.rangeMax - sl.rangeMin;
    const bool  kSpanOk = (kSpan > 1e-6f);
    const float v = kSpanOk ? sl.rangeMin + vNorm * kSpan : sl.rangeMin;
    return {t, v};
}
} // namespace
// A click on empty canvas adds a point there, kept sorted by X.
void fxlCurveAddPoint_(const uf8::KnobTravel& sl, float t, float vNorm)
{
    const auto [pt, pv] = fxlCurvePointAt_(sl, t, vNorm);
    auto pts = sl.curvePoints;
    pts.emplace_back(pt, pv);
    std::sort(pts.begin(), pts.end(),
              [](const auto& a, const auto& b) {
                  return a.first < b.first;
              });
    g_curveEditorTarget.setCurvePoints(std::move(pts));
}
// A point dragged to another place. Sorted by X to keep the piecewise-linear
// walk monotonic; hands back the index the point has after the sort, to keep
// dragging coherent.
int fxlCurveMovePoint_(const uf8::KnobTravel& sl, int idx, float t0, float vNorm)
{
    if (idx < 0 || idx >= static_cast<int>(sl.curvePoints.size())) return idx;
    const auto [t, v] = fxlCurvePointAt_(sl, t0, vNorm);
    auto pts = sl.curvePoints;
    pts[idx] = { t, v };
    std::sort(pts.begin(), pts.end(),
              [](const auto& a, const auto& b) {
                  return a.first < b.first;
              });
    // After sort, the dragged index may have moved — re-find it by
    // matching (t, v) to keep dragging coherent.
    for (size_t i = 0; i < pts.size(); ++i) {
        if (pts[i].first == t && pts[i].second == v) {
            idx = static_cast<int>(i);
            break;
        }
    }
    g_curveEditorTarget.setCurvePoints(std::move(pts));
    return idx;
}
// A right click on a point removes it.
void fxlCurveRemovePoint_(const uf8::KnobTravel& sl, int idx)
{
    if (idx < 0 || idx >= static_cast<int>(sl.curvePoints.size())) return;
    auto pts = sl.curvePoints;
    pts.erase(pts.begin() + idx);
    g_curveEditorTarget.setCurvePoints(std::move(pts));
}
// Preset row. Curves are expressed in absolute param-space y (not
// relative to range envelope), so users tweaking Min/Max afterwards
// get a sensible result without auto-rescaling the points.
void fxlCurvePreset_(const uf8::KnobTravel& sl, int which)
{
    // Bipolar targets (e.g. Pan) get Log/Exp shapes that mirror around
    // 0.5 — fine control at the centre and rush to the extremes, or
    // vice versa — instead of the one-sided unipolar bend. Checked at
    // click time so a polarity flip in the parent menu takes effect
    // without re-opening the popup. Frank 2026-05-26.
    const bool bipolar = g_curveEditorTarget.isBipolar
                            && g_curveEditorTarget.isBipolar();
    if (which == kFxlCurveLinear) {
        g_curveEditorTarget.setCurvePoints({});
    } else if (which == kFxlCurveLog) {
        const float a = sl.rangeMin;
        const float b = sl.rangeMax;
        std::vector<std::pair<float, float>> pts;
        if (bipolar) {
            // Mirrored around 0.5 — gentle ramp near centre, coarse at
            // the edges. Useful when fine control near the extremes is
            // less important than feel near the neutral position.
            const float c = a + (b - a) * 0.5f;
            pts = {
                {0.25f, a + (b - a) * 0.30f},
                {0.50f, c},
                {0.75f, a + (b - a) * 0.70f},
            };
        } else {
            pts = {
                {0.25f, a + (b - a) * 0.55f},
                {0.50f, a + (b - a) * 0.80f},
                {0.75f, a + (b - a) * 0.93f},
            };
        }
        g_curveEditorTarget.setCurvePoints(std::move(pts));
    } else if (which == kFxlCurveExp) {
        const float a = sl.rangeMin;
        const float b = sl.rangeMax;
        std::vector<std::pair<float, float>> pts;
        if (bipolar) {
            // Mirrored — rushes to the extremes early, leaving fine
            // control concentrated around 0.5. Pan / mid-range freq
            // sweeps feel right with this shape.
            const float c = a + (b - a) * 0.5f;
            pts = {
                {0.25f, a + (b - a) * 0.10f},
                {0.50f, c},
                {0.75f, a + (b - a) * 0.90f},
            };
        } else {
            pts = {
                {0.25f, a + (b - a) * 0.07f},
                {0.50f, a + (b - a) * 0.20f},
                {0.75f, a + (b - a) * 0.45f},
            };
        }
        g_curveEditorTarget.setCurvePoints(std::move(pts));
    } else if (which == kFxlCurveResetAll) {
        g_curveEditorTarget.setCurvePoints({});
        if (g_curveEditorTarget.supportsSensitivity) {
            g_curveEditorTarget.setSensitivity(1.0f);
        }
    }
}

// ---- the feel presets' menu ---------------------------------------------------------
// A slot's line: "3: Smooth" or "3: (empty)".
std::string fxlFeelSlotLabel_(int i)
{
    const auto& presets = feel_presets::get();
    char lbl[96];
    if (presets[i].used)
        snprintf(lbl, sizeof(lbl), "%d: %s",
                 i + 1, presets[i].name.c_str());
    else
        snprintf(lbl, sizeof(lbl), "%d: (empty)",
                 i + 1);
    return lbl;
}
// "Save feel to" a slot. True: the slot is empty, so a name is asked for first
// (the prompt is staged, fxlFeelNameCommit_ saves).
bool fxlFeelSave_(int i, const feel_presets::KnobFeel& current)
{
    const auto& presets = feel_presets::get();
    if (presets[i].used) {
        // Overwrite in place, keeping the slot's name — no rename
        // dialog. The dialog path didn't reliably overwrite an
        // already-used slot, so the old feel came back on Apply
        // (Frank 2026-06-02).
        feel_presets::KnobFeel nf = current;
        nf.name = presets[i].name;
        feel_presets::set(i, nf);
        return false;
    }
    requestFeelSave_(i, current, "");
    return true;
}
// Enter in "Preset name (Enter to save):". True: saved; an empty name saves nothing.
bool fxlFeelNameCommit_()
{
    if (g_feelNamePrompt.slot >= 0 && g_feelNamePrompt.buf[0]) {
        g_feelNamePrompt.pending.name = g_feelNamePrompt.buf;
        feel_presets::set(g_feelNamePrompt.slot, g_feelNamePrompt.pending);
        return true;
    }
    return false;
}

// ---- a push / step cycle's list ---------------------------------------------------
// Discrete-options probe: option count (>=2) for a param, or
// 0 when it has none (continuous → useless in a cycle, the
// value would just sit there). Uses live FX step sizes; falls
// back to the snapshot's wasEnum flag when no instance is
// loaded. `pStepOut` is the normalised step between options.
// `ceiling`: more than 64 options is a continuous parameter, not an option list
// (the UF8's and the UF1's lists; ⇨ the UC1's has never had that ceiling).
int fxlStepOptionCount_(const EditingFx& fx, const UserPluginMap* editing, int p, double& pStepOut, bool ceiling)
{
    pStepOut = 1.0;
    if (fx.ok) {
        double s=0.0, a=0.0, b=0.0; bool isT=false;
        if (!TrackFX_GetParameterStepSizes(fx.tr, fx.fxIdx, p,
                &s, &a, &b, &isT))
            return 0;
        if (isT) { pStepOut = 1.0; return 2; }   // on/off
        if (s > 0.0 && s < 1.0) {
            const int n = uf8::numStepsFor(static_cast<float>(s));
            // Same ceiling as hudParamOptions_: a reported step size does
            // not make a continuous parameter an option list.
            if (ceiling && n > 64) return 0;
            pStepOut = s;
            return n;
        }
        return 0;
    }
    if (editing)
        for (const auto& pi : editing->paramSnapshot)
            if (pi.vst3Param == p) return pi.wasEnum ? 2 : 0;
    return 0;
}
// The list as shown. The bound param's discrete options (if any): an empty
// stored list + a discrete bound param shows ALL options as a checkbox list
// (the "untick to exclude" view), so they're visible + reorderable from the
// start; the first edit materialises this into the stored steps.
FxlStepList fxlStepList_(const EditingFx& fx, const UserPluginMap* editing, int boundParam, bool uc1,
                         std::vector<uf8::PushStep> stored)
{
    FxlStepList l;
    l.boundParam = boundParam;
    l.uc1        = uc1;
    l.stored     = !stored.empty();
    l.boundOpts  = (boundParam >= 0) ? fxlStepOptionCount_(fx, editing, boundParam, l.boundStep, /*ceiling*/ !uc1) : 0;
    l.boundDiscrete = l.boundOpts >= 2;
    l.view = std::move(stored);
    if (l.view.empty() && l.boundDiscrete) {
        for (int i = 0; i < l.boundOpts; ++i) {
            float nrm = static_cast<float>(i * l.boundStep);
            if (nrm > 1.0f) nrm = 1.0f;
            l.view.push_back(uf8::PushStep{boundParam, nrm, true});
        }
    }
    return l;
}
// What an edited list is stored as. The UC1's: if it's exactly the bound
// param's options, all enabled in natural order, revert to auto-cycle (store
// nothing) so "all on" stays the lightweight default. On UF8/UF1 an empty list
// means something else entirely, so there the list is stored as it is.
std::vector<uf8::PushStep> fxlStepCommit_(const FxlStepList& l, std::vector<uf8::PushStep> v)
{
    if (!l.uc1) return v;
    const int mapped = l.boundParam;
    bool canonical = l.boundDiscrete
        && static_cast<int>(v.size()) == l.boundOpts;
    if (canonical) {
        for (int i = 0; i < static_cast<int>(v.size()); ++i) {
            float nrm = static_cast<float>(i * l.boundStep);
            if (nrm > 1.0f) nrm = 1.0f;
            const auto& s = v[i];
            const float dn = s.norm > nrm ? s.norm - nrm
                                          : nrm - s.norm;
            if (s.vst3Param != mapped || !s.enabled
                || dn > 1e-4f) { canonical = false; break; }
        }
    }
    return canonical ? std::vector<uf8::PushStep>{} : v;
}
// A line of the list: the value's text for a step of the control's own
// parameter, "<param> = <value>" for a macro step (a param other than the bound
// one, `foreign`).
std::string fxlStepRowText_(const EditingFx& fx, const UserPluginMap* editing, const FxlStepList& l,
                            const uf8::PushStep& st, bool* foreign)
{
    *foreign = (l.boundParam < 0) || st.vst3Param != l.boundParam;
    char pn[96] = {0};
    if (*foreign && editing)
        paramNameFor_(*editing, fx, st.vst3Param,
                      pn, sizeof(pn));
    char vb[64] = {0};
    if (fx.ok)
        TrackFX_FormatParamValueNormalized(fx.tr, fx.fxIdx,
            st.vst3Param, st.norm, vb, sizeof(vb));
    char disp[180];
    if (*foreign)
        snprintf(disp, sizeof(disp), "%s = %s",
                 pn[0] ? pn : "(param)", vb[0] ? vb : "?");
    else
        snprintf(disp, sizeof(disp), "%s",
                 vb[0] ? vb : "(option)");
    return disp;
}
// A step of a stepless bound parameter was added by hand, one value at a time,
// so it goes the same way, and so does a macro step. The options of a stepped
// one are the parameter's own: those are unticked, not removed.
bool fxlStepRemovable_(const FxlStepList& l, bool foreign)
{
    return foreign || !l.boundDiscrete;
}
// The list after the line `dragFrom` was dropped on the line `dragTo`.
std::vector<uf8::PushStep> fxlStepMoved_(const std::vector<uf8::PushStep>& view, int dragFrom, int dragTo)
{
    std::vector<uf8::PushStep> v = view;
    if (!(dragFrom >= 0 && dragTo >= 0 && dragFrom != dragTo
          && dragFrom < static_cast<int>(view.size())))
        return v;
    uf8::PushStep moved = v[dragFrom];
    v.erase(v.begin() + dragFrom);
    int dst = dragTo > dragFrom ? dragTo - 1 : dragTo;
    if (dst < 0) dst = 0;
    if (dst > static_cast<int>(v.size()))
        dst = static_cast<int>(v.size());
    v.insert(v.begin() + dst, moved);
    return v;
}
// The button under a list that has stored steps.
const char* fxlStepResetLabel_(const FxlStepList& l)
{
    return (l.uc1 && l.boundDiscrete) ? "Reset (cycle all)" : "Clear steps";
}
// "+ Add step": its picker starts anew when another control's menu is opened.
// `addKey` names the control (a UC1 link index, or a number of its own for a
// UF8 V-Pot and a UF1 soft-key).
void fxlStepAddFor_(int addKey)
{
    if (g_fxlAddLinkIdx != addKey) {
        g_fxlAddLinkIdx   = addKey;
        g_fxlAddParam     = -1;
        g_fxlAddNorm      = 0.5f;
        g_fxlAddFilter[0] = '\0';
    }
}
// The closed text of its parameter list.
std::string fxlStepAddPreview_(const EditingFx& fx, const UserPluginMap* editing)
{
    char curPName[96] = {0};
    if (g_fxlAddParam >= 0 && editing)
        paramNameFor_(*editing, fx, g_fxlAddParam,
                      curPName, sizeof(curPName));
    return g_fxlAddParam >= 0 ? (curPName[0] ? curPName : "(param)")
                              : "Choose param\xE2\x80\xA6";
}
// The list's lines: the parameters a step can be made of that the search
// leaves (every word of it), a thousand at most.
std::vector<std::pair<int, std::string>> fxlStepAddParams_(const EditingFx& fx, const UserPluginMap* editing)
{
    std::vector<std::pair<int, std::string>> out;
    const int pcount = editing
        ? paramCountFor_(*editing, fx) : 0;
    auto icontains = [](const char* hay, const char* needle) {
        if (!needle || !needle[0]) return true;
        if (!hay) return false;
        // Additive: every whitespace token must be present.
        return searchAllTokensCI_(
            searchTokensLower_(needle), hay);
    };
    int shown = 0;
    for (const auto& ent :
             stepParamsFor_(fx, editing, pcount)) {
        const char* pn = ent.second.c_str();
        if (shown >= 1024) break;
        if (!icontains(pn, g_fxlAddFilter)) continue;
        ++shown;
        out.push_back(ent);
    }
    return out;
}
// Value picker — the discrete options of the chosen param, or with a live FX
// the value a stepless one has now.
FxlStepAddOpts fxlStepAddOpts_(const EditingFx& fx, const UserPluginMap* editing, bool ceiling)
{
    FxlStepAddOpts o;
    if (g_fxlAddParam < 0) return o;
    double pStep = 1.0;
    const int numSteps = fxlStepOptionCount_(fx, editing, g_fxlAddParam, pStep, ceiling);
    if (numSteps >= 2) {
        for (int i = 0; i < numSteps; ++i) {
            float nrm = static_cast<float>(i * pStep);
            if (nrm > 1.0f) nrm = 1.0f;
            char vbuf[64] = {0};
            if (fx.ok)
                TrackFX_FormatParamValueNormalized(fx.tr,
                    fx.fxIdx, g_fxlAddParam, nrm,
                    vbuf, sizeof(vbuf));
            o.options.emplace_back(nrm, vbuf[0] ? vbuf
                                                : (i == 0 ? "OFF" : "ON"));
        }
    } else if (fx.ok) {
        // Stepless: the value it has now. Set it in the plug-in's
        // window, add it, set the next one.
        o.current     = true;
        o.currentNorm = static_cast<float>(
            TrackFX_GetParamNormalized(fx.tr, fx.fxIdx,
                                       g_fxlAddParam));
        char vbuf[64] = {0};
        TrackFX_FormatParamValueNormalized(fx.tr, fx.fxIdx,
            g_fxlAddParam, o.currentNorm, vbuf, sizeof(vbuf));
        char cid[112];
        snprintf(cid, sizeof(cid),
                 "Add current value (%s)",
                 vbuf[0] ? vbuf : "?");
        o.currentText = cid;
    }
    return o;
}

// ---- the UC1 view: the "Layer:" row, the off-face list, EXT FUNCS ---------------
// Beside "Copy from Normal": how the layer being edited is reached on the
// keyboard. Not asked on the Normal layer.
const char* fxlLayerHint_()
{
    return (g_fxLearnEditLayer == uf8::FxLayer::Option)
               ? "(hold Option on the keyboard)"
         : (g_fxLearnEditLayer == uf8::FxLayer::Control)
               ? "(hold Control on the keyboard)"
               : "(hold Control+Option on the keyboard)";
}
// "Unbind all?" for the UC1: what it asks, and what "Unbind all" then does.
std::string fxlUc1UnbindAllText_()
{
    const int L = g_fxLearnEditLayer;
    const char* name = (L == uf8::FxLayer::Option)  ? "Option"
                     : (L == uf8::FxLayer::Control) ? "Control"
                     : (L == uf8::FxLayer::ControlOption) ? "Ctrl+Opt"
                     : "Normal";
    std::string txt = std::string("Empty the UC1 ") + name
                    + " layer of this plug-in?";
    if (L == uf8::FxLayer::Normal)
        txt += " This empties the Option, Control and Ctrl+Opt layers too.";
    return txt;
}
void fxlUc1UnbindAll_()
{
    guardedEditorAction_("Unbind all", [&] {
        g_listeningLinkIdx = -1;
        uc1ClearLayer_(g_editingMatch); });
}
void fxlUf8UnbindAll_()
{
    guardedEditorAction_("Unbind all", [&] {
        g_listeningUf8.clear();
        uf8ClearAll_(g_editingMatch); });
}
void fxlUf1UnbindAll_()
{
    guardedEditorAction_("Unbind all", [&] {
        uf1ClearAll_(g_editingMatch); });
}

// SSL 360 Link slots with NO control on the UC1 face — Fader, Pan, the
// quick-access buttons, Comp Mix, SAT, GRP… They bind legitimately but
// never appear on the mockup, so before this there was no way to see or
// clear a stray one (Frank's Comp Mix double-bound to the LMF Freq param
// — invisible, un-clearable). Every off-face normal-layer binding, with what
// its line says. on-face = the linkIdx has a control in kUc1Controls for this
// domain (the same table the schematic draws from).
struct FxlOffFace {
    int         linkIdx = -1;
    std::string row;       // "    Comp Mix  ->  LC Mix"
};
std::vector<FxlOffFace> fxlOffFace_(const UserPluginMap* editing, const PluginMap* topo, const EditingFx& fx)
{
    std::vector<FxlOffFace> out;
    auto onFace = [&](int li) { return linkIdxOnUc1Face_(editing->domain, li); };
    std::vector<int> offFace;
    for (const auto& slt : editing->slots) {
        if (slt.vst3Param < 0) continue;      // base layer unbound
        if (onFace(slt.linkIdx)) continue;    // shown on the face already
        offFace.push_back(slt.linkIdx);
    }
    char pn[128];
    for (int li : offFace) {
        const LinkSlot* bs = findSlotByLinkIdx(*topo, li);
        int vp = -1;
        for (const auto& slt : editing->slots)
            if (slt.linkIdx == li) { vp = slt.vst3Param; break; }
        pn[0] = 0;
        if (vp >= 0) paramNameFor_(*editing, fx, vp, pn, sizeof(pn));
        char row[256];
        snprintf(row, sizeof(row), "    %s  ->  %s",
                 (bs && bs->name) ? bs->name : "(slot)",
                 pn[0] ? pn : "(bound)");
        out.push_back({li, row});
    }
    return out;
}
// "Clear" on a line of it: the WHOLE slot (all layers), independent of the
// held-modifier edit layer — this is a removal, not an overlay tweak.
void fxlOffFaceClear_(int li)
{
    const int savedLayer = g_fxLearnEditLayer;
    g_fxLearnEditLayer = uf8::FxLayer::Normal;
    if (g_listeningLinkIdx == li) g_listeningLinkIdx = -1;
    unbindSlot_(li);
    g_fxLearnEditLayer = savedLayer;
}

// EXT FUNCS, the slot's "Learn": click, then move the parameter on the plug-in.
// A second click cancels. Exclusive with the UC1 / UF8 / UF1 listens (22.09.).
void fxlExtToggleLearn_(int slot)
{
    const bool armed = (g_listeningExt == slot);
    g_listeningExt = armed ? -1 : slot;
    g_listeningLinkIdx = -1;
    g_listeningUf8.clear();
    g_listeningUf1.clear();
}
// The closed text of a slot's parameter list.
std::string fxlExtPreview_(const UserPluginMap* editing, int slot)
{
    const auto& e = editing->extFuncs[slot];
    std::string curLabel = "(none)";
    if (e.vst3Param >= 0) {
        curLabel = "#" + std::to_string(e.vst3Param);
        for (const auto& pi : editing->paramSnapshot)
            if (pi.vst3Param == e.vst3Param) { curLabel = pi.name; break; }
    }
    return curLabel;
}

// ---- listening: ESC, the click-and-turn polls, the layer being edited ----------
// One control listens at a time (UC1, EXT FUNCS, UF8, UF1): arming one clears
// the others. Both settings windows end a listen and poll for the wiggle through
// these, once per pass of a pane that shows the editor.
bool fxlAnyListen_()
{
    return g_listeningLinkIdx >= 0 || g_listeningUf8.active() || g_listeningUf1.active()
        || g_listeningExt >= 0;
}
// ESC.
void fxlCancelListens_()
{
    g_listeningLinkIdx = -1;
    g_listeningUf8.clear();
    g_listeningUf1.clear();
    g_listeningExt = -1;
}
// `topo`: the map's canonical layout, null for a map without a UC1 domain.
void fxlListenPolls_(const UserPluginMap* editing, const PluginMap* topo)
{
    // Click-and-turn: while listening, poll REAPER's GetLastTouchedFX
    // and bind the touched param to the listening slot if the touched
    // FX's name contains our editing match. Snapshot baseline whenever
    // listening just started or auto-advanced so prior touches don't
    // auto-bind on entry.
    if (g_listeningLinkIdx >= 0 && g_listeningLinkIdx != g_listeningPrevIdx) {
        int t = -1, f = -1, p = -1;
        if (GetLastTouchedFX(&t, &f, &p)) {
            g_lastTouchedTr = t; g_lastTouchedFx = f; g_lastTouchedParam = p;
        } else {
            g_lastTouchedTr = -1; g_lastTouchedFx = -1; g_lastTouchedParam = -1;
        }
    }
    g_listeningPrevIdx = g_listeningLinkIdx;

    if (g_listeningLinkIdx >= 0) {
        int t = -1, f = -1, p = -1;
        if (GetLastTouchedFX(&t, &f, &p)) {
            const bool changed = (t != g_lastTouchedTr ||
                                  f != g_lastTouchedFx ||
                                  p != g_lastTouchedParam);
            if (changed) {
                MediaTrack* tr = nullptr;
                if (t == 0)      tr = GetMasterTrack(nullptr);
                else if (t > 0)  tr = GetTrack(nullptr, t - 1);
                if (tr) {
                    char fxName[256] = {};
                    if (uf8::fxIdentityName(tr, f, fxName, sizeof(fxName)) &&
                        fxIsMapNamed_(tr, f, editing->match))
                    {
                        bindSlot_(g_listeningLinkIdx, p);
                        if (topo) autoAdvanceListening_(*topo);
                    }
                }
                g_lastTouchedTr = t; g_lastTouchedFx = f; g_lastTouchedParam = p;
            }
        }
    }

    // ⇨ EXT FUNCS, CLICK AND WIGGLE (Frank 22.09.: "wie die andern Potis und
    // Buttons auch"). Same poll shape as the UC1 listen above: baseline on the
    // arm edge, the next change of the last-touched param on THIS plug-in binds.
    // One slot per click, no advance. An empty name takes the param's name.
    {
        static int sExtPrev = -1;
        static int sExtTr = -1, sExtFx = -1, sExtP = -1;
        static std::string sExtMatch;
        if (g_listeningExt >= 0 && g_listeningExt != sExtPrev) {
            if (!GetLastTouchedFX(&sExtTr, &sExtFx, &sExtP)) { sExtTr = sExtFx = sExtP = -1; }
            sExtMatch = editing->match;
        }
        // Armed on one map, never binds into another (list pick, follow, import).
        if (g_listeningExt >= 0 && editing->match != sExtMatch) g_listeningExt = -1;
        sExtPrev = g_listeningExt;
        int t = -1, f = -1, p = -1;
        if (g_listeningExt >= 0 && GetLastTouchedFX(&t, &f, &p)
            && (t != sExtTr || f != sExtFx || p != sExtP)) {
            sExtTr = t; sExtFx = f; sExtP = p;
            MediaTrack* tr = (t == 0) ? GetMasterTrack(nullptr)
                           : (t > 0)  ? GetTrack(nullptr, t - 1) : nullptr;
            char fxName[256] = {};
            if (tr && uf8::fxIdentityName(tr, f, fxName, sizeof(fxName))
                && fxIsMapNamed_(tr, f, editing->match)) {
                const int slot = g_listeningExt;
                std::string nm = editing->extFuncs[slot].name;
                if (nm.empty()) {
                    char pn[256] = {};
                    TrackFX_GetParamName(tr, f, p, pn, sizeof(pn));
                    nm = pn;
                }
                g_listeningExt = -1;
                setExtFunc_(slot, nm, p);
            }
        }
    }

    // Same click-and-turn polling for the UF8 listen state. Mutually
    // exclusive with the UC1 listen above (clicking a UF8 control clears
    // g_listeningLinkIdx, and vice versa).
    static int s_uf8PrevKind = -1, s_uf8PrevStrip = -1, s_uf8PrevBank = -1;
    const bool uf8ListenChanged =
        g_listeningUf8.kind  != s_uf8PrevKind  ||
        g_listeningUf8.strip != s_uf8PrevStrip ||
        g_listeningUf8.bank  != s_uf8PrevBank;
    if (g_listeningUf8.active() && uf8ListenChanged) {
        int t = -1, f = -1, p = -1;
        if (GetLastTouchedFX(&t, &f, &p)) {
            g_lastTouchedTr = t; g_lastTouchedFx = f; g_lastTouchedParam = p;
        } else {
            g_lastTouchedTr = -1; g_lastTouchedFx = -1; g_lastTouchedParam = -1;
        }
    }
    s_uf8PrevKind  = g_listeningUf8.kind;
    s_uf8PrevStrip = g_listeningUf8.strip;
    s_uf8PrevBank  = g_listeningUf8.bank;

    if (g_listeningUf8.active()) {
        int t = -1, f = -1, p = -1;
        if (GetLastTouchedFX(&t, &f, &p)) {
            const bool changed = (t != g_lastTouchedTr ||
                                  f != g_lastTouchedFx ||
                                  p != g_lastTouchedParam);
            if (changed) {
                MediaTrack* tr = nullptr;
                if (t == 0)      tr = GetMasterTrack(nullptr);
                else if (t > 0)  tr = GetTrack(nullptr, t - 1);
                if (tr) {
                    char fxName[256] = {};
                    if (uf8::fxIdentityName(tr, f, fxName, sizeof(fxName)) &&
                        fxIsMapNamed_(tr, f, editing->match))
                    {
                        bindUf8_(g_listeningUf8.kind,
                                 g_listeningUf8.strip,
                                 g_listeningUf8.bank, p,
                                 reasixty_uf8LearnAsToggle());
                        g_listeningUf8.clear();
                    }
                }
                g_lastTouchedTr = t; g_lastTouchedFx = f; g_lastTouchedParam = p;
            }
        }
    }

    // Same click-and-turn polling for the UF1 listen state (v11). Identical
    // shape to the UF8 block above: on ARM, snapshot the current last-touched
    // param so a stale one can't bind instantly; then bind on the first change
    // that lands on this map's plug-in.
    {
        static int  s_uf1PrevPos = -1;
        static bool s_uf1PrevSk  = false;
        const bool listenChanged = (g_listeningUf1.pos      != s_uf1PrevPos ||
                                    g_listeningUf1.softKeys != s_uf1PrevSk);
        if (g_listeningUf1.active() && listenChanged) {
            int t = -1, f = -1, p = -1;
            if (GetLastTouchedFX(&t, &f, &p)) {
                g_lastTouchedTr = t; g_lastTouchedFx = f; g_lastTouchedParam = p;
            } else {
                g_lastTouchedTr = -1; g_lastTouchedFx = -1; g_lastTouchedParam = -1;
            }
        }
        s_uf1PrevPos = g_listeningUf1.pos;
        s_uf1PrevSk  = g_listeningUf1.softKeys;

        if (g_listeningUf1.active()) {
            int t = -1, f = -1, p = -1;
            if (GetLastTouchedFX(&t, &f, &p)) {
                const bool changed = (t != g_lastTouchedTr ||
                                      f != g_lastTouchedFx ||
                                      p != g_lastTouchedParam);
                if (changed) {
                    MediaTrack* tr = nullptr;
                    if (t == 0)      tr = GetMasterTrack(nullptr);
                    else if (t > 0)  tr = GetTrack(nullptr, t - 1);
                    if (tr) {
                        char fxName[256] = {};
                        if (uf8::fxIdentityName(tr, f, fxName, sizeof(fxName)) &&
                            fxIsMapNamed_(tr, f, editing->match))
                        {
                            bindUf1_(g_listeningUf1.softKeys,
                                     g_listeningUf1.pos, p);
                            g_listeningUf1.clear();
                        }
                    }
                    g_lastTouchedTr = t; g_lastTouchedFx = f; g_lastTouchedParam = p;
                }
            }
        }
    }
}

// The layer the schematic edits, settled once per pass. `mockup`: the surface
// shown. `busy`: something in the window is being typed into or dragged.
// UC1-ONLY: the modifier layers were removed from UF8, so the UF8 editor
// (mockup 1) shows no tabs and edits the base mapping only. Force the edit layer
// back to Normal there so a layer left selected from a prior UC1 edit doesn't
// leak into the (now base-only) UF8 mutators. Same for the UF1 editor (mockup
// 2): an explicit UF1 map is layer-free by design (v11).
void fxlEditLayerTick_(int mockup, bool busy)
{
    if (mockup == 1 || mockup == 2) {
        g_fxLearnEditLayer = uf8::FxLayer::Normal;
        return;
    }
    // Switch layers by TAPPING the modifier, like a toggle (Frank
    // 2026-07-21): tap Ctrl / Opt / Ctrl+Opt to jump to that overlay, tap the
    // SAME combo again to drop back to Normal — so you never have to reach for
    // the Normal radio. Edge-triggered on ENGAGING more modifiers (live layer
    // rising above the previous frame's), which means: (a) releasing never
    // toggles, so a rename — whose native dialog releases the modifier — keeps
    // the layer you switched to; and (b) a staggered Ctrl-then-Opt climbs to
    // Ctrl+Opt instead of stopping on whichever key landed first. Uses the same
    // live resolver the HUD badge reads, so a DISABLED layer (enable toggle
    // off) reports Normal and can't be tabbed to. Radios still work manually.
    // Held while something in the window is active — same suppression as the
    // soft-key bank row (settingsEditorBusy_): renaming a map or a parameter
    // must not tab the editor onto another layer mid-word.
    static int s_prevLiveLayer = uf8::FxLayer::Normal;
    const int liveLayer = reasixty_fxLearnActiveLayer();
    if (liveLayer > s_prevLiveLayer && !busy
        && liveLayer > uf8::FxLayer::Normal && liveLayer < kNumFxLayers) {
        g_fxLearnEditLayer = (g_fxLearnEditLayer == liveLayer)
                           ? uf8::FxLayer::Normal : liveLayer;
    }
    s_prevLiveLayer = liveLayer;
}

// ---- which map the editor is on ---------------------------------------------------
// Live-follow the focused FX (Frank 2026-06-20, "Learn FX soll
// immer mit aktivem FX laden"): switch the editor's map + instance to
// the plug-in you're looking at. Edge-triggered on the resolved
// (track, fx) changing — manual map / instance selection still sticks
// between changes instead of snapping back every frame. Once per pass of a
// pane that shows the editor.
//
// GetFocusedFX2 alone is NOT enough: the moment the Settings/ReaImGui
// window takes focus its "focused FX" bit clears, so opening FX Learn
// would see nothing. Fall back to GetLastTouchedFX, which persists the
// last plug-in the user actually interacted with = the "active FX".
void fxlFollowActiveFx_()
{
    MediaTrack* ftr = nullptr;
    int fxIdx = -1, trIdxKey = -2;   // -1 = master, >=0 track
    // Accept only FX that resolve to a USER map (the editable kind).
    // ⇨ AN UNMAPPED PLUG-IN IS STILL THE ACTIVE PLUG-IN. This used to
    // require a user map, so the editor skipped straight past whatever
    // you were actually looking at and sat on the last map you had open
    // — which the user never chose, it was simply still there (Frank
    // 2026-09-03: "Ich war NIE absichtlich auf FG-Dyn … er soll doch
    // bitte einfach DAS plugin anzeigen, das aktiv ist, gemappt oder
    // nicht"). Accept any FX with an identity; the caller decides what
    // to do with one that has no map.
    auto tryFx = [&](MediaTrack* tr, int fx, int keyIdx) -> bool {
        if (!tr || fx < 0) return false;
        if (!ValidatePtr2(nullptr, tr, "MediaTrack*")) return false;
        if (fx >= TrackFX_GetCount(tr)) return false;
        char nm[512] = {0};
        if (!uf8::fxIdentityName(tr, fx, nm, sizeof(nm))) return false;
        ftr = tr; fxIdx = fx; trIdxKey = keyIdx; return true;
    };
    // 0) The FX the SURFACE is currently driving (rea-sixty's "active
    //    FX": focused CS/BC domain on the focused track + instance
    //    cycle). This is what "aktive FX" means here — it's defined even
    //    with no plug-in window open and no REAPER focus.
    MediaTrack* actTr = nullptr; int actFx = -1, actKey = -2;
    {
        int aTr = -2, aFx = -1;
        if (reasixty_activeFocusedFx(&aTr, &aFx)) {
            MediaTrack* tr = (aTr < 0) ? GetMasterTrack(nullptr)
                                       : GetTrack(nullptr, aTr);
            if (tr) { actTr = tr; actFx = aFx; actKey = aTr; }
        }
    }
    // ⇨ THE HUD'S TARGET, FIRST AND ALONE (Frank 22.09.: "Learn HUD folgt
    // sehr schoen dem ausgewaehlten Plugin, Learn FX nicht wirklich").
    // reasixty_activeFocusedFx IS what the HUD shows (its unmapped
    // override, then the surface's CS/BC or UF8 target). This page had
    // its own ranking on top — a remembered REAPER focus pick (16.09.)
    // and "an open window outranks the surface" (18.09.) — so with any
    // plug-in window open it sat there while the surface and the HUD
    // had moved on. Both rules are gone, with Frank's ok. What is left
    // below only answers when the surface names nothing at all.
    if (actTr) tryFx(actTr, actFx, actKey);
    // 1) REAPER's focused FX.
    if (!ftr) {
        int trNum = -1, itemNum = -1, fxNum = -1;
        if (GetFocusedFX2(&trNum, &itemNum, &fxNum) & 1) {
            MediaTrack* tr = (trNum == 0) ? GetMasterTrack(nullptr)
                           : (trNum > 0)  ? GetTrack(nullptr, trNum - 1)
                                          : nullptr;
            tryFx(tr, fxNum & 0x00FFFFFF, (trNum == 0) ? -1 : trNum - 1);
        }
    }
    // 2) Last-touched FX (persists once a param was moved).
    if (!ftr) {
        int t = -1, f = -1, p = -1;
        if (GetLastTouchedFX(&t, &f, &p)) {
            MediaTrack* tr = (t == 0) ? GetMasterTrack(nullptr)
                           : (t > 0)  ? GetTrack(nullptr, t - 1)
                                      : nullptr;
            tryFx(tr, f & 0x00FFFFFF, t == 0 ? -1 : t - 1);
        }
    }
    // 3) First OPEN FX window (master, then tracks): opening the Settings
    //    window clears GetFocusedFX2, and nothing may have been touched.
    if (!ftr) {
        MediaTrack* mtr = GetMasterTrack(nullptr);
        const int mn = mtr ? TrackFX_GetCount(mtr) : 0;
        for (int i = 0; i < mn && !ftr; ++i)
            if (TrackFX_GetOpen(mtr, i)) tryFx(mtr, i, -1);
        const int tc = CountTracks(nullptr);
        for (int ti = 0; ti < tc && !ftr; ++ti) {
            MediaTrack* tr = GetTrack(nullptr, ti);
            const int n = tr ? TrackFX_GetCount(tr) : 0;
            for (int i = 0; i < n && !ftr; ++i)
                if (TrackFX_GetOpen(tr, i)) tryFx(tr, i, ti);
        }
    }
    // ⛔ THE GUARD HAS TO ASK WHICH PLUG-IN, NOT ONLY WHICH SLOT. A
    // CS/BC Switch (favourite, Copy, Cycle) puts a different plug-in at
    // the SAME track and the SAME fx index, so a position-only guard
    // never fired and the editor sat on the previous plug-in until the
    // user focused something else (Frank 2026-09-09: "erst bei
    // wechsel"). This is the class g_fxIdentityGen exists to warn about.
    static MediaTrack* s_lastFollowTr = nullptr;
    static int         s_lastFollowFx = -1;
    static std::string s_lastFollowId;
    char followId[512] = {0};
    if (ftr && fxIdx >= 0)
        uf8::fxIdentityName(ftr, fxIdx, followId, sizeof(followId));
    if (ftr && fxIdx >= 0
        && (ftr != s_lastFollowTr || fxIdx != s_lastFollowFx
            || s_lastFollowId != followId)) {
        s_lastFollowTr = ftr;
        s_lastFollowFx = fxIdx;
        s_lastFollowId = followId;
        char fxName[512] = {0};
        if (uf8::fxIdentityName(ftr, fxIdx, fxName, sizeof(fxName))) {
            const auto* um = uf8::userMapForFx(ftr, fxIdx);
            g_activeUnmappedFx.clear();
            g_activeFactoryFx.clear();
            g_activeUnmappedTr    = nullptr;
            g_activeUnmappedFxIdx = -1;
            if (!um) {
                // No map OF YOUR OWN: keep the editor where it is, but
                // say what is in front of you. Silently sitting on an
                // unrelated map is what made this look broken.
                char shortNm[512] = {0};
                TrackFX_GetFXName(ftr, fxIdx, shortNm, sizeof(shortNm));
                const std::string rn = reasixty_fxUserRename(ftr, fxIdx);
                const std::string nm = !rn.empty() ? rn
                                     : shortNm[0] ? std::string(shortNm)
                                                  : std::string(fxName);
                // ⛔ userMapForFx ONLY KNOWS USER MAPS. An SSL 4K E
                // has a built-in one, so it landed here and the banner
                // announced "no map yet" and offered to map a factory
                // plug-in — which the Learn-HUD then refuses to arm on
                // ("Factory map — not editable"). Two answers to one
                // question (Frank 2026-09-07).
                if (uf8::lookupBuiltinByKey(uf8::fxPluginKey(ftr, fxIdx))) {
                    g_activeFactoryFx = nm;
                } else {
                    g_activeUnmappedFx    = nm;
                    g_activeUnmappedTr    = ftr;
                    g_activeUnmappedFxIdx = fxIdx;
                }
            }
            if (um) {
                // A map switch ends any listen, as a pick in the list
                // does: armed on the old map it would otherwise bind the
                // new plug-in's params into the old slot's position.
                if (g_editingMatch != um->match) {
                    g_listeningLinkIdx = -1;
                    g_listeningUf8.clear();
                    g_listeningUf1.clear();
                    g_listeningExt = -1;
                }
                g_editingMatch = um->match;
                // `fxName` IS the live original_name here (fxIdentityName
                // returns it) and `um` is the owned map — the one moment
                // the full plug-in name is available to attach. Persists
                // only on first capture; carries the vendor to the
                // exchange. Must not deref `um` after this (save()).
                uf8::user_plugins::captureOriginalName(um->match, fxName);
                SetExtState("ReaSixty", "fxLearnLastMatch",
                            g_editingMatch.c_str(), true);
                char keybuf[32];
                snprintf(keybuf, sizeof(keybuf), "%d:%d",
                         trIdxKey, fxIdx);
                g_fxSelectorKey = keybuf;
            }
        }
    }
    if (!ftr) {
        g_activeUnmappedFx.clear(); g_activeFactoryFx.clear();
        g_activeUnmappedTr = nullptr; g_activeUnmappedFxIdx = -1;
    }
}

// ⛔ THE BANNER IS A QUESTION, AND IT HAS TO NOTICE ITS OWN ANSWER. It is
// written by the follow-detector above, which only re-runs when the
// FOCUSED FX changes — and mapping a plug-in does not change which FX is
// focused. So "no map yet", with its button, stayed standing over an
// editor that was already editing the map it was offering to create
// (Frank 2026-09-16). Re-ask whenever the catalog has moved: one int
// compare per pass, one name lookup per catalog change. NOT folded into
// the detector's key, because that block also switches g_editingMatch —
// every saved binding bumps the generation, and the editor would jump to
// the active plug-in's map mid-edit of another one.
void fxlBannerRecheck_()
{
    static int s_bannerGen = -1;
    const int gen = static_cast<int>(uf8::user_plugins::generation());
    if (gen != s_bannerGen) {
        s_bannerGen = gen;
        if (!g_activeUnmappedFx.empty() && g_activeUnmappedTr
            && g_activeUnmappedFxIdx >= 0
            && ValidatePtr2(nullptr, g_activeUnmappedTr, "MediaTrack*")) {
            char nm[512] = {0};
            if (uf8::fxIdentityName(g_activeUnmappedTr,
                                    g_activeUnmappedFxIdx,
                                    nm, sizeof(nm))
                && userMapAdopting_(g_activeUnmappedTr, g_activeUnmappedFxIdx)) {
                g_activeUnmappedFx.clear();
            }
        }
    }
}

// Restore last-edited map from ExtState when no map is active
// (fresh Settings-open, or user returned from a deleted map).
// Fall back to the first catalog entry if the persisted match
// no longer exists (deletion, rename via Import, etc.). The catalog holds a map.
void fxlEnsureEditingMatch_()
{
    const auto& cat = user_plugins::get();
    if (g_editingMatch.empty()) {
        const char* saved = GetExtState("ReaSixty", "fxLearnLastMatch");
        std::string candidate = (saved && *saved) ? saved : "";
        bool found = false;
        for (const auto& m : cat.maps) {
            if (m.match == candidate) { found = true; break; }
        }
        if (!found) candidate = cat.maps.front().match;
        g_editingMatch = candidate;
        SetExtState("ReaSixty", "fxLearnLastMatch",
                    g_editingMatch.c_str(), true);
    }
}

// ---- "New User Plug-in Map" ---------------------------------------------------------
// The installed plug-ins grouped by vendor, alphabetical, as the buckets are
// prebuilt on load/reload; with a filter only what it leaves, and no vendor
// without a surviving entry (no empty tree nodes). `fx`: indices into
// g_installedFx.
struct FxlPickerVendor {
    const std::string*  name = nullptr;
    std::vector<size_t> fx;
};
std::vector<FxlPickerVendor> fxlNewPickerRows_(const char* filter, bool* filteringOut)
{
    std::vector<FxlPickerVendor> out;
    // Case-insensitive substring match.
    // Additive — "fabfilter pro q" matches "FabFilter Pro-Q 4" etc.
    const auto fltToks = searchTokensLower_(filter);
    if (g_pickerBuckets.empty() && !g_installedFx.empty())
        rebuildPickerBuckets_();
    const bool filtering = !fltToks.empty();
    *filteringOut = filtering;
    for (const auto& dev : g_pickerDevOrder) {
        const auto bit = g_pickerBuckets.find(dev);
        if (bit == g_pickerBuckets.end()) continue;
        FxlPickerVendor v;
        v.name = &dev;
        for (size_t i : bit->second) {
            if (filtering
                && !searchAllTokensCI_(fltToks,
                                       g_installedFx[i].name))
                continue;
            v.fx.push_back(i);
        }
        if (filtering && v.fx.empty()) continue;
        out.push_back(std::move(v));
    }
    return out;
}
// "Reload": the installed plug-ins read again; what was picked is an index into
// the old list.
void fxlNewReload_()
{
    loadInstalledFx_();
    g_pickerSelectedIdx = -1;
}
// A click on a plug-in: select + auto-fill match / short label.
void fxlNewPickInstalled_(size_t i)
{
    g_pickerSelectedIdx = int(i);
    // Auto-fill match (FX name minus "VSTn: " prefix &
    // trailing " (vendor)") + 4-char display label.
    std::string m = g_installedFx[i].name;
    auto colon = m.find(": ");
    if (colon != std::string::npos && colon < 8)
        m = m.substr(colon + 2);
    auto paren = m.rfind(" (");
    if (paren != std::string::npos) m = m.substr(0, paren);
    while (!m.empty() && m.front() == ' ') m.erase(m.begin());
    while (!m.empty() && m.back()  == ' ') m.pop_back();
    std::strncpy(g_newMatch, m.c_str(),
                 sizeof(g_newMatch) - 1);
    g_newMatch[sizeof(g_newMatch) - 1] = '\0';
    std::string s = deriveShortLabel_(g_installedFx[i].name);
    std::strncpy(g_newDisplay, s.c_str(), 12);
    g_newDisplay[12] = '\0';
}
// 1 Channel Strip, 2 Bus Comp, 3 UF8 only.
void fxlNewSetMode_(int mode)
{
    g_newPrimaryMode = mode;
    if (mode == 3) g_newUf8Mode = true;   // UF8-only requires the UF8 layer
}
// Shared create-or-fail logic. Returns true on successful create
// (the dialog closes, editor switched to the new map); else g_newError says
// why. `alsoAutoLearn` arms the deferred Setup trigger so the next pass runs
// AutoLearn for the freshly-created map automatically.
bool fxlNewTryCreate_(bool alsoAutoLearn)
{
    g_newError.clear();

    std::string match = g_newMatch;
    std::string disp  = g_newDisplay;
    if (disp.size() > 12) disp.resize(12);

    // Trim leading/trailing whitespace from the match. Inner spaces
    // are preserved on purpose ('Pro-Q 4' is a real FX name).
    auto trim = [](std::string& s) {
        while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.erase(s.begin());
        while (!s.empty() && (s.back()  == ' ' || s.back()  == '\t')) s.pop_back();
    };
    trim(match);

    if (match.empty()) {
        g_newError = "Match string is required.";
        return false;
    }
    if (disp.empty()) {
        g_newError = "Display label is required (1..7 ASCII chars).";
        return false;
    }
    if (g_newPrimaryMode < 1 || g_newPrimaryMode > 3) {
        g_newError = "Pick a mode.";
        return false;
    }
    for (const auto& existing : user_plugins::get().maps) {
        if (existing.match == match) {
            g_newError = "A user map with that match already exists.";
            return false;
        }
    }

    UserPluginMap m;
    m.match        = match;
    // Typed, not picked off a live instance: no key yet. The name is the
    // old substring rule; the first instance it fits hands the map its
    // key (user_plugins::adoptForInstance), never a built-in one.
    m.legacyMatch  = match;
    m.displayShort = disp;
    m.domain       = (g_newPrimaryMode == 2) ? Domain::BusComp
                  : (g_newPrimaryMode == 1) ? Domain::ChannelStrip
                  :                            Domain::None;
    m.uf8Mode      = (g_newPrimaryMode == 3) ? true : g_newUf8Mode;
    m.isDefault    = false;
    user_plugins::upsert(std::move(m));
    persistAndReport_();
    if (!g_lastSaveError.empty()) {
        g_newError = g_lastSaveError;
        return false;
    }
    g_editingMatch     = match;
    g_listeningLinkIdx = -1;
    SetExtState("ReaSixty", "fxLearnLastMatch",
                g_editingMatch.c_str(), true);
    if (alsoAutoLearn) {
        // Seed the Setup modal from the just-created map's
        // domain + UF8 flag. Defer the OpenPopup to the next
        // frame so the +New modal's close has cleared the
        // popup stack (ImGui modals are exclusive).
        g_autoLearnSetupPrimary = g_newPrimaryMode;
        g_autoLearnSetupVpots   = (g_newPrimaryMode == 3)
                                  ? true : g_newUf8Mode;
        // Same rule as autoLearnPlan_: never pre-ticked.
        g_autoLearnSetupParamFaders = false;
        g_autoLearnSetupPending = true;
    }
    return true;
}
// "Match" as typed, without the spaces around it.
std::string fxlNewMatchTrimmed_()
{
    std::string matchCheck = g_newMatch;
    while (!matchCheck.empty() &&
           (matchCheck.front() == ' ' || matchCheck.front() == '\t'))
        matchCheck.erase(matchCheck.begin());
    while (!matchCheck.empty() &&
           (matchCheck.back() == ' ' || matchCheck.back() == '\t'))
        matchCheck.pop_back();
    return matchCheck;
}
// Whether the match string already corresponds to a live FX in the project.
// When YES, "Create + AutoLearn" can pick up the existing instance for its
// param snapshot. When NO, the button reads "Insert + AutoLearn" and adds the
// plug-in to the focused / first track before AutoLearn runs.
bool fxlNewMatchLive_(const std::string& matchCheck)
{
    bool fxLiveInSession = false;
    if (!matchCheck.empty()) {
        const int nTracks = CountTracks(nullptr);
        for (int t = 0; t < nTracks && !fxLiveInSession; ++t) {
            MediaTrack* tr = GetTrack(nullptr, t);
            if (!tr) continue;
            const int nFx = TrackFX_GetCount(tr);
            for (int i = 0; i < nFx; ++i) {
                char buf[256];
                if (uf8::fxIdentityName(tr, i, buf, sizeof(buf)) &&
                    std::strstr(buf, matchCheck.c_str()))
                {
                    fxLiveInSession = true;
                    break;
                }
            }
        }
    }
    return fxLiveInSession;
}
// "Insert + AutoLearn": the plug-in goes onto a track first. False: it did
// not, and g_newError says why.
bool fxlNewInsertForAutoLearn_(const std::string& matchCheck)
{
    bool insertOk = true;
    // Insert on focused / first selected track. Falls back
    // to track 0 when no selection. Master track is avoided
    // (TrackFX_AddByName on master often produces a hidden
    // monitor-FX rather than a regular track-FX, breaking
    // the snapshot path).
    MediaTrack* tr = GetSelectedTrack(nullptr, 0);
    if (!tr && CountTracks(nullptr) > 0)
        tr = GetTrack(nullptr, 0);
    std::string insertName = matchCheck;
    if (g_pickerSelectedIdx >= 0 &&
        g_pickerSelectedIdx < (int)g_installedFx.size()) {
        // Prefer the full FX name picked from the browser
        // — REAPER's fuzzy matcher is more reliable on
        // the full "VST3: Pro-C 2 (FabFilter)" string
        // than on a substring.
        insertName =
            g_installedFx[g_pickerSelectedIdx].name;
    }
    if (!tr) {
        g_newError = "Insert failed — no track to host "
                     "the plug-in. Add a track first.";
        insertOk = false;
    } else if (insertName.empty()) {
        g_newError = "Insert failed — pick a plug-in from "
                     "the list or fill in a match string.";
        insertOk = false;
    } else {
        const int idx = TrackFX_AddByName(tr,
            insertName.c_str(), false, -1);
        if (idx >= 0) {
            // Float the FX window so the snapshot path
            // picks it up and the user can wiggle controls.
            TrackFX_Show(tr, idx, 3);
            // Selecting the track makes it the focused
            // track so the editor's snapshot-on-first-
            // resolve auto-fires for the new map.
            SetOnlyTrackSelected(tr);
        } else {
            g_newError = "Insert failed — REAPER couldn't "
                         "find a plug-in matching the name.";
            insertOk = false;
        }
    }
    return insertOk;
}
// "Create + AutoLearn" / "Insert + AutoLearn". True: created, the dialog closes.
bool fxlNewCreateAutoLearn_(const std::string& matchCheck, bool fxLiveInSession)
{
    const bool insertOk = fxLiveInSession || fxlNewInsertForAutoLearn_(matchCheck);
    return insertOk && fxlNewTryCreate_(/*alsoAutoLearn*/ true);
}

// ---- "Delete learned FX" ---------------------------------------------------------------
void fxlDeleteConfirmed_()
{
    if (!g_pendingDeleteMatch.empty()) {
        user_plugins::removeByMatch(g_pendingDeleteMatch);
        // AFTER the removal: the sweep asks which favourites no longer
        // resolve to a map, so it needs the map already gone.
        reasixty_pruneDanglingFavourites(/*apply*/ true);
    }
    g_pendingDeleteMatch.clear();
    persistAndReport_();
}

// ---- "Share Plug-in Mapping" -----------------------------------------------------------
std::string fxlShareLine_(const UserPluginMap* src)
{
    char line[320];
    snprintf(line, sizeof(line), "%s   [%s]", src->match.c_str(),
             user_plugins::surfaceScope(*src));
    return line;
}
// "Save file…". True: written, the dialog closes.
bool fxlShareSaveFile_(const UserPluginMap* src)
{
    if (!g_shareCc0) {
        g_shareError = "Tick the licence box — a mapping cannot be "
                       "passed on without one.";
    } else if (g_shareAuthor[0] == '\0') {
        g_shareError = "Enter a name so the mapping is attributed.";
    } else {
        uf8::user_plugins::MapShare share;
        share.map         = *src;
        share.vendor      = g_shareVendor;
        share.author      = g_shareAuthor;
        share.description = g_shareDesc;
        share.licence     = "CC0-1.0";
        share.createdAt   = static_cast<int64_t>(std::time(nullptr));

        std::string err;
        const std::string chosen =
            reasixty_mapShareExportViaDialog(share, &err);
        if (chosen.empty()) {
            // Empty with no error == user cancelled the file
            // dialog; leave the popup up so their typing survives.
            if (!err.empty()) g_shareError = err;
        } else {
            SetExtState("ReaSixty", "shareAuthor",
                        g_shareAuthor, true);
            g_lastSaveOk = false; g_lastSaveError = "Shared to " + chosen;
            g_shareError.clear();
            return true;
        }
    }
    return false;
}
// "Publish to exchange": straight to the exchange — same envelope, no file.
// Needs the device token from the Exchange tab. Shares the CC0 + author
// validation with Save file.
void fxlSharePublish_(const UserPluginMap* src)
{
    if (!g_shareCc0) {
        g_shareError = "Tick the licence box — a mapping cannot be "
                       "passed on without one.";
    } else if (g_shareAuthor[0] == '\0') {
        g_shareError = "Enter a name so the mapping is attributed.";
    } else if (exchangeToken_().empty()) {
        g_shareError = "Set your device token in the Exchange tab "
                       "first (Settings → Exchange → Server settings).";
    } else {
        uf8::user_plugins::MapShare share;
        share.map         = *src;
        share.vendor      = g_shareVendor;
        share.author      = g_shareAuthor;
        share.description = g_shareDesc;
        share.licence     = "CC0-1.0";
        share.createdAt   = static_cast<int64_t>(std::time(nullptr));

        std::string envelope, err;
        if (!user_plugins::serializeMapShare(share, envelope, &err)) {
            g_shareError = "Could not build the mapping: " + err;
        } else {
            const std::vector<std::string> headers = {
                "Authorization: Bearer " + exchangeToken_(),
                "Content-Type: application/octet-stream",
            };
            g_shareError.clear();
            g_uploadStatus.clear();
            // replace_mine=1: "update MY map for this plug-in" — the
            // in-app Publish has no map-picker, so a re-publish updates
            // the user's existing map instead of 409-ing (identical) or
            // spawning a duplicate (changed). Server finds which one.
            g_uploadReq = reasixty::http::begin(
                "POST", exchangeBaseUrl_() + "/v1/maps?replace_mine=1",
                headers, envelope);
            if (!g_uploadReq)
                g_shareError = "Bad exchange server URL.";
            SetExtState("ReaSixty", "shareAuthor",   g_shareAuthor, true);
        }
    }
}
void fxlShareCancel_()
{
    g_shareError.clear();
    g_uploadStatus.clear();
}

// ---- "Mapping already exists" -------------------------------------------------------
void fxlClashReplace_()
{
    g_editingMatch = g_pendingImport.map.match;
    SetExtState("ReaSixty", "fxLearnLastMatch",
                g_editingMatch.c_str(), true);
    user_plugins::upsert(std::move(g_pendingImport.map));
    g_pendingImport = user_plugins::MapShare();
    persistAndReport_();
}
void fxlClashKeep_()
{
    g_pendingImport = user_plugins::MapShare();
}

} // namespace

// ---- for the web settings window (webui/FxLearnBackend.h) --------------------
// The FX Learn pane's state as plain values, and what the page may ask for. The
// state is the ImGui pane's own (the globals above), and every rule is one of
// the fxl…_ functions before drawFxLearnEditor_, which the ImGui pane calls
// too: nothing is decided here.
//
// The surface views (webui/FxLearnBackend_Surface.h) are at the end of this
// section. shownTick() runs what the ImGui editor does under its top rows as it
// draws: the click-and-turn polls, the modifier tap that changes the edit
// layer, the views following the hardware (surfaceTick_).
namespace fxlweb {

namespace {

static_assert(kShortMaxBytes == static_cast<int>(kFxlShortMax), "webui/FxLearnBackend.h names the short label's length for the page");
static_assert(kSlotLabelMaxBytes == static_cast<int>(kFxlSlotLabelMax), "webui/FxLearnBackend.h names a preview row's label length");
static_assert(kMatchMaxBytes == static_cast<int>(sizeof(g_newMatch)) - 1, "webui/FxLearnBackend.h names the match field's length");
static_assert(kShareFieldMaxBytes == static_cast<int>(sizeof(g_shareVendor)) - 1
                  && kShareFieldMaxBytes == static_cast<int>(sizeof(g_shareAuthor)) - 1,
              "webui/FxLearnBackend.h names the share dialog's field lengths");
static_assert(kShareDescMaxBytes == static_cast<int>(sizeof(g_shareDesc)) - 1, "webui/FxLearnBackend.h names the description's length");
static_assert(kAlSlots == static_cast<int>(kAlTblSlot) && kAlStrips == static_cast<int>(kAlTblStrip)
                  && kAlVpots == static_cast<int>(kAlTblVpot),
              "webui/FxLearnBackend.h numbers the preview's tables as the ImGui pane does");

// The instances of the map's plug-in and the one the editor reads from, as
// the ImGui editor resolves them at the top of every pass
// (fxlResolveInstance_). Scanned once per state and when the map the editor is
// on is another: the scan walks every FX of the project.
std::vector<EditingFxInstance> g_fxList;
EditingFx   g_fx;
std::string g_fxFor;            // the map they were scanned for, "" = scan again
bool        g_scanned = false;  // shownTick scanned: the shown() after it need not
// The web window shows the AutoLearn preview: its rows' wiggle is polled.
bool        g_previewShown = false;

const UserPluginMap* editingMap()
{
    for (const auto& m : user_plugins::get().maps)
        if (m.match == g_editingMatch) return &m;
    return nullptr;
}

// The map the editor is on, settled as drawFxLearn settles it before the
// editor draws: a map that is gone drops the editor back (drawFxLearnEditor_),
// and with none the last one edited or the first comes up. Null: the catalog
// is empty. `rescan`: look for the instances again.
const UserPluginMap* resolve(bool rescan = false)
{
    if (user_plugins::get().maps.empty()) return nullptr;
    if (!g_editingMatch.empty() && !editingMap()) {
        g_editingMatch.clear();
        fxlDropListens_();
    }
    fxlEnsureEditingMatch_();
    const UserPluginMap* editing = editingMap();
    if (!editing) return nullptr;
    if (rescan || g_fxFor != editing->match) {
        g_fx    = fxlResolveInstance_(editing, g_fxList);   // may take the first snapshot: `editing` is the new copy then
        g_fxFor = editing->match;
    }
    return editing;
}

// What the page typed, as a field of `maxBytes` takes it: no control
// characters (a line break only where the field has several lines), and cut
// between two characters, never inside one: half a UTF-8 character in the
// state would end the page's connection.
std::string fieldText(const std::string& text, size_t maxBytes, bool lines = false)
{
    std::string out;
    for (const char ch : text) {
        const auto c = static_cast<unsigned char>(ch);
        if ((c >= 0x20 && c != 0x7F) || (lines && ch == '\n')) out += ch;
    }
    if (out.size() > maxBytes) {
        size_t cut = maxBytes;
        while (cut > 0 && (static_cast<unsigned char>(out[cut]) & 0xC0) == 0x80) --cut;
        out.resize(cut);
    }
    return out;
}
// Into one of the ImGui pane's text buffers of `size` bytes.
void copyTo(char* buf, size_t size, const std::string& text, bool lines = false)
{
    snprintf(buf, size, "%s", fieldText(text, size - 1, lines).c_str());
}

// The colour fxlAlConf_ hands back, as the page's four levels.
int confLevel(int colour)
{
    switch (static_cast<unsigned>(colour)) {
        case 0x80FF80FFu: return 1;
        case 0xFFFF80FFu: return 2;
        case 0xFF8080FFu: return 3;
        default:          return 0;   // "User"
    }
}

template <class Row>
AutoLearnRow previewRow(const Row& r, int kind, int i)
{
    AutoLearnRow out;
    out.accepted  = r.accepted;
    out.param     = r.vst3Param;
    out.paramText = fxlAlParamPreview_(r.vst3Param, r.paramName);
    char conf[16];
    out.confLevel = confLevel(fxlAlConf_(r.confidence, conf, sizeof(conf)));
    out.conf      = conf;
    out.listening = fxlAlListening_(kind, fxlAlRowKey_(kind, i));
    return out;
}

} // namespace

namespace {
// A field of the page has the keyboard (setBusy).
bool g_busy = false;
// The UF1's pages as the last tick settled them.
FxlUf1Pages g_uf1Pages;

// What the ImGui editor does under its top rows as it draws, in its order: the
// four click-and-turn polls, the tap of a modifier that changes the layer the
// UC1 view edits (Normal is forced for UF8 and UF1), and the UF8's fader bank
// and the UF1's page following the hardware.
void surfaceTick_(const UserPluginMap* editing)
{
    const PluginMap* topo = canonicalTopology_(editing->domain);
    // A domain without a layout: the editor shows nothing below its top rows.
    if (!topo && editing->domain != uf8::Domain::None) return;
    fxlListenPolls_(editing, topo);
    editing = editingMap();   // a poll that bound something changed the catalog
    if (!editing) return;
    const int mockup = fxlMockupFor_(editing);
    fxlEditLayerTick_(mockup, g_busy);
    if (mockup == 1) g_uf8EditingFaderBank = ::reasixty_uf8FaderBank();
    if (mockup == 2) g_uf1Pages = fxlUf1PagesTick_();
}
} // namespace

void shownTick()
{
    g_scanned = false;
    if (user_plugins::get().maps.empty()) return;   // the welcome view follows nothing
    fxlFollowActiveFx_();
    fxlBannerRecheck_();
    const UserPluginMap* editing = resolve(/*rescan*/ true);
    if (!editing) return;
    g_scanned = true;
    pumpUpload_();
    fxlGrSmoothTick_(editing, g_fx);
    if (g_previewShown) fxlAutoLearnListenPoll_(editing);
    surfaceTick_(editing);
}

Shown shown()
{
    Shown v;
    v.layerOption  = reasixty_fxLayerOptionEnable();
    v.layerControl = reasixty_fxLayerControlEnable();
    v.layerCtrlOpt = reasixty_fxLayerCtrlOptEnable();
    v.canUndo      = user_plugins::canUndo();
    v.canRedo      = user_plugins::canRedo();
    if (saveNoteCurrent_()) {
        v.note   = g_lastSaveError;
        v.noteOk = g_lastSaveOk;
    }
    const bool scanned = g_scanned;
    g_scanned = false;
    const UserPluginMap* editing = resolve(/*rescan*/ !scanned);
    if (!editing) {
        v.welcome = true;
        return v;
    }
    v.factoryFx     = g_activeFactoryFx;
    v.unmappedFx    = g_activeUnmappedFx;
    v.match         = editing->match;
    v.isDefault     = editing->isDefault;
    v.shortLabel    = editing->displayShort;
    v.pickerPreview = fxlMapPickerPreview_(editing);
    v.mode          = fxlPrimaryOf_(editing);
    v.uf8Layer      = editing->uf8Mode;
    v.uf1Layer      = editing->uf1Mode;
    v.hasUc1        = (editing->domain != uf8::Domain::None);
    v.hasUf8        = editing->uf8Mode;
    v.hasUf1        = editing->uf1Mode;
    v.mockup        = fxlMockupFor_(editing);
    v.live           = g_fx.ok;
    v.snapshotTaken  = editing->snapshotTakenAt > 0;
    v.snapshotParams = static_cast<int>(editing->paramSnapshot.size());
    v.grSet          = (editing->metering.grVst3Param >= 0);
    for (const EditingFxInstance& e : g_fxList) v.instances.push_back({e.key, e.label});
    v.instanceKey = g_fxSelectorKey;
    if (!g_fxList.empty()) {
        v.instancePreview = fxlInstancePreview_(g_fxList);
    } else {
        const char* label = "";
        if (fxlInsertTarget_(&label)) v.insertTarget = label;
    }
    v.noTopology = !canonicalTopology_(editing->domain) && editing->domain != uf8::Domain::None;
    return v;
}

void setLayerOption(bool on) { reasixty_setFxLayerOptionEnable(on); }
void setLayerControl(bool on) { reasixty_setFxLayerControlEnable(on); }
void setLayerCtrlOpt(bool on) { reasixty_setFxLayerCtrlOptEnable(on); }

// Undo puts a whole new catalog in place. The ImGui pane defers it to the top
// of its next frame because it holds pointers into the old one; nothing here
// does, so it is carried out at once, through the same function.
void undo()
{
    if (!user_plugins::canUndo()) return;
    g_fxlUndoReq = +1;
    applyFxLearnUndoReq_();
    g_fxFor.clear();
}
void redo()
{
    if (!user_plugins::canRedo()) return;
    g_fxlUndoReq = -1;
    applyFxLearnUndoReq_();
    g_fxFor.clear();
}

void exportCatalog() { fxlExportCatalog_(); }
void importCatalog()
{
    fxlImportCatalog_();
    g_fxFor.clear();
}
bool importSharedMap()
{
    const int got = fxlImportSharedMap_();
    g_fxFor.clear();
    return got == kFxlImportClash;
}

void mapActivePlugin()
{
    if (g_activeUnmappedFx.empty()) return;
    mapActiveUnmappedFx_();
    g_fxFor.clear();
}
void toggleDefault()
{
    if (const UserPluginMap* editing = resolve()) fxlToggleDefault_(editing);
}
void setShortLabel(const std::string& text)
{
    if (const UserPluginMap* editing = resolve()) fxlSetShortLabel_(editing, fieldText(text, kFxlShortMax).c_str());
}

MapPicker mapPicker(const std::string& filter)
{
    MapPicker p;
    FxlMapPickerRows rows = fxlMapPickerRows_(filter.c_str());
    p.filtering = rows.filtering;
    for (const std::string& dev : rows.devOrder) {
        MapGroup g;
        g.developer = dev;
        for (const UserPluginMap* m : rows.bucket[dev]) {
            g.maps.push_back({fxlMapRowLabel_(*m), static_cast<int>(p.matches.size()), m->match == g_editingMatch});
            p.matches.push_back(m->match);
        }
        p.groups.push_back(std::move(g));
    }
    if (p.groups.empty()) p.emptyText = fxlMapPickerEmpty_(p.filtering);
    return p;
}
void pickMap(const std::string& match)
{
    if (match == g_editingMatch) return;
    for (const auto& m : user_plugins::get().maps) {
        if (m.match != match) continue;
        fxlPickMap_(m.match);
        // As the ImGui editor does when its header row changed the map.
        fxlDropListens_();
        return;
    }
}

void setMode(int mode)
{
    const UserPluginMap* editing = resolve();
    if (editing && mode >= 1 && mode <= 4) fxlApplyPrimary_(editing, mode);
}
// "UF8 only" needs its UF8 layer and "UF1 only" its UF1 layer: there the
// ImGui pane shows no switch.
void setUf8Layer(bool on)
{
    const UserPluginMap* editing = resolve();
    if (editing && fxlPrimaryOf_(editing) != 3) fxlSetUf8Layer_(editing, on);
}
void setUf1Layer(bool on)
{
    const UserPluginMap* editing = resolve();
    if (editing && fxlPrimaryOf_(editing) != 4) fxlSetUf1Layer_(editing, on);
}

Favourite favourite()
{
    Favourite f;
    const UserPluginMap* editing = resolve();
    if (!editing) return f;
    if (editing->domain == uf8::Domain::ChannelStrip)  f.kind = 1;
    else if (editing->domain == uf8::Domain::BusComp)  f.kind = 2;
    else                                               return f;
    const bool bc = f.kind == 2;
    f.label   = fxlFavLabel_(bc);
    f.slot    = fxlFavSlot_(editing, bc);
    f.preview = fxlFavPreview_(f.slot);
    for (int i = 0; i < 8; ++i) f.options.push_back(fxlFavOption_(bc, i));
    return f;
}
void setFavourite(int slot)
{
    const UserPluginMap* editing = resolve();
    if (!editing || slot < -1 || slot > 7) return;
    if (editing->domain == uf8::Domain::ChannelStrip)  fxlSetFavourite_(editing, /*bc*/ false, slot);
    else if (editing->domain == uf8::Domain::BusComp)  fxlSetFavourite_(editing, /*bc*/ true, slot);
}

void setMockup(int surface)
{
    const UserPluginMap* editing = resolve();
    if (!editing) return;
    // Only a surface the map has, as the ImGui pane offers them.
    const bool has = surface == 0 ? (editing->domain != uf8::Domain::None)
                   : surface == 1 ? editing->uf8Mode
                   : surface == 2 ? editing->uf1Mode : false;
    if (has) fxlSetMockup_(surface);
}

void snapshotParams()
{
    const UserPluginMap* editing = resolve();
    if (editing && g_fx.ok) fxlSnapshotNow_(editing, g_fx);
}
void insertInstance()
{
    const UserPluginMap* editing = resolve();
    if (!editing || !g_fxList.empty()) return;
    const char* label = "";
    if (MediaTrack* target = fxlInsertTarget_(&label)) fxlInsertInstance_(editing, target);
    g_fxFor.clear();
}
void pickInstance(const std::string& key)
{
    if (!resolve()) return;
    if (key.empty()) {
        g_fxSelectorKey.clear();   // "Auto (first match)"
    } else {
        for (const EditingFxInstance& e : g_fxList)
            if (e.key == key) { fxlPickInstance_(e); break; }
    }
    g_fxFor.clear();
}

GrMeter grMeter()
{
    GrMeter g;
    const UserPluginMap* editing = resolve();
    if (!editing) return g;
    g.preview  = fxlGrPreview_(editing, g_fx);
    g.param    = editing->metering.grVst3Param;
    g.offsetDb = editing->metering.grOffsetDb;
    g.live     = fxlGrPopupLive_(editing, g_fx);
    return g;
}
std::vector<Choice> grParamChoices()
{
    std::vector<Choice> out;
    const UserPluginMap* editing = resolve();
    if (!editing) return out;
    const int cur = editing->metering.grVst3Param;
    for (const FxlParamChoice& r : fxlGrParamRows_(editing, g_fx)) out.push_back({r.label, r.param, r.param == cur});
    return out;
}
void setGrParam(int param)
{
    const UserPluginMap* editing = resolve();
    if (!editing) return;
    if (param < 0) {
        clearGrMeter_();
        return;
    }
    // Only a parameter the list offers.
    for (const FxlParamChoice& r : fxlGrParamRows_(editing, g_fx))
        if (r.param == param) { bindGrMeter_(param); return; }
}
void setGrOffset(double db)
{
    if (!resolve()) return;
    setGrOffset_(std::clamp(db, kGrOffsetMin, kGrOffsetMax));
}

GrCal grCal()
{
    GrCal c;
    const UserPluginMap* editing = resolve();
    if (!editing) return c;
    const FxlGrCalTable tb = fxlGrCalTable_(editing);
    // What each tick sits at now, measured or derived, as the ImGui table resolves it.
    double effBp[6], effOff[6];
    uf8::grResolveCalibration(tb.bp, tb.raw, tb.cur, tb.n, effBp, effOff);
    c.busComp = tb.isBc;
    c.reading = g_grSmooth >= 0.0;
    for (int i = 0; i < tb.n; ++i) {
        GrCalColumn col;
        col.head     = fxlGrCalHead_(tb.bp[i]);
        col.captured = (tb.raw[i] >= 0.0);
        col.at       = fxlGrCalAt_(effBp[i]);
        if (c.reading) col.setTip = fxlGrCalSetTip_(tb.bp[i], g_grSmooth);
        c.columns.push_back(std::move(col));
    }
    c.live = fxlGrCalLive_(editing, g_fx, &c.liveIsReading);
    return c;
}
void grCalSet(int column)
{
    const UserPluginMap* editing = resolve();
    // Only a reading that was taken for this map.
    if (!editing || g_grSmooth < 0.0 || g_grSmoothMatch != editing->match) return;
    captureGrCal_(fxlGrCalTable_(editing).which, column, g_grSmooth);
}
void grCalForget(int column)
{
    if (const UserPluginMap* editing = resolve()) clearGrCapture_(fxlGrCalTable_(editing).which, column);
}
void grCalReset()
{
    if (const UserPluginMap* editing = resolve()) resetGrCal_(fxlGrCalTable_(editing).which);
}

ParamList paramList()
{
    ParamList l;
    const UserPluginMap* editing = resolve();
    if (!editing) return l;
    l.hasSource = g_fx.ok || !editing->paramSnapshot.empty();
    if (!l.hasSource) return l;
    l.fromSnapshot = !g_fx.ok;
    const PluginMap* topo = canonicalTopology_(editing->domain);
    l.hint   = fxlListenHint_(topo, &l.listening);
    l.filter = g_paramFilter;
    const std::unordered_map<int, std::string> usedBy = fxlParamUsedBy_(editing, topo, fxlMockupFor_(editing));
    int shownRows = 0, matchingRows = 0;
    fxlForEachParamRow_(editing, g_fx, g_paramFilter, shownRows, matchingRows, [&](int p, const char* pname) {
        ParamRow r;
        r.param = p;
        r.label = fxlParamRowLabel_(p, pname);
        if (const auto it = usedBy.find(p); it != usedBy.end()) r.where = fxlParamWhere_(it->second);
        r.dragText = fxlParamDragText_(p, pname);
        l.rows.push_back(std::move(r));
    });
    if (matchingRows > shownRows) l.overflow = fxlParamOverflow_(shownRows, matchingRows);
    return l;
}
void setParamFilter(const std::string& text) { copyTo(g_paramFilter, sizeof(g_paramFilter), text); }
void clickParam(int param)
{
    const UserPluginMap* editing = resolve();
    if (!editing) return;
    const PluginMap* topo = canonicalTopology_(editing->domain);
    // Only a row the list has, and one that is bound nowhere on the shown
    // surface: the ImGui list binds no other on a click.
    const std::unordered_map<int, std::string> usedBy = fxlParamUsedBy_(editing, topo, fxlMockupFor_(editing));
    if (usedBy.count(param)) return;
    bool listed = false;
    int shownRows = 0, matchingRows = 0;
    fxlForEachParamRow_(editing, g_fx, g_paramFilter, shownRows, matchingRows, [&](int p, const char*) {
        if (p == param) listed = true;
    });
    if (listed) fxlParamRowClick_(param, topo);
}

void newMapOpen() { fxlOpenNewMapForm_(); }
NewMap newMap()
{
    NewMap n;
    n.installed = static_cast<int>(g_installedFx.size());
    n.filter    = g_pickerFilter;
    for (const FxlPickerVendor& v : fxlNewPickerRows_(g_pickerFilter, &n.filtering)) {
        NewMapVendor out;
        out.name = *v.name;
        for (size_t i : v.fx) out.plugins.push_back({static_cast<int>(i), g_installedFx[i].name, static_cast<int>(i) == g_pickerSelectedIdx});
        n.vendors.push_back(std::move(out));
    }
    n.match           = g_newMatch;
    n.shortLabel      = g_newDisplay;
    n.mode            = g_newPrimaryMode;
    n.uf8Layer        = g_newUf8Mode;
    n.error           = g_newError;
    n.pluginInProject = fxlNewMatchLive_(fxlNewMatchTrimmed_());
    return n;
}
void newMapReload() { fxlNewReload_(); }
void newMapSetFilter(const std::string& text) { copyTo(g_pickerFilter, sizeof(g_pickerFilter), text); }
void newMapPick(int index)
{
    if (index >= 0 && index < static_cast<int>(g_installedFx.size())) fxlNewPickInstalled_(static_cast<size_t>(index));
}
void newMapSetMatch(const std::string& text) { copyTo(g_newMatch, sizeof(g_newMatch), text); }
// The ImGui field takes 12 characters into a buffer with room to spare.
void newMapSetShort(const std::string& text) { copyTo(g_newDisplay, static_cast<size_t>(kShortMaxBytes) + 1, text); }
void newMapSetMode(int mode)
{
    if (mode >= 1 && mode <= 3) fxlNewSetMode_(mode);
}
void newMapSetUf8Layer(bool on)
{
    if (g_newPrimaryMode != 3) g_newUf8Mode = on;   // "UF8 only" has it on, and no switch
}
int newMapCreate(bool alsoAutoLearn)
{
    if (!alsoAutoLearn) {
        if (!fxlNewTryCreate_(false)) return 0;
        g_fxFor.clear();
        return 1;
    }
    const std::string matchCheck = fxlNewMatchTrimmed_();
    if (!fxlNewCreateAutoLearn_(matchCheck, fxlNewMatchLive_(matchCheck))) return 0;
    // ⇨ WHAT THE ImGui PANE DOES ON ITS NEXT PASSES, AT ONCE. There the create
    // arms g_autoLearnSetupPending, and the editor's next pass resolves the new
    // map's instance (taking its first snapshot) and runs the Setup with the
    // answers of this dialog, no window. The arm is taken back, so an ImGui
    // pane that is open too does not show the proposals a second time.
    g_autoLearnSetupPending = false;
    g_fxFor.clear();
    const UserPluginMap* editing = resolve(/*rescan*/ true);
    if (!editing) return 1;
    fxlBuildAutoLearn_(editing, g_fx);
    g_previewShown = true;
    return 2;
}

void deleteAsk()
{
    if (const UserPluginMap* editing = resolve()) g_pendingDeleteMatch = editing->match;
}
std::string deleteMatch() { return g_pendingDeleteMatch; }
void        deleteConfirm()
{
    fxlDeleteConfirmed_();
    g_fxFor.clear();
}
void deleteCancel() { g_pendingDeleteMatch.clear(); }

void shareOpen()
{
    if (resolve()) fxlPrepareShare_();
}
Share share()
{
    Share s;
    const UserPluginMap* src = editingMap();
    if (!src) {
        s.none = true;
        return s;
    }
    s.line        = fxlShareLine_(src);
    s.vendor      = g_shareVendor;
    s.author      = g_shareAuthor;
    s.description = g_shareDesc;
    s.cc0         = g_shareCc0;
    s.error       = g_shareError;
    s.uploading   = g_uploadReq != 0;
    s.status      = g_uploadStatus;
    s.statusColor = g_uploadColor;
    return s;
}
void shareSetVendor(const std::string& text) { copyTo(g_shareVendor, sizeof(g_shareVendor), text); }
void shareSetAuthor(const std::string& text) { copyTo(g_shareAuthor, sizeof(g_shareAuthor), text); }
void shareSetDescription(const std::string& text) { copyTo(g_shareDesc, sizeof(g_shareDesc), text, /*lines*/ true); }
void shareSetCc0(bool on) { g_shareCc0 = on; }
bool shareSaveFile()
{
    const UserPluginMap* src = editingMap();
    return src && fxlShareSaveFile_(src);
}
void sharePublish()
{
    const UserPluginMap* src = editingMap();
    // One upload at a time: while one runs the button does nothing.
    if (src && !g_uploadReq) fxlSharePublish_(src);
}
void shareCancel() { fxlShareCancel_(); }

Clash clash()
{
    Clash c;
    c.match       = g_pendingImport.map.match;
    c.author      = g_pendingImport.author;
    c.description = g_pendingImport.description;
    return c;
}
void clashReplace()
{
    if (g_pendingImport.map.match.empty()) return;   // nothing staged
    fxlClashReplace_();
    g_fxFor.clear();
}
void clashKeep() { fxlClashKeep_(); }

void autoLearnOpen()
{
    if (const UserPluginMap* editing = resolve()) fxlSeedAutoLearnSetup_(editing);
}
AutoLearnSetup autoLearnSetup()
{
    AutoLearnSetup s;
    s.primary     = g_autoLearnSetupPrimary;
    s.vpotBanks   = g_autoLearnSetupVpots;
    s.paramFaders = g_autoLearnSetupParamFaders;
    return s;
}
void autoLearnSetPrimary(int primary)
{
    if (primary >= 1 && primary <= 3) g_autoLearnSetupPrimary = primary;
}
void autoLearnSetVpotBanks(bool on) { g_autoLearnSetupVpots = on; }
void autoLearnSetParamFaders(bool on) { g_autoLearnSetupParamFaders = on; }
void autoLearnRun()
{
    const UserPluginMap* editing = resolve();
    if (!editing) return;
    fxlBuildAutoLearn_(editing, g_fx);
    g_previewShown = true;
}

AutoLearnPreview autoLearnPreview()
{
    AutoLearnPreview p;
    const UserPluginMap* editing = resolve();
    if (!editing) return p;
    p.domain = fxlAutoLearnDomain_(editing);
    std::unordered_map<int, int> paramHits = fxlAlParamHits_();
    p.conflicts = fxlAlConflicts_(paramHits);
    for (size_t i = 0; i < g_autoLearnSlots.size(); ++i) {
        const auto&  s   = g_autoLearnSlots[i];
        AutoLearnRow row = previewRow(s, kAlTblSlot, static_cast<int>(i));
        row.name     = s.slotName;
        row.label    = s.customLabel;
        row.conflict = fxlAlRowConflict_(s, paramHits);
        p.rows[kAlSlots].push_back(std::move(row));
    }
    for (size_t i = 0; i < g_autoLearnUf8Strips.size(); ++i) {
        AutoLearnRow row = previewRow(g_autoLearnUf8Strips[i], kAlTblStrip, static_cast<int>(i));
        row.name = fxlAlStripPos_(g_autoLearnUf8Strips[i]);
        p.rows[kAlStrips].push_back(std::move(row));
    }
    for (size_t i = 0; i < g_autoLearnUf8.size(); ++i) {
        AutoLearnRow row = previewRow(g_autoLearnUf8[i], kAlTblVpot, static_cast<int>(i));
        row.name = fxlAlVpotPos_(g_autoLearnUf8[i]);
        p.rows[kAlVpots].push_back(std::move(row));
    }
    return p;
}
std::vector<Choice> autoLearnParamChoices(const std::string& filter)
{
    std::vector<Choice> out;
    const UserPluginMap* editing = resolve();
    if (!editing) return out;
    for (const FxlAlParamRow& r : fxlAlParamRows_(editing, filter.c_str())) out.push_back({r.label, r.pi->vst3Param, false});
    return out;
}

namespace {
// One row of one of the preview's tables: its fields that a pick writes.
template <class F>
void withPreviewRow(int table, int row, F&& fn)
{
    if (row < 0) return;
    const size_t i = static_cast<size_t>(row);
    if (table == kAlSlots && i < g_autoLearnSlots.size()) {
        auto& r = g_autoLearnSlots[i];
        fn(r.vst3Param, r.paramName, r.confidence, r.accepted);
    } else if (table == kAlStrips && i < g_autoLearnUf8Strips.size()) {
        auto& r = g_autoLearnUf8Strips[i];
        fn(r.vst3Param, r.paramName, r.confidence, r.accepted);
    } else if (table == kAlVpots && i < g_autoLearnUf8.size()) {
        auto& r = g_autoLearnUf8[i];
        fn(r.vst3Param, r.paramName, r.confidence, r.accepted);
    }
}
} // namespace

void autoLearnSetAccepted(int table, int row, bool on)
{
    withPreviewRow(table, row, [on](int&, std::string&, float&, bool& accepted) { accepted = on; });
}
void autoLearnSetLabel(int row, const std::string& text)
{
    if (row >= 0 && static_cast<size_t>(row) < g_autoLearnSlots.size())
        fxlAlSetSlotLabel_(g_autoLearnSlots[static_cast<size_t>(row)], fieldText(text, kFxlSlotLabelMax).c_str());
}
void autoLearnSetParam(int table, int row, int param)
{
    const UserPluginMap* editing = resolve();
    if (!editing) return;
    // The parameter as the map's snapshot has it; none for "(unmapped)".
    const UserParamInfo* pi = nullptr;
    if (param >= 0) {
        for (const auto& e : editing->paramSnapshot)
            if (e.vst3Param == param) { pi = &e; break; }
        if (!pi) return;
    }
    withPreviewRow(table, row, [pi](int& vst3Param, std::string& paramName, float& confidence, bool& accepted) {
        fxlAlPickParam_(vst3Param, paramName, confidence, accepted, pi);
    });
}
void autoLearnToggleLearn(int table, int row)
{
    bool there = false;
    withPreviewRow(table, row, [&](int&, std::string&, float&, bool&) { there = true; });
    if (there) fxlAlToggleLearn_(table, fxlAlRowKey_(table, row));
}
void autoLearnAcceptAll(bool on) { fxlAlAcceptAll_(on); }
void autoLearnApply()
{
    g_previewShown = false;
    const UserPluginMap* editing = resolve();
    if (editing) fxlApplyAutoLearn_(editing);
}
void autoLearnCancel() { g_previewShown = false; }

// ---- the surface views (webui/FxLearnBackend_Surface.h) -------------------------
// What the UC1, UF8 and UF1 views show and do, through the same fxl…_ functions
// the ImGui views draw from: nothing is decided here. A control is named by its
// slot (the header says how).
namespace {

static_assert(kStepFilterMaxBytes == static_cast<int>(sizeof(g_fxlAddFilter)) - 1, "webui/FxLearnBackend_Surface.h names the step search's length");
static_assert(kFeelNameMaxBytes == static_cast<int>(sizeof(g_feelNamePrompt.buf)) - 1, "webui/FxLearnBackend_Surface.h names a feel preset's name length");

// The web window shows the curve editor (on g_curveEditorTarget).
bool g_curveShown = false;
// Where a dragged control was picked up: the layer, the banks or the page may
// move on under the drag (a rest on a layer button, a bank key, a page).
struct Grab {
    int dev = -1;        // 0 UC1, 1 UF8, 2 UF1
    int a = 0, b = 0, c = 0;   // UC1: link index, layer, class. UF8: fader bank, V-Pot bank, strip. UF1: soft-keys, position.
} g_grab;

// The control a slot names, on the surface shown.
struct SlotRef {
    int dev = -1;                        // 0 UC1, 1 UF8, 2 UF1; -1 = no such control here
    const Uc1Control* uc1 = nullptr;
    const Uf8Control* uf8 = nullptr;     // not for a colour bar
    bool bar = false;                    // a UF8 strip's colour bar
    int  strip = 0;                      // UF8: 0..7
    bool softKeys = false;               // UF1
    int  idx = 0;                        // UF1: 0..3
};
// "tsk_3": the number after `prefix`, 1-based, as 0-based; -1 = not this prefix.
int numbered(const std::string& slot, const char* prefix, int count)
{
    const size_t n = std::strlen(prefix);
    if (slot.compare(0, n, prefix) != 0 || slot.size() == n) return -1;
    for (size_t i = n; i < slot.size(); ++i)
        if (slot[i] < '0' || slot[i] > '9') return -1;
    const int v = std::atoi(slot.c_str() + n);
    return (v >= 1 && v <= count) ? v - 1 : -1;
}
const Uf8Control* uf8Control(int kind, int strip)
{
    int n = 0;
    const Uf8Control* tbl = uf8Controls_(&n);
    for (int i = 0; i < n; ++i)
        if (tbl[i].kind == kind && (tbl[i].strip == strip || kind == Uf8Control::BankLeftBtn || kind == Uf8Control::BankRightBtn))
            return &tbl[i];
    return nullptr;
}
std::string uc1SlotName(const Uc1Control& c)
{
    return std::string(c.domain == uf8::Domain::BusComp ? "bc_" : "cs_") + std::to_string(c.linkIdx);
}
SlotRef slotRef(const UserPluginMap* editing, const std::string& slot)
{
    SlotRef r;
    if (!editing) return r;
    const int mockup = fxlMockupFor_(editing);
    if (mockup == 0) {
        // Only the controls of the map's own domain take anything.
        for (int i = 0; i < kUc1ControlsCount; ++i) {
            const Uc1Control& c = kUc1Controls[i];
            if (c.domain != editing->domain || uc1SlotName(c) != slot) continue;
            r.dev = 0;
            r.uc1 = &c;
            break;
        }
    } else if (mockup == 1) {
        struct Kind { const char* prefix; int kind; };
        static const Kind kKinds[] = {
            {"tsk_", Uf8Control::TopSoftKey}, {"vpot_", Uf8Control::VPot}, {"solo_", Uf8Control::SoloBtn},
            {"cut_", Uf8Control::CutBtn},     {"sel_", Uf8Control::SelBtn}, {"fader_", Uf8Control::Fader},
        };
        for (const Kind& k : kKinds) {
            const int strip = numbered(slot, k.prefix, 8);
            if (strip < 0) continue;
            r.uf8 = uf8Control(k.kind, strip);
            r.strip = strip;
        }
        if (slot == "bank_left")  r.uf8 = uf8Control(Uf8Control::BankLeftBtn, 0);
        if (slot == "bank_right") r.uf8 = uf8Control(Uf8Control::BankRightBtn, 0);
        if (const int strip = numbered(slot, "bar_", 8); strip >= 0) {
            r.bar = true;
            r.strip = strip;
        }
        if (r.uf8 || r.bar) r.dev = 1;
    } else if (mockup == 2) {
        const int sk = numbered(slot, "sk_", uf8::kUserUf1PerPage);
        const int vp = numbered(slot, "vp_", uf8::kUserUf1PerPage);
        if (sk >= 0 || vp >= 0) {
            r.dev = 2;
            r.softKeys = sk >= 0;
            r.idx = sk >= 0 ? sk : vp;
        }
    }
    return r;
}
// The UF8 view follows the hardware's fader bank, as its ImGui view does each
// time it draws; its controls then read the V-Pot bank (fxlUf8Ctl_).
void uf8Follow()
{
    g_uf8EditingFaderBank = ::reasixty_uf8FaderBank();
}
bool isUf8Nav(const Uf8Control& c)
{
    return c.kind == Uf8Control::BankLeftBtn || c.kind == Uf8Control::BankRightBtn;
}
int paletteRgb(int index)
{
    int n = 0;
    const uf8::PaletteRgb* palette = uf8::selPaletteRgb(&n);
    if (index < 0 || index >= n) return -1;
    return (int(palette[index].r) << 16) | (int(palette[index].g) << 8) | int(palette[index].b);
}
int stateOf(int fxlState)
{
    switch (fxlState) {
        case kFxlCtlMissing:   return kCtlMissing;
        case kFxlCtlListening: return kCtlListening;
        case kFxlCtlBound:     return kCtlBound;
        case kFxlCtlSteps:     return kCtlBound;      // a cycle of its own counts as bound
        case kFxlCtlInherited: return kCtlInherited;
        default:               return kCtlUnbound;
    }
}
void dragTexts(SurfaceCtl& s, const std::string& what)
{
    s.dragMove = softKeyDragTextFor_(uf8::bindings::SoftKeyDrop::Swap, what);
    s.dragCopy = softKeyDragTextFor_(uf8::bindings::SoftKeyDrop::Copy, what);
}

} // namespace

void setBusy(bool busy) { g_busy = busy; }
bool listening() { return fxlAnyListen_(); }
void cancelListens() { fxlCancelListens_(); }

Surface surface()
{
    Surface out;
    const UserPluginMap* editing = resolve();
    if (!editing) return out;
    out.device = fxlMockupFor_(editing);
#if defined(__APPLE__)
    out.copyWithAlt = false;
#else
    out.copyWithAlt = true;
#endif
    out.dwellMs = static_cast<int>(kDragDwellSeconds * 1000.0);
    if (out.device == 0) {
        const PluginMap* topo = canonicalTopology_(editing->domain);
        if (!topo) { out.drawn = false; return out; }
        if (editing->domain != uf8::Domain::ChannelStrip && editing->domain != uf8::Domain::BusComp) {
            out.noSchematic = true;
            return out;
        }
        out.part = editing->domain == uf8::Domain::BusComp ? "bc" : "cs";
        for (int i = 0; i < kUc1ControlsCount; ++i) {
            const Uc1Control& ctrl = kUc1Controls[i];
            if (ctrl.domain != editing->domain) continue;
            const FxlUc1Ctl c = fxlUc1Ctl_(ctrl, *topo);
            SurfaceCtl s;
            s.slot  = uc1SlotName(ctrl);
            s.state = stateOf(fxlUc1State_(c));
            if (c.exists) {
                s.tip        = fxlUc1Tip_(c, g_fx);
                s.takesParam = true;
                s.family     = fxlUc1Class_(ctrl);
                s.dragFrom   = fxlUc1Draggable_(c);
                dragTexts(s, c.slot->name ? c.slot->name : "control");
            }
            s.inverted = c.isMapped && c.inverted;
            if (fxlUc1ShowsTravel_(ctrl, c)) {
                s.travel    = true;
                s.travelMin = c.rangeMin;
                s.travelMax = c.rangeMax;
                s.curve     = c.hasCurve;
            }
            out.controls.push_back(std::move(s));
        }
    } else if (out.device == 1) {
        uf8Follow();
        int n = 0;
        const Uf8Control* tbl = uf8Controls_(&n);
        static const char* const kPrefix[] = {"fader_", "vpot_", "tsk_", "solo_", "cut_", "sel_"};
        for (int i = 0; i < n; ++i) {
            const Uf8Control& ctrl = tbl[i];
            const FxlUf8Ctl c = fxlUf8Ctl_(ctrl);
            SurfaceCtl s;
            s.state = stateOf(fxlUf8State_(c));
            if (ctrl.kind == Uf8Control::TopSoftKey) {
                s.slot   = kPrefix[ctrl.kind] + std::to_string(ctrl.strip + 1);
                s.text   = fxlUf8SoftKeyText_(ctrl.strip);
                s.active = fxlUf8SoftKeyActive_(ctrl.strip);
                s.dwell  = true;
            } else {
                s.slot = ctrl.kind == Uf8Control::BankLeftBtn ? "bank_left"
                       : ctrl.kind == Uf8Control::BankRightBtn ? "bank_right"
                       : kPrefix[ctrl.kind] + std::to_string(ctrl.strip + 1);
                s.tip        = fxlUf8Tip_(ctrl, c, g_fx);
                s.takesParam = true;
                s.inverted   = fxlUf8ShowsInverted_(ctrl, c);
                if (ctrl.kind == Uf8Control::VPot) {
                    s.family   = 0;
                    s.dragFrom = fxlUf8Draggable_(ctrl, c);
                    dragTexts(s, fxlUf8DragName_(ctrl.strip));
                }
            }
            out.controls.push_back(std::move(s));
        }
        const int bank = reasixty_softKeyBankRaw();
        for (int strip = 0; strip < 8; ++strip) {
            SurfaceCtl s;
            s.slot = "bar_" + std::to_string(strip + 1);
            const uint32_t rgb = getUf8StripColour_(strip, bank);
            s.tint = rgb ? static_cast<int>(rgb) : -1;
            s.tip  = fxlUf8BarTip_(strip, bank);
            out.controls.push_back(std::move(s));
        }
    } else {
        for (const bool softKeys : {true, false}) {
            for (int i = 0; i < uf8::kUserUf1PerPage; ++i) {
                const FxlUf1Cell c = fxlUf1Cell_(g_fx, softKeys, i);
                SurfaceCtl s;
                s.slot  = (softKeys ? "sk_" : "vp_") + std::to_string(i + 1);
                s.state = c.isListen ? kCtlListening : c.isMapped ? kCtlBound : c.isInherited ? kCtlInherited : kCtlUnbound;
                s.text  = c.isListen ? fxlUf1ListeningText_() : c.shown;
                s.tip   = fxlUf1CellTip_(c, softKeys, i);
                s.tint  = c.tintText ? static_cast<int>(c.ledRgb & 0xFFFFFFu) : -1;
                s.takesParam = true;
                s.family     = softKeys ? 0 : 1;
                s.dragFrom   = fxlUf1Draggable_(c);
                dragTexts(s, c.shown);
                out.controls.push_back(std::move(s));
            }
        }
    }
    return out;
}

void surfaceClick(const std::string& slot)
{
    const UserPluginMap* editing = resolve();
    const SlotRef r = slotRef(editing, slot);
    if (r.dev == 0) {
        const PluginMap* topo = canonicalTopology_(editing->domain);
        if (!topo) return;
        const FxlUc1Ctl c = fxlUc1Ctl_(*r.uc1, *topo);
        if (c.exists) fxlUc1Click_(*r.uc1, c);
    } else if (r.dev == 1 && r.uf8) {
        uf8Follow();
        // Mockup TopSoftKey N click = bank N switch in the editor's view,
        // also onto a bank with no V-Pot bound yet.
        if (r.uf8->kind == Uf8Control::TopSoftKey) reasixty_setSoftKeyBank(r.strip);
        else                                       fxlUf8Click_(*r.uf8, fxlUf8Ctl_(*r.uf8));
    } else if (r.dev == 2) {
        fxlUf1Click_(fxlUf1Cell_(g_fx, r.softKeys, r.idx), r.softKeys);
    }
}

void surfaceDropParam(const std::string& slot, int param)
{
    const UserPluginMap* editing = resolve();
    const SlotRef r = slotRef(editing, slot);
    if (r.dev < 0 || param < 0 || param >= paramCountFor_(*editing, g_fx)) return;
    if (r.dev == 0) {
        const PluginMap* topo = canonicalTopology_(editing->domain);
        if (topo && findSlotByLinkIdx(*topo, r.uc1->linkIdx)) fxlUc1DropParam_(*r.uc1, *topo, param);
    } else if (r.dev == 1 && r.uf8 && r.uf8->kind != Uf8Control::TopSoftKey) {
        uf8Follow();
        fxlUf8DropParam_(*r.uf8, fxlUf8Ctl_(*r.uf8), param);
    } else if (r.dev == 2) {
        fxlUf1DropParam_(fxlUf1Cell_(g_fx, r.softKeys, r.idx), r.softKeys, param);
    }
}

void surfaceGrab(const std::string& slot)
{
    g_grab = {};
    const UserPluginMap* editing = resolve();
    const SlotRef r = slotRef(editing, slot);
    if (r.dev == 0) {
        const PluginMap* topo = canonicalTopology_(editing->domain);
        if (!topo) return;
        const FxlUc1Ctl c = fxlUc1Ctl_(*r.uc1, *topo);
        if (fxlUc1Draggable_(c)) g_grab = {0, r.uc1->linkIdx, g_fxLearnEditLayer, fxlUc1Class_(*r.uc1)};
    } else if (r.dev == 1 && r.uf8 && r.uf8->kind == Uf8Control::VPot) {
        uf8Follow();
        const FxlUf8Ctl c = fxlUf8Ctl_(*r.uf8);
        if (fxlUf8Draggable_(*r.uf8, c)) g_grab = {1, g_uf8EditingFaderBank, c.bank, r.strip};
    } else if (r.dev == 2) {
        const FxlUf1Cell c = fxlUf1Cell_(g_fx, r.softKeys, r.idx);
        if (fxlUf1Draggable_(c)) g_grab = {2, r.softKeys ? 1 : 0, c.pos, 0};
    }
}

void surfaceDropControl(const std::string& to, bool meta, bool alt)
{
    const Grab from = g_grab;
    g_grab = {};
    const UserPluginMap* editing = resolve();
    const SlotRef r = slotRef(editing, to);
    if (r.dev < 0 || r.dev != from.dev) return;
    const bool copy = softKeyDropFor_(meta, alt) == uf8::bindings::SoftKeyDrop::Copy;
    if (r.dev == 0) {
        const PluginMap* topo = canonicalTopology_(editing->domain);
        if (topo && findSlotByLinkIdx(*topo, r.uc1->linkIdx)) fxlUc1DropControl_(from.a, from.b, from.c, *r.uc1, copy);
    } else if (r.dev == 1 && r.uf8) {
        uf8Follow();
        fxlUf8DropVpot_(from.a, from.b, from.c, *r.uf8, fxlUf8Ctl_(*r.uf8), copy);
    } else if (r.dev == 2) {
        fxlUf1DropCell_(from.a == 1, from.b, r.softKeys, fxlUf1Cell_(g_fx, r.softKeys, r.idx).pos, copy);
    }
}

void surfaceDwell(const std::string& key)
{
    const UserPluginMap* editing = resolve();
    if (!editing) return;
    const int mockup = fxlMockupFor_(editing);
    // Only the drag that is under way opens anything, and only on its own surface.
    if (g_grab.dev != mockup) return;
    const size_t colon = key.find(':');
    if (colon == std::string::npos) return;
    const std::string what = key.substr(0, colon);
    const int n = std::atoi(key.c_str() + colon + 1);
    if (mockup == 0 && what == "layer") {
        if (n >= 0 && n < kNumFxLayers) g_fxLearnEditLayer = n;
    } else if (mockup == 1 && what == "tsk") {
        if (n >= 1 && n <= 8) reasixty_setSoftKeyBank(n - 1);
    } else if (mockup == 1 && what == "fbank") {
        if (n >= 0 && n < uf8::kUserUf8FaderBankCount) fxlUf8SetFaderBank_(n);
    } else if (mockup == 2 && what == "page") {
        if (n >= 0 && n < g_uf1Pages.shownPages) fxlUf1PickPage_(g_uf1Pages, n);
    }
}

// ---- the rows around the drawing ---------------------------------------------------
Uc1Row uc1Row()
{
    Uc1Row r;
    r.layer = g_fxLearnEditLayer;
    if (g_fxLearnEditLayer != uf8::FxLayer::Normal) r.hint = fxlLayerHint_();
    r.unbindAllText = fxlUc1UnbindAllText_();
    return r;
}
void uc1SetLayer(int layer)
{
    if (layer >= 0 && layer < kNumFxLayers) g_fxLearnEditLayer = layer;
}
void uc1CopyFromNormal()
{
    if (resolve() && g_fxLearnEditLayer != uf8::FxLayer::Normal) copyNormalToEditLayer_();
}
void uc1UnbindAll()
{
    if (resolve()) fxlUc1UnbindAll_();
}

std::vector<OffFace> offFace()
{
    std::vector<OffFace> out;
    const UserPluginMap* editing = resolve();
    if (!editing || fxlMockupFor_(editing) != 0) return out;
    const PluginMap* topo = canonicalTopology_(editing->domain);
    if (!topo) return out;
    for (const FxlOffFace& o : fxlOffFace_(editing, topo, g_fx)) out.push_back({o.linkIdx, o.row});
    return out;
}
void offFaceClear(int linkIdx)
{
    for (const OffFace& o : offFace())
        if (o.linkIdx == linkIdx) { fxlOffFaceClear_(linkIdx); return; }
}

ExtFuncs extFuncs()
{
    ExtFuncs out;
    const UserPluginMap* editing = resolve();
    if (!editing || fxlMockupFor_(editing) != 0 || editing->domain != uf8::Domain::ChannelStrip) return out;
    out.shown      = true;
    out.noSnapshot = editing->paramSnapshot.empty();
    for (int slot = 0; slot < static_cast<int>(editing->extFuncs.size()); ++slot) {
        const auto& e = editing->extFuncs[static_cast<size_t>(slot)];
        out.slots.push_back({g_listeningExt == slot, e.name, e.vst3Param, fxlExtPreview_(editing, slot)});
    }
    return out;
}
namespace {
// The map with its EXT FUNCS slot `slot`, null if there is none.
const UserPluginMap* extMap(int slot)
{
    const UserPluginMap* editing = resolve();
    if (!editing || fxlMockupFor_(editing) != 0 || editing->domain != uf8::Domain::ChannelStrip) return nullptr;
    return (slot >= 0 && slot < static_cast<int>(editing->extFuncs.size())) ? editing : nullptr;
}
} // namespace
std::vector<Choice> extParamChoices(int slot)
{
    std::vector<Choice> out;
    const UserPluginMap* editing = extMap(slot);
    if (!editing) return out;
    const int cur = editing->extFuncs[static_cast<size_t>(slot)].vst3Param;
    for (const auto& pi : editing->paramSnapshot) out.push_back({pi.name, pi.vst3Param, pi.vst3Param == cur});
    return out;
}
void extToggleLearn(int slot)
{
    if (extMap(slot)) fxlExtToggleLearn_(slot);
}
void extSetName(int slot, const std::string& text)
{
    if (const UserPluginMap* editing = extMap(slot))
        setExtFunc_(slot, fieldText(text, kExtNameMaxBytes), editing->extFuncs[static_cast<size_t>(slot)].vst3Param);
}
void extSetParam(int slot, int param)
{
    const UserPluginMap* editing = extMap(slot);
    if (!editing) return;
    bool known = param < 0;
    for (const auto& pi : editing->paramSnapshot) known = known || pi.vst3Param == param;
    if (known) setExtFunc_(slot, editing->extFuncs[static_cast<size_t>(slot)].name, param < 0 ? -1 : param);
}
void extSendToUf1(int slot)
{
    const UserPluginMap* editing = extMap(slot);
    if (!editing) return;
    const auto e = editing->extFuncs[static_cast<size_t>(slot)];   // by value: the call below changes the catalog
    if (e.vst3Param >= 0) sendToUf1_(g_editingMatch, e.vst3Param, e.name);
}

Uf8Row uf8Row()
{
    Uf8Row r;
    r.faderBank  = ::reasixty_uf8FaderBank();
    r.faderBanks = uf8::kUserUf8FaderBankCount;
    if (const UserPluginMap* editing = resolve()) r.pluginNames = editing->usePluginNames;
    return r;
}
void uf8SetPluginNames(bool on)
{
    if (resolve()) uf8SetPluginNames_(g_editingMatch, on);
}
void uf8SetFaderBank(int bank)
{
    if (resolve() && bank >= 0 && bank < uf8::kUserUf8FaderBankCount) fxlUf8SetFaderBank_(bank);
}
void uf8UnbindAll()
{
    if (resolve()) fxlUf8UnbindAll_();
}

Uf1Row uf1Row()
{
    Uf1Row r;
    const UserPluginMap* editing = resolve();
    if (!editing) return r;
    const FxlUf1Pages& pg = g_uf1Pages;
    for (int p = 0; p < pg.shownPages; ++p) r.pages.push_back({fxlUf1PageLabel_(pg, p), fxlUf1PageIsSpare_(pg, p)});
    r.page     = g_uf1EditingPage;
    r.linked   = pg.linked;
    r.eqShown  = showsDev(kDevUf1);
    r.eqGlobal = ::reasixty_uf1EqGraphLearned();
    r.eqMode   = uf1EqGraphMode_(g_editingMatch);
    r.eqFollow = fxlUf1EqFollowLabel_(r.eqGlobal);
    return r;
}
void uf1SetPage(int page)
{
    if (resolve() && page >= 0 && page < g_uf1Pages.shownPages) fxlUf1PickPage_(g_uf1Pages, page);
}
void uf1Fill(int which)
{
    if (resolve() && which >= 0 && which <= 2) fxlUf1Fill_(which, g_fx);
}
void uf1UnbindAll()
{
    if (resolve()) fxlUf1UnbindAll_();
}
void uf1SetEqGlobal(bool on) { ::reasixty_setUf1EqGraphLearned(on); }
void uf1SetEqMode(int mode)
{
    if (resolve() && mode >= 0 && mode <= 2) setUf1EqGraph_(g_editingMatch, mode);
}

// ---- the menus ---------------------------------------------------------------------------
std::vector<int> ledPalette()
{
    std::vector<int> out;
    int n = 0;
    uf8::selPaletteRgb(&n);
    for (int i = 0; i < n; ++i) out.push_back(paletteRgb(i));
    return out;
}

namespace {
// A UC1 control with its state, if `slot` names one that has a menu.
struct Uc1At {
    bool              ok = false;
    const Uc1Control* ctrl = nullptr;
    const PluginMap*  topo = nullptr;
    FxlUc1Ctl         c;
};
Uc1At uc1At(const std::string& slot)
{
    Uc1At a;
    const UserPluginMap* editing = resolve();
    const SlotRef r = slotRef(editing, slot);
    if (r.dev != 0) return a;
    a.topo = canonicalTopology_(editing->domain);
    if (!a.topo) return a;
    a.ctrl = r.uc1;
    a.c    = fxlUc1Ctl_(*r.uc1, *a.topo);
    a.ok   = fxlUc1HasMenu_(a.c);
    return a;
}
bool isKnob(const Uc1At& a) { return a.ok && a.ctrl->kind == Uc1Control::Knob; }
// A UF8 control with its state, if `slot` names one (not a colour bar).
struct Uf8At {
    bool              ok = false;
    const Uf8Control* ctrl = nullptr;
    FxlUf8Ctl         c;
};
Uf8At uf8At(const std::string& slot)
{
    Uf8At a;
    const SlotRef r = slotRef(resolve(), slot);
    if (r.dev != 1 || !r.uf8) return a;
    uf8Follow();
    a.ctrl = r.uf8;
    a.c    = fxlUf8Ctl_(*r.uf8);
    a.ok   = true;
    return a;
}
// One that has the menu of a bound control: not a soft-key, and bound.
bool hasUf8Menu(const Uf8At& a) { return a.ok && a.ctrl->kind != Uf8Control::TopSoftKey && a.c.isMapped; }
bool isVpot(const Uf8At& a) { return hasUf8Menu(a) && a.ctrl->kind == Uf8Control::VPot; }
// A UF1 cell with its state, if `slot` names one.
struct Uf1At {
    bool       ok = false;
    bool       softKeys = false;
    int        idx = 0;
    FxlUf1Cell c;
};
Uf1At uf1At(const std::string& slot)
{
    Uf1At a;
    const SlotRef r = slotRef(resolve(), slot);
    if (r.dev != 2) return a;
    a.softKeys = r.softKeys;
    a.idx      = r.idx;
    a.c        = fxlUf1Cell_(g_fx, r.softKeys, r.idx);
    a.ok       = true;
    return a;
}
Travel travelOf(const FxlTravel& t, float rangeMin, float rangeMax)
{
    Travel out;
    out.rangeMin = rangeMin;
    out.rangeMax = rangeMax;
    out.note     = t.note;
    out.reach    = t.reach;
    return out;
}
FxlTravel uc1Travel(const Uc1At& a)
{
    const FxlUc1MenuVals mv = fxlUc1MenuVals_(a.ctrl->linkIdx);
    return fxlTravel_(g_fx, a.c.mapped, mv.rangeMin, mv.rangeMax, mv.hasCurve, mv.sensitivity != 1.0f);
}
FxlTravel uf8Travel(const Uf8At& a, const uf8::KnobTravel& cur)
{
    return fxlTravel_(g_fx, a.c.mapped, cur.rangeMin, cur.rangeMax, !cur.curvePoints.empty(), cur.sensitivity != 1.0f);
}
} // namespace

Uc1Menu uc1Menu(const std::string& slot)
{
    Uc1Menu m;
    const Uc1At a = uc1At(slot);
    if (!a.ok) return m;
    const FxlUc1MenuVals mv = fxlUc1MenuVals_(a.ctrl->linkIdx);
    m.has      = true;
    m.title    = fxlUc1MenuTitle_(a.c, g_fx);
    m.inverted = mv.inverted;
    m.trackPolarityRow = fxlUc1HasTrackPolarity_(*a.ctrl);
    m.trackPolarity    = m.trackPolarityRow && getUseTrackPolarity_();
    m.steps    = a.c.isStepCycleCtrl;
    m.knob     = a.ctrl->kind == Uc1Control::Knob;
    m.bipolar  = mv.polarity == uf8::VPotPolarity::Bipolar;
    if (m.knob) m.travel = travelOf(uc1Travel(a), mv.rangeMin, mv.rangeMax);
    m.pushReset = mv.defaultNorm;
    m.centre    = fxlShowCentre_(m.bipolar, mv.defaultNorm);
    m.live      = g_fx.ok;
    m.label     = mv.label;
    m.bound     = a.c.isMapped;
    return m;
}
void uc1SetTrackPolarity(bool on)
{
    if (resolve()) setUseTrackPolarity_(on);
}
void uc1ApplyFeelToAll(const std::string& slot)
{
    const Uc1At a = uc1At(slot);
    if (isKnob(a)) applyFeelToAllSlots_(feelFromLinkSlot_(a.ctrl->linkIdx));
}
void uc1SendToUf1(const std::string& slot)
{
    const Uc1At a = uc1At(slot);
    if (a.ok) fxlUc1SendToUf1_(a.ctrl->linkIdx);
}

Uf8KeyMenu uf8KeyMenu(const std::string& slot)
{
    Uf8KeyMenu m;
    const Uf8At a = uf8At(slot);
    if (!a.ok || a.ctrl->kind != Uf8Control::TopSoftKey) return m;
    const int strip = a.ctrl->strip;
    m.title  = fxlUf8SoftKeyMenuTitle_(strip);
    m.label  = getUf8TopSoftKeyLabel_(strip);
    m.colour = static_cast<int>(getUf8TopSoftKeyColour_(strip));
    m.bound  = a.c.isMapped;
    m.fillSequential = m.bound && fxlUf8CanFillSeq_(strip, a.c.mapped, g_fx);
    return m;
}
void uf8KeySetColour(const std::string& slot, int paletteIndex)
{
    const Uf8At a = uf8At(slot);
    if (!a.ok || a.ctrl->kind != Uf8Control::TopSoftKey) return;
    const int rgb = paletteIndex < 0 ? 0xFFFFFF : paletteRgb(paletteIndex);
    if (rgb >= 0) setUf8TopSoftKeyColour_(a.ctrl->strip, static_cast<uint32_t>(rgb));
}
void uf8KeyClearVpot(const std::string& slot)
{
    const Uf8At a = uf8At(slot);
    if (a.ok && a.ctrl->kind == Uf8Control::TopSoftKey && a.c.isMapped) unbindUf8_(Uf8Control::VPot, a.ctrl->strip, a.c.bank);
}

Uf8Menu uf8Menu(const std::string& slot)
{
    Uf8Menu m;
    const Uf8At a = uf8At(slot);
    if (!hasUf8Menu(a)) return m;
    const int strip = a.ctrl->strip, bank = a.c.bank;
    m.has      = true;
    m.kind     = a.ctrl->kind;
    m.title    = fxlUf8MenuTitle_(*a.ctrl, a.c, g_fx);
    m.inverted = uf8Inverted_(a.ctrl->kind, strip, bank);
    m.live     = g_fx.ok;
    if (a.ctrl->kind == Uf8Control::VPot) {
        uf8::KnobTravel cur{};
        m.travelShown = fetchUf8VPotTravel_(strip, bank, cur);
        if (m.travelShown) m.travel = travelOf(uf8Travel(a, cur), cur.rangeMin, cur.rangeMax);
        const FxlUf8VpotVals vv = fxlUf8VpotVals_(strip, bank);
        m.mode      = vv.mode == uf8::VPotMode::Toggle ? 1 : vv.mode == uf8::VPotMode::StepCycle ? 2 : 0;
        m.label     = vv.label;
        m.pushReset = vv.deflt;
        m.bipolar   = getUf8VPotPolarity_(strip, bank) == uf8::VPotPolarity::Bipolar;
        m.centre    = fxlShowCentre_(m.bipolar, vv.deflt);
    } else if (a.ctrl->kind == Uf8Control::Fader) {
        m.label = fxlUf8FaderLabel_(strip);
    } else {
        m.colour = static_cast<int>(getUf8Colour_(a.ctrl->kind, strip, bank));
    }
    m.fillSequential = !isUf8Nav(*a.ctrl) && fxlUf8CanFillSeq_(strip, a.c.mapped, g_fx);
    return m;
}
void uf8SetMode(const std::string& slot, int mode)
{
    const Uf8At a = uf8At(slot);
    if (!isVpot(a)) return;
    if (mode == 0)      setUf8VPotMode_(a.ctrl->strip, a.c.bank, uf8::VPotMode::Value);
    else if (mode == 1) setUf8VPotMode_(a.ctrl->strip, a.c.bank, uf8::VPotMode::Toggle);
    else if (mode == 2) fxlUf8SetStepCycle_(a.ctrl->strip, a.c.bank, a.c.mapped, g_fx);
}
void uf8SetColour(const std::string& slot, int paletteIndex)
{
    const Uf8At a = uf8At(slot);
    if (!hasUf8Menu(a)) return;
    const int kind = a.ctrl->kind;
    if (kind != Uf8Control::SoloBtn && kind != Uf8Control::CutBtn && kind != Uf8Control::SelBtn) return;
    const int rgb = paletteIndex < 0 ? 0 : paletteRgb(paletteIndex);
    if (rgb >= 0) setUf8Colour_(kind, a.ctrl->strip, a.c.bank, static_cast<uint32_t>(rgb));
}
void fillSequential(const std::string& slot)
{
    const Uf8At a = uf8At(slot);
    if (!a.ok || !a.c.isMapped || isUf8Nav(*a.ctrl)) return;
    if (!fxlUf8CanFillSeq_(a.ctrl->strip, a.c.mapped, g_fx)) return;
    // A soft-key fills its V-Pots.
    const int kind = a.ctrl->kind == Uf8Control::TopSoftKey ? static_cast<int>(Uf8Control::VPot) : static_cast<int>(a.ctrl->kind);
    fillSequentialUf8_(kind, a.ctrl->strip, a.c.bank, a.c.mapped, g_fx);
}

int uf8BarColour(const std::string& slot)
{
    const SlotRef r = slotRef(resolve(), slot);
    if (r.dev != 1 || !r.bar) return 0;
    uf8Follow();
    return static_cast<int>(getUf8StripColour_(r.strip, reasixty_softKeyBankRaw()));
}
void uf8BarSetColour(const std::string& slot, int paletteIndex)
{
    const SlotRef r = slotRef(resolve(), slot);
    if (r.dev != 1 || !r.bar) return;
    uf8Follow();
    const int rgb = paletteIndex < 0 ? 0 : paletteRgb(paletteIndex);
    if (rgb >= 0) setUf8StripColour_(r.strip, reasixty_softKeyBankRaw(), static_cast<uint32_t>(rgb));
}
void uf8BarFillAll(int paletteIndex)
{
    const UserPluginMap* editing = resolve();
    if (!editing || fxlMockupFor_(editing) != 1) return;
    uf8Follow();
    const int rgb = paletteIndex < 0 ? 0 : paletteRgb(paletteIndex);
    if (rgb >= 0) fillAllStripColours_(reasixty_softKeyBankRaw(), static_cast<uint32_t>(rgb));
}

Uf1Menu uf1Menu(const std::string& slot)
{
    Uf1Menu m;
    const Uf1At a = uf1At(slot);
    if (!a.ok) return m;
    const uf8::UserUf1Slot snap = fxlUf1Snap_(a.softKeys, a.c.pos);
    m.softKey   = a.softKeys;
    m.header    = fxlUf1MenuHeader_(a.c, a.softKeys, a.idx);
    m.bound     = a.c.isMapped;
    m.bipolar   = snap.polarity == uf8::VPotPolarity::Bipolar;
    m.pushReset = snap.defaultNorm;
    m.centre    = fxlShowCentre_(m.bipolar, snap.defaultNorm);
    m.capture   = g_fx.ok && a.c.mapped >= 0;
    if (a.softKeys) {
        for (const Uf1SpecialChoice& c : kUf1Specials) m.actions.push_back(c.label);
        m.action = fxlUf1SpecialIndex_(snap.special);
        m.led    = static_cast<int>(snap.ledRgb & 0xFFFFFFu);
        const FxlUf1StepColours sc = fxlUf1StepColours_(g_fx, a.c.pos, a.c.mapped);
        m.stepColours        = sc.show;
        m.stepColoursTooMany = sc.tooMany;
        for (const FxlUf1StepColours::Row& row : sc.rows) m.stepRows.push_back({static_cast<int>(row.rgb & 0xFFFFFFu), row.text});
    }
    m.inverted = snap.inverted;
    if (m.bound) {
        const FxlUf1Uc1Targets ut = fxlUf1Uc1Targets_(g_fx);
        m.sendState = ut.state;
        for (const FxlUf1Uc1Targets::Item& it : ut.items) m.sendTargets.push_back({it.linkIdx, it.label});
    }
    m.nameCaption = fxlUf1NameCaption_(a.softKeys);
    m.name        = fxlUf1NameSeed_(a.softKeys, a.c.pos, a.c.mapped);
    m.nameClear   = fxlUf1NameClearable_(a.softKeys, a.c.pos, a.c.mapped);
    return m;
}
void uf1Learn(const std::string& slot)
{
    const Uf1At a = uf1At(slot);
    if (a.ok) fxlUf1Arm_(a.softKeys, a.c.pos);
}
void uf1SetAction(const std::string& slot, int action)
{
    const Uf1At a = uf1At(slot);
    if (a.ok && a.softKeys && action >= 0 && action < static_cast<int>(std::size(kUf1Specials)))
        setUf1Special_(a.c.pos, kUf1Specials[action].v);
}
void uf1SetLed(const std::string& slot, int paletteIndex)
{
    const Uf1At a = uf1At(slot);
    if (!a.ok || !a.softKeys) return;
    const int rgb = paletteIndex < 0 ? 0 : paletteRgb(paletteIndex);
    if (rgb >= 0) setUf1LedRgb_(a.c.pos, static_cast<uint32_t>(rgb));
}
void uf1SetStepColour(const std::string& slot, int step, int paletteIndex)
{
    const Uf1At a = uf1At(slot);
    if (!a.ok || !a.softKeys) return;
    const FxlUf1StepColours sc = fxlUf1StepColours_(g_fx, a.c.pos, a.c.mapped);
    if (step < 0 || step >= static_cast<int>(sc.rows.size())) return;
    const int rgb = paletteIndex < 0 ? 0 : paletteRgb(paletteIndex);
    if (rgb >= 0) setUf1StepRgb_(a.c.pos, step, static_cast<uint32_t>(rgb));
}
void uf1SendToUc1(const std::string& slot, int linkIdx)
{
    const Uf1At a = uf1At(slot);
    if (!a.ok || !a.c.isMapped) return;
    const FxlUf1Uc1Targets ut = fxlUf1Uc1Targets_(g_fx);
    for (const FxlUf1Uc1Targets::Item& it : ut.items)
        if (it.linkIdx == linkIdx) { fxlUf1SendToUc1_(a.softKeys, a.c.pos, linkIdx); return; }
}

void toggleInverted(const std::string& slot)
{
    if (const Uc1At a = uc1At(slot); a.ok) { toggleInverted_(a.ctrl->linkIdx); return; }
    if (const Uf8At a = uf8At(slot); hasUf8Menu(a)) { toggleUf8Inverted_(a.ctrl->kind, a.ctrl->strip, a.c.bank); return; }
    if (const Uf1At a = uf1At(slot); a.ok && a.c.isMapped) toggleUf1Inverted_(a.softKeys, a.c.pos);
}
void setBipolar(const std::string& slot, bool on)
{
    const uf8::VPotPolarity p = on ? uf8::VPotPolarity::Bipolar : uf8::VPotPolarity::Unipolar;
    if (const Uc1At a = uc1At(slot); isKnob(a)) { setSlotPolarity_(a.ctrl->linkIdx, p); return; }
    if (const Uf8At a = uf8At(slot); isVpot(a)) { setUf8VPotPolarity_(a.ctrl->strip, a.c.bank, p); return; }
    if (const Uf1At a = uf1At(slot); a.ok && !a.softKeys) fxlUf1SetBipolar_(a.softKeys, a.c.pos, on);
}
void setRange(const std::string& slot, bool upper, double v)
{
    if (const Uc1At a = uc1At(slot); isKnob(a)) {
        const float x = fxlTravelSnap_(uc1Travel(a), static_cast<float>(v));
        if (upper) setSlotRangeMax_(a.ctrl->linkIdx, x);
        else       setSlotRangeMin_(a.ctrl->linkIdx, x);
        return;
    }
    if (const Uf8At a = uf8At(slot); isVpot(a)) {
        uf8::KnobTravel cur{};
        if (!fetchUf8VPotTravel_(a.ctrl->strip, a.c.bank, cur)) return;
        const float x = fxlTravelSnap_(uf8Travel(a, cur), static_cast<float>(v));
        if (upper) setUf8VPotRangeMax_(a.ctrl->strip, a.c.bank, x);
        else       setUf8VPotRangeMin_(a.ctrl->strip, a.c.bank, x);
    }
}
void captureRange(const std::string& slot, bool upper)
{
    if (!resolve() || !g_fx.ok) return;
    int mapped = -1;
    if (const Uc1At a = uc1At(slot); isKnob(a)) mapped = a.c.mapped;
    else if (const Uf8At b = uf8At(slot); isVpot(b)) mapped = b.c.mapped;
    else return;
    setRange(slot, upper, TrackFX_GetParamNormalized(g_fx.tr, g_fx.fxIdx, mapped));
}
void resetRange(const std::string& slot)
{
    if (const Uc1At a = uc1At(slot); isKnob(a)) {
        setSlotRangeMin_(a.ctrl->linkIdx, 0.0f);
        setSlotRangeMax_(a.ctrl->linkIdx, 1.0f);
        return;
    }
    if (const Uf8At a = uf8At(slot); isVpot(a)) {
        setUf8VPotRangeMin_(a.ctrl->strip, a.c.bank, 0.0f);
        setUf8VPotRangeMax_(a.ctrl->strip, a.c.bank, 1.0f);
    }
}
void setPushReset(const std::string& slot, double v)
{
    if (const Uc1At a = uc1At(slot); isKnob(a)) { setSlotDefaultNorm_(a.ctrl->linkIdx, v); return; }
    if (const Uf8At a = uf8At(slot); isVpot(a)) { setUf8DefaultNorm_(a.ctrl->strip, a.c.bank, v); return; }
    if (const Uf1At a = uf1At(slot); a.ok && !a.softKeys) setUf1DefaultNorm_(a.softKeys, a.c.pos, v);
}
void capturePushReset(const std::string& slot)
{
    if (!resolve() || !g_fx.ok) return;
    int mapped = -1;
    if (const Uc1At a = uc1At(slot); isKnob(a)) mapped = a.c.mapped;
    else if (const Uf8At b = uf8At(slot); isVpot(b)) mapped = b.c.mapped;
    else if (const Uf1At c = uf1At(slot); c.ok && !c.softKeys && c.c.mapped >= 0) mapped = c.c.mapped;
    else return;
    setPushReset(slot, TrackFX_GetParamNormalized(g_fx.tr, g_fx.fxIdx, mapped));
}
void setLabel(const std::string& slot, const std::string& text)
{
    if (const Uc1At a = uc1At(slot); a.ok) {
        setCustomLabel_(a.ctrl->linkIdx, fieldText(text, kCtlLabelMaxBytes));
        return;
    }
    if (const Uf8At a = uf8At(slot); a.ok) {
        const std::string t = fieldText(text, kUf8LabelMaxBytes);
        if (a.ctrl->kind == Uf8Control::TopSoftKey)      setUf8TopSoftKeyLabel_(a.ctrl->strip, t);
        else if (!hasUf8Menu(a))                         return;
        else if (a.ctrl->kind == Uf8Control::VPot)       setUf8Label_(a.ctrl->strip, a.c.bank, t);
        else if (a.ctrl->kind == Uf8Control::Fader)      setUf8FaderLabel_(a.ctrl->strip, t);
        return;
    }
    if (const Uf1At a = uf1At(slot); a.ok) setUf1CustomLabel_(a.softKeys, a.c.pos, fieldText(text, kCtlLabelMaxBytes).c_str());
}
void clearBinding(const std::string& slot)
{
    if (const Uc1At a = uc1At(slot); a.ok) { fxlUc1Clear_(a.ctrl->linkIdx); return; }
    if (const Uf8At a = uf8At(slot); hasUf8Menu(a)) { fxlUf8Clear_(*a.ctrl, a.c); return; }
    if (const Uf1At a = uf1At(slot); a.ok && a.c.isMapped) unbindUf1_(a.softKeys, a.c.pos);
}

// ---- a push / step cycle's list ----------------------------------------------------------
namespace {
// The list a slot's menu carries, with how it is read and written.
struct StepTarget {
    bool ok = false;
    bool uc1 = false;
    int  boundParam = -1;
    int  addKey = 0;
    std::function<std::vector<uf8::PushStep>()>     read;
    std::function<void(std::vector<uf8::PushStep>)> write;
};
StepTarget stepTarget(const std::string& slot)
{
    StepTarget t;
    if (const Uc1At a = uc1At(slot); a.ok) {
        if (!a.c.isStepCycleCtrl) return t;
        const int linkIdx = a.ctrl->linkIdx;
        t.ok = true;
        t.uc1 = true;
        t.boundParam = a.c.isMapped ? a.c.mapped : -1;
        t.addKey = linkIdx;
        t.read  = [linkIdx] { return slotPushSteps_(linkIdx); };
        t.write = [linkIdx](std::vector<uf8::PushStep> v) { setSlotPushSteps_(linkIdx, std::move(v)); };
        return t;
    }
    if (const Uf8At a = uf8At(slot); isVpot(a)) {
        const int st = a.ctrl->strip, bk = a.c.bank;
        if (fxlUf8VpotVals_(st, bk).mode != uf8::VPotMode::StepCycle) return t;
        t.ok = true;
        t.boundParam = a.c.mapped;
        t.addKey = fxlUf8StepAddKey_(st, bk);
        t.read  = [st, bk] { return uf8VpotSteps_(st, bk); };
        t.write = [st, bk](std::vector<uf8::PushStep> v) { setUf8VpotSteps_(st, bk, std::move(v)); };
        return t;
    }
    if (const Uf1At a = uf1At(slot); a.ok && a.softKeys) {
        const int pp = a.c.pos;
        t.ok = true;
        t.boundParam = a.c.mapped;
        t.addKey = fxlUf1StepAddKey_(pp);
        t.read  = [pp] { return uf1PushSteps_(true, pp); };
        t.write = [pp](std::vector<uf8::PushStep> v) { setUf1PushSteps_(true, pp, std::move(v)); };
    }
    return t;
}
// The list as it is shown, and "+ Add step" on this control.
FxlStepList stepList(const StepTarget& t)
{
    fxlStepAddFor_(t.addKey);
    return fxlStepList_(g_fx, editingMap(), t.boundParam, t.uc1, t.read());
}
} // namespace

Steps steps(const std::string& slot)
{
    Steps out;
    const StepTarget t = stepTarget(slot);
    if (!t.ok) return out;
    const UserPluginMap* editing = editingMap();
    const FxlStepList l = stepList(t);
    for (const uf8::PushStep& st : l.view) {
        bool foreign = false;
        StepRow row;
        row.text      = fxlStepRowText_(g_fx, editing, l, st, &foreign);
        row.enabled   = st.enabled;
        row.removable = fxlStepRemovable_(l, foreign);
        out.rows.push_back(std::move(row));
    }
    if (l.stored) out.resetLabel = fxlStepResetLabel_(l);
    out.filter     = g_fxlAddFilter;
    out.addPreview = fxlStepAddPreview_(g_fx, editing);
    out.addParam   = g_fxlAddParam;
    const FxlStepAddOpts ao = fxlStepAddOpts_(g_fx, editing, /*ceiling*/ !t.uc1);
    for (const auto& o : ao.options) out.addOptions.push_back(o.second);
    if (ao.current) out.addCurrent = ao.currentText;
    return out;
}
std::vector<Choice> stepAddParams(const std::string& slot)
{
    std::vector<Choice> out;
    const StepTarget t = stepTarget(slot);
    if (!t.ok) return out;
    fxlStepAddFor_(t.addKey);
    for (const auto& ent : fxlStepAddParams_(g_fx, editingMap())) out.push_back({ent.second, ent.first, ent.first == g_fxlAddParam});
    return out;
}
void stepSetEnabled(const std::string& slot, int row, bool on)
{
    const StepTarget t = stepTarget(slot);
    if (!t.ok) return;
    const FxlStepList l = stepList(t);
    if (row < 0 || row >= static_cast<int>(l.view.size())) return;
    std::vector<uf8::PushStep> v = l.view;
    v[static_cast<size_t>(row)].enabled = on;
    t.write(fxlStepCommit_(l, std::move(v)));
}
void stepRemove(const std::string& slot, int row)
{
    const StepTarget t = stepTarget(slot);
    if (!t.ok) return;
    const FxlStepList l = stepList(t);
    if (row < 0 || row >= static_cast<int>(l.view.size())) return;
    bool foreign = false;
    fxlStepRowText_(g_fx, editingMap(), l, l.view[static_cast<size_t>(row)], &foreign);
    if (!fxlStepRemovable_(l, foreign)) return;
    std::vector<uf8::PushStep> v = l.view;
    v.erase(v.begin() + row);
    t.write(fxlStepCommit_(l, std::move(v)));
}
void stepMove(const std::string& slot, int from, int to)
{
    const StepTarget t = stepTarget(slot);
    if (!t.ok) return;
    const FxlStepList l = stepList(t);
    const int n = static_cast<int>(l.view.size());
    if (from < 0 || to < 0 || from == to || from >= n || to >= n) return;
    t.write(fxlStepCommit_(l, fxlStepMoved_(l.view, from, to)));
}
void stepReset(const std::string& slot)
{
    const StepTarget t = stepTarget(slot);
    if (t.ok && !t.read().empty()) t.write({});
}
void stepAddSetFilter(const std::string& slot, const std::string& text)
{
    const StepTarget t = stepTarget(slot);
    if (!t.ok) return;
    fxlStepAddFor_(t.addKey);
    copyTo(g_fxlAddFilter, sizeof(g_fxlAddFilter), text);
}
void stepAddPickParam(const std::string& slot, int param)
{
    const StepTarget t = stepTarget(slot);
    if (!t.ok) return;
    fxlStepAddFor_(t.addKey);
    const UserPluginMap* editing = editingMap();
    if (!editing) return;
    for (const auto& ent : stepParamsFor_(g_fx, editing, paramCountFor_(*editing, g_fx)))
        if (ent.first == param) { g_fxlAddParam = param; return; }
}
void stepAddOption(const std::string& slot, int option)
{
    const StepTarget t = stepTarget(slot);
    if (!t.ok) return;
    const FxlStepList l = stepList(t);
    const FxlStepAddOpts ao = fxlStepAddOpts_(g_fx, editingMap(), /*ceiling*/ !t.uc1);
    if (option < 0 || option >= static_cast<int>(ao.options.size())) return;
    // Appended to the list as shown, so the bound param's options are
    // materialised too.
    std::vector<uf8::PushStep> v = l.view;
    v.push_back(uf8::PushStep{g_fxlAddParam, ao.options[static_cast<size_t>(option)].first, true});
    t.write(fxlStepCommit_(l, std::move(v)));
}
void stepAddCurrent(const std::string& slot)
{
    const StepTarget t = stepTarget(slot);
    if (!t.ok) return;
    const FxlStepList l = stepList(t);
    const FxlStepAddOpts ao = fxlStepAddOpts_(g_fx, editingMap(), /*ceiling*/ !t.uc1);
    if (!ao.current) return;
    std::vector<uf8::PushStep> v = l.view;
    v.push_back(uf8::PushStep{g_fxlAddParam, ao.currentNorm, true});
    t.write(fxlStepCommit_(l, std::move(v)));
}

// ---- feel presets -----------------------------------------------------------------------------
namespace {
// The knob a slot names, as the feel presets read and write it.
struct FeelTarget {
    bool ok = false;
    std::function<feel_presets::KnobFeel()>            current;
    std::function<void(const feel_presets::KnobFeel&)> apply;
};
FeelTarget feelTarget(const std::string& slot)
{
    FeelTarget t;
    if (const Uc1At a = uc1At(slot); isKnob(a)) {
        const int lid = a.ctrl->linkIdx;
        t.ok = true;
        t.current = [lid] { return feelFromLinkSlot_(lid); };
        t.apply   = [lid](const feel_presets::KnobFeel& f) { applyFeelToLinkSlot_(lid, f); };
    } else if (const Uf8At b = uf8At(slot); isVpot(b)) {
        const int st = b.ctrl->strip, bk = b.c.bank;
        t.ok = true;
        t.current = [st, bk] { return feelFromUf8VPot_(st, bk); };
        t.apply   = [st, bk](const feel_presets::KnobFeel& f) { applyFeelToUf8VPot_(st, bk, f); };
    } else if (const Uf1At c = uf1At(slot); c.ok && !c.softKeys) {
        const bool sk = c.softKeys;
        const int  pp = c.c.pos;
        t.ok = true;
        t.current = [sk, pp] { return feelFromUf1_(sk, pp); };
        t.apply   = [sk, pp](const feel_presets::KnobFeel& f) { applyFeelToUf1_(sk, pp, f); };
    }
    return t;
}
} // namespace

std::vector<FeelSlot> feelSlots()
{
    std::vector<FeelSlot> out;
    const auto& presets = feel_presets::get();
    for (int i = 0; i < feel_presets::kCount; ++i) out.push_back({fxlFeelSlotLabel_(i), presets[static_cast<size_t>(i)].used});
    return out;
}
bool feelSave(const std::string& slot, int preset)
{
    const FeelTarget t = feelTarget(slot);
    if (!t.ok || preset < 0 || preset >= feel_presets::kCount) return false;
    const bool asks = fxlFeelSave_(preset, t.current());
    // The name is asked for in this window; the ImGui pane's prompt stays shut.
    g_feelNamePrompt.requestOpen = false;
    return asks;
}
void feelApply(const std::string& slot, int preset)
{
    const FeelTarget t = feelTarget(slot);
    if (!t.ok || preset < 0 || preset >= feel_presets::kCount) return;
    const feel_presets::KnobFeel f = feel_presets::get()[static_cast<size_t>(preset)];
    if (f.used) t.apply(f);
}
void feelClear(int preset)
{
    if (preset >= 0 && preset < feel_presets::kCount && feel_presets::get()[static_cast<size_t>(preset)].used) feel_presets::clear(preset);
}
void feelReset(const std::string& slot)
{
    const FeelTarget t = feelTarget(slot);
    if (t.ok) t.apply(feel_presets::KnobFeel{});
}
std::string feelName() { return g_feelNamePrompt.buf; }
void feelNameSet(const std::string& text) { copyTo(g_feelNamePrompt.buf, sizeof(g_feelNamePrompt.buf), text); }
bool feelNameCommit() { return fxlFeelNameCommit_(); }

// ---- the curve editor ----------------------------------------------------------------------------
void curveOpen(const std::string& slot)
{
    CurveEditorTarget t;
    if (const Uc1At a = uc1At(slot); isKnob(a)) {
        t = curveTargetForSlot_(a.ctrl->linkIdx, a.c.slot && a.c.slot->name ? a.c.slot->name : nullptr);
    } else if (const Uf8At b = uf8At(slot); isVpot(b)) {
        uf8::KnobTravel cur{};
        if (!fetchUf8VPotTravel_(b.ctrl->strip, b.c.bank, cur)) return;
        t = curveTargetForUf8VPot_(b.ctrl->strip, b.c.bank, "V-Pot");
    } else if (const Uf1At c = uf1At(slot); c.ok && !c.softKeys) {
        t = curveTargetForUf1_(c.softKeys, c.c.pos, c.c.shown.c_str());
    } else {
        return;
    }
    // The target is the editor's one and only; which window shows it is each window's own.
    g_curveEditorTarget = std::move(t);
    g_curveShown = true;
}
Curve curve()
{
    Curve out;
    uf8::KnobTravel sl{};
    if (!g_curveShown || !g_curveEditorTarget.valid() || !g_curveEditorTarget.read(sl)) {
        g_curveShown = false;
        return out;
    }
    out.valid = true;
    out.sensitivityShown = g_curveEditorTarget.supportsSensitivity;
    out.sensitivity      = sl.sensitivity;
    double pStep = 0.0;
    int    numSteps = 0;
    out.stepped = g_curveEditorTarget.fetchSteppedInfo && g_curveEditorTarget.fetchSteppedInfo(pStep, numSteps);
    if (out.stepped) {
        out.steppedText = fxlCurveSteppedText_(numSteps, pStep);
        return out;
    }
    for (const auto& pt : sl.curvePoints) out.points.emplace_back(pt.first, fxlCurveCanvasNorm_(sl, pt.second));
    out.endLow  = fxlCurveCanvasNorm_(sl, sl.rangeMin);
    out.endHigh = fxlCurveCanvasNorm_(sl, sl.rangeMax);
    return out;
}
namespace {
// The curve the editor is on, if the web window shows it and it can be drawn on.
bool curveNow(uf8::KnobTravel& sl)
{
    if (!g_curveShown || !g_curveEditorTarget.valid() || !g_curveEditorTarget.read(sl)) return false;
    double pStep = 0.0;
    int    numSteps = 0;
    return !(g_curveEditorTarget.fetchSteppedInfo && g_curveEditorTarget.fetchSteppedInfo(pStep, numSteps));
}
} // namespace
void curveSetSensitivity(double v)
{
    if (g_curveShown && g_curveEditorTarget.valid() && g_curveEditorTarget.supportsSensitivity) fxlCurveSetSensitivity_(v);
}
void curveResetSensitivity()
{
    if (g_curveShown && g_curveEditorTarget.valid() && g_curveEditorTarget.supportsSensitivity) g_curveEditorTarget.setSensitivity(1.0f);
}
void curveAddPoint(double across, double up)
{
    uf8::KnobTravel sl{};
    if (curveNow(sl)) fxlCurveAddPoint_(sl, static_cast<float>(across), static_cast<float>(up));
}
int curveMovePoint(int point, double across, double up)
{
    uf8::KnobTravel sl{};
    if (!curveNow(sl)) return point;
    return fxlCurveMovePoint_(sl, point, static_cast<float>(across), static_cast<float>(up));
}
void curveRemovePoint(int point)
{
    uf8::KnobTravel sl{};
    if (curveNow(sl)) fxlCurveRemovePoint_(sl, point);
}
void curvePreset(int which)
{
    uf8::KnobTravel sl{};
    if (curveNow(sl) && which >= kFxlCurveLinear && which <= kFxlCurveResetAll) fxlCurvePreset_(sl, which);
}
void curveClose() { g_curveShown = false; }

} // namespace fxlweb
// ---- end of the web settings window's FX Learn (webui/FxLearnBackend.h) -------

// ---- for the Learn-HUD's web window (webui/HudBackend.h) -----------------------
// The two things the HUD's page needs from this file beyond what publishHud_
// sends it: the name the device drawing knows a UC1 control by, and the curve
// editor. Everything else of a HUD is behind its commands (hudRunCommand_ in
// main.cpp, which calls the hud…_ functions above).
namespace hudweb {

std::string uc1Slot(int idx)
{
    if (idx < 0 || idx >= kUc1ControlsCount) return {};
    // (The table's own type: this namespace has a Uc1Control of its own, the page's.)
    const auto& c = kUc1Controls[idx];
    return (c.domain == uf8::Domain::BusComp ? "bc_" : "cs_") + std::to_string(c.linkIdx);
}

namespace {

uf8::KnobTravel hudTravel_(const Detail& d)
{
    uf8::KnobTravel sl;
    sl.rangeMin    = static_cast<float>(d.rmin);
    sl.rangeMax    = static_cast<float>(d.rmax);
    sl.sensitivity = static_cast<float>(d.sens);
    for (const auto& pt : d.curve) sl.curvePoints.emplace_back(static_cast<float>(pt.first), static_cast<float>(pt.second));
    return sl;
}

// Runs one of the curve editor's rules (fxlCurve…_) on a HUD control.
// ⇨ The rules write to the editor's ONE target (g_curveEditorTarget), which the
// settings windows' curve editor may be standing on. So the HUD borrows it for
// the length of one call, as hudBridgeSlot_ borrows g_editingMatch, and puts it
// back: both windows can have their editor open. What the rule sets goes out
// as the HUD's own commands, the way the script sends them.
template <class F>
void hudCurveRun_(const CurveTarget& t, const Detail& d, F&& fn)
{
    const uf8::KnobTravel sl = hudTravel_(d);
    CurveEditorTarget mine;
    mine.read = [sl](uf8::KnobTravel& out) { out = sl; return true; };
    mine.isBipolar = [bipolar = d.pol == 1] { return bipolar; };
    mine.setCurvePoints = [t](std::vector<std::pair<float, float>> pts) {
        std::string csv;
        char one[48];
        for (size_t i = 0; i < pts.size(); ++i) {
            snprintf(one, sizeof(one), "%s%.4f:%.4f", i ? "," : "", pts[i].first, pts[i].second);
            csv += one;
        }
        char head[64];
        if (t.device == 2)      snprintf(head, sizeof(head), "uf1curve;%d;%d;", t.a, t.b);
        else if (t.device == 1) snprintf(head, sizeof(head), "uf8curve;%d;", t.a);
        else                    snprintf(head, sizeof(head), "curve;%d;%d;", t.a, t.b);
        command(head + csv);
    };
    mine.setSensitivity = [t](float v) {
        char cmd[96];
        if (t.device == 2)      snprintf(cmd, sizeof(cmd), "uf1field;%d;%d;3;%.6f", t.a, t.b, static_cast<double>(v));
        else if (t.device == 1) snprintf(cmd, sizeof(cmd), "uf8field;%d;3;%.6f", t.a, static_cast<double>(v));
        else                    snprintf(cmd, sizeof(cmd), "field;%d;%d;3;%.6f", t.a, t.b, static_cast<double>(v));
        command(cmd);
    };
    CurveEditorTarget theirs = std::move(g_curveEditorTarget);
    g_curveEditorTarget = std::move(mine);
    fn(sl);
    g_curveEditorTarget = std::move(theirs);
}

} // namespace

fxlweb::Curve curveShape(const Detail& d)
{
    fxlweb::Curve out;
    const uf8::KnobTravel sl = hudTravel_(d);
    out.valid       = true;
    out.sensitivity = sl.sensitivity;
    out.stepped     = d.stepped;
    if (out.stepped) return out;
    for (const auto& pt : sl.curvePoints) out.points.emplace_back(pt.first, fxlCurveCanvasNorm_(sl, pt.second));
    out.endLow  = fxlCurveCanvasNorm_(sl, sl.rangeMin);
    out.endHigh = fxlCurveCanvasNorm_(sl, sl.rangeMax);
    return out;
}
void curveAddPoint(const CurveTarget& t, const Detail& d, double across, double up)
{
    if (d.stepped) return;
    hudCurveRun_(t, d, [&](const uf8::KnobTravel& sl) { fxlCurveAddPoint_(sl, static_cast<float>(across), static_cast<float>(up)); });
}
void curveMovePoint(const CurveTarget& t, const Detail& d, int point, double across, double up)
{
    if (d.stepped) return;
    hudCurveRun_(t, d, [&](const uf8::KnobTravel& sl) { fxlCurveMovePoint_(sl, point, static_cast<float>(across), static_cast<float>(up)); });
}
void curveRemovePoint(const CurveTarget& t, const Detail& d, int point)
{
    if (d.stepped) return;
    hudCurveRun_(t, d, [&](const uf8::KnobTravel& sl) { fxlCurveRemovePoint_(sl, point); });
}
void curvePreset(const CurveTarget& t, const Detail& d, int which)
{
    if (d.stepped || which < kFxlCurveLinear || which > kFxlCurveResetAll) return;
    hudCurveRun_(t, d, [&](const uf8::KnobTravel& sl) { fxlCurvePreset_(sl, which); });
}
void curveSetSensitivity(const CurveTarget& t, double v)
{
    hudCurveRun_(t, Detail{}, [&](const uf8::KnobTravel&) { fxlCurveSetSensitivity_(v); });
}

} // namespace hudweb
// ---- end of the Learn-HUD's web window (webui/HudBackend.h) --------------------

// Every key that fires `builtinName`, as the Modes pane names them:
// "Layer 1 SOFT KEY 3 + Shift (long press); Layer 2 …". "" = bound nowhere.
// One text for the ImGui pane and the web window's (src/webui/Model_Modes.cpp).
// ⇨ EVERY key, not the first one found — the same lesson the dynamic-bank pager
// line learned (Frank 2026-08-26). Put a Nav toggle on two keys and this used to
// name one of them, which reads as "the other one does not do this".
// Silk-screen labels ("SOFT KEY 3"), not the internal binding ids, and the layer
// spelled out rather than "L1".
std::string settingsBoundKeysText(const char* builtinName)
{
    auto modShort = [](uf8::bindings::Modifier m) -> const char* {
        switch (m) {
            case uf8::bindings::Modifier::Plain: return "";
            case uf8::bindings::Modifier::Shift: return " + Shift";
            case uf8::bindings::Modifier::Cmd:   return " + Cmd";
            case uf8::bindings::Modifier::Ctrl:  return " + Ctrl";
        }
        return "";
    };
    const auto hits = uf8::bindings::findAllBoundTo(builtinName);
    std::string where;
    for (const auto& h : hits) {
        // A soft-key hit has no ButtonId — it reports its bank coordinates.
        const char* name = (h.id == uf8::bindings::ButtonId::None)
                         ? h.where.c_str()
                         : hwFaceLabel(h.id);
        if (!name || !*name) continue;
        char one[192];
        snprintf(one, sizeof(one), "Layer %d %s%s%s",
                      h.layer + 1, name, modShort(h.mod),
                      h.longPress ? " (long press)" : "");
        if (!where.empty()) where += "; ";
        where += one;
    }
    return where;
}

} // namespace uf8
// The timer's door to the deferred catalog write (see persistAndReport_).
void reasixty_flushCatalogSave(bool force)
{
    uf8::flushCatalogSave_(force);
}


// Commit a captured Touch-to-Learn rotary step-cycle onto a UF8 V-Pot slot.
// Global scope (matches the external-linkage decl in main.cpp). Mirrors
// hudUf8BindMatch_'s get/upsert/save pattern. Needs ≥2 steps for a usable
// rotary cycle.
bool reasixty_uf8CommitStepCycle(const std::string& match, int fb, int vb,
                                 int strip,
                                 const std::vector<uf8::PushStep>& steps)
{
    if (match.empty() || steps.size() < 2) return false;
    if (fb < 0 || fb >= uf8::kUserUf8FaderBankCount
        || vb < 0 || vb >= uf8::kUserUf8VpotBankCount
        || strip < 0 || strip > 7) return false;
    auto cat = uf8::user_plugins::get();   // copy
    for (auto& m : cat.maps) {
        if (m.match != match) continue;
        auto& bs = m.uf8.banks.banks[fb][vb][strip];
        bs.vpotSteps = steps;
        bs.vpotMode  = uf8::VPotMode::StepCycle;
        // Give the slot a primary param (first step) so readout / colour have
        // something to resolve; a macro keeps whatever was there.
        if (bs.vst3Param < 0) bs.vst3Param = steps.front().vst3Param;
        uf8::user_plugins::upsert(m);
        uf8::user_plugins::save();
        return true;
    }
    return false;
}

// Single captured button → bind the V-Pot to that param as a Toggle (push
// flips it), clearing any step list. Used when a Touch-to-Learn capture
// collected exactly one discrete press.
bool reasixty_uf8CommitSingleToggle(const std::string& match, int fb, int vb,
                                    int strip, int param)
{
    if (match.empty() || param < 0) return false;
    if (fb < 0 || fb >= uf8::kUserUf8FaderBankCount
        || vb < 0 || vb >= uf8::kUserUf8VpotBankCount
        || strip < 0 || strip > 7) return false;
    auto cat = uf8::user_plugins::get();   // copy
    for (auto& m : cat.maps) {
        if (m.match != match) continue;
        auto& bs = m.uf8.banks.banks[fb][vb][strip];
        bs.vpotSteps.clear();
        bs.vst3Param = param;
        bs.vpotMode  = uf8::VPotMode::Toggle;
        uf8::user_plugins::upsert(m);
        uf8::user_plugins::save();
        return true;
    }
    return false;
}

// UC1 knob captures: write the captured steps onto the UserLinkSlot at
// (match, layer, linkIdx). Creates the slot if the knob wasn't bound yet.
static uf8::SlotLayer* uc1CaptureLayer_(uf8::UserPluginMap& m, int layer,
                                        int linkIdx)
{
    uf8::UserLinkSlot* slot = nullptr;
    for (auto& s : m.slots) if (s.linkIdx == linkIdx) { slot = &s; break; }
    if (!slot) {
        uf8::UserLinkSlot ns{}; ns.linkIdx = linkIdx;
        m.slots.push_back(ns);
        slot = &m.slots.back();
    }
    return &uf8::fxLayerOf(*slot, layer);
}

bool reasixty_uc1CommitStepCycle(const std::string& match, int layer,
                                 int linkIdx,
                                 const std::vector<uf8::PushStep>& steps)
{
    if (match.empty() || steps.size() < 2 || linkIdx < 0) return false;
    auto cat = uf8::user_plugins::get();   // copy
    for (auto& m : cat.maps) {
        if (m.match != match) continue;
        uf8::SlotLayer* lay = uc1CaptureLayer_(m, layer, linkIdx);
        if (!lay) return false;
        lay->pushSteps = steps;
        uf8::user_plugins::upsert(m);
        uf8::user_plugins::save();
        return true;
    }
    return false;
}

bool reasixty_uc1CommitSingleParam(const std::string& match, int layer,
                                   int linkIdx, int param)
{
    if (match.empty() || linkIdx < 0 || param < 0) return false;
    auto cat = uf8::user_plugins::get();   // copy
    for (auto& m : cat.maps) {
        if (m.match != match) continue;
        uf8::SlotLayer* lay = uc1CaptureLayer_(m, layer, linkIdx);
        if (!lay) return false;
        lay->pushSteps.clear();
        lay->vst3Param = param;   // binary now clamps directionally on a knob
        uf8::user_plugins::upsert(m);
        uf8::user_plugins::save();
        return true;
    }
    return false;
}

// Learn-HUD payload exports — thin trampolines onto the helpers that live
// beside kUc1Controls in the anonymous namespace (same-TU access). main.cpp's
// publishers call these.
std::string reasixty_hudGeometryUc1()
{
    return uf8::hudGeometryUc1_();
}
void reasixty_hudPublishUc1(void* csTr, int csFx, void* bcTr, int bcFx,
                            int focusDom,
                            std::string& stateOut, std::string& assignOut)
{
    uf8::hudPublishUc1_(csTr, csFx, bcTr, bcFx, focusDom, stateOut, assignOut);
}
void reasixty_hudPublishUf8(void* tr, int fxIdx, const void* map,
                            int faderBank, int vpotBank, const char* bootShort,
                            bool focus, std::string& stateOut, std::string& assignOut,
                            std::string& banksOut, std::string& stripColsOut)
{
    uf8::hudPublishUf8_(tr, fxIdx, map, faderBank, vpotBank, bootShort, focus,
                        stateOut, assignOut, banksOut, stripColsOut);
}

// Learn-HUD interactivity (click-a-control + wiggle-to-learn). Driven by
// main.cpp's onTimer: arm with the active CS/BC targets, tick every frame.
void reasixty_hudArmLearn(int idx, void* csTr, int csFx, void* bcTr, int bcFx)
{
    uf8::hudArmLearn_(idx, csTr, csFx, bcTr, bcFx);
}
bool reasixty_hudBindParam(int idx, int vst3Param, int layer,
                           void* csTr, int csFx, void* bcTr, int bcFx)
{
    return uf8::hudBindParam_(idx, vst3Param, layer, csTr, csFx, bcTr, bcFx);
}
bool reasixty_hudLearnTick(int activeLayer) { return uf8::hudLearnTick_(activeLayer); }
int  reasixty_hudLearnArmed()               { return uf8::g_hudLearnIdx; }
int  reasixty_hudLearnLayer()               { return uf8::g_hudLearnLayer; }

// Set the "Kurzname" (displayShort, 12-char zone label) of the USER map that
// owns the plug-in `pluginKey`, driven from the on-screen Learn-HUD. Mirrors the Settings
// FX-Learn short field exactly (catalog-copy → upsert → persist). No-op when
// the FX has no user map (built-in SSL maps aren't user-editable). Frank
// 2026-06-24. Returns true when a map was found (even if the value was a
// no-op) so the caller can re-publish.
bool reasixty_hudSetShort(const char* pluginKey, const char* text)
{
    if (!pluginKey || !*pluginKey) return false;
    const uf8::UserPluginMap* om = uf8::user_plugins::lookupOwnedByKey(pluginKey);
    if (!om) return false;
    const std::string match = om->match;
    std::string s = text ? text : "";
    // 12, like the Settings field and the HUD's own input — this clamp was left
    // at 7 when the zone grew (52ac0dd), so a name typed into the HUD came back
    // cut while the same name typed in Settings survived.
    if (s.size() > 12) s.resize(12);
    auto cat = uf8::user_plugins::get();
    for (auto& m : cat.maps) {
        if (m.match != match) continue;
        if (m.displayShort == s) return true;   // no-op
        m.displayShort = s;
        uf8::user_plugins::upsert(m);
        uf8::persistAndReport_();
        return true;
    }
    return false;
}
void reasixty_hudCancelLearn()              { uf8::hudCancelLearn_(); }
bool reasixty_hudUnbind(int idx, int layer, void* csTr, int csFx, void* bcTr, int bcFx)
{
    return uf8::hudUnbind_(idx, layer, csTr, csFx, bcTr, bcFx);
}
bool reasixty_hudInvert(int idx, int layer, void* csTr, int csFx, void* bcTr, int bcFx)
{
    return uf8::hudInvert_(idx, layer, csTr, csFx, bcTr, bcFx);
}
bool reasixty_hudRename(int idx, int layer, const char* label,
                        void* csTr, int csFx, void* bcTr, int bcFx)
{
    return uf8::hudRename_(idx, layer, label, csTr, csFx, bcTr, bcFx);
}

// Learn-HUD full-parity bridge exports — see the bridge block in SettingsScreen
// (Frank 2026-06-20).
std::string reasixty_hudBuildDetail(void* csTr, int csFx, void* bcTr, int bcFx,
                                    int layer)
{
    return uf8::hudBuildDetail_(csTr, csFx, bcTr, bcFx, layer);
}
std::string reasixty_hudBuildFeel()
{
    return uf8::hudBuildFeel_();
}
std::string reasixty_hudBuildUsedBy(void* csTr, int csFx, void* bcTr, int bcFx,
                                    void* u8Tr, int u8Fx)
{
    return uf8::hudBuildUsedBy_(csTr, csFx, bcTr, bcFx, u8Tr, u8Fx);
}
std::string reasixty_hudBuildExtFuncs(void* csTr, int csFx)
{
    return uf8::hudBuildExtFuncs_(csTr, csFx);
}
bool reasixty_hudSetExtFunc(void* csTr, int csFx, int slot, int param,
                            const char* name)
{
    return uf8::hudSetExtFunc_(csTr, csFx, slot, param, name);
}
std::string reasixty_hudBuildAutoLearn(void* tr, int fx, int mode)
{
    return uf8::hudBuildAutoLearn_(tr, fx, mode);
}
bool reasixty_hudApplyAutoLearn(void* tr, int fx, int mode, const char* spec)
{
    return uf8::hudApplyAutoLearn_(tr, fx, mode, spec);
}
bool reasixty_hudSetField(int idx, int layer, int field, double v,
                          void* csTr, int csFx, void* bcTr, int bcFx)
{
    return uf8::hudSetField_(idx, layer, field, v, csTr, csFx, bcTr, bcFx);
}
bool reasixty_hudSetCurve(int idx, int layer, const char* csv,
                          void* csTr, int csFx, void* bcTr, int bcFx)
{
    return uf8::hudSetCurve_(idx, layer, csv, csTr, csFx, bcTr, bcFx);
}
bool reasixty_hudFeelSave(int idx, int layer, int slot, const char* name,
                          void* csTr, int csFx, void* bcTr, int bcFx)
{
    return uf8::hudFeelSave_(idx, layer, slot, name, csTr, csFx, bcTr, bcFx);
}
bool reasixty_hudFeelApply(int idx, int layer, int slot,
                           void* csTr, int csFx, void* bcTr, int bcFx)
{
    return uf8::hudFeelApply_(idx, layer, slot, csTr, csFx, bcTr, bcFx);
}
bool reasixty_hudFeelClear(int slot)
{
    return uf8::hudFeelClear_(slot);
}

// UF8 device-tab interactivity (Phase 2). kind = HUD encoding
// (0=V-Pot 1=Fader 2=Solo 3=Cut 4=Sel); fb/vb = live fader/V-Pot banks; tr/fx =
// the active UF8 target resolved via resolveFocusedUf8Target_.
void reasixty_hudUf8ArmLearn(int kind, int strip, int fb, int vb, void* tr,
                             int fx, bool create)
{
    uf8::hudUf8ArmLearn_(kind, strip, fb, vb, tr, fx, create);
}
bool reasixty_hudUf8LearnTick()   { return uf8::hudUf8LearnTick_(); }
int  reasixty_hudUf8LearnArmed()  { return uf8::hudUf8LearnArmed_(); }

// UF1 plugin-mode learn (v11). pos = flat stream position (page*4 + idx);
// softKeys picks the soft-key stream over the V-Pot one. tr/fx = the CS/BC FX
// the UF1 is currently showing (uf1ResolveCsFx_).
void reasixty_uf1ArmLearn(bool softKeys, int pos, void* tr, int fx)
{
    uf8::hudUf1ArmLearn_(softKeys, pos, tr, fx);
}
bool reasixty_uf1LearnTick()   { return uf8::hudUf1LearnTick_(); }
// EXT FUNCS learn in the HUD (22.09.). slot -1 cancels.
void reasixty_hudExtArmLearn(void* csTr, int csFx, int slot) { uf8::hudExtArmLearn_(csTr, csFx, slot); }
bool reasixty_hudExtLearnTick()  { return uf8::hudExtLearnTick_(); }
int  reasixty_hudExtLearnArmed() { return uf8::hudExtLearnArmed_(); }
int  reasixty_uf1LearnArmed()  { return uf8::hudUf1LearnArmed_(); }
void reasixty_uf1CancelLearn() { uf8::hudUf1CancelLearn_(); }
void reasixty_hudPublishUf1(void* tr, int fx, int page, std::string& out)
{
    uf8::hudPublishUf1_(tr, fx, page, out);
}
// Edit verbs from the HUD. Each resolves the map from the live UF1 target, so a
// rename of the plug-in between publish and command can't write to a stale map.
bool reasixty_hudUf1Unbind(void* tr, int fx, bool softKeys, int pos)
{
    std::string m;
    return uf8::hudUf1ResolveMatch_(tr, fx, m) && uf8::hudUf1UnbindMatch_(m, softKeys, pos);
}
bool reasixty_hudUf1Invert(void* tr, int fx, bool softKeys, int pos)
{
    std::string m;
    return uf8::hudUf1ResolveMatch_(tr, fx, m) && uf8::hudUf1InvertMatch_(m, softKeys, pos);
}
bool reasixty_hudUf1Label(void* tr, int fx, bool softKeys, int pos, const char* label)
{
    std::string m;
    return uf8::hudUf1ResolveMatch_(tr, fx, m)
        && uf8::hudUf1LabelMatch_(m, softKeys, pos, label ? label : "");
}
// UF1 tab tuning + feel (hard-rule parity with the FX-Learn UF1 cell menu).
std::string reasixty_hudBuildUf1Detail(void* tr, int fx)
{
    return uf8::hudBuildUf1Detail_(tr, fx);
}
bool reasixty_hudUf1SetField(void* tr, int fx, bool softKeys, int pos,
                             int field, double v)
{
    std::string m;
    return uf8::hudUf1ResolveMatch_(tr, fx, m)
        && uf8::hudUf1SetFieldMatch_(m, softKeys, pos, field, v, tr, fx);
}
bool reasixty_hudUf1SetCurve(void* tr, int fx, bool softKeys, int pos,
                             const char* csv)
{
    std::string m;
    return uf8::hudUf1ResolveMatch_(tr, fx, m)
        && uf8::hudUf1SetCurveMatch_(m, softKeys, pos, csv);
}
bool reasixty_hudUf1FeelSave(void* tr, int fx, bool softKeys, int pos,
                             int slot, const char* name)
{
    std::string m;
    return uf8::hudUf1ResolveMatch_(tr, fx, m)
        && uf8::hudUf1FeelSaveMatch_(m, softKeys, pos, slot, name);
}
bool reasixty_hudUf1FeelApply(void* tr, int fx, bool softKeys, int pos, int slot)
{
    std::string m;
    return uf8::hudUf1ResolveMatch_(tr, fx, m)
        && uf8::hudUf1FeelApplyMatch_(m, softKeys, pos, slot);
}
bool reasixty_hudUf1LedRgb(void* tr, int fx, int pos, unsigned int rgb)
{
    std::string m;
    return uf8::hudUf1ResolveMatch_(tr, fx, m)
        && uf8::hudUf1LedRgbMatch_(m, pos, rgb);
}
// Bind a param picked in the HUD's Parameter List to a UF1 position — the
// software half of click-to-learn, the same thing the UF8 tab's list does.
bool reasixty_hudUf1BindParam(void* tr, int fx, bool softKeys, int pos, int param)
{
    if (pos < 0 || param < 0) return false;
    std::string m;
    if (uf8::hudUf1ResolveOrCreate_(tr, fx, m))
        return uf8::hudUf1BindMatch_(m, softKeys, pos, param);
    // No map yet — the first bind creates one, exactly as arming a learn does.
    return uf8::hudUf1CreateAndBind_(static_cast<MediaTrack*>(tr), fx,
                                     softKeys, pos, param);
}
// "Extend, don't mirror": append every parameter the UC1 doesn't already carry
// onto the UF1's free V-Pots. Same one-action fill the FX-Learn page has had
// since 2026-08-08 — this is only its second door (Frank 2026-08-09 asked for a
// right-click route). Returns how many parameters landed.
int reasixty_hudUf1FillRest(void* tr, int fx, int mode)
{
    std::string m;
    if (!uf8::hudUf1ResolveOrCreate_(tr, fx, m)) {
        // No user map yet: the fill needs one, and enableUf1Layer creates the
        // layer but not the map itself. Factory strips have no map by design.
        char nm[512] = {0};
        auto* t = static_cast<MediaTrack*>(tr);
        if (!t || fx < 0 || !uf8::fxIdentityName(t, fx, nm, sizeof(nm)) || !nm[0])
            return 0;
        if ((uf8::lookupBuiltinByKey(uf8::fxPluginKey(t, fx)) != nullptr)) return 0;
        m = nm;
    }
    // mode: 0 = append, 1 = replace, 2 = mirror the UC1, 3 = unbind all.
    switch (mode) {
        case 1:  return uf8::fillUf1WithRest_(m, static_cast<MediaTrack*>(tr), fx, true);
        case 2:  return uf8::fillUf1FromUc1_(m);
        case 3:  return uf8::uf1ClearAll_(m);
        default: return uf8::fillUf1WithRest_(m, static_cast<MediaTrack*>(tr), fx, false);
    }
}
bool reasixty_hudUf1EqGraph(void* tr, int fx, int on)
{
    std::string m;
    if (!uf8::hudUf1ResolveMatch_(tr, fx, m)) return false;
    uf8::setUf1EqGraph_(m, on);        // v16: 0 follow global / 1 on / 2 off
    return true;
}
int reasixty_hudUf1EqGraphOn(void* tr, int fx)
{
    std::string m;
    if (!uf8::hudUf1ResolveMatch_(tr, fx, m)) return 0;
    return uf8::uf1EqGraphOn_(m) ? 1 : 0;
}
bool reasixty_hudUf1Special(void* tr, int fx, int pos, int special)
{
    if (special < 0 || special > int(uf8::Uf1SkSpecial::StripModeGui)) return false;
    std::string m;
    return uf8::hudUf1ResolveMatch_(tr, fx, m)
        && uf8::hudUf1SpecialMatch_(m, pos, static_cast<uint8_t>(special));
}
// UF1 → UC1 ("Send to UC1"): the pickable slot list, then the write. The layer
// comes from the HUD (the layer that was live at right-click), matching the
// Settings side's g_fxLearnEditLayer.
std::string reasixty_hudUf1Uc1Slots(void* tr, int fx, int layer)
{
    return uf8::hudUf1Uc1Slots_(tr, fx, layer);
}
bool reasixty_hudUf1SendToUc1(void* tr, int fx, bool softKeys, int pos,
                              int linkIdx, int layer)
{
    std::string match;
    if (!uf8::hudUf1ResolveMatch_(tr, fx, match)) return false;
    for (const auto& m : uf8::user_plugins::get().maps) {
        if (m.match != match) continue;
        const auto& v = softKeys ? m.uf1.softKeys : m.uf1.vpots;
        const uf8::UserUf1Slot* s = uf8::uf1SlotAt(v, pos);
        if (!s || s->vst3Param < 0) return false;
        const uf8::UserUf1Slot copy = *s;   // the write reallocates m.slots
        return uf8::sendToUc1_(match, linkIdx, layer, copy);
    }
    return false;
}
// UF1 soft-key push-cycle editor (request/response + edit verbs).
std::string reasixty_hudUf1BuildPush(int pos, void* tr, int fx)
{
    return uf8::hudUf1BuildPush_(pos, tr, fx);
}
bool reasixty_hudUf1PushToggle(int pos, int stepIdx, void* tr, int fx)
{
    return uf8::hudUf1PushToggle_(pos, stepIdx, tr, fx);
}
bool reasixty_hudUf1PushMove(int pos, int stepIdx, int dir, void* tr, int fx)
{
    return uf8::hudUf1PushMove_(pos, stepIdx, dir, tr, fx);
}
bool reasixty_hudUf1PushRemove(int pos, int stepIdx, void* tr, int fx)
{
    return uf8::hudUf1PushRemove_(pos, stepIdx, tr, fx);
}
bool reasixty_hudUf1PushReset(int pos, void* tr, int fx)
{
    return uf8::hudUf1PushReset_(pos, tr, fx);
}
bool reasixty_hudUf1PushAdd(int pos, int param, double norm, void* tr, int fx)
{
    return uf8::hudUf1PushAdd_(pos, param, norm, tr, fx);
}
// ⇨ DOES OUR SETTINGS WINDOW CURRENTLY OWN THE KEYBOARD?
// Read once per tick by main.cpp's keyboard-modifier mirror, which is where the
// whole surface gets its Shift/Cmd/Ctrl state from. While a field here is being
// typed into, the mirror stays down so a capital letter cannot walk every LED
// and scribble strip onto its Shift set (Frank 2026-08-25).
//
// The web windows say so through their shell (a field of the page has the
// keyboard and the window is in front), which also takes it back when the
// window closes mid-edit.
bool reasixty_settingsHasKeyboardFocus()
{
    return uf8::webui::hasKeyboard();
}

bool reasixty_uf8VpotGuiLearnArmed()
{
    // HUD grid-click learn armed on a V-Pot cell (HUD kind 0), or the FX-Learn
    // page's listen slot waiting on a V-Pot (Uf8Control::VPot). Touch-to-Learn
    // also flips g_hudUf8LearnActive, but its press path arms directly so
    // reporting true here is harmless (the input thread checks the arm first).
    if (uf8::g_hudUf8LearnActive && uf8::g_hudUf8LearnKind == 0) return true;
    if (uf8::g_listeningUf8.active()
        && uf8::g_listeningUf8.kind == static_cast<int>(uf8::Uf8Control::VPot))
        return true;
    return false;
}
void reasixty_hudUf8CancelLearn() { uf8::hudUf8CancelLearn_(); }
bool reasixty_hudUf8Unbind(int kind, int strip, int fb, int vb, void* tr, int fx)
{
    return uf8::hudUf8Unbind_(kind, strip, fb, vb, tr, fx);
}
bool reasixty_hudUf8Invert(int kind, int strip, int fb, int vb, void* tr, int fx)
{
    return uf8::hudUf8Invert_(kind, strip, fb, vb, tr, fx);
}
int reasixty_hudUf8FillSeq(int kind, int strip, int fb, int vb, void* tr, int fx)
{
    return uf8::hudUf8FillSeq_(kind, strip, fb, vb, tr, fx);
}
bool reasixty_hudUf8VpotMode(int strip, int fb, int vb, int mode, void* tr, int fx)
{
    return uf8::hudUf8VpotMode_(strip, fb, vb, mode, tr, fx);
}
bool reasixty_hudUf8BindParam(int kind, int strip, int fb, int vb, int param,
                              void* tr, int fx)
{
    return uf8::hudUf8BindParam_(kind, strip, fb, vb, param, tr, fx);
}
// UF8-tab full-parity bridge exports (V-Pot tuning + feel presets).
std::string reasixty_hudBuildUf8Detail(void* tr, int fx, int fb, int vb)
{
    return uf8::hudBuildUf8Detail_(tr, fx, fb, vb);
}
bool reasixty_hudUf8SetField(int strip, int fb, int vb, int field, double v,
                             void* tr, int fx)
{
    return uf8::hudUf8SetField_(strip, fb, vb, field, v, tr, fx);
}
bool reasixty_hudUf8SetCurve(int strip, int fb, int vb, const char* csv,
                             void* tr, int fx)
{
    return uf8::hudUf8SetCurve_(strip, fb, vb, csv, tr, fx);
}
bool reasixty_hudUf8FeelSave(int strip, int fb, int vb, int slot,
                             const char* name, void* tr, int fx)
{
    return uf8::hudUf8FeelSave_(strip, fb, vb, slot, name, tr, fx);
}
bool reasixty_hudUf8FeelApply(int strip, int fb, int vb, int slot,
                             void* tr, int fx)
{
    return uf8::hudUf8FeelApply_(strip, fb, vb, slot, tr, fx);
}
// HUD button push-cycle editor exports.
std::string reasixty_hudBuildPushBtns()
{
    return uf8::hudBuildPushBtns_();
}
std::string reasixty_hudBuildPush(int idx, void* csTr, void* bcTr, int layer)
{
    return uf8::hudBuildPush_(idx, csTr, bcTr, layer);
}
bool reasixty_hudPushToggle(int idx, int layer, int stepIdx,
                            void* csTr, void* bcTr)
{
    return uf8::hudPushToggle_(idx, layer, stepIdx, csTr, bcTr);
}
bool reasixty_hudPushMove(int idx, int layer, int stepIdx, int dir,
                          void* csTr, void* bcTr)
{
    return uf8::hudPushMove_(idx, layer, stepIdx, dir, csTr, bcTr);
}
bool reasixty_hudPushRemove(int idx, int layer, int stepIdx,
                            void* csTr, void* bcTr)
{
    return uf8::hudPushRemove_(idx, layer, stepIdx, csTr, bcTr);
}
bool reasixty_hudPushReset(int idx, int layer, void* csTr, void* bcTr)
{
    return uf8::hudPushReset_(idx, layer, csTr, bcTr);
}
bool reasixty_hudPushAdd(int idx, int layer, int param, double norm,
                         void* csTr, void* bcTr)
{
    return uf8::hudPushAdd_(idx, layer, param, norm, csTr, bcTr);
}
// UF8 V-Pot rotary step-cycle HUD bridge (strip-keyed; fb/vb/tr/fx resolved
// at the publish/drain sites, like the other uf8* HUD commands).
std::string reasixty_hudUf8BuildPush(int strip, int fb, int vb,
                                     void* tr, int fx)
{
    return uf8::hudUf8BuildPush_(strip, fb, vb, tr, fx);
}
bool reasixty_hudUf8PushToggle(int strip, int fb, int vb, int stepIdx,
                               void* tr, int fx)
{
    return uf8::hudUf8PushToggle_(strip, fb, vb, stepIdx, tr, fx);
}
bool reasixty_hudUf8PushMove(int strip, int fb, int vb, int stepIdx, int dir,
                             void* tr, int fx)
{
    return uf8::hudUf8PushMove_(strip, fb, vb, stepIdx, dir, tr, fx);
}
bool reasixty_hudUf8PushRemove(int strip, int fb, int vb, int stepIdx,
                               void* tr, int fx)
{
    return uf8::hudUf8PushRemove_(strip, fb, vb, stepIdx, tr, fx);
}
bool reasixty_hudUf8PushReset(int strip, int fb, int vb, void* tr, int fx)
{
    return uf8::hudUf8PushReset_(strip, fb, vb, tr, fx);
}
bool reasixty_hudUf8PushAdd(int strip, int fb, int vb, int param, double norm,
                            void* tr, int fx)
{
    return uf8::hudUf8PushAdd_(strip, fb, vb, param, norm, tr, fx);
}
// True (once) right after a fresh UF8-only map was bootstrapped — main.cpp
// focuses the None domain so the hardware shows it without an FX-cycle.
bool reasixty_hudUf8ConsumeBootstrap()
{
    const bool v = uf8::g_hudUf8DidBootstrap;
    uf8::g_hudUf8DidBootstrap = false;
    return v;
}
bool reasixty_hudUf8BankLabel(int bank, const char* label, void* tr, int fx)
{
    return uf8::hudUf8BankLabel_(bank, label, tr, fx);
}
bool reasixty_hudUf8BankColour(int bank, unsigned int rgb, void* tr, int fx)
{
    return uf8::hudUf8BankColour_(bank, rgb, tr, fx);
}
bool reasixty_hudUf8SetPluginNames(bool on, void* tr, int fx)
{
    return uf8::hudUf8SetPluginNames_(on, tr, fx);
}
bool reasixty_hudUf8FillStripColours(unsigned int rgb, int fb, int vb, void* tr, int fx)
{
    return uf8::hudUf8FillStripColours_(rgb, fb, vb, tr, fx);
}
bool reasixty_hudUf8SetStripColour(int strip, unsigned int rgb, int fb, int vb,
                                   void* tr, int fx)
{
    return uf8::hudUf8SetStripColour_(strip, rgb, fb, vb, tr, fx);
}

// Map a touched UC1 control (SSL Link slot + domain: 0 = CS, 1 = BC) to its
// HUD control index in kUc1Controls, so Touch-to-Learn can arm it. -1 = none.
int reasixty_hudIdxForLinkIdx(int linkIdx, int domain)
{
    const uf8::Domain want =
        (domain == 1) ? uf8::Domain::BusComp : uf8::Domain::ChannelStrip;
    for (int i = 0; i < uf8::kUc1ControlsCount; ++i) {
        if (uf8::kUc1Controls[i].linkIdx == linkIdx
            && uf8::kUc1Controls[i].domain == want)
            return i;
    }
    return -1;
}
