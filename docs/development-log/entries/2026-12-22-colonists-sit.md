# 2026-12-22 - Skeleton colonists, stage 4: sitting on chairs

## Summary

A colonist who eats with a free Wooden Chair he has seen in reach walks to it and eats seated: on the seat, turned with the chair, in front of its back when the back is away from the viewer and behind it when it is toward the viewer, his feet on the ground. Then he stands and walks off. This is stage 4 of "WOR-1487, Skeleton colonists", and it takes in "WOR-1482, colonist sitting".

## Details

### The chair

`assets/world/furniture/Chair/Chair.xml` is sittable (comfort 60) and has a use pose (`sit`, hips over the seat's middle, facing its front, resting on the seat). Its seat is raised from 0.26 m to 0.34 m. Its back, two posts and a rail, now stands 6 cm behind the seat and not on it, so the seat and the back are two solids with a gap between.

The gap is what the drawing rests on. An item is cut into depth strips from its collider, and two strips nearer each other than an outline is wide are one strip. With the back on the seat the chair was one strip square on, and a sitter could only be in front of all of it or behind all of it, which is what the earlier attempt drew. 4 cm was not enough: a line is held a pixel wide at 24 pixels a metre, which is 4.2 cm.

### The pose

`clips.xml` has `sit` with `seated="true"`. `FigurePose.cpp` puts a seated root a thigh's thickness over what he rests on and solves each leg so its foot is on the ground (`seatedLeg`): the foot stands flat under the knee for every body, so a short one's thigh slopes down and a long one's knee stands above his hips. A first version reached a long leg's shin forward onto the heel; facing the viewer that drew as a standing man with long legs, since ground distance toward the viewer draws at full length. The knees are hip width apart and the hands lie on the thighs. The design had the shin tucked back under the seat, with a short body's feet in the air on a higher seat; on this chair the seat's own legs are where a tucked shin would go.

### Slices

`figure/FigureSlices` cuts a seated figure's mesh among the chair's strips. Turned off square, the strips of one band of columns do not sort against another band's by key, so a part of him cannot be given whole to one strip: his triangles are cut at the bands' edges, and in each band a part goes before the band's strips, between two, or after them all, by which it is nearer the viewer than and never under a part of his own painted before it there. Before every strip of its band means before the whole chair and after every one means after it, so only a part whose place changes between bands is cut. A first version cut every part at every band edge and gave a heavy sitter in a coat 73,000 vertices, past what a mesh holds, so he was not drawn at three turns; a test now holds the heaviest sitter in the fullest outfits under the limit at 24 turns.

A sitter is two to four records of the depth stream, each a run of his mesh (`EntitySprite::figureSlice`). `FigureDrawing` builds a seated mesh the frame he sits, at the chair's exact turn, and keys each slice from the chair's strip layout that frame. The selection outline is a piece a slice, each behind its slice, so the chair's back covers the line where it covers him.

A slice carries its strip's key and how far toward the viewer its parts stand, so its depth key is worked out from his mesh alone: nothing of the chair's layout is held past the build. A slice's indices count from its own first vertex and a place with more vertices than 16 bits reach is more than one slice, so no sitter's mesh can fail for size; the most measured is 32,197 vertices in a mesh and 12,386 in a slice. Slices before or after the whole chair are keyed where their parts stand, every slice of every sitter has a key of its own, a sitter at a new detail level waits his turn among the frame's builds, a click where the chair is drawn over him is the chair's, and a use pose that seats a creature with no `on` is a load error.

### Outfits

A pack is put by to sit as it is to lie down (`GarmentDef::wornResting`). Armour and the coat stay on.

### Already there

The `sittable` capability, the `comfort` fact, the `place_to_eat` query, the eat step's use claim, and `creaturePose` reading an item's use pose were on main and needed no change.

## Known defects

- A long coat's skirt lies over a sitter's lap and falls from his knees (`FigureGarments.cpp`, a seated hang). On a lean sitter a sliver of trousers shows at the belt, and from behind a tall sitter's lap shows as a block above his head.
- From the front a sitter covers nearly all of his chair.
- All of a sitter that is after his whole chair is one slice, so someone standing beside his knees is drawn under his trunk as well as his legs.
- Sitting down and getting up are instant, as every pose change is.
- A chair's clearance strip keeps a table's body out of the space in front of it, so a chair cannot be pulled up to a table. No table exists yet; the rule for seats at a table is undecided.

## Related Documentation

- [Skeleton figures](../../technical/rendering/skeleton-figures.md), sections 4.9, 4.12, 5.3, 5.9, 5.11
- [Scenario 40: Colonists sit](../../testing/scenarios/40-colonists-sit.md)
