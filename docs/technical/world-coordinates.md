# World coordinates: flat ground on a round planet

**Status:** approved by Kevin, 2026-12-23, with its budget (section 13.1). Nothing in sections 2 to 8 is built in the game. Section 9 is built.

**Companions:** [Terrain Polygons Architecture](./organic-terrain/terrain-polygons-architecture.md), [Nav Mesh: One Mesh, Variable Resolution](./nav-mesh-variable-resolution.md), [Building & Construction Architecture](./building-construction-architecture.md), [Player Visibility](./player-visibility.md), [Wall look](../design/game-systems/world/wall-look.md), [Landing Sites](./landing-sites.md), [Chunk Management System](./chunk-management-system.md), [3D to 2D Sampling](./3d-to-2d-sampling.md)

The game is a flat picture seen from straight above. The planet under it is round. This document says how the two fit, so that a walk is as long as it looks, a house is the same size everywhere, and a colonist can walk to the pole and past it.

How to read it:

- **Stated** is a rule in Kevin's own words. **Agreed** is something put to him that he said yes to. **Ours** is our reading or our proposal, and he hasn't ruled on it. Anything unmarked is ours.
- **Prototype** was shown in a small test outside the game. **Proof** was shown in one of two throwaway branches of the game's own code: chunks of new ground drawn side by side, and a colonist walking on places. Section 12.1 says what they faked. **Review** is an experiment run afterwards, outside the game.
- **Open** is not decided. Section 14 collects those.

---

## Why a whole planet

This is where the game is headed, not work this document asks for. No vehicle or mission is in scope.

Kevin's "very very very long term vision is to have some sort of mission or gameplay element that forces players to travel to other biomes, maybe even dangerous ones like an irradiated zone in order to get rare materials for endgame crafting and to perhaps escape the planet." Long trips get shorter: "perhaps at the extreme end of the tech tree we'll have dropships, fast hovercraft, planes, etc." (2026-12-23)

It asks three things of this design:

- **A craft flying over makes no full ground and no nav, and explores nothing.** Kevin would "blur the ground underneath or have some gameplay excuse like height". So a flying craft holds no chunks (section 9.1).
- **Full ground is made where it lands,** as it is round any colonist.
- **A colony and a far-off expedition are both alive at once** (rule 12).

## 1. Rules

1. **Walking distances are true at every latitude.** (Stated) A lap round the planet near a pole is a short walk. A lap at the equator is a very long one.
2. **North is always up.** (Stated: "I thought we always have north up".) So the ground turns under the camera near a pole. (Agreed by eye; section 7.1)
3. **The ground has no grid, no joins, and no special latitudes.** (Stated) It is one mesh over the whole planet. A player finds no line where the ground changes.
4. **Chunks are only a way to group memory.** (Stated: "chunks are just a memory optimization".) Nothing in play can tell where one ends.
5. **Things have fixed real sizes.** (Stated: "doors are fixed sizes".) A door, a wall, a tree, and a colonist are the same size at the equator and beside the pole.
6. **A colonist who walks off one side of the screen does not come back on the other.** (Stated: "its pretty immersion breaking") The screen shows the real ground round the camera, once.
7. **Nothing can be built within 50 km of either pole.** (Stated: "the ground is unbuildable", and "50km is fine".) Furniture and fields count, the player can't land there, and colonists can walk there and drop things. (Agreed)
8. **A Polar Rock stands at each exact pole.** (Stated) In data the thing is the pole; a rock is only how it looks for now. (Stated, 2026-12-23) The camera stops short of it, with the rock near the edge of the screen at any zoom. (Agreed) It is plain grey, about 2 m across (Agreed, 2026-12-23: "rock is fine"), solid, and there for good. (Ours) The player can inspect it, and its note is a joke. (Stated; section 8.2)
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
- A border is a run of ordinary mesh points that both chunks have, each other's corners included. Neither has to wait for the other. It follows a row, which is not a straight line: drawn straight for 512 m it would miss the row by 9 mm at 60 degrees on Earth, 9 cm there on the smallest planet, and 0.66 m at 50 km from a pole. So anything built along a border uses the shared points, never one long edge.
- A chunk can have more than one neighbour along an edge. Three chunks can meet at a corner, and several meet at a pole.
- A chunk's name is its band and its number in that band. The numbering starts at longitude 0, which nothing in play can see.

Today a chunk is a square of 512 by 512 tiles, held in a fixed-size array (`libs/world/world/chunk/Chunk.h`), and has eight neighbours except in the world's last rows. Both assumptions go.

### 2.3 Smooth amounts, not tiles

A shore should curve like a shore, with no stair steps and no sign of the rows underneath. That works when each point knows how much of something is there, because the edge can then run anywhere between two points.

- Each mesh point holds nine amounts of a byte each, one for each land surface: mud, sand, dirt, four grasses, rock, and snow. Mud needs one of its own. Worked out as whatever the others leave, as the proof did, slivers of it show between two other grounds.
- Mud lies along water as a bank up to 4 m wide. Two waves of 30 and 11 m, read from the place, swell and shrink it, and where they leave none the ground beyond comes down to the water.
- The sea is an amount too, and its shore is traced where the amount passes its threshold.
- **Rivers and ponds stay drawn outlines,** as they are today. A thin river held as an amount runs dry between points. The outlines are joined with the sea's into one, so a river mouth has no line across it.
- Three grounds can meet at a sharp corner, and the proof shows it as a hard point. Whether that looks worse than today is judged in section 13, step 9.
- An amount is a function of the place alone. Two chunks work out the same value for a shared point.
- Noise is worked out on rows counted from the equator, each cut into a whole number of cells round the planet. Waves of 50 m or more are sampled every 8 m and blended, and moisture's 22 m one every 2 m. Shorter ones lose their peaks that way, which left rare patches on every other row, so they are read at every point, or only near an edge where they are fine ones. A chunk takes about a million samples on dry land, and up to 2.3 million where small tiles put several biomes in one chunk.

Today the game goes the other way. Tiles say water or not, and the shore is rebuilt from a blurred copy of those tiles (`TerrainPolygonBuilder.h`, `isBiomeWater`). Land edges do the same with each tile's surface (`SurfaceField.h`).

**What the player notices:** land edges look a little different. Kevin approved them on a prototype page ("Lgtm").

### 2.4 Lines that match across a border

A traced line is smoothed and thinned, and water is first cut where its lines cross. Both chunks must keep the same corners on their border.

- **Water comes as whole closed patches:** a stretch of river between two cuts across it, a pond, a square of sea. Patches side by side share every corner along their common line, which then cancels out. A chunk gathers every patch with any ground near it, one that covers the whole chunk included, and never clips one. A clip makes a corner the neighbour doesn't have.
- **The patches are cut once** (section 6). Counting patches in and out across the lines says which side is water.
- **Then the shore is thinned.** A corner may go when no other corner, a border's included, lies in the triangle it makes with its two neighbours. Lines don't cross, so one that crossed the new line would need a corner there, and nothing can cross afterwards. Neighbours never go in the same round, and a number worked out from the place picks which goes first. Corners on a border always stay.
- **How far a chunk looks.** For its own shores, the sea's included, 8 mm. For the shores past its border, 20 m and 8 mm further than it wants them.
- Shores are thinned to 1 cm. The game thins to 10 cm today (`kRingSimplifyEpsMm`), and short straight pieces show close up. Step 5 of section 13 times 1 cm on whole chunks, and may raise it.
- For land edges, a chunk reads 11 m past its border (20 m today, `kApronTiles`), and thins only its own part, to 1.5 cm. Where an edge leaves the chunk its line ends, and ends always stay. Both chunks get that corner from the same amounts, within centimetres of the border.

### 2.5 What the ground is drawn from

Everything the ground's shader reads is a square lattice fitted to a square chunk today. All of it changes to something tied to the place on the globe, never to the chunk:

- The hex cells that mix the ground textures ([Ground Textures](./ground-textures.md)). They sit on an icosahedral lattice. Tied to the chunk, the pattern breaks at a border.
- `RenderTiles.h`, which says what each tile paints. Each mesh point's two nearest grounds, and how far it is into the first, take its place.
- `GroundMacro`, the large-scale colour.
- `TerrainDistanceField`, the distance to shore.

To find an edge, the shader reads a table of the chunk's rows, as floats can't hold a place.

Every ground texture is laid with north up, for its light, its blades, or its ripples. Turned to the real pole, sand's ripples circle the Polar Rock. So the textures go by a pole of their own, 15 km from the real one, inside the ground nobody can build on. By 50 km they are 17 degrees off north at most, and by 500 km 2. Round their own pole a smooth noise turns them, out to 1.5 km, and within 30 m of it each cell is also turned by a roll of its own, so nothing circles that one either. Their light and blades are turned with them there.

**Proof:** a shore, a stream and its mouth, mud, sand, grass, and rock were drawn over a corner of three chunks at 60 degrees on two planet sizes, and at 51 km from a pole. Dry ground was drawn right round the rock. No snow was drawn.

### 2.6 Cost

**Not yet timed on an idle machine.** Texture reads for each pixel, by the shaders' code:

| Pixel | Today | New |
|---|---|---|
| Dry ground away from an edge | 3 to 5 | 3 to 5 |
| Near a land edge | 12 to 16 | 5 to 11 |
| Shore with ground showing | Not counted | 6 to 15 |
| River, no ground showing | About 8 | 3 to 5 |

One read of a mask says that no edge is near. The proof took 15 to 18 on dry ground.

What a chunk hands the graphics card, in MB:

| Chunk | Today | New |
|---|---|---|
| Dry | 0.8 | 0.9 |
| Sea or lake shore | 5.5 to 6.1 | 1.0 to 1.6 |
| River 4, 15, and 30 m wide | 5.5 to 6.1 | 1.6, 2.0, and 2.3 |
| One of the three that touch a pole | None | 1.7 dry, 2.9 with a 30 m river over the pole, up to 3.8 seen where more of it is in one chunk |

The three at a pole stay larger. In memory a chunk takes up to 3.0 MB, 2.4 of it amounts.

Step 5 of section 13 settles it before the lanes start.

## 3. Places

A place is a point on a whole-number grid on a cube round the planet: three whole numbers along fixed axes from its centre, the largest, by size, exactly the radius in millimetres. It stands for the spot of ground on the line from the centre through it. Everything uses that one form, from a colonist to a wall's corner, the pole and longitude 0 included. Nothing wraps.

This is only how the numbers are rounded. The ground isn't laid out on a cube, nothing snaps to it, and no cube edge shows in play. The cube is there because a straight line on the ground is straight on a cube face, which makes cutting lines provable (section 6).

- One function makes every place (`placeToward`), in whole numbers, because compilers differ on doubles. Rounding a place again changes nothing.
- Places are 0.47 to 1 mm apart on the ground, and rounding moves a spot 0.71 mm at most. Halves round up, so mirrored or quarter-turned directions can differ by one step at exact halves.
- **A mover carries what rounding left out** from one step to the next. A step is about 33 mm, so without it a colonist walks up to 2% too fast or too slow depending on which way he heads.
- Height is not part of a place. The game is flat.

Today a place is two numbers of nanometres on a flat map (`WorldPoint.h`).

**What the player notices:** nothing, which is the point. A wall on the far side of the planet goes up like one at the landing.

### 3.1 Straight, left, and right

- **A place's numbers aren't a position in space.** The gap between two is measured through a frame or as a distance, never by subtracting.
- **Straight** means straight on the ground: the shortest line on the globe. Walls, sight lines, and walks all use it.
- **Which side of a line is a place on?** This is how the game knows a colonist is inside a wall or out. Nav, sight, and building must all agree, so it is worked out in whole numbers, unrounded. They fit the game's 128-bit ones (`libs/geometry/core/Int128.h`) on every allowed planet size.
- **Is a place inside the circle through three others?** The nav mesh asks this to pick well-shaped triangles, and to pick the same ones every time. A place's numbers lie off the globe, and the sum allows for that.

The circle test gives each place a height, `size(p) = floor(2^40 * sqrt(p.p))`. With `d` the place asked about, `a`, `b`, and `c` the other three, and `A`, `B`, and `C` those three less `d`, take the sign of:

```
(size(a) - size(d)) * d.(B x C) + (size(b) - size(d)) * d.(C x A) + (size(c) - size(d)) * d.(A x B) - size(d) * det(A, B, C)
```

Positive means inside, when the three run counter-clockwise seen from above. The sum is 189 bits and a sign at most, worked in 256 (`PlacePredicates.cpp`).

It holds while 2^40 is over 11.3 times the radius in millimetres, and ten Earths has 17.26. **A patch of any size works,** so bare ice ringed by walkers needs nothing special, and stays as a test. (Review: 593 meshes checked, none wrong.) Doubles are tried first, with the exact sum only when they can't tell. The triangulation of places that all lie on one face of the cube, which is nearly every one, does less: the sum there is a flat one in small whole numbers (`globe/ConstrainedDelaunay.cpp`). Heights are rounded, so a hair from the circle the answer may not be the true one, though it is the same whichever three of the four are the circle. Only an exact tie lets the order points are added in pick a diagonal. So the new mesh has to give today's routes, not today's triangles.

### 3.2 Rules for code

- Don't average places, or take a box of latitudes and longitudes. Work in a frame (section 4).
- Don't round places into a frame and then ask which side one is on. Two frames 360 m apart disagreed a third of the time about a point rounded onto a wall. (Prototype) Ask the exact question of the places, or stay in one structure's own numbers.
- A float holds a gap between two near things. It never holds a place, and a far place is never rebuilt from a place plus a float gap. Keep the place.
- A new corner (a crossing, a mitre, a path corner) is an input corner plus a rounded difference, made into a place by the one function. Never round a frame's coordinate to make one: two frames would put the same crossing a millimetre apart.
- An east-west gap only means something with the spot it was measured from, because north isn't quite the same way at two spots.
- Three places in a line on a flat plan are not quite in a line once rounded. Section 5 says what that does to walls.

## 4. Frames

A frame is a flat patch that touches the globe at one place. Measuring happens there, in metres: lengths, widths, areas, steering, and collision.

- A straight wall or sight line on the ground is a straight line in the frame, so ordinary flat maths works there. That comes from how a place is brought in: along the line from the planet's centre through it.
- Lengths are true where it touches and grow slightly too long farther out. On the smallest planet they are 0.8 mm out at 1 km, and 0.82 m at 10 km. On an Earth-size one, 8 mm at 10 km.
- So a frame is for near things. It is put at its subject: the mover, the pointer, the mesh patch, the building.
- The simulation picks its frames from the simulation, never from the camera.
- A frame has its own axes. A direction (a push, a facing, an item's turn) belongs to a frame, and is turned when it moves to another.
- North is undefined only at the exact pole, where the rock is, so a mover always has one.

Today a frame reaches 537 km from its anchor (`WorldGrid.h`, `frameReachNanometers`), and one structure may span nearly that (`StructureFrame.h`). Neither limit survives.

One structure may reach 2 km from its frame's origin. Out there on the smallest planet its own numbers are 1 mm too long in 100 m, and it grows with the square of the distance: 25 mm at 10 km. A building that goes farther goes on as a second structure, joined as in section 5.

## 5. Buildings

- A structure keeps one flat frame for its whole life, with its own axes and its own whole millimetres. Its walls are straight and its corners square in those numbers. The numbers never change because of where the camera is or what is built nearby.
- A new building that joins another takes that one's frame. Otherwise its axes are east and south where it is begun.
- Rooms, wall joins, floors, and doors are worked out in the structure's numbers, as they are now in a frame at the piece (`ConstructionWorld.h`).
- Nav, sight, and holds take a structure's corners as places. Each is rounded once, by one function, and every reader uses that result.
- **Walls that touch must be joined before they are rounded.** Where one wall ends against the middle of another, rounding can leave a gap or an overlap of a millimetre or a little more, and sight would see through the gap. Inside one structure the proof put every touching corner into the edge it touches first, and nav had no gap. Sight needs the same.

**What the player notices:** a 100 m wall is 100 m anywhere, and a square room is square. Two houses begun apart are each square to north where they stand. At 60 degrees nobody could see the difference. At 50 km from a pole, houses 100 m apart are 0.1 degrees out of line, or 2 cm over a 10 m wall. Houses 1 km apart are 1.1 degrees out, or 20 cm over 10 m, which shows.

Two bases begun apart may grow into each other, and the join is never refused for the way they face. One may be a hair out of square with the other. (Agreed)

A small solid piece bridges the gap between them and holds 12 mm of the wall on each side, or nearly all of a run of wall thinner than that. Rounding and cutting move an edge by 3.2 mm at most, so they can't open it. In 59,000 random joints the least hold on anything 12 mm wide or more was 9.2 mm, in a sharp point. Only slivers of 5 mm or less, in junctions, were held by under 3.2 mm. One can vanish, but the wall beside it has its own piece. `joinPieces` (`libs/geometry/globe/StructureJoin.h`) works it out from both structures' walls whenever it is wanted. Nothing is stored, and neither building's numbers change.

- **It holds up to 5 degrees.** Two structures that each reach 2 km, 50 km from a pole, are turned 4.6 at most.
- **It closes every gap under 28 mm, whatever the walls' shape,** corners down to 20 degrees and the notches of a junction included: the 9 mm today's walls can be apart across two foundations, what the turn adds, and rounding. A wider gap too narrow to walk through stays open to sight, so the validator snaps or refuses it.
- **Nav and sight each ask for their own pieces,** because a window is solid to a walker and open to sight. One set for both would shut two windows that line up, back to back.
- **Sight has to take its pieces as solid.** `GeometryIndex` sees through a body under 600 mm across.
- **Three or more structures at one spot** are joined two at a time, and nothing gets through.
- **A wedge can keep a slit with a dead end.** A piece is no bigger than its hold takes, so part of the wedge beside it can stay open. Nothing passes it. Where a wall's end meets another wall there is none at 0.5 and 2 degrees. At 4.6 degrees it is up to 150 mm deep in the thickest wall, with a mouth of 17 to 33 mm, or 43 when the walls are 20 mm apart. Between long walls nearly side by side it is longer: 1 m at 1 degree, 1.9 m at 0.5, and 9.6 m between 20 m walls at 0.1, and under 30 mm wide.
- **What the player notices:** nearly every piece stays within 37 mm of a wall. The farthest seen between two structures was 47 mm, and 57 where three met. Beside a door or a window it takes no more than that off the opening. Step 12 judges how joints look, and may draw the slit shut.

Running a wall's end on into the other wall was tried too. It left about one in six of the hard cases open: walls that meet only at their corners. `SeamClosure` still joins walls across two foundations of one structure. Today's rules can also refuse the two foundations, because a corner close to its neighbour's edge but not touching it is a sliver (`foundationsTooClose` in `ConstructionValidator.cpp`).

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
- A box round a group of places is a box in space round their spots on the globe, not round their numbers, made a little larger, because the ground bulges between two far points.
- Sight lines are straight on the ground.
- What colonists have seen is one mesh for the whole planet too, never cut by chunk. (Stated: "straight seams are unaccptable, as are kinks at the borders".)
- On places, `Arrangement` cuts lines where they cross, in one pass (below). Putting several crossings in order along an edge can pass 128 bits, so those compares use 256. The flat `Arrangement` keeps its loop and shares only the graph and faces. On the one-pass cutter it counted overlapping turned squares as apart more often (171 against 81 in 20,000 random cases) and left 412 mm² bare at a wall corner, against a limit of 50, and the flat nav mesh cuts its own output again, which one pass forbids. The nav mesh on places never does: it keeps the outlines as they were drawn and cuts from those.

**Cutting lines.** A line that goes over a cube edge is first split there. Then, on each face, the hot points are all ends and every crossing of the original lines, rounded to the grid, and each line becomes the chain of hot points whose 1 mm squares it passes through, in order. There is no loop. It leaves nothing crossing, because the squares are all one shape and the lines straight, and no line moves more than 1.8 mm, the rounding of its ends included. **Never cut the output again,** which can change it: keep the original lines and cut from them.

Two chunks agree to the last bit when each has every whole line within 8 mm, and its neighbours' borders as well as its own. Known loss: walls or banks under 2.83 mm apart can merge. (Review: 73,406 hostile cases matched a separate exact version. 455,810 pieces compared between different inputs, none different.)

**What the player notices:** near a pole a colonist walks over the top when that is shorter, passing the rock on one side.

**Prototype:** corridor widths, routes, and sight ran on places at 60 and 80 degrees; 50, 10, and 1 km and 100 m from the pole; and across it, on planets of 0.1, 1, and 10 Earth radii.

**Corridor widths.** A width is the distance from a corner to the nearest thing in the way between two sides of a triangle. The flat search finds it by a theorem that counts on every fixed edge being in the way. A wall the walker doesn't know about isn't, so beyond one of those the flat width can be wrong by any amount, either way. On places the search measures the space between the two sides itself. Checked against a separate measurement on meshes from 3 cm to 40 km across, it is never too wide, and up to 1 mm too narrow, because it is rounded down.

An outline that crosses an edge of the cube gets a corner there. In a doorway, or on a wall the walker doesn't know about, that corner is in the open. A walker gets past one that is their half width from everything in the way, less 1 mm. With one such corner in it, a gap may refuse a walker who fits if it is under one and a half times their width. A 0.9 m door is exactly that for a colonist (0.6 m), and the 1 mm is what lets them through every one: rounding can bring each jamb 0.44 mm nearer. Where several walls the walker doesn't know about overlap in the gap, there is no such limit. Colonists were refused at 1.04 and 1.49 m among crowded random walls, and at nothing over 0.8 m with walls and doors of the game's own sizes. The flat search does the same at a corner of a wall the walker doesn't know about, without the 1 mm.

Now and then a walker gets through a gap too narrow for them: 37 of 74,514 routes among crowded random walls, the narrowest 0.48 m for 0.6 m. The flat search lets nearly all of the same ones through. There are two causes. The triangles a route starts and ends in aren't measured, so that a walker who already stands in a gap can leave it. And a corner's width is asked only when the route turns round that corner, so a wall across from one it passes on the other side is missed. Asking there too, or cutting the mesh until no such corner is left, would stop it.

**Proof:** the game's own mesh building, corridor widths, and route search, moved to places, gave the same routes as today's flat mesh on the same ground, from 60 degrees to the pole, on 0.1 and 1 Earth. A colonist walked them round trunks, walls, and through doors. It took one ground outline at a time, and left out `groundBoundaries`, which lets outlines overlap, and all of `PatchableMesh`, which the game uses.

Step 6 (section 13) then proved, by tests, a mesh that grows chunk by chunk and is patched as things change, outlines that overlap, routing by what a colonist believes, and connected-area labels.

**Sight.** A look is worked out in whole millimetres in the frame at the eye, by the same code as before (`visibility/`), so its rules are the same. Every corner is rounded once from its place. That moves it up to 0.71 mm, so a line that grazes a corner near the eye can end some way off at the rim, as it does on flat ground when a wall moves by 1 mm.

- `globe/SightBodies.h` holds what stops sight, as outlines, and gives a look the edges within its reach that face it. An outline that runs into another keeps the faces that look away, because they can matter there.
- The pieces that join two structures (section 5) go in as opaque bodies. So do pieces from joining a structure to itself: two of its walls that touch without a shared corner can part by a millimetre when rounded, and 126 of 6,400 looks at such walls leaked without them, none with them.
- `globe/SeenGround.h` is the seen area. A look carries its frame. It is tested, cut to what it adds, and asked about in that frame, by the same code as the flat record, and put into the mesh as places. Two looks round their hits along one wall differently, by a few millimetres, so `globe/SeenOutline.h` straightens a look before it goes in, by 5 mm at most, always from the look itself, so that it doesn't add up. The look is grown by that much less than on flat ground. A walk's outline takes each rim from the frame at its own spot, because north turns near a pole.

**Proof of sight:** the flat visibility tests run again on places at 0, 60, 80, and 90 degrees on 0.1 and 1 Earth. 855,000 targets round random houses and trunks were seen or hidden exactly as the line on the ground says, leaving out lines within 5 mm of a corner, and no look got through a join. In 4,796 looks round random buildings, none differed from flat by more than 0.1 m² that was also over 1.5 times what moving the walls 1 mm does (the largest, past a corner beside the eye, 19 m² of 1,417). The seen area of 200 such places differed by 1.4 m² at most, and is the same mesh in any order.

**Not proven:** speed. By count, a look among 64 houses compares 232 edges of 2,992, where the flat index goes through all of them. Round random turned buildings the seen area has 2,439 triangles where the flat one has 8,620, and gives 18,027 edges to its looks where the flat one gives 74,569. 2,000 looks from the same few spots, give or take 3 mm, leave it no farther from what was seen than flat ground's 50 mm, and with no more corners than the first few hundred did. A disc all on the ground, 1 to 40 km in radius, takes 1.05 to 1.7 times the flat record's boxes: 1.7 to 2.6 million at 40 km. Adding a look cuts again only the drawn edges that come near one of its own, and each keeps what it runs through further off, so looks that pile up in one place don't make a patch cost more: about the same at 200 looks as at 50. A look's own edges aren't cut at all more than 24 mm inside ground already seen. `SeenRecord.bench.cpp` (`BM_SeenLooks`) and `Visibility.bench.cpp` put both beside the flat ones on one building, and `BM_SeenTownWalk` on a walk of 60 looks down a street of eight houses. That walk takes 1.16 times as long as on flat ground, 7.6 ms a look against 6.6. New edges are cut into those already there without cutting them again, and seen ground forgets an edge once ground is seen on both sides of it. What is seen stays within 2 mm of a plain union of the looks. Whether an outline is all seen is read from the edge of the seen ground near it and the looks still waiting there, with no mesh made, so it costs no more as looks pile up. In that answer a gap less than 3 mm wide counts as seen, and so does a strip of 4 mm along the outline.

**What changes.** In `libs/geometry`: `core/Vec2i64.h`, `core/Period.h` (deleted), `predicates/Predicates.cpp`, `triangulation/ConstrainedDelaunay.cpp`, `arrangement/Arrangement.cpp`, `visibility/`, and in `nav/` `PatchableMesh.cpp`, `NavMesh.cpp`, `CorridorWidth.h`, and `PathQuery.cpp`, whose search moves to `PathSearch.h` for both kinds of point. In the game: `WorldPoint`, `libs/sim/nav/NavCoords.h`, `libs/sim/vision/SightPoints.h`, `NavigationSystem.cpp`, and `MovementSystem.cpp`.

## 7. The view

The screen shows the true picture from straight above the camera. A metre is the same size across the whole screen, and north is up at the middle of it.

### 7.1 The view turns

North stays up, so the ground has to turn a little under the camera as it pans east or west. Far from a pole that is too slow to see. (The turn is the distance panned, divided by the planet's radius, times the tangent of the latitude.)

For each kilometre panned on an Earth-size planet that is 0.016 degrees at 60 degrees, and 0.05 at 80. On the smallest planet it is ten times as much. At 50 km from a pole it is 1.1 degrees on either, and at 1 km, inside the unbuildable ground, 57.

**Accepted by eye** (Agreed, 2026-12-22 and 2026-12-23). Kevin on the prototype page: "looks good. i certainly notice the percieved rotation up by the pole, but that makes sense logically". After the walkable proof: "wow, that looked better than I thought." So the rock stays on screen, and the ground swings round it.

**North is up at the middle of the screen only.** Every line north runs to the pole, so toward the left and right edges north leans in. At the pan's stop that is about 62 degrees, at any zoom. At 50 km from a pole it is 0.9 degrees zoomed all the way out, and 0.07 at the default zoom.

**What turns and what doesn't.** Trees, plants, and people stand upright on the screen, with their feet fixed to the ground, and are drawn in order of height on the screen. The ground's painted texture turns with the ground, and so does anything built square.

**What the player notices:** at most latitudes, nothing. Nearer a pole than 50 km the turn is plain to see, but no base can be there to swing about. The camera goes to a colonist once, when he is double-clicked, and doesn't follow him. So a walk past the rock doesn't spin the view. Going to him again on the far side turns it at once.

### 7.2 What has to change to draw it

Walls, trees, and people are drawn standing up the screen. Their faces, light, shadows, and front-to-back order all follow the screen ([Wall look](../design/game-systems/world/wall-look.md)). They must stay right in a view that has turned.

This code assumes no turn:

- `WorldCamera` (`libs/world/world/camera/`): screen to ground and back, panning, and the visible area.
- `RenderFrame` and `WorldDepthSort` (`libs/assets/assets/placement/`). The sort orders things by the ground's y.
- `ChunkRenderer`, which clips each chunk to an upright box, and `BakedChunkRenderer` and `VisibilityCoverRenderer` (`libs/world-view/world/rendering/`).
- Box selection (`apps/world-sim/scenes/game/world/selection/SelectionSystem.cpp`).

The cedar renderer main uses can already turn the camera, and keep baked plants upright under it.

Wall drawings are built for one direction of the screen, so they are rebuilt once the view has turned too far from it. The proof rebuilt them every quarter of a degree. How far is too far is judged on screen in section 13, step 11.

What stays true of the renderer: it is handed small numbers. Each frame is drawn from an anchor near the camera, and cached chunk data is measured from its own chunk.

### 7.3 Near the pole

- The pan stops short of the rock (Stated: "to make sure that north was always up"), and the stop follows the zoom. (Agreed) At the stop the rock sits near the top of the screen at the north pole, and near the bottom at the south pole.
- Zooming in at the stop lets the player pan a little closer. Zooming out there moves the camera back.
- The view never crosses the pole, so the stop hides the ground beyond the rock, all but a strip. To see it, the player pans round or jumps to a colonist there.

### 7.4 Panels that show a place

These assume a flat map today. All of them take the shortest line on the ground: its length, and the way it sets off, measured against north where it starts.

- **The region minimap** (`RegionMinimapPanel`) stays a flat picture 256 m wide round the crash site, with north up at the middle of the panel. The camera's view on it is a four-cornered outline, because the view may be turned against the panel. A colonist outside it gets an arrow at the edge, along the shortest line to him.
- **A place in words** (`RelativePlaceText`, in the task list and the memory tab) says how far and which way: "13 m NE", to eight compass points. "12 m E, 4 m N" stops meaning anything far away or near a pole.
- **The debug overlay and log lines** (`DebugOverlay`, `PointText.h`) print the chunk's band and number in place of its column and row. Dev views follow section 10.4.
- **Badges and dragged boxes.** Order badges merge in cells of the flat map (`BadgeClusters`), and these become cells tied to the place. An order box (`OrderTool`) is square to north where the drag began.

The world creator's globe already works from latitude and longitude, and the day dial from the sun at a place. The globe gains one thing, the no-landing ground (section 8.2).

## 8. World features and the poles

### 8.1 Features

- No feature knows a pole exists. Rivers, ponds, woods, and plant density are laid out in true metres on the globe.
- A river 20 m wide is 20 m wide everywhere. A wood has as many trees to the hectare at 70 degrees as at 10.
- What a chunk holds is a function of the planet and the seed. It never depends on which neighbours are loaded. Each candidate tree has its own random draws, so removing one moves no other. A rule that reaches over a border is tested against what the neighbour would try to place, which the chunk works out for itself. This is built today; the border strips have to take any number of neighbours.
- **Herds.** They are laid today in squares of 128 m, four by four in a square chunk (`WildAnimals.cpp`). Instead a chunk is cut into four strips of 128 rows, and each strip into whole pieces about 128 m wide. Each piece draws its own herd, and the chance goes by its area, so there are as many animals to the hectare everywhere. The callers' step of section 13 does it.

Today rivers and ponds are laid out on the flat map (`RiverNetwork2D.h`, `PondNetwork2D.h`), and noise reads lattices fitted to its width (`Lattice.h`).

### 8.2 Only at the pole

- **The pole.** One thing at each pole, solid. In data it is the pole and not a rock (Stated, 2026-12-23: "in data it should be listed as a the pole. it just currently appears as a rock"): two definitions, `NorthPole` and `SouthPole`, with one shared drawing, the rock. Changing the drawing changes nothing else, and no code or rule treats it as a rock. This document says "the rock" for what the player sees. Nothing else spawns on it. It should never go away, because the exact pole is the one place with no north for a colonist to stand by.
- **Inspecting it.** (Stated, 2026-12-23: "it should be inspectable", with "a funny note in the inspector about santa being found in another castle") Selecting it opens the inspector like anything else, with its name, North Pole or South Pole, and the note: "Thank you, traveler! But Santa is in another castle." The note is text in each pole's definition, the same in both.
- **Water.** If the pole is sea or a lake, the rock stands up out of it. No river runs through the exact pole. In open sea the ground round the pole stays unexplored, so the player never sees the rock unless someone gets close enough to. Nobody can today, because colonists don't cross deep water. An aircraft might one day.
- **The unbuildable ground.** It is everything within 50 km of a pole, measured along the ground. The tools refuse there as they refuse water, with "the ground is unbuildable". Floors, walls, furniture, and fields are all refused. (Agreed) Anything the world makes that looks built stays out of it too.
- **Walking there.** Colonists can walk anywhere in the unbuildable ground, up to the rock, and can drop things. (Agreed) A crate can be put down there like anything else a colonist carries. Setting it up is refused.
- **Landing there.** The player can't. (Agreed) The globe shows the no-landing ground round each pole before the player clicks, so a refusal is no surprise. This takes the place of today's refusal near 60 degrees, which goes with the edge there (section 13, steps 15 and 16). It is a bigger share of a small planet: 50 km is 4.5 degrees on the smallest, and under half a degree on Earth.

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
- Fields, fires, machines, and vehicles don't exist yet. Their kinds come with them. A craft in flight, and whoever is aboard, would hold nothing until it lands.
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
- On the globe, a view that pans also holds the ground it gets to in three seconds, and what it has within the distance it goes in four. One that pans back and forth, a second each way, has nothing made again. At 800 m a second that is 106 chunks and 278 MB of ground, against 41 chunks and 107 MB when it stands still.
- A chunk can unload in the middle of a tick, so no code keeps a pointer to one across a call that moves or destroys something.

### 9.4 What it costs

Memory for each held chunk with no camera on it, in MB. Medians of five, on Quick Start, in today's square chunks.

| Chunk | Things placed | Held | Of the process |
|---|---|---|---|
| Dry forest | 27,402 | 5.97 | 5.7 |
| Forest on water | 27,102 | 5.97 | 6.2 |
| Grassland | 148,589 | 22.39 | 27.9 |
| Desert | 4,374 | 3.17 | 3.8 |

Every one has 2.51 MB of ground in it. The switch in section 13 changes that part, so the table is measured again in step 17.

A colonist holds up to four chunks today. Twenty places with colonists are 80 chunks, less than one camera's trail. Two hundred are 800, which is 2.5 to 18 GB and doesn't fit. There is no limit on how many places a colony keeps; managing the memory is later work.

The nav mesh takes 435 to 490 MB for each square kilometre of forest. A colonist adds an estimated 40 to 45 MB for each kilometre walked through it, and about 1 MB in open ground.

**Known limit: long walks fill memory.** The mesh never unloads, so one 50 km walk through forest adds about 2 GB for good. Kevin has put this off: "Memory management and paging to disk can come later." Far expeditions will need it. He named two ways, for a later speed and memory pass (2026-12-23): drop what nobody uses and make it again from the seed, keeping only what play changed; or page it to disk. The ground already works the first way (section 9.2). The mesh doesn't yet: a piece dropped and grown again would have to give the same routes.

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

- A dev coordinate is an anchor and an offset in metres ([Testing](../testing/README.md), Coordinates). The offset runs east and south. On the globe it is a direction and a distance along the shortest line, so it works at any length.
- The chunk anchor becomes a band and a number. `latlon` starts to work.
- State views print a place as its chunk, its metres in that chunk, and its offset from the landing.
- Test scenarios keep reading the same, because they measure from the landing.

## 11. Options weighed

**What other games do.** We found no colony sim that does all of this: one round planet at true distance, no joins, free placement, and every far place alive at once. Each part exists somewhere. RimWorld has a globe and several live colonies, each on its own flat square map. Kerbal Space Program and Space Engineers have whole round planets with no joins, with full detail only near a player. The combination is rare for these reasons:

- **Crossing a real distance is dull.** Applies until there are fast craft.
- **Separate flat maps are enough for most games.** Doesn't apply: a walk from one place to the next, and one continuous world, are what this game is for.
- **Exact geometry on a sphere is hard and costs more.** Applies. It is most of the risk in section 13.
- **Far places alive cost memory.** Applies, and is put off (section 9.4).
- **Engines are built on squares and floats.** Applies less: the ground, nav, and renderer here are our own.

- **One map of the planet with every row the same width.** Rejected. (Stated: "thats completely broken and wrong. unacceptable.") A walk round a pole becomes as long as one round the equator.
- **That map, with separate maps for the poles.** Not chosen. They move the problem to where the maps meet, and add join lines.
- **A square grid of samples for each chunk, on its own flat patch, with shared borders pinned.** Not chosen. Nobody tested whether lines kink at the borders, and it breaks the no-grid rule.
- **One surface at each mesh point in place of nine amounts.** Held back, in case the amounts cost too much to draw. The shader would find the edges between points, as today's does between tiles. Kevin approved the current edges, so Kevin would have to look at these first.
- **A cube's six faces as the ground's layout.** Not chosen. The layout changes at edges and corners, which rule 3 forbids. Only a place's numbers lie on one (section 3).
- **Latitude and longitude as the stored place.** Not chosen. Longitude jumps at one line and means nothing at a pole.
- **Doubles for the three numbers.** Not chosen. Places are also used as names (what a colonist remembers, what has been picked), and the nav mesh needs exact answers.
- **A second, finer kind of place for movers.** Not chosen. Carrying what rounding left out does the same job.
- **An origin that follows the camera.** Not chosen. It serves one place, and two far colonies are both live here.
- **Turning the view with the ground, so that it never swings.** Rejected, because north is always up. (Stated)

## 12. How each part is tested

| Part | Test |
|---|---|
| **Walked distance** | A colonist walks measured lengths east and north, and a 628 m lap, at 0, 60, and 80 degrees and 100 m from a pole. The time and the length match the globe within a part in a thousand. **Today's map must fail this test,** or it isn't testing anything |
| Ground | No gaps and no overlaps, and chunk areas add up to the globe's. Shared points, amounts, and line ends are the same to the last bit whichever chunk is made first. Run at the equator, 45, 60, and 80 degrees, 50 and 1 km from a pole, and at it |
| Edges | Lines never cross, and bend no more at a border than elsewhere, traced areas match their amounts, and river widths are true |
| Side and circle tests | Compared with unlimited-size whole numbers, on random and nearly-in-line points, at the largest planet. **Bare ice** several km wide, ringed by walkers with nothing inside, meshes right in a release build |
| Rounding and cutting | A place rounded again is itself. Cutting leaves nothing crossing and moves no line more than 1.8 mm, and two chunks given what section 6 asks agree to the last bit. On all three planet sizes, **with cases across the cube's edges and corners** |
| Water | Every chunk rounds the same outline, with three rivers meeting on a chunk corner and each chunk given a different set of patches |
| Nav and sight | The existing suites on places, and the prototype's cases, across a pole too. A mesh grown chunk by chunk, in any order, gives the routes of one built whole. Routes must match, triangles needn't |
| Touching walls | Nobody sees or walks through a join, at any angle, end to end or end to side |
| Anywhere is the same | One scenario played at the landing and again elsewhere |
| Buildings | One house built at 0, 60, and 80 degrees has the same walls, corners, and rooms, exactly |
| View | Screen to ground and back, and the drawing order, at several turns. A person checks that turned walls look no worse than today |
| Poles | A manual scenario, at both poles. Pan to the stop at the closest, default, and farthest zoom: the rock is near the top of the screen each time (the bottom at the south pole). Select the rock: the inspector shows its name and note. Walk a colonist across. At 49 km, a floor, a wall, a piece of furniture, and a field are each refused with "the ground is unbuildable"; at 51 km each is allowed. Drop a crate at 49 km, then try to set it up: only the setting up is refused. A landing at 49 km is refused, and the globe shows that ground before the click |
| Two bases | Begin two at 60 degrees, and two 1 km apart at 51 km from a pole, and build until each pair meets: the join is allowed, and nobody can see or walk through a gap in it |

**What the proof measured.** At 2 m a second, a 628 m lap takes 5 min 14 s, at 60 degrees and 100 m from the pole alike. Today's map makes the lap at the pole 28,312 km long, and the one at 60 degrees 889 m.

The "anywhere" test exists today as the translation gate (`GameTranslationGate.test.cpp` and its neighbours). It moves a scenario by whole chunks and asks for identical bits. On a globe no two spots lay out quite the same, so it changes:

- Inside a structure's own numbers, still identical.
- Positions of movers, equal within a small tolerance. A choice that sits right on a threshold may fall a tick apart.
- Things that break this, and that the test looks for: a tie broken by a hash of coordinates, taking the first match in a loop over a container keyed by place, and a key cut from a float by chopping off its end.
- Turning stored places round the planet's axis by a quarter only swaps and flips their numbers, so exact tests must give identical answers there. A place rounded after the turn can be one step off at an exact half (section 3).

### 12.1 What the proofs faked

- The ground was scripted, not read from a generated planet. It had one stream and one pond, with no rivers joining, no wide river, and no snow.
- Each site had one nav mesh, built whole. Nothing grew or was patched.
- The colonist only walked. There were no needs, no tasks, no sight or unexplored ground, no saving, and no HUD.
- The buildings and trees at the rock were pictures, and he walked through them. The house and the forest he walked round were real outlines, at 51 km from the pole and at 60 degrees.

## 13. Order of work

Kevin, 2026-12-22: "You can break main if it's the fastest path forward. Things do not need to look the same at all, so long as they don't look worse." So no step carries the old map along.

**First, what could still sink it** (steps 1 to 8), ending with a colonist walking round a pole in a test scene. **Then the lanes, side by side** (steps 9 to 14), each building its final form. **Then one switch** (steps 15 to 17) on a shared branch, `round-planet`. Kevin looks as soon as the game runs, before it is tidied.

Steps 1 to 14 merge to main as they are done. New code goes into `globe` folders that the game doesn't call yet, and what changes in place is already final. The switch gets a branch because the game won't build for a while, and other work runs on main.

### 13.1 The budget

**Agreed** with this document, 2026-12-23. It is for the finished game, against main on the same idle machine.

| What | Limit for the finished game | For steps 1 to 8 |
|---|---|---|
| Loading Quick Start | 1.5 times main | 1.4 times |
| Memory, the process's and the graphics card's, each | 1.25 times main | 1.2 times |
| Frame time in play | No slower | No slower |
| Routes, from asking to the first step | No slower | No slower |
| Panning at full speed | No more unmade ground on screen | The same |

**What the numbers are.** The limits are choices, not measurements: how much worse a player could put up with. The last column keeps a fifth of the room for the lanes. "No slower" is what `scripts/perf.mjs` calls no regression: within three times the noise, or under 0.02 ms for a frame and 5% for a benchmark. Main's own figures are below.

**Main's own figures, on this machine** (Ryzen 9 5950X, RTX 3090), 2026-12-24, at `308f25e67` (runs 1 and 2 one commit earlier, the same game): main with north up. Three runs of `scripts/perf.mjs budget`, which measures the finished game the same way. The machine read `idle` before and after each; runs 1 and 2 were marked void because their routes were timed unwatched.

| What | Run 1 | Run 2 | Run 3 |
|---|---|---|---|
| Loading Quick Start | 12.8 s | 12.4 s | 12.4 s |
| The process's memory, after loading / highest in the pan | 6,366 / 9,069 MB | 6,369 / 8,998 MB | 6,368 / 9,002 MB |
| The graphics card's memory, the same | 381 / 815 MB | 383 / 813 MB | 383 / 815 MB |

The pans were measured again the same day, in two runs of their own at the same game, because the first three had the GPU hold on (the extra work that keeps the card at its top clock). The machine read `idle` before and after each, and neither is void:

| Pan at full speed, without the hold | Run 1 | Run 2 |
|---|---|---|
| Zoom 0.25, frame: median / 99th percentile / longest | 13 / 273 / 319 ms | 13 / 252 / 340 ms |
| Zoom 0.5, the same | 15 / 78 / 110 ms | 15 / 88 / 127 ms |
| Zoom 1, the same | 11 / 45 / 92 ms | 10 / 45 / 97 ms |
| Zoom 3, the same | 10 / 40 / 134 ms | 10 / 38 / 219 ms |
| Ground covered, zooms 0.25 / 0.5 / 1 / 3 | 781 / 398 / 199 / 66 m/s | 786 / 398 / 199 / 66 m/s |
| Frames with unmade ground, all four zooms | 0 of 4,313 | 0 of 4,435 |

- **The hold was not what made the pan's frames long.** They read the same with it on, to within the runs' own spread, so the time is the game's.
- **Memory and loading** are the first three runs'. The hold is off while the game loads, and its target is 1 MB of the graphics card's memory. While loading, memory never read above what it settles at: 5,535 MB at most for the process and 101 MB for the graphics card, read once a second until the game answers.

- **Loading** is from asking for Quick Start to a game that answers, with the assets ready and the planet file in the system's cache.
- **Routes,** from the order to the end of the tick of the first step, ticking back to back: 0.109 and 0.107 ms for one colonist, 1.73 and 1.77 ms for 20 asking at once. Always 2 game ticks. Timed at the last commit only.
- **Frames in play,** at the median, reach the 120 a second the game allows (8.33 ms) at every view and zoom, but for the river at zoom 0.25 in run 1 (11.5 ms), which neither later run repeated. The graphics card's part, in ms, runs 1 to 3:

| View | Zoom 20 | Zoom 8 | Zoom 3 | Zoom 1.5 | Zoom 0.75 | Zoom 0.5 | Zoom 0.25 |
|---|---|---|---|---|---|---|---|
| river | 0.77, 0.76, 0.77 | 0.73, 0.73, 0.73 | 1.27, 1.27, 1.27 | 1.60, 1.62, 1.62 | 2.89, 2.91, 2.92 | 4.03, 4.02, 3.97 | 1.38, 1.36, 1.39 |
| river-cover |  |  | 1.91, 1.92, 1.91 | 2.66, 2.67, 2.68 | 3.35, 3.37, 3.36 |  |  |
| coast | 0.90, 0.90, 0.90 | 0.92, 0.91, 0.91 | 1.04, 1.03, 1.03 | 0.58, 0.58, 0.59 | 0.76, 0.77, 0.76 | 0.93, 0.94, 0.93 | 0.46, 0.47, 0.45 |
| desert | 1.11, 1.10, 1.10 | 1.12, 1.12, 1.11 | 1.14, 1.14, 1.13 | 0.43, 0.42, 0.43 | 0.67, 0.66, 0.66 | 1.09, 1.07, 1.09 | 0.44, 0.44, 0.44 |

- **The main thread's part of a frame does not repeat** (river at zoom 0.5: 5.5, 4.7, and 7.0 ms), so a step can't be judged on it from two runs.
- **Main shows no unmade ground in a pan at full speed,** at zooms 0.25, 0.5, 1 and 3, straight west over grassland. At the farthest zoom that is 800 m a second, of which it covers about 780: a frame over 250 ms moves the camera by 250 ms only, so a slower game pans over less ground, and the distance is to be read beside the unmade ground. The camera asks for two chunks past the screen, and they are always there in time, though the longest frames take a third of a second. So the limit for the finished game is none.
- It is counted every frame, with the visibility cover off, at 64 by 36 points of the screen: a point whose chunk the frame didn't draw is unmade. Trees and plants still to come don't count.

**How a step is judged.** Time today's part and the new one side by side on the same work, and compare sizes the same way. If no part of loading takes more than 1.4 times its old time, the whole can't either, so each part is held to the limit alone. Graphics memory is added up over every chunk instead.

| Step | Number to meet |
|---|---|
| 3, 4, 7 | No case wrong. For 3, cutting and triangulating the same outlines (`BM_ControlStageArrangementCdt`): 1.4 times |
| 5 | Making a chunk, land, river, or shore: 1.4 times. Its ground in memory: 3.1 MB, against 2.51. The ground's GPU time, at every zoom: no slower. The graphics card's memory: 1.2 times main's in all |
| 6 | Growing the mesh: 1.4 times. A route, and any patch a colonist waits for: no slower. Memory for each placed obstacle: 1.2 times |
| 8 | No more unmade ground than main at the same speed |
| 9, 10 | Step 5's, with the lanes' room: 1.5 times to make, 3.3 MB |
| 11, 13 | The game itself, no slower than main |
| 14 | Sight, and step 6's again: no slower |
| 15, 17 | The whole first table |

- The 3.1 MB comes from the emptiest chunk, desert, which holds 3.17 MB in all (section 9.4). Nine amounts take 2.4 of it.
- **The graphics card has room.** A dry chunk hands it 0.1 MB more than today's, and one with water 3 to 5 MB less (section 2.6). The camera can hold 81 chunks when close in, so all dry that is about 8 MB more.
- A step that misses gets one round of tuning. Then work stops, and Kevin gets the choice.
- Parts can be slower together than apart, so step 15 measures the first table as soon as the game runs. Step 17 merges on that table and nothing looser.

### 13.2 Who does what, side by side

A file belongs to one lane, and no two lanes write the same file. The tests beside a file go with it. A lane that needs a change in another's file asks for it. Steps 1 to 8 come before the lanes, so they may touch any of these.

| Lane | Step | Files it owns |
|---|---|---|
| Ground | 9 | `libs/world/world/globe/`, `libs/world-view/world/rendering/globe/`, and `libs/world/CMakeLists.txt` |
| Water | 10 | `libs/worldgen/worldgen/globe/`, and `libs/worldgen/CMakeLists.txt` |
| View | 11 | `libs/world/world/camera/`, the rest of `libs/world-view`, `RenderFrame`, `RenderContext.h` and `WorldDepthSort` (`libs/assets/assets/placement/`), `SelectionSystem`, `WorldPointer`, `TerrainPolygonOverlay`, `CameraCommand`, `GameScene.cpp`, and the walking scene of step 8 |
| Buildings | 12 | `libs/sim/construction`, and `apps/world-sim/scenes/game/world/construction/` |
| Callers | 13 | `libs/world/world/coordinates/`, `Chunk`, `ChunkHold`, `ChunkManager`, `libs/sim/ecs`, `libs/sim/queries`, `libs/sim/conditions`, `libs/sim/CMakeLists.txt`, and the rest of `libs/assets` and `apps/world-sim` |
| Geometry | 14 | `libs/geometry`, and `libs/sim/nav/globe/` |

**The View lane owns the walking scene.** The Ground and Water lanes hand it finished pieces, and it puts them in. No lane's own tests wait for that.

Nobody writes the rest of `libs/sim/nav`, `libs/sim/vision`, or the rest of `libs/world` and `libs/worldgen/worldgen/sampling` before step 15. Other work stays out of those, and out of the mesh, route, and sight folders of `libs/geometry`, from step 6 on, because any copies in `globe` would miss it. A fix that can't wait goes into both.

**Agreed before the lanes start,** in step 3. They answer for today's map until step 15. In `libs/world/world/` unless said:

- **Places** (`libs/geometry/globe/`). The one form, `Place`; the one function that makes it, `placeToward`; and what a mover carries, `MoverPosition`.
- **Axes.** In every frame x runs east and y runs south, as the screen does.
- **What the ground answers,** at a place. The surface is `drawnSurfaceAt` (`chunk/TerrainSpeeds.h`). The biome, whether it is water, and how far the water is are `Chunk::biomeAt`, `isInsideWater`, and `distanceToWaterMm` (`chunk/Chunk.h`).
- **What the map answers** (`coordinates/`). A place's chunk is `WorldPoint::chunk`, the chunks near it `WorldGrid::chunksNear`, and its cube of space `WorldGrid::cell`, which is itself the name to file things under (`cellText` writes it, and `drawNumber` only feeds random draws). A point that hasn't been given a place is nowhere: `isSomewhere` says so, and nothing measures from it. A frame stands at a place, `Frame::at`, or at a chunk's middle, `Frame(chunk)`; `Frame::atCorner` is for what the ground keeps in metres from its chunk's north-west corner, as `WorldPoint::fromCorner` and `metersFromCorner` do. A chunk's four corners are `WorldGrid::outline`. From one place to another, however far, the distance is `distanceMeters` and the direction `directionTo`; `offset` is for places near each other. Step 13 adds a chunk's neighbours as a list and its pieces of about a given size (section 8.1), because only its own files ask. After steps 11 and 13 (the View lane's files have readers of their own), nobody outside `libs/world` reads a chunk's column or row.
- **What the view answers.** `WorldCamera::visibleGround` (`camera/WorldCamera.h`) gives the four corners as places, and `boxFrom` the upright box round them.
- **What buildings answer.** `ConstructionWorld` (`libs/sim/construction/`) keeps handing out corners as places (`Foundation::ring`, `Vertex::point`) and each structure's frame (`StructureGroup::frame`), whatever it stores.
- **One door each for nav and sight.** `sheetMillimeters` (`libs/sim/nav/NavCoords.h`) and `millimetersOf` (`libs/sim/vision/SightPoints.h`) stay the only way a place reaches them.

### 13.3 How much changes

About 400 files name `WorldPoint` or `ChunkCoordinate`, a third of them tests, and most only pass a place along. About 85 source files outside `libs/world` and `libs/worldgen` read the map's shape and are changed by hand.

### 13.4 First: what could still sink it

1. **North up.** Built. The ground's y runs south, as the screen draws it, so north is at the top. It came first because it settles which way y runs, in about 150 files that every lane works in.
   - Proof: a map of the landing beside the globe; scenarios 14, 27, and 35.
   - **Kevin sees:** Quick Start with north at the top, matching the globe. Needs: nothing.
2. **What main does now.** Built. Main measured against each line of the budget on an idle machine, graphics memory included (section 13.1). `scripts/perf.mjs budget` does it in one command, with a pan at full speed that counts unmade ground.
   - Proof: runs of main agree, all but the main thread's part of a frame.
   - Needs: 1.
3. **Places, and cutting lines.** Places, frames, and the side, circle, and crossing tests, written properly: section 3's rounding, in whole numbers, wider sums for the circle test, and 256-bit compares for order along an edge. `Arrangement` is made to work on flat points and on places, because buildings use it too. Places get section 6's one pass; flat points keep their loop (section 6). The agreements above are written out as function names.
   - Proof: the circle, rounding, and cutting rows of section 12, on every machine the checks run on, with the cases that broke the proof kept as tests. Why one pass leaves nothing crossing is written down with the code.
   - **Stop rule:** one wrong answer, one crossing left after a cut, or its number missed. Steps 4, 6, and 7 wait for a better method.
   - Needs: 2 for the number. Files: `libs/geometry/globe/`, `libs/geometry/arrangement/`, `libs/geometry/core/`, and the agreed calls.
4. **One outline for all water.** Built. Rivers, ponds, and the sea join into one outline that every chunk rounds the same way (section 2.4, `WaterOutline.h`).
   - Proved by an argument beside the code and by tests: nothing crosses after thinning, every loop closes, the area is right, and a chunk given only the patches it needs, in any order, matches its neighbours to the last bit.
   - Tested on water laid out by hand: rivers joining, a pond on a river, a mouth, islands, banks a hair apart, and three rivers joining on a corner of three chunks. Also on segments from `RiverNetwork2D`, run on its unit test's made-up world. Each on 0.1, 1, and 10 Earths, at the equator, 60 degrees, 51 km from a pole, and a pole.
   - Left for step 5: whole chunks (the tests used 44 m ones) and speed. Left for step 10: the planet's own rivers, bank noise, mouth flares, smoothing lines before they are made into patches, and a chunk that rings a pole.
   - The outline doesn't say which water can be waded. Nav decides, by asking for an outline of only the patches that block.
   - **Stop rule:** any case where two chunks differ, or lines cross. It has not fired.
   - Needs: 3. Files: `libs/geometry/globe/`.
5. **Time the new ground.** First the proof's ground as it stands. Then with nine amounts, snow drawn, and section 2.6's two changes to the shader. Then a chunk whose amounts come from a real generated planet.
   - Its river chunk uses step 4's real outline, on a river laid by hand. The planet's own rivers come in step 10, and are timed there.
   - Proof: the ground and edge tests of section 12.
   - Perf: an open land, a river, and a shore chunk, against the same three today (`BM_ChunkGenerate`, `BM_ChunkSampleAndGenerate`, `BM_TerrainPolygonBuilder`, `BM_TerrainDistanceField`, and `BM_ChunkMemory`); finding a place's chunk; and the ground's shader at every zoom, on dry ground, edges, and rivers.
   - **Stop rule:** any of its numbers missed. If tuning fails, Kevin chooses between paying the cost and one surface at each mesh point (section 11), after a look at its edges.
   - Needs: nothing for the first timing; 2, 3, and 4 for the rest. Files: the `globe` folders of the Ground lane, and the part of the Water lane's that reads the planet at a place.
6. **Nav, chunk by chunk, on places.** `PatchableMesh`, then corridor widths, routes, and labels. Every chunk's ground overlaps or touches the next, but places need no step like the flat `groundBoundaries`: cutting the outlines says what is on each side of an edge, and a ground edge with ground on both sides is left out.
   - Try sharing the code first, with the kind of point as a template parameter. The proof's `PathQuery.cpp` differs from the game's by about 120 lines, and `CorridorWidth.h` by 13. Copy only what sharing makes worse.
   - Test corridor widths by direct measurement (section 6).
   - Proof: overlapping outlines round a corner of three chunks, and across a pole where several meet, added and patched in shuffled orders. Each gives the routes of one built whole. The same at the equator and at 80 degrees. Neighbours use the same points along a border, each other's corners included (section 2.2). Bare ice too. Perf: `PatchableMesh.bench.cpp` and `NavMesh.bench.cpp`, against main.
   - **Stop rule:** any case that can't be made right, or a number missed. Then the lanes don't start, and Kevin gets the choice.
   - Needs: 2 and 3. Files: `libs/geometry/globe/`, and `libs/geometry/nav/` where code is shared.
7. **Join two structures.** Two begun apart, one turned from the other, joined with no gap for walking or for sight. It is a unit test on flat numbers and places, with no game round it. It also settles how far one structure may stretch.
   - Each structure keeps its own frame, and a piece bridges the gap (section 5). Nav and sight each ask for their own.
   - Proof: turns from a thousandth of a degree to five degrees, every wall thickness, walls from 1 to 100 m, meeting end to end, end to side, at corners, and at junctions of up to four walls. Three structures at one spot, and a door and a window beside a join. No route and no sight line gets through, and each building's own numbers don't change. The foundations are allowed to meet. Sight is tested with the game's own code, in one flat frame.
   - **Stop rule:** neither way closes every case. Then the lanes don't start. Kevin hears, having agreed that a join is never refused.
   - Needs: 3. Files: `libs/geometry/globe/`.
8. **Walk round a pole, in a test scene.** It is a scene in the game's program, on a planet the game generated. The game itself stays on the flat map until step 15.
   - **Kept by the switch:** the code that loads chunks round a mover (`libs/world/world/globe/`), and the code that turns their ground into nav patches (`libs/sim/nav/globe/`). Step 15 puts them behind `ChunkManager` and `NavigationSystem`.
   - Nav's ground is what each mover sees round him and 16 m more, a disc wherever he has been, as today. It is not whole chunks. A disc goes in once every chunk it needs is made and has its things placed.
   - **Thrown away in step 15:** the scene itself, `apps/world-sim/scenes/walk/`.
   - Faked: he walks his route by a simple loop, trees are stand-ins, the rock is a plain shape, and the camera and its stop are the scene's own. There are no rivers, buildings, needs, tasks, sight, saving, or HUD. Use a planet with land at a pole.
   - The camera goes to a colonist when he is double-clicked, once, and doesn't follow him, as in the game. Double-click him again past the pole and the view jumps to his side, turned to put north up.
   - Proof: the walked-distance test of section 12, run on today's map first to see it fail. Perf: walking and panning, with chunks loading.
   - **Kevin sees:** a test scene, not the game. He walks a colonist round the pole and over the top, on ground the game generated, and pans round the rock.
   - **Stop rule:** a lap or a route that is wrong, or its number missed.
   - Needs: 1, 5, and 6.

Steps 4, 6, and 7 run side by side, and 5 starts with its first timing.

### 13.5 Then: the lanes

All six run at once. They start when steps 1 to 8 are done and no stop rule has fired. None needs anything from another.

9. **The rest of the ground.** Everything else a chunk holds or answers: its ground at a place, the amounts of every biome, plant density, walking speeds, distance to shore, and the large-scale colour.
   - Proof: a chunk made alone and one made with its neighbours are the same; plant density is the same at 10 and 70 degrees. Perf: step 5's, for the whole chunk.
   - **Kevin sees:** the new ground in the walking scene beside today's, at a shore, a wood's edge, and a desert, close up and far out.
10. **Rivers, ponds, and landing.** Laid out from places on the globe, in true metres, with rivers that join and wide ones, and joined by step 4's outline. Water is handed to it as closed patches that share their cross cuts, smoothed first. A river is split where it gets 1.2 m wide: what is narrower can be waded, and goes in apart from the rest (`ChunkGroundArgs::wadedWater`), so that nav can tell the two. Rivers whose tile is a pole meet to one side of it and keep 10 m of dry ground between their banks and the pole (section 8.2). A stream that might come nearer is left out. A chunk's own water leaves out rivers under a wetland, as the ground has water there anyway, but the landing search still goes by them. It takes over from `RiverNetwork2D`, `PondNetwork2D`, `PlanetSampler`, `SpawnSite`, and `LandingSite`, which step 15 deletes.
    - Proof: river widths and pond sizes measured on the globe at several latitudes; no line where two rivers join or meet the sea; landings at several latitudes come down beside water; the widest river goes past both poles. Perf: step 5's, with the planet's own rivers and ponds.
    - **Kevin sees:** a river joining another and running into the sea, in the walking scene.
11. **The view can turn.** Drawing, sorting, clipping, and selecting follow the camera's turn, and each chunk is drawn turned from its own frame.
    - Proof: walls, light, order, and box selection are right at several turns.
    - Perf: the game's views with no turn and with a small one, against main.
    - **Kevin sees:** today's game with its view turned by a dev control, with real walls, doors, and trees. He picks how far a wall may turn before it is redrawn, if any of it shows.
12. **Each structure keeps its frame.** Walls and floors are stored in their structure's own millimetres, with a stored frame. Touching walls are joined before they are rounded (section 5), and joined structures use step 7's pieces.
    - The validator snaps or refuses a gap of 28 mm or more that is too narrow to walk through. Nav and sight each get their own pieces, and sight's are marked opaque.
    - `joinPieces` is also called, for sight, between a structure's own wall graphs that touch. Two that touch without a shared corner can part by a millimetre when rounded: 115 of 12,800 looks at such walls leaked without its pieces, and none with them.
    - Still to test: rooms across a join.
    - Files that change most: `StructureFrame`, `ConstructionWorld`, `SnapEngine`, and `ConstructionValidator`.
    - Proof: the construction suite, and scenarios 3, 4, 16, 20, 26, and 30.
    - Kevin sees nothing new until the switch. Two houses at 51 km need the whole game on the globe.
13. **Callers stop reading the map's shape.** They ask the questions agreed in step 3, and tests take places from the helper in `WorldPointTestSupport.h`.
    - Files: about 45 source files, among them `PlacementExecutor`, `SpatialIndex`, `TreeTraits`, `PointIndex`, `AgentSpatialHash`, `PlaceKey.h`, `Memory.h`, and `ChunkHold`, and most of the 85 test files that lay out a map.
    - The panels and dev views of section 7.4, and the herds of section 8.1 (`WildAnimals.cpp`).
    - Proof: the suites, and scenario 38. A herd's animals to the hectare don't change. Perf: chunk holds and placement, against main.
    - **Kevin sees:** the task list and the memory tab with a distance and a direction.
14. **Sight, and the rest of nav.** Sight, the seen area, sight through forest, door tags, and routing by what a colonist believes. `GeometryIndex` takes the join pieces.
    - Proof: the prototype's cases, and the existing suites moved to places. No sight through step 7's joins. Perf: `SeenRecord.bench.cpp` and `Visibility.bench.cpp`, against main.
    - **Stop rule:** step 6's.

### 13.6 Then: the switch

The branch opens when steps 9 to 14 are on main and no stop rule has fired.

15. **The switch.** One person does the core: the inside of `WorldPoint`, `Frame`, `WorldGrid`, `ChunkCoordinate`, and `Chunk`, and of `NavCoords.h` and `SightPoints.h`, becomes the new code. Then three people fix what no longer compiles.
    - Core files: `libs/world`, `libs/worldgen`, `libs/geometry`, `NavCoords.h`, and `SightPoints.h`. Deleted: `Sheet`, `SheetMapping`, `Lattice`, `LatticeNoise`, `NoiseLattice`, `ApronField`, `Period.h`, the flat nav and sight, the tile arrays, the old samplers, rivers, ponds, and landing code, the map's life-size latitude, the 60 degree edge, and the walking scene.
    - Things and movement: `libs/assets`, `libs/sim/construction`, `libs/sim/ecs`, `libs/sim/queries`, `libs/sim/conditions`, and `apps/world-sim`, but for the files named next.
    - Nav and sight in the game: the rest of `libs/sim/nav` and `libs/sim/vision`, `NavigationSystem`, `VisionSystem`, `PlayerVisibilitySystem`, `PlacedObstacleCollisionSystem`, `UseRoom`, `StoreOrDrop`, `GoalTaskRegistry`, and the nav and sight overlays.
      - Sight is given the pieces `joinPieces` makes between a structure's own touching wall graphs as well as those between structures (step 12).
      - `SightBodies` holds only edges, by body. What `GeometryIndex` holds beside them has to be kept by body and edge: each edge's wall id, the openings, each edge's previous edge, and each body's faces. The faces are worked out in the structure's own millimetres and not from places, because `facesOf` lets a corner be 1 mm out of line, which is as much as rounding moves it.
    - Drawing: the View lane's files of 13.2 (the walking scene is gone), and the `globe` folder in `libs/world-view`.
    - Proof: the game builds, Quick Start loads, and the walked-distance test passes in it. Perf: the whole budget, once, the day it runs.
    - **Kevin sees:** the whole game on the round planet, the day it runs. Colonists live, build, and walk to a pole, and two houses begun apart at 51 km are joined. What he says goes into steps 16 and 17.
16. **The poles.** The unbuildable ground, the landing refusal and its zone on the globe, the pan's stop, and the two poles as definitions that share the rock drawing.
    - Files: `ConstructionValidator` and the placing checks, the landing code, `GlobeView` and `WorldCreatorScene`, `WorldCamera`, scenario 27, and a new pole scenario.
    - Proof: the pole tests and the pole scenario. Perf: the view at the pan's stop.
    - **Kevin sees:** the rock, its note in the inspector, "the ground is unbuildable" at 49 km, and the no-landing ground on the globe.
17. **Put it right and merge.** One person.
    - Files: whatever the full run turns up; the scenarios' and `scripts/perf.mjs`'s recorded places, taken again because the world has changed; the table in section 9.4.
    - Proof: every suite, the "anywhere" test, and the full set of scenarios. Looks may differ from main's but not be worse. Perf: every line of the budget, or it isn't merged.
    - **Kevin sees:** the finished game, and says merge.

**The branch's stop rule.** Work stops and Kevin is told when any of these happens:

- Every file has been through one pass of compile fixes, and the game still doesn't build, load Quick Start, and let a colonist walk.
- A suite can only pass if the design in this document changes.
- The budget is missed, and one round of tuning doesn't mend it.

**Its limit** is two rounds of fixes after Kevin first sees it run. What is still wrong then is listed, and he picks: merge, go on, or drop it.

### 13.7 What doesn't work, and when

- **Main** works throughout. The new code sits beside the old, with its tests.
- **`round-planet`** doesn't build in the first part of step 15. After that the game runs, but some suites and scenarios fail until step 17, and the poles have no rules until step 16.

If a stop rule fires, the unused code goes, unless the answer Kevin picks still needs it. Perf checks follow the rules in [Testing](../testing/README.md).

## 14. Open questions

**For Kevin**

1. When a pole is open sea, nobody can walk there, so the player never sees that rock, until perhaps an aircraft (section 8.2). Is that fine?

A stop rule that fires, or a look that may be worse, goes to Kevin too.

**For the build to answer**

- What the new ground costs to make, to hold on the graphics card, and to draw. Step 5.
- Whether nav and sight on places are fast enough. Steps 6 and 14.

## 15. Historical addendum

The earlier version of this document is in this file's history. The development log and some code comments cite its numbers, so what they need is here.

### 15.1 Kevin's earlier rulings that still hold

Those with a quote are in his words. The rest are short forms.

- **1.** "We need to handle a building or a player controlled entity on the other side of the world. So we need a system that scales globally with no precision drop." Where gameplay happens, the chunk is made, loaded, and simulated.
- **4** and **8.** Two far colonies are both fully alive at once. Ruling 1's last sentence keeps far ground alive.
- **5.** One continuous world that a colonist could cross on foot.
- **6.** Walking east brings you back from the west: "Yes, from the start".
- **7.** The same valley whichever landing reaches it: "Yes, the planet decides".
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

Number 11 was a question, whether a 100 by 100 box draws the same everywhere. It keeps its size and shape, and near a pole it turns on the screen as the view does (section 7.1).

Ruling 28, "Keep 45 for now", ends with the map (section 13, step 15). Rulings 9, 14, 27, 29, and 43 were about the old layout. Ruling 42's north always up stays; its slowed turn near the pole doesn't. Build choices 19, 21, 34, 36, 39, and 40 still hold, in sections 5.1, 8.1, 9, and 10.4.

### 15.2 Old section numbers

Old number first, then where it is now.

- 1 is 1, but its rule 11, square chunks, is replaced by 2.2. 2.5 is 2.2, 2.6 is 5, and 2.7 and 2.8 are 2.4.
- 3 and 3.1 are 3 and 3.2. 4 is 4. 5 is 5.1. 6 to 6.2 and 13.1 are 6. 7 and 7.1 are 7. 8 is 8.1. 9 is 9.
- 9.1 is 10.1. 10 is 10.4, and 12 for the tests. 11 is 10.2 and 10.3. 12 is 11. Decisions is 15.1.
- 2 and 2.1 to 2.4 are gone, and the built map goes in section 13, step 15. The old 13 is gone too: its steps 1 to 18 are built, and 19 is replaced by section 13.
