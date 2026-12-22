# Rea-Sixty v0.10.2, "Flip of Faith"

**On the UF1, FLIP in the Plugin view puts one of the page's four parameters on the fader, and FX Learn can build steps for a parameter the plug-in reports as stepless.**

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

## What's new

UF1:

- **FLIP in the Plugin view puts a plug-in parameter on the fader.** It takes one of the four parameters on the page, the first one to start with. With FLIP on, `◄` `►` pick which one, and it has a `>` before its name on the display; `5-8` steps to the next page meanwhile, wrapping round after the last. With FLIP off, `◄` `►` page and `5-8` does nothing, as before. A switch-type parameter stays off the fader, and FLIP is then the plain Pan swap. As the Extender, FLIP still takes the focused parameter and `◄` `►` still page. The DAW, Sends and Meter views are unchanged, and a Sticky-Pot pin still has the fader first.

FX Learn:

- **Steps for a parameter without steps of its own.** A parameter the plug-in reports as stepless (a filter slope, for example) can now go into a UF1 soft-key push cycle, a UF8 V-Pot step cycle or a UC1 button cycle. With the plug-in open, pick it under **+ Add step**, set the value in the plug-in's window and click **Add current value**, once for each value. These steps have an `x` to remove them. Existing cycles and parameters with steps work as before.

## Known issues

- Two UF8s has not been run on two units yet. One UF8 works as before, with *Second UF8* off.
- MIDI CC layer: if Settings shows *Device busy* next to the layer's Input, switch the device off as an input in REAPER's MIDI preferences.
- Windows 11 with Smart App Control on refuses to load Rea-Sixty ("Bad Image", error 0xc0e90002): the extension is not code-signed. Turning Smart App Control off lets it load.
- On a track without the envelope yet, the first pot turn in Touch goes through REAPER's usual path, which creates the envelope, and the value returns once. From the second turn on, the pot writes its point.
- FX Cycle, Instance Cycle and Favourites cycling show their prev/current/next carousel on the UC1 only. On a UF1 the landed plug-in name appears, without the neighbours.
- OBS chapter marks need one of OBS's Hybrid recording formats; on anything else OBS refuses the request and the status line says so.
- Many REAPER actions make an undo step each time they run, so one turn of the jog in a user mode can make a lot of them.

## Manual install

If ReaPack isn't an option:

- **macOS:** `rea-sixty-mac-v0.10.2.zip`, unzip the three `.dylib` files into `~/Library/Application Support/REAPER/UserPlugins/`.
- **Windows:** `rea-sixty-win-v0.10.2.zip`, unzip the three `.dll` files into `%APPDATA%\REAPER\UserPlugins\`. Run the WinUSB driver installer from Settings, About on first launch.
- **Linux:** `rea-sixty-linux-v0.10.2.tar.gz`, unpack **all three** files (`reaper_rea-sixty.so`, `libusb-1.0.so.0`, `libhidapi-hidraw.so.0`) into `~/.config/REAPER/UserPlugins/`, keeping them together. Apply the bundled `99-rea-sixty.rules` udev rule, or use the in-app button. No separate dependency install needed.

The **Stream Deck Companion** plugin (`com.reasixty.companion.streamDeckPlugin`) is attached to this release separately, it is not part of the ReaPack package.
