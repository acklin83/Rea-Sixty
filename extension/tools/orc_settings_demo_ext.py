#!/usr/bin/env python3
"""Fill a scratch HOME for orc_settings_demo with extensions, for the manual's pictures.

  python3 extension/tools/orc_settings_demo_ext.py --home <scratch> --orcext <orcext binary>

Then run the demo (built with -DORC_EXTENSIONS=ON) with the bundled extensions:

  HOME=<scratch> <demo> extension/orc/settings 600 extension/orc/extensions

What it lays out, all of it real and nothing made up: Hue and DynaMount come with ORC
and run, OBS was removed by the user, the example extension was copied in by hand,
and Störsender Studio's index (from the cache, never fetched) lists Hue, DynaMount
and OBS with the values orcext reads from their packages. Plan
.local-docs/orc-extensions-plan.md section 17 (D5).
"""
import argparse
import json
import shutil
import subprocess
import time
from pathlib import Path

EXT = Path(__file__).resolve().parent.parent
BUNDLED = EXT / "orc" / "extensions"
EXAMPLE = EXT / "orc" / "examples" / "ch.stoersender.example"
OWN_RELEASES = "https://github.com/acklin83/orc-extensions/releases/download"

# What the index will say about them (stage 7 fills the real index with these).
DESCRIPTIONS = {
    "ch.stoersender.hue": "Philips Hue lamps, rooms and zones on the UF8's strips, eight scenes on its soft keys.",
    "ch.stoersender.dynamount": "DynaMount mic stands on the UF8's faders and V-Pots, eight presets on its soft keys.",
    "ch.stoersender.obs": "OBS scenes on a TotalMix soft-key bank, on the UF8 and the UF1.",
}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--home", required=True)
    ap.add_argument("--orcext", required=True)
    a = ap.parse_args()
    home = Path(a.home).resolve()
    if "scratchpad" not in str(home):
        raise SystemExit("--home has to be a scratch folder")
    root = home / "Library" / "Application Support" / "ORC" / "extensions"
    (root / ".cache").mkdir(parents=True, exist_ok=True)
    work = home / "packages"
    work.mkdir(exist_ok=True)

    entries = []
    for src in sorted(BUNDLED.iterdir()):
        if not (src / "extension.json").is_file():
            continue
        pkg = work / f"{src.name}.orcext"
        subprocess.run([a.orcext, "pack", str(src), str(pkg)], check=True, capture_output=True)
        info = json.loads(subprocess.run([a.orcext, "check", str(pkg), "--json"], check=True,
                                         capture_output=True, text=True).stdout)
        entries.append({
            "id": info["id"], "name": info["name"], "author": info["author"],
            "description": DESCRIPTIONS.get(info["id"], ""),
            "repo": "https://github.com/acklin83/Rea-Sixty", "licence": info["licence"],
            "surfaces": info["surfaces"],
            "versions": [{
                "version": info["version"],
                "url": f"{OWN_RELEASES}/{info['id']}-{info['version']}/{pkg.name}",
                "sha256": info["sha256"], "minOrc": info["minOrc"], "api": info["api"],
                "permissions": info["permissions"], "permissionsKey": info["permissionsKey"],
            }],
        })
    cache = root / ".cache"
    (cache / "index-stoersender.json").write_text(json.dumps({"version": 1, "extensions": entries}, indent=2))
    (cache / "removed-stoersender.json").write_text(json.dumps({"version": 1, "removed": []}))
    (cache / "checked").write_text(time.strftime("%d.%m.%Y %H:%M"))
    (root / "market.json").write_text(json.dumps({"autoCheck": True}))
    # The user took OBS away (Installed has no OBS, Discover offers it again).
    (root / "removed.json").write_text(json.dumps({"ch.stoersender.obs": True}))
    dest = root / EXAMPLE.name
    if dest.exists():
        shutil.rmtree(dest)
    shutil.copytree(EXAMPLE, dest)
    print(f"filled {root}")


if __name__ == "__main__":
    main()
