-- obs-websocket v5: the wire, and nothing else. Moved from Rea-Sixty's
-- src/ObsProto.cpp (word for word where the bytes count), plus the settings in
-- Rea-Sixty's own format (src/ObsManager.cpp serialize), which ORC and REAPER
-- swap at the handover. No network here: main.luau does that.
--
--   transport  plain WebSocket, ws://<host>:4455, no TLS (OBS 28 and later)
--   envelope   {"op": <number>, "d": {...}}
--   opcodes    0 Hello, 1 Identify (us), 2 Identified, 5 Event, 6 Request (us),
--              7 RequestResponse
--   login      when Hello carries authentication {salt, challenge}:
--              base64(sha256(base64(sha256(password .. salt)) .. challenge))
--   events     Scenes (1 << 2) and Outputs (1 << 6): scene changes, record state

local M = {}

M.EVENTS = 68   -- (1 << 2) | (1 << 6)

function M.jsonEscape(s)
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

function M.authToken(password, salt, challenge)
    local secret = orc.base64.encode(orc.sha256(password .. salt, true))
    return orc.base64.encode(orc.sha256(secret .. challenge, true))
end

-- op 1. Empty auth: the server asked for none.
function M.identify(auth, subscriptions)
    local s = '{"op":1,"d":{"rpcVersion":1'
    if auth ~= "" then s ..= ',"authentication":"' .. M.jsonEscape(auth) .. '"' end
    return s .. ',"eventSubscriptions":' .. tostring(subscriptions) .. "}}"
end

-- op 6. dataJson: a complete object or nil.
function M.request(kind, id, dataJson)
    local s = '{"op":6,"d":{"requestType":"' .. M.jsonEscape(kind) .. '","requestId":"' .. M.jsonEscape(id) .. '"'
    if dataJson and dataJson ~= "" then s ..= ',"requestData":' .. dataJson end
    return s .. "}}"
end

function M.sceneSwitchData(name)
    return '{"sceneName":"' .. M.jsonEscape(name) .. '"}'
end

-- No name: OBS numbers the chapters itself.
function M.chapterData(name)
    if name == nil or name == "" then return nil end
    return '{"chapterName":"' .. M.jsonEscape(name) .. '"}'
end

local function str(v)
    if v == nil then return "" end
    return tostring(v)
end

local function record(d, m)
    if type(d) ~= "table" then return end
    m.hasRecord = true
    m.recordActive = d.outputActive == true
    m.recordPaused = d.outputPaused == true
    m.recordState = str(d.outputState)
    m.recordTimecode = str(d.outputTimecode)
end

-- A message from OBS, or nil when it is no message at all. kind: "hello",
-- "identified", "event", "response", "unknown".
function M.parse(text)
    local ok, root = pcall(orc.json.decode, text)
    if not ok or type(root) ~= "table" or root.op == nil then return nil end
    local op = tonumber(root.op)
    local d = type(root.d) == "table" and root.d or {}
    local m = {}
    if op == 0 then
        m.kind = "hello"
        m.rpcVersion = tonumber(d.rpcVersion) or 0
        m.obsVersion = str(d.obsStudioVersion)
        if type(d.authentication) == "table" then
            m.authRequired = true
            m.salt = str(d.authentication.salt)
            m.challenge = str(d.authentication.challenge)
        end
        return m
    elseif op == 2 then
        m.kind = "identified"
        m.rpcVersion = tonumber(d.negotiatedRpcVersion) or 0
        return m
    elseif op == 5 then
        m.kind = "event"
        m.eventType = str(d.eventType)
        local ed = type(d.eventData) == "table" and d.eventData or nil
        if m.eventType == "RecordStateChanged" then
            record(ed, m)
        elseif m.eventType == "CurrentProgramSceneChanged" then
            m.hasScene = true
            m.sceneName = ed and str(ed.sceneName) or ""
        end
        return m
    elseif op == 7 then
        m.kind = "response"
        m.requestType = str(d.requestType)
        m.requestId = str(d.requestId)
        local st = type(d.requestStatus) == "table" and d.requestStatus or {}
        m.ok = st.result == true
        m.comment = str(st.comment)
        local rd = type(d.responseData) == "table" and d.responseData or nil
        if m.requestType == "GetRecordStatus" then
            record(rd, m)
        elseif m.requestType == "GetSceneList" and rd then
            m.hasScenes = true
            m.currentScene = str(rd.currentProgramSceneName)
            m.scenes = {}
            -- In OBS's own order, as the array comes (ObsProto.cpp: how it relates
            -- to the order OBS shows was left for the first run at the device).
            local list = type(rd.scenes) == "table" and rd.scenes or {}
            for i = 1, #list do
                local e = list[i]
                local nm = type(e) == "table" and str(e.sceneName) or ""
                if nm ~= "" then m.scenes[#m.scenes + 1] = nm end
            end
        end
        return m
    end
    -- A message we do not need is not an error.
    return { kind = "unknown" }
end

-- ── the settings, as Rea-Sixty keeps them (ExtState obs_config / obs_key) ─────

-- ExtState is a line of an INI file: a newline would cut it.
function M.sanitize(s)
    return (string.gsub(s or "", "[\n\r\t;]", ""))
end

-- "host \t port \t enabled"
function M.serialize(cfg)
    return M.sanitize(cfg.host) .. "\t" .. tostring(math.floor(cfg.port)) .. "\t" .. (cfg.enabled and "1" or "0")
end

local function atoi(s)
    local n = string.match(s, "^%s*([+-]?%d+)")
    return n and tonumber(n) or 0
end

-- nil for a string that is not one (the config stays as it was).
function M.deserialize(s)
    if s == nil or s == "" then return nil end
    local f = string.split(s, "\t")
    if #f < 3 then return nil end
    local cfg = { host = f[1], port = atoi(f[2]), enabled = f[3] == "1" }
    if cfg.host == "" then cfg.host = "127.0.0.1" end
    if cfg.port <= 0 or cfg.port > 65535 then cfg.port = 4455 end
    return cfg
end

return M
