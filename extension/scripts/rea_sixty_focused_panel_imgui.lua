-- @description Rea-Sixty — Focused-track panel (ReaImGui spike, frameless, place-anywhere)
-- @author Störsender
-- @version 0.1.0
-- @provides [main] .
-- @about
--   THE frameless focused-track panel: surface-focused track + active CS / BC
--   plug-in + last-touched param, driven by the focused_panel_* ExtState keys,
--   rendered as a real **ReaImGui** window.
--
--   It began (2026-06-16) as a parallel spike next to a JS_Composite-based
--   rea_sixty_focused_panel.lua. That original is gone, and the extension
--   DELETES it from the user's Scripts folder on load (reasixty_cleanupLegacyLua
--   in main.cpp). This file is the only version; the `_imgui` suffix is
--   historical.
--
--   Why the old one had to go: the JS_Composite panel can only host on titled
--   windows and turns the
--   arrange / TCP / ruler BLACK on macOS, so it can't be placed everywhere.
--   A ReaImGui frameless window is a real top-level OS window — drag it ANYWHERE,
--   over the arrange, over the TCP, onto a second monitor. No host-window
--   gymnastics, no black-out. Modelled on TK_TRANSPORT's window setup
--   (NoTitleBar | TopMost, no NoMove, no per-frame SetNextWindowPos).
--
--   Position + size persist under their own keys (focused_panel_imgui_*), kept
--   distinct from the plain focused_panel_* option keys above. Reads the data
--   the extension publishes: overlay / overlay_focus / overlay_param_cs|bc.
--
--   Run to start; run again (or untick) to stop. Requires ReaImGui (>= 0.9).

local SECT   = "rea_sixty"
local RUNKEY = "focused_panel_imgui_running"

local _, _, sectionID, cmdID = reaper.get_action_context()

-- Single-instance toggle (same pattern as the composite panel).
if reaper.GetExtState(SECT, RUNKEY) == "1" then
  reaper.SetExtState(SECT, RUNKEY, "0", false)
  return
end
reaper.SetExtState(SECT, RUNKEY, "1", false)

local function setToggle(on)
  if sectionID and cmdID and sectionID >= 0 then
    reaper.SetToggleCommandState(sectionID, cmdID, on and 1 or 0)
    reaper.RefreshToolbar2(sectionID, cmdID)
  end
end
setToggle(true)

if not reaper.ImGui_CreateContext then
  reaper.MB("This spike needs ReaImGui (ReaScript ImGui API).\n\n"
    .. "Install via ReaPack: 'ReaImGui: ReaScript binding for Dear ImGui'.",
    "Rea-Sixty Focused Panel (ImGui)", 0)
  reaper.SetExtState(SECT, RUNKEY, "0", false)
  setToggle(false)
  return
end

------------------------------------------------------------------------
-- Small helpers
------------------------------------------------------------------------
local function num(key, dflt)
  local v = tonumber(reaper.GetExtState(SECT, key))
  return v or dflt
end

-- British/American spelling — mirrors the composite panel's sp() (ExtState
-- "ui_spelling": "1" = American "color", else British "colour").
local function sp(uk, us)
  return (reaper.GetExtState(SECT, "ui_spelling") == "1") and us or uk
end

-- Stored colours are 0xRRGGBB; ImGui wants 0xRRGGBBAA. SAME keys/defaults as the
-- composite panel so both stay colour-synced (overlay_cs_col / overlay_bc_col).
local function rgba(rgb, a)
  return ((rgb & 0xFFFFFF) << 8) | (a or 0xFF)
end
local function csRgb() return math.floor(num("overlay_cs_col", 0xFFFF00)) & 0xFFFFFF end
local function bcRgb() return math.floor(num("overlay_bc_col", 0xFF0000)) & 0xFFFFFF end

------------------------------------------------------------------------
-- Focused-track data — ported verbatim from rea_sixty_focused_panel.lua
------------------------------------------------------------------------
local function readActive()
  local raw = reaper.GetExtState(SECT, "overlay")
  if raw == "" then return {} end
  local byGuid = {}
  for guid, cs, bc in raw:gmatch("({[%x%-]+}),(%-?%d+),(%-?%d+)") do
    byGuid[guid] = { cs = tonumber(cs), bc = tonumber(bc) }
  end
  return byGuid
end

-- Interactive favourite back-channel (Phase 4c). The panel writes commands to
-- "focused_panel_cmd"; the extension drains them (favmode / favset_cs_track / favset_bc_track).
local function sendPanelCmd(s) reaper.SetExtState(SECT, "focused_panel_cmd", s, false) end

-- "overlay_fav" = "<csOwn><bcOwn>\t<CS set>\t<BC set>" (own per domain; set empty
-- = base favourites). Returns csOwn, bcOwn, csSet, bcSet.
local function readFav()
  local raw = reaper.GetExtState(SECT, "overlay_fav")
  local own, cs, bc = raw:match("^(%d%d)\t([^\t]*)\t(.*)$")
  own = own or "00"
  return own:sub(1, 1) == "1", own:sub(2, 2) == "1", cs or "", bc or ""
end

-- "overlay_cs_sets" / "overlay_bc_sets" = newline-separated set names.
local function readSets(key)
  local out = {}
  for line in reaper.GetExtState(SECT, key):gmatch("[^\n]+") do
    out[#out + 1] = line
  end
  return out
end

local function findTrackByGuid(guid)
  if not guid or guid == "" then return nil end
  local m = reaper.GetMasterTrack(0)
  if m and reaper.GetTrackGUID(m) == guid then return m, true end
  for i = 0, reaper.CountTracks(0) - 1 do
    local tr = reaper.GetTrack(0, i)
    if tr and reaper.GetTrackGUID(tr) == guid then return tr, false end
  end
  return nil
end

local function trackLabel(tr, isMaster)
  if isMaster then return "Master" end
  local _, nm = reaper.GetTrackName(tr)
  if not nm or nm == "" then return "Track" end
  return nm
end

local function isVowel(c)
  c = c:lower()
  return c == "a" or c == "e" or c == "i" or c == "o" or c == "u"
end

local function smartAbbrev(src, maxLen)
  if not src or maxLen <= 0 or #src <= maxLen then return src end
  local tokens = {}
  for tok in src:gmatch("[^%s%-_/]+") do tokens[#tokens + 1] = tok end
  if #tokens == 0 then return src:sub(1, maxLen) end
  local joined = table.concat(tokens)
  if #joined <= maxLen then return joined end
  local abbr = {}
  for _, t in ipairs(tokens) do
    if #t >= 2 and #t <= 4 and t:match("^%u+$") then
      abbr[#abbr + 1] = t
    else
      local a = {}
      for i = 1, #t do
        local c = t:sub(i, i)
        if i == 1 or not isVowel(c) then a[#a + 1] = c end
      end
      if #a == 0 then a[1] = t:sub(1, 1) end
      abbr[#abbr + 1] = table.concat(a)
    end
  end
  joined = table.concat(abbr)
  if #joined <= maxLen then return joined end
  for k, a in ipairs(abbr) do
    local c = {}
    for i = 1, #a do
      local ch = a:sub(i, i)
      local letter = ch:match("%a") ~= nil
      if not (#c > 0 and c[#c] == ch and letter and not isVowel(ch)) then
        c[#c + 1] = ch
      end
    end
    abbr[k] = table.concat(c)
  end
  joined = table.concat(abbr)
  if #joined <= maxLen then return joined end
  return joined:sub(1, maxLen)
end

local function trackDisplay(name)
  if not name then return nil end
  if reaper.GetExtState(SECT, "focused_panel_trackname") == "0" then return nil end
  if reaper.GetExtState(SECT, "focused_panel_track_abbr") == "1" then
    return smartAbbrev(name, math.max(1, math.floor(num("focused_panel_track_len", 8))))
  end
  return name
end

local function trackNameRgb(tr)
  if not tr then return nil end
  if reaper.GetExtState(SECT, "focused_panel_track_color") ~= "1" then return nil end
  local nat = reaper.GetTrackColor(tr)
  if not nat or nat == 0 then return nil end
  local rr, gg, bb = reaper.ColorFromNative(nat)
  return ((rr & 0xFF) << 16) | ((gg & 0xFF) << 8) | (bb & 0xFF)
end

------------------------------------------------------------------------
-- FX short-name resolution, BY PLUG-IN KEY (Frank 2026-12-09), never by a word
-- in the name: another maker's "Channel Strip 2" is not SSL's.
--   (1) the extension publishes "key\tshort|" for every built-in and every
--       learned map with a short name (ExtState plugin_key_shorts). A built-in's
--       short starts with '*' and gets this panel's own wording below.
--   (2) SSL's other channel strips / bus compressors: SSL's vendor tag " (SSL)"
--       plus the product word.
--   (3) generic cleanup: strip "VST3:"/"AU:" prefix + "(vendor)" suffix.
-- The key is computed exactly like uf8::pluginKeyFrom (PluginMap.cpp).
------------------------------------------------------------------------
local BUILTIN_PANEL_SHORT = {
  ["CS 2"] = "CS2", ["BC 2"] = "BC2", ["L-BC"] = "BC", ["32C"] = "CS",
}

local keyShorts, keyShorts_raw = {}, nil

local function loadKeyShorts()
  local raw = reaper.GetExtState(SECT, "plugin_key_shorts")
  if raw == keyShorts_raw then return end
  keyShorts_raw = raw
  local t = {}
  for rec in raw:gmatch("([^|]+)") do
    local k, sh = rec:match("^(.-)\t(.*)$")
    if k and k ~= "" and sh and sh ~= "" then t[k] = sh end
  end
  keyShorts = t
end

local function pluginKey(tr, fx)
  if not tr or not fx or fx < 0 then return nil end
  local okT, ty = reaper.TrackFX_GetNamedConfigParm(tr, fx, "fx_type")
  if not okT or not ty or ty == "" then return nil end
  ty = ty:gsub("^%s+", ""):gsub("%s+$", "")
  if #ty > 1 and ty:sub(-1) == "i" then ty = ty:sub(1, -2) end
  local _, ident = reaper.TrackFX_GetNamedConfigParm(tr, fx, "fx_ident")
  ident = (ident or ""):gsub("^%s+", ""):gsub("%s+$", "")
  local body
  if ty == "AU" then
    local _, au = reaper.TrackFX_GetNamedConfigParm(tr, fx, "au_ids")
    body = (au or ""):gsub("^%s+", ""):gsub("%s+$", "")
    if body == "" then body = ident end
  elseif ty == "VST3" then
    body = ident:match("{([^{]*)$") or ident
    body = body:gsub("}$", "")
  elseif ty == "JS" or ty == "CLAP" then
    body = ident
  else
    body = ident:match("<([^<]*)$") or ident
  end
  if body == "" then return nil end
  return ty .. ":" .. body
end

local function shortName(raw, key)
  if not raw or raw == "" then return raw end
  loadKeyShorts()
  local sh = key and keyShorts[key]
  if sh then
    if sh:sub(1, 1) ~= "*" then return sh end
    local b = BUILTIN_PANEL_SHORT[sh:sub(2)]
    if b then return b end
    -- other built-ins: the generic cleanup below, as before
  elseif raw:find(" (SSL)", 1, true) then
    if raw:find("Bus Compressor 2", 1, true) then return "BC2" end
    if raw:find("Channel Strip 2", 1, true)  then return "CS2" end
    if raw:find("Bus Compressor", 1, true)   then return "BC" end
    if raw:find("Channel Strip", 1, true)    then return "CS" end
  end
  local nm = raw:gsub("^%u%u+%d*i?:%s*", "")
  nm = nm:gsub("%s*%([^()]-%)%s*$", "")
  return nm
end

-- Insert-list active marker, stripped so a renamed FX doesn't show the
-- decoration. Must stay in step with kInsertMarkers_ in main.cpp.
local INSERT_MARKERS = { "\226\150\182 ", "\226\151\137CS ", "\226\151\137BC ", "[*] " }

local function stripInsertMarker(s)
  for _, m in ipairs(INSERT_MARKERS) do
    if s:sub(1, #m) == m then return s:sub(#m + 1) end
  end
  return s
end

local function fxLabel(tr, fxIdx)
  if not tr or not fxIdx or fxIdx < 0 then return nil end
  -- A USER RENAME WINS over the factory name — same precedence the surfaces
  -- use (fxUserRename_ → instanceLabel_ on UF8/UC1/UF1). TrackFX_GetFXName
  -- returns the factory name regardless of the rename, so asking only that
  -- left this panel showing the original while every surface showed the
  -- rename (Frank 2026-08-12). Not run through shortName(): the rename is
  -- the user's own wording, with no "VST3:" prefix or vendor tail to trim.
  local okRn, rn = reaper.TrackFX_GetNamedConfigParm(tr, fxIdx, "renamed_name")
  if okRn and rn and rn ~= "" then return stripInsertMarker(rn) end
  local _, nm = reaper.TrackFX_GetFXName(tr, fxIdx, "")
  if not nm or nm == "" then return nil end
  return shortName(nm, pluginKey(tr, fxIdx))
end

local function findActiveBc(byGuid)
  for guid, a in pairs(byGuid) do
    if a.bc and a.bc >= 0 then return guid, a.bc end
  end
  return nil
end

local function paramStr(key)
  local raw = reaper.GetExtState(SECT, key)
  if not raw or raw == "" then return nil, nil end
  local n, v = raw:match("^(.-)\t(.*)$")
  if not n then n = raw end
  return n, v
end

------------------------------------------------------------------------
-- ImGui context + font (recreate-on-change, like TK's font_needs_update)
------------------------------------------------------------------------
-- Docking MUST be enabled at context creation, else the window can't dock and
-- ImGui_GetWindowDockID always returns 0 — so dock state can never persist (the
-- bug Frank hit with the top toolbar docker). Proven pattern: rodilab Color
-- palette. Frank 2026-06-27.
local DOCK_CFG = reaper.ImGui_ConfigFlags_DockingEnable
  and reaper.ImGui_ConfigFlags_DockingEnable() or 0
local ctx  = reaper.ImGui_CreateContext('Rea-Sixty Focused Panel', DOCK_CFG)
-- ReaImGui v0.10: fonts are size-less objects; the size is supplied at PushFont
-- time, so we create+attach ONCE (2nd arg = style flags, not px) and just push a
-- different px each frame. (Pre-0.10 baked the size into CreateFont — if this
-- spike ever runs on an older ReaImGui, switch to recreate-on-change.)
local font = reaper.ImGui_CreateFont('sans-serif', 0)
reaper.ImGui_Attach(ctx, font)
local function fontPx()
  return math.max(8, math.floor(num("focused_panel_font", 18)))
end
local font_px = fontPx()

-- Restore saved position/size (own keys → coexists with composite panel).
local function loadRect()
  local raw = reaper.GetExtState(SECT, "focused_panel_imgui_rect")
  local x, y, w, h = raw:match("^(%-?%d+),(%-?%d+),(%d+),(%d+)$")
  if x then return tonumber(x), tonumber(y), tonumber(w), tonumber(h) end
  return nil
end
local function saveRect(x, y, w, h)
  reaper.SetExtState(SECT, "focused_panel_imgui_rect",
    string.format("%d,%d,%d,%d", x, y, w, h), true)
end

local restore_x, restore_y, restore_w, restore_h = loadRect()
local first_frame = true
local last_save_x, last_save_y, last_save_w, last_save_h
local g_contentW, g_contentH               -- last measured content size (centering)
local g_rowW     = {}   -- per-row measured width, keyed by the row's block ids
local g_rowTrace = {}   -- "ids=width" per row, this frame, for the tracer
-- in-panel mode-change flash state. mb_seq is seeded ONCE here from whatever is
-- already published, for the reason spelled out at its use below.
local mb_text, mb_until = "", 0
local mb_seq = (reaper.GetExtState(SECT, "mode_banner") or ""):match("^.-\t(%d+)$")

-- Dock state. ReaImGui dock id: 0 = floating, <0 = a REAPER docker cell. We
-- persist it under its own key and re-attach on first frame, so a docked panel
-- survives restart (the saved rect alone can't — it only restores a FLOATING
-- position). Guarded: older ReaImGui without the dock API stays floating-only.
local has_dock = DOCK_CFG ~= 0
  and reaper.APIExists("ImGui_SetNextWindowDockID")
  and reaper.APIExists("ImGui_GetWindowDockID")
local restore_dock  = tonumber(reaper.GetExtState(SECT, "focused_panel_imgui_dock")) or 0
-- Preferred docker to re-dock into when toggling float→dock (last one used; a
-- REAPER docker is a negative id). Kept separate so undocking to 0 doesn't lose it.
local dock_pref     = tonumber(reaper.GetExtState(SECT, "focused_panel_imgui_dockpref")) or -1
if dock_pref >= 0 then dock_pref = -1 end
local cur_dock      = restore_dock
local last_save_dock = restore_dock
local pending_dock  = nil   -- menu-requested dock id, applied on the next frame

------------------------------------------------------------------------
-- One CS/BC segment. Uses SameLine to lay out coloured runs on a row.
------------------------------------------------------------------------
-- Float/unfloat the FX window for a clicked plug-in name. idx = the REAL chain
-- index the extension publishes (overlay_idx_cs|bc), not the visual MCP slot.
local function toggleFxOpen(tr, idx)
  if not (tr and idx and idx >= 0) then return end
  if not reaper.ValidatePtr2(0, tr, "MediaTrack*") then return end
  if idx >= reaper.TrackFX_GetCount(tr) then return end
  reaper.TrackFX_Show(tr, idx, reaper.TrackFX_GetOpen(tr, idx) and 2 or 3)
end

local function segment(tag, tagRgb, name, pn, pv, trk, trkRgb, openTr, openIdx)
  local lit = name ~= nil
  local dim = lit and 0xB0B0BC or 0x6A6A74
  -- Track name position: before (default) or after the CS/BC tag+name+param.
  local after = reaper.GetExtState(SECT, "focused_panel_track_after") == "1"

  if trk ~= nil and not after then
    reaper.ImGui_TextColored(ctx, rgba(trkRgb or dim), (trk or "") .. "  ")
    reaper.ImGui_SameLine(ctx, 0, 0)
  end
  reaper.ImGui_TextColored(ctx, rgba(tagRgb), tag .. " ")
  reaper.ImGui_SameLine(ctx, 0, 0)
  reaper.ImGui_TextColored(ctx, rgba(lit and 0xEDEDF2 or 0x6A6A74),
    name or "\xE2\x80\x94")
  -- Click the plug-in name → float/unfloat its FX window (hand cursor = affordance).
  if lit and openTr and openIdx and openIdx >= 0
     and reaper.GetExtState(SECT, "focused_panel_open_click") ~= "0" then
    if reaper.ImGui_IsItemHovered(ctx) then
      reaper.ImGui_SetMouseCursor(ctx, reaper.ImGui_MouseCursor_Hand())
    end
    if reaper.ImGui_IsItemClicked(ctx) then toggleFxOpen(openTr, openIdx) end
  end
  if pn and pn ~= "" then
    reaper.ImGui_SameLine(ctx, 0, 0)
    reaper.ImGui_TextColored(ctx, rgba(0xA8C6F0), "   " .. pn)
    if pv and pv ~= "" then
      reaper.ImGui_SameLine(ctx, 0, 0)
      reaper.ImGui_TextColored(ctx, rgba(0x9A9AA2), " " .. pv)
    end
  end
  if trk ~= nil and after then
    reaper.ImGui_SameLine(ctx, 0, 0)
    reaper.ImGui_TextColored(ctx, rgba(trkRgb or dim), "  " .. (trk or ""))
  end
end

------------------------------------------------------------------------
-- Optional extra elements (toggled via the context menu → Elements).
------------------------------------------------------------------------
local function runAction(cmdName)
  local id = reaper.NamedCommandLookup(cmdName)
  if id ~= 0 then reaper.Main_OnCommand(id, 0) end
end

-- Watch the extension's mode-change seq; flash the new label for a couple of
-- seconds. Polled every frame so enabling the flash later never replays an old
-- change, and a panel started mid-session syncs the baseline silently.
local function pollModeBanner()
  local raw = reaper.GetExtState(SECT, "mode_banner")
  local text, seq = raw:match("^(.-)\t(%d+)$")
  if not seq then return end
  -- ⛔ No baseline-on-first-poll here either: that ate the first genuine flash of
  -- the run, because on a fresh REAPER nothing is published until the first mode
  -- change — so the first change WAS the first poll. Seeded at script start
  -- instead, which still stops a restart from re-flashing the previous run's
  -- banner. Same bug, same fix, same day as rea_sixty_mode_banner.lua.
  if seq ~= mb_seq then
    mb_seq, mb_text = seq, text or ""
    mb_until = reaper.time_precise() + math.max(0.3, num("mode_banner_secs", 2.0))
  end
end

-- Persistent current-mode state: "mode_state" =
-- "<sel>\t<enc>\t<uf1 enc>\t<jog>\t<uf8 bank>".
-- Fields are appended, never reordered, so a panel running against an older
-- extension just gets nil for the ones that build never published.
local function modeState()
  local raw = reaper.GetExtState(SECT, "mode_state")
  if raw == "" then return nil end
  local f = {}
  for s in (raw .. "\t"):gmatch("(.-)\t") do f[#f + 1] = s end
  return f
end

-- One dimmed label + its value, the look every mode element shares.
local function labelled(label, value)
  reaper.ImGui_TextColored(ctx, rgba(0x8890A0), label .. " ")
  reaper.ImGui_SameLine(ctx, 0, 0)
  reaper.ImGui_TextColored(ctx, rgba(0xC8D0E0), value)
end

-- ⇨ ONE FIXED WIDTH FOR EVERY DROP-DOWN IN THIS PANEL. The readouts used to be
-- plain text, so the panel re-flowed on every mode change and whatever sat to the
-- right of them moved under the mouse (Frank 2026-09-02). A combo of a fixed
-- width does not care how long "Instance Scroll (all)" is.
local COMBO_W = 168

-- "<activeIdx>;<name>\t<builtin>;…" — the extension publishes both mode rings in
-- this shape. The builtin travels with the row rather than being derived here:
-- the mode → builtin mapping lives once, in main.cpp.
local function readModeList(key)
  local raw = reaper.GetExtState(SECT, key)
  if raw == "" then return nil end
  local parts = {}
  for seg in (raw .. ";"):gmatch("(.-);") do parts[#parts + 1] = seg end
  local active = tonumber(parts[1] or "-1") or -1
  local list = {}
  for i = 2, #parts do
    local f = {}
    for x in (parts[i] .. "\t"):gmatch("(.-)\t") do f[#f + 1] = x end
    if f[1] and f[1] ~= "" then
      list[#list + 1] = { name = f[1], builtin = f[2] or "" }
    end
  end
  return list, active
end

-- One mode drop-down. Picking the row you are already on does nothing: the UF8
-- builtins all toggle, so re-firing one would drop you to the default. Picking a
-- row that has no payload (Select / Channel Select) fires the ACTIVE row's
-- instead, which is exactly what toggling off means.
--
-- `prefix` is what the payload gets sent under, "mode;" by default — the UF8
-- rings and the UF1 jog ring carry a builtin name there. The UF1 ENCODER ring
-- carries a mode number instead and comes with "uf1enc;", because those modes
-- have REAPER actions but no builtins of their own. The row's payload is
-- whatever the extension put in field 2; this end never decides what it means.
local function drawModeCombo(label, key, fallback, prefix)
  prefix = prefix or "mode;"
  local list, active = readModeList(key)
  if not list or #list == 0 then
    if fallback and fallback ~= "" then labelled(label, fallback) end
    return
  end
  local cur = (active >= 0 and list[active + 1]) and list[active + 1].name or "—"
  reaper.ImGui_TextColored(ctx, rgba(0x8890A0), label .. " ")
  reaper.ImGui_SameLine(ctx, 0, 0)
  reaper.ImGui_SetNextItemWidth(ctx, COMBO_W)
  if reaper.ImGui_BeginCombo(ctx, "##" .. key, cur) then
    for i, m in ipairs(list) do
      local isCur = (i == active + 1)
      if reaper.ImGui_Selectable(ctx, m.name .. "##" .. key .. i, isCur) and not isCur then
        local b = m.builtin
        if b == "" and active >= 0 and list[active + 1] then
          b = list[active + 1].builtin        -- toggle the active one off
        end
        if b ~= "" then sendPanelCmd(prefix .. b) end
      end
    end
    reaper.ImGui_EndCombo(ctx)
  end
end

local function drawModeIndicator()
  local f = modeState()
  drawModeCombo("Sel", "uf8_selmodes", f and f[1])
  reaper.ImGui_SameLine(ctx, 0, font_px)
  drawModeCombo("Enc", "uf8_encmodes", f and f[2])
end

-- The UF1's channel encoder runs its OWN mode ring, not the UF8's — hence its own
-- element rather than a second value on the line above (Frank 2026-08-26).
-- A drop-down since 2026-09-09, in the same style as Sel and Enc above: the ring
-- is scrolled blind under a held key, so being able to go straight to a mode is
-- worth more here than anywhere. mode_state's field 3 is the fallback for an
-- extension too old to publish the list.
local function drawUf1Enc()
  local f = modeState()
  drawModeCombo("UF1 Enc", "uf1_encmodes", f and f[3], "uf1enc;")
end

-- The UF1 jog wheel's mode ring (Playhead / Scrub / Items / Envelope / Razor Edit /
-- Fades). Same drop-down, and its rows carry builtins, so the default prefix does.
local function drawJog()
  local f = modeState()
  drawModeCombo("Jog", "uf1_jogmodes", f and f[4])
end

-- Every UF8 soft-key bank there is, as a drop-down you can jump with. The UF8 has
-- no display to announce a bank switch on the way the UF1 writes it across its
-- time field, so this and the mode-change banner are the two places it can be
-- seen — and here you can also go somewhere.
--
-- "uf8_banks" = "<activeIdx>;<layer>\t<quick>\t<sub>\t<name>\t<set>;…". Semicolons
-- separate entries, tabs separate fields, never a newline. The extension lists
-- the banks that hold something, plus the one you are on even if it is empty, and
-- rebuilds it about once a second. <set> is 0 for Plain and 1 for Shift: a bank
-- has two full sets and each can carry its own name, so both are listed, and the
-- set travels back with the jump so the extension can pin it.
local function readUf8Banks()
  local raw = reaper.GetExtState(SECT, "uf8_banks")
  if raw == "" then return nil end
  local parts = {}
  for seg in (raw .. ";"):gmatch("(.-);") do parts[#parts + 1] = seg end
  local active = tonumber(parts[1] or "-1") or -1
  local list = {}
  for i = 2, #parts do
    local f = {}
    for x in (parts[i] .. "\t"):gmatch("(.-)\t") do f[#f + 1] = x end
    if #f >= 4 then
      list[#list + 1] = { l = f[1], q = f[2], sb = f[3], name = f[4],
                          set = tonumber(f[5] or "0") or 0 }
    end
  end
  return list, active
end

local function drawUf8Bank()
  local list, active = readUf8Banks()
  -- Before the first publish, or with nothing to list, fall back to the plain
  -- readout from mode_state so the element is never an empty box.
  if not list or #list == 0 then
    local f = modeState()
    if not f or not f[5] or f[5] == "" then return end
    labelled("UF8 SK-Bank", f[5])
    return
  end
  -- Every row is just its name, and every row is a Plain bank. Shift rows were
  -- listed for a day and taken out again: picking one could not reliably put the
  -- surface on that set. Hold the modifier to reach it, as before.
  local cur = (active >= 0 and list[active + 1]) and list[active + 1].name
              or "(none)"
  reaper.ImGui_TextColored(ctx, rgba(0x8890A0), "UF8 SK-Bank ")
  reaper.ImGui_SameLine(ctx, 0, 0)
  reaper.ImGui_SetNextItemWidth(ctx, COMBO_W)
  if reaper.ImGui_BeginCombo(ctx, "##u8bank", cur) then
    for i, b in ipairs(list) do
      if reaper.ImGui_Selectable(ctx, b.name .. "##u8b" .. i, i == active + 1) then
        sendPanelCmd("u8bank;" .. b.l .. ";" .. b.q .. ";" .. b.sb .. ";" .. b.set)
      end
    end
    reaper.ImGui_EndCombo(ctx)
  end
end

local function drawButtons()
  if reaper.ImGui_Button(ctx, "Settings") then runAction("_REASIXTY_TOGGLE_SETTINGS") end
  reaper.ImGui_SameLine(ctx, 0, math.max(4, font_px * 0.5))
  if reaper.ImGui_Button(ctx, "HUD") then runAction("_REASIXTY_LEARN_HUD_TOGGLE") end
end

local function drawCycle()
  local function pair(label, prevCmd, nextCmd)
    reaper.ImGui_TextColored(ctx, rgba(0x9A9AA2), label .. " ")
    reaper.ImGui_SameLine(ctx, 0, 0)
    if reaper.ImGui_Button(ctx, "\xE2\x97\x80##p" .. label) then runAction(prevCmd) end
    reaper.ImGui_SameLine(ctx, 0, 2)
    if reaper.ImGui_Button(ctx, "\xE2\x96\xB6##n" .. label) then runAction(nextCmd) end
  end
  pair("CS", "_REASIXTY_CS_CYCLE_PREV", "_REASIXTY_CS_CYCLE_NEXT")
  reaper.ImGui_SameLine(ctx, 0, font_px)
  pair("BC", "_REASIXTY_BC_CYCLE_PREV", "_REASIXTY_BC_CYCLE_NEXT")
end

------------------------------------------------------------------------
-- Element ordering. Blocks render in a user-defined order, inline (one row) by
-- default; a block flagged "new line" starts a fresh row. Arrange mode shows a
-- drag grip per block so the order can be rearranged by dragging. Frank 2026-06-27.
------------------------------------------------------------------------
local BLOCK_IDS = { "cs", "bc", "fav", "mode", "uf1enc", "jog", "u8bank", "cycle", "buttons" }

-- One-shot migration off the old "oneline" mode.
--
-- There used to be two ways to start a new row, on two different levels: the
-- per-block ↵ break (between blocks) and "oneline" (inside the params block,
-- between CS and BC). Two switches, two places, one idea. CS and BC are now
-- ordinary blocks, so "two lines" is just a break before `bc` — the same
-- gesture as everywhere else. Runs once, then the old keys are never read.
local function migrateOneLine()
  if reaper.GetExtState(SECT, "focused_panel_rowmigrated") == "1" then return end
  local order  = reaper.GetExtState(SECT, "focused_panel_order")
  local breaks = reaper.GetExtState(SECT, "focused_panel_breaks")
  -- "params" held CS and BC together and kept its place in the order.
  if order ~= "" and order:find("params", 1, true) then
    reaper.SetExtState(SECT, "focused_panel_order",
                       (order:gsub("params", "cs,bc")), true)
  end
  -- oneline off (or unset, which used to mean two lines) → break before BC.
  if reaper.GetExtState(SECT, "focused_panel_oneline") ~= "1"
     and not breaks:find("bc", 1, true) then
    reaper.SetExtState(SECT, "focused_panel_breaks",
                       breaks == "" and "bc" or (breaks .. ",bc"), true)
  end
  reaper.SetExtState(SECT, "focused_panel_rowmigrated", "1", true)
end
migrateOneLine()
local has_dnd = reaper.APIExists("ImGui_BeginDragDropSource")
  and reaper.APIExists("ImGui_AcceptDragDropPayload")

-- Saved order, sanitised: known ids only, no dups, with any newly-added block
-- appended so it can never go missing.
local function parseOrder()
  local seen, out = {}, {}
  for id in reaper.GetExtState(SECT, "focused_panel_order"):gmatch("[^,]+") do
    for _, k in ipairs(BLOCK_IDS) do
      if k == id and not seen[id] then out[#out + 1] = id; seen[id] = true end
    end
  end
  for _, k in ipairs(BLOCK_IDS) do
    if not seen[k] then out[#out + 1] = k end
  end
  return out
end

local function saveOrder(order)
  reaper.SetExtState(SECT, "focused_panel_order", table.concat(order, ","), true)
end

local function breakSet()
  local s = {}
  for id in reaper.GetExtState(SECT, "focused_panel_breaks"):gmatch("[^,]+") do s[id] = true end
  return s
end

local function toggleBreak(id)
  local s = breakSet(); s[id] = (not s[id]) or nil
  local out = {}
  for _, k in ipairs(BLOCK_IDS) do if s[k] then out[#out + 1] = k end end
  reaper.SetExtState(SECT, "focused_panel_breaks", table.concat(out, ","), true)
end

-- Move `src` to just before `dst`, persist.
local function moveBefore(order, src, dst)
  if src == dst then return end
  local out = {}
  for _, id in ipairs(order) do if id ~= src then out[#out + 1] = id end end
  local res = {}
  for _, id in ipairs(out) do
    if id == dst then res[#res + 1] = src end
    res[#res + 1] = id
  end
  saveOrder(res)
end

local function drawContent()
  local byGuid = readActive()
  local fGuid  = reaper.GetExtState(SECT, "overlay_focus")
  local ftr, fMaster = findTrackByGuid(fGuid)
  local fa = byGuid[fGuid]
  local csTrk  = ftr and trackDisplay(trackLabel(ftr, fMaster)) or nil
  -- Plug-in name comes from the extension (correct chain index + rename-safe),
  -- NOT from fxLabel(slot) — the overlay body carries the visual slot, which
  -- mis-indexed GetFXName when the chain had gaps. Frank 2026-06-26.
  local csIdent = reaper.GetExtState(SECT, "overlay_name_cs")
  local csName = (csIdent ~= "")
    and shortName(csIdent, reaper.GetExtState(SECT, "overlay_key_cs")) or nil
  local csTrkCol = trackNameRgb(ftr)

  local bcGuid, bcIdx = findActiveBc(byGuid)
  local btr, bMaster = nil, false
  if bcGuid then btr, bMaster = findTrackByGuid(bcGuid) end
  local bcTrk  = btr and trackDisplay(trackLabel(btr, bMaster)) or nil
  local bcIdent = reaper.GetExtState(SECT, "overlay_name_bc")
  local bcName = (bcIdent ~= "")
    and shortName(bcIdent, reaper.GetExtState(SECT, "overlay_key_bc")) or nil
  local bcTrkCol = trackNameRgb(btr)

  local csPN, csPV = paramStr("overlay_param_cs")
  local bcPN, bcPV = paramStr("overlay_param_bc")

  -- Real chain index (click-to-open), published by the extension.
  local csOpenIdx = tonumber(reaper.GetExtState(SECT, "overlay_idx_cs"))
  local bcOpenIdx = tonumber(reaper.GetExtState(SECT, "overlay_idx_bc"))

  -- Favourite controls (Phase 4c) — copy/own toggle + per-track set picker,
  -- each independently shown (Layout → Favourites), positioned on their own
  -- line or inline before/after the CS/BC parameter line. Frank 2026-06-26.
  local showMode = reaper.GetExtState(SECT, "focused_panel_fav_mode") == "1"
  local showSet  = reaper.GetExtState(SECT, "focused_panel_fav_set")  == "1"
  local anyFav = showMode or showSet

  local function drawFav()
    local csOwn, bcOwn, curCs, curBc = readFav()
    local drew = false
    if showMode then
      -- Per-domain copy/own (Frank 2026-06-26). Full ImGui_Button so the height
      -- matches the set combo.
      if reaper.ImGui_Button(ctx, csOwn and "CS: Own" or "CS: Copy") then
        sendPanelCmd("favmode;cs;" .. (csOwn and "0" or "1"))
      end
      reaper.ImGui_SameLine(ctx, 0, font_px)
      if reaper.ImGui_Button(ctx, bcOwn and "BC: Own" or "BC: Copy") then
        sendPanelCmd("favmode;bc;" .. (bcOwn and "0" or "1"))
      end
      drew = true
    end
    if showSet then
      -- CS and BC sets are assigned independently (Frank 2026-06-26).
      local function setCombo(label, key, curVal, cmd)
        if drew then reaper.ImGui_SameLine(ctx, 0, font_px) end
        reaper.ImGui_SetNextItemWidth(ctx, 150)
        local preview = label .. ": " .. ((curVal ~= "" and curVal) or "(base)")
        if reaper.ImGui_BeginCombo(ctx, "##fav_" .. label, preview) then
          if reaper.ImGui_Selectable(ctx, "(Base Favourites)", curVal == "") then
            sendPanelCmd(cmd .. ";")
          end
          for _, nm in ipairs(readSets(key)) do
            if reaper.ImGui_Selectable(ctx, nm, curVal == nm) then
              sendPanelCmd(cmd .. ";" .. nm)
            end
          end
          reaper.ImGui_EndCombo(ctx)
        end
        drew = true
      end
      setCombo("CS", "overlay_cs_sets", curCs, "favset_cs_track")
      setCombo("BC", "overlay_bc_sets", curBc, "favset_bc_track")
    end
  end

  -- CS and BC are ordinary blocks now, each on its own. Whether they share a row
  -- is the same ↵-break question as for every other block, so "one line / two
  -- lines" stopped being a mode of its own (see migrateOneLine).
  local showParams = reaper.GetExtState(SECT, "focused_panel_params") ~= "0"
  local function drawCs()
    segment("CS", csRgb(), csName, csPN, csPV, csTrk, csTrkCol, ftr, csOpenIdx)
  end
  local function drawBc()
    segment("BC", bcRgb(), bcName, bcPN, bcPV, bcTrk, bcTrkCol, btr, bcOpenIdx)
  end

  -- Block registry: id → render fn + whether it shows this frame.
  local blocks = {
    cs      = { draw = drawCs,            show = showParams },
    bc      = { draw = drawBc,            show = showParams },
    fav     = { draw = drawFav,           show = anyFav },
    mode    = { draw = drawModeIndicator, show = reaper.GetExtState(SECT, "focused_panel_mode")    == "1" },
    uf1enc  = { draw = drawUf1Enc,        show = reaper.GetExtState(SECT, "focused_panel_uf1enc")  == "1" },
    jog     = { draw = drawJog,           show = reaper.GetExtState(SECT, "focused_panel_jog")     == "1" },
    u8bank  = { draw = drawUf8Bank,       show = reaper.GetExtState(SECT, "focused_panel_u8bank")  == "1" },
    cycle   = { draw = drawCycle,         show = reaper.GetExtState(SECT, "focused_panel_cycle")   == "1" },
    buttons = { draw = drawButtons,       show = reaper.GetExtState(SECT, "focused_panel_buttons") == "1" },
  }

  -- Transient mode-change flash sits above the flow (not reorderable). It is a
  -- row like any other as far as placement goes, so it centres with the rest —
  -- a banner pinned left over centred rows is the thing "centre everything"
  -- means to stop seeing.
  pollModeBanner()
  if reaper.GetExtState(SECT, "focused_panel_banner") == "1"
     and reaper.time_precise() < mb_until and mb_text ~= "" then
    local bw = reaper.ImGui_CalcTextSize(ctx, mb_text)
    local aw = reaper.ImGui_GetContentRegionAvail(ctx)
    local bx = reaper.ImGui_GetCursorPosX(ctx)
    if reaper.GetExtState(SECT, "focused_panel_center_h") == "1" and bw < aw then
      reaper.ImGui_SetCursorPosX(ctx, bx + math.floor((aw - bw) * 0.5))
    end
    reaper.ImGui_TextColored(ctx, rgba(0x70E0A0), mb_text)
  end

  -- ROWS ARE A REAL THING. The ordered blocks are partitioned at the breaks
  -- BEFORE anything is drawn, so each row can be measured and placed on its own.
  --
  -- ⛔ This replaces a single centering offset for the whole block of rows, which
  -- is why "centre horizontally" looked like it did nothing: the offset came from
  -- ONE width — the widest row's — so only that row ever sat in the middle and
  -- every other row hung off its left edge. It is also where the wobble came
  -- from: one shared width means any content anywhere changing width moved EVERY
  -- row by half the difference. One row breathing, six rows twitching. Per-row
  -- placement makes a row move only for its own content. Frank 2026-09-18.
  local arrange = has_dnd and reaper.GetExtState(SECT, "focused_panel_arrange") == "1"
  local order   = parseOrder()
  local brk     = breakSet()

  local rows, cur = {}, nil
  for _, id in ipairs(order) do
    local b = blocks[id]
    if b and b.show then
      if cur == nil or brk[id] then cur = {}; rows[#rows + 1] = cur end
      cur[#cur + 1] = id
    end
  end

  local centerH = reaper.GetExtState(SECT, "focused_panel_center_h") == "1"
  local availW  = reaper.ImGui_GetContentRegionAvail(ctx)
  local baseX   = reaper.ImGui_GetCursorPosX(ctx)
  g_rowTrace    = {}

  for _, row in ipairs(rows) do
    -- Keyed by the row's own blocks, not by its index: reordering then keeps
    -- each row's measurement instead of handing it the neighbour's.
    local key = table.concat(row, ",")
    local rw  = g_rowW[key]
    if centerH and rw and rw < availW then
      -- floor: a fractional origin makes text shimmer on every redraw.
      reaper.ImGui_SetCursorPosX(ctx, baseX + math.floor((availW - rw) * 0.5))
    end
    reaper.ImGui_BeginGroup(ctx)
    for bi, id in ipairs(row) do
      local b = blocks[id]
      if bi > 1 then reaper.ImGui_SameLine(ctx, 0, font_px) end
      reaper.ImGui_PushID(ctx, id)
      if arrange then
        reaper.ImGui_Button(ctx, "\xE2\xA0\xBF")        -- ⠿ drag grip
        if reaper.ImGui_BeginDragDropSource(ctx) then
          reaper.ImGui_SetDragDropPayload(ctx, "FP_BLOCK", id)
          reaper.ImGui_Text(ctx, id)
          reaper.ImGui_EndDragDropSource(ctx)
        end
        if reaper.ImGui_BeginDragDropTarget(ctx) then
          local ok, payload = reaper.ImGui_AcceptDragDropPayload(ctx, "FP_BLOCK")
          if ok and payload and payload ~= "" then moveBefore(order, payload, id) end
          reaper.ImGui_EndDragDropTarget(ctx)
        end
        reaper.ImGui_SameLine(ctx, 0, 2)
        -- Ticked = this block starts a new row.
        --
        -- ⛔ A CHECKBOX, not a glyph. This was "↵" and "→", and U+21B5 is not in
        -- the panel font, so half the column rendered as "?" (Frank, 2026-09-18).
        -- A checkbox is drawn from primitives — there is no glyph to be missing,
        -- at any font, any size — and ticked/unticked already means exactly what
        -- this toggle means.
        local rv = reaper.ImGui_Checkbox(ctx, "##nl", brk[id] and true or false)
        if rv then toggleBreak(id) end
        if reaper.ImGui_IsItemHovered(ctx) then
          reaper.ImGui_SetTooltip(ctx, "Start a new row here")
        end
        reaper.ImGui_SameLine(ctx, 0, 6)
        reaper.ImGui_BeginDisabled(ctx)
        b.draw()
        reaper.ImGui_EndDisabled(ctx)
      else
        b.draw()
      end
      reaper.ImGui_PopID(ctx)
    end
    reaper.ImGui_EndGroup(ctx)
    local w = reaper.ImGui_GetItemRectSize(ctx)
    g_rowW[key] = w
    g_rowTrace[#g_rowTrace + 1] = string.format("%s=%.1f", key, w)
  end
end

------------------------------------------------------------------------
-- Right-click menu — ported from the composite panel. Native modal dialogs
-- (GetUserInputs / GR_SelectColor) work fine from an ImGui defer loop. No
-- is_resize/is_redraw flags here: immediate mode re-reads ExtState every frame,
-- so every change applies on the next frame automatically.
------------------------------------------------------------------------
local function setFontSize()
  local ret, input = reaper.GetUserInputs("Panel font", 1,
    "Font size: (e.g. 18),extrawidth=40", tostring(fontPx()))
  if not ret then return end
  local fs = tonumber(input)
  if fs then
    reaper.SetExtState(SECT, "focused_panel_font", tostring(math.max(8, math.floor(fs))), true)
  end
end

local function setCorner()
  local ret, input = reaper.GetUserInputs("Corners", 1,
    "Corner radius: (e.g. 6),extrawidth=40", tostring(math.floor(num("focused_panel_corner", 6))))
  if not ret then return end
  local v = tonumber(input)
  if v then reaper.SetExtState(SECT, "focused_panel_corner", tostring(math.max(0, math.floor(v))), true) end
end

local function setTrackLen()
  local ret, input = reaper.GetUserInputs("Track name length", 1,
    "Smart-abbrev length: (e.g. 8),extrawidth=40", tostring(math.floor(num("focused_panel_track_len", 8))))
  if not ret then return end
  local v = tonumber(input)
  if v then reaper.SetExtState(SECT, "focused_panel_track_len", tostring(math.max(1, math.floor(v))), true) end
end

local function chooseColor(key)
  local ret, color = reaper.GR_SelectColor(reaper.GetMainHwnd())
  if ret ~= 0 then
    local cr, cg, cb = reaper.ColorFromNative(color)
    reaper.SetExtState(SECT, key, tostring(cr * 65536 + cg * 256 + cb), true)
  end
end

-- Toggle a 0/1 ExtState key (treats `def` as the "unset" default).
local function toggleKey(key, def_on)
  local cur = reaper.GetExtState(SECT, key)
  local on = (cur == "") and def_on or (cur == "1")
  reaper.SetExtState(SECT, key, on and "0" or "1", true)
end

------------------------------------------------------------------------
-- "Load on startup" — this is a standalone ReaScript, so autostart = adding a
-- one-liner to REAPER's Scripts/__startup.lua shim. Our line is bracketed with
-- markers so any other __startup.lua content is preserved. The file itself is
-- the source of truth (no ExtState mirror to desync).
------------------------------------------------------------------------
local STARTUP_BEGIN = "-- >>> rea_sixty_focused_panel_imgui (auto)"
local STARTUP_END   = "-- <<< rea_sixty_focused_panel_imgui (auto)"

local function startupPath() return reaper.GetResourcePath() .. "/Scripts/__startup.lua" end

-- This script's command id as a "_RS..." string usable by NamedCommandLookup.
local function selfCommandName()
  if not cmdID then return nil end
  local nm = reaper.ReverseNamedCommandLookup(cmdID)
  if not nm or nm == "" then return nil end
  return "_" .. nm
end

local function readFileAll(path)
  local f = io.open(path, "rb"); if not f then return nil end
  local s = f:read("*a"); f:close(); return s
end

local function litPat(s) return (s:gsub("[%(%)%.%%%+%-%*%?%[%]%^%$]", "%%%1")) end

-- Remove our marker block (BEGIN…END inclusive + trailing newline) from content.
local function stripStartupBlock(content)
  if not content then return "" end
  local pat = litPat(STARTUP_BEGIN) .. ".-" .. litPat(STARTUP_END) .. "%s*\n?"
  return (content:gsub(pat, ""))
end

local function startupEnabled()
  local content = readFileAll(startupPath())
  return content ~= nil and content:find(STARTUP_BEGIN, 1, true) ~= nil
end

local function setStartup(on)
  local cmd = selfCommandName()
  if not cmd then
    reaper.MB("Could not resolve this script's command id for autostart.\n"
      .. "(Run it once from the Action List so REAPER assigns one.)",
      "Rea-Sixty Focused Panel", 0)
    return
  end
  local content = stripStartupBlock(readFileAll(startupPath()) or "")
  if on then
    if content ~= "" and not content:match("\n$") then content = content .. "\n" end
    -- Guard the launch: the extension also auto-restores the panel at boot
    -- (from the persisted focused_panel_on flag). Without this guard, whichever
    -- runs second fires Main_OnCommand on the already-running script and REAPER
    -- pops its "script is running — terminate / new instance?" dialog every
    -- start (Frank 2026-06-17). The RUNKEY check makes both launchers cooperate.
    content = content
      .. STARTUP_BEGIN .. "\n"
      .. "if reaper.GetExtState('rea_sixty','focused_panel_imgui_running') ~= '1' then "
      .. "reaper.Main_OnCommand(reaper.NamedCommandLookup('" .. cmd .. "'), 0) end\n"
      .. STARTUP_END .. "\n"
  end
  local f = io.open(startupPath(), "wb")
  if not f then reaper.MB("Could not write:\n" .. startupPath(), "Rea-Sixty Focused Panel", 0); return end
  f:write(content); f:close()
end

-- One-time upgrade: builds before 2026-06-17 wrote an UNguarded startup line
-- that popped REAPER's re-entry dialog every boot. If our block exists but
-- lacks the running guard, rewrite it in the new guarded form (self-heals on
-- the next start; runs only on the real first instance, past the RUNKEY guard).
if startupEnabled() then
  local c = readFileAll(startupPath()) or ""
  if not c:find("focused_panel_imgui_running", 1, true) then setStartup(true) end
end

local POPUP_ID = "##fp_ctx"

-- Build the popup body. Mirrors the composite panel's menu tree.
local function drawContextMenu()
  if not reaper.ImGui_BeginPopup(ctx, POPUP_ID) then return end

  -- Layout = how it is arranged. Every show/hide toggle lives in Elements, one
  -- menu, so nobody has to remember which of two places a switch was in
  -- (Frank 2026-09-18: "die Elemente alle in EIN Untermenü").
  if reaper.ImGui_BeginMenu(ctx, "Layout") then
    local ch = reaper.GetExtState(SECT, "focused_panel_center_h") == "1"
    if reaper.ImGui_MenuItem(ctx, sp("Centre horizontally", "Center horizontally"), nil, ch) then
      toggleKey("focused_panel_center_h", false)
    end
    local cv = reaper.GetExtState(SECT, "focused_panel_center_v") == "1"
    if reaper.ImGui_MenuItem(ctx, sp("Centre vertically", "Center vertically"), nil, cv) then
      toggleKey("focused_panel_center_v", false)
    end
    if has_dnd then
      reaper.ImGui_Separator(ctx)
      local arr = reaper.GetExtState(SECT, "focused_panel_arrange") == "1"
      if reaper.ImGui_MenuItem(ctx, "Arrange elements (drag to reorder)", nil, arr) then
        toggleKey("focused_panel_arrange", false)
      end
      reaper.ImGui_TextDisabled(ctx, "   tick an element to start a new row")
    end
    reaper.ImGui_EndMenu(ctx)
  end

  if reaper.ImGui_BeginMenu(ctx, "Track name") then
    local useCol = reaper.GetExtState(SECT, "focused_panel_track_color") == "1"
    if reaper.ImGui_MenuItem(ctx, sp("Use track colour", "Use track color"), nil, useCol) then
      toggleKey("focused_panel_track_color", false)
    end
    reaper.ImGui_Separator(ctx)
    local smart = reaper.GetExtState(SECT, "focused_panel_track_abbr") == "1"
    if reaper.ImGui_MenuItem(ctx, "Full name", nil, not smart) then
      reaper.SetExtState(SECT, "focused_panel_track_abbr", "0", true)
    end
    if reaper.ImGui_MenuItem(ctx, "Smart abbreviate", nil, smart) then
      reaper.SetExtState(SECT, "focused_panel_track_abbr", "1", true)
    end
    if reaper.ImGui_MenuItem(ctx, "Abbreviation length\xE2\x80\xA6") then setTrackLen() end
    reaper.ImGui_Separator(ctx)
    local after = reaper.GetExtState(SECT, "focused_panel_track_after") == "1"
    if reaper.ImGui_MenuItem(ctx, "Before CS/BC", nil, not after) then
      reaper.SetExtState(SECT, "focused_panel_track_after", "0", true)
    end
    if reaper.ImGui_MenuItem(ctx, "After CS/BC", nil, after) then
      reaper.SetExtState(SECT, "focused_panel_track_after", "1", true)
    end
    reaper.ImGui_EndMenu(ctx)
  end

  if reaper.ImGui_BeginMenu(ctx, "Customize") then
    if reaper.ImGui_MenuItem(ctx, "Font size\xE2\x80\xA6")     then setFontSize() end
    if reaper.ImGui_MenuItem(ctx, "Corner radius\xE2\x80\xA6") then setCorner() end
    reaper.ImGui_Separator(ctx)
    if reaper.ImGui_MenuItem(ctx, sp("Background colour\xE2\x80\xA6", "Background color\xE2\x80\xA6")) then chooseColor("focused_panel_bg") end
    if reaper.ImGui_MenuItem(ctx, sp("Border colour\xE2\x80\xA6", "Border color\xE2\x80\xA6"))         then chooseColor("focused_panel_border") end
    if reaper.ImGui_MenuItem(ctx, sp("CS colour\xE2\x80\xA6", "CS color\xE2\x80\xA6"))                 then chooseColor("overlay_cs_col") end
    if reaper.ImGui_MenuItem(ctx, sp("BC colour\xE2\x80\xA6", "BC color\xE2\x80\xA6"))                 then chooseColor("overlay_bc_col") end
    reaper.ImGui_EndMenu(ctx)
  end

  -- ONE menu for everything the panel can show. It used to be split between
  -- here and Layout, so "is the favourite picker on?" was a guess about which
  -- submenu it had been filed under.
  if reaper.ImGui_BeginMenu(ctx, "Elements") then
    local function item(label, key, def)
      local cur = reaper.GetExtState(SECT, key)
      local on = (cur == "") and def or (cur == "1")
      if reaper.ImGui_MenuItem(ctx, label, nil, on) then toggleKey(key, def) end
    end
    item("CS / BC parameters",                    "focused_panel_params",     true)
    item("Track name",                            "focused_panel_trackname",  true)
    reaper.ImGui_Separator(ctx)
    item("Favourite: copy/own toggle",            "focused_panel_fav_mode",   false)
    item("Favourite: set picker",                 "focused_panel_fav_set",    false)
    item("CS / BC cycle buttons",                 "focused_panel_cycle",      false)
    reaper.ImGui_Separator(ctx)
    item("Mode indicator (Sel / Encoder)",        "focused_panel_mode",       false)
    item("UF1 encoder mode",                      "focused_panel_uf1enc",     false)
    item("UF1 jog mode",                          "focused_panel_jog",        false)
    item("UF8 soft-key bank name",                "focused_panel_u8bank",     false)
    item("Flash mode changes",                    "focused_panel_banner",     false)
    reaper.ImGui_Separator(ctx)
    item("Settings + HUD buttons",                "focused_panel_buttons",    false)
    item("Click plug-in name to open",            "focused_panel_open_click", true)
    reaper.ImGui_EndMenu(ctx)
  end

  if has_dock then
    reaper.ImGui_Separator(ctx)
    if reaper.ImGui_MenuItem(ctx, "Dock window", nil, cur_dock < 0) then
      -- Toggle: float (0) ↔ the preferred REAPER docker (negative id, remembered
      -- from the last time it was docked). Applied next frame.
      pending_dock = (cur_dock < 0) and 0 or dock_pref
    end
  end

  -- Lock position / size: only a floating panel can be dragged or resized by
  -- accident, a docked one belongs to the docker. Greyed out while docked, the
  -- ticks stay as they are for the next time it floats (Frank 2026-11-24).
  reaper.ImGui_Separator(ctx)
  local docked = has_dock and cur_dock < 0
  local lockPos  = reaper.GetExtState(SECT, "focused_panel_lock_pos")  == "1"
  local lockSize = reaper.GetExtState(SECT, "focused_panel_lock_size") == "1"
  if docked then reaper.ImGui_BeginDisabled(ctx) end
  if reaper.ImGui_MenuItem(ctx, "Lock position", nil, lockPos) then
    toggleKey("focused_panel_lock_pos", false)
  end
  if reaper.ImGui_MenuItem(ctx, "Lock size", nil, lockSize) then
    toggleKey("focused_panel_lock_size", false)
  end
  if docked then reaper.ImGui_EndDisabled(ctx) end

  if not lockPos and not docked then
    reaper.ImGui_Separator(ctx)
    reaper.ImGui_BeginDisabled(ctx)
    reaper.ImGui_MenuItem(ctx, "Drag the box anywhere to move it")
    reaper.ImGui_EndDisabled(ctx)
  end

  reaper.ImGui_Separator(ctx)
  local startOn = startupEnabled()
  if reaper.ImGui_MenuItem(ctx, "Load on startup", nil, startOn) then
    setStartup(not startOn)
  end
  if reaper.ImGui_MenuItem(ctx, "Close panel") then
    reaper.SetExtState(SECT, RUNKEY, "0", false)
  end

  reaper.ImGui_EndPopup(ctx)
end

------------------------------------------------------------------------
-- Layout tracer. Off unless ExtState rea_sixty/focused_panel_trace == "1".
--
-- ⛔ This exists because "the lower row keeps repositioning itself" has at least
-- four plausible causes (content width changing under the centering, the
-- centering offset landing on fractional pixels, the group rect being measured
-- from an already-offset cursor, a row height that varies with hover), and
-- reading the code cannot tell them apart. One run can. It logs only frames
-- where something actually moved, so an idle panel writes nothing at all and a
-- wobbling one writes a line per wobble.
--
-- Since rows became first-class it logs each ROW's width by name, which answers
-- the question that is left: with the rows no longer sharing one offset, does
-- any single row still change width on its own, and which.
------------------------------------------------------------------------
local tr_file, tr_last = nil, nil
local function fpTrace(availW, availH)
  if reaper.GetExtState(SECT, "focused_panel_trace") ~= "1" then
    if tr_file then tr_file:close(); tr_file, tr_last = nil, nil end
    return
  end
  if not tr_file then
    tr_file = io.open(reaper.GetResourcePath() .. "/rea_sixty_fp_trace.log", "w")
    if not tr_file then return end
    tr_file:write("# t  avail  content  per-row widths (row = its block ids)\n")
  end
  local line = string.format("avail=%.1fx%.1f content=%.1fx%.1f rows[%s]",
                             availW or -1, availH or -1,
                             g_contentW or -1, g_contentH or -1,
                             table.concat(g_rowTrace, " "))
  if line ~= tr_last then
    tr_last = line
    tr_file:write(string.format("%.3f %s\n", reaper.time_precise(), line))
    tr_file:flush()
  end
end

------------------------------------------------------------------------
-- Main loop
------------------------------------------------------------------------
-- Flags split so docking can drop the frameless/topmost character: a docked
-- window needs a title-bar tab and must not be top-most. Floating keeps the
-- frameless place-anywhere overlay look.
local BASE_FLAGS = reaper.ImGui_WindowFlags_NoScrollbar()
  | reaper.ImGui_WindowFlags_NoScrollWithMouse()
  | reaper.ImGui_WindowFlags_NoCollapse()
local FLOAT_FLAGS = reaper.ImGui_WindowFlags_NoTitleBar()
  | (reaper.ImGui_WindowFlags_TopMost and reaper.ImGui_WindowFlags_TopMost() or 0)

local function loop()
  if reaper.GetExtState(SECT, RUNKEY) ~= "1" then
    setToggle(false)
    return  -- stop deferring → context GC'd
  end

  font_px = fontPx()

  -- Apply a menu-requested dock change (dock into / out of a REAPER docker).
  if has_dock and pending_dock ~= nil then
    reaper.ImGui_SetNextWindowDockID(ctx, pending_dock)
    cur_dock = pending_dock
    pending_dock = nil
  end

  -- Restore saved geometry on first frame only; afterwards the OS/ImGui owns the
  -- window position (this is exactly why it's freely draggable — we do NOT call
  -- SetNextWindowPos every frame). Re-attach the saved dock here too.
  if first_frame then
    if has_dock and restore_dock < 0 then
      -- Re-dock to the saved docker; do NOT also set pos/size (that would force
      -- it to float at the saved rect, overriding the dock).
      reaper.ImGui_SetNextWindowDockID(ctx, restore_dock)
    elseif restore_x then
      reaper.ImGui_SetNextWindowPos(ctx, restore_x, restore_y)
      reaper.ImGui_SetNextWindowSize(ctx, restore_w, restore_h)
    else
      reaper.ImGui_SetNextWindowSize(ctx, 320, 64)
    end
    first_frame = false
  end

  local docked = has_dock and cur_dock < 0
  local wflags = docked and BASE_FLAGS or (BASE_FLAGS | FLOAT_FLAGS)
  -- Lock position / size from the right-click menu, floating only. The saved
  -- rect is still restored on the first frame: SetNextWindowPos/Size are not
  -- blocked by NoMove/NoResize, only the mouse is.
  if not docked then
    if reaper.GetExtState(SECT, "focused_panel_lock_pos") == "1" then
      wflags = wflags | reaper.ImGui_WindowFlags_NoMove()
    end
    if reaper.GetExtState(SECT, "focused_panel_lock_size") == "1" then
      wflags = wflags | reaper.ImGui_WindowFlags_NoResize()
    end
  end

  local bg = math.floor(num("focused_panel_bg",     0x1C1C1F)) & 0xFFFFFF
  local bd = math.floor(num("focused_panel_border", 0x3A3D44)) & 0xFFFFFF
  local corner = math.floor(num("focused_panel_corner", 6))

  reaper.ImGui_PushStyleColor(ctx, reaper.ImGui_Col_WindowBg(), rgba(bg, 0xF0))
  reaper.ImGui_PushStyleColor(ctx, reaper.ImGui_Col_Border(),   rgba(bd))
  reaper.ImGui_PushStyleVar(ctx, reaper.ImGui_StyleVar_WindowRounding(), corner)
  reaper.ImGui_PushStyleVar(ctx, reaper.ImGui_StyleVar_WindowBorderSize(), 1)

  reaper.ImGui_PushFont(ctx, font, font_px)   -- v0.10: size at push time
  -- ReaImGui 0.10 / Dear ImGui 1.92 rule: End() is PAIRED with the `visible`
  -- branch — call it ONLY when Begin returns true. Calling End unconditionally
  -- (the old <=0.9 convention) raises "Calling End() too many times!" whenever the
  -- window is collapsed / clipped / fully off-screen (visible == false). The
  -- official ReaImGui_Demo does exactly this: `if not rv then return` / End inside.
  local visible, open = reaper.ImGui_Begin(ctx, 'Rea-Sixty Focused##fp', true, wflags)
  if visible then
    -- Optional centering: offset the cursor by (avail − content)/2 using LAST
    -- frame's measured content size (1-frame lag, invisible). Content is wrapped
    -- in a group so GetItemRectSize yields its bounding box. Frank 2026-06-27.
    local availW, availH = reaper.ImGui_GetContentRegionAvail(ctx)
    local sx, sy = reaper.ImGui_GetCursorPos(ctx)
    -- Horizontal centering lives per ROW now, in drawContent. Doing it here as
    -- well would offset the rows twice.
    if reaper.GetExtState(SECT, "focused_panel_center_v") == "1"
       and g_contentH and g_contentH < availH then
      -- floor for the same reason the row offset floors: whole pixels.
      reaper.ImGui_SetCursorPosY(ctx, sy + math.floor((availH - g_contentH) * 0.5))
    end
    reaper.ImGui_BeginGroup(ctx)
    drawContent()
    reaper.ImGui_EndGroup(ctx)
    g_contentW, g_contentH = reaper.ImGui_GetItemRectSize(ctx)
    fpTrace(availW, availH)

    -- Right-click anywhere in the window → context menu (whole-window hit area).
    if reaper.ImGui_IsWindowHovered(ctx)
       and reaper.ImGui_IsMouseClicked(ctx, 1) then
      reaper.ImGui_OpenPopup(ctx, POPUP_ID)
    end
    drawContextMenu()

    -- Track + persist the live dock id so a docked panel re-attaches on restart.
    if has_dock then
      cur_dock = reaper.ImGui_GetWindowDockID(ctx)
      if cur_dock ~= last_save_dock then
        last_save_dock = cur_dock
        reaper.SetExtState(SECT, "focused_panel_imgui_dock", tostring(cur_dock), true)
        -- Remember the docker we were in so float→dock can return there.
        if cur_dock < 0 and cur_dock ~= dock_pref then
          dock_pref = cur_dock
          reaper.SetExtState(SECT, "focused_panel_imgui_dockpref", tostring(dock_pref), true)
        end
      end
    end

    -- Persist FLOATING geometry when it changes (throttled to actual deltas). Skip
    -- while docked — the docker owns the size then, and saving it would clobber the
    -- floating rect we want to return to on undock.
    if not (has_dock and cur_dock < 0) then
      local px, py = reaper.ImGui_GetWindowPos(ctx)
      local pw, ph = reaper.ImGui_GetWindowSize(ctx)
      px, py, pw, ph = math.floor(px), math.floor(py), math.floor(pw), math.floor(ph)
      if px ~= last_save_x or py ~= last_save_y or pw ~= last_save_w or ph ~= last_save_h then
        last_save_x, last_save_y, last_save_w, last_save_h = px, py, pw, ph
        saveRect(px, py, pw, ph)
      end
    end
    reaper.ImGui_End(ctx)   -- only when visible (see note at Begin)
  end
  -- Pop* are UNCONDITIONAL: they balance the pushes made BEFORE Begin (font +
  -- style stacks are independent of the window stack).
  reaper.ImGui_PopFont(ctx)
  reaper.ImGui_PopStyleVar(ctx, 2)
  reaper.ImGui_PopStyleColor(ctx, 2)

  if open then
    reaper.defer(loop)
  else
    reaper.SetExtState(SECT, RUNKEY, "0", false)
    setToggle(false)
  end
end

reaper.atexit(function()
  reaper.SetExtState(SECT, RUNKEY, "0", false)
  setToggle(false)
end)

reaper.defer(loop)
