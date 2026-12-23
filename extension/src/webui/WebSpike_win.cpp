// Windows' half of the stage-0 test window: a top-level window with WebView2 in
// it, the way orc/OrcWebWindow.cpp does it for ORC, here inside REAPER's process.
#if defined(_WIN32)

#include "WebSpike.h"

#include <windows.h>
#include <objbase.h>
#include <string>
#include <wrl.h>
#include <WebView2.h>

using Microsoft::WRL::Callback;
using Microsoft::WRL::ComPtr;

namespace uf8::webspike {

namespace {

constexpr wchar_t kClass[] = L"ReaSixty.WebStage0";

HWND                             g_wnd = nullptr;
ComPtr<ICoreWebView2Environment> g_env;
ComPtr<ICoreWebView2Controller>  g_controller;
ComPtr<ICoreWebView2>            g_web;
std::wstring                     g_html;
bool                             g_classRegistered = false;

std::wstring wide(const std::string& s)
{
    if (s.empty()) return {};
    const int n = ::MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(n > 0 ? n : 0), L'\0');
    if (n > 0) ::MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), &w[0], n);
    return w;
}

std::string narrow(const wchar_t* w)
{
    if (!w || !*w) return {};
    const int n = ::WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<size_t>(n > 1 ? n - 1 : 0), '\0');
    if (n > 1) ::WideCharToMultiByte(CP_UTF8, 0, w, -1, &s[0], n, nullptr, nullptr);
    return s;
}

void fit()
{
    if (!g_controller || !g_wnd) return;
    RECT r{};
    ::GetClientRect(g_wnd, &r);
    g_controller->put_Bounds(r);
}

void destroyWebView()
{
    if (g_controller) g_controller->Close();
    g_web.Reset();
    g_controller.Reset();
}

void ready(ICoreWebView2Controller* controller)
{
    g_controller = controller;
    g_controller->get_CoreWebView2(&g_web);
    if (!g_web) { logLine("windows: the controller has no web view"); return; }
    fit();
    EventRegistrationToken token{};
    g_web->add_WebMessageReceived(
        Callback<ICoreWebView2WebMessageReceivedEventHandler>(
            [](ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs* args) -> HRESULT {
                LPWSTR raw = nullptr;
                if (SUCCEEDED(args->TryGetWebMessageAsString(&raw)) && raw) {
                    const std::string all = narrow(raw);
                    ::CoTaskMemFree(raw);
                    const size_t nl = all.find('\n');
                    fromPage(all.substr(0, nl), nl == std::string::npos ? std::string() : all.substr(nl + 1));
                }
                return S_OK;
            }).Get(), &token);
    g_web->add_NavigationCompleted(
        Callback<ICoreWebView2NavigationCompletedEventHandler>(
            [](ICoreWebView2*, ICoreWebView2NavigationCompletedEventArgs* args) -> HRESULT {
                BOOL ok = FALSE;
                if (args) args->get_IsSuccess(&ok);
                logLine("windows: the page finished loading: %s", ok ? "yes" : "no");
                return S_OK;
            }).Get(), &token);
    const HRESULT hr = g_web->NavigateToString(g_html.c_str());
    logLine("windows: NavigateToString 0x%08lx", static_cast<unsigned long>(hr));
    g_controller->put_IsVisible(TRUE);
    g_controller->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
}

void create()
{
    const auto withEnv = [] {
        g_env->CreateCoreWebView2Controller(g_wnd,
            Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
                [](HRESULT hr, ICoreWebView2Controller* c) -> HRESULT {
                    logLine("windows: controller 0x%08lx", static_cast<unsigned long>(hr));
                    if (SUCCEEDED(hr) && c) ready(c);
                    return S_OK;
                }).Get());
    };
    if (g_env) { withEnv(); return; }

    LPWSTR version = nullptr;
    const HRESULT vr = ::GetAvailableCoreWebView2BrowserVersionString(nullptr, &version);
    logLine("windows: WebView2 runtime 0x%08lx %s", static_cast<unsigned long>(vr),
            version ? narrow(version).c_str() : "(none)");
    if (version) ::CoTaskMemFree(version);

    // The folder is named: the default is beside the program, under Program Files.
    wchar_t local[MAX_PATH];
    const DWORD n = ::GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH);
    const std::wstring data = (n > 0 && n < MAX_PATH) ? std::wstring(local) + L"\\Rea-Sixty\\WebView2" : std::wstring();
    const HRESULT hr = ::CreateCoreWebView2EnvironmentWithOptions(nullptr, data.empty() ? nullptr : data.c_str(), nullptr,
        Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
            [withEnv](HRESULT r, ICoreWebView2Environment* env) -> HRESULT {
                logLine("windows: environment 0x%08lx", static_cast<unsigned long>(r));
                if (FAILED(r) || !env) return S_OK;
                g_env = env;
                withEnv();
                return S_OK;
            }).Get());
    if (FAILED(hr)) logLine("windows: no environment, 0x%08lx", static_cast<unsigned long>(hr));
}

LRESULT CALLBACK windowProc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_SIZE:
        fit();
        return 0;
    case WM_SETFOCUS:
        if (g_controller) g_controller->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
        return 0;
    case WM_CLOSE:
        destroyWebView();
        ::ShowWindow(w, SW_HIDE);
        windowClosed();
        return 0;
    default:
        break;
    }
    return ::DefWindowProcW(w, msg, wp, lp);
}

} // namespace

const char* platName() { return "windows"; }

bool platOpen(const std::string& html)
{
    const HRESULT co = ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    logLine("windows: CoInitializeEx 0x%08lx", static_cast<unsigned long>(co));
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
    if (!g_wnd) {
        g_wnd = ::CreateWindowExW(0, kClass, L"Rea-Sixty web window, stage 0", WS_OVERLAPPEDWINDOW,
                                  CW_USEDEFAULT, CW_USEDEFAULT, 780, 640, nullptr, nullptr,
                                  ::GetModuleHandleW(nullptr), nullptr);
        if (!g_wnd) { logLine("windows: CreateWindowEx failed, %lu", ::GetLastError()); return false; }
    }
    g_html = wide(html);
    ::ShowWindow(g_wnd, SW_SHOW);
    ::SetForegroundWindow(g_wnd);
    create();
    return true;
}

void platClose()
{
    if (g_wnd && ::IsWindowVisible(g_wnd)) ::SendMessageW(g_wnd, WM_CLOSE, 0, 0);
}

bool platVisible() { return g_wnd && ::IsWindowVisible(g_wnd); }

bool platIsKey() { return g_wnd && ::GetForegroundWindow() == g_wnd; }

void platEval(const std::string& js)
{
    if (!g_web) return;
    g_web->ExecuteScript(wide(js).c_str(), nullptr);
}

} // namespace uf8::webspike

#endif
