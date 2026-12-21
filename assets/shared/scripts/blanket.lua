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

local random, sqrt, min, max, abs, tan, rad = math.random, math.sqrt, math.min, math.max, math.abs, math.tan, math.rad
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
local function rgba(channels)
	return Color.rgba(channels[1], channels[2], channels[3], 1)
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
local LEAST_RISE = 0.004

local top = surface.top
local hips, neck = sleeper.hips, sleeper.neck

-- The top edge is the line across him at upTo of his spine, turned by the skew. Everything is worked out
-- in (across, past): across him from that point, and how far past the edge toward his feet.
local feetX, feetY = hips.x - neck.x, hips.y - neck.y
local spine = sqrt(feetX * feetX + feetY * feetY)
if spine < 1e-4 then
	return
end
feetX, feetY = feetX / spine, feetY / spine
local acrossX, acrossY = -feetY, feetX
local edgeX, edgeY = hips.x + (neck.x - hips.x) * upTo, hips.y + (neck.y - hips.y) * upTo

local function toEdge(x, y)
	local offsetX, offsetY = x - edgeX, y - edgeY
	local across = offsetX * acrossX + offsetY * acrossY
	return across, offsetX * feetX + offsetY * feetY - skew * across
end
local function point(across, past, z)
	local along = past + skew * across
	return { x = edgeX + acrossX * across + feetX * along, y = edgeY + acrossY * across + feetY * along, z = z }
end

-- The sheet: the mattress's outline past the edge, as {across, past} corners.
local sheet = {}
do
	local outline = surface.outline
	for i = 1, #outline do
		local corner, following = outline[i], outline[i % #outline + 1]
		local cornerAcross, cornerPast = toEdge(corner.x, corner.y)
		local followingAcross, followingPast = toEdge(following.x, following.y)
		if cornerPast >= 0 then
			sheet[#sheet + 1] = { cornerAcross, cornerPast }
		end
		if (cornerPast >= 0) ~= (followingPast >= 0) then
			local share = cornerPast / (cornerPast - followingPast)
			sheet[#sheet + 1] = { cornerAcross + (followingAcross - cornerAcross) * share, 0 }
		end
	end
end
if #sheet < 3 then
	return
end

-- Where the sheet's two sides are at `past`, or nil past its foot.
local function sides(past)
	local low, high
	for i = 1, #sheet do
		local corner, following = sheet[i], sheet[i % #sheet + 1]
		local across
		if abs(corner[2] - past) < 1e-6 then
			across = corner[1]
		elseif (corner[2] - past) * (following[2] - past) < 0 then
			across = corner[1] + (following[1] - corner[1]) * (past - corner[2]) / (following[2] - corner[2])
		end
		if across then
			low, high = min(low or across, across), max(high or across, across)
		end
	end
	return low, high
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
			local start, finish = part.sections[i], part.sections[i + 1]
			local startAcross, startPast = toEdge(start.x, start.y)
			local finishAcross, finishPast = toEdge(finish.x, finish.y)
			local widest = max(start.radius, finish.radius)
			beams[#beams + 1] = {
				startAcross, startPast, start.radius, start.top - top + STAND_OFF,
				finishAcross, finishPast, finish.radius, finish.top - top + STAND_OFF,
				-- the box nothing of it reaches out of, so a point outside is not measured against it
				min(startAcross, finishAcross) - widest, max(startAcross, finishAcross) + widest,
				min(startPast, finishPast) - widest, max(startPast, finishPast) + widest,
			}
			reach = max(reach, startPast + start.radius, finishPast + finish.radius)
		end
	end
end

local function bodyAt(across, past)
	local height = 0
	for i = 1, #beams do
		local beam = beams[i]
		if across > beam[9] and across < beam[10] and past > beam[11] and past < beam[12] then
			local runAcross, runPast = beam[5] - beam[1], beam[6] - beam[2]
			local lengthSquared = runAcross * runAcross + runPast * runPast
			local share = lengthSquared > 0 and clamp(((across - beam[1]) * runAcross + (past - beam[2]) * runPast) / lengthSquared, 0, 1) or 0
			local offAcross, offPast = across - (beam[1] + runAcross * share), past - (beam[2] + runPast * share)
			local radius = beam[3] + (beam[7] - beam[3]) * share
			local distanceSquared = offAcross * offAcross + offPast * offPast
			if distanceSquared < radius * radius then
				height = max(height, (beam[4] + (beam[8] - beam[4]) * share) * sqrt(1 - distanceSquared / (radius * radius)))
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
	local past = last * i / STATIONS
	local low, high = sides(past)
	if low and high - low > 2 * EDGE_INSET then
		local row = { past = past, low = low + EDGE_INSET, high = high - EDGE_INSET, across = {}, body = {}, cloth = {} }
		for j = 0, ACROSS do
			row.across[j] = row.low + (row.high - row.low) * j / ACROSS
			row.body[j] = bodyAt(row.across[j], past)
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
	local lift = { past = row.past, highest = 0 }
	for j = 0, ACROSS do
		if row.body[j] > 0 then
			lift[#lift + 1] = row.across[j]
			lift[#lift + 1] = row.body[j]
			lift.highest = max(lift.highest, row.body[j])
		end
	end
	if #lift > 0 then
		lifts[#lifts + 1] = lift
	end
end
local widestFall = max(fallLeft, fallRight)
local function clothAt(across, past)
	local height = 0
	for i = 1, #lifts do
		local lift = lifts[i]
		local pastGap = past - lift.past
		if abs(pastGap) < (lift.highest - height) * widestFall then
			local pastGapSquared = pastGap * pastGap
			for k = 1, #lift, 2 do
				local body = lift[k + 1]
				if body > height then
					local acrossGap = across - lift[k]
					local reached = body - sqrt(acrossGap * acrossGap + pastGapSquared) / (acrossGap > 0 and fallLeft or fallRight)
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
		row.cloth[j] = clothAt(row.across[j], row.past)
	end
end

-- The rise at a cross-section: where the cloth leaves the mattress, over him, and where it comes back down.
local function arch(row)
	local first, lastUp
	for j = 0, ACROSS do
		if row.cloth[j] > LEAST_RISE then
			first, lastUp = first or j, j
		end
	end
	if not first then
		return nil
	end
	local ring = {}
	local function landing(up, down)
		if down < 0 or down > ACROSS then
			return row.across[up]
		end
		local share = row.cloth[up] / (row.cloth[up] - row.cloth[down])
		return row.across[up] + (row.across[down] - row.across[up]) * share
	end
	ring[#ring + 1] = { across = landing(first, first - 1), z = 0 }
	for j = first, lastUp do
		ring[#ring + 1] = { across = row.across[j], z = row.cloth[j] }
	end
	ring[#ring + 1] = { across = landing(lastUp, lastUp + 1), z = 0 }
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
		local corner, following = flat[i], flat[i % #flat + 1]
		area = area + corner.x * following.y - following.x * corner.y
	end
	local turn = area >= 0 and 1 or -1
	for i = 1, #flat do
		if i ~= topEdgeAt then
			local corner, following = flat[i], flat[i % #flat + 1]
			local sideX, sideY = following.x - corner.x, following.y - corner.y
			local length = sqrt(sideX * sideX + sideY * sideY)
			if length > 1e-4 then
				local out = { x = sideY * turn / length, y = -sideX * turn / length, z = 0 }
				local quad = {
					corner,
					following,
					{ x = following.x, y = following.y, z = top - hang },
					{ x = corner.x, y = corner.y, z = top - hang },
				}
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
		arches[#arches + 1] = { past = grid[i].past, ring = ring, low = ring[1].across, high = ring[#ring].across }
	elseif #arches > 0 then
		break
	end
end
for _ = 1, 2 do
	local low, high = {}, {}
	for i = 1, #arches do
		local before, after = arches[max(i - 1, 1)], arches[min(i + 1, #arches)]
		low[i] = (before.low + 2 * arches[i].low + after.low) / 4
		high[i] = (before.high + 2 * arches[i].high + after.high) / 4
	end
	for i = 1, #arches do
		arches[i].low, arches[i].high = low[i], high[i]
	end
end
for i = 1, #arches do
	local ring = arches[i].ring
	local from, span = ring[1].across, ring[#ring].across - ring[1].across
	for k = 1, #ring do
		ring[k].across = arches[i].low + (arches[i].high - arches[i].low) * (span > 0 and (ring[k].across - from) / span or 0.5)
	end
end
if #arches > 0 and arches[1].past == 0 then
	firstArch = arches[1].ring
end
if #arches >= 2 then
	local rings = {}
	for i = 1, #arches do
		local points = {}
		for k = 1, #arches[i].ring do
			points[k] = point(arches[i].ring[k].across, arches[i].past, top + arches[i].ring[k].z)
		end
		rings[i] = points
	end
	local tip = arches[#arches]
	local middle = (tip.low + tip.high) / 2
	for step, shrink in ipairs({ 0.94, 0.8, 0.55 }) do
		local past = min(tip.past + 0.02 * step, foot)
		local points = {}
		for k = 1, #tip.ring do
			points[k] = point(middle + (tip.ring[k].across - middle) * shrink, past, top + tip.ring[k].z * shrink)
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
		hole[#hole + 1] = point(firstArch[k].across, 0, top + firstArch[k].z)
	end
	hole[#hole + 1] = point(firstArch[1].across, -0.05, top)
	hole[#hole + 1] = point(firstArch[#firstArch].across, -0.05, top)
	cloth:cut({ points = hole, facing = { x = -feetX, y = -feetY, z = 0 } })
end

-- 5. The band along the top edge, flat across the sheet and over him where the cloth rises, and the top
--    edge's own line.
local low, high = sides(0)
if low then
	local along = { { across = low, z = 0 } }
	for k = 1, #(firstArch or {}) do
		along[#along + 1] = firstArch[k]
	end
	along[#along + 1] = { across = high, z = 0 }
	local line = {}
	for k = 1, #along do
		line[k] = point(along[k].across, 0, top + along[k].z)
	end
	if hemWidth > 0 then
		for k = 1, #along - 1 do
			local start, finish = along[k], along[k + 1]
			if finish.across - start.across > 1e-4 then
				cloth:flat({
					points = {
						line[k],
						line[k + 1],
						point(finish.across, hemWidth, top + finish.z),
						point(start.across, hemWidth, top + start.z),
					},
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
local creases = 1 + (random() < 0.6 and 1 or 0)
local side = random() < 0.5 and -1 or 1
for _ = 1, creases do
	local startPast = last * uniform(0.25, 0.6)
	local low, high = sides(startPast)
	local endPast = min(startPast + uniform(0.18, 0.4), foot - 0.05)
	local endLow, endHigh = sides(endPast)
	if low and endLow then
		local startAcross = side * uniform(0.1, 0.16)
		local endAcross = side > 0 and min(high, endHigh) - uniform(0.05, 0.1) or max(low, endLow) + uniform(0.05, 0.1)
		local bend = uniform(-0.03, 0.03)
		local points = {}
		for k = 0, 4 do
			local share = k / 4
			local across = startAcross + (endAcross - startAcross) * share
			local past = startPast + (endPast - startPast) * share + bend * 4 * share * (1 - share)
			points[#points + 1] = point(across, past, top + clothAt(across, past) + 0.002)
		end
		cloth:line({ points = points, color = creaseColor, width = 0.012, lod = foldLod })
	end
	side = -side
end
