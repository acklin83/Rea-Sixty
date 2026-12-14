# Rea-Sixty v0.10.0, "Swap Fiction"

**Mapped controls and keys swap by dragging, the UF1 Sends view follows REAPER's mixer order, and two new actions: Polarity and Ripple.**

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

UF1 Sends view:

- **The sends come in REAPER's mixer order** from REAPER 7.77 on: hardware outputs, moved sends, empty places and two sends to the same track sit where the mixer shows them. Before, the order was rebuilt from rules, and two sends to the same track could land in the wrong place.
- **Receives follow the routing window, without gaps.** A receive used to take the place its send has on the other track, so it could land on the third page behind empty places. The same goes for the UF8 receive views.
- **The ◄ ► arrows work.** Without FLIP they page the groups of four back and forth. With FLIP they pick which of the four sends the fader takes, wrapping round at the ends, and that send gets a `>` before its name.
- **Pre-receive** (REAPER 7.78 and later) is in the send-mode cycle after PRE FX, as `PRE RECV`. Hardware outputs skip it.
- **A colour per send mode** on the soft-key: POST dim white, PRE FADER yellow, PRE FX orange, PRE RECV blue, muted red.

UF1:

- **DAW view: Shift + turn pans** the V-Pot's track, Shift + push centres it, and the value line shows the pan while Shift is down. With Touch automation it writes like the pot above the fader.
- **Plugin view: Shift gives Fine** on the four V-Pots when *Shift activates Fine mode* is on. FINE CTRL shows ON while Shift is held.
- **The page counter reads 10/16** and so on. Pages above 9 used to show as 9.
- **Parameter names follow the plug-in, not its place in the chain.** After deleting the first plug-in the UF1 kept showing its names. When a different kind of strip comes first after a delete, the layout is set up again.
- **A track without plug-ins shows no placeholders** on the soft-keys.

FX Learn:

- **A mapped control drags onto another of its kind and the two swap**, everything included: knob onto knob and button onto button on the UC1, V-Pot onto V-Pot on the UF8, V-Pot onto V-Pot and soft-key onto soft-key on the UF1. Hold Cmd (Alt on Windows and Linux) to copy instead. Rest the drag on a page, bank or layer button for a moment and it opens there.
- **An already mapped parameter still drags** from the list onto a second control, for example Dry/Wet on every UF1 page. It is shown dim and a click does not bind it.
- **Step colours on UF1 soft-keys**: a parameter with steps gets one colour per step, up to eight, and the key shows the colour of the step it is on.

Bindings:

- **A key drags onto another key of its family and the two swap**, with Cmd (Alt) to copy. UF8: the automation row and the SEND / PLUGIN grid. UC1: the two encoder rotations, and 360, MAGNIFY and Encoder 2 push. UF1: the secondary row, the transport, the two foot-switches and the nav cross.
- **Clear whole key, Clear bank, Reset layer and Unbind all ask first.** Single clears stay quick.
- **New action Track: toggle polarity** flips the selected tracks, or the focused one when none is selected. Its key lights while the focused track is inverted, which REAPER's own polarity action does not report.
- **New action Options: cycle ripple editing** steps off, one track, all tracks. On a UF1 or UF8 soft-key the LED shows which: the inactive colour, the active colour, red.

Settings and manual:

- **The Modes tab reopens on the sub-tab clicked last.**
- **A click in the manual's contents puts the heading at the top** of the view instead of just below it.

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

- **macOS:** `rea-sixty-mac-v0.10.0.zip`, unzip the three `.dylib` files into `~/Library/Application Support/REAPER/UserPlugins/`.
- **Windows:** `rea-sixty-win-v0.10.0.zip`, unzip the three `.dll` files into `%APPDATA%\REAPER\UserPlugins\`. Run the WinUSB driver installer from Settings, About on first launch.
- **Linux:** `rea-sixty-linux-v0.10.0.tar.gz`, unpack **all three** files (`reaper_rea-sixty.so`, `libusb-1.0.so.0`, `libhidapi-hidraw.so.0`) into `~/.config/REAPER/UserPlugins/`, keeping them together. Apply the bundled `99-rea-sixty.rules` udev rule, or use the in-app button. No separate dependency install needed.

The **Stream Deck Companion** plugin (`com.reasixty.companion.streamDeckPlugin`) is attached to this release separately, it is not part of the ReaPack package.
