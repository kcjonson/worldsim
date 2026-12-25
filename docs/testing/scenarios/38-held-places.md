# Scenario 38: Held places

**Status:** ready  
**Last verified:** 2026-12-25, on the round planet, all steps (1 to 24) pass.

A chunk loads while anything holds it and unloads when nothing does: a storage container keeps its chunk however far
the colonists and the camera go, a colonist takes the chunks round him and gives them back once he's past his far
range, and the camera keeps a trail so a short pan and back loads nothing again. Spec:
[world-coordinates.md, section 9](../../technical/world-coordinates.md).

---

## Steps

Launch `world-sim --scene=game --background --no-settings` on Quick Start; the dev server is on 127.0.0.1:8081.
Poll `/api/state?what=colonists` until it answers 200, and read the colonist's `id` as `<bob>`. `what=landing` reads
section 8 of [landing-sites.md](../../technical/landing-sites.md#8-quick-starts-landing) (seed 424242, n=4096): the
crew stands near -26, 25 in chunk 6230,4654 (its band, then its number in the band). Chunks are 512 m; read them in `/api/state?what=chunks`.

### A far storage container

The dev spawn can't place on ground nothing has loaded, so a colonist goes first and the box is put down beside him.

1. `what=chunks`: every chunk is `placed` (give a fresh one a few seconds), and Bob holds one, chunk:6230,4654, with
   `holds.mover` true.
2. Read the totals: `totals.held.chunks` is 1, `totals.heldByKind.furniture.chunks` is 0, and `what=summary`'s
   `heldChunks` is 1.
3. `/api/dev/teleport?colonist=<bob>&to=9000,0`: ok, `point.chunk` [6230, 4671].
4. `what=chunks` within seconds: chunk:6230,4671 and 6230,4672 are listed with `holds.mover` true and `placed`.
5. Read the landing's chunks in the same view: still listed under `holds.view`.
6. `/api/dev/spawn?def=StorageBox&at=9004,0`: ok with one id.
7. `/api/control?action=camera&anchor=entity:<that id>`: the box shows on open grassland in the middle of the window.
8. `/api/dev/teleport?colonist=<bob>&to=-20,-29`: ok.
9. `/api/control?action=camera&x=-23&y=-29`: the camera is back over the landing.
10. `what=chunks`: chunk:6230,4671 is still listed, `placed`, with `holds.furniture` true and every
    other hold false.
11. Read the other one of step 4 in the same view: it is gone.
12. Read the totals: `totals.heldByKind.furniture` is 1 chunk with that chunk's `cpu` bytes, and
    `totals.held.chunks` is Bob's chunks plus that one.
13. `what=summary`: `heldChunks` matches `totals.held.chunks`.

### A colonist moving away

The teleports stand in for a walk, in hops short enough to show the two ranges (128 m near, 256 m far).

14. `/api/dev/teleport?colonist=<bob>&to=3062,0` (in chunk 6230,4660, 165 m from its west edge): `holds.mover` true on
    chunk:6230,4660 only, and none on the landing's chunks.
15. `to=3342,0` (67 m short of the east edge): 6230,4661 loads and takes `holds.mover` too, two in all.
16. `to=3462,0` (53 m past the edge): still the same two; number 4660 is inside his far range and stays.
17. `to=4500,0` (number 4663): 4660 and 4661 are gone from the list, and 4662 and 4663 of band 6230 hold him,
    `placed`.
18. Read the box's chunk: 6230,4671 is unchanged, with `holds.furniture` true.

### The camera's trail

19. `/api/dev/teleport?colonist=<bob>&to=-20,-29`: ok.
20. `/api/dev/reveal?on=1` (unexplored ground isn't taken by the view): ok.
21. `/api/control?action=camera&x=-23&y=-29`: after a few seconds the nine chunks 4653 to 4655 of bands 6229 to 6231 have
    `holds.view`, all `placed`.
22. `/api/control?action=camera&x=489&y=-29` (one chunk east): number 4656 of each band joins, and the nine are all still listed
    with `holds.view`, number 4653 kept as the trail.
23. Back to `x=-23&y=-29`, and read `what=chunks` at once: the same chunks, every one `placed`, none generating.
24. `/api/control?action=camera&x=1001&y=-29` (two chunks east): number 4653 of each band is gone from the list (the trail is one
    chunk past the view's square).

Close the game: `/api/control?action=exit`.
