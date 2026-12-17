# Sticky Pot

An example for ORC 2.0: one plug-in parameter pinned to a track's V-Pot on the UF8,
while the DAW keeps every other control. It shows an overlay (`orc.uf8.overlay`)
working with the DAW Bridge (`orc.daw`).

ORC's bridge knows tracks, faders and pan, not plug-in parameters. So a script on
the DAW's side finds the parameter touched last and sets a pinned one; this
extension draws the pot and reads the hand. They talk in `"ev":"ext"` lines:

| From the DAW | |
|---|---|
| `{ "touched": { "track", "param", "name", "text", "value" } }` | the parameter touched last |
| `{ "value": { "track", "param", "text", "value" } }` | a pinned one moved |

| To the DAW | |
|---|---|
| `{ "turn": { "track", "param", "steps" } }` | a pinned pot turned |
| `{ "reset": { "track", "param" } }` | a pinned pot pushed |

`track` is the `id` the DAW client gives the strip in its `ch` lines.

On the UF8: soft key 8 "Pin", then touch a parameter in the DAW, and it sits on its
track's V-Pot. A push resets it, a long push (over 600 ms) unpins it. Every other
control, SEL included, stays the DAW's.

Try it without hardware: `ext_sim orc/examples/ch.stoersender.stickypot tests/ext_stickypot.sim`.
