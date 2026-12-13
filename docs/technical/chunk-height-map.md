# Chunk Height Map

**Status:** Draft (planned, not implemented)
**Created:** 2026-12-13
**Epic:** Chunk height map (see Specboard)
**Related:** [world-coordinates.md](./world-coordinates.md) (sheets, world points, lattices; PR #645), [3d-to-2d-sampling.md](./3d-to-2d-sampling.md) (Elevation Sampling), [sub-tile-relief.md](./sub-tile-relief.md) (rock and erosion texture here), [terrain-polygons-architecture.md](./organic-terrain/terrain-polygons-architecture.md) (D4 seams, D14 determinism), [soil.md](../design/game-systems/world/soil.md), [groundwater.md](../design/game-systems/world/groundwater.md), [worldgen-geology-deposits.md](./worldgen-geology-deposits.md)

## Problem

A chunk knows its ground height only from four corner samples, bilinear between them, and those samples come from a planet that is a staircase:

- `PlanetSampler::sampleAt` returns the containing hex's one elevation everywhere in the hex, blending linearly toward the second-nearest hex only within `kBlendDistanceMeters` (500 m) of the hex edge.
- A hex at the Quick Start resolution (n=2048) is about 3.7 km across and a chunk is 512 m, so one hex spans about seven chunks. Most chunks sit inside one hex's flat middle and are dead level; the rest carry a straight ramp that follows the hex outline, not the land.
- `PlanetSampler::resolveTile` sets every water tile's height to at most sea level, so a lake high in the mountains reads as a hole down to 0.
- Tile elevation is stored as `uint16_t` centimetres (`TileData::elevation`), so it clamps at 655.35 m and at 0.
- The shoreline slope shading in `TerrainPolygonBuilder` is the only reader outside generation, and its own comment calls it a heuristic because the elevation "carries almost no relief".
- The planet has no ridges at all: one mean height per 3.7 km hex cannot hold a crest a few hundred metres wide.

Soil, groundwater, wild plant placement and river behaviour all need slope, drainage and height above water ([soil.md](../design/game-systems/world/soil.md), [groundwater.md](../design/game-systems/world/groundwater.md)), and none of it exists.

## Goal

Every chunk is generated from a real height map: continuous across chunk borders, following the planet's actual slope, with crests, valleys and detail that read as geology. Every terrain feature (creeks, ponds, swamps, meadows, bare rock) is decided by the world and read by the chunk, so all of them cross chunk borders, and a place generates the same whichever landing reaches it.

**Height is generation data only.** It decides where rivers, creeks, ponds, marshes, plants and other features go and how they look. The player never sees height or slope, and no gameplay system reads them: no walking cost, no building on slopes, no relief shading. What the player sees is the features height produced.

## Rules

1. **A chunk decides nothing.** It reads its square of a world fixed by the planet and the seed: the height map and every feature on it.
2. **Every layer is a function of a point,** or reads world-fixed cell plans built in bounded stages (World features). Two chunks evaluating the same place get the same bits, so nothing is ever stitched at a border, the same way terrain polygons work (D4, D14).
3. **Nothing is simulated over a region.** Water flow over the height map, filling hollows and running erosion all depend on the region computed, so none of them are used. They are faked with planet data, plans and carving.
4. **Places are world points on the planet's sheets** ([world-coordinates.md](./world-coordinates.md)). Nothing here is laid out from the landing.
5. **One evaluation route.** A grid sample, an apron read and a test call the same function with the same arithmetic. A per-chunk gather of nearby triangles, rivers, ridges and cells is allowed only as a lookup accelerator feeding that function, never as a second formula.
6. **Generation only.** Height, slope, curvature and wetness are read while a chunk generates and by nothing after. No tile, entity or gameplay system holds them.
7. **Planet data defines terrain; nothing here defines water extent.** Terrain polygons stay the authority for where water is; each water body's level is the authority for its height; the height map is made to agree with both (Shores).

## Coordinates and scale

This spec builds on [world-coordinates.md](./world-coordinates.md), which replaces the landing-centred projection with planet-fixed sheets: a main sheet between 60 degrees south and north that wraps east to west, and a cap over each pole. What that means here:

- **Globe layers take latitude and longitude.** The planet surface, ridge courses, river courses and lake levels are functions of a place on the globe, read through the sheet's latitude and longitude. They do not depend on the coordinate migration and can be built before it.
- **Two kinds of length.** Planet features appear on the sheet at the local scale (0.71 at the equator to 1.41 at the join lines, at Earth radius): where a ridge or river runs and how large a basin is. Everything made at game scale is in sheet metres and the same everywhere: crest profile widths, valley and channel cross-sections, pond sizes, erosion texture wavelengths, the world cell size. A length is compared in the space it was measured in.
- **Slope.** The main sheet is conformal, so downhill directions are true everywhere. The magnitude of planet-scale slope on the sheet is the globe slope divided by the local scale: up to 1.41 times steeper at the equator, 0.71 times near the join lines. Game-scale layers are unaffected. A consumer that needs true regional slope (climate-like uses) multiplies by the local scale.
- **Lattices come from `WorldGrid::lattice`.** Every repeating grid here (noise, world cells) is worked in 64-bit integer cell plus fraction from the chunk, never as a float measured from a sheet's zero, and has a whole number of cells around the main sheet. The main sheet's chunk count is a multiple of 256, so 1024 m world cells divide its width exactly and wrap with no remainder.
- **Seeds and cell ids** hash the sheet, the wrapped column and the row with the world seed, in 64 bits.
- **Join lines.** No plan or carve spans a join line. Each sheet generates its own cells in its margin past the line, as it does for all ground. How features meet across a join is designed with the caps (coordinate migration step 19).
- **When.** The chunk grid, lattices and cells are built on `WorldGrid`'s generation calls (coordinate migration step 13). Until step 17 they answer from the landing-laid sheet; at step 17 they change with the rest of the world.

## Layers and how they combine

Free relief, summed:

1. **Planet surface:** the smooth interpolation of the planet's hex heights (Planet surface).
2. **Ridge crests:** lift along the planet ridge network (Planet ridge network), suppressed inside river valley corridors.
3. **Rock:** hardness bands that stand up or wear down, with terracing where hard bands are flat-lying (mesas, escarpments, plateau rims). Hardness from noise first, from the planet's rock type once [geology](./worldgen-geology-deposits.md) lands.
4. **Erosion texture:** gullies and ribs laid along the downhill direction ([sub-tile-relief.md](./sub-tile-relief.md)), strength scaled by the planet's precipitation and erosion and by local relief, so plains and floodplains stay flat.

Then carving, applied in this order, each step a clamp on the result so far:

5. **River valleys:** inside a river's corridor the ground is replaced by a valley profile anchored on the river's level, blended back to free relief at the corridor edge. The level is non-increasing downstream by construction (River valleys).
6. **Creek channels:** the same for world-cell creeks.
7. **Pond rims:** around each pond, ground is raised to at least the water level plus a freeboard, except along its outlet.
8. **Pond basins:** inside each pond, ground is lowered to the basin profile below its water level.
9. **Shores:** ground conforms to the terrain polygons' waterline (Shores).

Clamps, not sums, are what make the guarantees hold: a river bed never rises downstream, a pond holds its water, land never sits below the water beside it, whatever relief the earlier layers made.

Derived from the result, per point: slope and curvature (ridge against hollow) as local reads, and aspect. Wetness comes from planet precipitation and groundwater, curvature, slope, and height above the nearest placed or planet water. It is never upslope area over the height map, which would be a region computation.

## Planet surface

### Change

Each hex's elevation becomes the height **at its centre point**, not across its whole area, and the surface is interpolated between centres. The slope everywhere comes from the differences between neighbouring hexes, which the planet already stores; no new planet data and no PlanetIO change.

### Method

The hex centres form a triangulation of the sphere: every three mutually adjacent tiles bound one triangle (the dual of the hex grid; at the 12 pentagons, five triangles meet). For a place P:

1. `locateHex` gives the nearest tile T. `SphereGrid` is gnomonic per face and its lattice lines include the face edges, so P always lies in one of the triangles around T, across rhombus seams and at pentagons.
2. Order T's neighbours by angle around T in its tangent plane. `SphereGrid::neighbors` returns them in a fixed lattice order that is not a ring (sorted by distance, then TileId, near seams), and `WorldData::downhill` indexes that order, so it must not change; the angular order is computed here, not stored.
3. Find the consecutive pair (A, B) such that P lies in the spherical triangle T, A, B, using closed (greater or equal to zero) inside tests. Where P lies on a shared edge or vertex, the triangle with the smallest canonical key (its three TileIds sorted) wins. If rounding leaves P in no triangle, the triangle whose worst inside test is least negative wins.
4. Barycentric weights of P in T, A, B: project P onto the triangle's plane along the ray from the planet centre and take planar barycentric coordinates there, in double precision with the deterministic maths library. Height = weighted sum of the three tiles' heights.

A point on a shared edge gets weight only from that edge's two endpoints, whichever triangle claims it, so the surface is continuous everywhere.

### Water bodies

A water tile contributes its water level, not its bed: sea level (0) for ocean, and for a lake its bed elevation plus `waterDepth`, which `PrecipitationStage` stores as the spill level. The clamp of water tiles to at most sea level in `resolveTile` is deleted. The sea floor and lake beds are shaped by the shore layer and the pond and lake basin profiles, not by interpolating bed depths into the land.

### Creases

Linear interpolation is continuous in height but not in slope, so a faint straight crease runs along triangle edges, about one hex apart. The later layers cover them. If a hillshade still shows them, a curved patch per triangle is the fix; it is a follow-up, not part of this spec.

### Biome sampling

Unchanged. Biome weights keep the existing Voronoi-edge blend in `PlanetSampler::sampleAt`. `PlanetSampler::PositionSample::elevationMeters` and the 500 m elevation blend are deleted, so `sampleAt` cannot return the staircase; heights come only from the height function (one path).

## Planet ridge network

The planet stores one mean elevation per hex, so it cannot hold a ridge: a crest a few hundred metres wide is averaged with its flanks, interpolation can make nothing sharper than a hump two hex spacings wide, a ridge oblique to the hex rows becomes a chain of lumps, and the closest ridge-valley spacing it can show is about 7 km. The arm running off a large mountain is not a high point but a high line, and it needs a representation of its own.

### What a ridge is here

Ridges are the ground left standing between valleys: a spur is the divide between two neighbouring drainage basins, a main crest the divide between large ones, a peak where several divides meet, a pass the low point along a divide. The planet's drainage (`WorldData::downhill`, `flowAccum`) already implies all of them; the ridge network makes them explicit, as the mirror image of the river network.

### Generation (worldgen)

A new `RidgeStage`, appended after `GlacierStage`. Drainage is written by `PrecipitationStage` and ice by `GlacierStage`, and the ice-feedback pass re-runs the tail from `AtmosphereStage` on, so the ridge stage sits in that tail and always sees the final drainage and ice.

1. Label every land hex by the basin it drains to at several levels of the drainage tree (by flow accumulation thresholds).
2. An edge between two hexes in different basins is a divide. Its rank is the highest level at which the two hexes' basins differ: main crest, ridge or spur. Basins below a minimum size produce no divide; the threshold is a stage parameter, tuned in the dev view, and does not change the stored format.
3. Water and ice-covered hexes produce no divides.

### Storage

One new `WorldData` field, `ridgeEdges` (u16 per tile): a 2-bit rank (none, spur, ridge, main crest) per neighbour slot, in `SphereGrid::neighbors` order. Each edge is owned by its lower TileId, which alone writes it; the higher tile's slot is zero. Ownership by TileId works across rhombus seams, where neighbour slots carry no fixed direction, and at pentagons, whose sixth slot is unused. At n=2048 this is 84 MB, about 6% of the planet file, and does not grow with the number of ridges.

PlanetIO, append-only: `WorldField::RidgeEdges` (bit 19), `kAllWorldFields`, `allocate()` and `forEachFieldArray` gain it last; `kFormatVersion` goes from 5 to 6, which the loader enforces; `worldHash` changes; the Quick Start planet is re-baked (from the main checkout, never through a junctioned worktree).

Derived at load or use, not stored:

- **Crest height** along a divide edge: the higher of its two hexes plus a lift scaled by rank and local relief (orogeny intensity once [sub-tile-relief.md](./sub-tile-relief.md) stores it, elevation range across the neighbours until then), varied along the line by a massif mask so crests rise to peaks and dip to passes away from junctions too. A stored per-edge crest height is the fallback if derived crests look wrong.
- **Peaks and passes:** junctions of divide edges and the minima along them.
- **Curves:** each divide edge is smoothed with a fixed stencil of its own and its neighbouring edges, computed relative to its owning tile's sheet point, the way river segments are ([world-coordinates.md](./world-coordinates.md) section 8). The curve never depends on which region was gathered.

### In the height map

Layer 2 raises a crest profile along each ridge line: lift falls off with distance from the line, with width in sheet metres by rank, and flanks steeper on the harder side. Inside a river valley corridor the lift is suppressed, so a meandering river or a crest's smoothed corner never leaves a ridge across the water. The erosion texture then cuts spurs into the flanks.

The three scales of a mountain nest, all following the same downhill directions:

| Scale | Valleys | Ridges |
|-------|---------|--------|
| Planet (km) | rivers | ridge network: main crests, spurs, peaks, passes |
| World cells (about 1 km) | creeks | small spurs standing between creeks |
| Per point (about 100 m) | erosion texture gullies | erosion texture ribs |

[sub-tile-relief.md](./sub-tile-relief.md)'s strike-aligned ridges become texture laid along this network instead of free-standing noise.

## River valleys

`RiverNetwork2D` already builds channels per chunk from the planet's tiles; it gains what a monotone valley needs:

- **River level per river tile,** derived once at load over the planet in downstream order: the tile's planet surface height, capped at the level of every tile upstream of it, so the level never rises downstream. A lake's outflow starts at the lake's water level.
- **Segments carry their tile.** Arc coordinates reset at each tile joint today, so each segment carries its upstream tile, and the level along it interpolates from that tile's level to its downhill tile's level by arc fraction, which stays non-increasing through any meander.
- The valley profile (width in sheet metres, scaled by discharge and the planet's erosion) is anchored on that level, with the bed at the level less a depth from discharge.

The river feeders `RiverNetwork2D` draws today (fixed-length streams set perpendicular to the parent river, ignoring slope) are deleted when world-cell creeks land; creeks replace them.

## Shores

Terrain polygons decide where water is, and each water body's level decides how high it sits. The height map conforms to both:

- Within a shore band of the polygon waterline (its distance field, which the terrain builder already makes), ground meets the water level at the line, rises inland with a profile chosen by slope, rock hardness and exposure (beach, bank, cliff), and falls offshore to the bed.
- Outside a water polygon, ground within the band is never below the water level beside it.
- Order: the height map reads the polygons' waterline, and the shoreline slope shading reads the height map, so shore slope is computed after both, not inside the polygon build. `TerrainPolygonBuilder`'s own elevation read for shore slope moves out of it.

Sea cliffs, beaches and banks are the shore profiles above.

## World features

Every terrain feature comes from the world, never from the chunk. Each is made one of two ways, and both cross chunk borders with nothing stitched.

### Way 1: per point

For features that are a property of the ground at a spot. Each point reads slope, curvature and aspect from the height map; precipitation, temperature, soil inputs and gravity from the planet; distance to placed and planet water; and seeded lattice noise to break patches up. It gets a class back: swamp, wet meadow, meadow, scree, bare rock, and so on. The answer depends only on the place, so a swamp spanning a border is one swamp.

Used for: swamps and wet ground, meadows, bare rock on ridges, scree below cliffs, treeline, plant habitat, seeps where a creek ends without reaching water.

### Way 2: placed on world cells

For features that need a plan: a creek that starts at a spring and keeps running downhill, a pond with one water level.

- **World cells** come from `WorldGrid::lattice(1024 m)`: on the main sheet, each cell is 2 by 2 chunks, so every chunk lies in exactly one cell. The caps lay their own cells at the nominal size from the cap's zero. A cell's plan is a function of the seed, the cell id and the planet data under it.
- **Built on demand, never at worldgen.** A cell's plan is built the first time a chunk needs it, held in an in-memory cache while chunks near it are loaded, and evicted after. Rebuilding an evicted cell gives the same plan bit for bit.
- **Plans are built in stages, each reading only earlier stages.** A stage never reads the same stage of another cell, so building a cell never pulls in a chain of others:
  1. **Candidate areas.** Ponds (position, outline, water level), springs and large swamp patches, from the seed, the cell id and the planet data under the cell. Reads no other cell. An area's radius is at most half a cell, so two candidates can overlap only if their cells touch.
  2. **Resolved areas.** A candidate is kept unless it overlaps a candidate with priority over it (lower water level first, then the lower cell id) anywhere in its own cell or the eight around it. Dropped candidates still count when judging others, so the result is a local rule with no chains.
  3. **Crossings.** The creek crossings on each shared edge, from the edge (endpoints, seed, planet surface along it) and the resolved areas of the six cells that border it, the only ones whose areas can reach it. Both cells beside the edge read the same inputs and list the same crossings. Crossings avoid areas, and their positions are jittered so creeks do not lock to the cell grid. Every cell's lowest edge by the planet surface carries an outbound crossing whenever the cell has a spring or an inbound crossing. Flow crosses from the higher side by the planet surface; a crossing's bed level is the planet surface there less a depth from its size; size comes from planet data (precipitation, the hex's flow accumulation) and grows along the route, never from summing upstream cells.
  4. **Routes.** The cell links its springs and inbound crossings to its outbound crossings, ponds and the nearest planet river, strictly downhill on the planet surface, steered by the low octaves of the erosion texture so creeks follow the land's grain instead of running parallel. It reads its own crossings and the resolved areas of its own cell and the eight around it, so a creek meeting a neighbour's pond ends in it or goes around it, never through it. On flat ground (equal planet-surface heights, around lakes and on plains) a creek that finds no lower exit ends in a seep, a Way 1 wet patch at its end.
- **Bed levels are monotone by construction:** routes run strictly downhill on the planet surface, crossings take their bed from it, and the bed between two points of a route interpolates between them. Carving (layers 6 to 8) then makes the ground agree.

**Features cross cell edges.** Lines (creeks) cross at shared-edge crossings and run through any number of cells. Areas are anchored in one cell and may extend into its neighbours; reading a point checks the resolved areas of its own cell and the eight around it. A feature too large for a cell belongs to the planet: a lake too large for a world cell is a planet lake.

**Window per chunk:** routes for the chunk's cell and the ring around it (3 by 3), which read resolved areas over 5 by 5 cells, which read candidates over 7 by 7. Candidates are a handful of seeded positions and sizes per cell, so the outer ring is cheap; every stage is cached per cell and mostly shared with neighbouring chunks, and the work per chunk is fixed.

Used for: creeks, ponds, springs, large swamps, karst sinkholes, rock outcrops, boulder fields, landslide scars.

`PondNetwork2D` (ponds on a 380 m lattice) and `RiverNetwork2D`'s feeders were early placeholders. Both are deleted in the step that lands world cells.

### Climate and planet

Climate and the planet set what a cell holds, not its size: many creeks and ponds on wet slopes, few on dry ones. A planet with no liquid surface water places dry washes and playas in place of creeks and ponds, on the same stages. Gravity scales relief amplitude and scree. Deserts with dunes take wind-aligned ripples from the planet's wind direction in place of gullies.

### What is given up

True simulation inside a region: rain pooling by filling hollows, flow accumulation over the height map, running erosion. Those are faked with planet data, plans, carving and the erosion texture. In exchange the height map and every feature on it are a readout of the world: any chunk can be discarded and rebuilt identically, and no border is ever stitched.

## Where it lives

- **`worldgen`:** the ridge stage and `ridgeEdges`; the globe layers as pure functions of latitude and longitude in `worldgen/sampling`, beside `PlanetSampler` and `RiverNetwork2D` (planet surface, ridge curves and crest heights, river levels).
- **`world`:** the height function that composes all layers at a world point, the world cell planner and its cache (both need `WorldGrid` and the globe layers), the per-chunk grid, and the dev overlay's data.
- **`world-view`:** drawing the overlay.

`world` already depends on `worldgen`; no new dependency direction.

## Storage

- A per-chunk height grid replaces `TileData::elevation`, which is deleted: tiles carry no height. Heights are float metres relative to sea level, signed, so the 655 m clamp and the clamp at 0 both go.
- Grid spacing: 2 m (257 by 257 samples, about 260 KB as float, less than the `uint16` field it replaces) for the planet surface and free relief. Whether creek channels a few metres wide need 1 m, or are evaluated per tile from the function, is decided in the world-cells step.
- The grid covers the chunk's square plus one sample on every side, so slope and curvature at the border need no second path. Apron reads beyond that call the height function directly (Rule 5).
- The grid exists while its chunk generates and is dropped after. It is a cache of a world function, rebuilt identically whenever a chunk generates again, and never saved.

## What step 1 replaces

All of these move to the height function or are deleted in the same change:

- `ChunkSampleResult::cornerElevations` and `neighborhoodCornerElevations`.
- `ChunkNeighborhood::tileElevation` and its callers in `Chunk.cpp` and `ApronField.cpp`.
- `Chunk::computeTileFrom`'s centimetre clamp, and `TileData::elevation` (update `TileData`'s size comment).
- `IWorldSampler::sampleElevation` and its implementations in the mock, synthetic and generated samplers. The mock and synthetic samplers take a test height function (flat, or an analytic slope) in its place.
- Test fakes that override `sampleElevation` (nav, nav input, creek and lake-shore fixtures, terrain polygon tests) and tests that read `TileData::elevation` or pin the 500 m blend (`PlanetSampler.test.cpp`).
- `PlanetSampler::PositionSample::elevationMeters`, and the water clamp in `resolveTile`.
- The mention of `TileData::elevation` in [terrain-polygons-architecture.md](./organic-terrain/terrain-polygons-architecture.md).

## Dev view

A dev overlay toggle shows the height map as hillshade (one light direction) with contour lines at a chosen interval, optionally a raw grayscale stretched to the visible range, and per-point classes as a colour wash. Raw grayscale alone looks flat because local relief in a 512 m chunk is often a few metres. The overlay is for development only; it evaluates the same height function generation uses. A second toggle draws world cell edges, crossings and plan areas.

## Build order

Ordered by dependency and by what each step lets the dev view check. Each step is checked in the dev view and by its tests before the next starts.

1. **Planet surface, water levels, shores, the grid, the dev view.** Layer 1 with correct water levels, the shore layer, the grid replacing `TileData::elevation` and everything in "What step 1 replaces", and the overlay. Shore slope shading reads the new heights.
2. **Rock and erosion texture** (layers 3 and 4; folds in [sub-tile-relief.md](./sub-tile-relief.md)), with strength scaled by relief so plains stay flat.
3. **Rivers and ridges:** river levels and valleys (layer 5) and the planet ridge network (the stage, `ridgeEdges`, the PlanetIO bump, crests in layer 2).
4. **Per-point classes** (Way 1): swamps, meadows, bare rock, scree, treeline, plant habitat.
5. **World cells** (Way 2) on `WorldGrid`: the cache, the four stages, creeks and ponds carved (layers 6 to 8). `PondNetwork2D` and the river feeders are deleted.
6. **Generation consumers:** flora placement by slope, aspect, curvature and wetness; frost hollows and sun-facing slopes in what grows where; river meander strength from the river's steepness; the soil and groundwater values those specs write at generation. Shore slope shading keeps reading heights at generation.

Steps 1 to 4 work on the current coordinates through latitude and longitude. Step 5 needs `WorldGrid` (coordinate migration step 13).

## Verification

- **Seams:** for random border positions, both chunks' heights and classes are bit-identical (unit test over the shared border and apron).
- **Continuity:** no step anywhere on the planet surface across triangle edges, rhombus seams and the 12 pentagons, including points on edges and vertices.
- **Water:** land beside a lake or the sea is never below its water level within the shore band; a mountain lake's surface reads at its spill level.
- **Rivers:** the level never rises downstream, through meanders and across chunk borders.
- **Ridges:** every edge is written once, by its lower TileId; no ridge lift inside any river corridor; a stored planet round-trips through PlanetIO.
- **Cell plans:** a cell built twice (after eviction, and with neighbouring chunks loaded in a different order) is identical; both cells on an edge list the same crossings.
- **Invariant sweep:** a test builds thousands of random cells across climates and planets and checks every rule directly: beds never rise downstream, every creek ends in water or a seep, no channel cuts a pond rim except at its outlet, no point is claimed by two areas, both sides of each edge list the same crossings, every cell with water has an outbound crossing. A failure names the cell and the rule. The same checks run in the dev view over loaded cells.
- **Wrap:** with a small test sheet, heights, classes and cell plans are identical across the seam meridian.
- **No regression:** the river and lake scenarios in `docs/testing/scenarios/` still pass; the Quick Start landing's river still draws as water.

## Performance

Memory is small: a grid lives only while its chunk generates, about 260 KB per chunk in flight. CPU is the risk: about 66,000 samples per chunk, each with distance queries to ridge, river and creek lines and several erosion texture octaves. Each chunk gathers its nearby lines once and passes them to the height function (Rule 5). Measured under the repo's timed-perf rules: milliseconds per layer per chunk, cold start at a landing (the first chunks plus their 7 by 7 cell candidates), the cell cache hit rate while panning, worker queue latency, and the cost per erosion texture octave.

## Out of scope

- Showing height to the player in any form, and any gameplay rule that reads height or slope. Height exists only to generate the world.
- Caves, overhangs, cliffs as geometry.
- Glacial landforms (U-shaped valleys, moraines from `GlacierStage`'s ice), volcanic cones and lava fields, permafrost patterning: follow-ups that read existing planet data.
- How features meet across a join line (with the caps, coordinate migration step 19).

## Open questions

- Grid spacing for creek channels: 1 m grid or per-tile evaluation (world-cells step).
- Final world cell size, from the dev view (1024 m to start).
- The minimum basin size that earns a spur, and whether derived crest heights hold up or a stored per-edge crest height is needed.
