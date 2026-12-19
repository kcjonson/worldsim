# Creature motion

Created: 2026-12-19
Status: Implemented

How a creature drawn from one SVG walks, works, sits, and lies down. It is cutout animation: the drawing's named parts are moved whole from their rest position by clips written as data. There are no bones, no per-vertex bending, and no scripting.

## The pieces

- **Parts.** Each movable piece of the drawing is a `<g id="...">` (or a `<path id>`) in the SVG: `head`, `torso`, `arm_left`, and so on. A part carries its own rim and fills so it can move alone. Its first path starts its `d` at the part's joint, so node 0 is the pivot most drives want. A part drawn on another (the eyes on the head) moves only by its own drives, so whatever drives the head is written again for the eyes.
- **Motion file.** An AssetDef names one with `<motion>biped.motion.xml</motion>` (relative to the asset's folder, or `@shared/...`). Every facing sprite of a creature can name the same file.
- **Clip.** A named pose or cycle in the motion file: `walk`, `work`, `sleep`, `sit`.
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

A part's drives apply in the order written, each onto what the earlier ones left. Write the limb's own motion first (at its joint), then whatever moves the figure as a whole. `sit` shortens the legs from the hip and then lowers every part, which leaves the feet where they stood; `sleep` breathes and then lays the figure down.

## Which clip plays

Each frame, for a creature with an `AnimationState`:

1. Moving: `walk`.
2. Otherwise the clip of what it is doing, from `ecs::creaturePose`: the furniture it is using names one with `<usePose motion="sit">` (and puts the creature on the seat or the mattress, `lift` metres up the screen with its depth still the point on the ground), else the running action names one with `<action motion="work">`. An action that is `asleep` draws the down facing, so a sleeper lies face up whichever way he walked in.
3. Otherwise none: the rest pose, on the instanced path.

The clip is looked up as `name + facing suffix`, then `name`. A new clip starts at phase 0. The clock runs at the game's speed and stops with it, so a paused sleeper holds still mid-breath.

To add a pose: write the clip, name it on the action or the furniture, and look at it in the asset manager, whose detail pane has a picker for a def's clips and plays the one for the facing shown.

## Limits

- A part moves whole. Elbows and knees do not bend; a seated side view angles the whole leg forward.
- A posed creature is drawn by the CPU path every frame, as a walking one is (the instanced path draws only the rest pose).
- The selection outline is the rest pose's silhouette, placed where the pose puts the creature and taken through the clip's whole-body drives (`assets::evaluateBody`), so it lies down with a sleeper; it does not follow a single limb.
- A sitter is sorted at his feet like anyone standing, so the chair draws under him, except on a chair turned away from the camera: there he is sorted at the point he sits (`CreaturePose::sortsAtPoint`), behind the chair, and its back rail and seat draw over him. A chair is one depth strip, so he is never between its seat and its rail.
