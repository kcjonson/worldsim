# Scenario 38: Held places

**Status:** ready  
**Last verified:** 2026-12-21, steps 1 to 3 and 5 to 17 pass (RelWithDebInfo); step 4's look not rechecked

A chunk loads while anything holds it and unloads when nothing does: a storage container keeps its chunk however far
the colonists and the camera go, a colonist takes the chunks round him and gives them back once he's past his far
range, and the camera keeps a trail so a short pan and back loads nothing again. Spec:
[world-coordinates.md, section 9](../../technical/world-coordinates.md).

---

## Steps

Launch `world-sim --scene=game --background --no-settings` on Quick Start; the dev server is on 127.0.0.1:8081.
Poll `/api/state?what=colonists` until it answers 200, and read the colonist's `id` as `<bob>`. `what=landing` reads
section 8 of [landing-sites.md](../../technical/landing-sites.md#8-quick-starts-landing) (seed 424242, n=4096): the
crew stands near -23, -29 in chunk 3752, 4603. Chunks are 512 m; read them in `/api/state?what=chunks`.

### A far storage container

The dev spawn can't place on ground nothing has loaded, so a colonist goes first and the box is put down beside him.

1. `what=chunks`: every chunk is `ready` and `placed`, and Bob holds two, chunk:main,3752,4602 and 3752,4603,
   each with `holds.mover` 1.
2. Read the totals: `totals.held.chunks` is 2, `totals.heldByKind.furniture.chunks` is 0, and `what=summary`'s
   `heldChunks` is 2.
3. `/api/dev/teleport?colonist=<bob>&to=9000,0`: ok, `point.chunk` [3770, 4603]. Within seconds `what=chunks` lists
   chunk:main,3770,4603 and 3770,4602 with `holds.mover` 1, `ready` and `placed`, and the landing's chunks
   still there under `holds.view`.
4. `/api/dev/spawn?def=StorageBox&at=9004,0`: ok with one id. `/api/control?action=camera&anchor=entity:<that id>`
   shows the box on open grassland a few metres from Bob.
5. `/api/dev/teleport?colonist=<bob>&to=-20,-29` and `/api/control?action=camera&x=-23&y=-29`: chunk:main,3770,4603
   is still listed, `ready` and `placed`, with `holds.furniture` 1 and every other hold 0.
6. Read 3770,4602 in `what=chunks`: it is gone.
7. Read the totals: `totals.heldByKind.furniture` is 1 chunk with that chunk's `cpu` bytes, and `totals.held.chunks`
   is Bob's chunks plus that one.
8. `what=summary`: `heldChunks` matches `totals.held.chunks`.

### A colonist moving away

The teleports stand in for a walk, in hops short enough to show the two ranges (128 m near, 256 m far).

9. `/api/dev/teleport?colonist=<bob>&to=3000,0` (in chunk 3758, 4603, 165 m from its west edge): `holds.mover` 1 on
   chunk:main,3758,4602 and 3758,4603 only, and none on the landing's chunks.
10. `to=3280,0` (67 m short of the east edge): 3759,4602 and 3759,4603 load and take `holds.mover` 1 too, four in all.
11. `to=3400,0` (53 m past the edge): still the same four; 3758 is inside his far range and stays.
12. `to=4500,0` (chunk 3761): 3758 and 3759 are gone from the list, and 3761,4602 and 3761,4603 hold him, `ready`
    and `placed`.
13. Read the box's chunk: 3770,4603 is unchanged, with `holds.furniture` 1.

### The camera's trail

14. `/api/dev/teleport?colonist=<bob>&to=-20,-29`, `/api/dev/reveal?on=1` (unexplored ground isn't taken by the
    view), and the camera at -23,-29: after a few seconds the nine chunks 3751..3753 by 4602..4604 have
    `holds.view` 1, all `ready`.
15. `/api/control?action=camera&x=489&y=-29` (one chunk east): column 3754 joins, and the nine are all still listed
    with `holds.view` 1 and `ready`, column 3751 kept as the trail.
16. Back to `x=-23&y=-29`, and read `what=chunks` at once: the same chunks, every one `ready`, none generating.
17. `/api/control?action=camera&x=1001&y=-29` (two chunks east): column 3751 is gone from the list (the trail is one
    chunk past the view's square).

Close the game: `/api/control?action=exit`.
