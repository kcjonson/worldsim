# Creature motion

Created: 2026-12-19
Status: Implemented

How a creature drawn from one SVG walks, works, and lies down. The red deer is drawn this way. A colonist is not: he is a skeleton figure ([Skeleton figures](../rendering/skeleton-figures.md)), with clips of his own in `Human/clips.xml`. It is cutout animation: the drawing's named parts are moved whole from their rest position by clips written as data. There are no bones, no per-vertex bending, and no scripting.

## The pieces

- **Parts.** Each movable piece of the drawing is a `<g id="...">` (or a `<path id>`) in the SVG: `head`, `torso`, `arm_left`, and so on. A part carries its own rim and fills so it can move alone. Its first path starts its `d` at the part's joint, so node 0 is the pivot most drives want. A part drawn on another (the eyes on the head) moves only by its own drives, so whatever drives the head is written again for the eyes.
- **Motion file.** An AssetDef names one with `<motion>side.motion.xml</motion>` (relative to the asset's folder, or `@shared/...`). Every facing sprite of a creature can name the same file.
- **Clip.** A named pose or cycle in the motion file: `walk`, `work`, `sleep`.
- **Drive.** One row of a clip: one channel of one part.

Code: `libs/assets/assets/MotionDef.h` (the data), `MotionEval.cpp` (a clip at a phase, as one transform per part), `AssetRegistry::getMotion` (parsing and resolving against the drawing), `libs/world-view/world/rendering/DynamicEntityRenderSystem.cpp` (which clip plays, and its clock), `libs/sim/ecs/CreaturePose.h` (what the creature is doing, as a pose).

## Motion file format

```xml
<Motion>
  <clip name="walk_right" stride="0.85">
    <drive part="leg_left" channel="rotation" fn="sine" amp="19" phase="0.0"/>
    <drive part="leg_left" channel="posY" fn="halfsine" amp="-1.6" phase="0.75"/>
    <drive part="torso" channel="rotation" offset="2.5"/>
    <drive part="*" channel="posY" fn="sine" amp="0.9" freq="2"/>
  </clip>
  <clip name="sleep" period="4.5">
    <drive part="torso" channel="scaleX" fn="sine" amp="0.03"/>
    <drive part="*" channel="rotation" pivotPart="torso" offset="-90"/>
  </clip>
</Motion>
```

### clip

| Attribute | Meaning |
|---|---|
| `name` | What the game asks for. A name ending in a facing's suffix (`_left`, `_right`, `_up`, `_down`) is that facing's version of the clip before the suffix. |
| `stride` | Metres walked per cycle. The clip runs only while the creature moves. Default 1. |
| `period` | Seconds per cycle. Set it and the clip runs on time instead of travel; a clip with only offsets is a held pose and any period does. |

### drive

A drive's value is `offset + amp * fn(freq * phase + phase offset)`, where the clip's phase runs 0 to 1 over a cycle.

| Attribute | Meaning |
|---|---|
| `part` | The SVG id it moves. `*` is every part of the drawing, one drive each. A drive of a part the drawing lacks is skipped, so one file serves a front view with eyes and a back view without. |
| `channel` | `rotation` (degrees), `posX` / `posY` (SVG user units), `scaleX` / `scaleY` (a change from 1, so `-0.2` is 80%). |
| `offset` | The held value. Default 0. |
| `amp` | The swing about the offset. Default 0. |
| `fn` | `sine`, `triangle`, or `halfsine` (a sine's positive half, then 0 for the other half: a foot that lifts and plants). |
| `freq` | Cycles per clip cycle. 2 for a bob that lands on each footfall. |
| `phase` | Where in its cycle the drive starts, 0 to 1. |
| `node` | The pivot for rotation and scale: this node of the path's `d`. Default 0. |
| `pivotPart` | The part whose node is the pivot, when it is not the part being moved (the whole figure turning about the torso). |

Rotation is in screen terms, y down: a positive angle swings a hanging limb toward screen-left. Left and right facings are separate drawings, so a clip whose limbs swing toward the facing is written once per side with the signs flipped.

### Order

A part's drives apply in the order written, each onto what the earlier ones left. Write the limb's own motion first (at its joint), then whatever moves the figure as a whole. `walk` lifts each foot from the hip and then bobs every part; `sleep` breathes and then lays the figure down.

## Which clip plays

Each frame, for a creature with an `AnimationState`:

1. Moving: `walk`.
2. Otherwise the clip of what it is doing, from `ecs::creaturePose`: the furniture it is using names one with `<usePose motion="sleep">`, else the running action names one with `<action motion="work">`. A use pose's turn, rest, and hands are a skeleton figure's; a cutout creature takes its clip and its point only.
3. Otherwise none: the rest pose, on the instanced path.

The clip is looked up as `name + facing suffix`, then `name`. A new clip starts at phase 0. The clock runs at the game's speed and stops with it, so a paused sleeper holds still mid-breath.

To add a pose: write the clip, name it on the action or the furniture, and look at it in the asset manager, whose detail pane has a picker for a def's clips and plays the one for the facing shown.

## Limits

- A part moves whole. Elbows and knees do not bend.
- A posed creature is drawn by the CPU path every frame, as a walking one is (the instanced path draws only the rest pose).
- The selection outline is the rest pose's silhouette, placed where the pose puts the creature and taken through the clip's whole-body drives (`assets::evaluateBody`), so it lies down with a sleeper; it does not follow a single limb. The click hit-test and the low-mood marker place the creature the same way, all three through `worldview::posedSprite`.
- There is no sitting. A seated colonist has four views and a chair stands at any turn, so the two did not match on a chair turned between them; the Wooden Chair is plain furniture until sitting has a drawing that does.
