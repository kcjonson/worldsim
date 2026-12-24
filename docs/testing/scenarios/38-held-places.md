# Scenario 38: Held places

**Status:** ready  
**Last verified:** 2026-12-21, steps 1 to 4, 6, and 8 to 24 pass (RelWithDebInfo); 5 read from the loaded
count only, and 7's look not rechecked

A chunk loads while anything holds it and unloads when nothing does: a storage container keeps its chunk however far
the colonists and the camera go, a colonist takes the chunks round him and gives them back once he's past his far
range, and the camera keeps a trail so a short pan and back loads nothing again. Spec:
[world-coordinates.md, section 9](../../technical/world-coordinates.md).

---

## Steps

Launch `world-sim --scene=game --background --no-settings` on Quick Start; the dev server is on 127.0.0.1:8081.
Poll `/api/state?what=colonists` until it answers 200, and read the colonist's `id` as `<bob>`. `what=landing` reads
section 8 of [landing-sites.md](../../technical/landing-sites.md#8-quick-starts-landing) (seed 424242, n=4096): the
crew stands near 37, -5 in chunk 4603,3752 (its band, then its number in the band). Chunks are 512 m; read them in `/api/state?what=chunks`.

### A far storage container

The dev spawn can't place on ground nothing has loaded, so a colonist goes first and the box is put down beside him.

1. `what=chunks`: every chunk is `ready` and `placed`, and Bob holds one, chunk:4603,3752, with
   `holds.mover` 1.
2. Read the totals: `totals.held.chunks` is 1, `totals.heldByKind.furniture.chunks` is 0, and `what=summary`'s
   `heldChunks` is 1.
3. `/api/dev/teleport?colonist=<bob>&to=9000,0`: ok, `point.chunk` [4603, 3770].
4. `what=chunks` within seconds: chunk:4603,3769, 4603,3770, 4602,3769, and 4602,3770 are listed with `holds.mover` 1, `ready`
   and `placed`.
5. Read the landing's chunks in the same view: still listed under `holds.view`.
6. `/api/dev/spawn?def=StorageBox&at=9004,0`: ok with one id.
7. `/api/control?action=camera&anchor=entity:<that id>`: the box shows on open grassland a few metres from Bob.
8. `/api/dev/teleport?colonist=<bob>&to=-20,-29`: ok.
9. `/api/control?action=camera&x=-23&y=-29`: the camera is back over the landing.
10. `what=chunks`: chunk:4603,3770 is still listed, `ready` and `placed`, with `holds.furniture` 1 and every
    other hold 0.
11. Read the other three of step 4 in the same view: they are gone.
12. Read the totals: `totals.heldByKind.furniture` is 1 chunk with that chunk's `cpu` bytes, and
    `totals.held.chunks` is Bob's chunks plus that one.
13. `what=summary`: `heldChunks` matches `totals.held.chunks`.

### A colonist moving away

The teleports stand in for a walk, in hops short enough to show the two ranges (128 m near, 256 m far).

14. `/api/dev/teleport?colonist=<bob>&to=3000,0` (in chunk 4603,3758, 165 m from its west edge): `holds.mover` 1 on
    chunk:4603,3758 and 4602,3758 only, and none on the landing's chunks.
15. `to=3280,0` (67 m short of the east edge): 4603,3759 and 4602,3759 load and take `holds.mover` 1 too, four in all.
16. `to=3400,0` (53 m past the edge): still the same four; number 3758 is inside his far range and stays.
17. `to=4500,0` (number 3761): 3758 and 3759 are gone from the list, and 3760 and 3761 of bands 4603 and 4602 hold him, `ready`
    and `placed`.
18. Read the box's chunk: 4603,3770 is unchanged, with `holds.furniture` 1.

### The camera's trail

19. `/api/dev/teleport?colonist=<bob>&to=-20,-29`: ok.
20. `/api/dev/reveal?on=1` (unexplored ground isn't taken by the view): ok.
21. `/api/control?action=camera&x=-23&y=-29`: after a few seconds the nine chunks 3751 to 3753 of bands 4604 to 4602 have
    `holds.view` 1, all `ready`.
22. `/api/control?action=camera&x=489&y=-29` (one chunk east): number 3754 of each band joins, and the nine are all still listed
    with `holds.view` 1 and `ready`, number 3751 kept as the trail.
23. Back to `x=-23&y=-29`, and read `what=chunks` at once: the same chunks, every one `ready`, none generating.
24. `/api/control?action=camera&x=1001&y=-29` (two chunks east): number 3751 of each band is gone from the list (the trail is one
    chunk past the view's square).

Close the game: `/api/control?action=exit`.
