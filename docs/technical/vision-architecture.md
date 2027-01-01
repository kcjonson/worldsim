# Vision and line of sight: technical architecture

**Status:** Partly built. Wall occlusion, visibility polygons with the outdoor fast path and per-observer caching, one `sightShape` accessor for an observer's sight in both cases, structure-as-observable discovery, stale-memory reconciliation, and doors and windows ship in `VisionSystem` and `libs/geometry/visibility`. Witnessing and a `canSee` query for the AI are not built, and player visibility is a separate epic (D5). What stops sight is vision's own, built from the same construction graph nav reads, not one index both consume (D1): `vision::globe::WallSight` (`libs/sim/vision/globe/`), which keeps each structure in its own frame, over `geometry::globe::SightBodies`, which holds walls and placed things together. The two differ at windows: a door is a gap for sight and movement, with a shut door's leaf in it for sight (D7), and a window a gap for sight only, where nav keeps the wall band solid.
**Created:** 2026-06-12
**Companion to:** [Pathfinding Architecture](./pathfinding-architecture.md) (shared geometry substrate; vision is belief's write path)

How agents see: wall occlusion, windows, discovery, witnessing, and player visibility, on the same vector-geometry substrate pathfinding uses. Vision and navigation read one construction graph, which is why they're specified as companions.

---

## 1. Requirements

1. **Belief's write path.** Memory is only ever written by observation ([Memory System](../design/game-systems/colonists/memory.md)); vision is where discovery, witnessing, and stale-memory reconciliation actually happen. Belief-filtered navigation is only as honest as this system.
2. **Occlusion.** Walls block sight. Windows pass sight while blocking movement (the designed security tradeoff). An open door passes sight and a closed one blocks it ([Doors](./doors.md)).
3. **Player visibility is a design goal.** "Areas not visible to the character are hidden" ([Game Overview](../design/game-overview.md)). The same data that feeds simulation must be drawable as the player's visible, seen, and unseen areas ([Player Visibility](./player-visibility.md)) and the per-colonist memory debug overlay.
4. **Scale.** Dozens of observers, hundreds of candidate entities in radius, already throttled to every third update each. The outdoor case (no occluders anywhere near) is the overwhelmingly common one and must stay as cheap as today's radius query.
5. **Vector-native.** Occluders are exact segments from the construction graph; no raster visibility grid.
6. **Many consumers.** Memory/belief discovery, player visibility rendering, technology discovery (proximity-triggered, already designed against VisionSystem), and one-off AI queries ("can this raider see that colonist?").
7. **Determinism** (multiplayer future) and TimeSystem speed tolerance, same as everything else.

## 2. Current State

Each observer looks every 3 updates (0.15 s of play, `vision::kSightPassUpdates`; [Main Loop Timing](./main-loop-timing.md)), which is his pass, and they take turns, so that about a third of them look in each update. One who comes or wakes looks at once, and from then on in the turn that had the fewest. `VisionSystem::lastPassAt` is the time by which everybody awake has looked since, the earliest of their last looks. Per observer `VisionSystem` (priority 45) queries the wall occluders within `memory.sightRadius` (default 30 m, `libs/sim/ecs/components/Memory.h`) plus `VisionSystem::kSightRebuildStepMm` (0.5 m) from `WallSight`. With none near (the outdoor fast path) his sight is the circle, and what is in it is found as below. With walls near it builds a visibility polygon (`geometry::computeVisibilityPolygon`) out to sight plus that step, cached per observer and rebuilt when the observer moves more than the step, the wall set changes, or a door it met opens or shuts, and admits only candidates inside it and within sight of where he stands (player-visibility.md 3.2). Walls and openings the polygon touches enter memory as seen structures, and a remembered entity in view (in his sight shape) that is no longer there is forgotten. Placed rings in sight shorten his range as forest depth, and every candidate is also tested against the forest shape of his sight placed where he stands, the sight polygon where nothing is in sight ([Sight Softening](./sight-softening.md) 4, 5). Windows and open doors are gaps in the occluders, and a shut door whose type isn't `transparentToSight` fills its gap (D7). `geometry::hasLineOfSight` exists for an AI `canSee` query, which isn't built; only tests call it. `VisionSystem::sightShape(observer)` returns the centre, radius, the build's path, the polygon (null off the polygon path), and the 64 ranges of the build's forest shape from the observer's last pass, with a revision that changes each time the polygon is rebuilt or dropped. Before this epic there was no occlusion: colonists saw through walls.

## 3. Architecture Decisions

### D1: Sight bodies: one perception substrate, three consumers

A spatial index over the planet (`geometry::globe::SightBodies`) of **occluder segments**, by the body they belong to, with the structure's ids beside them (`vision::globe::WallSight`): the edges of the built walls' outline (`geometry::wallPiecesAndOutline`, the shape the wall drawing outlines: both faces, end caps, junctions, and the jambs of each gap), so sight stops at a wall's near face and the band itself is never in sight, and the built openings, each with its id and its two faces. An opening whose type is `transparentToSight` is a gap in the outline, and so is every door, whose leaf is a body of its own while it is shut (D7). A wall is seen when one of its outline edges bounds or crosses the visibility polygon. An opening is seen when the stretch of either wall face across it is: a door or window by its gap's mouth, which an eye at a steep angle sees though every ray through the gap ends on the far jamb, and an opaque opening or a shut door by its face, from either side. Each visibility polygon is built from the occluders that face its eye: back faces are left out when the eye is outside the solid, not on or within a millimetre of an occluder's line, and no occluder in range crosses or touches another (overlapping bands), where edges of one outline meeting end to end are exempt, and so is a shut leaf in its jambs, which runs into them on purpose and has no face of its own inside them that a ray could reach first (`SightBody::letInto`). The polygon is the same from fewer edges, to within the millimetre snapping of its vertices. Fed by the construction contract's publication (the same one navigation consumes); terrain blockers (water has no sight implication, but future cliffs would) slot in the same way.

This is the shared architecture: **navigation** reads it as obstacles, **vision** reads it as occluders, **steering** reads it for distance/clearance/context rays (the perception layer from the pathfinding spec's ray-marching verdict). One index, one version counter, no drift between what blocks movement and what blocks sight — they're the same segments with per-consumer flags.

### D2: Visibility polygons, not per-entity rays

Per observer, per vision tick: gather occluder segments within sight radius; if none (**the outdoor fast path, most observers most of the time**), visibility is the sight circle and the system behaves exactly as today. Otherwise, build the **visibility polygon**: the classic rotational sweep over occluder endpoints, clipped to the sight circle — O(n log n) in occluder endpoints, and n near a base interior is dozens, not thousands. Candidate entities then test point-in-visibility-polygon, which is cheap enough to keep the existing candidate volumes.

Why polygons instead of casting a ray per candidate: the polygon is built once per observer and amortizes across all candidates, and it is *also* the player visibility mask (D5) and the debug overlay, three consumers for one computation. Per-entity LOS rays remain available as one-off queries for the AI (targeted checks between two specific agents), using the same index.

This is settled technique in 2D games: Red Blob's visibility article is the canonical construction ([2d visibility](https://www.redblobgames.com/articles/visibility/)); Monaco built an entire game on visibility polygons as both mechanic and signature look; Among Us ships the same idea. Roguelike shadowcasting is the grid ancestor; we sweep exact segments instead because the world is vector.

### D3: Caching and invalidation

The visibility polygon is cached per observer and recomputed only when: the observer has moved more than a threshold (~0.5 m) since the cached build, the structure version changed within their radius (something was built or demolished nearby), or the cache is older than the vision throttle allows. Stationary colonists working indoors — the common indoor case — pay for one polygon, then reuse it.

A door that opens or shuts moves neither the walls' generation nor `ConstructionWorld::version()`. Each build keeps the doors its hard polygon met, before forest thins it, with each one's revision, and a pass asks a new look only of those one of whose doors has moved since. Looks that only a door asks for are taken nearest to the door first, `VisionSystem::kDoorLooksPerUpdate` (6) an update, past the next pass when they are many, and those of an earlier pass before a later one's; until his turn, which in a crowd of 50 is up to 9 updates off, an observer goes by the look he has, and at each pass still takes in what that look holds. His new look counts for `lastPassAt`, which is what a door waits for before it shuts, once he has taken in what it holds in his own turn.

### D4: Discovery semantics

- **Entities:** in radius AND in the visibility polygon → written to Memory (the existing flow, now honest).
- **Structures are observables, not just occluders.** A wall segment or opening that bounds or intersects the visibility polygon is *seen*: its structure ID enters memory with observed state. A face bounds the polygon where a side of it runs within 2 mm of the face, across 4 mm or more of the view: the hits along a face are rounded, so the polygon can stop short of it all the way. Seeing any of a wall, its end alone included, means knowing that segment exists; it says nothing about what's behind it, nor about a door or window in it: an opening is known only once it is itself seen or touched, however much of its wall is. Discovery granularity = segment/opening ID, matching belief filtering exactly.
- **Witnessing** (memory design: Bob sees Alice harvest the bush): state-change events apply to every observer whose cached polygon contains the event location — event-driven, no rescans.
- **Reconciliation:** an entity whose remembered position falls inside the current polygon but which isn't there anymore is the stale-memory moment — the entry invalidates, tasks fail gracefully, belief replans trigger. Vision is where "memory can be wrong" gets corrected, so this check lives here, not in the task system.

**A look asks only about what could be new or gone** (`LookList`, one per observer):

- The plants and shore points near him that he doesn't know, out to his sight and 4 m more (`VisionSystem::kGatherStepMeters`), whatever hides them. A look tests these alone, and one he comes to know leaves the list. It is gathered again when his sight would reach past it, when the ground or what is placed in a chunk near him changes, and when he has forgotten something in it.
- The things he remembers within the same reach that no placed one answers for: piles, furniture, and plants since removed. Only these can turn out to be gone, so only these are looked for. Every other stands in its chunk's index until a removal says otherwise. Sight reads the removals once a pass, for everybody (`PlacementExecutor::followRemovals`), and a plant felled out of his sight waits here until he sees the spot.
- Gathering sorts all he remembers within reach into what stands placed and what doesn't. It is done as well when a chunk's index has changed in a way the removals don't explain (placed again, unloaded, or with something grown in it), and when his memory's log of changes no longer reaches back to his last look. What lies farther off waits until he comes near.

What he learns and forgets by a list follows from memory and the ground, so the checksum leaves the lists out. When one is gathered also decides the order his memories age in, which the checksum does cover, so a save has to keep where each was gathered. Things in the ECS (piles, furniture, movers) are still all asked about at each look.

### D5: Player visibility and overlays are the same polygons, rendered

Player visibility (three areas: unseen, seen, and visible now) is specified in [Player Visibility](./player-visibility.md). It reads each player colonist's sight shape from this system, the forest shape outdoors and the polygon the opaque bodies leave cut by it where they are near, and computes no sight of its own. The area seen so far is an exact polygon union of those shapes, kept apart from the nav mesh, and the cover is drawn as hard-edged vector fills through the stencil buffer. No mask texture and no raster: the paragraph this one replaces proposed both (Historical Addendum). The per-colonist **memory debug overlay** (memory design doc) can draw from the same shapes scoped to one observer. The vision debug overlay (V in game, `VisionOverlay`) draws each observer's `sightShape`, the forest shape and the hard polygon in two colours, his sight bodies by kind, and the soft ray's width at the build (sight-softening.md 5.2).

Simulation stays CPU-side and analytic; rendering consumes the shapes.

### D6: Sight model

360-degree vision, radius per species from config (colonist default 30 m). No facing cone: cones arrive if stealth mechanics want them, and nothing here precludes them (the polygon clips to a wedge instead of a circle). Occluders are the collidable bodies of the collision map less movers: a wall by its whole band outline, and a placed thing by the ring nav holds for it. Each body's kind is fixed by its own size. An opaque body (a wall, a tall placed body) casts its exact shadow, so sight ends at its near face, and its shadow's edges are drawn soft; a soft body (a tree, a wall stub) casts none in the sim and a faint shadow that collapses behind it on the cover. Placed things also shorten range by their density in each direction, so a forest limits how far a colonist sees, and the outdoor sight shape is convex ([Sight Softening](./sight-softening.md)). Future modifiers, all config-shaped: night and light level, weather, concealment.

One assumption to not bake in: sight symmetry. With circles-and-walls, A-sees-B equals B-sees-A; cones and concealment break that later. Belief and AI code should always ask directionally.

### D7: Opening transparency

| Opening state | Sight | Movement |
|---------------|-------|----------|
| Open door | passes | passes |
| Closed door | blocked, unless its type is transparent | passes, since it opens for the walker |
| Door locked closed | blocked, unless its type is transparent | blocked |
| Window | passes | blocked |
| Wall segment | blocked | blocked |

Transparency is a flag on the opening's construction definition (`transparentToSight`): whether sight passes when the opening is closed. The wall's sight outline is cut at every built opening that has it and at every built door. A shut door without it is an opaque body of its own, whatever its size (`WallSight::setOpenDoors`): the opening's stretch of the wall at the wall's whole thickness, run 5 mm into each jamb so that no line slips between them. So opening one works out no outline again ([Doors](./doors.md) section 4).

## 4. Consumers and Contracts

| Consumer | What it reads | Contract |
|----------|---------------|----------|
| Memory/belief | discovery + witnessing + reconciliation events | structure IDs match belief filtering's IDs (same construction publication) |
| Belief replanning | discovery events | a discovered structure intersecting an agent's path corridor triggers replan (pathfinding section 5) |
| Player visibility / overlays | polygon set per faction/observer | render-side, read-only |
| Technology discovery | proximity + visibility of trigger entities | already designed against VisionSystem; gains occlusion for free |
| AI one-off queries | `canSee(observer, target)` ray | same index, no polygon needed |

## 5. Performance Model

The work scales with occluder density around observers, not world size. Outdoors: zero occluders, fast path, the pre-occlusion cost. Indoors: a polygon build, cached while stationary, shared across all candidates and the visibility mask. A build sorts its candidate directions (rim vertices, occluder endpoints, rim and occluder crossings, about 200 in an eight-room base) and casts one ray per direction; each ray reads only the occluders whose angular cone holds it, nearest first, and stops once the rest lie past its hits, so it costs about 0.11 ms with some 150 wall faces in range, against 1.0 ms when every ray read every occluder ([Player Visibility](./player-visibility.md) 6.8). Witnessing is event-driven. The 5-frame throttle stays; structure-change invalidation piggybacks the existing version counter. Validate with the perf tooling during implementation; the budget hypothesis is that vision stays unmeasurable next to rendering.

## 6. Phasing

Two separately planned pieces, deliberately:

**Vision System epic (near-term).** Must land with or before the navigation epic's P4 — belief filtering is hollow without it:

1. GeometryIndex (shared with nav's obstacle publication — build once, both consume)
2. Visibility polygon construction + outdoor fast path + caching
3. Discovery/witnessing/reconciliation rewired through the polygon
4. Window transparency, structure-as-observable discovery

**Player visibility (later, separate epic).** Drawing the player's visible, seen, and unseen areas, and the memory debug overlay, ship on their own schedule under the Specboard epic "Player visibility: unexplored areas (visible, seen, unseen)", specified in [Player Visibility](./player-visibility.md). The sight shapes they need fall out of the vision epic; that spec adds one accessor here that gives an observer's shape outdoors and indoors alike.

## 7. Risks

1. **Polygon robustness.** Rotational sweeps have the usual endpoint/collinearity edge cases; same integer-coordinate substrate and test-first discipline as the rest of `libs/geometry`.
2. **Dense-base cost.** Many observers among many segments; mitigations are the cache (stationary observers), the version-gated invalidation, and if needed a coarser shared-occluder-set partition per room. Measure before optimizing.
3. **Two-truths drift.** Vision occluders and nav obstacles must derive from the same construction publication. Both reading `ConstructionWorld` is the guarantee; don't let another source grow.
4. **Behavioral surprise.** Honest vision makes colonists *worse* at noticing things than players are used to (a colonist indoors no longer sees the berry bush outside the wall). That's the point, but expect tuning pressure on sight radii and memory-sharing cadence once it lands.
5. **Determinism.** Sweep ordering and event application order must be stable; no iteration-order dependence.

## 8. Related Documents

- [Pathfinding Architecture](./pathfinding-architecture.md) — belief filtering (the consumer that forced this), shared perception substrate
- [Memory System](../design/game-systems/colonists/memory.md) — what observation writes, snapshot semantics, navigation states UI
- [Building & Construction Architecture](./building-construction-architecture.md) — the structure publication (IDs, transparency) `WallSight` takes in
- [Technology Discovery](../design/game-systems/colonists/technology-discovery.md) — proximity-triggered discovery riding this system
- [Game Overview](../design/game-overview.md): player visibility as a design goal
- [Doors](./doors.md): open, closed, and locked doors, and what sight reads of them
- [Player Visibility](./player-visibility.md): the seen record, the cover, and what the player can click

## Historical Addendum

D5 as written on 2026-06-12, replaced on 2026-11-13 by [Player Visibility](./player-visibility.md). Its mask texture and coarse explored mask were dropped: all data in this game is vector.

> Player visibility (three states: unexplored, seen but not visible now (dimmed), visible now) renders from the union of the player faction's visibility polygons: triangulate each (they're star-shaped from the observer, so a fan), rasterize additively into a mask texture (`RenderTarget` exists), sample the mask in the terrain/entity passes. Seen-ever state accumulates into a persistent coarse mask.
>
> The player-facing design (what dimming looks like, whether structures stay visible once seen, minimap interaction) belongs to the Specboard epic "Player visibility: unexplored areas (visible, seen, unseen)"; this doc only establishes that the data comes for free.
