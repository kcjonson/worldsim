# Chunk Height Map

**Status:** Draft (planned, not implemented)
**Created:** 2026-12-13
**Epic:** Chunk height map (see Specboard)
**Related:** [Terrain Relief](../design/game-systems/world/terrain-relief.md) (undecided: what the player sees), [world-coordinates.md](./world-coordinates.md) (sheets, world points, lattices; PR #645), [3d-to-2d-sampling.md](./3d-to-2d-sampling.md) (Elevation Sampling), [sub-tile-relief.md](./sub-tile-relief.md) (rock and erosion texture here), [terrain-polygons-architecture.md](./organic-terrain/terrain-polygons-architecture.md) (D4 seams, D14 determinism), [soil.md](../design/game-systems/world/soil.md), [groundwater.md](../design/game-systems/world/groundwater.md), [worldgen-geology-deposits.md](./worldgen-geology-deposits.md)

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

**Height is for generation, not gameplay.** It decides where rivers, creeks, ponds, marshes, plants and other features go and how they look. Every tile keeps its height for the life of its chunk, and the dev view can show it as a height map. The player never sees height or slope, and no gameplay system reads them: no walking cost, no building on slopes, no relief shading. What the player sees is the features height produced.

## Rules

1. **A chunk decides nothing.** It reads its square of a world fixed by the planet and the seed: the height map and every feature on it.
2. **Every layer is a function of a point,** or reads world-fixed cell plans built in bounded stages (World features). Two chunks evaluating the same place get the same bits, so nothing is ever stitched at a border, the same way terrain polygons work (D4, D14).
3. **Nothing is simulated over a region.** Water flow over the height map, filling hollows and running erosion all depend on the region computed, so none of them are used. They are faked with planet data, plans and carving.
4. **Places are world points on the planet's sheets** ([world-coordinates.md](./world-coordinates.md)). Nothing here is laid out from the landing.
5. **One evaluation route.** A tile, an apron read and a test call the same function with the same arithmetic. A per-chunk gather of nearby triangles, rivers, ridges and cells is allowed only as a lookup accelerator feeding that function, never as a second formula.
6. **Not gameplay.** Generation reads height, slope, curvature and wetness; tiles store height for the dev view; no gameplay system reads any of them. Gameplay reads what height produced (Relief the player sees), never height itself, unless levels are chosen.
7. **Planet data defines terrain; nothing here defines water extent.** Terrain polygons stay the authority for where water is; each water body's level is the authority for its height; the height map is made to agree with both (Shores).

## Coordinates and scale

This spec builds on [world-coordinates.md](./world-coordinates.md), which replaces the landing-centred projection with planet-fixed sheets: a main sheet between 60 degrees south and north that wraps east to west, and a cap over each pole. What that means here:

- **Globe layers take latitude and longitude.** The planet surface, ridge courses, river courses and lake levels are functions of a place on the globe, read through the sheet's latitude and longitude. They do not depend on the coordinate migration and can be built before it.
- **Two kinds of length.** Planet features appear on the sheet at the local scale (0.71 at the equator to 1.41 at the join lines, at Earth radius): where a ridge or river runs and how large a basin is. Everything made at game scale is in sheet metres and the same everywhere: crest profile widths, valley and channel cross-sections, pond sizes, erosion texture wavelengths, the world cell size. A length is compared in the space it was measured in.
- **Slope.** The main sheet is conformal, so downhill directions are true everywhere. The magnitude of planet-scale slope on the sheet is the globe slope divided by the local scale: up to 1.41 times steeper at the equator, 0.71 times near the join lines. Game-scale layers are unaffected. A consumer that needs true regional slope (climate-like uses) multiplies by the local scale.
- **Lattices come from `WorldGrid::lattice`.** Every repeating grid here (noise, world cells) is worked in 64-bit integer cell plus fraction from the chunk, never as a float measured from a sheet's zero, and has a whole number of cells around the main sheet. The main sheet's chunk count is a multiple of 256, so 1024 m world cells divide its width exactly and wrap with no remainder.
- **Seeds and cell ids** hash the sheet, the wrapped column and the row with the world seed, in 64 bits.
- **Join lines.** No plan or carve spans a join line. Each sheet generates its own cells in its margin past the line, as it does for all ground. How features meet across a join is designed with the caps (coordinate migration step 19).
- **When.** The 2 m node lattice, noise lattices and cells are built on `WorldGrid`'s generation calls (coordinate migration step 13). Until step 17 they answer from the landing-laid sheet; at step 17 they change with the rest of the world.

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

### Evaluation and storage

The height function evaluates in two parts, the same way everywhere:

- **Free relief** (layers 1 to 4) is smooth at tile scale. It is sampled at the nodes of a 2 m lattice fixed to the world (`WorldGrid::lattice(2 m)`, which divides the chunk, so every chunk's nodes are shared with its neighbours) and read bilinearly between them. A chunk evaluates the nodes over its square and one node beyond on every side; an apron read evaluates the same nodes, so it gets the same bits.
- **Carving** (layers 5 to 9) is evaluated exactly at the point, so a creek channel a few metres wide stays sharp.

Each tile stores its height. `TileData::elevation` (`uint16_t` centimetres, clamped at 0 and 655.35 m) becomes `heightDecimeters`, an `int16_t` offset from a per-chunk `baseHeightMeters` (float, set from the chunk's planet surface at its centre). That covers plus or minus 3.2 km of relief within one chunk at 10 cm steps, keeps `TileData` at 8 bytes, and allows heights below sea level. Generation itself reads the full-precision function, not the stored value. A chunk whose relief would leave the offset range clamps and logs it, as a check that the layers stay sane.

The 2 m node grid is working data while the chunk generates (about 260 KB) and is dropped after. Tile heights live as long as the chunk and are never saved; a chunk generated again gets the same heights.

## What step 1 replaces

All of these move to the height function or are deleted in the same change:

- `ChunkSampleResult::cornerElevations` and `neighborhoodCornerElevations`.
- `ChunkNeighborhood::tileElevation` and its callers in `Chunk.cpp` and `ApronField.cpp`.
- `Chunk::computeTileFrom`'s centimetre clamp, and `TileData::elevation`, replaced by `heightDecimeters` with the chunk's `baseHeightMeters`.
- `IWorldSampler::sampleElevation` and its implementations in the mock, synthetic and generated samplers. The mock and synthetic samplers take a test height function (flat, or an analytic slope) in its place.
- Test fakes that override `sampleElevation` (nav, nav input, creek and lake-shore fixtures, terrain polygon tests) and tests that read `TileData::elevation` or pin the 500 m blend (`PlanetSampler.test.cpp`).
- `PlanetSampler::PositionSample::elevationMeters`, and the water clamp in `resolveTile`.
- The mention of `TileData::elevation` in [terrain-polygons-architecture.md](./organic-terrain/terrain-polygons-architecture.md).

## Relief the player sees

Height itself is never shown. What the player sees is relief made from it, and which form that takes is a gameplay decision not made yet, recorded as undecided in [Terrain Relief](../design/game-systems/world/terrain-relief.md). It is made after looking at real terrain in the dev view's previews (Dev view). The forms below all come from the same height map, can be mixed by terrain (masses for large mountains, cliff lines on hilly ground, nothing on plains), and are each a function of a point, so they cross chunk borders with nothing stitched. No region test (such as filling a pocket enclosed by rock) is used.

### Hillside masses

Impassable rock drawn as solid, as in colony sims with mountains. Boolean: a place is ground or hillside. Candidate measures:

- **Height above drainage:** how far a place sits above the river, creek or dry wash it drains to. Solid massifs cut by open valleys, plains open. Needs world cells' drainage lines for full coverage; planet rivers and coasts alone until then.
- **Slope:** steep ground, smoothed over a few metres.
- **Height above the planet surface (layer 1):** crests and rock bands standing above the regional surface.
- **Combinations,** such as a high threshold of height above drainage, or a lower one where the ground is also steep.

### Cliff lines

Thin impassable lines, as in RTS games with ridgelines: ground on both sides is ordinary ground, and depth reads from the art (a lit top edge, a shaded face on the downhill side). A cliff line is a contour of the height field at a fixed interval, kept only where the ground across it is steep. Where it is gentle the line breaks, and the break is a natural ramp; a long steep slope becomes stacked terraces. Contours are traced on the world-fixed 2 m node lattice, so a line continues across a chunk border at the same nodes. The height field gives which side is high, for drawing the face. For nav a cliff line is an obstacle polyline, like a wall; drawing its face may share the walls-with-height drawing (draw order, full-height view).

### Levels

Every place is on a level: its height snapped to the cliff interval. Cliffs are where the level changes steeply, ramps where it changes gently. Levels are free given stored tile heights. Only this form lets gameplay read height (as the level, for high-ground vision or combat); with masses or cliff lines alone, gameplay reads the obstacles and never height.

### Planned in the data now

- **Tiles:** a `Surface::Hillside` value beside `Surface::Water`, for masses. Hillside grows no flora and takes no features.
- **Edges and lines:** mass edges are either the contour of a hillside field, built as a terrain polygon kind the way waterlines are (organic edges, tiles flagged by polygon coverage, one source for outline and tiles), or flagged per tile (stepped edges). Cliff lines are polylines held by their chunk in its own frame, as terrain rings are.
- **Nav:** masses and cliff lines are obstacles, the way water is.
- **Always open:** rivers, creeks, dry washes and a margin along them carry no mass or cliff, so drained valleys stay open and connected through the drainage network. Water stays water; rock or a cliff reaching the sea is a sea cliff.
- **Landing:** a landing on a mass or a cliff line moves to the nearest open ground.

## Dev view

A dev overlay toggle shows the tiles' stored heights as hillshade (one light direction) with contour lines at a chosen interval, optionally a raw grayscale stretched to the visible range, and per-point classes as a colour wash. Raw grayscale alone looks flat because local relief in a 512 m chunk is often a few metres. The overlay is for development only and reads the tiles' stored heights, so it shows exactly what generation produced. A second toggle draws world cell edges, crossings and plan areas.

Overlay modes, switched from the dev tools and the dev server:

- **Height:** hillshade with contours, or grayscale.
- **Slope:** colour by slope.
- **Height above drainage** and **height above the planet surface:** colour by each, from the drainage the world has so far.
- **Hillside preview:** tints every tile that a candidate rule would mark as hillside, with the rule and its thresholds adjustable live.
- **Cliff preview:** draws the cliff lines for an adjustable contour interval and steepness, with the high side marked, and optionally tints levels.

The previews let passable and impassable ground, and the look of each form, be judged on real terrain before anything is chosen. They are dev only, compute on demand from the generation functions, and change no tile.

## Build order

Ordered by dependency and by what each step lets the dev view check. Each step is checked in the dev view and by its tests before the next starts.

1. **Planet surface, water levels, shores, tile heights, the dev view.** Layer 1 with correct water levels, the shore layer, the 2 m node lattice, tile heights replacing `TileData::elevation` and everything in "What step 1 replaces", and the overlay with its height, slope, hillside and cliff preview modes. From here on, every step is looked at in the overlay, and the previews are tried against each new layer. Shore slope shading reads the new heights.
2. **Rock and erosion texture** (layers 3 and 4; folds in [sub-tile-relief.md](./sub-tile-relief.md)), with strength scaled by relief so plains stay flat.
3. **Rivers and ridges:** river levels and valleys (layer 5) and the planet ridge network (the stage, `ridgeEdges`, the PlanetIO bump, crests in layer 2).
4. **Per-point classes** (Way 1): swamps, meadows, bare rock, scree, treeline, plant habitat.
5. **World cells** (Way 2) on `WorldGrid`: the cache, the four stages, creeks and ponds carved (layers 6 to 8). `PondNetwork2D` and the river feeders are deleted.
6. **Relief the player sees:** the form (masses, cliff lines, levels, or a mix by terrain) and its rules chosen from the previews and written into this spec, then built: `Surface::Hillside` and its edges and/or cliff lines, nav obstacles, the always-open corridors and the landing move. Drawing them in the game view is designed with this step.
7. **Generation consumers:** flora placement by slope, aspect, curvature and wetness; frost hollows and sun-facing slopes in what grows where; river meander strength from the river's steepness; the soil and groundwater values those specs write at generation. Shore slope shading keeps reading heights at generation.

Steps 1 to 4 work on today's coordinates: their globe layers read latitude and longitude, and the 2 m lattice divides the chunk. They move onto `WorldGrid` with the rest of generation at coordinate migration step 13. Step 5 needs `WorldGrid`.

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

Memory is small: tile heights add nothing to `TileData`'s 8 bytes, and the 2 m node grid lives only while its chunk generates, about 260 KB per chunk in flight. CPU is the risk: about 66,000 free-relief nodes per chunk, each with distance queries to ridge lines and several erosion texture octaves, plus the carving layers at all 262,144 tiles, each with distance queries to river and creek lines and pond outlines. Each chunk gathers its nearby lines once and passes them to the height function (Rule 5). Measured under the repo's timed-perf rules: milliseconds per layer per chunk, cold start at a landing (the first chunks plus their 7 by 7 cell candidates), the cell cache hit rate while panning, worker queue latency, and the cost per erosion texture octave.

## Out of scope

- Showing height to the player directly, and any gameplay rule that reads height or slope other than through the relief forms above. Height exists to generate the world; the player sees what it produced.
- Caves, overhangs, cliffs as geometry.
- Glacial landforms (U-shaped valleys, moraines from `GlacierStage`'s ice), volcanic cones and lava fields, permafrost patterning: follow-ups that read existing planet data.
- How features meet across a join line (with the caps, coordinate migration step 19).

## Open questions

- Final world cell size, from the dev view (1024 m to start).
- The form of visible relief (masses, cliff lines, levels, or a mix by terrain), whether gameplay reads levels (high ground), the rules and thresholds, and organic or stepped mass edges, from the previews.
- The minimum basin size that earns a spur, and whether derived crest heights hold up or a stored per-edge crest height is needed.
