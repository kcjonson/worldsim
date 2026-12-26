# 2026-12-25 - The game plays on a round planet

## Summary

The flat map is gone. The game used to unroll the planet onto one sheet of square chunks, stretched toward the poles and joined where its sides met. Now everything stands at a place on the globe itself: ground, plants, colonists, buildings, routes, sight, and the camera. Distances are true everywhere, a colonist can walk over a pole, and there is one way of doing each of these things.

## Details

- **Places.** A position is a whole-number place on one of six faces of a cube round the planet, exact anywhere. Short-range work is done in a `geometry::globe::Frame`, a flat patch of ground round its own subject, and exact questions are asked of the places.
- **Ground.** `world::PlanetGround` makes a chunk on a worker, and `world::globe::GroundKeeper` holds it while anything needs it. Chunks are cells in rows between two latitudes. Lands, banks, and water are lines on a mesh about a metre fine, and neighbours agree along their border to the last bit.
- **Drawing.** Each chunk is drawn from a `ChunkPicture` by one shader, turned as the ground stands under the camera. What grows, and how fast one walks, is read from the same sums that are drawn.
- **Nav and sight.** One mesh of places for the planet, patched in place, and one record of seen ground, never cut by chunk. The path search and the corridor widths are shared with a small flat mesh that only tests use, to check the round one against.
- **Buildings.** A structure keeps its own frame, so its corners stay square wherever it stands, and structures that touch are joined for nav and sight.
- **Poles.** The Polar Rock stands on each. Nobody lands or builds within 50 km of one, and a pan stops there. North is always up.
- **How it was done.** Each part was built and proved by tests beside the flat map first. Then the switch was made on one branch in lanes (things, nav, sight, water, drawing, plants, buildings, landing, poles, places, pushing), joined as they went.
- **What was deleted.** The sheet and its joins, square chunks and their tiles, the biome blend between tiles, the marching-squares contours, the distance texture, the flat landing projection, the flat patchable mesh, and their tests, benches, and shaders. Afterwards the symbols that nothing used were searched for by name across the libraries, and the docs were gone through for what still described the flat map.

Placed trees still draw their age and variant by a different sum from wild ones, so the same spot gives a different tree each way. Joining the two changes what grows, so it was left.

## Related Documentation

- [World coordinates](../../technical/world-coordinates.md): the design, and the steps it was built in
- [From the planet's tiles to the ground](../../technical/3d-to-2d-sampling.md)
- [Chunk management](../../technical/chunk-management-system.md)
- [Terrain polygons](../../technical/organic-terrain/terrain-polygons-architecture.md)
- [Nav mesh](../../technical/nav-mesh-variable-resolution.md)
- [Scenario 57, the poles](../../testing/scenarios/57-the-poles.md)

## Budget

Measured against the flat map on an idle machine, two runs each. Quick Start loads in 11.2 s against 11.4, memory is lower after loading and in the pans, frames standing still hold 8.33 ms, and no pan shows unmade ground. One line is over: 20 routes asked at once take 1.70 ms against 1.55, which is accepted. The flat game had herds of wild animals and the round planet has them switched off, so part of the gain in update time is theirs. The figures are in World coordinates sections 9.4 and 13.1.

## Next Steps

What a held chunk costs on the round planet (World coordinates section 9.4).
