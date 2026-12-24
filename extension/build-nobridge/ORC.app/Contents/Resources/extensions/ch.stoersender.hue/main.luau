-- Philips Hue for ORC: eight lamps, rooms or zones on the UF8's LAYER 2, eight
-- scenes on its soft keys. Moved from Rea-Sixty's src/HueManager.cpp and ORC's
-- HueFace (.local-docs/orc-extensions-plan.md, section 15).
--
-- ⛔ WHY WRITES COALESCE INSTEAD OF QUEUEING: the bridge takes about ten writes a
-- second for a lamp and one for a group and drops the rest without a word, which
-- reads as a sticky fader. So the newest value waits per slot and goes out when
-- the gap allows; the release always gets one write of its own. Each write
-- carries the gap as its transition, so the bridge ramps between our packets.
-- ⇨ IN STEP WITH REA-SIXTY: the settings also live in ORC's modes files in
-- Rea-Sixty's format (orc.modes), which ORC and REAPER swap at the handover.

local client = require("client")
local color = require("color")
local config = require("config")

local LONG_MS = 500       -- a long press on a soft key starts the scene moving
local OFF_ZONE = 0.01     -- the fader at the bottom switches the lamp off
local PAIR_MS = 30000     -- the press-the-button window

local cfg = config.new()
local appKey, clientKey = "", ""
local lights, groupedLights, groups, scenes, found = {}, {}, {}, {}, {}
local link = "idle"       -- idle, discovering, pairing, verifying, online, failed
local live = {}
for i = 1, config.SLOTS do
    live[i] = { on = false, bri = 0, hueDeg = 0, sat = 1, warm = 0.5, white = false, dirty = false, flush = false,
                reachable = false, busy = false, lastSend = 0, sentBri = -1, sentXy = { x = 0, y = 0 } }
end
local discoverReq, pairReq, verifyReq, refreshReq = false, false, false, false
local pairDeadline, pairNextAt = 0, 0
local sceneQueue = {}
local nextRefresh, refreshCount, fullNext = 0, 0, true
local linkBusy = false
local away = false
local flip, fineHeld = false, false
local keyDownMs = {}
local needShow = true
local face

local function setStatus(state, text)
    link = state
    orc.settings.status("status", text)
end

local function haveKey() return appKey ~= "" end

-- ── Rea-Sixty's copy ─────────────────────────────────────────────────────────

local function writeConfig()
    if orc.modes then orc.modes.set("hue_config", config.serialize(cfg)) end
end
local function writeKey()
    if orc.modes then orc.modes.set("hue_key", config.serializeKey(appKey, clientKey)) end
end

-- ── the page ─────────────────────────────────────────────────────────────────

local function targetValue(s)
    if s.rid == "" then return "" end
    return (s.kind == "group" and "G" or "L") .. s.rid
end

-- The menus: what the bridge has, and what the slots point at already (so a
-- value from the files is there before the bridge answers).
local function refreshOptions()
    local tg, seen = { { value = "", label = "(none)" } }, {}
    for _, L in ipairs(lights) do
        tg[#tg + 1] = { value = "L" .. L.id, label = L.name }
        seen["L" .. L.id] = true
    end
    for _, g in ipairs(groups) do
        if g.groupedLightId ~= "" then
            tg[#tg + 1] = { value = "G" .. g.groupedLightId, label = (g.isZone and "Zone > " or "Room > ") .. g.name }
            seen["G" .. g.groupedLightId] = true
        end
    end
    for i = 1, config.SLOTS do
        local v = targetValue(cfg.slots[i])
        if v ~= "" and not seen[v] then
            tg[#tg + 1] = { value = v, label = cfg.slots[i].bridgeName ~= "" and cfg.slots[i].bridgeName or v }
            seen[v] = true
        end
    end
    orc.settings.options("slots.target", tg)
    local sc, have = { { value = "", label = "(none)" } }, {}
    for _, s in ipairs(scenes) do
        sc[#sc + 1] = { value = s.id, label = config.sceneMenuLabel(s, groups) }
        have[s.id] = true
    end
    for i = 1, config.SCENES do
        local s = cfg.scenes[i]
        if s.id ~= "" and not have[s.id] then
            sc[#sc + 1] = { value = s.id, label = s.bridgeName ~= "" and s.bridgeName or s.id }
            have[s.id] = true
        end
    end
    orc.settings.options("scenes.scene", sc)
end

-- The config onto the page (after the files were read).
local function pageFromConfig()
    refreshOptions()
    if cfg.ip ~= "" then orc.settings.set("ip", cfg.ip) else orc.settings.set("ip", nil) end
    orc.settings.set("fill", cfg.fill)
    orc.settings.set("pot", tostring(cfg.controls.pot))
    orc.settings.set("potFlip", tostring(cfg.controls.potFlip))
    for i = 1, config.SLOTS do
        local s, k = cfg.slots[i], "slots." .. i .. "."
        orc.settings.set(k .. "on", s.enabled)
        orc.settings.set(k .. "label", s.label)
        orc.settings.set(k .. "target", targetValue(s))
    end
    for i = 1, config.SCENES do
        local s, k = cfg.scenes[i], "scenes." .. i .. "."
        orc.settings.set(k .. "scene", s.id)
        orc.settings.set(k .. "label", s.label)
    end
end

-- A new bridge address: the old bridge's lists and id go (setBridgeIp).
local function setBridgeIp(ip)
    if ip == cfg.ip then return end
    cfg.ip, cfg.bridgeId = ip, ""
    lights, groups, scenes = {}, {}, {}
    link = "idle"
    if haveKey() then verifyReq = true end
    refreshOptions()
end

-- What the files hold wins: at start (an older ORC or REAPER wrote them) and after
-- the handover brought REAPER's newer values.
local function readModes()
    if not orc.modes then return end
    local c = config.parse(orc.modes.get("hue_config"))
    if c then
        local ipChanged = c.ip ~= cfg.ip
        cfg = c
        if ipChanged then lights, groups, scenes = {}, {}, {} end
        pageFromConfig()
    end
    local k, ck = config.parseKey(orc.modes.get("hue_key"))
    if k then appKey, clientKey = k, ck end
    if haveKey() and cfg.ip ~= "" then verifyReq = true end
    needShow = true
end

-- ── the bridge ───────────────────────────────────────────────────────────────

-- One request. Discovery is the one call that leaves the LAN and the one that
-- keeps its certificate check (meethue.com has an ordinary one).
local function request(method, url, body, done)
    local lan = string.sub(url, 1, 18) ~= "https://discovery."
    local headers = { ["Content-Type"] = "application/json" }
    if lan and haveKey() then headers["hue-application-key"] = appKey end
    local ok, err = pcall(orc.http.request, {
        method = method, url = url, headers = headers, body = body, timeout = 8000, untrustedCert = lan,
    }, function(res)
        if done then done(res.ok, res.body or "") end
    end)
    if not ok then
        orc.log("Hue: " .. tostring(err))
        if done then done(false, "") end
    end
end

-- Several GETs in a row, then `done(results)` (nil where one failed).
local function getAll(urls, done)
    local out, i = {}, 0
    local function step()
        i += 1
        if i > #urls then done(out); return end
        request("GET", urls[i], nil, function(ok, body)
            out[i] = ok and body or nil
            step()
        end)
    end
    step()
end

local function adoptFromBridge(groupedSnap)
    local function adoptColour(S, L)
        if L.hasMirek then
            S.warm = color.warmthFromMirek(L.mirek)
            S.white = true
            return
        end
        if not L.hasXy then return end
        if math.abs(L.xy.x - S.sentXy.x) > 0.01 or math.abs(L.xy.y - S.sentXy.y) > 0.01 then
            S.hueDeg, S.sat = color.xyToHueSat(L.xy)
            S.white = false
            S.sentXy = { x = L.xy.x, y = L.xy.y }
        end
    end
    for i = 1, config.SLOTS do
        local c, S = cfg.slots[i], live[i]
        if c.enabled and c.rid ~= "" and not S.dirty then   -- a pending edit outranks the bridge
            if c.kind == "light" then
                for _, L in ipairs(lights) do
                    if L.id == c.rid then
                        S.reachable = true
                        if S.sentBri < 0 or math.abs(L.briPercent - S.sentBri) > 1 then
                            S.on = L.on
                            if L.dimmable and L.briPercent > 0 then S.bri = L.briPercent end
                        end
                        adoptColour(S, L)
                        break
                    end
                end
            else
                for _, G in ipairs(groupedSnap) do
                    if G.id == c.rid then
                        S.reachable = true
                        -- an average over the lamps that are on: slack, not a reading
                        if S.sentBri < 0 or math.abs(G.briPercent - S.sentBri) > 3 then
                            S.on = G.on
                            if G.dimmable and G.briPercent > 0 then S.bri = G.briPercent end
                        end
                        for _, room in ipairs(groups) do
                            if room.id == c.groupId then
                                local colourLamp, anyLamp
                                local kids = {}
                                for _, r in ipairs(room.childRids) do kids[r] = true end
                                for _, L in ipairs(lights) do
                                    if (kids[L.ownerRid] or kids[L.id]) and L.on then
                                        anyLamp = anyLamp or L
                                        if L.gamut.valid then colourLamp = L; break end
                                    end
                                end
                                local pick = colourLamp or anyLamp
                                if pick then adoptColour(S, pick) end
                                break
                            end
                        end
                        break
                    end
                end
            end
        end
    end
    needShow = true
end

local function runRefresh(full, after)
    if cfg.ip == "" or not haveKey() then if after then after() end; return end
    local ip = cfg.ip
    local urls = { client.resourceUrl(ip, "light"), client.resourceUrl(ip, "grouped_light"),
                   client.resourceUrl(ip, "scene") }
    if full then
        urls[4] = client.resourceUrl(ip, "room")
        urls[5] = client.resourceUrl(ip, "zone")
    end
    getAll(urls, function(r)
        if ip ~= cfg.ip then if after then after() end; return end
        if not r[1] then
            setStatus("failed", "Lost the bridge at " .. ip)
            for i = 1, config.SLOTS do live[i].reachable = false end
            needShow = true
            if after then after() end
            return
        end
        lights = client.parseLights(r[1])
        groupedLights = r[2] and client.parseGroupedLights(r[2]) or {}
        scenes = r[3] and client.parseScenes(r[3]) or {}
        if full then
            local g = r[4] and client.parseGroups(r[4], false) or {}
            for _, z in ipairs(r[5] and client.parseGroups(r[5], true) or {}) do g[#g + 1] = z end
            groups = g
            refreshOptions()
        else
            refreshOptions()
        end
        for i = 1, config.SLOTS do
            if cfg.slots[i].enabled and cfg.slots[i].rid ~= "" then live[i].reachable = true end
        end
        setStatus("online", #lights .. " lights, " .. #groups .. " rooms")
        adoptFromBridge(groupedLights)
        if after then after() end
    end)
end

local function runDiscovery(after)
    setStatus("discovering", "Looking for a bridge")
    request("GET", client.discoveryUrl(), nil, function(ok, body)
        if not ok then
            setStatus("failed", "Could not reach discovery.meethue.com. Enter the IP by hand.")
            return after()
        end
        found = client.parseDiscovery(body)
        local n = #found
        -- One bridge on the network is the normal case: take it rather than make
        -- the user copy an address out of a list of one.
        if n == 1 and cfg.ip == "" then
            cfg.ip, cfg.bridgeId = found[1].ip, found[1].id
            orc.settings.set("ip", cfg.ip)
            writeConfig()
        end
        if n == 0 then
            setStatus("idle", "No bridge found on this network. Enter the IP by hand.")
        else
            setStatus(haveKey() and "verifying" or "idle", n .. (n == 1 and " bridge found" or " bridges found"))
            if haveKey() then verifyReq = true end
        end
        after()
    end)
end

local function runPairing(after)
    if cfg.ip == "" then
        pairReq = false
        setStatus("failed", "No bridge address yet")
        return after()
    end
    local left = pairDeadline - orc.now()
    if left <= 0 then
        pairReq = false
        setStatus("failed", "The link button was not pressed. Start pairing again.")
        return after()
    end
    setStatus("pairing", "Press the round button on the bridge. " .. math.floor((left + 999) / 1000) .. "s left.")
    request("POST", client.pairUrl(cfg.ip), client.pairBody("rea-sixty", "surface"), function(ok, body)
        if not pairReq then return after() end      -- cancelled meanwhile
        if not ok then pairNextAt = orc.now() + 1000; return after() end
        local pr = client.parsePairResponse(body)
        if pr.waiting then pairNextAt = orc.now() + 1000; return after() end
        if not pr.ok then
            pairReq = false
            setStatus("failed", pr.error ~= "" and pr.error or "The bridge refused the pairing")
            return after()
        end
        appKey, clientKey = pr.appKey, pr.clientKey
        writeKey()
        pairReq = false
        verifyReq = true
        setStatus("verifying", "Paired. Reading the bridge.")
        after()
    end)
end

local function runVerify(after)
    local ip = cfg.ip
    if ip == "" or not haveKey() then
        setStatus("idle", "No bridge")
        return after()
    end
    request("GET", client.resourceUrl(ip, "bridge"), nil, function(ok, body)
        if not ok then
            setStatus("failed", "The bridge did not answer at " .. ip)
            return after()
        end
        local id = client.parseBridgeId(body)
        if id == "" then
            setStatus("failed", "That address did not answer like a bridge")
            return after()
        end
        if cfg.bridgeId ~= "" and cfg.bridgeId ~= id then
            setStatus("failed", "A different bridge answered at " .. ip .. ". Pair again if this is the one you want.")
            return after()
        end
        cfg.bridgeId = id
        writeConfig()
        runRefresh(true, after)
    end)
end

-- One write to a slot: on, and with it brightness and colour or warmth.
local function pushSlot(i)
    local c, S = cfg.slots[i], live[i]
    if cfg.ip == "" or c.rid == "" then return end
    local gamut
    if c.kind == "light" then
        for _, L in ipairs(lights) do
            if L.id == c.rid then gamut = L.gamut; break end
        end
    end
    local w = { setOn = true, on = S.on, durationMs = cfg.controls.transitionMs }
    if S.on then
        w.setBri, w.briPercent = true, S.bri
        if S.white then
            w.setMirek, w.mirek = true, color.mirekFromWarmth(S.warm)
        else
            w.setXy, w.xy = true, color.clampToGamut(color.hueSatToXy(S.hueDeg, S.sat), gamut)
        end
    end
    S.busy = true
    request("PUT", client.resourceUrl(cfg.ip, client.typeForKind(c.kind), c.rid), client.lightBody(w), function(ok)
        S.busy = false
        S.reachable = ok
        needShow = true
    end)
end

-- ── what the surface and the page ask for ────────────────────────────────────

local function slotOk(i)
    local s = cfg.slots[i]
    return s.enabled and s.rid ~= ""
end

local function setFader(i, f, released)
    local S = live[i]
    f = math.clamp(f, 0, 1)
    if cfg.controls.bottomOff and f <= OFF_ZONE then
        S.on = false
    else
        S.on = true
        S.bri = 1 + f * 99
    end
    S.dirty = true
    if released then S.flush = true end
    needShow = true
end

local function liveBri01(i)
    local S = live[i]
    if not S.on then return 0 end
    return math.clamp((S.bri - 1) / 99, 0, 1)
end

local function setOn(i, on)
    local S = live[i]
    S.on, S.dirty, S.flush = on, true, true
    needShow = true
end

local function nudge(i, clicks)
    if clicks == 0 then return end
    local role = flip and cfg.controls.potFlip or cfg.controls.pot
    local S = live[i]
    if role == 0 then
        S.hueDeg = math.fmod(S.hueDeg + clicks * 3, 360)
        if S.hueDeg < 0 then S.hueDeg += 360 end
        S.white = false
    elseif role == 1 then
        S.sat = math.clamp(S.sat + clicks * 0.02, 0, 1)
        S.white = false
    elseif role == 2 then
        S.warm = math.clamp(S.warm + clicks * 0.02, 0, 1)
        S.white = true
    else
        return
    end
    S.dirty = true
    needShow = true
end

local function pushPot(i)
    local role = cfg.controls.push
    local S = live[i]
    if role == 0 then
        S.white, S.dirty, S.flush = not S.white, true, true
        needShow = true
    elseif role == 1 then
        setOn(i, not S.on)
    end
end

-- SOLO: this one on, every other slot dark.
local function solo(i)
    for j = 1, config.SLOTS do
        if slotOk(j) then setOn(j, j == i) end
    end
end

local function recallScene(k, dynamic)
    local id = cfg.scenes[k].id
    if id == "" then return end
    sceneQueue[#sceneQueue + 1] = { id = id, dynamic = dynamic, duration = cfg.controls.transitionMs }
end

local function sceneName(k)
    local s = cfg.scenes[k]
    if s.label ~= "" then return s.label end
    for _, sc in ipairs(scenes) do
        if sc.id == s.id then return sc.name end
    end
    return s.bridgeName
end

local function rgb24(i)
    local S = live[i]
    if not S.on then return 0 end
    if S.white then return color.mirekToRgb24(color.mirekFromWarmth(S.warm)) end
    return color.xyToRgb24(color.hueSatToXy(S.hueDeg, S.sat))
end

local function valueLine(i)
    local S = live[i]
    local t
    if not S.reachable then t = "OFFLINE"
    elseif not S.on then t = "OFF"
    elseif S.white then t = string.format("B%-3d CT%d", math.floor(S.bri + 0.5), color.mirekFromWarmth(S.warm))
    else t = string.format("B%-3d H%-3d S%d", math.floor(S.bri + 0.5), math.floor(S.hueDeg + 0.5), math.floor(S.sat * 100 + 0.5)) end
    return string.sub(t, 1, 19)
end

-- ── the page ─────────────────────────────────────────────────────────────────

local roles = { { value = "0", label = "Hue" }, { value = "1", label = "Saturation" }, { value = "2", label = "Warmth" },
                { value = "3", label = "Off" } }
orc.settings.schema({
    { type = "button", key = "find", label = "Find bridge", run = function() discoverReq = true end },
    { type = "button", key = "pair", label = "Pair", run = function()
        pairDeadline = orc.now() + PAIR_MS
        pairNextAt = 0
        pairReq = true
    end },
    { type = "button", key = "cancel", label = "Cancel", run = function()
        pairReq = false
        pairDeadline = 0
        if link == "pairing" then setStatus("idle", "Pairing cancelled") end
    end },
    { type = "button", key = "refresh", label = "Refresh lights + scenes", run = function() refreshReq = true end },
    { type = "button", key = "forget", label = "Forget", run = function()
        pairReq = false
        cfg.ip, cfg.bridgeId, appKey, clientKey = "", "", "", ""
        lights, groups, scenes, found = {}, {}, {}, {}
        orc.settings.set("ip", nil)
        refreshOptions()
        writeConfig()
        writeKey()
        setStatus("idle", "No bridge")
    end },
    { type = "address", key = "ip", label = "IP" },
    { type = "status", key = "status", label = "Status" },
    { type = "choice", key = "fill", label = "Fill", default = "L",
      options = { { value = "L", label = "Fill from left" }, { value = "R", label = "Fill from right" } } },
    { type = "choice", key = "pot", label = "V-Pot", options = roles, default = "0" },
    { type = "choice", key = "potFlip", label = "V-Pot + FLIP", options = roles, default = "1" },
    { type = "list", key = "slots", label = "Hue lamps, LAYER 2", rows = config.SLOTS, fields = {
        { type = "toggle", key = "on", label = "On" },
        { type = "text", key = "label", label = "Label" },
        { type = "choice", key = "target", label = "Target", options = { { value = "", label = "(none)" } }, default = "" },
    } },
    { type = "list", key = "scenes", label = "Scenes", rows = config.SCENES, fields = {
        { type = "choice", key = "scene", label = "Scene", options = { { value = "", label = "(none)" } }, default = "" },
        { type = "text", key = "label", label = "Key label" },
    } },
})

-- ── the face on LAYER 2 ──────────────────────────────────────────────────────

local function show()
    needShow = false
    local strips, soft = {}, {}
    local pal = orc.palette()
    for s = 1, config.SLOTS do
        local i = config.slotForStrip(cfg, s)
        if i then
            local c, S = cfg.slots[i], live[i]
            local name = c.label ~= "" and c.label or c.bridgeName
            if name == "" then name = "LAMP" end
            local role = flip and cfg.controls.potFlip or cfg.controls.pot
            local ring = 0
            if role == 0 then ring = S.hueDeg / 360 elseif role == 1 then ring = S.sat elseif role == 2 then ring = S.warm end
            local rgb = rgb24(i)
            if rgb == 0 and #pal > 0 then rgb = pal[math.clamp(c.colour, 0, #pal - 1) + 1] end
            strips[s] = {
                name = name, type = c.kind == "group" and "ZONE" or "LAMP", number = tostring(i),
                readout = S.on and tostring(math.floor(liveBri01(i) * 100 + 0.5)) or "OFF",
                value = valueLine(i), fader = liveBri01(i), ring = ring,
                colour = rgb ~= 0 and string.format("%06X", rgb) or nil,
            }
        end
        local sc = cfg.scenes[s]
        if sc.id ~= "" then
            local label = sceneName(s)
            soft[s] = { label = label ~= "" and label or "Scene", lamp = config.sceneActive(sc.id, scenes) and "bright" or "dim",
                        colour = string.format("%06X", sc.rgb) }
        end
    end
    face:show({ strips = strips, softKeys = soft,
                keys = { flip = flip and "bright" or "dim", fine = fineHeld and "bright" or "dim" } })
end

face = orc.uf8.face({
    name = "Hue",
    onFader = function(s, pos)   -- streamed; the gap paces it
        local i = config.slotForStrip(cfg, s)
        if i then setFader(i, pos, false) end
    end,
    onTouch = function(s, down)  -- the release gets its own write, at the last value
        if down then return end
        local i = config.slotForStrip(cfg, s)
        if i then setFader(i, liveBri01(i), true) end
    end,
    onVpot = function(s, steps)
        local i = config.slotForStrip(cfg, s)
        if i then nudge(i, steps) end
    end,
    onKey = function(s, which, down)
        if not down then return end   -- on the press; the release comes too
        local i = config.slotForStrip(cfg, s)
        if not i then return end
        if which == "solo" then solo(i)
        elseif which == "cut" then setOn(i, not live[i].on)
        elseif which == "push" then pushPot(i) end
    end,
    -- Scenes act on release: push recalls, long starts it moving.
    onSoftKey = function(k, down)
        if down then keyDownMs[k] = orc.now(); return end
        recallScene(k, orc.now() - (keyDownMs[k] or orc.now()) >= LONG_MS)
    end,
    onButton = function(name, down)
        if name == "flip" and down then flip = not flip; needShow = true end
        if name == "fine" then fineHeld = down; needShow = true end
    end,
})

-- ── the loop ─────────────────────────────────────────────────────────────────

local function tick()
    if away then return end
    local now = orc.now()
    if not linkBusy then
        local function done() linkBusy = false end
        if discoverReq then
            discoverReq, linkBusy = false, true
            runDiscovery(done)
        elseif pairReq and now >= pairNextAt then
            linkBusy = true
            runPairing(done)
        elseif verifyReq then
            verifyReq, linkBusy = false, true
            runVerify(function() linkBusy = false; nextRefresh = orc.now() + 2000 end)
        elseif #sceneQueue > 0 then
            local q = sceneQueue
            sceneQueue = {}
            for _, r in ipairs(q) do
                if cfg.ip ~= "" then
                    request("PUT", client.resourceUrl(cfg.ip, "scene", r.id), client.sceneRecallBody(r.dynamic, r.duration), nil)
                end
            end
            nextRefresh = now + 300
        elseif refreshReq then
            refreshReq, fullNext, refreshCount, nextRefresh = false, true, 0, 0
        elseif link == "online" and now >= nextRefresh then
            nextRefresh = now + 1000
            refreshCount += 1
            if refreshCount >= 10 then refreshCount, fullNext = 0, true end
            local full = fullNext
            fullNext = false
            linkBusy = true
            runRefresh(full, done)
        elseif link == "failed" and now >= nextRefresh then
            nextRefresh = now + 10000
            if haveKey() and cfg.ip ~= "" then verifyReq = true end
        end
    end
    if link == "online" then
        for i = 1, config.SLOTS do
            local S = live[i]
            if S.dirty and not S.busy then
                if not slotOk(i) then
                    S.dirty = false
                elseif S.flush or now - S.lastSend >= client.gapForKind(cfg.slots[i].kind) then
                    S.dirty, S.flush, S.lastSend = false, false, now
                    S.sentBri = S.on and S.bri or -1
                    S.sentXy = color.hueSatToXy(S.hueDeg, S.sat)
                    pushSlot(i)
                end
            end
        end
    end
    if needShow then show() end
end

-- ── life ─────────────────────────────────────────────────────────────────────

orc.on("start", function()
    readModes()
    writeConfig()
    writeKey()
    refreshOptions()
    show()
    orc.timer.every(20, tick)
end)

orc.on("settings", function(key, value)
    if key == "ip" then
        setBridgeIp(value or "")
    elseif key == "fill" then
        cfg.fill = value == "R" and "R" or "L"
    elseif key == "pot" then
        cfg.controls.pot = math.clamp(tonumber(value) or 0, 0, 3)
    elseif key == "potFlip" then
        cfg.controls.potFlip = math.clamp(tonumber(value) or 0, 0, 3)
    else
        local list, row, col = string.match(key, "^(%a+)%.(%d+)%.(%a+)$")
        row = tonumber(row)
        if list == "slots" and row then
            local s = cfg.slots[row]
            if col == "on" then s.enabled = value == true
            elseif col == "label" then s.label = string.sub(value or "", 1, config.LABEL_CHARS)
            elseif col == "target" then
                local v = value or ""
                if v == "" then config.slotWithNothing(s)
                else
                    local id = string.sub(v, 2)
                    if string.sub(v, 1, 1) == "L" then
                        for _, L in ipairs(lights) do if L.id == id then config.slotWithLight(s, L); break end end
                    else
                        for _, g in ipairs(groups) do if g.groupedLightId == id then config.slotWithGroup(s, g); break end end
                    end
                end
                orc.settings.set("slots." .. row .. ".label", s.label)   -- the label may follow the target
            end
        elseif list == "scenes" and row then
            local s = cfg.scenes[row]
            if col == "scene" then
                local v = value or ""
                if v == "" then cfg.scenes[row] = config.newSceneSlot()
                else
                    for _, sc in ipairs(scenes) do if sc.id == v then config.sceneSlotWith(s, sc); break end end
                end
                orc.settings.set("scenes." .. row .. ".label", cfg.scenes[row].label)
            elseif col == "label" then
                s.label = string.sub(value or "", 1, 12)
            end
        end
    end
    writeConfig()
    needShow = true
end)

orc.on("modes", function()
    readModes()
end)

-- One program talks to the bridge at a time: while REAPER holds the surfaces,
-- ORC lets go. Back, it starts over as a fresh worker does.
orc.on("surfacesLost", function()
    away = true
    pairReq = false
    writeConfig()
    writeKey()
end)

orc.on("surfacesBack", function()
    away = false
    nextRefresh, refreshCount, fullNext = 0, 0, true
    for i = 1, config.SLOTS do live[i].sentBri = -1; live[i].lastSend = 0 end
end)
