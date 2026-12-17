# Writing extensions for ORC

**Preview for ORC 2.0.** Extensions come with ORC 2.0, which is not out yet. Until then, build ORC from source
with extensions switched on (section 2); names and calls in here can still change. Nothing in this guide works in
ORC 1.x.

Every call in short, with its limits: [extensions-api.md](extensions-api.md). ORC's DAW Bridge, for programs that
talk to ORC as a DAW: [daw-bridge-protocol.md](daw-bridge-protocol.md).

---

## 1. What an extension is

ORC drives SSL control surfaces: the UF8, the UF1 and the UC1. An extension decides what one of these surfaces shows
and what its faders, encoders and keys do, for something ORC does not know by itself: a lighting system, a camera,
a mic stand, another program.

An extension has up to two parts:

- **The ORC part.** Always there. A script in [Luau](https://luau.org) that runs inside ORC. It draws on the
  surfaces, reacts to the controls, offers actions for key assignments, describes its settings page and talks to
  devices on the network. The same files run on macOS and Windows.
- **The app part.** Only when the other program demands it, for example a script that has to run inside REAPER or
  DaVinci Resolve because that is the only place the program lets you in. It talks to the ORC part through a local
  connection (section 11). ORC copies it into the other program's folder after asking the user.

Programs that speak Mackie Control or HUI need no extension: ORC's DAW Bridge offers virtual MIDI ports for them.

Philips Hue, DynaMount and OBS are extensions too. ORC installs them on first start, and they update through the
index like any other. Their source (`extension/orc/extensions/`) shows the calls below at work, but they also use
two tables only ORC's own packages get (`orc.modes`, `orc.bank`) and may write addresses a third-party extension
cannot. For an extension of your own, start from the example in `extension/orc/examples/ch.stoersender.example`,
or, for one that works with a DAW, `extension/orc/examples/ch.stoersender.stickypot`.

---

## 2. What you need

- ORC 2.0 or later. Until it is out, ORC built from source (below).
- A UF8, UF1 or UC1, or `ext_sim`, which runs an extension against a simulated surface (section 13).
- A text editor. Luau is Lua 5.1 with additions (types, `continue`, compound assignment). If you know Lua from
  REAPER's ReaScript (Lua 5.4), most of it carries over; integer division, `goto` and some `utf8` and `string`
  details differ.

### Building ORC with extensions

ORC's source is in this repository, under `extension/`. On macOS (Homebrew `libusb`, `hidapi`, `cmake`,
`pkg-config`):

```bash
cmake -S extension -B extension/build -DORC_EXTENSIONS=ON
cmake --build extension/build --target orc ext_sim orcext -j
```

ORC is then `extension/build/ORC.app`, with Hue, DynaMount and OBS inside. Add `-DORC_DAW_BRIDGE=ON` for the DAW
Bridge as well. On Windows, configure with `-DORC_WINDOWS=ON -DORC_EXTENSIONS=ON` and the `LIBUSB_ROOT` and
`HIDAPI_ROOT` of the libusb and hidapi releases (see `.github/workflows/orc-windows.yml`), and build the target
`orc_windows_all`.

Quit an installed ORC before starting this one: only one program at a time can use the surfaces.

---

## 3. A package

```
hue-example/
  extension.json      the manifest (section 4)
  main.luau           the entry point named in the manifest
  lib/bridge.luau     more code, loaded with require("lib/bridge")
  LICENSE             an OSI licence, required for the official index
  companion/          the app part, if there is one (section 11)
```

Pack it with `orcext pack <folder> <id>-<version>.orcext`. It leaves out `data/` and every file or folder whose
name starts with a dot, checks the manifest, and prints the sha256. The same files always give the same file, so
the sha256 does not change when you pack again. `orcext check <file> --json` reads a package the way ORC does
and prints what the index entry needs. Two checks are ORC's alone: whether this ORC is as new as `minOrc`, and
whether the program a `companion` names is on ORC's list.

ORC refuses a package with:

- a path outside the folder, longer than 256 characters, or with characters other than letters, digits, `.`, `_`
  and `-`
- a file or folder whose name starts with a dot, anything under `data/`, a link
- the same name twice in different case
- more than 512 files, a file over 16 MB, more than 64 MB in all
- encryption, zip64, or compression other than stored and deflate
- no `extension.json`, or without the `main` file or a companion file the manifest names

`.DS_Store` files and a `__MACOSX/` folder are skipped.

A double-click on an `.orcext` file, dragging it onto ORC's settings window, or Extensions › Installed › Choose…
shows its permissions. **Install and restart** installs it: ORC restarts and opens the extension's page. Updates,
removing and switching off restart ORC the same way.

`require` loads files from the extension's own folder only.

---

## 4. The manifest

`extension.json`:

```json
{
  "id": "com.example.studiolights",
  "name": "Studio Lights",
  "version": "1.2.0",
  "api": 1,
  "minOrc": "2.0.0",
  "author": "Jane Doe",
  "license": "MIT",
  "repo": "https://github.com/janedoe/orc-studiolights",
  "main": "main.luau",
  "surfaces": ["uf8"],
  "permissions": {
    "net": [ { "host": "user:controllerAddress", "ports": [80] } ],
    "files": false,
    "peer": false
  },
  "secrets": ["apiKey"]
}
```

| Field | Meaning |
|---|---|
| `id` | Required. Reverse domain name, lower case, unique. It never changes, or ORC treats it as another extension. The installed folder has this name. |
| `name` | Required, at most 64 characters. |
| `version` | Required, `x.y.z` in digits (`1.2.0-beta` is refused). A new release needs a higher number. |
| `api` | Required. The version of ORC's extension API the code is written for. ORC refuses an `api` it does not know. |
| `minOrc` | Required, `x.y.z`. The oldest ORC the extension runs on. |
| `main` | Required. The entry file, a `.luau` inside the package. |
| `author`, `license`, `repo` | Optional. The official index needs `license` (an OSI licence) and `repo`. |
| `surfaces` | Any of `uf8`, `uf1`, `uc1`. An extension without surfaces can still offer actions. |
| `permissions` | Section 5, with the app part (`companion`) in section 11. |
| `secrets` | ORC reads it and does nothing with it yet. `orc.store` never goes into an exported profile, and neither do `address` and `secret` fields of the settings page. |

---

## 5. Permissions

An extension can reach the network, files and other programs only through ORC, and ORC checks every call against
the manifest. A call whose host or port is not covered raises an error at once, and the extension's log says
which permission was missing. Where a host name leads is known only once it resolves: an address the permissions
do not allow ends the request there, and the answer comes as `res.error` or `onClose(why)`.

**`net`**: a list of hosts and ports.

| `host` | Allows |
|---|---|
| `"api.example.com"` | that name, on the listed ports, as long as it resolves to an address outside the local network |
| `"lan"` | any address in the local network (10.x, 172.16-31.x, 192.168.x, 169.254.x, 100.64-127.x as used by Tailscale, IPv6 fc00::/7 and fe80::/10), on the listed ports. Not this computer (127.x, ::1) |
| `"user:<field>"` | the address the user typed into the settings field `<field>`, on the listed ports |
| `"user:<list>.<field>"` | any address the user typed into that column of a list (section 9), for a row per device |

A port can also be the one the user enters: `"ports": [ "user:port" ]` names a number field. One such entry per
rule, next to fixed ports or alone.

A named host that resolves into the local network or to this computer is refused: reaching those needs `lan` or
`user:<field>`. Only `user:<field>` reaches this computer, when the user types `127.0.0.1` or `localhost` there.
Broadcast and multicast addresses are never reached.

Prefer `user:<field>` over `lan`. It lets the extension reach exactly the device the user named. Only the user can
change such a field. Your script can read it and can **propose** a value (for example a bridge it discovered), which
the settings page shows for the user to accept.

**`files`**: `true` gives read and write access to the extension's own data folder. There is no access to any
other folder.

**`peer`**: `true` lets the extension's app part connect to ORC (section 11).

ORC shows the permissions in words before installing, and on the extension's page with a button **Allow**.
Before installing, your script has not run yet, so the words say where an address comes from ("the
address you enter on its page"); on the extension's page they name the field by its label. An
extension that asks for `net`, `files`, `peer` or brings an app part loads (its face, actions and page are there),
but `orc.on("start")` runs only once the user has allowed it; until then every network and file call raises an
error. ORC remembers the yes for exactly these permissions. Installing or updating through ORC counts as the yes
(the button says so when an update asks for more). An extension copied into the folder by hand with other
permissions than the ones allowed, fewer included, waits for a new **Allow**.

There is no permission to start programs, send keystrokes to other programs, or use a microphone or camera.

---

## 6. How your code runs

- Each extension gets its own Luau state and its own thread. Your callbacks are called one after the other on that
  thread; two of them never run at the same time.
- **Never block.** Every network call is asynchronous and returns at once; the answer comes in a callback.
- **Start talking in `orc.on("start")`.** Network and file calls do not work in the main chunk, and `start` comes
  only after the user allowed your permissions (section 5).
- **Limits:** the main chunk may run for 500 ms, one callback for 50 ms, one extension may use 64 MB. More in the
  [API reference](extensions-api.md#limits). An extension over a limit is stopped,
  the surface falls back to whatever LAYER 1 shows, and ORC shows the reason in the menu bar and on the extension's page. ORC does
  not restart it on its own; the user switches it on again.
- An uncaught error stops the extension the same way.
- Available standard libraries: `math`, `string`, `table`, `utf8`, `coroutine`, `bit32`, `buffer`, and from `os`
  only `clock`, `date`, `difftime` and `time`. No `io`, no `debug`, no `loadstring`. `print` writes to the log.
- Globals of the libraries and of `orc` cannot be changed. Your own globals live in your extension only.

```lua
orc.on("start", function()
    orc.log("started, version " .. orc.extension.version)
end)

orc.on("stop", function()
    -- the user switched the extension off, or ORC quits
end)

orc.timer.every(1000, function()
    -- once a second
end)
```

When REAPER with Rea-Sixty takes the surfaces over, your extension keeps running (timers, network) and gets
`orc.on("surfacesLost")`; nothing it draws reaches the hardware until `orc.on("surfacesBack")`.

---

## 7. Drawing on a surface

ORC owns the hardware loop. Your script describes what the surface should show; ORC draws the latest description
on its next pass. A slow script never stalls the faders, it only shows older values.

### UF8

```lua
local face = orc.uf8.face {
    name = "Studio Lights",          -- shown on the strips while the face is up (12 characters)
    onFader   = function(strip, pos) setLevel(strip, pos) end,     -- pos 0..1, fader under the hand
    onTouch   = function(strip, down) end,
    onVpot    = function(pot, steps) nudgeColour(pot, steps) end,  -- steps: +n clockwise, -n counter-clockwise
    onSoftKey = function(key, down) end,                           -- the eight keys above the strips
    onKey     = function(strip, which, down) end,                  -- "solo", "cut", "sel", or "push" (the V-Pot)
    onChannel = function(steps) end,                               -- the CHANNEL encoder
    onButton  = function(name, down) end,                          -- every other key, by name (below)
    onLeave   = function() end,                                    -- the user switched to another face
}

face:show {
    strips = {
        [1] = { name = "Key", value = "80%", readout = "80%", colour = "FFC040",
                fader = 0.8, ring = 0.8, meter = 0.5, solo = false, cut = false, sel = true },
        -- strips 1 to 8; a strip left out stays dark
    },
    softKeys = { [1] = { label = "All off", lamp = "bright", colour = "FFFFFF" } },
    keys = { flip = "bright", sendPlugin1 = { lamp = "dim", colour = "FF8000" } },
}
```

- **Strips, keys and pots count from 1**, left to right.
- **Only while loading:** `orc.uf8.face` works only in your main chunk, once per extension. The
  manifest's `surfaces` must list `"uf8"`.
- **`show` replaces everything** the face showed before. Call it whenever something changed; ORC draws the latest
  one on its next pass and drops the ones in between.
- **A strip:** `name` (top line), `value` (the line under it, up to 19 characters), `readout` (the fader's
  readout, 6 characters) and `unit` (the 2 characters after it, "dB", "Hz"; without a unit the readout may have 8),
  `type` (the short word over the name, "LAMP", 12 characters; without it your face's name), `number`
  (the strip's number, "3", 3 characters), `colour` (the colour bar, and SEL's colour), `fader` and `ring` (0 to 1;
  left out, the motor stays and the ring is dark), `ringStyle` (`"uni"` fills from the left, the default; `"bi"`
  from the centre, `ring = 0.5` is the centre), `meter` (0 to 1, both halves) or `meterL` and `meterR`, `grComp`
  and `grGate` (the two gain-reduction rows, the reduction in dB from 0 to 20; 0 leaves a row dark), `solo`,
  `cut`, `sel` (lit or not; a strip key that is off glows dim, as on every UF8), and `selColour`, `soloColour`,
  `cutColour` (without them SEL takes `colour`, SOLO and CUT their usual yellow and red).
- **A soft key:** `label`, `lamp` (`"off"`, `"dim"`, `"bright"`, also `0`, `1`, `2` or `false`, `true`),
  `colour`.
- **Keys** take a lamp the same way, or `{ lamp, colour }`, CHANNEL, PAGE, BANK and V-POT 1 to 5 included.
- **SOLO, CUT, SEL and the V-Pot push** come to `onKey` pressed (`down` true) and let go (`down` false). Act on
  one of the two, or a toggle switches twice.
- **Everything is yours while your face shows**, also the CHANNEL encoder and every key, except LAYER 1 to 3,
  360, and a key the user put a "Show …" action on (that is the way back). Keys by name, for `onButton` and
  `keys`: `flip`, `plugin`, `pan`, `fine`, `pageLeft`, `pageRight`, `bankLeft`, `bankRight`, `up`, `down`,
  `left`, `right`, `centre`, `vpotBank`, `bank1` to `bank5`, `sendPlugin1` to `sendPlugin8`, `autoOff`,
  `autoRead`, `autoWrite`, `autoTrim`, `autoLatch`, `autoTouch`, `quick1` to `quick3`, `nav`, `nudge`, `focus`,
  `norm`, `rec`, `auto`, `channel`, `channelPush`, `foot1`, `foot2`. A key you leave out of `keys` is dark; QUICK,
  NAV/NUDGE/FOCUS and NORM/REC/AUTO then show what the user bound there.
- **Text widths:** UF8 and UF1 show 8 characters per field (the UF8 value line 19), the UC1 12 (its readout
  lines 32). Longer text is cut. Characters outside Latin-1 cannot be shown.
- **Motor faders:** while a fader is touched, ORC ignores the `fader` value you send for that strip, so the motor
  never fights the hand. After release ORC moves it to your latest value.
- **Busy script:** while your script is still in a callback, fader moves and V-Pot turns wait and are folded
  together: `onFader` gets the latest position, `onVpot` the sum of the steps.
- **Colours:** `"RRGGBB"`. ORC maps them to the closest colour the surface can show.
- **LAYER keys:** the user picks what LAYER 1 to 3 and SHIFT + LAYER 1 to 3 call up on the UF8 (ORC › Surfaces):
  TotalMix or a DAW, the next DAW slot, or any extension with a UF8 face. Out of the box LAYER 1 is TotalMix or a
  DAW, LAYER 2 Hue, LAYER 3 DynaMount, SHIFT + LAYER 1 the next DAW slot. Any face can also be called up with
  the action `Show <name>`, which ORC adds for every extension with a face and the user puts on a soft key or any
  other free key. It shows the face on the surface the key is on, or on every surface the extension has a face on if
  there is none on that one. An extension with faces on more than one surface also gets `Show <name> on all
  surfaces`. Pressed again, or with LAYER 1 to 3, the surface goes back.
- **When your extension stops** (an error, a limit), the surface goes back to what LAYER 1 shows.

### UF1

```lua
local face = orc.uf1.face {
    name = "Studio Lights",
    onFader    = function(pos) end,             -- 0..1, under the hand
    onTouch    = function(down) end,
    onVpot     = function(pot, steps) end,      -- the four pots over the screen, 1 to 4
    onFaderPot = function(steps) end,           -- the pot above the fader
    onJog      = function(steps) end,
    onChannel  = function(steps) end,           -- the channel encoder
    onSoftKey  = function(key, down) end,       -- the four keys under the screen, 1 to 4
    onButton   = function(name, down) end,      -- every other key, by name (below)
    onLeave    = function() end,
}

face:show {
    strip = { name = "Key", value = "Bri 80%", readout = "80%", number = 3, info = "Living room",
              softKey = "ON", colour = "FFC040", fader = 0.8, ring = 0.5, meter = 0.3,
              solo = false, cut = false, sel = true },
    pots = { { name = "Hue", value = "120", ring = 0.3, colour = "00FF00" } },     -- 1 to 4
    softKeys = { { label = "Warm", lamp = "bright" } },                             -- 1 to 4
    title = "Lights", subtitle = "1/2", time = "80",
    keys = { flip = "bright", play = { lamp = "dim", colour = "00FF00" } },
}
```

- **The left half is one channel:** `strip` fills the small display (`name` 8 characters, `readout` 6, `unit`
  `"dB"` or left out, `value`, `number`, `info` the text in its colour bar, 12), the soft key over the channel
  (`softKey`), the fader, the bar of the pot above the fader (`ring`; `ringStyle = "bi"` marks its centre), the
  meter (`meter`, or `meterL` and `meterR`), the two gain-reduction rows (`grComp`, `grGate`, dB from 0 to 20),
  SOLO, CUT and SEL (`selColour`, white without it).
- **The right half:** four pots with `name` (8 characters), `value` (about 14) and `ring`; a pot without `ring`
  shows as empty. The colour bar over each pot takes its `colour`. On the EQ screen a pot's `ringStyle = "bi"`
  fills its bar from the centre.
- **`screen`:** `"overview"` (the default), `"eq"` or `"meter"`. The EQ screen draws the graph from `eq`, and the
  pots show name and value on one line:

```lua
face:show {
    screen = "eq",
    eq = { on = true, bands = {                                   -- up to 16, summed in order
        { type = "highPass", freq = 80, order = 4 },              -- order: n x 6 dB/oct
        { type = "lowShelf", freq = 200, gain = -3, q = 0.7 },
        { type = "bell", freq = 2500, gain = 4.5, q = 1.4 },
        { type = "highShelf", freq = 8000, gain = 2, shape = "rbj" },
    } },
}
```

  `type` is `bell`, `lowShelf`, `highShelf`, `highPass` or `lowPass`; `freq` in Hz, `gain` in dB, `q`. `shape`
  `"ssl"` (the default) draws shelves and filters as SSL's channel strips do, `"rbj"` with Q, as TotalMix does.
  `on = false` draws a flat line: the EQ is out. A high-pass at 9 Hz or below and a low-pass at 19 kHz or above
  draw nothing.
- **The meter screens** (`screen = "meter"`) are the four of SSL's Meter plug-in, drawn by the same code as in
  Rea-Sixty: `view` is `"overview"` (the default), `"analogue"`, `"rta"` or `"loudness"`. You hand in what you
  measured; ORC adds no ballistics and no peak hold of its own. A pair is a number for both sides or
  `{ l = , r = }`. The pots and soft keys stay yours and show name and value on one line; the time field is not
  shown here.

```lua
face:show {
    screen = "meter",
    meter = {
        view = "overview",
        readouts = { "-1.0", "-3.2", "-4.0", "-9.0", "-12.5", "-13.0" },  -- peak hold, L, R, RMS hold, L, R
        rms = { l = -12.5, r = -13 }, peak = -3.2, hold = -1,             -- dBFS
        scale = "nonLinear",          -- nonLinear2x, linear, linear2x, k20, k14, k12
        over = { l = true }, latch = { l = true },                        -- the overload lamps
        balance = 0.1, correlation = 0.8,                                 -- -1 to 1
        gonio = { { 0, 0.5 }, { 0.1, 0.4, 0.6 } },                        -- dots { x, y, brightness }
    },
}
```

  - **`overview`:** the bars `rms`, `peak` and `hold` in dBFS on the `scale` of SSL's Digital Type, the overload
    lamps (`over` flashes, `latch` stays), `balance` and `correlation` on their two strips, and the goniometer from
    `gonio`: up to 4096 dots, `x` to the right and `y` up, inside the diamond `|x| + |y| <= 1`, brightness 0 to 1
    (1 if left out). The screen keeps no trail; fade the dots yourself.
  - **`analogue`:** `needle` and `maxNeedle` in VU (-20 to +3), or with `ppm = true` in PPM marks (1 to 7), the
    overload lamps, `readouts` (L, L hold, R, R hold and two more).
  - **`rta`:** `bands` and `bandHolds`, 31 values each in dBFS from 20 Hz to 20 kHz, on the scale `top` (0) to
    `bottom` (-120); `band` in Hz marks the nearest band. `readouts` as on `overview`.
  - **`loudness`:** `loudness`, four readouts `{ value, unit, caption }` (6, 4 and 14 characters), the plot from
    `history` (LUFS, oldest first, up to 313 values, one per column, the newest at the right edge) around
    `target` (-23) with `range` 1, 2 or 3 (-18 to +9, -36 to +18, -54 to +27 LU), the scale in LU with
    `relative = true`, and the two bars `momentary` and `shortTerm` in LUFS.
- **The large screen** shows `title`, `subtitle` and `subtitle2` at the top in capitals (cut at 25 characters),
  `page` in the page counter ("2/3"), `fine` in the FINE cell (3 characters), `time` in the
  segment field (10 characters; segments cannot draw every letter: K and X look like H, V and W like U, M is
  an open box).
- **Everything is yours**, the jog too, except 360 and a key the user put a "Show …" action on. Keys by name:
  `solo`, `cut`, `sel`, `channelSoftKey`, `push1` to `push4`, `faderPotPush`, `channelPush`, `mode`, `bankLeft`,
  `bankRight`, `five8`, `arrowLeft`, `arrowRight`, `scrub`, `up`, `down`, `left`, `right`, `centre`, `tLeft`,
  `tRight`, `t1`, `t2`, `cycle`, `click`, `shift`, `flip`, `master`, `rwd`, `ffw`, `stop`, `play`, `rec`, `foot1`,
  `foot2`. Lamps for the keys that have one; SOLO, CUT and SEL light from `strip`.

### UC1

```lua
local face = orc.uc1.face {
    name = "Studio Lights",
    onKnob   = function(name, steps) end,   -- every pot and both encoders, by name (below)
    onButton = function(name, down) end,    -- every key but 360 and PRESETS, by name (below)
    onLeave  = function() end,
}

face:show {
    title = "Lamp 2", left = "Lamp 1", right = "Lamp 3",   -- the three names, 12 characters each
    info = "Living room", colour = "FFC040", number = 2,  -- the colour bar, its text, the segment number
    readout = "Bri 80%", busReadout = "",                 -- the two readout lines (32); empty clears one
    knobs = { level = 0.8, hfGain = { value = 0.5, dim = true } },   -- rings, 0 to 1; a pot left out is dark
    keys = { solo = "bright", eqIn = "dim" },
    meters = { inL = 0.5, inR = 0.5, outL = 0.7, outR = 0.7 },   -- 0 to 1, 1 is 0 dB
    grBus = 4, grComp = 6, grGate = 0,                     -- gain reduction in dB, 0 to 20
    busBypass = false,
}
```

- **Rings:** a number from 0 to 1, or `{ value, dim = true }` for a ring dimmed as on a bypassed section.
- **Gain reduction:** `grBus` moves the bus compressor's needle, `grComp` and `grGate` light the channel strip's
  two LED ladders, each in dB from 0 to 20 (0 = at rest). They go back to rest when another face takes the UC1.
- **`busBypass`:** `true` or `false`. When it changes, the needle swings as on the hardware's own bypass; the
  first value you send does not swing it.
- **`screen`:** `"main"` (the default), `"params"` or `"list"`. Keys, rings and meters stay yours on every screen.
  - `"params"`, a parameter list as SSL's EXT FUNCS: `header` over the three names (`left`, `title` as the one
    in the middle, `right`), `value` (8 characters) and `unit` beside it, `arc` (0 to 1) the yellow arc around
    the value, `active = true` the middle name in green while it is being adjusted.
  - `"list"`, a list as SSL's PRESETS: `header`, `rows` (five entries of 14 characters, the third is the chosen
    one; scroll by sending the next five) and `subheader`.

- Pots: `lowPass`, `highPass`, `hfGain`, `hfFreq`, `hmfGain`, `hmfFreq`, `hmfQ`, `lmfGain`, `lmfFreq`, `lmfQ`,
  `lfFreq`, `lfGain`, `inputTrim`, `level`, `gateRelease`, `gateHold`, `gateThreshold`, `gateRange`,
  `compRelease`, `compThreshold`, `compRatio`, `bcRatio`, `bcScHpf`, `bcAttack`, `bcRelease`, `bcThreshold`,
  `bcMakeup`, `bcMix`, and the encoders `channel` and `bcEncoder` (they count clicks and have no ring).
- Keys: `hfBell`, `eqType`, `eqIn`, `lfBell`, `busCompIn`, `bcEncoderPush`, `back`, `confirm`, `routing`,
  `magnifier`, `fastAttComp`, `peak`, `dynIn`, `expand`, `fastAttGate`, `polarity`, `scListen`, `soloClear`,
  `solo`, `cut`, `channelIn`, `fine`. 360 opens ORC's settings and PRESETS TotalMix' snapshots and layouts, also
  while your face shows; your face comes back when that menu closes.

### An overlay on the UF8

A face takes the whole surface. An overlay takes a few cells and leaves the rest to what is showing: TotalMix,
the DAW, or another face. A pot that keeps a plug-in parameter on one strip while the DAW has the other seven
is an overlay.

```lua
local overlay = orc.uf8.overlay {
    under = { "daw" },                                   -- "totalmix", "daw", "faces"; default the first two
    onVpot = function(pot, steps) nudgePinned(pot, steps) end,
    onKey  = function(strip, which, down) if down and which == "push" then resetPinned(strip) end end,
}

overlay:show {
    strips = { [3] = { ring = 0.62, value = "1176 In" } },   -- strip 3's pot is the overlay's
    softKeys = { [8] = { label = "Pin", lamp = "bright" } },
}
```

- **The cells:** per strip, the name (`name`, `type`, `number`, `colour`), the pot (`ring`, `ringStyle`,
  `value`; its turn and its push), the fader (`fader`, `readout`, `unit`; touch and move), SOLO (`solo`,
  `soloColour`), CUT, SEL, and the meter (`meter`, `meterL`, `meterR`, `grComp`, `grGate`). Then each soft key,
  each key in `keys`, and the CHANNEL encoder with `channel = true`.
- **A cell is the overlay's when its show names one of its fields**, even as `false`. Its picture and its input go
  to the overlay; what is under it neither shows there nor hears it. Leave the field out of the next `show` and the
  cell goes back.
- **Two overlays that want the same cell:** the one higher in the user's list keeps it (Extensions, Installed,
  Overlays). Without a list, the one whose id comes first in alphabetical order.
- **LAYER 1 to 3, 360** and a key the user put a "Show …" action on stay ORC's.
- `onLeave` comes when the overlay stops sitting on the surface, because what is under it changed to something
  not in `under`.

### An overlay on the UF1

The same on the UF1, `orc.uf1.overlay{ under, ... }` with the UF1 face's callbacks, and `overlay:show` with the
UF1 face's fields:

- **The channel's cells:** the name (`name`, `number`, `info`, `colour`), the fader (`fader`, `readout`, `unit`),
  the pot above the fader (`ring`, `ringStyle`, `value`; its turn and push), the soft key over the channel
  (`softKey`), SOLO, CUT, SEL (`sel`, `selColour`), the meter (`meter`, `meterL`, `meterR`, `grComp`, `grGate`).
- **The rest:** each of the four pots you put in `pots` (name, value, ring, colour; its turn and push), each soft
  key, each key in `keys`, each of `title`, `subtitle`, `subtitle2`, `page` and `fine`, `time`, and `jog = true`,
  `channel = true` for the jog wheel and the channel encoder.
- An overlay does not change the large screen's layer: `screen`, `eq` and `meter` are a face's.

### An overlay on the UC1

`orc.uc1.overlay{ under, onKnob, onButton, onLeave }` and `overlay:show` with the UC1 face's fields for the pots
(`knobs`, a ring and its turns each), the keys (`keys`, lamp and presses each), `meters`, `grBus`, `grComp` and
`grGate`. The centre display stays with what is under the overlay: a script that wants it shows a face. While
PRESETS is open, no overlay sits on the UC1.

### Calling a face up

On every surface the action `Show <name>` calls your face up, and ORC's menu (the menu bar on the Mac, the
taskbar on Windows) has one submenu per surface with TotalMix and every extension that has a face there.

---

## 8. Actions

An action is something a user can put on any key in ORC's key assignment.

```lua
orc.actions.add {
    id = "all_off",                      -- a-z, 0-9, _; ORC knows it as "ext:com.example.studiolights:all_off"
    name = "Studio lights off",          -- in the key assignment, after your extension's name
    label = "All off",                   -- on a key that shows text, at most 12 characters (default: the name)
    kind = "press",                      -- or "toggle"
    run = function() allOff() end,
    state = nil,                         -- for "toggle": a function returning true or false, drives the key's lamp
}
```

- **Only while loading:** `orc.actions.add` works in your main chunk. ORC adds the actions to its key assignment
  before it starts the surfaces.
- A toggle without `state` lights its key itself, switching on every press.
- ORC asks `state` after every round of callbacks and timers; keep it short.
- Actions keep their id across versions; a renamed id loses every key it was assigned to.

---

ORC's own actions are there for a script too: `orc.run("sleep_now")` runs one by its name as a key would, and
`orc.run("mod_shift", true)` then `false` holds one down and lets it go.

## 9. The settings page

Your extension gets a page in ORC's settings, in the group Extensions. You describe its fields, and ORC draws them.
There is no way to put your own HTML there: the same window edits passwords and PINs of other parts of ORC.

```lua
orc.settings.schema {
    { type = "note",    label = "Talks to the light controller in your studio." },
    { type = "address", key = "controllerAddress", label = "Controller", hint = "IP address of the light controller" },
    { type = "secret",  key = "apiKey",            label = "API key" },
    { type = "toggle",  key = "fadeIn",            label = "Fade in", default = true },
    { type = "choice",  key = "rate",              label = "Rate", options = { "slow", "fast" }, default = "slow" },
    { type = "number",  key = "steps",             label = "Steps", min = 1, max = 64, default = 8 },
    { type = "text",    key = "room",              label = "Room" },
    { type = "button",  key = "pair",              label = "Pair", run = function() pair() end },
    { type = "status",  key = "link",              label = "Link" },   -- orc.settings.status("link", "Connected")
    { type = "colour",  key = "tint",              label = "Colour", default = 0 },  -- a position in ORC's palette
    { type = "list", key = "lamps", label = "Lamps", rows = 8, fields = {   -- a table, one row per device
        { type = "toggle",  key = "on",     label = "On" },
        { type = "address", key = "ip",     label = "IP address" },
        { type = "choice",  key = "target", label = "Target", options = {} },   -- filled in by the script
        { type = "button",  key = "test",   label = "Test", run = function(row) blink(row) end },
        { type = "status",  key = "state",  label = "State" },
    } },
}

local address = orc.settings.get("controllerAddress")   -- what the user set, else the default, else nil

orc.on("settings", function(key, value)
    -- the user changed `key` to `value`
end)

orc.settings.propose("controllerAddress", "192.168.1.40")   -- the page offers it, the user takes it or not

local rows = orc.settings.get("lamps")               -- { [1] = { on = true, ip = "192.168.1.50", ... }, ... }
local ip = orc.settings.get("lamps.2.ip")            -- one cell: "<list>.<row>.<field>", rows from 1
orc.settings.status("lamps.2.state", "online")
orc.settings.options("lamps.target", { { value = "L1", label = "Desk" }, "Wall" })   -- a whole column
orc.settings.set("room", "Live room")                -- a value without an address or a secret
local swatches = orc.palette()                       -- { 0xRRGGBB, ... }; a colour field stores the position, from 0
```

- **Only while loading:** `orc.settings.schema` works in your main chunk, once.
- **The values are the user's.** Your script reads them with `orc.settings.get`. It can write a plain value with
  `orc.settings.set` (a name it stored from the surface), but never an address or a secret: those it can only
  propose, and the page shows a button to take it. They are kept apart from `orc.store`.
- **A choice** takes texts or `{ value, label }` (stored is the value, shown the label). `orc.settings.options`
  replaces the entries from the script, for a list's column under `"<list>.<field>"`; the user can then pick only
  from them. An empty `options = {}` in the schema waits for the script.
- **A list** has 1 to 32 rows and up to 12 fields per row, each of them any type but `secret`, `note` or `list`. A
  button in a row gets the row number. The `settings` event names the cell (`"lamps.2.ip"`).
- `address` fields are the ones `user:<field>` permissions point to: a host name or an IP address.
- A `secret` field's value never comes back to the page and never goes into an exported profile.
- A user who empties a number, text, address or secret field sets it back to its default.
- `orc.settings.set(key, nil)` sets a field back to its default, `orc.settings.propose(key, nil)` takes a
  proposal back, `orc.settings.options(key, nil)` goes back to the schema's options.
- A number field keeps to `min` and `max` when `max` is greater than `min`.

---

## 10. Storage and the network

```lua
orc.store.set("lastScene", "Warm")
local s = orc.store.get("lastScene")      -- nil if never set
```

### HTTP

```lua
orc.http.request({
    method = "PUT",                       -- GET when left out
    url = "http://" .. orc.settings.get("controllerAddress") .. "/api/level",
    headers = { ["Content-Type"] = "application/json" },
    body = orc.json.encode({ level = 0.8 }),
    timeout = 5000,                       -- ms, 10000 when left out, at most 60000
    untrustedCert = false,                -- https only: true accepts a self-signed certificate (Hue bridges need it)
}, function(res)
    if res.ok then orc.log("set") else orc.log("failed: " .. res.error) end
end)
```

`res.ok` is true for a status from 200 to 299. `res.status` is the status (0 when no answer came), `res.headers`
the answer's headers with lower-case names, `res.body` the body, `res.error` why it was not ok ("HTTP 404" for an
answer with another status). An answer may be 4 MB at most.

- **Redirects are not followed.** A 3xx comes back as the answer; `res.headers.location` says where to, and a new
  request there is checked against your permissions like any other.
- ORC sets `Host`, `Content-Length`, `Connection` and `Transfer-Encoding` itself; you cannot.
- For `https`, macOS or Windows open the connection. ORC checks the name before and the address the system
  connected to afterwards, and withholds an answer from an address your permissions do not allow. A request can
  still have gone out by then; that is why every new extension is read before it enters the index.

### TCP, UDP, WebSocket

```lua
local conn
conn = orc.tcp.connect{
    host = orc.settings.get("controllerAddress"), port = 5000, timeout = 3000,
    onOpen  = function() conn:send("hello\n") end,
    onData  = function(bytes) orc.log("got " .. #bytes .. " bytes") end,
    onClose = function(why) orc.log("closed: " .. why) end,
}

local sock = orc.udp.open{
    onMessage = function(data, host, port) end,   -- only from an address and port you sent to
    onError   = function(why) end,                -- a send that was refused or failed
}
sock:send(orc.settings.get("controllerAddress"), 7001, orc.osc.encode("/1/volume1", "f", 0.5))

local ws
ws = orc.ws.connect{
    url = "ws://" .. orc.settings.get("obsHost") .. ":4455",
    onOpen    = function() ws:send(orc.json.encode({ op = 1 })) end,
    onMessage = function(text) end,
    onClose   = function(code, reason) end,
}
```

- `send` returns false when the connection is closed or too much is waiting to go out; `close()` ends it and
  `onClose` follows.
- A UDP socket hears only answers from an address and port it sent to, like a home router lets answers in.
  `port` in `orc.udp.open{ port = 9001 }` asks for a fixed local port.
- At most 16 requests, connections and sockets per extension at a time.
- `ws://` only; there is no `wss://`, no TLS over TCP, no server-sent events and no listening for connections yet.

### OSC, hashes

```lua
local packet = orc.osc.encode("/1/volume1", "fi", 0.5, 3)    -- types i f s b T F N h d
for _, m in ipairs(orc.osc.decode(packet)) do                -- bundles are opened
    orc.log(m.address, m.types, m.args[1])                   -- m.args.n is the count
end
local h = orc.sha256("text")                  -- hex; orc.sha256("text", true) gives the raw bytes
local mac = orc.hmac("key", "message")        -- HMAC-SHA-256, hex; true as third argument for raw
```

### Files

`orc.files.read(path)`, `orc.files.write(path, data)`, `orc.files.list()` and `orc.files.remove(path)` work in
your extension's own folder and need `"files": true`. Paths are relative, with `/` between folders and only
letters, digits, `.`, `_` and `-`. A file may be 4 MB, the folder 64 MB in all. `read` gives nil for a file that is not
there.

Each network call needs its host and port in `net`, each file call `files`. A call that is not covered raises an
error naming what is missing, and your log says it too. `orc.osc.decode` returns `nil` and the reason for a
packet it cannot read; `orc.files.remove` returns whether a file went.

---

## 11. Talking to another program

When the other program only lets code in from the inside, the extension brings an app part.

```json
"permissions": {
  "peer": true,
  "companion": { "app": "<program>", "files": [ "companion/part.py" ] }
}
```

- `app` names a program on ORC's list of programs it copies into. **The list is empty for now:** ORC refuses every
  package with a `companion` until a program is on it. A program is added when an extension needs it and its
  folder is known for Mac and Windows; ask in the index repository. REAPER is not on the list.
- ORC copies the files into that program's folder only when the user says so, and replaces a file of the same name
  only when asked again. The files must be in the package. The permissions shown before installing say that the
  extension brings a part for that program.
- The app part connects to ORC on `127.0.0.1`, port 49910 by default (the user can change it), and sends one line
  of JSON per message. The first line is `{"ev":"hello","proto":1,"ext":"<your id>","ver":"<app part version>"}`;
  ORC answers `{"ev":"hello","proto":1,"ext":"<your id>"}`, or with an `error` line and closes when your extension
  is not running or not allowed. ORC passes `ver` to your script, so it can tell an app part that is older than
  the extension. After that, every line it sends reaches `orc.peer.on("message", fn)` in your script as the decoded
  value (a line that is not JSON is logged and dropped), and every `orc.peer.send(tbl)` reaches the app part.
  `orc.peer.on("connect", function(ver) end)` and `orc.peer.on("disconnect", fn)` tell when it comes and goes,
  `orc.peer.connected()` whether it is there now. `orc.peer.send` returns false while no app part is connected.
- One app part per extension: a second one that connects replaces the first. ORC accepts it only while your
  extension runs and the user has allowed its permissions. `orc.peer.send` takes 60 KB per line and returns
  false while 1 MB waits to go out; a line from the app part may be 64 KB, a longer one ends the connection.
- `orc.peer.on` and `orc.peer.send` raise an error without the `peer` permission.
- **Treat what arrives over the peer connection as untrusted input.** Any program on the computer can open that
  port and claim your id.
- ORC cannot check or limit what the app part does inside the other program. The marketplace says so on every
  extension that has one.

---

### The DAW connected to ORC

With `"daw": true` in `permissions` (and the user's yes), `orc.daw` reads what the DAW Bridge has from the DAW on
the surfaces and works it as a hand on the UF8 would: faders, pan, the strip keys, the window, the client's
actions, Mackie Control or HUI keys, the jog. `orc.on("daw", fn)` says something changed.

What the bridge does not carry, a client and an extension pass between them as `"ev":"ext"` lines
(`daw-bridge-protocol.md`, section 4): a script in the DAW sends its markers, and the extension answers with
`orc.daw.send`:

```lua
local markers = {}
orc.daw.on("message", function(slot, v)
    if type(v) == "table" and type(v.markers) == "table" then markers = v.markers end
end)
orc.actions.add { id = "next_marker", name = "Next marker", run = function()
    orc.daw.send(orc.daw.active() or 1, { go = "nextMarker" })
end }
```

With a Mackie Control DAW, `orc.daw.press("mcu:0x54", true)` and `false` press its MARKER key.

## 12. Logging and errors

`orc.log(text)` writes to the extension's log, visible on its page in ORC (Settings, Extensions) and in
`<ORC support folder>/extensions/<id>/data/log.txt` (at 1 MB it moves to `log.old.txt`). A line is cut at 2000
characters. ORC logs refused permissions and limit violations there too.

---

## 13. Testing without hardware

```
ext_sim path/to/studiolights [commands.sim]
```

`ext_sim` loads the extension with ORC's limits, puts its UF8 face on a UF8 in software and prints what each
strip and key shows. Commands, typed or from a file, move the controls, run actions and edit settings; `expect`
lines check what the surface shows, so a commands file is a test (exit code 1 if an `expect` fails or the
extension stops with an error, 2 for a broken manifest or command line). Strips, pots and keys count from 1:

```
fader 2 0.25           # touch fader 2, move it to 25 %, let go
touch 2 on             # or: a hand on fader 2 ...
move 2 0.4             #     ... moving it ...
touch 2 off            #     ... and off again
vpot 2 5               # five steps clockwise
key 3 solo             # strip 3's SOLO (also cut, sel, push)
soft 1                 # soft key 1, pressed and let go (soft 1 down / soft 1 up)
channel -2             # the CHANNEL encoder
button flip            # any other key by name
action all_off         # your action, as a key would run it
set rate fast          # the settings page writes a field ("" clears it)
press pair             # a button on the settings page
accept controllerAddress   # take what the script proposed
show                   # print the surface
log                    # print the log
wait 500               # let timers and the network run for 500 ms
expect value 2 30%     # also name, readout, softlabel
expect solo 2 on       # also cut, sel, softkey: on, dim or off
expect fader 2 25      # the motor's target in percent, within 1 %
expect lamp flip on    # a key's lamp: on, dim or off
expect action mute on  # a toggle's state
expect status link Connected
expect setting rate fast
expect log started
expect running         # or: failed
```

A face on the UF1 or the UC1 takes the same kind of commands after `uf1` or `uc1`. There is no UF1 or UC1 in
software, so these check the values your script showed; the glass itself is not simulated:

```
uf1 fader 0.5          uf1 vpot 2 3           uf1 faderpot 1     uf1 jog -4     uf1 channel 1
uf1 soft 2             uf1 button play        uf1 show
expect uf1 title LIGHTS      # also name, value, readout, number, info, softkey, subtitle, time
expect uf1 potname 1 Hue     # also potvalue, softlabel
expect uf1 fader 50          expect uf1 solo off      expect uf1 softlamp 2 on      expect uf1 lamp play dim
expect uf1 screen meter      expect uf1 meterview rta expect uf1 readout1 -1.0

uc1 knob level 3       uc1 button solo        uc1 show
expect uc1 title Lamp 2      # also left, right, info, readout, busreadout
expect uc1 number 2          expect uc1 ring level 80     expect uc1 lamp solo on
```

`ext_sim` has a DAW in software too: ORC's own bridge, a client you type, and a plain face for it on the UF8.
An extension with a UF8 overlay and no face sits on it, and `orc.daw` reads and works it:

```
daw hello Sim                                           # a client connects
daw line {"ev":"ch","strip":2,"id":"t3","name":"Vox"}    # any line of the bridge's protocol
daw ch 1 Kick 0.7 0.5                                   # strip, name, fader, pan in short
daw ext {"touched":{"track":"t3","param":7}}            # an "ext" line for your extension
daw under totalmix                                      # what the overlay sits on: totalmix, daw (default), faces
key 3 push down        wait 700        key 3 push up    # a key held
expect daw sent "turn"                                  # a line the bridge sent the client
expect daw pan 1 53    expect daw fader 1 70    expect daw solo 1 off
```

An overlay on the UF1 or the UC1 takes the `uf1` and `uc1` commands too; a control it does not own is reported
and goes nowhere (in ORC it stays with what is under it).

The example `orc/examples/ch.stoersender.stickypot` with `tests/ext_stickypot.sim` shows all of it: an overlay
on the DAW, `orc.daw`, and `ext` lines both ways.

`ext_sim` allows your permissions without asking (it prints them in the words ORC shows the user), so on your own
computer the network calls reach your devices. `orc.run` prints the action it was asked for and runs nothing.

```
ext_sim --test path/to/studiolights tests/colour.luau
```

With `--test`, the file runs as the main chunk of a copy of your extension (its files, no permissions), so
`require` finds your modules. A failing `assert` or `error` fails the run (exit code 1). That is the place for the
parts of your code that need no network and no surface. The limits are wider there: 10 s for the file, 3 s per
callback.

`ext_sim` is part of ORC's source (`extension/tools/ext_sim.cpp`, built with the target `ext_sim`), with an
example extension in `extension/orc/examples/` and its test in `extension/tests/ext_example.sim`.

---

## 14. Publishing

Until ORC 2.0 is out, the official index is not open for submissions. Share your `.orcext` file directly; ORC
installs it by double-click, by dragging it onto the settings window, or with Extensions, Installed, Choose.

1. Put the source in a public repository with an OSI licence.
2. Create a GitHub release with the `.orcext` file attached. The release tag is the version from the manifest.
3. Open a pull request against `acklin83/orc-extensions` that adds your extension to `extensions.json`, with the
   release URL and the values `orcext check <file> --json` prints (sha256, minOrc, api, permissions,
   permissionsKey). The README there shows an entry.
4. A check in that repository verifies the manifest, the licence, the hash, the release and that the version is
   higher than the last one.
5. **A new extension** is read by the maintainer, who accepts or declines it.
6. **Every new version is a new pull request** with its own URL and hash. An update with the same or fewer
   permissions and an unchanged app part is accepted once the check passes. An update that asks for more
   permissions or changes the app part is read by the maintainer first.
7. ORC refuses a file whose hash does not match the index, so a release asset that is replaced after review stops
   installing.

Rules for the official index:

- Free, open source, public repository.
- Readable source. No minified or obfuscated code, no downloaded code at run time.
- Permissions no wider than the extension needs.
- No collecting of data about users.

Other indexes: users can add any GitHub repository with an `extensions.json` at its top, in the same format, and
optionally a `removed.json`. ORC marks its extensions as not reviewed by Störsender Studio and applies the same rules itself:
packages only from the releases of the repository an entry names, the sha256, and permissions exactly as listed.

---

## 15. Compatibility

- ORC loads an extension only if its `api` is one ORC knows and `minOrc` is not newer than ORC.
- `api` changes only when ORC breaks something. New calls in the same `api` are listed with the ORC version that
  brought them; check `orc.version` before using one.
