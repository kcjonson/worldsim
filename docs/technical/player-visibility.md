# Player visibility

**Status:** Built and on main, apart from what section 8 leaves out of the first build: the landing crew's memory (PR 378), then the seen record, the cover, the input rules, movers shown only in sight, and seen walls in the record (PR 391). Sight near walls swept instead of sampled (3.3, 3.4) is the branch of "The seen area's edge is stepped near walls" on Specboard. Rules and design points settled with Kevin on 2026-11-13.
**Created:** 2026-11-13
**Epic:** "Player visibility: unexplored areas (visible, seen, unseen)" on Specboard
**Companions:** [Vision Architecture](./vision-architecture.md) (where sight shapes come from), [Nav Mesh](./nav-mesh-variable-resolution.md) (the meshed area the seen area sits inside), [Memory System](../design/game-systems/colonists/memory.md) (what colonists know, a different thing from what the player sees)

**On the round planet (2026-12-25).** The record is `vision::globe::SeenArea`, on places, one mesh for the whole planet ([World Coordinates](./world-coordinates.md) section 6). The rules here hold on it. The measurements were taken on the flat map's, and the bench files they name are gone.

The player sees only what colonists have seen. Ground no colonist has seen is black, ground seen before is darkened, and ground in a colonist's sight now is drawn as the world is drawn today. This document holds the rules, the record behind them, how the cover is drawn, and what the player can click.

Terms: **player visibility** for the feature, **unexplored area** for ground no colonist has seen. The three areas are **unseen**, **seen**, and **visible**. Visible ground is also seen. The nav mesh's extent is the **meshed area**, never "seen".

---

## 1. Rules

Each rule is Kevin's, with the date it was given. A later rule replaces an earlier one on the same point.

1. Three areas. Unseen is totally dark. Seen (before, not now) is darkened, with the things on it shown and selectable. Visible (in sight now) is brightest. (Epic, 2026-11-11.)
2. Sight is a radius, not a cone. Exploration happens as colonists move. (Epic.)
3. Only colonists reveal. The camera never does, and panning over unexplored ground shows nothing. (2026-11-11.)
4. Two classes of thing: those that persist in seen areas (static things, such as placed flora) and those shown only while visible (things that move, such as deer). (Epic.)
5. Building walls block sight. Most things don't; a colonist sees through trees. (Epic.) (Replaced by rule 23.)
6. No move order can target unseen ground, and all seen ground is in the mesh. (2026-11-12.)
7. The player places and draws only where they can see. (2026-11-12.)
8. The landing is seen from the start, 150 m round the drop: the crew saw it as they came down. (2026-11-12.)
9. "Seen" is a record of colonists' own sight, kept apart from the nav mesh. The mesh reaches 16 m past sight, holds ground other movers meshed, and ignores walls, so it is not what anyone saw. (2026-11-13.)
10. The seen record is an exact polygon union. All data is vector; there is no raster, grid, bitmap, or mask texture anywhere in this system. (2026-11-13.)
11. Edges are hard vector edges in the first build. Soft edges and pixel effects wait for a later style pass. (2026-11-13.) (Replaced by rule 26.)
12. "Where the player can see" means seen, for move orders and for placing and drawing alike. (2026-11-13.)
13. A seen static thing shows as it was last seen, not as it is. That is the rule. Doors are the first thing that can change while nobody watches, and have their record; everything else is still drawn as it is (3.6). (2026-11-13.)
14. The camera pans freely. It is not held to the seen area. (2026-11-13.)
15. A move order onto unseen ground sends the colonist to the edge of seen ground on the way to the click. (2026-11-13.)
16. The seen area never shrinks. It is the colony's record, not one colonist's, and a colonist's death takes nothing from it. (2026-11-13.)
17. Every colonist of the landing crew knows what is in the landing area, the same as if they had seen it. (2026-11-13.)
18. A dev toggle turns player visibility off. Perf captures and tests that look away from colonists run with it off. (2026-11-13.)
19. The cover is drawn with the stencil buffer, behind a salal API that follows CSS: `mask` and `mask-composite` as a property of a draw. An API that exposed stencil writes and tests was rejected, and so was a push and pop scope, which CSS does not have. (2026-11-13.)
20. The region minimap is not touched here. Showing the seen area on a map belongs to the Minimap epic. (2026-11-13.)
21. A shape with walls in sight enters the record grown by a small skirt, while the covered test uses the true shape. Seen ground may reach up to the skirt past true sight. (2026-11-13.)
22. A wall or opening a colonist has seen is seen ground: its footprint joins the record. (2026-11-13.)
23. What affects sight is read from the collision map less movers: "collidable objects. this needs to use the true collision map (minus movers) not bound to an arbitrary list." A wall is its whole body: "Note, the shadows start at the wall center, not the wall edge, which is wrong.", "the wall fill is essentially always unseeable, its opaque.", and "Need to fix the wall. The whole wall body is opaque. It's a rectangle, not a line." This replaces rule 5. (2026-11-16.)
24. Each thing has a fixed kind, decided by its own size and never by the angle it is seen from, so nothing changes kind as a colonist walks: small things always cast a soft triangle, and real walls and tall bodies are always opaque with soft edges (option picked); anything lower than a colonist's eye, a big rock included, is no body at all ([Sight Softening, 2.2](./sight-softening.md#22-kinds), 2026-11-20). Small things barely affect sight: "if there was just a single wall block a 0.1m in diameter, it really shouldn't effect sight. and right now trees have no effect, but they very slightly should and the cones/rays should kinda ... collapse behind things." A small thing's shadow collapses behind it: "The tiny wall should have a shadow that collapses behind it. That's why we need to soften the ray. It would be triangular, softened. Will be barely noticeable really", and is faint: "by the time we edge blur that back, the trunks will barely have any shadow". It grows and shrinks as a colonist walks, and never flips: "shouldn't things be on a scale, not on/off so they never "flip" but would grow as they walk?" The shape colonists know is simple; the soft shadows and their soft edges are drawn on the cover, able only to show ground darker than its true state (option picked), and a drawn shadow's strength is scaled by the thing's width (option picked). The mechanics are [Sight Softening](./sight-softening.md)'s. (2026-11-16.)
25. Things in the way shorten how far a colonist sees: "Keep it. I like the idea what you can't see deep into the forest." One thing's effect on range is capped at a small amount, and several add up to a floor (option picked). (2026-11-16.)
26. Both edges of the cover, visible to seen and seen to unseen, are softened, as vector geometry, the fade lying inside the brighter area, built as alpha mask layers in salal (options picked). This replaces rule 11; rule 10 stands. (2026-11-16.)
27. One sight shape serves colonist knowledge (memory, discovery) and player visibility (option picked). What is drawn on the cover only is never read by the sim. (2026-11-16.)

## 2. Current state

What the code did on `main` after the nav stack merged (PRs #369 to #373), read on 2026-11-13 before this was built. Section 3 says what changed.

- **Vision.** `VisionSystem` ran every 5 frames for every entity with `Location` and `Memory`, colonists only. Outdoors (no wall within sight) sight was a circle of `Memory::sightRadius`, 30 m by default, and no shape was built. With walls near it built a wall-clipped polygon (`geometry::computeVisibilityPolygon`), cached per observer and rebuilt after 0.5 m of travel or a change to the walls. Sleeping colonists observed like any other. The shape vision builds is 3.2's and [Sight Softening](./sight-softening.md)'s.
- **No area is recorded.** `Memory` holds remembered things per colonist (placed things, wall segments, openings), capped at 10,000 entries, and skips things with no capability. Nothing records ground, and nothing is colony-wide.
- **The meshed area.** Every mover (an entity with `Location` and `AgentRadius`, today colonists only) adds a 16-sided limit holding the disc of sight plus `kSightBufferMeters` (16 m) to the nav mesh every 4 m of travel. The landing adds one of `kLandingSightMeters` (150 m). The mesh ends at the union's edge, never shrinks, and ignores walls. `NavigationSystem::inSimArea` answers whether a point is on it.
- **Who is who.** There is no faction or owner. A colonist is an entity with the `Colonist` tag. There are no animals or other movers.
- **Drawing.** `GameScene::render` draws terrain (its own shader), construction, then `EntityRenderer` (baked short flora, groundcover, the depth-sorted uprights and ECS things), then overlays, the selection indicator, the move marker, and the placement ghost. Nothing tints or hides by area. salal has one blend mode, no stencil, and no depth test.
- **Input.** Placement, the drawing tools, and move orders already refuse ground off the mesh, because they ask the nav system. A move order that can't be walked to its end is 3.7's. Selection asks nothing: a placed thing anywhere under the camera can be selected.
- **Camera.** Unbounded. It loaded the chunks round it (3 by 3) to draw them.
- **Saving.** No game save exists. Only the planet is saved.

## 3. Design

### 3.1 The three areas

A point is **visible** when it lies in some player colonist's sight shape now. It is **seen** when it lies in the seen record. Everything else is **unseen**. What is drawn bright is always seen (3.3 holds that exactly, and [Sight Softening](./sight-softening.md) 6.2 where things in the way make the rim vary); `isVisible` can run ahead of the record by a narrow band at the rim, under 0.15 m on an open leg in the open, `kSeenSlackMm` on a forest leg, and with walls or opaque bodies in sight up to the distance he has walked since vision's last build, ahead of him.

Four areas nest, each inside the next, and each containment is held by construction, not by tolerance:

1. what is drawn as visible,
2. the seen record,
3. the ground sight actually swept, grown by `kSeenSkirtMm` where walls were in sight,
4. the meshed area.

How each holds:

- **Drawn inside seen.** Outdoors the bright disc round where a colonist stands lies in his open leg's capsule (the drawn radius, 3.3). With walls in sight his bright shape is vision's polygon cut to that disc. Within sight of the polygon's build it lies in the polygon cut to sight, which is pending from the frame vision builds it until the record takes it; ahead of him it can reach up to a rebuild step past that, onto ground nothing holds until the next build. There the unseen fill covers it, because that fill is opaque and drawn over the tint. So what is drawn as visible is the bright shape where it is seen: exact by the order of the two fills, with no tolerance. A colonist with walls in sight whose polygon a jump dropped draws nothing bright until vision builds the next.
- **Seen inside swept sight, up to the skirt.** What goes into the record is exact. A leg in the open is its capsule, at sight less the slack round the path, so within sight of some position held (3.3). With walls in sight what goes in is vision's polygon cut to sight round its build, a polygon at sight round where he rests or his walk ends, and the sweep's polygons, each built round a point on his walk between two of those (a leg's line, within the slack of where he went) at sight less a small inset; each holds only ground in sight from its own point. A polygon enters grown by up to `kSeenSkirtMm` off its rim, so seen ground can reach that far into a wall, round a corner, or across a shadow edge, and no farther. Pending is only what goes in: open legs in the open (each queued when it ends), shapes waiting, and the pieces of shapes that add ground, waiting their tick. With walls in sight nothing of a colonist's is pending but the polygons themselves, so nothing shown as seen is ever taken away (rule 16): a pending polygon enters whether or not its skirt can be built, and one dropped as covered can lack only strips within `kSeenCoverToleranceMm` of its sides (3.3).
- **Seen inside the meshed area.** Vision's polygon reaches a rebuild step past sight, but it is cut to sight (or to the leg's capsule, pending) before it is anything seen. The mesh reaches 16 m past sight, so the last containment is untouched.

The last containment is what makes rule 6 true: every seen point is on the mesh, so a move order to it can be routed.

### 3.2 Who reveals, and with what shape

An entity reveals when it has the `Colonist` tag and `Memory`. The rule is written by the tag so that an animal given `Memory` later observes for itself and reveals nothing. One colony is assumed; a second player faction is out of scope.

`VisionSystem::sightShape(observer)` is the one accessor for an observer's sight shape: the centre, the radius, the build's path, the polygon when one exists, the 64 ranges of the build's forest shape, and a revision that changes when the polygon is rebuilt (sight-softening.md 5.2). `VisionOverlay` draws it on every path. Player visibility adds no sight computation of its own: what it calls visible is what vision used.

**The polygon reaches a rebuild step past sight.** Vision rebuilds an observer's polygon once he is more than `VisionSystem::kSightRebuildStepMm` (0.5 m) from where it was built, the walls change, or a door that polygon met opens or shuts. It builds it with radius sight plus that step, and takes walls within that radius as being in sight, so the one polygon holds his sight from anywhere in the stretch before the next build. One build a rebuild, as before; the radius is 0.5 m longer. Everything vision decides with it is also held to the true radius round where he stands: a thing is seen when it is within his sight radius of his position, in the polygon, and in the forest shape of his sight placed where he stands, and a wall or opening is seen when it bounds or crosses the polygon cut to the sight polygon round the build (`geometry::starClippedToConvex`). Nothing is discovered beyond sight. The forest shape placed where he stands is the test on every path, the sight polygon where nothing is in sight, so a change of path moves nothing (sight-softening.md 5.2). `isVisible` applies the same test (`VisionSystem::SightShape::holds`), and `VisionOverlay` draws the polygon cut to the sight polygon round where he stands.

A sleeping colonist sees nothing (`Action::asleep`): he has no sight shape, takes in nothing new, and keeps what he knew. The ground he lies in stays seen, and is visible only while somebody awake sees it. His first vision pass awake builds his sight anew.

### 3.3 The seen record

**Home.** `libs/sim/vision/globe/SeenArea.{h,cpp}` is the record, over `geometry::globe::SeenGround`: places on the planet, each shape told in millimetres of the frame it was seen from. `PlayerVisibilitySystem` (an ECS system that runs each update, after `VisionSystem`) feeds it and answers the queries. `sim` links neither the renderer nor the ui, and this keeps to that.

**Form.** An exact union of polygons in the geometry library's integer millimetres. The basis is a second, independent `geometry::nav::PatchableMesh` that holds only sight outlines as ground rings: no obstacles, no water, no walls. It already keeps an exact, grow-only union of overlapping rings, with enclosed pockets, separate pieces, and point touches; `locate` answers a point, `groundCovers` answers a whole outline, its live triangles are the union ready to draw, and `epoch()` says when it changed. Where rings overlap, the edges inside the union dissolve and only the union's boundary keeps vertices, so the record's size follows the length of the seen edge and not the area.

That choice is gated on measurement (step 1, section 7). The known weak spot is the ring registry: every ring that ever extended the union is kept, and a patch reads every registered ring over the spot (the covered test no longer does, 6.2). The design below is shaped to register few rings. Indoors that takes two things together (6.4): a shape with walls in sight is grown by the skirt before it goes in, and only the pieces it adds are registered, cut by the frontier of 6.3. A whole polygon registered with the skirt still overlaps every ring in the base and patches pass 200 ms (6.4); pieces without the skirt chase slivers and run away at fifty colonists (6.3). With both, registrations fall to a few a minute at 2, 20 and 50 colonists. The covered test in a base beyond the landing area cost 0.4 to 0.7 ms a polygon while the record's edge ran round every wall (6.4); with seen walls in the record (below) it costs 15 us (6.6). The mesh also runs nav upkeep the record has no use for (labels, door tags, width lists); step 1 decides between a wrapper that pays for it and an option on `PatchableMesh` that turns it off for an instance.

**Sight polygons.** A sight disc is `geometry::sightPolygon` (`libs/geometry/visibility/SightPolygon.h`): a regular polygon of `kSightSides` sides inscribed in the circle, its directions from a table made at compile time with + - x / alone and pinned by a test, the table `geometry::nav::limitPolygon` uses for nav made from the same code (`core/DirectionTable.h`). Each vertex is truncated toward the centre and pulled in a millimetre at a time while it lies outside the circle, so the polygon never reaches past the disc it stands for. `computeVisibilityPolygon` takes its rim from the same function, so an observer's outdoor shape and indoor shape share their vertices on the circle, and no step of either uses trigonometry: the ring is the same on every toolchain by construction.

**Legs.** A colonist walking in the open does not stamp a disc per step. He holds a **leg**: the straight segment from where the leg began to where he stands. The ground the leg has seen is its capsule, the hull of the sight polygons at its two ends, one ring of `kSightSides` + 2 vertices however long the leg is. A leg ends, and its ring is committed to the record, when:

- some position he has held since the leg began lies farther than `kSeenSlackMm` from the straight line (he turned), or
- some position he has held lies more than `kSeenSlackMm` farther from the leg's start than he now stands (he turned back), or
- he steps farther than `kSeenJumpMeters` in one update (a teleport or a forward snap; no capsule bridges the jump), or
- vision builds him a new polygon or drops the one he had (walls come into or go out of sight), or he is destroyed.

The held positions are not kept. What bounds the leg's end is kept instead: the wedge of directions from the start whose line passes within the slack of every held position (each position farther out than the slack narrows it by its two tangent directions, found with a square root and no trigonometry), and the farthest any lay from the start. A leg's position is the colonist's `Location` point each update; whether walls are in sight is vision's last pass, so a leg can run on uncut up to two updates after a wall comes within sight plus the rebuild step, by 0.2 m at a walk of 2 m/s, which leaves the wall still out of sight of every position the leg held. Below a sight radius of `kSeenLeastRadiusMm` no leg is held: the capsule is built in one pass over the sight polygon's sides, each staying at the start or moving to the end by whether it faces back along the leg, which needs the polygon convex, and a sight polygon under about half a metre can be pulled concave by its vertices' truncation.

A straight walk of any length is one ring. A ring the record already covers (the covered test below, with the leg's start as its centre) is dropped without being registered, so colonists moving about ground the colony knows add nothing.

**Radii.** Two tunables keep the containments of 3.1 exact while a leg stands in for a path that wobbled by up to the slack:

- a committed capsule has radius sight minus `kSeenSlackMm`, so it lies inside what was truly seen from the path;
- the visible disc is drawn with radius `drawnVisibleRadiusMm(sight)`, so every disc drawn along the path lies inside the capsule that gets committed. A held position lies within the slack of the leg's line and no more than the slack past its end, so within the slack times the square root of 2 of the segment, and the capsule reaches at least `sightInradius(sight - kSeenSlackMm)` from every point of the segment; the drawn radius is that inradius less 71 mm.

With 50 mm of slack the drawn disc is 29.84 m for a 30 m sight. Ground never goes from bright to black behind a colonist.

**With walls in sight: polygons and the walk.** A colonist with a wall in sight holds no open leg: walls coming into sight end it, run on to where he stands first. Each polygon vision builds goes into the record (`queueSightPolygon`), cut to sight round its build, with his walk since the last polygon that went in: that polygon's build, then every turn since, found by a leg's rules (a held position strays past the slack, or he turns back) on a stretch that is not pending, so the sweep (below) follows where he went. Where he comes to rest, or his walk ends with his death, away from the last polygon, one is built there with vision's walls and queued the same way (`queueSightAt`), so ground he sees standing still is not left to the next build. A jump drops the polygon and the walk: nothing bridges the jump, and nothing after it is judged by a polygon built before it. Walls going out of sight end the walk with nothing more: no wall is then within sight plus the rebuild step, so the leg that starts there sees all that the walk's last stretch could, up to the slack.

Polygons 0.5 m apart leave the edge stepped where a building's shadow keeps old ground from being covered again: each polygon's rim is the sight circle round its own build, and where the shadow turns as he walks, ground near the far rim is in sight from some builds only, so the edge is a staircase of rim arcs and shadow edges, one notch a rebuild (the teeth in the screenshot behind "The seen area's edge is stepped near walls"). A first attempt cut each leg's capsule to the polygon from the leg's start and registered that; along the walk's sides that gave straight capsule sides, but at a widening shadow the polygon from the start sees ground near the far cap that the end does not, so the record overshot the true edge by up to the rebuild step and kept the teeth. It was replaced by the sweep. The cut leg was then kept as a pending shape for the bright rim to be cut from, recut every frame he moved; that cost two thirds of the record's tick at 50 colonists (6.7), and it held that same overshoot, which never went into the record, so it could go from tinted back to black when the leg ended. It was removed: the bright shape is cut to vision's polygon instead (3.4), and no pending shape holds ground the record will not get.

**The sweep.** A sight polygon that adds ground near its rim (its frontier pieces reach within `kSeenSweepRimBandMm` of it) and has a walk before it is followed by polygons from points on the walk, `kSeenSweepSpacingMm` apart (0.1 m, four points for a straight 0.5 m rebuild), its turns among them. They are queued apart from the shapes, each to build its polygon with vision's walls, and the doors he saw standing open on the way left out, when its turn comes (`SeenArea::setSightBuilder`; `PlayerVisibilitySystem` hands it vision's walls), `kSeenSweepPointsPerTick` (12) a tick whatever else waits, so the points drain while colonists open ground; built late they would add almost nothing, the record holding their ground by then (sight-softening.md 6.6). A point's sight is held in by `apart` x pi / `kSightSides` plus `apart` squared over twice the sight, `apart` being its distance from the nearer of the walk's two polygons (13 mm at 0.25 m). The sight polygons of the walk's polygons point their vertices the same ways as the point's, and the point sees past them by up to that much toward a vertex, which without the inset registered a sliver beside every vertex of the rim and doubled the rings registered in a base's first minute (6.7). Its frontier alone decides whether it adds anything: the covered test's exact fallback reads every ring near a shadow edge, 10 to 20 ms once a run where the record is densest, and what it settles lies within `kSeenCoverToleranceMm` of a ray. What it adds then enters as any sight polygon's does: skirted, cut to pieces, registered under the budget. Each is star-shaped round its own point, so none of that changes, and each holds only ground in sight from its point. A notch is then at most the spacing and the inset deep, about 0.1 m (3 pixels at the game's 133% zoom). A covered polygon, the common case, builds nothing more, and nor does one that adds ground only well inside its rim. A point has no shape until its turn, so it is not pending ground. The sweep fills more than the rim: through a gap a beam of sight from each build fans out, and the beams of builds 0.5 m apart leave wedges of seen ground between them far off, which the sweep's points fill to 0.1 m too. The shadow edges still step with the polygons, now 0.1 m apart where ground is opening and 0.5 m apart elsewhere.

**The skirt: test tight, register loose.** A sight polygon the covered test calls uncovered does not go in as it is. Visibility polygons from many viewpoints are hits snapped to the millimetre whose edges nearly coincide, and an exact union of them fills with slivers and pinholes a millimetre wide, so new shapes keep reading as adding something (6.2, 6.3). So it enters the record grown outward by `kSeenSkirtMm` everywhere but along its rim, the sight polygon round its centre, by `geometry::skirtedSightShape` (`libs/geometry/visibility/SightSkirt.h`), while the covered test keeps the true shape. Every side off the rim (wall faces and shadow edges) moves out along its normal by just under the skirt, the moved sides joined round each convex corner by a chord (two past 90 degrees of turn) and through the corner itself at each reflex one. That curve winds at least once round every point of the true shape and lies within the skirt of it. The true shape grown by a disc of the skirt is star-shaped round the observer, because a point's distance from a star-shaped shape never falls along a ray out from its centre, so the curve's farthest point along each ray bounds a star-shaped ring between the true shape and that disc-grown one; held to the rim, that ring is the result. It is found by the same kind of angular sweep `computeVisibilityPolygon` runs, taking the farthest hit instead of the nearest. A notch narrower than twice the skirt closes up to where it is that wide; slivers and pinholes thinner than the skirt cannot form, and a new shape whose true edge lies near an old one's is inside the record by a margin instead of crossing it by a hair. Its vertices are the true shape's own on the rim, the rim's, and the moved sides' ends and crossings snapped to the millimetre, about 15% more than the true shape's. It is integer but for the direction of each offset, a square root and a division of integers that round alike everywhere (a test pins its output). It is checked with `simpleAround`; when it is not simple, or a moved side passes through the observer, the shape is skipped as a non-simple one is (7 in 9,995 in the fuzz of 6.4). The rim may be any convex ring round the centre; a crossing `starClippedToConvex` made on it is stepped up to a millimetre inside, so a side within 2 mm of a rim side counts as on it. The skirted ring is then cut into what it adds by the frontier of 6.3 (`geometry::nav::sightShapeFrontier`, `libs/geometry/nav/SightFrontier.h`), and the pieces are registered in one patch. Legs in the open, the landing and wall footprints go through the same frontier but are not skirted, so their rim vertices still match a sight polygon's. `SeenArea::queueSightPolygon` carries the sight radius the skirt needs to find the rim, and the build before it, for the sweep.

**Seen walls are seen ground (rule 22).** Sight stops at a wall's near face (its occluders are the edges of the wall's outline, [Vision Architecture](./vision-architecture.md) D1), so no colonist's bright shape (3.4) ever holds a wall's body. What is drawn of a wall he sees has a darkness of its own, by who sees which side of it ([Sight Softening, 7.5](./sight-softening.md#75-composition)), and once the wall is seen its footprint is seen ground, so the unseen fill leaves it. Walls are never seen from inside, so without this every wall is a hole in the record: the cover would fill a wall's body black inside a room the player has seen, and the record's edge runs round every wall, which every covered test near the building reads (0.4 to 0.7 ms a polygon, 6.4). So when a colonist's visibility polygon bounds or crosses a built wall or opening, that structure's footprint joins the record, whole, once. The footprint is the ring nav puts in its mesh for the structure, from `nav::extractWalls`: the wall's trimmed band (split at doors into flanks and the door span), the junction polygons, and the door span tagged with its opening. `VisionSystem`'s structure pass already finds which walls and openings each new polygon touches, for memory; `SightShape` now carries those two lists with the polygon (`segmentsSeen`, `openingsSeen`), so `PlayerVisibilitySystem` reads them when it takes a new polygon and never scans memory. It rebuilds its footprints by structure id when the construction world's version moves, and queues each footprint ring it has not queued before (a wall rebuilt the same is not queued again; a changed one is; nothing is removed), with the mean of its corners as its centre. A footprint is one small ring through the normal queue and covered test, not skirted; its centre is inside the wall, off the record, so the frontier gives it whole. A junction joins with whichever of the walls meeting at it is seen first: nav tags its ring with the construction vertex they meet at, those walls its blocker group, and `extractWalls` also hands back every wall that meets there, so a corner never stays a black square behind a seen wall.

What the skirt costs: seen ground can reach up to `kSeenSkirtMm` past true sight, into a wall's face, round a corner, or across a shadow edge. In the bench base that is 10 to 12 m2 of 26,670 (0.04%), 44 to 48 mm at the most sampled.

**Simple rings.** `computeVisibilityPolygon` is star-shaped about the observer only up to the millimetre snapping of its hits: a shadow edge's far end, snapped, can sit a hair behind its near end's angle. That alone leaves the ring simple, but nothing promises it, and `NavInputPolygon` needs a simple ring. `geometry::simpleAround(ring, centre)` is the exact check: the ring winds once round the centre, and every pair of edges whose angular spans round the centre meet (one pair a vertex on a near star-shaped ring) is tested with `intersectSegments`. A polygon that fails is skipped: it is not queued, so never pending, and the colonist's next polygon 0.5 m on, or the sweep, picks the ground up. The fuzz in 6.2 found 9 in 31,404 base polygons not simple; `starClippedToConvex` in the fuzz of its test found none in 120 cuts.

**The covered test.** `geometry::nav::sightShapeCovered(record, shape, centre, scratch)` (`libs/geometry/nav/SightCover.h`) is one test for every shape: a leg (centre: its start), the landing, and a sight polygon (centre: its build or sweep point). The shape is fanned from its centre into a triangle per side; a triangle's core is the part of it farther than `kSeenCoverToleranceMm` from its side's line, strictly inside its wedge. The shape is covered when the centre is on the record and no edge of the record (a live triangle edge with nothing across it) meets a core. The cores and the centre are one connected piece, so they then lie in the record. The edges come from the mesh's own triangles near the shape, those edges with ground on one side only, through `SeenGroundInFrame::meshEdgesNear`, which turns `PatchableMesh::meshEdgesNear`'s places into millimetres of the shape's frame and keeps the last read, so the test reads the union's edge near the shape and never the rings registered there, and its cost does not grow with them.

The tolerance is for walls. A new polygon's side along a wall and the record's edge along the same wall are both hits snapped to the millimetre from different rays, so they lie within about a millimetre of each other and cross; an exact test would call every such polygon uncovered and register a sliver for each step. What the record can then lack of a covered shape lies within 5 mm of one of its sides' lines, inside that side's triangle, plus the wedges a snapped shadow edge steps back over, which are under a millimetre wide. Nothing deeper is accepted. Shadow edges are the exception the tolerance does not take: they run along rays from the centre, and where the record's edge runs along the same ray (an earlier observer in line with the same corner) the mesh's snapping can put it a millimetre inside. Where the record's edge meets a core only within the tolerance of a ray, the answer is `groundCovers`', exact and costlier: once in 125 polygons at the doorway, never in a base inside seen ground, and in 5% of polygons in a building of many rooms beyond it (6.2); with the skirt, never at the doorway and 0 to 2 times in 3,266 to 77,649 polygons in a base beyond it (6.4). `groundCovers` stays for nav.

**Pending shapes count as seen.** A colonist's open leg in the open, any shape waiting its turn, and the pieces of a shape that adds ground, waiting theirs, sit in a pending list. A sight polygon waits there as the true polygon, not grown: queries answer what was truly seen until it is tested and then cut, the skirt and its frontier happening on the tick that cuts it, after which its pieces (skirted) wait instead of it, up to `kSeenPiecesRegisteredPerTick` (12) registered a tick. The pieces and the record hold all the shape held but for the tolerance strips of 3.3, so taking a shape from the queue takes away nothing shown. Queries and the cover read the record and the pending list together, so the tick a piece is registered on changes nothing the player sees or can click. `covers` asks the record (`groundCovers`) first, then a convex pending shape holding every vertex of the outline, and only then builds a scratch mesh of the record's triangles and the pending shapes near the outline and asks it.

**The interface.** `SeenArea` names no mesh type: it takes shapes (`commitNow` for the landing, `queue`, `queueSightPolygon` with the walk before it, `queueSightAt`, `setOpenLeg`, and `closeLeg`), runs the budget (`update`), answers the queries below for places, and hands the renderer the committed record, the pending shapes, and `epoch()`, which moves with the committed record only (pending shapes change every frame and are drawn on their own). `PlayerVisibilitySystem` holds the legs and walks, gives the queries for world points, and adds `isVisible`, which reads vision, and `drawnVisible`, each colonist's bright shape for the cover (3.4).

**Budget.** Counts, never times, so the result does not depend on the machine. A tick is an update, 0.05 s of play; the measurements in section 6 were taken when it was a frame, 60 a second at any speed, with a third of today's pieces and sweep points in each. A tick tests at most `kSeenRingsPerTick` (16) queued shapes, first in, first out, on the main thread, whatever else waits: a covered one is dropped, and one that adds ground waits, tested, to be cut. Testing and cutting are separate steps: while fewer than `kSeenPiecesRegisteredPerTick` (12) of the shapes' pieces wait, tested shapes are cut to their pieces. Then the tick registers up to twelve waiting pieces, the shapes' first and the sweep's with what is left, and, while fewer than twelve of the sweep's own pieces wait, builds up to `kSeenSweepPointsPerTick` (12) sweep points, at most `kSeenSweepPointsMost` (240) of them waiting. Covered tests going on while pieces wait keep a queue of covered legs from stalling behind one piece, and the pieces a tick drain a forest's legs and polygon-path shapes (sight-softening.md 6.6). A covered test costs about 10 to 15 us, so 16 are about 0.25 ms; vision makes about 3 polygons a tick with 50 colonists indoors. When it made 10 a frame at 10x, 4 tests a frame let the queue grow without end (204,749 pending after 10 minutes, 6.6). A shape that adds ground pays the skirt (0.1 to 0.6 ms) and its frontier (0.04 ms mean) on the tick that cuts it, and each piece one patch. A patch's cost grows with the rings registered where it lands, not with the piece: 0.3 to 0.7 ms mean in the bench base, up to about 6 ms in its densest spot (6.7) and under 3 ms since its setup reads ring edges near it (6.10), so pieces, rather than shapes, are the unit: a shape of sixteen pieces registers twelve, then four, and no shape is cut while twelve wait. Registrations come in the first minute a building is seen and a few a minute after, so the cap holds the queue back only briefly; in forest the legs and the polygon path register at most builds, and the budget drains them (sight-softening.md 6.6). If a worker is ever wanted, the pending rule above already makes it invisible.

**The landing.** One inscribed polygon of `kLandingSightMeters` round the drop is committed before the crew exists, from the same constant nav's landing limit uses. Inscribed in the circle that nav's limit circumscribes, it lies inside the meshed area.

**It only grows.** Nothing is ever removed (rule 16). A colonist's death ends his leg and commits it.

**Queries**, all from the main thread:

| Query | Answers |
|---|---|
| `isSeen(point)` | The point is in the record or a pending shape |
| `isVisible(point)` | The point is in a player colonist's sight now, by vision's own test (his radius, the polygon, and the forest shape round where he stands) |
| `covers(outline)` | The whole outline is seen |
| `lastSeenToward(from, to)` | The seen point on the segment nearest `to`; `to` itself when it is seen; none when nothing on it is. The segment is cut where it meets the record's edge (`meshEdgesNear`) and the pending shapes' sides, the last piece whose middle is seen ends the answer, and its end is stepped back a millimetre at a time until it rounds onto seen ground |
| `epoch()` | Changes when the record does |

**On the globe** there is one seen record for the whole planet, `vision::globe::SeenArea`, held as places, and a sight line is straight on the ground. Nothing is special at a pole. [World coordinates](./world-coordinates.md) section 6.

### 3.4 Drawing the cover

Three flat fills: black on unseen ground, a dark tint on seen ground out of sight, nothing on visible ground, their edges faded as [Sight Softening](./sight-softening.md) 7 draws them. The cover is geometry the GPU fills. Nothing is rendered to a texture and nothing is blurred.

Sight shapes overlap and move every frame, so "seen but not visible" is not a shape worth computing. Two masked fills over the view do it (salal's `docs/masks.md`), each a set of hard layers with one layer of partial coverage on top, as sight-softening.md 7.5 composes them:

1. **The tint.** A fill of black at `kSeenDimAlpha` whose mask is one partial layer: the view at 1, then a group a player colonist in view, darkened in, holding his bright shape at 0 and over it his feather and drawn shadows, each lightened in and clipped to his bright shape. Light is the greatest any colonist gives a point, so one colonist's shadow never darkens ground another lights. It darkens everything out of sight, unseen ground included.
2. **The unseen fill.** A fill of `kUnseenColor`, opaque, drawn over the tint, whose hard layers are the view minus the record's meshes and the pending shapes, and whose partial layer on top is the seen area's feather, so the black fades a feather into seen ground and never over unseen ground.

The order matters: the tint first, the opaque fill over it. The unseen fill hides the tint beneath it, and hides any part of a bright shape that reaches past seen ground (with walls in sight, ahead of him, 3.1), so what shows bright is always seen. Layers are CSS's: first on top, each composited with what is under it, `Subtract` being the layer where it falls outside those below. Rect and polygon layers are in screen space, as any batched draw is; mesh layers and mesh elements are in world space under the camera.

The bright shape is drawn where the picture has the colonist (`worldview::DrawnMovers::shown`, the same place he is drawn at), handed to `drawnVisible` since `sim` can't read it, and not where the simulation has him, outdoors and with walls in sight alike, so its rim moves smoothly over seen ground; outdoors the record catches up underneath through the pending leg. With walls in sight the ground it reaches ahead of him past the sight circle round vision's last build, up to the rebuild step, is not seen until the next build, so in ground nobody has seen the lit area's far edge ahead of him steps with vision's builds, 0.5 m at a time, while over seen ground it moves with him. A shadow's side near its corner also steps with the rebuilds, softened by its band and fin (sight-softening.md 3.1).

**A picture behind the simulation shows nothing unseen.** The picture may be up to 50 ms of real time behind ([Simulation Threading](./simulation-threading.md)), so he may be drawn a little back along his walk. What is seen, the unseen fill, and vision's polygon all come from where he truly is. In the open the bright shape is then placed where he was, which his leg holds. With walls in sight it is his newest polygon, cut to the disc and the eased shape round where he is drawn: a cut only takes away, so past a corner or through a door it lights nothing his last look didn't see. A door that opens lights the ground through it once he has looked, which can be up to 50 ms before the picture shows it open, and that ground is seen; one that shuts takes the light away at his next look. In a crowd at a door that look waits its turn (vision-architecture.md D3), wherever he is drawn. Whatever a shape reaches past seen ground, the unseen fill is opaque and drawn over it.

A creature is hidden the same way: it shows only while both where it is drawn and where it stands are in sight ([3.6](#36-things)). By its drawn place alone, a deer that stepped behind a wall would show until the picture caught up, and a door opening on where it had just been would show it where no colonist ever saw it. It can go up to 50 ms before the picture has it out of sight, and come as late.

**Where in the frame.** In `GameScene::render`, after `EntityRenderer::render` and before the drawing preview. Terrain, construction, flora, groundcover, and every ECS thing are covered in one place, with no change to any world shader. The debug overlays, the selection indicator, the move marker, the placement ghost, and the UI draw after it and are never covered.

**Home.** `worldview::VisibilityCoverRenderer` (`libs/world-view/world/rendering/`), with `kSeenDimAlpha` and `kUnseenColor` beside it, which reads the record and the sight shapes from `sim`. salal's instanced meshes have 16-bit indices, so the record is uploaded as as many meshes as it needs, each at most 65,535 vertices, one mesh layer apiece, again whenever `epoch()` moves; replaced meshes are let go three frames later, so the GPU is done with them. The record is one mesh for the whole planet and is never cut by chunk; each uploaded mesh carries the frame it was made in and is drawn as that ground stands. A colonist's bright shape is `PlayerVisibilitySystem::drawnVisible`, with each side marked rim or not; the cover asks for it only for colonists whose sight's box meets the view. A colonist whose sight is too small to hold a leg (`kSeenLeastRadiusMm`) draws none, since nothing records it, and so does one with walls in sight whose polygon a jump dropped, for the few frames before vision builds his next. The cover flushes what is pending, then draws its fills at keys 30 and 31: the lowest key drawn after it in the same flush is the terrain polygon overlay's 40, then the rooms (56), vision (62), and nav (66) overlays, the selection indicator and move marker (100), the drawing preview (898 and up), and the placement ghost (1000). Both fills run 4 pixels past the view.

**The pieces.** Each colonist's feather (a rectangle off each rim side and a fan at each reflex corner between two) and drawn shadows (`worldview::DrawnShadows`: a triangle and two fins per soft body, a band and a fin per shadow edge of his last build, the band's apex eased along a face at a corner switch) are triangles with a value at each corner (`worldview::ValueTriangle`, `CoverPieces.h`), the feather's in millimetres of the frame his shape is drawn in and the shadows' in the frame at his last build's eye (the bands carried into the feather's frame to go up with it), uploaded as meshes whose vertices carry their values; each mesh is one element of his group. His soft bodies are kept in four rings by distance, each built whole and uploaded as one mesh set once he has walked `softShadowRebuildPercent` of its nearest distance since it was last built, and when he stops, under one budget of pieces a frame over every colonist in view, the most turned first with each frame of waiting counted as `kDueTurnAFrame` (0.01) of turn, and drawn as built between (sight-softening.md 3.3, 7.3); his feather, built about where he stands, and his bands are uploaded together on the frames either changes, so a colonist standing still builds and uploads nothing. The seen area's feather is `worldview::SeenFeather`: the record's edge (`SeenArea::appendEdges`) feathered in cells of 32 m, a cell rebuilt when a box from `SeenArea::takeChangedBoxes`, grown by the feather, meets it; and near the pending shapes in view, clustered where their feathers can touch, the record's edge and their sides cut against each other in integers (`worldview::cutSeenBoundary`, the record read through `SeenArea::inRecord`), each cluster's cut kept until its shapes or the record round it change. A cell that a pending shape grown by the feather reaches is masked to outside those shapes, where the cut's pieces draw instead. `/api/state?what=cover` reports what a frame did (docs/testing/README.md).

**Consequences taken on purpose.** A tall thing that stands on seen ground and reaches over unseen ground is cut at the edge.

**Nothing is drawn only to be covered.** Everything outside the record and its pending shapes is under the opaque fill, so the world culls to them where it culls to the view. `worldview::coverDrawBound` builds the frame's bound, an `assets::DrawBound`: boxes in metres from `PlayerVisibilitySystem::appendSeenBoxes`, which are the record's seen boxes in view and the box of each pending shape. A colonist's bright shape needs no box of its own: the unseen fill leaves only the record and the pending shapes showing, so any of it past them is under the fill already. Each box is grown by `kDrawBoundMarginPixels` (2 pixels), past a pixel the record's edge crosses and any anti-aliased fringe. With reveal on, or no player visibility, the bound is one box holding everything, and every cull below comes out as it did before.

- **Terrain** does not read the bound. The ground is drawn by whole chunks, and only those that `groundThatCanShow` says can show something (3.9) are drawn and have their pictures uploaded; a chunk partly under the fill is drawn whole.
- **Baked short flora** per 64 m sub-chunk, **groundcover** per chunk, and the **depth-sorted uprights** (statics per chunk, then the ECS things) are culled against the bound grown by the reach of a template (`AssetRegistry::maxReachMeters`), as they are culled against the view.
- **Construction** is not culled: a foundation, wall, or opening can only be placed on seen ground, so there is nothing under the black to skip.

The seen boxes are a cache over the record, never the truth (rule 10): `SeenGround` keeps one box per cell of `kCellMillimeters` (64 m a side along the planet's own axes), the box of every piece registered there cut to the cell. It grows as pieces register and never shrinks, so it is conservative: it can hold ground that is not seen, never the other way. A query reads the cells it meets, or every cell when that is fewer, and the pending shapes' boxes, so it costs a handful of comparisons a frame.

The upright stream draws a small thing (8 pixels or less on screen) in no fixed order against other small things (`RunPlanner`), so which of two overlapping small things is on top can change with what else is in the stream. Culling the hidden ones can therefore swap a few of those pixels on seen ground at far zooms: 12 pixels at zoom 0.5 and 571 at 0.25, of 5.3 million, in the check of 6.9. The same happens today whenever the view moves.

### 3.5 What salal gained

`RectArgs::mask`, a span of `MaskLayer`: each layer a `MaskImage` (a rect, a polygon filled by the nonzero rule, or an uploaded mesh under a camera) and a `MaskComposite` (`Add`, `Subtract`). Names, layer order, and operator meanings are CSS's `mask` and `mask-composite`; the stencil buffer underneath is named nowhere in the public API. Layers are read during the call; a mesh layer's mesh must live until the frame's flush, and releasing one mid-frame waits for it. Equal consecutive masks share one build. A layer of partial coverage is a `MaskImage::svgMask` of `MaskElement`s, read by its luminance, which sight-softening.md 7.6 uses for the soft edges; an element may carry its own rect, polygon or mesh mask. Not built: a content layer inside one, `Intersect`, `Exclude`, a circle image, `mask-mode` (an `svgMask` layer always reads luminance), a mask on other draws, and the ui's version. Lighting ("Lighting: light emitters occluded like visibility" on Specboard) will want the same facility.

### 3.6 Things

**Shown only while visible.** A thing that moves by itself: an entity with `AgentRadius` and without the `Colonist` tag. It shows only while `isVisible` holds both where it is drawn and where it stands (`ecs::moverShows`, `libs/sim/ecs/MoverSight.h`), which are one place while the picture shows the newest update. The renderer, selection, the order tools, the panel, and the hunt badges all ask that one rule. A hunted animal's badge is over it as drawn, and once out of sight holds over where it truly stood when last in sight. Player colonists always draw; each stands in his own sight. No such thing exists today, so only a test exercises the filter until the first animal lands.

**Persist once seen.** Everything else: placed flora and rocks, things on the ground, piles, stations, storage, blueprints, foundations, walls, and openings. On seen ground they draw under the tint and can be selected. On unseen ground they are under the black and cannot.

**Last seen, not live (rule 13).** The rule is that a seen thing out of sight shows as it was when last seen, as colonist memory does. Doors have such a record, below. Everything else shows live state, because nothing else changes unwatched today except a harvested bush coming back into fruit. The general record is its own task (WOR-860, "Seen things show as last seen, not live"), built when more can change while nobody looks (animals that eat, another colony that builds, growth). It will need per-area frozen copies that the baked-flora and groundcover renderers cannot give per thing today.

**Doors as last seen.** `PlayerVisibilitySystem::isDoorSeenOpen` is a door as the last look of a player colonist that saw it did: its true state while one sees it, but for the frames until he looks again, and what it was then once none does. One never seen reads shut, and one taken out is forgotten. A colonist sees a door when it is among the openings of his last look (`SightShape::openingsSeen`), the test by which he learns of it and by which its wall is lit. A shut door that stops sight is among them by its near face, so it is followed shut as well as open. Points in front of the doorway would miss a door he sees only one side of. Doors move, then vision looks, then this reads both, in one tick, but for the looks a crowd takes over the frames of a pass (vision-architecture.md D3): a door that shuts behind somebody is recorded shut if his last look held it, and stays open in the record if it didn't. The look can be up to one vision pass or one rebuild step (0.5 m) old. A door that stops sight shut is read from the look itself (`SightShape::openDoors`, `shutDoors`), once a look, since by the time it moves the door he saw it through may have shut. One that sight passes either way asks for no new look, so it is read as it stands whenever `DoorSystem::stateVersion()` moves. Doors are read only for a colonist whose look is new, and for all of them when that version moves, so its cost follows what colonists see and not how many doors there are. With player visibility off or absent, a door shows as it is (`showsDoorOpen`).

The cover lights a doorway by the same state. One that shows open is lit as a window is: up to its head, by whichever side of the wall a colonist lights ([Sight Softening, 7.5](./sight-softening.md#75-composition)). One that shows shut is as dark as the side of the wall it is in. `StandingRun` keeps each door by its id and not its state, so a door that opens or shuts takes no wall apart again: `StandingWalls::append` is handed the doors that show open, and the pieces are made again only when `doorsSeenRevision()` has moved and a door in a wall a colonist in view sees shows otherwise than it was drawn.

### 3.7 Input

| Action | Rule | Where |
|---|---|---|
| Place a thing | Valid only where the nav check passes and the footprint is seen (`covers`, the def's collision shape, or the point when it has none) | `PlacementSystem::placeable`, run on mouse move and again on click |
| Draw a foundation, wall, or opening | Every point and the whole shape seen; the refusal toast says the area is unexplored | `DrawingSystem`: `pointOnBuildableGround` (seen ground a wall or foundation may be built on, a ford excluded), `wallGroundRefusal`, `FoundationTarget::groundRefusal`, the opening move and click. |
| Move order, seen goal | The clicked point when he has a way there. Else (a closed room, a far bank, water, a placed obstacle) the point nearest it in a straight line that he can walk to and stand at, for an obstacle on its side of every wall if he can. Only seen points count | `GameScene` right-click, through `moveOrderGoal` and `NavigationSystem::moveOrderPoint` |
| Move order, unseen goal | The goal becomes the last point toward the click that is seen and that he has ground to, back along the line from `lastSeenToward(colonist, click)`: the seen edge, or the near bank of water that cuts him off from it. It is then ordered as any seen goal; the move marker shows at the goal ordered. Within a metre of him there is nowhere to go, and he stops where he is | `GameScene` right-click, through `moveOrderGoal` |
| Move order he can't walk to its end | He walks as near the click as he can and stops, with no message (Kevin, 2026-12-26). What he can walk to is his own: the walls and doors he knows of, the locks, his width. When he loses his way there (a door locked, a wall he comes to see), he is sent to the nearest point from where he is by then. The order ends where he stops: a way that opens later doesn't set him walking again | `GameScene`: `MoveOrder` |
| Select | Colonists always. Another mover only while visible. Both are clicked where they are drawn. Anything else only where its position is seen | `SelectionSystem::gatherCandidates` |

Ground on the mesh but not seen (the 16 m past sight, a room nobody has looked into) is unseen for every row. A wall chain is seen when its points and a thin strip along each segment are; an opening when the span it would cover is. A foundation, wall, or opening is selected where the click is seen. With reveal on none of these rules apply, and the dev verbs never apply them.

The move order to the seen edge is one order to one point. The colonist stops there, his sight opens the ground beyond, and the player orders again. Carrying on toward the click as ground opens is route planning past meshed ground, "Nav: build a path toward a goal whose ground is not meshed yet" on Specboard, and not part of this. This settles "A move order onto unseen ground does nothing and tells the player nothing".

### 3.8 The landing crew's memory

At landing every colonist of the crew is given what vision would have given him had he looked over the whole landing area: the placed things, ECS things, and shore points within `kLandingSightMeters` of the drop, through the same passes `VisionSystem` runs each tick, run once with that centre and radius. Without it the player sees a berry bush 100 m off, tinted and selectable, that no colonist will walk to unprompted.

The same rules apply as for sight: a thing with no capability is not remembered, and the 10,000-entry cap holds. On the quickstart landing a crew member knows 6,984 things right after it, 70% of the cap, with nothing evicted. Once his walking fills the rest, the least recently seen entries go first, as for any memory. A colonist who joins later was not in the crash and starts with his own sight, as the memory design says.

### 3.9 Camera and minimap

The camera is not clamped (rule 14). It makes, places, and draws a chunk only while something in it can show or soon will (`worldview::groundThatCanShow`, handed to `GroundPictures::look`): while seen ground lies within reach of the box round the chunk's ground. The reach is what the uprights cull with (`entityCullMarginMeters` of `AssetRegistry::maxReachMeters`), the draw margin, and 60 m of lead (`kSeenLeadMeters`), so a chunk with no seen ground of its own is there when its crowns overhang seen ground next door, and is drawn before a colonist walks up to it. A chunk's picture is drawn from its neighbours' ground too, so the camera also holds the ground of those round one that can show. Panning over unseen ground past that makes nothing, and puts no herds down. The record is asked by its boxes (`SeenGround::anySeenBox`), and a chunk's answer is kept until the record's epoch or the reach changes, since a long trail takes a millisecond to look through; what is pending moves without a new epoch, so it is asked each frame (`SeenArea::anyPendingBox`). Ground that becomes seen, or all of it when reveal goes on, is taken in that frame. With reveal on, or no player visibility, every chunk near the view is taken. The loading scene has no seen record yet and asks by the circle the landing will reveal. What waits for the view (`chunksAwaitingView`) counts only chunks that can show. Every mover's anchor still loads the chunks it needs, whatever the camera does (nav-mesh-variable-resolution.md 4.4), and an anchor loads at least 128 m round a colonist, past his 30 m sight, so ground can only become seen in a chunk that is already loaded: when sight reaches it under the camera it draws that frame, with no pop-in of its own. The terrain polygon debug overlay (G) draws only loaded chunks, so over unseen ground the camera alone looks at it shows nothing; the biome readout still reads the planet. The region minimap is unchanged (rule 20). The record can give the Minimap epic its outlines when that epic wants them; no outline walk is built here.

### 3.10 Dev tools and tests

- `/api/dev/reveal?on=1|0`, on the pattern of `freebuild`: with reveal on the cover is not drawn, the mover filter passes everything, and the input rules of 3.7 are off. The record keeps growing underneath, so turning reveal off shows the true state.
- `/api/state?what=visibility`: the reveal flag, the seen area in square metres, rings registered, shapes pending and dropped, and the epoch. salal's state views take no parameters, so the point query is `/api/dev/visibility?x=&y=`: the same totals, and whether that point is seen and whether it is visible.
- Dev verbs that take a position (`spawn`, `colonist`, `teleport`) ignore player visibility, as they ignore the player.
- `scripts/perf` turns reveal on before a capture, so existing views (two of them 12 km and 106 km from any colonist) and their numbers stay comparable, and off again after it; a build without the verb answers 404 and draws no cover, the same frame. `perf.mjs capture --no-reveal` keeps the cover, for the capture near the landing that measures it.
- Scenarios 09, 11, and 13 gain a reveal step where they look away from colonists. A new scenario, `14-player-visibility.md`, covers the feature itself: land and see bright ground round the crew and tinted ground out to 150 m, black beyond; fail to place on black ground; order a move into the black and watch the colonist stop at the edge and the ground open; select a tree on tinted ground.
- The dev overlay that prints the biome under the camera still does so over unseen ground. It is a dev overlay and stays.

### 3.11 Saving

There is no game save to put the record in. When one exists the record saves as its registered rings in order, and loading replays them; pending shapes are committed before a save. That work goes with the save, not with this epic.

## 4. Tunables

| Name | Start | What it must cover |
|---|---|---|
| `kSightSides` | 64 | Sides of a sight polygon (`geometry::kSightSides`, built). At 30 m a 64-gon's flat sits 36 mm inside the circle. More sides add vertices to the seen edge and to every indoor polygon |
| `kSightRebuildStepMm` | 0.5 m | How far an observer moves from his polygon's build before vision rebuilds it, and how far past sight the polygon is built (`VisionSystem`, built). One constant for both, so a leg's polygon holds sight along the whole stretch it cuts |
| `kSeenSweepSpacingMm` | 100 mm | The spacing of the sweep's points (3.3): with the inset, how deep a step in the seen edge past a shadow can be. Smaller means more polygons built for each polygon that adds ground near its rim |
| `kSeenSweepRimBandMm` | 600 mm | How near its rim a sight polygon must add ground to be swept: a rebuild step, the skirt and a margin |
| `kSeenCoverToleranceMm` | 5 mm | How far the record's edge may reach into a shape that is still called covered (`geometry::nav`, built). Above the millimetre two snapped hits on one wall face differ by; the record can lack strips this wide along a covered shape's sides |
| `kSeenSkirtMm` | 50 mm | How far a shape with walls in sight is grown, off its rim, before it enters the record (`geometry::kSeenSkirtMm`, built). Slivers and pinholes thinner than it cannot form; seen ground can reach this far past true sight. 25 and 100 mm measured the same on rings and cost (6.4) |
| `kSeenSlackMm` | 50 mm | How far a path may wobble from a leg's straight line, or turn back from its farthest reach, before the leg ends. Smaller means more rings; larger shrinks the drawn disc (by this times 1 plus the square root of 2) |
| `kSeenLeastRadiusMm` | 1 m | The least leg radius; a colonist whose sight gives a smaller one holds no leg. A sight polygon under about half a metre can be concave |
| `kSeenJumpMeters` | 2 m | A step longer than this in one update ends the leg without bridging it. Far above an update's travel, 0.1 m at a walk, and far below any teleport |
| `kSeenRingsPerTick` | 16 | Shapes tested a tick, whatever else waits. 50 colonists indoors make about 3 polygons a tick. 16 covered tests at about 15 us are about 0.25 ms |
| `kSeenPiecesRegisteredPerTick` | 12 | Pieces registered a tick, shapes cut while fewer than this wait: each is one patch, up to about 6 ms where the bench base's record is densest (6.7), and twelve a tick drain a forest's legs and polygon-path shapes (sight-softening.md 6.6) |
| `kSeenSweepPointsPerTick` | 12 | Sweep points built a tick, whatever shapes wait, while fewer than twelve of the sweep's pieces wait (sight-softening.md 6.6) |
| `kSeenSweepPointsMost` | 240 | The most sweep points that wait, a second of play's budget; past it each walk's run of points is thinned to its ends and every other point between, and when no run has a point left to thin the oldest run goes (sight-softening.md 6.6) |
| `kSoftLegMostVertices` | 256 | The most vertices a leg's ring holds before the leg ends (sight-softening.md 6.2) |
| `kSeenDimAlpha` | 0.5 | How dark seen ground is (`CoverPieces.h`) |
| `kUnseenColor` | black | The colour of unseen ground |
| `kLandingSightMeters` | 150 m | Shared with nav; one constant for both |

The sight tunables, which set what is opaque and what is soft, forest depth, the feather, the drawn shadows, and how often they are built, are [Sight Softening](./sight-softening.md) 9's: `vision::SightTunables` (`libs/sim/vision/SightTunables.h`), each clamped to its range and a slider on the Dev Tools tab, read at `/api/state?what=sightTunables` and set with `/api/dev/sight`. Its fixed constants (the drawing's tolerances, the budget of drawn pieces a frame, the rings of soft bodies, when a colonist counts as stopped) are listed beside them.

## 5. Prior art

Researched 2026-11-13. Every shipped example found stores the explored record as a raster. That was weighed and set aside (rule 10): this game's data is vector throughout, and the nav mesh already keeps an exact union of the same kind of shape.

| Source | What it does | Record | Out of sight | Link |
|---|---|---|---|---|
| Factorio | Radar and players chart chunks; the chart is black where uncharted | Per chunk (32 by 32 tiles), per force | Last known state, refreshed when covered again | [Radar](https://wiki.factorio.com/Radar), [Map structure](https://wiki.factorio.com/Map_structure) |
| League of Legends | CPU grid upscaled and blurred, applied to the scene | 128 by 128 grid for the map, upscaled 4x | Not stated | [Riot engineering post](https://www.riotgames.com/en/news/story-fog-and-war) |
| UE4 tutorial (2015) | Texture mask with line traces at walls, three levels (0, 100, 255) | 0.5 m texels plus an ever-seen array | Mask only | [Forum tutorial](https://forums.unrealengine.com/t/tutorial-fog-of-war/18222) |
| 0 A.D. (2011 prototype) | One texel per tile, box blur, multiplied over terrain | Tile raster | Not stated | [Forum thread](https://wildfiregames.com/forum/topic/14325-fog-rendering) |
| Red Blob Games | Exact visibility polygon per viewer, per frame; no explored memory | Polygon, not kept | n/a | [2D visibility](https://www.redblobgames.com/articles/visibility/) |
| Dota 2 | Trees are hard sight blockers, not attenuators | Not stated | n/a | [Liquipedia](https://liquipedia.net/dota2/Fog_of_war) |

What carried over: Factorio's last-known-state model is the precedent for rule 13; the UE4 write-up's warning that a coarse mask leaks across thin walls is one more reason sight is clipped exactly before anything is recorded; visibility polygons per viewer are what vision already builds. Nothing was found on camera rules for very large maps or on orders into unexplored ground, so rules 14 and 15 were decided on this game's own terms.

## 6. Performance plan

Measured, not assumed, and under the machine-load rule in [testing](../testing/README.md).

What could move: every view, since the cover adds stencil draws and two fills to the frame; and the sim tick, by the record's upkeep. With reveal on nothing is drawn, so existing captures should come out even with `main`.

To measure:

- **The record (step 1, benches).** Covered-test time against the number of rings over a spot; rings registered and bytes per kilometre walked, straight and wandering; patch time for a leg that extends the union in a seen area several kilometres across; `locate` there; nav upkeep per patch, or the saving from turning it off; indoor polygons from viewpoints 0.5 m apart at a doorway (the nearly parallel edges `PatchableMesh.h` warns of), with `validate()` clean and the result equal to a fresh build; whether `computeVisibilityPolygon`, which builds its circle with float trigonometry, gives the same ring on MSVC, Clang, and GCC.
- **The cover (step 4, capture).** GPU time of the pass near the landing at each zoom with reveal off, with the crew, 10, and 50 colonists; the upload when the record changes.
- **The tick (step 3).** `PlayerVisibilitySystem` main-thread time with 1, 10, 50 colonists walking, at 1x and 10x.

### 6.1 Measured: the seen record (step 1)

"Step 1: Prove a second PatchableMesh works as the seen record (benches, go/no-go)" on Specboard. Benches were `libs/geometry/nav/SeenRecord.bench.cpp` (`geometry-benchmarks --benchmark_filter=BM_Seen`, gone since with the flat record), one RelWithDebInfo run each, headless, on the dev machine. Machine load: `busy` before the final run (CPU 6%, GPU 37% from another session, no builders) and `mostly-idle` after (CPU 5%, GPU 28%). Two earlier full runs, `busy` before and after (CPU 3 to 8%, GPU 36 to 38%), gave the same figures within 15%. These are single-threaded CPU benches and the busy verdicts came from the GPU, but by the rule in [testing](../testing/README.md) none of this is a baseline.

Shapes as 3.3 has them: a sight polygon is a 64-gon inscribed in its circle, and a leg is the hull of the 64-gons of radius 29.95 m at its two ends (66 vertices). Each shape is tested with `groundCovers` and patched in only when it is not covered. K is the number of registered rings whose boxes meet the shape's box. Patch times are `applyPatch` alone, with no width refresh, except where stated.

**Exploration**, legs walked eastward, each turning up to 30 degrees from the last, so almost every leg reaches new ground and every one registers:

| Legs | Walk | Rings | Registry | Triangles | Patch ms (mean / p99 / max) | `groundCovers` us (mean) | Live triangles / vertices | `locate` ns (mean / p99) |
|---|---|---|---|---|---|---|---|---|
| 20 m | 10 km | 500 | 246 KB/km | 37 KB/km | 0.19 / 0.25 / 0.94 | 24 | 2,203 / 2,205 | 123 / 262 |
| 50 m | 10 km | 200 | 98 KB/km | 15 KB/km | 0.17 / 0.23 / 0.92 | 14 | 910 / 912 | 109 / 156 |
| 100 m | 10 km | 100 | 49 KB/km | 8 KB/km | 0.18 / 0.23 / 0.87 | 9 | 491 / 493 | 98 / 138 |
| 200 m | 10 km | 50 | 25 KB/km | 5 KB/km | 0.17 / 0.69 / 0.69 | 8 | 282 / 284 | 96 / 131 |
| 20 m | 50 km | 2,500 | 246 KB/km | 37 KB/km | 0.19 / 0.26 / 0.75 | 18 | 11,021 / 11,023 | 121 / 206 |
| 50 m | 50 km | 1,000 | 98 KB/km | 15 KB/km | 0.18 / 0.24 / 0.78 | 12 | 4,383 / 4,385 | 108 / 162 |
| 100 m | 50 km | 500 | 49 KB/km | 7 KB/km | 0.19 / 0.25 / 0.84 | 10 | 2,203 / 2,205 | 101 / 144 |
| 200 m | 50 km | 250 | 25 KB/km | 4 KB/km | 0.18 / 0.26 / 0.66 | 9 | 1,146 / 1,148 | 99 / 131 |

The registry is about 4.9 KB a ring (outline, its 3x sample, edge ids, and the edge index) and is 6 to 7 times the triangles. Grids, hash tables, and interned lists are left out of both columns. Patch time does not grow with the walk's length. Every run validated clean, with one pass a patch and no unread covers.

**Covered test against K.** K legs of 500 m run out from one hub, all registered, all overlapping there; 1,000 short legs within 5 m of the hub are then tested, every one covered (K = 4: 852 covered).

| K | `groundCovers` us (mean / p99) | Boundary-edge test us (mean / p99) |
|---|---|---|
| 1 | 2.6 / 18 (none covered) | 0.8 / 4.9 |
| 4 | 74 / 96 | 12 / 56 |
| 16 | 515 / 616 | 9.8 / 12 |
| 64 | 1,159 / 1,794 | 12 / 21 |
| 256 | 5,021 / 7,360 | 15 / 25 |

`groundCovers` costs 18 to 32 us for every ring over the spot, because it runs each of the outline's 66 edges against every nearby ring's 66. That is the weak spot 3.3 named, and it is real. The boundary-edge test (below) does not grow with K.

**Wandering inside seen ground.** A region about 300 m across seen by a sweep (13 rings), then 5,000 legs of 2 to 15 m at random headings inside it. 4,966 were covered and 34 registered (13, 26, 32, 39, 47 rings after each 1,000 legs). `groundCovers` was 71 us mean, 247 us p99, rising with K: 40 us at K 2 to 3, 59 us at 4 to 7, 107 us at 8 to 15, 167 us at 16 to 25. Registered legs patched in 0.26 ms mean.

**A camp.** The landing polygon, then walkers at 2 m/s wandering legs of 2 to 15 m, turned back at 150 m from the drop, for one simulated hour:

| Walkers | Legs | Registered | Per walker-hour | By minute 10 / 30 / 60 | K (mean / max) | `groundCovers` us (mean / p99 / max) | Boundary-edge test us (mean / p99 / max) | Patch ms (mean / p99) | Registry |
|---|---|---|---|---|---|---|---|---|---|
| 10 | 8,843 | 273 | 27.3 | 27 / 150 / 273 | 27 / 80 | 215 / 706 / 1,033 | 21 / 313 / 839 | 0.41 / 0.79 | 1.3 MB |
| 50 | 44,085 | 562 | 11.2 | 226 / 434 / 562 | 54 / 159 | 403 / 1,145 / 1,779 | 20 / 65 / 1,591 | 0.63 / 1.43 | 2.7 MB |

Registration slows as the ring 150 to 180 m out fills in (50 walkers: 226 in the first 10 minutes, 42 in the last), but K keeps climbing, because every sliver that extended the edge stays in the registry and overlaps the next.

**Re-walks.** A 100 m leg at 17.3 degrees, 37 km from the origin, walked again 40 times offset alternately left and right by 1 to 40 mm (and by 1 to 40 cm), each re-walk's far end 3 mm further over: all 41 registered, patch 1.24 / 2.70 ms (mean / max) at millimetres and 1.80 / 4.22 ms at centimetres, validate clean, no unread covers. The millimetre case takes a second pass on 61% of patches.

**Indoors: a doorway.** `computeVisibilityPolygon` at 30 m from viewpoints 0.5 m apart, walking past a 1 m doorway in a 0.2 m wall, along one jamb's face, and through it straight and on a diagonal (125 viewpoints):

| | Mean | p99 | Max |
|---|---|---|---|
| Polygon vertices | 440 | | 638 |
| `computeVisibilityPolygon` us | 348 | 570 | 590 |
| `groundCovers` us | 12,030 | 65,439 | 73,549 |
| Patch ms | 43.0 | 84.9 | 89.5 |

95 polygons registered and 30 were covered; K reached 94. The mesh validated clean with no unread covers, and the unit test `PatchableMesh.DoorwayVisibilityPolygonsMatchFreshBuild` (51 of these viewpoints) equals a fresh build. Every polygon in the test was a simple ring. `computeVisibilityPolygon` does not promise that: its vertices are hits snapped to the millimetre and walked in angular order, so a snapped hit can in principle fall behind its neighbour's angle, and `NavInputPolygon` requires a simple ring. The indoor numbers come from the polygon's size: its sight circle is a 720-gon, so a mostly unoccluded view has hundreds of vertices, and patch and covered test both scale with vertices times K.

**Whether the toolchains agree.** `Visibility.DoorwaySceneIsTheSameOnEveryToolchain` pins two doorway scenes (at the origin and 41 km out) by vertex count and a hash of the vertices, as MSVC produces them. CI runs it on clang. From the code: the only float steps are `std::cos` and `std::sin` for the 720 circle directions, then `std::llround`; `sqrt` and division round the same everywhere. A last-bit difference in `cos` or `sin` moves a vertex only if the scaled value lies within about 1e-11 mm of a half, so the rings are expected to agree, but nothing guarantees it. A compile-time table, as `LimitPolygon.h` uses, would.

**Nav upkeep.** The 10 km walk in 20 m legs, 500 patches of 0.18 ms mean. Per patch, the component labels' update is 1.9 us mean (2.9 p99) and door tags with no doors 0.9 us (1.2 p99): 1.5% of the patch together. Widths never refreshed hold 19,860 triangle ids after 10 km, 79 KB, growing without bound at about 8 KB/km; one refresh then catches up in 2.2 ms. `refreshWidths` after every patch costs 0.021 ms mean (0.033 p99), 12% of the patch.

**Walking the union's edge.** One pass over the triangle slots collecting every edge with nothing across it: 1 us at 282 live triangles, 8 us at 2,203, 17 us at 4,383, 83 us at 11,021, about 7.5 ns a live triangle.

**A covered test that reads the edge, not the rings.** Prototyped in the bench with the public API only: the outline is covered when every vertex `locate`s on the mesh and no boundary edge meets its closed area; a boundary edge that comes near answers "unsure" and falls back to `groundCovers`. The boundary edges sit in a grid of 16 m cells, updated from each patch's report (3.7 to 39 us mean per patch). Over 64,000 shapes it never disagreed with `groundCovers`. Its time, fallback included, is in the tables above: 3 to 4 us while exploring, 13 us wandering, 20 us at the 50-walker camp. Where shapes share an edge with the union's boundary it always falls back; the doorway's covered polygons share wall faces, so indoors it saved nothing.

**Verdict: go, with conditions.** A second `PatchableMesh` is a sound basis for the record. It stayed exact through every run (validate clean, no unread covers, the doorway equal to a fresh build), patches of a leg cost 0.2 to 0.6 ms mean whatever the walk's length, `locate` stays near 100 ns, and memory is about 5 KB a registered ring. Use a wrapper, not an upkeep-off option on `PatchableMesh`: labels and door tags are 1.5% of a patch, and the wrapper refreshes widths after each patch (0.02 ms) so their list does not grow. Three conditions: the record's covered test reads the union's boundary edges and keeps `groundCovers` as the fallback, because `groundCovers` grows by about 20 us for every ring over the spot and the camp drives K to 159; indoor shapes must be far smaller than vision's polygons before they go in (built on the record's own 64-gon circle, or clipped to the leg's capsule), because at 440 vertices a patch is 43 ms mean and 90 ms worst, which no main thread can take, and that needs measuring again in step 3; and `computeVisibilityPolygon`'s output is checked or made simple before it reaches the mesh. `kSeenRingsPerTick` stays at 4: 50 walkers at 10x make 122 legs a second, 2 a frame at 60 frames a second, and with the edge test 4 tests cost about 0.08 ms mean; registrations are rare (at most 23 a minute at 50 walkers), so their patch time does not decide the budget. (That was step 1's finding for legs alone. With indoor shapes in the queue it was later raised to 16 tested and 1 registered a tick; 6.6 has why.)

### 6.2 Measured: indoor shapes and the covered test (step 3a)

"Step 3a: Indoor sight shapes and the covered test, proven in benches before the record is built" on Specboard (WOR-832). What changed: `computeVisibilityPolygon` takes its rim from `sightPolygon` (64 sides, compile-time table) instead of a 720-gon from `std::cos` and `std::sin`, and adds the crossings of occluders with the rim and with each other to its sweep directions; `simpleAround` checks a ring; `sightShapeCovered` is the covered test, on `PatchableMesh::meshEdgesNear` (all as 3.3 has them). Benches are the step 1 file, `geometry-benchmarks --benchmark_filter=BM_Seen`, one RelWithDebInfo run each, headless.

Machine load, by the rule in [testing](../testing/README.md). Run A (open ground, covered test against K, the doorway, re-walks, camp): `busy` before (CPU 5%, GPU 55%, another session's world-sim) and after (CPU 7%, GPU 56%). Run B (the base in seen ground and the ring fuzz, after `simpleAround` was sped up): `busy` before (CPU 66%, GPU 100%, another session building and running the game) and after (CPU 10%, GPU 64%). Run C (the base beyond seen ground): `busy` before (CPU 8%, GPU 47%) and after (CPU 32%, GPU 41%, a build again). These are single-threaded CPU benches and run B began with a build on the machine, so none of this is a baseline; the counts (rings, covered shares, vertices) do not depend on load.

**Headline, against step 1:**

| | Step 1 | Step 3a |
|---|---|---|
| Doorway polygon vertices (mean / max) | 440 / 638 | 47 / 62 |
| `computeVisibilityPolygon` at the doorway, us (mean / p99) | 348 / 570 | 39 / 42 |
| Covered test at the doorway, us (mean / p99 / max) | `groundCovers` 12,030 / 65,439 / 73,549 | 32 / 38 / 2,061 |
| Patch at the doorway, ms (mean / p99 / max) | 43.0 / 84.9 / 89.5 | 1.36 / 2.88 / 2.95 |
| Covered test at K = 256, us (mean / p99) | `groundCovers` 5,021 / 7,360 | 8.3 / 12 |
| Covered test, 50-walker camp, us (mean / p99 / max) | `groundCovers` 403 / 1,145 / 1,779 | 11 / 24 / 322 |
| Base in seen ground, 50 colonists: record's cost per simulated second | not measured | 4.9 ms |
| Base beyond seen ground, 2 colonists: patch, ms (mean / max) | not measured | 314 / 1,477 |

**The doorway walk again** (125 viewpoints, as 6.1): 95 registered and 30 covered, the same as step 1; validate clean, no unread covers, and the mesh equals a fresh build of its rings (same live vertices, same boundary). One polygon's covered test fell back to `groundCovers` (the 2 ms maximum): its viewpoint, (0, -6) m, lies on the line from an earlier viewpoint, (-10, -3) m, through the far end of the wall, so the two share a shadow edge. Every polygon was simple.

**Open ground, with the covered test in place of `groundCovers`** (run A; `groundCovers` timed beside it):

| Row | Covered test us (mean / p99 / max) | `groundCovers` us (mean) | Registered (step 1) | Held exactly, called uncovered | Called covered within the tolerance |
|---|---|---|---|---|---|
| Explore, 20 m legs, 10 km | 14 / 20 / 47 | 24 | 500 (500) | 0 | 0 |
| Explore, 200 m legs, 50 km | 8.7 / 12 / 24 | 9 | 250 (250) | 0 | 0 |
| Covered vs K, K = 1 / 4 / 16 / 64 / 256 | 5.8 / 4.9 / 9.6 / 7.7 / 8.3 (mean) | 2.7 / 119 / 608 / 1,176 / 4,838 | | 0 | 0 |
| Wander, 5,000 legs | 4.6 / 8.4 / 36 | 67 | 33 (34) | 0 | 2 |
| Camp, 10 walkers, 1 h | 9.7 / 23 / 197 | 247 | 270 (273) | 0 | 3 |
| Camp, 50 walkers, 1 h | 11 / 24 / 322 | 476 | 562 (562) | 0 | 0 |
| Re-walk, 1 to 40 mm | 34 / 57 / 57 | 13 | 18 of 41 (41) | 0 | 23 |
| Re-walk, 1 to 40 cm | 29 / 145 / 145 | 21 | 41 of 41 (41) | 0 | 0 |

The covered test does not grow with K, and outdoors it has no fallback: no leg in any open-ground row was answered by `groundCovers`. Patch times and registrations match step 1 (the six explore rows not shown agree too). The re-walks a few millimetres apart are where the tolerance does its work: 23 re-walks are dropped as covered that step 1 registered, and 12 of the 41 tests were answered by `groundCovers` (a capsule's flank along the same line as an earlier one's).

**A base** (runs B and C): eight rooms of 4 to 8 m in two rows, 23.5 by 10.5 m, walls 0.2 m thick, a 1 m door in every inner wall and in 6 of the 12 outer walls, turned 20 degrees and 41 km out. Colonists walk room to room at 2 m/s and now and then out of an outer door to points 3 to 60 m out. Within 30 m of the building (vision's rule, a wall in sight) each builds a visibility polygon every 0.5 m, committed with him as its centre; farther out he walks legs. Two cases: the landing polygon centred 40 m from the building goes in first (a colony's first base), or the record starts empty (a base beyond any seen ground).

| | 20 colonists, landed | 50 colonists, landed | 2 colonists, empty record |
|---|---|---|---|
| Polygons (covered) | 31,395 (100%) | 77,649 (100%) | 3,266 (77%) |
| Legs (covered) | 334 (100%) | 838 (100%) | 31 (26%) |
| Not simple, skipped | 9 | 38 | 0 |
| Polygon vertices (mean / max) | 184 / 220 | 184 / 220 | 186 / 219 |
| `simpleAround` us (mean / p99 / max) | 30 / 49 / 309 | 25 / 48 / 341 | 31 / 68 / 148 |
| Covered test, polygons, us (mean / p99 / max) | 16 / 25 / 206 | 13 / 25 / 1,207 | 3,384 / 18,382 / 900,479 |
| Covered test, legs, us (mean / p99 / max) | 6.9 / 10 / 19 | 5.9 / 10 / 18 | 236 / 1,154 / 1,154 |
| Answered by `groundCovers` | 0 | 0 | 171 |
| Rings registered | 0 | 0 | 775 |
| Patch, polygons not covered, ms (mean / p99 / max) | | | 314 / 1,056 / 1,477 |
| K where registered (mean / max) | | | 374 / 771 |
| Registry and live triangles at the end | 5 KB, 62 | 5 KB, 62 | 8,286 triangles |
| Record's main-thread cost per simulated second | 2.4 ms | 4.9 ms | 412 ms |
| Vision's polygon builds per simulated second | 66 ms | 137 ms | 6.4 ms |

The record's cost is `simpleAround`, the covered test, and patches. Vision's polygon builds, which it makes today whatever the record does, are listed for scale: 1.1 to 1.3 ms a polygon with the building's 160 wall faces in range. That is not slower than before: on the same building and 3,000 viewpoints, `main`'s construction (the 720-gon) takes 5,386 us mean, 7,470 us p99, and 12,450 us at most, with 748 vertices, and this one 1,457, 2,095, and 3,299 us with 193 (a bench-only copy of `main`'s function, not committed; `busy`, CPU 7 to 18%, GPU 52 to 59%, another session's tests). The occluder-pair crossings it adds cost less than the 656 circle rays it drops. In seen ground the registry and the live triangles stay flat for the whole 10 minutes, because nothing registers.

Rings registered per minute with 2 colonists and an empty record: 237, 108, 51, 85, 118, 57, 64, 33, 10, 12. It levels off, but late, and by then every ring overlaps hundreds of others: a 30 m polygon's box covers the whole base, so K is the registry. Of the 775 registrations, 379 added over 10 m2 (ground seen for the first time), 129 between 1 and 10 m2, 76 between 0.1 and 1 m2, 20 between 0.01 and 0.1 m2, and 171 under 0.01 m2. Those last are exactly the 171 tests answered by `groundCovers`: slivers along shadow edges, thinner than the tolerance, that the exact test does not forgive. The same run with 20 colonists did not reach its first simulated minute in 15 minutes of wall time and was stopped.

**Simple rings.** 10,000 polygons from 400 random buildings (2 to 4 by 1 to 3 rooms of 3 to 9 m, random angles, up to 40 km out), with observers on open floor, 1 to 300 mm off wall corners, and in doorways: 5 not simple, and `simpleAround` agreed with an exact test of every pair of edges on all 10,000. In the base, 9 of 31,404 and 38 of 77,687. Vertices 128 mean, 281 most; `simpleAround` 16 us mean, 34 us p99. A ring that is not simple has a snapped hit folded back past a neighbour; skipping it costs the 0.5 m until the next polygon.

**What the tolerance costs.** Of a shape called covered, the record can lack ground within 5 mm of one of the shape's sides' lines, inside that side's triangle, and the wedges a snapped shadow edge steps back over, under a millimetre wide. The value: a hit snapped to the millimetre lies within 0.71 mm of its wall face, so two polygons' sides along one face lie within 1.4 mm of each other, and the mesh's arrangement rounding can move its edge by up to 2.98 mm (the drift `PatchableMesh.h` cites); 4.4 mm in all, under 5. The unit test `SightCover.AgreesWithGroundCoversAndTheOracle` checks it on 213 shapes from random buildings: a shape held exactly is always called covered, the test agrees with `groundCovers` wherever no mesh edge comes within the band, and 8,873 sample points deeper than the tolerance inside covered shapes, at random and just past each nearby mesh edge, were all on the record. In every bench row, no shape `groundCovers` held was called uncovered. One case is not bounded by the tolerance alone: a shape whose only way from its centre to some part of it is a gap under twice the tolerance wide (a door seen almost edge-on). The shadow-edge fallback keeps the test exact there today; a tolerance on shadow edges would have to settle it first.

**Verdict: go on the shapes and the covered test; no-go on registering whole indoor polygons where they extend the record.** Inside seen ground, which is the landing area and wherever colonists have looked before, indoor polygons cost the record 2 to 5 ms a simulated second at 20 to 50 colonists, the covered test is flat in K at 10 to 30 us, a ring is simple or skipped, and nothing registers: that part of 3.3 can be built as written. Where indoor polygons extend the record, each one that adds ground is registered whole, its box spans the base, every ring overlaps every other, and patches pass 300 ms mean and 1.5 s worst within 10 minutes with only two colonists, which no main thread can carry; slivers along shadow edges are 171 of those 775 rings. Step 3 must register what a shape adds, not the shape: the part of the polygon outside the record, cut against the record's edge near it (`meshEdgesNear` gives that edge, and the geometry library's ring booleans can do the cut), so registered rings are small and overlap few others; and it must extend the tolerance to shadow edges, which needs the narrow-gap case settled to stay sound. If cut rings still overlap too much, the next thing to try is coalescing the registry: replacing a cluster of rings by the record's own outline over that ground as one ring. Both keep the record an exact vector union (rule 10).

### 6.3 Measured: registering only what a polygon adds (step 3b)

The idea from 6.2's verdict, built as a prototype in the bench file (`frontierOf` in `SeenRecord.bench.cpp`) and kept out of the library because it does not meet its acceptance. It starts from the covered test's fan: each triangle whose core the record's edge meets is split by rays at every end of a record edge inside it and wherever one crosses the side or the tolerance line. Between two such rays no record edge ends and none cross, so the nearest one is the same all the way across and everything nearer the centre is on the record. Each run of split wedges whose nearest record edge lies deeper than the tolerance becomes one ring: the shape's own boundary over the run, its two end rays turned outward by 100 mm at the run's reach, and an inner chain standing 100 mm back from every record-edge point near it (`kSeenPieceOverlapMm`), so a piece overlaps the record on every side. A polygon whose centre is off the record goes in whole. Pieces are checked with `isSimple`; a polygon whose piece is not simple goes in whole.

Runs D (all rows, 3,000 s of benches) and the earlier variant's run E were both `busy`: D before at CPU 6% and GPU 40% (another session building and baking a planet) and after at CPU 7% and GPU 39% (another session's game); E before and after at CPU 80% and 85% (a build). Counts do not depend on load; times are unconfirmed.

**The base with an empty record**, against 6.2 (whole polygons):

| | 2 colonists, whole (6.2) | 2 colonists, pieces | 20 colonists, pieces | 50 colonists, pieces |
|---|---|---|---|---|
| Polygons covered | 77% | 78% | 92% | 91% |
| Rings registered | 775 | 1,174 | 2,977 | 8,750 |
| Per minute | 237, 108, 51, 85, 118, 57, 64, 33, 10, 12 | 630, 124, 60, 91, 110, 35, 58, 36, 17, 13 | 1,071, 238, 166, 134, 261, 271, 200, 242, 214, 180 | 1,390, 238, 256, 500, 847, 759, 1,011, 1,152, 1,150, 1,447 |
| Pieces per polygon that gave pieces (mean / max) | | 1.58 / 8 | 1.12 / 11 | 1.17 / 11 |
| Whole polygons (centre on the record) | 752 | 3 (1) | 6 (1) | 8 (3) |
| Patch per ring, ms (mean / p99 / max) | 314 / 1,056 / 1,477 | 1.19 / 5.2 / 16.8 | 2.88 / 12.9 / 28.1 | 31.6 / 155 / 719 |
| K where registered (mean / max) | 374 / 771 | 115 / 489 | 453 / 1,829 | 2,165 / 7,685 |
| Rings under 0.01 m2 | 171 | 0 | 0 | 0 |
| Covered test per polygon, us (mean / p99) | 3,384 / 18,382 | 451 / 808 | 583 / 1,075 | 653 / 1,335 |
| Registry at the end | not taken | 2,602 KB | 4,065 KB | 8,073 KB |
| Union | 20,773 m2 | 20,773 m2 | 26,084 m2 | 26,660 m2 |
| Record's main-thread cost per simulated second | 412 ms | 4.9 ms | 46 ms | 543 ms |
| Oracle: points deeper than the tolerance off the record | | 0 of 12,130 | 0 of 114,202 | 0 of 189,403 |

Every run ended with `validate()` clean and no unread covers, and the oracle (every 25th polygon, 200 random points each, kept if deeper than the tolerance inside it) found nothing off the record: the record holds the union of the whole polygons, up to the tolerance. With 2 colonists it works: patches fall from 314 ms to 1.2 ms mean and registrations fall to about one every 4 s. It does not hold with more. At 20 colonists registrations stop falling at about 200 a minute; at 50 they climb, and the union grows by 576 m2 over the 5,800 rings the 50-colonist run registers past the 20-colonist one, so nearly all of those pieces cover ground the record already holds. K climbs with them, because a piece reaches from where the record first ends along its rays out to the polygon's rim, so a single pinhole or sliver in the record deep inside a polygon yields a piece of 1 to 10 m2 (6,073 of the 8,750), which overlaps everything near it. The covered test also costs more than in 6.2: 450 to 650 us a polygon here against 13 to 21 us in seen ground, because the record's edge runs through the whole base and each polygon reads all of it.

An earlier variant, without the turned end rays and the sideways pull-back, levelled off well (20 colonists: 1,115 rings, 987 then 58, 13, 20, 6, 3, 5, 9, 9, 5 a minute; 50 colonists: 1,291 rings, 1,158 then 42 to 3 a minute; patches 1 to 1.5 ms mean, at most 7 ms at 2 colonists), but its pieces abutted the record along their end rays and it left unrecorded wedges up to 16 mm wide and 25 m long, which the unit test's oracle caught. Its covered test cost 25 ms per simulated second at 20 colonists and 89 ms at 50.

Against the acceptance: the oracle, `validate()`, and the open-ground rows hold; registrations fall toward zero only at 2 colonists; the record's cost at 50 colonists is 543 ms per simulated second (9 ms a tick at 60 ticks a second) against a budget well under 1 ms a tick, and the worst patch is 719 ms against a few milliseconds. The two misses are the piece's shape (from the record's first edge out to the rim, so pinholes make large pieces) and the covered test's reading of every record edge in a 60 m box.

The open-ground rows with the prototype in place: exploration registers the same counts (each leg after the first as one piece), patches 0.24 to 0.30 ms mean against 0.17 to 0.19; the frontier costs 65 to 76 us a leg there against 8 to 16 us for the covered test, since every leg is uncovered; wander, camp, covered against K, and the landed base match 6.2 within noise (camp: 271 and 564 rings against 270 and 562). Re-walks a millimetre apart split into many pieces (420 rings for 41 re-walks), each under 1.2 ms to patch. The doorway registers 181 pieces for 95 polygons, 0.66 ms mean a patch against 1.36 ms, and still equals a fresh build.

**Verdict: no-go on frontier pieces as built.** They solve the case 6.2 failed on with two colonists, but at 20 and 50 they do not level off, and at 50 they run away. The next candidate is a record with no ring registry: the union kept as its own boundary loops, each new piece merged into the loops it touches by a polygon union, and the triangles drawn from the loops. It would need a robust many-ring union with snapping (the geometry library's `RingBoolean` handles two rings to one; this needs a loop set with holes), an index over the loops' edges for the covered test (which `meshEdgesNear` gives now), a triangulation of the changed loops for drawing, and a plan for the cost of merging into a loop that rims the whole colony. The decision is Kevin's.

### 6.4 Measured: the skirt (step 3c)

Kevin's decision after 6.3 (decisions log, 10): test tight, register loose. A shape with walls in sight enters the record grown by `kSeenSkirtMm` (3.3, `geometry::skirtedSightShape`), the covered test keeps the true shape, and legs and the landing go in as before. The benches are the step 1 file with every shape tested by `sightShapeCovered`, then registered either whole (3a's policy) or as the frontier pieces of 6.3 cut from the skirted shape. One RelWithDebInfo run each, headless.

Machine load. Run B (the base with an empty record at 50 mm, both policies as two processes side by side): `busy` before (CPU 5%, GPU 49%, another session's world-sim) and after (CPU 4%, GPU 36%). Runs C (pieces at 25 and 100 mm) and D (the landed base, open ground, doorway, fuzz) also ran side by side: `busy` before (CPU 4%, GPU 36%), `mostly-idle` after (CPU 4%, GPU 30%). None of it is a baseline. The conclusions on rings, curves, K, slivers and the oracles rest on counts, which do not depend on load; those on milliseconds are unconfirmed, and run B's times run about 20% above run C's for the same work.

**The base with an empty record, 2 colonists**, 10 simulated minutes:

| | Whole (3a) | Pieces (3b) | Skirt + whole | Skirt + pieces |
|---|---|---|---|---|
| Polygons covered | 77% | 78% | 82% | 82% |
| Rings registered | 775 | 1,174 | 602 | 1,039 |
| Per minute | 237, 108, 51, 85, 118, 57, 64, 33, 10, 12 | 630, 124, 60, 91, 110, 35, 58, 36, 17, 13 | 217, 92, 40, 66, 101, 19, 40, 25, 1, 1 | 635, 107, 43, 66, 102, 19, 40, 25, 1, 1 |
| Rings under 0.01 m2 | 171 | 0 | 0 | 0 |
| K where registered (mean / max) | 374 / 771 | 115 / 489 | 289 / 579 | 81 / 358 |
| Patch per ring, ms (mean / p99 / max) | 314 / 1,056 / 1,477 | 1.19 / 5.2 / 16.8 | 227 / 532 / 694 | 0.79 / 2.8 / 3.6 |
| Covered test per polygon, us (mean / p99) | 3,384 / 18,382 | 451 / 808 | 1,429 / 2,495 | 480 / 1,012 |
| Answered by `groundCovers` | 171 | | 0 | 0 |
| Registry at the end | not taken | 2,602 KB | 7,851 KB | 2,638 KB |
| Record's main-thread cost per simulated second | 412 ms | 4.9 ms | 229 ms | 5.2 ms |

**20 and 50 colonists**, against 3b (whole polygons with the skirt were not run here: at 2 colonists their patches were already 137 to 347 ms mean a minute):

| | 20, pieces (3b) | 20, skirt + pieces | 50, pieces (3b) | 50, skirt + pieces |
|---|---|---|---|---|
| Polygons covered | 92% | 97.7% | 91% | 98.9% |
| Rings registered | 2,977 | 1,042 | 8,750 | 1,161 |
| Per minute | 1,071, 238, 166, 134, 261, 271, 200, 242, 214, 180 | 946, 49, 9, 13, 2, 1, 3, 8, 8, 3 | 1,390, 238, 256, 500, 847, 759, 1,011, 1,152, 1,150, 1,447 | 1,081, 28, 5, 18, 5, 3, 8, 2, 2, 9 |
| K where registered (mean / max) | 453 / 1,829 | 57 / 233 | 2,165 / 7,685 | 45 / 169 |
| Patch per ring, ms (mean / p99 / max) | 2.88 / 12.9 / 28.1 | 0.94 / 6.2 / 13.0 | 31.6 / 155 / 719 | 0.88 / 5.4 / 13.1 |
| Covered test per polygon, us (mean / p99) | 583 / 1,075 | 737 / 1,182 | 653 / 1,335 | 557 / 1,078 |
| Answered by `groundCovers` | | 2 | | 1 |
| `skirtedSightShape` per shape grown, us (mean / p99) | | 1,091 / 1,901 | | 1,050 / 2,009 |
| `frontierOf` per shape cut, us (mean) | | 608 | | 552 |
| Skipped: skirt not simple / polygon not simple | | 1 / 9 | | 3 / 38 |
| Registry at the end | 4,065 KB | 2,851 KB | 8,073 KB | 3,084 KB |
| Union | 26,084 m2 | 26,095 m2 | 26,660 m2 | 26,670 m2 |
| Record's main-thread cost per simulated second | 46 ms | 44 ms | 543 ms | 80 ms |
| Oracle: deep points off the record | 0 of 114,202 | 0 of 113,880 | 0 of 189,403 | 0 of 189,403 |

Every run ended `validate()` clean with no unread covers. The 13 ms patches are one each, in the first simulated minute; after it no patch passed 1.3 ms at 20 and 50 colonists.

**What it costs in accuracy.** A second oracle samples 20,000 points on the record by area and checks each against the true shapes that registered: inside one, or how far from the nearest. With the skirt, 9 to 14 points in 20,000 lie in no true shape (0.04 to 0.07%, 10 to 15 m2 of the base's 20,783 to 26,670), none farther than the skirt plus a millimetre, the farthest 44 to 48 mm. The unions measure the same: 10 to 11 m2 above 3b's at 20 and 50 colonists. Summed shape by shape, the skirt adds 3.0 to 3.6 m2 to each shape it grows, almost all of it already in the record by the time the shape goes in.

**Trend over the skirt**, skirt + pieces (run C, except 50 mm from run B):

| Skirt | Rings at 2 / 20 / 50 | Cost per simulated second at 2 / 20 / 50 | Covered test at 50, us (mean) | Patch max at 50, ms | Area added per shape grown | Farthest reach sampled |
|---|---|---|---|---|---|---|
| 25 mm | 1,000 / 1,016 / 1,146 | 4.3 / 26 / 63 ms | 444 | 13.6 | 1.5 m2 | 9 to 19 mm |
| 50 mm | 1,039 / 1,042 / 1,161 | 5.2 / 44 / 80 ms | 557 | 13.1 | 3.0 m2 | 44 to 48 mm |
| 100 mm | 1,066 / 1,052 / 1,175 | 4.5 / 28 / 65 ms | 460 | 14.6 | 6.1 m2 | 87 to 92 mm |

After the first minute the per-minute curves are the same at all three sizes (at 50 colonists 28, 5, 18, 5, 3, 8, 2, 2, 9): those are colonists walking out of the outer doors onto ground nobody has seen, 688 of 1,161 rings over 10 m2. The size of the skirt does not matter for rings or cost within this range, and the 50 mm row's higher times are its run's second process. The skirt stays at 50 mm.

**Other rows.** The landed base (20 and 50 colonists, both policies): every polygon covered, nothing registered, 62 live triangles, covered test 11 to 12 us mean, the record's cost 1.8 and 4.3 to 4.6 ms per simulated second, as in 6.2. The doorway: whole polygons register 95 with the skirt as without, patches 1.81 ms mean (1.40 without); pieces register 162 (180 without), 0.48 ms mean (0.44); all four equal a fresh build, and the covered test falls from 32 to 35 us mean to 19 to 20 with no fallback (1 to 3 without). Open ground (explore, covered against K, wander, re-walks, camp) has no walls, is never skirted, and repeats 6.2 under whole polygons and 6.3 under pieces within noise. The fuzz of 10,000 polygons from 400 random buildings: `skirtedSightShape` 494 us mean, 1,537 us p99, 3,118 us at most; 149 vertices mean against 128 true; 7 of 9,995 skipped as not simple. The unit tests (`SightSkirt.*`) check on 96 polygons from random buildings that the skirted ring holds every vertex and sampled deep point of the true shape, keeps its rim vertices, is simple, and reaches no farther than the skirt (50.13 mm at most, the sample points snapped to the millimetre).

**Verdict: go on the skirt, with frontier pieces.** The skirt does what it was for: no ring under 0.01 m2 anywhere, K where rings register falls from 453 and 2,165 to 57 and 45, registrations level off at 2, 20 and 50 colonists, and what still registers is new ground. Whole polygons lose: the skirt removes their slivers but not their size, each still overlaps every ring in the base, and patches stay over 200 ms. Against what the game needs, two things are still over. The record's cost at 50 colonists is 63 to 80 ms per simulated second, 1.05 to 1.33 ms a tick at 60 ticks a second, and 85 to 90% of it is the covered test: 440 to 740 us a polygon in a base beyond the landing area against 11 to 12 us inside it, because the record's edge now runs round every wall of the building (walls are never seen inside, so each is a hole in the record) and every polygon reads all of it in its 60 m box. And one patch per run, in the first minute, reaches 13 to 15 ms against a few. Neither comes from rings. The skirt construction itself costs 0.5 to 1.1 ms a shape it grows, paid only on registration. `frontierOf` is still the bench prototype; `SeenArea` needs it moved into the library before it can register pieces.

### 6.5 Measured: the tick (step 3)

`sim-benchmarks --benchmark_filter=BM_PlayerVisibilityWalk` (`libs/sim/ecs/systems/PlayerVisibilitySystem.bench.cpp`), one RelWithDebInfo run, headless: the landing polygon, then colonists walking in open ground from the drop at 2 m/s on headings that turn up to 60 degrees every 2 to 15 s, turned back past 400 m; vision every 5th tick as in the game; 36,000 ticks; only `PlayerVisibilitySystem::update` timed. Machine load `busy` before (CPU 3%, GPU 36%, another session) and `mostly-idle` after (CPU 2%, GPU 29%), so the times are not a baseline.

| Colonists, speed | Tick ms (mean / p99 / max) | Rings registered | Shapes dropped as covered | Seen at the end |
|---|---|---|---|---|
| 1, 1x | 0.002 / 0.003 / 0.44 | 37 | 31 | 0.09 km2 |
| 10, 1x | 0.021 / 0.29 / 0.66 | 407 | 272 | 0.35 km2 |
| 50, 1x | 0.100 / 0.51 / 1.15 | 1,126 | 2,366 | 0.56 km2 |
| 1, 10x | 0.006 / 0.26 / 0.62 | 447 | 230 | 0.36 km2 |
| 10, 10x | 0.031 / 0.43 / 1.30 | 1,184 | 5,743 | 0.61 km2 |
| 50, 10x | 0.113 / 0.65 / 1.80 | 1,522 | 33,156 | 0.63 km2 |

### 6.6 Measured: the record as built, with seen walls (step 3a)

"Step 3a: Indoor sight shapes and the covered test" on Specboard (WOR-832). What changed: `frontierOf` left the bench for the library as `geometry::nav::sightShapeFrontier`; `SeenArea` registers skirt plus pieces (3.3); seen walls and openings join the record (rule 22); the budget became two counts. The geometry bench base gives a wall piece's ring to the record the first time a polygon bounds or crosses it, as `PlayerVisibilitySystem` does with nav's wall rings. A second sim bench, `BM_PlayerVisibilityRooms`, runs the real systems (vision, walls, the record) on eight rooms of Wood walls 250 m from a 150 m landing, colonists walking room to room through 1 m gaps and one walk in four out of the west gap and back.

Machine load: the geometry base rows and the sim benches ran in one process after another, `busy` before (CPU 6%, GPU 38%, another session's world-sim) and `busy` after (CPU 60%, another session building). An earlier run of the same sim bench, before the fan change below, was `busy` before (CPU 5%, GPU 41%) and after (CPU 8%, GPU 39%). Counts do not depend on load; no time here is a baseline.

**The base with an empty record**, skirt + pieces, against 6.4:

| | 2, 6.4 | 2, with walls | 20, 6.4 | 20, with walls | 50, 6.4 | 50, with walls |
|---|---|---|---|---|---|---|
| Rings registered (of them wall pieces) | 1,039 | 1,017 (38) | 1,042 | 1,001 (38) | 1,161 | 1,122 (38) |
| Per minute | 635, 107, 43, 66, 102, 19, 40, 25, 1, 1 | 620, 103, 41, 66, 101, 19, 40, 25, 1, 1 | 946, 49, 9, 13, 2, 1, 3, 8, 8, 3 | 907, 47, 9, 13, 2, 1, 3, 8, 8, 3 | 1,081, 28, 5, 18, 5, 3, 8, 2, 2, 9 | 1,042, 28, 5, 18, 5, 3, 8, 2, 2, 9 |
| Live triangles at the end | 1,955 | 198 | 2,323 | 249 | 2,299 | 267 |
| Covered test per polygon, us (mean / p99) | 480 / 1,012 | 17 / 63 | 737 / 1,182 | 14 / 30 | 557 / 1,078 | 14 / 27 |
| `skirtedSightShape`, us (mean / max) | 720 / 1,928 | 618 / 1,123 | 1,091 / 2,033 | 641 / 1,079 | 1,050 / 2,093 | 613 / 1,367 |
| Frontier, us (mean / max) | 381 / 972 | 56 / 164 | 608 / 1,122 | 43 / 302 | 552 / 1,318 | 42 / 312 |
| Patch per ring, ms (mean / p99 / max) | 0.79 / 2.8 / 3.6 | 0.60 / 1.7 / 3.0 | 0.94 / 6.2 / 13.0 | 0.39 / 1.4 / 2.4 | 0.88 / 5.4 / 13.1 | 0.36 / 1.2 / 2.4 |
| K where registered (mean / max) | 81 / 358 | 78 / 342 | 57 / 233 | 55 / 214 | 45 / 169 | 43 / 163 |
| Record's cost per simulated second | 5.2 ms | 1.9 ms | 44 ms | 3.3 ms | 80 ms | 6.2 ms |
| Per tick at 60 ticks a second | 0.09 ms | 0.03 ms | 0.74 ms | 0.06 ms | 1.33 ms | 0.10 ms |
| Oracle: deep points off the record | 0 of 12,130 | 0 of 12,130 | 0 of 113,880 | 0 of 113,880 | 0 of 189,403 | 0 of 189,403 |

Every run ended `validate()` clean with no unread covers. The holes were the cause: with the 38 wall pieces in, the record's edge no longer runs round every wall, the base's record falls from about 2,300 live triangles to 200 to 270, and the covered test falls from 480 to 740 us to 14 to 17 us, the 11 to 15 us it costs in landed ground. The frontier falls with it, since it reads the same edge. The second oracle (points sampled on the record, checked against the true shapes that registered, wall pieces among them) found none outside a true shape in 20,000 at any colony size: what the skirt adds now lies in the wall footprints, all but a few square metres. The landed base at 20 and 50 colonists is unchanged: every shape covered, nothing registered, the wall pieces covered by the landing, 2.3 and 4.5 ms per simulated second.

**The 13 ms patch** of 6.4 is gone from these rows: the slowest patch is now 2.4 to 3.0 ms, a skirted polygon's piece with K 30 to 217 against a record of 170 to 240 live triangles.

**The sim benches**, `PlayerVisibilitySystem::update` alone, 36,000 ticks:

| | Tick ms (mean / p99 / max) | Rings | Dropped as covered | Pending at most |
|---|---|---|---|---|
| Walk, 10, 1x | 0.022 / 0.26 / 0.93 | 416 | 272 | 11 |
| Walk, 50, 1x | 0.101 / 0.52 / 0.91 | 1,168 | 2,366 | 51 |
| Walk, 10, 10x | 0.030 / 0.43 / 0.79 | 1,223 | 5,743 | 12 |
| Walk, 50, 10x | 0.113 / 0.53 / 1.07 | 1,560 | 33,155 | 58 |
| Base, 10, 1x | 0.024 / 0.56 / 2.4 | 847 | 18,729 | 60 |
| Base, 50, 1x | 0.073 / 0.78 / 3.8 | 994 | 94,931 | 182 |
| Base, 10, 10x | 0.041 / 0.45 / 3.8 | 657 | 68,920 | 112 |
| Base, 50, 10x | 0.201 / 0.97 / 22.4 (4.7 the run before) | 953 | 346,751 | 1,021 |

Every base run queued all 51 footprints (bands, door flanks and junctions) and skipped no polygon. Two things found on the way. At 4 shapes tested a tick the base at 50 colonists and 10x ended with 204,749 shapes pending: vision makes about 10 polygons a tick there, so the budget now tests 16 (3.3). And the worst ticks were a sight polygon from just outside the building's outer corner whose frontier piece came out not simple, so the whole 30 m polygon went in and its patch took 5 to 17 ms; the frontier now gives that run's fan from the centre instead (3.3), and the worst tick of that row fell from 14.8 to 4.7 ms. The 22.4 ms in the final run registered nothing and queued nothing; it came with another session's build starting on the machine, and the same code's previous run had 4.7 ms, so it is worse under load, unconfirmed.

**Verdict: the budget is met.** At 50 colonists the record costs 0.07 to 0.20 ms a tick on average in a base beyond the landing (0.10 ms in the geometry bench), against well under 1 ms, and its worst ticks are 2.4 to 4.7 ms (one tick a run reaches that, registering a piece), against a few. What is left near the edge of that: the skirt construction at up to 1.4 ms and a patch at up to 3 ms in the same tick. Vision's own polygon builds, 49 to 123 ms per simulated second at 20 to 50 colonists, are the larger cost near buildings and are not the record's.

### 6.7 Measured: the sweep and the open leg cut

"The seen area's edge is stepped near walls" on Specboard. What changed (3.2, 3.3, 3.4): vision's polygon is built 0.5 m past sight; each polygon goes in cut to sight; a polygon that opens ground near its rim is followed by the sweep, polygons 0.1 m apart back to the build before it; a leg ending away from a build gets a polygon where it ended; the open leg with walls in sight is the capsule cut to vision's polygon, recut every frame he moves. The geometry bench base does what `PlayerVisibilitySystem` does with the first three; the sim bench runs the real systems, the open leg included.

Machine load: `busy` before, between and after every run here (CPU 4 to 6%, GPU 37 to 41% from another session's game, and another session's tests at the end). No time here is a baseline; counts do not depend on load.

**The base with an empty record**, against 6.6:

| | 2, 6.6 | 2, swept | 20, 6.6 | 20, swept | 50, 6.6 | 50, swept |
|---|---|---|---|---|---|---|
| Rings registered | 1,017 | 2,199 | 1,001 | 1,989 | 1,122 | 1,777 |
| Per minute | 620, 103, 41, 66, 101, 19, 40, 25, 1, 1 | 1,446, 236, 42, 213, 104, 20, 109, 26, 1, 2 | 907, 47, 9, 13, 2, 1, 3, 8, 8, 3 | 1,894, 47, 10, 13, 2, 1, 3, 8, 8, 3 | 1,042, 28, 5, 18, 5, 3, 8, 2, 2, 9 | 1,697, 28, 5, 18, 5, 3, 8, 2, 2, 9 |
| Sweep polygons built (ms each, mean) | | 3,068 (0.91) | | 3,876 (1.25) | | 4,589 (0.85) |
| Covered test per polygon, us (mean) | 17 | 33 | 14 | 18 | 14 | 16 |
| Patch per ring, ms (mean / p99 / max) | 0.60 / 1.7 / 3.0 | 0.96 / 7.9 / 11.7 | 0.39 / 1.4 / 2.4 | 0.54 / 2.3 / 10.1 | 0.36 / 1.2 / 2.4 | 0.37 / 1.5 / 3.5 |
| K where registered (mean / max) | 78 / 342 | 169 / 706 | 55 / 214 | 116 / 577 | 43 / 163 | 73 / 403 |
| Record's cost per simulated second | 1.9 ms | 10.5 ms | 3.3 ms | 15.5 ms | 6.2 ms | 16.3 ms |
| Per tick at 60 ticks a second | 0.03 ms | 0.18 ms | 0.06 ms | 0.26 ms | 0.10 ms | 0.27 ms |
| Record oracle: points on the record in no shape that went in | | 0 of 20,000 | | 0 of 20,000 | | 0 of 20,000 |

Registrations still level off: after the first minute the per-minute counts at 20 and 50 colonists are those of 6.6, and at 2 colonists the same order, a little higher. The first minute about doubles; the sweep's polygons are most of the cost added, and the extra rings raise K where a ring registers, so the slowest patch is 10 to 12 ms at 2 and 20 colonists, once in a run. The landed base registers nothing and builds no sweep: 2.5 and 6.1 ms per simulated second at 20 and 50 colonists against 2.3 and 4.5, the difference the cut and simple check on each polygon (34 us).

Vision's own polygon builds are the same in number (31,658 and 78,320) with the radius 0.5 m longer: 51 to 58 ms per simulated second at 20 colonists and 127 to 138 at 50 across these runs, against 49 and 123 in 6.6; worse under load, unconfirmed.

**The sim bench**, `PlayerVisibilitySystem::update` alone, 36,000 ticks:

| | Tick ms (mean / p99 / max), 6.6 | Tick ms, swept | Rings, 6.6 / swept | Pending at most, 6.6 / swept | Sweep polygons built, waiting at most |
|---|---|---|---|---|---|
| Base, 10, 1x | 0.024 / 0.56 / 2.4 | 0.170 / 1.31 / 12.4 | 847 / 1,766 | 60 / 70 | 2,315, 60 |
| Base, 50, 1x | 0.073 / 0.78 / 3.8 | 0.637 / 2.22 / 12.2 | 994 / 1,724 | 182 / 237 | 3,021, 645 |
| Base, 10, 10x | 0.041 / 0.45 / 3.8 | 0.310 / 1.37 / 8.7 | 657 / 1,366 | 112 / 166 | 4,363, 1,745 |
| Base, 50, 10x | 0.201 / 0.97 / 22.4 | 1.501 / 4.92 / 21.2 | 953 / 1,756 | 1,021 / 1,640 | 6,719, 3,956 |

Every run ended with nothing waiting. With the open leg's cut skipped (a measurement only), 50 colonists at 1x cost 0.10 ms a tick, so of the 0.64 ms about 0.42 ms is recutting each moving colonist's open leg every frame (about 8 us each) and the rest the sweep and the extra registrations.

**Verdict, before the cost pass below: the edge is right, the cost is not settled.** At 50 colonists indoors the record's mean tick is 0.6 ms at 1x and 1.5 ms at 10x, against 0.07 and 0.20 ms before and a budget of well under 1 ms, measured under load. The open leg's per-frame cut and the sweep are the two costs; what would cut them (recutting the open leg only when the drawn rim would reach past it, and a cheaper sweep trigger) is a follow-up.

**The cost pass.** Where the time went, from the sim bench with each step of the tick timed (`Base, 50`, as above): at 1x, of 0.67 ms a tick, recutting each moving colonist's open leg every frame 0.45 ms (1.9 million cuts at 8 us), the covered test 0.04, cutting each polygon to sight 0.04, patches 0.04, the sweep's polygons 0.04, polygons built where a cut leg turned 0.03; at 10x, of 1.51 ms, the recut 0.64, polygons at turns 0.32 (72,443 builds), the covered test 0.16, cutting to sight 0.14, the sweep 0.10, patches 0.08. The worst ticks were each one patch of 10 to 16 ms, and once a run a covered test of 10 to 20 ms (the exact fallback, reading every ring near a shadow edge where the record is densest). Inside the patch the time was its setup (`classifyGroundEdges`): a new piece meets about 120 of the record's edges in its box and each is read against about 260 rings registered over it; the patch proper took 0.1 to 0.5 ms. Most slow patches were the sweep's: a sweep polygon's rim vertices stand a few millimetres past the polygons of the two builds either side of it, past the covered test's tolerance, so nearly every sweep polygon registered a sliver beside a rim vertex, often fanned from its centre, and those slivers, 700 more rings in the first minute, were what raised the rings over every spot.

What changed (3.1, 3.3, 3.4): the open leg cut is gone, and the bright shape is vision's polygon cut to the disc round where he stands, cut only for colonists in view; with walls in sight his walk (the last build and each turn) carries the sweep, and a polygon is built only where he rests or his walk ends, not at every turn; each sweep point's sight is held in by the inset that keeps it from overreaching the two builds' polygons at their vertices; a sweep polygon goes straight to the frontier; and a shape's pieces are registered one a tick.

Machine load: `busy` before and after every run (CPU 2 to 8%, GPU 37 to 49%, another session's game; the second sim run had another session's tests and game). Counts do not depend on load; the times are under load, and the worst ticks most of all.

The sim bench, `PlayerVisibilitySystem::update` alone, 36,000 ticks; HEAD's `Base, 50, 1x` row was rerun first and gave 0.689 / 2.42 / 11.8 ms, 1,724 rings, 3,021 sweep polygons, as above:

| | Tick ms (mean / p99 / max), 6.6 | Swept, before | After the cost pass | Second run | Rings, 6.6 / before / after | Pending at most, after | Sweep polygons built, waiting at most, after |
|---|---|---|---|---|---|---|---|
| Base, 10, 1x | 0.024 / 0.56 / 2.4 | 0.170 / 1.31 / 12.4 | 0.061 / 0.88 / 6.8 | 0.068 / 0.92 / 6.9 | 847 / 1,766 / 1,408 | 60 | 2,598, 146 |
| Base, 50, 1x | 0.073 / 0.78 / 3.8 | 0.637 / 2.22 / 12.2 | 0.123 / 0.90 / 5.5 | 0.175 / 1.27 / 11.1 | 994 / 1,724 / 1,323 | 252 | 3,352, 939 |
| Base, 10, 10x | 0.041 / 0.45 / 3.8 | 0.310 / 1.37 / 8.7 | 0.088 / 0.59 / 6.7 | 0.135 / 0.90 / 7.9 | 657 / 1,366 / 946 | 161 | 5,024, 2,132 |
| Base, 50, 10x | 0.201 / 0.97 / 22.4 | 1.501 / 4.92 / 21.2 | 0.330 / 1.48 / 6.0 | 0.470 / 2.53 / 28.1 | 953 / 1,756 / 1,188 | 1,719 | 8,285, 4,545 |

The open-ground walk rows register what 6.6 did (416, 1,168, 1,223 and 1,560 rings at 10 and 50 colonists, 1x and 10x) at 0.03 to 0.14 ms a tick under load. In the second run the worst ticks of 11 and 28 ms registered nothing and queued nothing; the first run's same ticks were 5.5 and 6.0 ms, so they are load. With each step timed after the pass, at 50 colonists the tick is cutting polygons to sight (0.04 ms at 1x, 0.14 at 10x), covered tests (0.03, 0.10), patches (0.02, 0.02), the sweep (0.02, 0.05) and footprints (0.005, 0.015). The slowest ticks are now each one piece's patch, 5 to 7 ms, in the base's densest spot (the west gap, where the beams through it fan out), with 1 to 7 patches over 4 ms a run.

The geometry bench's base with an empty record (no budget: every sweep polygon registers on the spot, and its sweep polygons are built against every wall of the building, not vision's index, at about 1.4 ms each against 0.12 ms in the game), and the landed base:

| | 2, before | 2, after | 20, before | 20, after | 50, before | 50, after |
|---|---|---|---|---|---|---|
| Rings registered (6.6: 1,017, 1,001, 1,122) | 2,199 | 1,222 | 1,989 | 1,515 | 1,777 | 1,467 |
| In the first minute | 1,446 | 813 | 1,894 | 1,420 | 1,697 | 1,387 |
| Sweep polygons built | 3,068 | 3,074 | 3,876 | 3,912 | 4,589 | 4,600 |
| Patch per ring, ms (mean / max) | 0.96 / 11.7 | 0.67 / 5.5 | 0.54 / 10.1 | 0.76 / 15.4 | 0.37 / 3.5 | 0.66 / 13.0 |
| K where registered (mean / max) | 169 / 706 | 94 / 387 | 116 / 577 | 89 / 486 | 73 / 403 | 60 / 373 |
| Record's cost per simulated second | 10.5 ms | 7.4 ms | 15.5 ms | 16.3 ms | 16.3 ms | 25.6 ms |
| Of it, the sweep's polygon builds | | 4.6 ms | | 9.0 ms | | 12.0 ms |
| Per tick at 60, without those builds | | 0.05 ms | | 0.12 ms | | 0.23 ms |

Every run ended `validate()` clean, with no point deep in a registered polygon off the record and none on the record outside a true shape. The landed base registers nothing and builds no sweep: 2.4 and 6.2 ms per simulated second at 20 and 50 colonists, as before. The run was under heavier load than the one before it (vision's own builds measured 1.06 to 1.36 ms each against 0.95); the 13 and 15 ms patches had K 73 and 318 in the first minute, and the 50-colonist run's other maxima (a simple check of 67 ms, a vision build of 87 ms) say how much of its tail is the machine.

**Verdict: the mean budget is met; the worst tick is a few milliseconds, not the 2.4 to 4.7 of 6.6.** At 50 colonists in the base the record costs 0.12 ms a tick at 1x and 0.33 ms at 10x, under load, against well under 1 ms, and at 10 colonists 0.06 and 0.09 ms. Rings are 20 to 40% above 6.6 instead of 70 to 115%. What remains of the worst tick is one piece's patch where many rings overlap, 5 to 7 ms at worst in the sim bench: a patch's setup reads every ring whose box meets each edge the piece touches, so a piece's cost follows how many registered rings cover its spot, which the sweep's beams through a gap raise. Bounding that further needs the patch to read fewer rings (an index finer than ring boxes, or long thin rings cut shorter), work in `PatchableMesh` outside this change.

### 6.8 Measured: vision's polygon builds

"Vision's polygon builds near buildings cost 49 to 174 ms per simulated second at 20 to 50 colonists" on Specboard (WOR-862). `computeVisibilityPolygon` cast every direction's ray, on each side, at every occluder in range. In the base's eight rooms (152 wall faces, about 149 in range, 209 directions a build) that was 62,000 segment tests and 90% of a build:

| Part of a build, before | us |
|---|---|
| Gathering occluders (vision's index query, emulated) | 1.1 |
| The rim, endpoints and rim crossings | 3.2 |
| Occluder pairs' crossings | 30 |
| Sorting the directions | 46 |
| The casts | 883 |
| Ring output (dedup, `simplifyRing`) | 22 |

What changed, every part exact: each ray reads only the occluders whose angular cone from the observer holds it (any other is disjoint from the ray), each side's hit read from one segment test; each ray's list is nearest occluder first and stops once the rest lie 2 mm past both sides' hits so far, ties going to the occluder first in the input, as the full read gives; rim crossings are tested only on rim sides inside an occluder's cone, pairs only where their boxes meet in a sweep along x; and the directions are presorted by a rounded angle, the exact order asked only where the rounding could misplace two. Every segment test that still runs gets the same arguments as before, so every snapped point is the same. After: the casts 28 us, sorting 24, the lists 22, output 22, pairs 14, the rest 5.

The rings are the same, vertex for vertex: a fuzz of the old construction against the new over 120,000 cases (random buildings out to 40 km, segment soups through and touching the observer, tiny grids where hits tie) found no difference, and the 3,000-viewpoint bench gives the same hash. `Visibility.PinnedScenesKeepTheirRings` pins 64 integer scenes as the old construction built them. Review found the one exception, now fixed: each ray found its rim side by walking forward from the last ray's, right only while the rim's directions rise strictly, and at sight radii of 10 mm and under the rim's truncated vertices repeat angles (at 7 mm it starts (7, 0), (6, 0)), so the walk stopped early or late (3,000 of 3,000 cases differed at 1 mm). Each ray now binary-searches the rim, as the old construction did, and the fuzz finds no difference at any radius. `Visibility.MillimetreRadiiKeepTheirRings` pins rings at 1, 3, 7, and 10 mm, and `Visibility.RayAlongPlusXKeepsItsRing` one with a ray along +x, where the angle order starts.

Machine load: the bench pairs ran back to back, old then new. The viewpoint bench `busy` before (GPU 100%, another session's game) and `idle` after; the base at 20 colonists `idle` before, `busy` between and after; the base at 50 `busy` before, `idle` between and after; the sim bench `idle` before, between and after. Only the 50-colonist base's new run and the sim bench's runs had `idle` on both sides.

| | Before | After |
|---|---|---|
| A build, 3,000 viewpoints in the base, us (mean / p99 / max) | 1,028 to 1,081 / 1,081 to 1,233 / 1,968 to 3,127 | 112 to 116 / 129 to 141 / 178 to 188 |
| A build in the geometry base, 20 colonists (31,658 builds), us | 1,005 / 1,877 / 3,185 | 119 / 189 / 515 |
| Vision's builds per simulated second, 20 colonists | 53.0 ms | 6.3 ms |
| A build in the geometry base, 50 colonists (78,320 builds), us | 933 / 1,155 / 2,144 | 106 / 132 / 388 |
| Vision's builds per simulated second, 50 colonists | 121.7 ms | 13.9 ms |
| The record's cost per simulated second (its sweep polygons), 20 / 50 | 10.9 / 14.1 ms | 6.1 / 8.6 ms |

The sim bench now times `VisionSystem::update` too (`BM_PlayerVisibilityRooms`, 36,000 ticks; vision's whole pass, entities and structures included, not only its builds):

| | Vision tick ms, before | After | Polygons built | Player visibility tick ms (mean), before / after |
|---|---|---|---|---|
| Base, 10, 1x | 0.086 | 0.032 | 19,291 | 0.060 / 0.053 |
| Base, 50, 1x | 0.435 | 0.165 | 95,637 | 0.121 / 0.108 |
| Base, 10, 10x | 0.293 | 0.107 | 68,903 | 0.083 / 0.069 |
| Base, 50, 10x | 1.470 | 0.541 | 345,125 | 0.308 / 0.283 |

Counts (rings, polygons, sweeps) are the same before and after in every row.

**Verdict: about nine times cheaper per build, the same rings.** A build in the base is about 0.11 ms against 1.0, and vision's builds cost 6 and 14 ms per simulated second at 20 and 50 colonists against 53 and 122. What bounds going further: the 209 directions a build, each a ray with its own rim crossing, sort and output; `simplifyRing`, shared code, is a fifth of what is left; and the occluder pairs' crossings, which depend only on the walls, could be kept with the wall set (the index's generation) instead of found per build, saving about 14 us.

### 6.9 Measured: not drawing or loading what is under the black

"Don't load or draw what is under the black: chunks with no seen ground" on Specboard. The river view (0, 20) at the landing, cover on (`perf.mjs capture --no-reveal --no-scroll`), Bob alone and wandering, RelWithDebInfo, one capture each side. The share under black is the black pixels of a screenshot at that zoom.

| Zoom | Under black | Draws | Triangles | Tiles shaded | GPU ms | Tile GPU ms | Scene render ms |
|---|---|---|---|---|---|---|---|
| 3 | 0% | 329 / 342 | 2.88M / 2.88M | 9,216 / 9,216 | 4.01 / 3.67 | 0.46 / 0.46 | 1.15 / 1.28 |
| 1.5 | 0.2% | 407 / 409 | 0.89M / 0.89M | 36,864 / 36,864 | 3.02 / 3.03 | 0.40 / 0.39 | 1.45 / 1.60 |
| 0.75 | 49% | 547 / 500 | 1.08M / 0.68M | 147,456 / 84,258 | 3.64 / 3.21 | 0.36 / 0.23 | 2.05 / 1.96 |
| 0.5 | 74% | 729 / 571 | 2.29M / 0.75M | 331,776 / 91,204 | 4.69 / 3.31 | 0.35 / 0.12 | 2.77 / 1.99 |
| 0.25 | 90% | 193 / 134 | 1.51M / 0.17M | 1,105,920 / 91,204 | 3.10 / 1.07 | 0.32 / 0.04 | 4.43 / 0.89 |

Before / after. Draws and triangles move with Bob's wandering at zooms 3 and 1.5, where the whole view is seen and nothing is culled. Where the frame went before: the uprights were most of the GPU time (1.5M triangles at 0.25, of which 1.3M were under the black), the terrain a tenth of it, and at 0.25 the entity pass 3.9 of the 4.4 ms the scene took on the CPU. Machine load: `idle` before the base capture and `busy` after it (another session's GPU work); `idle` before and after the tip capture. So the tip's numbers are clean and the base's are not a baseline; the counts do not depend on load.

With reveal on the counts are the same both sides (triangles 2.88M, 0.89M, 1.08M, 2.29M, 1.51M at the five zooms), as they should be. Both base captures with reveal on were void under other sessions' load, so the timings there are unconfirmed either way.

Panning from the landing 2 km east at zoom 1 and back, cover on: before, the camera loaded 7 chunks it then drew under black, with frames up to 12 to 17 ms as each row came in; after, it loads none, frames stay at 8.3 ms (idle), and the two camera-only chunks it held round the landing unload once it is far and are not loaded again, since no seen ground lies within reach of them.

Screenshots at fixed views with the sim at speed 0, water frozen, Bob and a room placed by dev verbs, compared pixel by pixel against the same views on `main`: the landing at zooms 3, 1.5, 0.75, a view half over the seen edge, one wholly over unseen ground, Bob standing at the edge with his bright disc reaching past the record, the room, and reveal on at the landing and over unseen ground. Every pixel is the same apart from Bob's own idle animation, the `Chunks:` readout, and the small uprights of 3.4 at zooms 0.5 and 0.25 (12 and 571 pixels). A build that culled everything but the uprights matched `main` at 0.5 and 0.25 exactly, so those pixels come from the upright stream's ordering alone.

The load filter first asked for seen ground in the chunk's own square, with no reach. With Bob's seen edge 2 m short of the border of chunk (1, 0), Bob teleported back to the landing, and the camera taken 4 km east and back, that chunk stayed unloaded: no trees past x = 512 m, and 93,661 pixels of the seen edge differed from before the trip. With the reach (3.9) it loads again on return and the view matches pixel for pixel, apart from a toast. Counts at the river view with reveal off, before / after the reach: 9 / 9 chunks loaded at zooms 0.5 and 0.25, triangles 753,490 / 753,516 and 166,117 / 166,143, so the reach costs nothing measurable there. Dropping the colonists' sight boxes (3.4) changes nothing in these views, since Bob's sight lies inside the landing.

### 6.10 Measured: a patch where many rings overlap

"PatchableMesh patch setup reads every ring over the spot" on Specboard (WOR-867). Split with temporary timers, the slowest patch of the 20-colonist base row (K 318, a 136-vertex piece) was 7.6 ms: 7.1 of it setup, of which 4.7 ms in `groundBoundaries` (342 calls reading 36,628 rings and 857,000 ring edges), 1.8 ms in `groundRingsInBox`'s duplicate scan (5.1 million comparisons) and 0.4 ms finding the rings; the patch proper (closure, arrangement, triangulation, splice) was 0.5 ms. Classifying an edge computed its boundary intervals twice, before and after, each against every edge of every ring whose box met it.

What changed in `PatchableMesh`: the registry holds each ground edge's boundary intervals, so a patch computes only the after; `groundBoundaries` reads another ring through a tree of boxes over its runs of 16 edges, skipping runs clear of the line and counting the crossings of runs behind the edge's start by their ends; the ring grid hands each ring over once, in the order it did. The mesh is the same after every patch. A first comparison (8,000 histories, 264,000 patches) used only rings of 16 corners or fewer, a single leaf of boxes, so it never ran the tree; a review caught that. The second ran 8,000 histories, 192,000 patches, with rings of 17 to 70 corners, beams of many corners, sight-sized pieces of about 136, removals and moves of up to three rings a patch, moves that add or drop a corner, and one history in 200 stacking a few hundred rings over one spot, through main's code and this one: the same full state (vertices, triangles, ids, sources, covers, labels, widths, epochs and query answers) after every patch, every state validating. `PatchableMeshHistory` pins 16 of those histories by hash, and GCC reproduces them.

What it holds: each bounds ring's edge boxes and held intervals took 1.13, 1.34 and 1.35 MB at the end of the 2, 20 and 50 colonist base rows, about 900 to 950 B a ring and 29% of the registry (3.9 to 4.7 MB; the triangles are 0.1 to 0.2 MB), and 391 KB for 1,024 beams against 576 KB of their outlines and samples. Most of it is the per-edge start index of the intervals (4 B an edge); a cut, should it matter, is to hold intervals only for edges that have some.

Both machine-load checks read `idle` around each before-and-after pair below (CPU 2%, GPU 0%), so these are comparable, one run each.

| Base, empty record | Patch per ring, ms (mean / p99 / max), before | After | Record's cost per simulated second, before / after |
|---|---|---|---|
| 2 colonists | 0.61 / 2.29 / 5.24 | 0.34 / 1.00 / 2.06 | 6.56 / 6.03 ms |
| 20 colonists | 0.42 / 1.79 / 7.29 | 0.28 / 0.90 / 2.81 | 10.22 / 9.88 ms |
| 50 colonists | 0.35 / 1.46 / 3.22 | 0.24 / 0.80 / 1.73 | 13.74 / 13.49 ms |

Rings registered, live triangles and every other count are the same before and after, and every run validated clean. The slowest patch is now 1.7 to 2.8 ms. The record's cost per second barely moves because patches were a small part of it; the worst tick was what they set.

The sim bench, `PlayerVisibilitySystem::update` alone, 36,000 ticks, same rings and pending counts before and after:

| | Tick ms (mean / p99 / max), before | After |
|---|---|---|
| Base, 10, 1x | 0.058 / 0.85 / 6.5 | 0.049 / 0.65 / 2.6 |
| Base, 50, 1x | 0.114 / 0.84 / 3.3 | 0.109 / 0.71 / 2.4 |
| Base, 10, 10x | 0.082 / 0.56 / 6.5 | 0.080 / 0.49 / 3.1 |
| Base, 50, 10x | 0.304 / 1.21 / 5.7 | 0.297 / 1.13 / 3.4 |

`BM_PatchOverRings` (`PatchableMesh.bench.cpp`) puts K rings over one spot and patches a small ring where their union ends, at 16 places. Beams are thin wedges through a 1 m gap, every one of them passing the spot:

| K | Rings over the patch | Patch ms, before (mean / max) | After | Adding the K rings, before / after |
|---|---|---|---|---|
| 16 | 10 | 0.48 / 0.75 | 0.42 / 0.65 | 7 / 6 ms |
| 64 | 36 | 0.82 / 1.97 | 0.39 / 1.12 | 72 / 43 ms |
| 256 | 107 | 7.2 / 18.0 | 1.17 / 4.83 | 3.6 / 1.3 s |
| 1,024 | 375 | 257 / 581 | 7.2 / 36.1 | 276 / 55 s |

The quadratic term is gone, but a beam patch's setup still grows with the rings over the spot, since every beam passes every edge near the gap and each classified edge reads each of them (about 50 to 100 ns a ring now); 16-sided limits round a walk grow far less (0.44 against 0.34 ms at K 1,024, 73 over the patch). Bounding it further needs fewer rings over a spot: registry compaction, dropping or merging rings the union no longer needs, which would change edge sources and so the mesh's provenance, and is not built.

### 6.11 Measured: the record in forest and the soft cover

With sight softened ([Sight Softening](./sight-softening.md) 12), RelWithDebInfo, at the start values, one run each. The record's times were taken with the machine idle before and after the run. The cover's were taken with the machine idle before the run and not checked after it, so they are not a baseline. Counts do not depend on load.

The record in the landing's forest, `BM_SightForestScheduler` and `BM_SightForestWalk` (`SightForest.bench.cpp`, gone since with the flat record) on `SeenArea`, 50 colonists walking, against the plain sight disc with no forest on the same walk and the same scheduler:

| | 1x | 10x |
|---|---|---|
| Mean record tick, ms | 0.79 against 0.24 | 1.04 against 0.44 |
| Worst record tick, ms | 9.45 against 2.40 | 8.33 against 3.55 |
| Queue at its peak | 36 against 50 | 283 against 52 |
| K where registered, mean / most | 51.5 / 248 against 11.7 / 60 | 19.8 / 100 against 10.4 / 60 |

At 1x the patches carry 0.31 ms of the 0.55 ms forest adds to the mean tick: forest registers 6.2 times the pieces (21,563 against 3,466), each among more rings. At 10x the walkers' feeds and the covered tests carry 0.44 of the 0.60 ms. The slowest 1x ticks keep 3.5 to 4.5 ms of tests, cuts, feeds, and widths with no patch at all, so no budget inside the record's scheduler holds the worst tick under 5 ms. Sight-softening.md 12.1 has the walk, the counts at 10 colonists, and the phases.

The cover's CPU time a frame, building and uploading every colonist's feather and drawn shadows, at the landing in the game with vsync off, read from `/api/state?what=cover`:

| Colonists in view | 1x, ms | 10x, ms |
|---|---|---|
| 1 walking | 0.65 | 1.0 |
| 10 walking | 1.7 | 2.0 |
| 50 walking | 5.2 | 5.5 |
| 50 standing | 0.2 | |

At 50 walking, 1.7 ms of it is uploads (36 meshes a frame, most of them feathers and bands) and 1.8 ms `drawnVisible`; at 1 walking about 0.6 ms is his feather and bands going up. A soft body takes 15 triangles at the landing on average, a colonist 2,300 to 2,700. The longest wait of a due ring of soft bodies averages 0.6 frames (6 at most) at 1x and 6 frames (14 at most) at 10x, and the most a ring left due has turned past its cadence is 0 at 1x and 3 degrees at 10x.

The pending cut at the record's edge, by counts on the null backend, colonists 1.2 m apart walking 2 m/s out of the landing into unexplored ground: 1 walking 0.06 ms a frame, 10 walking 0.66 ms, 50 walking 6.2 ms, 50 at the edge with 1 walking 2.9 ms.

## 7. Build steps

Each step was its own PR with its own done line. All are built: step 7 is PR 378, on main; steps 3 and 3a are PRs 386 and 392, step 4 is 388, step 5 is 389, step 6 is 390, and step 8 is 391, which carries those six.

0. **Masks in salal.** As 3.5. Built. Done: a tagged salal with a sandbox demo of the two masked fills; worldsim's pin moves to it.
1. **Prove the basis.** Benches of a second `PatchableMesh` used as the record, as section 6 lists. Built. Done: numbers in this document; a decision on wrapper against an upkeep-off option; a no-go sends the record's form back to Kevin before anything else is built.
2. **One sight-shape accessor.** `VisionSystem` gives centre, radius, optional polygon, and rebuild counter in one call; `VisionOverlay` uses it and draws outdoor sight. Built. Done: the old accessor is gone; the overlay shows discs outdoors.
3. **The record.** `SeenArea` and `PlayerVisibilitySystem`: legs, indoor polygons, the landing, the budget, the queries; then (step 3a) skirt plus frontier pieces and seen walls in the record. Built. Done: unit tests for a straight walk (one ring), a turn, a jump (no bridge), a covered leg (nothing registered), a doorway, the landing; a sim test that after a long walk every seen point is on the mesh and the record never lost ground.
4. **The cover.** The renderer of 3.4, the reveal verb, the state view, and reveal in `scripts/perf`. Needs steps 0 and 3. Built. Done: the three areas show in the game; the capture of section 6; `Perf:` line in the PR.
5. **Input.** The rows of 3.7. Built. Done: a unit test per row; a right-click into the black walks the colonist to the edge.
6. **Movers shown only while visible.** The filter and the selection rule. Built. Done: a test with a mover that is not a colonist, absent from the render data out of sight and present in it.
7. **Landing memory.** As 3.8. Built. Done: a test that a crew member knows a thing 100 m from the drop at tick 0, and a count of entries against the cap on a dense landing.
8. **Tests and docs.** Built. Scenarios 09, 11, 13 updated; scenario 14 added and run; the nav document's notes on player visibility (1.1 and 4.11) brought up to date.

## 8. Not in the first build

- **The last-seen record** for seen things (rule 13, 3.6).
- The style pass: a textured or stylised cover, desaturation, a reveal animation. "Visual design: the look of unexplored and seen areas" on Specboard is that pass and does not gate the build. Soft edges (rule 26) are [Sight Softening](./sight-softening.md)'s.
- Vegetation thinning sight (rules 23 to 25), specified in [Sight Softening](./sight-softening.md). Its prototype is "Prototype: sight ray casting across the nav mesh with tree attenuation, measure perf" on Specboard.
- **The seen area on a map** (Minimap epic).
- **Saving** the record (3.11).
- **Smooth shadow edges.** With walls in sight the rim of the lit area moves with the colonist over seen ground and the seen edge past a shadow steps by at most about 0.1 m (3.3, 3.4), but the shadow edges of the lit area, and its far edge ahead of him in ground nobody has seen, still step with vision's 0.5 m rebuilds.
- **More than one player faction.**

## 9. Open questions

None blocks the build.

1. Should a move order into the black carry on as ground opens? Today's answer is no (3.7); it waits on route planning past meshed ground.
2. Does a tall thing on seen ground show whole where it reaches over unseen ground? Today it is cut at the edge. A style-pass question.

## 10. Decisions log

1. 2026-11-11, Kevin: the name is player visibility; only colonists reveal; the camera never does. (Rules 1 to 5.)
2. 2026-11-12, Kevin, during the nav work: no move orders to unseen area; placement only in the viewable area; the landing sees 150 m. (Rules 6 to 8.)
3. 2026-11-13, round 1: a separate record; an exact polygon union, chosen over a recommended fine raster; "viewable" means seen for moves and placement; nav's area is the "meshed area". (Rules 9, 10, 12.)
4. 2026-11-13, Kevin, unprompted: "everything data wise we do is vector, NO RASTER. if we want smooth edges or pixel effects we'll do that later in a style pass, for v1 I just want hard vector edges." That removed the earlier draft's 1 m bit raster and its blurred mask composite. (Rules 10, 11.)
5. 2026-11-13, round 2: last seen is the rule and is built later; free pan, chosen over a recommended clamp to the seen bounds; a move order into unseen ground walks to the seen edge, chosen over a recommended refusal cue; the minimap is left to its epic, chosen over drawing the seen area on it now. (Rules 13, 14, 15, 20.)
6. 2026-11-13, round 3: the seen area never shrinks; the landing crew knows the landing area; a reveal toggle, with perf captures run revealed; the cover is drawn by stencil in salal. (Rules 16 to 19.)
7. 2026-11-13, in writing this, the author proposed: legs in place of a disc per step, the two radii, pending shapes counting as seen, the one-order reading of rule 15, and the first build not waiting on the visual design or the attenuation prototype. Kevin, the same day: "They stand."
8. 2026-11-13, the salal API. A first version exposed the stencil (`setMask` with write and test modes, a value, a compare). Kevin: "this API is awful. rejected. we follow css naming and best practices. propose how we can follow mask and mask-composite." A `pushMask` and `popMask` scope was next: "push/pop arn't in the css language". The third, `mask` as a property of a draw with layers of `mask-image` and `mask-composite`, went to two reviewers at his request, who checked it against the CSS Masking spec and salal's docs; their changes (the property on the draw's args, shapes named as an SVG mask's content, the two fills reordered so neither needs a nested mask, only what the cover uses built) are in what he approved: "Yes, build it". (Rule 19, 3.4, 3.5.)
9. 2026-11-13, Kevin, on a `P::` namespace alias: "our guidelines should specifically say to always use human readable variable names". The rule is in both repos' standards; the code in this document follows it.
10. 2026-11-13, after two bench rounds on indoor shapes failed (6.2, 6.3), Kevin, offered a skirt, a union with no ring registry, or a coarser indoor rule: "Try the skirt." Outcome (6.4): with frontier pieces the skirt stops the ring runaway at 2, 20 and 50 colonists; with whole polygons it does not. (Rule 21.)
11. 2026-11-13, Kevin, asked "Should a wall a colonist has seen count as seen ground, so its footprint joins the record?": "Yes, walls join." Otherwise every wall is a hole in the record, drawn black inside rooms the player has seen, and the record's edge runs round every wall, which made each covered test near a building read all of it (6.4). With footprints in, that test fell from 0.4 to 0.7 ms to 15 us (6.6). (Rule 22.)
12. 2026-11-13, "The seen area's edge is stepped near walls" on Specboard: in the game the seen edge beyond a building's shadow was a sawtooth of half-metre teeth, polygons built 0.5 m apart, and the lit area jumped in 0.5 m steps indoors. The brief: build vision's polygon a rebuild step long and hold what vision decides to the true radius (3.2); cut each leg's capsule to it and register that; cut the bright shape to the disc round where he stands (3.4). In review the teeth were found to be at the far end of each shadowed wedge, where a capsule's end cap is a rim arc too, and the in-game check showed the capsule cut did not remove them: registered, the cut also overshot the true edge at a widening shadow. So the record went back to vision's polygons at sight and gained the sweep (3.3), polygons 0.1 m apart on a walk that is opening ground; the cut leg was kept as the open, pending shape that the smooth bright rim is cut from. Joining consecutive shadow tips with a chord was the other option offered and was not built: it would register long sliver rings, the shape of the mesh's known validate failure.
13. 2026-11-13, the cost pass on that change (6.7): the pending open leg cut to the polygon held ground near its far end that the walls hid from where he stood, so it could go from tinted back to black when the leg ended, against rule 16, and recutting it every frame was two thirds of the tick. It was removed, and the bright shape is cut to vision's polygon, its overreach ahead of him hidden by the unseen fill. Sweep points are held in by an inset so they stop registering slivers at rim vertices, a sweep polygon skips the covered test's exact fallback, and pieces register one a tick.
14. 2026-11-16, Kevin's brief: "we currently have hard edges on the sight cones, and visibilty edges, which we need to soften greatly ... to be less ... precise." After a design canvas comparing sight models and edge treatments: "lets go with C + 2". C is a wide eye plus a sight budget and 2 is feathered edges as vector geometry, in the author's wording. (Rules 24, 26.)
15. 2026-11-16, question rounds and reviews of three drafts. Kevin's words, on what affects sight: "collidable objects. this needs to use the true collision map (minus movers) not bound to an arbitrary list." To another session, on walls: "Note, the shadows start at the wall center, not the wall edge, which is wrong." and "the wall fill is essentially always unseeable, its opaque." On classes of thing: "shouldn't things be on a scale, not on/off so they never "flip" but would grow as they walk?" On walls: "Need to fix the wall. The whole wall body is opaque. It's a rectangle, not a line." On a tiny wall: "The tiny wall should have a shadow that collapses behind it. That's why we need to soften the ray. It would be triangular, softened. Will be barely noticeable really" On keeping things in the way shortening how far a colonist sees: "Keep it. I like the idea what you can't see deep into the forest." The options he picked, in the author's wording: the feather inside the brighter area; one sight shape for colonist knowledge and player visibility; alpha mask layers in salal; the tapering shadows and fins drawn on the cover while the sim shape stays simple, the drawing able only to show ground darker than its true state; one object's effect on range capped at a small amount and several adding up to a floor; a drawn shadow's strength scaled by the thing's width. The author's proposals, each unconfirmed, are listed in [Sight Softening](./sight-softening.md) 15. (Rules 23 to 27.)
16. 2026-11-16, shown three pictures of how a thing's kind is decided (one wide ray, walls seen through; one narrow ray, every trunk a hard wedge; size deciding once per thing): "we've come away from where the trees and other smaller objects just pull the circle edge in and don't cast themselves." and "but the recommended approach is close to what we want, and by the time we edge blur that back, the trunks will barely have any shadow". The option taken, in the orchestrator's wording: size decides, once per thing, small things always casting the soft triangle, real walls and big rocks always opaque with soft edges, and nothing ever changing kind. (Rule 24.)

## Related documents

- [Vision Architecture](./vision-architecture.md): sight shapes, walls, doors and windows
- [Sight Softening](./sight-softening.md): what affects sight, the soft ray and its drawn shadows, forest depth, and the feathered cover
- [Nav Mesh: One Mesh, Variable Resolution](./nav-mesh-variable-resolution.md): the meshed area, rules 17, 27, 35, and 39 to 42
- [Memory System](../design/game-systems/colonists/memory.md): what colonists know
- [Game Overview](../design/game-overview.md): the design goal
- [Testing](../testing/README.md): scenarios and the perf rule
