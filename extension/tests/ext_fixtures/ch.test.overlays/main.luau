-- A test for ext_sim (tests/ext_overlays.sim): overlays on the UF1 and the UC1.
local turns = 0
local o1, o2
local function draw()
    o1:show { pots = { [2] = { name = "Pin", value = tostring(turns), ring = 0.5 } }, keys = { play = "bright" } }
    o2:show { knobs = { level = 0.25 }, keys = { solo = "dim" } }
end
o1 = orc.uf1.overlay {
    onVpot = function(p, n) turns = turns + n; draw() end,
    onButton = function(name, down) if down then orc.log("uf1 " .. name) end end,
}
o2 = orc.uc1.overlay {
    onKnob = function(name, n) orc.log("uc1 " .. name .. " " .. n) end,
    onButton = function(name, down) if down then orc.log("uc1 " .. name) end end,
}
draw()
