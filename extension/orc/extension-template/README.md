# An ORC extension

A starting point for an extension for ORC 2.0: a counter on the UF8.

- `extension.json`: the manifest. Change `id` (a reverse domain name, lower case), `name`, `author`, `repo`.
- `main.luau`: the script.
- `tests/*.sim`: what `ext_sim` checks; `.github/workflows/orc-check.yml` runs them on every push.

The guide, the API and the DAW Bridge's protocol are in the `extensions/` folder of
https://github.com/acklin83/ORC, with `AGENTS.md` for an AI agent helping you.

    ext_sim . tests/basic.sim
    orcext pack . com.example.counter-1.0.0.orcext
