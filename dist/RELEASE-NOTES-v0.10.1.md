# Rea-Sixty v0.10.1, "The Good, the Bad and the Grouped"

**A Selection Set takes several REAPER groups, the UC1 can put CS Favourite 1 on a track without a channel strip, and deleting tracks with a UC1 connected no longer crashes REAPER.**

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

Selection Sets:

- **A Group slot takes several REAPER groups.** The number field is now a button that opens the list of all 128 groups with a tick box each, named as in REAPER. A track in any ticked group is in the set. Sets saved with one group load as before.
- **The bank key shows the groups** of an unnamed group slot: `Grp 3+5`, or `3 Grps` when the numbers do not fit. A named set keeps its name.

UC1:

- **New setting: UC1: EQ / Dyn knob inserts CS Favourite 1 on a track without one** (Settings, Favourites, off by default). With it on, turning an EQ or Dynamics knob on a track without a channel strip puts CS Favourite 1 on that track, from the track's favourite set or else Base, as one undo step. That turn only inserts, the next one edits. It goes on the track the UC1 shows, also with several tracks selected. The filter, Input and Output knobs and the Bus Comp side insert nothing, and an empty slot 1 leaves the track as it is.

Bug fixes:

- **Deleting tracks while a UC1 is connected could crash REAPER.** When the deleted track was the one on the UC1 and no other track got selected, the UC1 meter kept reading the deleted track. The UC1 now moves to the track above in every mode, before anything reads it.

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

- **macOS:** `rea-sixty-mac-v0.10.1.zip`, unzip the three `.dylib` files into `~/Library/Application Support/REAPER/UserPlugins/`.
- **Windows:** `rea-sixty-win-v0.10.1.zip`, unzip the three `.dll` files into `%APPDATA%\REAPER\UserPlugins\`. Run the WinUSB driver installer from Settings, About on first launch.
- **Linux:** `rea-sixty-linux-v0.10.1.tar.gz`, unpack **all three** files (`reaper_rea-sixty.so`, `libusb-1.0.so.0`, `libhidapi-hidraw.so.0`) into `~/.config/REAPER/UserPlugins/`, keeping them together. Apply the bundled `99-rea-sixty.rules` udev rule, or use the in-app button. No separate dependency install needed.

The **Stream Deck Companion** plugin (`com.reasixty.companion.streamDeckPlugin`) is attached to this release separately, it is not part of the ReaPack package.
