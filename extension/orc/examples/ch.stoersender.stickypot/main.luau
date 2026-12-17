-- Sticky Pot for any DAW: one plug-in parameter pinned to a track's V-Pot, while the
-- DAW keeps the rest of the UF8. An example of an overlay working with the DAW
-- Bridge (orc.daw) and of the "ext" lines between a DAW client and an extension.
--
-- ORC's bridge knows tracks, faders and pan, not plug-in parameters. So the work is
-- split: this extension draws and reads the surface, a script on the DAW's side
-- finds and sets the parameter. They talk in "ext" lines (daw-bridge-protocol.md,
-- section 4), in this example:
--
--   from the DAW   { touched = { track, param, name, text, value } }   the parameter touched last
--                  { value = { track, param, text, value } }            a pinned one moved
--   to the DAW     { turn = { track, param, steps } }                  a pinned pot turned
--                  { reset = { track, param } }                        a pinned pot pushed
--
-- Soft key 8 "Pin" arms: the next parameter the DAW reports as touched is pinned to
-- its track. Pinned tracks show the parameter on their V-Pot; a push resets it, a
-- long push (over 600 ms) unpins it. SEL stays the DAW's. The pins are kept (orc.store).

local pins = orc.store.get("pins") or {}   -- track id -> { param, name, text, value }
local armed = false
local pushedAt = {}   -- strip -> orc.now() of the push
local slot = 1
local stripTrack = {}   -- strip 1..8 -> the track id on it now

local overlay

local function save()
    orc.store.set("pins", pins)
end

local function draw()
    local strips = {}
    for s = 1, 8 do
        local p = stripTrack[s] and pins[stripTrack[s]]
        if p then strips[s] = { ring = p.value or 0, value = p.name .. " " .. (p.text or "") } end
    end
    overlay:show {
        strips = strips,
        softKeys = { [8] = { label = armed and "Touch!" or "Pin", lamp = armed and "bright" or "dim", colour = "FFB000" } },
    }
end

-- Which track is on which strip, from the bridge.
local function readStrips()
    slot = orc.daw.active() or 1
    local s = orc.daw.slot(slot)
    for i = 1, 8 do
        local st = s and s.strips[i]
        stripTrack[i] = st and st.present and st.id ~= "" and st.id or nil
    end
    draw()
end

overlay = orc.uf8.overlay {
    under = { "daw" },
    onVpot = function(strip, steps)
        local id = stripTrack[strip]
        local p = id and pins[id]
        if p then orc.daw.send(slot, { turn = { track = id, param = p.param, steps = steps } }) end
    end,
    -- Only the pot's push comes here: the overlay owns the pot of a pinned strip.
    onKey = function(strip, which, down)
        if which ~= "push" then return end
        if down then pushedAt[strip] = orc.now(); return end
        local id = stripTrack[strip]
        local p = id and pins[id]
        if not p or not pushedAt[strip] then return end
        if orc.now() - pushedAt[strip] >= 600 then
            pins[id] = nil
            save()
            draw()
        else
            orc.daw.send(slot, { reset = { track = id, param = p.param } })
        end
        pushedAt[strip] = nil
    end,
    onSoftKey = function(key, down)
        if key == 8 and down then
            armed = not armed
            draw()
        end
    end,
}

orc.daw.on("message", function(fromSlot, v)
    if type(v) ~= "table" then return end
    if type(v.touched) == "table" and armed then
        local t = v.touched
        if type(t.track) == "string" and t.param ~= nil then
            pins[t.track] = { param = t.param, name = tostring(t.name or "Param"), text = tostring(t.text or ""),
                              value = tonumber(t.value) or 0 }
            armed = false
            save()
            draw()
        end
    elseif type(v.value) == "table" then
        local t = v.value
        local p = type(t.track) == "string" and pins[t.track]
        if p and t.param == p.param then
            p.text = tostring(t.text or p.text)
            p.value = tonumber(t.value) or p.value
            save()
            draw()
        end
    end
end)

orc.on("daw", readStrips)
orc.on("start", readStrips)
draw()
