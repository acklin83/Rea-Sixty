-- Shows the focused-track panel, the mode banner and the mode ring one after
-- the other, a few seconds each, so each can be photographed from outside.
-- No mouse, no keys. For the three small windows that stay ReaImGui (its
-- sibling for the ImGui settings window, settings_window_cycle.lua, went with
-- that window; last in 4b4c03ff).
--
-- For looking at a build on the test machine:
--   reaper -nosplash -new /path/to/companion_windows_cycle.lua
-- It writes the step it shows to /tmp/rs_step.txt ("shown <n> <name>", then
-- "done"); take the screenshot when that line changes. When the two scripts
-- are not on disk it writes "error: ..." and stops.
--
-- The steps:
--   1 panel         as shipped: two lines, CS above BC, with a plug-in each
--   2 panel_all     all nine blocks on, with the mode-change line above them
--   3 panel_empty   as shipped, nothing on the track ("CS —")
--   4 banner        one mode change
--   5 banner_two    two changes in the same moment, joined with "  |  "
--   6 ring          Jog ring, live mode in the middle, two neighbours each side
--   7 ring_whole    a ring short enough to be listed whole
--
-- How it gets there without a surface:
--   * It starts the two scripts the extension has written to
--     Scripts/rea-sixty/ (as the extension's own toggle does), unless they
--     run already, and stops the ones it started.
--   * The windows show what the extension publishes in ExtState "rea_sixty".
--     For its run this script writes sample values into the same keys
--     (overlay*, mode_banner, mode_ring), every tick, because the extension
--     only writes a key again when its own value changes. At the end the keys
--     are put back to what they were at the start; what the extension
--     published in between is lost until that value changes again. So this is
--     for a look at a freshly started REAPER, not for a session in use.
--   * An empty project gets one track for the panel to name, removed again at
--     the end.
--   * It shows the FACTORY look: for its run it takes the stored look and
--     layout of both windows away (colours, font size, corner radius, shown
--     elements, order, row breaks, banner duration, ring neighbours) and puts
--     every value back before it writes "done". Stop REAPER before "done" and
--     they are not put back.
--   * Position and size of the windows are left alone: a panel that was sized
--     by hand stays that size.

local SECT = "rea_sixty"
local DIR  = reaper.GetResourcePath() .. "/Scripts/rea-sixty/"

local function log(s) local o = io.open("/tmp/rs_step.txt", "w"); if o then o:write(s .. "\n"); o:close() end end
local function ext(key) return reaper.GetExtState(SECT, key) end

-- A key set for the run and put back afterwards, exactly: one that was not
-- stored is deleted again, so "never touched" stays "never touched".
local saved = {}
local function hold(key, value, persist)
  if saved[key] == nil then
    saved[key] = { had = reaper.HasExtState(SECT, key), old = ext(key), persist = persist }
  end
  -- Only when it differs: this is called every tick.
  if value == nil then
    if reaper.HasExtState(SECT, key) then reaper.DeleteExtState(SECT, key, persist) end
  elseif ext(key) ~= value or not reaper.HasExtState(SECT, key) then
    reaper.SetExtState(SECT, key, value, persist)
  end
end
local function putBack()
  for key, s in pairs(saved) do
    if s.had then reaper.SetExtState(SECT, key, s.old, s.persist)
    else reaper.DeleteExtState(SECT, key, s.persist) end
  end
  saved = {}
end

-- The stored look of both windows, away for the run.
local LOOK = { "focused_panel_bg", "focused_panel_border", "focused_panel_corner", "focused_panel_font",
               "focused_panel_track_color", "focused_panel_track_abbr", "focused_panel_track_after",
               "focused_panel_center_h", "focused_panel_center_v", "focused_panel_arrange",
               "focused_panel_order",
               "mode_banner_bg", "mode_banner_fg", "mode_banner_font", "mode_banner_secs",
               "mode_ring_wings" }
-- The panel's elements, and what each is as shipped.
local ELEMENTS = { focused_panel_params = "1", focused_panel_trackname = "1", focused_panel_open_click = "1",
                   focused_panel_fav_mode = "0", focused_panel_fav_set = "0", focused_panel_cycle = "0",
                   focused_panel_mode = "0", focused_panel_uf1enc = "0", focused_panel_jog = "0",
                   focused_panel_u8bank = "0", focused_panel_banner = "0", focused_panel_buttons = "0" }

local function elements(all)
  for key, shipped in pairs(ELEMENTS) do hold(key, all and "1" or shipped, true) end
  -- As shipped: CS above BC. All on: the rows of the mockup.
  hold("focused_panel_breaks", all and "bc,fav,mode,uf1enc,u8bank" or "bc", true)
end

-- A script of the extension, started the way the extension starts it.
local started = {}
local function start(file, runkey)
  if ext(runkey) == "1" then return true end
  local f = io.open(DIR .. file, "r")
  if not f then return false end
  f:close()
  local id = reaper.AddRemoveReaScript(true, 0, DIR .. file, true)
  if not id or id <= 0 then return false end
  reaper.Main_OnCommand(id, 0)
  started[#started + 1] = runkey
  return true
end

-- The track the panel names.
local track, made_track = reaper.GetTrack(0, 0), false
if not track then
  reaper.InsertTrackAtIndex(0, false)
  reaper.TrackList_AdjustWindows(false)
  track, made_track = reaper.GetTrack(0, 0), true
end
local guid = track and reaper.GetTrackGUID(track) or ""

-- What the extension would publish for a Channel Strip and a Bus Comp on that
-- track. Transient keys, as the extension writes them.
local function panelData(filled)
  local on = ext("overlay"):match("^(%d)") or "0"   -- the mixer marks stay as they are
  hold("overlay_focus", guid, false)
  hold("overlay", on .. ";9001;9001;" .. (filled and (guid .. ",0,1;") or ""), false)
  hold("overlay_name_cs", filled and "VST3: bx_console SSL 4000 G (Plugin Alliance)" or "", false)
  hold("overlay_name_bc", filled and "VST3: bx_townhouse Buss Compressor (Plugin Alliance)" or "", false)
  hold("overlay_key_cs", "", false)
  hold("overlay_key_bc", "", false)
  hold("overlay_param_cs", filled and "LPF Frequency\t12.0 kHz" or "", false)
  hold("overlay_param_bc", "", false)
  hold("overlay_idx_cs", "", false)                  -- no index: a click opens nothing
  hold("overlay_idx_bc", "", false)
end

-- A mode change, as the extension announces it: "<text>\t<seq>". A fresh seq
-- restarts the two seconds, so a step that shows one fires it again and again.
local seq = (tonumber(ext("mode_banner"):match("\t(%d+)$")) or 0) + 100000
local function flash(text)
  seq = seq + 1
  reaper.SetExtState(SECT, "mode_banner", text .. "\t" .. seq, false)
end

local BULLET = " \xE2\x80\xA2 "
local steps = {
  { "panel",       function() elements(false); panelData(true) end },
  { "panel_all",   function() elements(true);  panelData(true) end, flash = "Encoder" .. BULLET .. "Markers" },
  { "panel_empty", function() elements(false); panelData(false) end },
  { "banner",      function() end, flash = "Encoder" .. BULLET .. "Markers" },
  { "banner_two",  function() end, flash = "Sel" .. BULLET .. "Rec Arm  |  Encoder" .. BULLET .. "Markers" },
  { "ring",        function() hold("mode_ring", "Jog\t2\tPlayhead\tScrub\tItems\tEnvelope\tRazor Edit\tFades\tLanes", false) end },
  { "ring_whole",  function() hold("mode_ring", "Encoder\t1\tChannel Select\tMarkers\tNudge", false) end },
}

local function finish()
  putBack()
  for _, runkey in ipairs(started) do reaper.SetExtState(SECT, runkey, "0", false) end
  if made_track and track and reaper.ValidatePtr2(0, track, "MediaTrack*") then reaper.DeleteTrack(track) end
  log("done")
end

-- The extension starts what the user has switched on about a second after
-- REAPER is up, and would stop a script it finds running that is switched
-- off. So wait that out first.
local i, phase, t0, last_flash = 0, "wait", reaper.time_precise(), 0
log("start")
local function step()
  local now = reaper.time_precise()
  if phase == "wait" and now - t0 > 3.0 then
    -- The panel reads its place and size once, at its start: large enough for
    -- the step with every block on, so nothing of it is cut off in the picture.
    -- (A panel the extension has already started keeps the size it has.)
    hold("focused_panel_imgui_rect", "140,560,940,250", true)
    local ok = start("rea_sixty_focused_panel_imgui.lua", "focused_panel_imgui_running")
           and start("rea_sixty_mode_banner.lua", "mode_banner_running")
    if not ok then
      finish()
      log("error: the scripts are not in " .. DIR .. " (is the extension loaded?)")
      return
    end
    phase, t0 = "started", now
  elseif phase == "started" and now - t0 > 0.5 then
    -- Only now, with both scripts up: the panel moves an old layout to the
    -- present keys when it starts, and that has to meet the stored values.
    for _, key in ipairs(LOOK) do hold(key, nil, true) end
    elements(false)
    phase, t0 = "next", now
  elseif phase == "next" and now - t0 > 1.0 then
    i = i + 1
    if i > #steps then finish(); return end
    hold("mode_ring", "", false)                       -- the ring wins over the banner
    phase, t0, last_flash = "settle", now, 0
  elseif phase == "settle" and now - t0 > 1.5 then
    log("shown " .. i .. " " .. steps[i][1])
    phase, t0 = "hold", now
  elseif phase == "hold" and now - t0 > 4.0 then
    phase, t0 = "next", now
  end
  if (phase == "settle" or phase == "hold") and steps[i] then
    steps[i][2]()                                      -- every tick: see the head of this file
    if steps[i].flash and now - last_flash > 1.0 then
      flash(steps[i].flash)
      last_flash = now
    end
  end
  reaper.defer(step)
end
step()
