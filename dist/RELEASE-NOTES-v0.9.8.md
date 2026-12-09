# Rea-Sixty v0.9.8, "Can I See Some ID, McLovin?"

**Plug-in maps now recognise each plug-in by its own ID.**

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

Until now Rea-Sixty found the map for a plug-in by a piece of its name. From this version every map, built-in and learned, belongs to one plug-in, recognised by the ID the plug-in itself reports to REAPER (the VST3 class ID, the Audio Unit codes, the CLAP or JSFX identifier). What that means for you:

- **Renaming a plug-in in REAPER never changes its map.** Rename every instance as you like: the UF8, UC1 and UF1 keep driving it with the same map.
- **A plug-in from another maker that has 4K B, 4K E, 4K G, Channel Strip 2, Bus Compressor 2, SSL 360 Link or 32Classic in its name is no longer treated as one of SSL's built-in strips.** It can be learned in FX Learn like any other plug-in.
- **FX Learn always saves.** The message *Save refused: a match collides with a built-in plug-in map* is gone. It came up when one map in your list had a name overlapping a built-in one, for example a Harrison 32C learned before v0.6.0 made it a built-in, and from then on nothing in the list could be saved.
- **SSL's own strips as Audio Units:** the built-in maps are for the VST3 versions. The AU versions number their parameters differently, so with the built-in map the controls landed on the wrong parameters. An SSL AU now has no built-in map: use the VST3 version, or learn the AU in FX Learn.
- **The VST3, AU and CLAP version of the same plug-in are three plug-ins.** Each gets its own map, because each numbers its parameters its own way.
- **Your existing maps carry over.** The first time a project contains the plug-in a map was made for, the map attaches to it. Nothing to do on your side. One map attaches to one plug-in. If a map used to apply to several plug-ins whose names contained it, it stays with the closest one, and the others need a map of their own.
- **A renamed plug-in shows your name in FX Learn and the Learn-HUD too**, as it already did on the UF8, UC1 and UF1: in the *Instance:* list, in the hint for a plug-in without a map, in the HUD's UC1 and UF1 header, and in the UF1 preset browser title. The map itself keeps the plug-in's factory name, because it applies to every instance of that plug-in, also when the instance you learned it on was renamed.
- **Mapping Exchange:** maps you publish carry the plug-in's ID. Older maps on the exchange still install and attach the first time their plug-in is in a project.
- **The focused-track panel, parameter groups and favourites** find plug-ins the same way.

Your map file (`user_plugins.json`) gets two new fields per map. Older Rea-Sixty versions still read it and ignore them.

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

- **macOS:** `rea-sixty-mac-v0.9.8.zip`, unzip the three `.dylib` files into `~/Library/Application Support/REAPER/UserPlugins/`.
- **Windows:** `rea-sixty-win-v0.9.8.zip`, unzip the three `.dll` files into `%APPDATA%\REAPER\UserPlugins\`. Run the WinUSB driver installer from Settings, About on first launch.
- **Linux:** `rea-sixty-linux-v0.9.8.tar.gz`, unpack **all three** files (`reaper_rea-sixty.so`, `libusb-1.0.so.0`, `libhidapi-hidraw.so.0`) into `~/.config/REAPER/UserPlugins/`, keeping them together. Apply the bundled `99-rea-sixty.rules` udev rule, or use the in-app button. No separate dependency install needed.

The **Stream Deck Companion** plugin (`com.reasixty.companion.streamDeckPlugin`) is attached to this release separately, it is not part of the ReaPack package.
