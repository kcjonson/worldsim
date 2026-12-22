# 2026-12-22 - Skeleton colonists, stage 5: hair styles and beards

## Summary

A new colonist is rolled one of seven hair styles (Bald, Crop, Short, Bun, Bob, Long, Crest) and, where the style allows one, a beard 45% of the time, half of those stubble and half full. Hair is rolled last, after his clothes, so a seed gives the same height, build, skin, hair colour, and clothes it gave before. A helmet hides the hair it covers and long hair shows below its rim. This is stage 5 of [Skeleton figures](../../technical/rendering/skeleton-figures.md).

## Details

### The data

`assets/world/creatures/Human/hair.xml` holds every style and both beards. A style is a cover over an edge, lines on it (shadow, edge line, shine, marks), masses hung on the head, and a fall down the back, each with its own `lod`. Two attributes are new on a style: `weight`, its share of the roll (0 keeps it out), and `beard="false"`, which keeps a rolled person with that style clean-shaven (Bun and Bob). A mass takes `blend="true"`. `<beards>` holds the roll's two shares and each beard's band and masses. A style added to the file is rolled and drawn with no change of code.

### The head

`FigureHead.cpp` reads a cover's `skinTint` and `partDrop`, draws the `side`, `centre`, and `whorl` marks, hangs a beard's masses behind the head, and gives the fall its two ends (`hairFall`). `FigureMesh.cpp` lofts the fall as a part with three order spheres and draws the masses.

Three things were changed from the approved look, where it did not read at every turn:

- **The bob.** Its edge came down the side of the head in one step, a notch at three-quarter turns, and its mass was rimmed all round, a line across the back of the head. The edge now eases down over four rows, and a `blend` mass has its rim only where it is outside the head's outline.
- **The crest.** Four rimmed lumps on a bald head read as four beads. Masses of hair drawn together are now filled again inside their own rims, so they are one ridge, and the crest has a cropped cover in a light tint under it, the shaved sides of the head.
- **Beards.** The look's beard was one filled shape of 23 points, which folded over itself once the jaw turned past the head's edge. It is now a band of quads on the head's surface, each cut to what is seen as the hair's cover is, wider and higher on the cheek than the look's so that it reaches the cheek toward the viewer at a three-quarter turn.

The long style's edge was lowered at the brow too: at 62 degrees it left the forehead so bare that the hair read as a cap.

### The order

`orderHairFall` in `FigureOrder.cpp` writes the fall's rule into the parts' `after` lists: back to the viewer, the fall is after the torso, the neck, and any hang; otherwise the trunk, the neck, and the arms are after it. The head is always after the fall. A pack is left to its spheres.

### The roll

`ecs::rollHair` in `BodyRoll.cpp` makes three draws whatever comes up: the style by weight, bearded or not, full or stubble. `GameScene::spawnColonist` calls it after `rollWorn`, the last use of the colonist's generator, which is what keeps every earlier roll where it was. `BodyRoll.test.cpp` holds that: over 200 seeds the body and the clothes are the same with the hair's roll as without it.

### The dev API

`/api/dev/colonist` takes `hairStyle`, `beard`, and `turn` (the way he faces, in degrees). The colonists view reports `hairStyle` and `beard` by name.

### Tests

`FigureHead.test.cpp` is new: masses by level, a helmet over a crest, a bun, and long hair, the fall from behind and from the front, the fall's order rule, beards by level, the parted edge, and each style's largest mesh at every level (the crest's 15,157 vertices at 96 px/m is the most, under a quarter of the limit). `FigureLoader.test.cpp` checks the shipped file and three of the new load errors. Scenario 39 gained steps 25 to 31.

### After review

Long hair with the Backpack looped the part order at three-quarter turns, standing and walking. The fall now has an explicit rule against a pack (the pack is worn over the hair), and it and the neck are ordered with the trunk against the arms; a test builds every outfit on four builds in four clips at 24 turns and holds the order free of loops. `Body` holds its hair style's name in place of its position in the file, so a reordered or added style changes nobody; skin and hair colour stay positions in their palettes. The loader refuses a hair file whose styles all weigh nothing, and `blend` on a beard's mass. The vertex test fails on a build error and also measures the crest and a full beard on the heaviest body in every outfit: 16,857 at most.

### What was seen

Each style at turns 0, 30, 60, 90, 135, 180, 270, and 300 at 160 px/m, on a built wood floor; the beards on four skins and hair colours; Guards with each style; sleepers on the ground and in beds; sitters; twelve rolled colonists from behind; the default zoom.

### Left as it is

A dark full beard is one dark shape under the eyes close in. A helmeted bob shows no hair. Hair does not spread on a pillow. These are in section 9 of the design.

## Related Documentation

- [Skeleton figures](../../technical/rendering/skeleton-figures.md): sections 4.3, 4.5, 4.6, 5.6, 5.8, 5.13, 8, and 9
- [Figures](../../public/data/figures.md): the hair file
- [Scenario 39](../../testing/scenarios/39-colonist-bodies.md)

## Next Steps

Stage 6, moods as posture.
