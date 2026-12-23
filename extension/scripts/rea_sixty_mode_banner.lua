-- @description Rea-Sixty — Mode-change banner (transient on-screen overlay)
-- @author Störsender
-- @version 0.1.0
-- @provides [main] .
-- @about
--   Transient on-screen banner that flashes the new mode whenever the
--   Selection-Mode or Encoder-Mode flips (Stream B3, Frank 2026-06-22).
--
--   It ALSO carries the mode-ring carousel (Frank 2026-08-20): while MODE or
--   SCRUB is held on the UF1 the extension publishes the whole visible ring to
--   ExtState "rea_sixty"/"mode_ring", and this window shows the live mode with
--   its neighbours either side, wrapping, for as long as the key is down. Same
--   window on purpose: one companion, one dock, switchable views.
--
--   The extension publishes the change to ExtState "rea_sixty"/"mode_banner"
--   as "<text>\t<seq>". This companion watches the seq; on each fresh change
--   it shows the text for a couple of seconds, then fades back to invisible.
--   NOT a permanent HUD — between changes the window is fully transparent and
--   click-through.
--
--   A real ReaImGui frameless top-most window (same skeleton as the focused
--   panel) so it can sit anywhere — over the arrange, TCP, ruler, 2nd monitor.
--   Drag it (while a banner is visible) to reposition; position persists.
--
--   Run to start; run again (or untick) to stop. Requires ReaImGui (>= 0.9).

local SECT   = "rea_sixty"
local RUNKEY = "mode_banner_running"

local _, _, sectionID, cmdID = reaper.get_action_context()

-- Single-instance toggle.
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
  reaper.MB("This needs ReaImGui (ReaScript ImGui API).\n\n"
    .. "Install via ReaPack: 'ReaImGui: ReaScript binding for Dear ImGui'.",
    "Rea-Sixty Mode Banner", 0)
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
local function rgba(rgb, a)
  return ((rgb & 0xFFFFFF) << 8) | (a or 0xFF)
end
-- How long (seconds) the banner stays visible after a change.
local function holdSecs() return math.max(0.3, num("mode_banner_secs", 2.0)) end
local function fontPx()   return math.max(10, math.floor(num("mode_banner_font", 30))) end

------------------------------------------------------------------------
-- Look: the colours of the web settings window (extension/webui/app.css,
-- dark), by the names they have there. The floating windows are dark in both
-- themes. Background and text colour are the FACTORY values only: what the
-- user picked in the right-click menu is stored and wins.
------------------------------------------------------------------------
local C = {
  card  = 0x24262C,   -- --c1     window
  bd    = 0x30333A,   -- --bd     window border
  fg    = 0xF1F2F4,   -- --fg     text
  faint = 0x6C717B,   -- --faint  a greyed menu row
  bt    = 0x33363E,   -- --bt1    the ticked row's ground in a menu
  btBd  = 0x3D4049,   -- --bt-bd  menu border, menu rule, row under the pointer
  menu  = 0x2B2E35,   -- --menu   menu
}

------------------------------------------------------------------------
-- ImGui context + typeface
--
-- Archivo, as in the settings window: Regular and SemiBold, two .ttf files the
-- extension writes to Scripts/rea-sixty/fonts/ when it loads (ReaImGui reads a
-- font from a file, CreateFontFromFile, v0.10+). They hold Latin only, 230
-- characters, and a font from a file gets NO stand-in for a character it
-- lacks, unlike a system font. So every text is cut into runs: Archivo draws
-- what it has, 'sans-serif' draws the rest (the ring's marker, a mode name in
-- another script), as it drew everything before. No file, an older ReaImGui,
-- a file that will not load: everything is 'sans-serif', as before.
--
-- This block is the same in rea_sixty_focused_panel_imgui.lua. Keep them equal.
------------------------------------------------------------------------
local ctx  = reaper.ImGui_CreateContext('Rea-Sixty Mode Banner')
local sans = reaper.ImGui_CreateFont('sans-serif', 0)
reaper.ImGui_Attach(ctx, sans)
local font_px = fontPx()

-- The characters a TrueType file can draw: its cmap, format 4 (the Basic
-- Multilingual Plane; the Latin subset has nothing above it). nil when the
-- file is not there or is not a TrueType file.
local function readGlyphs(path)
  local f = io.open(path, "rb")
  if not f then return nil end
  local d = f:read("*a"); f:close()
  if not d or #d < 12 or d:sub(1, 4) ~= "\0\1\0\0" then return nil end
  local ok, has = pcall(function()
    local cmap
    for i = 0, string.unpack(">I2", d, 5) - 1 do
      local tag, _, off = string.unpack(">c4I4I4", d, 13 + 16 * i)
      if tag == "cmap" then cmap = off end
    end
    if not cmap then return nil end
    local set, any = {}, false
    for i = 0, string.unpack(">I2", d, cmap + 3) - 1 do
      local sub = cmap + string.unpack(">I4", d, cmap + 9 + 8 * i)
      if string.unpack(">I2", d, sub + 1) == 4 then
        local segs2   = string.unpack(">I2", d, sub + 7)
        local endAt   = sub + 14
        local startAt = endAt + segs2 + 2
        local deltaAt = startAt + segs2
        local rangeAt = deltaAt + segs2
        for k = 0, segs2 - 2, 2 do
          local last  = string.unpack(">I2", d, endAt   + k + 1)
          local first = string.unpack(">I2", d, startAt + k + 1)
          local delta = string.unpack(">I2", d, deltaAt + k + 1)
          local range = string.unpack(">I2", d, rangeAt + k + 1)
          for c = first, math.min(last, 0xFFFE) do
            local g
            if range == 0 then
              g = (c + delta) & 0xFFFF
            else
              g = string.unpack(">I2", d, rangeAt + k + range + 2 * (c - first) + 1)
              if g ~= 0 then g = (g + delta) & 0xFFFF end
            end
            if g ~= 0 then set[c] = true; any = true end
          end
        end
      end
    end
    return any and set or nil
  end)
  return ok and has or nil
end

local FONT_DIR = reaper.GetResourcePath() .. "/Scripts/rea-sixty/fonts/"
local glyphs   = nil    -- what Archivo can draw; nil = Archivo is not in use
local regular  = nil    -- ImGui_Font, weight 400
local semibold = nil    -- ImGui_Font, weight 600; regular stands in without it
local base     = sans   -- what the window pushed for this frame
local runCache, runCount = {}, 0

local function loadFace(file)
  if not reaper.ImGui_CreateFontFromFile then return nil end
  local path = FONT_DIR .. file
  local has  = readGlyphs(path)
  if not has then return nil end
  local ok, f = pcall(reaper.ImGui_CreateFontFromFile, path)
  if not ok or not f then return nil end
  if not pcall(reaper.ImGui_Attach, ctx, f) then return nil end
  return f, has
end
regular, glyphs = loadFace("Archivo-Regular.ttf")
if regular then semibold = loadFace("Archivo-SemiBold.ttf") end

-- Push a font at the size in use. ReaImGui opens a font file inside PushFont,
-- when the font is first used and again after it went unused for a while, and
-- raises when it cannot make a font of it. Then Archivo is given up for good
-- and the system font is pushed in its place: one push to pop, either way.
local function pushFont(f)
  if f ~= sans then
    if pcall(reaper.ImGui_PushFont, ctx, f, font_px) then return end
    regular, semibold, glyphs = nil, nil, nil
    runCache, runCount = {}, 0
  end
  reaper.ImGui_PushFont(ctx, sans, font_px)
end

-- The window's font for one frame. Remembered, so that a piece of text in
-- that font pushes nothing.
local function pushBaseFont()
  base = regular or sans
  pushFont(base)
  if not regular then base = sans end
end

-- The font for a piece of text: Archivo in the asked weight when it can draw
-- the piece, else the system font.
local function faceFont(covered, bold)
  if not regular or not covered then return sans end
  if bold and semibold then return semibold end
  return regular
end

-- Cut a text into pieces Archivo can draw and pieces it cannot:
-- { { text, covered }, ... }. Lenient with broken UTF-8 (a name comes from
-- wherever it comes from): a stray byte is a piece Archivo cannot draw. A
-- space stays with the piece in front of it. Kept, because the same few
-- strings are drawn every frame.
local function textRuns(s)
  local runs = runCache[s]
  if runs then return runs end
  runs = {}
  if not glyphs or s == "" then
    runs[1] = { s, glyphs ~= nil }
  else
    local from, kind, pos, len = 1, nil, 1, #s
    while pos <= len do
      local a, b = s:find("^[\0-\127\194-\253][\128-\191]*", pos)
      local covered = false
      if a then
        local n, c = b - a + 1, s:byte(a)
        if n == 2 then
          c = ((c & 0x1F) << 6) | (s:byte(a + 1) & 0x3F)
        elseif n == 3 then
          c = ((c & 0x0F) << 12) | ((s:byte(a + 1) & 0x3F) << 6) | (s:byte(a + 2) & 0x3F)
        elseif n > 3 then
          c = -1                               -- above the BMP: not in the file
        end
        covered = glyphs[c] == true
        if c == 0x20 and kind ~= nil then covered = kind end
      else
        b = pos
      end
      if kind == nil then
        kind = covered
      elseif covered ~= kind then
        runs[#runs + 1] = { s:sub(from, pos - 1), kind }
        from, kind = pos, covered
      end
      pos = b + 1
    end
    runs[#runs + 1] = { s:sub(from), kind }
  end
  if runCount >= 256 then runCache, runCount = {}, 0 end
  runCache[s] = runs
  runCount = runCount + 1
  return runs
end

-- One piece of coloured text, each run in the font that can draw it. Several
-- runs are one group, so the caller can still ask about "the last item".
local function text(col, s, bold)
  local runs = textRuns(s)
  local many = #runs > 1
  if many then reaper.ImGui_BeginGroup(ctx) end
  for i, r in ipairs(runs) do
    if i > 1 then reaper.ImGui_SameLine(ctx, 0, 0) end
    local f = faceFont(r[2], bold)
    local push = f ~= base
    if push then pushFont(f) end
    reaper.ImGui_TextColored(ctx, col, r[1])
    if push then reaper.ImGui_PopFont(ctx) end
  end
  if many then reaper.ImGui_EndGroup(ctx) end
end

-- Position persists under its own key. Default: roughly screen-top-centre on
-- the first run (no JS_ dependency — a sensible fixed offset the user nudges).
local function loadRect()
  local raw = reaper.GetExtState(SECT, "mode_banner_rect")
  local x, y, w, h = raw:match("^(%-?%d+),(%-?%d+),(%d+),(%d+)$")
  if x then return tonumber(x), tonumber(y), tonumber(w), tonumber(h) end
  return nil
end
local function saveRect(x, y, w, h)
  reaper.SetExtState(SECT, "mode_banner_rect",
    string.format("%d,%d,%d,%d", x, y, w, h), true)
end

local restore_x, restore_y, restore_w, restore_h = loadRect()
local first_frame = true
local last_save_x, last_save_y, last_save_w, last_save_h

-- The ANCHOR: the point on screen the user parked this thing at. For the banner
-- it is the window's top-left, as it always was. For the ring it is where the
-- LIVE line sits, so the ring opens up and down around it instead of hanging
-- down off it. Both are kept in the same saved rect, and the placement below
-- converts between them.
local anchor_x = restore_x or 600
local anchor_y = restore_y or 120
local was_ringing = false

------------------------------------------------------------------------
-- Banner state — watch the published seq, restart the hide timer on change.
------------------------------------------------------------------------
local cur_text   = ""
-- Seeded ONCE, at script start, from whatever is already published — see
-- pollBanner. nil here means nothing had been published when we started, and the
-- first event that arrives is therefore genuinely fresh and must be shown.
local last_seq   = (reaper.GetExtState(SECT, "mode_banner") or ""):match("^.-\t(%d+)$")
local show_until = 0.0

-- ⇨ THE POINTER OVERRIDES THE HIDE TIMER. The right-click menu used to be
-- unreachable in practice: `showing` was the hold timer alone, and BOTH the
-- right-click detection and the menu's own Begin/End hang off it. So you had to
-- hit a box that appears for mode_banner_secs (2 s by default) after a mode
-- change, and be finished inside the rest of those two seconds -- ImGui keeps a
-- popup only while its Begin/End is reached each frame, so the menu vanished
-- mid-read when the timer ran out (Frank 2026-09-03).
-- Set INSIDE the frame (hover and the popup are only knowable once the window
-- exists), read on the NEXT one. The one-frame lag cannot show a gap: the
-- earliest either can become true is a frame in which the banner is already up.
-- Deliberately does NOT resurrect a hidden banner -- hover is read from the
-- window, which is click-through (NoInputs) while hidden, so passing the pointer
-- over that patch of screen does nothing. Alive while you are on it, gone when
-- you leave.
local keep_alive = false

-- The RING carousel: live while MODE or SCRUB is held on the UF1. Published as
-- "<kind>\t<idx>\t<name>\t<name>..." and cleared on release. Unlike the banner
-- this has NO timer: it is visible exactly as long as the key is down, because
-- it is something you read while your thumb is on the wheel.
local ring_kind  = nil
local ring_idx   = 0
local ring_names = {}

local function pollRing()
  local raw = reaper.GetExtState(SECT, "mode_ring")
  if raw == "" then ring_kind = nil; return end
  local parts = {}
  for f in (raw .. "\t"):gmatch("(.-)\t") do parts[#parts + 1] = f end
  if #parts < 3 then ring_kind = nil; return end
  ring_kind = parts[1]
  ring_idx  = tonumber(parts[2]) or 0
  ring_names = {}
  for i = 3, #parts do ring_names[#ring_names + 1] = parts[i] end
  if #ring_names == 0 then ring_kind = nil end
end

-- How many neighbours to show either side of the live one.
local function ringWings() return math.max(1, math.floor(num("mode_ring_wings", 2))) end

-- Which offsets get drawn, as one answer both the layout and the placement use.
-- A window wide enough to hold the whole ring stops being a window: show ALL of
-- it, from the top, and let the marker do the moving. A symmetric window cannot
-- show an even-sized ring whole (two modes would render as one), and a list that
-- hides half of a two-item ring is worse than no list.
local function ringSpan()
  local n = #ring_names
  local wings = ringWings()
  if 2 * wings + 1 >= n then return -ring_idx, n - 1 - ring_idx end
  return -wings, wings
end

-- ⇨ THE RING GROWS AROUND THE ANCHOR, NOT DOWN FROM IT (Frank 2026-08-20).
-- An ImGui window is placed by its top-left, so an auto-resizing one hangs
-- DOWNWARD off the spot you dragged it to and the live entry walks further down
-- the more neighbours you show. What you park is the place you look at, so the
-- LIVE line is what gets pinned there and the ring opens up and down around it.
--
-- ⚠ MEASURE THE GEOMETRY, DO NOT CACHE THE ANSWER.
-- The live line's offset is base + above * step: `base` is the padding plus the
-- caption, `step` is one row. Both depend on the font and nothing else, so two
-- numbers describe every shape the ring can take. Caching the finished offset
-- per shape instead meant a cache MISS every time the marker moved through a
-- fully-shown ring — and a miss falls back to a guess, so the window sat one
-- frame wrong on every single step. Two measurements, no misses, no settle.
local ring_base    = nil    -- window top to the first row
local ring_step    = nil    -- row to row
local ring_first_y = nil    -- this frame: screen y of the first row
local ring_live_y  = nil    -- this frame: screen y of the live row
local WIN_PAD_Y    = 10     -- matches the WindowPadding we push below

-- The ring's rows sit 1.25 font sizes apart (the mockup's line height): the
-- gap between two rows, and the row pitch the placement assumes until it has
-- measured one.
local function ringGap()   return math.floor(font_px * 0.25 + 0.5) end
local function ringLineH() return font_px + ringGap() end

local function ringDy(above, lineh)
  local base = ring_base or (WIN_PAD_Y + lineh)
  local step = ring_step or lineh
  return base + above * step
end

-- Draw the carousel: the live mode full strength in the middle, its neighbours
-- fading out either side, wrapping. Wrapping matters — it IS a ring, and a list
-- that stopped at the ends would say the opposite.
local function drawRing(fg)
  local n = #ring_names

  -- Caption and modes on one even pitch.
  reaper.ImGui_PushStyleVar(ctx, reaper.ImGui_StyleVar_ItemSpacing(), 8, ringGap())
  text(rgba(fg, 0x70), ring_kind)

  local from, to = ringSpan()
  ring_live_y, ring_first_y = nil, nil

  for off = from, to do
    local i = ((ring_idx + off) % n + n) % n
    local name = ring_names[i + 1]
    if off == from then
      local _, fy = reaper.ImGui_GetCursorScreenPos(ctx)
      ring_first_y = fy
    end
    if off == 0 then
      -- The live one carries a marker as well as the colour, so it still reads
      -- at a glance on a dim screen or from across the room.
      local _, cy = reaper.ImGui_GetCursorScreenPos(ctx)
      ring_live_y = cy
      -- The marker is not in Archivo: text() hands it to the system font.
      text(rgba(fg, 0xFF), "\xE2\x96\xB8 " .. name, true)
    else
      local d = math.abs(off)
      local a = math.max(0x30, 0xB0 - (d - 1) * 0x40)
      text(rgba(fg, a), "   " .. name)
    end
  end
  reaper.ImGui_PopStyleVar(ctx, 1)
end

local function pollBanner()
  local raw = reaper.GetExtState(SECT, "mode_banner")
  if raw == "" then return end
  local text, seq = raw:match("^(.-)\t(%d+)$")
  if not seq then return end
  -- ⛔ THE BASELINE IS TAKEN AT SCRIPT START, NOT AT THE FIRST POLL. Adopting it
  -- here swallowed the first genuine event of the run: on a fresh REAPER nothing
  -- is published yet, so the first real mode change WAS the first poll and went
  -- by unseen — "Touch to Learn ON sehe ich beim allerersten Mal drücken NIE"
  -- (Frank 2026-09-18). Seeding at start still covers what the branch was built
  -- for (2026-08-18): a companion restart must not re-flash the banner the
  -- previous run left in the ExtState, because that seq is already in last_seq.
  if seq ~= last_seq then
    last_seq   = seq
    cur_text   = text or ""
    show_until = reaper.time_precise() + holdSecs()
  end
end

------------------------------------------------------------------------
-- Right-click menu
------------------------------------------------------------------------
local POPUP_ID = "##mb_ctx"

local function setFontSize()
  local ret, input = reaper.GetUserInputs("Banner font", 1,
    "Font size: (e.g. 30),extrawidth=40", tostring(fontPx()))
  if ret then
    local fs = tonumber(input)
    if fs then reaper.SetExtState(SECT, "mode_banner_font",
      tostring(math.max(10, math.floor(fs))), true) end
  end
end

local function setHold()
  local ret, input = reaper.GetUserInputs("Banner duration", 1,
    "Seconds visible: (e.g. 2),extrawidth=40", tostring(holdSecs()))
  if ret then
    local v = tonumber(input)
    if v then reaper.SetExtState(SECT, "mode_banner_secs",
      string.format("%.2f", math.max(0.3, v)), true) end
  end
end

local function setWings()
  local ret, input = reaper.GetUserInputs("Mode ring", 1,
    "Neighbours each side: (e.g. 2),extrawidth=40", tostring(ringWings()))
  if ret then
    local v = tonumber(input)
    if v then reaper.SetExtState(SECT, "mode_ring_wings",
      tostring(math.max(1, math.floor(v))), true) end
  end
end

local function chooseColor(key)
  local ret, color = reaper.GR_SelectColor(reaper.GetMainHwnd())
  if ret ~= 0 then
    local cr, cg, cb = reaper.ColorFromNative(color)
    reaper.SetExtState(SECT, key, tostring(cr * 65536 + cg * 256 + cb), true)
  end
end

------------------------------------------------------------------------
-- "Load on startup" — append a guarded line to __startup.lua (same scheme
-- as the focused panel).
------------------------------------------------------------------------
local STARTUP_BEGIN = "-- >>> rea_sixty_mode_banner (auto)"
local STARTUP_END   = "-- <<< rea_sixty_mode_banner (auto)"
local function startupPath() return reaper.GetResourcePath() .. "/Scripts/__startup.lua" end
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
      "Rea-Sixty Mode Banner", 0)
    return
  end
  local content = stripStartupBlock(readFileAll(startupPath()) or "")
  if on then
    if content ~= "" and not content:match("\n$") then content = content .. "\n" end
    content = content
      .. STARTUP_BEGIN .. "\n"
      .. "if reaper.GetExtState('rea_sixty','mode_banner_running') ~= '1' then "
      .. "reaper.Main_OnCommand(reaper.NamedCommandLookup('" .. cmd .. "'), 0) end\n"
      .. STARTUP_END .. "\n"
  end
  local f = io.open(startupPath(), "wb")
  if not f then reaper.MB("Could not write:\n" .. startupPath(), "Rea-Sixty Mode Banner", 0); return end
  f:write(content); f:close()
end

-- Returns whether the popup is open THIS frame, which is what holds the banner
-- on screen (keep_alive). Read from BeginPopup rather than IsPopupOpen: the popup
-- id is registered in this window's id stack, so an IsPopupOpen from outside the
-- Begin/End would hash a different id and silently answer for nothing.
local function drawContextMenu()
  -- The menu in the colours of the settings window's menus. Pushed around the
  -- whole of it, popped on both ways out.
  reaper.ImGui_PushStyleColor(ctx, reaper.ImGui_Col_PopupBg(),       rgba(C.menu))
  reaper.ImGui_PushStyleColor(ctx, reaper.ImGui_Col_Border(),        rgba(C.btBd))
  reaper.ImGui_PushStyleColor(ctx, reaper.ImGui_Col_Separator(),     rgba(C.btBd))
  reaper.ImGui_PushStyleColor(ctx, reaper.ImGui_Col_Text(),          rgba(C.fg))
  reaper.ImGui_PushStyleColor(ctx, reaper.ImGui_Col_TextDisabled(),  rgba(C.faint))
  reaper.ImGui_PushStyleColor(ctx, reaper.ImGui_Col_CheckMark(),     rgba(C.fg))
  reaper.ImGui_PushStyleColor(ctx, reaper.ImGui_Col_Header(),        rgba(C.bt))
  reaper.ImGui_PushStyleColor(ctx, reaper.ImGui_Col_HeaderHovered(), rgba(C.btBd))
  reaper.ImGui_PushStyleColor(ctx, reaper.ImGui_Col_HeaderActive(),  rgba(C.btBd))
  reaper.ImGui_PushStyleVar(ctx, reaper.ImGui_StyleVar_PopupRounding(), 9)
  if not reaper.ImGui_BeginPopup(ctx, POPUP_ID) then
    reaper.ImGui_PopStyleVar(ctx, 1)
    reaper.ImGui_PopStyleColor(ctx, 9)
    return false
  end
  if reaper.ImGui_MenuItem(ctx, "Font size\xE2\x80\xA6")  then setFontSize() end
  if reaper.ImGui_MenuItem(ctx, "Duration\xE2\x80\xA6")   then setHold() end
  if reaper.ImGui_MenuItem(ctx, "Ring neighbours\xE2\x80\xA6") then setWings() end
  reaper.ImGui_Separator(ctx)
  if reaper.ImGui_MenuItem(ctx, "Background colour\xE2\x80\xA6") then chooseColor("mode_banner_bg") end
  if reaper.ImGui_MenuItem(ctx, "Text colour\xE2\x80\xA6")       then chooseColor("mode_banner_fg") end
  reaper.ImGui_Separator(ctx)
  reaper.ImGui_BeginDisabled(ctx)
  reaper.ImGui_MenuItem(ctx, "Drag the box (while visible) to move it")
  reaper.ImGui_EndDisabled(ctx)
  reaper.ImGui_Separator(ctx)
  local startOn = startupEnabled()
  if reaper.ImGui_MenuItem(ctx, "Load on startup", nil, startOn) then
    setStartup(not startOn)
  end
  if reaper.ImGui_MenuItem(ctx, "Close banner") then
    reaper.SetExtState(SECT, RUNKEY, "0", false)
  end
  reaper.ImGui_EndPopup(ctx)
  reaper.ImGui_PopStyleVar(ctx, 1)
  reaper.ImGui_PopStyleColor(ctx, 9)
  return true
end

------------------------------------------------------------------------
-- Main loop. ImGui context must be touched every defer cycle (Begin/End)
-- or ReaImGui v0.10 GCs it — so we ALWAYS Begin/End; visibility is driven by
-- the window-bg alpha + whether we draw text + the NoInputs flag.
------------------------------------------------------------------------
local BASE_FLAGS = reaper.ImGui_WindowFlags_NoTitleBar()
  | reaper.ImGui_WindowFlags_NoScrollbar()
  | reaper.ImGui_WindowFlags_NoScrollWithMouse()
  | reaper.ImGui_WindowFlags_NoCollapse()
  | reaper.ImGui_WindowFlags_AlwaysAutoResize()
  | (reaper.ImGui_WindowFlags_TopMost and reaper.ImGui_WindowFlags_TopMost() or 0)

local function loop()
  if reaper.GetExtState(SECT, RUNKEY) ~= "1" then
    setToggle(false)
    return
  end

  pollBanner()
  pollRing()
  font_px = fontPx()
  -- The held ring WINS over the flash banner: switching a mode fires a banner
  -- for the same change, and the carousel already says it, better. Without this
  -- the two would stack up in the same little window while you scroll.
  local ringing = ring_kind ~= nil
  -- Re-earned every frame, never merely inherited: if a frame does not reach the
  -- visible branch below (Begin reports the window as not visible), the override
  -- expires instead of pinning the banner on screen for good.
  local was_alive = keep_alive
  keep_alive = false
  local showing = ringing
    or was_alive                                    -- pointer on it, or menu open
    or (reaper.time_precise() < show_until and cur_text ~= "")

  -- Placement. The banner is left alone after the first frame so it stays
  -- draggable; the ring is commanded every frame, because its height changes
  -- with the neighbour count and the live line has to keep landing on the
  -- anchor. A drag during a ring still wins: the position that comes back
  -- differs from the one we asked for, and that difference IS the new anchor.
  local ring_above = 0
  local want_x, want_y
  if not ringing and was_ringing then
    -- ⇨ THE FALLING EDGE, OR THE WHOLE THING WALKS UP THE SCREEN.
    -- Picking a mode also fires a banner, so the window carries straight on from
    -- where the RING left it — and the banner branch below then adopts that
    -- top-left as the new anchor. Since the ring's top-left sits a good few
    -- lines ABOVE the anchor, every hold-and-release shifted the box upward by
    -- that much, for good (Frank 2026-08-20: "nach auswahl schiebt er sich
    -- wieder hoch"). Put it back on the anchor first, and the adoption becomes
    -- the no-op it always was.
    reaper.ImGui_SetNextWindowPos(ctx, anchor_x, anchor_y)
    was_ringing = false
  end
  if ringing then
    local from, to = ringSpan()
    ring_above = -from
    local dy = ringDy(ring_above, ringLineH())
    want_x, want_y = anchor_x, anchor_y + WIN_PAD_Y - dy
    reaper.ImGui_SetNextWindowPos(ctx, want_x, want_y)
    was_ringing  = true
    first_frame  = false
  elseif first_frame then
    reaper.ImGui_SetNextWindowPos(ctx, anchor_x, anchor_y)
    first_frame = false
  end

  local bg = math.floor(num("mode_banner_bg", C.card)) & 0xFFFFFF
  local fg = math.floor(num("mode_banner_fg", C.fg))   & 0xFFFFFF
  local bgA = showing and 0xF0 or 0x00
  local bdA = showing and 0xFF or 0x00

  -- When hidden, make the window click-through so it never steals input.
  local flags = BASE_FLAGS
  if not showing then
    flags = flags
      | (reaper.ImGui_WindowFlags_NoInputs and reaper.ImGui_WindowFlags_NoInputs() or 0)
      | (reaper.ImGui_WindowFlags_NoNav and reaper.ImGui_WindowFlags_NoNav() or 0)
      | (reaper.ImGui_WindowFlags_NoFocusOnAppearing and reaper.ImGui_WindowFlags_NoFocusOnAppearing() or 0)
  end

  reaper.ImGui_PushStyleColor(ctx, reaper.ImGui_Col_WindowBg(), rgba(bg, bgA))
  reaper.ImGui_PushStyleColor(ctx, reaper.ImGui_Col_Border(),   rgba(C.bd, bdA))
  reaper.ImGui_PushStyleVar(ctx, reaper.ImGui_StyleVar_WindowRounding(), 8)
  reaper.ImGui_PushStyleVar(ctx, reaper.ImGui_StyleVar_WindowBorderSize(), 1)
  reaper.ImGui_PushStyleVar(ctx, reaper.ImGui_StyleVar_WindowPadding(), 16, 10)

  pushBaseFont()
  local visible, open = reaper.ImGui_Begin(ctx, 'Rea-Sixty Mode##mb', true, flags)
  if visible then
    if showing then
      if ringing then drawRing(fg)
      else            text(rgba(fg), cur_text, true) end
      local hovered = reaper.ImGui_IsWindowHovered(ctx)
      if hovered and reaper.ImGui_IsMouseClicked(ctx, 1) then
        reaper.ImGui_OpenPopup(ctx, POPUP_ID)
      end
      -- An open popup blocks the mouse, so `hovered` reads false underneath it;
      -- the menu's own answer covers exactly that case. Together they mean "the
      -- user is busy with this window".
      local menuOpen = drawContextMenu()
      keep_alive = hovered or menuOpen
      local px, py = reaper.ImGui_GetWindowPos(ctx)
      local pw, ph = reaper.ImGui_GetWindowSize(ctx)
      if ringing then
        -- Learn where the live line actually sits inside this window, so the
        -- next frame (and every later hold of this size) places it exactly.
        if ring_first_y then ring_base = ring_first_y - py end
        if ring_first_y and ring_live_y and ring_above > 0 then
          ring_step = (ring_live_y - ring_first_y) / ring_above
        end
        -- Dragged out from under us? Then the anchor moved with it.
        if want_x and (math.abs(px - want_x) > 0.5 or math.abs(py - want_y) > 0.5) then
          anchor_x = px
          anchor_y = py + ringDy(ring_above, ringLineH()) - WIN_PAD_Y
        end
      else
        anchor_x, anchor_y = px, py
      end
      local sx, sy = math.floor(anchor_x), math.floor(anchor_y)
      pw, ph = math.floor(pw), math.floor(ph)
      if sx ~= last_save_x or sy ~= last_save_y then
        last_save_x, last_save_y, last_save_w, last_save_h = sx, sy, pw, ph
        saveRect(sx, sy, pw, ph)
      end
    else
      -- Keep the context alive with a zero-footprint dummy.
      reaper.ImGui_Dummy(ctx, 1, 1)
    end
    reaper.ImGui_End(ctx)
  end
  reaper.ImGui_PopFont(ctx)
  reaper.ImGui_PopStyleVar(ctx, 3)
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
