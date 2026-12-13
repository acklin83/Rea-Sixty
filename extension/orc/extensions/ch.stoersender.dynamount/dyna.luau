-- DynaMount robotic mic stands: the pure part. Moved from Rea-Sixty's
-- src/DynaMountClient.cpp and src/DynaMountManager.cpp (word for word where the
-- bytes count): the Gen1 request, its answer, the fader mapping, the strips, the
-- presets, and the settings in Rea-Sixty's format (dynamount_devices,
-- dynamount_presets, dynamount_state, the positions by IP), which ORC and REAPER
-- swap at the handover. No network here: main.luau does that.
--
-- Gen1 (X1-R / X2-R / V1, Webduino), live-verified: HTTP/1.0 GET on port 80,
--   GET /move?h=<0-100>&r=<0-180>&v=<0-100>&s=<speed>  ->  {"result": "success"}
--   Open loop: the stand reports no position, the controller owns h/r/v.
-- Gen2 (Axial-2 / RIZR): raw TCP on 5000, detected only, no motion yet.

local M = {}

M.MAX = 8                  -- stands = UF8 strips
M.GEN1_PORT = 80
M.GEN2_PORT = 5000
M.H_MIN, M.H_MAX = 0, 100  -- distance
M.V_MIN, M.V_MAX = 0, 100  -- left / right
M.R_MIN, M.R_MAX = 0, 180  -- rotation
M.SPEED = 9                -- what the app sends; Frank's stands run 9
M.HTTP_TIMEOUT_MS = 3000
M.PRESETS = 8

function M.clamp(v, lo, hi)
    if v < lo then return lo end
    if v > hi then return hi end
    return v
end

local function atoi(s)
    local n = string.match(s or "", "^%s*([+-]?%d+)")
    return n and tonumber(n) or 0
end
M.atoi = atoi

-- C's static_cast<int>: towards zero.
local function trunc(x)
    if x >= 0 then return math.floor(x) end
    return -math.floor(-x)
end

function M.moveQuery(h, r, v, s)
    return string.format("h=%d&r=%d&v=%d&s=%d", M.clamp(h, M.H_MIN, M.H_MAX), M.clamp(r, M.R_MIN, M.R_MAX),
        M.clamp(v, M.V_MIN, M.V_MAX), s or M.SPEED)
end

-- Webduino speaks HTTP/1.0 and closes after the answer.
function M.request(ip, query)
    return "GET /move?" .. query .. " HTTP/1.0\r\nHost: " .. ip .. "\r\nConnection: close\r\n\r\n"
end

function M.isSuccessBody(body)
    return string.find(body or "", "success", 1, true) ~= nil
end

local function trim(s)
    return (string.gsub(string.gsub(s, "^[ \t\r\n]+", ""), "[ \t\r\n]+$", ""))
end

-- { reachable, status, body, success } from what came back before the close.
function M.parseResponse(raw)
    local res = { reachable = raw ~= nil and raw ~= "", status = 0, body = "", success = false }
    if not res.reachable then return res end
    local sp = string.find(raw, " ", 1, true)
    if sp then res.status = atoi(string.sub(raw, sp + 1)) end
    local e = string.find(raw, "\r\n\r\n", 1, true)
    local skip = 4
    if not e then
        e = string.find(raw, "\n\n", 1, true)
        skip = 2
    end
    if e then res.body = trim(string.sub(raw, e + skip)) end
    res.success = M.isSuccessBody(res.body)
    return res
end

-- ── stands ───────────────────────────────────────────────────────────────────

function M.newMount()
    return {
        enabled = false, name = "", ip = "", color = 0,
        cal = { hMin = M.H_MIN, hMax = M.H_MAX, vMin = M.V_MIN, vMax = M.V_MAX, rOffset = 0, valid = false },
        -- the home pose: X50 Y0 R90 (tgtH = distance 0 = nearest, tgtV = left/right 50 = centre)
        tgtH = 0, tgtR = 90, tgtV = 50,
        dirty = false, online = false, proto = "Unknown", rotPendingMs = 0,
        sentH = -1, sentR = -1, sentV = -1,
    }
end

-- The row numbers (1-based) of the enabled stands, in row order.
function M.enabledOrder(mounts)
    local v = {}
    for i = 1, M.MAX do
        if mounts[i].enabled then v[#v + 1] = i end
    end
    return v
end

-- The stand on a strip (both from 1), nil for a strip without one. The k-th
-- enabled stand sits on strip k (fill "L") or 8 - n + k (fill "R").
function M.mountForStrip(mounts, fill, strip)
    if strip < 1 or strip > M.MAX then return nil end
    local order = M.enabledOrder(mounts)
    local n = #order
    if n == 0 then return nil end
    local k
    if fill ~= "R" then
        if strip > n then return nil end
        k = strip
    else
        local first = M.MAX - n + 1
        if strip < first then return nil end
        k = strip - first + 1
    end
    return order[k]
end

local function mapFader(cal, f, horizontal)
    f = M.clamp(f, 0, 1)
    local lo = horizontal and cal.vMin or cal.hMin
    local hi = horizontal and cal.vMax or cal.hMax
    return M.clamp(trunc(lo + f * (hi - lo) + 0.5), math.min(lo, hi), math.max(lo, hi))
end

-- The distance (Y) fader is inverted: top = nearest, so the user pulls up to
-- bring the mic closer (Frank 28.06.2026).
function M.setDistance(m, f)
    m.tgtH = mapFader(m.cal, 1 - f, false)
    m.dirty = true
end

function M.setHorizontal(m, f)
    m.tgtV = mapFader(m.cal, f, true)
    m.dirty = true
end

-- A V-Pot turn: the rotation is sent 1 s after the last click (rotPendingMs),
-- so spinning the pot does not stream commands.
function M.nudgeRotation(m, clicks, nowMs)
    if clicks == 0 then return end
    m.tgtR = M.clamp(m.tgtR + clicks, M.R_MIN, M.R_MAX)
    m.rotPendingMs = nowMs
end

function M.setTargets(m, h, r, v, markDirty)
    m.tgtH = M.clamp(h, M.H_MIN, M.H_MAX)
    m.tgtR = M.clamp(r, M.R_MIN, M.R_MAX)
    m.tgtV = M.clamp(v, M.V_MIN, M.V_MAX)
    if markDirty then m.dirty = true end
end

function M.home(m)
    M.setTargets(m, 0, 90, 50, true)
end

-- 0..1 of an axis for the motor fader: horizontal = X; else Y, inverted.
function M.faderNorm(m, horizontal)
    local c = m.cal
    local lo = horizontal and c.vMin or c.hMin
    local hi = horizontal and c.vMax or c.hMax
    local val = horizontal and m.tgtV or m.tgtH
    if hi == lo then return 0 end
    local n = M.clamp((val - lo) / (hi - lo), 0, 1)
    if not horizontal then n = 1 - n end
    return n
end

-- What a strip shows (Uf8ModeViews.h dyna). pending: the hand is on the fader and
-- moved it; the screen follows the hand, the stand moves once on release.
-- flipped: the fader drives Y (distance), else X.
function M.cells(m, row, flipped, pending, pendingNorm)
    local faderDist = flipped
    local hVal, vVal, rVal = m.tgtH, m.tgtV, m.tgtR
    if pending then
        local norm = M.clamp(pendingNorm, 0, 1)
        local lo = faderDist and m.cal.hMin or m.cal.vMin
        local hi = faderDist and m.cal.hMax or m.cal.vMax
        local use = faderDist and (1 - norm) or norm
        local live = lo + trunc(use * (hi - lo) + 0.5)
        if faderDist then hVal = live else vVal = live end
    end
    local name = m.name ~= "" and m.name or "MOUNT"
    local line = string.format("X%-3d Y%-3d R%-3d%s", vVal, hVal, rVal, m.online and "" or " OFF")
    return {
        name = name,
        type = "DYNA",
        number = tostring(row),
        readout = string.format("%s%d", faderDist and "Y" or "X", faderDist and hVal or vVal),
        value = string.sub(line, 1, 19),
        fader = M.faderNorm(m, not faderDist),
        ring = rVal / M.R_MAX,
    }
end

-- ── Rea-Sixty's format ───────────────────────────────────────────────────────

local function scrubName(s)
    return (string.gsub(s or "", "[\t\n\r;]", " "))
end

-- "row \t name \t ip \t colour \t hMin \t hMax \t vMin \t vMax \t rOffset \t valid ;"
-- per enabled stand, rows from 0 as Rea-Sixty counts.
function M.serializeDevices(mounts)
    local out = {}
    for i = 1, M.MAX do
        local m = mounts[i]
        if m.enabled then
            local c = m.cal
            out[#out + 1] = table.concat({ tostring(i - 1), scrubName(m.name), m.ip, tostring(m.color),
                tostring(c.hMin), tostring(c.hMax), tostring(c.vMin), tostring(c.vMax), tostring(c.rOffset),
                c.valid and "1" or "0" }, "\t") .. ";"
        end
    end
    return table.concat(out)
end

-- Every stand reset, then the ones in the text: { [row] = { name, ip, color, cal } }.
function M.parseDevices(s)
    local out = {}
    for _, rec in ipairs(string.split(s or "", ";")) do
        rec = string.gsub(rec, "[\r\n]+$", "")
        if rec ~= "" then
            local f = string.split(rec, "\t")
            if #f >= 10 then
                local idx = atoi(f[1])
                if idx >= 0 and idx < M.MAX then
                    out[idx + 1] = {
                        name = f[2], ip = f[3], color = atoi(f[4]),
                        cal = { hMin = atoi(f[5]), hMax = atoi(f[6]), vMin = atoi(f[7]), vMax = atoi(f[8]),
                                rOffset = atoi(f[9]), valid = atoi(f[10]) ~= 0 },
                    }
                end
            end
        end
    end
    return out
end

local function scrubPreset(s)
    return (string.gsub(s or "", "[\t\n\r;|,]", " "))
end
M.scrubPresetName = scrubPreset

-- A preset is the position of every enabled stand at once, keyed by IP, so
-- reordering the rows cannot send one stand's position to another.
function M.newPreset()
    return { name = "", pos = {} }
end

function M.serializePresets(presets)
    local out = {}
    for i = 1, M.PRESETS do
        local p = presets[i]
        if #p.pos > 0 or p.name ~= "" then
            local pos = {}
            for k, pp in ipairs(p.pos) do
                pos[k] = scrubPreset(pp.ip) .. "," .. pp.h .. "," .. pp.r .. "," .. pp.v
            end
            out[#out + 1] = tostring(i - 1) .. "\t" .. scrubPreset(p.name) .. "\t" .. table.concat(pos, "|") .. ";"
        end
    end
    return table.concat(out)
end

function M.parsePresets(s)
    local next = {}
    for i = 1, M.PRESETS do next[i] = M.newPreset() end
    for _, rec in ipairs(string.split(s or "", ";")) do
        if rec ~= "" then
            local f = string.split(rec, "\t")
            if #f >= 2 then
                local idx = atoi(f[1])
                if idx >= 0 and idx < M.PRESETS then
                    local p = { name = f[2], pos = {} }
                    if #f >= 3 and f[3] ~= "" then
                        for _, one in ipairs(string.split(f[3], "|")) do
                            local v = string.split(one, ",")
                            if #v == 4 and v[1] ~= "" then
                                p.pos[#p.pos + 1] = { ip = v[1], h = atoi(v[2]), r = atoi(v[3]), v = atoi(v[4]) }
                            end
                        end
                    end
                    next[idx + 1] = p
                end
            end
        end
    end
    return next
end

-- The stands' positions for ORC's next start, by row: "row,h,r,v;" (rows from 0).
function M.serializeState(mounts)
    local out = {}
    for i = 1, M.MAX do
        local m = mounts[i]
        if m.enabled then out[#out + 1] = string.format("%d,%d,%d,%d;", i - 1, m.tgtH, m.tgtR, m.tgtV) end
    end
    return table.concat(out)
end

function M.parseState(s)
    local out = {}
    for _, rec in ipairs(string.split(s or "", ";")) do
        local v = string.split(rec, ",")
        if #v == 4 then
            out[#out + 1] = { row = atoi(v[1]) + 1, h = atoi(v[2]), r = atoi(v[3]), v = atoi(v[4]) }
        end
    end
    return out
end

-- The positions handed to the program that takes over: "ip,h,r,v;" per enabled
-- stand with an address.
function M.positionsByIp(mounts)
    local out = {}
    for i = 1, M.MAX do
        local m = mounts[i]
        if m.enabled and m.ip ~= "" then
            out[#out + 1] = scrubPreset(m.ip) .. "," .. m.tgtH .. "," .. m.tgtR .. "," .. m.tgtV .. ";"
        end
    end
    return table.concat(out)
end

-- Applied only to a stand with the same IP here, without driving it (it is
-- already standing there). Returns how many took a position.
function M.applyPositionsByIp(mounts, s)
    local n = 0
    for _, rec in ipairs(string.split(s or "", ";")) do
        local v = string.split(rec, ",")
        if #v == 4 and v[1] ~= "" then
            for i = 1, M.MAX do
                local m = mounts[i]
                if m.enabled and m.ip == v[1] then
                    M.setTargets(m, atoi(v[2]), atoi(v[3]), atoi(v[4]), false)
                    n += 1
                    break
                end
            end
        end
    end
    return n
end

-- ── presets ──────────────────────────────────────────────────────────────────

-- The current targets of the enabled stands into `slot`; the slot keeps its name
-- or becomes "Preset N". False when there is no stand to remember.
function M.storePreset(presets, mounts, slot)
    local pos = {}
    for i = 1, M.MAX do
        local m = mounts[i]
        if m.enabled and m.ip ~= "" then pos[#pos + 1] = { ip = m.ip, h = m.tgtH, r = m.tgtR, v = m.tgtV } end
    end
    if #pos == 0 then return false end
    local p = presets[slot]
    p.pos = pos
    if p.name == "" then p.name = "Preset " .. slot end
    return true
end

-- Drives every stand the preset knows and that is enabled now. False when none.
function M.recallPreset(presets, mounts, slot)
    local p = presets[slot]
    if #p.pos == 0 then return false end
    local any = false
    for _, pp in ipairs(p.pos) do
        for i = 1, M.MAX do
            local m = mounts[i]
            if m.enabled and m.ip == pp.ip then
                m.rotPendingMs = 0
                M.setTargets(m, pp.h, pp.r, pp.v, true)
                any = true
                break
            end
        end
    end
    return any
end

-- The Selection Sets' gestures (src/SelsetBank.h): 0 plain, 1 with FINE, 4 long.
-- Push recalls, long stores into an empty slot, FINE + push stores over.
function M.presetOp(gesture, defined)
    if gesture == 0 then return defined and "recall" or nil end
    if gesture == 4 then return (not defined) and "save" or nil end
    if gesture == 1 then return "save" end
    return nil
end

return M
