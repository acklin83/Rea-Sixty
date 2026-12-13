-- The DynaMount extension's pure part (orc/extensions/ch.stoersender.dynamount/dyna.luau),
-- the cases of tests/test_dynamount.cpp. Run: ext_sim --test <dynamount folder> <this file>.

local d = require("dyna")
local fails = {}
local function check(cond, what)
    if not cond then fails[#fails + 1] = what end
end

local function mounts()
    local t = {}
    for i = 1, d.MAX do t[i] = d.newMount() end
    return t
end
local function set(t, row, on, name, ip, color)
    t[row].enabled, t[row].name, t[row].ip, t[row].color = on, name, ip, color
end

-- the wire
check(d.clamp(50, 0, 100) == 50 and d.clamp(-5, 0, 100) == 0 and d.clamp(250, 0, 100) == 100, "clamp")
check(d.moveQuery(70, 94, 0, 9) == "h=70&r=94&v=0&s=9", "move query")
check(d.moveQuery(50, 90, 0) == "h=50&r=90&v=0&s=9", "default speed 9")
check(d.moveQuery(150, 200, -10, 9) == "h=100&r=180&v=0&s=9", "move query clamps")
local req = d.request("192.168.177.253", d.moveQuery(50, 90, 0))
check(req == "GET /move?h=50&r=90&v=0&s=9 HTTP/1.0\r\nHost: 192.168.177.253\r\nConnection: close\r\n\r\n", "request bytes")
check(d.isSuccessBody('{"result": "success"}') and not d.isSuccessBody('{"result": "error"}') and not d.isSuccessBody(""), "success body")
local res = d.parseResponse('HTTP/1.0 200 OK\r\nContent-Type: application/json\r\n\r\n {"result": "success"} \r\n')
check(res.reachable and res.status == 200 and res.body == '{"result": "success"}' and res.success, "response")
res = d.parseResponse("")
check(not res.reachable and not res.success, "no response")
res = d.parseResponse('HTTP/1.0 404 Not Found\n\nnope')
check(res.status == 404 and res.body == "nope" and not res.success, "response with bare newlines")

-- strips (slots 0, 2, 5 in C++ = rows 1, 3, 6 here)
local m = mounts()
set(m, 1, true, "Snare", "192.168.177.253", 3)
set(m, 3, true, "OH-L", "192.168.177.254", 5)
set(m, 6, true, "Room", "192.168.177.250", 7)
check(#d.enabledOrder(m) == 3, "defined count")
check(d.mountForStrip(m, "L", 1) == 1 and d.mountForStrip(m, "L", 2) == 3 and d.mountForStrip(m, "L", 3) == 6, "fill left")
check(d.mountForStrip(m, "L", 4) == nil and d.mountForStrip(m, "L", 8) == nil, "fill left, track strips")
check(d.mountForStrip(m, "R", 5) == nil, "fill right, track strip")
check(d.mountForStrip(m, "R", 6) == 1 and d.mountForStrip(m, "R", 7) == 3 and d.mountForStrip(m, "R", 8) == 6, "fill right")

-- calibration mapping: distance inverted
m[1].cal = { hMin = 10, hMax = 90, vMin = 0, vMax = 100, rOffset = 0, valid = true }
d.setDistance(m[1], 1.0); check(m[1].tgtH == 10, "top = nearest")
d.setDistance(m[1], 0.0); check(m[1].tgtH == 90, "bottom = farthest")
d.setDistance(m[1], 0.5); check(m[1].tgtH == 50, "middle")
d.setHorizontal(m[1], 0.25); check(m[1].tgtV == 25, "horizontal")
d.nudgeRotation(m[1], 1000, 0); check(m[1].tgtR == 180, "rotation clamps up")
d.nudgeRotation(m[1], -1000, 0); check(m[1].tgtR == 0, "rotation clamps down")
d.setTargets(m[1], 0, 90, 50, false)
check(m[1].tgtH == 0 and m[1].tgtR == 90 and m[1].tgtV == 50, "set targets")
d.setDistance(m[1], 0.5)
local n = d.faderNorm(m[1], false)
check(n > 0.49 and n < 0.51, "fader norm, distance")
d.setTargets(m[1], 10, 90, 50, false)
check(d.faderNorm(m[1], false) > 0.99, "nearest = fader top")

-- the strip's cells (Uf8ModeViews.h)
d.setTargets(m[1], 10, 45, 30, false)
m[1].online = true
local c = d.cells(m[1], 1, false, false, 0)
check(c.name == "Snare" and c.type == "DYNA" and c.number == "1" and c.readout == "X30", "cells")
check(c.value == "X30  Y10  R45 ", "value line " .. c.value)
m[1].online = false
c = d.cells(m[1], 1, true, true, 1.0)
check(c.readout == "Y10" and c.value == "X30  Y10  R45  OFF", "pending, flipped, offline " .. c.value)
local unnamed = d.newMount()
check(d.cells(unnamed, 4, false, false, 0).name == "MOUNT", "no name")

-- devices round trip, Rea-Sixty's text
local blob = d.serializeDevices(m)
check(blob == "0\tSnare\t192.168.177.253\t3\t10\t90\t0\t100\t0\t1;2\tOH-L\t192.168.177.254\t5\t0\t100\t0\t100\t0\t0;5\tRoom\t192.168.177.250\t7\t0\t100\t0\t100\t0\t0;", "devices " .. blob)
local got = d.parseDevices(blob)
check(got[3] and got[3].name == "OH-L" and got[3].ip == "192.168.177.254" and got[3].color == 5, "devices back")
check(got[1] and got[1].cal.hMin == 10 and got[1].cal.hMax == 90 and got[1].cal.valid, "calibration back")
check(got[2] == nil, "a disabled row stays empty")
set(m, 2, true, "a;b\tc", "10.0.0.5", 0)
check(string.find(d.serializeDevices(m), "1\ta b c\t10.0.0.5", 1, true) ~= nil, "names scrubbed")

-- presets
local p = mounts()
local pr = {}
for i = 1, d.PRESETS do pr[i] = d.newPreset() end
set(p, 1, true, "Kick", "10.0.0.1", 1)
set(p, 4, true, "Snare", "10.0.0.2", 2)
check(not d.recallPreset(pr, p, 1), "empty slot")
d.setTargets(p[1], 10, 45, 30, false)
d.setTargets(p[4], 70, 120, 80, false)
check(d.storePreset(pr, p, 3), "store")
check(#pr[3].pos == 2 and pr[3].name == "Preset 3", "stored, default name")
d.setTargets(p[1], 0, 90, 50, false)
d.setTargets(p[4], 0, 90, 50, false)
check(d.recallPreset(pr, p, 3), "recall")
check(p[1].tgtH == 10 and p[1].tgtR == 45 and p[1].tgtV == 30 and p[1].dirty, "recalled kick")
check(p[4].tgtH == 70 and p[4].tgtR == 120 and p[4].tgtV == 80, "recalled snare")
-- by IP, not by row
set(p, 1, true, "Snare", "10.0.0.2", 2)
set(p, 4, true, "Kick", "10.0.0.1", 1)
d.setTargets(p[1], 0, 90, 50, false)
d.setTargets(p[4], 0, 90, 50, false)
check(d.recallPreset(pr, p, 3), "recall after the swap")
check(p[1].tgtH == 70 and p[1].tgtR == 120 and p[4].tgtH == 10 and p[4].tgtR == 45, "each its own")
-- an unknown stand stays put, an off one is skipped
set(p, 6, true, "Room", "10.0.0.9", 3)
d.setTargets(p[6], 33, 66, 44, false)
p[1].enabled = false
d.setTargets(p[1], 1, 2, 3, false)
check(d.recallPreset(pr, p, 3), "recall with one off")
check(p[6].tgtH == 33 and p[6].tgtR == 66 and p[1].tgtH == 1, "unknown kept, off skipped")
pr[3].name = d.scrubPresetName("Dr;ums\t|n,ah")
check(pr[3].name == "Dr ums  n ah", "preset name scrubbed")
local pblob = d.serializePresets(pr)
check(string.find(pblob, "\n", 1, true) == nil, "no newline")
check(pblob == "2\tDr ums  n ah\t10.0.0.1,10,45,30|10.0.0.2,70,120,80;", "presets text " .. pblob)
local pr2 = d.parsePresets(pblob)
check(pr2[3].name == "Dr ums  n ah" and #pr2[3].pos == 2 and pr2[3].pos[1].ip == "10.0.0.1" and pr2[3].pos[2].v == 80, "presets back")
check(d.serializePresets(pr2) == pblob and #pr2[1].pos == 0, "stable")
check(d.presetOp(0, true) == "recall" and d.presetOp(0, false) == nil, "push")
check(d.presetOp(4, false) == "save" and d.presetOp(4, true) == nil, "long press never overwrites")
check(d.presetOp(1, true) == "save", "FINE + push overwrites")

-- positions between programs
local a = mounts()
set(a, 1, true, "Kick", "10.0.0.1", 1)
set(a, 2, true, "Snare", "10.0.0.2", 1)
d.setTargets(a[1], 11, 22, 33, false)
d.setTargets(a[2], 44, 55, 66, false)
local pos = d.positionsByIp(a)
check(pos == "10.0.0.1,11,22,33;10.0.0.2,44,55,66;", "positions " .. pos)
local b = mounts()
set(b, 4, true, "Snare", "10.0.0.2", 1)
set(b, 6, true, "Room", "10.0.0.9", 1)
d.setTargets(b[6], 7, 8, 9, false)
check(d.applyPositionsByIp(b, pos) == 1, "applied to one")
check(b[4].tgtH == 44 and b[4].tgtR == 55 and b[4].tgtV == 66 and not b[4].dirty, "applied, not driven")
check(b[6].tgtH == 7, "unknown kept")
check(d.applyPositionsByIp(b, "") == 0 and d.applyPositionsByIp(b, "garbage;1,2;") == 0, "garbage")
check(d.serializeState(a) == "0,11,22,33;1,44,55,66;", "state")
local st = d.parseState("0,11,22,33;1,44,55,66;")
check(#st == 2 and st[2].row == 2 and st[2].h == 44, "state back")

if #fails > 0 then error(#fails .. " failed: " .. table.concat(fails, "; ")) end
orc.log("dyna: all passed")
