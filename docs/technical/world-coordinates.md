# World coordinates: flat ground on a round planet

**Status:** waiting for Kevin's approval. Nothing in sections 2 to 8 is built in the game. Section 9 is built.

**Companions:** [Terrain Polygons Architecture](./organic-terrain/terrain-polygons-architecture.md), [Nav Mesh: One Mesh, Variable Resolution](./nav-mesh-variable-resolution.md), [Building & Construction Architecture](./building-construction-architecture.md), [Player Visibility](./player-visibility.md), [Wall look](../design/game-systems/world/wall-look.md), [Landing Sites](./landing-sites.md), [Chunk Management System](./chunk-management-system.md), [3D to 2D Sampling](./3d-to-2d-sampling.md)

The game is a flat picture seen from straight above. The planet under it is round. This document says how the two fit, so that a walk is as long as it looks, a house is the same size everywhere, and a colonist can walk to the pole and past it.

How to read it:

- **Stated** is a rule in Kevin's own words. **Agreed** is something put to him that he said yes to. **Ours** is our reading or our proposal, and he hasn't ruled on it. Anything unmarked is ours.
- **Prototype** was shown in a small test outside the game. **Proof** was shown in one of two throwaway branches of the game's own code: chunks of new ground drawn side by side, and a colonist walking on places. Section 12.1 says what they faked.
- **Open** is not decided. Section 14 collects those.

---

## 1. Rules

1. **Walking distances are true at every latitude.** (Stated) A lap round the planet near a pole is a short walk. A lap at the equator is a very long one.
2. **North is always up.** (Stated: "I thought we always have north up".) So the ground turns under the camera near a pole. (Agreed by eye; section 7.1)
3. **The ground has no grid, no joins, and no special latitudes.** (Stated) It is one mesh over the whole planet. A player finds no line where the ground changes.
4. **Chunks are only a way to group memory.** (Stated: "chunks are just a memory optimization".) Nothing in play can tell where one ends.
5. **Things have fixed real sizes.** (Stated: "doors are fixed sizes".) A door, a wall, a tree, and a colonist are the same size at the equator and beside the pole.
6. **A colonist who walks off one side of the screen does not come back on the other.** (Stated) The screen shows the real ground round the camera, once.
7. **Nothing can be built within 50 km of either pole.** (Stated: "the ground is unbuildable", and "50km is fine".) Furniture and fields count, the player can't land there, and colonists can walk there and drop things. (Agreed)
8. **A Polar Rock, slightly funny, stands at each exact pole.** (Stated) The camera stops short of it, with the rock near the edge of the screen at any zoom. (Agreed) It is about 2 m across, plain grey so that its name is the joke, solid, and there for good. (Ours)
9. **What the planet has at a pole is what is there.** (Stated: "sample it at the exact top and bottom of the globe".) It may be ice, tundra, a lake, or open sea.
10. **There is one time for the whole planet.** (Stated) Walking east never changes the clock.
11. **The planet decides the ground.** (Agreed) A valley is the same valley whichever landing reaches it.
12. **Far places are as alive and as exact as near ones.** (Stated) A colony and an outpost on the far side both run at full detail, watched or not. The camera has no effect on the simulation.

## 2. The ground

### 2.1 The mesh

The ground is triangles between points about a metre apart.

- Points lie in rows. Row `k` is `k` metres from the equator, measured along the ground.
- A row has as many points as its circle is metres round, to the nearest whole number. Rows get shorter toward the poles, as the planet's do.
- Triangles join each row to the next with no gaps, even though one row has a few points more than the other. Whole-number sums pick which points join, so every machine gets the same triangles.
- The last row before a pole has at least 3 points. It closes on one point at the pole, under the rock.

The rows only say where the ground is sampled. No edge, texture, wall, or path shows them.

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

A shore should curve like a shore, with no stair steps and no sign of the rows underneath. That works when the ground knows how much of something is at each point, because the edge can then run anywhere between two points.

- Each mesh point holds nine amounts, one for each land surface: mud, sand, dirt, four grasses, rock, and snow. Mud needs one of its own. Worked out as whatever the others leave, slivers of it show between two other grounds.
- The sea is an amount too, and its shore is traced where the amount passes its threshold.
- **Rivers and ponds stay drawn outlines,** as they are today. A thin river held as an amount runs dry between points. The outlines are joined with the sea's into one, so a river mouth has no line across it.
- Three grounds can meet at a sharp corner, and the proof shows it as a hard point. Whether that looks worse than today is judged in section 13, step 6.
- An amount is a function of the place alone. Two chunks work out the same value for a shared point.
- Noise is worked out on rows counted from the equator, each cut into a whole number of cells round the planet. Wide waves are sampled every 2 or 4 m and blended. Fine ones are worked out only near an edge. That took a chunk from 7.1 to 7.7 million samples down to 1.1 to 2.1 million. (Proof)

Today the game goes the other way. Tiles say water or not, and the shore is rebuilt from a blurred copy of those tiles (`TerrainPolygonBuilder.h`, `isBiomeWater`). Land edges do the same with each tile's surface (`SurfaceField.h`).

**What the player notices:** land edges look a little different. Kevin approved them on a prototype page ("Lgtm").

### 2.4 Lines that match across a border

A traced line is smoothed, thinned, and cut at kept points. Both chunks must keep the same points.

- Each point on a line gets a number worked out from where it is, and is kept when its number beats those of the points near it on the line. Both chunks work out the same numbers. Today the kept points are where the line crosses a 16 m lattice (`TerrainPolygonBuilder::kPinLatticeMm`).
- Each chunk reads about 22 m past its edge, so it sees all of the line that matters. Today it reads 20 m (`kApronTiles` in `ChunkCoordinate.h`).
- Shorelines are thinned to 10 cm in the game today (`kRingSimplifyEpsMm`). Short straight pieces show when the view is under 10 m wide. The prototype thinned land edges to 1 cm, which didn't show.

**Prototype:** every piece of line two chunks shared was the same to the last bit, corners where three chunks meet included. Lines bent no more at a border than anywhere else.

### 2.5 What the ground is drawn from

Everything the ground's shader reads is a square lattice fitted to a square chunk today. All of it changes to rows and cells tied to the place on the globe, never to the chunk:

- The hex cells that mix the ground textures ([Ground Textures](./ground-textures.md)). Tied to the chunk, the pattern breaks at a border.
- `RenderTiles.h`, which says what each tile paints. The nine amounts take its place.
- `GroundMacro`, the large-scale colour.
- `TerrainDistanceField`, the distance to shore.

The CPU gives the shader a table of the chunk's rows, because a shader's floats can't hold a place.

**Proof:** a shore, a stream and its mouth, mud, sand, grass, and rock were drawn over a corner of three chunks at 60 degrees on two planet sizes, and at 51 km from a pole. Dry ground was drawn right round the rock.

### 2.6 Cost

**Not yet timed on an idle machine.** Every timing so far was taken with other work running, so none is a finding. Under that load the new ground's shader took about twice today's time at the closest zoom, which is unconfirmed.

Sizes don't depend on load. What a chunk hands the renderer is 2.6 MB on dry land and 7.6 to 8.5 MB with water. Today's is 0.8 MB, and 5.5 to 6.1 MB with water.

**Stop rule:** if a chunk of new ground takes over 5 times as long to make as today's, and there is no clear way down, stop and rethink the ground. Section 13, step 3 settles it before anything is switched.

## 3. Places

A place is three whole numbers of millimetres: how far it is from the planet's centre along three fixed axes. Everything uses that one form, from a colonist to a wall's corner.

- The pole is an ordinary place. So is longitude 0. Nothing wraps, and there is no map scale to divide by.
- Equal places have equal numbers. One function makes every place, because a spot of ground can round to more than one set of three numbers.
- Measuring a place in a frame and laying it down again can move it 1 mm. Doing that over and over doesn't creep. (Proof)
- **A mover carries what rounding left out,** under a millimetre, from one step to the next. A step is about 33 mm, so without it a colonist walks up to 2% too fast or too slow depending on which way he heads.
- Height is not part of a place. The game is flat.

Today a place is two numbers of nanometres on a flat map (`WorldPoint.h`).

**What the player notices:** nothing, which is the point. A wall on the far side of the planet goes up like one at the landing.

### 3.1 Straight, left, and right

- **Straight** means straight on the ground: the shortest line on the globe. Walls, sight lines, and walks all use it.
- **Which side of a line is a place on?** This is how the game knows a colonist is inside a wall or out. Nav, sight, and building must all give the same answer, so it is worked out in whole numbers with no rounding. They fit the game's 128-bit ones (`libs/geometry/core/Int128.h`) on every allowed planet size.
- **Is a place inside the circle through three others?** The nav mesh asks this to pick well-shaped triangles, and to pick the same ones every time. Places sit a hair above or below the true globe, and the sum has to allow for that.

The circle test fits 128 bits too, when everything is measured from the place asked about. With `d` that place, `A`, `B`, and `C` the other three less `d`, and `R` the planet's radius, take the sign of:

```
(R^2 - |d|^2) * det(A, B, C) - |A|^2 * d.(B x C) - |B|^2 * d.(C x A) - |C|^2 * d.(A x B)
```

Negative means inside, when the three run counter-clockwise seen from above.

On the largest planet the worst case takes 121 bits for places up to 1 km apart on each axis, and 128 at 3 km. So a nav patch there is kept to about 2 km across. (Proof: checked against wider whole numbers at 60 degrees, near a pole, and at it, on planets of 0.1, 1, and 10 Earth radii.)

### 3.2 Rules for code

- Don't average places, or take a box of latitudes and longitudes. Work in a frame (section 4).
- Don't round places into a frame and then ask which side one is on. In a prototype, two frames 360 m apart disagreed a third of the time about a point that had been rounded onto a wall. Ask the exact question of the places, or stay in one structure's own numbers.
- A float holds a gap between two near things. It never holds a place, and a far place is never rebuilt from a place plus a float gap. Keep the place.
- A new corner (a crossing, a mitre, a path corner) is an input corner plus a rounded difference. Never round a frame's coordinate to make one: two frames would put the same crossing a millimetre apart.
- An east-west gap only means something with the spot it was measured from, because north isn't quite the same way at two spots.
- Three places in a line on a flat plan are not quite in a line once rounded. Section 5 says what that does to walls.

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
- **Walls that touch must be joined before they are rounded.** Where one wall ends against the middle of another, rounding can leave a gap or an overlap of a millimetre or a little more, and sight would see through the gap. The proof put every touching corner into the edge it touches first, and nav had no gap. Sight needs the same, or a filled seam.

**What the player notices:** a 100 m wall is 100 m anywhere, and a square room is square. Two houses begun apart are each square to north where they stand. At 60 degrees that difference is far too small to see. At 50 km from a pole, houses 100 m apart are 0.1 degrees out of line, or 2 cm over a 10 m wall.

Two bases begun apart may grow into each other, and the join is never refused for the way they face. One may be a hair out of square with the other. (Agreed)

**Open:** how their two frames become one without leaving gaps. Nobody has tested it.

### 5.1 What each system stores

| Data | Stored as |
|---|---|
| Colonists and animals | A place, and what rounding left out |
| Move targets, path corners, task targets, the colony's home, items, furniture | Places |
| Speeds, radii, sight distance, tolerances | Metres |
| Trees, rocks, and loose plants | An offset inside their chunk's own flat frame |
| Remembered places, claims, removed things | A key cut from the place at 10 cm, with the kind of thing |
| Lookups of near things | Cubes of space |
| Shorelines, rivers, and ponds | Lines held by their chunk |
| Walls, floors, doors, and rooms | The structure's own millimetres, with its frame |
| The nav mesh and the seen area | Places |
| The camera | A place and a zoom. North up is worked out, not stored |

## 6. Nav and sight

There is one nav mesh for the planet, as now. Only movers make it, and it never unloads.

- Its corners are places. A patch, a route, or a look works in a frame at its own subject and asks its exact questions of the places.
- A route is the shortest on the ground. A long one curves on a map of the planet, as a flight does.
- A box round a group of places is a box in space, made a little larger, because the ground bulges between two far points.
- Sight lines are straight on the ground.
- What colonists have seen is one mesh for the whole planet too, never cut by chunk. (Stated: "straight seams are unaccptable, as are kinks at the borders".)
- `Arrangement`, which cuts lines where they cross, rounds each crossing. Its proof that the cutting ends, and never crosses itself, was written for whole numbers on a plane. It has to be done again for places.

**What the player notices:** near a pole a colonist walks over the top when that is shorter, passing the rock on one side.

**Prototype:** corridor widths, routes, and sight ran on places at 60 and 80 degrees; 50, 10, and 1 km and 100 m from the pole; and across it, on planets of 0.1, 1, and 10 Earth radii.

**Proof:** the game's own mesh building, corridor widths, and route search, moved to places, gave the same routes as today's flat mesh on the same ground, from 60 degrees to the pole, on 0.1 and 1 Earth. A colonist walked them round trunks, walls, and through doors.

**Not proven:** a mesh that grows chunk by chunk and is patched as things change (the proof built each one whole), ground outlines that overlap, routing by what a colonist believes, connected-area labels, sight in the game's code, and speed. The first is the biggest, so it comes early (section 13, step 4).

**What changes.** In `libs/geometry`: `core/Vec2i64.h`, `core/Period.h` (deleted), `predicates/Predicates.cpp`, `triangulation/ConstrainedDelaunay.cpp`, `arrangement/Arrangement.cpp`, `visibility/`, and in `nav/` `PatchableMesh.cpp`, `NavMesh.cpp`, `BoxGrid.h`, `CorridorWidth.h`, and `PathQuery.cpp`. In the game: `WorldPoint`, `libs/sim/nav/NavCoords.h`, `libs/sim/vision/SightPoints.h`, `NavigationSystem.cpp`, and `MovementSystem.cpp`.

## 7. The view

The screen shows the true picture from straight above the camera. A metre is the same size across the whole screen, and north is up at the middle of it.

### 7.1 The view turns

North stays up, so the ground has to turn a little under the camera as it pans east or west. Picture walking round a pole with north always ahead of you: the ground swings round as you go. Far from a pole it is the same thing, only too slow to see. (The turn is the distance panned, divided by the planet's radius, times the tangent of the latitude.)

| Camera at | Turn for each km panned, Earth size | Smallest planet |
|---|---|---|
| 30 degrees | 0.005 degrees | 0.05 degrees |
| 60 degrees | 0.016 degrees | 0.16 degrees |
| 80 degrees | 0.05 degrees | 0.5 degrees |
| 50 km from a pole | 1.1 degrees | 1.1 degrees |
| 1 km from a pole, inside the unbuildable ground | 57 degrees | 57 degrees |

**Accepted by eye** (Agreed, 2026-12-22 and 2026-12-23). Kevin's plan had been that "I wasn't planning on rotating the camera or view at any point." On the prototype page he said of the turn beside the rock: "looks good. i certainly notice the percieved rotation up by the pole, but that makes sense logically". After the walkable proof, with example buildings and stand-in trees: "wow, that looked better than I thought." So the rock stays on screen, and the ground swings round it.

**North is up at the middle of the screen only.** Every line north runs to the pole, so toward the left and right edges north leans in:

| Camera at | North at the left and right edges leans by |
|---|---|
| The pan's stop, with the rock 48 px from the top of a 16:9 screen | About 62 degrees, at any zoom |
| 50 km from a pole, zoomed all the way out (2 px per metre, 768 m to the edge) | 0.9 degrees |
| 50 km from a pole, at the default zoom (24 px per metre) | 0.07 degrees |

**What turns and what doesn't.** Trees, plants, and people stand upright on the screen, with their feet fixed to the ground, and are drawn in order of height on the screen. The ground's painted texture turns with the ground, and so does anything built square.

**What the player notices:** at most latitudes, nothing. Nearer a pole than 50 km the turn is plain to see, but no base can be there to swing about. Following a colonist who walks close past the rock spins the view about 145 degrees or more within 18 m of walking.

### 7.2 What has to change to draw it

Walls, trees, and people are drawn standing up the screen. Their faces, light, shadows, and front-to-back order all follow the screen ([Wall look](../design/game-systems/world/wall-look.md)). They must stay right in a view that has turned.

This code assumes no turn:

- `WorldCamera` (`libs/world/world/camera/`): screen to ground and back, panning, and the visible area.
- `RenderFrame` and `WorldDepthSort` (`libs/assets/assets/placement/`). The sort orders things by the ground's y.
- `ChunkRenderer`, which clips each chunk to an upright box, and `BakedChunkRenderer` and `VisibilityCoverRenderer` (`libs/world-view/world/rendering/`).
- Box selection (`apps/world-sim/scenes/game/world/selection/SelectionSystem.cpp`).

The cedar renderer has a camera turn from its v0.2.0, and a way to keep baked plants upright under it. salal brings that cedar from its v0.46.0, and main is already past it.

Wall drawings are built for one direction of the screen, so they are rebuilt once the view has turned too far from it. The proof rebuilt them every quarter of a degree. How far is too far is judged on screen in section 13, step 8.

What stays true of the renderer: it is handed small numbers. Each frame is drawn from an anchor near the camera, and cached chunk data is measured from its own chunk.

### 7.3 Near the pole

- The pan stops short of the rock (Stated: "to make sure that north was always up"), and the stop follows the zoom. (Agreed) At the stop the rock sits near the top of the screen at the north pole, and near the bottom at the south pole.
- Zooming in at the stop lets the player pan a little closer. Zooming out there moves the camera back.
- The view never crosses the pole, so the stop hides the ground beyond the rock, all but a strip. To see it, the player pans round or jumps to a colonist there.

## 8. World features and the poles

### 8.1 Features

- No feature knows a pole exists. Rivers, ponds, woods, and plant density are laid out in true metres on the globe.
- A river 20 m wide is 20 m wide everywhere. A wood has as many trees to the hectare at 70 degrees as at 10.
- What a chunk holds is a function of the planet and the seed. It never depends on which neighbours are loaded. Each candidate tree has its own random draws, so removing one moves no other. A rule that reaches over a border is tested against what the neighbour would try to place, which the chunk works out for itself. This is built today; the border strips have to take any number of neighbours.

Today rivers and ponds are laid out on the flat map (`RiverNetwork2D.h`, `PondNetwork2D.h`), and noise reads lattices fitted to its width (`Lattice.h`).

### 8.2 Only at the pole

- **The rock.** One at each pole, solid. Nothing else spawns on it. It should never go away, because the exact pole is the one place with no north for a colonist to stand by.
- **Water.** If the pole is sea or a lake, the rock stands up out of it. No river runs through the exact pole. In open sea the ground round the pole stays unexplored, so the player never sees the rock unless someone gets close enough to. Nobody can today, because colonists don't cross deep water.
- **The unbuildable ground.** It is everything within 50 km of a pole, measured along the ground. The tools refuse there as they refuse water, with "the ground is unbuildable". Floors, walls, furniture, and fields are all refused. (Agreed) Anything the world makes that looks built stays out of it too.
- **Walking there.** Colonists can walk anywhere in the unbuildable ground, up to the rock, and can drop things. (Agreed) A crate can be put down there like anything else a colonist carries. Setting it up is refused.
- **Landing there.** The player can't. (Agreed) This takes the place of today's refusal near 60 degrees, which goes with the edge there (section 13, steps 12 and 13).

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

Every one has 2.51 MB of ground in it. The switch in section 13 changes that part, so the table is measured again in step 14.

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

A place only means something with its planet's radius. The radius and the row and band sizes are saved as part of the planet. A structure saves its frame with it, since the frame can't be worked out again from its walls. There are no saves yet, so nothing converts an old one.

### 10.4 Dev tools

- A dev coordinate is an anchor and an offset in metres ([Testing](../testing/README.md), Coordinates). The offset runs east and north today, and east and south from step 1 of section 13.
- The chunk anchor becomes a band and a number. `latlon` starts to work.
- State views print a place as its chunk, its metres in that chunk, and its offset from the landing.
- Test scenarios keep reading the same, because they measure from the landing.

## 11. Options weighed

- **An equal-width map, with separate maps for the poles.** Rejected. (Stated: "thats completely broken and wrong. unacceptable.") On a map with equal-width rows every lap round the planet is the same length, so a short walk round a pole becomes as long as one round the equator. The separate maps move that problem and add join lines.
- **One kind of ground under each pole, made so by world generation.** Obsolete. Kevin asked about it for a layout that squeezed the ground at a pole. This one doesn't, and rule 9 says the planet decides.
- **A square grid of samples for each chunk, on its own flat patch, with shared borders pinned.** Not chosen. It would keep more of today's code. But nobody tested whether lines kink at the borders, and it breaks the no-grid rule.
- **A cube's six faces.** Not chosen. It has edges and corners where the ground's layout changes, which is what the rules forbid.
- **Latitude and longitude as the stored place.** Not chosen. Longitude jumps at one line and means nothing at a pole, so every reader would need a rule for both.
- **Doubles for the three numbers.** Not chosen. They are fine enough. But places are also used as names (what a colonist remembers, what has been picked), and the nav mesh needs exact answers. Whole numbers give both.
- **A second, finer kind of place for movers.** Not chosen. Carrying what rounding left out does the same job, and the proof's walks came out right.
- **An origin that follows the camera.** Not chosen. It serves one place, and two far colonies are both live here.
- **Turning the view with the ground, so that it never swings.** Rejected, because north is always up. (Stated)

## 12. How each part is tested

| Part | Test |
|---|---|
| **Walked distance** | A colonist walks measured lengths east and north, and a 628 m lap, at 0, 60, and 80 degrees and 100 m from a pole. The time and the length match the globe within a part in a thousand. **Today's map must fail this test,** or it isn't testing anything |
| Ground | No gaps and no overlaps, and chunk areas add up to the globe's. Shared borders and lines are the same to the last bit whichever chunk is made first. Run at the equator, 45, 60, and 80 degrees, 50 and 1 km from a pole, and at it |
| Edges | Lines bend no more at a border than elsewhere, traced areas match their amounts, and river widths are true |
| Side and circle tests | Compared with unlimited-size whole numbers, on random and nearly-in-line points, at the largest planet |
| Nav and sight | The existing suites on places, and the prototype's cases, across a pole too. A mesh grown chunk by chunk gives the routes of one built whole |
| Touching walls | Nobody sees or walks through a join, at any angle |
| Anywhere is the same | One scenario played at the landing and again elsewhere |
| Buildings | One house built at 0, 60, and 80 degrees has the same walls, corners, and rooms, exactly |
| View | Screen to ground and back, and the drawing order, at several turns. A person checks that turned walls look no worse than today |
| Poles | A manual scenario, at both poles. Pan to the stop at the closest, default, and farthest zoom: the rock is near the top of the screen each time (the bottom at the south pole). Walk a colonist across. At 49 km, a floor, a wall, a piece of furniture, and a field are each refused with "the ground is unbuildable"; at 51 km each is allowed. Drop a crate at 49 km, then try to set it up: only the setting up is refused. A landing at 49 km is refused |
| Two bases | Begin two at 60 degrees, far enough apart to be out of line, and build until they meet: the join is allowed, and nobody can see or walk through a gap in it |

**What the proof measured.** At 2 m a second, a 628 m lap 100 m from the pole takes 5 min 14 s. The same lap at 60 degrees takes the same time. Today's map makes the lap at the pole 28,312 km long, and the one at 60 degrees 889 m.

The "anywhere" test exists today as the translation gate (`GameTranslationGate.test.cpp` and its neighbours). It moves a scenario by whole chunks and asks for identical bits. On a globe no two spots lay out quite the same, so it changes:

- Inside a structure's own numbers, still identical.
- Positions of movers, equal within a small tolerance. A choice that sits right on a threshold may fall a tick apart.
- Things that break this, and that the test looks for: a tie broken by a hash of coordinates, taking the first match in a loop over a container keyed by place, and a key cut from a float by chopping off its end.
- Turning a scenario round the planet's axis by a quarter only swaps and flips the stored numbers, so exact tests must give identical answers there.

### 12.1 What the proofs faked

- The ground was scripted, not read from a generated planet. It had one stream and one pond, with no rivers joining and no wide river.
- Each site had one nav mesh, built whole. Nothing grew or was patched.
- The colonist only walked. There were no needs, no tasks, no sight or unexplored ground, no saving, and no HUD.
- The buildings and trees at the rock were pictures, and he walked through them. The house and the forest he walked round were real outlines, at 51 km from the pole and at 60 degrees.

## 13. Order of work

The proofs answered whether the design works. What is left is cost, chunk-by-chunk nav, real world generation, and a lot of files.

Kevin, 2026-12-22: "The game is pre release. There are no saves and it's never run off my computer. You can break main if it's the fastest path forward. Things do not need to look the same at all, so long as they don't look worse." So no step exists to carry the old map along or to keep the picture the same.

1. **First, what could still sink it** (steps 1 to 5), ending with a colonist walking round a pole in the real game.
2. **Then the lanes, side by side** (steps 6 to 11), each building its final form.
3. **Then one switch** (steps 12 to 14) on a shared branch, `round-planet`. Kevin looks as soon as the game runs, before it is tidied.

Steps 1 to 11 merge to main as they are done. New code goes into `globe` folders that the game doesn't call yet, and what changes in place is already in its final form. The switch gets a branch because it leaves the game not building for a while, and other sessions and the nightly timing run on main.

### 13.1 Who does what, side by side

A file belongs to one lane, and no two lanes write the same file. The tests beside a file go with it. A lane that needs a change in another's file asks for it. Steps 1 to 5 are finished before the lanes start, so they are free to touch any of these.

| Lane | Steps | Files it owns |
|---|---|---|
| Ground | 6 | `libs/world/world/globe/`, `libs/world-view/world/rendering/globe/`, and `libs/world/CMakeLists.txt` |
| Water | 7 | `libs/worldgen/worldgen/globe/`, and `libs/worldgen/CMakeLists.txt` |
| View | 8 | `libs/world/world/camera/`, the rest of `libs/world-view`, `RenderFrame`, `RenderContext.h` and `WorldDepthSort` (`libs/assets/assets/placement/`), `SelectionSystem`, `WorldPointer`, `TerrainPolygonOverlay`, `CameraCommand`, `GameScene.cpp`, and the walking scene of step 5 |
| Buildings | 9 | `libs/sim/construction`, and `apps/world-sim/scenes/game/world/construction/` |
| Callers | 10 | `libs/world/world/coordinates/`, `Chunk`, `ChunkHold`, `ChunkManager`, `libs/sim/ecs`, `libs/sim/queries`, and the rest of `libs/assets` and `apps/world-sim` |
| Geometry | 11 | `libs/geometry` |

Nobody writes `libs/sim/nav`, `libs/sim/vision`, or the rest of `libs/world` and `libs/worldgen/worldgen/sampling` before step 12. Other work stays out of those, and out of the mesh, route, and sight folders of `libs/geometry`, from step 4 on, because their copies in `globe` would miss it. A fix that can't wait goes into both.

**Agreed before the lanes start,** in step 2:

- **Places.** The one form, the one function that makes it, and what a mover carries.
- **Axes.** In every frame x runs east and y runs south, as the screen does.
- **What the ground answers.** At a place: the surface, the biome, whether it is water, and how far the water is. Only three files outside `libs/world` read a chunk's tiles today: `GameScene.cpp`, `AsyncChunkProcessor.h`, and `ChunkRenderer.cpp`.
- **What the map answers.** The chunk a place is in, the chunks near a place, a chunk's neighbours as a list, a chunk's own frame, and the cube of space a place is in. Nobody outside `libs/world` reads a chunk's column or row.
- **What buildings answer.** `ConstructionWorld` keeps handing out corners as places, whatever it stores. Its readers outside `libs/sim/construction` don't change.
- **One door each for nav and sight.** `NavCoords.h` and `SightPoints.h` stay the only way a place reaches them.

### 13.2 How much changes

- About 400 files name `WorldPoint` or `ChunkCoordinate`, a third of them tests. Most only pass a place along or take the gap between two.
- About 85 source files outside `libs/world` and `libs/worldgen` read the map's shape (a chunk's column or row, millimetres on the map, the wrap) and are changed by hand. Most of `libs/world` and `libs/worldgen` that does is replaced or deleted.
- The proof's nav maths on places is about 4,200 lines without its tests, mostly copied from today's. It left out patching, sight, and labels.

These come from searching for the names. The compiler gives the true list in step 12.

### 13.3 First: what could still sink it

1. **North up.** The ground's y runs north today and the screen draws it downward, so the world shows upside down. This was merged once and reverted (`9cbf8b22f`); bring it back.
   - Why first: it settles which way y runs, in about 150 files that every lane works in.
   - Proof: a map of the landing beside the globe; scenarios 14, 27, and 35.
   - **Kevin sees:** Quick Start with north at the top, matching the globe.
   - Needs: this document approved.
2. **Places.** Places, frames, and the side, circle, and crossing tests, written properly from the proof's. The agreements above are written out as function names.
   - Files: `libs/geometry/globe/`.
   - Proof: rounding, equality, and the exact tests of section 12, on every machine the checks run on.
   - Perf: the circle test over the calls of a real mesh build, against today's.
   - **Stop rule:** one wrong answer, or over twice today's time. Then step 4 waits for a better sum.
   - Needs: this document approved. It can run beside step 1.
3. **Time the new ground.** First the proof's ground as it stands, on an idle machine. Then a chunk whose amounts come from a real generated planet.
   - Files: `libs/world/world/globe/`, `libs/world-view/world/rendering/globe/`, and the part of `libs/worldgen/worldgen/globe/` that reads the planet at a place.
   - Proof: the ground and edge tests of section 12.
   - Perf: time and memory of an open land, a river, and a shore chunk, against the same three today (`BM_ChunkGenerate`, `BM_ChunkSampleAndGenerate`, `BM_TerrainPolygonBuilder`, `BM_TerrainDistanceField`, and `BM_ChunkMemory`); finding a place's chunk; and the ground's shader at every zoom.
   - **Stop rule:** over 5 times today's chunk cost with no clear way down, or over twice the 2.51 MB of ground a chunk holds today. Try once with the amounts held at points two metres apart. If that fails too, stop. Kevin chooses between paying the cost and the square samples of section 11.
   - Needs: nothing for the first timing; 2 for the rest.
4. **Nav, chunk by chunk, on places.** The patched mesh, corridor widths, routes, and labels.
   - Files: `libs/geometry/globe/`. `Arrangement` serves buildings too (`RoomDetection.cpp`, `RingBoolean.cpp`), so it works on flat points and on places, and its proof is done again for places. The rest is places only.
   - Proof: a mesh grown and patched chunk by chunk gives the routes of one built whole, at the equator, at 80 degrees, and across a pole, where several chunks meet. Outlines that overlap work.
   - Perf: `PatchableMesh.bench.cpp` and `NavMesh.bench.cpp`, against main.
   - **Stop rule:** any case that can't be made right, or, after one round of tuning, over twice main's time or one and a half times its memory. Then the lanes don't start, and Kevin gets the choice.
   - Needs: 2.
5. **Walk round a pole in the real game.** A scene in world-sim, on a planet the game generated. Chunks load and nav grows round the colonist as he walks. The rock is there, the pan stops short of it, and trees stand upright.
   - Files: a new folder, `apps/world-sim/scenes/walk/`. It is scaffolding, and step 12 deletes it.
   - Left out: rivers, buildings, needs, tasks, sight, and the HUD. If that planet's poles are open sea, use one with land there.
   - Proof: the walked-distance test of section 12, run on today's map first to see it fail.
   - Perf: walking and panning, with chunks loading.
   - **Kevin sees:** he starts the game, walks a colonist round the pole and over the top, and pans round the rock.
   - Needs: 1, and 3 and 4 passed.

Steps 3 and 4 run side by side.

### 13.4 Then: the lanes

All six run at once. Each starts when step 5 is done, and needs nothing from another lane.

6. **The rest of the ground.** Everything else a chunk holds or answers: its ground at a place, the amounts of every biome, plant density, walking speeds, distance to shore, and the large-scale colour.
   - Proof: a chunk made alone and one made with its neighbours are the same; plant density is the same at 10 and 70 degrees.
   - Perf: as step 3, for the whole chunk.
   - **Kevin sees:** the new ground in the walking scene beside today's, at a shore, a wood's edge, and a desert, close up and far out.
7. **Rivers, ponds, and landing.** Laid out from places on the globe, in true metres, with rivers that join and wide ones. It takes over from `RiverNetwork2D`, `PondNetwork2D`, `PlanetSampler`, `SpawnSite`, and `LandingSite`, which step 12 deletes.
   - Proof: river widths and pond sizes measured on the globe at several latitudes; no line where two rivers join or meet the sea; landings at several latitudes come down beside water.
   - Perf: gathering a chunk's rivers and ponds, against today.
   - **Kevin sees:** a river joining another and running into the sea, in the walking scene.
8. **The view can turn.** Drawing, sorting, clipping, and selecting follow the camera's turn, and each chunk is drawn turned from its own frame.
   - Proof: walls, light, order, and box selection are right at several turns.
   - Perf: the game's views with no turn and with a small one, against main.
   - **Kevin sees:** real walls, doors, and trees while the view turns, and picks how far a wall may turn before it is redrawn if any of it shows.
9. **Each structure keeps its frame.** Walls and floors are stored in their structure's own millimetres, with a stored frame. Touching walls are joined before rounding, and two structures can join when one is turned a hair from the other.
   - Files that change most: `StructureFrame`, `ConstructionWorld`, `SnapEngine`, and `ConstructionValidator`.
   - Proof: the construction suite, and joins at several small turns that leave no gap; scenarios 3, 4, 16, 20, 26, and 30.
   - **Kevin sees:** two houses begun apart at 51 km from the pole, joined.
   - Needs also: how far a structure may stretch.
10. **Callers stop reading the map's shape.** They ask the questions agreed in step 2, and tests take places from the helper in `WorldPointTestSupport.h`. This is what keeps the switch short.
    - Files: about 45 source files, among them `PlacementExecutor`, `SpatialIndex`, `TreeTraits`, `PointIndex`, `AgentSpatialHash`, `PlaceKey.h`, `Memory.h`, and `ChunkHold`, and most of the 85 test files that lay out a map. It can go in as several pull requests, one folder each.
    - Proof: the suites, and scenario 38.
    - Perf: chunk holds and placement, against main.
11. **Sight, and the rest of nav.** Sight, the seen area, sight through forest, door tags, and routing by what a colonist believes.
    - Proof: the prototype's cases, and the existing suites moved to places. No sight through a join of two walls.
    - Perf: `SeenRecord.bench.cpp` and `Visibility.bench.cpp`, against main. Step 4's stop rule holds here too.

### 13.5 Then: the switch

The branch opens when steps 6 to 11 are on main and no stop rule has fired.

12. **The switch.** One person does the core: the inside of `WorldPoint`, `Frame`, `WorldGrid`, `ChunkCoordinate`, and `Chunk`, and of `NavCoords.h` and `SightPoints.h`, becomes the new code. Then three people fix what no longer compiles.
    - Core files: `libs/world`, `libs/worldgen`, `libs/geometry`, `NavCoords.h`, and `SightPoints.h`. Deleted: `Sheet`, `SheetMapping`, `Lattice`, `LatticeNoise`, `NoiseLattice`, `ApronField`, `Period.h`, the flat nav and sight, the tile arrays, the old samplers, rivers, ponds, and landing code, the map's life-size latitude, the 60 degree edge, and the walking scene.
    - Things and movement: `libs/assets`, `libs/sim/construction`, `libs/sim/ecs`, `libs/sim/queries`, and `apps/world-sim`, but for the files named next.
    - Nav and sight in the game: the rest of `libs/sim/nav` and `libs/sim/vision`, `NavigationSystem`, `VisionSystem`, `PlayerVisibilitySystem`, `PlacedObstacleCollisionSystem`, `UseRoom`, `StoreOrDrop`, `GoalTaskRegistry`, and the nav and sight overlays.
    - Drawing: the View lane's files of 13.1 (the walking scene is gone), and the `globe` folder in `libs/world-view`.
    - Proof: the game builds, Quick Start loads, and the walked-distance test passes in it.
    - **Kevin sees:** the whole game on the round planet, the day it runs. Colonists live, build, and walk to a pole. Rough edges are expected, and what he says goes into steps 13 and 14.
    - Needs: 6 to 11.
13. **The poles.** The unbuildable ground, the landing refusal, the pan's stop, and the Polar Rock as an asset.
    - Files: `ConstructionValidator` and the placing checks, the landing code, `WorldCamera`, scenario 27, and a new pole scenario.
    - Proof: the pole tests and the pole scenario.
    - Perf: the view at the pan's stop.
    - **Kevin sees:** the rock, and "the ground is unbuildable" at 49 km.
    - Needs: 12.
14. **Put it right and merge.** One person.
    - Files: whatever the full run turns up; the scenarios' and `scripts/perf.mjs`'s recorded places, taken again because the world has changed; the table in section 9.4.
    - Proof: every suite, the "anywhere" test, and the full set of scenarios. Where a scenario judges looks, it asks whether they are worse than main's.
    - Perf: frame time in the game's views, Quick Start loading, routes, and memory. No slower than main, or fixed before merging.
    - **Kevin sees:** the finished game, and says merge.
    - Needs: 13.

### 13.6 What doesn't work, and when

| Where | When | What doesn't work |
|---|---|---|
| Main | Steps 1 to 11 | Nothing. The new code sits beside the old, with its tests |
| `round-planet` | The first part of step 12 | The game doesn't build. The library tests come back from the bottom up |
| `round-planet` | From the end of step 12 to step 14 | The game runs. Some suites and scenarios fail, and until step 13 the poles have no rules |

If a stop rule fires, main still has a working game. The unused code goes, unless the answer Kevin picks still needs it.

Perf checks follow the rules in [Testing](../testing/README.md). The bar for merging is step 14's.

## 14. Open questions

**For Kevin**

1. Approving this document. No code is written until he does.
2. When a pole is open sea, nobody can walk there, so the player never sees that rock (section 8.2). Is that fine?
3. The rock's look: about 2 m across and plain grey.

A stop rule that fires, or a look that may be worse, goes to him too.

**For the build to answer**

1. How long a chunk of the new ground takes to make and to draw. Step 3.
2. Whether nav and sight on places are fast enough, chunk by chunk. Steps 4 and 11.
3. That cutting lines at rounded crossings still always ends, on places. Step 4.
4. How to join rivers, ponds, and sea into one outline that every chunk rounds the same way. The proof used one shared local frame, which a whole planet doesn't have. Step 7.
5. Whether touching walls are joined before rounding, or the seam is filled, for sight. Steps 9 and 11.
6. How far one structure may stretch. Before step 9.
7. How two structures' frames become one without leaving gaps, when one is turned a hair from the other. Step 9.

## 15. Historical addendum

The earlier version of this document is in this file's history. The development log and some code comments cite its numbers, so what they need is here.

### 15.1 Kevin's earlier rulings that still hold

Those with a quote are in his words. The rest are short forms of what he said or agreed to.

- **1.** "We need to handle a building or a player controlled entity on the other side of the world. So we need a system that scales globally with no precision drop." Where gameplay happens, the chunk is made, loaded, and simulated.
- **4.** Two far colonies are both fully alive at once.
- **5.** One continuous world that a colonist could cross on foot.
- **6.** Walking east brings you back from the west: "Yes, from the start".
- **7.** The same valley whichever landing reaches it: "Yes, the planet decides".
- **8.** What keeps far ground alive is ruling 1's last sentence.
- **10.** "But the goal is to eventually have poles covered".
- **26.** "Memory management and paging to disk can come later." No limit on far places.
- **30.** Sight takes the outlines of placed things from nav, exactly as nav has them.
- **31.** What lands near a chunk border may change: "Accept, changes are ok".
- **32.** "straight seams are unaccptable, as are kinks at the borders". What has been seen is one mesh.
- **33.** "things can change if its a fix or more correct. we're not avoiding change, if that change is an improvement."
- **37.** Placed things are stored inside their chunk: "Just do it now."
- **38.** The planet's hex count is as high as time and memory allow; 4096 today.
- **41.** North at the top of the screen: "yes".
- **48.** "lets just have a single global time. timezones in the real world are awful. and buggy!"

Number 11 was a question of his, not a ruling: "so this plan has no skew. a 100x100 box will render the exact same pixels everywhere, even up close to the poles?" The answer now is that the box keeps its size and shape everywhere, and near a pole it turns on the screen as the view does (section 7.1).

Ruling 28, "Keep 45 for now", ends with the map (section 13, step 12). Rulings 9, 14, 27, 29, and 43 were about the old layout. Ruling 42's north always up stays; its slowed turn near the pole doesn't. Build choices 19, 21, 34, 36, 39, and 40 still hold, in sections 5.1, 8.1, 9, and 10.4.

### 15.2 Old section numbers

| Old | Now |
|---|---|
| 1 | 1; its rule 11, square chunks, is replaced by 2.2 |
| 2, 2.1 to 2.4 | Nothing. The built map goes in section 13, step 12 |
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
