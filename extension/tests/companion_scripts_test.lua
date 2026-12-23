-- Runs the focused-track panel and the mode banner (extension/scripts/) for a
-- few frames against a stand-in for REAPER and ReaImGui, without either.
--
--   lua companion_scripts_test.lua <extension/scripts> <scratch dir> [dump file]
--
-- What it holds the two scripts to:
--   * a frame leaves nothing pushed: font, style colour, style var, id, group,
--     disabled, window, popup, menu, combo all come back to where they started;
--   * a sign Archivo lacks (the ring's marker, the two arrows, the grip, a name
--     in another script) is drawn in the system font, everything else in Archivo;
--   * without the font files, without CreateFontFromFile, and with a file
--     ReaImGui refuses, the script runs on and draws everything in 'sans-serif';
--   * an untouched colour is the factory value, a stored one is the user's;
--   * the typeface block, written out in both scripts, is the same in both.
--
-- With a dump file it also writes every text it was asked to draw, frame by
-- frame, with the runs of one text joined again: run it on two versions of the
-- scripts and compare the files to see that no text changed.
--
-- The stand-in knows nothing about layout: sizes and positions are made up.
-- It checks the calls, not the picture.

local SCRIPTS, SCRATCH, DUMP = arg[1], arg[2], arg[3]
assert(SCRIPTS and SCRATCH, "usage: lua companion_scripts_test.lua <scripts dir> <scratch dir> [dump file]")

local failures = 0
local function check(cond, what)
  if not cond then
    failures = failures + 1
    io.stderr:write("FAIL: " .. what .. "\n")
  end
end

local function readAll(path)
  local f = assert(io.open(path, "rb")); local s = f:read("*a"); f:close(); return s
end
local function writeAll(path, s)
  local f = assert(io.open(path, "wb")); f:write(s); f:close()
end

-- A resource path with the fonts where the extension writes them, and one without.
local WITH, WITHOUT = SCRATCH .. "/with-fonts", SCRATCH .. "/without-fonts"
os.execute('mkdir -p "' .. WITH .. '/Scripts/rea-sixty/fonts" "' .. WITHOUT .. '/Scripts"')
local have_fonts = io.open(SCRIPTS .. "/fonts/Archivo-Regular.ttf", "rb")
if have_fonts then
  have_fonts:close()
  for _, n in ipairs { "Archivo-Regular.ttf", "Archivo-SemiBold.ttf" } do
    writeAll(WITH .. "/Scripts/rea-sixty/fonts/" .. n, readAll(SCRIPTS .. "/fonts/" .. n))
  end
end

local dump = DUMP and assert(io.open(DUMP, "w")) or nil

------------------------------------------------------------------------
-- The stand-in
------------------------------------------------------------------------
-- opts: resource (path), ext (ExtState at start), no_file_api,
--       refuse_files (PushFont raises for a font from a file: true = always,
--       a number = from that frame on, as when the file goes away under it),
--       popup (BeginPopup answers true), combo (BeginCombo answers true)
local function makeWorld(opts)
  local w = {
    ext = {}, deferred = nil, now = 100.0, frame = 0,
    depth = { font = 0, color = 0, var = 0, id = 0, group = 0, disabled = 0,
              window = 0, popup = 0, menu = 0, combo = 0 },
    fonts = {},          -- stack of font objects
    colors = {},         -- stack of { idx, value }
    drawn = {},          -- this frame: { kind, text, font }
    pushed_colors = {},  -- this frame: idx name -> last value pushed
    errors = {},
  }
  for k, v in pairs(opts.ext or {}) do w.ext[k] = v end

  local r = {}
  local const_id = {}
  local function constant(name)
    if not const_id[name] then const_id[name] = { name = name } end
    return const_id[name]
  end
  local function topFont() return w.fonts[#w.fonts] end
  local function draw(kind, text) w.drawn[#w.drawn + 1] = { kind = kind, text = text, font = topFont() } end

  r.get_action_context = function() return false, "script.lua", 0, 40000 end
  r.GetExtState   = function(_, key) return w.ext[key] or "" end
  r.SetExtState   = function(_, key, val) w.ext[key] = val end
  r.SetToggleCommandState = function() end
  r.RefreshToolbar2 = function() end
  r.GetResourcePath = function() return opts.resource end
  r.time_precise  = function() return w.now end
  r.defer         = function(f) w.deferred = f end
  r.atexit        = function() end
  r.APIExists     = function() return true end
  r.MB            = function() end
  r.GetMasterTrack = function() return "master" end
  r.CountTracks   = function() return 1 end
  r.GetTrack      = function() return "track1" end
  r.GetTrackGUID  = function(t) return t == "track1" and "{11111111-1111-1111-1111-111111111111}" or "{0}" end
  r.GetTrackName  = function() return true, opts.track_name or "Track 1" end
  r.GetTrackColor = function() return 0 end
  r.ValidatePtr2  = function() return true end
  r.NamedCommandLookup = function() return 1 end
  r.ReverseNamedCommandLookup = function() return "RS1234" end
  r.Main_OnCommand = function() end

  r.ImGui_CreateContext = function() return { ctx = true } end
  r.ImGui_CreateFont = function(family) return { sys = family } end
  if not opts.no_file_api then
    r.ImGui_CreateFontFromFile = function(file) return { file = file } end
  end
  r.ImGui_Attach = function() end
  r.ImGui_PushFont = function(_, font, size)
    if type(font) ~= "table" then error("PushFont: not a font") end
    if font.file and opts.refuse_files
       and (opts.refuse_files == true or w.frame >= opts.refuse_files) then
      error("the font could not be loaded")
    end
    if type(size) ~= "number" then error("PushFont: no size") end
    w.fonts[#w.fonts + 1] = font; w.depth.font = w.depth.font + 1
  end
  r.ImGui_PopFont = function() w.fonts[#w.fonts] = nil; w.depth.font = w.depth.font - 1 end
  r.ImGui_PushStyleColor = function(_, idx, val)
    w.depth.color = w.depth.color + 1
    w.pushed_colors[idx.name] = val
  end
  r.ImGui_PopStyleColor = function(_, n) w.depth.color = w.depth.color - (n or 1) end
  r.ImGui_PushStyleVar = function() w.depth.var = w.depth.var + 1 end
  r.ImGui_PopStyleVar  = function(_, n) w.depth.var = w.depth.var - (n or 1) end
  r.ImGui_PushID  = function() w.depth.id = w.depth.id + 1 end
  r.ImGui_PopID   = function() w.depth.id = w.depth.id - 1 end
  r.ImGui_BeginGroup = function() w.depth.group = w.depth.group + 1 end
  r.ImGui_EndGroup   = function() w.depth.group = w.depth.group - 1 end
  r.ImGui_BeginDisabled = function() w.depth.disabled = w.depth.disabled + 1 end
  r.ImGui_EndDisabled   = function() w.depth.disabled = w.depth.disabled - 1 end
  r.ImGui_Begin = function() w.depth.window = w.depth.window + 1; return true, true end
  r.ImGui_End   = function() w.depth.window = w.depth.window - 1 end
  r.ImGui_BeginPopup = function()
    if opts.popup then w.depth.popup = w.depth.popup + 1; return true end
    return false
  end
  r.ImGui_EndPopup = function() w.depth.popup = w.depth.popup - 1 end
  r.ImGui_BeginMenu = function(_, label) draw("menu", label); w.depth.menu = w.depth.menu + 1; return true end
  r.ImGui_EndMenu   = function() w.depth.menu = w.depth.menu - 1 end
  r.ImGui_BeginCombo = function(_, _, preview)
    draw("combo", preview)
    if opts.combo then w.depth.combo = w.depth.combo + 1; return true end
    return false
  end
  r.ImGui_EndCombo = function() w.depth.combo = w.depth.combo - 1 end
  r.ImGui_BeginDragDropSource = function() return false end
  r.ImGui_BeginDragDropTarget = function() return false end

  r.ImGui_TextColored  = function(_, _, text) draw("text", text) end
  r.ImGui_Text         = function(_, text) draw("text", text) end
  r.ImGui_TextDisabled = function(_, text) draw("item", text) end
  r.ImGui_Button       = function(_, label) draw("button", label); return false end
  r.ImGui_Selectable   = function(_, label) draw("row", label); return false end
  r.ImGui_MenuItem     = function(_, label) draw("item", label); return false end
  r.ImGui_Checkbox     = function(_, label) draw("check", label); return false end
  r.ImGui_SetTooltip   = function(_, text) draw("tip", text) end
  -- Texts of one line: SameLine with no gap joins, anything else parts.
  r.ImGui_SameLine     = function(_, _, spacing) w.drawn[#w.drawn + 1] = { kind = "same", gap = spacing or -1 } end

  r.ImGui_CalcTextSize = function(_, text) return #text * 8, 18 end
  r.ImGui_GetContentRegionAvail = function() return 600, 200 end
  r.ImGui_GetCursorPos = function() return 0, 0 end
  r.ImGui_GetCursorPosX = function() return 0 end
  r.ImGui_GetCursorScreenPos = function() return 0, 0 end
  r.ImGui_GetWindowPos  = function() return 100, 100 end
  r.ImGui_GetWindowSize = function() return 320, 68 end
  r.ImGui_GetItemRectSize = function() return 100, 20 end
  r.ImGui_GetWindowDockID = function() return 0 end
  r.ImGui_IsWindowHovered = function() return false end
  r.ImGui_IsItemHovered = function() return opts.hover or false end
  r.ImGui_IsItemClicked = function() return false end
  r.ImGui_IsMouseClicked = function() return false end

  -- Everything else: a constant (Col_*, StyleVar_*, WindowFlags_*, ...) answers
  -- with a value of its own, any other call does nothing.
  setmetatable(r, { __index = function(_, name)
    if type(name) ~= "string" or name:sub(1, 6) ~= "ImGui_" then return nil end
    if name:find("^ImGui_Col_") or name:find("^ImGui_StyleVar_") then
      return function() return constant(name) end
    end
    if name:find("Flags_") or name:find("^ImGui_MouseCursor_") or name:find("^ImGui_Cond_") then
      return function() return 0 end
    end
    return function() end
  end })

  w.reaper = r
  return w
end

-- Start a script in a world and run `frames` frames; each frame is checked for
-- balance and handed to `each(frameNo, world)`.
local function run(script, opts, frames, each)
  local w = makeWorld(opts)
  local env = setmetatable({ reaper = w.reaper }, { __index = _G })
  local chunk = assert(loadfile(SCRIPTS .. "/" .. script, "t", env))
  local ok, err = pcall(chunk)
  check(ok, script .. " (" .. opts.name .. ") start: " .. tostring(err))
  for n = 1, frames do
    local f = w.deferred
    if not f then check(false, script .. " (" .. opts.name .. ") stopped before frame " .. n); break end
    w.deferred = nil
    w.frame = n
    w.drawn, w.pushed_colors = {}, {}
    if opts.before then opts.before(n, w) end
    ok, err = pcall(f)
    check(ok, script .. " (" .. opts.name .. ") frame " .. n .. ": " .. tostring(err))
    for kind, d in pairs(w.depth) do
      check(d == 0, script .. " (" .. opts.name .. ") frame " .. n .. ": " .. kind .. " left at " .. d)
    end
    if dump then
      -- Texts joined across SameLine(0, 0), which is how one text's runs and one
      -- line's pieces are put next to each other.
      local out, cur, joined = {}, nil, false
      for _, d in ipairs(w.drawn) do
        if d.kind == "same" then
          joined = (d.gap == 0)
        else
          if d.kind == "text" and cur and joined then cur = cur .. d.text
          else
            if cur then out[#out + 1] = cur end
            cur = (d.kind == "text") and d.text or nil
            if d.kind ~= "text" then out[#out + 1] = d.kind .. ":" .. d.text end
          end
          joined = false
        end
      end
      if cur then out[#out + 1] = cur end
      dump:write(script, " ", opts.name, " ", n, "\n  ", table.concat(out, "\n  "), "\n")
    end
    if each then each(n, w) end
    w.now = w.now + 0.033
  end
  return w
end

local function fontOf(w, kind, text)
  for _, d in ipairs(w.drawn) do
    if d.kind == kind and d.text == text then return d.font end
  end
  return nil
end
local function isArchivo(f, weight) return f and f.file and f.file:find(weight, 1, true) ~= nil end
local function isSans(f) return f and f.sys == "sans-serif" end
local function allSans(w, label)
  for _, d in ipairs(w.drawn) do
    if d.kind ~= "same" then check(isSans(d.font), label .. ": '" .. tostring(d.text) .. "' is not in sans-serif") end
  end
end

------------------------------------------------------------------------
-- Mode banner
------------------------------------------------------------------------
local BANNER = "rea_sixty_mode_banner.lua"
local RING = "Jog\t2\tPlayhead\tScrub\tItems\tEnvelope\tRazor Edit\tFades\tLanes"
local function flash(text, seq) return function(n, w) if n == 2 then w.ext.mode_banner = text .. "\t" .. seq end end end

if have_fonts then
  run(BANNER, { name = "flash", resource = WITH, before = flash("Encoder \xE2\x80\xA2 Markers", 7) }, 4,
    function(n, w)
      if n < 2 then return end
      check(isArchivo(fontOf(w, "text", "Encoder \xE2\x80\xA2 Markers"), "SemiBold"),
            "banner: the flash text is one piece in Archivo SemiBold")
      check(w.pushed_colors.ImGui_Col_WindowBg == ((0x24262C << 8) | 0xF0), "banner: factory background")
    end)

  run(BANNER, { name = "ring", resource = WITH, ext = { mode_ring = RING } }, 3,
    function(_, w)
      check(isArchivo(fontOf(w, "text", "Jog"), "Regular"), "ring: caption in Archivo Regular")
      check(isArchivo(fontOf(w, "text", "   Playhead"), "Regular"), "ring: a neighbour in Archivo Regular")
      check(isSans(fontOf(w, "text", "\xE2\x96\xB8 ")), "ring: the marker in the system font")
      check(isArchivo(fontOf(w, "text", "Items"), "SemiBold"), "ring: the live mode in Archivo SemiBold")
    end)

  run(BANNER, { name = "ring-whole", resource = WITH, ext = { mode_ring = "Encoder\t0\tChannel Select\tMarkers" } }, 2)

  run(BANNER, { name = "menu", resource = WITH, popup = true, before = flash("Sel \xE2\x80\xA2 Select  |  Encoder \xE2\x80\xA2 Markers", 3) }, 4,
    function(n, w)
      if n < 2 then return end
      check(isArchivo(fontOf(w, "item", "Font size\xE2\x80\xA6"), "Regular"), "banner menu: Archivo has the ellipsis")
    end)

  run(BANNER, { name = "user-colours", resource = WITH,
                ext = { mode_banner_bg = tostring(0x112233), mode_banner_fg = tostring(0x445566) },
                before = flash("FLIP \xE2\x80\xA2 On", 9) }, 3,
    function(n, w)
      if n < 2 then return end
      check(w.pushed_colors.ImGui_Col_WindowBg == ((0x112233 << 8) | 0xF0), "banner: a stored background stays")
    end)

  run(BANNER, { name = "refused", resource = WITH, refuse_files = true, ext = { mode_ring = RING } }, 3,
    function(_, w) allSans(w, "banner, file refused") end)
  run(BANNER, { name = "old-reaimgui", resource = WITH, no_file_api = true, ext = { mode_ring = RING } }, 3,
    function(_, w) allSans(w, "banner, no CreateFontFromFile") end)
  run(BANNER, { name = "refused-later", resource = WITH, refuse_files = 3, ext = { mode_ring = RING } }, 5,
    function(n, w)
      if n == 2 then check(isArchivo(fontOf(w, "text", "Jog"), "Regular"), "banner: Archivo until the file goes") end
      if n >= 4 then allSans(w, "banner, file refused from frame 3") end
    end)
end
run(BANNER, { name = "no-files", resource = WITHOUT, ext = { mode_ring = RING } }, 3,
  function(_, w)
    allSans(w, "banner, no font files")
    check(fontOf(w, "text", "\xE2\x96\xB8 Items") ~= nil, "banner, no font files: the live line is one piece, as before")
  end)
run(BANNER, { name = "no-files-flash", resource = WITHOUT, popup = true, before = flash("Bank \xE2\x80\xA2 Mix", 2) }, 3)

------------------------------------------------------------------------
-- Focused-track panel
------------------------------------------------------------------------
local PANEL = "rea_sixty_focused_panel_imgui.lua"
local GUID = "{11111111-1111-1111-1111-111111111111}"
local function panelExt(extra)
  local e = {
    overlay = "0;1;1;" .. GUID .. ",0,1;",
    overlay_focus = GUID,
    overlay_name_cs = "VST3: bx_console SSL 4000 G (Plugin Alliance)",
    overlay_name_bc = "VST3: bx_townhouse Buss Compressor (Plugin Alliance)",
    overlay_param_cs = "LPF Frequency\t12.0 kHz",
    overlay_idx_cs = "0", overlay_idx_bc = "1",
    overlay_fav = "10\tDrums\t",
    overlay_cs_sets = "Drums\nVocals",
    mode_state = "Select\tChannel Select\tChannel Select\tPlayhead\tMix",
    uf8_selmodes = "0;Select\t;Rec Arm\tselection_mode_rec",
    uf8_encmodes = "1;Channel Select\t;Markers\tencoder_markers",
    uf1_encmodes = "0;Channel Select\t0;Markers\t8",
    uf1_jogmodes = "0;Playhead\tx;Scrub\ty",
    uf8_banks = "0;0\t0\t0\tMix\t0;1\t0\t0\tEdit\t0",
    focused_panel_rowmigrated = "1", focused_panel_breaks = "bc",
  }
  for k, v in pairs(extra or {}) do e[k] = v end
  return e
end
local ALL = { focused_panel_fav_mode = "1", focused_panel_fav_set = "1", focused_panel_mode = "1",
              focused_panel_uf1enc = "1", focused_panel_jog = "1", focused_panel_u8bank = "1",
              focused_panel_cycle = "1", focused_panel_buttons = "1", focused_panel_banner = "1",
              focused_panel_center_h = "1", focused_panel_center_v = "1" }

if have_fonts then
  run(PANEL, { name = "factory", resource = WITH, ext = panelExt() }, 3,
    function(_, w)
      check(isArchivo(fontOf(w, "text", "CS "), "SemiBold"), "panel: the tag in Archivo SemiBold")
      check(isArchivo(fontOf(w, "text", "Track 1  "), "Regular"), "panel: the track name in Archivo Regular")
      check(isArchivo(fontOf(w, "text", "   LPF Frequency"), "Regular"), "panel: the parameter in Archivo Regular")
      check(w.pushed_colors.ImGui_Col_WindowBg == ((0x24262C << 8) | 0xF0), "panel: factory background")
    end)

  run(PANEL, { name = "empty", resource = WITH, ext = { focused_panel_rowmigrated = "1", focused_panel_breaks = "bc" } }, 2,
    function(_, w)
      check(isArchivo(fontOf(w, "text", "\xE2\x80\x94"), "Regular"), "panel: Archivo has the dash for 'no plug-in'")
    end)

  run(PANEL, { name = "all", resource = WITH, ext = panelExt(ALL), combo = true, popup = true, hover = true,
               before = flash("Encoder \xE2\x80\xA2 Markers", 4) }, 4,
    function(_, w)
      check(isSans(fontOf(w, "button", "\xE2\x97\x80##pCS")), "panel: the left arrow in the system font")
      check(isSans(fontOf(w, "button", "\xE2\x96\xB6##nBC")), "panel: the right arrow in the system font")
      check(isArchivo(fontOf(w, "button", "Settings"), "Regular"), "panel: a button in Archivo Regular")
      check(isArchivo(fontOf(w, "combo", "CS: Drums"), "Regular"), "panel: a drop-down in Archivo Regular")
      check(isArchivo(fontOf(w, "item", "Abbreviation length\xE2\x80\xA6"), "Regular"), "panel menu: Archivo has the ellipsis")
    end)

  run(PANEL, { name = "arrange", resource = WITH, ext = panelExt({ focused_panel_arrange = "1", focused_panel_cycle = "1" }) }, 2,
    function(_, w)
      check(isSans(fontOf(w, "button", "\xE2\xA0\xBF")), "panel: the grip in the system font")
    end)

  -- A track and a favourite set named in Cyrillic, a name with a broken byte.
  run(PANEL, { name = "other-script", resource = WITH, track_name = "\xD0\x91\xD0\xB0\xD1\x81 1",
               ext = panelExt({ focused_panel_fav_set = "1", overlay_fav = "10\t\xD0\x91\xD0\xB0\xD1\x81\t",
                                overlay_param_cs = "Gain\xFF\t+3 dB" }) }, 2,
    function(_, w)
      check(isSans(fontOf(w, "text", "\xD0\x91\xD0\xB0\xD1\x81 ")), "panel: Cyrillic letters in the system font")
      check(isArchivo(fontOf(w, "text", "1  "), "Regular"), "panel: the rest of that name in Archivo")
      check(isSans(fontOf(w, "combo", "CS: \xD0\x91\xD0\xB0\xD1\x81")), "panel: a drop-down with such a name in the system font")
      check(isSans(fontOf(w, "text", "\xFF")), "panel: a broken byte goes to the system font")
    end)

  run(PANEL, { name = "user-colours", resource = WITH,
               ext = panelExt({ focused_panel_bg = tostring(0x102030), focused_panel_border = tostring(0x405060) }) }, 2,
    function(_, w)
      check(w.pushed_colors.ImGui_Col_WindowBg == ((0x102030 << 8) | 0xF0), "panel: a stored background stays")
    end)

  run(PANEL, { name = "refused", resource = WITH, refuse_files = true, ext = panelExt(ALL), combo = true }, 3,
    function(_, w) allSans(w, "panel, file refused") end)
  run(PANEL, { name = "old-reaimgui", resource = WITH, no_file_api = true, ext = panelExt(ALL) }, 2,
    function(_, w) allSans(w, "panel, no CreateFontFromFile") end)
  run(PANEL, { name = "refused-later", resource = WITH, refuse_files = 3, ext = panelExt(ALL), combo = true, popup = true }, 5,
    function(n, w) if n >= 4 then allSans(w, "panel, file refused from frame 3") end end)
end
run(PANEL, { name = "no-files", resource = WITHOUT, ext = panelExt(ALL), combo = true, popup = true }, 3,
  function(_, w)
    allSans(w, "panel, no font files")
    check(fontOf(w, "text", "Track 1  ") ~= nil, "panel, no font files: a text is one piece, as before")
  end)

------------------------------------------------------------------------
-- The typeface block is written out in both scripts (each is a file of its
-- own on the user's disk) and has to stay the same in both.
------------------------------------------------------------------------
local function typefaceBlock(script)
  local src = readAll(SCRIPTS .. "/" .. script)
  local a = src:find("-- The characters a TrueType file can draw", 1, true)
  local _, b = src:find("  if many then reaper.ImGui_EndGroup(ctx) end\nend\n", a or 1, true)
  return a and b and src:sub(a, b) or nil
end
local blockA, blockB = typefaceBlock(BANNER), typefaceBlock(PANEL)
check(blockA ~= nil and blockB ~= nil, "the typeface block is found in both scripts")
check(blockA == blockB, "the typeface block is the same in both scripts")

if dump then dump:close() end
if not have_fonts then io.stderr:write("note: no font files beside the scripts, Archivo cases skipped\n") end
if failures > 0 then
  io.stderr:write(failures .. " failure(s)\n")
  os.exit(1)
end
print("companion scripts: ok")
