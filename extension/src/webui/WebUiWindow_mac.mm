// The Mac's windows for Rea-Sixty's web pages: an NSWindow with a WKWebView, made
// straight in AppKit like the other .mm files here (macos_pin_fx_gui.mm says why
// SWELL is not asked). Compiled with ARC. Measured in stage 0 (WebSpike.h): a web
// view comes up inside REAPER's process and takes letters and paste as it is.
#import <AppKit/AppKit.h>
#import <WebKit/WebKit.h>

#include "WebUiWindow.h"

@interface RSWebWindow : NSObject <NSWindowDelegate, WKNavigationDelegate, WKUIDelegate>
@property (nonatomic, strong) NSWindow*  window;
@property (nonatomic, strong) WKWebView* web;
@property (nonatomic, assign) int        ident;
@property (nonatomic, assign) BOOL       light;   // the page's theme, for what shows before it
@end

@implementation RSWebWindow

- (void)buildWithTitle:(NSString*)title width:(int)width height:(int)height
{
    NSRect want = NSMakeRect(0, 0, width, height);
    const NSRect screen = NSScreen.mainScreen.visibleFrame;
    want.size.width  = MIN(want.size.width, screen.size.width);
    want.size.height = MIN(want.size.height, screen.size.height);
    self.window = [[NSWindow alloc] initWithContentRect:want
                                              styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable
                                                      | NSWindowStyleMaskMiniaturizable | NSWindowStyleMaskResizable
                                                backing:NSBackingStoreBuffered
                                                  defer:NO];
    self.window.title = title;
    // ⇨ NEVER BEHIND REAPER'S MAIN WINDOW, BUT A PLUG-IN'S WINDOW MAY COME IN
    // FRONT (Frank 24.12.2026, both). That is where REAPER's own windows are:
    // SWELL puts an owned window one level over the main window while REAPER is
    // the active application, and on the main window's level while it is not
    // (swell-dlg.mm, swellResetOwnedWindowLevels). Windows of one level go by
    // the click. At the normal level ours fell behind the main window, at
    // NSFloatingWindowLevel no plug-in came in front of it.
    [self takeLevel:nil];
    for (NSNotificationName n in @[ NSApplicationDidBecomeActiveNotification, NSApplicationDidResignActiveNotification ])
        [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(takeLevel:) name:n object:nil];
    self.window.contentMinSize = NSMakeSize(720, 480);
    self.window.releasedWhenClosed = NO;
    self.window.delegate = self;
    // The page is dark: no white flash before it has drawn.
    self.window.backgroundColor = self.light
        ? [NSColor colorWithSRGBRed:0xEC / 255.0 green:0xEE / 255.0 blue:0xF1 / 255.0 alpha:1]
        : [NSColor colorWithSRGBRed:0x19 / 255.0 green:0x1A / 255.0 blue:0x1D / 255.0 alpha:1];
    [self.window center];
    // Where it was last, and how big: macOS keeps it under this name.
    [self.window setFrameAutosaveName:[NSString stringWithFormat:@"ReaSixtyWeb%d", self.ident]];
    self.web = [[WKWebView alloc] initWithFrame:self.window.contentView.bounds
                                  configuration:[[WKWebViewConfiguration alloc] init]];
    self.web.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
    self.web.navigationDelegate = self;
    self.web.UIDelegate = self;
    // ⛔ NO WHITE BEFORE THE PAGE. A web view paints white until its page has
    // drawn (Frank 23.12.2026: "blitzt kurz beim start weiss"). So it paints
    // nothing of its own, and the window's dark shows through until then.
    @try {
        [self.web setValue:@NO forKey:@"drawsBackground"];
    } @catch (NSException*) {
    }
    if (@available(macOS 12.0, *)) self.web.underPageBackgroundColor = self.window.backgroundColor;
    [self.window.contentView addSubview:self.web];
}

- (void)takeLevel:(NSNotification*)note
{
    // The notification says which way it goes; without one the application is asked.
    const BOOL active = note ? [note.name isEqualToString:NSApplicationDidBecomeActiveNotification] : NSApp.isActive;
    // A SWELL window handle is an NSWindow or its content view.
    id owner = (__bridge id)uf8::webui::window::ownerWindow();
    if ([owner isKindOfClass:NSView.class]) owner = ((NSView*)owner).window;
    const NSInteger base = [owner isKindOfClass:NSWindow.class] ? ((NSWindow*)owner).level : NSNormalWindowLevel;
    self.window.level = base + (active ? 1 : 0);
}

// Shown once the page has drawn with its stylesheet: the load is finished here,
// and the next turn of the run loop is after its first frame.
- (void)webView:(WKWebView*)webView didFinishNavigation:(WKNavigation*)navigation
{
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 60 * NSEC_PER_MSEC), dispatch_get_main_queue(), ^{
        webView.alphaValue = 1;
    });
}

- (void)webView:(WKWebView*)webView didFailProvisionalNavigation:(WKNavigation*)navigation withError:(NSError*)error
{
    webView.alphaValue = 1;
    uf8::webui::window::logLine("mac: the page did not load: %s", error.localizedDescription.UTF8String ?: "?");
}

- (void)webViewWebContentProcessDidTerminate:(WKWebView*)webView
{
    uf8::webui::window::logLine("mac: the web content process ended, loading the page again");
    [webView reload];
}

// A link that opens a new window goes to the browser.
- (WKWebView*)webView:(WKWebView*)webView createWebViewWithConfiguration:(WKWebViewConfiguration*)configuration
   forNavigationAction:(WKNavigationAction*)navigationAction windowFeatures:(WKWindowFeatures*)windowFeatures
{
    if (navigationAction.request.URL) [NSWorkspace.sharedWorkspace openURL:navigationAction.request.URL];
    return nil;
}

- (void)windowWillClose:(NSNotification*)note
{
    // Nothing of the page stays alive behind a closed window.
    [self.web loadHTMLString:@"" baseURL:nil];
    uf8::webui::window::closed(self.ident);
}

@end

namespace {
RSWebWindow* g_win[uf8::webui::window::kWindows] = {};
bool validId(int id) { return id >= 0 && id < uf8::webui::window::kWindows; }
}

namespace uf8::webui::window {

const char* platName() { return "mac"; }

bool open(int id, const std::string& url, const char* title, int width, int height)
{
    if (!validId(id)) return false;
    if (!g_win[id]) {
        g_win[id] = [[RSWebWindow alloc] init];
        g_win[id].ident = id;
        g_win[id].light = url.find("theme=light") != std::string::npos;
        [g_win[id] buildWithTitle:[NSString stringWithUTF8String:title ? title : "Rea-Sixty"] width:width height:height];
    }
    RSWebWindow* w = g_win[id];
    if (!w.window || !w.web) return false;
    if (!w.window.isVisible) {
        NSURL* u = [NSURL URLWithString:[NSString stringWithUTF8String:url.c_str()]];
        if (!u) return false;
        // The theme may have changed since the window was built.
        w.light = url.find("theme=light") != std::string::npos;
        w.window.backgroundColor = w.light
            ? [NSColor colorWithSRGBRed:0xEC / 255.0 green:0xEE / 255.0 blue:0xF1 / 255.0 alpha:1]
            : [NSColor colorWithSRGBRed:0x19 / 255.0 green:0x1A / 255.0 blue:0x1D / 255.0 alpha:1];
        if (@available(macOS 12.0, *)) w.web.underPageBackgroundColor = w.window.backgroundColor;
        w.web.alphaValue = 0;   // shown when it has drawn
        [w.web loadRequest:[NSURLRequest requestWithURL:u]];
    }
    [NSApp activateIgnoringOtherApps:YES];
    [w takeLevel:nil];
    [w.window makeKeyAndOrderFront:nil];
    return true;
}

void close(int id)
{
    if (validId(id) && g_win[id].window.isVisible) [g_win[id].window close];
}

bool visible(int id) { return validId(id) && g_win[id] != nil && g_win[id].window.isVisible; }

bool isKey()
{
    NSWindow* key = NSApp.keyWindow;
    if (!key) return false;
    for (RSWebWindow* w : g_win)
        if (w != nil && w.window == key) return true;
    return false;
}

void eval(int id, const std::string& js)
{
    if (!visible(id)) return;
    [g_win[id].web evaluateJavaScript:[NSString stringWithUTF8String:js.c_str()] completionHandler:nil];
}

} // namespace uf8::webui::window
