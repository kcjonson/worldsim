-- One stand of Crop One, several plants from one foot, at the stage the engine names in `ageClass`.
-- Meters, the foot at the origin, +Y down, light from the upper left. No collision: colonists walk
-- through it. Each stem is a curve out of the foot, its leaves and its ear hang on it, and the stems at
-- the back are drawn first.

local uniform, signed = lib.random.uniform, lib.random.signed
local shade, parseHex = lib.color.shade, lib.color.parseHex

-- height: a stem's, straight. lean: how far out the outermost tip stands. nod: how far a tip hangs back
-- down. ear: its length, 0 for none.
local stages = {
	Sprouted = { stems = 7, height = 0.15, lean = 0.2, nod = 0, leaves = 2, leaf = 0.12, ear = 0, green = "#6f9a45", ears = "#6f9a45" },
	Growing = { stems = 9, height = 0.42, lean = 0.34, nod = 0.02, leaves = 3, leaf = 0.24, ear = 0, green = "#557f3a", ears = "#557f3a" },
	Flowering = { stems = 10, height = 0.6, lean = 0.34, nod = 0.02, leaves = 3, leaf = 0.24, ear = 0.13, green = "#5f8440", ears = "#b9c987" },
	Ripening = { stems = 10, height = 0.58, lean = 0.33, nod = 0.06, leaves = 3, leaf = 0.22, ear = 0.16, green = "#8c9247", ears = "#bfb052" },
	Ripe = { stems = 10, height = 0.6, lean = 0.3, nod = 0.1, leaves = 2, leaf = 0.21, ear = 0.18, green = "#b39a4e", ears = "#d6ac48" },
	PastRipe = { stems = 9, height = 0.5, lean = 0.27, nod = 0.2, leaves = 2, leaf = 0.17, ear = 0.13, green = "#8a7d62", ears = "#75664b" },
}
local stage = stages[ageClass]
if stage == nil then
	error("Crop One has no look for the age class '" .. tostring(ageClass) .. "'")
end

local green = shade(parseHex(stage.green), uniform(0.9, 1.1))
local earColor = shade(parseHex(stage.ears), uniform(0.92, 1.08))

-- A band along the points (xs, ys), widths[i] wide at each, from share `low` to share `high` of its width
-- across, 1 being the lit side.
local function band(xs, ys, widths, low, high)
	local n = #xs
	local acrossX = ys[1] - ys[n]
	local acrossY = xs[n] - xs[1]
	local side = (acrossX + acrossY > 0) and -1 or 1
	local outX, outY = {}, {}
	local function add(i, share)
		local before = math.max(1, i - 1)
		local after = math.min(n, i + 1)
		local dx = xs[after] - xs[before]
		local dy = ys[after] - ys[before]
		local reach = side * share * widths[i] / math.max(1e-6, math.sqrt(dx * dx + dy * dy))
		outX[#outX + 1] = xs[i] - dy * reach
		outY[#outY + 1] = ys[i] + dx * reach
	end
	for i = 1, n do
		add(i, low)
	end
	for i = n, 1, -1 do
		if widths[i] > 0 then
			add(i, high)
		end
	end
	return lib.shape.polygon(outX, outY)
end

-- A blade from (x, y): out by `reachX`, up by `rise`, its tip fallen back by `drop`.
local function leaf(x, y, reachX, rise, drop, width, color)
	local xs = { x, x + reachX * 0.35, x + reachX * 0.75, x + reachX }
	local ys = { y, y - rise * 0.75, y - rise, y - rise + drop }
	lib.shape.emit(band(xs, ys, { width * 0.6, width, width * 0.75, 0 }, -0.5, 0.5), shade(color, 0.62), 1)
	lib.shape.emit(band(xs, ys, { width * 0.6, width, width * 0.7, 0 }, -0.1, 0.45), color, 1)
end

local function ear(x, y, dirX, dirY, length)
	local xs, ys, widths = {}, {}, {}
	local fullness = { 0.35, 1, 0.8, 0.95, 0.6, 0 }
	local size = length * 0.3
	for i = 1, 6 do
		local t = (i - 1) / 5
		xs[i] = x + dirX * length * t
		ys[i] = y + dirY * length * t + 0.25 * stage.nod * t * t
		widths[i] = fullness[i] * size
	end
	lib.shape.emit(band(xs, ys, widths, -0.5, 0.5), shade(earColor, 0.55), 1)
	lib.shape.emit(band(xs, ys, widths, -0.2, 0.46), earColor, 1)
	lib.shape.emit(band(xs, ys, widths, 0.12, 0.4), shade(earColor, 1.35), 1)
end

local function stem(plant)
	local height = stage.height * plant.size
	local tipX = plant.x + plant.lean
	local tipY = plant.y - height
	local tone = shade(green, plant.tone)
	local xs, ys, widths = {}, {}, {}
	for i = 1, 5 do
		local t = (i - 1) / 4
		xs[i] = plant.x + (tipX - plant.x) * t * t + plant.side * stage.nod * 0.6 * t * t * t
		ys[i] = plant.y + (tipY - plant.y) * t + stage.nod * t * t * t * t
		widths[i] = 0.02 - 0.008 * t
	end
	local side = plant.side
	for k = 1, stage.leaves do
		local at = math.min(4, k)
		local length = stage.leaf * uniform(0.8, 1.15)
		leaf(xs[at], ys[at], side * length * 0.8, length * uniform(0.55, 0.8), length * uniform(0.2, 0.5) + stage.nod * 0.25, stage.leaf * 0.15, tone)
		side = -side
	end
	lib.shape.emit(band(xs, ys, widths, -0.5, 0.5), shade(tone, 0.8), 1)
	if stage.ear > 0 then
		local dx = xs[5] - xs[4]
		local dy = ys[5] - ys[4]
		local run = math.max(1e-6, math.sqrt(dx * dx + dy * dy))
		ear(xs[5], ys[5], dx / run, dy / run, stage.ear * uniform(0.88, 1.08))
	end
end

lib.foot.contactShadow(0.12 + stage.lean * 0.4, { 0.11, 0.15, 0.09 }, 0.18)

local plants = {}
for i = 1, stage.stems do
	local across = 2 * (i - 1) / (stage.stems - 1) - 1
	plants[i] = {
		x = across * stage.lean * 0.45 + 0.02 * signed(),
		y = 0.08 * signed(),
		lean = across * stage.lean * 0.55 + 0.05 * signed(),
		size = (1 - 0.16 * across * across) * uniform(0.86, 1.04),
		tone = uniform(0.85, 1.15),
		side = across < 0 and -1 or 1,
	}
end
table.sort(plants, function(a, b) return a.y < b.y end)
for i = 1, stage.stems do
	stem(plants[i])
end
