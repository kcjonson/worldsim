# 2026-12-14 - Smooth art edges: tried two ways, stopped (WOR-1382)

## Summary

The epic to give every piece of game art an edge one screen pixel soft (WOR-1382, spec [Smooth Art Edges](../../technical/rendering/smooth-art-edges.md)) was stopped by Kevin after its first test (WOR-1386). Both methods in spec section 5 were built locally against unreleased cedar and salal checkouts, shown side by side on a labelled sheet, and one was played in the game. Neither was worth its cost to him: the whole-screen method blurred the world, and the per-shape method's gain (softer outlines on colonists and items only) did not justify the engine chain behind it. Nothing merged, nothing was tagged, and the game draws exactly as before. This entry is the record of what was tried, so the question is not reopened blind.

## Details

### What was built (test only)

- **Per-shape bands.** worldsim built against cedar's `feat/instanced-edge-coverage` (draft kcjonson/cedar#1, `2fc5462`). A throwaway step in the SVG branch of `buildTemplate` gave each filled single-ring shape of the Human defs, Wood, Stick, Berry, AxePrimitive, and SmallStone a 41.7 mm band (1/24 m) with edge sides, on a second mesh only the instanced upload read. Left hard by design or by the rules of spec 6.4 and 6.5: strokes (Wood, Stick, SmallStone, the axe), shapes too thin for the band (7 of about 25 per colonist facing), and shared edges (4 per colonist facing). Result on screen: soft outer rims on the colonist and items, crisp interior detail inside them, and at zoom 1.5 sub-pixel parts drawn slightly fatter (the axe handle shows where today it nearly vanishes). Flora, grass, placed items, and walls were not covered.
- **Whole-screen multisampling.** salal `v0.45.0` with `GLFW_SAMPLES 4` and `GL_MULTISAMPLE` on, worldsim at `main`. The dev server's screenshot reads the resolved image with no change, and masks, the visibility cover, and the UI drew correctly. Result: every edge softened, interior detail included; at zoom 1.5 a berry faded to a faint dot and a colonist looked thinner and paler as its dark rim averaged away.
- **Whole-screen, grass and flora as today.** The same window with `GL_MULTISAMPLE` turned off around the terrain pass (ground tiles and water), baked short flora, groundcover, and instanced runs of defs that worldgen places and nobody carries. A pixel diff found grass, ground, trees, and bushes identical to today; colonists, items, placed items, and walls smoothed.

The code is on local, never-pushed branches: worldsim `test/WOR-1386-smooth-edges-first-test` (with the sheet, setup, diff, and perf scripts under `first-test-out/`) and salal `test/smooth-edges-msaa`.

### What Kevin decided, in order

1. Before the test: if anything costs frame rate, grass and flora are cut first; they look fine as they are, and colonists and other entities are where the gain is.
2. On the three-column sheet: grass and trees got too blurry under whole-screen; the colonist and items looked good, the whole-screen colonist best.
3. Asked for the fourth column (whole-screen with grass and flora left as today), then to play it with two buildings and items spawned.
4. In the game: "no, its getting too blurry. I don't think we need this. ... you can still see the pixel stepping on the building here. so the ground is worse, and the building doesn't seem to be better." Whole-screen out.
5. Offered per-shape on colonists and items only, or stop: stopped the epic.

### What was learned

- The stair-steps were not a problem Kevin wanted solved at this price. Soft edges read as blur on this art at the zooms people play at, and the crisp look is part of the style.
- Multisampling does nothing for walls and floors: their edges are already a baked alpha ramp, and where that ramp is under a pixel wide (a floor turned 17 degrees, at about zoom 1.5) the rim still steps. That is a property of the ramp, not of this epic.
- A colonist with a leftover walking speed draws on the batched route even standing still, so any per-route edge treatment has to cover the batched route before it can be judged on a colonist.
- No frame time was ever measured: the machine was busy for the whole test (other sessions' games and builds), and every capture came back loaded and void.
- Spec file references found wrong by the test: the instanced uploads are at `InstancedEntityRenderer.cpp:741` and `:799` (not `:755` and `:808`, which are draws), and `kReferencePixelsPerMeter` is at `DetailLevels.h:52`.

### Left as it was

- cedar draft kcjonson/cedar#1 and salal draft kcjonson/salal#104 are open and parked.
- The spec stays on `main`, marked stopped, as the record of the design.
- Board: WOR-1382 and WOR-1386 to WOR-1400 closed, each noting that it was stopped and not built.

## Related Documentation

- [Smooth Art Edges](../../technical/rendering/smooth-art-edges.md): the design, now marked stopped
- [Walls with height](../../technical/rendering/walls-with-height.md) section 7.9: the baked ramps walls and floors use

## Next Steps

None. Reopen only with a new reason: a different art style, a much closer zoom range, or a player complaint about stepped edges on a specific thing.
