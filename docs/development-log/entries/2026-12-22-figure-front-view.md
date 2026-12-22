# 2026-12-22 - Skeleton colonists seen from the front

## Summary

A colonist's Gear tab and the asset manager's figure preview show him from the front: level, head to feet. Both had shown him in the game's view, from above. The Gear tab's Back slot also names the pack he wears.

## Details

### One projection, chosen

Bodies, garments, hair, and faces are solids in metres round a skeleton's bones, so a second view needs no second art. `ViewProjection` holds the two shares of the view rule and what else differs between views, and a mesh is built with a `Viewpoint`. Items keep the game's view.

### What was a cheat of the steep view

The head's tip, the face's lift, the hair edge's raise, and the reach rule's shortened bones are all there to make a figure read from above. One number in the projection turns them off.

### What the steep view had hidden

Shoulders level with the chin, feet as discs end-on, hair as a sliver along the crown, brows under a bob, a beard with a ruled upper edge, ears that were only rims, a line of shade round every joint, and thighs above a coat's skirt or a jacket's hem. The table in 5.17 of the design has each and its fix. All apply from the front alone.

### Order

With height out of the ordering, legs and torso closed loops at some turns. Two parts with the torso or neck between them now take their order from it. The rule only ever changes an order that was a loop.

The game's own meshes were compared with those built before the change, over clips, turns, outfits, hair, beards, bodies, and detail levels, with seats, crates, and covers: every one the same.

## Related Documentation

- `docs/technical/rendering/skeleton-figures.md` (section 3, 5.8, 5.17, stage 8)
- `docs/testing/scenarios/06-asset-manager-browse.md` ("Figures")
- `docs/testing/scenarios/39-colonist-bodies.md` (the Gear tab step)

## Next Steps

Items from the front, if a chair or a crate is wanted in the preview, need parts drawn by a projection other than the game's.
