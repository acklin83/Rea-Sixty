-- An example extension for ORC: eight levels on the UF8, nothing on the network.
--
-- A fader or a V-Pot sets a strip's level, SOLO sets it to 100 %, CUT to 0 %, a
-- push on the V-Pot to 50 %, SEL marks the strip. Soft keys 1 to 3 set every
-- level at once, soft key 8 and FLIP freeze them, the CHANNEL encoder moves all
-- eight. The levels survive a restart (orc.store).
--
-- On the UF1 the same levels: the fader and its pot move the strip that is picked,
-- the jog or the channel encoder picks another, the four pots show levels 1 to 4.
--
-- On the UC1 the picked strip too: LEVEL moves it, CHANNEL picks another, SOLO
-- and CUT set it to 100 % and 0 %.
--
-- Put "Show Example" on a key to call the face up; LAYER 1 goes back.

local levels = {}
local marked = {}
for i = 1, 8 do
    levels[i] = orc.store.get("level" .. i) or 0.5
    marked[i] = false
end
local frozen = false
local picked = 1   -- the strip on the UF1's fader

local colours = { Blue = "0099FF", Green = "3FCF6A", Orange = "FF8C1A" }

local function percent(v)
    return tostring(math.floor(v * 100 + 0.5)) .. "%"
end

local face, uf1face, uc1face

local function softKeys(n)
    local keys = {
        { label = "All 0", lamp = "dim" },
        { label = "All 50", lamp = "dim" },
        { label = "All 100", lamp = "dim" },
    }
    keys[n] = { label = frozen and "Frozen" or "Live", lamp = frozen and "bright" or "dim", colour = "FF8C1A" }
    return keys
end

local function drawUf1(colour)
    local v = levels[picked]
    local pots = {}
    for i = 1, 4 do
        pots[i] = { name = "Level " .. i, value = percent(levels[i]), ring = levels[i], colour = colour }
    end
    uf1face:show {
        strip = {
            name = "Level " .. picked, value = percent(v), readout = percent(v), number = picked, info = "Example",
            colour = colour, fader = v, ring = v, meter = v, solo = v >= 1, cut = v <= 0, sel = marked[picked],
        },
        pots = pots,
        softKeys = softKeys(4),
        title = "Example",
        subtitle = picked .. "/8",
        time = tostring(math.floor(v * 100 + 0.5)),
        keys = { flip = frozen and "bright" or "dim" },
    }
end

local function drawUc1(colour)
    local v = levels[picked]
    local function name(i) return "Level " .. ((i - 1) % 8 + 1) end
    uc1face:show {
        title = name(picked), left = name(picked + 7), right = name(picked + 1),
        info = "Example", colour = colour, number = picked,
        readout = "Level " .. percent(v),
        knobs = { level = v },
        keys = { solo = v >= 1 and "bright" or "dim", cut = v <= 0 and "bright" or "dim" },
        meters = { outL = v, outR = v },
    }
end

local function draw()
    local colour = colours[orc.settings.get("colour")] or colours.Blue
    local showPercent = orc.settings.get("showPercent")
    drawUf1(colour)
    drawUc1(colour)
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
        softKeys = softKeys(8),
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

local function onSoftKey(key, down, freezeKey)
    if not down then return end
    if key == 1 then setAll(0)
    elseif key == 2 then setAll(0.5)
    elseif key == 3 then setAll(1)
    elseif key == freezeKey then freeze() end
end

local function pick(steps)
    picked = (picked - 1 + steps) % 8 + 1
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
    onKey = function(strip, which, down)
        if not down then return end   -- on the press; the release comes too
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
    onSoftKey = function(key, down) onSoftKey(key, down, 8) end,
}

uf1face = orc.uf1.face {
    name = "Example",
    onFader = function(pos) set(picked, pos); draw() end,
    onFaderPot = function(steps) set(picked, levels[picked] + steps * 0.01); draw() end,
    onVpot = function(pot, steps) set(pot, levels[pot] + steps * 0.01); draw() end,
    onJog = pick,
    onChannel = pick,
    onSoftKey = function(key, down) onSoftKey(key, down, 4) end,
    onButton = function(name, down)
        if not down then return end
        if name == "solo" then set(picked, 1)
        elseif name == "cut" then set(picked, 0)
        elseif name == "sel" then marked[picked] = not marked[picked]
        elseif name == "flip" then frozen = not frozen end
        draw()
    end,
}

uc1face = orc.uc1.face {
    name = "Example",
    onKnob = function(name, steps)
        if name == "level" then set(picked, levels[picked] + steps * 0.01); draw()
        elseif name == "channel" then pick(steps) end
    end,
    onButton = function(name, down)
        if not down then return end
        if name == "solo" then set(picked, 1)
        elseif name == "cut" then set(picked, 0) end
        draw()
    end,
}

orc.actions.add { id = "reset", name = "All levels to 50%", label = "All 50%", run = function() setAll(0.5) end }
orc.actions.add {
    id = "freeze", name = "Freeze the levels", label = "Freeze", kind = "toggle",
    run = freeze,
    state = function() return frozen end,
}

orc.settings.schema {
    { type = "note", label = "Eight levels on the UF8, the UF1 and the UC1, to try out extensions. Nothing leaves ORC." },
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
