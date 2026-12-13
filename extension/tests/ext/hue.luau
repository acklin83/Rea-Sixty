-- The Hue extension's pure modules (color, client, config in
-- orc/extensions/ch.stoersender.hue), the cases of tests/test_hue.cpp.
-- Run: ext_sim --test <hue folder> <this file>.

local color = require("color")
local client = require("client")
local config = require("config")
local fails = {}
local function check(cond, what)
    if not cond then fails[#fails + 1] = what end
end
local function near(a, b, eps) return math.abs(a - b) <= eps end
local function has(s, part) return string.find(s, part, 1, true) ~= nil end

-- colour
local red = color.rgbToXy(1, 0, 0)
check(near(red.x, 0.7006, 0.001) and near(red.y, 0.2993, 0.001), "red xy")
local green = color.rgbToXy(0, 1, 0)
check(near(green.x, 0.1724, 0.001) and near(green.y, 0.7468, 0.001), "green xy")
local blue = color.rgbToXy(0, 0, 1)
check(near(blue.x, 0.1355, 0.001) and near(blue.y, 0.0399, 0.001), "blue xy")
local white = color.rgbToXy(1, 1, 1)
check(near(white.x, 0.3227, 0.005) and near(white.y, 0.3290, 0.005), "white xy")
local black = color.rgbToXy(0, 0, 0)
check(black.x == 0 and black.y == 0, "black")
for _, h in ipairs({ 0, 60, 120, 180, 240, 300 }) do
    local hh, ss = color.xyToHueSat(color.hueSatToXy(h, 1))
    local delta = math.abs(hh - h)
    if delta > 180 then delta = 360 - delta end
    check(delta < 12 and ss > 0.8, "hue round trip " .. h)
end
local w1, w2 = color.hueSatToXy(0, 0), color.hueSatToXy(200, 0)
check(near(w1.x, w2.x, 1e-9) and near(w1.y, w2.y, 1e-9), "no saturation, no hue")
local rgb = color.xyToRgb24(red)
check(math.floor(rgb / 65536) > 200 and math.floor(rgb / 256) % 256 < 80 and rgb % 256 < 80, "red back")
check(color.xyToRgb24({ x = 0.5, y = 0 }) == 0, "y 0")
local gm = { red = { x = 0.6915, y = 0.3083 }, green = { x = 0.17, y = 0.7 }, blue = { x = 0.1532, y = 0.0475 }, valid = true }
local mid = { x = 0.33, y = 0.35 }
check(color.inGamut(mid, gm), "inside")
local same = color.clampToGamut(mid, gm)
check(same.x == mid.x and same.y == mid.y, "inside untouched")
local outside = { x = 0.05, y = 0.9 }
check(not color.inGamut(outside, gm), "outside")
local fixed = color.clampToGamut(outside, gm)
check(color.inGamut(fixed, gm), "clamped inside")
local again = color.clampToGamut(fixed, gm)
check(near(again.x, fixed.x, 1e-9) and near(again.y, fixed.y, 1e-9), "clamp is stable")
check(color.inGamut(outside, { valid = false }), "no gamut")
check(color.mirekFromWarmth(0) == 153 and color.mirekFromWarmth(1) == 500, "mirek ends")
check(color.mirekFromWarmth(-5) == 153 and color.mirekFromWarmth(99) == 500, "mirek clamps")
check(near(color.warmthFromMirek(153), 0, 1e-12) and near(color.warmthFromMirek(500), 1, 1e-12), "warmth ends")
local warm, cold = color.mirekToRgb24(500), color.mirekToRgb24(153)
check(math.floor(warm / 65536) >= math.floor(cold / 65536) and warm % 256 < cold % 256, "warm is redder")

-- the wire
check(client.discoveryUrl() == "https://discovery.meethue.com/", "discovery url")
check(client.pairUrl("192.168.1.20") == "https://192.168.1.20/api", "pair url")
check(client.resourceUrl("192.168.1.20", "light") == "https://192.168.1.20/clip/v2/resource/light", "resource url")
check(client.resourceUrl("192.168.1.20", "scene", "abc-123") == "https://192.168.1.20/clip/v2/resource/scene/abc-123", "resource id url")
check(client.typeForKind("light") == "light" and client.typeForKind("group") == "grouped_light", "types")
check(client.gapForKind("light") == 100 and client.gapForKind("group") == 1000, "gaps")
local pb = client.pairBody("rea-sixty", "studio-mac")
check(has(pb, '"devicetype":"rea-sixty#studio-mac"') and has(pb, '"generateclientkey":true'), "pair body")
check(client.lightBody({ setOn = true, on = false }) == '{"on":{"on":false}}', "off body")
local b = client.lightBody({ setOn = true, on = true, setBri = true, briPercent = 0 })
check(has(b, '"brightness":1.00') and not has(b, '"brightness":0'), "0 is not off")
check(has(client.lightBody({ setBri = true, briPercent = 250 }), '"brightness":100.00'), "brightness clamps")
b = client.lightBody({ setXy = true, xy = { x = 0.5, y = 0.4 }, setMirek = true, mirek = 300 })
check(has(b, '"color":{"xy":{"x":0.5000,"y":0.4000}}') and not has(b, "color_temperature"), "xy wins")
check(has(client.lightBody({ setMirek = true, mirek = 900 }), '"color_temperature":{"mirek":500}'), "mirek clamps up")
check(has(client.lightBody({ setMirek = true, mirek = 10 }), '"color_temperature":{"mirek":153}'), "mirek clamps down")
check(not has(client.lightBody({ setOn = true, on = true }), "dynamics"), "no dynamics")
check(has(client.lightBody({ setOn = true, on = true, durationMs = 100 }), '"dynamics":{"duration":100}'), "dynamics")
check(has(client.lightBody({ setOn = true, on = true, durationMs = 0 }), '"dynamics":{"duration":0}'), "dynamics 0")
local plain = client.sceneRecallBody(false, 400)
check(has(plain, '"action":"active"') and has(plain, '"duration":400') and not has(plain, "dimming"), "scene body")
local dyn = client.sceneRecallBody(true, -1)
check(has(dyn, '"action":"dynamic_palette"') and not has(dyn, "duration"), "dynamic scene body")
check(has(client.sceneRecallBody(false, 0, 60), '"brightness":60.00'), "scene brightness")

-- answers
local found = client.parseDiscovery('[{"id":"ecb5fafffe1c9a30","internalipaddress":"192.168.1.20","port":443}]')
check(#found == 1 and found[1].id == "ecb5fafffe1c9a30" and found[1].ip == "192.168.1.20", "discovery")
check(#client.parseDiscovery("[]") == 0 and #client.parseDiscovery("not json") == 0, "discovery empty")
local w = client.parsePairResponse('[{"error":{"type":101,"address":"","description":"link button not pressed"}}]')
check(not w.ok and w.waiting and (w.error == nil or w.error == ""), "pair waiting")
local ok = client.parsePairResponse('[{"success":{"username":"APPKEY123","clientkey":"CLIENTKEY456"}}]')
check(ok.ok and not ok.waiting and ok.appKey == "APPKEY123" and ok.clientKey == "CLIENTKEY456", "pair ok")
local bad = client.parsePairResponse('[{"error":{"type":7,"description":"invalid value"}}]')
check(not bad.ok and not bad.waiting and bad.error == "invalid value", "pair refused")
local junk = client.parsePairResponse("garbage")
check(not junk.ok and not junk.waiting and junk.error ~= "", "pair junk")
local lights = client.parseLights([[{"errors":[],"data":[
 {"id":"l-1","type":"light","owner":{"rid":"dev-1","rtype":"device"},"metadata":{"name":"Spot links"},"on":{"on":true},
  "dimming":{"brightness":42.5},"color":{"xy":{"x":0.4,"y":0.38},"gamut":{"red":{"x":0.6915,"y":0.3083},"green":{"x":0.17,"y":0.7},"blue":{"x":0.1532,"y":0.0475}}},
  "color_temperature":{"mirek":null,"mirek_valid":false}},
 {"id":"l-2","metadata":{"name":"Flur"},"on":{"on":false},"color_temperature":{"mirek":366,"mirek_valid":true}}]}]])
check(#lights == 2 and lights[1].id == "l-1" and lights[1].name == "Spot links" and lights[1].ownerRid == "dev-1", "light 1")
check(lights[1].on and lights[1].dimmable and near(lights[1].briPercent, 42.5, 1e-9) and lights[1].hasXy and near(lights[1].xy.x, 0.4, 1e-9), "light 1 state")
check(lights[1].gamut.valid and near(lights[1].gamut.red.x, 0.6915, 1e-9) and not lights[1].hasMirek, "light 1 gamut")
check(lights[2].name == "Flur" and not lights[2].on and not lights[2].dimmable and not lights[2].hasXy and not lights[2].gamut.valid, "light 2")
check(lights[2].hasMirek and lights[2].mirek == 366, "light 2 mirek")
check(#client.parseLights('{"data":[]}') == 0 and #client.parseLights("garbage") == 0, "lights empty")
local rooms = client.parseGroups([[{"data":[
 {"id":"room-1","metadata":{"name":"Studio"},"children":[{"rid":"dev-1","rtype":"device"}],"services":[{"rid":"gl-9","rtype":"grouped_light"}]},
 {"id":"room-2","metadata":{"name":"Leer"},"children":[],"services":[]}]}]], false)
check(#rooms == 2 and rooms[1].name == "Studio" and rooms[1].groupedLightId == "gl-9" and not rooms[1].isZone, "rooms")
check(#rooms[1].childRids == 1 and rooms[1].childRids[1] == "dev-1" and #rooms[2].childRids == 0 and rooms[2].groupedLightId == "", "room children")
check(client.parseGroups('{"data":[{"id":"z"}]}', true)[1].isZone, "zones")
local gls = client.parseGroupedLights('{"data":[{"id":"gl-9","on":{"on":true},"dimming":{"brightness":63.5}},{"id":"gl-2","on":{"on":false}}]}')
check(#gls == 2 and gls[1].id == "gl-9" and gls[1].on and gls[1].dimmable and near(gls[1].briPercent, 63.5, 1e-9), "grouped light")
check(not gls[2].on and not gls[2].dimmable, "grouped light off")
local scenes = client.parseScenes([[{"data":[
 {"id":"s-1","metadata":{"name":"Tracking"},"group":{"rid":"room-1","rtype":"room"},"status":{"active":"static","last_recall":"2026-08-27T10:00:00.123Z"}},
 {"id":"s-2","metadata":{"name":"Mix"},"group":{"rid":"room-1","rtype":"room"},"status":{"active":"inactive","last_recall":"2026-08-27T09:00:00.000Z"}},
 {"id":"s-3","metadata":{"name":"Loop"},"group":{"rid":"room-1","rtype":"room"},"status":{"active":"dynamic_palette"}}]}]])
check(#scenes == 3 and scenes[1].name == "Tracking" and scenes[1].groupRid == "room-1" and scenes[1].active and not scenes[2].active and scenes[3].active, "scenes")
check(client.parseBridgeId('{"data":[{"bridge_id":"ecb5fafffe1c9a30"}]}') == "ecb5fafffe1c9a30", "bridge id")
check(client.parseBridgeId('{"data":[]}') == "" and client.parseBridgeId("nonsense") == "", "bridge id empty")
check(not client.hasApiError('{"errors":[],"data":[]}'), "no error")
local e, msg = client.hasApiError('{"errors":[{"description":"device (light) has communication issues"}],"data":[]}')
check(e and has(msg, "communication"), "api error")

-- which scene shows: newest last_recall in its room (active alone is not to be trusted)
local sc = {
    { id = "a", groupRid = "r", active = false, lastRecall = "2026-08-27T10:00:00.123Z" },
    { id = "b", groupRid = "r", active = false, lastRecall = "2026-08-27T09:00:00.000Z" },
    { id = "c", groupRid = "other", active = false, lastRecall = "2026-08-28T00:00:00.000Z" },
    { id = "d", groupRid = "r", active = false, lastRecall = "" },
}
check(config.sceneActive("a", sc) and not config.sceneActive("b", sc) and config.sceneActive("c", sc), "last recall")
check(not config.sceneActive("d", sc) and not config.sceneActive("", sc) and not config.sceneActive("zz", sc), "never recalled")

-- the settings in Rea-Sixty's format
local c = config.new()
c.ip, c.bridgeId, c.fill = "192.168.1.20", "ecb5fafffe1c9a30", "R"
c.controls = { pot = 2, potFlip = 0, push = 1, bottomOff = false, transitionMs = 250 }
c.rec.enabled, c.rec.sceneId = true, "s-9"
c.slots[1] = { enabled = true, label = "DRUMS", kind = "light", rid = "l-1", bridgeName = "Spot links", groupId = "", colour = 3, recLight = true }
c.slots[3] = { enabled = true, label = "", kind = "group", rid = "gl-9", bridgeName = "Studio", groupId = "room-1", colour = 0, recLight = false }
c.scenes[2] = { id = "s-1", label = "Track", bridgeName = "Tracking", rgb = 16711680 }
local blob = config.serialize(c)
check(not has(blob, "\n") and not has(blob, "\r"), "no newline")
check(string.sub(blob, 1, 3) == "V1;" and has(blob, "ip\t192.168.1.20\tecb5fafffe1c9a30;") and has(blob, "fill\t1;"), "head")
check(has(blob, "ctl\t2\t0\t1\t0\t250;") and has(blob, "rec\t1\t0\t14688288\t100\t0\t\t\ts-9;") and has(blob, "mrk\t0\t400\thue:;"), "ctl rec mrk " .. blob)
check(has(blob, "slot\t0\t1\t0\t3\t1\tl-1\t\tDRUMS\tSpot links;") and has(blob, "slot\t2\t1\t1\t0\t0\tgl-9\troom-1\t\tStudio;"), "slots")
check(has(blob, "scene\t1\t16711680\ts-1\tTrack\tTracking;"), "scenes")
local back = config.parse(blob)
check(back and config.serialize(back) == blob, "round trip")
check(back.slots[1].bridgeName == "Spot links" and back.slots[3].kind == "group" and back.controls.transitionMs == 250, "parsed")
check(config.parse("V1") == nil and config.parse("") == nil, "a cut-off blob is refused")
check(config.serializeKey("K", "C") == "K\tC", "key")
local k1, k2 = config.parseKey("K\tC")
check(k1 == "K" and k2 == "C" and config.parseKey("") == nil, "key back")
-- strips
check(config.slotForStrip(c, 7) == 1 and config.slotForStrip(c, 8) == 3 and config.slotForStrip(c, 1) == nil, "fill right")
c.fill = "L"
check(config.slotForStrip(c, 1) == 1 and config.slotForStrip(c, 2) == 3 and config.slotForStrip(c, 3) == nil, "fill left")
-- the label follows the target until someone types one
local s = config.newSlot()
config.slotWithLight(s, { id = "l-1", name = "ELO lamp left" })
check(s.label == "ELO lamp" and s.kind == "light" and s.rid == "l-1", "label from name")
config.slotWithGroup(s, { id = "room-1", groupedLightId = "gl-9", name = "Chill" })
check(s.label == "Chill" and s.kind == "group" and s.rid == "gl-9" and s.groupId == "room-1", "label follows")
s.label = "MINE"
config.slotWithLight(s, { id = "l-2", name = "Other" })
check(s.label == "MINE", "typed label stays")
check(config.sceneMenuLabel({ name = "Tracking", groupRid = "room-1" }, rooms) == "Studio > Tracking", "scene menu label")

if #fails > 0 then error(#fails .. " failed: " .. table.concat(fails, "; ")) end
orc.log("hue: all passed")
