// orc_settings_shot: one picture of ORC's settings page, offscreen, for the manual
// (docs/screenshots/orc-settings-*.png). No window, no Dock icon: a WKWebView that is
// never shown loads the page of tools/orc_settings_demo and writes a PNG.
//
//   swift extension/tools/orc_settings_shot.swift <url> <out.png> <width> <height> [<script>]
//
// <width> x <height> in CSS pixels, the PNG has the same pixels (the manual's pictures
// are 1600 wide), or with SHOT_SCALE=2 in the environment twice as many each way. <script> runs once the page has drawn, to open what the picture
// shows (click a tile, a button). The demo's HOME is a scratch folder; where the page
// prints it, the picture shows ~ instead, as a user would see it.

import AppKit
import WebKit

let args = CommandLine.arguments
guard args.count >= 5, let url = URL(string: args[1]), let w = Double(args[3]), let h = Double(args[4]) else {
    FileHandle.standardError.write("usage: orc_settings_shot <url> <out.png> <width> <height> [<script>]\n".data(using: .utf8)!)
    exit(2)
}
let out = URL(fileURLWithPath: args[2])
let script = args.count > 5 ? args[5] : ""
let home = ProcessInfo.processInfo.environment["DEMO_HOME"] ?? ""

let app = NSApplication.shared
app.setActivationPolicy(.prohibited)

final class Shot: NSObject, WKNavigationDelegate {
    let view: WKWebView
    init(width: Double, height: Double) {
        view = WKWebView(frame: NSRect(x: 0, y: 0, width: width, height: height))
        super.init()
        view.navigationDelegate = self
    }
    func webView(_ webView: WKWebView, didFinish navigation: WKNavigation!) {
        // The page draws from its WebSocket: give it a moment, then the script, then the picture.
        DispatchQueue.main.asyncAfter(deadline: .now() + 2.0) {
            var js = script
            if !home.isEmpty {
                js += ";document.querySelectorAll('.sel-text').forEach(e=>{e.textContent=e.textContent.split("
                    + "\(String(reflecting: home))).join('~')})"
            }
            webView.evaluateJavaScript(js.isEmpty ? "0" : js) { _, err in
                if let err = err { FileHandle.standardError.write("script: \(err)\n".data(using: .utf8)!) }
                DispatchQueue.main.asyncAfter(deadline: .now() + 1.0) {
                    // SHOT_FIT=<element id>: the picture is as tall as that element's
                    // content (a pane that scrolls inside the window is shown whole),
                    // never less than the height asked for.
                    guard let fit = ProcessInfo.processInfo.environment["SHOT_FIT"], !fit.isEmpty else { self.snap(); return }
                    let ask = "(()=>{const m=document.getElementById(\(String(reflecting: fit)));return m?Math.ceil(m.scrollHeight+(m.getBoundingClientRect().top||0)):0})()"
                    webView.evaluateJavaScript(ask) { value, _ in
                        if let tall = value as? Double, tall > Double(self.view.frame.height) {
                            self.view.setFrameSize(NSSize(width: self.view.frame.width, height: min(tall, 6000)))
                        }
                        DispatchQueue.main.asyncAfter(deadline: .now() + 0.8) { self.snap() }
                    }
                }
            }
        }
    }
    func snap() {
        let cfg = WKSnapshotConfiguration()
        // On a Retina screen WebKit doubles the pixels: ask for half the points.
        let scale = Double(NSScreen.main?.backingScaleFactor ?? 1)
        // SHOT_SCALE=2: twice the pixels per CSS pixel, as a Retina window has them
        // (Rea-Sixty's pictures in docs/screenshots are taken that way).
        let want = Double(ProcessInfo.processInfo.environment["SHOT_SCALE"] ?? "1") ?? 1
        cfg.snapshotWidth = NSNumber(value: Double(view.frame.width) * want / scale)
        view.takeSnapshot(with: cfg) { image, err in
            guard let image = image, let cg = image.cgImage(forProposedRect: nil, context: nil, hints: nil) else {
                FileHandle.standardError.write("no picture: \(String(describing: err))\n".data(using: .utf8)!)
                exit(1)
            }
            let rep = NSBitmapImageRep(cgImage: cg)
            rep.size = NSSize(width: cg.width, height: cg.height)
            guard let png = rep.representation(using: .png, properties: [:]) else { exit(1) }
            do { try png.write(to: out) } catch { exit(1) }
            print("\(out.path) \(cg.width)x\(cg.height)")
            exit(0)
        }
    }
}

let shot = Shot(width: w, height: h)
shot.view.load(URLRequest(url: url))
DispatchQueue.main.asyncAfter(deadline: .now() + 30) {
    FileHandle.standardError.write("timed out\n".data(using: .utf8)!)
    exit(1)
}
app.run()
