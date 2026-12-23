# 2026-12-22 - Skeleton colonists seen from the front

## Summary

A colonist's Gear tab and the asset manager's figure preview show him from the front: level, head to feet. Both had shown him in the game's view, from above. The Gear tab's Back slot also names the pack he wears.

## Details

### One projection, chosen

Bodies, garments, hair, and faces are solids in metres round a skeleton's bones, so a second view needs no second art. `ViewProjection` holds the two shares of the view rule and what else differs between views, and a mesh is built with a `Viewpoint`. Items keep the game's view.

### What was a cheat of the steep view

The head's tip, the face's lift, the hair edge's raise, and the reach rule's shortened bones are all there to make a figure read from above. One number in the projection turns them off.

### What the steep view had hidden

Shoulders level with the chin, feet as discs end-on, hair as a sliver along the crown, brows under a bob, a beard with a ruled upper edge, a line of shade round every joint, and thighs above a coat's skirt or a jacket's hem. The table in 5.17 of the design has each and its fix. All apply from the front alone.

A mass of hair behind the head, and a full beard's under the chin, showed past the head by less than the two rims there, so what showed was all rim: dark hair beside a blond bob's jaw and a dark blot on the neck. The masses are wider from the front, and the beard is its band alone.

### Ears

An ear's middle was within the head's edge, so all of it that showed past the head was its rim, in either view. It stands further out now, in the game too, so skin shows inside the rim on every style that does not cover the ears.

### Order

With height out of the ordering, legs and torso closed loops at some turns. Two parts with the neck or a part of the trunk between them now take their order from it. The rule only ever changes an order that was a loop.

The game's own meshes were compared with those built before the change, over clips, turns, outfits, hair, beards, bodies, and detail levels, with seats, crates, and covers. They are the same but for the ears, and where the game's order had a loop too, which the rule settles there as well: mostly long hair over a pack, walking nearly side on or bent over a bench, where a tip of the hair lay over the pack's edge or the arm and is now under it.

### Garments

A garment's page in the asset manager is the figure preview too, on the figure the garment fits, over the outfit its def marks `under="true"`. The small pictures in the list are from the front.

A guard's trousers lay over the tops of his greaves from the front: a leg that hangs straight has neither end nearer the viewer, so a slight lean chose the order. There a hanging shin is now after its thigh, and the outer of two garments on a limb is over the inner.

## Related Documentation

- `docs/technical/rendering/skeleton-figures.md` (section 3, 5.8, 5.17, stage 8)
- `docs/testing/scenarios/06-asset-manager-browse.md` ("Figures")
- `docs/testing/scenarios/39-colonist-bodies.md` (the Gear tab step)

## Next Steps

Items from the front, if a chair or a crate is wanted in the preview, need parts drawn by a projection other than the game's.
