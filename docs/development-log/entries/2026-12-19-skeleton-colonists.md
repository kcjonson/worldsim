# 2026-12-19 - Skeleton colonists, stage 1: a colonist drawn from a skeleton, and the old art removed

## Summary

A colonist is no longer five hand-drawn views moved as cutouts. He is one skeleton figure: joints in metres, posed by joint angles, wrapped in lofted body parts and garments, and drawn through the view rule furniture already uses. He stands, walks any heading with an eased turn, works at a bush or with his hands on a workbench top, and sleeps on the ground or on a mattress at any turn. The old colonist art, its motion file, and its four facing defs are deleted in the same work. This is stage 1 of "WOR-1487, Skeleton colonists"; every colonist still looks the same, as before.

It replaces the art and clips of the entry earlier the same day, [Colonist poses](./2026-12-19-colonist-poses.md). What that entry settled about which clip plays (`<action motion>`, `<usePose>`, `ecs::creaturePose`) carries over; its drawings, its per-facing clips, and its `turns` attribute do not.

## Details

### How it got here: three proof rounds

The earlier work stopped at sitting: a seated colonist had four views and a chair stands at any turn, so the two could not match. Three rounds of proofs outside the repo looked for a colonist that turns the way furniture does.

- Round A built him from solids, the way a parts item is built.
- Round B built him from slices.
- Round C put a capsule rig on a skeleton of joints.

The skeleton won. It is the only one of the three where a pose is data (a handful of joint angles) and the body, the clothes, and the view are each worked out from it, so one figure serves every turn, every piece of furniture, and every body. That matters more than the look of any one pose, because a body generator and worn garments are coming and both need something to hang on. Nothing of the proofs is checked in; every number and rule the engine needs is in the design doc.

### The view rule

A point at height `z` is drawn at `screenY = y - z * 0.35` (`heightRatio`, `assets/config/rendering/view.xml`). The ground plan is undistorted and free to turn. It is the rule placed items use, now in one helper, `assets::projectToView` (`ViewProjection.h`), where every site used to write it inline. A figure standing at an item's turn faces the item's front, with no art per facing.

### The approved look's rules

The view looks steeply down, which shows crowns and hides faces, and makes a level limb draw too long. Three cheats fix that, all data on the figure:

- The head is 1.25 times life (`headSize` in `body.xml`), with the eyes and brows 1.3 times again (`featureScale` in `face.xml`). Standing height is kept: the spine takes up what the legs give.
- The face slides up and the head tips back while he faces the viewer: features near the front of the face are painted up to 28 degrees higher on the head (`lift`), and the head pitches back 6 degrees (`tip`). Both ease to nothing as he turns away or lies down, so the back of a head and a sleeper's head are true.
- Limbs reach 0.8 as far along the ground (`reach`): each free joint keeps its height and sits 0.8 of its true ground distance from its parent. Pinned joints stay true: hips and shoulders, a toe from its ankle, hands on a surface, and every joint of a lying figure.

Parts are convex fills in painter order, each with a dark rim and two tones. There is no depth buffer and no skinned mesh.

### Level of detail is tags on one asset

There is one figure and no simpler copy of it for far zooms. The def's `<detailLevels>` (4, 8, 24, 48, 96 pixels a metre) names the densities it is built at, and each authored node carries a tag (`lod`, `rimLod`, `toneLod`, `seamLod`) with the meaning an SVG's `data-lod` already has: the node is drawn at a level whose density is at or above it. Section keys, rims, lit tones, seams, face features, hair parts, garment pieces, and decals are all tagged in the XML. Tessellation counts are six lists in the def, one number a level. The code holds no table of what drops where.

Two things changed from the first draft once it was drawn small: the hair cover is drawn at every level in coarse columns, and there are no rims below 24, because a rim is never thinner than 0.75 of a pixel and on a figure 7 pixels tall that left him mostly black.

### What was built

Data and loading (`libs/assets/assets/figure/`):

- `FigureDef.h`, `FigureLoader.cpp`: the `figure` and `garment` asset types and their five files. Loading is strict: an unknown element or attribute is an error, and a figure or garment with any problem is not loaded. Problems go to the validation report.
- `assets/world/creatures/Human/`: `skeleton.xml`, `body.xml`, `clips.xml` (stand, walk, work, workAtSurface, sleep), `face.xml` (content, asleep), `hair.xml` (the Bun). `assets/world/garments/`: Shirt, Trousers, Shoes, worn as the Settler outfit.

Pose and geometry (same folder):

- `FigureBody` (lengths and sections from the body numbers), `FigurePose` (joints from channels, pins, the reach rule), `FigureLoft` (sections to rings to convex segments, garment layers and their stand-off stacking), `FigureHead` (the head, face, and hair by turn), `FigureOrder` (part order from sphere proxies), `FigureMesh` (rims, tones, seams, the finished mesh).
- `ConvexFill.h` lifts the fill helpers out of `ItemView.cpp` for both to share.

Sim (`libs/sim/ecs/`):

- `CreaturePose` gives a point, a turn, the item rested on with the top of the part under him, and the hand surface. A colonist working at something with no use pose now turns to face it.
- `<usePose>` takes `facing`, `on`, and `hands`; `turns` is gone and is a load error. The Straw Bed, the Sleeping Spot, and the Workbench use them.
- The drawn turn is eased toward the wanted one at no more than 540 degrees a second, the short way round, and kept in `AnimationState`.

Drawing (`libs/world-view/world/rendering/`):

- `FigureDrawing` keys a mesh by figure, clip, phase step, turn step, pins, and level, and keeps the meshes in one table shared by every figure. `InstancedEntityRenderer` sends a figure's mesh through the triangle batch.
- Depth: a free figure is keyed at the ground point under his hips, which does not move with the walk cycle, so he does not flicker against a nearby trunk. A lying figure is keyed at his front-most joint, and one resting on an item just after the item's front-most strip.

### The walk

The approved walk took small steps, about 0.6 m a cycle, which at 2 m/s would cycle the legs more than three times a second. The built walk swings the thigh 25 degrees each way as a triangle wave, so a planted foot moves back at one speed, and folds the knee only while its foot is in the air. Its stride is 1.454 leg lengths, 1.015 m on the base human, about two cycles a second. A test holds the written stride within 2% of the measured one.

### The mesh cache and what it costs

A mesh is built only for a key no figure has stood at. Steps are as coarse as the level allows: at 24 pixels a metre, 16 phase steps and 32 turn steps, so a whole walk is 512 meshes. The table is bounded at 128 MiB, letting go of the meshes least lately drawn; a mesh at 24 pixels a metre is about 60 KiB. A colonist standing, holding a work pose, or sleeping costs a copy of his mesh to the screen each frame and nothing else.

One build of the base human, walking, in the Settler outfit (RelWithDebInfo, the machine busy for most runs, so these are ratios and not a baseline):

| Level (px/m) | Triangles | One build |
|---|---|---|
| 4 | 142 | 0.09 to 0.13 ms |
| 8 | 152 | 0.09 to 0.13 ms |
| 24 | 1,515 | 0.44 to 0.49 ms |
| 48 | 7,768 | 1.2 to 1.8 ms |
| 96 | 10,428 | 1.6 to 2.0 ms |

Read from the game's counters at the default zoom, colonists wandering, the machine busy:

| Figures | Triangles | Copy to the screen | Builds, table warm |
|---|---|---|---|
| 3 | 4,700 | 0.04 ms | 0 |
| 15 | 23,000 | 0.21 ms | 0.07 to 0.10 ms a frame |
| 50 | 77,000 | 0.68 ms | 0.01 to 0.13 ms a frame, 0.5 to 1.0 ms in the worst frame |

The budget the design sets is fifty figures at the default zoom inside 1 ms of CPU. Fifty are inside it on the mean and outside it in a frame that builds two meshes or more; builds a frame are not capped. The seam code was the first build's largest cost (485 of 890 microseconds at 24 pixels a metre) and was cut by skipping segments clear of the seam and reusing two buffers. The counters are under `figures` in `/api/state?what=uprights`.

### Deleted

- `assets/world/creatures/Human/human.svg`, `human_up.svg`, `human_down.svg`, `human_left.svg`, `human_right.svg`, and `biped.motion.xml`.
- The `Human_up`, `Human_down`, `Human_left`, and `Human_right` defs, and `<svgPath>`, `<motion>`, and `<worldHeight>` on `Human`.
- `HumanDirectionalAssets.test.cpp`.
- `CreaturePose::facing` and `rotation`, and `<usePose turns>`.

The cutout system itself stays, because the red deer still uses it: a `simple` def with a `<motion>` is drawn that way and a `figure` def this way, picked by the def's type, never by a flag.

### Known gaps at the end of stage 1

From the design's status line and defect table: the selection outline and click test for a figure, the low-mood marker's place above his head, and the asset manager's figure preview are the stage's last package. A sleeper in a bed lay on top of the blanket; since 2026-12-20 the Straw Bed's `<usePose>` holds a `<cover>` and he lies under it, the cloth drawn in his own mesh; since 2026-12-21 the cloth is spread by a Lua script the `<cover>` names (`assets/shared/scripts/blanket.lua`), run once each time he lies down with a seed of his own, and no C++ shapes it (the design's section 5.16). Lying with his head away from the viewer, the neck is drawn over the chin. A pose change is instant. The walk was judged from stills, not in motion.

## Related Documentation

- [Skeleton figures: technical design](../../technical/rendering/skeleton-figures.md), the source of truth
- [Figures](../../public/data/figures.md) and [Garments](../../public/data/garments.md), the data reference
- [Asset definitions: usePose](../../public/data/asset-definitions.md#usepose)
- [Creature motion](../../technical/vector-graphics/creature-motion.md), now the red deer's only
- [Rotatable placed items](../../technical/rendering/rotatable-placed-items.md), where the view rule comes from
- [Scenario 36: Colonist poses](../../testing/scenarios/36-colonist-poses.md)
- [2026-12-19 - Colonist poses](./2026-12-19-colonist-poses.md), the cutout work this replaces

## Next Steps

The design's later stages. Stages 2 to 8 each depend only on stage 1 unless noted.

- Stage 2, the body generator: every colonist gets a rolled body and skin.
- Stage 3, garments and outfits: the remaining garments (coat, jacket, breastplate, helmet, backpack, boots, underclothes), skirts, caps, packs, and a rolled starting outfit.
- Stage 4, sitting on chairs: a seated figure cut into slices among the chair's depth strips. Absorbs WOR-1482, colonist sitting.
- Stage 5, hair styles, beards, and the helmet's edge.
- Stage 6, moods as posture: content, tired, upset, and hurt stances with matching faces.
- Stage 7, carrying: an item held in both arms drawn against the chest.
- Stage 8, the asset manager's figure preview: turn, clip, body, and outfit controls. Needs stages 2 and 3.
- Animals stay on the cutout system (decided 2026-12-21): the skeleton is for people, and the stage that would have moved the red deer is dropped.
