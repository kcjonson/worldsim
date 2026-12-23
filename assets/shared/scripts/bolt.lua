-- A bolt of cloth lying on the ground, its last turn loose and two cords tied round it, in the colour of the def's
-- <item>. About 0.45 m along the roll. Meters, +Y down.

local cloth = lib.color.hex("color", "#C8BB93")
local cord = lib.color.hex("cord", "#6B4423")

-- The cloth's colour, `light` times as light in sRGB, as the shades of a garment's colours are.
local function tone(light)
	return lib.color.tone(cloth, light, 0, 1)
end

local edge = tone(0.42)

-- Points are in hundredths of the drawing's own square, laid in meters round the bolt's middle.
local metersPerPoint = 0.0065
local middleX, middleY = 50.5, 54.5

local function placed(points)
	local across, down = {}, {}
	for i = 1, #points, 2 do
		across[#across + 1] = (points[i] - middleX) * metersPerPoint
		down[#down + 1] = (points[i + 1] - middleY) * metersPerPoint
	end
	return across, down
end

local function fill(points, color)
	local across, down = placed(points)
	lib.shape.emit(lib.shape.polygon(across, down), color, 1)
end

local function line(points, width, color)
	local across, down = placed(points)
	-- A strip comes to a point at its ends, so each end is there twice to be cut square.
	for _, list in ipairs({ across, down }) do
		table.insert(list, 1, list[1])
		table.insert(list, list[#list])
	end
	lib.shape.emit(lib.shape.strip(across, down, width * metersPerPoint, 0, 0), color, 1)
end

local function oval(centerX, centerY, halfWidth, halfHeight)
	local points = {}
	for i = 0, 23 do
		local angle = i / 24 * 2 * math.pi
		points[#points + 1] = centerX + halfWidth * math.cos(angle)
		points[#points + 1] = centerY + halfHeight * math.sin(angle)
	end
	return points
end

-- The loose end, its fringe behind it.
for i = 0, 6 do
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
fill(oval(20, 42, 9, 16), edge)
fill(oval(20, 42, 7, 14), tone(0.84))
fill(oval(20, 42, 5.2, 10.2), tone(0.55))
fill(oval(20, 42, 3.8, 8.6), tone(0.84))
fill(oval(20, 42, 1.6, 4), tone(0.55))

-- The cords.
for _, x in ipairs({ 40, 69 }) do
	line({ x, 27, x + 1.8, 34, x + 2.3, 42, x + 1.8, 50, x, 57 }, 3, cord)
end
