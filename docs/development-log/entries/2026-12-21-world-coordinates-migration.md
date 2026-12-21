# 2026-12-21: World coordinates migration, steps 1 to 18

## Summary

A place in the world is now a world point, a sheet and two 64-bit integers of nanometres, and every system computes on offsets between points or in a frame anchored near what it works on, so a colony on the far side of the planet behaves to the bit as one at the landing does. The game runs on the planet-fixed main sheet, which wraps east to west and ends at the join lines at 60 degrees, and owned things hold their chunks loaded and simulated wherever they are. Steps 1 to 18 of the spec's migration order landed between 2026-12-14 and 2026-12-21 in about 50 PRs (#686 to #782); step 19, the polar caps, is later work.

## Details

The spec is the design and its Decisions section the record of why; the layout is decision 14, the point type 15, the sheet constants 16 and 28, and the side-by-side play frame 22.

- **Types (step 1, #686).** `Sheet`, `WorldGrid`, `WorldPoint`, `PointRing`, `Frame` and the test helpers in `libs/world`, tested on a small wrapping sheet and on the landing-laid one. `ChunkCoordinate` gained its sheet.
- **Positions (step 2, #696).** `ecs::Location` became the truth, every position written through one function, with the old float `ecs::Position` kept equal by a per-tick debug check until step 16.
- **Readers (steps 3 to 13).** Movement, physics and collision (#702); decisions, tasks, actions and remembered places (#710); the placed-entity index on `WorldGrid` cells (#722, which also stopped placement reading its neighbours' indexes, decision 31); camera and pointer (#703); renderers in a render frame at the camera's chunk, one chunk-relative cache per change (#714, #715, #717 to #720); tile-pass noise from CPU lattice origins (#708); dev verbs as an anchor plus an offset (#707); the drawing tools in a frame at the pointer (#712); nav's design pass, start-relative search, periodic mesh and point book-keeping (#711, #713, #716, #721); construction and terrain rings as points and chunk-frame rings (#724 to #726); and generation called through the grid with its output pinned bit for bit (#704, #705, #706, #709).
- **Visibility (step 14, #727)** moved in its owner's change, with the seen record kept as one mesh in sheet millimetres (decision 32).
- **Deletions (steps 15 and 16, #728 to #733).** The place key took its point form and became the exact decimetre cell and definition (decision 34); `ecs::Position`, `WorldPosition`, chunk arithmetic, the float camera accessors, nav's float conversions and the play frame went, gated by the whole game translated 10,000 km.
- **The main sheet (step 17, #734 to #766, then #773).** Placement keyed per candidate with chunk-local micrometre storage (decision 37), terrain built in the chunk's frame, nav, routes and sight given the sheet's period, landing refused past the join lines, and the flip itself (#761) with the whole-game gate astride the seam meridian (#763). The quickstart planet went to n=4096 (decision 38). Quick Start's recorded landing and the scenarios on it were re-recorded in #773.
- **Holds (step 18, #769, #770, #776 to #782).** Chunk work on one bounded, aging job queue (#770, decision 39); per-chunk memory accounting and the chunks view (#769); ground-ready and placed as two states with changes as events (#776); counted holds by kind, the camera's View hold, and no per-frame unload walk (#777); buildings, sites, furniture and crates holding through `ecs::ChunkHolder` (#780); ground and entity drawing following the view, with baking on view entry and drop on leaving the trail (#778, #779); held chunks by kind in the view and the held-places scenario (#781); and the measurements below (#782). Render tiles stay with the hold since the sim reads them (decision 40).

Measured memory per held, off-screen chunk (section 9 has the method and the rest of the table):

| Chunk | Held CPU (MB) |
|---|---|
| Dry forest | 6.0 |
| Forest on water | 6.0 |
| Grassland | 22.4 |
| Desert | 3.2 |

Nothing is kept on the GPU off screen. 200 places, about 800 chunks, come to 2.5 to 18 GB of held CPU; managing that is separate later work (decision 26).

## Related Documentation

- [World coordinates](../../technical/world-coordinates.md), sections 9 and 13 and the Decisions
- [Chunk Management System](../../technical/chunk-management-system.md)
- [Nav Mesh: One Mesh, Variable Resolution](../../technical/nav-mesh-variable-resolution.md)
- [Player Visibility](../../technical/player-visibility.md)

## Next Steps

- Step 19, the polar caps: cap sheets, crossing the join lines, and the join's design. Its own body of work.
- The final frame-time pass over the whole migration, against baseline 783e20c6c, with 0, 50 and 200 held desert chunks. Not yet timed.
- Re-record the regression items the 4096 Quick Start landing can't reproduce: the wadeable creek items and the cleared-bush pair.
- The navigation bench segfaults before its first run, because a static obstacle field reads the world grid before one is installed.
- The dev spawn on unloaded ground refuses; it should hold the chunk and wait for the ground.
- Placed entities heap-allocate their def name; interning it would cut most of a grassland chunk's index.
