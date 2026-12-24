-- OBS for ORC: record, pause and chapter marks from a key, OBS's scenes on the
-- TotalMix soft-key banks set to "OBS Scenes". Moved from Rea-Sixty's
-- src/ObsManager.cpp (.local-docs/orc-extensions-plan.md, section 15): one link,
-- the state OBS reports, and a queue for what the keys ask.
--
-- ⇨ THE LAMP READS WHAT OBS REPORTS, not what we asked for: pressing record while
-- OBS is busy leaves the lamp dark, which is the honest answer.
-- ⇨ IN STEP WITH REA-SIXTY: the settings also live in ORC's modes files in
-- Rea-Sixty's format (orc.modes), which ORC and REAPER swap at the handover.

local proto = require("proto")

local CONNECT_MS = 2000   -- TCP and handshake
local RETRY_MS = 3000     -- between attempts after a failure
local STATUS_MS = 5000    -- the net under the record events
local QUEUE_MAX = 32      -- a key pressed while OBS is away must not pile up

orc.settings.schema({
    { type = "toggle", key = "enabled", label = "Talk to OBS" },
    { type = "address", key = "host", label = "Host", default = "127.0.0.1" },
    { type = "number", key = "port", label = "Port", min = 1, max = 65535, default = 4455 },
    { type = "secret", key = "password", label = "Password" },
    { type = "status", key = "status", label = "Status" },
    { type = "note", label = "OBS's scenes go on a TotalMix soft-key bank set to OBS Scenes." },
})

local link = nil          -- the WebSocket, nil while there is none
local gen = 0             -- which link a callback belongs to
local opened = false
local identified = false
local nextTry = 0
local nextStatus = 0
local away = false        -- REAPER holds the surfaces: one program talks to OBS
local recording, paused = false, false
local obsVersion = ""
local scenes, current = {}, ""
local queue = {}
local seq = 0

local function cfg()
    return {
        enabled = orc.settings.get("enabled") == true,
        host = orc.settings.get("host") or "127.0.0.1",
        port = orc.settings.get("port") or 4455,
    }
end

local function setStatus(text)
    orc.settings.status("status", text)
end

local function nextId(prefix)
    seq += 1
    return prefix .. seq
end

-- The bank: the first eight scenes OBS reports, in its order; the one on air lit.
local function showBank()
    if not orc.bank then return end
    local keys = {}
    for i = 1, 8 do
        local nm = scenes[i]
        if nm then keys[i] = { label = nm, lamp = nm == current and "bright" or "dim" } end
    end
    orc.bank.show(keys)
end

-- ── Rea-Sixty's copy ─────────────────────────────────────────────────────────

local function writeModes()
    if not orc.modes then return end
    orc.modes.set("obs_config", proto.serialize(cfg()))
    orc.modes.set("obs_key", proto.sanitize(orc.settings.get("password") or ""))
end

-- What the files hold wins: at start (an older ORC or REAPER wrote them) and
-- after the handover brought REAPER's newer values.
local function readModes()
    if not orc.modes then return end
    local c = proto.deserialize(orc.modes.get("obs_config"))
    if c then
        orc.settings.set("enabled", c.enabled)
        orc.settings.set("host", c.host)
        orc.settings.set("port", c.port)
    end
    local key = orc.modes.get("obs_key")
    if key ~= "" then orc.settings.set("password", key) end
end

-- ── the link ─────────────────────────────────────────────────────────────────

local function closeLink()
    if link then
        gen += 1               -- its onClose is no news any more
        local l = link
        link = nil
        pcall(l.close, l)
    end
    opened, identified = false, false
end

local function drop(why)
    closeLink()
    recording, paused = false, false
    setStatus(why)
    nextTry = orc.now() + RETRY_MS
end

-- ⛔ A send that fails means the link is closing: its onClose follows and says
-- why (OBS's 4009 can arrive before our answer to its Hello has gone out; a drop
-- here would bury it under a vaguer line).
local function flush()
    if not identified or not link then return end
    local out = queue
    queue = {}
    for _, p in ipairs(out) do
        if not link:send(p) then return end
    end
end

local function push(payload)
    if #queue >= QUEUE_MAX then table.remove(queue, 1) end
    queue[#queue + 1] = payload
    flush()
end

local function onMessage(text)
    local m = proto.parse(text)
    if not m then return end
    if m.kind == "hello" then
        obsVersion = m.obsVersion
        local auth = ""
        if m.authRequired then
            local pw = orc.settings.get("password") or ""
            if pw == "" then
                drop("OBS wants a password, none is set")
                return
            end
            auth = proto.authToken(pw, m.salt, m.challenge)
        end
        link:send(proto.identify(auth, proto.EVENTS))   -- a failure: onClose follows
    elseif m.kind == "identified" then
        identified = true
        setStatus("connected to OBS " .. obsVersion)
        push(proto.request("GetSceneList", "l0"))
        push(proto.request("GetRecordStatus", "g0"))
    elseif m.kind == "event" then
        if m.hasRecord then recording, paused = m.recordActive, m.recordPaused end
        if m.hasScene then current = m.sceneName end
        -- A scene added or removed changes the keys; the cheapest way to learn
        -- the new list is to ask.
        local t = m.eventType
        if t == "SceneListChanged" or t == "SceneCreated" or t == "SceneRemoved" or t == "SceneNameChanged" then
            push(proto.request("GetSceneList", "l1"))
        end
        showBank()
    elseif m.kind == "response" then
        if m.hasRecord then recording, paused = m.recordActive, m.recordPaused end
        if m.hasScenes then scenes, current = m.scenes, m.currentScene end
        if not m.ok and m.comment ~= "" then setStatus(m.requestType .. ": " .. m.comment) end
        showBank()
    end
end

local function onClose(code, reason)
    -- ⇨ SAY WHAT OBS SAID. 4009 is the one a user can act on and the one that
    -- looks least like itself: host and port are right, the connection is made,
    -- and then it ends. OBS generates the password and can change it, so a setup
    -- that worked last month can fail with nothing touched here (OBS 32.2.2,
    -- 07.09.2026).
    local why = reason or ""
    if code == 4009 then
        why = "OBS says the password is wrong. Copy the current one from OBS under Tools, "
            .. "WebSocket Server Settings, Show Connect Info. OBS generates it and can change it."
    elseif why == "" then
        why = opened and "connection lost" or "no connection"
    end
    link = nil
    drop(why)
end

local function connect(c)
    setStatus("connecting to " .. c.host)
    gen += 1
    local mine = gen
    local host = string.find(c.host, ":", 1, true) and ("[" .. c.host .. "]") or c.host
    local ok, l = pcall(orc.ws.connect, {
        url = "ws://" .. host .. ":" .. tostring(math.floor(c.port)) .. "/",
        timeout = CONNECT_MS,
        onOpen = function()
            if mine ~= gen then return end
            opened = true
            setStatus("waiting for OBS to say hello")   -- the Hello comes as a message
        end,
        onMessage = function(text) if mine == gen then onMessage(text) end end,
        onClose = function(code, reason) if mine == gen then onClose(code, reason) end end,
    })
    if not ok then
        drop(tostring(l))
        return
    end
    link = l
end

local function tick()
    local c = cfg()
    if away then return end
    if not c.enabled then
        if link then closeLink() end
        setStatus("off")
        return
    end
    local now = orc.now()
    if not link then
        if now >= nextTry then connect(c) end
        return
    end
    -- Events carry the record state; this is the net under them: a missed one is
    -- right again within five seconds.
    if identified and now >= nextStatus then
        nextStatus = now + STATUS_MS
        link:send(proto.request("GetRecordStatus", "g1"))
    end
end

-- ── what the keys do ─────────────────────────────────────────────────────────

orc.actions.add({ id = "record_toggle", name = "Start / stop recording", label = "OBS Rec", kind = "toggle",
    run = function() push(proto.request("ToggleRecord", nextId("r"))) end,
    state = function() return recording end })
orc.actions.add({ id = "record_pause", name = "Pause / resume recording", label = "OBS Pause", kind = "toggle",
    run = function() push(proto.request("ToggleRecordPause", nextId("p"))) end,
    state = function() return paused end })
orc.actions.add({ id = "chapter", name = "Chapter mark in the recording", label = "OBS Chapter",
    run = function() push(proto.request("CreateRecordChapter", nextId("c"), proto.chapterData(""))) end })

if orc.bank then
    orc.bank.on("press", function(k)
        local nm = scenes[k]
        if nm and nm ~= "" then push(proto.request("SetCurrentProgramScene", nextId("s"), proto.sceneSwitchData(nm))) end
    end)
end

-- ── life ─────────────────────────────────────────────────────────────────────

orc.on("start", function()
    readModes()
    writeModes()
    showBank()
    orc.timer.every(100, tick)
end)

orc.on("settings", function(key)
    if key ~= "status" then writeModes() end
end)

orc.on("modes", function()
    readModes()
end)

-- One program talks to OBS at a time: while REAPER holds the surfaces, ORC lets go.
orc.on("surfacesLost", function()
    away = true
    closeLink()
    recording, paused = false, false
    writeModes()
end)

orc.on("surfacesBack", function()
    away = false
    nextTry = 0
end)

orc.on("stop", function()
    closeLink()
end)
