#pragma once
//
// ORC's settings as data (docs/orc-settings-web-plan.md): what the page shows,
// and what one message from the page changes. No socket, no window. The page
// computes nothing; the rules live here, and every edit goes through the setters
// the owners of the values already have (rme::manager, the bindings engine, the
// Hue, OBS and DynaMount managers, orc::phones).
//
// ⛔ ONE THREAD: stateJson and apply run on SettingsServer's thread, which has
// the role of the writer the main thread had while the window was AppKit.
// What needs the main thread goes through Host and comes back by post().

#include <functional>
#include <string>
#include <vector>

namespace orc::settings {

// What only the platform can answer. Set by the window (OrcWebWindow.mm, .cpp).
struct Host {
    std::function<void(bool on)> setLogin;     // open at login
    std::function<void()>        chooseLogo;   // the file dialog; logoChosen with the answer
    // The profile's dialogs (OrcProfile.h): profileExportChosen, profileImportChosen.
    std::function<void()>        chooseProfileExport;
    std::function<void()>        chooseProfileImport;
    // An extension's package (ExtPackage.h): extPackageChosen.
    std::function<void()>        chooseExtPackage;
};

struct Context {
    Host        host;
    bool        loginAvailable = false;        // only for the installed ORC
    bool        loginOn        = false;
    int         ownPort        = 0;            // this page's port, not for MoreMe to take
    std::string error;                         // the page's error line
    std::string importResult;
    int         logoStamp      = 0;            // same file name, new picture
    // Profiles: the last word on the card, and a checked file waiting for "Import
    // and restart" (its path, "" for none).
    std::string profileResult;
    std::string profilePending;
    // ⇨ AN .orcext FROM A FILE (plan section 16, M4): the checked file waiting for
    // "Install and restart" (its path and its sha256, "" for none), and what the
    // page shows about it (JSON).
    std::string extFilePath;
    std::string extFileSha;
    std::string extFileJson;
    // An .orcext dropped on the window, arriving in pieces (the socket takes 64 KB
    // a message, WebSocket.h): which drop, the next piece, the bytes so far.
    std::string extDropId;
    int         extDropNext = 0;
    std::string extDropBytes;
    // Windows: the USB driver's card. A walk over the USB tree, so kept and refreshed
    // only now and then (stateJson).
    mutable std::string usbState;              // JSON
    mutable long long   usbStateAt = 0;
    mutable std::string usbMessage;
};

std::string stateJson(const Context& c);

// One message from the page. Clears the error line and sets it again if needed.
void apply(const std::string& json, Context& c);

// The file dialog's answer.
void logoChosen(const std::string& path, Context& c);
void profileExportChosen(const std::string& path, Context& c);
void profileImportChosen(const std::string& path, Context& c);
// `shownName`: the name the page shows, when the file is a copy (a dropped one).
void extPackageChosen(const std::string& path, Context& c, const std::string& shownName = {});

// What a soft key or a transport key can run in ORC: the builtins in the RME and
// Brightness categories, sorted by what the menu shows.
std::vector<std::string> rmeActions();

} // namespace orc::settings
