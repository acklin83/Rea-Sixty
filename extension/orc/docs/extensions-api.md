# ORC extensions: API reference

**Preview for ORC 2.0, `api: 1`.** Every call, event and manifest field of the extension API, in short. The
guide ([extensions.md](extensions.md)) explains how they fit together, with examples. A check in ORC's build
(`extension/tools/check_ext_docs.py`) compares this page with the code, so a call listed here exists and a call
that exists is listed here.

Columns: **When** says where a call works. *Load* = only in the main chunk, while the extension loads. *Run* =
only after loading, from a callback or timer. *Any* = both. **Needs** names the permission (section
[Manifest](#manifest)); a call without it raises an error naming what is missing. Network and file calls also
wait for the user's yes: until then they raise "waiting for the user to allow the extension's permissions".

Strips, keys, pots and rows count from 1. Colours are `"RRGGBB"` (or `"#RRGGBB"`).

---

## Events

| Call | When | |
|---|---|---|
| `orc.on(event, fn)` | Any | Adds a handler. Several per event are allowed, called in order. An unknown event is an error. |

| Event | Arguments | Comes |
|---|---|---|
| `orc.on("start", fn)` | | after loading, once the user allowed the permissions (at once for an extension without `net`, `files` or `peer`). Start the network here. |
| `orc.on("stop", fn)` | | when the user switches the extension off or ORC quits. |
| `orc.on("settings", fn)` | `key, value` | the user changed a field on the settings page. A list cell is `"<list>.<row>.<field>"`. |
| `orc.on("surfacesLost", fn)` | | REAPER with Rea-Sixty took the surfaces. Timers and the network keep running; nothing drawn reaches the hardware. |
| `orc.on("surfacesBack", fn)` | | ORC has the surfaces again. |
| `orc.on("daw", fn)` | | something in the DAW Bridge changed (anything but the meters), at most once per ORC pass. **Needs** `daw`. |
| `orc.on("modes", fn)` | | the handover from REAPER or *Import from REAPER* brought new values for `orc.modes`. Only of use with `orc.modes`. |

## Basics

| Call | When | Returns | |
|---|---|---|---|
| `orc.log(...)` | Any | | Writes the arguments to the extension's log (page and `data/log.txt`). `print` does the same. |
| `orc.now()` | Any | number | Milliseconds since the extension loaded. |
| `orc.version` | Any | text | ORC's version, `"2.0.0"`. |
| `orc.extension.id` | Any | text | From the manifest. |
| `orc.extension.name` | Any | text | From the manifest. |
| `orc.extension.version` | Any | text | From the manifest. |
| `orc.extension.api` | Any | number | From the manifest. |
| `orc.run(name [, down])` | Run | true or false | Runs one of ORC's actions by its name, as a key would: without `down` a press and its release, with it that edge only. False when ORC has no action of that name. Never the "Show …" actions. |
| `orc.modifiers()` | Any | `{ shift, cmd, ctrl, alt, surfaceShift }` | The computer's modifier keys as they are now (`cmd` is the Windows key on Windows), and `surfaceShift`: a surface key bound to Shift is held. |
| `orc.palette()` | Any | `{ 0xRRGGBB, ... }` | The colours ORC's pages offer, from 1. A `colour` field on the settings page stores a position in it, from 0. |

## Timers

| Call | When | Returns | |
|---|---|---|---|
| `orc.timer.after(ms, fn)` | Any | id | Calls `fn` once after `ms` (0 to 86400000). |
| `orc.timer.every(ms, fn)` | Any | id | Calls `fn` every `ms`, at least 10. |
| `orc.timer.cancel(id)` | Any | | Stops the timer. An unknown id does nothing. |

At most 256 timers at a time.

## Storage and data

| Call | When | Returns | |
|---|---|---|---|
| `orc.store.get(key)` | Any | value or nil | |
| `orc.store.set(key, value)` | Any | | Anything `orc.json.encode` takes. nil removes the key. A key has 1 to 256 characters; all keys and values together at most 1 MB. Kept across restarts and updates. |
| `orc.json.encode(value)` | Any | text | Tables with keys 1 to n become arrays, tables with text keys objects, an empty table `[]`. A table that mixes both, a function, NaN or infinity is an error. |
| `orc.json.decode(text)` | Any | value | JSON `null` becomes nil. An error for text that is not JSON. |
| `orc.base64.encode(bytes)` | Any | text | |
| `orc.base64.decode(text)` | Any | bytes | An error for text that is not base64. |
| `orc.sha256(data [, raw])` | Any | text | Hex, or 32 bytes with `raw` true. |
| `orc.hmac(key, data [, raw])` | Any | text | HMAC-SHA-256, hex or raw. |

## Surfaces

| Call | When | Returns | |
|---|---|---|---|
| `orc.uf8.face{ ... }` | Load | face | Once per extension; `surfaces` lists `"uf8"`. Callbacks: `onFader(strip, pos)`, `onTouch(strip, down)`, `onVpot(pot, steps)`, `onSoftKey(key, down)`, `onKey(strip, which, down)` (`"solo"`, `"cut"`, `"sel"`, `"push"`; pressed and let go), `onChannel(steps)`, `onButton(name, down)`, `onLeave()`. |
| `orc.uf8.overlay{ ... }` | Load | overlay | Once per extension; `surfaces` lists `"uf8"`. `under`: any of `"totalmix"`, `"daw"`, `"faces"` (default the first two). The same callbacks as the face. |
| `overlay:show{ ... }` | Any | | The cells it names are the overlay's from now on, every other cell goes back to what is under it. Guide, section 7. |
| `orc.uf1.face{ ... }` | Load | face | Once per extension; `surfaces` lists `"uf1"`. Callbacks: `onFader(pos)`, `onTouch(down)`, `onVpot(pot, steps)`, `onFaderPot(steps)`, `onJog(steps)`, `onChannel(steps)`, `onSoftKey(key, down)`, `onButton(name, down)`, `onLeave()`. |
| `orc.uf1.overlay{ ... }` | Load | overlay | Once per extension; `surfaces` lists `"uf1"`. `under` as on the UF8. The same callbacks as the UF1 face. |
| `overlay:show{ ... }` | Any | | The UF1 cells it names. Not `screen`, `eq` or `meter`. Guide, section 7. |
| `orc.uc1.overlay{ ... }` | Load | overlay | Once per extension; `surfaces` lists `"uc1"`. `under`: `"totalmix"`, `"faces"`. `onKnob`, `onButton`, `onLeave`. |
| `overlay:show{ ... }` | Any | | The UC1 pots, keys, meters and gain-reduction displays it names. Guide, section 7. |
| `orc.uc1.face{ ... }` | Load | face | Once per extension; `surfaces` lists `"uc1"`. Callbacks: `onKnob(name, steps)`, `onButton(name, down)`, `onLeave()`. |
| `face:show{ ... }` | Any | | Replaces everything the face shows. ORC draws the newest on its next pass. The fields per surface are in the guide, section 7. |

`name` in each face is what the surface and the action `Show <name>` call it. The key and pot names per surface
are listed in the guide, section 7; an unknown name is an error.

## Actions

| Call | When | Returns | |
|---|---|---|---|
| `orc.actions.add{ id, name, label, kind, run, state }` | Load | | `id` 1 to 64 of `a-z 0-9 _`, unique in the extension. `name` 1 to 64 characters. `label` at most 12. `kind` `"press"` or `"toggle"`. `run` a function. `state` (toggle only) a function returning true or false for the lamp. At most 64 actions. |

ORC knows an action as `ext:<extension id>:<action id>`. A changed `id` loses every key it was assigned to.

## Settings page

| Call | When | Returns | |
|---|---|---|---|
| `orc.settings.schema{ ... }` | Load | | Once. At most 64 fields. Field types: `note`, `address`, `secret`, `toggle`, `choice`, `number`, `text`, `button`, `status`, `colour`, `list`. |
| `orc.settings.get(key)` | Any | value or nil | What the user set, else the default. `"<list>"` gives the rows, `"<list>.<row>.<field>"` one cell. |
| `orc.settings.set(key, value)` | Any | | Writes a value from the script. Not for `address` or `secret` fields. nil sets the default again. |
| `orc.settings.propose(key, value)` | Any | | Offers a value; the page shows it with a button to take it. Not for `secret` fields. nil takes it back. |
| `orc.settings.status(key, text)` | Any | | The text of a `status` field (`"<list>.<row>.<field>"` in a list). |
| `orc.settings.options(key, list)` | Any | | The entries of a `choice` field, texts or `{ value, label }`, at most 256. `"<list>.<field>"` sets a list's column. nil goes back to the schema's. |

A list has 1 to 32 rows and 1 to 12 fields; its fields cannot be `secret`, `note` or `list`. A `button` needs
`run` (in a list it gets the row). A `choice` needs `options`, an empty table if the script fills them in. Keys
are 1 to 64 of `A-Z a-z 0-9 _`.

## Network

All network calls: *Run*, and **Needs** `net` with the host and port (guide, section 5). Every answer comes in
a callback. At most 16 requests, connections and sockets at a time per extension.

| Call | Returns | |
|---|---|---|
| `orc.http.request(req, fn)` | | `req`: `url`, `method` (GET), `headers`, `body`, `timeout` (ms, 10000, at most 60000), `untrustedCert` (https only). `fn(res)`: `ok`, `status` (0 without an answer), `headers` (lower-case names), `body`, `error`. Answers up to 4 MB. Redirects are not followed. |
| `orc.tcp.connect{ host, port, timeout, onOpen, onData, onClose }` | conn | `onData(bytes)`, `onClose(why)`. |
| `orc.ws.connect{ url, timeout, onOpen, onMessage, onClose }` | ws | `ws://` only. `onMessage(text)`, `onClose(code, reason)`. Messages up to 4 MB. |
| `orc.udp.open{ port, onMessage, onError, onClose }` | sock | `port` optional, a fixed local port. `onMessage(data, host, port)` only from an address and port the socket sent to. |
| `conn:send(bytes)` | true or false | False when closed or more than 4 MB wait to go out. |
| `conn:close()` | | `onClose` follows. |
| `ws:send(text)` | true or false | As `conn:send`. |
| `ws:close()` | | `onClose` follows. |
| `sock:send(host, port, data)` | true or false | One datagram, at most 65507 bytes. |
| `sock:close()` | | `onClose` follows. |
| `orc.osc.encode(address, types, ...)` | bytes | Types `i f s b T F N h d`. *Any*, no permission. |
| `orc.osc.decode(bytes)` | `{ { address, types, args }, ... }` | Bundles are opened; `args.n` is the count. `nil, reason` for a packet it cannot read. *Any*, no permission. |

## Files

*Run*, **Needs** `files`. Paths are relative to the extension's own folder, `/` between folders, letters,
digits, `.`, `_`, `-`.

| Call | Returns | |
|---|---|---|
| `orc.files.read(path)` | bytes or nil | nil when there is no such file. At most 4 MB. |
| `orc.files.write(path, data)` | | At most 4 MB per file and 64 MB in the folder. Folders are made as needed. |
| `orc.files.list()` | `{ path, ... }` | Every file, sorted. |
| `orc.files.remove(path)` | true or false | Whether a file went. |

## The app part

**Needs** `peer`. *Any*.

| Call | Returns | |
|---|---|---|
| `orc.peer.on(event, fn)` | | Events below. |
| `orc.peer.send(value)` | true or false | One line of JSON to the app part, at most 60 KB. False while none is connected or 1 MB waits to go out. |
| `orc.peer.connected()` | true or false | |

| Event | Arguments | Comes |
|---|---|---|
| `orc.peer.on("connect", fn)` | `ver` | an app part said hello; `ver` from its hello line. |
| `orc.peer.on("message", fn)` | `value` | a line from the app part, decoded. Treat it as untrusted input. |
| `orc.peer.on("disconnect", fn)` | | the app part went away. |

The app part's side of the connection is in the guide, section 11.

## The DAW

**Needs** `daw`. *Run* for everything but `orc.daw.on`, which is *Any*. Slots and strips count from 1. The calls act
on the slot the surfaces show, as a hand on the UF8 would, and return false when no DAW is connected.

| Call | Returns | |
|---|---|---|
| `orc.daw.slots()` | `{ { slot, connected, active, daw, dialect }, ... }` | All three slots. `dialect` is `"mcu"`, `"hui"` or `"socket"`. |
| `orc.daw.slot(n)` | table or nil | Slot `n`: `daw`, `dialect`, `active`, `first`, `total`, `strips` (8: `present`, `id`, `name`, `colour`, `fader`, `faderText`, `pan`, `panText`, `mute`, `solo`, `sel`, `arm`, `meterL`, `meterR` in dBFS), `focus` (`name`, `params`: `name`, `text`, `value`), `sends`, `transport` (`play`, `rec`, `cycle`, `timecode`), `actions`, `lamps`. nil when nothing is connected there. |
| `orc.daw.active()` | number or nil | The slot the surfaces show. |
| `orc.daw.setFader(strip, v)` | true or false | 0 to 1, in the DAW's own law. |
| `orc.daw.setPan(strip, v)` | true or false | 0 left, 0.5 centre, 1 right. |
| `orc.daw.touch(strip, down)` | true or false | A hand on the fader, or let go. |
| `orc.daw.key(strip, which)` | true or false | `"mute"`, `"solo"`, `"sel"` or `"arm"`, one press. |
| `orc.daw.moveWindow(n)` | true or false | The eight strips' window, by `n` tracks. |
| `orc.daw.runAction(id)` | true or false | One of the client's `actions`. |
| `orc.daw.press(id, down)` | true or false | A key held and let go: a client's action, or a Mackie Control or HUI key as `"mcu:0x5E"` / `"hui:<zone>.<port>"`. |
| `orc.daw.jog(n)` | true or false | The DAW's jog wheel, in detents. |
| `orc.daw.send(slot, value)` | true or false | One `"ev":"ext"` line with `value` as `data` to that slot's client, at most 60 KB. |
| `orc.daw.on("message", fn)` | | `fn(slot, value)`: a client's `"ev":"ext"` line for this extension. Treat it as untrusted input. |

## Only for the extensions ORC brings along

Hue, DynaMount and OBS have two more tables. ORC gives them only to its own packages (guide, section 1); every
other extension sees `orc.modes` and `orc.bank` as nil.

| Call | When | |
|---|---|---|
| `orc.modes.get(key)` | Any | Rea-Sixty's value for a known handover key, in its format. |
| `orc.modes.set(key, value)` | Any | No newline, at most 64 KB. |
| `orc.bank.show{ [1..8] = { label, lamp } }` | Any | The keys of a TotalMix bank set to this extension's scenes. |
| `orc.bank.on("press", fn)` | Any | `fn(key)`, from 1. |

## Limits

| | |
|---|---|
| One callback or timer | 50 ms |
| The main chunk | 500 ms |
| Memory | 64 MB |
| One `.luau` file | 4 MB |
| Text for a surface or the page | 256 bytes |

An extension over a limit, or with an uncaught error, stops; the reason shows in the menu bar and on its page.

## Manifest

`extension.json` at the top of the package.

| Field | Required | |
|---|---|---|
| `id` | yes | Reverse domain name, lower case. Never changes. |
| `name` | yes | At most 64 characters. |
| `version` | yes | `x.y.z`, higher for every release. |
| `api` | yes | `1`. |
| `minOrc` | yes | `x.y.z`, the oldest ORC it runs on. |
| `main` | yes | The entry file, a `.luau` in the package. |
| `author` | | |
| `license` | | An OSI licence identifier; the official index requires one. |
| `repo` | | The GitHub repository; the index takes packages only from its releases. |
| `surfaces` | | Any of `"uf8"`, `"uf1"`, `"uc1"`. |
| `permissions` | | An object with the fields below. |
| `net` | | In `permissions`: a list of `{ host, ports }`. |
| `host` | | In a `net` entry: a name, `"lan"`, `"user:<field>"` or `"user:<list>.<field>"`. |
| `ports` | | In a `net` entry: numbers, or one `"user:<field>"`. |
| `files` | | In `permissions`: `true` for `orc.files`. In `companion`: the app part's files. |
| `peer` | | In `permissions`: `true` for `orc.peer`. |
| `daw` | | In `permissions`: `true` for `orc.daw` and `orc.on("daw")`. |
| `companion` | | In `permissions`: `{ app, files }`, the app part. ORC refuses it until the program is on its list (guide, section 11). |
| `app` | | In `companion`: the program the files are copied into. |
| `secrets` | | A list of `orc.store` keys. ORC reads it and does nothing with it yet: `orc.store` never goes into an exported profile. |
