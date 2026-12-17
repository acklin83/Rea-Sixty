-- The UF1's meter screens (plan 19, F5 (12)): soft key 1 steps through the four.
local views = { "overview", "analogue", "rta", "loudness" }
local at = 1
local face

local function show()
    face:show {
        screen = "meter",
        meter = {
            view = views[at],
            readouts = { "-1.0", "-3.2", "-4.0" },
            rms = -12, peak = { l = -3, r = -4 }, gonio = { { 0, 0.5 } },
            needle = 0, bands = { -10, -20 }, band = 1000,
            loudness = { { value = "-23.0", unit = "LUFS", caption = "Integrated" } },
            history = { -24, -23 }, range = 2,
        },
        softKeys = { { label = "VIEW" } },
    }
end

face = orc.uf1.face {
    onSoftKey = function(key, down)
        if not down or key ~= 1 then return end
        at = at % #views + 1
        show()
    end,
}
show()
