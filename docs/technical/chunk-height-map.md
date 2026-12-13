# Chunk Height Map

**Status:** Draft (planned, not implemented)
**Created:** 2026-12-13
**Epic:** Chunk height map (see Specboard)
**Related:** [3d-to-2d-sampling.md](./3d-to-2d-sampling.md) (Elevation Sampling), [sub-tile-relief.md](./sub-tile-relief.md) (layers 2 and 4 here), [terrain-polygons-architecture.md](./organic-terrain/terrain-polygons-architecture.md) (D4 seams, D14 determinism), [soil.md](../design/game-systems/world/soil.md), [groundwater.md](../design/game-systems/world/groundwater.md), [worldgen-geology-deposits.md](./worldgen-geology-deposits.md)

## Problem

A chunk knows its ground height only from four corner samples, bilinear between them, and those samples come from a planet that is a staircase:

- `PlanetSampler::sampleAt` returns the containing hex's one elevation everywhere in the hex, blending linearly toward the second-nearest hex only within `kBlendDistanceMeters` (500 m) of the hex edge.
- A hex at the Quick Start resolution (n=2048) is about 3.7 km across and a chunk is 512 m, so one hex spans about seven chunks. Most chunks sit inside one hex's flat middle and are dead level; the rest carry a straight ramp that follows the hex outline, not the land.
- Tile elevation is stored as `uint16_t` centimetres (`TileData::elevation`), so it clamps at 655.35 m and at 0.
- Almost nothing reads it: the shoreline slope shading in `TerrainPolygonBuilder` is the only consumer, and its own comment calls it a heuristic because the elevation "carries almost no relief".

Soil, groundwater, wild plant placement and river behaviour all need slope, drainage and height above water ([soil.md](../design/game-systems/world/soil.md), [groundwater.md](../design/game-systems/world/groundwater.md)), and none of it exists.

## Goal

Every chunk has a real height map: continuous across chunk borders, following the planet's actual slope, with detail that reads as geology. Every terrain feature (creeks, ponds, swamps, meadows, bare rock) is decided by the world and read by the chunk, so all of them cross chunk borders. Water, soil, flora and movement read the result.

## The rule that keeps borders seamless

**A chunk decides nothing.** It reads its square of a world that is fixed by the seed: the height map and every feature on it. Every layer of the height map is a **function of a point**: given a world position and the seed, it returns a height, and it never depends on which chunk asks or how much area was computed. Two chunks evaluating the same position get the same bits, so ridges, valleys and slopes run across borders with no stitching, the same way terrain polygons do (D4, D14).

Anything that depends on a **region** (water flow over the height map, simulated erosion) gives different answers for different regions, even though it is deterministic. Nothing here is computed that way. Features that need a plan are planned on world-fixed cells instead (see World features), which are as seamless as a point function because every chunk reads the same cell's plan.

## Layers

The height at a point is the sum of:

1. **Planet surface:** the smooth interpolation of the planet's hex heights (below).
2. **Structure:** crests along the planet ridge network (below), plus rock bands. Hardness from noise first, from the planet's rock type once [geology](./worldgen-geology-deposits.md) lands. Hard rock stands up, soft rock wears down.
3. **River valleys:** a valley cut along each `RiverNetwork2D` channel, with the river's surface level non-increasing downstream. Rivers stay the planet's; the ground is shaped to hold them.
4. **Erosion texture:** a filter that lays gullies and spurs along the downhill direction ([sub-tile-relief.md](./sub-tile-relief.md)), strength from the planet's precipitation and erosion.

5. **Placed features:** creek channels and pond basins carved to fit the world cell plans (see World features).

Derived from the result: slope and curvature (ridge against hollow) as local reads. Wetness is not upslope area over the height map, which would be a region computation; it comes from planet precipitation and groundwater inputs, curvature, slope and height above the nearest placed or planet water, all per point.

## Layer 1: planet surface by interpolating hex centres

### Change

Treat each hex's elevation as the height **at its centre point**, not across its whole area, and interpolate between centres. The slope everywhere comes from the differences between neighbouring hexes, which the planet already stores; no new planet data and no PlanetIO change.

### Method

The hex centres form a triangulation of the sphere: every three mutually adjacent tiles bound one triangle (the dual of the hex grid; at the 12 pentagon tiles, five triangles meet instead of six). For a point P:

1. `locateHex` gives the nearest tile T.
2. Order T's neighbours by angle around T in its tangent plane. `SphereGrid::neighbors` returns them in a fixed lattice offset order that is not a ring (and `WorldData::downhill` indexes that order, so it must not change); the angular order is computed here, not stored.
3. Find the consecutive pair (A, B) in that ring such that P lies in the spherical triangle T, A, B (P is on the inner side of each of the triangle's three great-circle edges).
4. Barycentric weights of P in T, A, B: project P onto the triangle's plane along the ray from the planet centre and take planar barycentric coordinates there. Height = weighted sum of the three tiles' elevations.

A point on a shared triangle edge gets weights only from that edge's two endpoints, whichever triangle claims it, so the surface is continuous everywhere, including across rhombus seams and around pentagons. Ties (P exactly on an edge or a vertex) break by smallest TileId so the choice is deterministic.

### Water

Water tiles contribute their surface level, as `PlanetSampler::resolveTile` does today: ocean at 0 relative to sea level, and a lake at its surface, so land interpolated toward a water tile never falls below the water beside it. Ocean, lake and coast flags are not interpolated; water extents stay with the terrain polygons. River valleys (Layer 3) are what take river ground below its banks.

### Creases

Linear interpolation is continuous in height but not in slope: the slope changes at triangle edges, a faint straight crease about one hex apart. At 3.7 km spacing a chunk rarely holds more than one or two, and Layers 2 to 4 cover them. If a hillshade still shows them, the upgrade is a curved patch per triangle (Clough-Tocher, using a per-vertex gradient estimated from each tile's neighbours), which is continuous in slope and still a function of a point. It is not in the first build.

### Biome sampling

Unchanged. Biome weights keep the existing Voronoi-edge blend in `PlanetSampler::sampleAt`; this changes elevation only. `PlanetSampler::elevationAt` becomes the interpolation, and the 500 m elevation blend is deleted (one path).

### Cost

Per point: one `locateHex`, one neighbour fetch, a ring sort of six, and a barycentric solve. A chunk's height map needs many points, so the chunk collects the handful of planet triangles overlapping its extended region once, and evaluates each grid point as a plane equation of its triangle. A grid point and its neighbour chunk's apron point still compute the same triangle and the same weights, so the shortcut keeps the pure-function rule.

## Planet ridge network

The planet stores one mean elevation per hex (about 3.7 km across), so it cannot hold a ridge: a crest a few hundred metres wide is averaged with its flanks, interpolation can make nothing sharper than a hump two hex spacings wide, a ridge oblique to the hex rows becomes a chain of lumps, and the closest ridge-valley spacing it can show is about 7 km. Worldgen stores no ridge or divide data. The arm running off a large mountain is not a high point but a high line, and it needs a representation of its own.

### What a ridge is here

Ridges are the ground left standing between valleys: a spur is the divide between two neighbouring drainage basins, a main crest the divide between large ones, a peak where several divides meet, a pass the low point along a divide. The planet's drainage (`WorldData::downhill`, `flowAccum`) already implies all of them. The ridge network makes them explicit, as the mirror image of the river network.

### Generation (worldgen)

A new stage after Erosion (which sets the final drainage):

1. Label every land hex by the basin it drains to at several levels of the drainage tree (by Strahler order or by flow accumulation thresholds).
2. An edge between two hexes in different basins is a divide. Its rank is the highest level at which the two hexes' basins differ: main crest, ridge or spur. Basins below a minimum size produce no divide, which sets how fine the spurs go; the threshold is a stage parameter, tuned in the dev view, and does not change the stored format.
3. Ice-covered and water hexes produce no divides.

### Storage

One new `WorldData` field, `ridgeEdges` (u8 per tile): each tile owns three of its six edges (a fixed half of the neighbour directions, so each edge has exactly one owner), with a 2-bit rank per owned edge (none, spur, ridge, main crest). At n=2048 this is 42 MB, about 3% of the planet file, and does not grow with the number of ridges. PlanetIO format version bumps.

Not stored, derived at use:

- **Crest height** along a divide edge: the higher of its two hexes plus a lift scaled by rank and local relief (orogeny intensity once [sub-tile-relief.md](./sub-tile-relief.md) stores it, elevation range across the neighbours until then). A stored per-edge crest height (about 250 MB more) is the fallback if derived crests look wrong.
- **Peaks and passes:** junctions of divide edges and minima along them.
- **Curves:** the zigzag of hex edges is smoothed into ridge lines at load, the way `RiverNetwork2D` turns hex centres into channels.

### In the height map

Layer 2 raises a crest profile along each ridge line: height falls off with distance from the line, width and lift by rank (broad and high on a main crest, narrow on a spur). It is a function of a point (distance to the nearest ridge lines near that point), so ridges cross chunk borders like everything else.

The three scales of a mountain then nest, all following the same downhill directions:

| Scale | Valleys | Ridges |
|-------|---------|--------|
| Planet (km) | rivers | ridge network: main crests, spurs, peaks, passes |
| World cells (about 1 km) | creeks | small spurs standing between creeks |
| Per point (about 100 m) | erosion filter gullies | erosion filter ribs |

[sub-tile-relief.md](./sub-tile-relief.md)'s strike-aligned ridges become texture laid along this network instead of free-standing noise.

## World features

Swamps, meadows, ponds, creeks, springs, bare rock, boulder fields: every terrain feature comes from the world, never from the chunk. A chunk is a window that reads its square of the answer; it decides nothing. Each feature is made one of two ways, and both cross chunk borders with nothing stitched.

### Way 1: per point

For features that are a property of the ground at a spot. Each point reads the height map's slope and curvature, the planet's precipitation, temperature and soil inputs, and distance to placed water (Way 2 and planet rivers), plus seeded noise to break patches up, and gets a class back: swamp, wet meadow, meadow, scree, bare rock, and so on. The answer depends only on the position, so a swamp spanning a border is one swamp.

Used for: swamps and wet ground, meadows, bare rock on ridges, scree below cliffs, treeline, plant habitat.

### Way 2: placed on world cells

For features that need a plan: a creek that starts at a spring and keeps running downhill, a pond with one water level.

- **World cells** are a fixed grid over the planet surface, independent of chunk borders, with a size per feature tier (below). A cell is identified by its position; its plan is a function of the seed, the cell id and the planet data under it.
- **Built on demand, never at worldgen.** The world is far too large to plan up front, and nothing needs it to be. A cell's plan is built the first time a chunk overlapping it generates, held in an in-memory cache while chunks near it are loaded, and evicted after. Rebuilding an evicted cell gives the same plan bit for bit.
- **Plans are built in stages, each reading only earlier stages, one ring out.** A cell must not read its own stage of another cell, or building one cell pulls in its neighbours, and theirs, without end. Reading an earlier stage of the cells around it is allowed, and is how neighbouring plans coordinate explicitly instead of hoping to agree:
  1. **Candidate areas.** Ponds (position, outline, water level), springs and large swamp patches, from the seed, the cell id and the planet data under the cell. Reads no other cell. An area may extend past its cell edge, up to a radius no larger than the cell.
  2. **Resolved areas.** Each cell keeps or drops its candidates by reading stage 1 of its own cell and the eight around it: where two candidates overlap, the one with the lower water level stays (ties by cell id), and the other is dropped. Every cell applying the rule to the same candidates reaches the same result, so no point is claimed twice.
  3. **Crossings.** The creek crossings on each shared edge, from the edge (endpoints, seed, planet surface along it) and stage 2 of the two cells beside it. Both cells read the same inputs, so they list the same crossings. Crossings avoid resolved areas. Flow direction comes from the planet surface (Layer 1); creek size from planet data (precipitation, the hex's flow accumulation), never from summing upstream cells.
  4. **Routes.** The cell links its springs and inbound crossings to its outbound crossings, ponds and the nearest planet river, always downhill, reading its own edge crossings and stage 2 of its own cell and the eight around it. A creek that meets a neighbour's pond spilling into the cell ends in it or routes around it; it never runs through it.
- **Ground carved to fit.** Placed features are carved into the height map as a layer (creek channels with non-increasing bed level downstream, pond basins below their water level), the same way river valleys are cut for planet rivers. The carve is a function of a point that reads the plans of the cells near that point, so it is seam-free like everything else.

**Features cross cell edges.** A cell plans a feature; the feature is not confined to it.

- **Lines** (creeks, seep lines) cross at the shared-edge crossings above. Each cell plans its own stretch and the stretches meet, so a creek runs through any number of cells.
- **Areas** (ponds, small lakes, large swamp patches) are anchored in one cell and may extend past its edges, up to a radius no larger than the cell. Reading a point checks the resolved (stage 2) areas of its own cell and the eight around it, the only cells whose areas can reach it, and stage 2 guarantees no point is claimed twice.
- **Larger than a cell:** the feature belongs to the tier above. A lake too large for a large cell is a planet lake.

A chunk reads routes (stage 4) for its own large cell and the ring around it, a 3 by 3 block. Those read resolved areas over 5 by 5 cells, which read candidates over 7 by 7. Candidates are a handful of seeded positions and sizes per cell, so the wide outer ring is cheap; every stage is cached per cell and mostly shared with neighbouring chunks. Each stage reaches one ring further than the next, never more, so the work per chunk is fixed.

Used for: creeks, ponds, springs, seeps, large swamps, rock outcrops, boulder fields, landslide scars.

### Tiers

| Tier | Size | Features |
|------|------|----------|
| Planet | hexes, about 3.7 km at n=2048 | rivers, lakes, mountain belts, climate (exists) |
| Large cells | 1024 m (2 by 2 chunks) | creek networks, ponds, springs, large swamps |
| Small cells | 64 m, only if needed | boulder fields, outcrops, landslide scars (per-point patches and scatter placement first) |
| Per point | any | swamps, meadows, bare rock, wet ground, plant habitat |

A feature larger than its tier's cell moves up a tier. The chunk is not a tier.

Starting sizes, tuned in the dev view:

- **Large cells, 1024 m,** a square grid in world metres with edges on chunk borders. Every chunk then lies inside exactly one cell and reads nine plans (its cell and the ring around it), mostly shared with its neighbours through the cache. About a dozen cells fit in a 3.7 km planet hex, so creeks fill the ground between planet rivers. Humid hilly land carries roughly 1 to 3 km of channel per square kilometre, so a cell holds one to three creek stretches, room for a fork; area features up to a few hundred metres across fit within the size limit.
- **Small cells** are not built until a feature needs a plan at that scale; per-point patches and the existing scatter placement come first.
- **Size is fixed** across planets and climates. Climate sets what a cell holds (many creeks and ponds on wet slopes, none in a desert), not its size.

### What is given up

True simulation inside a region: rain pooling by filling hollows, flow accumulation over the height map, running erosion. Those are faked with plans plus carving and the erosion filter. In exchange the height map and every feature on it are a readout of the world: any chunk can be discarded and rebuilt identically, and no border is ever stitched.

## Storage

- A per-chunk height map grid replaces `TileData::elevation` (deleted, one path). Heights are float metres relative to sea level, signed, so the 655 m clamp and the clamp at 0 both go.
- Grid spacing: 2 m (257 by 257 samples per chunk, about 260 KB as float), read bilinearly per tile. 1 m (513 by 513, about 1 MB) only if river valleys or creek channels need it; the build of Layer 1 measures both.
- The grid covers the chunk's own square; apron reads evaluate the same functions directly.
- The grid is a cache of a world function, not a source of truth: it can be dropped and rebuilt identically at any time, and is never saved with the game.

## Dev view

A dev overlay toggle shows the height map as hillshade (one light direction) with contour lines at a chosen interval, and optionally a raw grayscale stretched to the visible range. Raw grayscale alone looks flat because local relief inside a 512 m chunk is often a few metres. The overlay reads the same grid the game reads, so it shows what consumers see.

## Build order

1. **Planet surface, height map grid, storage, dev view.** Layer 1, the grid replacing `TileData::elevation`, the overlay. Shoreline slope shading reads the new heights.
2. **Rivers and ridges:** river valleys (Layer 3) and the planet ridge network: the worldgen stage, the `ridgeEdges` field and its PlanetIO bump, and crests in Layer 2. Valleys and crests together give mountains their shape at planet scale.
3. **Rock and erosion texture** (the rest of Layers 2 and 4; folds in [sub-tile-relief.md](./sub-tile-relief.md)).
4. **World features:** world cells built on demand with their cache, creeks and ponds planned and carved (Layer 5), then per-point classes for swamps, meadows and bare rock.
5. **Derived maps and consumers:** slope, wetness, curvature into soil, groundwater, plant placement, walking cost, river meander strength.

Each step is checked in the dev view before the next starts.

## Verification

- Seams: for random border positions, both chunks' heights and feature classes are bit-identical (unit test over the shared border and apron).
- Cell plans: a cell built twice (after eviction, and in a different load order of neighbouring chunks) produces an identical plan; both cells on a shared edge produce the same crossings; every placed creek's bed is non-increasing downstream across cell and chunk borders.
- Invariant sweep: a test builds thousands of random cells across climates and checks every rule directly (beds never rise downstream, every creek ends in water, no channel crosses a pond rim, no point is claimed by two ponds, both sides of each edge list the same crossings, a cell rebuilt in a different order matches bit for bit). A failure names the cell and the rule. The same checks run in the dev view over loaded cells.
- Continuity: no step anywhere on the planet surface across triangle edges, rhombus seams and the 12 pentagons (unit test sampling across each).
- No regression to rivers and shores: the river and lake scenarios in `docs/testing/scenarios/` still pass; the Quick Start landing's river still draws as water.
- Perf: chunk generation timed under the repo's timed-perf rules; the height map's share of chunk generation is reported in the PR.

## Out of scope

- Rendering relief in the game view (shading, cliffs). This spec builds the data and the dev view; how the game draws relief is its own decision.
- Caves, overhangs, cliffs as geometry.

## Open questions

- Grid spacing, 2 m or 1 m (measured in step 1).
- Final cell sizes, from the dev view (1024 m large cells to start).
- The minimum basin size that earns a spur, and whether derived crest heights hold up or a stored per-edge crest height is needed.
- Whether a hillshade of Layer 1 alone shows triangle creases clearly enough to need the curved patch before Layers 2 to 4 land.
