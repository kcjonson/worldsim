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

Every chunk has a real height map: continuous across chunk borders, following the planet's actual slope, with detail that reads as geology. Water, soil, flora and movement read it.

## The rule that keeps borders seamless

Every layer of the shared height map is a **function of a point**: given a world position and the seed, it returns a height, and it never depends on which chunk asks or how much area was computed. Two chunks evaluating the same position get the same bits, so ridges, valleys and slopes run across borders with no stitching, the same way terrain polygons do (D4, D14).

Anything that depends on a **region** (water flow, simulated erosion) gives different answers for different regions, even though it is deterministic. Those features stay inside one chunk (Layer 5) until a shared fixed region is designed for them.

## Layers

The height at a point is the sum of:

1. **Planet surface:** the smooth interpolation of the planet's hex heights (below).
2. **Structure:** ridges and rock bands. Hardness from noise first, from the planet's rock type once [geology](./worldgen-geology-deposits.md) lands. Hard rock stands up, soft rock wears down.
3. **River valleys:** a valley cut along each `RiverNetwork2D` channel, with the river's surface level non-increasing downstream. Rivers stay the planet's; the ground is shaped to hold them.
4. **Erosion texture:** a filter that lays gullies and spurs along the downhill direction ([sub-tile-relief.md](./sub-tile-relief.md)), strength from the planet's precipitation and erosion.

Then, per chunk:

5. **Local water:** each chunk finds where water gathers on its own height map: creeks from springs, ponds in closed hollows, swamps on wet flats, seeps. Every local feature ends inside the chunk, a margin short of the border, in a pond, swamp, seep or planet river. Any ground it lowers fades back to the shared height map inside the margin, so border heights stay shared.

Derived from the result: slope, a wetness index (upslope area against slope), and curvature (ridge against hollow), all local reads.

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

## Storage

- A per-chunk height map grid replaces `TileData::elevation` (deleted, one path). Heights are float metres relative to sea level, signed, so the 655 m clamp and the clamp at 0 both go.
- Grid spacing: 2 m (257 by 257 samples per chunk, about 260 KB as float), read bilinearly per tile. 1 m (513 by 513, about 1 MB) only if the river valleys or creeks need it; the build of Layer 1 measures both.
- The grid covers the chunk's own square; apron reads evaluate the same functions directly.

## Dev view

A dev overlay toggle shows the height map as hillshade (one light direction) with contour lines at a chosen interval, and optionally a raw grayscale stretched to the visible range. Raw grayscale alone looks flat because local relief inside a 512 m chunk is often a few metres. The overlay reads the same grid the game reads, so it shows what consumers see.

## Build order

1. **Planet surface, height map grid, storage, dev view.** Layer 1, the grid replacing `TileData::elevation`, the overlay. Shoreline slope shading reads the new heights.
2. **River valleys** (Layer 3).
3. **Structure and erosion texture** (Layers 2 and 4; folds in [sub-tile-relief.md](./sub-tile-relief.md)).
4. **Local water** (Layer 5): creeks, ponds, swamps, seeps, inside the chunk.
5. **Derived maps and consumers:** slope, wetness, curvature into soil, groundwater, plant placement, walking cost, river meander strength.

Each step is checked in the dev view before the next starts.

## Verification

- Seams: for random border positions, both chunks' heights are bit-identical (unit test over the shared border and apron).
- Continuity: no step anywhere on the planet surface across triangle edges, rhombus seams and the 12 pentagons (unit test sampling across each).
- No regression to rivers and shores: the river and lake scenarios in `docs/testing/scenarios/` still pass; the Quick Start landing's river still draws as water.
- Perf: chunk generation timed under the repo's timed-perf rules; the height map's share of chunk generation is reported in the PR.

## Out of scope

- Rendering relief in the game view (shading, cliffs). This spec builds the data and the dev view; how the game draws relief is its own decision.
- Caves, overhangs, cliffs as geometry.
- Water crossing chunk borders at creek scale (Layer 5 stays inside a chunk).

## Open questions

- Grid spacing, 2 m or 1 m (measured in step 1).
- Whether a hillshade of Layer 1 alone shows triangle creases clearly enough to need the curved patch before Layers 2 to 4 land.
