-- DynaMount for ORC: up to eight robotic mic stands on the UF8's LAYER 3. Moved
-- from Rea-Sixty's src/DynaMountManager.cpp and ORC's DynaFace
-- (.local-docs/orc-extensions-plan.md, section 15).
--
-- A fader moves its stand on release (Frank 28.06.2026), FLIP picks the axis (X
-- left/right, Y distance), the V-Pot turns it (sent 1 s after the last click).
-- The soft keys are the presets: push recalls, a long press stores into an empty
-- one, FINE + push stores over.
-- ⇨ IN STEP WITH REA-SIXTY: devices, presets and positions also live in ORC's
-- modes files in Rea-Sixty's format (orc.modes); at the handover the positions go
-- to REAPER by IP and come back the same way.

local dyna = require("dyna")

local SPACING_MS = 66      -- per stand, about 15 commands a second at most
local LONG_MS = 500        -- a long press on a soft key
local IO_LIMIT_MS = 6000   -- connect 3 s and answer 3 s, as the C++ timeouts
local WRITE_MS = 250       -- positions into the modes files at most this often

local mounts = {}
for i = 1, dyna.MAX do mounts[i] = dyna.newMount() end
local presets = {}
for i = 1, dyna.PRESETS do presets[i] = dyna.newPreset() end
local fill = "L"
local lastPreset = nil
local flip, fineHeld = false, false
local pending, pendingNorm = {}, {}
local keyDownMs = {}
local away = false
local needShow = true
local lastState, lastPositions, nextWrite = nil, nil, 0
local shownStatus = {}

local face

-- ── the stands on the wire ───────────────────────────────────────────────────

-- Does `ip`:`port` take a connection? No command is sent.
local function probe(ip, port, done)
    local opened = false
    local conn
    local ok, err = pcall(function()
        conn = orc.tcp.connect({
            host = ip, port = port, timeout = dyna.HTTP_TIMEOUT_MS,
            onOpen = function() opened = true; conn:close() end,
            onClose = function() done(opened) end,
        })
    end)
    if not ok then
        orc.log("DynaMount " .. ip .. ": " .. tostring(err))
        done(false)
    end
end

-- Passive: port 80 open = Gen1, port 5000 open = Gen2, else offline.
local function detect(m, after)
    m.busy = true
    m.busySince = orc.now()
    local ip = m.ip
    probe(ip, dyna.GEN1_PORT, function(gen1)
        if gen1 then
            m.proto, m.online, m.busy = "Gen1", true, false
            needShow = true
            if after then after() end
            return
        end
        probe(ip, dyna.GEN2_PORT, function(gen2)
            m.proto = gen2 and "Gen2" or "Offline"
            m.online, m.busy = gen2, false
            needShow = true
            if after then after() end
        end)
    end)
end

-- One Gen1 request, the bytes of the verified capture (gen1Request).
local function send(m, query, done)
    local raw = ""
    local conn
    m.busy = true
    m.busySince = orc.now()
    local ok, err = pcall(function()
        conn = orc.tcp.connect({
            host = m.ip, port = dyna.GEN1_PORT, timeout = dyna.HTTP_TIMEOUT_MS,
            onOpen = function() conn:send(dyna.request(m.ip, query)) end,
            onData = function(d) if #raw < 64 * 1024 then raw ..= d end end,
            onClose = function()
                m.conn = nil
                m.busy = false
                done(dyna.parseResponse(raw))
            end,
        })
    end)
    if not ok then
        orc.log("DynaMount " .. m.ip .. ": " .. tostring(err))
        m.busy = false
        done(dyna.parseResponse(""))
        return
    end
    m.conn = conn
end

local function move(m)
    local h, r, v = m.tgtH, m.tgtR, m.tgtV
    m.dirty = false
    -- ⛔ The query's h is the stand's horizontal and its v the vertical (distance):
    -- the opposite of our tgtH (distance) / tgtV (left-right). Proven on the
    -- hardware (Frank 28.06.2026: the axes were swapped).
    send(m, dyna.moveQuery(v, r, h), function(res)
        m.online = res.success
        if res.success then m.sentH, m.sentR, m.sentV = h, r, v end
        m.lastSend = orc.now()
        needShow = true
    end)
end

-- ── Rea-Sixty's copy and the page ────────────────────────────────────────────

local function statusText(m)
    if m.online and (m.proto == "Gen1" or m.proto == "Gen2") then return m.proto end
    return m.enabled and "offline" or "--"
end

local function writeDevices()
    if orc.modes then orc.modes.set("dynamount_devices", dyna.serializeDevices(mounts)) end
end
local function writeFill()
    if orc.modes then orc.modes.set("dynamount_fill", fill) end
end
local function writePresets()
    if orc.modes then orc.modes.set("dynamount_presets", dyna.serializePresets(presets)) end
    for i = 1, dyna.PRESETS do
        local p = presets[i]
        orc.settings.status("presets." .. i .. ".stands", #p.pos > 0 and tostring(#p.pos) or "--")
    end
end
local function writePositions(force)
    if not orc.modes then return end
    local st, pos = dyna.serializeState(mounts), dyna.positionsByIp(mounts)
    if not force and st == lastState and pos == lastPositions then return end
    lastState, lastPositions = st, pos
    orc.modes.set("dynamount_state", st)
    orc.modes.set("dynamount_positions", pos)
end

-- A row of the page into the stand (setMount): a new IP means detect again.
local function rowFromPage(i)
    local rows = orc.settings.get("mounts")
    local r = rows[i] or {}
    local m = mounts[i]
    local ip = r.ip or ""
    m.enabled = r.on == true
    m.name = r.name or ""
    m.color = math.max(0, math.floor(r.colour or 0))
    if ip ~= m.ip then
        m.ip = ip
        m.proto, m.online = "Unknown", false
    end
end

local function pageFromRow(i)
    local m = mounts[i]
    local k = "mounts." .. i .. "."
    orc.settings.set(k .. "on", m.enabled)
    orc.settings.set(k .. "name", m.name)
    if m.ip ~= "" then orc.settings.set(k .. "ip", m.ip) else orc.settings.set(k .. "ip", nil) end
    orc.settings.set(k .. "colour", m.color)
end

-- What the files hold wins (an older ORC or REAPER wrote them, or the handover
-- brought REAPER's newer values). `positions`: also the stands' last positions
-- by row (only at start: they physically stand there already).
local function readModes(positions)
    if not orc.modes then return end
    local devices = orc.modes.get("dynamount_devices")
    if devices ~= "" then
        local got = dyna.parseDevices(devices)
        for i = 1, dyna.MAX do
            local m, d = mounts[i], got[i]
            if d then
                m.enabled, m.name, m.color, m.cal = true, d.name, d.color, d.cal
                if d.ip ~= m.ip then m.ip, m.proto, m.online = d.ip, "Unknown", false end
            else
                m.enabled = false
            end
            pageFromRow(i)
        end
    end
    local f = orc.modes.get("dynamount_fill")
    if f ~= "" then
        fill = string.sub(f, 1, 1) == "R" and "R" or "L"
        orc.settings.set("fill", fill)
    end
    local pr = orc.modes.get("dynamount_presets")
    if pr ~= "" then
        presets = dyna.parsePresets(pr)
        for i = 1, dyna.PRESETS do
            if presets[i].name ~= "" then orc.settings.set("presets." .. i .. ".name", presets[i].name)
            else orc.settings.set("presets." .. i .. ".name", nil) end
        end
    end
    if positions then
        for _, p in ipairs(dyna.parseState(orc.modes.get("dynamount_state"))) do
            if p.row >= 1 and p.row <= dyna.MAX then dyna.setTargets(mounts[p.row], p.h, p.r, p.v, false) end
        end
    end
    -- Back from REAPER: where it left the stands, by IP (not driven).
    local back = orc.modes.get("dynamount_positions_in")
    if back ~= "" then
        local n = dyna.applyPositionsByIp(mounts, back)
        orc.log("took the positions of " .. n .. " stand(s) back from REAPER")
        orc.modes.set("dynamount_positions_in", "")
    end
    needShow = true
end

local function definedCount()
    return #dyna.enabledOrder(mounts)
end

local function store(k)
    if definedCount() == 0 then return end
    if dyna.storePreset(presets, mounts, k) then
        lastPreset = k
        orc.settings.set("presets." .. k .. ".name", presets[k].name)
        writePresets()
        needShow = true
    end
end

local function recall(k)
    if dyna.recallPreset(presets, mounts, k) then
        lastPreset = k
        needShow = true
    end
end

local function clearPreset(k)
    presets[k] = dyna.newPreset()
    if lastPreset == k then lastPreset = nil end
    orc.settings.set("presets." .. k .. ".name", nil)
    writePresets()
    needShow = true
end

-- ── the page ─────────────────────────────────────────────────────────────────

orc.settings.schema({
    { type = "choice", key = "fill", label = "Strips", default = "L",
      options = { { value = "L", label = "Fill from left" }, { value = "R", label = "Fill from right" } } },
    { type = "list", key = "mounts", label = "DynaMount, LAYER 3", rows = dyna.MAX, fields = {
        { type = "toggle", key = "on", label = "On" },
        { type = "text", key = "name", label = "Name", hint = "mic name" },
        { type = "address", key = "ip", label = "IP address", hint = "192.168.1.50" },
        { type = "colour", key = "colour", label = "Colour", default = 0 },
        { type = "button", key = "detect", label = "Detect", run = function(row)
            local m = mounts[row]
            if m.enabled and m.ip ~= "" then m.wantDetect = true end
        end },
        { type = "button", key = "home", label = "Home", run = function(row)
            dyna.home(mounts[row])
            needShow = true
        end },
        { type = "status", key = "status", label = "Status" },
    } },
    { type = "list", key = "presets", label = "Presets", rows = dyna.PRESETS, fields = {
        { type = "text", key = "name", label = "Name" },
        { type = "status", key = "stands", label = "Stands" },
        { type = "button", key = "go", label = "Go", run = function(row) recall(row) end },
        { type = "button", key = "store", label = "Store", run = function(row) store(row) end },
        { type = "button", key = "clear", label = "Clear", run = function(row) clearPreset(row) end },
    } },
})

-- ── the face on LAYER 3 ──────────────────────────────────────────────────────

local function colourOf(m)
    local pal = orc.palette()
    if #pal == 0 then return nil end
    local ci = dyna.clamp(m.color, 0, #pal - 1)
    return string.format("%06X", pal[ci + 1])
end

local function show()
    needShow = false
    local strips, soft = {}, {}
    for s = 1, dyna.MAX do
        local i = dyna.mountForStrip(mounts, fill, s)
        if i then
            local m = mounts[i]
            local c = dyna.cells(m, i, flip, pending[s] == true, pendingNorm[s] or 0)
            c.colour = colourOf(m)
            strips[s] = c
        end
        local p = presets[s]
        if #p.pos > 0 then
            soft[s] = { label = p.name ~= "" and p.name or ("Preset " .. s), lamp = lastPreset == s and "bright" or "dim" }
        end
    end
    face:show({ strips = strips, softKeys = soft,
                keys = { flip = flip and "bright" or "dim", fine = fineHeld and "bright" or "dim" } })
end

face = orc.uf8.face({
    name = "DynaMount",
    -- The fader under the hand waits here; the stand moves on release.
    onFader = function(s, pos)
        if dyna.mountForStrip(mounts, fill, s) then
            pending[s], pendingNorm[s] = true, pos
            needShow = true
        end
    end,
    onTouch = function(s, down)
        if down or not pending[s] then return end
        pending[s] = false
        local i = dyna.mountForStrip(mounts, fill, s)
        if i then
            if flip then dyna.setDistance(mounts[i], pendingNorm[s]) else dyna.setHorizontal(mounts[i], pendingNorm[s]) end
        end
        needShow = true
    end,
    onVpot = function(s, steps)
        local i = dyna.mountForStrip(mounts, fill, s)
        if i then
            dyna.nudgeRotation(mounts[i], steps, orc.now())
            needShow = true
        end
    end,
    onSoftKey = function(k, down)
        if down then keyDownMs[k] = orc.now(); return end
        local long = orc.now() - (keyDownMs[k] or orc.now()) >= LONG_MS
        local op = dyna.presetOp(long and 4 or (fineHeld and 1 or 0), #presets[k].pos > 0)
        if op == "recall" then recall(k) elseif op == "save" then store(k) end
    end,
    onButton = function(name, down)
        if name == "flip" and down then flip = not flip; needShow = true end
        if name == "fine" then fineHeld = down; needShow = true end
    end,
    onLeave = function()
        pending = {}
    end,
})

-- ── the loop ─────────────────────────────────────────────────────────────────

local function tick()
    local now = orc.now()
    for i = 1, dyna.MAX do
        local m = mounts[i]
        if m.busy and m.conn and now - (m.busySince or now) > IO_LIMIT_MS then
            pcall(m.conn.close, m.conn)    -- onClose follows: no answer counts as a failure
        end
        if not away and m.enabled and m.ip ~= "" and not m.busy then
            if m.wantDetect then
                m.wantDetect = false
                detect(m)
            else
                -- The V-Pot's rotation, 1 s after the last click.
                if m.rotPendingMs ~= 0 and now - m.rotPendingMs >= 1000 then
                    m.rotPendingMs = 0
                    m.dirty = true
                end
                if m.dirty and now - (m.lastSend or 0) >= SPACING_MS then
                    if m.tgtH == m.sentH and m.tgtR == m.sentR and m.tgtV == m.sentV then
                        m.dirty = false
                    elseif m.proto == "Unknown" then
                        detect(m, function() if m.proto == "Gen1" then move(m) else m.dirty = false end end)
                    elseif m.proto == "Gen1" then
                        move(m)
                    else
                        -- Gen2 moves come later; an offline stand is not driven.
                        m.online, m.dirty, m.lastSend = false, false, now
                    end
                end
            end
        end
        local st = statusText(m)
        if shownStatus[i] ~= st then
            shownStatus[i] = st
            orc.settings.status("mounts." .. i .. ".status", st)
        end
    end
    if now >= nextWrite then
        nextWrite = now + WRITE_MS
        writePositions(false)
    end
    if needShow then show() end
end

-- ── life ─────────────────────────────────────────────────────────────────────

orc.on("start", function()
    for i = 1, dyna.MAX do rowFromPage(i) end
    fill = orc.settings.get("fill") or "L"
    for i = 1, dyna.PRESETS do presets[i].name = orc.settings.get("presets." .. i .. ".name") or "" end
    readModes(true)
    writeDevices()
    writeFill()
    writePresets()
    writePositions(true)
    -- Every enabled stand once, so the surface and the page show online or offline
    -- without a Detect each (Frank 28.06.2026).
    for i = 1, dyna.MAX do
        if mounts[i].enabled and mounts[i].ip ~= "" then mounts[i].wantDetect = true end
    end
    show()
    orc.timer.every(20, tick)
end)

orc.on("settings", function(key, value)
    if key == "fill" then
        fill = value == "R" and "R" or "L"
        writeFill()
    elseif string.sub(key, 1, 7) == "mounts." then
        local row = tonumber(string.match(key, "^mounts%.(%d+)%."))
        if row then
            rowFromPage(row)
            writeDevices()
        end
    elseif string.sub(key, 1, 8) == "presets." then
        local row = tonumber(string.match(key, "^presets%.(%d+)%.name$"))
        if row then
            presets[row].name = dyna.scrubPresetName(value or "")
            writePresets()
        end
    end
    needShow = true
end)

orc.on("modes", function()
    readModes(false)
end)

-- One program drives the stands at a time: while REAPER holds the surfaces, ORC
-- lets go, and REAPER gets the positions by IP (handover.released).
orc.on("surfacesLost", function()
    away = true
    for i = 1, dyna.MAX do
        local m = mounts[i]
        if m.conn then pcall(m.conn.close, m.conn) end
    end
    pending = {}
    writePositions(true)
end)

orc.on("surfacesBack", function()
    away = false
end)
