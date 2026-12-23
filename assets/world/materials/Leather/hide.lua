-- A tanned hide lying flat, neck up the screen and the four legs at its corners, in the colour of the def's <item>.
-- About 0.9 m long. Meters, +Y down.

local leather = lib.color.hex("color", "#553B2A")

-- The leather's colour, `light` times as light in sRGB, as the shades of a garment's colours are.
local function tone(light)
	return lib.color.tone(leather, light, 0, 1)
end

-- The right half of the outline, neck to tail, in meters from the middle of the back. The left mirrors it, a little
-- uneven, as no hide is cut the same on both sides.
local outline = {
	{ 0.05, -0.45 }, { 0.1, -0.43 }, { 0.11, -0.36 }, { 0.17, -0.31 }, { 0.27, -0.36 }, { 0.35, -0.35 }, { 0.36, -0.29 },
	{ 0.29, -0.22 }, { 0.26, -0.14 }, { 0.29, 0 }, { 0.28, 0.12 }, { 0.25, 0.19 }, { 0.32, 0.28 }, { 0.37, 0.37 },
	{ 0.32, 0.42 }, { 0.24, 0.38 }, { 0.15, 0.33 }, { 0.06, 0.35 }, { 0.02, 0.44 },
}
local leftWidth = 0.94

-- The hide drawn in by `inset` meters all round, near enough: each point moves toward the middle of the back.
local function hide(inset)
	local across, down = {}, {}
	local function add(x, y)
		local distance = math.sqrt(x * x + y * y)
		local kept = (distance - inset) / distance
		across[#across + 1], down[#down + 1] = x * kept, y * kept
	end
	for _, point in ipairs(outline) do
		add(point[1], point[2])
	end
	for i = #outline, 1, -1 do
		add(-outline[i][1] * leftWidth, outline[i][2] + 0.01)
	end
	return lib.shape.polygon(across, down)
end

local function line(across, down, width, color)
	lib.shape.emit(lib.shape.strip(across, down, width, 0.3, 0), color, 1)
end

lib.shape.emit(hide(0), tone(0.42), 1)
lib.shape.emit(hide(0.014), leather, 1)

-- The back, paler where it is thickest, and the creases of the legs.
line({ 0.005, -0.012, 0.01, 0 }, { -0.36, -0.12, 0.1, 0.3 }, 0.05, tone(1.14))
line({ 0.13, 0.2, 0.28 }, { -0.24, -0.27, -0.31 }, 0.014, tone(0.78))
line({ -0.12, -0.19, -0.26 }, { -0.23, -0.26, -0.3 }, 0.014, tone(0.78))
line({ 0.14, 0.21, 0.29 }, { 0.24, 0.29, 0.36 }, 0.014, tone(0.78))
line({ -0.13, -0.2, -0.27 }, { 0.25, 0.3, 0.37 }, 0.014, tone(0.78))
