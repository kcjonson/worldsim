# Creature motion

Created: 2026-12-19
Status: Implemented. Used by the red deer only, and removed when it moves to a skeleton.

How a creature drawn from SVGs moves. It is cutout animation: the drawing's named parts are moved whole from their rest position by clips written as data. There are no bones, no per-vertex bending, and no scripting.

The red deer is the one creature drawn this way. A colonist is not: he is a skeleton figure, a def of type `figure` with clips of his own in `Human/clips.xml`. For people, read [Skeleton figures](../rendering/skeleton-figures.md) (the design) and [Figures](../../public/data/figures.md) (the data). The renderer picks by the def's type: a `figure` def goes to the skeleton path and a `simple` def with a `<motion>` comes here. No asset is drawn both ways, and nothing here is a fallback for a figure.

The deer stays on this system until its own stage (stage 9 of the skeleton design). That stage deletes this document with the code under it: `MotionDef.h`, `MotionEval.*`, `AssetRegistry::getMotion`, the part deform in `InstancedEntityRenderer::emitAnimated`, `PosedSprite.h`, `ecs::FacingDirection`, and the facing suffix.

## The pieces

- Facings: A cutout creature is five `simple` defs: the creature itself (`RedDeer`) and one for each facing, found by name suffix (`RedDeer_up`, `RedDeer_down`, `RedDeer_left`, `RedDeer_right`). Each names its own SVG. The sim's heading is quantised to the four, and the facing def is the one drawn.
- Parts: Each movable piece of a drawing is a `<g id="...">` (or a `<path id>`) in the SVG: the deer's side views have `body`, `head`, `tail`, and four legs (`leg_back_far`, `leg_front_near`, and so on). A part carries its own rim and fills so it can move alone. Its first path starts its `d` at the part's joint, so node 0 is the pivot most drives want. A part drawn on another moves only by its own drives, so whatever drives the one under it is written again for it.
- Motion file: An AssetDef names one with `<motion>side.motion.xml</motion>` (relative to the asset's folder, or `@shared/...`). Several facings can name the same file: the deer's two side views share `side.motion.xml` and its front and back views share `end.motion.xml`.
- Clip: A named pose or cycle in the motion file. The deer has one, `walk`.
- Drive: One row of a clip: one channel of one part.

Code: `libs/assets/assets/MotionDef.h` (the data), `MotionEval.cpp` (a clip at a phase, as one transform per part), `AssetRegistry::getMotion` (parsing and resolving against the drawing), `libs/world-view/world/rendering/DynamicEntityRenderSystem.cpp` (which clip plays, and its clock), `libs/sim/ecs/CreaturePose.h` (what the creature is doing, as a pose).

## Motion file format

From `assets/world/creatures/RedDeer/side.motion.xml`, a four-beat walk with the legs a quarter cycle apart:

```xml
<Motion>
  <clip name="walk" stride="1.2">
    <drive part="leg_back_far"   node="0" channel="rotation" fn="sine" amp="16" freq="1" phase="0.0"/>
    <drive part="leg_front_far"  node="0" channel="rotation" fn="sine" amp="14" freq="1" phase="0.25"/>
    <drive part="leg_back_near"  node="0" channel="rotation" fn="sine" amp="16" freq="1" phase="0.5"/>
    <drive part="leg_front_near" node="0" channel="rotation" fn="sine" amp="14" freq="1" phase="0.75"/>
    <drive part="body"           node="0" channel="posY"     fn="sine" amp="0.8" freq="2" phase="0.0"/>
    <drive part="tail"           node="0" channel="posY"     fn="sine" amp="0.8" freq="2" phase="0.0"/>
    <drive part="head"           node="0" channel="rotation" fn="sine" amp="3"  freq="2" phase="0.1"/>
  </clip>
</Motion>
```

### clip

| Attribute | Meaning |
|---|---|
| `name` | What the game asks for. A name ending in a facing's suffix (`_left`, `_right`, `_up`, `_down`) is that facing's version of the clip before the suffix. |
| `stride` | Metres walked per cycle. The clip runs only while the creature moves. Default 1. |
| `period` | Seconds per cycle. Set it and the clip runs on time instead of travel; a clip with only offsets is a held pose and any period does. |

A skeleton figure's clip has a `stride` too, but in leg lengths, not metres. The two formats share names and nothing else.

### drive

A drive's value is `offset + amp * fn(freq * phase + phase offset)`, where the clip's phase runs 0 to 1 over a cycle.

| Attribute | Meaning |
|---|---|
| `part` | The SVG id it moves. `*` is every part of the drawing, one drive each. A drive of a part the drawing lacks is skipped, so one file serves two views whose parts differ. |
| `channel` | `rotation` (degrees), `posX` / `posY` (SVG user units), `scaleX` / `scaleY` (a change from 1, so `-0.2` is 80%). |
| `offset` | The held value. Default 0. |
| `amp` | The swing about the offset. Default 0. |
| `fn` | `sine`, `triangle`, or `halfsine` (a sine's positive half, then 0 for the other half: a foot that lifts and plants). |
| `freq` | Cycles per clip cycle. 2 for a bob that lands on each footfall. |
| `phase` | Where in its cycle the drive starts, 0 to 1. |
| `node` | The pivot for rotation and scale: this node of the path's `d`. Default 0. |
| `pivotPart` | The part whose node is the pivot, when it is not the part being moved. |

Rotation is in screen terms, y down: a positive angle swings a hanging limb toward screen-left. Left and right facings are separate drawings, so a clip whose limbs swing toward the facing is written once per side with the signs flipped. The deer's two side views share one `walk`.

### Order

A part's drives apply in the order written, each onto what the earlier ones left. Write the part's own motion first (at its joint), then whatever moves the creature as a whole.

## Which clip plays

Each frame, for a cutout creature with an `AnimationState`:

1. Moving: `walk`.
2. Otherwise the clip of what it is doing, from `ecs::creaturePose`: an item it is using names one with `<usePose motion>`, else the running action names one with `<action motion>`. A cutout creature takes the clip and the use pose's point only; a use pose's `facing`, `on`, and `hands` are a skeleton figure's. No deer behavior names a clip today, so a deer walks or stands.
3. Otherwise none: the rest pose, on the instanced path.

The clip is looked up as `name + facing suffix`, then `name`. A new clip starts at phase 0. The clock runs at the game's speed and stops with it.

## Limits

- A part moves whole. Nothing bends.
- A creature is drawn in one of four facings, so it snaps between them as it turns.
- A moving creature is drawn by the CPU path every frame (the instanced path draws only the rest pose).
- The selection outline is the rest pose's silhouette, placed where the pose puts the creature and taken through the clip's whole-body drives (`assets::evaluateBody`); it does not follow a single limb. The click hit-test places the creature the same way, through `worldview::posedSprite`.
