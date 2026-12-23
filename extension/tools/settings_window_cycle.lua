-- Opens the ImGui settings window on one pane after the other, a few seconds
-- each, so every pane can be photographed from outside. No mouse, no keys.
--
-- For looking at a build on the test machine:
--   reaper -nosplash -new /path/to/settings_window_cycle.lua
-- It writes the pane it shows to /tmp/rs_step.txt ("shown <n> <pane>", then
-- "done"); take the screenshot when that line changes. It turns "Reopen on last
-- tab viewed" on for its run and off again at the end, and leaves
-- settings_last_tab on its last pane.
-- A Modes tab is only honoured for the first Modes step of a REAPER session.
local steps = { {"favourites"}, {"modes", "3"}, {"manual"}, {"exchange"}, {"devices"} }
local toggle = reaper.NamedCommandLookup("_REASIXTY_TOGGLE_SETTINGS")
local i, phase, t0 = 0, "open", reaper.time_precise() + 3.0
local function log(s) local f = io.open("/tmp/rs_step.txt", "w"); f:write(s .. "\n"); f:close() end
log("start toggle=" .. tostring(toggle))
reaper.SetExtState("rea_sixty", "settings_reopen_last_tab", "1", true)
local function step()
  local now = reaper.time_precise()
  if phase == "open" and now - t0 > 1.5 then
    i = i + 1
    if i > #steps then
      reaper.SetExtState("rea_sixty", "settings_reopen_last_tab", "0", true)
      reaper.SetExtState("rea_sixty", "modes_subtab", "3", true)
      log("done")
      return
    end
    reaper.SetExtState("rea_sixty", "settings_last_tab", steps[i][1], true)
    if steps[i][2] then reaper.SetExtState("rea_sixty", "modes_subtab", steps[i][2], true) end
    reaper.Main_OnCommand(toggle, 0)
    phase, t0 = "shown", now
  elseif phase == "shown" and now - t0 > 4.0 then
    log("shown " .. i .. " " .. steps[i][1])
    phase, t0 = "hold", now
  elseif phase == "hold" and now - t0 > 4.0 then
    reaper.Main_OnCommand(toggle, 0)
    phase, t0 = "open", now
  end
  reaper.defer(step)
end
if toggle ~= 0 then step() end
