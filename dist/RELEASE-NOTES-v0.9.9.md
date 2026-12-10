# Rea-Sixty v0.9.9, "It really tied the groups together"

**Parameter Groups move only the tracks in the group, and the surfaces move grouped tracks again.**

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

Parameter Groups:

- **An edit reaches only the tracks that share an active group with the edited track.** Before, a plug-in on a track outside every group moved the grouped tracks along with it, and two active groups moved each other. The same goes for mute and solo.
- **The surfaces move grouped tracks again.** Each write to a group member came back from REAPER and was sent on to the group again, back and forth. While that went on, a parameter on a grouped track could be moved with the mouse but not from the surfaces.
- **Only the instance under the Instance cursor runs with the group.** A second strip on the same track, for example a 4K B under the 4K E, changes only itself and no longer takes the group over.
- **Different SSL strips in one group show the same value.** A 4K E and a 4K B both go from 0 to 15 dB HF gain, along different curves, so 9.1 dB on one used to read 8.5 dB on the other. A member now takes the value the edited strip shows. A value beyond a member's range lands on its nearest end. A control whose display starts with no number, such as an In/Out switch, still travels by position. The same plug-in on every track works as before.
- **Track selection follows parameter change** now also works on grouped tracks: the edited track gets selected, the group members do not.
- **Multi-Select acts as temporary Parameter Group** works together with active groups. With two or more tracks selected, an edit on one of them reaches the other selected tracks as well as the tracks of its active groups. Before, the selection only counted while no group was active.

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

- **macOS:** `rea-sixty-mac-v0.9.9.zip`, unzip the three `.dylib` files into `~/Library/Application Support/REAPER/UserPlugins/`.
- **Windows:** `rea-sixty-win-v0.9.9.zip`, unzip the three `.dll` files into `%APPDATA%\REAPER\UserPlugins\`. Run the WinUSB driver installer from Settings, About on first launch.
- **Linux:** `rea-sixty-linux-v0.9.9.tar.gz`, unpack **all three** files (`reaper_rea-sixty.so`, `libusb-1.0.so.0`, `libhidapi-hidraw.so.0`) into `~/.config/REAPER/UserPlugins/`, keeping them together. Apply the bundled `99-rea-sixty.rules` udev rule, or use the in-app button. No separate dependency install needed.

The **Stream Deck Companion** plugin (`com.reasixty.companion.streamDeckPlugin`) is attached to this release separately, it is not part of the ReaPack package.
