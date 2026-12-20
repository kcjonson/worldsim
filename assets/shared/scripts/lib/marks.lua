-- Prelude: an asset's own colony-order marks, in lib.marks. Meters, +Y down. A generator draws one when the
-- engine's `mark` global names its kind (docs/technical/colony-orders.md, Drawing marks).
lib = lib or {}
lib.marks = {}

-- The chop mark: a plank w wide nailed up at (cx, cy), tilted a little, with a red slash painted corner to corner
-- and a soft shadow (in shadowTone) below and right. Draws nothing random.
function lib.marks.chopSign(cx, cy, w, shadowTone)
	local h = w * 0.52
	local tilt = -7 * math.pi / 180
	local ct, st = math.cos(tilt), math.sin(tilt)
	local function placed(points)
		local xs, ys = {}, {}
		for i, p in ipairs(points) do
			xs[i], ys[i] = cx + p[1] * ct - p[2] * st, cy + p[1] * st + p[2] * ct
		end
		return lib.shape.polygon(xs, ys)
	end
	local function quad(x0, y0, x1, y1)
		return placed({ { x0, y0 }, { x1, y0 }, { x1, y1 }, { x0, y1 } })
	end
	local plank = lib.color.parseHex("#b48c5c")
	local inset = h * 0.08
	lib.shape.emit(quad(-w / 2 + w * 0.04, -h / 2 + h * 0.18, w / 2 + w * 0.04, h / 2 + h * 0.18), shadowTone, 0.35)
	lib.shape.emit(quad(-w / 2, -h / 2, w / 2, h / 2), lib.color.shade(plank, 0.45))
	lib.shape.emit(quad(-w / 2 + inset, -h / 2 + inset, w / 2 - inset, h / 2 - inset), plank)
	lib.shape.emit(quad(-w / 2 + inset, -h / 2 + inset, w / 2 - inset, -h * 0.12), lib.color.shade(plank, 1.35))
	local bx, by, bw = w * 0.3, h * 0.26, h * 0.17
	lib.shape.emit(placed({ { -bx - bw, by }, { bx - bw, -by }, { bx + bw, -by }, { -bx + bw, by } }), lib.color.parseHex("#c4452c"))
	local nail, n = lib.color.parseHex("#2e2a26"), h * 0.09
	lib.shape.emit(quad(-w * 0.38 - n, -n, -w * 0.38 + n, n), nail)
	lib.shape.emit(quad(w * 0.38 - n, -n, w * 0.38 + n, n), nail)
end
