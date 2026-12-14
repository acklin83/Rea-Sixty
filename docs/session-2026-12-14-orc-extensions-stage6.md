# Session 2026-12-14: ORC extensions, stage 6 (docs)

Frank: "Ja, fang mit Stufe 6 an", after the proposal to make the author docs public so the authors of the
Cubase and UAD/MCU forks can start with a dev build instead of an invitation to the private index repo
(personal GitHub account: collaborators always get write access, no branch protection on private repos).
Decisions: docs in this repository next to the code, public now; the bridge protocol description now, its
test program with bridge stage 6; no Luau type file yet.

## Built

- `bd77bdb4`: `extension/orc/docs/extensions.md` (guide), `extensions-api.md` (reference),
  `daw-bridge-protocol.md` (proto 1, provisional); `extension/tools/check_ext_docs.py` compares all three
  with the code both ways, CI step in `build.yml`.
- `64b2fe5f`: ORC manual chapter Extensions behind `<!-- ext -->` blocks (the 1.x manual stays identical,
  CI checks both variants), three pictures made with `orc_settings_demo` built with extensions,
  `orc_settings_demo_ext.py` and `orc_settings_shot.swift`.

## Checked

- Guide claims against the code (a review agent, the important findings re-read by hand).
- `check_ext_docs.py` green, `orc_manual.py --check` green with and without extensions, the 1.x template
  output equal to the one before, the rendered chapter looked at offscreen.

## Not checked

- The pictures come from the demo, not from ORC's window. Double-click and drop are described, not seen.
- The Windows build lines in the guide are taken from `orc-windows.yml`, not run by hand.

## Open

- Permission words in an index name field keys ("mounts.ip"), not labels: question for Frank.
- Stage 7: README and description of ORC, index public with Hue/DynaMount/OBS, manual to ORC/docs.
- A message to the fork authors: a draft on Frank's word, he sends it.

## CI, evening

- Mac jobs of the newest main commit got no hosted runner twice (GitHub capacity for macOS arm64). Rerun with `gh run rerun <id> --failed`.
- `ext_moved` failed once on macos-x86_64: `probes.load() >= 1` was read right after the extension showed "Gen1". The extension sees the connection once the kernel has it; the test server counts only after its own accept and read. Now waits (`640d1be2`). Build for `640d1be2`: all four jobs green.
