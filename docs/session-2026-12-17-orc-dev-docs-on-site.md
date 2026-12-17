# Session 2026-12-17: ORC 2.0 developer docs on reasixty.com

## Done
- reasixty.com now shows the three files in `extension/orc/docs/` as pages:
  `/orc/extensions/`, `/orc/extensions-api/`, `/orc/daw-bridge-protocol/`. They are read from
  the repo at build time, never copied, so `tools/check_ext_docs.py` keeps the site in step too.
  Links between the files (`extensions-api.md#limits`) become site links at build time.
- `/orc` has a short "For developers" section with the three links. No entry in the main nav.
- `698e209b`: `"Show <name>"` in `extensions.md` and `extensions-api.md` stood outside a code span,
  so GitHub and the site read `<name>` as an HTML tag and showed only "Show ". Now in backticks.

## Decisions
- Frank: variant 1 (rendered pages, all three files), not just a link to the GitHub folder.

## Open
- Nothing for the site. A new file in `extension/orc/docs/` gets its own page automatically; it
  needs an entry in the page's order/short-name/description list to sit in the right place.
