#!/bin/bash
# The pictures of the settings window and the Learn-HUD in docs/screenshots,
# made without REAPER and without a window on screen: the page of tools/webui_demo
# (the real page and models on stand-in data) drawn by tools/orc_settings_shot.swift
# in a web view that is never shown, at twice the pixels as a Retina window has.
#
#   extension/tools/manual_shots.sh [<out dir>] [<name> …]
#
# <out dir> defaults to docs/screenshots. With names, only those pictures.
# Needs a built webui_demo: cmake --build extension/build --target webui_demo
#
# ⇨ STAND-IN DATA. What the pictures show (devices, serial numbers, tracks,
# plug-ins, bindings) is the demo's, not a studio's: nothing in them needs
# redacting. Decided by Frank 24.12.2026 ("Unsichtbar mit Beispieldaten").
set -u
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
DEMO="$ROOT/extension/build/webui_demo"
SHOT="$ROOT/extension/tools/orc_settings_shot.swift"
OUT="${1:-$ROOT/docs/screenshots}"; shift || true
ONLY=" $* "
TMP="$(mktemp -d)"
mkdir -p "$OUT"
# Compiled once: as a script the tool is built anew for every picture.
swiftc -O "$SHOT" -o "$TMP/shot" 2>"$TMP/swiftc.log" || { cat "$TMP/swiftc.log"; exit 1; }

# one <name> <width> <height> <fit: main or -> <view: settings|hud> <script> <demo args…>
one() {
  local name="$1" w="$2" h="$3" fit="$4" view="$5" script="$6"; shift 6
  if [ "$ONLY" != "  " ] && [ "${ONLY/ $name /}" = "$ONLY" ]; then return; fi
  # The demo ends by itself after 20 seconds; nothing here waits for it or stops it.
  "$DEMO" 20 mac "$@" > "$TMP/$name.log" 2>&1 &
  local url=""
  for _ in $(seq 1 40); do url="$(head -1 "$TMP/$name.log" 2>/dev/null)"; [ -n "$url" ] && break; sleep 0.1; done
  local q="?theme=dark"; [ "$view" = hud ] && q="?theme=dark&view=hud"
  if [ "$fit" = - ]; then SHOT_SCALE=2 "$TMP/shot" "$url$q" "$OUT/$name.png" "$w" "$h" "$script" 2>&1 | tail -1
  else SHOT_SCALE=2 SHOT_FIT="$fit" "$TMP/shot" "$url$q" "$OUT/$name.png" "$w" "$h" "$script" 2>&1 | tail -1; fi
}

# A right click on a control of a device's drawing, where the control is.
ctx() { echo "(function(){const e=document.querySelector('[data-slot=\"$1\"]');if(!e)return;const r=e.getBoundingClientRect();e.dispatchEvent(new MouseEvent('contextmenu',{bubbles:true,cancelable:true,button:2,clientX:r.left+r.width/2,clientY:r.top+r.height/2}))})()"; }
ONLYCARD="document.querySelectorAll('.pg .card').forEach(c=>{const h=c.querySelector('h3');if(!h||h.firstChild.textContent!=='UC1 GR calibration')c.style.display='none'})"
FOLD="(function(){const d=document.querySelector('details.fold');if(d)d.open=true})()"
# The demo starts with one favourite whose plug-in has no map, for the warning's sake:
# the picture is of the pane after "Clear them".
CLEARED="(function(){const b=[...document.querySelectorAll('button')].find(b=>b.textContent==='Clear them');if(b)b.click()})()"
SEARCH="(function(){const s=document.getElementById('search');s.focus();s.value='rme';s.dispatchEvent(new Event('input',{bubbles:true}))})()"

# ── Settings window ──────────────────────────────────────────────────────────
one settings-devices            1287 430 main settings ""          devices
one settings-devices-gr-cal      640 300 main settings "$ONLYCARD" devices
one settings-appearance         1287 430 main settings ""          appearance
one settings-behaviour          1287 430 main settings ""          behaviour
one settings-bindings-uf8       1287 430 main settings ""          bindings bindings_device_tab=0 debug_bindings_pick=0:flip
one settings-bindings-uc1       1287 430 main settings ""          bindings bindings_device_tab=1 debug_bindings_pick=1:uc1_encoder_1
one settings-bindings-uf1       1287 430 main settings ""          bindings bindings_device_tab=2 debug_bindings_pick=2:uf1_play
one settings-modes-auto         1287 430 main settings ""          modes modes_subtab=0
one settings-modes-fx-cycle     1287 430 main settings ""          modes modes_subtab=1
one settings-modes-rec          1287 430 main settings ""          modes modes_subtab=2 demo_totalreaper=1
one settings-modes-nav          1287 430 main settings ""          modes modes_subtab=3
one settings-modes-nudge        1287 430 main settings ""          modes modes_subtab=4
one settings-modes-dynamount    1287 430 main settings ""          modes modes_subtab=5
one settings-modes-hue          1287 430 main settings ""          modes modes_subtab=6
one settings-modes-obs          1287 430 main settings ""          modes modes_subtab=7
one settings-fx-learn           1287 430 main settings ""          fxlearn demo_utf8_names=1
one settings-fx-learn-modifier-layers 1287 430 main settings "$FOLD" fxlearn demo_utf8_names=1
one settings-favourites         1287 430 main settings "$CLEARED"  favourites
one settings-selection-sets     1287 430 main settings ""          selectionsets
one settings-sticky-pot         1287 430 main settings ""          stickypot
one settings-parameter-groups   1287 430 main settings ""          parametergroups
one settings-exchange           1287 430 main settings ""          exchange
one settings-manual             1287 848 -    settings ""          manual
one settings-about              1287 430 main settings ""          about
one settings-search             1000 357 -    settings "$SEARCH"   modes modes_subtab=2 demo_totalreaper=1

# ── Learn-HUD (its window opens at 920 x 720) ────────────────────────────────
one hud-channel-strip-list                920 720 - hud ""                hud hud_imgui_view=list
one hud-channel-strip                     920 720 - hud ""                hud hud_imgui_view=mockup hud_imgui_params=1
one hud-channel-strip-rightclick-pot      920 720 - hud "$(ctx cs_6)"     hud hud_imgui_view=mockup hud_imgui_params=1
one hud-channel-strip-rightclick-advanced 920 720 - hud ""                hud hud_imgui_view=mockup hud_imgui_params=1 debug_hud=curve:uc1:28
one hud-bus-comp                          920 720 - hud ""                hud hud_imgui_view=mockup hud_imgui_params=1 debug_hud=tab:bc
one hud-uf8                               920 720 - hud ""                hud hud_imgui_view=mockup debug_hud=tab:uf8
one hud-uf8-rightclick-pot                920 720 - hud "$(ctx vpot_2)"   hud hud_imgui_view=mockup debug_hud=tab:uf8
one hud-uf8-rightclick-softkey            920 720 - hud "$(ctx tsk_2)"    hud hud_imgui_view=mockup debug_hud=tab:uf8
one hud-uf1                               920 720 - hud ""                hud hud_imgui_view=mockup debug_hud=tab:uf1
wait
rm -rf "$TMP"
