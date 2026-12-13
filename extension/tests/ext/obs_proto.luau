-- The OBS extension's wire and settings (orc/extensions/ch.stoersender.obs/proto.luau),
-- the cases of tests/test_obs.cpp. Run: ext_sim --test <obs folder> <this file>.

local p = require("proto")
local fails = {}
local function check(cond, what)
    if not cond then fails[#fails + 1] = what end
end
local function has(s, part) return string.find(s, part, 1, true) ~= nil end

-- login (the example from the obs-websocket protocol document, computed with Python)
check(p.authToken("supersecretpassword", "lM1GncleQOaCu9lT1yeUZhFYnqhsLLP1G5lAGo3ixaI=",
    "+IxH4CnCiqpX1rM9scsNynZzbOe4KhDeYcTNS3PDaeY=") == "1Ct943GAT+6YQUUX47Ia/ncufilbe6+oD6lY+5kaCu4=", "authToken")

-- outbound
local id = p.identify("AUTH", p.EVENTS)
check(id == '{"op":1,"d":{"rpcVersion":1,"authentication":"AUTH","eventSubscriptions":68}}', "identify " .. id)
check(not has(p.identify("", p.EVENTS), "authentication"), "identify without auth")
local r = p.request("ToggleRecord", "r1")
check(r == '{"op":6,"d":{"requestType":"ToggleRecord","requestId":"r1"}}', "request " .. r)
local sc = p.request("SetCurrentProgramScene", "s1", p.sceneSwitchData('Wide "A"'))
check(has(sc, '"requestData":{"sceneName":"Wide \\"A\\""}'), "scene data escaped " .. sc)
check(p.chapterData("") == nil, "chapter without a name")
check(p.chapterData("Take 3") == '{"chapterName":"Take 3"}', "chapter name")
check(p.jsonEscape("a\nb") == "a\\nb", "escape newline")
check(p.jsonEscape("\1") == "\\u0001", "escape control")
check(p.jsonEscape("\\") == "\\\\", "escape backslash")

-- inbound
local m = p.parse('{"op":0,"d":{"obsWebSocketVersion":"5.5.4","obsStudioVersion":"32.2.2","rpcVersion":1,"authentication":{"challenge":"CHAL","salt":"SALT"}}}')
check(m and m.kind == "hello" and m.authRequired and m.salt == "SALT" and m.challenge == "CHAL", "hello with auth")
check(m and m.rpcVersion == 1 and m.obsVersion == "32.2.2", "hello versions")
m = p.parse('{"op":0,"d":{"rpcVersion":1}}')
check(m and m.kind == "hello" and not m.authRequired, "hello without auth")
m = p.parse('{"op":2,"d":{"negotiatedRpcVersion":1}}')
check(m and m.kind == "identified" and m.rpcVersion == 1, "identified")
m = p.parse('{"op":5,"d":{"eventType":"RecordStateChanged","eventIntent":64,"eventData":{"outputActive":true,"outputState":"OBS_WEBSOCKET_OUTPUT_STARTED"}}}')
check(m and m.kind == "event" and m.hasRecord and m.recordActive and not m.recordPaused, "record started")
check(m and m.recordState == "OBS_WEBSOCKET_OUTPUT_STARTED", "record state")
m = p.parse('{"op":5,"d":{"eventType":"RecordStateChanged","eventData":{"outputActive":false,"outputState":"OBS_WEBSOCKET_OUTPUT_STOPPED"}}}')
check(m and m.hasRecord and not m.recordActive, "record stopped")
m = p.parse('{"op":7,"d":{"requestType":"GetRecordStatus","requestId":"g0","requestStatus":{"result":true,"code":100},"responseData":{"outputActive":true,"outputPaused":true,"outputTimecode":"00:00:12.345"}}}')
check(m and m.kind == "response" and m.ok and m.hasRecord and m.recordActive and m.recordPaused, "record status")
check(m and m.recordTimecode == "00:00:12.345", "timecode")
m = p.parse('{"op":7,"d":{"requestType":"GetSceneList","requestId":"l0","requestStatus":{"result":true,"code":100},"responseData":{"currentProgramSceneName":"Live","scenes":[{"sceneIndex":0,"sceneName":"Live"},{"sceneIndex":1,"sceneName":""},{"sceneIndex":2,"sceneName":"Break"}]}}}')
check(m and m.hasScenes and #m.scenes == 2 and m.scenes[1] == "Live" and m.scenes[2] == "Break", "scene list as it comes, empty names dropped")
check(m and m.currentScene == "Live", "current scene")
m = p.parse('{"op":5,"d":{"eventType":"CurrentProgramSceneChanged","eventData":{"sceneName":"Break"}}}')
check(m and m.hasScene and m.sceneName == "Break", "scene changed")
m = p.parse('{"op":7,"d":{"requestType":"SetCurrentProgramScene","requestId":"s1","requestStatus":{"result":false,"code":600,"comment":"No source was found"}}}')
check(m and not m.ok and m.comment == "No source was found", "failed request")
check(p.parse("not json") == nil, "not json")
check(p.parse('{"d":{}}') == nil, "no op")
m = p.parse('{"op":3,"d":{}}')
check(m and m.kind == "unknown", "an op we do not need")

-- Rea-Sixty's format (ObsManager serialize / deserialize)
check(p.serialize({ host = "192.168.1.5", port = 4455, enabled = true }) == "192.168.1.5\t4455\t1", "serialize")
check(p.serialize({ host = "a;b\tc", port = 4455, enabled = false }) == "abc\t4455\t0", "serialize scrubs")
local c = p.deserialize("10.0.0.2\t4456\t0")
check(c and c.host == "10.0.0.2" and c.port == 4456 and c.enabled == false, "deserialize")
c = p.deserialize("\t99999\t1")
check(c and c.host == "127.0.0.1" and c.port == 4455 and c.enabled, "deserialize defaults")
check(p.deserialize("only\ttwo") == nil and p.deserialize("") == nil, "deserialize refuses")
check(p.sanitize("pw;\nx") == "pwx", "sanitize")

if #fails > 0 then error(#fails .. " failed: " .. table.concat(fails, "; ")) end
orc.log("obs proto: all passed")
