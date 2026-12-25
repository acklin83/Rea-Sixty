# Rea-Sixty v1.0.0

**The Settings window and the Learn-HUD are new from the ground up, the UF8 can show names and colours that come from the plug-in, and the Mousewheel mode needs no macOS permission inside REAPER.**

## Install via ReaPack (recommended)

Under Extensions, ReaPack, Manage repositories, Import/export, Import repositories. Paste:

```
https://github.com/acklin83/reaper-scripts/raw/main/index.xml
```

Then Browse packages, `Rea-Sixty`, Install. Restart REAPER. Add the surface under Preferences, Control/OSC/Web, Add, Rea-Sixty.

First-run setup buttons live under Settings, About:

- **Windows:** "Install UF8/UC1/UF1 WinUSB driver" (UAC prompt)
- **Linux:** "Install Linux udev rule" (pkexec prompt)
- **macOS:** nothing extra

Windows also needs the Microsoft Edge WebView2 Runtime for the Settings window and the Learn-HUD. Windows 11 comes with it, and where it is missing Rea-Sixty offers to open Microsoft's download page. On Linux the two windows open in Chrome or Chromium as windows of their own, or as a tab in any other browser.

## What's new

Settings window and Learn-HUD:

- **Both are windows of the extension now** and open without ReaImGui. The focused-track panel and the mode banner still need it.
- **The two windows can no longer be docked.** On macOS and Windows they stay in front of REAPER's main window, and a plug-in window can come in front of them.
- **The UF8, UC1 and UF1 are drawn after the hardware** in Bindings, FX Learn and the Learn-HUD. A key with a binding is drawn solid, an empty one dashed.
- **Font Size scales everything**, the drawings included, in both windows.
- **Two themes, Dark and Light.** A setup that was on Vanilla opens in Dark.
- **An accent colour of your choice** under Appearance, for everything switched on or picked in the two windows. Reset goes back to yellow.
- The focused-track panel, the mode banner and the mode ring have the same look. Colours and sizes you set yourself stay.

Bindings:

- **The editor opens inside the drawing** on the UF8, over the V-Pots and faders, and beside the drawing on the UF1. On the UC1 it opens below.

FX Learn:

- **The UF8 and UF1 show only what takes a parameter**: the eight strips on the UF8, the soft-keys, the display and the four V-Pots on the UF1. The Learn-HUD shows the same.
- **Use plug-in names and colours**, a switch per map over the UF8 drawing and in the Learn-HUD, off by default. The UF8 then shows the parameter names as the plug-in has them at that moment, so a plug-in that renames its parameters is followed. A plug-in that also passes on channel names and colours puts them on the strips. Labels and colours you set yourself always win.

Mousewheel encoder mode (macOS):

- **No permission needed inside REAPER.** macOS used to drop the wheel without a word unless REAPER was allowed to control the Mac. Over another program's window macOS still asks for it. Thanks to Mykhailo Chuha for [the pull request](https://github.com/acklin83/Rea-Sixty/pull/15).

Fixed:

- **Linux: a browser opened from Rea-Sixty blocked the Stream Deck port** after REAPER had quit, until the browser was closed.

## Known issues

- Two UF8s has not been run on two units yet. One UF8 works as before, with *Second UF8* off.
- MIDI CC layer: if Settings shows *Device busy* next to the layer's Input, switch the device off as an input in REAPER's MIDI preferences.
- Windows 11 with Smart App Control on refuses to load Rea-Sixty ("Bad Image", error 0xc0e90002): the extension is not code-signed. Turning Smart App Control off lets it load.
- On a track without the envelope yet, the first pot turn in Touch goes through REAPER's usual path, which creates the envelope, and the value returns once. From the second turn on, the pot writes its point.
- FX Cycle, Instance Cycle and Favourites cycling show their prev/current/next carousel on the UC1 only. On a UF1 the landed plug-in name appears, without the neighbours.
- OBS chapter marks need one of OBS's Hybrid recording formats; on anything else OBS refuses the request and the status line says so.
- Many REAPER actions make an undo step each time they run, so one turn of the jog in a user mode can make a lot of them.
- Linux: when the Learn-HUD runs as a browser tab, switching it off leaves the tab open.

## Manual install

If ReaPack isn't an option:

- **macOS:** `rea-sixty-mac-v1.0.0.zip`, unzip the three `.dylib` files into `~/Library/Application Support/REAPER/UserPlugins/`.
- **Windows:** `rea-sixty-win-v1.0.0.zip`, unzip the three `.dll` files into `%APPDATA%\REAPER\UserPlugins\`. Run the WinUSB driver installer from Settings, About on first launch.
- **Linux:** `rea-sixty-linux-v1.0.0.tar.gz`, unpack **all three** files (`reaper_rea-sixty.so`, `libusb-1.0.so.0`, `libhidapi-hidraw.so.0`) into `~/.config/REAPER/UserPlugins/`, keeping them together. Apply the bundled `99-rea-sixty.rules` udev rule, or use the in-app button. No separate dependency install needed.

The **Stream Deck Companion** plugin (`com.reasixty.companion.streamDeckPlugin`) is attached to this release separately, it is not part of the ReaPack package.
