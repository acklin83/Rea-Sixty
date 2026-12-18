# ORC DAW Bridge: the protocol

**Preview for ORC 2.0.** The DAW Bridge is not in a released ORC yet. To try it, build ORC from source with
`-DORC_DAW_BRIDGE=ON` (section 8); section 10 sets up a DAW over Mackie Control or HUI. The protocol is `proto: 1` and stays provisional until the first client
written outside this repository has run against it; until then a field can still change.

The DAW Bridge lets a DAW, or any other program, use the UF8 and the UF1 through ORC. Programs that speak
Mackie Control or HUI need nothing of this protocol: ORC offers them virtual MIDI ports (macOS, and Windows 11
25H2 or later); section 10 sets them up. The rest of this page is for a program that talks to ORC directly, over
a local TCP connection.

Störsender Studio does not maintain connections to individual DAWs. The bridge and this protocol are the offer;
a client for a particular DAW is its author's project.

---

## 1. The connection

- TCP on `127.0.0.1`, port **49910** unless the user changed it (Settings, DAW, Bridge, Port). Only this
  computer; ORC does not listen on the network.
- No login.
- One JSON object per line, ending in `\n` (a `\r` before it is dropped). Empty lines are skipped.
- ORC writes ASCII only: everything above 0x7F as `\uXXXX`. Send UTF-8 or `\u` escapes, both are read.
- A line may be 64 KB. A longer one closes the connection. A client that stops reading until 1 MB waits for it
  is dropped.
- ORC listens while **Use the DAW bridge** is on and the UF8 is in use by ORC. When REAPER with Rea-Sixty takes
  the surfaces over, or the bridge is switched off, ORC closes every DAW connection. Connect again later.
- Unknown fields are ignored. `proto` goes up only when something breaks.

## 2. Hello

The first line names the client:

```json
{"ev":"hello","proto":1,"daw":"My DAW","ver":"1.0","slot":1,"owns":["name","rgb","fader","pan","mute","solo","sel","meter"]}
```

| Field | Meaning |
|---|---|
| `proto` | The protocol version the client speaks. 1 if left out. ORC refuses any other and closes. |
| `daw` | The name the UF8 shows over the strips (12 characters). Without it, "DAW 1" to "DAW 3". |
| `ver` | The client's version. Shown on ORC's DAW page. |
| `slot` | 1, 2 or 3 (section 6). Without it, or if that slot is taken, the first free one. |
| `owns` | The fields this client supplies (section 3). Without `owns`, all of them. |
| `banks` | `"daw"` when the DAW moves its own window (section 5). |
| `group` | A hub inside a DAW (a hosting plug-in): the same text for every hub of one DAW process, for example `"Logic Pro:4711"`. Hubs of one group share a slot. |
| `host` | The DAW the hub runs in, as the host names itself ("Logic Pro"). |
| `join` | `1` to `3`: join that slot; `"auto"`: join the slot whose `daw` matches `host` (a Mackie Control slot of the same DAW). |

ORC answers:

```json
{"ev":"hello","app":"ORC","proto":1,"slot":1,"first":0,"count":8}
```

`slot` is the slot the client got, `first` the first track of the window (counted from 0), `count` the number of
strips (8). With all three slots taken, the bridge off, or a `proto` ORC does not know, ORC sends an `error` and
closes.

Every other line before `hello` gets `{"ev":"error","msg":"say hello first"}`.

**One DAW, one slot.** A client with `join`, or with a `group` already in a slot, joins that slot instead of
taking a new one: a Mackie Control port of Logic and the hosting plug-ins in Logic are one slot. The joining client
gets the fields it names in `owns` (only `strip` without `owns`); they leave the slot's other clients and go back
to them when it leaves. `strip` is the exception: every hub of a DAW holds it, and which hub a part goes to is the
one holding the part's selected instance (`inst`, section 4). ORC's answer is the same `hello` with the slot
joined. A hub that finds no slot to join takes a slot of its own, as any client.

## 3. Owning fields

A field has one source. The client lists in `owns` what it supplies; a value it sends for a field it does not own
is dropped and counted (ORC's DAW page shows the count and the last one). The UF8's controls go only to the owner
of their field. The fields:

| Field | Values in `ch` and other lines | The UF8 control that writes it |
|---|---|---|
| `name` | `name`, `lo` in `ch` | |
| `rgb` | `rgb` in `ch` | |
| `fader` | `fader`, `ft` in `ch` | the fader, touch and release |
| `pan` | `pan`, `pt`, `vs`, `vp` in `ch` | the V-Pot, its push (UF8); the eight EQ pots (UC1) |
| `mute` | `mute` in `ch` | CUT |
| `solo` | `solo` in `ch` | SOLO |
| `sel` | `sel` in `ch` | SEL |
| `arm` | `arm` in `ch` | |
| `meter` | the line `m` | |
| `focus` | the line `focus` | |
| `sends` | the line `sends` | |
| `transport` | the line `transport` | |
| `actions` | the lines `actions` and `lamp` | |
| `strip` | the lines `strip`, `sp`, `sk`, `gr`, `inst`, `sm`, `sx` | the UC1's pots and keys by role, SOLO and CUT included |

## 4. Client to ORC

### `ch`: one strip

```json
{"ev":"ch","strip":0,"id":"a3","name":"Kick","rgb":"C8321E","fader":0.71,"ft":"-3.2","pan":0.5,"pt":"C","mute":false,"solo":false,"sel":true}
```

- `strip` 0 to 7, the position in the window. Required; outside 0 to 7 ORC answers with an `error`.
- A partial update: only the fields in the line change.
- `id`: the client's own id for the track, kept with the strip.
- `name`: the top line. The UF8 shows 8 characters and Latin-1 only.
- `rgb`: `"RRGGBB"`, the colour bar and SEL's colour. Empty: no colour.
- `fader`: 0 to 1 in the DAW's own fader law. ORC moves the motor there and sends it back unchanged when the hand
  moves it. `ft`: the text under the fader, as the DAW formats it ("-3.2"). ORC never computes dB itself.
- `pan`: 0 left, 0.5 centre, 1 right. `pt`: its text ("C", "L20").
- `mute`, `solo`, `sel`, `arm`: `true` or `false`.
- `vs`, `vp`: the V-Pot's ring as the DAW shows it, whatever is on it (the pan, or in Mackie Control's EQ, plug-in
  or send assignment a parameter). `vs` 0 off, 1 from the left with `vp` 0 to 1, 2 from the centre with `vp` -1 to
  1. `lo`: the strip's second text line, where such a DAW puts the parameter's value. The UC1 shows the eight
  V-Pots on its EQ pots, with `name` and `lo` while one is turned.

### `clear`: an empty strip

```json
{"ev":"clear","strip":7}
```

For a window with fewer tracks than strips. The strip goes dark.

### `total`: how many tracks

```json
{"ev":"total","n":24}
```

ORC keeps the window inside the tracks with it, and BANK and PAGE light only where the window can move. Without
`total`, ORC lets the window move right without end.

### `m`: meters

```json
{"ev":"m","v":[-12,-9.5,-150,-150,-31,-30,-150,-150,-150,-150,-150,-150,-150,-150,-150,-150]}
```

16 values in dBFS, left and right for strips 0 to 7. Missing values count as -150 (silent). Send them as often as
the meters should move; ORC draws the newest.

### `focus`, `sends`, `transport`, `actions`, `lamp`, `state`

```json
{"ev":"focus","name":"Pro-Q 3","params":[{"n":"Freq","x":"2.5k","v":0.4}]}
{"ev":"sends","list":[{"n":"Reverb","x":"-12.0","v":0.6,"on":true}]}
{"ev":"transport","play":true,"rec":false,"cycle":false,"tc":"00:01:12:05"}
{"ev":"actions","list":[{"id":"undo","name":"Undo","toggle":false}]}
{"ev":"lamp","id":"undo","v":1}
{"ev":"state","id":"undo","on":false}
```

ORC reads and keeps these, but the UF8 does not show them to a socket client yet. They are listed so a client
can send them now and see them used once ORC does, without a protocol change.

- `focus`: the plug-in in focus and its parameters (`n` name, `x` text, `v` 0 to 1).
- `sends`: the selected track's sends (`n`, `x`, `v`, `on`).
- `transport`: any of `play`, `rec`, `cycle` (true or false) and `tc` (the time display as text).
- `actions`: what the client offers for keys (`id`, `name`, `toggle`). `state` sets a toggle's state.
- `lamp`: a key's lamp by action id, `v` 0 off, 1 on, 2 blinking.

### `strip`, `sp`, `sk`, `gr`: a channel strip by name

For a client inside the DAW that knows the plug-in on the selected track (a hosting plug-in such as ORC Link): the
UC1 then works that plug-in, control by control, as SSL's UC1 works its own channel strip. It needs `strip` in
`owns`. Two parts, as on the UC1: `"part":"cs"` the channel strip, `"part":"bc"` the bus compressor.

```json
{"ev":"strip","part":"cs","track":"Vox","plugin":"Channel EQ","rgb":"FF8000","n":3,"bypass":false}
{"ev":"sp","part":"cs","role":"hfGain","v":0.75,"x":"+6.0 dB","name":"High Gain"}
{"ev":"sk","part":"cs","role":"eqIn","on":true}
{"ev":"gr","comp":4.0,"gate":0,"bus":2.5}
{"ev":"strip","part":"cs","none":true}
```

- `strip`: the plug-in instance the part works: `track`, `plugin` (its name), `rgb`, `n` (its number, on the UC1's
  segment display) and `bypass`. A partial update. `none` true: the part works nothing (its pots dark).
- `sp`: a parameter by the UC1 role it is on. The roles are the names of the UC1's pots in the guide's UC1
  section (`hfGain`, `compThreshold`, `bcRatio`, `level` ...). `v` 0 to 1 the pot's ring (left out: the pot is
  dark), `x` the value as the plug-in prints it, `name` as the plug-in names it. The UC1 shows `name` and `x`
  while the pot turns.
- `sk`: a key's lamp by its role (`eqIn`, `hfBell`, `dynIn` ...), `on` true or false.
- `gr`: gain reduction in dB, 0 to 20: `comp` and `gate` on the channel strip's ladders, `bus` on the needle.
- While a part is present the UC1 works it, before the eight V-Pots. SOLO, CUT and SOLO CLEAR then go to the
  client as `spress` (`solo`, `cut`, `soloClear`): they act on the instance, as on SSL's UC1.

The instances, for a client that hosts several (ORC Link), and the rest:

```json
{"ev":"inst","part":"cs","id":"h1.7","track":"Vox","plugin":"Pro-Q 3","rgb":"FF8000","order":12}
{"ev":"inst","part":"cs","id":"h1.7","gone":true}
{"ev":"sp","part":"cs","role":"hfGain","v":0.5,"x":"0.0 dB","name":"High Gain","notch":0.5}
{"ev":"sm","part":"cs","in":[-12.0,-11.5],"out":[-9.0,-9.2]}
{"ev":"sx","part":"cs","list":[{"id":"q1","name":"Mix","x":"100%","v":1.0}]}
{"ev":"strip","part":"cs","daw_fader":false}
```

- `inst`: an instance this client hosts, for the list ORC keeps: `id` (the client's, unique in it), `track`,
  `plugin`, `rgb`, `order` (its place in the session). `gone` true takes it out; when the client closes, ORC takes
  out all of its instances. ORC selects one instance per part (the first announced, then the CHANNEL encoder for
  `cs` and the second encoder for `bc`, in `order`) and tells the client with `ssel` (section 5). Only the client
  holding a part's selection may send `strip`, `sp`, `sk`, `sm`, `sx` for it; ORC drops them from any other.
  On a new selection ORC blanks the part, and the client sends it whole.
- `notch` in `sp`: the ring position that is 0 dB. On it, a pot moves on only after three detents the same way.
- `sm`: the instance's input and output level in dBFS, left and right, on the UC1's two meters.
- `sx`: the plug-in's further parameters, the list behind BACK on the UC1 (as SSL's Extended Functions):
  `id`, `name`, `x` (its value as text), `v` (0 to 1). The second encoder picks one, CONFIRM arms it, the second
  encoder then sets it (`sturn` with the role `x:<id>`).
- `daw_fader` in `strip`: the output pot moves the DAW's fader (true) or the plug-in's own (false); the entry
  "Output" behind BACK switches it (`spress` `dawFader`). Left out or `null`: the client offers no choice.

### `ext`: a message for an extension

```json
{"ev":"ext","ext":"ch.example.markers","data":{"markers":[{"n":"Verse","t":12.5}]}}
```

Whatever ORC does not know, a client hands to an extension: markers, regions, the parameter touched last, a list of
plug-ins. `ext` is the extension's id, `data` any JSON, passed on unread to its `orc.daw.on("message")`. The
extension needs the `daw` permission and the user's yes; without them, or when it is not running, ORC answers
with an `error`. A line may be 64 KB.

### `ping`

`{"ev":"ping"}` gets `{"ev":"pong"}`, also before `hello`.

## 5. ORC to client

```json
{"ev":"set","strip":3,"f":"fader","v":0.62}
{"ev":"set","strip":3,"f":"pan","v":0.55}
{"ev":"touch","strip":3,"on":true}
{"ev":"key","strip":3,"k":"mute"}
{"ev":"window","first":16,"count":8}
{"ev":"bank","d":8}
{"ev":"action","id":"undo"}
{"ev":"press","id":"undo","down":true}
{"ev":"jog","d":-1}
{"ev":"vpot","strip":3,"n":2}
{"ev":"sturn","part":"cs","role":"hfGain","n":2,"fine":false}
{"ev":"spress","part":"cs","role":"eqIn","down":true}
{"ev":"spick","part":"cs","d":1}
{"ev":"ssel","part":"cs","id":"h1.7"}
{"ev":"error","msg":"strip is 0-7"}
```

- `set`: the user moved a fader (`f` `"fader"`) or a V-Pot (`f` `"pan"`; a push on the V-Pot sends 0.5). `v` is
  0 to 1. The UF8 already shows the new value; the client applies it and answers with a `ch` line if the DAW
  changed it (for example clamped it).
- `touch`: the hand is on a fader (`on` true) or let go. Only to the owner of `fader`. Use it for touch
  automation: while touched, ORC does not move that motor.
- `key`: a strip key was pressed, `k` is `mute`, `solo` or `sel`. The lamp toggles on the UF8 at once; a `ch`
  line with the DAW's real state corrects it.
- `window`: the user moved the window with BANK (8 tracks) or PAGE (1 track). `first` is the first track, counted
  from 0. ORC clears all eight strips with it; the client sends the strips of the new window.
- `bank`: instead of `window`, for a client that said `"banks":"daw"` in `hello`: BANK sends `d` ±8, PAGE ±1, and
  the client moves its own window and sends the strips.
- `action`, `press`, `jog`: an action run, a key held (`down` true) and let go, the jog wheel in detents. They
  reach a client that owns `actions` (`action`, `press`) or `transport` (`jog`). A socket client gets them once
  ORC puts its actions on keys; today only the Mackie Control side uses them.
- `vpot`: a strip's V-Pot turned, `n` detents, whatever the DAW has on it (the UC1's EQ pots). To the owner of
  `pan`.
- `ssel`: the instance of a part ORC selected, to the client that announced it; `"id":""` to the client that held
  the part before: it is no longer its. The client then sends the part whole.
- `sturn`, `spress`, `spick`: the channel strip by name, to the client holding the part (the selected instance's,
  or the owner of `strip` for a client without `inst`). `spick` only to a client without `inst`; with `inst` ORC
  selects itself. A pot turned (`role`, `n`
  detents, `fine` while FINE is on), a key pressed and let go (`role`, `down`), the next or the previous instance
  (`d` 1 or -1: the CHANNEL encoder for `cs`, the second encoder for `bc`). The client changes the plug-in and
  answers with `sp`, `sk` or `strip`.
- `ext`: `{"ev":"ext","ext":"<id>","data":...}`, a message from extension `<id>` (`orc.daw.send`), for any
  client, whatever it owns.
- `error`: what was wrong with a line. ORC keeps the connection unless the error says it closes (refused
  `hello`).

## 6. Three slots

ORC has three DAW slots, so three programs can be connected at the same time. One of them is on the UF8; the
others keep their state and see nothing change. The user switches with SHIFT + LAYER 1 (out of the box) or the actions "DAW slot
1" to "DAW slot 3" and "DAW slot: next". A slot that is on for Mackie Control on ORC's DAW page is taken
while its DAW is online on that slot's MIDI ports; a socket client then gets another slot.

When a client's connection ends, its slot empties at once: names, faders and meters go dark, and if it was the
slot on the UF8, the next connected slot takes over.

## 7. A session, start to end

```
client: {"ev":"hello","proto":1,"daw":"My DAW","ver":"1.0","owns":["name","rgb","fader","pan","mute","solo","sel","meter"]}
ORC:    {"ev":"hello","app":"ORC","proto":1,"slot":1,"first":0,"count":8}
client: {"ev":"total","n":24}
client: {"ev":"ch","strip":0,"id":"t1","name":"Kick","rgb":"C8321E","fader":0.75,"ft":"0.0","pan":0.5,"pt":"C"}
client: ... strips 1 to 7 ...
client: {"ev":"m","v":[-12,-11,...]}            (as often as the meters move)
ORC:    {"ev":"touch","strip":0,"on":true}
ORC:    {"ev":"set","strip":0,"f":"fader","v":0.7}
ORC:    {"ev":"touch","strip":0,"on":false}
client: {"ev":"ch","strip":0,"fader":0.7,"ft":"-0.8"}
ORC:    {"ev":"window","first":8,"count":8}
client: ... strips 0 to 7 of tracks 9 to 16 ...
```

## 8. Trying it

Build ORC with the bridge (macOS; Homebrew `libusb`, `hidapi`, `cmake`, `pkg-config`):

```bash
cmake -S extension -B extension/build -DORC_DAW_BRIDGE=ON
cmake --build extension/build --target orc daw_sim -j
```

ORC is `extension/build/ORC.app`. On Windows, configure with `-DORC_WINDOWS=ON -DORC_DAW_BRIDGE=ON` and the
`LIBUSB_ROOT` and `HIDAPI_ROOT` of the libusb and hidapi releases (see `.github/workflows/orc-windows.yml`), and
build the target `orc_windows_all`.

In ORC: Settings, DAW, Bridge, **Use the DAW bridge** on. Then:

```bash
extension/build/daw_sim --tracks 24
```

`daw_sim` (`extension/tools/daw_sim.cpp`) is a client of this protocol that plays a session of 24 tracks with
moving meters and answers what the UF8 sends. It is the reference for a real client. Options: `--port`,
`--slot 1-3`, `--name`, `--tracks`.

## 9. Checking a client

`daw_check` (`extension/tools/daw_check.cpp`) runs the bridge's own server and model, the code ORC runs, on a
port of its own, so it needs neither ORC nor a surface, and a running ORC is not in the way. Build it with the
other tools (`--target daw_check`), start it, then point the client at its port:

```bash
extension/build/daw_check --port 49911 --secs 10
```

It waits for one client and prints a line per check:

- `FAIL` for what the protocol forbids: no `hello`, a refused `hello`, an unknown field in `owns`, a line ORC
  answers with `error`, a value for a field the client did not put in `owns`.
- `WARN` for what a client should do and did not: no strips within 3 s, a fader move or a CUT from the surface
  not sent back within 2 s, a new window not filled within 2 s.
- `ok` for the rest.

The exit code is 0 without a FAIL, 1 with one, 2 when no client said `hello`. `daw_sim` passes without a
`WARN`; that run is one of the tests.

The code: `extension/orc/DawBridge.cpp` (the lines and the model), `extension/orc/DawServer.cpp` (the socket).

## 10. Mackie Control and HUI

A DAW with a Mackie Control or HUI setting needs no client of its own: ORC is that surface, on virtual MIDI
ports.

1. In ORC: Settings, DAW, Bridge, **Use the DAW bridge** on. The bridge works while ORC has the UF8.
2. Under **Slots**, switch a slot on and pick its **Profile**. The profile decides what the port speaks: Pro Tools
   and HUI speak HUI; Logic, Studio Pro, LUNA and Mackie Control speak Mackie Control. Slot 1's port is
   `ORC DAW 1`, slot 2's `ORC DAW 2`, slot 3's `ORC DAW 3`.
3. In the DAW, set up a Mackie Control or HUI surface with that port as its input and its output. In Pro Tools:
   Setup, MIDI, MIDI Input Devices, tick `ORC DAW 1`; then Setup, Peripherals, MIDI Controllers, type HUI,
   Receive From and Send To `ORC DAW 1`.
   On the Mac a port answers only while the program of its profile runs, so a DAW that looks for surfaces
   (Logic does) finds only the port of its own slot. A profile without a program answers always.
4. The UF8 shows the DAW while one is connected. SHIFT + LAYER 1 (out of the box) or the actions "DAW slot 1" to "DAW slot 3"
   switch between slots (section 6).

The keys: each profile puts its DAW's commands on the UF8's soft keys and global keys. Logic, Studio Pro, LUNA
and Pro Tools follow SSL's UF8 user guide for that DAW; Mackie Control has the Mackie keys in the order of their
sections, HUI the layout of Pro Tools. Settings, DAW, Keys shows them; **New profile from this one** makes an own
profile whose keys can be changed.

The UF1: without TotalMix in ORC, the UF1 shows the DAW while one is connected. With TotalMix, a "DAW slot" key
on the UF1 or the menu "Show on UF1", DAW, brings it. The channel is the track the DAW has selected; the four
pots ride the volume of four tracks from it (with SHIFT their pan, 5-8 the next four); the arrow keys step the
profile's soft-key banks, and the four display keys are its keys 1-4 (5-8 with SHIFT). Its own keys (T1, T2,
T LEFT, T RIGHT, MASTER and the soft key over the channel) take a command each in an own profile, on DAW, Keys
(none from the factory).

The UC1: the same as the UF1, without TotalMix by itself, with it the menu "Show on UC1", DAW. It works the track
the DAW has selected: the output pot is its fader (FINE finer), SOLO, CUT and CHANNEL IN its solo, mute and
select, SOLO CLEAR clears every solo, the CHANNEL encoder selects the next or the previous track. The eight EQ pots
(HF gain and frequency, HMF gain, frequency and Q, LMF gain, frequency and Q) are the DAW's eight V-Pots with what
it puts on them; BACK opens the list of Mackie Control's assignments (Track, Send, Pan, Plug-in, EQ, Instrument),
the second encoder moves in it and CONFIRM picks one. A push on the second encoder is TRANSPORT, as on SSL's UC1:
the encoder is the jog, BACK stop, CONFIRM play. A client that sends a channel strip by name (section 4) comes
first; PRESETS then goes to it as the key `presets`. With Mackie Control alone PRESETS does nothing.

Windows: the ports need Windows 11 25H2 or later and use Microsoft's Windows MIDI Services API, which ORC brings
along as a preview until Windows includes it. A port stays until ORC quits, also while its slot is off: on a
Windows without Microsoft's fix for a fault in its MIDI service, taking a virtual port down stops that service
for every program until Windows restarts.
