# Building an ORC extension with an AI agent

You are helping someone write an **extension for ORC 2.0**: a Luau script that ORC runs to drive the SSL UF8, UF1
and UC1 surfaces, alone (a *face*) or over what they already show (an *overlay*), and that may work a DAW through
ORC's DAW Bridge. This file is what you need to know before you write a line. Read the three documents it points
to; do not work from memory.

## Read first

1. `extensions/extensions.md`: the guide. How an extension is built, what each surface shows, faces and overlays,
   permissions, the settings page, the network, the DAW, testing, publishing.
2. `extensions/extensions-api.md`: **every call there is, with its limits.** It is checked against ORC's code on
   every build. A call that is not in it does not exist: never invent one, never guess a field name.
3. `extensions/daw-bridge-protocol.md`: only when the extension works with a DAW, or the user writes the DAW's side.

Start from `extension-template/` in this repository. Two complete examples are in the Rea-Sixty repository:
`extension/orc/examples/ch.stoersender.example` (a face on all three surfaces) and
`extension/orc/examples/ch.stoersender.stickypot` (an overlay over a DAW, with `orc.daw` and `ext` lines).

## Rules that are not style

- **The API is extensions-api.md.** Names, arguments, what returns what. When the user asks for something it does
  not offer, say so; do not work around it.
- **Limits:** one callback or timer 50 ms, the main chunk 500 ms, memory 64 MB, one `.luau` file 4 MB, a text for
  a surface or the page 256 bytes. Over a limit, the extension stops.
- **What fits on the glass:** UF8 and UF1 fields 8 characters (the UF8 value line 19), UC1 12 (its readout lines
  32), Latin-1 only. Longer text is cut.
- **A face or an overlay.** A face takes a whole surface and is called up by a "Show ..." key. An overlay takes only
  the cells its `show` names and leaves the rest to TotalMix, the DAW or a face; a cell has one owner.
- **Faces, actions and the settings schema are declared in the main chunk only.** Network, files and `orc.daw`
  calls work only after loading, from callbacks and timers.
- **Ask for the least.** `permissions` (`net`, `files`, `peer`, `daw`) are shown to the user before anything runs.
  A device the user names goes in a settings field (`user:<field>`), not a fixed address.
- **Input from outside is untrusted:** network answers, an app part's lines (`orc.peer`), a DAW client's `ext`
  lines (`orc.daw.on("message")`). Check types before use.
- **No code loaded at run time, nothing obfuscated, an OSI licence** if it is to be in ORC's index.
- **The extension's `id`** is a reverse domain name in lower case and never changes.

## The loop

Work in this loop until it is clean, and show the user the output:

```
ext_sim <folder> tests/<name>.sim           the extension on a surface in software; exit code 1 on a failed expect
ext_sim --test <folder> tests/<module>.luau pure Luau modules
orcext pack <folder> <id>-<version>.orcext  the file the user installs; checks the manifest first
orcext check <id>-<version>.orcext          reads the package as ORC does: what it is and what it may do
```

`ext_sim` has a DAW in software (`daw hello`, `daw line`, `daw ext`, `expect daw ...`), so overlays and `orc.daw`
are tested without hardware. Write `.sim` files for what the extension does; they are its tests.
`orcext` and `ext_sim` are attached to every ORC release for macOS, Windows and Linux.

## Ask the user, do not guess

- Addresses, ports, passwords of their devices: they go in settings fields the user fills in.
- What a DAW sends: the DAW Bridge carries tracks, faders, pan, keys, meters, the focused plug-in's parameters,
  sends and transport. Anything else (markers, regions, plug-in parameters to set) needs a script on the DAW's side
  that talks `ext` lines; it is the user's or yours to write, in that DAW's own scripting.
- Anything about a surface the guide does not describe.

Publishing to ORC's index: `extensions/extensions.md`, section 14.
