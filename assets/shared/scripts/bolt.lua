-- A bolt of cloth lying on the ground, its last turn loose and two cords tied round it, in the def's <color>.
-- About 0.45 m along the roll. <fringe> is how many threads hang from its end. Meters, +Y down.

local cloth = lib.color.hex("color", "#C8BB93")
local cord = lib.color.hex("cord", "#6B4423")

-- The cloth's colour, k times as light in sRGB, as the shades of a garment's colours are.
local function tone(k)
	local out = {}
	for i = 1, 3 do
		out[i] = lib.num.clamp(cloth[i] * k, 0, 1)
	end
	return out
end

local edge = tone(0.42)

-- Points in hundredths of the drawing's own square, to meters round the bolt's middle.
local kScale = 0.0065
local function at(x, y)
	return (x - 50.5) * kScale, (y - 54.5) * kScale
end

local function points(list)
	local xs, ys = {}, {}
	for i = 1, #list, 2 do
		xs[#xs + 1], ys[#ys + 1] = at(list[i], list[i + 1])
	end
	return xs, ys
end

local function fill(list, c)
	local xs, ys = points(list)
	lib.shape.emit(lib.shape.polygon(xs, ys), c, 1)
end

local function line(list, width, c)
	local xs, ys = points(list)
	lib.shape.emit(lib.shape.strip(xs, ys, width * kScale, 0, 0), c, 1)
end

local function round(cx, cy, rx, ry)
	local list = {}
	for i = 0, 23 do
		local angle = i / 24 * 2 * math.pi
		list[#list + 1] = cx + rx * math.cos(angle)
		list[#list + 1] = cy + ry * math.sin(angle)
	end
	return list
end

-- The loose end, its fringe behind it.
for i = 0, getInt("fringe", 7) - 1 do
	local x = 31 + i * 8
	line({ x, 74.5, x + 0.4, 82 }, 2, tone(0.68))
end
fill({ 24, 49, 84, 49, 86.1, 75, 26.1, 78.1 }, edge)
fill({ 26, 51, 82, 51, 84, 73, 28, 76 }, tone(0.92))
line({ 29, 64, 83.2, 62 }, 1.5, tone(0.8))
line({ 29, 71, 83.8, 69 }, 1.5, tone(0.8))

-- The roll.
fill({ 20, 26, 82, 26, 86, 29, 88.2, 35, 88.6, 42, 88.2, 49, 86, 55, 82, 58, 20, 58 }, edge)
fill({ 20, 28, 81.5, 28, 84.6, 30.6, 86.3, 36, 86.7, 42, 86.3, 48, 84.6, 53.4, 81.5, 56, 20, 56 }, cloth)
line({ 24, 34, 84.5, 34 }, 2.5, tone(1.12))
line({ 26, 43, 86, 43 }, 1.5, tone(0.9))
line({ 25, 51, 85, 51 }, 2, tone(0.84))

-- The rolled end.
fill(round(20, 42, 9, 16), edge)
fill(round(20, 42, 7, 14), tone(0.84))
fill(round(20, 42, 5.2, 10.2), tone(0.55))
fill(round(20, 42, 3.8, 8.6), tone(0.84))
fill(round(20, 42, 1.6, 4), tone(0.55))

-- The cords.
for _, x in ipairs({ 40, 69 }) do
	line({ x, 27, x + 1.8, 34, x + 2.3, 42, x + 1.8, 50, x, 57 }, 3, cord)
end
