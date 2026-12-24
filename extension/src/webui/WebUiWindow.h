#pragma once
//
// The windows of Rea-Sixty's web pages: what only the platform can do. WKWebView
// on the Mac (WebUiWindow_mac.mm), WebView2 under Windows (WebUiWindow_win.cpp);
// under Linux the page goes to the browser, as ORC's does (WebUiWindow_linux.cpp).
// Everything in a window is the page; the page comes from LocalPageServer.
//
#include <string>

namespace uf8::webui::window {

enum { kSettings = 0, kHud = 1, kWindows = 2 };

// "mac", "windows", "linux".
const char* platName();
// Opens window `id` on `url`, or brings it to the front when it is open. false:
// there is no window of ours for it (Linux: the browser has the page).
bool open(int id, const std::string& url, const char* title, int width, int height);
void close(int id);
bool visible(int id);
// One of our windows has the keyboard.
bool isKey();
// Runs `js` in the page of window `id`.
void eval(int id, const std::string& js);

// ── From the platform's half (WebUi.cpp) ──
// Window `id` went away (its close box, or close()).
void closed(int id);
// REAPER's main window, as the platform's handle (an HWND under Windows), or
// nullptr: the window our windows stay in front of.
void* ownerWindow();
// Where window `id` was when it was last closed, kept across REAPER's restarts
// (Windows; the Mac keeps it itself under the window's autosave name). false:
// nothing is kept yet.
void savePlace(int id, int x, int y, int width, int height);
bool loadPlace(int id, int& x, int& y, int& width, int& height);
void logLine(const char* fmt, ...);

} // namespace uf8::webui::window
