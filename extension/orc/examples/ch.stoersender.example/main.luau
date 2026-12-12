-- An example extension for ORC: eight levels on the UF8, nothing on the network.
--
-- A fader or a V-Pot sets a strip's level, SOLO sets it to 100 %, CUT to 0 %, a
-- push on the V-Pot to 50 %, SEL marks the strip. Soft keys 1 to 3 set every
-- level at once, soft key 8 and FLIP freeze them, the CHANNEL encoder moves all
-- eight. The levels survive a restart (orc.store).
--
-- Put "Show Example" on a key to call the face up; LAYER 1 goes back.

local levels = {}
local marked = {}
for i = 1, 8 do
    levels[i] = orc.store.get("level" .. i) or 0.5
    marked[i] = false
end
local frozen = false

local colours = { Blue = "0099FF", Green = "3FCF6A", Orange = "FF8C1A" }

local function percent(v)
    return tostring(math.floor(v * 100 + 0.5)) .. "%"
end

local face

local function draw()
    local colour = colours[orc.settings.get("colour")] or colours.Blue
    local showPercent = orc.settings.get("showPercent")
    local strips = {}
    for i = 1, 8 do
        local v = levels[i]
        strips[i] = {
            name = "Level " .. i,
            value = showPercent and percent(v) or string.format("%.2f", v),
            readout = percent(v),
            colour = colour,
            fader = v,
            ring = v,
            meter = v,
            sel = marked[i],
            solo = v >= 1,
            cut = v <= 0,
        }
    end
    face:show {
        strips = strips,
        softKeys = {
            { label = "All 0", lamp = "dim" },
            { label = "All 50", lamp = "dim" },
            { label = "All 100", lamp = "dim" },
            [8] = { label = frozen and "Frozen" or "Live", lamp = frozen and "bright" or "dim", colour = "FF8C1A" },
        },
        keys = { flip = frozen and "bright" or "dim" },
    }
end

local function set(i, v)
    if frozen then return end
    levels[i] = math.clamp(v, 0, 1)
    orc.store.set("level" .. i, levels[i])
end

local function setAll(v)
    for i = 1, 8 do set(i, v) end
    draw()
end

local function freeze()
    frozen = not frozen
    draw()
end

face = orc.uf8.face {
    name = "Example",
    onFader = function(strip, pos)
        set(strip, pos)
        draw()
    end,
    onVpot = function(pot, steps)
        set(pot, levels[pot] + steps * 0.01)
        draw()
    end,
    onKey = function(strip, which)
        if which == "solo" then set(strip, 1)
        elseif which == "cut" then set(strip, 0)
        elseif which == "push" then set(strip, 0.5)
        elseif which == "sel" then marked[strip] = not marked[strip] end
        draw()
    end,
    onChannel = function(steps)
        for i = 1, 8 do set(i, levels[i] + steps * 0.01) end
        draw()
    end,
    onButton = function(name, down)
        if name == "flip" and down then freeze() end
    end,
    onSoftKey = function(key, down)
        if not down then return end
        if key == 1 then setAll(0)
        elseif key == 2 then setAll(0.5)
        elseif key == 3 then setAll(1)
        elseif key == 8 then freeze() end
    end,
}

orc.actions.add { id = "reset", name = "All levels to 50%", label = "All 50%", run = function() setAll(0.5) end }
orc.actions.add {
    id = "freeze", name = "Freeze the levels", label = "Freeze", kind = "toggle",
    run = freeze,
    state = function() return frozen end,
}

orc.settings.schema {
    { type = "note", label = "Eight levels on the UF8, to try out extensions. Nothing leaves ORC." },
    { type = "toggle", key = "showPercent", label = "Show percent", default = true },
    { type = "choice", key = "colour", label = "Colour", options = { "Blue", "Green", "Orange" }, default = "Blue" },
    { type = "button", key = "reset", label = "All levels to 50%", run = function() setAll(0.5) end },
    { type = "status", key = "average", label = "Average" },
}

local function average()
    local sum = 0
    for i = 1, 8 do sum = sum + levels[i] end
    orc.settings.status("average", percent(sum / 8))
end

orc.on("settings", function() draw() end)
orc.on("start", function()
    draw()
    average()
end)
orc.timer.every(500, average)
