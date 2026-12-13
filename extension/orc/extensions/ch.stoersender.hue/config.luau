-- The Hue settings in Rea-Sixty's own format (hue_config, hue_key), moved word for
-- word from src/HueManager.cpp serialize / deserialize: ORC and REAPER swap them
-- at the handover. The recording light and the marker cues are REAPER's (ORC has
-- no record state); they are carried through unchanged so REAPER keeps them.
-- Pure.

local M = {}

M.SLOTS = 8
M.SCENES = 8
M.LABEL_CHARS = 8

local function sanitize(s)
    return (string.gsub(s or "", "[\t\n\r;]", " "))
end
M.sanitize = sanitize

local function atoi(s)
    local n = string.match(s or "", "^%s*([+-]?%d+)")
    return n and tonumber(n) or 0
end
local function toInt(s, dflt)
    if s == nil or s == "" then return dflt or 0 end
    return atoi(s)
end
local function toU32(s)
    local n = string.match(s or "", "^%s*(%d+)")
    return n and tonumber(n) or 0
end

function M.newSlot()
    return { enabled = false, label = "", kind = "light", rid = "", bridgeName = "", groupId = "", colour = 0,
             recLight = false }
end
function M.newSceneSlot()
    return { id = "", label = "", bridgeName = "", rgb = 0xFFFFFF }
end

function M.new()
    local c = {
        ip = "", bridgeId = "", fill = "L",
        controls = { pot = 0, potFlip = 1, push = 0, bottomOff = true, transitionMs = 100 },
        rec = { enabled = false, target = 0, rgb = 0xE02020, brightness = 100, restore = 0, groupId = "",
                restoreSceneId = "", sceneId = "" },
        mrk = { enabled = false, prefix = "hue:", durationMs = 400 },
        slots = {}, scenes = {},
    }
    for i = 1, M.SLOTS do c.slots[i] = M.newSlot() end
    for i = 1, M.SCENES do c.scenes[i] = M.newSceneSlot() end
    return c
end

local function cInt(x)   -- C's static_cast<int>(x + 0.5) for the brightness
    return math.floor(x + 0.5)
end

function M.serialize(c)
    local out = { "V1;" }
    out[#out + 1] = "ip\t" .. sanitize(c.ip) .. "\t" .. sanitize(c.bridgeId) .. ";"
    out[#out + 1] = "fill\t" .. (c.fill == "R" and "1" or "0") .. ";"
    local k = c.controls
    out[#out + 1] = string.format("ctl\t%d\t%d\t%d\t%d\t%d;", k.pot, k.potFlip, k.push, k.bottomOff and 1 or 0,
        k.transitionMs)
    local r = c.rec
    out[#out + 1] = string.format("rec\t%d\t%d\t%d\t%d\t%d\t", r.enabled and 1 or 0, r.target, r.rgb,
        cInt(r.brightness), r.restore) .. sanitize(r.groupId) .. "\t" .. sanitize(r.restoreSceneId) .. "\t"
        .. sanitize(r.sceneId) .. ";"
    out[#out + 1] = string.format("mrk\t%d\t%d\t", c.mrk.enabled and 1 or 0, c.mrk.durationMs)
        .. sanitize(c.mrk.prefix) .. ";"
    for i = 1, M.SLOTS do
        local s = c.slots[i]
        out[#out + 1] = string.format("slot\t%d\t%d\t%d\t%d\t%d\t", i - 1, s.enabled and 1 or 0,
            s.kind == "group" and 1 or 0, s.colour, s.recLight and 1 or 0)
            .. sanitize(s.rid) .. "\t" .. sanitize(s.groupId) .. "\t" .. sanitize(s.label) .. "\t"
            .. sanitize(s.bridgeName) .. ";"
    end
    for i = 1, M.SCENES do
        local s = c.scenes[i]
        out[#out + 1] = string.format("scene\t%d\t%d\t", i - 1, s.rgb) .. sanitize(s.id) .. "\t" .. sanitize(s.label)
            .. "\t" .. sanitize(s.bridgeName) .. ";"
    end
    return table.concat(out)
end

-- A whole config, or nil when nothing in the text is one ("V1" alone is what a
-- cut-off blob looked like: refused, the loaded one stays).
function M.parse(text)
    if text == nil or text == "" then return nil end
    local c = M.new()
    local recognised = 0
    for _, line in ipairs(string.split(string.gsub(text, "\n", ";"), ";")) do
        if line ~= "" then
            local f = string.split(line, "\t")
            local tag = f[1]
            if tag == "ip" and #f >= 3 then
                c.ip, c.bridgeId = f[2], f[3]
                recognised += 1
            elseif tag == "fill" and #f >= 2 then
                c.fill = toInt(f[2]) ~= 0 and "R" or "L"
                recognised += 1
            elseif tag == "ctl" and #f >= 6 then
                c.controls = { pot = toInt(f[2]), potFlip = toInt(f[3]), push = toInt(f[4]),
                               bottomOff = toInt(f[5]) ~= 0, transitionMs = toInt(f[6], 100) }
                recognised += 1
            elseif tag == "rec" and #f >= 8 then
                c.rec = { enabled = toInt(f[2]) ~= 0, target = toInt(f[3]), rgb = toU32(f[4]),
                          brightness = toInt(f[5], 100), restore = toInt(f[6]), groupId = f[7],
                          restoreSceneId = f[8], sceneId = #f >= 9 and f[9] or "" }
                recognised += 1
            elseif tag == "mrk" and #f >= 4 then
                c.mrk = { enabled = toInt(f[2]) ~= 0, durationMs = toInt(f[3], 400),
                          prefix = f[4] == "" and "hue:" or f[4] }
                recognised += 1
            elseif tag == "slot" and #f >= 10 then
                local i = toInt(f[2])
                if i >= 0 and i < M.SLOTS then
                    c.slots[i + 1] = { enabled = toInt(f[3]) ~= 0, kind = toInt(f[4]) == 1 and "group" or "light",
                                       colour = toInt(f[5]), recLight = toInt(f[6]) ~= 0, rid = f[7], groupId = f[8],
                                       label = f[9], bridgeName = f[10] }
                    recognised += 1
                end
            elseif tag == "scene" and #f >= 6 then
                local i = toInt(f[2])
                if i >= 0 and i < M.SCENES then
                    c.scenes[i + 1] = { rgb = toU32(f[3]), id = f[4], label = f[5], bridgeName = f[6] }
                    recognised += 1
                end
            end
        end
    end
    if recognised == 0 then return nil end
    return c
end

-- "appKey \t clientKey"
function M.serializeKey(appKey, clientKey)
    return sanitize(appKey) .. "\t" .. sanitize(clientKey)
end
function M.parseKey(text)
    if text == nil or text == "" then return nil end
    local f = string.split(text, "\t")
    return f[1] or "", f[2] or ""
end

-- ⇨ WHAT A SLOT POINTS AT (HueManager.h): the label follows the bridge's name
-- until someone typed one; a label that is the old target's name, as the fill
-- left it, is not typed (Frank 29.10.2026: picked Chill over ELO, the key went on
-- saying ELO).
local function follows(label, oldName, n)
    return label == "" or label == string.sub(oldName, 1, n)
end

function M.slotWithLight(s, L)
    local follow = follows(s.label, s.bridgeName, M.LABEL_CHARS)
    s.kind, s.rid, s.groupId, s.bridgeName = "light", L.id, "", L.name
    if follow then s.label = string.sub(L.name, 1, M.LABEL_CHARS) end
end
function M.slotWithGroup(s, g)
    local follow = follows(s.label, s.bridgeName, M.LABEL_CHARS)
    s.kind, s.rid, s.groupId, s.bridgeName = "group", g.groupedLightId, g.id, g.name
    if follow then s.label = string.sub(g.name, 1, M.LABEL_CHARS) end
end
function M.slotWithNothing(s)
    s.rid, s.groupId, s.bridgeName = "", "", ""
end
function M.sceneSlotWith(s, sc)
    local follow = follows(s.label, s.bridgeName, 12)
    s.id, s.bridgeName = sc.id, sc.name
    if follow then s.label = string.sub(sc.name, 1, 12) end
end

-- "Room > Scene": Hue puts its own scenes into every room.
function M.sceneMenuLabel(sc, groups)
    for _, g in ipairs(groups) do
        if g.id == sc.groupRid then return g.name .. " > " .. sc.name end
    end
    return sc.name
end

-- The slot on a strip (both from 1): the enabled slots with a target, in order,
-- from the left or the right.
function M.slotForStrip(c, strip)
    if strip < 1 or strip > M.SLOTS then return nil end
    local order = {}
    for i = 1, M.SLOTS do
        local s = c.slots[i]
        if s.enabled and s.rid ~= "" then order[#order + 1] = i end
    end
    local n = #order
    if n == 0 then return nil end
    local pos = c.fill == "R" and (strip - (M.SLOTS - n)) or strip
    if pos < 1 or pos > n then return nil end
    return order[pos]
end

-- Is the scene in this slot showing? `active`, or the newest last_recall in its
-- room (to the second: the bridge's stamps).
function M.sceneActive(slotId, scenes)
    if slotId == "" then return false end
    local mine
    for _, s in ipairs(scenes) do
        if s.id == slotId then mine = s; break end
    end
    if not mine then return false end
    if mine.active then return true end
    if mine.lastRecall == "" then return false end
    local at = string.sub(mine.lastRecall, 1, 19)
    for _, s in ipairs(scenes) do
        if s.id ~= mine.id and s.groupRid == mine.groupRid and s.lastRecall ~= ""
            and string.sub(s.lastRecall, 1, 19) > at then
            return false
        end
    end
    return true
end

return M
