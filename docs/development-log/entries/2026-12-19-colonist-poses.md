# 2026-12-19 - Colonist poses: walk, work, sleep, and a chair (WOR-1317, WOR-1287)

## Summary

A colonist is now drawn doing what he is doing. Motion clips gained held poses, timed cycles, and per-facing variants; the human has a refined walk and new work and sleep clips; an action or a piece of furniture names the clip; and there is a Wooden Chair, plain furniture for now. The colonist himself was redrawn with a thinner, smooth outline and a fuller face. This covers "Colonist poses: an action picks its animation clip" (WOR-1317) and "Colonists need a working animation" (WOR-1287).

## Details

### Motion format (`libs/assets/assets/MotionDef.h`, `MotionEval.cpp`, `AssetRegistry.cpp`)

- A part's transform is a full 2x3 affine and a part's drives compose in the order written, so a clip can breathe at the torso and then lay the whole figure down.
- A drive has an `offset` (a held value) beside its wave, a `halfsine` wave (a foot that lifts and plants), a `pivotPart` (turn about another part's node), and `part="*"` (one drive for every part of the drawing).
- A clip is paced by distance (`stride`) or by time (`period`), and `findClip(name, facing)` tries `name_left` before `name`, so the side views have their own walk and work.
- A drive of a part a facing does not draw is skipped: the eyes are their own part (so sleep can shut them) and the back view has none.
- `evaluateBody` returns what a clip's whole-body drives do, which the selection outline is taken through.

### Which clip plays (`libs/sim/ecs/CreaturePose.{h,cpp}`, `DynamicEntityRenderSystem.cpp`)

- `<action motion="work">` names a clip on an action; `<usePose motion="sleep" x y turns>` on a parts item says where and how a creature using it is drawn. `ecs::creaturePose` reads both each frame, once the action runs where the walk ended. The sim stores none of it.
- An `asleep` action draws the down facing, so a ground sleeper lies face up.
- The renderer plays walk while moving, else the pose's clip, else the rest pose on the instanced path. The click hit-test, the selection outline, and the low-mood marker read the same pose through `worldview::posedSprite` (`PosedSprite.h`): the facing def, where the pose puts it, its turn, and what the clip does to the whole body. So a click on a sleeper in a bed lands on him as drawn, not on where he stood.
- A clip with no `period` and a `stride` of zero or less is refused at load with a warning; the renderer no longer substitutes a stride.
- New `sittable` capability with a comfort, `Kind chair`, and the `comfort` fact; `eat` holds a use claim on its seat. No furniture is sittable yet, so a colonist still eats where he stands.

### Art

- The five human drawings are authored at 240 x 400 units, four times the old size. The loader flattens curves at half a unit, so at 60 x 100 the head was a 16-gon; that faceting was most of the "pointy" outline. No engine change.
- Rim about 1.2 old units outside each fill, down from 2; the torso's shoulder corners are gone.
- Face: brows, eye glints, nose, mouth, cheeks, and ears; the side nose is a small wedge that runs out of the brow line.
- Wooden Chair (`assets/world/furniture/Chair/`): a parts item, 0.42 m square, Wood x2 at the Workbench. It has a use area and clearance in front and no capability.

### Sitting, pulled out

This work first had a sit clip, a use pose on the chair with a `lift` to the seat's height, and a sort rule that put a sitter behind a chair turned away. A seated colonist has four views and a chair stands at any turn, so on a chair turned between those views the two did not match. Sitting moved to its own branch (`kj/colonist-sitting`); the capability, the kind, the fact, and the eat's use claim stay here, unused.

### Poses in the view's projection (follow-up, same day)

Furniture is drawn planometric oblique: the ground plan flat, a metre of height 0.35 m up the screen (`heightRatio`). The first pass placed a sleeper on the ground plan and tuned him by eye, so he lay low on the mattress, and in a bed turned 90 degrees he sorted behind the bed and could not be seen.

- A use pose has a `height` in metres (the Straw Bed's mattress top, 0.36). The renderer raises the creature by `height * heightRatio`, as it does a part; the hit-test, outline, and marker follow through `worldview::posedSprite`.
- A creature resting on an item sorts just in front of that item's front-most depth strip (`worldview::restingDrawKey`), whatever its turn: of two solids one above the other, the higher is nearer.
- Still outside the projection: the colonist himself is a straight-on front view about 1 m tall on screen, with no top of the head or shoulders. A lying or seated figure inherits that.

### Asset manager

The detail pane has a clip picker and plays the variant for the facing shown.

## Verified

Asset manager for every clip and facing; in the game, sleeping on the ground and in a Straw Bed, and the selection outline on a sleeper. The work clip plays in the game but the arm was under a tree's canopy in every capture, so its look is confirmed only in the asset manager.

## Related Documentation

- [Creature motion](../../technical/vector-graphics/creature-motion.md)
- [Asset definitions: usePose](../../public/data/asset-definitions.md)
- [Scenario 36: Colonist poses](../../testing/scenarios/36-colonist-poses.md)

## Next Steps

- Sitting, on its own branch: a seated drawing that matches a chair at any turn.
- The chair's clearance strip stops a table being placed in front of it.
- Elbows and knees do not bend; carrying, eating, and drinking have no clip yet.
