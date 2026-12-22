# World coordinates

**Companions:** [Chunk Management System](./chunk-management-system.md), [3D to 2D Sampling](./3d-to-2d-sampling.md), [Landing Sites](./landing-sites.md), [Nav Mesh: One Mesh, Variable Resolution](./nav-mesh-variable-resolution.md), [Building & Construction Architecture](./building-construction-architecture.md), [Player Visibility](./player-visibility.md), [Terrain Polygons Architecture](./organic-terrain/terrain-polygons-architecture.md)

How a place in the 2D world is named, stored, and computed with, so that a colonist, a wall, or a fire on the far side of the planet behaves exactly as one at the landing does, so that walking east long enough brings a colonist home from the west, and so that the poles can be ordinary ground.

Terms: a **sheet** is one flat grid of 512 m chunks. The **main sheet** covers the planet between 60 degrees south and 60 degrees north and closes on itself east to west (the **wrap**). A **cap** is the round sheet over a pole. A **join line** is where the main sheet meets a cap. A **world point** is a place: a sheet and two whole numbers of nanometres on it. An **offset** is the gap between two nearby points, in float metres. A **frame** is a flat patch of a sheet around one anchor chunk, where ordinary flat maths is valid. The **local scale** at a latitude is how large the planet's features are on the sheet against life size. The **seam meridian** is longitude 0, where a stored `x` on the main sheet jumps from the width back to zero; nothing in play can tell it from any other meridian. A point is **native** when it is on the sheet whose side of the join line it stands on. A structure's **home sheet** is the one its points are stored on, which can run past the line. The **turn** at a place is the angle between the two sheets' axes there. `WorldGrid` is the object that knows the sheets.

---

## 1. Rules

1. Gameplay happens anywhere on the planet with no loss of precision. A world point resolves one nanometre everywhere, and the precision and the result of any computation depend on where things are relative to each other and to the chunk they stand in, never on how far they are from anywhere else.
2. Any number of places are simulated at full detail at the same moment. Nothing in the coordinate system is tied to the camera or to one privileged place.
3. The ground is one continuous world on three sheets of square 512 m chunks: the main sheet and a cap over each pole (section 2). A colonist can walk from any place to any other.
4. The main sheet wraps east to west. A colonist who keeps walking east arrives back where they began, and paths, walls, and sight work across every meridian alike. No meridian is special.
5. The planet decides the ground. The sheets are fixed to the planet's latitude and longitude, so a spot is the same chunk with the same trees and rocks whichever landing reaches it. The landing is a point like any other.
6. Shapes are true everywhere. Each sheet keeps the shape of what the planet hands it: a round lake is round at every latitude. What changes with latitude is one number, the local scale (section 2.2).
7. Anything made in the game is the same size everywhere. A 100 m by 100 m foundation, a colonist, a tree, and a river's width are the same number of pixels at the join line as at the landing. The local scale applies only to where the planet's features sit and how large its regions are.
8. Wherever gameplay happens, the chunks under it are generated, loaded, and simulated (section 9).
9. There is no bare `x, y`. A stored place is a world point, stored exact geometry is millimetres on a named sheet, and a computation runs in a frame near its subject.
10. Points are exact and offsets are floats. Subtracting two points gives a float offset the short way round the planet; adding a float offset to a point gives a point. Everything a system does between those two steps (steering, distances, dot products, tolerances) is ordinary float maths on small numbers.
11. Chunks are always square and always 512 m.
12. Exact geometry stays on one sheet. A wall, foundation, drawn area, or mesh triangle has all its points on one sheet, and that sheet's numbers carry on past the join line, so the thing itself can stand across it (section 2.6).
13. A join line has no effect on play. The player never learns that there is more than one sheet: nothing is refused, slowed, or drawn differently because of where a line runs. Section 2.8 lists what falls short.

## 2. The sheets

A sphere can't be laid flat without stretching it or cutting it, so the misfit has to go somewhere. Here it goes into a local scale that stays between 0.71 and 1.41 over the whole planet (at Earth radius, and within 2% of that at any allowed radius), and into two join lines at 60 degrees. Section 12.3 weighs the other places it could go.

### 2.1 The main sheet

The main sheet is a shape-preserving cylinder (a Mercator projection) fixed to the planet: +x is east, +y is south, and south is +y everywhere on it, so north is up on a screen whose y runs down. Columns run around the planet and wrap. Rows run from the northern join line to the southern one and do not wrap.

- `x` is measured east from longitude 0 and `y` south from the equator.
- A row is `N` chunks around, columns `0` to `N - 1`. `N = 256 * round(2 * pi * R * c / (512 m * 256))`, with `R` the planet's radius and `c` the literal constant `0.70710678118654752` (the cosine of 45 degrees, written out so no library call decides the world's layout). The sheet is `W = N * 512 m` around.
- `N` is a multiple of 256 so that the nav mesh's bucket cells, 256 mm doubled up to 1,048.576 m, divide the width exactly at any radius (section 6).
- The sheet's scale is `s = W / (2 * pi * R)`, within a few percent of `c` at every allowed radius, so the sheet is life size near 45 degrees.
- Rows run `-M` to `M - 1`, `M = floor(R * s * j / 512 m)`, with `j` the literal constant `1.3169578969248166` (the natural logarithm of 2 + sqrt(3), which is `atanh(sin(60 degrees))`), written out for the same reason as `c`. Row `-M` is the northernmost. The join lines are the outer edges of the last rows, at or just under 60 degrees: `y = -Y` in the north and `y = Y` in the south, `Y = M * 512 m`.

For a point `x` metres east and `y` metres south of the sheet's zero, latitude positive to the north:

```
longitude degrees = x * 360 / W
latitude          = -asin(tanh(y / (R * s)))
y                 = -R * s * atanh(sin(latitude))
local scale       = s / cos(latitude)
```

`worldgen` owns the mapping (it replaces the landing-centred projection) and hands the samplers latitude and longitude as before, longitude taken into the -180 to 180 range they use. It uses the deterministic maths the planet pipeline already uses (`exp`, `atan2`, `sin`, `cos`) and one function of its own. Latitude is taken as `atan2(sinh(u), 1)` with `u = -y / (R * s)` and `sinh` built from one `exp`, which is `asin(tanh(u))` held closer near the poles; the inverse's `atanh(sin(latitude))` is half the natural logarithm of `(1 + sin) / (1 - sin)`, and that logarithm is `worldgen::naturalLog`, a series written from exact operations only (`frexp` for the exponent, then 21 odd terms of `2 * atanh(z)`), so it is the same on every platform. The local scale is `s * cosh(u)`, from the same `exp`.

At one Earth radius: `N` = 55,296 chunks (28,311.552 km around), life size at 44.99 degrees, `M` = 11,590 rows each way (5,934 km from the equator to the join line at 60.00 degrees). Planet radii from 0.1 to 10 Earth radii give `N` from 5,632 to 552,960. `WorldGrid` refuses a radius outside that range itself: the widest sheet uses all but a sliver of a point's bits (section 3).

### 2.2 The local scale

A planet feature of true size `d` at some latitude is `d` times the local scale on the sheet, in every direction alike.

| Latitude | Local scale |
|---|---|
| 0 | 0.71 |
| 15 | 0.73 |
| 30 | 0.82 |
| 45 | 1.00 |
| 50 | 1.10 |
| 55 | 1.23 |
| 60, the join line | 1.41 |
| 70, on a cap | 1.36 |
| 80, on a cap | 1.33 |
| The pole | 1.32 |

- **What scales:** where the planet's features sit and how large its regions are. A biome region, a coast, a lake's outline, and the course of a river come from the globe, so at the equator they are 0.71 of their globe size and at the join line 1.41 times it, with their shapes kept.
- **What does not:** everything made at game scale. Colonists, trees, rocks, ground texture, river widths and meanders, buildings, speeds, and sight distances are in sheet metres and are the same everywhere (rule 7).
- **A length is compared in the space it was measured in.** A globe length compared with a globe distance (the biome blend band, a pond's distance to water) stays on the globe and takes no factor; it shows on the sheet at the local scale by itself. A globe length added to a sheet length is multiplied by the local scale first: the planet-tile term of the river-gathering reach is the one case. A river's meander, its feeders' length, and their spacing are made at game scale and are in sheet metres, so a river looks the same at every latitude.
- **Distances.** A walk between two places is their globe distance times the local scale along the way, so the landing pane's globe kilometres and a colonist's walked kilometres differ by that factor. A walk right round the main sheet is `W` at every latitude.
- **Where a place is on the planet** (for sun angle, day length, climate, and anything else that depends on it) is read as latitude and longitude from the sheet, never as a sheet distance.

### 2.3 The caps

Each cap is a shape-preserving disc (a stereographic projection) centred on its pole. The pole is an ordinary place on it, at the cap's zero. Cap chunks are numbered from the pole, columns and rows can be negative, and nothing wraps.

A cap is the main sheet carried on past its last row, and only the main sheet's own numbers are needed to say so. With `rho = W / (2 * pi)`, a place at main-sheet `x` and `y` is on a cap at

```
angle             = x / rho                         (which is the longitude)
r                 = rho * exp(-(|y| - Y) / rho)
north cap         : ( r * sin(angle),  r * cos(angle))
south cap         : ( r * sin(angle), -r * cos(angle))
```

- Longitude 0 runs from the pole toward +y on the north cap and toward -y on the south cap. At longitude 0 the caps' axes are the main sheet's, so a colonist who walks north over the line there keeps going up the screen.
- **The turn.** Turns are measured from +x toward +y, clockwise on the screen, as item turns are. A direction on the main sheet turns by `-angle` going to the north cap and by `+angle` going to the south cap. Both are plain rotations, so nothing is mirrored.
- **North up.** The view turns a cap by `+longitude` in the north and `-longitude` in the south to put north at the top. On the main sheet that turn is zero.
- `r = rho` on the line, so a cap's radius is `rho` and its edge is exactly `W` around. The scales match there.
- The local scale on a cap is `2 * p / (1 + cos(a))` at angular distance `a` from the pole, with `p` the scale at the pole, set by the match at the line.
- A cap chunk exists if any of it lies within the cap's radius plus 8 m. The 8 m puts cap ground under the main sheet's edge, so no gap can show where the two are drawn (section 7).

At one Earth radius `p` is 1.32 and the cap's radius is 4,505.9 km (8,801 chunks). On the smallest planet the radius is 458.9 km.

### 2.4 The join lines

A join line is straight on the main sheet and a circle on the cap. Both sheets keep shapes and agree on scale along it, so the ground matches across it in shape and size; one side's straight line is the other side's arc.

- **Which sheet a thing is on.** The one on whose side of the line it stands. The main sheet's rows decide: a place in one of them is the main sheet's, and every other place is a cap's.
- **Crossing.** `WorldGrid::across(point)` gives the same place on the other sheet and the turn there. A mover that steps over the line is moved to the other sheet, and what it holds as a direction is turned. Sizes and speeds do not change.
- **How exact it is.** Each point goes across by itself, to within a few nanometres (section 3), so a line of any length lands where it should. What changes is distance: numbers of one sheet carried `d` past the line are off in size by `d / rho`, which is 0.02% at 1 km on Earth and 0.22% on the smallest planet. The cheaper way, one flat turn for everything near an anchor, is off by `d * d / (2 * rho)` at `d` from the anchor:

| Distance from the anchor | Earth | Smallest planet |
|---|---|---|
| 100 m | 1.1 mm | 11 mm |
| 400 m | 18 mm | 174 mm |
| 1 km | 0.11 m | 1.09 m |

  So the simulation always takes points across one by one. A turn is for directions, never for places, and a box or an outline crosses as its corners. Moving a whole frame's numbers by one shift, which is exact between two frames on one sheet, is refused between two sheets. The one thing moved whole is a building that changes home, on purpose, because its shape matters more than a few millimetres of ground (section 2.6).
- **Until the caps exist** (step 19), a join line is the end of the world. A push that would carry a mover past it clamps him to the last row. Movement, collision, and commands stop there; the nav mesh itself isn't cut at the line, so a route can bend past the last row and have its waypoints clamped back, which is a bug with its own fix. A shape drawn past the northern line is refused. At the southern line the pointer is clamped onto the line first, so the shape is flattened against it.

### 2.5 Neighbours across the sheets

`WorldGrid` is the one way to get from a chunk to another: `neighbor(chunk, columns, rows)`, `chunksNear(point, radius, out)` (into the caller's buffer, so a look each frame allocates nothing), and `chunksCovering(ring)`. They wrap the column on the main sheet. Near a join line they answer with native chunks of both sheets, so a caller that asks for what is near a point gets the ground over the line without knowing there is one, and `cellsNear` does the same for cells. The forms that take a box by its low corner and size (`chunksCovering`, `cellsCovering`, `eachCellCovering`) stay on that corner's sheet: a caller near a line gives the ring or the circle. `neighbor` is for a chunk's own lattice: it answers with chunks of the same sheet and reports one past the edge as absent. `ChunkCoordinate` carries its sheet and has no public arithmetic; its distance helper, `chebyshevDistance`, lives on `WorldGrid` and knows the wrap (decision 35). No other code adds to a chunk coordinate or loops from a minimum column to a maximum one.

### 2.6 Structures across a line

A base grows any distance across a line, and two bases begun on opposite sides join, sharing walls, foundations, seams, and rooms.

**One home sheet.** A structure's points are all in one sheet's numbers, which stay valid past the line, so its walls are straight, its corners are square, and every exact test runs as it does anywhere else.

- **Which sheet.** What joins a structure takes its home, however far over the line. A new structure takes the home of the nearest one within 2 km, blueprints counted, as long as that puts it no more than 2 km past the line in that home's numbers. With none, its home is the sheet it stands on. The distance is the straight gap between outlines, and a tie goes to the lower id.
- **Why 2 km.** It's as far as a colonist is offered work (section 9), so a colony is nearly always in one home from its first foundation, and two of its buildings grow together with nothing to convert. The size drift at 2 km is 0.04% on Earth and 0.44% on the smallest planet.
- **What isn't in home form.** Items, crates, stands, builder spots, and dropped materials are single places and are native. A point leaving construction for the rest of the game is made native on the way out.
- **Who reads it.** Item clearance near a wall is judged in the wall's home sheet, with the item taken across. Nav, collision, sight, and drawing take the outline across, corner by corner, into the sheet they work on. A sliver of a millimetre or two can open between two walls' outlines at a T-join there, far narrower than any mover.
- **Tools align to the screen.** The tools' two square axes are the view's, taken when a draft starts and turned into the home sheet's numbers. An item's stored turn is the turn the player sees less the view's. Snapping to walls and corners that exist needs no change, since those directions come from the shapes.
- **Areas follow the same rule.** No field or drawn work area exists yet. When one does, it is a structure for this purpose.

**Re-homing** is the rare path: two bases begun more than 2 km apart, on opposite sides, that grow to within 64 m of each other. Whole buildings are moved into the other sheet's numbers. Nothing is bent or resized, so walls stay straight, corners stay square, and rooms keep their size. What gives is the ground: a building ends up a little off where it stood.

- **When.** Pieces within 64 m are one structure whatever their homes (`kStructureJoinMillimeters`). The 64 m is the straight gap between outlines, not a gap along each axis, which would depend on the sheet. When a commit would leave two homes in one structure, every piece of it takes one of them. If the move would bring another piece within 64 m, that piece is gathered too and the move is worked out again from the same old numbers, so everything moves once however many bases meet. The span limit (section 5) is checked on the result before anything is stored, as it is for any base; nothing else about a join is refused.
- **Which home.** The one that makes the greatest slide least, a tie going to the home of the lowest id. That is nearly always the smaller base moving.
- **What moves as one.** A building: foundations that touch, with their extensions, pending removals, walls, doors, and rooms. Buildings with open ground between them move separately, since a slide grows with the size of what moves. Two whose lane would come out narrower than the clearance foundations keep (0.7 m), by more than the rounding, move as one, so a lane a colonist could walk stays one they can walk.
- **How.** By one turn and one shift, the turn being the one between the sheets at the middle of the building, and the middle staying where it stood. Anchored where the bases meet instead, the slide would be two to four times as large.
- **The slide.** A point `d` from the middle of a building whose middle is `h` from the line ends up off its old ground by about `d * h / rho + d * d / (2 * rho)`. The first part is the sheets' difference in size, the second their difference in turn. The greatest slide of a building twice as long as it is wide, Earth first and then the smallest planet:

| Length | Middle on the line | 1 km from it | 5 km from it |
|---|---|---|---|
| 30 m | under 0.1 mm, 0.3 mm | 4 mm, 37 mm | 19 mm, 0.18 m |
| 100 m | 0.3 mm, 3.4 mm | 13 mm, 0.13 m | 62 mm, 0.61 m |
| 400 m | 5.5 mm, 55 mm | 55 mm, 0.54 m | 0.25 m, 2.5 m |

- **Which way it slides.** A building on its home's own side draws in from the ground round it, by nearly all of that at its ends. One that already stood over the line, and now takes the home of the side it stands on, comes out by as much.
- **What goes along.** Everything standing in or on the building, by the same turn and shift, then made native: furniture with its turn, stations, storage, crates, items, colonists and animals, install targets, builder spots, work targets, the footprints goals and marks hold, and every remembered or claimed place of a carried thing. So does an item, a crate, or a mover outside it that stands nearer its outline than the slide there, so a wall never comes to stand on anyone. Every store of places is on one list that this reads, and a new store joins it.
- **What stays.** The ground, water, trees, rocks, and marks on those. A blueprint's site is scanned again. A tree or rock whose base a built outline comes over is taken away with no yield. A wall that ended at a trunk or at the water can end up the slide short of it or over it. An edge that comes out over water has a strip of floor nobody can stand on, as wide as the slide.
- **Work goes on.** Tasks, claims, deliveries, and work done carry over. Routes and wall stands are worked out again.
- **Rounding.** Every point takes the nearest millimetre, so it lands within 0.71 mm of its exact place, and points that were one stay one. That alone isn't enough, because the overlap test has no slack. In a model of buildings of four and twelve foundations with staggered corners, after one move 5% to 8% of the touching pairs overlapped by that test and about one pending removal in ten could never have been finished. So the contacts are listed from the old numbers (a corner on an edge, a wall in its host, an extension on its target, a removal's part and the outline it leaves, walls that close a seam) and checked in the new ones by the game's own tests, with nothing loosened. Where one fails, a corner takes one of the eight millimetres round it, until all hold. In the model that always worked: 4,320 moves, up to three one after another, at most 10 corners each. If it ever didn't, the building is shifted by a fraction of a millimetre and rounded afresh.
- **The draft shows the result.** While a draft would join two homes, the tools snap to a copy with the move already made, the draft's own points included. It holds positions only, it's worked out again when construction's version moves, and it goes when the draft is cancelled. The commit stores that copy, so the point a player snapped to is the point they get, to the bit.

**What is true afterwards**, whatever was standing or half done:

- No two foundations overlap by the game's own test, what touched still touches, and nothing touches that didn't.
- Every wall is inside its host, and inside what a pending removal will leave if it was before.
- Accepted work finishes: extensions merge, removals complete, walls and doors go up and come down.
- Rooms and seams are the same ones, with their ids and names. A room is carried across, not found again.
- **An edit isn't refused for a limit that was broken before it.** Rounding can leave a side drawn at the least length a millimetre short. An edit is judged on the corners, edges, and pairs it changes, and only for what it makes worse. This is the rule for every edit, moved or not, and the doors' margin check already works that way.

Weighed and not chosen:

- Always taking the sheet a structure stands on, which makes re-homing ordinary.
- Letting a structure overhang the line by a fixed margin, which only moves the wall the player runs into.
- Re-homing corner by corner. Corners stay on their ground to 0.7 mm, but a straight edge then bows by `L * L / (8 * rho)`, 44 mm over 400 m on the smallest planet, against a wall set 2 mm inside it. Everything that rests on an edge needs repair, and the corners added for that break the rules on spacing and clearance at the next edit.
- Moving the whole base as one piece. The slide then grows with the base: 1.4 m at the ends of one 2 km long on the smallest planet, even lying on the line.

### 2.7 The ground at a line

The main sheet's ground doesn't change by a bit. The cap does all the matching.

- **What differs.** Both sheets ask the globe the same questions, but not at the same places: biome weights and elevation are read at chunk corners 512 m apart and interpolated, and the corners don't coincide. On the smallest planet, where a planet tile is about 265 m, that alone moved where a coast meets the line by about 300 m in a model of it. Everything drawn from a lattice differs too: biome edge noise, bank and shore noise, groves, ponds, texture.
- **Fields blend.** Within 1 km of the line a cap works out the main sheet's value at the same place, through `across`, as well as its own. The main sheet's share is all of it at the line and none at 1 km. Interpolated biome weights and elevation are mixed by share. Noises are mixed about their mean: the mean, plus the cosine of an angle times how far the main sheet's value is from it, plus the sine times how far the cap's is. The angle goes from zero at the line to a right angle at 1 km, smoothstepped. So the ground is no smoother in the blend than outside it, and no higher. (Grove noise runs from 0 to 1 about 0.5, so mixing the values themselves would lift it to 0.71 on average halfway, past the 0.70 where thickets begin.) The result is clamped to the noise's own range, since the bank noise's reach (`kMaxWarpMm`) has to be a true bound. Biome edges, groves, and the edges of grass, dirt, and sand come from those fields and need nothing more.
- **Rivers.** A river tile's centre is the main sheet's place for it taken across, on both sheets. A segment that can reach the main sheet is worked out there and carried over point by point.
- **Ponds** that touch the line are the main sheet's, carried over. A pond of the cap's own that would reach the line, or overlap a carried one, is dropped.
- **Water at the line.** Over the last 16 m a cap's water field turns into the main sheet's, so both draw the same waterline before either is cut. What is left is the width of a drawing step, a few tenths of a metre, and it's pinned: the main sheet's crossings are the list, the cap's are matched to them, and each match is drawn to the main sheet's exact point over 8 m. A cut cap chunk works out the main sheet's last row for itself, so nothing has to be loaded first.
- **Matching the crossings.** Counting along both lists doesn't work, because a coast grazing the line gives one side a pair the other hasn't, and every match after it is then off by one. The match taken is the one with the least total distance. It keeps the order along the line, pairs land-to-water only with land-to-water, and may leave out two neighbours on either side, at the cost of the distance between them. The cap adds a pair that only the main sheet has, and drops a pair of its own that the main sheet hasn't. It's worked out for a whole stretch of line at a time, between places where both sides have agreed on land or water for 4 m. A chunk reads past its own ends to where its stretches end, so two chunks that share an end match alike.
- **Things on the line.** A tree or rock belongs to the side its base stands on, and a herd to the side its spot is on. One over the line is dropped after its draws, so no other candidate moves. A cap's candidates give way to the main sheet's near the line, by the border-strip rule of section 8.
- **Texture.** Cap ground dissolves from the main sheet's texture lattices to its own over 32 m. The shader reads the main sheet's lattice by a turn and a second-order term about the chunk's centre, within 0.1 mm, and the CPU uses the same map where it has to agree.
- **At a pole** nothing degenerates: the zero of a cap is the corner of four ordinary chunks.

**Tolerance.** A waterline's two ends at the line are within 1 mm, the same number on both sides, and the bend there is no sharper than the sharpest the same waterline has in the 100 m either side. Biome weights at one place on the line agree within 0.001. It's measured by walking the whole of both lines on the test sheets, and 200 stretches of 2 km plus every river crossing and every coast that meets the line at under 5 degrees, on an Earth-sized planet and the smallest. Texture is judged by eye. Main-sheet chunks, the last rows included, are hashed before and after and must be equal.

### 2.8 What a player could still notice

None of these changes what a colonist can do, but for the last case under "A building shifts".

- **North near a pole.** Within about 57 km of a pole north moves round faster than the view is let turn, so north isn't quite up, and which way up a place is shown depends on how the camera got there. Pan straight over the pole and the view needs up to 180 km of panning to come round. Removing it means a view that spins or one that isn't north up. For the same reason two buildings drawn square to the screen a few kilometres apart there aren't parallel.
- **The day dial over a pole.** The sun keeps its height, but its place along the dial's arc swings to the other side as the view passes over. Every longitude meets at the pole, so nothing removes it.
- **Size.** A building in the other sheet's numbers is drawn small: at 2 km over the line by 0.04% on Earth and 0.44% on the smallest planet, which is 44 cm on 100 m. Only one unbroken base that goes on past that drifts further. Removing it means re-homing a base as it grows.
- **A building shifts, once.** When two bases begun more than 2 km apart join, the buildings of one move off their ground by the slide of section 2.6, with everything in them. For a 30 m house 1 km from the line that is 4 mm on Earth and 37 mm on the smallest planet, and a player zoomed in on it there would see it jump. A gap at a tree or the water's edge opens or closes by that much, and a tree it comes over is gone. It takes one unbroken building hundreds of metres long, kilometres over the line on a small planet, to slide by half a metre or more. Then a wall can stand visibly off the bank it was built to, and floor that comes out over water can't be stood on.
- **Texture.** The 32 m dissolve, if someone looks for it.
- **Polar ice** draws as open water. That has nothing to do with the join, and it's separate work.

## 3. World points

```cpp
namespace world {

    enum class Sheet : std::uint8_t { Main, North, South };

    class WorldPoint {
      public:
        WorldPoint();  // the main sheet's zero
        WorldPoint(ChunkCoordinate chunk, glm::dvec2 metersInChunk);
        static WorldPoint fromMillimeters(Sheet sheet, geometry::Vec2i64 sheetMillimeters);

        Sheet sheet() const;
        ChunkCoordinate chunk() const;           // floored
        glm::dvec2 metersInChunk() const;
        geometry::Vec2i64 millimeters() const;   // sheet millimetres, nearest, ties up
        bool onMillimeterLattice() const;

        bool operator==(const WorldPoint&) const = default;

      private:
        std::int64_t xNanometers;  // main sheet: 0 up to the width, east of longitude 0. Cap: from the pole, signed
        std::int64_t yNanometers;  // main sheet: south of the equator. The sheet rides in the two top bits,
                                   // so y is read through a sign-extending shift
    };

    using PointRing = std::vector<WorldPoint>;  // a closed ring of points on the millimetre lattice

    glm::vec2 offset(WorldPoint from, WorldPoint to);        // metres, the short way round
    glm::dvec2 offsetExact(WorldPoint from, WorldPoint to);  // the same, as exact as a double
    double distanceMeters(WorldPoint a, WorldPoint b);
    WorldPoint operator+(WorldPoint point, glm::vec2 offsetMeters);
    WorldPoint operator+(WorldPoint point, glm::dvec2 offsetMeters);
    WorldPoint lerp(WorldPoint a, WorldPoint b, double t);   // integer at the ends: lerp(a, b, 1) == b
}
```

- **Sixteen bytes, one native form.** Every place has exactly one native encoding: the constructors reduce `x` into the main sheet's width and leave a cap's signed, so two native points are the same place if and only if their bits are equal. Everything stored is native except a structure's points, which are on its home sheet (section 2.6) and are compared only with each other. Points hash (`std::hash<WorldPoint>`) and compare as integers, which is what the game needs of them wherever a position is an identity (remembered places, claims, loose piles, removed-entity records).
- **One nanometre everywhere.** The widest sheet is under 2^58 nm, so a signed 64-bit integer holds any place with room for the sheet. A nanometre is fine enough that no mover is too slow to register in one frame (1 nm a frame at 1,000 frames a second is a micrometre a second), so adding an offset rounds once and nothing is carried on the side.
- **Millimetres are an exact division.** Committed geometry lives on the millimetre lattice. `fromMillimeters` and `millimeters` convert, to the nearest millimetre with ties up, the one tie rule every rounding to the lattice uses; `onMillimeterLattice` says whether a point is on it. Finding a chunk or a cell floors.
- **One grid is active.** `offset`, adding, `fromMillimeters`, and `Frame` need the sheets' sizes. They read the active `WorldGrid`, which a world installs for its lifetime (`WorldGrid::Scope`) and which is read-only while installed. The game has one world at a time; a test installs its own for the length of a fixture; code that runs with no world (the asset tools) never touches a point.
- **Offsets are the short way round.** `offset` subtracts in integers, brings the `x` difference into plus or minus half the width on the main sheet, and only then converts to float metres. Between points a few kilometres apart the result is exact to the float's own spacing at that length (0.06 mm at 1 km). For two points exactly half the planet apart the offset points east, the one case where `offset(a, b)` is not the negative of `offset(b, a)`; nothing steers by an offset that long. `offsetExact` is as exact as a double, a few nanometres at Earth radius: it is for ranking and distances, never for rebuilding a point.
- **Adding rounds to the nearest nanometre**, ties up, and stays on the point's sheet, past the join line too: a point can lie up to a frame's reach past its sheet's edge, in home form. It is clamped only there. No chunk of that sheet exists under it, so `chunk()` is asked of a native point. Until step 19t adding from a place in the main sheet's rows stops just inside the last one, since nothing that moves or builds may cross yet: `WorldGrid::openPastEdge` is that one rule, home form starts from `Frame::atHome`, and `step` crosses. A non-finite offset is a programming error: asserted, and in a release build the point is returned unchanged.
- **Going across.** `WorldGrid::across(point)` answers the place on the other sheet and the turn. `native(point)` answers the native form, and is the point itself when it is native already. `step(point, offset)` is what a mover calls: it adds, makes the result native, and answers it with the turn, zero nearly always. The sum stops a frame's reach past the sheet's extent on each axis, so a longer offset lands short. The one function every position is written through makes the point native, so no `Location` is ever in home form.
- **How `across` is computed.** Exponential, logarithm, sine, cosine, and arctangent from exact operations only, in the manner of `worldgen::naturalLog` and to a double's full accuracy. The planet pipeline's functions promise one part in 10^9, which is millimetres on an Earth-sized cap. One crossing, either way, lands within about 1 nm of the true place on the smallest planet, 3 nm at Earth radius, and 20 nm at ten times it (the worst seen over tens of thousands of random places); crossing and coming back is off by up to 10 nm at Earth radius and 80 nm at ten times it. The result is the same on every machine. So nothing stored is sent over and back, and `native` moves a result that rounds to the wrong side of the line in by those nanometres, so the native form of a native point is itself.
- **No hysteresis on a position.** A mover pacing along a line changes sheet at each crossing, and it costs one conversion. What has to hold still, a route's mesh and a structure's home, is fixed when it is made.
- **Offsets across sheets.** `offset(from, to)` between sheets takes `to` across onto `from`'s sheet, and answers in that sheet's axes. It is for near things: past 16 km it is refused, since by then the sizes disagree by 3.5% on the smallest planet, whose caps are only 459 km in radius. `distanceMeters` farther apart than that is the globe distance times the local scale halfway. The two ways round differ by `d / rho` in length and by the turn in direction, so sums over a pair (a collision's push) are done once, on the sheet of the one with the lower id, and turned for the other.
- **The chunk is one floored division** by 512 m in nanometres. `point.chunk()` is the chunk to load, the bucket to index, and the key generation hashes.
- **The fields are private.** `a.x - b.x` does not compile. Every difference goes through `offset`, which knows the wrap.

### 3.1 What goes wrong, and the rule for each

| Hazard | Rule |
|---|---|
| Rebuilding a far point from a float offset: `a + offset(a, b)` is not `b` when they are far apart | Use `lerp(a, b, t)` or keep the point. Float offsets are for nearby things; `offsetExact` and `distanceMeters` are for ranking far ones |
| Holding a position in floats and writing it back | A float can't hold a point: it resolves a nanometre only within 17 mm of its anchor. Frame floats are working copies. A position changes by adding a small offset to the stored point |
| Averaging points, or taking a bounding box | Do it in a frame (section 4). A box wider than half the planet has no meaning |
| Sorting by x, or comparing x of two points | Meaningless on a sheet that wraps. Sort in a frame |
| A loop from a minimum cell or chunk to a maximum one | Ask `WorldGrid` for the cells or chunks near a point; it wraps |
| Neighbouring cells of a spatial hash near the wrap | Cell keys come from `WorldGrid::cell(point, cellSize)`, which wraps; neighbours come from the same helper. It takes cell sizes that divide 512 m and refuses others; a lattice of any other size comes from `WorldGrid::lattice` (section 8) |
| A direction kept from one sheet and used on the other | Velocity, the facing, the body's rotation, and the turn animation are turned by `step`'s turn when the mover crosses. Stored places need nothing, being points. A new stored direction joins that list |
| A new store of places that can name something in a building | It joins the list re-homing carries (section 2.6) |
| Comparing a structure's point with a native one by its bits | Take it through `native` first, or compare in a frame |
| "Straight line" between far places | It is straight on the sheet, not a great circle. Fine for walking; anything that wants globe distance asks the grid for latitude and longitude |
| A float narrowed from a large number | No float is measured from a sheet's zero. A frame's floats are measured from its anchor, and work that needs a millimetre stays within 4 km of it (section 4) |

## 4. Frames

A frame is an anchor: the north-west corner of one chunk, where both its coordinates are lowest. It maps world points near it to flat coordinates measured from that corner, and back.

```cpp
namespace world {

    class Frame {
      public:
        explicit Frame(ChunkCoordinate anchor);
        static Frame at(WorldPoint subject);  // anchored at the subject's chunk

        bool reaches(WorldPoint point) const;

        glm::vec2 meters(WorldPoint point) const;
        glm::dvec2 metersExact(WorldPoint point) const;
        geometry::Vec2i64 millimeters(WorldPoint point) const;  // frame millimetres, nearest

        WorldPoint point(glm::vec2 meters) const;
        WorldPoint point(glm::dvec2 meters) const;
        WorldPoint point(geometry::Vec2i64 frameMillimeters) const;

        geometry::Ring millimeters(const PointRing& ring) const;
        PointRing ring(const geometry::Ring& frameMillimeters) const;
    };
}
```

- **Reach.** A frame reaches 2^29 mm (537 km) from its anchor, or just under a quarter of the main sheet's width where that is smaller. Any two points in one frame then differ by at most 2^30 mm on an axis, which is the bound the exact in-circle test needs of the differences it is given, and by at most half the width, so the frame's flat offset between them is the short way round. At every allowed planet radius the reach is 2^29 mm; on the small sheets tests use, the quarter width is the limit, and it is taken strictly under a quarter so that two points of one frame are never exactly half the width apart. A point outside the reach is refused.
- **Inside a frame the world is flat and unwrapped.** The exact predicates read only differences, so they give the same answers in any frame that reaches their inputs.
- **Rounding is the same in every frame.** A constructed point (a crossing, a mitre corner, the foot of a splice, a path corner) is an input vertex plus a rounded difference, with the one tie rule, never a rounding of a frame coordinate. The same inputs then give the same lattice point whatever frame they are read in. Rounding a frame coordinate directly would put the same crossing a millimetre apart in two frames, and no whole-chunk shift would show it.
- **Bare `geometry::Vec2i64` and `geometry::Ring` are frame millimetres:** computed, measured from a frame's anchor, and never stored away from it. Stored exact geometry is world points on the millimetre lattice (`world::PointRing` for a ring), read into a frame with `Frame::millimeters` and written back with `Frame::point` and `Frame::ring`. Three things keep millimetres of their own: a chunk holds its terrain rings in its own frame, the nav mesh holds reduced sheet millimetres inside `libs/geometry` (section 6), which only `libs/sim/nav` hands it, and the seen record holds its one mesh in the same sheet millimetres, nav's form, which reach it only through `vision::millimetersOf` (decision 32). A `glm::vec2` position is always frame metres and is never stored.
- **A stored ring is read in its own frame.** To test a point against a stored ring, the point is lifted into the frame at the ring's first vertex. The ring's vertices are never lifted one by one relative to the point: a ring near the point's antipode would split across both copies and could seem to contain it.
- **A frame is anchored at its subject:** the mover for collision and steering, the pointer for a drawing tool, the patch for a mesh edit, the camera for a frame of rendering. Simulation work picks its anchor from simulation state only, so the same state gives the same floats on every machine and at every camera position.
- **How fine the floats are.** Float work that must hold a millimetre stays within about 4 km of its anchor, where a float still resolves a quarter of a millimetre; anchoring at the subject's own chunk keeps it within one chunk, at 0.03 mm.
- **Converting between two frames** on one sheet is an integer shift by whole chunks, exact.
- **Near a join line** a frame takes in points of the other sheet, each taken across by itself, as exactly as `across` takes it in `metersExact` and to the nearest millimetre in `millimeters`. `Frame::at` asks for a chunk, so it takes a native point. A structure in home form has its own call, `Frame::atHome`, which anchors on the home sheet's numbering past the line, where no chunk exists. A point a frame hands back is on the frame's sheet, and `native` puts it where it is stored.

## 5. What each system stores

| Data | Stored as | Computed in |
|---|---|---|
| Entity positions (`ecs::Location`), movement targets, path waypoints, task and action targets, remembered places, the colony's home | World points | Offsets between points; a frame at the mover for collision and steering |
| Velocity, radii, sight distance, tolerances | Float metres | As they are |
| Placed entities (flora, rocks, items on the ground), with their depth-sort key | Local micrometres inside their chunk's own index (8 bytes, `assets::ChunkOffset`): the spot taken to the nanometre as a world point takes it, floored to the micrometre, and in [0, 512 m) on each axis or refused. With the candidate number that keys their records; a world point, from the chunk and the offset, everywhere else | The chunk's frame |
| Place keys: the key shared by remembered places, claims, loose piles, and reach memos; removed-entity records; the session-wide regrowth and resource maps | The point's decimetre cell from `WorldGrid::cell`, in place of a cell cut from a float. The key is the sheet, both cell numbers, and the definition themselves, exact at the largest radius, and its users take its type from one struct (`PlaceKey`) | |
| A colonist's remembered places by kind (16 m cells) | Cells from `WorldGrid::cell` | The nearest-first walk runs in a frame at the colonist |
| Spatial indexes (agents, placed items, occluders) | Cells from `WorldGrid::cell`; range visits from `WorldGrid::cellsNear` | A frame at the query |
| Terrain polygons (waterlines, river rings, thalwegs, shore points) | Millimetre rings in their chunk's own frame, held by the chunk | The chunk's frame |
| Construction: vertices, walls, foundations, floor pieces, rooms' representative points, and the task-side copies of footprints, builder spots, and wall stands | World points on the millimetre lattice, rings as `world::PointRing`. One structure is on one home sheet (section 2.6), the group's, kept on each piece: the pieces whose outlines come within 64 m of each other (`kStructureJoinMillimeters`; measured between boxes, axis by axis, until step 19), or a wall and the foundation it names, the whole linked group spanning at most a frame's reach less a chunk (the Decisions section, item 18), and a commit that would stretch one past that is refused | A structure is read in a frame at its first piece; a piece being edited or validated in a frame at it; a stored ring in the frame at its first vertex |
| The nav mesh and its book-keeping (mover discs, mesh limits, job boxes, obstacle keys, the route queue's starts and goals) | Section 6 | Section 6 |
| The seen record and sight (the visibility owner's) | One mesh for each sheet (section 6.2), in sheet millimetres, nav's form (section 6): reduced by the sheet's period from step 17, as nav's mesh is. Its seen boxes and changed boxes are cached by chunk cell (decision 32) | Sight polygons in sheet millimetres as given, with no lift to the eye or to a ring before step 17; a read that compares a point with a stored shape takes the point's copy nearest the shape |
| The camera | A native world point for its centre, a float zoom, and its heading: how far north is from up | Section 7 |
| The landing | The resolved landing as latitude and longitude, its world point, and the drop as an offset from it | |

Limits that follow: a single structure, sight shape, or mesh edit spans at most a frame's reach less one chunk (the anchor is a chunk corner, up to 512 m from its subject), and a single triangulation input spans at most 350 km, the bound the triangulator already asserts. A single path search covers up to a quarter of the main sheet's width (section 6).

## 6. The nav mesh on a sheet that wraps

The mesh is the largest thing that has to learn the wrap, and it stays where it is: in `libs/geometry`, as `Vec2i64` millimetres, knowing nothing about chunks, sheets, or planets.

- **One number.** `geometry::nav` takes a period in millimetres, zero for a plane. Every existing planar test of the mesh runs with zero and is unchanged, except that a path test turning on an equal-score tie may take the mirror corridor once the tie key is relative (below), and is re-recorded once. The game gives the main sheet's width.
- **Stored coordinates are reduced** into `0` up to the period. A triangle astride the seam meridian has vertices near both ends of that range.
- **Every geometric read is relative to a reference.** A patch, a point location, a clearance query, and a path search each lift the vertices they touch to the copy nearest their own reference (the patch's origin, the query point, the search's start): `wrap(v.x - reference.x)`. That is one subtraction and two comparisons a read. It is valid while everything an operation touches is within a quarter of the period of its reference. Patches, point location, and clearance queries are local, and the limits below bound them. A search is bounded by a cost cap of at most a quarter of the period, which every search carries, the goal-side phase included.
- **Boxes are a low corner and a size**, the low corner reduced. A box is never a low and a high corner, since across the seam the "high" one is the smaller number.
- **Buckets wrap by reducing the cell column.** Bucket cells are 256 mm doubled per level; `N` being a multiple of 256 makes every level up to 1,048.576 m divide the period at any radius (8.4 km at Earth radius). A coarser level has one short column at the seam, and a lookup that reaches the seam visits both sides of it, so an entry there can sit in three columns; a test builds a box that large. Any other grid the mesh keeps follows the same rule: the width refresh's grid of seed edges is one, bucketed in cells lifted relative to each edge's first end.
- **An ordering that decides an answer compares lifted coordinates.** Point location on a shared edge or corner picks the triangle whose corners sort first after lifting them relative to the query point, and the path search's tie key hashes coordinates relative to the search's start. Containers that are only keyed on coordinates order the reduced values, and nothing that iterates one takes "the first found".
- **Path search.** The start and every goal are lifted once relative to the start, and the lower bound, the goal-side phase, and the nearest-of-several-goals choice all use those copies. One search reaches as far as its cost cap: 721 km on the smallest planet and 7,078 km at Earth radius. That is the reach of one search, not a limit on where a colonist may go. A longer route is a chain of searches, and how a chain picks where a leg ends is settled in the nav document's design pass.
- **Limits.** A ground outline as wide as a frame's reach or wider on an axis is refused: 2^29 mm on a planet, just under a quarter of the period on a smaller sheet.
- **A mesh that closes round the planet can arise.** A lap through open ground is about 3 GB of mesh on the smallest planet and 28 GB at Earth radius (section 9), and rule 4 describes the walk that builds it. The rules above hold on it unchanged, because every operation reads within a quarter of the period of its reference. The tests build ordinary ground astride the seam meridian, and one closed ring of ground on the 256-chunk sheet.
- **Cost.** Reading relative to a reference adds to the two hottest loops in the game's exact geometry. The route search and the patch job are benchmarked before and after the change. A patch lifts each ring it reads a period away once, into a copy it keeps for the patch and finds by the ring's id, and its arrangement, triangulation, and covers run on scratch copies of the vertices lifted once; the mesh vertices its gathering walk reads are lifted at each read, which measured under 1% of a patch. A box query reads the copies of its box a period either side only where the grid holds boxes.

### 6.1 A mesh for each sheet

- **Each sheet has its own mesh**, made only by the movers near it, as now. A cap's mesh has a period of zero. Each covers its sheet and a margin of 64 m past the line, in its own numbers, with trees, water, and walls taken across.
- **Why 64 m.** A mover meshes out to 46 m round him, so the margin holds all that one standing on the line can mesh. Ground in it is meshed twice: in forest that is about 60 MB for each kilometre of line walked along both sides, where a margin of 512 m would be about 470. A mover's limit goes into both meshes in one tick, and his step stays inside a limit both of them hold.
- **One search, when nothing over the line could beat it.** The start's own mesh is searched first, margin included, with every goal that lies on it. Its answer is taken when it costs no more than the least any way off that mesh could. For a goal on this mesh that is straight to the mesh's edge, 64 m past the line, and back to the goal; for one off it, straight to it; both at the speed of the fastest ground. Far from a line that always holds, and nothing more is done.
- **Otherwise the chain is run too, and the cheaper is taken.** The first answer's cost caps the chain's searches. So food 80 m over the line beats food 900 m away on this side, and a lake that reaches over the line is walked round whichever way is shorter.
- **A chain.** Free stretches of the line carry crossings at most 16 m apart, each with an id, the connected ground it opens on either side, and how wide a mover fits. One search runs from the start to the crossings, the next from the crossings to the goals with each crossing's cost so far as its starting cost, so the pair finds the cheapest whole route and not the nearest crossing. A small graph of connected ground and crossings says which chains are worth searching, for a route that crosses more than once.
- **Straightening.** One short search through the margin then replaces the part of the route within 64 m of the line, so the crossing point is wherever the straight way through is, and the 16 m spacing doesn't show.
- **A route keeps its mesh.** Its legs are fixed when it's planned. The mover's position changes sheet as he walks, the leg doesn't. A route is checked again when either of the meshes it runs through is patched near it, and the crossings of a stretch are worked out again when a patch touches the line there.
- **Ground a shape stands on.** A foundation, a wall, or an item is judged on each side's own mesh: the shape is cut at the line, and each part is read on the mesh of the side it lies on. A mesh refuses a shape that reaches its edge, so a large foundation astride the line would run past both margins and be refused if either mesh had to hold all of it.
- **Labels carry the sheet.** Whether two places connect is asked of the pair (sheet, label), joined through the crossings a mover that wide fits, and an answer is stale when either mesh has changed.

### 6.2 Sight, memory, and movers

- **Sight** is worked out on the eye's sheet, with what blocks it taken across. The finished polygon goes whole into that sheet's seen record and, corner by corner, into the other's when it reaches that sheet's ground. Whether a place is seen is asked of its own sheet's record.
- **Movers.** Physics and every collision pass move through `step`. Neighbour searches ask `cellsNear`, which answers for both sheets.
- **Memory, claims, and decisions** hold native points and place keys, and need nothing but distances that work across (section 3).
- **Holds** need two rules of their own (section 9).

[Nav Mesh: One Mesh, Variable Resolution](./nav-mesh-variable-resolution.md) owns the detail and carries these rules.

## 7. What the renderer is fed

cedar takes a float camera position and float positions, and subtracts one from the other in the shader. It is handed small numbers. The wrap needed no change to it; the caps need one, a turn on its camera (section 7.1).

- **The render frame.** Each rendered frame picks `Frame::at(camera centre)`. `cedar::Primitives::WorldCamera::position` is the camera's own offset in that frame (under 512 m), and every per-frame position (instances, animated colonists, overlays, ghosts, outlines, world-anchored text) is `renderFrame.meters(point)`.
- **Cached GPU data is chunk-relative.** Baked flora meshes, groundcover instance lists, tall-static lists, committed wall and floor geometry, and the seen-area mesh hold coordinates relative to their own chunk and are drawn with the camera shifted by that chunk's offset from the render frame's anchor (computed in integers, then narrowed). A pass that draws baked data sets its camera once a chunk. Moving the camera across a chunk border changes those per-draw offsets and rebuilds nothing.
- **The tile pass** gets each chunk's origin as its whole-chunk offset from the render frame's anchor.
- **Shader noise never reads a large float.** Land and water noise are keyed from each chunk's cell origin and remainder for every lattice the shader reads, worked out on the CPU (section 8), plus the position inside the chunk. Water keeps its look: its turned octaves and its drift in time stay, and each octave's wavelength is the nearest that closes round the planet. Groundcover variants are picked from the instance's wrapped cell.
- **Screen to world.** `WorldCamera::screenToWorld` returns a world point (the centre plus an offset), and `worldToScreen` takes one. `visibleArea` is what the screen shows: the point at its top-left pixel and a size in metres. The pointer, selection, placement ghost, and the drawing tools receive points.

### 7.1 Drawing at an angle

- **The heading rule.** North is up. On a cap the view's turn follows the longitude of its centre, by at most 1 degree for each kilometre panned, and only while the view is moving; a view that stands still never turns. A jump, a landing, or a loaded world sets north up at once. A view set down on a pole itself takes longitude 0's turn, which puts longitude 0 at the bottom of the screen at the north pole and at the top at the south pole.
- **On the main sheet with no cap in sight** the turn is zero and drawing is what it was, to the pixel.
- **Two sheets in one view.** The centre's sheet is drawn through a turn. The other is drawn through a turn, its size there, and a second-order term, which is `across` itself to within 1 mm at the corner of a 4K window at the farthest zoom on the smallest planet, and 2 cm at the dev tools' zoom. Without the second-order term it would be 1.3 m. The term is a few more instructions for each vertex, and zero for the centre's own sheet. A chunk's ground is a grid of 16 by 16 quads: a straight 512 m edge would bow 71 mm, and in 16 pieces each bows 0.3 mm (in 8, 1.1 mm, more than the 1 mm above).
- **On the CPU** nothing is approximate. `worldToScreen` takes the point across, and `screenToWorld` steps from the centre along the screen's axes and answers a native point, so picking, the pointer, and selection agree with what is drawn. A pan moves along the screen. `visibleArea` becomes the turned window's four corners; what needs a box takes the box round them.
- **Order.** Cap ground first, then the main sheet's over it, whose straight edge is the join. The cap's extra 8 m lies under it, far more than the maps can differ. Everything standing is in one depth sort by height on the screen, worked out at the frame's own turn; a chunk's sorted list is put back in order when the turn changes it. Both seen records go into one cover.
- **What stands up.** Trees, walls, and people are drawn standing up the screen, so a turned view isn't a turned picture.
  - Trees, colonists, and tufts are placed by their base and stay upright.
  - Baked low plants store each plant's base with each vertex, and the shader turns a plant back about it. Baking them again for a turn was the alternative, and a view of 15 to 18 MB chunks at 2 MB a frame can't keep up with a pan near a pole.
  - Walls, floors, doors, items, and piles are built for a turn and built again when the view is more than 0.25 degrees from it, nearest first, with the difference drawn by turning them about their base: 13 mm at the top of a 3 m wall. An item's cached picture is kept by its turn on the screen to that same quarter degree while the view is turned, not to its usual hundredth, or a pan would fill the cache. That is a rebuild about every 20 km of panning at a cap's edge on Earth, and every 250 m near a pole.
- **Light stays with the screen.** Shaded faces, and the relief in the ground's texture, are lit from the same side of the screen at every turn.
- **cedar** gains a turn and a second-order term on `WorldCamera`, applied in the instanced, baked, and mask shaders. Both are zero by default, and they reach the game through a cedar tag and a salal tag.

## 8. Generation on the sheets

- **Chunk content is keyed on the chunk**: its sheet, column, and row, the column reduced, so column `c` and column `c + N` are the same chunk, generated once. A chunk's random stream is seeded from all 64 bits of a hash of those and the world seed.
- **A chunk's content does not depend on which neighbours are loaded when it is made.** Rule 5 needs it, and holds (section 9) make lone chunks common. Placement reads no neighbour's index. A candidate's draws are keyed on its chunk, its definition, and its own number, never taken in turn from one stream the whole chunk shares, so a candidate that is vetoed moves no other candidate's draws. A relationship that reaches across a chunk border is tested against the neighbour's candidates in the border strip, which the chunk works out for itself from the same keyed draws.
- **Lattices come from `WorldGrid::lattice(nominalCellSize)`.** On the main sheet a lattice has a whole number of cells around the planet:
  - A cell size that divides 512 m wraps as it is.
  - Any other takes the whole count nearest `W / nominal`, and its cell columns wrap at that count. A sample is an integer cell and a fraction inside it, worked in 64-bit integers from the chunk column plus the offset inside the chunk, so it is the same arithmetic at every distance from zero. No noise is handed a lattice coordinate as a float: at Earth radius those run into the millions, where a float holds a fraction of a cell.
  - The count is within `cell / (2 W)` of nominal: 7 parts in a million for the largest cell (ponds, 380 m) at Earth radius, and under 2 for cells up to 113 m.
  - A lattice that samples at more than one frequency, or turns its octaves, takes a count that closes all of them round the planet: a multiple of 10 for grove noise, whose frequencies are 0.6 and 2.1 times its base, and a multiple of 25 for water's three turned octaves.
  - This covers every lattice in the code: the whole-metre integer noise lattices and their shader mirror, grove and tree-age noise, the terrain builder's bank and shore noise, pond cells, the ground's hex cells (whose column is reduced before it is hashed), and water.
  - A shader has 32-bit integers and cannot do this arithmetic at planet size. It is given, for each chunk and each lattice it reads, the chunk's cell origin and remainder from the CPU, and steps in floats inside the chunk. The tolerance the tests hold between the CPU's value and the shader's is unchanged.
  - North to south, and on the caps, the nominal size stands. Within 1 km of a line a cap also reads the main sheet's lattices (section 2.7).
- **A length is compared in the space it was measured in.** Section 2.2 has the rule. The planet-tile term of the river-gathering reach is the one globe length added to sheet lengths, and it alone takes the local scale.
- **River and pond geometry is built per chunk** from the planet's tiles, through the sheet's latitude and longitude. A river segment's points are worked out relative to the sheet point of its own upstream tile, the same sums whichever chunk asks, and then moved into the asking chunk's frame by an integer shift, so two chunks that share a segment get the same points to the bit. A pond is worked out relative to its lattice cell the same way. Tiles are gathered by wrapped offset from the chunk. Nothing is laid out from a landing.
- **Seeds drawn from a place** (the cell a tree's traits come from) use the wrapped decimetre cell. A removed thing is recorded by its candidate's number in its chunk, and a harvestable thing's first resource roll is a hash of its own key, so neither depends on a float comparing equal or on the order a chunk's list was built in. A thing drawn with a mark is recorded by its `ChunkOffset` instead, which the chunk's roll gives it to the micrometre every time: a mark can be set while its chunk is unloaded or still rolling on a worker, when only its point is known (chosen in the build).
- **The draw scheme is part of the world.** A later change to how placement draws its numbers changes every world again, with everything recorded against it.
- **Past a sheet's edge** the samplers still answer, so the last row builds its margin and gathers its rivers as any row does, and the caps change nothing in it. No chunk of that sheet exists there.

## 9. What holds a chunk

A chunk is generated, loaded, and simulated while anything holds it, and unloads when nothing does. The camera loads the chunks it draws, keeps its trail so a camera pacing a border does not thrash, and holds nothing for the simulation.

- A mover holds the chunks within its sight-based range, as the nav mesh's limits require.
- Anything the player owns or controls holds the chunks its footprint touches: a building, a station, a storage container, a field, a vehicle.
- Anything acting holds the chunks it reads: a growing crop, a fire and the reach of its spread, a construction site, a running machine.

What holds today, each through one component, `ecs::ChunkHolder` (its kind, and a footprint box round its Location): foundations, walls, openings, and rooms as Building, since a colony's structures must stay simulated wherever its colonists are; construction sites and floor removal orders as Site, since work is pending there and a site becomes a Building when it is built (a foundation site's box reaches as far past its ring as its scan for blockers reads, so a trunk over the border is never in an unloaded chunk, and once built it holds only the chunks under its outline, since a built foundation never scans); every piece of furniture set up, placed or installed, stations and storage containers among them, as Furniture; and a crated item as Crate, since a crate is something the colony owns that is waiting to be placed, which becomes Furniture when it is installed. Fields, crops, fires, machines, and vehicles don't exist yet, and their kinds come with them. Holding is having the component: no ownership exists, and a change of owner later adds or removes it.

**Holds are counted.** A holder takes its chunks from the chunk manager and gives them back, the block its reach covers laid out by `chunksWithin` and `appendSpan` for a mover and by `WorldGrid::chunksCovering` of its footprint box for any other holder. Nothing sweeps every owned thing each frame to rebuild the list.

- **A hold has a kind.** The nav mesh grows only under a mover's hold; a building's hold never grows it. The chunks view (`/api/state?what=chunks`) gives each chunk's count of each kind and their totals.
- **A mover holds with two ranges:** it takes a chunk inside the nearer and gives it back outside the farther, so a mover pacing a border regenerates nothing. The near range is the larger of 128 m and the mover's own range, the far range the larger of 256 m and twice it; the 128 m floor keeps the placement data read for remembered targets. That is why a colonist holds up to four chunks.
- **The camera is a holder of the View kind.** Its square is every chunk the window shows at the camera's zoom, edges included, and the load radius more on each side; its hold is the square's chunks that can show, and the trail it leaves out to the unload radius past the square, so a pan away and back inside the trail loads nothing again. The square moves with the camera's chunk, its zoom, and the window's size, and the unload radius is never under the load radius. That hold is the one answer to what is in view (`ChunkManager::viewChunks`): the ground pass and the entity drawing draw it.
- **Movers hold by range, everything else by its footprint.** Nav's pass registers each mover and re-ranges it when its range changes; one that stops being a mover gives its chunks back at the next nav pass, and one destroyed gives them back at once. Every other holder registers through its `ChunkHolder` where it is made (above), and its box moves with it.
- **A holder that is not a mover can still move, and can stop being a holder without being destroyed:** a crated item is carried and set down, a site's parts are moved by the drawing tools, a thing changes owner. The one function every position is written through (section 13, step 2) re-registers a holder that moved, laying its box again. Its footprint can change while its Location stays in its chunk, a foundation reshaped across a border or furniture installed at a new turn, so the footprint is written through one function too (`setChunkHolder`, in `ChunkHolding.h` with the helpers each kind of holder is made and moved by), which lays the new box and takes its chunks before the Location moves and the old box gives any back, so a chunk both cover never unloads between; a debug check at the end of every tick holds every holder's chunks to its box at its Location and fails on a write past either function. A hold is given back when the holding component is removed (`World::removeComponent` releases it for that one type, decided when it compiles), not only when the entity is destroyed.

**Near a join line** two holds need more than the rules above.

- **The camera's.** Its square is worked out on the sheet of its centre, and the far sheet's part is what the turned window covers there, taken across. The view holds the native chunks of both. The trail is judged by distance from the window and not by sheet, so crossing the line drops nothing that a pan of the same length elsewhere would keep.
- **A structure's.** Its box is measured from its native Location in that sheet's axes, with the outline's corners taken across one by one. Measured in home form and then read from a native place it would be a box turned by the longitude, over the wrong chunks.

**A chunk can unload in the middle of a tick.** A holder's last hold goes when it moves (setPosition), its `ChunkHolder` is written or removed, or it is destroyed, wherever that happens, so no code keeps a `Chunk*` or walks `placedChunks()` across a call that writes a position or destroys an entity. Read the chunk again after it.

**A chunk whose generation fails is tried again.** A held chunk whose job throws is logged and queued again 30 frames later, then 60; after its third failure the manager gives up on it and logs that, and it stays held and unloaded, so a reader waiting on its ground waits, until every hold on it goes. A hold after that tries afresh.

**A hold keeps what the simulation reads and nothing that is only drawn.** Tiles, terrain polygons, render tiles, and the whole placement index, grass tufts included, stay; the render tiles stay because movement speeds and placement's land surface read them, and only their GPU texture follows the view. The ground macro, the terrain distance field, the ground's GPU textures, baked meshes, groundcover instance lists, tall-static lists, and depth-sort entries follow the camera's view: they are built when a view arrives and dropped, or never built, for a chunk no camera draws. The ground macro and the distance field are a chunk's view, built by a job on the chunk queue when the View hold takes the chunk, as soon as its ground is ready, and dropped when the hold gives it back past the trail; generating the ground makes neither. A view job waits as long as its chunk's first generation did, not behind everything queued since, and one that throws is tried again on generation's schedule; a chunk whose ground is rebuilt keeps drawing its old view until the new one lands. The ground's drawing skips a chunk in view whose view hasn't arrived, unless its textures on the GPU are still current, and draws it the frame it lands, never without its macro or its water; the entity pass draws only the placed chunks the ground pass drew, so nothing stands over ground not drawn. The ground's GPU textures are kept for every chunk in the trail and released when the View hold gives the chunk back, so a chunk coming back from anywhere in the trail draws at once. Baking a chunk's meshes is its own job, apart from placing its entities, queued when a placed chunk enters the view; its groundcover lists and depth-sort statics are built only while it is in view, and all three go when it leaves the trail, so the trail is the drawing's only cache. Per-frame loops that prepare drawing walk the chunks in view, not every loaded chunk.

**A chunk is ready in two steps, and a reader names the one it needs.** Its ground is ready once it is generated, tiles, terrain polygons, and render tiles, and movement speeds, herd placement, shore facts, and the ground's drawing read that. It is placed once its placed entities are handed over to the placement index, and the nav mesh's limits, sight, construction's check for blockers, and the entity drawing read that; a chunk is never placed before its ground is ready. Both states belong to the chunk manager and both end when the chunk unloads. A reader skips a chunk not ready for it and tries again next frame. A holder can exist before its ground does: a building ordered far away is an order at once, and its ground arrives when generation gets to it.

**Chunks change by event.** The chunk manager reports each change to a chunk (its ground came ready, its ground was rebuilt, it was placed, it unloaded, the View hold took it or gave it back) to every reader's change list, and each reader drains its own; a reader that starts late is given the chunks as they stand, ground first, then placed, then in view, in chunk order. The rule is that every loop over loaded or placed chunks runs on a change or over the chunks in view, never over every chunk every frame. Placement, herds, and nav's water keep it now: placement is queued when a chunk's ground is ready, its herds go down when it is placed, its placement data goes when it unloads, and the nav mesh re-derives the water of a chunk only when that chunk's ground was rebuilt. Unloading keeps it too: a chunk unloads when its last hold goes, decided there and then, so the chunk manager walks no loaded chunk to find what to unload. The drawing keeps it too: the entity drawing and the ground's textures follow the View hold's entering and leaving, a chunk baked when it enters and everything drawn of it dropped when it leaves the trail, and every per-frame walk (the rebake of edited sub-chunks, the groundcover and baked-mesh renderers, the depth sort) takes the placed chunks in view that the ground pass drew.

**Chunk work runs on one queue.** Sampling, generating the ground, placing a chunk's entities, and baking a placed chunk's short statics for drawing are jobs on one queue with a fixed number of workers, two fewer than the machine has hardware threads and never fewer than one, so a session that opens with many holds queues them. The main thread queues a job and takes its result; the one piece it does itself is a bake's snapshot, the copy of the short statics the job bakes, since the placement index changes on the main thread. A snapshot walks the chunk's whole index, grass tufts included (a median of 2.8 ms for a grassland chunk's 147,000 entries and 1.4 ms for a forest's 30,000, in RelWithDebInfo with the machine idle to mostly idle), so a frame takes one and the rest of the view waits its turn in view order. A bake that throws is tried again on generation's schedule (`ChunkManager::kRetryAttempts`, 30 frames, then 60) and given up after the third failure with an error logged; a chunk given up on counts as baked, so the loading scene's hand-over doesn't wait on it, and draws without its short statics. A job makes the chunk, sample and all, and a placement job reads the generated chunk through shared ownership, with the main thread's tunables passed to it by value when it is queued. A job's priority is how long it has waited, and a job for a chunk the camera draws starts one second ahead, so the view comes first while a held chunk queued behind a camera that never stops panning still runs once it has waited a second longer than the view jobs queued after it. A job's priority is fixed when it is queued: a hold job is not moved up when the camera arrives over its chunk. No share of the workers is reserved for either. A job not yet started is cancelled when its chunk unloads and never runs; one already running finishes into a chunk nobody keeps, and its result is never handed over.

**What changed in a chunk outlives its unloading.** A chunk's content is what the planet generates less what has been removed from it, with each harvested thing's remaining resource and regrowth time. Those records are grouped by chunk, hold only what play has changed, are kept when the chunk unloads, and are applied when it loads. What a colony adds is an entity, which does not unload.

**What a hold costs.** Measured per held chunk off screen, with drawing following the view (`/api/state?what=chunks`, RelWithDebInfo, Quick Start, time stopped, player visibility on, camera at the landing). Each chunk is held by a storage container alone: a colonist is teleported to it, a container is spawned beside him, and he is brought home, so the chunk stays held by Furniture and nothing else. Five chunks of each kind, at least 3 chunks from each other and from the landing; median, with the largest after the slash, in MB.

| Chunk | Entities | Ground | Placement index | Held CPU | GPU off screen | Private bytes |
|---|---|---|---|---|---|---|
| Dry forest | 27,402 | 2.51 | 3.46 | 5.97 / 6.85 | 0 | 5.7 |
| Forest on water | 27,102 | 2.53 | 3.44 | 5.97 / 6.74 | 0 | 6.2 |
| Grassland | 148,589 | 2.51 | 19.88 | 22.39 / 22.72 | 0 | 27.9 |
| Desert | 4,374 | 2.51 | 0.65 | 3.17 / 3.18 | 0 | 3.8 |

The ground is the tiles' 2.00 MB and the render tiles' 0.51 MB, both kept with the hold (decision 40), and a chunk on water its terrain polygons (0.02 MB for the lake and wetland water of these samples); the macro and the distance field read 0, since they follow the view. The placement index is its cells and entities, its entities' heap `defName` strings (0.26 MB in forest, 4.45 in grassland), and the chunk's records (0.01 to 0.02). GPU off screen is baked meshes, ground textures, groundcover, and depth statics together: every sample read 0 for each, and none was drawn. Forest on water is forest with lake or wetland water in it; the Quick Start forest has one river reach outside the landing's margin. Desert is Quick Start's SemiDesert, about 106 km from the landing.

Private bytes are the process's private bytes, a kind's five chunks taken together from a fresh launch, less the nav mesh the colonist's visits added (the heap's growth beyond the accounted bytes), per chunk. The accounting agrees with the process heap: run again with the samples meshed beforehand, the heap's delta was within 1.3% of the accounted CPU bytes for every kind (the widest, forest on water, 30.89 MB against 30.51). Private bytes are within 0.7 MB a chunk of the heap for forest and desert; grassland's are about 5 MB a chunk more than its heap delta, in both runs. That remainder is not in use by the heap's count, so it is heap pages left committed after frees, inferred to be the buffers grassland's 150,000 placed entities outgrow while the chunk is placed; with nothing on the GPU, no driver copy is left in it. With 50 desert chunks held the same way, holding 150 more grew the accounted bytes by 3.16 MB a chunk, the heap by 3.25, and private bytes by 3.45; the chunks view's `heldByKind.furniture.cpu` read 158 MB for the first 50 and 632 MB for the 200, 3.16 MB a chunk at both counts.

Frame time with 0, 50, and 200 held desert chunks comes from the migration's final perf pass, on a cleared machine.

Measured before the rest of step 18 (`/api/state?what=chunks`, five Quick Start chunks of each kind, medians, each held by a colonist), what a held chunk keeps was the same: dry forest 5.9 MB, forest on water 6.0, grassland 22.3, and desert 2.8, from sparser desert chunks (1,933 entities against these 4,374). Every chunk had 2.00 MB of tiles, 0.51 of render tiles, and 0.25 of macro, and a chunk on water its distance field; the macro and the field now follow the view, so a held chunk out of view keeps neither, and their cost is the trail's: measured on Quick Start with every chunk revealed, 9 chunks in view at zoom 3 held 2.3 MB of macro and 28 MB of fields, and 30 at zoom 0.25 held 7.6 MB and 63 MB, up to about 56 chunks once a pan leaves its trail behind; grassland's index is 15.3 MB, with 4.4 more in its entities' heap `defName` strings. Before drawing followed the view, every placed chunk baked its meshes, drawn or not, about 15 to 18 MB of GPU buffers each, and private bytes grew beyond the heap by about 2.3 to 2.7 times those bytes, the GL driver's system-memory copy of the buffers. With baking on view entry a held chunk off screen bakes nothing: measured the same way (three chunks of each kind, medians), its private bytes fell from 51.4 MB to 7.8 for forest and from 73.4 MB to 27.6 for grassland. The game can't count driver memory, so the view's accounting is gated against the process heap's delta, within 15%, not against private bytes; measured, it was within 5% on each kind's sum over its five chunks, and single chunks scatter more.

A building holds one chunk unless it straddles a border; a colonist holds up to four. Twenty places with colonists are 80 chunks, less than one camera's trail. Two hundred are 800 chunks: 2.5 to 18 GB of held CPU by the table above, and about 3 to 22 GB of private bytes, which does not fit. A held chunk with nothing moving in it costs no per-entity simulation time, because flora is not in the ECS. Water re-derivation in nav and the hand-over of placed entities run when something changes, not on every chunk every frame, and the drawing walks only the chunks in view (above). The cost of holding is memory. The dev views report held chunks and their memory by kind of holder. There is no limit on how many places a colony may hold. Managing the memory that takes, paging held ground to disk included, is separate later work.

**Work is offered within the work-distance limit.** A colonist deciding is offered work only toward goals whose destination is within 2 km of him (`ecs::kWorkDistanceLimitMeters`): a build site, crafting station, or storage container, a marked thing's place, or a marked creature where it stands. A goal past it gives no row in his decision at all, so nobody treks across the map for work. The one exception is the work chain he is running: its goal and its root are offered wherever they are, so a chain that fetches from a source on the far side of him from its site keeps its task. Sources are not limited by it. Goals are kept in chunk-sized cells by their destination (`GoalTaskRegistry::goalsWithin`), so a decision reads the chunks round him and the goals of places held far off cost it nothing.

**The nav mesh is not affected by holds.** Only movers add to it and it never unloads. Meshed forest measures 435 to 490 MB a square kilometre and a mover meshes a strip 92 m wide, so a colonist walking through forest adds an estimated 40 to 45 MB a kilometre (about 1 MB a kilometre in open ground), and a 100 km walk through forest is 4 to 4.5 GB. Under that rule the length of a journey is bounded by memory, until the same later work on memory reaches the mesh.

### 9.1 Time of day

There is one time on the planet, the one the top bar's clock shows ([Game clock](../design/features/game-clock.md)), and `hour` reads it everywhere. No local hours exist, so walking east or over a pole never changes the hour, and a pole needs no rule.

What the sun does is still a matter of place. Night, the night shade, and the top bar's day dial follow the sun where they are asked about. Its height is smooth over a pole. Its place along the dial's arc is the sun's hour angle at the centre of the view, and it swings to the other side as the view passes over a pole.

## 10. Dev verbs, views, and tests

- A dev coordinate is an anchor plus an offset in metres. With no anchor named the anchor is the landing point, so `at=12,8` is 12 m east and 8 m south of the landing wherever on the planet that is, and the scenario scripts read as they always have. Named anchors: `landing`, `chunk:<sheet>,<column>,<row>`, `latlon:<latitude>,<longitude>`, and an entity (`entity:<id>`), written after the offset with `@` (`3,4@chunk:main,2,-1`), or alone for the anchor itself. Offsets parse and print as doubles. An offset is measured in north-up axes at its anchor on every sheet, so a script reads the same on a cap. `latlon` and `chunk` anchors name places on the caps too, but until step 19t a coordinate that comes out on a cap is refused, since nothing may stand there. The syntax is in `docs/testing/README.md`, Coordinates.
- State views print a point as its sheet and chunk, its metres inside the chunk to the millimetre, and its offset from the landing.
- Tests build points with a helper that takes metres from a test origin, so literals stay readable. Unit tests run on the smallest wrapping sheet, 256 chunks around (131 km), where a frame reaches just under 32.8 km.
- **The translation gate.** A scenario on flat synthetic ground, with no generated placement, gives bit-identical results when its whole world is shifted by any whole number of chunks: to the far side of the planet, across the seam meridian, and against a sheet's edge. It is the test that "no precision drop" means. It is stricter than running the same way twice, and it fails on anything that is deterministic but tied to absolute coordinates: a tie-break that hashes them (the path search's tie key is the first known case), a first-found loop over a container keyed on them (the loaded-chunk map, a colonist's cell index), a seed taken from a chunk coordinate, a key cut from a float by truncation (cells either side of a landing axis share cell 0, and one chunk over they do not). Passing it starts with finding those.
- **The join gate.** A shift can't move a scenario onto a line unchanged, so the caps have a gate of their own. One scenario (walk, haul, build a room with a door and a T-join, furnish it, join a second base to it, sleep, a deer that wanders through, a second foundation resting on the first's edge, an order half built) is played on open ground and again astride a line at longitudes 0, 90, 180, and 37, laid at the same turn, on both lines, at Earth radius and the smallest. The same things happen in the same order. Positions agree within 5 mm plus `d / rho` of the distance from the line, and once the second base joins, plus the slide of section 2.6; a thing decided on a threshold may come one tick apart. The second base is begun 2.5 km off, on the other side, so that it has a home of its own to give up. No gap in the layout is within 10 mm of a mover's width, so rounding can't change a route. A second set crosses a pole.

## 11. Determinism, saving, memory, cost

- **Determinism.** Points are integers; adding, subtracting, wrapping, and frame conversion are integer operations with one defined rounding where a float enters. Float maths runs on offsets and frame coordinates, on small numbers, in frames anchored from simulation state, under the same contraction rule as the rest of the simulation. The sheets' mapping to latitude and longitude uses the deterministic maths library.
- **Saving.** A world point means something only together with the planet's radius, the chunk size, `N`, `M`, and the constants `c` and `j`. Those are part of the planet's identity and are stored with it.
- **Memory.** A point is 16 bytes against 8 for the float pair it replaces. The bulk of that is colonists' remembered places: up to 10,000 a colonist, so up to 80 KB more for each. Entities and waypoints are noise beside it. Placed entities, the large population, keep 8 bytes because the chunk is their container's key. Mesh and construction vertices were already 16.
- **Runtime.** An offset is about a dozen integer and conversion operations; a point plus an offset adds a rounding. Both cost a few nanoseconds, the same as the same work in doubles, and both sit behind component lookups that cost many times more.
- **What is measured.** The nav reads of section 6, the tile pass once shader noise takes per-chunk origins, and the per-chunk hold figures of section 9, measured with drawing following the view; the frame time with many held chunks comes from the migration's final perf pass.

## 12. Options weighed

### 12.1 How a place is stored

Hidden behind a point type, every exact option looks the same at a call site: subtract two points, get a float offset. They differ in what the type holds.

| | 64-bit integer per axis on a sheet (this design) | Chunk + 32-bit integer local | Chunk + float local | 64-bit absolute doubles | Integer millimetres as the only truth | Origin that follows the camera |
|---|---|---|---|---|---|---|
| Precision at the far side | 1 nm, the same everywhere | 1 micrometre, the same everywhere | 0.03 mm at worst, varying with where in the chunk | 2 to 4 nm at Earth radius, 30 to 60 nm at ten times it | 1 mm: too coarse to integrate motion | Fine near the origin only |
| Slow movers | Nothing carried on the side | Needs a sub-micrometre remainder beside the point | As left | Fine | Needs a second, finer value | As stored |
| Several live places | Yes | Yes | Yes | Yes | Yes | No: one origin, one place |
| The wrap | One reduction of `x` inside the type | One reduction of the column | The same | A modulus on a double | As this design | Not addressed |
| A position as an identity (keys, equality) | Exact | Exact | Float bits | Float bits | Exact | Changes when the origin moves |
| Bit-identical under translation | Stored state under any shift; results under whole-chunk shifts | The same | Results under whole-chunk shifts; stored state is float | No | As this design | No |
| Hand-off to millimetre geometry | The same scheme at a coarser unit: one division | A multiply, an add, and a division | Rounding a float | Rounding a double | Native | Unchanged |
| Finding the chunk | One division | Free | Free | A floor | A division | A floor |
| Where a mistake shows | At the seam meridian, so the translation gate must cross it | At every chunk border | At every chunk border | At the seam meridian | At the seam meridian | Everywhere, late |
| Memory | 16 B | 16 B | 16 B | 16 B | 16 B | 8 B |

**Against doubles.** 64-bit absolute positions with camera-relative floats to the GPU is the industry norm: Unreal 5's Large World Coordinates, Godot 4's double-precision builds, Star Citizen, Space Engineers, Minecraft Java, EVE Online, and Elite Dangerous all run on it. A double resolves 2 to 4 nm on an Earth-sized planet and 30 to 60 nm on the largest allowed, so doubles would meet "no precision drop" as written. Integers are chosen for three things doubles do not give: a position that is an exact identity (the game keys remembered places, claims, loose piles, and removed-entity records on positions), results that are bit-identical when a scene is moved by whole chunks to anywhere on the planet, and an exact hand-off to the millimetre geometry that walls and the nav mesh already live on. Integer state is also the one representation that is reproducible across compilers and machines without conditions.

**Against a chunk and a local offset.** This was the idea the work began from, and it has shipped: Asheron's Call stored a landblock and a float offset for years, Bevy's `big_space` documents the same family, and Dungeon Siege stored a node and an offset. It gives the chunk for free, and a mistake with a chunk-local value is wrong at every chunk border, so the first test finds it. It is not chosen because the exact half of the engine (the nav mesh, construction, terrain polygons) is already one 64-bit integer per axis in millimetres, and a point of the same form at a finer unit makes one scheme of the two; because 64 bits have room for nanometres, which removes the remainder a micrometre point needs beside it; and because the mesh keeps its type and learns one number (section 6) where chunk-local vertices would have rewritten it. What it gives up, mistakes that surface early, is bought back by private fields and by a translation gate that crosses the seam. The chunk-relative idea survives as how work is done: every computation runs in a frame anchored at a chunk. A float local part was the weakest member of the family: its stored precision changes with where in the chunk a thing stands, a position is not an exact identity, and it must be rounded to reach the millimetre lattice. Unreal 5's own tile-plus-float render path showed visible jitter from that until it was replaced.

**Integer positions have shipped** in 2D for two decades: Factorio (32-bit fixed point, 1/256 of a tile, 2,000,000 tiles a side) and OpenTTD.

Not done, and why:

- **An origin that follows the camera** (Unreal 4's world origin shifting, Kerbal's floating origin, common Unity practice). It serves one place. Unreal never supported it in multiplayer, which is the same problem as two live colonies, and Kerbal fought threshold bugs from it for years. The camera has no effect on the simulation here.
- **Integer millimetres as the one stored truth for everything.** Right for walls and meshes, which keep it. A colonist at 2 m/s moves 8 mm in a 240 Hz frame and a slow mover less than a millimetre, so motion needs a finer value.
- **32-bit floats from one origin**, which is what exists. Minecraft Bedrock (jitter, then falling through the world) and Noita (a hard wall at 2^24 pixels) are the shipped examples of where it ends.

### 12.2 Where zero is

| Choice | Precision | A second colony | The map | What breaks |
|---|---|---|---|---|
| The landing (the float design) | Best at the landing, worse with distance | Gets the first colony's leftovers | The same ground lays out differently for every landing | Nothing, it is what exists |
| A fixed point on the planet (this design: the equator at longitude 0, and each pole) | With world points, the same everywhere | Equal to the first | One layout per planet | Everything keyed on distance from the landing changes once: chunk seeds, lattice cells, recorded baselines |
| A zero per region | Good inside a region | Its own region | Regions overlap or leave seams, and ground between them has two names | Every system needs a region id and a rule at region edges |

With world points, zero stops mattering to precision: every computation has its own frame. It still matters to what the ground is, and it is fixed to the planet so that the planet alone decides the ground.

What leaned on the landing being `(0,0)`: the landing-centred projection in the three planet samplers, which also made the landing life size at any latitude; the default dev coordinate; the scenario scripts' literal coordinates (within about 70 m of the landing in nearly every case); a few `{0,0}` defaults for "home"; and every generator keyed on a chunk coordinate or a lattice cell. The first is replaced by the sheets, and a landing's ground is at its latitude's local scale (0.81 at Quick Start's 28.81 degrees). The next two keep their meaning through the landing anchor (section 10), the defaults become the landing point, and the last is the one-time change of the world.

### 12.3 How flat sheets cover a globe

No formula lays a sphere flat without distortion (Gauss, 1827). The misfit can go into stretch, into join lines between several sheets, or into corners where three or more sheets meet, and more sheets means less stretch and more lines.

| Layout | Sheets | Join lines | Planet features against life size | Poles |
|---|---|---|---|---|
| One wrapping sheet, north to south life size, poles cut off at 80 degrees | 1 | 0 | East to west only: 0.82 at the equator, 1.64 at 60 degrees, 4.72 at 80. Shapes squashed | Never |
| A wrapping sheet to 60 degrees and two caps, all shape-preserving (this design) | 3 | 2, at 60 degrees | 0.71 to 1.41, shapes true | Ordinary ground |
| The same with the north-to-south-life-size sheet in the middle | 3 | 2 | 0.82 to 1.64 east to west; features change width by 1.6 times across the line | Ordinary ground |
| Six square sheets (a cube's faces) | 6 | 12, and 8 corners where three sheets meet and the grid can't be square | The least stretch of any layout here; the grid skews toward the corners | Ordinary ground |
| Two identical lat-long sheets, one turned (Yin-Yang) | 2 | 1, a long curve through the middle latitudes; neither sheet wraps | Up to about 1.4 east to west | Ordinary ground |
| Fewer chunks in each row toward the poles | 1 | Every row line | Life size | Reachable in principle |
| A flat map per settled place | Many | None; the ground between places isn't real | Life size at each | Rules out walking between places |

- **A single cylinder** is what tile games ship (Civilization; Eco as a torus), and on any cylinder the ratio between the widest and narrowest row is fixed by the cut-off latitude alone: 2 at 60 degrees, 5.8 at 80. It can never reach a pole.
- **Fewer chunks toward the poles** is how the globe really is, and weather models use it because air cells need no neighbours that line up. Rows of different lengths slide against each other: at 60 degrees each row is about five chunks shorter than the one below it, and 1,000 km from the meridian where the rows are made to match, each row sits 139 m sideways of the next. A wall crossing a row line would jump by that much.
- **The cube** has the least stretch of anything that keeps square chunks, and it is what Outerra and the newer weather models use. Its join lines run through the middle latitudes where colonies are, and the record of shipped games is that join lines are where the bugs are: Dungeon Siege's projectiles broke across node borders again and again, Second Life's region crossings stayed brittle, and Empyrion's scanner and entity loading failed across its wrap seam until patched.
- **Shape-preserving over north-to-south-life-size** on the main sheet, because both sheets must agree along the join line for it not to show, and only two shape-preserving sheets can. A project that built the real Earth on a flat block grid (BuildTheEarth) began on the life-size-north-to-south sheet and left it for a shape-preserving one. The cost is that a metre north is no longer a metre of globe anywhere but one latitude; every globe length is corrected by one number (section 2.2).
- **Two join lines at 60 degrees** put the only lines the design has where the least play happens.

### 12.4 Keeping far places alive

No shipped game was found that keeps an unlimited number of far places fully simulated. Minecraft cut its always-loaded spawn chunks and then removed them, and its Bedrock edition allows ten ticking areas. RimWorld allows five colonies. Factorio simulates the whole map and puts idle things to sleep. Valheim and Dungeon Siege freeze what no player is near. This design keeps the rule that what is owned or acting is live, counts what that costs (section 9), and sets no limit; managing the memory is later work.

## 13. Migration order

The game runs correctly after every step. Old and new forms sit side by side only inside this migration. A step is a body of work and several are more than one change: steps 4, 7, 11, 12, 13, and 18 each land in parts.

Steps 1 to 18 have landed (2026-12-14 to 2026-12-21). Step 19, the caps, is designed in this document and not built.

**The play frame (steps 2 to 16).** While systems moved over, a system that had not adopted world points read what it always had: float metres and integer millimetres measured from the landing, and chunk numbers counted from the landing's chunk. Those numbers were defined, for that part of the migration, as the play frame: unbounded, unwrapped, with float precision falling with distance as before, not a `Frame`, and outside section 4's reach. Step 16 deleted it. What replaced it: points and their offsets (`world::offset`, `world::offsetExact`, `ecs::metersApart`) between things, a `Frame` at the subject (`world::Frame::at`, its `meters` and `point`) for local geometry, the render frame for drawing, `nav::sheetMillimeters` for the mesh, and for the dev API only, metres from the landing through the dev coordinate functions (`devPointFromLanding`, `devMetersFromLanding`). Generation alone still rolls float metres from the landing, until step 17.

**The landing-laid sheet.** Until step 17 the game's grid is one sheet laid from the landing as before, with no wrap: `WorldGrid` in its landing-laid form. Nothing before step 17 changes what the world generates, step 5's border placement aside (decision 31): seeds, the cell a tree's traits are drawn from, lattices, and every sum generation makes keep their values to the bit. Placement draws a whole chunk from one random stream, so one changed low bit in a river's edge or a grove's value re-rolls every draw after it in that chunk; "the same output" before step 17 means the same arithmetic, not arithmetic that looks the same. The wrap, the local scale, the sheet edges, and the planet-sheet arithmetic run in tests on small sheets until then.

The types:

1. **Sheets, points, frames.** `Sheet`, `WorldGrid` and its scope, `WorldPoint`, `PointRing`, `Frame`, and the test helpers land in `libs/world` with their tests, on the small wrapping sheet and on the landing-laid one. `ChunkCoordinate` gains its sheet, defaulted to the main sheet, in its equality and its hash; its public fields, its two-number constructor, and `worldToChunk` stay until step 16. The new hash reorders the loaded-chunk map, the first place a dependence on that order would show (section 10).
2. **Positions become points.** `ecs::Location` is the truth. Every writer of a position (25 sites: physics, the collision systems, nav's and the decision system's recovery snaps, actions, a crated item set down, room markers, the drawing tools, spawns, and the dev teleport) computes as it does today and writes through one function, which sets `ecs::Location` from the play-frame value and `ecs::Position` in the same call, so a reader later in the same frame sees the new value. `ecs::Position` stays a public field while it lives, so a debug check at the end of every tick holds the two equal on every entity and fails on a write that missed the function. Tests build positions through the test helper.

Readers move, in any order after step 2, except that steps 7 and 10 follow step 6. Each passes the translation gate for itself, with the systems that have not moved left out of the scenario, and with the place key excepted: it is cut from a play-frame float until step 15, so the scenarios for steps 4 and 5 use keys that do not collide, and the key itself passes at step 15.

3. **Movement, physics, and collision** compute on points.
4. **Decisions, queries, tasks, actions, and remembered places** hold and compare points. Place keys are worked out by one function that takes a point and, until step 15, cuts its cell from the point's play-frame float, so every key keeps its value. The cell a tree's traits are drawn from becomes generation's own function and keeps the float cut until step 17. Sight still writes remembered places as play-frame floats until step 14, so a stored point is no finer than that float until then.
5. **Spatial indexes and chunk sweeps** take their cells and chunks from `WorldGrid`. Placed entities hand out a world point and their index takes point queries, beside the float forms sight still reads. Placement stops reading its neighbours' indexes here, and that changes what places near a chunk's borders: a candidate within a relationship's reach of a border read whichever neighbours had been placed before it, so the result hung on load order and worker timing, and the worker read the executor's indexes while the main thread wrote them (decision 31).
6. **Camera and pointer.** The camera's centre is a point and the pointer hands out points.
7. **Renderers** draw in the render frame with chunk-relative caches, one cache a change. The visibility cover renderer is left for step 14. A `Perf:` line on each.
8. **Shader noise** takes each chunk's cell origins from the CPU (section 8), water with its look kept. A `Perf:` line: this is the tile pass.
9. **Dev verbs and views** take and print anchors and offsets.
10. **Tools.** Drawing, snapping, placement, selection, and the room overlay work in a frame at the pointer and hand over points. The geometry constructions they call take the frame-independent rounding of section 4 here, before anything calls them in a frame; nav's and construction's follow in steps 11 and 12. The drawing tools' anchored-frame fix for far-out snapping is this rule applied to one system; whichever lands first, the tools end on `Frame`.
11. **Nav.** A design pass writes section 6's rules into the nav document. Then `geometry::nav` takes its period, nav's book-keeping holds points, and tie keys hash relative coordinates, with the benchmarks of section 6. The game runs with a period of zero until step 17.
12. **Construction and terrain polygons.** Construction holds lattice world points and point rings, a chunk holds its terrain rings in its own frame, and their float boxes go. This changes what is stored and nothing the terrain builder computes.
13. **Generation is made ready** without changing its output. The samplers, the chunk, and placement come off `world::WorldPosition`; rivers, ponds, lattices, and globe lengths are called through `WorldGrid`, and the landing-laid form answers each with today's arithmetic, bit for bit. The planet-sheet arithmetic runs in tests on small sheets. A test pins the placed entities of a set of Quick Start chunks before and after.
14. **The visibility system adopts** in its owner's change (section 13.1). It ends calling the point form of everything it reads, the place key included.
15. **The place key takes its point form.** With no float caller left, the one function's body changes from the float cut to the point's decimetre cell, and the `glm::vec2` forms of the key and of `Memory`'s calls go. Its values change here; they are session state and nothing generated reads them.
16. **Delete the old forms.** `ecs::Position` and its debug check, `world::WorldPosition`, `ChunkCoordinate`'s public fields and arithmetic, `worldToChunk`, the float camera accessors, placed entities' float position, `nav::toMm(glm::vec2)` and its kin, and the play frame go. Gate: the translation gate for the whole game at 10,000 km on the landing-laid sheet. From here a colony behaves the same at any distance on ground that exists; generated ground far from the landing is exact from step 17.

The world changes once:

17. **The planet's main sheet.** The grid becomes the planet-fixed, shape-preserving main sheet. It wraps, its rows end at the join lines, the landing picker refuses a pick past them, and nav and the seen record run with the sheet's width as their period. Seeds, trait cells, lattices, and river and pond sums take their planet-sheet forms; placement takes its keyed draws, its 64-bit chunk seed, its chunk-local storage of placed entities, and its records keyed by candidate (section 8). The same planet and landing give differently placed trees and rocks, at the landing latitude's local scale. Quick Start's recorded landing, the scenarios written on its coordinates, and the perf views are re-recorded here and nowhere else, in a change that does nothing else. The landing-centred projection and the landing-laid form are deleted. `world::heldChunkOf`, the one numbering of held chunks in sheet millimetres the short way round from the sheet's zero that the chunk manager, placement's processed set, nav's chunk walks, and sight use until here, becomes `point.chunk()` and goes, and `world::heldChunksCovering`, its box form, becomes `WorldGrid::chunksCovering`; the chunk apron's neighbours become `WorldGrid::neighbor`. Gate: the translation gate for the whole game on the main sheet, with shifts that put the scenario astride the seam meridian, astride the half-width line (where sheet millimetres taken the short way round from the sheet's zero jumped by the period; reduced from step 17, they jump at the seam meridian instead), and against the last row, and the nav benchmarks of section 6 with the real period. The whole-game gate is step 17g, its own change after the flip.

Then:

18. **Holds.** Owned and acting things hold their chunks, counted and by kind; what is only drawn follows the view, with baking split from placement and generation on bounded workers; the loops over every loaded chunk run on change (section 9). Removed things already outlive unloading.
19. **The caps**, in the parts below. A part waits for those named and for nothing else; parts that wait for the same thing own different files and can be built side by side. Every part keeps the main sheet's output and the whole-game translation gate, and the line stays the end of the world until 19t.

| Part | What it does | Files it owns | Waits for | Proof |
|---|---|---|---|---|
| 19a | North at the top: y grows south. The world changes once more, and Quick Start, the scenarios, and the perf views are recorded again | Every reader of north | | The full suite, the translation gate, scenarios |
| 19b | The nav mesh ends at the line, and chunk walks at the southern line ask for rows that exist | `NavigationSystem` | | Tests at both lines |
| 19c | Points: `across`, `native`, `step`, home form, signed cap `x`, neighbours on both sheets, latitude and longitude on a cap, `latlon` anchors | `libs/world/world/coordinates`, `SheetMapping`, `PlanetLocator`, `DevCoordinate` | 19a | Round trips within the figures of section 3 and `across` against high-precision values, pinned to the bit, at three radii; main-sheet results unchanged to the bit |
| 19d | Cap fields and placement: biomes, elevation, groves, surfaces, trees, herds | `libs/worldgen/worldgen/sampling` but rivers and ponds, `libs/world/world/generation`, `TileBiomes`, `Chunk`, `libs/assets/assets/placement` but its drawing | 19c | Section 2.7's field tolerances; main-sheet chunk hashes equal |
| 19e | Cap water: rivers, ponds, banks, the water field, pinned crossings | `RiverNetwork2D`, `PondNetwork2D`, the terrain polygon builders | 19d | Section 2.7's waterline walk, grazing coasts included; crossings matched where each side has a pair the other hasn't, and alike from both chunks at a shared end; hashes equal |
| 19f | The camera's hold across a line | `ChunkManager` | 19c | A pan over each line and back loads and drops what the same pan does on open ground |
| 19g | Home form: which sheet, growing across, clearance, holds, frames between sheets refused | `libs/sim/construction`, `ConstructionSystem`, `RoomDetectionSystem`, `GoalTaskRegistry`, `ChunkHolding`, `PlacedItemIndex` | 19c | A base grown across at the test longitudes: same rooms, seams, and stands as on open ground |
| 19h | Re-homing, and edits judged only for what they make worse | As 19g, `MarkRegistry`, and the components that hold places: `Memory`, `Task`, `Action`, `ChainProgress`, `Packaged`, `Thoughts` | 19g | The prototype below, then the same layouts in the game: section 2.6's "What is true afterwards", and every store of places carried |
| 19i | Movers cross | The physics and collision systems | 19g | A walk, a push, and a wall slide across each line against the same on open ground |
| 19j | Searches that start from several places, each with a cost | `libs/geometry/nav` | | The unseeded search unchanged to the bit; seeded against brute force |
| 19k | A mesh for each sheet, with margins, and shapes judged part by part | `NavigationSystem`, `libs/sim/nav` | 19b, 19i | Routes in the margin match open ground; a foundation reaching 100 m over each side of a line is taken on good ground and refused with water under either part; the nav benchmarks; mesh memory along a line |
| 19l | Crossings and chained routes, labels with their sheet | As 19k | 19j, 19k | Against one search over a joined test mesh: two crossings, two mover widths, a patch on the line mid-route, goals on both sheets at once with the nearer over the line, and two places on one sheet whose shortest way goes over it |
| 19m | Sight and the seen record on each sheet | `libs/sim/vision`, `VisionSystem`, `PlayerVisibilitySystem` | 19g | Seen ground astride a line matches open ground |
| 19n | cedar's camera turn and second-order term | cedar, then a salal tag | | cedar's own test pages; zero unchanged |
| 19o | The turned view on the main sheet, behind a dev verb, with picking | `WorldCamera`, `RenderFrame`, the depth sort, the renderers and shaders in `libs/world-view` but the cover, `SelectionSystem`, the overlays | 19a, 19n | By eye at eight turns; screen to world and back within a pixel; depth order against brute force; zero turn unchanged; a `Perf:` line |
| 19p | Two sheets in one view, the cover, and the heading rule | As 19o but the ground's fragment shaders and `TileNoiseLattices`, and `VisibilityCoverRenderer` | 19e, 19f, 19m, 19o | By eye along both lines and over a pole; the drawn join within 1 mm of `across`; a `Perf:` line |
| 19q | The ground's texture across the line | The ground's fragment shaders, `TileNoiseLattices`, and `ChunkRenderer`, from 19p | 19d, 19p | The CPU and shader values within today's tolerance; by eye |
| 19r | Tools across a line: axes square to the screen, and the draft's re-homed copy | `DrawingSystem`, `PlacementSystem`, the snap engine's axes | 19h, 19o | What a draft snapped to is what is stored, to the bit |
| 19s | `hour` reads the planet's clock | `TimeTerms`, the two design documents and the vocabulary's comment | | Two colonists half a planet apart read one hour |
| 19t | The line opens: decisions, memory, and claims checked across it, landing anywhere, the refusals and the clamp deleted | The decision systems, the landing picker | All of them | The join gate (section 10), and new scenarios for a base across a line and one over a pole |

19a, 19b, 19j, 19n, and 19s can start at once, though 19a and 19b both touch `NavigationSystem` and merge one after the other. After 19c, 19d, 19f, and 19g run together, with 19o beside them. After 19g, 19h, 19i, and 19m run together, though 19h finishes with `GoalTaskRegistry` before 19t. 19p and 19r run together, and 19q follows 19p, since both change `ChunkRenderer`.

**19h begins with a prototype**, before any of the moving is written: a test that takes random layouts, moves them, and puts the result through the game's own `ConstructionWorld`, validator, seam and room code, unchanged. The model behind section 2.6 had only the overlap, containment, and edge-distance tests, on four-sided foundations. The prototype has to show, at random turns and on both the smallest planet and Earth:

- staggered foundations, in a ring and in courses, with flush walls of every thickness, partitions, seams closed each way, and a door at its margin;
- a pending extension, a pending removal, a half-built wall, and a demolition, each finished after the move;
- further edits accepted after it: a foundation extended and cut on a moved edge, a straight wall drawn along one, a door added;
- three bases joining at once, and a building moved three times over;
- every room and seam the same, with its id;
- how often a corner has to be nudged, and that the fresh rounding is never needed twice.

Step 14 is the only one in another owner's hands. Steps 3 to 13 can merge before it; step 15 and everything after wait for it. Until step 14, sight works on play-frame floats and so degrades with distance from the landing as it does today, and every task is gated on what a colonist has seen, so far-side play is real at step 16 and not before.

### 13.1 How the visibility system adopts

The visibility system (`libs/sim/vision`, `VisionSystem`, `PlayerVisibilitySystem`, `VisibilityCoverRenderer`) is exact inside already: it works in integer millimetres. What it took from outside was in the play frame until its owner changed it (step 14); step 16 deleted the old forms. Every one of those reads had a point form waiting beside it, and the step named left the old form in place for it:

| It reads or computes | Point form | Left in place by step |
|---|---|---|
| `ecs::Position::value` | `ecs::Location::point` | 2 |
| Remembered places in `Memory`, which it also writes, and the place key it matches stale entries with | The same calls taking points, and the key from the point | 4 |
| `PlacedEntity::position`, the chunk index's radius queries, the set of chunks it has processed | Points, and queries that take a point | 5 |
| Chunk coordinates worked out from float positions, by `world::worldToChunk` and by hand | `point.chunk()`, and round a point `WorldGrid::chunksNear`, the column wrapped as the chunk manager and placement's processed set number chunks. From step 1 to step 16 they were the chunk of the point's sheet millimetres, unwrapped (`world::heldChunkOf`) | 1 and 5, wrapped at 17 |
| The float `world::WorldCamera` and its `worldToScreen` | The camera's point and the render frame | 6 and 7 |
| Placed obstacles' outlines from nav (`placedOccluders()`), rings in nav's sheet millimetres | The same rings, exact, taken as they are in sheet millimetres (decision 32); reduced by the sheet's period once nav has one | 11, reduced from 17 |
| `nav::toMm(glm::vec2)` | `nav::sheetMillimeters(WorldPoint)` | 11 |
| `construction::Vertex::pos` and the wall rings `extractWalls` builds | Point rings | 12 |
| Placed obstacles' occluder outlines, as precise as the entity's float position | As precise as its point | 5 |
| Shore points from terrain, in landing millimetres | The chunk's rings in its own frame | 12 |
| Its own copy of the rule for which chunks the camera loads | A question to the chunk manager | 18 |

Its own changes, in its owner's hands: everything sight computes is in sheet millimetres, nav's, which reach it through one call (`vision::millimetersOf` in `libs/sim/vision/SightPoints.h`); sight shapes are built in those millimetres as they are, with no lift to the eye or to each ring before step 17, and only the reads that compare a point with a stored shape (a sight shape's `holds`, the last-seen walk, the drawing tools' checks) take the point's copy nearest it; from step 17, when they are reduced, every wall, opening, and placed ring a look reads is moved whole to the copy nearest the eye first, and the cover's cells and pending shapes to the view's copy; the public calls that take a `glm::vec2` take a point; the seen record stays one mesh in those millimetres, reduced by the sheet's period from step 17 as nav's mesh is, and is not cut into chunks (decision 32); centres that average corners round down, so a whole-millimetre shift moves them exactly; the cover renderer uploads the whole record in metres from one anchor, the camera's 512 m cell, and again once the camera has gone 2,048 m from it, so a corner two triangles share is the same float in every mesh and the record draws without cracks; feathers and shadows are drawn with the camera shifted by their own anchors, as before.

It must move before step 16 deletes the float forms it reads. It would have to move before step 17 in any case: on the planet's sheet the landing's chunk is no longer `(0,0)`, and a chunk number counted from the landing finds nothing.

### 13.2 What this replaces in the companion documents

- [Chunk Management System](./chunk-management-system.md): the world as infinite, the rule that wraps `x` and clamps `y`, and chunks that shrink toward the poles.
- [3D to 2D Sampling](./3d-to-2d-sampling.md): the landing-origin projection and its polar scaling.

---

## Decisions (2026-12-11 and 2026-12-12)

Kevin's words are quoted exactly. Items marked "chosen in the build" were decided while writing this spec, not by the owner, and are his to overturn.

1. The requirement: "We need to handle a building or a player controlled entity on the other side of the world. So we need a system that scales globally with no precision drop. Originally I was thinking of a coordinate system relative to the chunk. Since we can take the requirement of if any gameplay happens at that area, we generate, load, and actively simulate that chunk." (Kevin.)
2. On the chunk-relative idea: "I'm not set on chunk relative. But it's an idea I want to explore". (Kevin.) It was weighed against the others on equal terms (section 12.1).
3. On the origin: "We also can explore that 0,0 is not at the landing site. But somewhere else". (Kevin.) Weighed in section 12.2; zero is fixed to the planet.
4. A colony and an outpost on the far side of the planet are both fully alive at the same moment, watched or not. (Kevin, choosing "Both fully alive".)
5. The ground is one continuous world a colonist could cross on foot, not regional maps joined by globe travel. (Kevin, choosing "One continuous world".)
6. A colonist who keeps walking east arrives back from the west, and this works as soon as far-away play does: "Yes, from the start". (Kevin.)
7. A valley is the same ground whichever landing reaches it: "Yes, the planet decides". The option he chose said plainly that existing worlds change once. (Kevin.)
8. On what keeps far ground alive, asked as a choice between owned things, acting things, and colonists only: "This was already specified. Did you read the docs?" (Kevin.) Decision 1's last sentence is the rule.
9. On how square chunks cover the globe: "The globe is hexagons. Then we sample chunks from that. Are you asking if chunks are always perfectly square?" and "I imagined that we'll have to fake things a bit on the poles (or very close)". (Kevin.) Chunks stay square.
10. The poles. On 2026-12-11, shown four options: "Off limits for now". On 2026-12-12: "But the goal is to eventually have poles covered". (Kevin.) The later sentence is the requirement: the design covers the poles, and the migration builds them last.
11. On built things: "so this plan has no skew. a 100x100 box will render the exact same pixels everywhere, even up close to the poles?" (Kevin.) Yes; it is rule 7.
12. On rows: "doesn't that just mean that there are fewer chunks the higher you go up?" (Kevin.) On the globe, yes. Section 12.3 weighs rows of different lengths and says why the sheets do not use them.
13. On distortion: "Can't we correct for distortions? Surely there is a mathematical solution here". (Kevin.) There is no exact one; section 12.3 lays out where the misfit can go.
14. The layout. Shown three layouts and asked whether to revise this spec around "Wrapping sheet to 60 degrees plus two polar caps, shapes kept true", with the cube written up as the alternative and the review's fixes included: "Yes." (Kevin.)
15. Chosen in the build: a point is a 64-bit integer of nanometres per axis on a sheet. The first version of this spec stored a chunk and 32-bit micrometres; a review against the code moved it (section 12.1). Kevin was told the single integer "may be the better choice" and has not ruled on it.
16. Chosen in the build: the main sheet is life size at 45 degrees and joins the caps at 60; the caps are stereographic and matched to the main sheet at the line; `N` is a multiple of 256; the sheets' zeros are the equator at longitude 0 and the poles.
17. Chosen in the build: a structure's points are all on one sheet. That a drawn shape crossing a join line is refused was also chosen in the build; decision 29 makes it temporary, and decision 43 ends it.
18. Chosen in the build: frames reach 2^29 mm or just under a quarter of the width; one structure spans at most a frame's reach less a chunk, one triangulation 350 km, and one path search a quarter of the width; the points' operations read one active grid.
19. Chosen in the build: section 9's wording of who holds a chunk, counted holds, and that a hold keeps simulation data and not draw caches.
20. Chosen in the build: lattices take a whole number of cells around the main sheet; a river's meander and feeders are game-scale lengths in sheet metres; water keeps its look when its noise is keyed per chunk; placement draws are keyed per candidate, and a relationship across a chunk border is tested against candidates the chunk works out itself.
21. Chosen in the build: dev coordinates are an anchor plus an offset with the landing as the default anchor, so scenario scripts keep their numbers.
22. Chosen in the build: the migration keeps old float and millimetre accessors alive in the play frame until their readers move, against the project's usual rule of replacing in one change, because the visibility system belongs to another owner. That owner's step comes before the old forms are deleted and before the world changes. Generation is called through the new grid before the world changes but keeps today's arithmetic to the bit until it does, so the world changes once.
23. The drawing tools' far-out snapping bug, where they lost millimetre accuracy a few kilometres from the landing and refused walls on rotated rooms out there, is fixed on its own by the construction work with an anchored frame in the tools. It is the frame rule of section 4 applied to one system ahead of the rest, and migration step 10 puts it on `world::Frame`.
24. This spec answers the question left open by the earlier report that gameplay positions were float metres in absolute coordinates, measured from the landing, so precision fell to 0.5 m far from it.
25. Reviewed on 2026-12-11 and 2026-12-12 by six independent passes: the design against the code, memory and compute, earlier attempts in games and engines, the literature, and then the revised spec's types and geometry and its generation, holds, and migration order, each against the code. Their findings are carried in sections 2 to 13. The per-chunk figures of section 9 are a reviewer's estimates from struct sizes, not measurements.
26. On a limit to how many far-off places a colony keeps alive, shown the cost of section 9: "Memory management and paging to disk can come later." (Kevin, 2026-12-12.) No limit is set, and this spec designs none. Reading the same sentence as covering the nav mesh's growth on a long journey is chosen in the build; he was not asked that separately.
27. On what the player sees at a join line before the caps exist: "Leave it for now." and "I meant don't worry about the join to the caps yet." (Kevin, 2026-12-12.) Sections 2.3 and 2.4 fix only what the main sheet must leave room for; the join's own design is done with the caps, in step 19.
28. On the latitude where the planet is life size, shown the scale table for 45 degrees, 35 degrees, Quick Start's own latitude, and the equator: "Keep 45 for now". (Kevin, 2026-12-12.) It is the constant `c` of section 2.1. Changing it before the game runs on the main sheet costs nothing; after that it changes every world.
29. On refusing anything built across a join line, told that the two sheets disagree by about 1 mm across a 100 m building, that the refusal is the simple answer and not the only one, and that a building could instead sit wholly on the sheet it was started on with that sheet's ground running past the line, and asked whether to reword the ban as temporary and settle it with the polar maps: "Yes, make it temporary". (Kevin, 2026-12-13.) The refusal holds until step 19 is built; section 2.6 is what replaces it.
30. On section 13.1, which had nav handing the visibility system wall and obstacle outlines as lattice world points: asked "Can I correct section 13.1 to say nav hands vision only its obstacle outlines, in nav's own exact millimetres, and record your answer in the spec's Decisions section?", he answered "Go". (Kevin, 2026-12-15.) Vision reads placed obstacles' outlines from nav (`placedOccluders()`) as exact sheet-millimetre rings, read into its frame from each ring's first vertex and reduced from step 17; walls reach it from construction, at step 12. Decision 32 later put sight in nav's sheet millimetres, so it takes those rings as they are, with no lift to a ring's first vertex before step 17.
31. On step 5 cutting placement's reads of its neighbours' indexes, which changes what places near chunk borders where the spec said it would change no output: asked "Do you accept step 5 changing where things land near chunk borders, recorded in the spec? Or should the worker keep the old output and find another way to fix the load-order problem?", he answered "Accept, changes are ok". (Kevin, 2026-12-18.) The old output was not one result to keep: a chunk read whichever neighbours happened to be placed before it, so what landed by a border hung on load order and worker timing, and the placement worker read the executor's indexes while the main thread wrote them. Since step 5 a chunk places the same whatever was loaded before it. The Quick Start pin, which placed (4, 1) after its neighbours (3, 1) and (5, 0), kept its hashes.
32. On the seen record's form: section 5 and 13.1 had it in cells keyed by chunk with polygons in each cell's chunk's frame. Told that, unstitched, that draws straight seams along chunk borders, and that stitched, sight shapes still kink where they cross one, against keeping one mesh in sheet millimetres the way nav's mesh is held: "straight seams are unaccptable, as are kinks at the borders". (Kevin, 2026-12-18.) The seen record is one mesh in sheet millimetres, nav's form, and takes the sheet's period at step 17 with nav's mesh. It is the third holder of bare sheet millimetres in section 4, after terrain rings and the nav mesh. Following from his call, and chosen in the build: sight leaves its frame at the eye as well, so one form, nav's, runs through it. Sight shapes, nav's rings, and walls are in sheet millimetres as they are, with no lift to the eye or to each ring until step 17 gives the record and nav their period; a read that compares a point with a stored shape takes the point's copy nearest it. The cover draws the whole record about one anchor, so a corner two triangles share is drawn at the same place in each.
33. On the rule that the steps before 17 change nothing the player sees, asked about a 1 mm move in sight's body centres (they rounded toward zero, which is not the same on both sides of the landing, and now round down, the same everywhere): "things can change if its a fix or more correct. we're not avoiding change, if that change is an improvement." (Kevin, 2026-12-18.) The rule is refined: before step 17 an output may change where the change is a fix or more correct, and the change that makes it names it. Changes that only move things, with nothing made more correct, still wait for step 17, and the world itself still changes once.
34. Chosen in the build: the place key is the decimetre cell and the definition themselves, not a 64-bit hash of them. Packed into 64 bits it repeated every 429,000 km on the landing-laid sheet and the caps and could collide by chance, so one thing could shadow another in memory or claims; as a struct it is exact, at 24 bytes a key.
35. Chosen in the build: `ChunkCoordinate` is built from `(Sheet, column, row)` and read through `sheet()`, `column()` and `row()`, with equality over all three and the hash it had. `WorldGrid::chebyshevDistance` takes the column the short way round on a wrapping main sheet and calls two sheets as far apart as an `int32_t` reaches.
36. Chosen in the build: the neighbour's candidates a relationship is tested against across a chunk border are a superset of what the neighbour places, never a subset. A chunk works out, from the neighbour's keyed draws, every candidate of a def a relationship names that lies in the neighbour's own square, within that relationship's distance of the chunk, and passes its chance roll in the neighbour's own biome at that spot: the tile biome the neighbour picks for itself from the corner samples its chunk sample already holds for the 3x3 neighbourhood (the apron's source, terrain-polygons D4). The roll is at the spawn chance times the most the def's relationships can lift it (the product of its affinities above 1), since what lifts it is what stands near the candidate in the neighbour, which this chunk can't see. So a candidate the neighbour places is always in the strip: its draws, its biome, and the clump members it keeps inside its square are the neighbour's own. The strip errs only toward including: a candidate a lift would have carried but didn't, one on water or crowded out, one a penalty or an unmet requirement thinned, and a clump member a surface proximity or the neighbour's other vetoes would drop, all still count. Those vetoes are not applied because applying them needs the neighbour's ground and its whole placement, which rule 5 and section 9 keep a chunk from reading. The cost is that a border candidate the neighbour later vetoes still counts for this chunk: it can thin this chunk's candidates through an avoidance, satisfy a requirement, or grant an affinity's lift. A penalty is a multiplier of at most 1 (the parser clamps it to 0 to 1), so only affinities lift a chance and the superset holds for any asset.
37. On storing placed entities chunk-local in step 17 rather than leaving it for later: "Just do it now." (Kevin.) A placed entity holds its offset in the chunk whose index holds it, 8 bytes where the world point was 16, and `PlacedEntity::point(grid, chunk)` is the one way to its world point. Chosen in the build: the offset is the spot to the nanometre floored to the micrometre, so every coarser bucket floored from it (the decimetre trait cell, the 4 m index cell, the 64 m bake sub-region) is the one the spot was in, and only a millimetre rounding (nav's rings, the water test) can move, by a micrometre at a tie; a spot that rounds to 512 m or past it is refused, not clamped. The index and its queries are in the chunk's frame, and a reader converts with `metersInChunk(grid, chunk, point)`, the short way round the grid it names. The border strips a relationship reads are one index for each neighbour in the neighbour's own frame, with the whole-chunk shift to this chunk's, so generation reads no grid but the context's. The executor's queries by world point walk the chunks, file them, and take the point into each chunk's frame on the grid its stored chunks were placed on, not the active one. Since step 17f no read takes the active grid: `PlacedEntity::point(grid, chunk)` reduces the point on the grid it names, the executor's hits carry the point read on the grid their chunks were placed on, and a caller outside placement that reads an index itself takes `PlacementExecutor::placedGrid()` into `metersInChunk`. The entity-state key is the chunk, the decimetre cell in it, and the definition.
38. On the planet's hex count: higher is better, limited only by time and memory (Kevin, 2026-12-18). Chosen in the build at step 17: n=4096, the largest of the three inside the limits set for it, a game peak under 8 GB, a bake peak under 24 GB, and a Quick Start load under 30 s. 5792 was not run: 4096's bake peak was past the 12 GB the run stopped at, and it projects to about 28 GB to bake and 11 GB in the game. `kMaxGridSubdivision` is 4096 and the `quickstart-planet` target bakes it. Every figure was taken with other work running on the machine, so the load times are measured under load:

| n | tiles | bake time | bake peak RAM | file | game load | game peak RAM |
|---|---|---|---|---|---|---|
| 2048 | 41,943,042 | 190.9 s | 3.49 GB | 1.289 GiB | 6.5 s | 1.89 GB |
| 2896 | 83,868,162 | 295.2 s | 6.97 GB | 2.578 GiB | 9.8 s | 3.19 GB |
| 4096 | 167,772,162 | 602.4 s | 13.92 GB | 5.156 GiB | 21.0 s | 5.74 GB |

39. On the view head start and where chunk work runs: "values with no noticeable player difference are mine to pick" (Kevin, 2026-12-18). Chosen by the orchestrator at step 18 under that rule: a head start of one second, and chunk work on one queue in the world library rather than in salal's task pool, which has only a blocking parallel loop; it moves to salal if a second user appears. That a held chunk's job ages rather than taking a reserved share of the workers was decided on 2026-12-20.
40. Chosen in the build, by the orchestrator at step 18 (2026-12-20): a chunk's render tiles stay with its hold, not with the view as section 9 first said, because the simulation reads them: movement speeds every frame for every mover, and placement's land surface. Only their GPU texture follows the view, with the ground macro and the terrain distance field, so a held chunk's ground is about 2.5 MB, not 2.0.
41. On putting north at the top of the screen before the caps are built, which changes the world once more: "yes". (Kevin, 2026-12-22.) The sheets' y grows south. Until then y grew north and the screen drew it downward, so the ground was a mirror image of the globe.
42. On how a cap is drawn, offered north always up with the turn slowed very near the pole: "yes". (Kevin, 2026-12-22.) Section 7.1 has the rule; 1 degree for each kilometre panned is chosen in the build.
43. On buildings across a join line: "yes, but this is the hardest part I think. if its possible, the player should never know that we have 3 different sheets, there should be no gameplay impact at all." (Kevin, 2026-12-22.) It is rule 13, and it is the bar for the whole of step 19, not for buildings alone. It ends the refusal of decisions 17 and 29.
44. Chosen in the build: a structure has one home sheet, the nearest structure's within 2 km or else the one it stands on, and grows any distance over the line in its numbers. When two homes meet, the buildings of one are moved to the other whole, each by one turn and shift about its own middle, with everything in them, and the ground slides under them by millimetres to centimetres (section 2.6). An edit is never refused for a limit already broken before it.
45. Chosen in the build: stored places are native and only a structure's points are not; `across` has its own maths functions, because the planet pipeline's are millimetres out at this size (section 3).
46. Chosen in the build: the cap does all the matching at a line and the main sheet's ground doesn't change; the 1 km blend of fields, and of noises about their mean, the 16 m water blend, crossings matched by least distance, the 8 m pin, the 32 m texture dissolve, and the tolerances of section 2.7.
47. Chosen in the build: a mesh and a seen record for each sheet, a 64 m margin, long routes as chains priced through crossings 16 m apart, and a one-mesh answer taken only when no way over the line could be cheaper (section 6.1).
48. On whether `hour` is the planet's clock or the time where a colonist stands: "lets just have a single global time. timezones in the real world are awful. and buggy!" (Kevin, 2026-12-22.) There is one time, the clock the top bar shows, and `hour` reads it everywhere (section 9.1). It replaces the game clock and mood documents' statement that `hour` is local.
49. Chosen in the build: the far sheet is drawn through a turn, a size, and a second-order term, so the two sheets don't slip apart at any zoom (section 7.1).
