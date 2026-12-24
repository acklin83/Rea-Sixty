-- Philips Hue CLIP API v2, the wire and nothing else. Moved from Rea-Sixty's
-- src/HueClient.cpp (word for word where the bytes count). No network here.
--
--   base      https://<ip>/clip/v2/resource/<type>[/<id>]
--   auth      header  hue-application-key: <key>
--   pairing   POST https://<ip>/api {"devicetype":"...","generateclientkey":true}
--             before the link button [{"error":{"type":101,...}}], after
--             [{"success":{"username":...,"clientkey":...}}]; username IS the key
--   discovery GET https://discovery.meethue.com/
--
-- ⛔ HTTPS only, with a self-signed certificate (untrustedCert); brightness 0 is
-- not off (off is {"on":{"on":false}}); the rate limits are not advisory
-- (~10/s for a light, ~1/s for a group, past that the bridge drops silently).

local M = {}

M.LIGHT_GAP_MS = 100
M.GROUP_GAP_MS = 1000
M.MIREK_MIN, M.MIREK_MAX = 153, 500

function M.typeForKind(kind) return kind == "group" and "grouped_light" or "light" end
function M.gapForKind(kind) return kind == "group" and M.GROUP_GAP_MS or M.LIGHT_GAP_MS end

function M.discoveryUrl() return "https://discovery.meethue.com/" end
function M.pairUrl(ip) return "https://" .. ip .. "/api" end
function M.resourceUrl(ip, kind, id)
    local u = "https://" .. ip .. "/clip/v2/resource/" .. (kind or "")
    if id then u ..= "/" .. id end
    return u
end

local function jsonEscape(s)
    local out = {}
    for i = 1, #s do
        local b = string.byte(s, i)
        if b == 34 then out[#out + 1] = '\\"'
        elseif b == 92 then out[#out + 1] = "\\\\"
        elseif b == 10 then out[#out + 1] = "\\n"
        elseif b == 13 then out[#out + 1] = "\\r"
        elseif b == 9 then out[#out + 1] = "\\t"
        elseif b < 32 then out[#out + 1] = string.format("\\u%04x", b)
        else out[#out + 1] = string.char(b) end
    end
    return table.concat(out)
end
M.jsonEscape = jsonEscape

local function num(v, decimals)
    return string.format("%." .. decimals .. "f", v)
end

function M.pairBody(appName, instance)
    return '{"devicetype":"' .. jsonEscape(appName) .. "#" .. jsonEscape(instance) .. '","generateclientkey":true}'
end

-- w: { setOn, on, setBri, briPercent, setXy, xy = {x,y}, setMirek, mirek, durationMs }
function M.lightBody(w)
    local parts = {}
    if w.setOn then parts[#parts + 1] = '"on":{"on":' .. (w.on and "true" or "false") .. "}" end
    if w.setBri then
        local bri = w.briPercent or 100
        if bri < 1 then bri = 1 end
        if bri > 100 then bri = 100 end
        parts[#parts + 1] = '"dimming":{"brightness":' .. num(bri, 2) .. "}"
    end
    if w.setXy then
        parts[#parts + 1] = '"color":{"xy":{"x":' .. num(w.xy.x, 4) .. ',"y":' .. num(w.xy.y, 4) .. "}}"
    elseif w.setMirek then
        local m = w.mirek
        if m < M.MIREK_MIN then m = M.MIREK_MIN end
        if m > M.MIREK_MAX then m = M.MIREK_MAX end
        parts[#parts + 1] = '"color_temperature":{"mirek":' .. tostring(math.floor(m)) .. "}"
    end
    if w.durationMs and w.durationMs >= 0 then
        parts[#parts + 1] = '"dynamics":{"duration":' .. tostring(math.floor(w.durationMs)) .. "}"
    end
    return "{" .. table.concat(parts, ",") .. "}"
end

-- dynamic: dynamic_palette over active. briPercent < 0 leaves the scene's levels.
function M.sceneRecallBody(dynamic, durationMs, briPercent)
    local out = '{"recall":{"action":' .. (dynamic and '"dynamic_palette"' or '"active"')
    if durationMs and durationMs >= 0 then out ..= ',"duration":' .. tostring(math.floor(durationMs)) end
    if briPercent and briPercent >= 0 then
        local bri = briPercent
        if bri < 1 then bri = 1 end
        if bri > 100 then bri = 100 end
        out ..= ',"dimming":{"brightness":' .. num(bri, 2) .. "}"
    end
    return out .. "}}"
end

-- ── answers ──────────────────────────────────────────────────────────────────

local function decode(text)
    local ok, v = pcall(orc.json.decode, text or "")
    if ok then return v end
    return nil
end

local function str(v)
    if v == nil then return "" end
    return tostring(v)
end
local function tbl(v) return type(v) == "table" and v or nil end
local function data(root)
    root = tbl(root)
    return root and tbl(root.data) or nil
end

function M.parseDiscovery(text)
    local out = {}
    local root = tbl(decode(text))
    if not root then return out end
    for _, e in ipairs(root) do
        if type(e) == "table" and str(e.internalipaddress) ~= "" then
            out[#out + 1] = { id = str(e.id), ip = str(e.internalipaddress) }
        end
    end
    return out
end

local NOT_PAIRING = "the bridge answered something that is not a pairing reply"

-- { ok, waiting, appKey, clientKey, error }
function M.parsePairResponse(text)
    local root = tbl(decode(text))
    local first = root and tbl(root[1])
    if not first then return { ok = false, error = NOT_PAIRING } end
    if tbl(first.success) then
        local r = { appKey = str(first.success.username), clientKey = str(first.success.clientkey) }
        r.ok = r.appKey ~= ""
        if not r.ok then r.error = "the bridge accepted the pairing but sent no key" end
        return r
    end
    if tbl(first.error) then
        if tonumber(first.error.type) == 101 then return { ok = false, waiting = true } end
        local e = str(first.error.description)
        return { ok = false, error = e ~= "" and e or "the bridge refused the pairing" }
    end
    return { ok = false, error = NOT_PAIRING }
end

local function xyOf(t)
    t = tbl(t)
    if not t then return nil end
    return { x = tonumber(t.x) or 0, y = tonumber(t.y) or 0 }
end

function M.parseLights(text)
    local out = {}
    local d = data(decode(text))
    if not d then return out end
    for _, e in ipairs(d) do
        if type(e) == "table" and str(e.id) ~= "" then
            local L = { id = str(e.id), name = tbl(e.metadata) and str(e.metadata.name) or "",
                        ownerRid = tbl(e.owner) and str(e.owner.rid) or "",
                        on = tbl(e.on) ~= nil and e.on.on == true, dimmable = false, briPercent = 0,
                        hasXy = false, xy = { x = 0, y = 0 }, hasMirek = false, mirek = 0, gamut = { valid = false } }
            if tbl(e.dimming) then
                L.dimmable = true
                L.briPercent = tonumber(e.dimming.brightness) or 0
            end
            if tbl(e.color_temperature) and e.color_temperature.mirek_valid == true then
                L.hasMirek = true
                L.mirek = math.floor(tonumber(e.color_temperature.mirek) or M.MIREK_MIN)
            end
            if tbl(e.color) then
                local xy = xyOf(e.color.xy)
                if xy then L.hasXy, L.xy = true, xy end
                local gm = tbl(e.color.gamut)
                if gm and tbl(gm.red) and tbl(gm.green) and tbl(gm.blue) then
                    L.gamut = { red = xyOf(gm.red), green = xyOf(gm.green), blue = xyOf(gm.blue), valid = true }
                end
            end
            out[#out + 1] = L
        end
    end
    return out
end

-- A room or zone: groupedLightId is what one writes to; a room without one is no target.
function M.parseGroups(text, zones)
    local out = {}
    local d = data(decode(text))
    if not d then return out end
    for _, e in ipairs(d) do
        if type(e) == "table" and str(e.id) ~= "" then
            local g = { id = str(e.id), name = tbl(e.metadata) and str(e.metadata.name) or "", groupedLightId = "",
                        childRids = {}, isZone = zones }
            for _, c in ipairs(tbl(e.children) or {}) do
                if type(c) == "table" and str(c.rid) ~= "" then g.childRids[#g.childRids + 1] = str(c.rid) end
            end
            for _, s in ipairs(tbl(e.services) or {}) do
                if type(s) == "table" and str(s.rtype) == "grouped_light" then
                    g.groupedLightId = str(s.rid)
                    break
                end
            end
            out[#out + 1] = g
        end
    end
    return out
end

-- ⛔ An aggregate, not a reading: on = any lamp on, brightness = average of the
-- ones that are on, no colour.
function M.parseGroupedLights(text)
    local out = {}
    local d = data(decode(text))
    if not d then return out end
    for _, e in ipairs(d) do
        if type(e) == "table" and str(e.id) ~= "" then
            local g = { id = str(e.id), on = tbl(e.on) ~= nil and e.on.on == true, dimmable = false, briPercent = 0 }
            if tbl(e.dimming) then
                g.dimmable = true
                g.briPercent = tonumber(e.dimming.brightness) or 0
            end
            out[#out + 1] = g
        end
    end
    return out
end

-- ⛔ `active` is no usable "which scene shows" (every scene read "inactive" on
-- Frank's bridge, 27.08.2026); status.last_recall is what the bridge keeps.
function M.parseScenes(text)
    local out = {}
    local d = data(decode(text))
    if not d then return out end
    for _, e in ipairs(d) do
        if type(e) == "table" and str(e.id) ~= "" then
            local s = { id = str(e.id), name = tbl(e.metadata) and str(e.metadata.name) or "",
                        groupRid = tbl(e.group) and str(e.group.rid) or "", active = false, lastRecall = "" }
            if tbl(e.status) then
                local a = str(e.status.active)
                s.active = a ~= "" and a ~= "inactive"
                s.lastRecall = str(e.status.last_recall)
            end
            out[#out + 1] = s
        end
    end
    return out
end

-- Empty on anything unexpected, and empty means "not our bridge".
function M.parseBridgeId(text)
    local d = data(decode(text))
    if not d or not tbl(d[1]) then return "" end
    return str(d[1].bridge_id)
end

-- The bridge answers 200 with errors inside more often than 4xx.
function M.hasApiError(text)
    local root = tbl(decode(text))
    if not root or root[1] ~= nil then return false end
    local errs = tbl(root.errors)
    if not errs or #errs < 1 then return false end
    return true, tbl(errs[1]) and str(errs[1].description) or ""
end

return M
