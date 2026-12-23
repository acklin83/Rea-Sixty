#pragma once
//
// What a page of the web settings window is to the extension: a state it can be
// asked for and messages it takes. No socket and no window in here.
//
// ⛔ THE PAGE COMPUTES NOTHING. It gets lists and, per field, the value, and it
// sends what the user changed. Every rule stays in C++.
//
// ⛔ MAIN THREAD ONLY. state() and act() call the same reasixty_* functions the
// ImGui panes call, and those are REAPER's main thread's.
//
#include <string>
#include <vector>

namespace uf8::webui {

// A small JSON writer: the state is shallow, and the tree has none.
class Json {
  public:
    Json& obj() { sep(); s_ += '{'; comma_.push_back(0); return *this; }
    Json& arr() { sep(); s_ += '['; comma_.push_back(0); return *this; }
    Json& endObj() { s_ += '}'; comma_.pop_back(); return *this; }
    Json& endArr() { s_ += ']'; comma_.pop_back(); return *this; }
    // The name of the next value.
    Json& key(const char* k) { sep(); quote(k ? k : ""); s_ += ':'; comma_.back() = 2; return *this; }
    Json& str(const std::string& v) { sep(); quote(v); return *this; }
    Json& num(double v);
    Json& boolean(bool v) { sep(); s_ += v ? "true" : "false"; return *this; }
    // A value that is JSON already (a part of the state kept from the last time).
    Json& raw(const std::string& json) { sep(); s_ += json; return *this; }
    Json& kv(const char* k, const std::string& v) { return key(k).str(v); }
    Json& kv(const char* k, const char* v) { return key(k).str(v ? v : ""); }
    Json& kv(const char* k, bool v) { return key(k).boolean(v); }
    Json& kv(const char* k, int v) { return key(k).num(v); }
    Json& kv(const char* k, double v) { return key(k).num(v); }
    const std::string& text() const { return s_; }

  private:
    // 0 = nothing in this level yet, 1 = something is, 2 = a key was just written.
    void sep()
    {
        if (comma_.empty()) return;
        if (comma_.back() == 1) s_ += ',';
        comma_.back() = 1;
    }
    void quote(const std::string& v);

    std::string       s_;
    std::vector<char> comma_;
};

// One message of the page, as far as a model needs it.
struct Msg {
    std::string t;      // "set", "act", ...
    std::string page;   // which page it is for
    std::string id;     // which control
    std::string str;    // its text value
    double      num = 0;
    bool        on  = false;
};

// The id of the list that is folded out on the shown pane ("" = none). One at a
// time, and none after a change of pane or when the page connects: the shell
// clears it (WebUiPages.cpp). Form::popup reads and sets it.
std::string& openPopup();

// Whether a field of the page has the keyboard, as the page last said (the
// shell's Shell::textFocus). For a pane that follows a modifier key of the
// surface: while something is typed, a modifier belongs to the typing.
bool& pageTyping();

struct PageModel {
    const char* id;                  // the rail's id of the pane ("about")
    void (*state)(Json& out);        // writes ONE value: the page's data object
    void (*act)(const Msg& m);       // a "set" or an "act" for this page
};

extern const PageModel kAboutModel;
extern const PageModel kAppearanceModel;
extern const PageModel kBehaviourModel;
extern const PageModel kDevicesModel;
extern const PageModel kBindingsModel;
extern const PageModel kExchangeModel;
extern const PageModel kFxLearnModel;
extern const PageModel kHudModel;   // not a pane: the Learn-HUD's own window (Model_Hud.cpp)
extern const PageModel kManualModel;
extern const PageModel kModesModel;
extern const PageModel kFavouritesModel;
extern const PageModel kSelectionSetsModel;
extern const PageModel kStickyPotModel;
extern const PageModel kParameterGroupsModel;

} // namespace uf8::webui
