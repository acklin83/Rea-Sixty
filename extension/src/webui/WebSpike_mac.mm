// The Mac's half of the stage-0 test window: an NSWindow with a WKWebView, made
// straight in AppKit like the other .mm files here (macos_pin_fx_gui.mm says why
// SWELL is not asked). Compiled with ARC.
#import <AppKit/AppKit.h>
#import <WebKit/WebKit.h>

#include "WebSpike.h"

// AppKit asks the key window for a key equivalent before the main menu, and the
// menu is where REAPER's shortcuts sit. Field E of round 2: while it has the
// keyboard, a plain key goes straight to whoever is typing.
@interface RSSpikeWindow : NSWindow
@end

@implementation RSSpikeWindow
- (BOOL)performKeyEquivalent:(NSEvent*)event
{
    if (event.type == NSEventTypeKeyDown) {
        const bool take = uf8::webspike::windowTakesKeys()
            && !(event.modifierFlags & (NSEventModifierFlagCommand | NSEventModifierFlagControl));
        uf8::webspike::logLine("mac: key equivalent asked, key code %d, %s", static_cast<int>(event.keyCode),
                               take ? "taken for the field" : "left to AppKit");
        if (take) {
            [self.firstResponder keyDown:event];
            return YES;
        }
    }
    return [super performKeyEquivalent:event];
}
@end

@interface RSWebSpike : NSObject <NSWindowDelegate, WKScriptMessageHandler, WKNavigationDelegate>
@property (nonatomic, strong) NSWindow*  window;
@property (nonatomic, strong) WKWebView* web;
@end

@implementation RSWebSpike

- (void)build
{
    const NSRect want = NSMakeRect(0, 0, 800, 680);
    self.window = [[RSSpikeWindow alloc] initWithContentRect:want
                                              styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable
                                                      | NSWindowStyleMaskMiniaturizable | NSWindowStyleMaskResizable
                                                backing:NSBackingStoreBuffered
                                                  defer:NO];
    self.window.title = @"Rea-Sixty web window, stage 0";
    self.window.releasedWhenClosed = NO;
    self.window.delegate = self;
    self.window.backgroundColor = [NSColor colorWithSRGBRed:0x19 / 255.0 green:0x1A / 255.0 blue:0x1D / 255.0 alpha:1];
    [self.window center];
    WKWebViewConfiguration* cfg = [[WKWebViewConfiguration alloc] init];
    [cfg.userContentController addScriptMessageHandler:self name:@"rs"];
    self.web = [[WKWebView alloc] initWithFrame:self.window.contentView.bounds configuration:cfg];
    self.web.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
    self.web.navigationDelegate = self;
    [self.window.contentView addSubview:self.web];
}

- (void)userContentController:(WKUserContentController*)controller didReceiveScriptMessage:(WKScriptMessage*)message
{
    if (![message.body isKindOfClass:NSString.class]) return;
    const std::string all = [(NSString*)message.body UTF8String] ?: "";
    const size_t nl = all.find('\n');
    uf8::webspike::fromPage(all.substr(0, nl), nl == std::string::npos ? std::string() : all.substr(nl + 1));
}

- (void)webView:(WKWebView*)webView didFinishNavigation:(WKNavigation*)navigation
{
    uf8::webspike::logLine("mac: the page finished loading");
}

- (void)webView:(WKWebView*)webView didFailNavigation:(WKNavigation*)navigation withError:(NSError*)error
{
    uf8::webspike::logLine("mac: the page failed to load: %s", error.localizedDescription.UTF8String ?: "?");
}

- (void)webViewWebContentProcessDidTerminate:(WKWebView*)webView
{
    uf8::webspike::logLine("mac: the web content process terminated");
}

- (void)windowDidBecomeKey:(NSNotification*)note { uf8::webspike::logLine("mac: window has the keyboard"); }
- (void)windowDidResignKey:(NSNotification*)note { uf8::webspike::logLine("mac: window lost the keyboard"); }

- (void)windowWillClose:(NSNotification*)note
{
    [self.web loadHTMLString:@"" baseURL:nil];
    uf8::webspike::windowClosed();
}

@end

namespace {
RSWebSpike* g_spike = nil;
}

namespace uf8::webspike {

const char* platName() { return "mac"; }

bool platOpen(const std::string& html)
{
    if (!g_spike) {
        g_spike = [[RSWebSpike alloc] init];
        [g_spike build];
        logLine("mac: WKWebView made, macOS %s", NSProcessInfo.processInfo.operatingSystemVersionString.UTF8String ?: "?");
    }
    if (!g_spike.window || !g_spike.web) return false;
    [g_spike.web loadHTMLString:[NSString stringWithUTF8String:html.c_str()] baseURL:nil];
    [NSApp activateIgnoringOtherApps:YES];
    [g_spike.window makeKeyAndOrderFront:nil];
    return true;
}

void platClose()
{
    if (g_spike.window.isVisible) [g_spike.window close];
}

bool platVisible() { return g_spike != nil && g_spike.window.isVisible; }

bool platIsKey() { return g_spike != nil && NSApp.keyWindow == g_spike.window; }

void platEval(const std::string& js)
{
    if (!platVisible()) return;
    [g_spike.web evaluateJavaScript:[NSString stringWithUTF8String:js.c_str()] completionHandler:nil];
}

} // namespace uf8::webspike
