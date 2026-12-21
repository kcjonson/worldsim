-- Blanket: the cloth a bed's <cover> spreads over whoever lies in it. It lies flat on the mattress from the
-- foot to a line across the sleeper's chest, hangs down the mattress's sides, and rises over his body, with
-- a band along its top edge and a crease or two. It runs once each time someone lies down, and `seed` is
-- that sleeper's that time, so every sleeper pulls it up a little differently.
--
-- Metres in the sleeper's own frame: the origin on the ground under his head, x across him, +y toward
-- his feet, +z up. `sleeper` is his joints and his parts as he lies, `surface` the top and the outline of
-- what he lies on, `params` the <cover>'s attributes. Shapes go out through `cloth`, in the order they are
-- drawn; the game turns them with the bed and draws them at every zoom, each from the density its `lod` names.
--
-- Params (attributes of <cover>): color, hemColor (color), hemWidth (0.04 m), hemLod (0), upTo (0.62: how
-- far up his spine it is drawn, 0 the hips, 1 the base of the neck), hang (0 m), foldLod (24).

local rand, sqrt, min, max, abs, tan, rad = math.random, math.sqrt, math.min, math.max, math.abs, math.tan, math.rad
local clamp, uniform = lib.num.clamp, lib.random.uniform

local known = { color = true, hemColor = true, hemWidth = true, hemLod = true, upTo = true, hang = true, foldLod = true }
for name in pairs(params) do
	if not known[name] then
		error("<cover> " .. name .. " is not read by blanket.lua; it takes color, hemColor, hemWidth, hemLod, upTo, hang, and foldLod")
	end
end
if not params.color then
	error("<cover> needs a color, as #RRGGBB")
end

local function colorParam(name, default)
	local text = getString(name, default)
	if not text:match("^#%x%x%x%x%x%x$") then
		error("<cover> " .. name .. " is '" .. text .. "', not a color as #RRGGBB")
	end
	return lib.color.parseHex(text)
end
local function rgba(c)
	return Color.rgba(c[1], c[2], c[3], 1)
end

local base = colorParam("color", "")
local hem = colorParam("hemColor", params.color)
local hemWidth = getFloat("hemWidth", 0.04)
local hemLod = getFloat("hemLod", 0)
local hang = getFloat("hang", 0)
local foldLod = getFloat("foldLod", 24)
local upToParam = getFloat("upTo", 0.62)
if upToParam < 0 or upToParam > 1 or hang < 0 or hemWidth < 0 or hemLod < 0 or foldLod < 0 then
	error("<cover> upTo is 0 (the hips) to 1 (the base of the neck), and its hang, hemWidth, hemLod, and foldLod are 0 or more")
end

-- How this sleeper lies under it -----------------------------------------------------------------

-- Pulled up a little more or less, its top edge not quite square to him, and tucked closer on one side.
local upTo = clamp(upToParam + uniform(-0.10, 0.05), 0, 1)
local skew = tan(rad(uniform(-7, 7)))
local fallLeft = 0.28 * uniform(0.7, 1.4)
local fallRight = 0.28 * uniform(0.7, 1.4)

local STAND_OFF = 0.012 -- the cloth's thickness over what he wears
local EDGE_INSET = 0.03 -- where it rises it stays this far inside the mattress's edge
local STATIONS = 16 -- cross-sections from the top edge toward the foot
local ACROSS = 20 -- steps across each
local EPS = 0.004

local top = surface.top
local hips, neck = sleeper.hips, sleeper.neck

-- The top edge is the line across him at upTo of his spine, turned by the skew. Everything is worked out
-- in (a, s): a across him from that point, s how far past the edge toward his feet.
local fx, fy = hips.x - neck.x, hips.y - neck.y
local spine = sqrt(fx * fx + fy * fy)
if spine < 1e-4 then
	return
end
fx, fy = fx / spine, fy / spine
local ax, ay = -fy, fx
local cx, cy = hips.x + (neck.x - hips.x) * upTo, hips.y + (neck.y - hips.y) * upTo

local function toEdge(x, y)
	local dx, dy = x - cx, y - cy
	local a = dx * ax + dy * ay
	return a, dx * fx + dy * fy - skew * a
end
local function point(a, s, z)
	local t = s + skew * a
	return { x = cx + ax * a + fx * t, y = cy + ay * a + fy * t, z = z }
end

-- The sheet: the mattress's outline past the edge, as {a, s} corners.
local sheet = {}
do
	local outline = surface.outline
	for i = 1, #outline do
		local p, q = outline[i], outline[i % #outline + 1]
		local pa, ps = toEdge(p.x, p.y)
		local qa, qs = toEdge(q.x, q.y)
		if ps >= 0 then
			sheet[#sheet + 1] = { pa, ps }
		end
		if (ps >= 0) ~= (qs >= 0) then
			local t = ps / (ps - qs)
			sheet[#sheet + 1] = { pa + (qa - pa) * t, 0 }
		end
	end
end
if #sheet < 3 then
	return
end

-- Where the sheet's two sides are at s, or nil past its foot.
local function sides(s)
	local lo, hi
	for i = 1, #sheet do
		local p, q = sheet[i], sheet[i % #sheet + 1]
		local a
		if abs(p[2] - s) < 1e-6 then
			a = p[1]
		elseif (p[2] - s) * (q[2] - s) < 0 then
			a = p[1] + (q[1] - p[1]) * (s - p[2]) / (q[2] - p[2])
		end
		if a then
			lo, hi = min(lo or a, a), max(hi or a, a)
		end
	end
	return lo, hi
end

-- His body under it -------------------------------------------------------------------------------

-- Each part is a run of rounded sections; between two neighbours it is a rounded beam. Heights are above
-- the mattress, the cloth's thickness added.
local beams = {}
local reach = 0
for number, part in ipairs(sleeper.parts) do
	local _, fromPast = toEdge(part.from.x, part.from.y)
	local _, toPast = toEdge(part.to.x, part.to.y)
	if not part.neck then
		if fromPast > 0 and toPast > 0 then
			cloth:hide(number) -- wholly under the blanket: the cloth is drawn in its place
		end
		for i = 1, #part.sections - 1 do
			local p, q = part.sections[i], part.sections[i + 1]
			local pa, ps = toEdge(p.x, p.y)
			local qa, qs = toEdge(q.x, q.y)
			local widest = max(p.radius, q.radius)
			beams[#beams + 1] = {
				pa, ps, p.radius, p.top - top + STAND_OFF, qa, qs, q.radius, q.top - top + STAND_OFF,
				-- the box nothing of it reaches out of, so a point outside is not measured against it
				min(pa, qa) - widest, max(pa, qa) + widest, min(ps, qs) - widest, max(ps, qs) + widest,
			}
			reach = max(reach, ps + p.radius, qs + q.radius)
		end
	end
end

local function bodyAt(a, s)
	local height = 0
	for i = 1, #beams do
		local b = beams[i]
		if a > b[9] and a < b[10] and s > b[11] and s < b[12] then
			local da, ds = b[5] - b[1], b[6] - b[2]
			local length2 = da * da + ds * ds
			local t = length2 > 0 and clamp(((a - b[1]) * da + (s - b[2]) * ds) / length2, 0, 1) or 0
			local ua, us = a - (b[1] + da * t), s - (b[2] + ds * t)
			local radius = b[3] + (b[7] - b[3]) * t
			local d2 = ua * ua + us * us
			if d2 < radius * radius then
				height = max(height, (b[4] + (b[8] - b[4]) * t) * sqrt(1 - d2 / (radius * radius)))
			end
		end
	end
	return height
end

-- The cloth over him: at every cross-section, the body's height sampled across the mattress.
local foot = 0
for i = 1, #sheet do
	foot = max(foot, sheet[i][2])
end
local last = min(foot, reach + 0.3)
local grid = {}
for i = 0, STATIONS do
	local s = last * i / STATIONS
	local lo, hi = sides(s)
	if lo and hi - lo > 2 * EDGE_INSET then
		local row = { s = s, lo = lo + EDGE_INSET, hi = hi - EDGE_INSET, a = {}, body = {}, cloth = {} }
		for j = 0, ACROSS do
			row.a[j] = row.lo + (row.hi - row.lo) * j / ACROSS
			row.body[j] = bodyAt(row.a[j], s)
		end
		grid[#grid + 1] = row
	end
end

-- A cloth does not follow the body down: from every high point it falls away at a slope, further on the
-- looser side.
--    Only where he is does anything hold the cloth up, so each cross-section keeps the points of him
--    it holds and its highest; one too far along him for even its highest to reach is passed over whole.
local lifts = {}
for i = 1, #grid do
	local row = grid[i]
	local lift = { s = row.s, highest = 0 }
	for j = 0, ACROSS do
		if row.body[j] > 0 then
			lift[#lift + 1] = row.a[j]
			lift[#lift + 1] = row.body[j]
			lift.highest = max(lift.highest, row.body[j])
		end
	end
	if #lift > 0 then
		lifts[#lifts + 1] = lift
	end
end
local widestFall = max(fallLeft, fallRight)
local function clothAt(a, s)
	local height = 0
	for i = 1, #lifts do
		local lift = lifts[i]
		local ds = s - lift.s
		if abs(ds) < (lift.highest - height) * widestFall then
			local ds2 = ds * ds
			for k = 1, #lift, 2 do
				local body = lift[k + 1]
				if body > height then
					local da = a - lift[k]
					local reached = body - sqrt(da * da + ds2) / (da > 0 and fallLeft or fallRight)
					if reached > height then
						height = reached
					end
				end
			end
		end
	end
	return height
end
for i = 1, #grid do
	local row = grid[i]
	for j = 0, ACROSS do
		row.cloth[j] = clothAt(row.a[j], row.s)
	end
end

-- The rise at a cross-section: where the cloth leaves the mattress, over him, and where it comes back down.
local function arch(row)
	local first, lastUp
	for j = 0, ACROSS do
		if row.cloth[j] > EPS then
			first, lastUp = first or j, j
		end
	end
	if not first then
		return nil
	end
	local ring = {}
	local function landing(up, down)
		if down < 0 or down > ACROSS then
			return row.a[up]
		end
		local t = row.cloth[up] / (row.cloth[up] - row.cloth[down])
		return row.a[up] + (row.a[down] - row.a[up]) * t
	end
	ring[#ring + 1] = { a = landing(first, first - 1), z = 0 }
	for j = first, lastUp do
		ring[#ring + 1] = { a = row.a[j], z = row.cloth[j] }
	end
	ring[#ring + 1] = { a = landing(lastUp, lastUp + 1), z = 0 }
	return ring
end

-- The shapes --------------------------------------------------------------------------------------

local clothColor, hemColor = rgba(base), rgba(hem)

-- 1. The sheet, flat on the mattress, and its edge but the top one in the outline everything has.
local flat, edge, topEdgeAt = {}, {}, nil
for i = 1, #sheet do
	flat[i] = point(sheet[i][1], sheet[i][2], top)
	local nextCorner = sheet[i % #sheet + 1]
	if sheet[i][2] < 1e-6 and nextCorner[2] < 1e-6 then
		topEdgeAt = i
	end
end
cloth:flat({ points = flat, color = clothColor })
for i = 1, #sheet do
	edge[i] = flat[((topEdgeAt or 0) + i - 1) % #sheet + 1]
end
cloth:outline({ points = edge, closed = topEdgeAt == nil })

-- 2. Where it hangs down the mattress's sides. Each faces out from the mattress, so only the ones turned
--    toward the viewer are drawn, shaded as the mattress's own sides are.
if hang > 0 then
	local area = 0
	for i = 1, #flat do
		local p, q = flat[i], flat[i % #flat + 1]
		area = area + p.x * q.y - q.x * p.y
	end
	local turn = area >= 0 and 1 or -1
	for i = 1, #flat do
		if i ~= topEdgeAt then
			local p, q = flat[i], flat[i % #flat + 1]
			local ex, ey = q.x - p.x, q.y - p.y
			local length = sqrt(ex * ex + ey * ey)
			if length > 1e-4 then
				local out = { x = ey * turn / length, y = -ex * turn / length, z = 0 }
				local quad = { p, q, { x = q.x, y = q.y, z = top - hang }, { x = p.x, y = p.y, z = top - hang } }
				cloth:flat({ points = quad, color = clothColor, facing = out, tone = "face" })
				cloth:outline({ points = quad, closed = true, facing = out })
			end
		end
	end
end

-- 3. The rise over him: one solid through the cross-sections, rimmed and lit as his own parts are. Where
--    each cross-section meets the mattress is evened out along him, so the rise has no steps, and its
--    foot end is rounded off.
local arches, firstArch = {}, nil
for i = 1, #grid do
	local ring = arch(grid[i])
	if ring then
		arches[#arches + 1] = { s = grid[i].s, ring = ring, lo = ring[1].a, hi = ring[#ring].a }
	elseif #arches > 0 then
		break
	end
end
for _ = 1, 2 do
	local lo, hi = {}, {}
	for i = 1, #arches do
		local before, after = arches[max(i - 1, 1)], arches[min(i + 1, #arches)]
		lo[i] = (before.lo + 2 * arches[i].lo + after.lo) / 4
		hi[i] = (before.hi + 2 * arches[i].hi + after.hi) / 4
	end
	for i = 1, #arches do
		arches[i].lo, arches[i].hi = lo[i], hi[i]
	end
end
for i = 1, #arches do
	local ring = arches[i].ring
	local from, span = ring[1].a, ring[#ring].a - ring[1].a
	for k = 1, #ring do
		ring[k].a = arches[i].lo + (arches[i].hi - arches[i].lo) * (span > 0 and (ring[k].a - from) / span or 0.5)
	end
end
if #arches > 0 and arches[1].s == 0 then
	firstArch = arches[1].ring
end
if #arches >= 2 then
	local rings = {}
	for i = 1, #arches do
		local points = {}
		for k = 1, #arches[i].ring do
			points[k] = point(arches[i].ring[k].a, arches[i].s, top + arches[i].ring[k].z)
		end
		rings[i] = points
	end
	local tip = arches[#arches]
	local middle = (tip.lo + tip.hi) / 2
	for step, shrink in ipairs({ 0.94, 0.8, 0.55 }) do
		local s = min(tip.s + 0.02 * step, foot)
		local points = {}
		for k = 1, #tip.ring do
			points[k] = point(middle + (tip.ring[k].a - middle) * shrink, s, top + tip.ring[k].z * shrink)
		end
		rings[#rings + 1] = points
	end
	cloth:loft({ rings = rings, color = clothColor })
end

-- 4. Seen from his head's end the rise is open: under its top edge is his chest, not cloth. The hole is
--    taken out of the sheet and the rise, and faces his head, so it is only there from that side.
if firstArch then
	local hole = {}
	for k = 1, #firstArch do
		hole[#hole + 1] = point(firstArch[k].a, 0, top + firstArch[k].z)
	end
	hole[#hole + 1] = point(firstArch[1].a, -0.05, top)
	hole[#hole + 1] = point(firstArch[#firstArch].a, -0.05, top)
	cloth:cut({ points = hole, facing = { x = -fx, y = -fy, z = 0 } })
end

-- 5. The band along the top edge, flat across the sheet and over him where the cloth rises, and the top
--    edge's own line.
local lo, hi = sides(0)
if lo then
	local along = { { a = lo, z = 0 } }
	for k = 1, #(firstArch or {}) do
		along[#along + 1] = firstArch[k]
	end
	along[#along + 1] = { a = hi, z = 0 }
	local line = {}
	for k = 1, #along do
		line[k] = point(along[k].a, 0, top + along[k].z)
	end
	if hemWidth > 0 then
		for k = 1, #along - 1 do
			local p, q = along[k], along[k + 1]
			if q.a - p.a > 1e-4 then
				cloth:flat({
					points = { line[k], line[k + 1], point(q.a, hemWidth, top + q.z), point(p.a, hemWidth, top + p.z) },
					color = hemColor,
					lod = hemLod,
				})
			end
		end
	end
	cloth:outline({ points = line, closed = false })
end

-- 6. A crease or two, running from beside him out toward the mattress's edge and the foot.
local creaseColor = rgba(lib.color.shade(base, 0.72))
local creases = 1 + (rand() < 0.6 and 1 or 0)
local side = rand() < 0.5 and -1 or 1
for _ = 1, creases do
	local s0 = last * uniform(0.25, 0.6)
	local lo, hi = sides(s0)
	local s1 = min(s0 + uniform(0.18, 0.4), foot - 0.05)
	local lo1, hi1 = sides(s1)
	if lo and lo1 then
		local a0 = side * uniform(0.1, 0.16)
		local a1 = side > 0 and min(hi, hi1) - uniform(0.05, 0.1) or max(lo, lo1) + uniform(0.05, 0.1)
		local bend = uniform(-0.03, 0.03)
		local points = {}
		for k = 0, 4 do
			local t = k / 4
			local a = a0 + (a1 - a0) * t
			local s = s0 + (s1 - s0) * t + bend * 4 * t * (1 - t)
			points[#points + 1] = point(a, s, top + clothAt(a, s) + 0.002)
		end
		cloth:line({ points = points, color = creaseColor, width = 0.012, lod = foldLod })
	end
	side = -side
end
