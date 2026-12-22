# 2026-12-22 - Skeleton colonists, stage 4: sitting on chairs

## Summary

A colonist who eats with a free Wooden Chair he has seen in reach walks to it and eats seated: on the seat, turned with the chair, in front of its back when the back is away from the viewer and behind it when it is toward the viewer, his feet on the ground. Then he stands and walks off. This is stage 4 of "WOR-1487, Skeleton colonists", and it takes in "WOR-1482, colonist sitting".

## Details

### The chair

`assets/world/furniture/Chair/Chair.xml` is sittable (comfort 60) and has a use pose (`sit`, hips over the seat's middle, facing its front, resting on the seat). Its seat is raised from 0.26 m to 0.34 m. Its back, two posts and a rail, now stands 6 cm behind the seat and not on it, so the seat and the back are two solids with a gap between.

The gap is what the drawing rests on. An item is cut into depth strips from its collider, and two strips nearer each other than an outline is wide are one strip. With the back on the seat the chair was one strip square on, and a sitter could only be in front of all of it or behind all of it, which is what the earlier attempt drew. 4 cm was not enough: a line is held a pixel wide at 24 pixels a metre, which is 4.2 cm.

### The pose

`clips.xml` has `sit` with `seated="true"`. `FigurePose.cpp` puts a seated root a thigh's thickness over what he rests on and solves each leg so its foot is on the ground (`seatedLeg`): a long leg keeps the clip's thigh and reaches its shin forward onto the heel, and a short one slopes its thigh down until the foot stands flat under the knee. The design had the shin tucked back under the seat, with a short body's feet in the air on a higher seat; on this chair the seat's own legs are where a tucked shin would go.

### Slices

`figure/FigureSlices` cuts a seated figure's mesh among the chair's strips. Turned off square, the strips of one band of columns do not sort against another band's by key, so a part of him cannot be given whole to one strip: his triangles are cut at the bands' edges, and in each band a part goes before the band's strips, between two, or after them all, by which it is nearer the viewer than and never under a part of his own painted before it there. Before every strip of its band means before the whole chair and after every one means after it, so only a part whose place changes between bands is cut. A first version cut every part at every band edge and gave a heavy sitter in a coat 73,000 vertices, past what a mesh holds, so he was not drawn at three turns; a test now holds the heaviest sitter in the fullest outfits under the limit at 24 turns.

A sitter is two to four records of the depth stream, each a run of his mesh (`EntitySprite::figureSlice`). `FigureDrawing` builds a seated mesh the frame he sits, at the chair's exact turn, and keys each slice from the chair's strip layout that frame. The selection outline is a piece a slice, each behind its slice, so the chair's back covers the line where it covers him.

### Outfits

A pack is put by to sit as it is to lie down (`GarmentDef::wornResting`). Armour and the coat stay on.

### Already there

The `sittable` capability, the `comfort` fact, the `place_to_eat` query, the eat step's use claim, and `creaturePose` reading an item's use pose were on main and needed no change.

## Known defects

- A long coat's skirt hangs straight from a sitter's belt between his knees and does not lie over his thighs.
- From the front a sitter covers nearly all of his chair.
- Sitting down and getting up are instant, as every pose change is.
- A chair's clearance strip keeps a table's body out of the space in front of it, so a chair cannot be pulled up to a table. No table exists yet; the rule for seats at a table is undecided.

## Related Documentation

- [Skeleton figures](../../technical/rendering/skeleton-figures.md), sections 4.9, 4.12, 5.3, 5.9, 5.11
- [Scenario 40: Colonists sit](../../testing/scenarios/40-colonists-sit.md)
