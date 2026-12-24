# 2026-12-23 - Crowds of colonists at a close zoom

## Summary

Each colonist near the camera holds one mesh, uploaded once and drawn like a piece of furniture, and the meshes are built on threads of their own. Before this every figure's triangles were copied into the batch every frame, standing still or not, and a walking crowd asked for far more new meshes a frame than the one it was allowed. This is WOR-1508.

## Details

- Building a mesh got cheaper first (PR 864), with output the same to the byte: scratch from an arena each thread keeps, each ring sorted once, outline hulls only for a build that asks for them.
- The table of kept meshes, its bound, the one-build-a-frame budget, and the packed mesh are gone. A walk at close zoom has more poses than any table could usefully keep, so it cycled and rebuilt without end. Memory now follows the people near the camera.
- `FigureBuilder` has its own threads. `LevelBuilder` works in batches and a queued request can't be replaced; `TaskPool` only blocks. Here a newer pose takes the place of the one queued, so when the threads fall behind everybody skips steps and nobody stops.
- A frame waits for a build only where the old mesh would be wrong: a figure in view with none, or one who sits, lies down, gets up, puts his hands to something, or takes up or puts down a load. Legs and turns may be a frame behind; what he touches never is.
- A worker shoved by a passer-by moves a little every frame, and his reach with him, so a few millimetres of reach are not waited for.
- A job owns or shares everything it reads, so a reload, a new view config, or a figure's end needs no join, and what comes back late is dropped.
- Posing on the GPU was turned down: the rims, tones, seams, part order, and seat slices are all worked out from the pose as the view shows it.

## Related Documentation

- [Skeleton figures](../../technical/rendering/skeleton-figures.md), 5.9 and 5.13 to 5.15
- Scenarios [32](../../testing/scenarios/32-low-mood.md), [36](../../testing/scenarios/36-colonist-poses.md), [39](../../testing/scenarios/39-colonist-bodies.md), and [40](../../testing/scenarios/40-colonists-sit.md)

## Next Steps

Most of what a walking crowd still costs the frame is uploading the new meshes. Rewriting a figure's buffers in place would cut it, and needs a change in cedar.
