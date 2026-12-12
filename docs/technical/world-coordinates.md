# World coordinates

**Companions:** [Chunk Management System](./chunk-management-system.md), [3D to 2D Sampling](./3d-to-2d-sampling.md), [Landing Sites](./landing-sites.md), [Nav Mesh: One Mesh, Variable Resolution](./nav-mesh-variable-resolution.md), [Building & Construction Architecture](./building-construction-architecture.md), [Player Visibility](./player-visibility.md), [Terrain Polygons Architecture](./organic-terrain/terrain-polygons-architecture.md)

How a place in the 2D world is named, stored, and computed with, so that a colonist, a wall, or a fire on the far side of the planet behaves exactly as one at the landing does, and so that walking east long enough brings a colonist home from the west.

Terms: the **grid** is the planet's one sheet of 512 m chunks. A **world point** is a place on it: a chunk and an offset inside that chunk. An **offset** is the gap between two nearby points, in metres. A **frame** is a flat patch of the grid around one anchor chunk, where ordinary flat maths is valid. The **wrap** is the grid closing on itself east to west. The **polar limit** is the last row of chunks north and south.

---

## 1. Rules

1. Gameplay happens anywhere on the planet with no loss of precision. A world point resolves one micrometre everywhere, and the result of any computation depends on where things are relative to each other, never on where on the planet they are.
2. Any number of places are simulated at full detail at the same moment. Nothing in the coordinate system is tied to the camera or to one privileged place.
3. The ground is one continuous world. One grid of square 512 m chunks covers the planet between the polar limits.
4. The grid wraps east to west. A colonist who keeps walking east arrives back where they began, and paths, walls, and sight work across every meridian alike. No meridian is special.
5. The planet decides the ground. The grid is fixed to the planet's latitude and longitude, so a spot is the same chunk with the same trees and rocks whichever landing reaches it. The landing is a point on the grid like any other.
6. Wherever gameplay happens, the chunks under it are generated, loaded, and simulated (section 8).
7. The poles are off limits. The grid stops at 80 degrees north and south. Only the grid's neighbour rule and the frame know the world's shape, so a way over the pole or real polar caps can be added without touching the systems built on them.
8. There is no flat world coordinate. Nothing stores or passes a bare `x, y` measured from an origin. A stored place is a world point; a computation runs in a frame near its subject.
9. Points are exact and offsets are floats. Subtracting two points gives a float offset the short way round the planet; adding a float offset to a point gives a point. Everything a system does between those two steps (steering, distances, dot products, tolerances) is ordinary float maths on small numbers.
10. Chunks are always square and always 512 m. What changes with latitude is how much of the globe a chunk samples (section 2.2).

## 2. The grid

### 2.1 Shape

The grid is an equirectangular sheet fixed to the planet: +x is east, +y is north, and north is +y everywhere on it. Columns run around the planet and wrap. Rows run from the southern polar limit to the northern one and do not wrap.

- The corner shared by chunks `(0,0)`, `(-1,0)`, `(0,-1)`, and `(-1,-1)` is latitude 0, longitude 0.
- A row is `N` chunks around, columns `-N/2` to `N/2 - 1`. `N = 2 * round(pi * R * cos(35 deg) / 512 m)`, with `R` the planet's radius, so the grid is life size east to west at 35 degrees of latitude, and `N` is even so half way round is a whole number of chunks.
- Rows run `-M` to `M - 1`, `M = floor(R * 80 deg in radians / 512 m)`. No chunk exists outside them.
- North to south is life size everywhere: one metre of grid is one metre of globe.

For a point `x` metres east and `y` metres north of the grid's zero corner:

```
longitude degrees = x * 360 / (N * 512)
latitude degrees  = y * 180 / (pi * R)
```

Both directions are exact in doubles and use no trigonometry, so every platform agrees. `worldgen` owns the mapping (it replaces the landing-centred projection) and hands the samplers latitude and longitude as before.

At one Earth radius: `N` = 64,044 chunks (32,790.5 km around), `M` = 17,374 rows each way (8,895 km from the equator to the limit). Planet radii from 0.1 to 10 Earth radii give `N` from about 6,400 to 640,000, all far inside `int32`.

### 2.2 What a chunk samples

A flat row has the same number of chunks at every latitude, but the globe is shorter around toward the poles. So a chunk away from 35 degrees samples a wider or narrower slice of globe east to west than its 512 m:

| Latitude | East-west length on the grid against the globe |
|---|---|
| 0 | 0.82 |
| 20 | 0.87 |
| 30 | 0.95 |
| 35 | 1.00 |
| 45 | 1.16 |
| 50 | 1.27 |
| 60 | 1.64 |
| 70 | 2.40 |
| 80 | 4.72 |

Nothing on screen is distorted by this. Colonists, trees, buildings, river widths, and every size that comes from an asset or from the planet's data in metres are the same everywhere. What stretches is where planet features sit: a forest at 60 degrees north is 1.64 times wider on the grid than on the globe and takes that much longer to cross east to west. Between the equator and 50 degrees the grid is within 27% of the globe.

Sun angle, day length, climate, and anything else that depends on where a place is on the planet read its true latitude and longitude from the grid, never a grid distance.

### 2.3 The polar limit

Rows outside `-M .. M - 1` do not exist. The chunk manager never loads one, the nav mesh has no ground there, and the camera stops at the last row. A world point can't name a place past the limit: adding an offset that would cross it stops at the edge.

### 2.4 Neighbours

`WorldGrid::neighbor(chunk, columns, rows)` is the one way to get from a chunk to another. It wraps the column and reports a row past the limit as absent. No other code adds to a chunk coordinate. This is the rule that keeps room for the poles: a later way over the top, or polar cap grids joined to this one, changes `neighbor` and `Frame` and nothing built on them.

## 3. World points

```cpp
namespace world {

    struct WorldPoint {
        ChunkCoordinate chunk;      // column wrapped into the grid, row inside the polar limit
        std::int32_t xMicrometers;  // 0 .. 511,999,999 east of the chunk's south-west corner
        std::int32_t yMicrometers;  // 0 .. 511,999,999 north of it
    };

    glm::vec2 offset(WorldPoint from, WorldPoint to);        // metres, the short way round
    glm::dvec2 offsetExact(WorldPoint from, WorldPoint to);  // the same in doubles
    double distanceMeters(WorldPoint a, WorldPoint b);
    WorldPoint operator+(WorldPoint point, glm::vec2 offsetMeters);
    WorldPoint lerp(WorldPoint a, WorldPoint b, float t);
}
```

- **Sixteen bytes, one form.** Every point has exactly one encoding: the constructors carry any overflow of the local part into the chunk and wrap the column, so two points are the same place if and only if their bits are equal. Points hash and compare as integers.
- **One micrometre everywhere.** 512 m is 512,000,000 micrometres, which fits `int32`. The local part is an integer so precision is the same at every spot in a chunk and on the planet, and a millimetre value (the unit of committed geometry) is an exact division by 1,000.
- **Offsets are the short way round.** `offset` subtracts in integers, wrapping the column difference into `-N/2 .. N/2`, and only then converts to float metres. Between points a few kilometres apart the result is exact to the float's own spacing at that length (0.06 mm at 1 km). For two points exactly half the planet apart the offset points east.
- **Adding is exact to the micrometre.** `point + offset` rounds the offset to whole micrometres and carries. A mover's integrator keeps the fraction of a micrometre it couldn't apply and adds it to the next step, so a slow mover's speed is right at any frame rate.
- **The chunk is free.** `point.chunk` is the chunk to load, the bucket to index, and the key generation hashes. Nothing divides a position by 512 to find it.

### 3.1 What goes wrong across a border, and the rule for each

| Hazard | Rule |
|---|---|
| Rebuilding a far point from a float offset: `a + offset(a, b)` is not `b` when they are far apart | Use `lerp(a, b, t)` or keep the point. Float offsets are for nearby things; `offsetExact` and `distanceMeters` are for ranking far ones |
| Averaging points, or taking a bounding box | Do it in a frame (section 4). A box wider than half the planet has no meaning |
| Sorting by x, or comparing x of two points | Meaningless on a grid that wraps. Sort in a frame |
| Neighbouring cells of a spatial hash near the wrap | Cell keys come from `WorldGrid::cell(point, cellSize)`, which wraps; neighbours come from the same helper |
| "Straight line" between far places | It is straight on the grid, not a great circle. Fine for walking; anything that wants globe distance asks the grid for latitude and longitude |
| A float narrowed from a large number | Can't happen: no large number exists. The biggest float a frame hands out is the frame's own reach |

## 4. Frames

A frame is an anchor chunk. It maps world points near it to flat coordinates measured from the anchor chunk's south-west corner, and back:

```cpp
namespace world {

    class Frame {
      public:
        explicit Frame(ChunkCoordinate anchor);
        static Frame at(WorldPoint subject);  // anchored at the subject's chunk

        glm::vec2 meters(WorldPoint point) const;
        glm::dvec2 metersExact(WorldPoint point) const;
        geometry::Vec2i64 millimeters(WorldPoint point) const;  // nearest millimetre

        WorldPoint point(glm::vec2 meters) const;
        WorldPoint point(geometry::Vec2i64 millimeters) const;
    };

    struct AnchoredRing {
        ChunkCoordinate anchor;
        geometry::Ring ring;  // millimetres in the anchor's frame
    };
}
```

- A frame reaches 2^30 mm (1,073 km) from its anchor in every direction, the same bound the exact geometry predicates already ask of their inputs. A point outside the reach is refused.
- Inside a frame the world is flat and unwrapped. All of `libs/geometry` (triangulation, offsetting, sight polygons, snapping, the predicates) runs on frame millimetres and never learns that the world wraps.
- `geometry::Vec2i64` and `glm::vec2` mean "in some frame" wherever they appear. They never cross a system boundary without the frame's anchor beside them (`AnchoredRing`), and they are never stored without one.
- A frame is anchored at its subject: the eye for a sight polygon, the mover for collision and steering, the pointer for a drawing tool, the patch for a mesh edit, the camera for a frame of rendering. Float work that must hold a millimetre stays within about 4 km of its anchor, where a float still resolves a quarter of a millimetre; anchoring at the subject's own chunk keeps it within one chunk, at 0.03 mm.
- Converting between two frames is an integer shift by whole chunks, exact.

## 5. What each system stores

| Data | Stored as | Computed in |
|---|---|---|
| Entity positions (`ecs::Location`), movement targets, path waypoints, task and action targets, remembered places, the colony's home | World points | Offsets between points; a frame at the mover for collision and steering |
| Velocity, radii, sight distance, tolerances | Float metres | As they are |
| Placed entities (flora, rocks, items on the ground) | Local micrometres inside their chunk's own index; a world point everywhere else | The chunk's frame |
| Terrain polygons (waterlines, river rings, thalwegs, shore points) | Millimetre rings anchored at their own chunk | The chunk's frame |
| Construction (vertices, walls, foundations, floor pieces) | World points on the millimetre lattice; rings as `AnchoredRing` at the chunk of their first vertex | A frame at the piece being edited or validated |
| The nav mesh | One mesh, vertices as world points on the millimetre lattice | Every geometric read takes a vertex relative to the operation's own reference point (the patch, the query point, the running apex of a path), so a triangle that straddles any meridian is read the same as any other. Its buckets key on wrapped cells |
| The seen record and sight (the visibility owner's) | Cells keyed by wrapped chunk coordinate, polygons anchored at the cell's chunk | Sight polygons in a frame at the eye |
| The camera | A world point for its centre, a float zoom | Section 6 |
| The landing | The resolved landing as latitude and longitude, its world point, and the drop as an offset from it | |

Limits that follow: a single structure, sight shape, mesh edit, or path leg spans at most a frame's reach, and a single triangulation input spans at most 350 km, the bound the triangulator already asserts. Things that span further (a long route) are chains of pieces that each fit.

## 6. What the renderer is fed

cedar takes a float camera position and float positions, and subtracts one from the other in the shader. It is handed small numbers and needs no change.

- **The render frame.** Each rendered frame picks `Frame::at(camera centre)`. `cedar::Primitives::WorldCamera::position` is the camera's own offset in that frame (under 512 m), and every per-frame position (instances, animated colonists, overlays, ghosts, outlines, world-anchored text) is `renderFrame.meters(point)`.
- **Cached GPU data is chunk-relative.** Baked flora meshes, groundcover instance lists, wall and floor views, and the seen-area mesh hold coordinates relative to their own chunk or anchor and are drawn with the camera shifted by that anchor (the camera's offset from the mesh's anchor, computed in integers then narrowed). Moving the camera across a chunk border changes those per-draw offsets and rebuilds nothing.
- **The tile pass** gets each chunk's origin as its whole-chunk offset from the render frame's anchor.
- **Shader noise never reads a large float.** Water noise is keyed the way land's is, from the chunk's integer tile origin (wrapped to the noise lattice's period) plus the position inside the chunk. Groundcover variants are picked from the instance's wrapped cell.
- **Screen to world.** `WorldCamera::screenToWorld` returns a world point (the centre plus an offset), and `worldToScreen` takes one. The pointer, selection, placement ghost, and the drawing tools receive points.

## 7. Generation that wraps

- Chunk content is keyed on the wrapped chunk coordinate, as tile and placement seeds already are, so column `c` and column `c + N` are the same chunk, generated once.
- A generator that keys on a lattice of its own (noise cells, grove cells, pond cells, tree-age cells) asks `WorldGrid::lattice(nominalCellSize)` for its cells. Around the planet the lattice uses the nearest cell size that fits the circumference a whole number of times (a change of at most a few parts in 100,000 from the nominal), and cell columns wrap. North to south the nominal size stands.
- River and pond geometry is built per chunk in that chunk's frame from the planet's tiles, through the grid's latitude and longitude. Nothing is laid out from a landing.
- Keys that named a thing by the bits of a float position (removed-entity keys, loose-pile cells, the decimetre grid) are world points or wrapped cells.

## 8. What holds a chunk

A chunk is generated, loaded, and simulated while anything holds it, and unloads when nothing does. The camera loads the chunks it draws and holds nothing else.

- A mover holds the chunks within its sight-based range, as the nav mesh's limits require.
- Anything the player owns or controls holds the chunks its footprint touches: a building, a station, a storage container, a field, a vehicle.
- Anything acting holds the chunks it reads: a growing crop, a fire and the reach of its spread, a construction site, a running machine.

Every ECS system runs for every entity on every tick wherever it is; a hold adds the ground under it (tiles, terrain polygons, placed entities) so the systems that read ground find it. The nav mesh is not affected by holds: only movers add to it, and it never unloads.

## 9. Dev verbs, views, and tests

- A dev coordinate is an anchor plus an offset in metres. With no anchor named the anchor is the landing point, so `at=12,8` is 12 m east and 8 m north of the landing wherever on the planet that is, and the scenario scripts read as they always have. Named anchors: `landing`, `chunk:<column>,<row>`, `latlon:<latitude>,<longitude>`, and an entity. Offsets parse as doubles.
- State views print a point as its chunk, its local metres to the millimetre, and its offset from the landing.
- Tests build points with a helper that takes metres from a test origin, so literals stay readable. Unit tests run on small grids (a row of 8 chunks) where going all the way round is a 4 km walk.
- **The translation gate.** A scenario on flat synthetic ground gives bit-identical results when its whole world is shifted by any whole number of chunks: to the far side of the planet, across the wrap, and against the polar limit. Every system that adopts world points passes it, and it is the test that "no precision drop" means.

## 10. Determinism, memory, cost

- **Determinism.** Points are integers; adding, subtracting, wrapping, and frame conversion are integer operations with one defined rounding (nearest, ties away from zero) where a float enters. Float maths runs on offsets and frame coordinates, on small numbers, under the same contraction rule as the rest of the simulation. The grid's mapping to latitude and longitude is multiplication and division in doubles.
- **Memory.** A point is 16 bytes against 8 for the float pair it replaces. That is noise for entities and waypoints. Placed entities, the large population, keep 8 bytes because the chunk is their container's key. Mesh and construction vertices were already 16.
- **Runtime.** An offset is two integer subtractions, a wrap, and a conversion; a point plus an offset adds a rounding and a carry. Both are far below the cost of anything that uses them.

## 11. Options weighed

### 11.1 How a place is stored

Hidden behind a point type, every exact option looks the same at a call site: subtract two points, get a float offset. They differ in what the type holds.

| | Chunk + integer local (this design) | Chunk + float local | 64-bit absolute (doubles, renderer fed camera-relative floats) | Integer millimetres as the only truth | Origin that follows the camera |
|---|---|---|---|---|---|
| Precision at the far side | 1 micrometre, the same everywhere | 0.03 mm at worst, varying with where in the chunk | 2 nm | 1 mm: exact for walls, too coarse to integrate motion without a second, finer value | Fine near the origin only |
| Several live places | Yes | Yes | Yes | Yes | No: one origin, one place |
| The wrap | One integer wrap of the column inside the type. No flat `x` exists to misuse | The same | A modulus on a double. `a.x - b.x` still compiles and is wrong across the wrap, and a double narrows to float without a warning | As doubles | Not addressed |
| Maths across a chunk border | Integer subtract, then float | Float subtract plus a chunk term; a local part can round up to exactly 512 and needs care | Plain subtraction | Plain subtraction | Plain subtraction |
| Determinism | Integer state | Float state whose rounding depends on where in the chunk a thing stands | Double state; deterministic under the build's float rules | Integer state | Shifting the origin rewrites every position |
| Memory per point | 16 B | 16 B | 16 B | 16 B | 8 B |
| What the renderer is fed | Offsets from the camera's chunk | The same | Camera-relative floats | The same | Positions as stored |
| Fit to the sphere | The chunk is the unit that wraps, loads, and seeds; room for polar joins | The same | Fine on a flat endless world; the wrap and any later join are bolted on | As doubles | Poor |
| Fit to exact geometry | Millimetres by exact division | Millimetres by rounding a float | Millimetres by rounding a double | Native | Unchanged |

64-bit absolute positions with camera-relative floats to the GPU is what Unreal 5 (Large World Coordinates), Godot 4 (double-precision builds), Flax, and Star Citizen do, and on a flat world that doesn't wrap it would be the pick here too: the arithmetic is the simplest of all. Their worlds don't close on themselves. Here the wrap is a requirement from the start, the chunk is already the unit of loading, generation, and indexing, and the design wants the world's shape known in one place. A chunk coordinate with a local offset (the family Bevy's `big_space` documents) gives all three, and it removes the flat coordinate that every wrap bug would be written in.

The local part is an integer and not a float because a float local part is coarser than the colony gets at the landing under the float design (0.03 mm across most of a chunk against 0.004 to 0.008 mm within 100 m of the origin), its precision changes with where in the chunk a thing stands, which breaks the translation gate, and it needs rounding to reach the millimetre lattice that committed geometry lives on.

Not done, and why:

- **An origin that follows the camera** (Unreal 4's world origin shifting, Kerbal's floating origin, common Unity practice). It serves one place. Unreal's own documentation says origin shifting is not supported in multiplayer, which is the same problem as two live colonies. The camera has no effect on the simulation here.
- **Integer millimetres as the one stored truth for everything.** Right for walls and meshes, which keep it. A colonist at 2 m/s moves 8 mm in a 240 Hz frame and a slow mover moves less than a millimetre, so motion needs a finer value beside it, and then there are two truths.
- **Doubles in the simulation with the rest unchanged.** It fixes precision and none of the map problems (section 11.3), and leaves the wrap to be handled at every subtraction.

### 11.2 Where zero is

| Choice | Precision | A second colony | The map | What breaks |
|---|---|---|---|---|
| The landing (the float design) | Best at the landing, worse with distance | Gets the first colony's leftovers | The same ground lays out differently for every landing | Nothing, it is what exists |
| A fixed point on the planet (this design: latitude 0, longitude 0) | With world points, the same everywhere | Equal to the first | One layout per planet | Everything keyed on distance from the landing changes once: chunk seeds, lattice cells, recorded baselines |
| A zero per region | Good inside a region | Its own region | Regions overlap or leave seams, and ground between them has two names | Every system needs a region id and a rule at region edges |
| No zero at all | The same everywhere | Equal | Needs some numbering anyway | |

With world points, zero stops mattering to precision: a point's numbers are never larger than a chunk. It still matters to what the ground is. The grid's zero is fixed to the planet so that the planet alone decides the ground, and for arithmetic there is no zero at all: every computation has its own frame.

What leaned on the landing being `(0,0)`: the landing-centred projection in the three planet samplers, the default dev coordinate, the scenario scripts' literal coordinates (within about 70 m of the landing in nearly every case), a few `{0,0}` defaults for "home", and every generator keyed on a chunk coordinate or a lattice cell. The first is replaced by the grid, the next two keep their meaning through the landing anchor (section 9), the defaults become the landing point, and the last is the one-time change of the world.

### 11.3 How square chunks cover a globe

A flat grid of equal squares can't cover a sphere one for one. The misfit has to go somewhere:

| Choice | Life size | Joins | Cost |
|---|---|---|---|
| One grid, wrapping east to west (this design) | North to south everywhere; east to west within 27% up to 50 degrees, 1.64 at 60 | None. The poles are off the grid | Least: one mesh, one construction world, one seen record carry over |
| The same grid with a way over the pole | As above, with heavily stretched ice near the pole | One, where a walker is turned to face south on the far side | One turning join for paths, walls, and sight |
| The same grid with two polar cap grids | Caps 2 to 3 times life size past about 70 degrees | Four joins and four corner points a cap, where north turns | Two more grids and their joins |
| Six equal grids (a cube's faces) | Within about 30% everywhere | Twelve joins, eight corner points, at 35 to 45 degrees where colonies are | Every stored structure gains a face and a rule at joins |
| A grid per settled place | Life size at each | None; the ground between places isn't real | Rules out walking between places |
| Shapes kept true instead (a conformal sheet) | Both directions grow together away from one latitude: 1.4 at 45 degrees, 2 at 60 | None | The same as this design, but a metre north is no longer a metre anywhere but one latitude |

The grid keeps north to south at life size and lets east to west stretch, so latitude is a straight read of `y`, rows are evenly spaced on the globe, and the stretch a player could ever measure is one number per latitude.

## 12. Migration order

The game runs correctly after every step. Old and new forms sit side by side only inside this migration, and the last step deletes the old ones.

**The play frame.** While systems move over, a system that has not adopted world points reads what it always has: float metres and integer millimetres measured from one corner near the landing. Those numbers are now defined as coordinates in the play frame, the frame anchored at the landing's chunk, and are derived from the world points that are the truth. A system reading them keeps exactly the behaviour it had (floats coarser with distance from the landing, millimetres exact, no sight of the wrap). This is how another owner's system keeps working untouched until its owner moves it.

1. **Grid, points, frames.** `WorldGrid`, `WorldPoint`, `Frame`, `AnchoredRing`, and the test helpers land in `libs/world` with their tests, including the small wrapping grid. The game's grid at this step is laid out from the landing with no wrap, so nothing observable changes.
2. **Positions become points.** `ecs::Location` is the truth; everything that writes a position (physics, the collision systems, spawns, teleports) writes it. `ecs::Position` is derived each tick in the play frame, and every reader still reads it.
3. **The simulation reads points.** Movement and collision, then decisions, queries, tasks, actions, and memory, then the spatial indexes and position-keyed tables. From here a colonist behaves the same at any distance. Gate: the translation gate for the simulation at 10,000 km.
4. **Camera, pointer, renderer, dev verbs.** The camera's centre is a point; renderers draw in the render frame with chunk-relative caches; water noise is keyed like land's; dev verbs and views take and print anchors and offsets.
5. **Tools.** Drawing, snapping, placement, selection, and the room overlay work in a frame at the pointer and hand over points. The drawing tools' anchored-frame fix for far-out snapping is this rule applied to one system; whichever lands first, the tools end on `Frame`.
6. **Exact geometry on the grid.** Nav takes points and anchored rings and its mesh reads vertices relative to each operation's reference. Construction stores points and anchored rings. Terrain polygons are anchored at their chunk. Each keeps its play-frame accessors while anything still reads them. Gate: the translation gate across the wrap on the small grid.
7. **Generation wraps.** Chunk columns wrap in the chunk manager, lattices come from `WorldGrid::lattice`, and rivers and ponds are built per chunk through the grid.
8. **The planet's grid.** The game's grid becomes the planet-fixed one and the landing becomes a point on it. The world changes once here: the same planet and landing give differently placed trees and rocks. Quick Start's recorded landing, the scenarios written on its coordinates, and the perf views are re-recorded. The landing-centred projection is deleted.
9. **The polar limit.** The chunk manager, the camera, and nav stop at the last row.
10. **Holds.** Owned and acting things hold their chunks (section 8).
11. **Other owners adopt.** Each system outside this work moves from the play frame to points and frames in its owner's own change (section 12.1).
12. **Delete the old forms.** `ecs::Position`, `world::WorldPosition`, the float camera accessors, `nav::toMm(glm::vec2)` and its kin, every play-frame accessor, and the play frame itself go once nothing reads them.

Steps 3 to 5 are what stop precision falling with distance. Steps 6 to 8 are what make the far side and the wrap real. A step never changes a file its owner has not released.

### 12.1 How the visibility system adopts

The visibility system (`libs/sim/vision`, `VisionSystem`, `PlayerVisibilitySystem`, `VisibilityCoverRenderer`) is exact inside already: it works in integer millimetres. What it takes from outside is in the play frame until its owner changes it, and every one of those reads has a point form waiting beside it:

| It reads | Point form |
|---|---|
| `ecs::Position::value` | `ecs::Location::point` |
| Remembered places in `Memory` | The same fields as points |
| `PlacedEntity::position`, the chunk index's radius queries | Points, and queries that take a point |
| `world::worldToChunk` on a float | `point.chunk` |
| Wall and obstacle outlines from nav, `construction::Vertex::pos`, shore points from terrain | `AnchoredRing`s and points |
| The float `world::WorldCamera` | The camera's point and the render frame |

Its own changes, in its owner's hands: sight shapes are built in a frame at the eye and published with their anchor; the public calls that take a `glm::vec2` take a point; the seen record keys its cells on the wrapped chunk coordinate with polygons anchored at the cell, and the occluder index keys on wrapped cells; the cover renderer draws each cell's mesh with the camera shifted by the cell's anchor, which is what it already does for feathers and shadows.

Until then it behaves as it does under the float design, and it is the last reader holding the play frame open.

---

## Decisions (2026-12-11)

Kevin's words are quoted exactly. Items marked "chosen in the build" were decided while writing this spec, not by the owner, and are his to overturn.

1. The requirement: "We need to handle a building or a player controlled entity on the other side of the world. So we need a system that scales globally with no precision drop. Originally I was thinking of a coordinate system relative to the chunk. Since we can take the requirement of if any gameplay happens at that area, we generate, load, and actively simulate that chunk." (Kevin.)
2. On the chunk-relative idea: "I'm not set on chunk relative. But it's an idea I want to explore". (Kevin.) It was weighed against the others on equal terms (section 11.1) and is the design, with an integer local part.
3. On the origin: "We also can explore that 0,0 is not at the landing site. But somewhere else". (Kevin.) Weighed in section 11.2; zero is fixed to the planet.
4. A colony and an outpost on the far side of the planet are both fully alive at the same moment, watched or not. (Kevin, choosing "Both fully alive".)
5. The ground is one continuous world a colonist could cross on foot, not regional maps joined by globe travel. (Kevin, choosing "One continuous world".)
6. A colonist who keeps walking east arrives back from the west, and this works as soon as far-away play does: "Yes, from the start". (Kevin.)
7. A valley is the same ground whichever landing reaches it: "Yes, the planet decides". The option he chose said plainly that existing worlds change once. (Kevin.)
8. On what keeps far ground alive, asked as a choice between owned things, acting things, and colonists only: "This was already specified. Did you read the docs?" (Kevin.) Decision 1's last sentence is the rule. Section 8's wording of it (owned or controlled things and acting things hold their chunks) is chosen in the build.
9. On how square chunks cover the globe: "The globe is hexagons. Then we sample chunks from that. Are you asking if chunks are always perfectly square?" and "I imagined that we'll have to fake things a bit on the poles (or very close)". (Kevin.) Chunks stay square; the fakery is at the poles.
10. The poles: "Off limits for now", chosen over a way over the top, real polar caps, and six equal grids, with room kept to add the first two later. (Kevin.)
11. Chosen in the build: the local part is integer micrometres, and the integrator carries the sub-micrometre remainder.
12. Chosen in the build: the grid keeps north to south at life size and stretches east to west, with life size at 35 degrees and the limit at 80. Kevin was shown the stretch table of section 2.2 before choosing in decision 10; the conformal alternative of section 11.3 was in an earlier question he asked to have explained instead of answering, so he has not decided against it.
13. Chosen in the build: frames reach 2^30 mm; one structure spans at most 350 km; the grid's zero is latitude 0, longitude 0; `N` is even.
14. Chosen in the build: lattices take the nearest cell size that fits the circumference a whole number of times.
15. Chosen in the build: dev coordinates are an anchor plus an offset with the landing as the default anchor, so scenario scripts keep their numbers.
16. Chosen in the build: the migration keeps old float and millimetre accessors alive in the play frame until their readers move, against the project's usual rule of replacing in one change, because the visibility system belongs to another owner and must keep working untouched meanwhile.
17. The drawing tools' far-out snapping bug (Specboard WOR-1324, "Drawing tools lose millimetre accuracy a few kilometres from the landing, so walls on rotated rooms are refused out there") is fixed on its own by the construction work with an anchored frame in the tools. It is the frame rule of section 4 applied to one system ahead of the rest, and migration step 5 puts it on `world::Frame`.
18. This spec answers the question left open by Specboard WOR-972, "Gameplay positions are float metres in absolute coordinates: precision falls to 0.5 m far from the landing site".
19. Not decided here: what the player sees at the polar limit, and whether the poles later get a way over the top or real caps.
