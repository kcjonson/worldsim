# World coordinates: flat ground on a round planet

**Status:** design for approval. Nothing in sections 2 to 8 is built unless it says so. Section 9 is built.

**Companions:** [Terrain Polygons Architecture](./organic-terrain/terrain-polygons-architecture.md), [Nav Mesh: One Mesh, Variable Resolution](./nav-mesh-variable-resolution.md), [Building & Construction Architecture](./building-construction-architecture.md), [Player Visibility](./player-visibility.md), [Wall look](../design/game-systems/world/wall-look.md), [Landing Sites](./landing-sites.md), [Chunk Management System](./chunk-management-system.md), [3D to 2D Sampling](./3d-to-2d-sampling.md)

The game is a flat picture seen from straight above. The planet under it is round. This document says how the two fit, so that a walk is as long as it looks, a house is the same size everywhere, and a colonist can walk to the pole and past it.

How to read it: **Kevin** marks a ruling. **Prototype** marks something shown to work in a small test outside the game, and nowhere else. **Open** marks something not decided; section 14 collects them. Everything else is this document's proposal.

---

## 1. Rules

1. **Walking distances are true at every latitude.** (Kevin) A lap round the planet near a pole is a short walk. A lap at the equator is a very long one.
2. **North is always up.** (Kevin) Section 7.1 says what that does to the ground as you pan.
3. **The ground has no grid, no joins, and no special latitudes.** (Kevin) It is one mesh over the whole planet. A player finds no line where the ground changes.
4. **Chunks are only a way to group memory.** (Kevin) Nothing in play can tell where one ends.
5. **Things have fixed real sizes.** (Kevin) A door, a wall, a tree, and a colonist are the same size at the equator and beside the pole.
6. **A colonist who walks off one side of the screen does not come back on the other.** (Kevin) The screen shows the real ground round the camera, once.
7. **Nothing can be built within 50 km of either pole.** (Kevin) That goes for floors, walls, furniture, and fields, and the tools say "the ground is unbuildable". The player can't land there either. Colonists can walk there and drop things.
8. **A Polar Rock, slightly funny, stands at each exact pole.** (Kevin) Colonists walk round it, and the camera stops short of it, with the rock near the edge of the screen at any zoom. Proposed: about 2 m across, plain grey so that its name is the joke, and there for good.
9. **What the planet has at a pole is what is there.** (Kevin) It may be ice, tundra, a lake, or open sea.
10. **There is one time for the whole planet.** (Kevin) Walking east never changes the clock.
11. **The planet decides the ground.** A valley is the same valley whichever landing reaches it. (Kevin)
12. **Far places are as alive and as exact as near ones.** (Kevin) A colony and an outpost on the far side both run at full detail, watched or not. The camera has no effect on the simulation.

## 2. The ground

### 2.1 The mesh

The ground is triangles between points about a metre apart.

- Points lie in rows. Row `k` is `k` metres from the equator, measured along the ground.
- A row has as many points as its circle is metres round, to the nearest whole number. Rows get shorter toward the poles, as the planet's do.
- Triangles join each row to the next with no gaps, even though one row has a few points more than the other. Whole-number sums pick which points join, so every machine gets the same triangles.
- The last row before a pole has at least 3 points. It closes on one point at the pole, under the rock.

The rows only say where the ground is sampled. No edge, texture, wall, or path follows them.

**Prototype:** whole chunks at the equator, 45, 60, and 80 degrees, 50 km and 1 km from a pole, and at the pole, on planets of 0.1, 1, and 10 Earth radii. No gaps, no overlaps, and the right area.

### 2.2 Chunks

A chunk is a band of rows and a share of the way round.

- A band is 512 rows, so a chunk is about 512 m north to south.
- Each band has its own number of chunks, picked so each is about 512 m wide. Near a pole a band has only a few, and they differ more in width.
- A border is a run of ordinary mesh points that both chunks have. Neither has to wait for the other.
- A chunk can have more than one neighbour along an edge. Three chunks can meet at a corner, and several meet at a pole.
- A chunk's name is its band and its number in that band. The numbering starts at longitude 0, which nothing in play can see.

Today a chunk is a square of 512 by 512 tiles, held in a fixed-size array (`libs/world/world/chunk/Chunk.h`), and has eight neighbours except in the world's last rows. Both assumptions go.

### 2.3 Smooth amounts, not tiles

A shore should curve like a shore, with no stair steps and no sign of the rows underneath. That works when the ground knows how much water is at each point, because the edge can then run anywhere between two points.

- Each mesh point holds how much water, mud, sand, grass, and so on there is. Never yes or no.
- An edge is traced where an amount passes its threshold.
- Noise comes from the place's position in space, so it has no direction, no repeat, and no weak spot at a pole.
- An amount is a function of the place alone. Two chunks work out the same value for a shared point.

Today the game goes the other way. Tiles say water or not, and the shore is rebuilt from a blurred copy of those tiles (`TerrainPolygonBuilder.h`, `isBiomeWater`). Land edges do the same with each tile's surface (`SurfaceField.h`).

**What the player notices:** land edges look a little different. Kevin accepted the look on a prototype page.

### 2.4 Lines that match across a border

A traced line is smoothed, thinned, and cut at kept points. Both chunks must keep the same points.

- The line must meet itself exactly at a border, so both chunks have to pick the same points to keep. Each point gets a number worked out from where it is, and a point is kept when its number beats those of the points near it on the line. Both chunks work out the same numbers. Today the kept points are where the line crosses a 16 m lattice (`TerrainPolygonBuilder::kPinLatticeMm`).
- Each chunk reads about 22 m past its edge, so it sees all of the line that matters. Today it reads 20 m (`kApronTiles` in `ChunkCoordinate.h`).
- Shorelines are thinned to 10 cm in the game today (`kRingSimplifyEpsMm`). Short straight pieces show when the view is under 10 m wide. The prototype thinned land edges to 1 cm, which didn't show.

**Prototype:** every piece of line two chunks shared was the same to the last bit, corners where three chunks meet included. Lines bent no more at a border than anywhere else.

### 2.5 Ground textures

**Open.** Textures sit on a lattice today, and the shader picks which one to paint from render tiles ([Ground Textures](./ground-textures.md)). How far the traced edges take over from that is not settled.

### 2.6 Cost

**Open.** Nothing is measured. A 512 m chunk is about 500,000 triangles. Nobody draws it as that, but it has to be sampled and traced, and that cost is unknown. Section 13 puts the measurement before the switch.

## 3. Places

A place is three whole numbers: how far it is from the planet's centre along three fixed axes. There are two forms.

| Form | Unit | Who uses it |
|---|---|---|
| **Fine place** | Nanometres | Anything with a position of its own: colonists, animals, items, furniture, move targets, and the camera |
| **Millimetre place** | Millimetres | Corners that exact questions are asked about: buildings, shores, the nav mesh, and the seen area |

A fine place becomes a millimetre place by rounding to the nearest, with one rule for ties. It happens only when a mover meets built things: finding a route, or asking which side of a wall he is on. The rounded copy is used and thrown away, and never written back to the mover.

The finer unit is there because a slow mover covers less than a millimetre in a frame. Both forms fit in 64 bits on the largest planet allowed. Today has the same pair, as two numbers on a flat map (`WorldPoint.h`, `onMillimeterLattice`).

**Open:** the pair is proposed. Millimetres alone would need something to carry a slow mover's leftover distance.

- The pole is an ordinary place. So is longitude 0. Nothing wraps, and there is no map scale to divide by.
- Equal places have equal numbers. One function makes every place, because a spot of ground can round to more than one set of three numbers.
- A millimetre place is within a millimetre of the spot it stands for, at every latitude and planet size tried. (Prototype)
- Height is not part of a place. The game is flat.

**What the player notices:** nothing, which is the point. A wall on the far side of the planet goes up like one at the landing.

### 3.1 Straight, left, and right

- **Straight** means straight on the ground: the shortest line on the globe. Walls, sight lines, and walks all use it.
- **Which side of a line is a place on?** This is how the game knows a colonist is inside a wall or out. Nav, sight, and building must all give the same answer, so it is worked out in whole numbers with no rounding. The numbers fit the 128-bit ones the game has (`libs/geometry/core/Int128.h`) on every allowed planet size.
- **Is a place inside the circle through three others?** The nav mesh asks this to pick well-shaped triangles, and to pick the same ones every time. Rounding leaves each place a hair above or below the true globe, and that hair was enough to break the prototype's mesh. Allowing for each place's own exact distance from the centre fixed it, but the sums needed numbers of up to 207 bits.

**Open:** 207 bits is more than the game's 128-bit numbers hold. A wider number, a smaller sum, or another rule could each solve it. None has been tried.

### 3.2 Rules for code

- Don't average places, or take a box of latitudes and longitudes. Work in a frame (section 4).
- Don't round places into a frame and then ask which side one is on. In a prototype, two frames 360 m apart disagreed a third of the time about a point that had been rounded onto a wall. Ask the exact question of the places, or stay in one structure's own numbers.
- A float holds a gap between two near things. It never holds a place, and a far place is never rebuilt from a place plus a float gap. Keep the place.
- A new corner (a crossing, a mitre, a path corner) is an input corner plus a rounded difference. Never round a frame's coordinate to make one: two frames would put the same crossing a millimetre apart.
- An east-west gap only means something with the spot it was measured from, because north isn't quite the same way at two spots.

## 4. Frames

A frame is a flat patch that touches the globe at one place. Measuring happens there, in metres: lengths, widths, areas, steering, and collision.

- A straight wall or sight line on the ground is a straight line in the frame, so ordinary flat maths works there. That comes from how a place is brought in: along the line from the planet's centre through it.
- Lengths are true where it touches and grow slightly too long farther out:

| Distance from the middle | Earth size | Smallest planet |
|---|---|---|
| 100 m | under 0.001 mm | 0.001 mm |
| 1 km | 0.01 mm | 0.8 mm |
| 10 km | 8 mm | 0.82 m |

- So a frame is for near things. It is put at its subject: the mover, the pointer, the mesh patch, the building.
- The simulation picks its frames from the simulation, never from the camera.
- A frame has its own axes. A direction (a push, a facing, an item's turn) belongs to a frame, and is turned when it moves to another.
- North is undefined only at the exact pole, where the rock is, so a mover always has one.

Today a frame reaches 537 km from its anchor (`WorldGrid.h`, `frameReachNanometers`), and one structure may span nearly that (`StructureFrame.h`). Neither limit survives.

**Open:** how far one structure may stretch.

## 5. Buildings

- A structure keeps one flat frame for its whole life, with its own axes and its own whole millimetres. Its walls are straight and its corners square in those numbers. The numbers never change because of where the camera is or what is built nearby.
- A new building that joins another takes that one's frame. Otherwise its axes are north and east where it is begun.
- Rooms, wall joins, floors, and doors are worked out in the structure's numbers, as they are now in a frame at the piece (`ConstructionWorld.h`).
- Nav, sight, and holds take a structure's corners as places. Each is rounded once, by one function, and every reader uses that result.

**What the player notices:** a 100 m wall is 100 m anywhere, and a square room is square. Two houses begun apart are each square to north where they stand. At 60 degrees that difference is far too small to see. At 50 km from a pole, houses 100 m apart are 0.1 degrees out of line, or 2 cm over a 10 m wall.

Two bases begun apart may grow into each other, and the join is never refused for the way they face. One may be a hair out of square with the other. (Kevin)

**Open:** how their two frames become one without leaving gaps. Nobody has tested it.

### 5.1 What each system stores

| Data | Stored as |
|---|---|
| Colonists and animals, move targets, path corners, task targets, the colony's home | Fine places |
| Speeds, radii, sight distance, tolerances | Metres |
| Trees, rocks, and loose plants | An offset inside their chunk's own flat frame |
| Remembered places, claims, removed things | A key cut from the place at 10 cm, with the kind of thing |
| Lookups of near things | Cubes of space |
| Shorelines, rivers, and ponds | Lines held by their chunk |
| Walls, floors, doors, and rooms | The structure's own millimetres, with its frame |
| The nav mesh and the seen area | Millimetre places |
| The camera | A place and a zoom. North up is worked out, not stored |

## 6. Nav and sight

There is one nav mesh for the planet, as now. Only movers make it, and it never unloads.

- Its corners are places. A patch, a route, or a look works in a frame at its own subject and asks its exact questions of the places.
- A route is the shortest on the ground. A long one curves on a map of the planet, as a flight does.
- A box round a group of places is a box in space, made a little larger, because the ground bulges between two far points.
- Sight lines are straight on the ground.
- What colonists have seen is one mesh for the whole planet too, never cut by chunk. Kevin, on cutting it: "straight seams are unaccptable, as are kinks at the borders".

**What the player notices:** near a pole a colonist walks over the top when that is shorter, passing the rock on one side.

**Prototype:** a small version of the game's mesh building, corridor widths, routes, and sight ran on places. The mesh, the routes, sight, and walkers all passed at 60 and 80 degrees; 50, 10, and 1 km and 100 m from the pole; and across it, on planets of 0.1, 1, and 10 Earth radii.

**The prototype left out:** outlines that overlap, door tags, routing by what a colonist believes, refreshing widths after a change, connected-area labels, moving agents, sight through forest, chunks at real size, and speed. Each has to be shown in the real code.

**What changes.** In `libs/geometry`: `core/Vec2i64.h`, `core/Period.h` (deleted), `predicates/Predicates.cpp`, `triangulation/ConstrainedDelaunay.cpp`, `arrangement/Arrangement.cpp`, `visibility/`, and in `nav/` `PatchableMesh.cpp`, `NavMesh.cpp`, `BoxGrid.h`, `CorridorWidth.h`, and `PathQuery.cpp`. In the game: `WorldPoint`, `libs/sim/nav/NavCoords.h`, `libs/sim/vision/SightPoints.h`, `NavigationSystem.cpp`, and `MovementSystem.cpp`.

## 7. The view

The screen shows the true picture from straight above the camera. A metre is the same size across the whole screen, and north is up at the camera.

### 7.1 The view turns very slightly

North stays up, so the ground has to turn a little under the camera as it pans east or west. Picture walking round a pole with north always ahead of you: the ground swings round as you go. Far from a pole it is the same thing, only too slow to see. (The turn is the distance panned, divided by the planet's radius, times the tangent of the latitude.)

| Camera at | Turn for each km panned, Earth size | Smallest planet |
|---|---|---|
| 30 degrees | 0.005 degrees | 0.05 degrees |
| 60 degrees | 0.016 degrees | 0.16 degrees |
| 80 degrees | 0.05 degrees | 0.5 degrees |
| 50 km from a pole | 1.1 degrees | 1.1 degrees |
| 1 km from a pole, inside the unbuildable ground | 57 degrees | 57 degrees |

**What the player notices:** at most latitudes, nothing. Nearer a pole than 50 km the turn is plain to see, but no base can be there to swing about. That is what the unbuildable ground is for.

### 7.2 What has to change to draw it

Walls, trees, and people are drawn standing up the screen. Their faces, light, shadows, and front-to-back order all follow the screen ([Wall look](../design/game-systems/world/wall-look.md)). They must stay right in a view that has turned a little.

This code assumes no turn:

- `WorldCamera` (`libs/world/world/camera/`): screen to ground and back, panning, and the visible area.
- `RenderFrame` and `WorldDepthSort` (`libs/assets/assets/placement/`). The sort orders things by the ground's y.
- `ChunkRenderer`, which clips each chunk to an upright box, and `BakedChunkRenderer` and `VisibilityCoverRenderer` (`libs/world-view/world/rendering/`).
- Box selection (`apps/world-sim/scenes/game/world/selection/SelectionSystem.cpp`).

The cedar renderer has a camera turn from its v0.2.0, and a way to keep baked plants upright under it. The game's pinned salal (v0.45.1) still brings cedar v0.1.0. salal v0.46.0 brings v0.2.0.

Wall drawings are built for one direction of the screen, so they are rebuilt once the view has turned too far from it. How far is too far is judged on screen in that step.

What stays true of the renderer: it is handed small numbers. Each frame is drawn from an anchor near the camera, and cached chunk data is measured from its own chunk.

### 7.3 Near the pole

- The pan stops short of the rock, and the stop follows the zoom. At the stop the rock sits near the top of the screen at the north pole, and near the bottom at the south pole, at any zoom. (Kevin)
- Zooming in at the stop lets the player pan a little closer. Zooming out there moves the camera back.
- The view never crosses the pole. To see the far side, the player pans round or jumps to a colonist there.

## 8. World features and the poles

### 8.1 Features

- No feature knows a pole exists. Rivers, ponds, woods, and plant density are laid out in true metres on the globe.
- A river 20 m wide is 20 m wide everywhere. A wood has as many trees to the hectare at 70 degrees as at 10.
- What a chunk holds is a function of the planet and the seed. It never depends on which neighbours are loaded. Each candidate tree has its own random draws, so removing one moves no other. A rule that reaches over a border is tested against what the neighbour would try to place, which the chunk works out for itself. This is built today; the border strips have to take any number of neighbours.

Today rivers and ponds are laid out on the flat map (`RiverNetwork2D.h`, `PondNetwork2D.h`), and noise reads lattices fitted to its width (`Lattice.h`).

A shader's floats can't hold a place. The CPU gives it each chunk's start in the noise, as it does now (`TileNoiseLattices`), on three axes instead of two.

### 8.2 Only at the pole

- **The rock.** One at each pole, solid. Nothing else spawns on it. Its size, plain grey look, and being there for good are proposed. It should never go away, because the exact pole is the one place with no north for a colonist to stand by.
- **Water.** If the pole is sea or a lake, the rock stands up out of it. No river runs through the exact pole.
- **The unbuildable ground.** It is everything within 50 km of a pole, measured along the ground. The tools refuse there as they refuse water, with "the ground is unbuildable". Floors, walls, furniture, and fields are all refused. (Kevin) Anything the world makes that looks built stays out of it too.
- **Walking there.** Colonists can walk anywhere in the unbuildable ground, up to the rock, and can drop things. A crate can be put down there like anything else a colonist carries. Setting it up is refused. (Kevin)
- **Landing there.** The player can't. (Kevin) This takes the place of today's refusal near 60 degrees, which goes with the edge there (section 13, step 13).

**What the player notices:** a colonist beside the pole walks round it in a few steps, and the picture shows exactly that.

## 9. What holds a chunk

This section is built and stays, except that "neighbours" and "chunks under a box" come to mean what section 2.2 says.

A chunk is made, loaded, and simulated while anything holds it. It unloads when nothing does.

### 9.1 Who holds

| Kind | Who | What it holds |
|---|---|---|
| Mover | Every colonist and animal | Chunks near it: taken within 128 m or its own range, whichever is more; given back past 256 m or twice its range |
| Building | Foundations, walls, openings, rooms | The chunks under its outline |
| Site | Construction and removal orders | The same, plus as far as it looks for things in the way |
| Furniture, Crate | Things set up, and things waiting to be | The chunks under it |
| View | The camera | The chunks it shows, and a trail behind it |

- A holder that moves takes its new chunks before it gives up the old ones, so a chunk it needs in both places never unloads in between.
- Holds are counted. Nothing walks every owned thing each frame. A holder that isn't a mover has one component, `ecs::ChunkHolder`, written only through `setChunkHolder` (`libs/sim/ecs/ChunkHolding.h`).
- The two mover ranges keep a colonist who paces a border from loading the same chunk again and again.
- Fields, fires, machines, and vehicles don't exist yet. Their kinds come with them.
- The camera's hold is for drawing. It never affects the simulation.
- Only a mover's hold grows the nav mesh.

**What the player notices:** a storage container on the far side of the planet is still there, and still real, when nobody is near it.

### 9.2 What a hold keeps

- A hold keeps what the simulation reads: tiles, shorelines, render tiles, and everything placed. What is only drawn (baked meshes, textures, groundcover, the ground's large-scale colour, distance to shore) is made when the camera arrives and dropped when it leaves its trail.
- What play has changed in a chunk outlives its unloading, and is put back when it loads. What a colony adds never unloads.

### 9.3 Loading

- A chunk is ready in two steps: first its ground, then the things placed on it. A reader names the step it needs, and tries again next frame if it isn't there.
- Chunks report changes. Nothing loops over every chunk every frame.
- The work runs on one queue, on two fewer workers than the machine has threads. A chunk the camera draws starts one second ahead. A job that fails is tried again 30 frames later, then 60, then given up with an error logged.
- A chunk can unload in the middle of a tick, so no code keeps a pointer to one across a call that moves or destroys something.

### 9.4 What it costs

Memory for each held chunk with no camera on it, in MB. Medians of five, on Quick Start, in today's square chunks.

| Chunk | Things placed | Held | Of the process |
|---|---|---|---|
| Dry forest | 27,402 | 5.97 | 5.7 |
| Forest on water | 27,102 | 5.97 | 6.2 |
| Grassland | 148,589 | 22.39 | 27.9 |
| Desert | 4,374 | 3.17 | 3.8 |

Every one has 2.51 MB of ground in it. Step 12 of section 13 changes that part, so the table is measured again then.

A colonist holds up to four chunks today. Twenty places with colonists are 80 chunks, less than one camera's trail. Two hundred are 800, which is 2.5 to 18 GB and doesn't fit. There is no limit on how many places a colony keeps; managing the memory is later work.

The nav mesh takes 435 to 490 MB for each square kilometre of forest. A colonist adds an estimated 40 to 45 MB for each kilometre walked through it, and about 1 MB in open ground.

A colonist is only offered work within 2 km (`kWorkDistanceLimitMeters` in `AIDecisionSystem.h`), so nobody treks round the planet for a log. A source of goods is held to the same 2 km from him. A chain of work he is already running is the exception: its goal stays his wherever it is, so he can finish a fetch from the far side of it.

## 10. Time, saving, and dev tools

### 10.1 Time

There is one clock, the one on the top bar ([Game clock](../design/features/game-clock.md)). Day and night still follow the sun, so a colonist on the far side works in the dark at noon. The sun's height is worked out from the place itself, and is smooth over a pole.

### 10.2 The same result every time

- Places are whole numbers, and every rounding has one defined rule.
- Turning a latitude and longitude into a place uses the engine's own maths functions, so every machine gets the same numbers.
- Float maths only sees small gaps, in frames picked by the simulation.
- The ground is a function of the planet and the seed.

### 10.3 Saving

A place only means something with its planet's radius. The radius and the row and band sizes are saved as part of the planet. A structure saves its frame with it, since the frame can't be worked out again from its walls.

### 10.4 Dev tools

- A dev coordinate is an anchor and an offset in metres east and north, as it is now ([Testing](../testing/README.md), Coordinates).
- The chunk anchor becomes a band and a number. `latlon` starts to work.
- State views print a place as its chunk, its metres in that chunk, and its offset from the landing.
- Test scenarios keep reading the same, because they measure from the landing.

## 11. Options weighed

- **An equal-width map, with separate maps for the poles.** Rejected. On a map with equal-width rows every lap round the planet is the same length, so a short walk round a pole becomes as long as one round the equator. The separate maps move that problem and add join lines.
- **A square grid of samples for each chunk, on its own flat patch, with shared borders pinned.** Not chosen. It would keep more of today's code. But nobody tested whether lines kink at the borders, and it breaks the no-grid rule.
- **A cube's six faces.** Not chosen. It has edges and corners where the ground's layout changes, which is what the rules forbid.
- **Latitude and longitude as the stored place.** Not chosen. Longitude jumps at one line and means nothing at a pole, so every reader would need a rule for both.
- **Doubles for the three numbers.** Not chosen. They are fine enough. But places are also used as names (what a colonist remembers, what has been picked), and the nav mesh needs exact answers. Whole numbers give both.
- **An origin that follows the camera.** Not chosen. It serves one place, and two far colonies are both live here.
- **Turning the view with the ground, so that it never swings.** Rejected. North is always up. (Kevin)

## 12. How each part is tested

| Part | Test |
|---|---|
| Ground | No gaps and no overlaps, and chunk areas add up to the globe's. Shared borders and lines are the same to the last bit whichever chunk is made first. Run at the equator, 45, 60, and 80 degrees, 50 and 1 km from a pole, and at it |
| Edges | Lines bend no more at a border than elsewhere, traced areas match their amounts, and river widths are true |
| Side and circle tests | Compared with unlimited-size whole numbers, on random and nearly-in-line points, at the largest planet |
| Nav and sight | The existing suites on places, and the prototype's cases, across a pole too |
| Anywhere is the same | One scenario played at the landing and again elsewhere |
| Buildings | One house built at 0, 60, and 80 degrees has the same walls, corners, and rooms, exactly |
| View | Screen to ground and back, and the drawing order, at several turns. A person checks how walls look turned |
| Poles | A manual scenario, at both poles. Pan to the stop at the closest, default, and farthest zoom: the rock is near the top of the screen each time (the bottom at the south pole). Walk a colonist across. At 49 km, a floor, a wall, a piece of furniture, and a field are each refused with "the ground is unbuildable"; at 51 km each is allowed. Drop a crate at 49 km, then try to set it up: only the setting up is refused. A landing at 49 km is refused |
| Two bases | Begin two at 60 degrees, far enough apart to be out of line, and build until they meet: the join is allowed, and nobody can see or walk through a gap in it |

The "anywhere" test exists today as the translation gate (`GameTranslationGate.test.cpp` and its neighbours). It moves a scenario by whole chunks and asks for identical bits. On a globe no two spots lay out quite the same, so it changes:

- Inside a structure's own numbers, still identical.
- Positions of movers, equal within a small tolerance. A choice that sits right on a threshold may fall a tick apart.
- Things that break this, and that the test looks for: a tie broken by a hash of coordinates, taking the first match in a loop over a container keyed by place, and a key cut from a float by chopping off its end.
- Turning a scenario round the planet's axis by a quarter only swaps and flips the stored numbers, so exact tests must give identical answers there.

## 13. Order of work

The large change is split in three: places first (step 10), then nav and sight (step 11), then chunks (step 12). In between, `SheetMapping`, which already takes a spot on today's map to its place on the planet and back, is the one bridge between the parts that have moved and the parts that haven't. It is deleted in step 12.

The bridge works because it takes each corner across by itself, so neighbouring chunks still meet. Sizes are the catch. Today's map is life size at 45 degrees (`kLifeSizeCosine` in `WorldGrid.cpp`), which makes the planet 0.81 of life size at Quick Start: 0.707 divided by the cosine of its latitude, 28.69 degrees ([Landing Sites](./landing-sites.md), section 8). Step 9 makes it life size at the landing instead.

1. **North up.** The ground's y runs north today and the screen draws it downward, so the world shows upside down.
   - Changes: `SheetMapping`, the river, pond, and spawn code beside it, facing, dev coordinates, and the scenarios' recorded places. It was merged once and reverted, so the work can be brought back.
   - Proof: a map of the landing beside the globe; scenarios 14, 27, and 35.
   - Needs: this document approved.
2. **The view can turn.** Take salal v0.46.0. Give the camera a turn, and make drawing, sorting, clipping, and selecting follow it.
   - Changes: the files in section 7.2, and `WallView`.
   - Proof: a dev control sets a turn; walls, light, order, and box selection are right at several. In play the turn stays zero until step 10.
   - Perf: the game's views with no turn and with a small one, against main.
   - Needs: 1.
3. **Smooth water.** Water becomes an amount, the shore is traced from it, and kept points are picked by their own numbers (section 2.4). The yes-or-no water tile stops being the source.
   - Changes: `GeneratedWorldSampler`, `ChunkSampleResult`, `TerrainPolygonBuilder`, `TilePostProcessor`, `ApronField`.
   - Proof: the seam tests; the shore, river, and fording scenarios.
   - Perf: chunk generation.
   - Needs: nothing. The world's shores move.
4. **Smooth land edges.** The same for sand, mud, grass, and the rest.
   - Changes: `SurfaceField`, `land.glsl`, `TileBiomes`, and placement's reading of them.
   - Proof: the shader and the CPU still agree (`SurfaceFieldGolden.test.cpp`); scenario 9.
   - Perf: the ground's drawing.
   - Needs: 3, and the ground texture question answered.
5. **Measure the new ground.** Build the row mesh and its tracing as library code with tests, fed by the real amounts of steps 3 and 4, and time a chunk of it against today's.
   - Changes: new files in `libs/world/world/chunk/`. Nothing in the game calls them until step 12.
   - Proof: the ground tests in section 12.
   - Perf: time and memory to make one chunk, for forest, river, and shore. If it's far worse than today, stop and rethink. Steps 1 to 4 are worth having either way.
   - Needs: 3 and 4.
6. **Any number of neighbours.** Every caller that counts on eight neighbours, or on square chunks lining up, asks for a list and for distances instead.
   - Changes: `WorldGrid`, `ChunkHold`, `ChunkManager`, `PlacementExecutor`, `SpatialIndex`, `AgentSpatialHash`, `PointIndex`, `ColliderEntityIndex`.
   - Proof: nothing in play changes; scenario 38.
   - Needs: nothing.
7. **Each structure keeps its frame.** Walls and floors move into their structure's own millimetres, with a stored frame.
   - Changes: `StructureFrame`, `ConstructionWorld`, `SnapEngine`, `ConstructionValidator`, and what reads outlines from them.
   - Proof: the construction suite; scenarios 3, 4, 16, 20, 26, and 30.
   - Needs: nothing. All of today's frames have the same axes, so two structures that meet are merged by an exact shift. Merging frames that are turned waits for step 10.
8. **Geometry on places.** The exact tests, the mesh, routes, and sight are written once and work for flat points and for places.
   - Changes: the `libs/geometry` files in section 6.
   - Proof: existing suites pass on flat points; the prototype's cases, and everything it left out, pass on places.
   - Perf: the nav and sight benchmarks (`PatchableMesh.bench.cpp`, `NavMesh.bench.cpp`, `Visibility.bench.cpp`), flat against main, and places against flat.
   - Needs: the circle test's width answered.
9. **True metres, on today's chunks.** The map is life size at the landing. Rivers, ponds, noise, and plant density are worked out in true metres from the place on the planet.
   - Changes: `WorldGrid::planet` takes the landing's latitude as well as the radius, from `GameLoadingScene` and `LandingSiteSurvey`. `RiverNetwork2D`, `PondNetwork2D`, `Lattice`, `LatticeNoise`, `TileNoiseLattices`, and placement.
   - Proof: river widths and plant density measured on the planet, at the landing and far from it; landings at several latitudes. The world changes, so recorded places are taken again.
   - Perf: chunk generation, and the ground's drawing.
   - Needs: 1, 3, and 4.
   - Until step 12: the map's width comes in steps of 256 chunks, so the landing is life size to within 0.2% on an Earth-size planet and 2% on the smallest. Two landings at different latitudes lay the same valley out with slightly different chunks and plants. That bends rule 11 for a while, and it sets aside an old ruling to keep 45 degrees "for now" (section 15).
10. **Places.** A position becomes three numbers. Movement, collision, holds, and buildings work on true ground, and the view turns for real.
    - Changes: the insides of `WorldPoint`, `Frame`, and `WorldGrid`; the stored structure frames; `PlaceKey.h`; `RenderFrame`; dev coordinates. Chunk data is taken across through `SheetMapping`. Nav and sight stay flat for now, and read places through the one conversion each already has (`NavCoords.h`, `SightPoints.h`).
    - Proof: the building, view, and "anywhere" tests of section 12; the full set of scenarios.
    - Perf: finding a place's chunk, which becomes more than a division, and frame time.
    - Needs: 2, 7, and 9, and a way to merge two frames.
    - Until step 11: nav's distances are off by the map's stretch, about 1% for each 100 km north or south of Quick Start on an Earth-size planet, and ten times that on the smallest. Gaps near the landing are safe, since walls stand at least 0.8 m apart and a colonist needs 0.7 m (`constraints.xml`). Far enough north or south, a base could have its narrow gaps misjudged.
11. **Nav and sight on places.** The nav mesh and the seen area hold millimetre places.
    - Changes: `NavCoords.h`, `SightPoints.h`, and their callers, `RouteQueue`, `NavInputBuilder`, `GeometryIndex`, `NavigationSystem`, `VisionSystem`, and `VisibilityCoverRenderer`. `Period.h` and nav's flat form are deleted.
    - Proof: the nav and sight tests of section 12; scenarios 13 and 14.
    - Perf: routes, patches, and sight in the game.
    - Needs: 8 and 10.
12. **Chunks.** Chunks become bands and shares of the globe, holding the ground of section 2. `Sheet` and `SheetMapping` are deleted, and with them the map's life-size latitude and the bridge.
    - Changes: `ChunkCoordinate`, `Chunk`, `WorldGrid`, the samplers, `TerrainPolygonBuilder`, `RenderTiles`, `ChunkRenderer`, and placement's chunk offsets.
    - Proof: the ground and edge tests of section 12; the full set of scenarios. The world changes again, so recorded places are taken again.
    - Perf: loading, chunk memory (section 9.4), and frame time.
    - Needs: 5, 6, and 11.
    - The edge: the world still ends at 60 degrees. That edge is the map's last row today. From step 10 it is a latitude that `WorldGrid` holds, and movers, the camera, the building tools, and landing all ask it.
13. **The poles.** Delete the 60 degree edge. The landing refusal beside it (`LandingSite.h`, `kJoinLineMarginRows`) becomes one for the unbuildable ground. Add the pole chunk, the pan's stop, the unbuildable ground, and the Polar Rock.
    - Changes: `WorldGrid`, `WorldCamera`, `ConstructionValidator` and the placing checks, `LandingSite`, scenario 27, and the rock's asset.
    - Proof: the pole tests and the pole scenario.
    - Perf: the view at the pan's stop.
    - Needs: 12.

Step 10 is the largest. About 210 source files name `WorldPoint`, but most only take the gap between two places or work in a frame, and keep doing so. About 30 ask a place for its chunk, and those cross the bridge.

Movement and buildings can't be split into two steps. A colonist and the wall that stops him have to be measured in the same metres.

Perf checks follow the rules in [Testing](../testing/README.md). No target numbers are set here, because nothing has been measured.

## 14. Open questions

**For Kevin**

1. While the change is under way (steps 9 to 11), may the same valley look a little different from one landing to another?

**For the build to answer**

2. Whether movers keep the finer form of a place (section 3). Before step 10.
3. How the circle test gets its answer when 128 bits isn't enough. Before step 8.
4. How long a chunk of the new ground takes to make, and what it weighs. Step 5.
5. Whether nav and sight on places are fast enough. Step 8.
6. How far the smooth edges reach the ground textures. Before step 4. If it changes the look, Kevin sees it first.
7. How far one structure may stretch. Step 7.
8. Whether the largest planet, ten Earth radii today (`WorldCreatorModel.cpp`), stays. Both forms of a place fit 64 bits there. The circle test is what might not.
9. Pieces of two structures that touch are rounded separately, and can miss each other by about a millimetre. Nav and sight must not see a gap or an overlap there. Step 8.
10. How two structures' frames become one without leaving gaps, when one is turned a hair from the other. Before step 10.

## 15. Historical addendum

The earlier version of this document is in this file's history. The development log and some code comments cite its numbers, so what they need is here.

### 15.1 Kevin's earlier rulings that still hold

- **1.** "We need to handle a building or a player controlled entity on the other side of the world. So we need a system that scales globally with no precision drop." Where gameplay happens, the chunk is made, loaded, and simulated.
- **4.** Two far colonies are both fully alive at once.
- **5.** One continuous world that a colonist could cross on foot.
- **6.** Walking east brings you back from the west: "Yes, from the start".
- **7.** The same valley whichever landing reaches it: "Yes, the planet decides".
- **8.** What keeps far ground alive is ruling 1's last sentence.
- **10.** "But the goal is to eventually have poles covered".
- **11.** A 100 by 100 box looks the same everywhere, close to the poles too.
- **26.** "Memory management and paging to disk can come later." No limit on far places.
- **30.** Sight takes the outlines of placed things from nav, exactly as nav has them.
- **31.** What lands near a chunk border may change: "Accept, changes are ok".
- **32.** "straight seams are unaccptable, as are kinks at the borders". What has been seen is one mesh.
- **33.** "things can change if its a fix or more correct. we're not avoiding change, if that change is an improvement."
- **37.** Placed things are stored inside their chunk: "Just do it now."
- **38.** The planet's hex count is as high as time and memory allow; 4096 today.
- **41.** North at the top of the screen: "yes".
- **48.** "lets just have a single global time. timezones in the real world are awful. and buggy!"

Ruling 28, "Keep 45 for now", holds until step 9. Rulings 9, 14, 27, 29, and 43 were about the old layout. Ruling 42's north always up stays; its slowed turn near the pole doesn't. Build choices 19, 21, 34, 36, 39, and 40 still hold, in sections 5.1, 8.1, 9, and 10.4.

### 15.2 Old section numbers

| Old | Now |
|---|---|
| 1 | 1; its rule 11, square chunks, is replaced by 2.2 |
| 2, 2.1 to 2.4 | Nothing. The built map goes in section 13, steps 10 to 13 |
| 2.5 | 2.2 |
| 2.6 | 5 |
| 2.7, 2.8 | 2.4 |
| 3, 3.1 | 3, 3.2 |
| 4 | 4 |
| 5 | 5.1 |
| 6, 6.1, 6.2 | 6 |
| 7, 7.1 | 7 |
| 8 | 8.1 |
| 9 | 9 |
| 9.1 | 10.1 |
| 10 | 10.4, and 12 for the tests |
| 11 | 10.2, 10.3 |
| 12 | 11 |
| 13 | Nothing. Its steps 1 to 18 are built, and 19 is replaced by section 13 |
| 13.1 | 6 |
| Decisions | 15.1 |
