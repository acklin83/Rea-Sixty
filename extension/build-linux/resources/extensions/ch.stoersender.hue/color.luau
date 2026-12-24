-- Hue colour math, moved word for word from Rea-Sixty's src/HueColor.cpp: sRGB and
-- CIE xy (the Wide RGB D65 matrices Philips publishes), hue/saturation, the lamp's
-- gamut triangle, warmth in mirek. Pure.

local M = {}

M.MIREK_MIN = 153
M.MIREK_MAX = 500

local function clamp01(v)
    if v < 0 then return 0 end
    if v > 1 then return 1 end
    return v
end

local function toLinear(v)
    v = clamp01(v)
    if v > 0.04045 then return ((v + 0.055) / 1.055) ^ 2.4 end
    return v / 12.92
end

local function fromLinear(v)
    if v <= 0 then return 0 end
    local out = v <= 0.0031308 and (12.92 * v) or (1.055 * v ^ (1 / 2.4) - 0.055)
    return clamp01(out)
end

local function to8(v)
    local i = math.floor(clamp01(v) * 255 + 0.5)
    if i < 0 then return 0 end
    if i > 255 then return 255 end
    return i
end

local function dist2(a, b)
    local dx, dy = a.x - b.x, a.y - b.y
    return dx * dx + dy * dy
end

local function closestOnSegment(a, b, p)
    local abx, aby = b.x - a.x, b.y - a.y
    local len2 = abx * abx + aby * aby
    if len2 <= 0 then return { x = a.x, y = a.y } end
    local t = ((p.x - a.x) * abx + (p.y - a.y) * aby) / len2
    if t < 0 then t = 0 end
    if t > 1 then t = 1 end
    return { x = a.x + t * abx, y = a.y + t * aby }
end

local function side(a, b, p)
    return (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x)
end

local function hsvToRgb(hueDeg, sat)
    local h = math.fmod(hueDeg, 360)
    if h < 0 then h += 360 end
    sat = clamp01(sat)
    local sector = h / 60
    local i = math.floor(sector) % 6
    local f = sector - math.floor(sector)
    local p, q, t = 1 - sat, 1 - sat * f, 1 - sat * (1 - f)
    if i == 0 then return 1, t, p
    elseif i == 1 then return q, 1, p
    elseif i == 2 then return p, 1, t
    elseif i == 3 then return p, q, 1
    elseif i == 4 then return t, p, 1 end
    return 1, p, q
end

function M.rgbToXy(r, g, b)
    local lr, lg, lb = toLinear(r), toLinear(g), toLinear(b)
    local X = lr * 0.664511 + lg * 0.154324 + lb * 0.162028
    local Y = lr * 0.283881 + lg * 0.668433 + lb * 0.047685
    local Z = lr * 0.000088 + lg * 0.072310 + lb * 0.986039
    local sum = X + Y + Z
    if sum <= 0 then return { x = 0, y = 0 } end   -- black has no chromaticity
    return { x = X / sum, y = Y / sum }
end

function M.xyToRgb(xy)
    if xy.y <= 0 then return 0, 0, 0 end
    local Y = 1
    local X = (Y / xy.y) * xy.x
    local Z = (Y / xy.y) * (1 - xy.x - xy.y)
    local lr = X * 1.656492 - Y * 0.354851 - Z * 0.255038
    local lg = -X * 0.707196 + Y * 1.655397 + Z * 0.036152
    local lb = X * 0.051713 - Y * 0.121364 + Z * 1.011530
    local lift = math.min(lr, lg, lb)
    if lift < 0 then lr, lg, lb = lr - lift, lg - lift, lb - lift end
    local peak = math.max(lr, lg, lb)
    if peak <= 0 then return 0, 0, 0 end
    return fromLinear(lr / peak), fromLinear(lg / peak), fromLinear(lb / peak)
end

function M.hueSatToXy(hueDeg, sat)
    return M.rgbToXy(hsvToRgb(hueDeg, sat))
end

-- hue in degrees, saturation 0..1
function M.xyToHueSat(xy)
    local r, g, b = M.xyToRgb(xy)
    local mx, mn = math.max(r, g, b), math.min(r, g, b)
    local d = mx - mn
    local h = 0
    if d > 0 then
        if mx == r then h = 60 * math.fmod((g - b) / d, 6)
        elseif mx == g then h = 60 * (((b - r) / d) + 2)
        else h = 60 * (((r - g) / d) + 4) end
    end
    if h < 0 then h += 360 end
    return h, mx > 0 and (d / mx) or 0
end

function M.xyToRgb24(xy)
    local r, g, b = M.xyToRgb(xy)
    return to8(r) * 65536 + to8(g) * 256 + to8(b)
end

-- gamut: { red = xy, green = xy, blue = xy, valid = bool }
function M.inGamut(xy, gm)
    if not gm or not gm.valid then return true end
    local s1 = side(gm.red, gm.green, xy)
    local s2 = side(gm.green, gm.blue, xy)
    local s3 = side(gm.blue, gm.red, xy)
    local anyNeg = s1 < 0 or s2 < 0 or s3 < 0
    local anyPos = s1 > 0 or s2 > 0 or s3 > 0
    return not (anyNeg and anyPos)
end

function M.clampToGamut(xy, gm)
    if not gm or not gm.valid or M.inGamut(xy, gm) then return xy end
    local a = closestOnSegment(gm.red, gm.green, xy)
    local b = closestOnSegment(gm.green, gm.blue, xy)
    local c = closestOnSegment(gm.blue, gm.red, xy)
    local da, db, dc = dist2(xy, a), dist2(xy, b), dist2(xy, c)
    if da <= db and da <= dc then return a end
    return db <= dc and b or c
end

function M.mirekFromWarmth(warm)
    local t = clamp01(warm)
    local m = M.MIREK_MIN + math.floor(t * (M.MIREK_MAX - M.MIREK_MIN) + 0.5)
    if m < M.MIREK_MIN then return M.MIREK_MIN end
    if m > M.MIREK_MAX then return M.MIREK_MAX end
    return m
end

function M.warmthFromMirek(mirek)
    if mirek <= M.MIREK_MIN then return 0 end
    if mirek >= M.MIREK_MAX then return 1 end
    return (mirek - M.MIREK_MIN) / (M.MIREK_MAX - M.MIREK_MIN)
end

function M.mirekToRgb24(mirek)
    if mirek < M.MIREK_MIN then mirek = M.MIREK_MIN end
    if mirek > M.MIREK_MAX then mirek = M.MIREK_MAX end
    local t = (1000000 / mirek) / 100
    local r, g, b
    if t <= 66 then
        r = 255
        g = 99.4708025861 * math.log(t) - 161.1195681661
        b = t <= 19 and 0 or (138.5177312231 * math.log(t - 10) - 305.0447927307)
    else
        r = 329.698727446 * (t - 60) ^ -0.1332047592
        g = 288.1221695283 * (t - 60) ^ -0.0755148492
        b = 255
    end
    return to8(r / 255) * 65536 + to8(g / 255) * 256 + to8(b / 255)
end

return M
