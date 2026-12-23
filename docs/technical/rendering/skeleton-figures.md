# Skeleton figures: technical design

Created: 2026-12-19
Status: Stage 1 is built, packages A to E: the game draws colonists as skeleton figures, the old colonist art is deleted, a colonist is clicked and outlined on his drawn shape, and his marker stands on his crown. So are stages 2 (a rolled body each), 3 (garments and outfits), 4 (sitting on chairs), 5 (hair styles and beards), 6 (moods as posture), 7 (carrying), and 8 (the asset manager's figure preview, and the colonist himself in the Equipped tab, both seen from the front: 5.17). No stage is left (section 8); section 9 has the known defects and section 10 the open questions.

How a colonist is defined, posed, dressed, and drawn once the hand-drawn facing views are gone. A colonist is a skeleton of joints in metres, posed by joint angles, wrapped in lofted body parts and garments, and drawn through the same view rule as furniture ([Rotatable placed items](./rotatable-placed-items.md), section 2): the ground plan is undistorted and free to turn, and a point at height `z` is drawn at `screenY = y - z * heightRatio`, with `heightRatio` 0.35 from `assets/config/rendering/view.xml`.

The look was approved on 2026-12-19 from a study outside the repo. Nothing of that study is checked in, so every number, rule, and data shape the engine needs is written here. Where the engine has to restate a rule in its own terms (the study drew SVG with clip paths and masks, which the game's meshes do not have), the restatement is marked "engine form" and is checked by eye in the stage that builds it.

## 1. Goals, non-goals, what is deleted

### Goals

- One figure that stands, walks, works, sits, lies, and carries at any turn, on any furniture, with no art per facing.
- A body generator: eleven parameters and a beard make a person, and everything else is derived.
- Garments as data that fit any body by construction, worn as an outfit whose layers decide what is over what.
- All of it as XML a modder can write without Lua.
- Mood shown mainly by posture, identity from behind by hair silhouette.
- A cost that is measured, bounded by detail level, and paid only when a figure's pose or turn changes.

### Non-goals

- No 3D renderer, depth buffer, or skinned mesh. Parts are convex fills in painter order.
- No physics, cloth simulation, or inverse kinematics beyond a two-bone reach to a pin.
- No character creator UI, no worn-equipment gameplay (slots, crafting, warmth). The data model leaves room for them; [Clothing](../../design/game-systems/colonists/clothing/README.md) owns that design.
- No save format. The game has none yet (`PauseMenuDialog.cpp:85`). Section 4.13 says what a save will need to hold.
- Animals. How they are drawn is undecided (section 6), and the red deer stays on the cutout clip system.

### Deleted

In stage 1, in the same PR that adds the figure:

- `assets/world/creatures/Human/human.svg`, `human_up.svg`, `human_down.svg`, `human_left.svg`, `human_right.svg`, `biped.motion.xml`.
- The `Human_up`, `Human_down`, `Human_left`, `Human_right` defs in `Human.xml` (lines 50 to 80), and the `simple` def's `<svgPath>`, `<motion>`, and `<worldHeight>` on `Human`.
- `libs/assets/assets/HumanDirectionalAssets.test.cpp` (it asserts the four facing templates exist).
- The human branch of the facing-suffix logic: `renderDefName` in `SelectionSystem.cpp:77-82` and the suffix at `DynamicEntityRenderSystem.cpp:95-99` stop applying to a figure.

Not deleted, because the red deer is drawn by them and how animals are drawn is undecided (section 6): `MotionDef.h`, `MotionEval.*`, `AssetRegistry::getMotion` and `m_motionCache`, `EntitySprite::partTransforms`, `InstancedEntityRenderer::emitAnimated`'s part deform, `PosedSprite.h`, `ecs::FacingDirection`, `directionSuffix`, and [creature-motion.md](../vector-graphics/creature-motion.md).

## 2. What it rested on

The code as it stood before stage 1, which this design was written against. Stage 1 deleted the colonist's art and clips and changed the rest as section 8 says; the file and line references are to the code of that day.

| Area | Before stage 1 |
|---|---|
| The colonist's art | Five `simple` defs in `assets/world/creatures/Human/Human.xml`, one SVG each (`viewBox 0 0 240 400`, `worldHeight` 1.0), parts as SVG groups `leg_left, leg_right, arm_left, arm_right, torso, head, eyes`. A facing is a separate def found by name suffix |
| Clips | `biped.motion.xml`: `walk`, `work`, `sleep`, each with `_left` and `_right` versions. `MotionDef.h:24-108`, parsed by `parseMotionXml` (`AssetRegistry.cpp:595-632`), resolved against the SVG in `AssetRegistry::getMotion` (`:2653-2782`), evaluated by `evaluateClip` (`MotionEval.h:18`) into one 2x3 transform per SVG part |
| Which clip | `<action motion="work">` in `assets/config/actions/*.xml` and `<usePose motion="sleep" x y turns>` on a parts item (`AssetDefinition.h:349-356`). `ecs::creaturePose` (`libs/sim/ecs/CreaturePose.cpp:25-63`) reads the action, the task, and the target item each frame and stores nothing |
| What the sim gives | `ecs::Rotation.radians`, a continuous heading from velocity (`MovementSystem.cpp:187-191`); `ecs::FacingDirection`, the same quantised to four (`:193-214`); `ecs::Velocity`; `ecs::Action` and `ecs::Task`; `ecs::Mood` (value 0 to 100, band); `ecs::LowMoodEpisode`; `ecs::Inventory::leftHand/rightHand` and `carryingPackagedEntity`; `ecs::AnimationState {clip, phase}` |
| Per-frame draw | `DynamicEntityRenderSystem::update` (`DynamicEntityRenderSystem.cpp:30-182`) makes one `assets::EntitySprite` per entity (`EntitySprite.h:21-50`) with `anchorY` from `worldview::dynamicDrawKey` (`TemplateBounds.h:25-32`, the rest template's feet). A moving or acting colonist gets `partTransforms`; `InstancedEntityRenderer::emitAnimated` (`InstancedEntityRenderer.cpp:565-602`) copies the template's vertices, deforms each part's range, and sends them through `cedar::Primitives::drawTriangles` (`flushAnim`, `:813-833`). A colonist at rest goes instanced |
| Depth | One Y-sorted stream keyed by `anchorY` alone (`WorldDepthSort.cpp:220-244`), painter order, no depth buffer. A parts item enters as depth strips (`pushItemStrips`, `DynamicEntityRenderSystem.cpp:184`), one `EntitySprite` per strip. A colonist is one record, so he is wholly before or wholly after any strip |
| Parts items | Upright prisms only (`PartDefinition`, `PartsAsset.h:117`). Views are built per (template, turn, level) by `buildItemMesh` (`ItemView.cpp:813`) and kept on the GPU. Face tone is `assets::faceTone` (`FaceTone.h:13`) |
| Selection | A per-template rest silhouette (`AssetRegistry::getSilhouette`, `MeshSilhouette.h:19-44`), moved by the clip's whole-body transform only (`posedSprite`, `PosedSprite.h:43`). Hit test `SelectionSystem.cpp:387-414`, outline `:1079-1103` |
| Low-mood marker | `EpisodeMarkers.cpp:30-55` puts the marker above the top of the rest mesh's bounding box |
| Portraits | None draw the art. `theme::Avatar` is a disc with initials; `GearTabView.cpp:304` draws a fixed silhouette of its own |
| Asset manager | `AssetThumbnail` draws a `simple` def's meshes and plays a clip (`AssetThumbnail.cpp:253-296`); `AssetDetailView.cpp:236-266` lists the clips. Each facing is its own row |
| Creation | `GameScene::spawnColonist` (`GameScene.cpp:1882-1945`) adds `Appearance{"Human", 1.0, white}` and rolls attributes and traits from `std::mt19937 colonistRng(entity)` (`:1904`). No appearance data exists anywhere |
| Shadows | None under any entity. `DrawnShadows.*` is sight softening, not this |
| Carried items | Not drawn at all. A carried packaged entity is skipped (`DynamicEntityRenderSystem.cpp:64-76`) and nothing reads the hands for drawing |
| The first animal | `assets/world/creatures/RedDeer/`: five `simple` defs, four SVG facings, its own `side.motion.xml` and `end.motion.xml`, the same render path |
| Screen size | Zoom gives 2 to 160 pixels a metre, 24 at the default (`WorldCamera.h:19-23`, `kPixelsPerMeter` 8 in `GameScene.cpp:159`) |

What could be reused as it stood: `assets::GameViewConfig::Get().config()` for `heightRatio`, `assets::faceTone`, `assets::convexHull` (`PartsAsset.h:274`), `appendClosedStroke` and `appendOpenStroke` (`StrokeBands.h:21, 97`), `cutDepthStrips`, `AssetRegistry::stripLayout`, `detailLevelFor` (`DetailLevels.h:62`), `geometry::silhouetteOfTriangles`, the triangle batch, and the validation report.

What could not: `buildItemMesh` and everything under it (`visibleFaces`, `partsDrawOrder`, `placementMesh`) is tied to upright prisms and to a cache keyed by (template, turn, level), with one mesh shared by every instance. A figure has tilted lofts, a mesh of its own per colonist, and a pose that changes. `appendConvexFill` and `shaded` are file-local in `ItemView.cpp`; stage 1 lifted them into a shared header (`ConvexFill.h`). There was no shared helper that projects a 3D point, every site writing `y - z * heightRatio` inline; stage 1 added one (`assets::projectToView`).

## 3. Frames, units, and the view rule

- **Units.** Lengths in metres, angles in degrees in data and radians in code, colours as hex. No pixels anywhere but detail levels.
- **Figure frame.** `+x` is the figure's left, `+y` its front, `+z` up. The origin is the point on the ground under the root joint (the hips).
- **Turn.** Degrees clockwise on screen. At turn 0 the figure faces the viewer, the world's `+y`. A local point `(x, y, z)` is in the world at `(x cos t - y sin t, x sin t + y cos t, z)`. This is the convention a placed item's turn already has, so a figure using an item at the item's turn faces the item's front. From the sim's heading, `turn = Rotation.radians - 90 degrees`.
- **View rule.** `view(p) = (p.x, groundShare * p.y - heightShare * p.z)`. In the game `groundShare` is 1 and `heightShare` is the view config's `heightRatio`; from the front, level with the ground, they are 0 and 1, so a metre of height is a metre of screen and the ground plan's depth moves nothing. The two are in an `assets::ViewProjection` (`libs/assets/assets/ViewProjection.h`), made by `viewProjection(Viewpoint, const ViewConfig&)` and taken by `projectToView`, `viewRay`, and `viewDepth`. A figure's mesh is built with a `Viewpoint` (`Game` unless it is told `Front`), and "the view" below means the one it was built with. Items and walls are drawn by the game's view only. Numbers in this document are the game's view's unless they say otherwise; what the front view changes is all in 5.17.
- **View ray.** Depth along the ray is `depth(p) = groundShare * p.z + heightShare * p.y`; larger is nearer the viewer. The ray direction used for "is this surface seen" tests is `(0, heightShare, groundShare)`.
- **View metres.** A figure's mesh is built in metres after the view rule, relative to its origin. The renderer adds the origin's position and maps to the screen. The turn is baked into the mesh.

## 4. The data model

### 4.1 Kinds and files

Two new asset types join `simple`, `procedural`, and `parts` (`AssetType`, `AssetDefinition.h:330`):

- **`figure`**: a creature drawn from a skeleton. The def names its data files, which live in the creature's folder.
- **`garment`**: one wearable thing. Each garment is its own def in `assets/world/garments/<DefName>/<DefName>.xml`, so it has a defName, a label, a row in the asset manager, and room to become an item later.

Both load through the asset registry (`loadDefinitionsFromFolder`), so load problems go into the validation report the asset manager shows, Reload re-reads them, and `stage_assets` copies them beside the exe with no new rule.

The human's folder after stage 1:

```
assets/world/creatures/Human/
  Human.xml        the def: assetType figure, the creature block as today
  skeleton.xml     root <Skeleton>
  body.xml         root <Body>: proportions, the base body, the ranges and palettes a body is rolled from, sections
  clips.xml        root <Clips>: poses and cycles
  face.xml         root <Face>: features and expressions (stage 1: content and asleep)
  hair.xml         root <Hair>: styles (stage 1: one style)
  attributes.xml, memory.xml, mood.xml, traits.xml   unchanged
```

`creatureConfigFiles` (`CreatureConfigFiles.h`) refuses any root it does not know. It already skips files the primary def names in `<motion>`; it gains the same skip for files named in `<figure>`.

```xml
<AssetDef>
  <defName>Human</defName>
  <assetType>figure</assetType>
  <figure skeleton="skeleton.xml" body="body.xml" clips="clips.xml" face="face.xml" hair="hair.xml" shade="0.76">
    <tessellation ringPoints="6 6 8 12 16" roundEndRings="0 0 1 2 2" midStations="0 0 0 1 1"
                  lumpPoints="8 10 16 24 30" coverColumns="8 12 24 40 60" coverRows="1 1 2 3 3"
                  clothColumns="4 4 4 8 8" clothSteps="0 1 1 2 2" clothCurve="6 6 2.5 0.5 0.5"/>
  </figure>
  <detailLevels>4, 8, 24, 48, 96</detailLevels>
  <outfit name="Settler">
    <wear garment="Shirt"/>
    <wear garment="Trousers"/>
    <wear garment="Shoes"/>
  </outfit>
  <creature mood="true" walkSpeed="2" sightRadius="30"> ... </creature>
</AssetDef>
```

`<detailLevels>` and `<tessellation>` are the figure's level of detail (5.13). A figure has no template, so the registry's own per-template levels stay empty for it and the figure keeps the list (`FigureDef::detailLevels`).

Validation: each named file exists and has its root; every name one file uses from another resolves (a clip's channel is a channel the skeleton has, a section's bone is a bone, a clip's expression is one of the face, an outfit's garment is a garment def that fits this figure, a garment's piece names a bone of the figure it fits); every bone has a part; `<detailLevels>` is there and lists 24; each `<tessellation>` list has one number a level; every `lod` is 0 or more. An element or attribute the loader does not know is an error, which is how a later stage's elements (`<hang>`, `<fall>`, `seated`) are refused until that stage reads them. A figure or garment with any problem is not loaded at all.

A `figure`-typed def without a `<figure>` is a load error, and so is a `<figure>` on a def of any other type. A figure has no template mesh: `AssetRegistry::templateId` files it a template that holds no mesh and names its def, which is how the mover stream tells a figure from a cutout creature with the one name lookup it always made.

### 4.2 Skeleton

A skeleton is a spine, a head, and limbs. The evaluator knows these three joint groups and nothing else; a quadruped is a spine with four limbs (section 6).

```xml
<Skeleton>
  <!-- The root joint. Its height over the ground is the lowest foot point plus footClearance unless a clip sets it. -->
  <root name="hips" footClearance="0.05"/>

  <!-- From hips up to the neck base, length from the body. lean tips it forward. -->
  <spine name="torso" from="hips" to="neck" length="spine" below="0.10"/>

  <!-- Neck base to the head's centre. The head is one ellipsoid. -->
  <head name="head" from="neck" bone="neck" length="neck" partTo="0.62"
        radiusAcross="0.125" radiusFront="0.14" radiusUp="0.135"/>

  <!-- A limb is a mount point on the spine and three bones. -->
  <limb name="leg" joint="hip" sides="left right" mount="hips" across="hipOffset" up="-0.02"
        bend="back" lowerOutShare="0.4">
    <bone name="thigh" length="thigh" to="knee" seam="thighTop*1.7+0.03" seamLod="24"/>
    <bone name="shin" length="shin" to="ankle" seam="knee+0.03" seamLod="24"/>
    <bone name="foot" length="foot" to="toe" end="foot" along="0.02" eyeLevelOut="25" seam="0.07" seamLod="24"/>
  </limb>
  <limb name="arm" joint="shoulder" sides="left right" mount="neck" across="shoulderOffset" up="-0.055" eyeLevelUp="-0.085"
        bend="forward" lowerOutShare="0.3">
    <bone name="upperArm" length="upperArm" to="elbow" seam="armTop*2.1+0.03" seamLod="24"/>
    <bone name="forearm" length="forearm" to="wrist" seam="elbow+0.04" seamLod="24"/>
    <bone name="hand" length="hand" to="hand" end="straight" seam="0.05" seamLod="24"/>
  </limb>
</Skeleton>
```

`length`, `across` name lengths the body derives (4.3). `below` is how far the torso part runs below the hips joint. `partTo` is where along the neck bone the neck part stops (the head covers the rest). The head's `bone` names the neck's bone and a limb's `joint` its mount point, since neither can be made from another name. A limb is three bones on both sides (`sides` is `left right`), bent `back` (a knee: the lower bone's angle is `swing - bend`) or `forward` (an elbow: `swing + bend`), and a limb mounted on the spine's top joint is an arm to the pins and the part order. A bone's `seam` is the radius round the joint it starts at inside which a neighbour of the same colour hides the rim between them (5.7), written as a section value is (4.4); `seamLod` is its level of detail (5.13).

Joints this makes: `hips`, `neck`, `head`, and per side `hip`, `knee`, `ankle`, `toe`, `shoulder`, `elbow`, `wrist`, `hand` (`kneeLeft`, `handRight`, and so on). Bones: `torso`, `neck`, and per side `thigh`, `shin`, `foot`, `upperArm`, `forearm`, `hand`.

Channels a clip can set, all defaulting to 0:

| Channel | Unit | Meaning |
|---|---|---|
| `lean` | degrees | The spine tips forward about the hips |
| `sway` | degrees | The trunk tips toward his left about the hips, the head and arms with it; the legs stay |
| `rootHeight` | metres | Hips above the ground. Unset: the lowest ankle or toe sits `footClearance` above the ground |
| `rootForward` | metres | Hips moved along the figure's front from its origin |
| `rootPitch` | degrees | The whole figure pitched back about the hips; 90 lies it on its back with the head away from where it faced |
| `headPitch`, `headRoll`, `headYaw` | degrees | Nod down, tilt toward the left shoulder, turn left |
| `shoulderDrop`, `shoulderForward` | metres | Both shoulders lowered, or brought forward |
| `leg.swing`, `leg.bend`, `leg.out` | degrees | Thigh forward from straight down; knee bend; thigh out to the side |
| `arm.swing`, `arm.bend`, `arm.out` | degrees | Upper arm forward from straight down; elbow bend; upper arm out to the side |
| `arm.lowerOut`, `leg.lowerOut` | degrees | The lower bone's own out angle. Unset: the limb's `out * lowerOutShare` |
| `arm.inward`, `leg.inward` | none | The lower bone's direction pulled toward the body's middle by this much before normalising |

A limb channel is written with its side (`leg.swing` with `side="left"`). Every limb takes the same five (`swing`, `bend`, `out`, `lowerOut`, `inward`); the shipped clips set the last two on arms only. That is 5 body channels, 3 head, 2 shoulder, and 5 per limb; a typical pose sets about twelve.

### 4.3 Body parameters

Eleven numbers and a beard describe a person. The ranges are what the generator draws from.

| Parameter | Range | Draw | Meaning |
|---|---|---|---|
| `height` | 1.52 to 1.92 m | even | Standing height |
| `legs` | 0.492 to 0.542 | even | Share of height below the hips |
| `shoulders` | 0.172 to 0.234 m, plus 0.012 x `muscle` | even | Half-width at the shoulders |
| `hips` | 0.142 to 0.192 m, plus 0.022 x `girth` | even | Half-width at the hips |
| `girth` | 0 to 1 | `u^1.25` | Lean to heavy |
| `muscle` | 0 to 1 | even | Slight to brawny |
| `chest` | 0 to 1 | `u^1.6` | Chest fullness |
| `head` | 0.92 to 1.12 | even | Head size factor |
| `skin` | one of the skin palette | even | |
| `hairStyle` | a hair style name | by the styles' weights: as shipped bald about 1 in 15, the crest about 1 in 20, the other five even | |
| `hairColor` | one of the hair palette | even | |
| `beard` | `none`, `stubble`, `full` | 45% bearded where the style allows, half each | |

`u` is an even draw from 0 to 1. Girth and muscle are drawn first, since the shoulders and hips take a term of them; the roll (`ecs::rollBody`) draws the eight numbers, the skin, and the hair colour, ten draws but for a palette draw `drawIndex` rejects and takes again. `u^power` is cut down to a step of 1/4096 before it scales the range: `std::pow` is not rounded the same by every C library, and a step that coarse is the same from all of them where a last bit is not, and is under a fifth of a millimetre of height. `rollBody` leaves him the base body's style and no beard. Hair is its own roll (`ecs::rollHair`), made after his clothes are rolled and last of all his draws, so a seed's height, build, skin, hair colour, and clothes are what they were before hair was rolled: three draws whatever comes up, the style by the styles' `weight`, whether he is bearded (`<beards chance>`, 0.45), and whether that beard is full (`fullShare`, 0.5, the rest stubble). A style written `beard="false"` leaves him clean-shaven whatever was drawn. The base human, used wherever a figure has no rolled body (an entity with no `ecs::Body`, the asset manager's thumbnails and garment previews, and what its figure preview opens on), is one the ranges could roll, or the def does not load:

`height 1.72, legs 0.515, shoulders 0.205, hips 0.168, girth 0.3, muscle 0.45, chest 0.3, head 1.0, skin #E3AB7C, hairStyle Bun, hairColor #6B3D22, beard none`.

Palettes: skin `#F0C8A4 #E3AB7C #C98F62 #A8703F #7C4F2D #5A3A22`; hair `#2A1F1A #4A2E1C #6B3D22 #96602C #C9A253 #A13D1F #9A9A94 #D9D6CC`.

The ranges and palettes are the body file's, not the code's:

```xml
<ranges>
  <height    from="1.52"  to="1.92"/>
  <legs      from="0.492" to="0.542"/>
  <shoulders from="0.172" to="0.234" muscle="0.012"/>
  <hips      from="0.142" to="0.192" girth="0.022"/>
  <girth     from="0"     to="1" power="1.25"/>
  <muscle    from="0"     to="1"/>
  <chest     from="0"     to="1" power="1.6"/>
  <head      from="0.92"  to="1.12"/>
</ranges>
<palette name="skin" colors="#F0C8A4 #E3AB7C #C98F62 #A8703F #7C4F2D #5A3A22"/>
<palette name="hair" colors="#2A1F1A #4A2E1C #6B3D22 #96602C #C9A253 #A13D1F #9A9A94 #D9D6CC"/>
```

A draw is `from + u^power * (to - from)`, plus `girth` and `muscle` times the girth and muscle drawn; `power` is 1 when not written. All eight ranges and both palettes are required, `to` is at least `from`, and the girth and muscle ranges take no term of each other. `FigureBody.test.cpp` resolves the body at every corner of the ranges and holds each bone to a length and each section to a size.

#### Proportions

The body is a medium stylised one: shorter limbs, a longer and wider trunk, thicker limbs, a larger head, with the standing height kept. The constants are data so a mod can restyle every person at once.

```xml
<Body>
  <proportions referenceHeight="1.7"
               thighLength="0.79" shinLength="0.88" armLength="0.868"
               limbThickness="1.084" trunkDepth="1.06"
               shoulderWidth="1.048" hipWidth="1.036"
               headSize="1.25" reach="0.8"/>
  <!-- The base human: the body of a figure nothing rolled one for. -->
  <base height="1.72" legs="0.515" shoulders="0.205" hips="0.168" girth="0.3" muscle="0.45" chest="0.3" head="1.0"
        skin="#E3AB7C" hairStyle="Bun" hairColor="#6B3D22" beard="none"/>
  ...
</Body>
```

The length rule is fixed in code for a figure with two legs. With `k = height / referenceHeight`:

| Length | Value | Base human |
|---|---|---|
| `headScale` | `head * (0.9 + 0.1 k) * headSize` | 1.2515 |
| true leg segment | `(height * legs - 0.05) / 2` | 0.4179 |
| `thigh` | segment x `thighLength` | 0.3301 |
| `shin` | segment x `shinLength` | 0.3678 |
| `neck` | `0.035 + 0.135 * headScale` | 0.2039 |
| `spine` | `height - (thigh + shin + 0.05) - 0.02 - neck - 0.135 * headScale` | 0.5792 |
| `upperArm` | `0.27 k * armLength` | 0.2371 |
| `forearm` | `0.23 k * armLength` | 0.2020 |
| `hand` | `0.10 k` | 0.1012 |
| `foot` | `0.12 k` | 0.1214 |
| `shoulderOffset` | `shoulders * shoulderWidth` | 0.2148 |
| `hipHalf` | `hips * hipWidth` | 0.1740 |
| `hipOffset` | `0.56 * hipHalf` | 0.0975 |

The head ellipsoid's radii are the skeleton's three head radii times `headScale`: 0.156 across, 0.175 front to back, 0.169 up for the base human. No heights change with the stylising: the spine takes up what the legs give.

### 4.4 Sections

A part is a loft: a few cross-sections along a bone, each a superellipse with a half-width across the figure, a half-depth front to back, and an optional shift of its centre. A section's numbers are sums of a constant and per-parameter terms, then times a named scale.

```xml
<Body>
  ...
  <!-- Named half-widths other sections refer to. g, m, c are girth, muscle, chest. -->
  <width name="chestHalf" from="shoulderOffset" times="0.84" girth="0.015"/>
  <width name="waist" between="hipHalf chestHalf" low="0.8" high="1.1" by="girth"/>

  <!-- The head's rim, and its and its lumps' shading, by level of detail (5.13). -->
  <head rimLod="24" toneLod="24"/>

  <part bone="torso" exponent="2.35" roundStart="true" rimLod="24" toneLod="24">
    <!-- at: 0 is the part's bottom (0.10 m below the hips), 1 the neck base.
         spine="s" places a key at share s of the spine instead: at = (0.10 + s * spine) / (0.10 + spine). -->
    <key at="0"       width="hipHalf*0.62"          depth="0.075" depthGirth="0.03"  depthScale="trunk"/>
    <key spine="0"    width="hipHalf" widthGirth="0.02" depth="0.103" depthGirth="0.045" depthScale="trunk"
                      forward="-0.008" forwardGirth="-0.012"/>
    <key spine="0.38" width="waist"                 depth="0.086" depthGirth="0.095" depthScale="trunk"
                      forward="0.012" forwardGirth="0.065" lod="24"/>
    <key spine="0.68" width="chestHalf"             depth="0.102" depthMuscle="0.028" depthGirth="0.03" depthChest="0.012" depthScale="trunk"
                      forward="0.008" forwardChest="0.05" forwardGirth="0.015" lod="24"/>
    <key spine="0.9"  width="shoulderOffset-0.012"  depth="0.082" depthMuscle="0.02" depthGirth="0.015" depthScale="trunk"/>
    <key at="1"       width="0.075" widthMuscle="0.01" depth="0.062" depthMuscle="0.01"/>
  </part>

  <part bone="neck" exponent="2" rimLod="24" toneLod="24">
    <key at="0" radius="0.05" radiusMuscle="0.008" radiusGirth="0.01" scale="limb"/>
    <key at="1" radius="0.05" radiusMuscle="0.008" radiusGirth="0.01" scale="limb"/>
  </part>

  <!-- Named radii the limb sections share. -->
  <radius name="thighTop" value="0.078" girth="0.032" muscle="0.008" scale="limb"/>
  <radius name="knee"     value="0.053" girth="0.012" muscle="0.004" scale="limb"/>
  <radius name="ankle"    value="0.039" girth="0.005" scale="limb"/>
  <radius name="armTop"   value="0.049" muscle="0.015" girth="0.013" scale="limb"/>
  <radius name="elbow"    value="0.041" muscle="0.006" girth="0.006" scale="limb"/>
  <radius name="wrist"    value="0.031" girth="0.003" scale="limb"/>

  <part bone="thigh" exponent="2" roundStart="true" roundEnd="true" rimLod="24" toneLod="48">
    <key at="0"   width="thighTop" depth="thighTop*1.06"/>
    <key at="0.5" width="mix(thighTop,knee,0.45)" depth="mix(thighTop,knee,0.4)" lod="48"/>
    <key at="1"   width="knee" depth="knee*1.05"/>
  </part>
  <part bone="shin" exponent="2" roundStart="true" roundEnd="true" rimLod="24" toneLod="48">
    <key at="0"   width="knee" depth="knee*1.05"/>
    <key at="0.3" width="knee+0.004" widthMuscle="0.008" depth="knee+0.008" depthMuscle="0.01" forward="-0.012" lod="48"/>
    <key at="1"   width="ankle" depth="ankle*1.08"/>
  </part>
  <part bone="foot" exponent="2" roundStart="true" roundEnd="true" rimLod="24" toneLod="48">
    <key at="0"   width="0.044" depth="0.046" scale="limb"/>
    <key at="0.6" width="0.047" depth="0.036" scale="limb" lod="48"/>
    <key at="1"   width="0.040" depth="0.030" scale="limb"/>
  </part>
  <part bone="upperArm" exponent="2" roundStart="true" roundEnd="true" rimLod="24" toneLod="48">
    <key at="0"    width="armTop" depth="armTop*1.05"/>
    <key at="0.45" width="mix(armTop,elbow,0.35)" widthMuscle="0.006" depth="mix(armTop,elbow,0.35)" depthMuscle="0.008" lod="48"/>
    <key at="1"    width="elbow" depth="elbow"/>
  </part>
  <part bone="forearm" exponent="2" roundStart="true" roundEnd="true" rimLod="24" toneLod="48">
    <key at="0"    width="elbow" depth="elbow"/>
    <key at="0.28" width="elbow+0.003" widthMuscle="0.006" depth="elbow+0.004" depthMuscle="0.006" lod="48"/>
    <key at="1"    width="wrist" depth="wrist*1.1"/>
  </part>
  <part bone="hand" exponent="2" roundStart="true" roundEnd="true" rimLod="24" toneLod="48">
    <key at="0"   width="0.024" depth="0.030" scale="limb"/>
    <key at="0.5" width="0.026" depth="0.042" scale="limb" lod="48"/>
    <key at="1"   width="0.020" depth="0.032" scale="limb"/>
  </part>

  <!-- A depth other rules read. -->
  <depth name="backDepth" value="0.110" girth="0.030" muscle="0.02" scale="trunk"/>
</Body>
```

A width or depth value is a number, a name, or one of `name*factor`, `name+constant`, `name-constant`, `name*factor+constant`, `mix(a,b,t)`. A name is a body length (4.3) or a value named earlier in the file. `scale="limb"` multiplies by `limbThickness`, `scale="trunk"` by `trunkDepth`; a named radius already carries its scale. `between="a b" low high by` is `lerp(min(a,b) * low, max(a,b) * high, by)`. Limbs are 3 keys, the torso 6: three to six a bone.

Level of detail (5.13) is written on the nodes: a key's `lod` (a part's first and last keys carry none, so every level lofts the whole bone), a part's `rimLod` for its dark rim and `toneLod` for its lit tone, and the same two for the head on `<head>`. The shipped human, as above: every rim is 24; the torso, neck, and head are lit from 24 and the limb parts from 48; the torso's waist and chest keys are 24 and its hip and shoulder keys are kept at every level; a limb part's middle key is 48.

The base human's resolved sections, for a test to hold (half-width, half-depth, forward shift, in metres):

| Part | Keys |
|---|---|
| torso | at 0: 0.1079, 0.0890, 0. At 0.1472: 0.1800, 0.1235, -0.0116. At 0.4713: 0.1585, 0.1214, 0.0315. At 0.7271: 0.1850, 0.1348, 0.0275. At 0.9147: 0.2028, 0.1012, 0. At 1: 0.0795, 0.0665, 0 |
| thigh | 0.0989, 0.1048; 0.0829, 0.0846; 0.0633, 0.0665 |
| shin | 0.0633, 0.0665; 0.0709, 0.0758, -0.012; 0.0439, 0.0474 |
| foot | 0.0477, 0.0499; 0.0509, 0.0390; 0.0434, 0.0325 |
| upperArm | 0.0647, 0.0679; 0.0620, 0.0629; 0.0493, 0.0493 |
| forearm | 0.0493, 0.0493; 0.0550, 0.0560; 0.0346, 0.0380 |
| hand | 0.0260, 0.0325; 0.0282, 0.0455; 0.0217, 0.0347 |
| neck | radius 0.0614 |

`backDepth` 0.1357.

### 4.5 Hair

Hair is paint on the skull above a lower edge that depends on the bearing round the head, plus lumps hung on the head, plus (long hair) a sheet down the back. Bearing is degrees round the head from its front toward its left; elevation is degrees above the head's equator. An edge table gives the lower edge's elevation by bearing folded to 0 to 180 (the two sides match), eased between rows with a smoothstep.

```xml
<Hair>
  <edge name="crop">   <at bearing="0" low="44"/> <at bearing="30" low="44"/> <at bearing="60" low="34"/> <at bearing="85" low="16"/> <at bearing="100" low="6"/>  <at bearing="125" low="-12"/> <at bearing="180" low="-16"/> </edge>
  <edge name="back">   <at bearing="0" low="54"/> <at bearing="30" low="50"/> <at bearing="60" low="33"/> <at bearing="85" low="11"/> <at bearing="100" low="-2"/> <at bearing="125" low="-22"/> <at bearing="180" low="-26"/> </edge>
  <edge name="bob">    <at bearing="0" low="30"/> <at bearing="25" low="28"/> <at bearing="45" low="6"/>  <at bearing="62" low="-18"/> <at bearing="80" low="-38"/> <at bearing="100" low="-46"/> <at bearing="180" low="-50"/> </edge>
  <edge name="long">   <at bearing="0" low="50"/> <at bearing="9" low="46"/>  <at bearing="26" low="30"/> <at bearing="55" low="14"/> <at bearing="75" low="-20"/> <at bearing="100" low="-40"/> <at bearing="180" low="-50"/> </edge>
  <edge name="helmet"> <at bearing="0" low="36"/> <at bearing="30" low="34"/> <at bearing="48" low="10"/> <at bearing="60" low="-30"/> <at bearing="100" low="-40"/> <at bearing="180" low="-44"/> </edge>

  <style name="Bald" label="A bald head" ears="true"/>
  <style name="Crop" label="Cropped hair" ears="true"> <cover edge="crop" skinTint="0.72"/> </style>
  <style name="Short" label="Short parted hair" ears="true">
    <cover edge="back" partDrop="9"/> <shadow lod="48"/> <edgeLine lod="48"/> <shine lod="48"/> <marks kind="side" lod="96"/>
  </style>
  <style name="Bun" label="Hair in a Bun" ears="true" beard="false">
    <cover edge="back"/> <shadow lod="48"/> <edgeLine lod="48"/> <shine lod="48"/> <marks kind="radial" lod="96"/>
    <mass bearing="180" elevation="62" reach="1.1" radii="0.058 0.058 0.058" lod="24"/>
  </style>
  <style name="Bob" label="A bob" beard="false">
    <cover edge="bob"/> <shadow lod="48"/> <edgeLine lod="48"/> <shine lod="48"/> <marks kind="whorl" lod="96"/>
    <mass bearing="180" elevation="-30" reach="0.5" radii="0.14 0.112 0.1" eyeLevelRadii="0.15 0.112 0.098" lod="24" blend="true"/>
  </style>
  <style name="Long" label="Long hair">
    <cover edge="long"/> <shadow lod="48"/> <edgeLine lod="48"/> <shine lod="48"/> <marks kind="centre" lod="96"/>
    <mass bearing="180" elevation="-30" reach="0.45" radii="0.146 0.112 0.1" eyeLevelRadii="0.15 0.112 0.098" lod="24" blend="true"/>
    <fall length="0.36" lod="24">
      <key at="0" width="0.118" depth="0.07"/> <key at="0.5" width="0.125" depth="0.05"/> <key at="1" width="0.1" depth="0.032"/>
    </fall>
  </style>
  <style name="Crest" label="A crest of hair" ears="true">
    <cover edge="crop" skinTint="0.3"/>
    <mass bearing="0"   elevation="74" reach="1.0"  radii="0.024 0.04 0.04" lod="24"/>
    <mass bearing="0"   elevation="90" reach="1.04" radii="0.026 0.06 0.045" lod="24"/>
    <mass bearing="180" elevation="62" reach="1.03" radii="0.026 0.055 0.045" lod="24"/>
    <mass bearing="180" elevation="36" reach="1.0"  radii="0.024 0.045 0.045" lod="24"/>
  </style>

  <beards chance="0.45" fullShare="0.5">
    <stubble halfWidth="75" top="-6" eyeLevelDip="10" drop="52" taper="0.2" hairShare="0.4" lod="48"/>
    <full halfWidth="75" top="-6" eyeLevelDip="10" drop="57" taper="0.2" lod="24">
      <mass bearing="0" elevation="-38" reach="1.05" radii="0.06 0.045 0.065" lod="24"/>
    </full>
  </beards>
</Hair>
```

The `bob` and `long` edges are not the approved look's: its bob came down the side of the head in one step, which showed as a notch at three-quarter turns, and its long style's parting sat so high on the brow that the hair read as a cap.

- Each thing a style is drawn from is its own element, so each carries its own `lod` (5.13): `<cover>` (the paint above an edge), `<shadow>` (the cover's shadow on the forehead), `<edgeLine>`, `<shine>`, `<marks kind>`, each `<mass>`, and the `<fall>`. One that is not written is not drawn.
- Every style is data: a style added to the file is rolled, drawn, and taken by `/api/dev/colonist?hairStyle=` with no change of code. `weight` is a style's share of the roll (1 when not written; 0 keeps a style out of the roll and leaves it to be set by hand), and `beard="false"` keeps a rolled person with that style clean-shaven. A file holds one style or more, and at least one weighs above 0. A colonist holds his style's name (4.13), so styles can be put in another order, added, and taken out under living colonists: one whose style is gone is drawn with no hair, and `FigureDrawing` logs it once for each such person.
- A style with no `<cover>` paints no cover (bald), and so has no shadow, edge line, marks, or shine.
- `skinTint` is the share of the hair's colour in the cover, the rest the skin: `mix(skin, hairColor, 0.72)` is a head cropped close, and the crest's 0.3 the shaved sides of its head.
- `partDrop` lowers the edge on the head's left and raises it on its right: `low(b) - 9 * sin(clamp(b, -90, 90)) * (1 - smoothstep(60, 100, |b|))`, with `b` signed. A helmet's edge takes none.
- A `mass` is an ellipsoid centred on the head's surface direction times `reach`, radii (across, front, up) times `headScale`, on the head's axes. Masses of hair that are drawn together (both behind the head, or both in front of it) are one shape: each is rimmed, then each is filled again inside its own rim, so no rim crosses from one into the next. That is what makes the crest's four one ridge. `blend="true"` is for a mass that runs into the hair on the skull (the bob's and the long style's, behind the neck): in front of the head it has its rim only where it is outside the head's outline, so no line crosses the back of the head.
- A `fall` is a loft from the back of the skull (`head - 0.07 * headScale` along the head's front; under a helmet `-0.10 * headScale` front and `-0.085 * headScale` up) to a point on the back, `length` below the head joint: `neck + up * (neckLength - length - 0.1 * (headScale - 1)) - front * (0.72 * backDepth + stand-off under it + 0.03)`. Its key widths and depths times `headScale`, round at both ends, in the hair's colour with the head's rim and tone tags. The stand-off is what the back wears over the top fifth of the spine part.
- `ears="false"` hides the ears (the hair covers them). A helmet hides them too.
- A helmet's cover replaces the hair's, and a mass whose elevation is above the helmet's edge at its bearing is under it and not drawn. What hangs below the edge shows: the long style's fall, which leaves the skull lower under a helmet. The bob's and the long style's masses are above the helmet's edge at the back and so are hidden, which leaves a helmeted bob with no hair showing.
- A beard is not rolled with `Bun` or `Bob` (their `beard="false"`); the dev API can still set one.
- `<beards>` holds the two beards (4.6) and their shares of the roll.

### 4.6 Face

Features are drawn on the head's surface at (bearing, elevation). `featureScale` 1.3 enlarges the eyes and brows about their centres; the numbers below are before it, with `f` for the scale so each rule stays visible.

```xml
<Face featureScale="1.3" lift="28" tip="6" fringe="52" eyeLevelFringe="42" whiteColor="#F6EEDD" irisColor="#2B1A12" blushColor="#D9765A" mouthColor="#6A2C22">
  <!-- The level of detail each feature is first drawn at (5.13); one with no row is drawn at every level. -->
  <feature name="iris" lod="24"/>     <feature name="ears" lod="24"/>
  <feature name="eyeWhite" lod="48"/> <feature name="lash" lod="48"/> <feature name="brow" lod="48"/>
  <feature name="mouth" lod="48"/>    <feature name="nose" lod="48"/>
  <feature name="blush" lod="96"/>    <feature name="glint" lod="96"/>
  <expression name="content" eye="open"   brow="26 25.5 18" mouth="smile"   blush="0.45"/>
  <expression name="joyful"  eye="happy"  brow="31 32 23"   mouth="open"    blush="0.75"/>
  <expression name="tired"   eye="lidded" brow="25 21 11"   mouth="flat"    blush="0.15"/>
  <expression name="upset"   eye="angry"  brow="10 17 22"   mouth="frown"   blush="0.3"/>
  <expression name="hurt"    eye="shut"   brow="35 25 12"   mouth="grimace" blush="0.5"/>
  <expression name="asleep"  eye="closed" brow="25 24 17"   mouth="small"   blush="0.4"/>
</Face>
```

The features are `blush`, `eyeWhite`, `iris`, `glint`, `lash` (the lash, lid, and closed-eye lines), `brow`, `mouth`, `nose`, and `ears`. Every eye and mouth below is read, and a name outside them is a load problem. A face file must have `content`, and the expression a posture names (4.10) must be in the file. An eye that is a line (`closed`, `happy`, `shut`) is drawn at the lash's level; from the iris's level up to it, where an open eye is its iris dot, it is a flat dark mark in the rim colour (radii `6.2f` by `3f` at the iris's place), so no face is without eyes there. The lidded eye's crease scales with `f` as its lid does.

The feature shapes are fixed in code for the first version (a face editor is not a goal), with these numbers:

- **Eye centre**, per side `s` (+1 left, -1 right): bearing `s * (22 + 5 (f - 1))`, elevation `2 + 2 (f - 1)`.
- **Open, lidded, angry eye**: a white ellipse, radii `8f` by `9f` degrees, 18 points; an iris at (`-0.6 s`, `-0.8f`) from the centre, radii `6.2f` by `7.6f`, 16 points; a white glint at (`-2.4f`, `+3f`), radii `1.8f` by `2.3f`, 8 points.
  - Open and angry: an upper lash, the upper half of an ellipse `8.2f` by `9.2f` in 15 degree steps, rim colour, 0.008 `f` m wide.
  - Lidded: a lid over the upper half (the upper arc of `8.6f` by `9.6f` from 8 to 172 degrees, closed along elevation `-0.5f`), skin x 0.9; a lid line through (`-8.6f`, `-0.5f`), (0, `-1.4f`), (`8.6f`, `-0.5f`), rim colour, 0.009 `f` m; a crease under the eye through (-6, `-12f`), (0, `-13.5f`), (6, `-12f`), skin x 0.8, 0.007 m.
- **Happy eye**: a line through (-8, -3), (-5, 3), (0, 6), (5, 3), (8, -3) times `f`, rim colour, 0.013 `f` m.
- **Shut eye** (pain): a chevron through (`8s`, 6), (`-5s`, 0), (`8s`, -6) times `f`, 0.012 `f` m.
- **Closed eye** (asleep): a line through (-8, 1), (-5, -3), (0, -4.5), (5, -3), (8, 1) times `f`, 0.011 `f` m.
- **Brow**: nine steps from bearing `s * (9 + 2 (f - 1))` to `s * (37 + 7 (f - 1))`; elevation a quadratic through the expression's three values (inner, middle, outer), `(1-u)^2 in + 2u(1-u)(2 mid - (in + out) / 2) + u^2 out`, plus `9 (f - 1)`; thickness from `3.8f` (angry: `5f`) at the inner end to `1.8f` at the outer. Colour: hair x 0.68, darkened by half again when within 45 of the skin's luminance (`0.3 R + 0.59 G + 0.11 B`, 0 to 255).
- **Mouth** points are (bearing x `(1 + 0.4 (f - 1))`, elevation + 5). Lines are 0.011 m wide in the mouth colour (`#33120F` on dark skin, luminance under 115; `#C98A78` under a full dark beard).
  - smile: (-11, -24), (-6, -28), (0, -29.5), (6, -28), (11, -24).
  - frown: (-10, -31), (-5, -27), (0, -26), (5, -27), (10, -31).
  - flat: (-6, -28), (1, -28.6), (7, -27.6).
  - small: an ellipse at (0, -23), radii 3.6 by 2.8, 10 points, filled.
  - open: a fill `#7A2F2A` through (-14, -21.5), (0, -23), (14, -21.5), (11, -31), (5, -37), (0, -38.5), (-5, -37), (-11, -31), rimmed 0.006 m; teeth, white, through (-10.5, -23), (0, -24.2), (10.5, -23), (9, -27), (-9, -27).
  - grimace: a white fill through (-11, -24), (0, -22.8), (11, -24), (12, -30), (0, -32), (-12, -30), rimmed 0.007 m; a line through (-11.5, -27), (0, -27.6), (11.5, -27), 0.005 m.
- **Blush**: per side an ellipse at (`40s`, -15), radii 9.5 by 6.5, 14 points, `mix(skin, blushColor, 0.9)` (0.55 on dark skin), at the expression's opacity.
- **Nose**: a lump at (0, -7), radii (0.013, 0.019, 0.025) x head scale, skin x 0.93, no rim, one flat tone.
- **Ears**: lumps at bearing 90 and -90, elevation -4, reach 1.09, radii (0.016, 0.026, 0.036) x head scale, skin, one flat tone. The approved look had them at 0.97, where only their rims showed past the head's.
- **Beard**: a band across the jaw whose numbers are `hair.xml`'s `<beards>` (4.5). Its lower edge is `(halfWidth cos t (1 + taper sin t), top + drop sin t)` for `t` from 180 to 360 degrees in 20 steps, its upper edge at the same bearings is `top - dip (1 - (b / halfWidth)^2)`, and the band between is painted in four rows of quads on the head's surface (engine form: the approved look's one 23-point fill, star-shaped about its middle, folded over itself once the jaw turned past the head's edge, which is what was wrong with beards at three-quarter turns; quads are each cut to what is seen, as the hair's cover is). The shipped band is wider and higher than the approved look's (75 either side and from -6, where the look had 60 and -12), so that it reaches the cheek that is toward the viewer at a three-quarter turn. Full: the hair's colour, and its `<mass>` lumps under the chin, drawn behind the head at every turn. Stubble: `mix(skin, hairColor, hairShare)`, no lump.

### 4.7 Garments

This is how the shipped garments are made. A garment can also be drawn, on slots, and [Garments drawn on slots](./garment-slots.md) is the design by which that replaces everything here but caps, packs, and shells.

A garment is pieces. A piece names a bone and covers it from one fraction along it to another, standing off the body by a distance in metres. Because a piece is defined on the bone and offsets the body's own sections, it fits any body.

```xml
<garment fits="Human" wornIn="Outerwear" type="Coats" materialGroup="cloth">
  <color name="main"/>
  <color name="trim" shade="0.41"/>
  <color name="lining" shade="0.56"/>

  <piece bone="torso" from="0" to="1" standOff="0.028">
    <line color="lining" width="0.012" points="1,8 0.85,6 0.7,5 0.55,5 0.4,5 0.2,5 0.05,5"/>
    <patch color="lining" points="0.99,-30 0.8,4 0.99,34 1,12 1,-10"/>
  </piece>
  <hang from="hips" hem="1.3" standOff="0.03" flare="1.12">
    <line color="lining" width="0.012" points="0.1,5 0.4,4 0.7,4 1,4"/>
  </hang>
  <piece bone="upperArm" from="0" to="1" standOff="0.022"/>
  <piece bone="forearm" from="0" to="0.93" standOff="0.022 0.032"/>
  <piece bone="neck" from="0" to="0.55" standOff="0.022"/>
  <piece bone="torso" from="0.4" to="0.47" standOff="0.034" color="trim" over="1"/>
</garment>
```

A garment states the **clothing slots** it is worn in (`wornIn`; `assets::ClothingSlot`), whether it is worn on the **back** (`onBack`), whether it is **armour** and so comes off to sleep (5.16), and its **type**, the branches it is under in its slots' trees. The rule is the design's ([Clothing](../../design/game-systems/colonists/clothing/slots.md)): two garments clash when they share a slot, and the back holds one thing. A slot is stated and never worked out from the pieces. `assets::clashingPlace`, `assets::wornInside`, and `assets::putOn` (`FigureGarments.h`) are the only code that reads slots for this: where two garments clash, which of two lies inside, and putting one on a set of garments, which gives back what came off. `assets::garmentTypes` (`GarmentTypes.h`) gives a slot's tree of types, built from the garments loaded; no file lists the branches. A clothing slot is not one of the slots a garment is drawn on ([Garments drawn on slots](./garment-slots.md)), which are parts of the body.

Piece kinds:

| Element | Meaning |
|---|---|
| `<piece bone from to standOff>` | A layer on that bone's part between two fractions. `standOff` is one number, or two for start and end. A piece on a limb bone applies to both sides. `color` names one of the garment's colours (default `main`). `over` (-1, 0, 1) orders pieces of one garment that overlap along a bone |
| `<hang from="hips" hem standOff flare>` | A hanging piece (a coat's skirt, a dress). `from` is the skeleton's root joint, and it hangs over the limb mounted there. `hem` is in thigh lengths from the hip, above 0 and no more than 2; past 1 it runs on down the shin. `flare` (1 or more) widens the hem. It takes decals as a piece does, by fraction along the hang |
| `<cap bone radii shift>` | An ellipsoid at the bone's start joint (a pauldron), one a side on a limb's bone: radii (across, front, up), shifted (out to the side, front, up). On a body whose arm there, with what it wears, is wider than the cap, the cap is grown in its own shape until it is 0.012 m wider. It is left out when a garment over its own covers the joint, with a piece or with cloth drawn front and back (`DressedPart::coveredOver`), or a coat's sleeve would have the ball through it |
| `<pack bone from to halfWidth halfDepth squareness capTone trimLod>` | A box-like loft on the back, on the spine's bone only. `squareness` is its cross-section's exponent and `capTone` its far end's tone on the trim colour, both required. Its children `<ring at width>` and `<backLine from to width>` each draw one of its marks. A garment with a pack is not worn lying down (5.16) |
| `<shell bone from to standOff>` | Carries decals only, drawn on top of whatever the part shows (pack straps over a shirt). It is left out by the same test when a garment over its own covers all of its stretch, as a coat covers a belt |
| `<cover edge scale>` | Replaces the hair cover on the head with this garment's colour, along the named edge of the figure's hair file. `scale` (1 to 1.5) is how much larger the head under it is. Its children `<edgeLine width trimWidth>`, `<ridge width tone to>`, and `<nasal drop width trimWidth>` each turn one of a helmet's marks on, with a `lod`, and hold every size of it: none has a default in the code. One a garment |

Decals inside a piece, placed by (fraction along the bone, bearing round it in degrees, 0 the front, positive toward the figure's left):

| Element | Meaning |
|---|---|
| `<line color width points>` | A stroke through the points, cut where the surface turns away |
| `<patch color points rim>` | A filled shape, drawn when at least 60% of its points are seen. `rim="true"` outlines it 0.008 m wide |
| `<ring color width at>` | A stroke round the bone at one fraction |

A decal colour is one of the garment's colour names, `skin` (the wearer's skin: an open collar), or a hex.

A piece and a decal each take a `lod` (5.13). A decal's is the larger of its own and its piece's, as an SVG element's `data-lod` is the larger of its own and its group's. A piece a level does not draw is not on the bone at that level at all: nothing stands off it. The shipped garments tag the belt 24, the collar patch 24, and the button line and buckle 48:

```xml
<piece bone="torso" from="0.39" to="0.45" standOff="0.015" color="trim" over="1" lod="24">
  <patch color="#C9A44A" points="0.4,-7 0.4,7 0.44,7 0.44,-7" lod="48"/>
</piece>
```

`<hang>`, `<cap>`, `<pack>`, `<shell>`, and `<cover>` take a `lod` as a piece does, and a pack's ring and back line come in at its `trimLod`. A garment has at least one of the six elements, or a drawing. In the stage 3 garments: the coat's belt, collar piece, and collar patch are 24 and its seams 48; the jacket's hem band and collar 24 and its quilting 48; the breastplate's skirt and pauldrons 24 and its lines 48; a boot's cuff 24; the helmet's edge line and nose bar 24 and its ridge 48; the pack's straps 24 and its trim 48.

The garments and their numbers:

```xml
<!-- Underclothes: main #D9D2BD -->
<piece bone="torso" from="0" to="0.34" standOff="0.006"/>
<piece bone="thigh" from="0" to="0.3" standOff="0.006"/>
<piece bone="torso" from="0.64" to="0.88" standOff="0.006"/>

<!-- Trousers: main #465068, trim #2B2119 -->
<piece bone="torso" from="0" to="0.44" standOff="0.01"/>
<piece bone="thigh" from="0" to="1" standOff="0.012"/>
<piece bone="shin" from="0" to="1" standOff="0.012 0.022"/>
<piece bone="torso" from="0.39" to="0.45" standOff="0.015" color="trim" over="1">
  <patch color="#C9A44A" points="0.4,-7 0.4,7 0.44,7 0.44,-7"/>
</piece>

<!-- Shirt: main #C8623F, trim #7D3A24 -->
<piece bone="torso" from="0.36" to="1" standOff="0.012">
  <patch color="skin" rim="true" points="0.985,-32 0.86,0 0.985,32 1,14 1,-14"/>
  <line color="trim" width="0.01" points="0.86,0 0.74,0 0.62,0 0.5,0 0.38,0"/>
</piece>
<piece bone="upperArm" from="0" to="1" standOff="0.011"/>
<piece bone="forearm" from="0" to="0.45" standOff="0.011 0.016"/>

<!-- Padded Jacket: main #5F8291, trim #3D5661 -->
<piece bone="torso" from="0.2" to="1" standOff="0.042">
  <ring color="trim" width="0.009" at="0.34"/> <ring color="trim" width="0.009" at="0.48"/>
  <ring color="trim" width="0.009" at="0.62"/> <ring color="trim" width="0.009" at="0.76"/>
  <line color="trim" width="0.014" points="1,0 0.8,0 0.6,0 0.4,0 0.21,0"/>
</piece>
<piece bone="upperArm" from="0" to="1" standOff="0.036">
  <ring color="trim" width="0.009" at="0.35"/> <ring color="trim" width="0.009" at="0.7"/>
</piece>
<piece bone="forearm" from="0" to="0.9" standOff="0.034 0.03">
  <ring color="trim" width="0.009" at="0.3"/> <ring color="trim" width="0.009" at="0.62"/>
</piece>
<piece bone="neck" from="0" to="0.7" standOff="0.03"/>
<piece bone="torso" from="0.2" to="0.26" standOff="0.046" color="trim" over="1"/>

<!-- Breastplate: main #9AA4AC, trim #6A737B, strap #4A3424 -->
<piece bone="torso" from="0.46" to="0.97" standOff="0.03">
  <line color="trim" width="0.012" points="0.95,0 0.8,0 0.65,0 0.5,0"/>
  <ring color="trim" width="0.012" at="0.93"/>
</piece>
<piece bone="torso" from="0.36" to="0.48" standOff="0.05 0.034" color="trim" over="-1"/>
<cap bone="upperArm" radii="0.082 0.082 0.06" shift="0.012 0 0.022"/>
<piece bone="forearm" from="0.18" to="0.9" standOff="0.014"/>
<piece bone="shin" from="0.1" to="0.6" standOff="0.015"/>

<!-- Helmet: main #9AA4AC, trim #6A737B -->
<cover edge="helmet" scale="1.07">
  <edgeLine lod="24" width="0.024" trimWidth="0.013"/> <ridge lod="48" width="0.024" tone="1.25" to="-30"/>
  <nasal lod="24" drop="32" width="0.036" trimWidth="0.024"/>
</cover>

<!-- Shoes: main #5B4130 -->
<piece bone="foot" from="0" to="1" standOff="0.008"/>

<!-- Boots: main #4E3524, trim #2E1F15 -->
<piece bone="foot" from="0" to="1" standOff="0.013"/>
<piece bone="shin" from="0.48" to="1" standOff="0.03 0.02"/>
<piece bone="shin" from="0.48" to="0.56" standOff="0.034" color="trim" over="1"/>

<!-- Backpack: main #8A7A4A, trim #5D5231, strap #3F3620 -->
<pack bone="torso" from="0.44" to="0.98" halfWidth="0.15" halfDepth="0.085" squareness="3.6" capTone="1.25" trimLod="48">
  <ring at="0.62" width="0.014"/> <backLine from="0.62" to="0.2" width="0.02"/>
</pack>
<shell bone="torso" from="0.46" to="0.99" standOff="0.004">
  <line color="strap" width="0.026" points="0.99,38 0.9,40 0.78,44 0.64,50 0.5,60"/>
  <line color="strap" width="0.026" points="0.99,-38 0.9,-40 0.78,-44 0.64,-50 0.5,-60"/>
</shell>
```

A helmet's cover scales the head ellipsoid by its `scale`, hides the ears and every hair mass above its edge, and draws none of the hair's shadow, edge line, marks, or shine. Its marks, each sized by its element in the garment (the Helmet's numbers here): the edge as a rim line 0.024 m with a trim line 0.013 m on it, a ridge from brow over the crown to the nape (bearing 180, elevation -30) in main x 1.25 at 0.024 m, and a nasal bar from the edge at bearing 0 down 32 degrees, rim 0.036 m under trim 0.024 m. A pack's far end cap is trim times its `capTone` (the Backpack's 1.25), with its `<ring>` (at 0.62 of its length, 0.014 m) and its `<backLine>` (from 0.62 to 0.2, 0.02 m) in the trim colour.

### 4.8 Outfits

An outfit is a list of garments that don't clash, in any order. A `<wear>` may name what its garment is made of. What is worn is always kept innermost first, by `assets::wornInside`: by slot, in the order `ClothingSlot` is written in, from the body outward: Underwear, Tops, Bottoms, Footwear, Midlayer, Belt, Outerwear, Hands, Neck, Face, Eyes, Head. So the garment on the legs lies outside the shirt (shirts are always tucked), boots outside trousers, and a coat outside a breastplate. A garment in several slots goes by the first it names; two worn together never share a slot, so no two tie. What is worn only on the back is outside every slot.

```xml
<outfit name="Guard">
  <wear garment="Shirt" material="TaupeWool"/>
  <wear garment="Trousers" material="CharcoalWool"/>
  <wear garment="Boots"/>
  <wear garment="Breastplate"/>
  <wear garment="Helmet"/>
</outfit>
```

The six outfits of the approved look: Underclothes (Underclothes); Settler (Shirt, Trousers, Shoes); Coat (Shirt, Trousers, Boots, LongCoat); Jacket (Shirt, Trousers, Boots, PaddedJacket); Guard (above); Traveller (Shirt in Sand Linen, Trousers in Khaki Twill, Boots, Backpack). An outfit's garments don't clash, it names a garment once, and its garments have one `<pack>` between them at most, since two would be sized alike from the same body and tie in the part order; the loader refuses the rest. Any number may hang from the hips ([Garments drawn on slots](./garment-slots.md), section 4).

One outfit at most is written `under="true"` (Underclothes): what a garment shown by itself goes over, on its page in the asset manager and in its picture in the list. In the game nothing reads it.

What a new figure starts in is the def's `<wardrobe>`, beside its outfits:

```xml
<wardrobe>
  <start outfit="Settler" weight="5"/>
  <start outfit="Coat" weight="2"/>
  <start outfit="Jacket" weight="2"/>
  <start outfit="Traveller" weight="1"/>
  <materials garment="Shirt" values="RustLinen SlateCotton OchreLinen PlumCotton MossWool SandLinen BrickCotton BlueDenim"/>
  <materials garment="Trousers" values="NavyTwill KhakiTwill CharcoalWool OliveTwill"/>
  <materials garment="Boots" values="Leather"/>
  <!-- and a row for each of the other garments -->
</wardrobe>
```

A `<start>` is an outfit a new figure may land in, picked by its `weight` among the starts. An outfit with no start is never rolled: Underclothes and Guard are on the def for the dev verb and for what the game later hands out. A `<materials>` lists what a garment may be made of on somebody new, and the garment's colours follow from it. A material the outfit's own `<wear>` names stands, so the Traveller's shirt and trousers stay the outfit's. A figure with no `<wardrobe>` starts in its first outfit, each garment made of what the outfit says or else the first material of its group by name (`assets::usualMaterial`). Both the weights and the lists are this stage's, to be judged by the owner.

Outfits listed on the figure def are starting sets. What a colonist wears is per-colonist data (4.13).

### 4.9 Poses and clips

A clip is a named set of drives; each drive sets one channel. A clip whose drives have only an `offset` is a held pose. This keeps the names and pacing rules of today's clips, so `<action motion="work">` and `<usePose motion="sleep">` need no change: the name now finds a clip in the figure's `clips.xml`. There are no per-facing versions; `walk_left` and its like are gone.

```
value = offset + amp * wave(freq * t + phase)       t in cycles
sine(u) = sin(2 pi u)      triangle(u) as today      halfsine(u) = max(0, sin(2 pi u)) ^ power
```

Drives on one channel add. `side` is `left`, `right`, `both` (the default), or `alternate`: the left as written and the right half a cycle later. `perGirth` adds that many degrees times the body's girth (heavier people hold their arms further out).

```xml
<Clips>
  <!-- Nothing playing. -->
  <clip name="stand" period="4">
    <drive channel="lean" offset="2"/>
    <drive channel="leg.out" offset="4"/>
    <drive channel="arm.swing" offset="4"/>
    <drive channel="arm.bend" offset="10"/>
    <drive channel="arm.out" offset="9" perGirth="9"/>
  </clip>

  <!-- stride is in leg lengths (thigh + shin) a cycle, so a short person steps faster. -->
  <clip name="walk" stride="1.454">
    <drive channel="lean" offset="4"/>
    <drive channel="leg.swing" side="alternate" offset="2" fn="triangle" amp="25"/>
    <drive channel="leg.bend"  side="alternate" offset="5" fn="halfsine" power="1.2" amp="62" phase="0.25"/>
    <drive channel="leg.out" offset="3"/>
    <drive channel="arm.swing" side="alternate" fn="sine" amp="-24"/>
    <drive channel="arm.bend"  side="alternate" offset="18" fn="halfsine" amp="14" phase="0.5"/>
    <drive channel="arm.out" offset="8" perGirth="9"/>
  </clip>

  <!-- Working at something with no surface to rest the hands on: a tree, a bush, a wall being built. -->
  <clip name="work" period="0.85">
    <drive channel="lean" offset="5"/>
    <drive channel="headPitch" offset="10"/>
    <drive channel="leg.swing" side="left" offset="6"/>   <drive channel="leg.bend" side="left" offset="4"/>
    <drive channel="leg.swing" side="right" offset="-6"/> <drive channel="leg.bend" side="right" offset="6"/>
    <drive channel="leg.out" offset="6"/>
    <drive channel="arm.swing" side="right" offset="40" fn="sine" amp="22"/>
    <drive channel="arm.bend"  side="right" offset="62" fn="sine" amp="18" phase="0.25"/>
    <drive channel="arm.swing" side="left" offset="12"/>  <drive channel="arm.bend" side="left" offset="30"/>
    <drive channel="arm.out" offset="8" perGirth="9"/>
  </clip>

  <!-- Hands on a surface (a workbench top). The arms are solved to the pin (5.3); the clip gives the rest. -->
  <clip name="workAtSurface" period="0.85" hands="pinned">
    <drive channel="lean" offset="5"/>
    <drive channel="headPitch" offset="10"/>
    <drive channel="leg.swing" side="left" offset="6"/>   <drive channel="leg.bend" side="left" offset="4"/>
    <drive channel="leg.swing" side="right" offset="-6"/> <drive channel="leg.bend" side="right" offset="6"/>
    <drive channel="leg.out" offset="6"/>
  </clip>

  <!-- Lying on the back. The figure is placed by its head (5.3). The breath is the only motion. -->
  <clip name="sleep" period="4.5" lying="true" expression="asleep">
    <drive channel="rootPitch" offset="90"/>
    <drive channel="headPitch" offset="14"/>
    <drive channel="leg.out" side="left" offset="9"/>
    <drive channel="leg.swing" side="right" offset="40"/> <drive channel="leg.bend" side="right" offset="80"/> <drive channel="leg.out" side="right" offset="6"/>
    <drive channel="arm.swing" offset="2"/> <drive channel="arm.bend" offset="8"/> <drive channel="arm.out" offset="16" perGirth="6"/>
  </clip>

  <!-- Seated. The root height and each leg's angles come from the seat (5.3); the item's use pose puts his hips. -->
  <clip name="sit" period="5" seated="true">
    <drive channel="lean" offset="-6"/>
    <drive channel="headPitch" offset="4"/>
    <drive channel="leg.out" offset="3"/>
    <drive channel="arm.swing" offset="22"/> <drive channel="arm.bend" offset="50"/> <drive channel="arm.out" perGirth="5"/> <drive channel="arm.inward" offset="0.6"/>
  </clip>

  <!-- Walking with something held in both arms against the chest: the walk's legs, the arms held under it. -->
  <clip name="carry" stride="1.421" hands="holding">
    <drive channel="lean" offset="-3"/>
    <drive channel="leg.swing" side="alternate" offset="2" fn="triangle" amp="25"/>
    <drive channel="leg.bend"  side="alternate" offset="5" fn="halfsine" power="1.2" amp="62" phase="0.25"/>
    <drive channel="leg.out" offset="3"/>
    <drive channel="arm.swing" offset="24"/> <drive channel="arm.bend" offset="66"/> <drive channel="arm.out" offset="10"/> <drive channel="arm.inward" offset="0.3"/>
  </clip>

  <!-- Standing with it. -->
  <clip name="hold" period="4" hands="holding">
    <drive channel="lean" offset="-3"/>
    <drive channel="leg.swing" side="left" offset="3"/> <drive channel="leg.swing" side="right" offset="-3"/>
    <drive channel="leg.bend" offset="3"/> <drive channel="leg.out" offset="5"/>
    <drive channel="arm.swing" offset="24"/> <drive channel="arm.bend" offset="66"/> <drive channel="arm.out" offset="10"/> <drive channel="arm.inward" offset="0.3"/>
  </clip>
</Clips>
```

Clip attributes: `stride` or `period` as today (`stride` now in leg lengths: the first two bones of a limb on the root); `lying`, `seated`, `hands` tell the runtime which pins and reach exceptions apply (5.3); `expression` names a face the clip forces. A drive's `side` goes on a limb's channel only, `power` on a `halfsine` only, and a clip file must have `stand`. Stage 1 reads `lying` and `hands="pinned"`; `seated` is read from stage 4 and `hands="holding"` from stage 7. A clip is `lying` or `seated`, not both, and a body with a seated clip names a value `thighTop`. The breath in `sleep` is not written yet: the clip is a held pose.

Where the numbers come from: `stand`, `sleep`, `sit`, the leg and trunk rows of `workAtSurface`, and `hold` (the approved carry, which stood still) are the approved poses. `carry` is the walk's legs under the approved carry's arms and backward lean; the lean shortens the step, so its stride is 1.421 leg lengths where the walk's is 1.454, held to the measured one by the same test as the walk's.

The walk is this design's, answering open question 1 with bigger steps: the thigh swings 25 degrees each way as a triangle wave, so a planted foot moves back at one speed, and the knee folds only while its foot is in the air. Measured on the base human over 64 frames (`FigurePose.test.cpp`): the planted toe moves back 1.015 m a cycle, which is the clip's stride (1.454 leg lengths of 0.698 m), so at 2 m/s the legs cycle 1.97 times a second; over the frames a foot is the lower one the toe strays 5 mm from that line; the drawn shin runs from 0.303 to 0.368 m (true 0.368 m) under the reach rule. The test holds the written stride within 2% of the measured one, so a change to the walk's angles has to bring its stride along. It has not been judged in motion in the game. The arm swing in `work` and the breath in `sleep` were not in the approved look and are tuned by eye in the stage that adds them.

**The walks of the moods** (`trudge`, `stomp`, `limp`, `bounce`) are clips like any other, named by a posture's `walk` (4.10), and are held to the ground by the same test, each foot in turn. The thigh's triangle is the stride in all of them; a `halfsine` a quarter cycle on is added to the knee, or the thigh, only while the foot is in the air.

| Clip | For | Stride | What it does |
|---|---|---|---|
| `trudge` | tired | 1.369 | bent over 13 degrees, the foot lifted half as high as the walk's, the arms hanging and hardly swinging, the head lolling with each step |
| `stomp` | upset | 1.446 | upright, the knees and feet high, the arms stiff, held out, and swung hard, the chin down |
| `limp` | hurt | 1.268 | bent over, short steps on a bent left knee, the arms across the middle; the trunk is thrown 17 degrees over the good right leg while that one stands, and comes back past upright on the left |
| `bounce` | joyful | 1.501 | leaning back, the knees high, the bent arms swinging wide, the head up |

Walking speed is the sim's and a mood does not change it, so a shorter stride is a quicker step: at 2 m/s the limp is 2.3 cycles a second where the walk is 2. A trudge as short as a weary person's would hurry, so what says tired is the bend, the dragging feet, and the arms, and its stride is only a little under the walk's. The arms across the middle are not seen from behind, so there the limp is told from the trudge by its lurch: `sway` tips the trunk, head, and arms and leaves the legs, so the feet stay where they stand.

How today's names map:

| Used by | Name | Becomes |
|---|---|---|
| harvest, clear, craft, build, deconstruct, wash (`assets/config/actions/carrying.xml:4,9`, `making.xml:4,7,10`, `behaviors/human/washing.xml:19`) | `work` | `work`, or `workAtSurface` when the target item gives a hand surface (4.12) |
| `sleeping.xml:27`, `oversleep.xml:40,43`, `SleepingSpot.xml:38`, `StrawBed.xml:68` | `sleep` | `sleep` |
| moving faster than 0.05 m/s | `walk` | `walk`, or the walk of the posture he holds (4.10), or `carry` when both arms are full (4.11) |
| nothing | (rest pose, instanced) | `stand` |
| on his feet and not moving, both arms full | (none) | `hold`, whatever motion his action names |
| the Wooden Chair (`Chair.xml`) | `sit` | `sit` |

### 4.10 Moods as postures

A posture is a held stance, in `clips.xml` beside the clips: drives with an `offset` (and `perGirth`) and no `fn`, laid over whatever clip plays (`layPosture`, `figure/FigurePose.cpp`). A channel the posture drives takes the posture's value in place of the clip's, not added to it, so a stance reads the same over the stand's own bent elbows as its numbers say; a channel it leaves is the clip's. Over every clip it takes the trunk, head, and shoulder channels (`lean`, `headPitch`, `headRoll`, `headYaw`, `shoulderDrop`, `shoulderForward`). It takes the arm and leg channels only while the clip is the one named `stand` (`kStandClip`), so a worker keeps his hands on the surface and a sitter his legs. A lying clip takes none of it.

A posture may name a **walk** of its own (`walk="trudge"`): the clip he moves by in place of `walk`, played whole with nothing of the posture laid over it, so it says all it has to: lean, head, and arms too. It is a clip with a stride, on its feet and its hands free, which the loader holds it to; a posture that names none walks by `walk` with its trunk and head laid over. A mood that changes mid stride goes on from the same point of the cycle. With both arms full he keeps `carry`, and the posture is laid over that. A limb swings against the spine, so a lean laid over a clip with a stride is added to the legs' swing: they hang as they did, and the planted foot stays put. A modder adds a walk for a new posture with a `<clip>` and that one attribute.

A posture may not drive the root channels, which stay the clip's, nor `sway`, which would take a worker's hands off his bench (the lean that brings pinned hands to a surface is solved upright, so a clip with `hands="pinned"` may not sway either), and its drives take no wave (`fn`, `amp`, `freq`, `phase`, `power`) and no `side="alternate"`, each refused by name. A posture cannot be named `none` or `mood`: the table says `none` for no posture, and `mood` is the word that gives a forced posture back.

```xml
<posture name="content" expression="content">
  <drive channel="headRoll" offset="7"/>
  <drive channel="arm.bend" side="left" offset="12"/>
  <drive channel="arm.swing" side="right" offset="6"/> <drive channel="arm.bend" side="right" offset="16"/>
</posture>
<posture name="tired" expression="tired" walk="trudge">
  <drive channel="lean" offset="9"/> <drive channel="headPitch" offset="5"/> <drive channel="headRoll" offset="14"/>
  <drive channel="shoulderDrop" offset="0.08"/> <drive channel="shoulderForward" offset="0.10"/>
  <drive channel="leg.swing" offset="6"/> <drive channel="leg.bend" offset="12"/> <drive channel="leg.out" offset="0"/>
  <drive channel="arm.swing" offset="16"/> <drive channel="arm.bend" offset="6"/> <drive channel="arm.out" offset="0" perGirth="6"/>
</posture>
<posture name="upset" expression="upset" walk="stomp">
  <drive channel="lean" offset="4"/> <drive channel="headPitch" offset="4"/> <drive channel="shoulderDrop" offset="-0.025"/>
  <drive channel="leg.out" offset="10"/>
  <drive channel="arm.swing" offset="-15"/> <drive channel="arm.bend" offset="70"/> <drive channel="arm.out" offset="40"/>
  <drive channel="arm.lowerOut" offset="0"/> <drive channel="arm.inward" offset="1.2"/>
</posture>
<posture name="hurt" expression="hurt" walk="limp">
  <drive channel="lean" offset="10"/> <drive channel="headPitch" offset="6"/> <drive channel="headRoll" offset="-15"/>
  <drive channel="shoulderDrop" offset="0.01"/> <drive channel="shoulderForward" offset="0.04"/>
  <drive channel="leg.swing" side="left" offset="14"/> <drive channel="leg.bend" side="left" offset="26"/> <drive channel="leg.out" side="left" offset="2"/>
  <drive channel="leg.swing" side="right" offset="6"/> <drive channel="leg.bend" side="right" offset="12"/> <drive channel="leg.out" side="right" offset="7"/>
  <drive channel="arm.swing" side="left" offset="26"/> <drive channel="arm.bend" side="left" offset="82"/> <drive channel="arm.out" side="left" offset="3"/> <drive channel="arm.inward" side="left" offset="1.25"/>
  <drive channel="arm.swing" side="right" offset="20"/> <drive channel="arm.bend" side="right" offset="88"/> <drive channel="arm.out" side="right" offset="4"/> <drive channel="arm.inward" side="right" offset="1.4"/>
  <drive channel="arm.lowerOut" offset="0"/>
</posture>
<posture name="joyful" expression="joyful" walk="bounce">
  <drive channel="lean" offset="-5"/> <drive channel="headPitch" offset="-8"/> <drive channel="headRoll" offset="-6"/>
  <drive channel="leg.out" offset="9"/>
  <drive channel="arm.swing" offset="168"/> <drive channel="arm.out" offset="62"/> <drive channel="arm.lowerOut" offset="70"/>
</posture>
```

Which posture a colonist holds is a table on the creature, read against what the sim already has (`ecs::Mood::band`, `ecs::LowMoodEpisode`, the action's `asleep`):

```xml
<postures>
  <when asleep="true" posture="none"/>          <!-- the sleep clip carries its own face -->
  <when episode="true" posture="upset"/>
  <when band="Collapsing" posture="hurt"/>
  <when feeling="delighted" withinGameMinutes="30" posture="joyful"/>
  <when band="Very low" posture="tired"/>
  <when band="Low" posture="tired"/>
  <when band="Content" posture="content"/>
</postures>
```

The first row that matches wins, and a row's conditions are all optional (`asleep`, `episode`, `band`, and `feeling` with its `withinGameMinutes`); `none` is no posture, and so is no matching row, which is what a creature with no mood gets. A row's posture must be one of the figure's, and a posture's expression one of the face's. A row that can never be reached is refused: the same conditions again, any row after one with no condition, or a narrower row after a wider one. A band that `mood.xml` does not have is refused when the mood config loads (`postureBandProblems`, in `loadWorkConfig`, where the figures and the bands are first both known), and the game does not start with one. A feeling the thoughts config does not have is refused the same way when the thought types load (`ecs::postureFeelingProblems`).

**A moment of joy** is a thought that delighted him. A row's `feeling` holds for `withinGameMinutes` after a thought that gave him that feeling lands (`ecs::feltLately`), and starts again when one he still holds is repeated. So `joyful` lasts 30 game minutes, about half a minute at 1x: standing, his arms go up; at work, on a seat, or carrying, only his face, head, and lean say so, and what he does is not interrupted. The rows before it win: asleep he has no posture, an episode is upset, and a colonist whose mood is collapsing stays hurt. Which feeling it is and for how long is that one line of `Human.xml`; what gives the feeling is the thoughts' own data (`assets/config/thoughts`). A thought that lands on waking is seen once he is up.

The sim decides the posture and the drawing only reads it. `ecs::PostureSystem` (priority 360, after the actions) settles it once a tick for every creature with a mood whose def is a figure (`ecs::settlePosture`, `libs/sim/ecs/figure/MoodPosture.cpp`) and keeps it in the creature's `ecs::Posture`: the name held, and a forced posture. So a colonist off screen has his posture, the dev views are right the tick a mood is set, and it is settled while the game is paused. `FigureDrawing` looks the name up in the figure, and draws none for a lying clip whatever the sim holds. A creature with no mood holds no posture.

**The band is held at its edge, by the sim.** Mood eases a few points an hour toward a target that needs and thoughts move, so a mood sitting on a band's edge crosses it back and forth. `MoodSystem` keeps `Mood::band` where it is until mood is 2 points (`mood.xml`'s `<Bands edgeHold>`, `MoodConfig::heldBandIndex`) past that band's edge, either way. A colonist whose stance went tired at 53 stands up again at 57, and one wobbling between 54 and 56 keeps whichever stance he had. The mood panel, the toasts, the dev views, and the posture all read that band and none works one out from the number, so they never disagree. An episode's start and end and falling asleep are events, not thresholds, and are followed at once.

**A posture can be forced** for testing (`Posture::forced`, set by `/api/dev/posture`): it is held whatever the table says until it is cleared. One the figure no longer has, after a reload that took it, is let go at the next tick.

The expression drawn is the clip's own when it has one (`sleep`), else the posture's, else `content`.

The approved look showed moods standing only. Over the other clips the stance was judged in the game in stage 6. Walking, each mood has its own walk (above). Working at a surface: the hands stay on the surface under every posture (the pinned lean of 5.3 is solved after the posture is laid), and the head and face carry the mood. Seated: the posture's lean replaces the sit's own, the hands stay on the thighs, and the feet stay on the ground. `tired` is a deeper slump than the approved numbers: at the default zoom the approved one could not be told from `content`, and it is the stance most colonists in trouble hold. It leans 9 degrees where it had 6, the shoulders drop and come forward twice as far, the arms hang forward of the body and close to it, and the feet are together, so from the front he is shorter and narrower with his hands before his thighs, from the side he stoops with an arm hanging forward, and from behind his shoulders are narrow and his head sunk. Head pitch for `tired` and `upset` is less than the approved numbers (5 and 4 degrees where both had 9): under this view a head pitched 9 degrees forward turns the mouth out of sight and puts the eyes at the head's lower edge, and the scowl and the lidded eyes are what the face reads by.

### 4.11 Carried items

What a colonist has in both arms is drawn against his chest, in the `carry` clip when he moves and `hold` when he does not.

**What counts**, from what the sim already holds (`FigureDrawing.cpp`, `readCarried`); no new sim data:

| He has | Drawn as | Today that is |
|---|---|---|
| a packaged thing he lifted (`Inventory::carryingPackagedEntity`) | the item itself, standing on the Packaging Crate (`assets/world/ui/PackagingCrate`), as it does on the ground, at his turn | a crafted Storage Box, Shelf, Workbench, Loom, Wooden Chair, or Straw Bed on its way to where it is placed |
| an armful: one two-hand good mirrored in both hands (`ecs::itemIsTwoHand`) | the pile it is on the ground: `pileLayout`'s one to five sprites for its count | Wood, a Carcass |
| anything else (one hand, the belt, the pack) | not drawn | Small Stone, Stick, Plant Fibre, Berry, Mushroom Stew, the Primitive Axe and other tools |

It is the thing's own drawing, and no generic box. Both turn with him. A pile is at its real size, lies flat, and its sprites are turned about its middle.

**Packaged furniture shows the item.** The item is what the player reads; the crate only says it is packed, portable, and not installed. The Packaging Crate is a pallet: a plank deck 0.96 m wide and 0.66 m deep, flat on the ground, with a post 5 cm square and 0.2 m high at each corner. It has no lid and no sides, so nothing of it is across the item or tall enough to hide it. The item stands on the middle of the deck between the posts, drawn from its own parts def and not from a picture of it: at its placed size when it fits the room between the posts (0.844 by 0.544 m) and under 0.9 m high, and else at the largest uniform scale at which its footprint and its height all fit (`worldview::crateFitPermille`, in thousandths, rounded down, never over 1000). As shipped the Storage Box and the Wooden Chair are at their own size, the Shelf at 0.6, the Workbench and the Loom at 0.468, and the Straw Bed at 0.422. The smaller item is a parts template of its own (`AssetRegistry::scaledPartsTemplate`): the def's parts as written, every length scaled, resolved again with its drawings mapped onto the smaller faces, so its views are built as any item's and its outlines are the width every item's are; a strip record cannot be scaled as it is drawn, and a scaled view's lines would thin. Crate and item are each drawn by the depth strips of their layouts at one turn (`AssetRegistry::stripLayout`), with the shared lines and face tones, and `worldview::cratedRecords` (`PackagedLayout.h`) merges the two layouts' strips in ascending key: the deck, which is flat and so first, then what is further north before what is further south, so the far posts, the item, and the near posts. That one function writes the records for the crate on the ground, in a colonist's arms, and before a seated one; `cratedUnder` is the one hit test and `cratedItem` the one lookup of how a def stands on the crate, shared by the renderer, the carrier's drawing, and selection. On the ground it stands at turn 0, the sim keeping no turn for a packaged thing; in his arms it is at his mesh's own turn, so it has his turn steps at that detail level and no finer.

The figure's mesh is told only the thing's **box** (`assets::FigureCarried`: half width, half depth, half height): a crated item's is the crate's ground and the taller of the posts and the item as it stands on the deck, a pile's is its sprites' extent, 0.3 of its sprite's lesser side thick.

**Where it goes** (`FigureMesh.cpp`):

- Its centre is ahead of the hips by the chest's forward shift and half-depth at torso fraction 0.62, plus the stand-off of what is worn there, plus 0.85 of its half depth out from the chest, so its near face is against him and it is before him whichever way he faces.
- Its height is the mean of the four elbow and wrist heights, plus the elbow radius, plus 0.02, plus its half height.
- The point is projected to the view and returned with the mesh (`FigureMesh::carry`), with where in the mesh's draw order the thing falls.

**How it is drawn.** The thing is not in the figure's mesh. It takes part in the part order (5.8) as a part with proxies and no triangles, which cuts the mesh into two runs: what is under it and what is over it. The figure's records are then the under run, the thing's records, and the over run (`EntitySprite::kUnderCarried`, `kOverCarried`), all at the figure's depth key, which the stream's stable sort keeps in that order. A crated item's records are `cratedRecords`' in their own back to front order, standing on the ground under where the mesh puts its middle; a pile's are its sprites. So a mesh is built for a box and never for a kind of thing: two crated items as tall share one, and a log pile and a carcass differ only by their sizes (5.14). The layouts are asked of the registry each frame and read in that frame only, with the registry's generation read first, as `pushItemStrips` does: the registry lets go of a layout no frame asked for without a change of generation, so none is kept by pointer. What is looked up once and kept is the thing's box with how its item stands on the crate, or its pile's pieces, by the item's template or the pile's def and number of sprites (`carriedLooks`), dropped with the looks when the registry's generation changes; a figure asks only when what his hands hold changes, and only in view.

Seen in the game: from the front the item stands before his chest on the deck, his head and shoulders over it, the near posts in front of it; at a three-quarter turn deck and item are turned as he is and the item shows two of its sides; from the side it is before him; from behind he is drawn over it and it shows past him. The hands are under the deck and are not seen; at a side view an arm shows across a pile.

**Asleep he has put it down.** As a colonist's sleep starts, in a bed or where he drops from exhaustion, he sets what fills both arms down in the world (`ActionSystem::setDownForSleep`): a packaged thing as the packaged thing it is, by the rule every set-down follows (`PlacementSystem::crateSetDownSpot`), and an armful into storage within reach or onto the ground as a pile. Both keep off walls, furniture, and what already lies there, stay on his side of any built wall, and are clear of every sleeper where he is drawn, on open ground, on a Sleeping Spot, or in a bed: a rectangle 0.7 m wide and as long as he is tall (`PlacementSystem::groundSurvey`). What is kept clear is the rectangle a thing is drawn in. With no free floor left in a small room the thing lies on top of something in it, a sleeper last, before any of it crosses a wall. So nothing is drawn beside him that is not there. The placement he was on is offered again, to him or to anyone, and an armful's delivery ends, the pile being a source like any other. What one hand holds, the belt, and the pack stay on him.

**Out of his arms.** What a colonist has is never left undrawn. Seated with full arms it stands on the ground before his feet, 0.4 m and its own half extent ahead of him. It keeps the turn he held it at, or his own heading when he came into view already seated, and its records are keyed where it stands as a thing of its own (a crate's and its item's strips by their own keys, a pile's sprites each where it lies), not at his key. The things set down in a frame are written in the order of their carriers' ids. The same is done before the feet of a figure whose def has no `carry` and `hold` (logged once a def), and of one whose mesh for the thing could not be built. The loader holds a figure def to `carry` and `hold` together, both with `hands="holding"`.

**Picking up and putting down.** The carried entity's own record stops the tick `Packaged::beingCarried` is set (`DynamicEntityRenderSystem.cpp`), which is the tick `carryingPackagedEntity` is, and a pile leaves the ground the tick it enters the hands, so each frame draws the thing once. A figure whose mesh is cut for another box than he now has (or for none) has the right one built that frame, past the frame's budget, as a figure with no mesh does; a thing is in his arms only in a mesh cut for its own box, and never drawn through one cut for another. When he turns, his mesh at the new turn is held from the frame after it is built, and the crate and its item turn with it then.

### 4.12 Furniture pins

`<usePose>` on a parts item stays the element that says how a creature uses the item. It changes from a sprite placement to pins, and reads heights from the item's own parts so no number is written twice.

```xml
<!-- Straw Bed: he lies on the mattress with his head 0.18 m in from its head end, under its blanket. -->
<usePose motion="sleep" x="-0.72" y="0" facing="-90" on="mattress">
  <cover script="@shared/blanket.lua" color="#6B7A56" hemColor="#8A9670" hemWidth="0.05" hemLod="24" upTo="0.62" hang="0.14"/>
</usePose>

<!-- Sleeping Spot: on the ground. -->
<usePose motion="sleep" x="-0.6" y="0" facing="-90"/>

<!-- Wooden Chair: he sits on the seat, facing the chair's front. -->
<usePose motion="sit" x="0" y="0.06" facing="0" on="seat"/>

<!-- Workbench: he faces the bench from its use area at the middle of its front, his hands on the worktop. -->
<usePose motion="workAtSurface" facing="180" hands="worktop"/>

<!-- Loom: he faces the loom from the middle of its front, his hands on the woven cloth. -->
<usePose motion="workAtSurface" facing="180" hands="cloth"/>
```

| Attribute | Meaning |
|---|---|
| `motion` | The clip, as today |
| `x`, `y` | A point in the item's frame. For a `lying` clip it is where the head's centre lies; for a `seated` clip where the hips are; otherwise where the figure stands. Left out, the figure stays where it walked to |
| `facing` | Degrees added to the item's turn to get the figure's turn. 0 faces the way the item's front faces, so a figure standing at an item's front and looking at it has `facing="180"`. A lying figure's head points away from where it faces, so a bed whose head end is `-x` has `facing="-90"`. Left out, the figure turns toward the item's position from where it stands. Replaces `turns`, which is now a load error |
| `on` | A part of this item. The figure rests on that part's top: a seated root sits at `top + thighTop + 0.03`, a lying root at `top + backDepth + 0.012`. Left out, the ground |
| `hands` | A part of this item. Each hand's target is on that part's top, 0.03 m above it, 0.15 m either side of the figure's middle, and as far ahead as 0.46 m or the part's far edge less 0.05 m, whichever is nearer |

`<cover>`, a child of `<usePose>`, is the cloth of the part the figure lies on, drawn spread over him while he lies there (5.16). A bed that writes none covers nobody; the Sleeping Spot writes none.

| Attribute | Meaning |
|---|---|
| `script` | The Lua script that spreads the cloth: a path beside the item's XML, or `@shared/` for the shared scripts folder, as a generator's `scriptPath` is |
| any other | Handed to the script as written. What each means is the script's to say, and the script refuses one it does not read |

The shipped script is `assets/shared/scripts/blanket.lua`, and the attributes it reads are its own: `color`, `hemColor`, `hemWidth`, `hemLod`, `upTo` (how far up his spine, hips 0 to the base of the neck 1), `hang`, and `foldLod`. The loader reads none of them.

It takes its extent from the part `on` names: the hull of that part's footprint. So `<cover>` needs `on`, `x` and `y`, and `facing`, and one without them is a load error, as is one with no `script` or with a child, and a `<usePose>` that holds two. A script that is not on disk is an error against the item, and the item then has no cover. The loader hands it on as `assets::UseCover`: the script's path, the prelude folder, the attributes, and the outline already in the sleeper's own frame (measured from his head, his feet along +y, before his turn). After every def has loaded, each cover's script is run once over every figure that has the pose's clip as a lying one (`AssetRegistry::checkCovers`), and a failure is an error against the item with the script's own message, so the asset manager shows it on the bed.

Validation: `on` and `hands` name a part the item places exactly once, and an attribute `<usePose>` does not read is a load error. That a `seated` or `lying` clip has `x` and `y` is not checked: an item's def does not know which figure will use it, so it cannot read the clip.

A standing pose with no `x` and `y` is placed by the item's use area: the sim walks him to the point of the area's standing ground nearest where he came from (`standPointIn`), and the standing ground is the area less 0.3 m, the largest colonist's radius, all round. The Workbench's use area is 0.7 m square at the middle of its front (x -0.35 to 0.35, y 0.37 to 1.07), so he stands within 0.05 m of (0, 0.72) from wherever he walks up and at every turn of the bench, and no draw-time move is needed; its clearance stays the whole strip. `x` and `y` on a standing pose would draw him away from where the sim has him.

The item is the one installed at the target's position (`PlacedItemIndex::installedAt`), and its own def gives the use pose. The chain target's def is not used: a craft's target is its station as an entity, named for what the goal makes.

`ecs::CreaturePose` changes to carry this (stage 1):

```cpp
struct CreaturePose {
    std::string_view motion;
    std::optional<world::WorldPoint> point;       // the pin point on the ground
    std::optional<float> turnRadians;             // drawn at this turn, not its heading
    struct RestsOn { uint32_t defNameId; world::WorldPoint position; float turnRadians; float topMeters; const assets::UseCover* cover; };
    std::optional<RestsOn> restsOn;               // the item, the top of the part it rests on, and that part's cover
    std::optional<float> handSurfaceMeters;       // the top of the part the hands rest on
    float handForwardMeters;                      // how far ahead of him the hands go on it
};
```

`facing` (a `CardinalDirection`) and `rotation` are removed. A creature working at a target with no `usePose` gets `turnRadians` toward the target, so he faces what he works on (before, he kept the facing he walked in with). `handForwardMeters` is one number where this section first had a `handReach` vector: the hands go straight ahead of him, 0.46 m or to the part's far edge along his facing less 0.05 m, whichever is nearer. `ecs::turnToward(direction)` is the turn whose front is a ground direction.

### 4.13 Per-colonist data

A new `ecs::Body` component in `libs/sim/ecs/components/Body.h`, beside `Attributes` and `Traits`:

```cpp
struct Body {
    float height, legs, shoulders, hips, girth, muscle, chest, head;   // 4.3
    uint8_t skin;            // index into the figure's skin palette
    uint8_t hairColor;       // index into its hair palette
    std::string hairStyle;   // a style's name in its hair file
    Beard beard;
};
struct WornLooks {   // ecs/figure/WornLooks.h: how what he has on looks, a value and not a component
    struct Garment { std::string defName; std::string material; };   // the garment def, and the item it is made of
    std::vector<Garment> garments;   // innermost first, no two clashing
};
```

The garments themselves are unique items in his `ecs::Inventory::worn` ([Worn](../physical-stack-inventory.md#worn)); `ecs::wornLooks` reads a `WornLooks` from them.

- **Rolled** in `GameScene::spawnColonist` from the existing `colonistRng`, after the attribute and trait rolls so those do not change, with `ecs/RandomDraw.h` (`drawUnit`, `drawIndex`), since `std` distributions differ between standard libraries. Same seed, same person, on every platform. The roll is `ecs::rollBody` in `libs/sim/ecs/figure/BodyRoll.h`, in sim and not beside the figure code in assets: it draws with sim's `RandomDraw.h` and makes a sim component, and assets links neither. `ecs::bodyParameters` there turns a `Body` into the `assets::BodyParameters` a figure is built from. `ecs::rollWorn` (`ecs/figure/WornRoll.h`) rolls `WornLooks` from the figure's `<wardrobe>` (4.8) straight after the body, so no earlier roll moves: one draw for the outfit, then one for each `<materials>` in the order they are written, whether or not the outfit has its garment, so what is rolled after does not depend on what came up. `ecs::wornOutfit` is an outfit as its def writes it, which `/api/dev/wear` puts on. `ecs::dressIn` makes the garments of a `WornLooks` and puts them on him, after every arrival is spawned, since each takes an entity id and an id is what the next colonist is rolled from. A `WornLooks` garment is its def name and its material's, and `assets::garmentColors` works its colours out from the two; this section first had a def name id and four fixed colours.
- **Ranges** come from the figure's `body.xml`, as attribute ranges come from `attributes.xml`.
- **The seed** today is the entity id, so the third colonist of a landing is always the same person. One who comes later isn't: garments and everything else made since have taken ids too. That is fine until party select shows people (open question 5); then the body is rolled when the party member is made and carried in `PartyMember` beside the name.
- **A save** will hold `Body` as plain values, and what he wears as items. Nothing derived (lengths, sections, meshes) is saved.
- `ecs::Appearance` keeps `defName "Human"`, scale, tint. `scale` stays 1 for a figure; height is the body's.

## 5. The runtime

### 5.1 From the sim to a figure key

Each frame, per figure, `DynamicEntityRenderSystem` gathers:

- **Clip and phase.** Above 0.05 m/s `walk`, or the walk of his posture (4.10), else the pose's `motion`, else `stand`; with both arms full and the clip neither lying nor seated, `carry` above that speed and `hold` under it (4.11). Phase advances by time over `period`, or by distance over `stride * (thigh + shin)`, at the player's speed.
- **Turn.** `pose.turnRadians` when the pose gives one, else `ecs::Rotation` less a quarter turn (a heading down the screen is turn 0). The drawn turn is eased toward it at no more than 540 degrees a second, the short way round, so neither a change of path nor turning to a bush snaps. It is taken at once when the figure is first drawn and when he lies down or gets up, which are not turns on the spot. The eased turn is kept in `ecs::AnimationState` beside the phase (`ecs::easedTurn`).
- **Posture and expression** from 4.10.
- **Pins** from `CreaturePose`.
- **Body and outfit** from `ecs::Body` and `ecs::Inventory::worn`, read again only when the garments' ids change.
- **Detail level** from the camera's density.

These make the figure key (`worldview::FigureKey`, `FigureKey.h`, which also has the one way from a key and a look to a mesh, `buildFigureMesh`: the game, the asset manager's preview, and the Equipped tab all build by it): (figure, person, clip, posture, phase step, turn step, pins, level, viewpoint (3), and the box of what he carries in millimetres with whether it turns), and for a figure lying on an item the item's cover, the seed of this time he lay down (5.16), and his turn as it is, not a step of one: the mattress under him is drawn at exactly the bed's turn, and a cover turned to the nearest step would lie askew on it by up to 0.13 m at its foot. The person in the key is a number `FigureDrawing` gives each distinct pair of `ecs::Body` and `ecs::WornLooks` it draws (0 is the def's base body in its first outfit, which an entity with neither a `Body` nor an `Inventory` is), so two people, or one person in two outfits, never share a mesh, and two colonists of one body in one outfit and its colours do. An entity with a `Body` and no `Inventory` wears the def's first outfit; one with an `Inventory` wears what is in it, and nothing if that is nothing. A mesh is built only for a key no figure has stood at (5.14).

The steps are as coarse as the level's density lets them be, so a far level has few meshes to build and keep: phase in `clamp(bit_ceil(density * 2 / 3), 8, 32)` steps a cycle and turn in `clamp(bit_ceil(density * 4 / 3), 16, 64)` steps a turn (`figurePhaseSteps`, `figureTurnSteps`). That is 8 and 16 at 4 and 8 px/m, 16 and 32 at 24, and 32 and 64 at 48 and at 96, where this section first had 64 and 256 at every level and stage 1 had 64 and 128 at 96. The walk's cycle is 0.73 s, 44 frames at 60 a second, so of 64 phase steps a third were poses no frame showed; and 64 turn steps leave a walker's facing under three degrees off his heading. A foot's swing moves about two pixels a step at the level's own density and a shoulder's arc under one; the eased turn moves nine degrees a frame at 60 frames a second, so a finer turn step is never seen in a turn. At 24 px/m the whole walk is 512 meshes. A clip that holds one pose (every drive's `amp` is 0: `stand`) has one phase step.

A figure asleep on the ground with no item under him has no pin point: he lies with his hips where he stood, so the mesh, which a lying clip builds about the head, is placed the spine's and neck's length behind them.

### 5.2 Pose evaluation

Honest joints, in the figure frame before turning, from the channel values. With `U = (0, sin lean, cos lean)` (the spine's up), `F = (0, cos lean, -sin lean)` (its front), `X = (1, 0, 0)`:

- `sway` turns the trunk's `U` and `X` about `F`: `U cos sway + X sin sway` and `X cos sway - U sin sway`. `neck`, the shoulders, the arms, and the head below use the turned pair, the legs the plain one.
- `swing(a, out, side) = normalise(-U cos a + F sin a + X * side * sin out)`, `side` +1 left, -1 right.
- `hips = 0`. `neck = U * spine`.
- **Leg**: `hip = X * side * hipOffset + U * -0.02`. `knee = hip + swing(leg.swing, leg.out) * thigh`. `ankle = knee + swing(leg.swing - leg.bend, 0.4 * leg.out) * shin`. With `a = leg.swing - leg.bend`, `toe = ankle + (U sin a + F cos a) * foot + shinDirection * 0.02`.
- **Arm**: `shoulder = neck + U * (-0.055 - shoulderDrop) + X * side * shoulderOffset + F * shoulderForward`. `elbow = shoulder + swing(arm.swing, arm.out) * upperArm`. The forearm's direction is `swing(arm.swing + arm.bend, arm.lowerOut or 0.3 * arm.out)`, then plus `X * -side * arm.inward`, normalised. `wrist = elbow + fore * forearm`, `hand = wrist + fore * hand`.
- **Head**: front and side turned by `headYaw` about `U`; then pitched by `headPitch - tip * strength` (5.6); then rolled by `headRoll`. `head = neck + headUp * neckLength`.
- **Root**: every joint is pitched by `rootPitch` about `X` (`(x, y cos p - z sin p, y sin p + z cos p)`), turned by the figure's turn, and moved to `(rootForward turned, rootHeight)`. With `rootHeight` unset it is `footClearance` minus the lowest pitched ankle or toe height, so the lower foot stands on the ground.

### 5.3 Pins and the reach rule

**Pins** set true positions before the reach rule:

- **Seated** (`seated="true"`): `rootHeight = top + thighTop + 0.03`, with `top` the top of what he rests on (0 with nothing). Each leg is then solved so its foot stands flat on the ground under its knee (`seatedLeg`), whatever the body and whatever the clip's `leg.swing`: with `hip` the hip joint's height, `thigh` and `shin` the bones' lengths down the swing's plane (a bone held out to the side is that much shorter there), and `flatKnee = footClearance + shin + sole` the height of a knee over a foot standing flat, the thigh's angle from straight down is `acos((hip - flatKnee) / thigh)` and the shin hangs straight down. A short body's thighs slope down to his knees, and a long-legged body's knees stand higher than his hips, as on any low seat. The foot does not slide forward and the shin is not tucked back: ground distance toward the viewer is drawn at full length, so a shin reaching forward made a sitter who faces the viewer read as a man standing with long legs, and the seat's legs and rails are where a tucked shin would go. The clip gives the spread (`leg.out`, 3 degrees: knees about as far apart as the hips) and lays the hands on the thighs (`arm.inward` brings the forearms in over them), so a sitter seen from behind has no hand out past his shoulders.
- **Lying** (`lying="true"`): `rootHeight = top + backDepth + 0.012` (top 0 on the ground). The figure is placed so the head's centre lies over the pose's point: the hips are `spine + neckLength` from it, on the side the figure faces.
- **Hands on a surface** (`hands="pinned"` and a hand surface): each arm is a two-bone reach in the spine's plane from the shoulder to the hand target `(side * 0.15, forward, surface + 0.03 - rootHeight)`, with bone lengths `upperArm` and `forearm + 0.6 * hand`, the reach clamped to 0.999 of their sum. With `d` the target from the shoulder, `forward = d . F`, `down = -d . U`, `reach = min(hypot(forward, down), 0.999 (l1 + l2))`, `toward = atan2(forward, down)`, `alpha = acos((l1^2 + reach^2 - l2^2) / (2 l1 reach))`, `beta = acos((l2^2 + reach^2 - l1^2) / (2 l2 reach))`: `arm.swing = toward - alpha`, `arm.bend = alpha + beta`, `arm.out = -5`.
- **The lean to a surface.** A worktop does not rise with the body and an arm grows with it by less than a shoulder does, so with the clip's lean alone most bodies' shoulders are further from the hand target than their arms are long: the reach is clamped, the arm is straight along the line from the shoulder to the target, and the hand stops short of it on that line, which is over the top and not on it. So a figure whose arms would be clamped leans from the hips until they are not (`pinnedLean`, `FigurePose.cpp`): the least lean past the clip's at which the shoulder, on its arc about the hips, is within 0.999 of the arm's length of the target, found by halving, and 45 degrees at most. The legs stay where the clip stood them: each leg's swing is given what the lean gained, since a limb swings against the spine. A body that reaches at the clip's lean keeps it. At the Workbench's 0.85 m top with the hands 0.46 m ahead, the bodies of the ranges lean between 10 and 36 degrees where the clip has 5, the tallest the most, and every one's hands are on the top.
- **Hands holding** (`hands="holding"`): no solve; the clip's arm angles stand, and the item is placed on the arms (4.11).

**The reach rule** makes the figure read at the game's steep view angle, and is not used from the front (5.17). Each free joint keeps its height and sits `reach` (0.8) as far from its parent along the ground as its true position:

```
drawn[child] = drawn[parent] + ((true[child] - true[parent]).xy * share, (true[child] - true[parent]).z)
```

walked from the hips outward. `share` is 0.8, with these exceptions, which stay true (share 1):

| Joint | When |
|---|---|
| hip from hips, shoulder from neck, toe from ankle | always |
| elbow, wrist, hand | hands pinned or holding; the wrist and hand are then put back at their true positions outright |
| every joint | a lying figure |

The root never moves, so a seated figure stays on its seat. No heights change. Bones drawn shorter than their true length is the point of the rule; the mesh is lofted between the drawn joints.

### 5.4 Lofting

A part runs from joint `a` to joint `b` (drawn positions). Its axes: `d` along the bone; `u` across, the figure's left made square to `d` (or the figure's front, if the bone lies within about 12 degrees of left); `w = u x d` for limbs and `d x u` for the torso and neck, so `w` is the part's front.

- **Stations.** Every key and the midpoint between neighbouring keys. A visible stretch from `from` to `to` (5.5) uses `from`, `to`, and the stations more than 0.02 inside them.
- **A section** at `t` is the keys interpolated by a Catmull-Rom spline (end tangents one-sided) in `width`, `depth`, and the two shifts, plus the layer's stand-off, floored at 0.004 m.
- **A ring** is 16 points round the section: `centre + u * width * se(sin th) + w * depth * se(cos th)`, with `se(v) = sign(v) |v|^(2 / exponent)`. The exponent is 2 for limbs (an ellipse), 2.35 for the torso (a little squarer), and a pack's `squareness` (the Backpack's 3.6).
- **Round ends.** A part with a round start or end adds two rings beyond it, at 36 and 68 degrees of a hemisphere: shrunk by `cos` and pushed out along `d` by `sin` times the mean of the end section's width and depth.
- **Segments.** Each pair of neighbouring rings, projected, gives one convex polygon: the hull of their 32 points. The part's outline is the union of its segments' hulls, drawn in order along the view ray (reversed when `d . (0, heightRatio, 1) < 0`), so nearer segments cover farther ones.
- **A surface point** for decals at (`t`, bearing): on the section at `t`, lifted 0.002 m; seen when its normal `u sin(b) / width + w cos(b) / depth`, normalised, has more than 0.03 along the view ray.

### 5.5 Garment layers

Per bone, each piece becomes a layer on that bone's part.

- **Stand-off stacking.** A layer's stand-off is raised so it clears whatever earlier layers overlap it along the bone: `bump = max(0, under + 0.005 - min(standOff))`, with `under` the largest stand-off already on the overlap. This is what makes any garments fit over each other on any body.
- **Layer rank.** `10 * (place in what is worn, innermost first (4.8), + 1) + over`.
- **Visible stretches.** Along one bone only the outermost layer shows. Cut the bone at every layer's `from` and `to`; in each stretch the highest rank wins; merge neighbouring stretches of one layer. Each stretch is lofted on its own (5.4). The bare body is the layer of rank 0 in the skin colour.
- **A hang** is its own part from 0.02 m above the hips to the midpoint of the two legs at the hem. Three keys: the torso's hip section plus the stand-off (forward shift halved); a ring at the middle that holds both legs at that level; a ring at the hem that holds both legs there, times `flare` (the middle ring by `lerp(1, flare, 0.6)`). The middle ring is at the knees when the hem passes them, else half-way to the hem. "Holds both legs" means half the legs' spread along each axis plus the leg's radius there (with what it wears) plus the stand-off, centred on the legs' midpoint, and then grown, both axes alike, until neither leg's disc is outside the ring's curve: the ring is the trunk's superellipse, whose corners are inside the box those half-sizes make, so at a long stride a knee was outside it without the growth. Its stand-off is at least 0.004 m over whatever the torso wears at the hips. The top ring also holds both thighs where they leave the hips, which a seated figure's stand before his trunk. On a seated figure a hang whose hem is past 1 lies over the lap and falls from the knees: it ends at a ring standing before the knees, as wide as the ring that holds them and from their tops down to `(hem - 1)` thigh lengths under them, whatever the shins do. It covers the thighs (and the shins when the hem is past 1): they leave the part order and are drawn just before it. Where the cloth of a cover hides every limb part it covers, the hang is not drawn either. The rim between the coat's trunk and its skirt is hidden by a masked seam at the hips (5.7).
- **A cap** is an ellipsoid drawn after its bone's part, as wide at least as the bone is at the joint with what it wears, plus 0.012 m. **A pack** is a part of its own on the torso's bone: three keys of its half-width and half-depth, centred behind the back at the torso's forward shift less its half-depth, less what is worn under it, less the pack's half-depth, plus 0.012 m, so it sits against whatever he wears. In the part order it is of the trunk, as the hang is: an arm is in front of the back and what is on it, or behind both. **A shell** draws only its decals, after the part, standing off whatever the bone wears along its stretch by its own stand-off. A lying figure wears no garment that has a pack (5.16).

### 5.6 The head and face as functions of turn

The game's steep view shows crowns and hides faces. Two cheats bring the face back while the figure faces the viewer, and both ease to nothing as it turns away or lies down.

- `facing` is the world `y` of the head's front after the turn (1 toward the viewer, -1 away). `upright` is the body up's world `z`, clamped 0 to 1.
- `strength = smoothstep(-0.3, 0.5, facing) * upright`. `away = (1 - smoothstep(-0.7, 0.1, facing)) * upright`.
- **Tip**: the head pitches back by `6 * strength` degrees.
- **Lift**: a face point at (bearing `b`, elevation `e`) is painted at its direction turned up about the head's side axis by `28 * strength * (1 - smoothstep(40, 105, |b|))` degrees. Features near the front slide up the head; the sides and back do not move.
- **Fringe**: any edge that crosses the forehead (a hair style's, or a helmet's) is raised clear of the brows while he faces the viewer and lowered from behind. With `front = 1 - smoothstep(35, 80, |b|)`: `low' = lerp(lerp(low, max(low, 52), strength * front), min(low, 26), away * front)`. A bald edge (90) is left alone.
- **Head size** is the body's (`headSize` 1.25), and the eyes and brows are 1.3 times (`featureScale`).

Drawing a head:

1. A beard's lumps, and the lumps (ears, nose, hair masses) whose direction faces away from the viewer, behind the head.
2. The head ellipsoid's outline, filled in the skin colour. An ellipsoid's outline under this projection is an ellipse: 30 points round the great ellipse normal to the seen normal, `normalise(viewRay . axis_i / radius_i)`.
3. Paint, in order: blush, beard, eyes, brows, mouth, the forehead shadow, the hair or helmet cover, its edge line, hair marks, shine. A filled shape's points that face away are slid to the seen edge, so paint never leaves the outline; a shape wholly facing away is dropped; a line is cut into its seen runs.
4. A shade crescent: the outline less the outline shifted up and left by 0.17 of its smaller dimension (0.75 and 0.6 of that in `x` and `y`), `#1A0F08` at 0.2.
5. The rim.
6. Lumps facing the viewer, in front, so nothing pops as the head turns. An ear is whole at every turn: its outline is of what stands out of the head, cut flat where the two surfaces meet (`assets::outlineOutside`), and at the turn where it changes sides the cut lies on the head's edge, under both rims, so behind and in front look the same. Any other lump fades in as the dot of its direction with the seen normal goes from 0 to 0.2.

The cover is columns every 6 degrees of bearing from the lower edge to the crown in three rows at the top level (the figure's `coverColumns` and `coverRows`, 5.13), each a quad on the surface, cut where the head turns away so the cover ends on the head's seen edge (a quad dropped whole left scalp showing at the crown). The forehead shadow is a line 4 degrees below the edge from bearing -84 to 90, skin x 0.8, 0.02 m wide. The edge line is hair x 0.6, 0.007 m. Marks are lines in hair x 0.6, 0.006 m: `side` from the edge at bearing 30 to (140, 62) and from -45 and -10 toward (-120, 50); `radial` from the edge every 30 degrees toward (180, 70), from 0.12 to 0.62 of the way; `centre` from the edge at 0 over the crown and on to (180, 5), with two from -60 and 60; `whorl` a spiral of 0.05 to 0.25 about (180, 66) with three strands from -28, 4, and 30, each from 0.12 to 0.4 of the way to it. Shine is an ellipse of half-angles 0.2 by 0.08 about the direction of a light at `(-0.3, -0.22, 0.93)`, hair x 1.28 at 0.75.

### 5.7 Tone and rims

- **Rim.** Every shape has a dark rim outside it, and it is the outline a placed part and a wall have: the view config's `partOutline` ([Rotatable placed items, section 6.5](./rotatable-placed-items.md#65-top-and-outline)), read from the `ViewConfig` the mesh is built with. Its colour is `partOutline color` (`#33241A`), the **rim colour** wherever this document names one, and it reaches `ViewConfig::outlineHalfWidthMeters()` (0.015 m) past the shape, or a pixel where that is less (Minimum widths, below): the half of an item's or a wall's stroke that lies outside what it outlines. Those strokes are centred on their edge and the other half lies over the part; a figure's parts are too thin to give that up (a wrist is 0.05 m across), so its rim is the outer half alone. A figure has no rim colour or width of its own. Engine form: each segment hull is drawn first as the hull grown outward by the rim width in the rim colour, then its fills over it. A grown corner is mitred, and one that turns more than 60 degrees is rounded with three points, so a toe or a fingertip does not grow a spike.
- **Two tones.** A lofted segment is filled in its colour times `shade` (0.76), then a lit copy in the full colour over it. The lit copy of a ring is the ring shrunk to 0.8 about its screen bounding box's centre and shifted up and left by 0.17 and 0.16 of the box's half-width and half-height; a lit segment is the hull of two neighbouring lit rings.
- **Lumps and caps** (ellipsoids): the outline in the shade tone, then the same outline shifted up and left by 0.14 of its smaller dimension (0.8 of that in `y`) in the full colour, kept inside the outline. Engine form: the shifted outline clipped to the outline; both are convex, so it is one convex clip.
- **Seams.** Where two parts of one colour meet at a joint, the rim between them is hidden: after this part's rim is drawn, the neighbour's fills near the joint are drawn again over it, then this part's own fills. At knees, elbows, wrists, and ankles the neighbour's segments within 1.6 x radius of the joint are redrawn (radii: knee `knee + 0.03`, ankle 0.07, elbow `elbow + 0.04`, wrist 0.05). At shoulders and hips the redraw is held inside a disc round the joint (`2.1 * armTop + 0.03`, `1.7 * thighTop + 0.03`) and inside this part's own outline, so it can only replace this part's rim. Engine form: the neighbour's convex segments clipped to a 16-sided disc and to each of this part's segment hulls that touches the disc. A seam is skipped when the neighbour is not yet drawn, when the colours differ at the joint, or when something that covers the neighbour is already down.
- **End caps** (a pack's top, a log's ends): the end ring as a polygon in the cap colour, rimmed 0.007 m, drawn when that end faces the viewer (`axis . viewRay * sign > 0.02`).
- **Face tone by bearing** (`assets::faceTone`) is for flat upright faces and is not used on a figure's round parts. It is used for the flat sides of anything box-like a figure carries (5.8, 4.11).
- **Minimum widths.** A figure has no least width of its own: a rim, and every other line (a decal, a hair or face line, a lump's rim), takes its drawn width from `ViewConfig::lineWidthMeters`, the rule a placed part's outline and a wall's strokes take theirs from ([Rotatable placed items, section 6.5](./rotatable-placed-items.md#65-top-and-outline)). At a level of `partOutline heldFromPixelsPerMeter` (24) or more it is never thinner than `partOutline minimumPixels` (1) at the level's density, so the rim that reaches 0.015 m by its key reaches a pixel at the 24 and 48 levels (0.0417 m and 0.0208 m) and its 0.015 m, 1.44 px, at the 96 level. Under the 24 level a line would be as wide as written, and the shipped human draws none there: which parts have a rim at a level is their `rimLod` (5.13), and every `rimLod` and line tag of his is 24 or more.
- **Engine forms, as built.** A fill is a fan of triangles from the polygon's first point (`appendConvexFill`, shared with item views in `ConvexFill.h`), or from its centre for the few shapes that are not convex. A lump's and the head's rim is a stroke centred on the outline, 1.5 times the rim's reach wide, not a grown copy underneath, so a lump fading in does not darken the head under it. The head's shade crescent is the outline less its shifted copy, cut into convex pieces. Face and hair lines are placed on the head's surface and are not clipped to its outline; a line that runs past the edge of the head as it turns shows over the rim by up to its own width.

### 5.8 Part order

Parts are drawn back to front in an order found per build. Each part has **proxies**: a few spheres that stand for it.

| Part | Proxies |
|---|---|
| a limb part | three: at each end and the middle, radii the mean of the first key's width and depth, the mean of the last key's, and their average |
| torso | six: three at 0.66 of the spine, across at -0.5, 0, 0.5 of the shoulder offset, radius `0.12 + 0.03 g`; one at 0.3 of the spine, forward `0.03 g`, radius `0.13 + 0.05 g`; two at the hips, across at -0.4 and 0.4 of the hip half-width, radius 0.12 |
| head | one at its centre, radius 0.13 x head scale |
| hang | three along it, radii 0.8 of its first and last key widths and their average |
| pack | six: both edges at its start, middle, and end, radius its half-depth |
| a carried thing | five across it, along its width as he holds it, radius its half depth |

**Is `a` nearer than `b`?** In order:

1. If one names the other in an explicit rule (below), that decides.
2. Each part's screen box is the box of its proxies, each grown to `1.1 r + 0.02`. If the boxes do not overlap, the pair is unordered.
3. Find the pair of proxies, one from each, that come closest on screen, measured as `distance / (ra + rb)`. Over 1.2, unordered.
4. The one of that pair further along the view ray is nearer, when their depths differ by more than 0.015 m.
5. Otherwise the parts' keys decide: the mean depth of their proxies along the view ray, when they differ by more than 0.01. Otherwise unordered.

**The trunk settles a pair.** When the neck (`OrderPart::spine`) or a part of the trunk (the torso, a thigh, a hang, a pack, a fall) is over one part and under another, the second is over the first whatever steps 2 to 5 said of the two, unless an explicit rule names them, or one is a part of an arm and the other of the trunk, whose side the whole arm took. Each pair is judged by its own closest spheres, so beside the hips of a man walking half turned the torso could be over one thigh and under the other while the thighs' own spheres said the reverse, and beside a seated man leaning forward the forearm on his thigh was over the thigh and under its shin. It changes only orders that were loops.

**Whole arm against the trunk.** The trunk is the torso, a hang, and the two thighs. Each arm (upper arm, forearm, hand) takes one side of the trunk as a whole: the test above is run once between the torso and all three arm parts' proxies together, and its answer orders every part of that arm against every trunk part. Judged part by part, a hand in front of the hip and a forearm behind the ribs chase each other round the torso.

**Covered parts.** Thighs (and shins) under a hang leave the sort and are drawn in the hang's slot, just before it. Cloth drawn on the `legs` slot has a place before them too, for its far side ([Garments drawn on slots](./garment-slots.md), section 4).

**Explicit rules.**

- The head is after the neck, always: the neck's part ends inside the head, so no pose puts it over the face. Judged by their spheres, a sleeper with his head up the screen had his neck drawn across his chin. An order part names what it follows (`OrderPart::after`), which is how the rules below are to be written too.
- A cover (5.16) is after every part but the neck and the head, and the head is after it.
- A hair fall (`orderHairFall`), when the figure's back is toward the viewer (`front . viewRay < 0`): after the torso, neck, and hang, and a pack is after the fall. Otherwise the fall is after a pack, and the neck and every other part of the trunk are after both. So the hair lies on the back and a pack is worn over it at every turn: from behind and from the side the pack covers the fall below its top, and from the front both are behind the body. The fall and the neck under it count as parts of the trunk, so an arm takes one side of them and the trunk together (ordered against the fall or the neck by its spheres, an arm closed a loop through a pack or the torso). The head is after the fall always, whose top is inside it. The fall is a part of three spheres like a hang. `FigureHead.test.cpp` builds every outfit on four builds, standing, walking, asleep, and seated at 24 turns, and holds the order free of loops.
- A carried thing (`orderCarried`), with the forearms and hands taken out of the whole-arm rule; the upper arms stay in it:
  - Always: the thing after both forearms. A hand is after the thing when it reaches past its far face (the hand is further out from the chest than 1.85 of the thing's half depth, its middle being 0.85 out: a pile), and the thing after the hand otherwise (a crate, whose deck rests on the hands). `FigureCarry::handsOver` says which. An arm's length decides it at a thing about as deep as the arm reaches, and nothing carried today is near that.
  - Facing the viewer: each forearm after its upper arm, each hand after its forearm, the thing after each upper arm, and the thing, the forearms, and the hands after every part of the trunk (torso, neck, hangs, a pack, a hair fall).
  - Facing away: each upper arm after its forearm, the thing, and both hands; every part of the trunk after the thing, the forearms, and the hands; and the head after the thing. The neck is a part of the trunk here whatever else flagged it, and the upper arm and head rules are explicit because a man hunched over the thing (the tired and hurt postures) put their spheres the other side of it and closed a loop.

  The rules are against the whole trunk and not the torso alone: with only the torso named, a pack closed loops through the thing (torso, thing, pack) on every backpack wearer.

**The sort.** Build the "must come after" graph from every pair. Then repeatedly take a part with nothing left that it must follow; among those, prefer one in the same limb as the part just drawn, then the lowest key. If none is free the graph has a loop: take the lowest-keyed part anyway and count it. Loops are reported in the figure stats (5.15).

Measured on the approved look over six dressed people at 24 turns: no loop in 2,304 walk frames, none standing, working, or in any mood posture, and 7 in the 432 sit, lie, and carry cases (a long coat seated at four turns, a long coat carrying at one, a raised knee lying at two). Between neighbouring walk frames the only order changes were a whole arm passing the torso. As built in stage 7, `FigureMesh.test.cpp` holds carrying free of loops at 24 turns, walking (`carry`) and standing (`hold`), for a full Wood pile, a Carcass, and the crate under the lowest and the tallest item, in every outfit on every build of body, and in every mood posture.

### 5.9 Depth against the world

The Y-sorted stream stays as it is: one float key, painter order.

- **A free figure** (standing, walking, working) is one record keyed at its origin's ground `y`, the point under the hips. The old key was the rest sprite's feet; the origin does not move with the walk cycle, so a walker's order against a nearby trunk does not flicker.
- **A standing figure beside a low solid** (walking past a bed's end, standing against a carcass) is keyed just after it. The solids are the depth strips of placed parts items with height, each from its northern edge (`DepthStrip::backLocalY`) to its key, and the things drawn from one sprite about the middle of their ground that a colonist can stand in, each over the lower half of its sprite: loose piles, and any still thing with no footprint (a berry bush set down in the world). Such a sprite is keyed at its lower edge, so without the rule a colonist picking a bush from its side is drawn under it though he stands nearer the viewer than its middle. A thing with a footprint (a tree, a rock) is keyed at the footprint's lower edge and is not one of these solids: its sprite reaches far past its foot, and a figure passing its trunk would switch sides of the whole canopy as his arms swung over the trunk's columns. A creature is not one either; two movers order by their keys. When the figure's origin `y` lies between a solid's northern edge and its key, and the figure's mesh reaches into the solid's columns (`FigureMesh::minX`, `maxX`), his key is the next float after the solid's (`assets::figureKeyBeside` over the frame's `GroundSpan`s, applied by `FigureDrawing::finish` once every entity is recorded). He stands on the ground the solid's key would otherwise put in front of him, so an arm or a foot over its columns is not cut off by it. A figure whose origin is north of the solid keeps his own key and is covered by it; one south of its key already draws after it.
- **A lying figure** on the ground is keyed at the largest ground `y` of its joints.
- **A figure resting on an item** (a bed) is keyed just after the item's front-most depth strip, at any turn: of two solids one above the other, the higher is nearer the viewer. This is the rule from the `kj/pose-height` branch (`restingDrawKey`), kept. A bed's cover is part of his mesh (5.16), so it is drawn at that key with him, after the whole bed.
- **A figure seated in an item** cannot be one record: at most turns part of the chair is behind him and part in front. He is cut into **slices** (`figure/FigureSlices`). The item's strips are already records in key order, each a band of screen columns (or a run of bands), and turned off square the strips of one band do not sort against those of another by key alone: a seat strip in one column has a larger key than a back strip two columns over. So a part of him is not given whole to one strip. His triangles are cut at the bands' edges, and within each band a part goes before the band's strips, between two of them, or after them all:
  - Each strip is given proxies from the item's parts that fall in its own bands (`figureSeat`): a grid of spheres over each part's footprint and height, as far apart as the part's shorter side (from 0.05 m to 0.2 m), radius `clamp(0.6 * spacing, 0.02, 0.14)`. A strip lists a part for its outline's reach too; only what of the footprint is inside the band stands for it.
  - A part's place in a band is the last of the band's strips it tests nearer than (`nearerPart`: 5.8, steps 2 to 5, a part against a strip), and never earlier than the place of a part painted before it over the same piece of the screen in that band, so the figure's own order holds.
  - What is before every strip of its band is drawn before the whole item, what is after every one after the whole item, and what is between two just after the nearer. A slice between two strips is keyed the next float after the nearer. A slice before or after the whole item is keyed where its own parts stand (`FigureSlice::frontY`, the furthest toward the viewer any of its parts' spheres is on the ground) when that is further from the item than the item's edge, and otherwise just before the item's first strip or just after its last: a sitter who faces the viewer has his feet half a metre before his chair, and whoever stands between his feet and the chair's front is drawn after the chair and before him, and whoever stands before his feet over them. All of him that is after the whole chair is one slice with one key, so someone standing beside his knees, level with them, is drawn under his trunk too; that is accepted, as two figures chest to chest are. A part clear of the item, or wholly over it, is then one run of triangles in every band and is not cut; only a part whose place changes from one band to the next is, and the vertices its cut triangles share are kept once. A slice's indices count from its own first vertex, so the 65,535 vertices 16-bit indices reach are a slice's and not the mesh's, and what is drawn at one place with more than that is cut into more than one slice there (`sliceFigure`): no sitter's mesh can be too large to build. Measured, none comes near: over every corner of the body's ranges in every outfit at twelve turns, the worst of those at every degree and every level, and the heavy corners again at the turn that found, the most is 34,982 vertices in the whole mesh (tall, heavy, in the Jacket, the chair at 226 degrees, the finest level) and 13,677 in one slice (short, heavy, in the Jacket; a test holds those bodies and that turn). The sweep is not every body at every degree, which is why the bound is the cut and not the measurement.
  - Of the two sides of a cut, the one painted later runs half a millimetre past the column (`kCutOverlap`). The item's own strips end on that column too, each rounded its own way, and a strip painted between the two sides could otherwise show through a line one pixel wide.
  - What is keyed alike is one slice: a run of the mesh's indices and vertices (`FigureSlice`), one record (`EntitySprite::figureSlice`). A sitter is two to seven records. A slice carries its strip's key from the item's pivot (`FigureSlice::anchorLocalY`), so its key needs nothing of the item's layout once his mesh is built, and a figure that still holds a sliced mesh after its chair is gone (out of view, where meshes are kept) reads nothing freed. `FigureDrawing::finish` gives every slice of every sitter a key of its own: two sitters on chairs in a row, at one y and one turn, have slices at the same keys, and those are set a float apart in the order of the figures, so a selected sitter's outline piece is never under his neighbour. It moves whoever stands beside the chair off a slice's key.
  - The Wooden Chair's back stands 6 cm clear of its seat, so the two are separate solids with their own strips at every turn: neighbouring strips nearer than an outline's width at the def's coarsest held level are one strip, and a chair whose back stood on its seat would be one strip square on, with no place between seat and back for a sitter. A seat an author draws as one solid still seats him: he is then in front of all of it or behind all of it in each band.
  - His mesh is built the frame he sits down, whatever else that frame built, at the chair's exact turn (a seated key has no turn step), and he takes his turn at once as a figure lying down does. A mesh cut for a seat is never drawn anywhere else: a change of seat, of its turn, or of his place in it is built at once too. Anything else that changes his key while he sits (the detail level at a zoom) waits its turn among the frame's builds as a stander's does, and he draws the mesh he holds meanwhile; a mesh cut into another number of slices than the one he holds is his from the next frame. A build that fails leaves him the mesh he holds.
  - A click is on him where his shape is and the chair is not drawn over it (`FigureDrawing::covers`): of his slices under the point the last drawn is found, and where a strip of the item drawn after that slice has its region there (`stripRegions`), the click is the item's. The rail over the back of a sitter who faces away selects the chair.
  - A `<usePose>` whose motion is a seated clip of a figure must name `on`, the part he sits on (`AssetRegistry::checkSeats`, an error against the item).
- **Figures keyed after one item** would share a key: two standing beside one bed are each the next float after its strip, and so is whoever sleeps on it when that strip is its front-most. The stream's sort keeps equal keys in the order the entities came, which is no order of depth, so `FigureDrawing::finish` sorts the figures it keyed after an item by key, then whoever rests on the item before whoever stands, then by origin `y` from north to south, and gives each one that would tie the next float after the one before. The sleeper is drawn first, the stander further south last. Each figure's key is its own alone, so the selection outline drawn behind its owner at an equal key (`OutlineCursor`) lands directly behind him and over whoever is under him.
- **Two figures** order by their keys, whole. Limbs of two people standing chest to chest can cross wrongly; that is accepted.
- **Walls and trees** are in the same stream and need nothing new.

`EntitySprite` gains `const assets::PackedFigureMesh* figureMesh` (the mesh as it is kept, 5.14) and `figureSlice`, the slice of it a record draws (5.9), beside `partTransforms`, which the cutout path keeps. `InstancedEntityRenderer::emitSorted` sends a figure record through the same triangle batch `emitAnimated` uses: flush the open instanced runs, append the mesh's vertices mapped to the screen (`emitFigure`), flush before the next instanced draw. `assets::figureAnchorY` is the free and lying keys, `assets::figureKeyBeside` the key beside a low solid, `worldview::restingDrawKey` the resting one. The mesh build returns `frontGroundY`, the largest ground `y` of its joints, for the lying key.

### 5.10 Shadows

The game draws no shadow under any entity, and a figure adds none in this design. The approved look had a soft dark ellipse under each figure and a soft offset shadow under furniture; both were part of the study's page, not of the figure. Open question 8.

### 5.11 Hit-testing and the selection outline

The mesh build also returns the figure's **outline hulls** when asked (`FigureMeshArgs::outlineHulls`): the rim-grown convex polygons of every segment and lump, in view metres, at the reference level (24 px/m) whatever level is drawn.

`FigureDrawing` is asked by entity, about the figure as its last frame drew it: `placed` (its origin, its record's depth key, its crown), `covers` (is a point of the world on it), and `outlineOf` (the ring round it). A **shape** is the hulls of one figure key, built at the reference level alone (one build, never the drawn level's as well) when something first asks at that key, and kept beside the mesh table: 256 of them, past which those nothing asked for since the frame before are let go. Nothing asks for a figure that is not under a click or selected, so a frame of fifty walkers builds no shape. The game has no hover.

- **Hit test.** A click hits the figure when it is inside any outline hull (`FigureDrawing::covers`), so his head high above his feet and a raised arm are him and the ground beside his legs is not. The colonist loop pre-culls by distance to his origin, and of several the nearest wins, as before. A figure no frame has drawn has no shape and is not clicked.
- **Outline.** The union of the hulls (`assets::silhouetteOfShapes`, the one-pass union a parts item's outline uses), made when the selected figure's key is first asked for and kept with the shape, so a selected walker's cycle is unioned once a step. It is one piece at the figure's own depth key with `behindOwner` true: the figure covers the inner half of the line. A figure seated in an item has a piece a slice (`FigureDrawing::slicedOutlineOf`): the reference level's hulls are cut as the mesh is, each tagged with its slice, the union's rings are cut at the same columns, and each run of a ring goes to the slice whose hull it lies along (`sliceOutline`). A piece is open lines at its slice's key with `behindOwner` true, so the chair's back, drawn after the slice it covers, covers that slice's line too.
- **Under a cover** (5.16) his shape is his head, his shoulders, and the cloth lifted over him. The cloth lying flat on the mattress beside him is in his mesh but not in his shape: a click on it reaches the bed. That flat cloth would hide a line drawn behind him, so the mesh says so (`FigureMesh::paintsPastOutline`) and his outline is drawn over him, not behind.
- **What he carries** (4.11) is him to a click where it is drawn: `covers` is true inside the silhouette of a carried item or of its crate at their turn (`cratedUnder`, the test a crate on the ground is picked by), and inside any sprite of a carried pile, so a click on the logs or the crated chair selects the colonist. His outline stays his own shape; the thing is drawn over the part of the line behind it. A packaged thing on the ground is picked on its item or its crate and outlined as the item that stands on the crate (`itemSilhouette` of the fitted template at turn 0, the crate's for an item with no parts); one a colonist carries is not where its entity is and has no outline.
- The per-template silhouette path stays for everything that is not a figure.

### 5.12 Markers above the head

`episodeMarkers` takes the marker's foot from the figure as drawn (`FigureDrawing::placed`): the top of the head ellipsoid's outline (and of any hair mass above it), in view metres, returned by the build as `crown`. It follows the head when he sits or lies. The crown is the highest point of the head on the screen, so over a sleeper it is the far edge of his head, not its middle.

### 5.13 Level of detail

A 1.72 m figure is 0.84 m tall on screen (its height times `heightRatio`, plus the depth of its feet and head). That is 2 px at the far zoom, 20 px at the default (24 px/m), 81 px at 96 px/m, and 134 px at the near limit. The approved look was judged at 40 to 200 px; the play size it called normal, 80 px, is zoom 12 here, not the default.

There is one figure, and no simpler copy of it for far zooms. It is thinned the way every other asset is: the def's `<detailLevels>` names the densities it is built at, `detailLevelFor` picks the level for the camera's density as for items, and each authored node carries a level-of-detail tag saying how close the camera has to be before the node is drawn. Which things drop at which density is data in the figure's and garments' files. The code holds no table of levels.

**The tag** is `data-lod`'s, with its meaning unchanged ([Rotatable placed items](./rotatable-placed-items.md), section 6.8; `LodSvg.cpp`, Lua `path:setLod`): a number of pixels a metre, 0 or more, and the node is drawn at a level whose density is at or above it (`drawnAt` in `FigureDef.h`, the same `lod <= density` test `TessellatedPaths::meshesAt` makes). A node with no tag is 0, drawn at every level. A tag inside a tagged node takes the larger of the two, as an SVG element does from its groups: a decal's is the larger of its own and its piece's. In the XML the attribute is `lod`, since these are the def's own elements and not SVG; where one element stands for more than one drawn thing the attribute names which.

| Node | Attribute | A level below the tag |
|---|---|---|
| A section key (4.4) | `lod` on `<key>` | lofts without that key. A part's first and last keys take no tag |
| A part's rim, and its lit tone | `rimLod`, `toneLod` on `<part>` | draws the part with no rim; draws it flat in its full colour |
| The head's rim, and its and its lumps' shading | `rimLod`, `toneLod` on `<head>` in the body file | the same, for the head, the ears, and the hair masses |
| A joint's seam (5.7) | `seamLod` on the `<bone>` that starts at the joint | leaves the rim between the two parts as drawn |
| A face feature (4.6) | `lod` on `<feature name>` | does not draw it |
| A hair style's cover, shadow, edge line, shine, marks, each mass, the fall (4.5) | `lod` on each element | does not draw it |
| A garment piece, hang, cap, pack, shell, or cover (4.7) | `lod` on the element | does not wear it: nothing stands off it |
| A pack's ring and back line; a helmet's edge line, ridge, and nose bar | `trimLod` on `<pack>`; `lod` on `<edgeLine>`, `<ridge>`, `<nasal>` | does not draw it |
| A decal | `lod` on `<line>`, `<patch>`, `<ring>` | does not draw it |

**Tessellation** is the one thing a tag cannot say, and it comes from the def too. `<tessellation>` inside `<figure>` holds nine lists, each one number a detail level, in the levels' order:

| List | What it sets | Range |
|---|---|---|
| `ringPoints` | points round a section ring (5.5) | 4 to 32 |
| `roundEndRings` | rings in a round end; 0 is a flat end | 0 to 4 |
| `midStations` | stations added between neighbouring keys | 0 to 4 |
| `lumpPoints` | points round the head's outline and a lump's | 6 to 48 |
| `coverColumns`, `coverRows` | the hair cover's quads round the head and up it (5.6) | 4 to 90, 1 to 6 |
| `clothColumns`, `clothSteps`, `clothCurve` | how a garment's drawings are cut ([Garments drawn on slots, section 3](./garment-slots.md#3-cutting-and-wrapping)) | 1 to 16, 0 to 2, 0.5 to 20 |

A list whose length is not the number of detail levels is a load error, as is a figure with no `<detailLevels>` or one that does not list 24, the density the outline hulls are cut at (5.11).

**The shipped human** has levels 4, 8, 24, 48, 96 with these values. This table reads the data back; it is not in the code.

| Level (px/m) | Figure height | Ring points | Stations | Round ends | Lump points | Cover | What its tags let in |
|---|---|---|---|---|---|---|---|
| 4 | under 7 px | 6 | end keys (the torso keeps its hips and shoulders) | flat | 8 | 8 x 1 | flat parts in their outermost colour, the hair cover, shirt, trousers, shoes; no rim |
| 8 | 7 to 20 px | 6 | the same | flat | 10 | 12 x 1 | nothing more: a rim held at a pixel (5.7) on a figure this small left it mostly black, so his rims start at 24 |
| 24 | 20 to 40 px | 8 | the torso's keys; a limb part's end keys | 1 ring | 16 | 24 x 2 | every rim, two tones on the torso, neck, and head, seams, eyes as iris dots, ears, the bun, the belt, the open collar |
| 48 | 40 to 81 px | 12 | every key and one between | 2 | 24 | 40 x 3 | a limb part's middle key and its lit tone (a limb is 3 px wide at 24 px/m, where neither shows), eye whites, lash lines, brows, mouth, nose, the hair's forehead shadow, edge line and shine, the button line, the buckle |
| 96 | over 81 px | 16 | the same | 2 | 30 | 60 x 3 | blush, eye glints, the hair's marks |

The top level is the approved look. The lower rows are this design's and are judged on a labelled sheet in stage 1, at each level's own zoom. Two things differ from the first draft of this section: the hair cover is drawn at every level in coarse columns (a head "in the cover colour when seen from behind" would have been a second way to draw hair), and the torso keeps its hip and shoulder keys at the lowest levels, without which it is a straight tube from crotch to neck.

**Measured** on the base human in the Settler outfit, walking (`FigureMesh.bench.cpp`, RelWithDebInfo; the counts are the frame mid-stride facing the viewer). Build times are not recorded here: the bench prints them, and they were only ever read on a busy machine.

| Level (px/m) | Triangles | Vertices |
|---|---|---|
| 4 | 142 | 202 |
| 8 | 152 (was 230) | 220 |
| 24 | 1,515 (was 2,483) | 2,246 |
| 48 | 7,768 | 9,907 |
| 96 | 10,428 | 12,801 |

Where the first build's time went, at 24 px/m: over half to seams, a fifth to cutting parts to their visible stretches, and the rest to the head, rims, and fills in that order. A seam clipped every segment of its neighbour against a disc and against each of this part's hulls, and each clip allocated a ring. Now a segment whose box is clear of the disc or the hull is skipped, the clips write into two buffers kept for the build, and a seam under a mask skips the rims; the triangles are the same, and the build at 24 px/m took a little over half the time it had. The rest of the fall at 8 and 24 is data: no rim at 8, and at 24 a limb part lofts from its end keys alone and is drawn in one tone, which took 970 triangles off the figure. At 24 px/m the triangles are 495 of rim, 437 of seam, 568 of fill, 575 of lit tone, and 388 of head before that change.

These are above this section's first estimates at the fine levels (3,500 at 48, 7,000 at 96). Every hull is drawn three times (rim, shade, lit) as the estimate assumed, but there are more hulls than the approved look's 377: a station between keys doubles a part's segments at 48 and up, and each seam redraws its neighbour's segments. The largest mesh any shipped key reaches is 14,003 vertices (working, at 96 px/m; a covered sleeper is under 6,600 there, since the parts under the cloth are not drawn), well inside the 65,535 one mesh can index.

**Each shipped outfit**, the most vertices any of its meshes has over the lean, heavy, brawny, and heavy and brawny ends of the body, standing, walking, working at a surface, and asleep, at four turns (`FigureGarments.test.cpp` prints them and holds each under 65,535):

| Outfit | 4 px/m | 8 | 24 | 48 | 96 |
|---|---|---|---|---|---|
| Underclothes | 210 | 228 | 2,511 | 9,362 | 12,169 |
| Settler | 194 | 212 | 2,556 | 11,211 | 14,360 |
| Coat | 218 | 236 | 2,605 | 10,181 | 13,114 |
| Jacket | 210 | 228 | 2,691 | 12,323 | 15,685 |
| Guard | 254 | 272 | 2,693 | 9,839 | 12,607 |
| Traveller | 230 | 248 | 2,757 | 12,075 | 15,466 |

**Each shipped hair style** with a full beard on the base body in the Settler outfit, the most vertices over standing and walking at twelve turns (`FigureHead.test.cpp` prints them and holds each under 65,535):

| Style | 4 px/m | 8 | 24 | 48 | 96 |
|---|---|---|---|---|---|
| Bald | 157 | 159 | 2,350 | 10,367 | 13,009 |
| Crop | 189 | 207 | 2,518 | 10,791 | 13,669 |
| Short | 189 | 207 | 2,510 | 10,896 | 13,820 |
| Bun | 189 | 207 | 2,666 | 11,137 | 14,222 |
| Bob | 189 | 207 | 2,409 | 10,678 | 13,576 |
| Long | 189 | 207 | 2,520 | 11,026 | 13,998 |
| Crest | 189 | 207 | 3,169 | 11,959 | 15,157 |

The crest is the heaviest, its four masses each a lump drawn twice, and is under a quarter of the limit. The most any head costs on any body: the crest with a full beard on the heavy and brawny body is 16,857 vertices at most over every outfit, standing and seated (in the Jacket, standing), a little over a quarter of the limit; the same test holds it, and fails on a build that reports an error. Hair has no simpler copy for far zooms: at 4 and 8 px/m every style is its cover alone, and masses, the fall, and a full beard come in at 24, stubble and the lines at 48, the marks at 96, each by its own `lod`.

No outfit is a quarter of the way to the limit. A layer costs little where it hides what is under it (only the outermost stretch of a bone is lofted), so the Coat, whose skirt replaces both thighs' own rims and seams, is lighter than the Settler at the fine levels, and the quilted Jacket and the Traveller's pack and straps are the heaviest.

### 5.14 Caching

| Kept per | What | Rebuilt when |
|---|---|---|
| figure def | parsed skeleton, body rules, clips, hair, face | Reload |
| person: a body and what it wears | lengths, resolved sections, proxy radii, the garments worn and their colours (a look, in `FigureDrawing::looks`, by figure def, `ecs::Body`, and `ecs::WornLooks`) | never: another body or another outfit is another look, with its own number in the key |
| figure key (5.1) | the mesh in view metres, the crown, the slices | the key changes, or the view config |
| figure key, when a click or the selection asks | the outline hulls and their union (5.11) | the key changes |

Meshes are kept by figure key in one table shared by every figure (`FigureDrawing`), so two colonists of one body at one pose, turn step, and level draw one mesh (in the game no two rolled bodies are alike, so that is entities with no `Body`), and a walker's cycle is built once and then read: the per-body cache of walk meshes this section first held back is what the table is, since a build a walker a frame did not fit the budget. It is filled as keys are first drawn by a figure in view, one mesh a frame past a figure's first (5.15). A colonist standing, working at a held pose, sitting, or sleeping costs a copy of his mesh to the screen each frame and nothing else.

**A kept mesh is packed** (`assets::PackedFigureMesh`, `figure/FigurePackedMesh.h`). `buildFigureMesh` returns positions as two floats and a colour as four a vertex, 24 bytes; the table keeps a vertex in 6: its place as two 16-bit counts of 0.2 mm steps from the figure's origin (a fiftieth of a pixel at the nearest zoom, 6.5 m of reach either way; a mesh that reaches further is not kept, and fails as one past 65,535 vertices does), and its colour as a 16-bit place in the mesh's own list of colours, which is a dozen or two long. The indices are as built. The triangle batch reads the packed mesh directly (`emitFigure`): a scale and a shift a vertex, as before, and a look-up of its colour.

| Level (px/m) | Vertices | Triangles | Built, KiB | Kept, KiB | Phase x turn steps | A heading's walk cycle | The whole walk, every heading |
|---|---|---|---|---|---|---|---|
| 4 | 187 | 131 | 5 | 2 | 8 x 16 | 16 KiB | 0.3 MiB |
| 8 | 205 | 141 | 6 | 2 | 8 x 16 | 17 KiB | 0.3 MiB |
| 24 | 2,225 | 1,508 | 61 | 22 | 16 x 32 | 0.35 MiB | 11 MiB |
| 48 | 10,143 | 7,971 | 284 | 106 | 32 x 64 | 3.3 MiB | 212 MiB |
| 96 | 13,056 | 10,640 | 368 | 139 | 32 x 64 | 4.3 MiB | 278 MiB |

The base human walking in the Settler outfit, one body; the last two columns are kept bytes. Before stage 2's follow-up the whole walk at 96 px/m was 8,192 meshes of 368 KiB, 2.9 GiB.

The table is bounded by size, not by count: past 256 MiB (`FigureDrawing::kCacheBytes`) the meshes least lately drawn are let go until it is three quarters full. That is the whole walk at 24 px/m (the default zoom's level) of 23 bodies, or 59 headings' walk cycles at 96 px/m. Everything is dropped when the registry reloads, and every mesh and shape when another view config starts running (a reload of `view.xml` moves `GameViewConfig::revision`): a mesh is built under the height ratio and the outline, so one kept across the change would draw the old view beside items that follow the new one. Garments are part of the figure's mesh, so they follow with it. What is worn is in the key as the person's number (5.1): a change of clothes is another look and another number, the meshes of the old one are let go as any unused mesh is, and a figure is told from last frame's by comparing its components with the look it held, with no copy made. The layers a bone wears are stacked again in each build, as they were with one outfit; that is a few dozen pieces and is not kept.

**What a body each costs.** The key holds the person, so the table holds each colonist's own meshes and nothing is shared between two people: a colony of N walking every way holds N times what one body's walk takes, and a cold table takes N times the builds to fill, one a frame. The bound does not move with N. Up to the default zoom's level the table comes to hold every colonist's whole walk (the table above: 11 MiB a body at 24 px/m), so a colony of twenty walking there stops building once each has walked each way. From 48 px/m up it cannot: one body's whole walk is over 200 MiB, which no bound for a colony is. There the table holds the headings in use (every walker's own, and the fifty-odd last used at 96 px/m), a walker who turns onto a heading the table has let go has its cycle built again, 32 meshes at one a frame, and until then his legs move in fewer steps (5.15). That was so with one shared body too, where every heading of a crowd was built once for all; with a body each it is once a colonist. Fewer bytes a mesh and fewer steps make it rarer and do not end it. What would is a mesh that is not kept a pose: posed on the GPU from one mesh a body, or built off the frame's thread ahead of the walker, neither of which is built. A look (a resolved body and its garments) is a few kilobytes; past 256 looks those no figure of the frame has are let go, and a number once given a person is never given another, so a mesh left in the table is never drawn as someone else. Garments add nothing to this beyond their vertices (5.13): a colonist is still one person with one walk to keep, and only a change of clothes starts another. `/api/state?what=uprights` reads `figures.people`, the distinct people of the frame's figures, beside `cachedMeshes` and `cachedBytes`.

**What a mood change costs.** The posture is in the key, so a change of posture is other meshes. A colonist standing, working at a held pose, or sitting needs one, and gets it the frame his posture changes unless that frame's build went to someone else, in which case he draws the mesh he holds, his old stance, for the frames he waits. A walker needs his heading's cycle again in the new posture (16 meshes at 24 px/m, 32 from 48), built one a frame as he reaches each step, as when he turns onto a new heading; while a step waits he draws the nearest step he has or the mesh he holds, so for the first steps of his cycle his walk is still the old stance's. Nothing is dropped: the meshes of the posture he left stay in the table until its bound lets them go, so a colonist who goes back to a posture finds its meshes there. Each posture a colonist has walked in is a walk of its own in the table, so the bodies' count above divides by the postures in use: 11 MiB a body and posture for the whole walk at 24 px/m. The band's margin (4.10) is what keeps a mood at a band's edge from asking for both sets in turn.

**What carrying costs.** The box is in the key, and `carry` and `hold` are clips of their own, so a colonist carrying needs other meshes than the same colonist walking: one `hold` mesh a heading he stands at, and a heading's `carry` cycle (16 meshes at 24 px/m, 32 from 48) for each box he carries, in each posture. The boxes in the game today are one for each height of crated item (six: the crate's ground with the Storage Box, the Shelf, the Workbench, the Loom, the Wooden Chair, and the Straw Bed on it), one for a Carcass, and one for each number of sprites a Wood pile shows. Showing the item costs that: a closed crate was one box for every item. Had the thing been in the mesh the same would be held once a kind and colour of thing, and the mesh would hold its triangles. A carried crate adds no mesh to the figure's. It is two strip layouts at the carrier's turn, the crate's and the item's, each shared by every carrier of that template at that turn, and each with one reference view the renderer builds at its first want. An item not drawn at its own size is one more parts def and template in the registry (`<defName>@<thousandths>`), made by the game's loading step for every placed item (`worldview::readyCratedItems`, which also fails the load when the crate def is missing, is not a parts def, or has no footprint) and kept until the definitions are cleared: four today. A packaged thing whose def is missing or is not a parts def is a bare crate, logged once, and is picked and outlined as the crate. `FigureDrawing` asks again each frame for the layouts of the turns a carried crate was drawn at in the last 600 frames (96 turns at most), so a carrier walking a curve who comes back through a turn finds its layouts and views kept; without that the registry let each go the frame after he left the turn, and every return worked the two layouts out and built the two views again. Its records are those layouts' strips; a pile's are its sprites.

Only a figure in view is built for. The game hands `FigureDrawing` the ground the camera shows (`Frame::visibleLow`, `visibleHigh`), and a figure is in view while its origin is within one and a half of its heights of that ground. A figure out of view still runs its clip and eases its turn. It takes its key's mesh when the table has it and otherwise keeps the mesh it holds, never joins the wait for the frame's build, and does not mark what it draws as used, so the table may let that mesh go. One that has no mesh has no record. The frame a figure comes into view with no mesh, one is built whatever else the frame built; with a stale one, it waits its turn as any figure in view does.

A figure with more than 65,535 vertices at its level is drawn as at the finest one under it that fits, with a warning once for each person in each set of clothes. A mesh that cannot be built (one that reaches more than 6.5 m from its origin, or for a sitter past 65,536 colours) is tried once. The key is remembered, with its phase and turn steps left out so the rest of its cycle is not tried either, until the table is cleared; the figure keeps the mesh it holds, or has none, and the try takes none of the frame's builds from the figures waiting. The error is logged once a def.

Shapes (5.11) are kept 256 at most, and past that the least lately asked for go, down to three quarters, as the cloths do past 512.

Meshes are kept on the CPU and go through the triangle batch every frame, moving or not. This is one route where the cutout colonist switched between two (instanced at rest, batched in motion).

### 5.15 Budget and how it is measured

What the route costs is not known. The triangle batch draws each triangle as an instanced quad (`InstancedEntityRenderer.cpp:818-820`), and [rotatable placed items](./rotatable-placed-items.md) section 9.3 turned the batch down for 200 items at 400,000 to 600,000 vertices a frame. No doc holds a measured per-colonist cost today.

Expected counts: three colonists at the start, the `town` perf view's fifteen (a quarter of its sixty buildings; `test-base` takes `colonists=<n>`), herds of two to six deer. The budget this design sets: **fifty figures on screen at the default zoom inside 1 ms of CPU and with no change the `compare` verdict calls a regression.** At the default zoom that is about 77,000 triangles a frame (1,540 a figure; this section first supposed 1,200); at the near limit three or four figures fit on screen at 10,400 each.

**Read from the counters** in the game, colonists wandering at the default zoom: 3 figures are 4,700 triangles a frame, 15 are 23,000, and 50 are 77,000. No time is written here: none has been taken on an idle machine, and a number from a loaded one is not a baseline (the perf rules below).

A frame builds one mesh (`FigureDrawing::kBuildsPerFrame`) for the figures that hold a mesh to draw meanwhile. A figure whose new mesh is put off draws the mesh it holds, or the step of his cycle either side of his own when the table has that, placed and keyed as that mesh was built, so he misses a step of his walk or keeps the coarser level a frame or more and never blinks or goes missing; a click and the outline read the mesh he draws. The build is made once every figure of the frame is recorded (`FigureDrawing::buildWaiting`) and goes to the figure in view that has waited longest, so fifty walkers on a cold table each get their turn and none slides along frozen behind the others. Until the table has a level's walk (512 meshes at 24 px/m, so some seconds of a crowd walking every way at once) their legs move in fewer steps than they will. Two builds are never put off, for a figure in view: one that holds no mesh (his first frame in view), and one that lies down or gets up, whose held mesh would stand where he lies. So the worst frame is one build over the copy, but for the frame colonists first come into view. The copy is a scale and a shift a vertex. No counter covers the triangle batch's own copy and upload of what it is handed. The route that removes both copies is a mesh uploaded once a key and drawn instanced, as item views are; it is not built.

**What a build works in.** The rings a build cuts, some hundreds of them, come from a block its thread keeps (`FigureScratch`, 2 MiB, more than the heaviest shipped build takes: a sleeper under a cover with his outline hulls) and are given back together when it ends; a build that takes more has the rest from the heap for as long as it runs. Nothing else is kept from one build to the next, so meshes can be built on several threads at once. Outline hulls are collected only for a build that asks for them or is cut into slices.

The plan, under the repo's perf rules ([testing README](../../testing/README.md), the perf section):

1. Stage 1 adds figure counters to `/api/state?what=uprights`, under `figures`: `drawn`, `meshesRebuilt` this frame, `meshesDeferred` (figures drawn this frame with the mesh they held, their own not built yet), `triangles` and `vertices` (each vertex is copied into the frame's triangles, so the copy costs by this count; it is a count and not a time, since the figures are spread through the sorted stream and timing each would cost a clock read or two a figure), `buildMicroseconds`, `orderLoops`, and the table's `cachedMeshes` and `cachedBytes`.
2. A unit bench beside `AssetLoad.bench.cpp` times one build of the base human in the Settler outfit at each level, walking. This number does not need an idle machine to be useful as a ratio between levels.
3. One capture pair, `main` against the branch, on the `town` view at zooms 3 and 8 with `--no-scroll`, only when `node scripts/machine-load.mjs` reads `idle` or `mostly-idle` before and after. The verdict comes from `node scripts/perf.mjs compare`.
4. The PR's `Perf:` line says what was measured under which verdict. Worse under load is written as "worse under load, unconfirmed" and left to the nightly batch.

### 5.16 A cover over a sleeper

A colonist asleep in the Straw Bed lies under its blanket, drawn up to his chest. On the Sleeping Spot or the bare ground he has none. Whether a bed covers its sleeper, and what the cloth looks like, is the bed's data: `<cover>` in its `<usePose>` names a Lua script (4.12). No code names a bed, and no C++ knows what a blanket is: where it is pulled up to, that it hangs, that it has a hem, and how it rises over him are all the script's.

**Where it is drawn.** The cover is part of the sleeper's mesh, built by `buildFigureMesh` from `FigureMeshArgs::cloth`. The other route was a part the bed shows only while someone lies in it, in a record keyed after him. That needs an occupied state in item views, whose meshes are keyed by def, turn, and level alone, a second record a bed, and art for the cloth's rise that could not follow the body under it. In his mesh the cloth follows his own joints, takes the rim and tones his parts take, and rides the figure key and its cache. The bed's own drawing does not change. Its blanket stays painted, folded, on the last 0.63 m of the mattress top and sides; the spread cloth paints over all of it and one blanket shows. Empty, the bed is as it was.

**The script's world.** It runs in the sandboxed Lua host generators and parts scripts use, with the same prelude (`lib.num`, `lib.random`, `lib.color`, ...), and reads these globals, all in metres in the sleeper's own frame before his turn: the origin on the ground under the middle of his head, x across him, +y toward his feet, +z up.

| Global | What it is |
|---|---|
| `sleeper.hips`, `.neck`, `.head` | Joints, each `{x, y, z}` |
| `sleeper.parts[i]` | A part of him as it is dressed, in the order the mesh builds them (torso, neck, then each limb's three bones): `bone`, `neck`, `from` and `to` (the ends of its bone), `limb` and `side` for a limb's, and `sections`, each `{x, y, z, radius, top}`: a cross-section's centre, how far it reaches from that centre on the ground, and its highest point |
| `surface.top`, `surface.outline` | The top of the part he lies on, and the hull of its footprint as `{x, y}` points |
| `params` | The `<cover>`'s other attributes, as strings; `getFloat` and `getString` read them with a default |
| `seed` | This sleeper's, this time (below). `math.random` is seeded with it |

It writes with `cloth`. Points are `{x=, y=, z=}`, and a call with a key it does not take is an error.

| Call | What is drawn |
|---|---|
| `cloth:flat{points, color, facing, tone, lod}` | A flat convex piece. With `facing` (a direction) only when that side is toward the viewer; `tone="face"` shades it by that direction as a block's side is |
| `cloth:loft{rings, color, lod}` | A solid through cross-sections, drawn by the rule a body part is: rim, shaded fill, lit copy, by the torso's `rimLod` and `toneLod`. Lofts written one after another are one solid on the screen |
| `cloth:outline{points, closed, facing}` | A line in the part outline's colour and width, at the levels a rim is drawn |
| `cloth:line{points, color, width, closed, lod}` | A line of its own colour and width |
| `cloth:cut{points, facing}` | A hole: its hull on the screen is taken out of everything written before it, when `facing` is toward the viewer |
| `cloth:hide(i)` | Part `i` of `sleeper.parts` is not drawn |

`lod` is pixels a metre, as everywhere (5.13). The script is not told the detail level or the turn: what it writes is one cloth for every level and every turn, and C++ turns it with him, drops what faces away, projects it, and leaves out what a level's tags leave out.

**What C++ does**, none of it about blankets: poses and dresses the sleeper to make `sleeper` (`assets::coverSleeper`), runs the script (`assets::CoverScript::spread`), and in the mesh build turns and projects the shapes, applies the part outline and two-tone rules where a shape asks for them, takes the cuts, orders the cover against his parts, and adds the lofts' rims to his shape for clicks and the selection line.

**When the script runs.** Once each time a figure lies down on a covered item: the cloth is not in the cache, so `FigureDrawing::clothReady` runs the script and keeps what it wrote (`assets::CoverCloth`). That is the frame he lies down, unless others lay down with him (one a frame, below). Every mesh of him under that cover is cut from the kept cloth: the mesh for the level he is seen at, another level's after a zoom, and his shape for a click. So a zoom builds one mesh and runs no script, and a sleeping crowd runs none and builds none. The kept cloth is keyed by (cover, figure, body, clip, the top he lies on, seed). It is dropped when the asset registry reloads, and past 512 kept cloths the least lately worn go; a view config reload clears the meshes and keeps the cloths, since a cloth does not depend on the view. The bound is a count and not a time so that a dormitory the camera left an hour ago is drawn from kept cloths when it comes back, with no script run. `/api/state?what=uprights` reports `figures.coverScriptRuns`, `coverScriptMicroseconds`, and `coverRunsDeferred` for the frame and `coverScriptRunsTotal` and `meshBuildsTotal` since the game began.

**One run a frame.** A frame runs one cover script at most (`FigureDrawing::kCoverRunsPerFrame`), so a dormitory lying down together is covered a sleeper a frame and no frame pays for more than one run. The run goes to whoever has waited longest, and of two who began waiting in the same frame to the lower seed, so nobody is passed over for a later arrival. A sleeper whose cloth is not spread yet is keyed and drawn as a sleeper with no cover, lying where he will lie; once his cloth is kept he is drawn under it and stays so. `coverRunsDeferred` counts the sleepers a frame left waiting.

**The script's lifetime.** Each cover has one `assets::CoverScript`: its Lua state made, the prelude loaded, and the file compiled, once, at the cover's first run (`FigureDrawing::coverScripts`, dropped with the cloths when the asset registry reloads). A run is one call of the compiled file. Runs are independent, though they share the state: each has a table of globals made for it, holding its own `seed`, `sleeper`, `surface`, `params`, and `cloth`, and reads everything else (the libraries, `math`, `string`, `Color`) through views that refuse a write. A global a script sets is its own run's and gone with it, no asset script has `load`, which would compile against the state's real globals, `setmetatable` refuses every asset script a metatable with `__gc` or `__close` (a finalizer would run in a later sleeper's run with the first one's `cloth` in hand, and outside the budget), and `math.random` is seeded again every run. The state is closed before the writer the `cloth` calls write through, so nothing run at its close reaches a dead one. So one seed and one sleeper give one cloth whatever ran before, which `FigureMesh.test.cpp` holds it to with a script that tries each way to keep something. Before a run the script file's write time is compared with the one it was read at, and a file saved since is readied again: an edit to the script shows the next time someone lies down, with no reload. An edit to a prelude library needs the registry's reload. `AssetRegistry::checkCovers` readies a script of its own for each cover at load, so a script that fails to compile is reported there too.

**The seed** is a hash of the sleeper's entity, the item's place, and how many times he has lain down (`AnimationState::timesLain`, counted where his clip changes from one that is not lying to one that is, so one lying clip giving way to another is the same night). It is the same every frame of one sleep and for every cache rebuild within it, differs between two sleepers and two beds, and differs the next night. A script that draws no random numbers gives every sleeper the same cloth.

**Cost.** A run of `blanket.lua` is nearly all the script's own arithmetic, about 415,000 instructions of the Lua machine; making the inputs, the call, and posing the sleeper for it are small beside that. Readying a cover's script (the state, the prelude, the compile) is paid once an asset load, where the first version made a state for every run. `assets-benchmarks` times each: `spreadABlanket`, `poseASleeperForACover`, `readyABlanketScript`, and `buildACoveredSleeper`. The run and the mesh are paid the frame he is covered, one of each a frame at most.

**A run's budget.** A run may execute 20,000,000 instructions (`kRunInstructions` in `CoverScript.cpp`) and hold 64 MiB over what the state held when it began (`ScriptState::kRunBytes`), about fifty times the blanket's instructions and three hundred times its 200 KiB. Past either, or past the limits on strings and on memory allocated in all, the run ends in a script error like any other, so `while true do end` in a cover script is an error against its item at load and a sleeper with no cover in the game, not a hung load or a hung frame. The count is a Lua count hook set for the run; once it or a memory limit is spent every further instruction raises and the run counts as failed whatever the script returned, so catching the error in a `pcall` changes nothing. The memory bounds are the state's allocator. The prelude runs once, as the script is readied, under a load script's budget and not this one. Every asset script runs under the same budget code and the same sandbox (`ScriptState`); a generator's or a parts script's instruction budget is larger, since it runs at load or bake and not inside a frame ([Lua scripts for assets](../asset-system/lua-scripting-api.md#the-limit)).

**A script that fails** (a Lua error, a key or attribute it does not take, a point that is not a number) is reported at load against the item (4.12). In the game the failure is logged once, and that sleeper lies in the bed with no cover.

**Order.** The cover is one entry in the part order (5.8), after every part but the neck and head, and the head is after it.

**The shipped blanket** (`blanket.lua`) pulls the cloth up to `upTo` of his spine, 0.10 lower to 0.05 higher by the seed, with its top edge up to 7 degrees off square. It writes the sheet flat on the mattress, the sides hanging down by `hang`, one loft over him whose cross-sections are his parts' sections with the cloth falling away from each at a slope the seed picks for each side, a cut facing his head so his chest shows under the top edge from that side, the hem band from `hemLod`, and one or two crease lines from `foldLod`. Parts wholly under it are hidden. It is flat green cloth at 4 and 8 px/m and gains its rim, lit tone, hem, and creases at 24.

**A pack is put by to lie down, and to sit, and armor to lie down.** A garment with a `<pack>` is not worn by a figure lying or seated (`GarmentDef::wornDuring`): neither the pack nor its strap shell is in his layers or his mesh, in a bed, on the ground, or on a chair, so no pack lies under a sleeper, shows through a cover, or passes through a chair's back, and the cloth is spread over him as he is without it. This is the simplest right thing and not a pack drawn beside the bed: where a pack is put down is an item's business, for when garments are items. A garment that is `armour` (the Helmet and the Breastplate, with its pauldrons, bracers, and greaves) comes off to sleep the same way, helmet included, so a guard's hair shows on the pillow; seated he keeps it on. Clothes, a coat among them, stay on. All of it is back on when he gets up: what he wears never changed, only what is drawn of it.

**Not built.** The cloth does not move as he breathes.

### 5.17 The front view

The Equipped tab and the asset manager's preview show a figure from the front: level, from eye height, with no perspective. It is the same figure, built by the same code from the same data. A body part, a garment, a head, and its hair are solids in metres round the bones, and none of them is a flat drawing made for one view, so nothing is stretched to be seen from another side. The whole difference is the `ViewProjection` the mesh is built with. Besides the view rule's two numbers (section 3) it holds:

- `steepCheats`, how much of what a figure does only to read from above it does: 1 in the game, 0 from the front. It is a factor of the reach rule (5.3), and of `strength` and `away` (5.6), so of the head's tip, the face's lift, and the hair edge's raise and lowering. The larger head and the larger eyes are the character's looks and not a cheat of the view, and stay.
- `light`, the direction a shine is placed under: the game's would put it behind the head's upper edge.

What the steep view hides has to be right at eye level. Each of these applies by `1 - steepCheats`, so it is nothing in the game:

| What | From the front | Where |
|---|---|---|
| Shoulders | the arms hang from 0.085 below the neck and not 0.055, where their round tops stood level with the chin | `eyeLevelUp` on the arm (4.2) |
| Feet | turned out 25 degrees: one that points at the viewer is a disc | `eyeLevelOut` on the foot's bone (4.2) |
| Hair's edge | across the forehead a high edge comes 0.75 of the way down to elevation 42, or a style is a sliver along the crown, and one lower than that goes up to it, clear of the brows. A helmet keeps its own. Unset, no edge moves | `eyeLevelFringe` (4.6) |
| Beards | the upper edge dips 10 degrees more under the mouth: at one elevation it is a straight line across the face | `eyeLevelDip` (4.5) |
| A beard's lower edge | the band runs on to the head's underside, where the game's ends short of the chin, and a full beard's mass is not drawn: so little of it is past the chin that its rim and the head's covered all of that, as a dark blot on the neck | `FigureHead.cpp` |
| Hair behind the head | the mass of a bob and of long hair is wider, 0.15 across, for the same reason: beside the jaw both rims covered it. What any mass has past the head is painted again over the head's rim and that of a mass in front, so a crest is one shape | `eyeLevelRadii` on a mass (4.5), `FigureMesh.cpp` |
| The cover's rows | four times as many: they run along the head's seen edge, and their straight sides cut it short | `FigureMesh.cpp` |
| The lit tone | it reaches the lit side's edge, or a line of shade draws every joint's outline there | `FigureMesh.cpp` |
| Hip and shoulder seams | 1.2 times the radius | `FigureMesh.cpp` |
| Thighs | the trunk is after one that points down by more than 0.8 of its length (`OrderPart::after`), or its round top stands over a jacket's hem from behind | `FigureMesh.cpp` |
| Shins | one that hangs from a thigh that hangs is after it (both by 0.8 of their length), and a limb's bone within 0.2 of square on to the viewer has its outer clothes over its inner ones: which end of the bone was nearer turned on a slight lean, and the trousers' knee lay over a greave's top | `FigureMesh.cpp` |
| A coat's skirt | starts above the thighs' round tops and not at the hips, where they stood over it | `FigureGarments.cpp` |

In the order (5.8) no part is over another for being higher, so ties are more common and the spine's rule settles them. A back turned to the viewer by less than 0.02 counts as facing (standing edge on, or lying), so a hair fall and a pack take one side. `FigureHead.test.cpp` holds the front view free of loops at 24 turns: on four builds, in every clip and every posture (a mood's walk, which is played whole, once), with a style that has a fall and one that has none, in an outfit of each kind the order tells apart: nothing added, a hang, and a pack.

An item is drawn by the game's view and by no other (its parts are painted in strips made for it), so the front view shows no chair, bench, or crate. He holds the pose the item gives him, on a seat at the seat's height or with his arms round a crate, alone in the picture.

## 6. Animals

How animals are drawn is undecided and is not part of this design. The skeleton was chosen for people, who carry, sit, dress, and differ from one another; an animal does none of that, so it may never need one. Until that is decided the red deer keeps its four SVG facings and its two motion files, drawn through the cutout path.

Why this is not a second way to do one thing: `figure` and `simple` are two asset types, as `parts` and `simple` are, and the renderer picks by the def's type, never by a flag or a fallback. No asset is drawn both ways. The human's cutout art and clips are deleted outright in stage 1; the cutout code stays because the deer is drawn by it.

What the skeleton needs for a quadruped, none of it new machinery: a spine that lies along the ground (a `rootPitch` of its own, or a `<spine axis="forward">`), four limbs mounted at its two ends, a head on a neck bone that pitches up, sections for a barrel and legs, a `walk` clip with four phase offsets where `alternate` gives two, and no face cheats (`lift` and `tip` 0). The length rule in 4.3 is the two-legged one; a quadruped's `<Body>` states its bone lengths directly as shares of shoulder height. This is the reason the skeleton is spine, head, and limbs in data and not a human in code.

## 7. The two open branches

Neither merges. Each has things the figure keeps, reworked, and things it replaces.

**Draft PR 750, `kj/pose-height`** (lays a sleeper on the mattress top):

| Its change | Under this design |
|---|---|
| `UsePose::height`, `<usePose height="0.36">` on the Straw Bed | Replaced by `on="mattress"`: the height is the part's top, read from the item (4.12) |
| `CreaturePose::height`, `CreaturePose::RestsOn` | `RestsOn` kept, with the part's top in it |
| `worldview::restingDrawKey` (key just after the item's front-most strip) | Kept as the rule for a figure resting on an item (5.9); it moves out of `PosedSprite.h` |
| `worldview::poseRise`, `PosedSprite::pivotAt` (the sprite drawn higher by the view rule) | Replaced: the figure's root height is in the skeleton |
| Its edits to `CreaturePose.test.cpp` and `PartsAsset.test.cpp` | The intent carries over to the new attributes |
| Its edits to scenario 36, the dev log entry, `creature-motion.md` | Superseded by stage 1's |

**Draft PR 749, `kj/colonist-sitting`** (seats a colonist on the Wooden Chair to eat; board item WOR-1482, colonist sitting):

| Its change | Under this design |
|---|---|
| `sit`, `sit_left`, `sit_right` clips in `biped.motion.xml` | Replaced by the skeleton `sit` clip |
| `<sittable comfort="60">` on the Wooden Chair, and its `<usePose>` | Kept, as `<usePose motion="sit" x="0" y="0.06" facing="0" on="seat"/>` |
| `UsePose::lift`, `CreaturePose::lift` | Replaced by `on` |
| `CreaturePose::sortsAtPoint`, the `atPosition` argument of `dynamicDrawKey` | Replaced by slices (5.9). The branch could only say "behind the chair's near side" for one facing; slices order him among the chair's strips at any turn |
| Its edits to `entity-capabilities.md`, `queries-and-chains.md`, `asset-definitions.md` | Kept, taken into stage 4 |

Stage 1 takes `RestsOn` and `restingDrawKey` from 750 by hand. Stage 4 takes the chair's capability, its `usePose`, and the doc edits from 749 and closes WOR-1482. Both PRs are closed when their stage merges.

## 8. Delivery

Each stage is one PR that leaves the game working and looking no worse. Stages 2 to 8 each depend only on stage 1 unless noted, and may be built in any order.

New code lives in `libs/assets/assets/figure/` (data, pose, geometry; no renderer types beyond `cedar::TessellatedMesh`, which `assets` already links for item views) and in `libs/world-view/world/rendering/` (the per-entity cache and the stream records). `sim` gets components and `creaturePose` only.

### Stage 1: a skeleton colonist, replacing the old art

A colonist stands, walks, works, and sleeps on the ground or in a bed at any turn, with the base body, the Bun hair, the content face, and the Settler outfit. Every colonist looks the same, as they do today.

**Work packages**, which touch no file in common and can be built by separate agents:

- **A. Data.** Create `figure/FigureDef.h` (the structs), `figure/FigureLoader.cpp/.h` (parse `<figure>`, `<Skeleton>`, `<Body>`, `<Clips>`, `<Face>`, `<Hair>`, and the `garment` type; validation into the registry's report), `figure/FigureLoader.test.cpp`, and `figure/Figure.test.h` (the shipped human, loaded for the figure tests and the bench). Create `Human/skeleton.xml`, `body.xml`, `clips.xml` (stand, walk, work, workAtSurface, sleep), `face.xml`, `hair.xml` (Bun), and `assets/world/garments/Shirt`, `Trousers`, `Shoes`. Change `AssetDefinition.h` (the two types, the figure fields), `AssetRegistry.cpp` (dispatch to the loader), `CreatureConfigFiles.cpp/.test.cpp` (skip files named in `<figure>`), `AssetValidator.cpp` (the two type names), `TreeDefSchema.cpp` (a figure's detail levels are its own). Built. The Human def stays `simple` with its sprite fields and carries `<figure>` beside them (4.1), so the game draws the old colonist until D.
- **B. Pose and geometry.** Create `ViewProjection.h`, `figure/FigureBody.cpp/.h` (4.3, 4.4), `figure/FigurePose.cpp/.h` (5.2, 5.3), `figure/FigureLoft.cpp/.h` (5.4, 5.5), `figure/FigureHead.cpp/.h` (5.6), `figure/FigureOrder.cpp/.h` (5.8), `figure/FigureMesh.cpp/.h` (5.7, 5.13; returns mesh, outline hulls, crown), each with a test file, and `figure/FigureMesh.bench.cpp`. Lift `appendConvexFill` and `shaded` out of `ItemView.cpp` into a shared header. Tests hold: the base human's lengths and sections (the tables in 4.3 and 4.4); a joint's height unchanged by the reach rule and its ground distance times 0.8; a lying figure true; no order loop over the walk at 24 turns; `strength` 1 facing and 0 away and lying; a mesh under 65,535 vertices at every level; a node tagged for a level absent below it and present at it; a tessellation list of the wrong length a load error; the walk's planted foot still. Built. The signature D builds on is `buildFigureMesh(const FigureMeshArgs&)` in `figure/FigureMesh.h`.
- **C. Sim.** Change `CreaturePose.h/.cpp` (4.12) and `CreaturePose.test.cpp` (extend: the bed gives a turn and a `RestsOn` with the mattress top; a work target with no `usePose` gives a turn toward it), `AnimationState.h` (the eased turn), `PartsAsset.cpp/.test.cpp` (`facing`, `on`, `hands`; `turns` removed), `StrawBed.xml`, `SleepingSpot.xml`, `Workbench.xml`.
- **D. Drawing.** Create `world-view/.../FigureDrawing.cpp/.h` (key, cache, records, counters) with a test. Change `DynamicEntityRenderSystem.cpp/.test.cpp` (a figure def goes to `FigureDrawing`; the walk-phase tests at `:372-387` move to it), `EntitySprite.h`, `WorldDepthSort.cpp/.test.cpp` (`:85`, the colonist's key is his origin), `InstancedEntityRenderer.cpp` (emit a figure mesh), `TemplateBounds.h`. Flip `Human.xml` to `<assetType>figure</assetType>` and delete its `svgPath`, `motion`, and `worldHeight`, the four facing defs, the five SVGs, `biped.motion.xml`, and `HumanDirectionalAssets.test.cpp`; then make a `<figure>` on a def of another type a load error. Depends on B's `FigureMesh.h` signature.
- **E. Readers.** Built. `FigureDrawing` answers for a figure as drawn (5.11), and `SelectionSystem.cpp/.test.cpp` and `EpisodeMarkers.cpp/.test.cpp` ask it. `figure/FigureLook.h` is the one look a figure has until stage 2 (the def's base body in its first outfit), shared by the game and the asset manager. `AssetRegistry::buildMeshes` gives a figure def its mesh standing, facing the viewer (turn 0, where this section first had 30), from the front since stage 8, and a garment def the figure it fits wearing it, so thumbnails draw them as any asset. The clip preview this stage put in the detail pane, and a garment's preview, are stage 8's now.

**Docs.** Narrow `creature-motion.md` to animals. Update `docs/public/data/asset-definitions.md` (`usePose`, the `figure` and `garment` types) and add `docs/public/data/figures.md` and `garments.md`. A dev log entry.

**Scenario 36** is rewritten: the asset manager shows `Human` with clips stand, walk, work, sleep and no facing rows; in the game he strides the way he walks at eight headings, with no snap between them; he faces the bush he harvests and one arm swings; he lies on the ground and on the Straw Bed with his head at the head end at turns 0, 90, 135, 180, and 270; the outline follows his limbs; a click on a raised arm selects him; the marker sits above his head standing and lying. Scenarios 22, 25 (steps 16 and 17), and 32 are run unchanged.

**Looks to judge**, on one labelled sheet: the figure at each detail level at that level's zoom, beside today's colonist at the same zoom; the walk in motion at 2 m/s (open question 1).

### Stage 2: the body generator

Built. Every colonist gets a rolled body, skin, and hair colour. `ecs/components/Body.h` and `ecs/figure/BodyRoll.cpp/.h/.test.cpp` in sim (same seed, same body; every draw inside its range). `body.xml` holds the ranges and palettes, `GameScene::spawnColonist` rolls, `FigureDrawing` reads `Body` into the key, `/api/dev/colonist` takes body parameters while the colonists view reports each body. Hair stays Bun for everyone until stage 5. With a body each the mesh table holds N times what it did, so a kept mesh is packed to under two fifths of its bytes, the nearest level's steps are a quarter of what they were, and the bound is 256 MiB (5.1, 5.14); a pinned figure leans until his hands reach (5.3). What reads a figure's size already read it from the figure as drawn (the outline and click shape, the crown a marker stands on, the sleeper a cover is spread over), so each follows the body with no change of its own. Sight is not the body's: every colonist's eye is at the one `kEyeHeightMm`, and a colonist blocks sight as the base body's height does.

Scenario `39-colonist-bodies.md`: spawn six colonists; they differ in height, build, and skin; the tallest and shortest stand beside a wall of known height and read right; each one walks, works, and sleeps; a relaunch gives the same six.

### Stage 3: garments and outfits

Built. The seven garment defs; `figure/FigureGarments.cpp/.h/.test.cpp` (the hang, cap, pack, helmet, and the decals of any layer, which moved there from `FigureMesh.cpp`); `FigureLoft` stacks any number of layers a bone and carries shells; `FigureHead` draws a helmet's cover; `FigureMesh` draws the pack and the hang as parts of their own. `Human.xml` has the six outfits and a `<wardrobe>` (4.8), which this stage added: `ecs::rollWorn` (`ecs/figure/WornRoll.cpp/.h/.test.cpp`) rolls an `ecs::WornLooks` from it after the body in `GameScene::spawnColonist` (the garments are items since 2026-12-23, [Worn](../physical-stack-inventory.md#worn)). `FigureDrawing` keys a mesh by the person, a body in an outfit (5.1). `/api/dev/wear?colonist=<id>&outfit=<name>` dresses a colonist in an outfit as its def writes it, the colonists view lists `worn` (each garment, its material, and its colours), and the Equipped tab lists what is worn, outermost first, where it had six empty slots. A pack is not worn lying down (5.16). The plan as it was written:

Create the remaining garment defs (Underclothes, Boots, LongCoat, PaddedJacket, Breastplate, Helmet, Backpack), `figure/FigureGarments.cpp/.h/.test.cpp` (hang, cap, pack, shell, cover, decals; any order of the garments on the lean, heavy, and brawny extremes leaves no layer inside another), `ecs/components/Worn.h`. Change `FigureLoft.cpp` (layers beyond one per bone), `Human.xml` (the six outfits), `GameScene.cpp` (a rolled starting outfit and colours), `GearTabView.cpp` (lists what is worn; stage 8 deleted its fixed silhouette). Touches `FigureLoft` and `FigureHead` (the helmet cover), so it does not run beside stage 5.

Scenario 39 gains: `/api/dev/wear?colonist=<id>&outfit=<name>` puts each outfit on a lean and a heavy colonist; nothing shows through; the coat's skirt holds both legs through a walk; the backpack reads from behind.

### Stage 4: sitting on chairs

Absorbs WOR-1482 (colonist sitting). Built: `figure/FigureSlices.cpp/.h/.test.cpp` (5.9; a seated figure at 24 turns gives slices in strip order, facing away has his trunk before the back rail's strip and facing the viewer after it, and the heaviest sitter fits one mesh), `clips.xml` (`sit`), `FigurePose.cpp` (the seated pin, feet on the ground for every body), `FigureDrawing.cpp` (a record a slice), `InstancedEntityRenderer.cpp` (a record draws its slice's run), `SelectionSystem.cpp` (an outline piece a slice), `Chair.xml` (the capability and `usePose` from PR 749, the seat raised to 0.34 m, and the back stood 6 cm clear of the seat), and the docs 749 edited. A pack is put by to sit (5.16). The eat step's use claim, the `place_to_eat` query, and `creaturePose` were on main already and needed no change: a colonist with a chair he has seen in reach sits on it to eat.

New scenario `40-colonists-sit.md`: he eats seated at chair turns 0, 35, 150, and 250; he is behind the back rail when it is toward the viewer and in front of it otherwise; his feet are on the ground; he stands and walks off.

### Stage 5: hair styles, beards, and the helmet's edge

Built. `hair.xml` holds seven styles and the two beards (4.5, 4.6); `FigureHead.cpp/.h/.test.cpp` the masses, the fall, the marks, beards, `partDrop`, and each style's size at every level; `FigureMesh.cpp` draws joined and blended masses and lofts the fall as a part; `FigureOrder.cpp` has the fall's rule (5.8); `BodyRoll.cpp` rolls style and beard in `rollHair`, after the clothes, so a seed's body, skin, hair colour, and clothes did not move (4.3). `/api/dev/colonist` takes `hairStyle`, `beard`, and `turn`, and the colonists view reports the first two.

All seven styles and both beards are in the roll. The Bob, the Crest, and beards were the approved look's known defects, and each was changed until it read at turns 0, 30, 60, 90, 135, 180, 270, and 300 at 160 px/m: the bob's edge and its mass's rim (4.5), the crest's masses and the shaved sides under it, and the beard's band (4.6).

Scenario 39 gained: twelve colonists from behind are told apart by hair; each style at turns 0, 60, 90, 135, 180; the beards at 0, 30, 60, 90; a helmet hides the hair it covers; hair lying down and seated.

### Stage 6: moods as posture

Built. `clips.xml` holds the five postures and `Human.xml` the `<postures>` table (4.10); `face.xml` all six expressions, and `FigureHead.cpp` their eyes and mouths (4.6); `FigureLoader.cpp` reads and checks them; `FigurePose.cpp/.h/.test.cpp` lays a posture over a clip (`layPosture`); `libs/sim/ecs/systems/PostureSystem.cpp/.h` settles each creature's `ecs::Posture` a tick, with `libs/sim/ecs/figure/MoodPosture.cpp/.h/.test.cpp` picking from the table; `WorkConfig.cpp` checks the table's bands against `mood.xml`; `FigureDrawing.cpp` has the posture in the key (5.1, 5.14). `/api/dev/mood` sets a colonist's mood and `/api/dev/posture` forces a posture, and the colonists view reports `posture` and `postureForced`.

Scenario 32 gained: at the default zoom a colonist in an episode reads as upset from his stance alone, before the marker is looked for; zoomed in, his face matches; the stances of the other bands; a mood at a band's edge does not flip the stance.

### Stage 7: carrying

Built. `clips.xml` holds `carry` and `hold` (4.9); `FigureLoader.cpp` reads `hands="holding"` and `FigurePose.cpp` draws such arms at their true reach (5.3); `FigureOrder.cpp/.test.cpp` hold the carried rules (`orderCarried`, 5.8); `FigureMesh.cpp` places the thing and cuts the mesh about it (4.11), and `FigurePackedMesh` keeps the cut; `FigureDrawing.cpp` finds what he carries, keys its box, and writes the records, and answers a click on it (5.11); `InstancedEntityRenderer.cpp` draws the two runs; `DynamicEntityRenderSystem.cpp`'s skip is "drawn by its carrier".

Departing from the plan above: the thing is its own records between two runs of the mesh and not a part in it (4.11, 5.14); `hold` was added for standing; the rules are against the whole trunk (5.8); packaged furniture is the item itself, drawn from its own parts at the size that fits, standing on the Packaging Crate, a pallet with corner posts that hides none of it, both drawn by their strip layouts at one turn on the ground and in his arms alike (a closed crate that turned was built first and rejected, since it hid what was in it); what he has and does not hold stands on the ground by him (4.11).

Scenario 01 (craft an axe and a box) gained steps: the packaged Storage Box is seen as a Storage Box on its pallet, and it turns with the colonist who hauls it, before his chest from the front and under him from behind.

### Stage 8: the asset manager's figure preview

Built. `apps/asset-manager/FigurePreview.cpp/.h` is the detail pane of a figure def: clip, posture, outfit, hair style, and beard pickers, a turn slider, a slider for each of the eight numbers `ecs::rollBody` rolls over what the def can roll (a number it rolls one value of is shown with no slider), the detail level, the skeleton as true joints and as drawn joints, which view he is seen in (Front, which it opens on, or In game), and what the mesh is (triangles, vertices, slices, order loops: the shown step's until the clip has played through once, then the most over the clip). `AssetDetailView.cpp` shows it and keeps the picks when another asset is selected and when Reload is clicked; a pick the new data has no name for goes back to the def's own. The figure branch of `AssetThumbnail` is gone.

A garment def's page is the same panel, on the figure the garment `fits`, wearing it over that figure's `under` outfit (4.8), with no outfit to pick. Its picks are kept apart from the figure's, so a garment opens standing, from the front, whatever the figure was left at. The picture of a figure or a garment in the list is from the front as well: from above, the head hides most of what is worn.

What it shows is `world-view/.../FigureStage.cpp/.h/.test.cpp`, which has no ui in it: the options each picker lists, read from the def, so a clip, posture, outfit, or style added in XML is listed with no change of code; the picks and how they settle on a def; and the staging, from picks to a `FigureKey` and what stands by him. It draws by the game's own path: `FigureKey.cpp/.h`, taken out of `FigureDrawing.cpp`, has the key, its steps, the look, and the build.

- **Clips that need something.** `sit` is shown in the first seat by name and `workAtSurface` at the first surface, found by the `<usePose>` that plays the clip, and `carry` and `hold` with the first piece of packaged furniture on its crate, all turning with him. `sleep` is on the ground, about his hips. With no such item in the data the figure is shown alone. So he is in the front view, in the pose the item gives him (5.17), and the panel names the item and says it is drawn in the in-game view only.
- **One scale.** The stage fits the largest body the def rolls, over every turn and the clip's cycle in the posture picked, so he does not change size as he turns or as a slider moves. Another clip, posture, or view fits again. It is measured in the def's first outfit and the base body's hair, with a margin for the others: a test holds every shipped outfit and style on that body, standing and facing the viewer.
- **When it builds.** A step of the cycle is built when it is first shown and kept until a pick changes, so nothing is built while nothing changes, and a clip that has played round once is not built again.

`EquippedTabView.cpp` draws the colonist's own figure where its fixed silhouette was: his `ecs::Body` and what he wears, from the front (5.17), standing, facing the viewer, in no posture and with nothing in his arms, by the same staging, built when he or what he wears changes. One scale for every colonist, so a tall one is taller there. The garment worn on the back, a pack or a cape, is not in its Worn list: the Inventory tab has it, over what is in the pack.

Two faults of earlier stages showed at this size and are fixed for the game too: scalp at the crown of a style whose cover met the head's edge between two quads (5.6), and a line one pixel wide down a sitter where a chair's strip ran past his cut (5.9).

Scenario 06 has the figure steps, scenario 36's asset manager steps go by the new controls, and scenario 39's Equipped tab step looks at the figure.

## 9. Known defects carried from the approved look

These are open work, each to be fixed or accepted in the stage named.

| Defect | Stage |
|---|---|
| A dark full beard is one dark shape under the eyes at the closest zooms: no line parts it from a dark collar, and its mouth is a small light mark | not planned |
| A helmet over a bob hides all of the hair, where a real bob would show at the nape | not planned; a mass cut at the helmet's edge is the fix |
| Hair does not spread on a pillow or the ground: a sleeper's long hair lies under him as it hangs when he stands | not planned |
| At the default zoom (24 px/m) a head is about 8 px across, so a style reads there by its colour and outline (a crest's ridge, a bun, long hair's fall) and not its lines | accepted, as open question 3 |
| A sitter's pack is gone from his back and nowhere to be seen (5.16); a sleeper's too | when garments are items |
| Someone standing beside a sitter's knees, between his feet and his chair's front, is drawn under the sitter's trunk and arms as well as his legs: all of him that is after the whole chair has one key | not planned; a slice a limb would be the fix |
| On a lean sitter in a long coat a sliver of his trousers shows at the belt, between the coat's trunk and the skirt over his lap | not planned |
| From behind (chair turns near 180), the skirt of a tall sitter's coat over his lap shows as a block above his head | not planned; it is where the view puts his lap |
| Seen from the front (chair turns near 0), a sitter covers nearly all of his chair: a small seat under a big-headed person, and he can read as crouching | not planned; it is what the view shows |
| Sitting down and getting up are instant, and he moves from where he stood to the seat in one frame | not planned; as any pose change |
| Ball pauldrons look like balls: left as they are in stage 3, where they read as shoulder armour at the play zooms and as balls close in. A shaped plate wants a cap kind of its own | not planned |
| A coat's skirt is a second tier wider than the trunk above it, so from the front the coat reads as a short jacket over a bell and not one long line | not planned; a top ring that follows the trunk's own shape down past the belt is the fix |
| Seen from the front, the shade down the right of the trunk narrows in toward the crotch and the thigh's own shade starts outside it, so a lit wedge lies between them | not planned; one tone over the trunk and thighs together is the fix |
| Seen from the front his hands are mittens with no thumb, and in profile his nose is a round lump that overlaps his eye. Both are the game's parts, too small to tell there | not planned |
| The enlarged head makes a figure stand taller than its stated height | accepted, or 2 |
| 7 of 432 sit, lie, and carry cases had a part-order loop on the approved look | 4, 7: none carrying as built (5.8) |
| A carried crate's deck is as wide as its carrier is tall on the screen: from the front it hides him from the waist down, and from behind it shows past him | accepted, or a smaller pallet (open question 9) |
| An item too big for the crate is drawn smaller on it than it is installed: the Shelf at 0.6, the Workbench and the Loom at 0.468, the Straw Bed at 0.422. It grows to its size when it is set up | accepted, or a pallet that follows the item (open question 9) |
| What a seated colonist has in both arms is drawn before him without looking for a wall or furniture there, so it can be drawn into one | not planned |
| `AnimationState::clip` names `carry` or `hold` only while the carrier is in view; out of view it is `walk` or `stand`. Nothing saves it or decides by it, so only the phase he comes back into view at differs | not planned |
| The hands on a carried thing are mostly not seen, and nothing is drawn in one hand | not planned |
| Walking with a thing and without are two clips with their own phase, so the legs jump a step as he picks up or puts down | not planned; as any pose change |
| With both arms full a standing colonist holds it whatever he is doing, so work done with full arms shows no work motion | not planned |
| A crate on the ground stands at turn 0 whatever turn it was carried at, so it squares up as it is set down; the sim keeps no turn for a packaged thing | not planned |
| The shin's drawn length varies up to 16% through the walk (the reach rule shortens a swinging shin: 0.308 to 0.368 m on the base human) | 1 |
| A planted foot drifts 3 to 5 cm a step | 1 |
| The walk was watched in stage 1 as strips of stills only (no leg pops seen); foot drift and shin length were not measured in the game | 2 |
| From 48 px/m in, a crowd walking every way asks for more meshes than the one a frame builds, so most walkers' legs move in fewer steps than the walk has, for as long as they keep turning (5.14) | not planned; a mesh posed on the GPU from one a body, or built off the frame's thread ahead of the walker |
| At the default zoom `tired` reads from the front and the side; from straight behind it is the narrow shoulders and sunk head only, the weakest of its views. `upset` reads by its elbows from the front and back and less from the side; `hurt` reads as a crouch | accepted |
| Over a load in the arms, work at a surface, and a seat a posture is the lean, the head, and the face only, so at the default zoom the mood of a carrier, a worker, or a sitter is hard to tell | accepted: the limbs are the clip's |
| With the head pitched forward (`tired`, `hurt`, and anyone leaning over a surface) the mouth is at or past the head's lower edge and is mostly not seen; the brows and eyes carry the face | not planned; it is where the view puts a lowered face |
| A change of posture is instant, as any pose change | not planned |
| A pose change (stand to walk, walk to work) is instant | not planned; a short blend of channel values is the fix if it reads badly |

## 10. Open questions

1. **Colonists walk at 2 metres a second, and the approved walk takes small steps** (about 0.6 m for two steps on the base person). At that speed the legs would cycle more than three times a second. Should the steps get bigger, or the colonists slower? Recommended: bigger steps (roughly double the leg swing, about two cycles a second), looked at in motion before stage 1 merges; walking speed stays.
2. **The Wooden Chair's seat was 0.26 m off the ground**, about shin height on these people. Settled in stage 4 as recommended: the seat is 0.34 m up, and every body's feet are on the ground (5.3).
3. **At the normal zoom a colonist is about 20 pixels tall**, a quarter of the size the look was approved at. Faces cannot show at that size; they appear as the player zooms in. Is that acceptable, with mood read from stance at the normal zoom? Recommended: yes, and no change to the zoom range.
4. **The deer stays hand-drawn** for now. Whether animals ever move to a skeleton is undecided (section 6) and no stage here plans it.
5. **Should the crew-picking screen and the colonist panels show the person** (today they show a disc with initials)? If yes, a person's body is decided when the crew is picked, not when they land. Recommended: yes, as a head-and-shoulders picture, after hair styles are in.
6. **Which moods get which stance?** Built in stage 6 as recommended: content when mood is fine, tired when low or very low, hurt when collapsing, upset during a low-mood episode (4.10). The joyful stance (arms up) shows for a moment after a thought that delighted him.
7. **Two hair styles (the bob and the crest) and beards seen at an angle did not look right.** Settled in stage 5 by fixing them: all seven styles and both beards are rolled (section 8). A style is kept out of the roll by `weight="0"` in `hair.xml`, should one be judged not to read after all.
8. **Should colonists cast a soft shadow on the ground?** Nothing in the game does today, furniture included. Recommended: not for colonists alone; decide it for furniture and colonists together, later.
9. **Which carried things show?** Built in stage 7 as recommended: what is hauled in both arms (crafted furniture on its crate, an armful of Wood, a Carcass) is drawn against the chest and turns with him; things held in one hand, on the belt, or in the pack are not drawn (4.11). Settled since: packaged furniture shows the item, and the crate is a pallet under it. Still open: whether the one fixed pallet should follow a long item's proportions so a Workbench or a Straw Bed is drawn larger (a pallet of its own per item, with its own layouts and one more carried box a size), and whether the pallet should be smaller in a colonist's arms than on the ground.
