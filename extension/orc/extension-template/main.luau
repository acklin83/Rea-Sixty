-- A starting point for an ORC extension: a face on the UF8 that counts.
-- V-Pot 1 counts up and down, soft key 1 resets, and an action does the same for
-- any key. Rename the id in extension.json before you change anything else.
-- The API: extensions-api.md. Every call is there; nothing else exists.

local count = orc.store.get("count") or 0
local face

local function draw()
    face:show {
        strips = { [1] = { name = "Count", value = tostring(count), ring = (count % 100) / 100 } },
        softKeys = { [1] = { label = "Reset", lamp = "dim" } },
    }
end

local function set(n)
    count = n
    orc.store.set("count", count)
    draw()
end

face = orc.uf8.face {
    name = "Counter",
    onVpot = function(pot, steps)
        if pot == 1 then set(count + steps) end
    end,
    onSoftKey = function(key, down)
        if key == 1 and down then set(0) end
    end,
}

orc.actions.add { id = "reset", name = "Reset the counter", run = function() set(0) end }

draw()
