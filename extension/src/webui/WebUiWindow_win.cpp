// Windows' windows for Rea-Sixty's web pages: a top-level window with WebView2 in
// it, the way orc/OrcWebWindow.cpp does it for ORC, here inside REAPER's process.
#if defined(_WIN32)

#include "WebUiWindow.h"

#include <windows.h>
#include <objbase.h>
#include <shellapi.h>
#include <string>
#include <wrl.h>
#include <WebView2.h>

using Microsoft::WRL::Callback;
using Microsoft::WRL::ComPtr;

namespace uf8::webui::window {

namespace {

constexpr wchar_t kClass[] = L"ReaSixty.Web";

struct Win {
    HWND                            wnd = nullptr;
    ComPtr<ICoreWebView2Controller> controller;
    ComPtr<ICoreWebView2>           web;
    std::wstring                    url;
};
Win                              g_win[kWindows];
ComPtr<ICoreWebView2Environment> g_env;
bool                             g_classRegistered = false;

bool validId(int id) { return id >= 0 && id < kWindows; }

int idOf(HWND w)
{
    for (int i = 0; i < kWindows; ++i)
        if (g_win[i].wnd == w) return i;
    return -1;
}

std::wstring wide(const std::string& s)
{
    if (s.empty()) return {};
    const int n = ::MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(n > 0 ? n : 0), L'\0');
    if (n > 0) ::MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), &w[0], n);
    return w;
}

void fit(Win& w)
{
    if (!w.controller || !w.wnd) return;
    RECT r{};
    ::GetClientRect(w.wnd, &r);
    w.controller->put_Bounds(r);
}

void destroyWebView(Win& w)
{
    if (w.controller) w.controller->Close();
    w.web.Reset();
    w.controller.Reset();
}

void missingRuntime(HWND owner)
{
    // The rare machine without it (Windows 10 before the runtime came by update).
    const int a = ::MessageBoxW(owner,
        L"Rea-Sixty's settings need the Microsoft Edge WebView2 Runtime. Open Microsoft's download page?",
        L"Rea-Sixty", MB_ICONWARNING | MB_YESNO);
    if (a == IDYES)
        ::ShellExecuteW(nullptr, L"open", L"https://developer.microsoft.com/microsoft-edge/webview2/consumer/",
                        nullptr, nullptr, SW_SHOWNORMAL);
    ::PostMessageW(owner, WM_CLOSE, 0, 0);
}

void ready(int id, ICoreWebView2Controller* controller)
{
    Win& w = g_win[id];
    w.controller = controller;
    w.controller->get_CoreWebView2(&w.web);
    if (!w.web) { logLine("windows: the controller has no web view"); return; }
    fit(w);
    ComPtr<ICoreWebView2Settings> st;
    if (SUCCEEDED(w.web->get_Settings(&st))) {
        st->put_AreDevToolsEnabled(FALSE);
        st->put_IsStatusBarEnabled(FALSE);
        st->put_IsZoomControlEnabled(FALSE);
        // F5, Ctrl-P and the like. Ctrl-C, V, X, A stay, Microsoft says so.
        ComPtr<ICoreWebView2Settings3> st3;
        if (SUCCEEDED(st.As(&st3))) st3->put_AreBrowserAcceleratorKeysEnabled(FALSE);
    }
    EventRegistrationToken token{};
    // A link that opens a new window goes to the browser.
    w.web->add_NewWindowRequested(
        Callback<ICoreWebView2NewWindowRequestedEventHandler>(
            [](ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs* args) -> HRESULT {
                LPWSTR uri = nullptr;
                if (SUCCEEDED(args->get_Uri(&uri)) && uri) {
                    ::ShellExecuteW(nullptr, L"open", uri, nullptr, nullptr, SW_SHOWNORMAL);
                    ::CoTaskMemFree(uri);
                }
                args->put_Handled(TRUE);
                return S_OK;
            }).Get(), &token);
    w.web->Navigate(w.url.c_str());
    w.controller->put_IsVisible(TRUE);
    w.controller->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
}

void createController(int id)
{
    const auto withEnv = [id] {
        g_env->CreateCoreWebView2Controller(g_win[id].wnd,
            Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
                [id](HRESULT hr, ICoreWebView2Controller* c) -> HRESULT {
                    if (FAILED(hr) || !c) {
                        logLine("windows: no controller, 0x%08lx", static_cast<unsigned long>(hr));
                        missingRuntime(g_win[id].wnd);
                        return S_OK;
                    }
                    ready(id, c);
                    return S_OK;
                }).Get());
    };
    if (g_env) { withEnv(); return; }

    // ⛔ THE FOLDER IS NAMED. The default is beside the program, under Program Files.
    wchar_t local[MAX_PATH];
    const DWORD n = ::GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH);
    const std::wstring data = (n > 0 && n < MAX_PATH) ? std::wstring(local) + L"\\Rea-Sixty\\WebView2" : std::wstring();
    // No white flash before the page has drawn. Set before the environment exists,
    // which is the way without one (as ORC does).
    ::SetEnvironmentVariableW(L"WEBVIEW2_DEFAULT_BACKGROUND_COLOR", L"FF191A1D");
    const HRESULT hr = ::CreateCoreWebView2EnvironmentWithOptions(nullptr, data.empty() ? nullptr : data.c_str(), nullptr,
        Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
            [withEnv, id](HRESULT r, ICoreWebView2Environment* env) -> HRESULT {
                if (FAILED(r) || !env) {
                    logLine("windows: no environment, 0x%08lx", static_cast<unsigned long>(r));
                    missingRuntime(g_win[id].wnd);
                    return S_OK;
                }
                g_env = env;
                withEnv();
                return S_OK;
            }).Get());
    if (FAILED(hr)) {
        logLine("windows: no environment, 0x%08lx", static_cast<unsigned long>(hr));
        missingRuntime(g_win[id].wnd);
    }
}

LRESULT CALLBACK windowProc(HWND wnd, UINT msg, WPARAM wp, LPARAM lp)
{
    const int id = idOf(wnd);
    switch (msg) {
    case WM_SIZE:
        if (id >= 0) fit(g_win[id]);
        return 0;
    case WM_SETFOCUS:
        if (id >= 0 && g_win[id].controller)
            g_win[id].controller->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
        return 0;
    case WM_GETMINMAXINFO: {
        auto* mm = reinterpret_cast<MINMAXINFO*>(lp);
        mm->ptMinTrackSize.x = 720;
        mm->ptMinTrackSize.y = 480;
        return 0;
    }
    case WM_CLOSE:
        if (id >= 0) {
            // Where it stood, for the next time REAPER runs (its place while
            // REAPER runs is the hidden window's own).
            WINDOWPLACEMENT wpl{};
            wpl.length = sizeof(wpl);
            if (::GetWindowPlacement(wnd, &wpl)) {
                const RECT& r = wpl.rcNormalPosition;
                savePlace(id, r.left, r.top, r.right - r.left, r.bottom - r.top);
            }
            destroyWebView(g_win[id]);
            ::ShowWindow(wnd, SW_HIDE);
            closed(id);
        }
        return 0;
    default:
        break;
    }
    return ::DefWindowProcW(wnd, msg, wp, lp);
}

} // namespace

const char* platName() { return "windows"; }

bool open(int id, const std::string& url, const char* title, int width, int height)
{
    if (!validId(id)) return false;
    Win& w = g_win[id];
    if (w.wnd && ::IsWindowVisible(w.wnd)) {
        ::SetForegroundWindow(w.wnd);
        return true;
    }
    ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (!g_classRegistered) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = windowProc;
        wc.hInstance = ::GetModuleHandleW(nullptr);
        // The extension builds without UNICODE, so IDC_ARROW is the narrow form.
        wc.hCursor = ::LoadCursor(nullptr, IDC_ARROW);
        wc.hbrBackground = static_cast<HBRUSH>(::GetStockObject(BLACK_BRUSH));
        wc.lpszClassName = kClass;
        g_classRegistered = ::RegisterClassExW(&wc) != 0;
        if (!g_classRegistered) { logLine("windows: RegisterClassEx failed, %lu", ::GetLastError()); return false; }
    }
    if (!w.wnd) {
        // Owned by REAPER's main window: an owned window stays in front of its
        // owner and goes away with it when that is minimised, as REAPER's own
        // floating windows do. Without an owner a click on REAPER put the
        // settings behind it (Frank 24.12.2026, seen on the Mac).
        // Where it was closed last, if that place is still on a screen.
        int x = CW_USEDEFAULT, y = CW_USEDEFAULT, px = 0, py = 0, pw = 0, ph = 0;
        if (loadPlace(id, px, py, pw, ph)) {
            const RECT was{px, py, px + pw, py + ph};
            if (::MonitorFromRect(&was, MONITOR_DEFAULTTONULL)) { x = px; y = py; width = pw; height = ph; }
        }
        w.wnd = ::CreateWindowExW(0, kClass, wide(title ? title : "Rea-Sixty").c_str(), WS_OVERLAPPEDWINDOW,
                                  x, y, width, height, static_cast<HWND>(ownerWindow()), nullptr,
                                  ::GetModuleHandleW(nullptr), nullptr);
        if (!w.wnd) { logLine("windows: CreateWindowEx failed, %lu", ::GetLastError()); return false; }
    }
    w.url = wide(url);
    ::ShowWindow(w.wnd, SW_SHOW);
    ::SetForegroundWindow(w.wnd);
    createController(id);
    return true;
}

void close(int id)
{
    if (validId(id) && g_win[id].wnd && ::IsWindowVisible(g_win[id].wnd)) ::SendMessageW(g_win[id].wnd, WM_CLOSE, 0, 0);
}

bool visible(int id) { return validId(id) && g_win[id].wnd && ::IsWindowVisible(g_win[id].wnd); }

bool isKey()
{
    const HWND fg = ::GetForegroundWindow();
    if (!fg) return false;
    for (const Win& w : g_win)
        if (w.wnd == fg) return true;
    return false;
}

void eval(int id, const std::string& js)
{
    if (!validId(id) || !g_win[id].web) return;
    g_win[id].web->ExecuteScript(wide(js).c_str(), nullptr);
}

} // namespace uf8::webui::window

#endif
