# 2026-12-19 - Colonist poses: walk, work, sleep, sit, and a chair (WOR-1317, WOR-1287)

## Summary

A colonist is now drawn doing what he is doing. Motion clips gained held poses, timed cycles, and per-facing variants; the human has a refined walk and new work, sleep, and sit clips; an action or a piece of furniture names the clip; and there is a Wooden Chair to sit on. The colonist himself was redrawn with a thinner, smooth outline and a fuller face. This covers "Colonist poses: an action picks its animation clip" (WOR-1317) and "Colonists need a working animation" (WOR-1287).

## Details

### Motion format (`libs/assets/assets/MotionDef.h`, `MotionEval.cpp`, `AssetRegistry.cpp`)

- A part's transform is a full 2x3 affine and a part's drives compose in the order written, so a clip can shorten a leg at the hip and then lower the whole figure.
- A drive has an `offset` (a held value) beside its wave, a `halfsine` wave (a foot that lifts and plants), a `pivotPart` (turn about another part's node), and `part="*"` (one drive for every part of the drawing).
- A clip is paced by distance (`stride`) or by time (`period`), and `findClip(name, facing)` tries `name_left` before `name`, so the side views have their own walk, work, and sit.
- A drive of a part a facing does not draw is skipped: the eyes are their own part (so sleep can shut them) and the back view has none.
- `evaluateBody` returns what a clip's whole-body drives do, which the selection outline is taken through.

### Which clip plays (`libs/sim/ecs/CreaturePose.{h,cpp}`, `DynamicEntityRenderSystem.cpp`)

- `<action motion="work">` names a clip on an action; `<usePose motion="sit" x y lift turns>` on a parts item says where and how a creature using it is drawn. `ecs::creaturePose` reads both each frame, once the action runs where the walk ended. The sim stores none of it.
- A use pose's `lift` raises the drawing to a seat's height without moving the ground point it is sorted by. The first version folded the height into the point's y, which slid the sitter off a chair turned sideways.
- A sitter with his back to the camera is sorted at the point he sits and not at his feet, so a chair turned away draws over him, back rail and all.
- An `asleep` action draws the down facing, so a ground sleeper lies face up.
- The renderer plays walk while moving, else the pose's clip, else the rest pose on the instanced path. Selection (hit template, outline position, turn, and whole-body transform) reads the same pose.
- New `sittable` capability with a comfort, `Kind chair`, and the `comfort` fact; `eat` holds a use claim on its seat.

### Art

- The five human drawings are authored at 240 x 400 units, four times the old size. The loader flattens curves at half a unit, so at 60 x 100 the head was a 16-gon; that faceting was most of the "pointy" outline. No engine change.
- Rim about 1.2 old units outside each fill, down from 2; the torso's shoulder corners are gone.
- Face: brows, eye glints, nose, mouth, cheeks, and ears; the side nose is a small wedge that runs out of the brow line.
- Wooden Chair (`assets/world/furniture/Chair/`): a parts item, 0.42 m square, Wood x2 at the Workbench.

### Asset manager

The detail pane has a clip picker and plays the variant for the facing shown.

## Verified

Asset manager for every clip and facing; in the game, sleeping on the ground and in a Straw Bed, the selection outline on a sleeper, and eating seated on chairs at four turns. The work clip plays in the game but the arm was under a tree's canopy in every capture, so its look is confirmed only in the asset manager.

## Related Documentation

- [Creature motion](../../technical/vector-graphics/creature-motion.md)
- [Asset definitions: usePose](../../public/data/asset-definitions.md)
- [Scenario 36: Colonist poses](../../testing/scenarios/36-colonist-poses.md)

## Next Steps

- The chair's clearance strip stops a table being placed in front of it.
- Elbows and knees do not bend; carrying, eating, and drinking have no clip yet.
