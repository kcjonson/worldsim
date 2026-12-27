# Lua scripts for assets

Updated: 2026-12-22. Written from the bindings in `libs/assets/assets/lua/`; when the two disagree, the code is right.

An asset script is Lua 5.4. There are four kinds, and all of them run in the same sandbox under the same kind of budget (`ScriptState`):

| Kind | Named by | Runs | Writes to |
|------|----------|------|-----------|
| Generator | `<generator><scriptPath>` | Once for each variant of each age class: at load, and again for another detail level when that is first drawn | `asset`, drawn paths |
| Ground script | The same, on a def with `<role>ground</role>` | When a ground tile is baked, once a variant | `asset`, drawn paths |
| Parts script | `<partsScript>` on a parts def | Once at load | `asset`, parts and areas |
| Cover | `<cover script="..">` in a `<usePose>` | Once at load to check it, then each time someone lies down | `cloth` |

`<scriptPath>` and a cover's `script` are a file in the asset's folder, or `@shared/name.lua` for one in `assets/shared/scripts/`. A `<partsScript>` is in the asset's folder.

## What a script can use

Of Lua itself, this and nothing else:

- `assert`, `error`, `getmetatable`, `ipairs`, `next`, `pairs`, `pcall`, `rawequal`, `rawget`, `rawlen`, `rawset`, `select`, `setmetatable`, `tonumber`, `tostring`, `type`, `_G`
- `math`: all of it
- `string`: `byte`, `char`, `find`, `format`, `gmatch`, `gsub`, `len`, `lower`, `match`, `reverse`, `sub`, `upper`
- `table`: `concat`, `insert`, `remove`, `sort`, `unpack`

So a script can't read or write files, reach the operating system or the network, load other code (`require`, `load`, `dofile`), make a coroutine, or print. `error("...")` is how it says something: the message is reported against the asset. A script file is Lua source; compiled bytecode is refused. `getmetatable` answers for tables only, and `setmetatable` refuses a metatable with `__gc` or `__close`.

The same seed gives the same result on every launch. `pairs` goes through text and number keys in an order that isn't theirs, but is the same each time (Lua by itself changes it at every launch, and `table.sort`'s with it; `cmake/vcpkg-overlay-ports/lua` takes that out). Tables and functions used as keys are the exception: their order comes from where they are in memory, so don't draw or call `math.random` in a `pairs` over them.

The list is in `ScriptState.cpp`, with the reason for each thing left out. A new script need is an addition there.

## The limit

A run ends in a script error past any of these, and catching the error in a `pcall` doesn't help:

| Limit | A run's | The most a shipped script takes |
|-------|---------|---------------------------------|
| Instructions of the Lua machine | 500,000,000 | 48,970,700 (`ground_bare.lua` for Rock) |
| The same, for a cover, which runs inside a frame of the game | 20,000,000 | about 415,000 (`blanket.lua`) |
| Memory held | 64 MiB | 20.5 MB (`deciduous.lua`) |
| Times the memory fills up and is cleared of garbage, each a full collection | 64 | 0 |
| Memory allocated in all, freed or not | 1 GiB | 56.6 MB (`ground_bare.lua` for Sand) |
| One string | 1 MiB | 151 characters |
| Vertices, counted when they are added to a path and again when the path is added to the asset | 5,000,000 | 505,051 (`ground_grass.lua` for Ground_Grass) |
| Points of a cover's cloth | 8,192 | |
| Parts, placements, areas, shapes, and faces a parts script writes | 10,000 | |

The last two are errors of the call that passed them, so a `pcall` can catch one, and what the call was writing isn't taken. So is a `table.concat` or `gsub` with no memory left to build its result in. Lua doesn't collect garbage for those two, so one can fail in a script that holds far less than 64 MiB and has dropped the rest a moment before.

A dropped table, string, `Color`, or `Vec2` is freed when memory runs out. A dropped `Path` isn't, only by the collector's ordinary work, so make a path for each polygon and not for each step of a loop.

A generator's or a ground script's prelude counts toward its run. A cover's runs once, when its script is read, under a generator's budget of its own.

A script that fails, by running past a limit or any other way, is an error naming the asset and the script, and nothing it wrote is kept. The error has the line too, except one about memory or a string, and one a script raised without a message (`error()`, or `error` of a table), which says what it raised.

The load reports the error in the validation report, and the game stops there. For a def with age classes that is the first variant to fail. A script the load doesn't run fails later:

- a ground script, which runs when its tile is baked. The bake is part of loading, so when the tile isn't in the bake cache a failure stops the game at the loading screen, with the def, the variant, the script, and the Lua error. The asset manager's error count doesn't show it; the def's Bake view does.

The others are only logged, when the thing is first drawn:

- a generator without age classes whose def has a `<collision>` of its own, since the load runs one only for its collider
- the other variants of a def without age classes, and any def's other detail levels and marks
- a cover no figure lies under in the item's `motion`

`asset-cli` checks all of these but the last. A plain `validate` runs each ground script once, for its first variant; `validate --render-smoke` runs every variant of every script, at every level and with every mark. Each reports a def's first failure, with the script and the Lua error.

What the count can't see is time inside one call to a C function. `string.rep` and `table.move`, which loop as long as their arguments say, are left out for that. So the `table` functions refuse a table with a metatable, which could claim any length, and so does every call that reads a table (`asset` in a parts script, `cloth` in a cover). They also refuse one with gaps that Lua gives a length past 4,194,304, the most entries 64 MiB holds.

Still open is a pattern built to backtrack (`string.find`, `match`, `gmatch`, `gsub`), a `table.sort` of a list made for it, and a loop of calls that are each slow for one instruction. The sort picks the same pivots each time, so a script can build a list on purpose that takes time in the square of its length, all in C where nothing is counted. Two of the slow loops are easy to write by accident, on a table of a few hundred thousand entries:

- draining a queue with `table.remove(t, 1)`, which moves every entry down each time. Keep the index of the first one instead.
- emptying a table with `next(t)` and `t[key] = nil`, which looks past every emptied entry each time. Walk it with `pairs`, or make a new table.

A function that calls itself without end through `pcall`, `table.sort`, or `gsub` gets a "C stack overflow" error, which its own `pcall` can catch. It comes after 200 such calls, or 100 in a Debug build.

## Prelude

Generators, ground scripts, and covers share helpers through the prelude: every `.lua` file directly in `assets/shared/scripts/lib/` runs in the script's state before it, sorted by file name. A file can use what the files before it defined at load time; at call time it can use all of them. A parts script has no prelude.

A prelude folder that does not exist is no prelude. A prelude file that cannot be read or fails to run, or a folder that cannot be listed (or is a file), fails the script with the path named in the error; the bake cache declines to cache it. A prelude file must not draw random numbers when it loads, since the script's stream is already seeded.

Everything lives in one global table, `lib`, with one sub-table per file:

| File | Table | Holds |
|------|-------|-------|
| `num.lua` | `lib.num` | `clamp` (doubles; the global `clamp` the engine binds is a float one), `smoothstep`, `curve` (a monotone cubic through points, straight on past the ends), `curveParam` (a curve param written `x:y, x:y`) |
| `random.lua` | `lib.random` | `uniform`, `signed`, `gauss`, `lognormal`, `stream(id)` (reseeds `math.random` from the variant's seed and an id, one stream per stage) |
| `color.lua` | `lib.color` | `parseHex`, `hex`, `toLinear`, `toSrgb`, `luminance`, `shade`, `mixLinear`, `mixSrgb`, `toHsv`, `fromHsv`, `tone` |
| `shape.lua` | `lib.shape` | `polygon`, `stripSides`, `stripPart`, `strip` (a tapered strip along a polyline), `upFan` (a grass tuft), `up`, `lobed` (a lobed blob), `leaf`, `emit` (adds a polygon to the asset) |
| `foot.lua` | `lib.foot` | `contactShadow` (where a plant meets the ground) |
| `marks.lua` | `lib.marks` | `chopSign` (the chop mark, a plank nailed up with a red slash; draws nothing random) |
| `bark.lua` | `lib.bark` | `texturedTrunk` |

Moving a helper into the prelude must not change what a generator draws, so keep its arithmetic and its random draw order as they were.

The prelude is part of the ground tile bake cache key: the names and bytes of every file in `lib/` are hashed with the generator script, so editing a helper re-bakes the defs that run. A generator is re-run from the files on disk each time, so the asset manager's Reload picks up an edited helper wherever it runs a generator again.

## Globals and the seed

The engine sets these before a generator or a ground script runs:

| Global | What it holds |
|--------|---------------|
| `seed` | The generation seed. `math.random` is seeded from it alone, so it is already different for every variant. |
| `variantIndex` | Which variant of its age class is being drawn, from 0. Set for every template the game draws (`AssetRegistry::templateId`). Generators drawn by seed alone (ground tiles, groundcover, `asset-cli render --seed`) see 0. |
| `ageClass` | The age class name (`"sapling"`, `"mature"`, `"veteran"`) for a def with `<ageClasses>`, and nil for any other def. |
| `period` | A ground def's `<period>` in metres; nil for other roles. |
| `mark` | The kind of mark the thing is drawn with (`"chop"`), or nil unmarked. Only a kind the def lists in `<generator><marks>` is ever set ([colony-orders.md](../colony-orders.md#drawing-marks)); the marked template is its own mesh, so a script draws the mark as it likes and should leave its RNG draws as they are, so the marked tree is the same tree. |
| `detailPxPerMeter` | The screen density, pixels a metre, of the `<detailLevels>` level being built ([asset-definitions.md](./asset-definitions.md#detail-levels)); nil for a def without levels. A seed-only build (`asset-cli render --seed`, the asset-manager previews) gets the reference level's. |

A template's seed comes from `AssetRegistry::generationSeed`: 0 for a def with a single variant, otherwise the hash ground tiles use (`assets::variantSeed`, `VariantSeed.h`) of the def name and age class name (`Flora_TreeOak:mature`), at the variant index. A def without age classes hashes its name alone. The seed is a pure function of (def, age class, variant), so a variant draws the same mesh every load.

A cover gets a `seed` of its own (one sleeper through one sleep). A parts script has none, and `math.random` is seeded with 0 for it.

Draw from `math.random`, or reseed it with `lib.random.stream(id)`. Never call `math.randomseed()` without a number: that seeds from the clock.

## Functions

For every kind but a parts script, which has only Lua's own and its `asset`:

| Call | Answers |
|------|---------|
| `getFloat(name, default)`, `getInt(name, default)`, `getString(name, default)` | A param: a child of `<params>`, or an attribute of `<cover>`. The default is needed. |
| `getFloatRange(name, defaultMin, defaultMax)` | A param written `min,max`, as two numbers |
| `lerp(a, b, t)`, `clamp(v, min, max)`, `smoothstep(edge0, edge1, x)` | In single precision |
| `noise2(x, y, seed)` | Gradient noise, about -1 to 1, the same on every platform. Scale x and y by one over the feature size. |
| `periodicNoise2(x, y, period, seed)` | The same, repeating every `period` cells (a whole number, 1 or more) along x and y |
| `Color.rgb(r, g, b)`, `Color.rgba(r, g, b, a)`, `Color.lerp(from, to, t)` | A colour, channels 0 to 1, read and set as `.r`, `.g`, `.b`, `.a` |
| `Color.new(r, g, b, a)` | The same as `Color.rgba`; `Color.new()` is opaque black |
| `Vec2.new(x, y)` | A vector: `.x`, `.y`, `+`, `-`, `*` by a number, `:length()`, `:normalize()`, `:dot(other)` |
| `Path()` | An empty path |

`Color(...)` and `Vec2(...)` don't work; the functions above do.

A path is one filled polygon. It has no curves, strokes, or transforms.

| Call | Does |
|------|------|
| `path:addVertex(x, y)` | Adds a corner, in metres. A coordinate that is not finite, or is more than 1,000,000 m from 0, is an error. |
| `path:setColor(r, g, b, a)` | Its fill, channels 0 to 1 |
| `path:close()` | Closes it, if `path.isClosed` was set to false |
| `path:setLod(pixelsPerMeter)` | Draws it only at that density or more (ground tiles) |
| `path:setHeight(height)` | Its height in the ground bake, 0 to 1 (ground tiles) |
| `path:clear()` | Empties it, and sets its colour, `setLod`, and `setHeight` back |
| `path.isClosed` | Whether it is closed, true from the start; it can be set |
| `asset:addPath(path)` | Adds a copy to the asset. Paths are painted in the order they are added. |
| `asset:setCollisionRect(halfWidth, halfHeight, centerX, centerY)` | The rect collider, in metres. All four are needed, finite and within 1,000,000 m of 0; a half-extent of 0 or less is ignored, with one warning a run. |
| `asset:clear()` | Takes out every path and the collider |

The collider is per age class: the loader keeps the rect from each class's variant 0, so a script may read `ageClass` to size it (a sapling's trunk is thinner than a veteran's). It must not depend on `variantIndex` or the seed; `asset-cli validate --render-smoke` fails a def whose rect differs between two variants of one class.

A path's vertices and colour, and the asset's paths, are written and never read back. Keep them in tables of the script's own to use them twice.

## Generator

The script's body is the generator: it runs top to bottom and adds paths to `asset`. There is no function to define and nothing to return. Metres, the origin where the thing stands, +y down the screen.

One blade of the grass tuft, cut down from `assets/world/groundcover/Grass/grass.lua`:

```lua
local lenMin, lenMax = getFloatRange("bladeLength", 0.40, 0.65)
local spread = getFloat("fanSpread", 0.5) -- max lean from vertical (radians)
local dark = Color.rgba(getFloat("darkR", 0.21), getFloat("darkG", 0.33), getFloat("darkB", 0.16), 1.0)

local angle = (math.random() - 0.5) * 2 * spread
local len = lenMin + math.random() * (lenMax - lenMin)
local dx, dy = math.sin(angle), -math.cos(angle) -- up the blade
local halfWidth = 0.02

local blade = Path()
blade:addVertex(-dy * halfWidth, dx * halfWidth)
blade:addVertex(dx * len, dy * len)
blade:addVertex(dy * halfWidth, -dx * halfWidth)
blade:setColor(dark.r, dark.g, dark.b, 1.0)
blade:close()
asset:addPath(blade)
```

`assets/shared/scripts/deciduous.lua` is the large one: age classes, detail levels, a random stream for each stage, and the prelude.

## Ground script

A generator whose asset is a tile `period` metres on a side, from (0, 0). A path that crosses the tile's edge is drawn again on the other side, so nothing needs cutting at the edge; a noise field has to repeat, which `periodicNoise2` does. [Ground textures](../ground-textures.md) has the bake, `setLod`, and `setHeight`.

Bare ground with stones, cut down from `assets/shared/scripts/ground_bare.lua`:

```lua
local function put(xs, ys, color, lod, height)
	local path = Path()
	for i = 1, #xs do
		path:addVertex(xs[i], ys[i])
	end
	path:setColor(color[1], color[2], color[3], 1)
	path:setLod(lod)
	path:setHeight(height)
	path:close()
	asset:addPath(path)
end

local base = lib.color.hex("baseColor", "#79746C")
put({ 0, period, period, 0 }, { 0, 0, period, period }, base, 0, 0.4)

for _ = 1, math.floor(getFloat("stoneDensity", 4) * period * period + 0.5) do
	local x, y = math.random() * period, math.random() * period
	local radius = lib.random.lognormal(0.02, 0.06, 0.4)
	local light = 1 + 0.15 * periodicNoise2(x, y, period, seed)
	local xs, ys = {}, {}
	for i = 1, 7 do
		local angle = 2 * math.pi * (i + (math.random() - 0.5) * 0.5) / 7
		local reach = radius * lib.random.uniform(0.8, 1.1)
		xs[i], ys[i] = x + math.cos(angle) * reach, y + math.sin(angle) * reach
	end
	put(xs, ys, lib.color.shade(base, light), lib.num.clamp(1 / radius, 6, 64), 0.6)
end
```

## Parts script

Runs on a parts def after its XML is read and before it is checked, and may add to it. What it writes passes the same checks as the XML ([Rotatable placed items](../rendering/rotatable-placed-items.md#4-asset-schema)), and its tables take the XML's fields as keys; a key a call does not take is an error. It takes no params and draws nothing. Unset numbers in `place` are 0.

| Call | Adds |
|------|------|
| `asset:addPart{ name, footprint, height, top, sides, outline }` | A part. `footprint = { rect = { minX, minY, maxX, maxY } }` or `{ round = { x, y, radius, sides } }`, `height = { bottom, top }`, `top = { color, drawing }`, `sides = { color, drawing, faces = { { side, drawing } } }` |
| `asset:place{ part, x, y, turnDegrees }` | One of a part |
| `asset:addUseArea{ name, shapes }` | A use area. Each shape is one of `{ rect = {..} }`, `{ circle = { x, y, radius } }`, `{ around = { distanceMeters } }`, `{ drawing = { file, minX, minY, maxX, maxY } }` |
| `asset:addClearance{ marginMeters, shapes }` | Room kept clear |
| `asset:setFootprint(partName, footprint)`, `asset:setHeight(partName, height)` | Changes a part the XML or the script made |

No shipped item has one. This one writes the four `<place part="leg">` lines of `assets/world/stations/Workbench/Workbench.xml`:

```lua
for _, x in ipairs({ -0.78, 0.78 }) do
	for _, y in ipairs({ -0.25, 0.25 }) do
		asset:place{ part = "leg", x = x, y = y }
	end
end
```

## Cover

Spreads the cloth over someone lying on an item, in metres in the sleeper's own frame. It reads `sleeper`, `surface`, `params`, and `seed`, and writes shapes to `cloth`; [asset definitions for modders](../../public/data/asset-definitions.md) lists them, and [Skeleton figures](../rendering/skeleton-figures.md#516-a-cover-over-a-sleeper) has when it runs and what the game does with the cloth. Its state is kept between runs, so each run has globals of its own and can't write to the libraries.

The flat part of `assets/shared/scripts/blanket.lua`, cut down to a sheet from the hips to the foot of the bed:

```lua
local color = lib.color.hex("color", "#6B7A56")
local left, right, foot = 0, 0, sleeper.hips.y
for _, corner in ipairs(surface.outline) do
	left, right, foot = math.min(left, corner.x), math.max(right, corner.x), math.max(foot, corner.y)
end
local edge = sleeper.hips.y + lib.random.uniform(-0.1, 0.05) -- each sleeper's a little different
cloth:flat({
	points = {
		{ x = left, y = edge, z = surface.top }, { x = right, y = edge, z = surface.top },
		{ x = right, y = foot, z = surface.top }, { x = left, y = foot, z = surface.top },
	},
	color = Color.rgba(color[1], color[2], color[3], 1),
})
```

## Related documents

- [Asset definitions](./asset-definitions.md)
- [Tree variety](./tree-variety.md)
- [Asset manager](../asset-manager/README.md), and `asset-cli validate --render-smoke`, which runs every generator
