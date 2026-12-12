# Walls with height: technical design

**Epic:** WOR-1226 (Walls with height: the short-wall look, plus full-height and roofed view toggles)
**Design spec:** [Wall look](../../design/game-systems/world/wall-look.md)

How a built wall is drawn as a prism in the planometric oblique view: where its values live, how its outline, cap, faces, notches, and openings are computed from the wall geometry construction already has, how the result is kept so nothing is rebuilt at rest, how it is drawn through the placed-item draw path, how it enters the Y-sorted stream as depth strips, the view setting, the indoor height rule, what later work adds, the order to build it in, and its tests. Section 17 is a built foundation's step and floor, which share the walls' config, tone, outline, detail levels, and view caching. What a wall looks like is the design spec's; where the two differ, the design spec is right. The design states these slices do not deliver (the roofs view, the cap's wall-top pattern, the construction visuals, shadows, the enclosed tint, door state, the hidden-colonist reveal) are listed in section 13, so a builder does not read the two-state view or the flat-coloured cap as a mismatch to fix.

## 1. What exists

The code a builder changes, as it stands.

| Area | What there is |
|---|---|
| Wall topology | `construction::ConstructionWorld` (`libs/sim/construction/ConstructionWorld.h`): vertices, `WallSegment` (`material`, `thicknessPreset` by name, `state` Blueprint or Built, `entity`), `Opening` (`segment`, `t`, `type`, `material`, `state`, `entity`; no thickness). Integer millimetres. `version()` moves on every change, state and entity wiring included. `splitSegmentAt` re-attaches a split segment's openings by changing their `segment` and `t` in place (`ConstructionWorld.cpp:385-391`). No save format exists; records are POD by design (building-construction D4) |
| Band and junction geometry | `libs/geometry/offset/WallOffset.h`: `resolveWallBands(segments, kDefaultMiterLimit)` (trimmed bands and junction polygons; `kDefaultMiterLimit` is 4.0 times the larger half thickness, and squares off a junction whose mitre would pass it), `connectedWallGraphs`, `wallSpans`, and `wallPiecesAndOutline(segments, gaps, bands)`: per segment its pieces cut at `gaps`, and the joined outline as closed loops of `OutlineEdge {from, to, index}` with the wall on each edge's left (outer loops counter-clockwise, a closed room's inside clockwise), no seam where a piece meets a junction, two rings' corners up to 3 mm apart joined at the lower point. With no gaps the outline is the uncut footprint's |
| Openings in the geometry | `libs/sim/construction/OpeningGeometry.h`: `halfThicknessMm(wall)`, `openingRange`, `openingFootprint` (the wall-thickness rectangle over the opening's clear width), `openingGaps`, `openingGapsBySegment` |
| Construction config | `assets::ConstructionRegistry` and `assets::ConfigValidator::validateConstruction` (`libs/assets/assets/`). `assets/config/construction/materials.xml`: wall presets per material (`ThicknessPreset`: Light 0.15, Standard 0.20, Heavy 0.30 m, with `thicknessMm` and `halfThicknessMm`); `<Opening><Type>` Door 0.9 m and Window 0.6 m wide (`OpeningTypeDef`: `widthMeters`, `pathable`, `transparentToSight`, `costItems`, `workUnits`; no sill, head, or thickness). `constraints.xml` (`ConstraintConfig`), `rendering.xml` (`RenderingConfig`: `WallStyle`, `OpeningStyle`, `FoundationStyle`, `PreviewStyle`, `ItemOverlayStyle`) |
| Wall drawing | Built walls: `worldview::WallViews` (`libs/world-view/world/rendering/WallViews.h`), a member of `EntityRenderer`, keeps each wall graph's shape (`construction::wallGraphShapes`, `WallShape.h`) against `ConstructionWorld::version()` and the view config revision, and its view (`buildWallView`, `WallView.h`) against the shape, the region steps, the lift, the level, and both config revisions; views are uploaded lazily, one instanced mesh a chunk, and synced by `EntityRenderer::syncWalls` before the committed pass and drawn by `EntityRenderer::drawWalls` after its flush. A built segment stands at its full height, as a prism or, where it is too narrow on the screen for one, as a line (7.5), and every other segment is flat (step 0). Flat walls: `CommittedGeometryCache` (`apps/world-sim/scenes/game/world/construction/`) tessellates each unbuilt segment's pieces (cut at its openings) and the junctions it owns once per `version()` or rendering revision change, from `wallRegionOutlines` with gaps only on unbuilt segments, and `DrawingSystem::renderCommittedWalls` draws them at the build progress alpha with their outline; a rejected graph draws its centrelines. `OpeningGeom` holds only openings on flat walls and rejected graphs; an opening on a built wall draws in the wall view, an unbuilt one there as a ghost at `ghostAlpha` |
| Pass order | `GameScene::render`: terrain; `EntityRenderer::drawFloors` (built foundations: their floors, joints, and step faces, section 17); `DrawingSystem::renderCommitted` and `Primitives::flush()` (unbuilt foundations, flat walls, their openings); `EntityRenderer::drawWalls` (built walls, their openings); `EntityRenderer::render`, which draws baked short flora and groundcover first and then the Y-sorted uprights; the player visibility cover; `renderPreview` (returns at once with no drawing tool active) and the overlays. Walls are under every upright, and under short flora and groundcover, because they draw before that pass. [World depth sorting](./world-depth-sorting.md) records the choice |
| The projection, outline, strips | [Rotatable placed items](./rotatable-placed-items.md): `assets/config/rendering/view.xml` into `assets::ViewConfig` through `GameViewConfig`, changed live by `/api/dev/view-config` (`assets::reloadViewConfig`, `AssetBootstrap.h`). `heightRatio` 0.35, `light` 315 degrees, `faceTone` reference azimuth 315 with anchors 90 0.44, 135 0.44, 180 0.56, 270 0.88, `partOutline` #33241A 0.03 m, top 0.025 m at 0.8. `assets::faceTone` (`FaceTone.h`, read by `visibleFaces`, whose `face.shade` also sets a drawn face's art brightness). The strip cutter is file-local in `ItemView.cpp` and reads items: `colliderEdges` takes an `AssetDefinition` (`:501`); `cellsOf`, `runsOf`, `stripsOf` (`:659-814`) make strips only for intervals holding part cells and size them from part footprints and `topMeters * heightRatio` |
| The stream | `assets::Upright`, `WorldDepthGather` (`libs/assets/assets/placement/WorldDepthSort.h`); `InstancedEntityRenderer::emitSorted`, `RunPlanner`, `ItemViewIndex`, `LevelBuilder` (`libs/world-view/world/rendering/`). A parts item's strip is an upright with an `itemLayout` pointer and a `strip` index, drawn with `Primitives::drawInstanced(handle, instances, count, camera, {first, count})` over a GPU-resident view. `kUploadVertexBudget`, `kEvictAfterFrames`, and the frame's `UploadBudget` are in `RenderBudgets.h`; a view holds at most `kMaxViewVertices` (65,535, `ItemView.h:111`). `LevelBuilder` hands its build function the key alone (`LevelBuilder.h:36`) |
| Detail levels | `assets/DetailLevels.h`: `detailLevelFor` picks the highest level at or below the density; `kReferencePixelsPerMeter` 24; `kMaxDetailLevels` 8. The camera is 8 px a metre times zoom (`world::kZoomLevels`, 0.25 to 20, default zoom 3, 24 px a metre) |
| Rooms | `construction::detectRooms` (built walls only) and `ecs::RoomDetectionSystem::rooms()` (ring and holes); openings never break a room. The enclosed tint the building-construction architecture describes (`RoomFillCache`, `RoomShadeRenderer`) is not in the code |
| Placement | `PlacementSystem::refusalAt`; `construction::bodyRefusal`, `clearanceRefusal`, and `PlacementRefusal` (`libs/sim/construction/ItemClearance.h`). An item taller than a wall is refused inside a room: `construction::indoorHeightRefusal` (section 12) |
| Tools and HUD | Build menu entries Foundation, Wall, Door, Window (`GameplayBar.cpp:59-66`) call `activateWallTool` and `activateOpeningTool("Door")` or `("Window")` (`GameScene.cpp:283-291`): the menu entry picks the opening type. `ConstructionConfigStrip` shows material cards and, in wall mode, thickness cards (`setThicknessPresets`, `onThicknessSelected`, filled by `GameUI::showWallThicknesses`); `DrawingSystem` holds `activeThicknessPreset_` ("Standard") and `activeOpeningType_`. The GameplayBar's `rooms_toggle` button calls `GameScene::setRoomOverlayActive` through `onRoomsToggle`. Overlay toggles are per session; `UserSettings` saves only Drawing and Landing settings |
| Opening calls | `ConstructionWorld::addOpening` is called by `DrawingSystem.cpp:1907`, `DrawingSystem::devCommitOpening` (`:1926-1932`), and about 60 tests. `ConstructionValidator::validateOpening` is called by the opening tool, `devOpening`, and `ConstructionValidator.cpp:993,997` |
| Not touched | Everything that reads the plan footprint stays on the uncut footprint: `WallCollisionSystem` and `construction::wallBand` (`WallSides.cpp`), nav (`NavInputBuilder.cpp`), sight (`libs/sim/vision/GeometryIndex.cpp`), the item clearance and wall rules (`ItemClearance.cpp:238,279`), flush-to-wall snapping (`ItemSnap.cpp`), the wall builders' stand points (`BuildActions.cpp:264`), selection, hit-testing, and the drawing tools |

## 2. Units and frames

Plan geometry is integer millimetres (`geometry::Vec2i64`), as `WallOffset` produces it. Meshes are float metres from a wall graph's origin (its footprint's lexicographically smallest vertex), so float error stays small in a large base. Screen positions here are plan metres with `y` down the screen: a point at plan `(x, y)` and height `z` draws at `(x, y - z * wallLift)`.

For a wall region (section 5.6): `height` is its drawn height, `wallLift` the view's (section 3.2), `lift = height * wallLift`. Each outline edge has a taper, `taper = taperFraction * thickness` of the wall its edge belongs to (0.2 of 0.15, 0.20, 0.30 m: 0.03, 0.04, 0.06 m), and a drawn inset, `inset = taper * height / wallHeight`, so a face keeps one slope as the wall rises. The base is the drawn outline (the footprint with any notches), and the cap is the drawn outline inset by `inset` and lifted by `lift`. A Standard wall's cap is 0.12 m wide and its side strips 0.04 m; its south face 0.24 m (5.8 px at 24 px a metre) in the short-wall view and 0.915 m in the full-height views. At the default zoom, 24 px a metre, the side strips would be 0.96 px, so they are held at one pixel and the cap is 2.8 px (section 7.5).

## 3. Data and config

Every number and colour that shapes how a wall looks is a config key, and every key a wall adds is in the table of section 3.5, which gives its file, default, range, what it changes on screen, and whether a reload applies it. Section 3.6 says how a running game picks a change up. The rules every key here follows:

- A look value is a config key, never a `k` constant in code. `k` constants are for structure only: index and vertex limits, chunk headroom, millimetre tolerances.
- One key per value. A value that follows from others is computed, never stored: the cap's width (`thickness * (1 - 2 * taperFraction)`), a side strip's turn angle, a face's width, the drawn inset of a rising wall, the number of height steps (`wallHeightMeters / heightStepMeters`). The full-height view's lift is the placed items' `heightRatio` and has no key of its own: the design ties full-height walls to placed items on purpose, and tuning them apart would need a new key.
- Keys are grouped by what they tune, in whole words, with units in the name as the neighbouring keys write them (`...Meters`, `...Degrees`, `...Pixels`, `...Fraction`), or in the element they sit in where the file already does that (`heightRatio`, `lighten`).
- Every key has a range its loader checks. A view config key out of range is refused by `readViewConfig` with a problem in the reader's own form, naming the file, the element, and the attribute (`taperFraction must be above 0 and at most 0.45, got "0.6"`), and the running config stays. A construction key out of range is an error from `ConfigValidator::validateConstruction` naming the key, and the game does not start (the loading scene shows the errors, scenario 19).
- A value walls and placed items share is read through one accessor, `assets::GameViewConfig::Get().config()`: the tone through `assets::faceTone`, the outline through `ViewConfig`'s outline fields and `outlineHalfWidthMeters()`, the depth strip keys, and `heightRatio`. Construction values are read through `assets::ConstructionRegistry::Get()`. Nothing keeps a copy.

### 3.1 Wall height

`assets/config/construction/constraints.xml` gains `wallHeightMeters`, read by `ConstructionRegistry::loadConstraints` into `ConstraintConfig::wallHeightMeters` and `wallHeightMm`. The wall views and the indoor height rule (section 12) read this one value.

### 3.2 The view config

`assets/config/rendering/view.xml`:

```xml
<light azimuthDegrees="315"/>
<!-- Tone of a side face by the plan bearing of its outward normal (degrees clockwise from north),
     written for the light at referenceAzimuthDegrees and turned with the light. Linear between
     neighbouring anchors; a bearing before the first anchor or after the last takes that anchor's
     tone. Wall faces and placed-item sides alike. -->
<faceTone referenceAzimuthDegrees="315">
  <anchor bearingDegrees="90" tone="0.44"/>
  <anchor bearingDegrees="135" tone="0.44"/>
  <anchor bearingDegrees="180" tone="0.56"/>
  <anchor bearingDegrees="270" tone="0.88"/>
</faceTone>
<!-- Walls. shortLift is the short-wall view's lift per metre of height; the full-height view uses
     heightRatio. taperFraction is per side, of the wall's thickness. The pixel values are screen
     pixels; detailLevels are screen densities in px a metre. -->
<walls shortLift="0.08" taperFraction="0.2" heightStepMeters="0.05"
       faceMinimumPixels="1" capMinimumPixels="1" strokeMinimumPixels="1" notchMinimumPixels="2"
       lineOutlineMix="0.45" strokeWallFraction="0.11" strokeThinBelowPixelsPerMeter="24"
       detailLevels="2, 4, 8, 16, 24, 48, 96, 160"/>
<!-- Fractions of the cap's width: the line's width, and how far its centre is in from the edge. -->
<wallHighlight widthFraction="0.25" insetFraction="0.3" lighten="0.18"/>
```

`<sideShading>` and `light elevationDegrees` go, with `ViewConfig::ambient`, `diffuse`, `wrap`, and `lightElevationDegrees`. `ViewConfig` gains `toneReferenceAzimuthDegrees`, `std::vector<ToneAnchor> toneAnchors` (`bearingDegrees`, `tone`), and a `WallLook walls` group (`shortLift`, `taperFraction`, `heightStepMeters`, `faceMinimumPixels`, `capMinimumPixels`, `strokeMinimumPixels`, `lineOutlineMix`, `strokeWallFraction`, `strokeThinBelowPixelsPerMeter`, `notchMinimumPixels`, `detailLevels`, `highlightWidthFraction`, `highlightInsetFraction`, `highlightLighten`). Anchors are a list so one can be added or its bearing moved without code. `readViewConfig` takes the elements in `onlyChildren` and `onlyAttributes` (`ViewConfig.cpp:89-103`) with the ranges of section 3.5; `differences()` names every new key as taken live (`kTakenLive`). Each key arrives in the slice of its first reader (section 14).

### 3.3 Openings

`<Opening>` in `materials.xml` gains thickness presets, and each `<Type>` its sill and head:

```xml
<Opening defaultThickness="Regular">
  <!-- Door and window thicknesses, thinnest first; defaultThickness is the tools' and the dev
       verb's default. An opening is centred in its wall and never thicker than it. -->
  <Thickness name="Thin"><thicknessMeters>0.05</thicknessMeters></Thickness>
  <Thickness name="Regular"><thicknessMeters>0.08</thicknessMeters></Thickness>
  <Thickness name="Thick"><thicknessMeters>0.12</thicknessMeters></Thickness>
  <Type name="Door"> ... <sillMeters>0</sillMeters> <headMeters>2.0</headMeters> </Type>
  <Type name="Window"> ... <sillMeters>0.9</sillMeters> <headMeters>2.0</headMeters> </Type>
</Opening>
```

`ConstructionRegistry::loadMaterials` reads `std::vector<OpeningThickness> openingThicknesses` (`name`, `thicknessMeters`, `thicknessMm`, `halfThicknessMm`, file order) with `getOpeningThickness(name)`, `defaultOpeningThickness()`, and `OpeningTypeDef::sillMeters`, `headMeters` with millimetre mirrors, validated as section 3.5 gives. The tool's starting preset and `/api/dev/opening`'s default both read `defaultOpeningThickness()`.

A window's sill top is a horizontal surface and, like the cap, draws in the material's colour unshaded; a door's threshold is the ground. Neither has a tone of its own.

### 3.4 The thickness a placed opening stores

`construction::Opening` gains `std::string thicknessPreset`, resolved against the registry as `WallSegment::thicknessPreset` is. `ConstructionWorld::addOpening(segment, t, type, material, thicknessPreset)` stores it, with no default argument: every call site passes one (the tool, `devCommitOpening`, which gains the parameter, and the tests). A segment split leaves it on the opening, whose record is edited in place. `construction::openingHalfThicknessMm(opening)` resolves it, 0 when unknown. Nav, sight, collision, and selection never read it; they keep `openingFootprint`.

`/api/dev/opening` takes `thickness=<preset>` (default `defaultThickness`) and refuses an unknown preset or one thicker than the wall, with the validator's reason. `/api/state?what=construction` reports each opening's `thicknessPreset` and `thicknessMeters`. A save format, when one is written, carries the field with the rest of the record.

### 3.5 Tunables

What can be changed when a wall looks wrong, roughly in the order a person reaches for it. Files: `view.xml` is `assets/config/rendering/view.xml`; `rendering.xml`, `materials.xml`, and `constraints.xml` are in `assets/config/construction/`. "Live" means `/api/dev/view-config` applies it to a running game (section 3.6) and says what is rebuilt; "new game" means a new game (`control?action=reload`) or a restart; "restart" means a restart of the game only. Existing keys walls read are marked (existing).

| File | Key | Default | Unit | Valid range | What it changes on screen | Reload | Slice |
|---|---|---|---|---|---|---|---|
| view.xml | `walls shortLift` | 0.08 | screen m per m of height | above 0, at most `heightRatio` | How far walls rise in the short-wall view | Live: wall views, strip boxes | 14.4 |
| view.xml | `heightRatio` (existing) | 0.35 | screen m per m of height | above 0, at most 2 | How far full-height walls and every placed item rise; they move together by design | Live: wall views, strip boxes, item views | existing |
| constraints.xml | `wallHeightMeters` | 2.5 | m | above the highest opening head, at most 10 | Every wall's height, so its lift in both views; the most an item indoors may stand | New game | 14.4 |
| view.xml | `walls taperFraction` | 0.2 | fraction of the wall's thickness, a side | above 0, at most 0.45 (at 0.5 the two insets meet and the cap has no width; 0.45 leaves a tenth of the thickness, and section 5.3 relies on it) | How much narrower the cap is than the base; the side strips' width | Live: wall views | 14.4 |
| view.xml | `faceTone anchor bearingDegrees`, `tone` | 90 0.44, 135 0.44, 180 0.56, 270 0.88 | degrees, multiplier | 2 to 16 anchors; bearings 0 to 360, strictly ascending; tones 0 to 1 | How light or dark each side of a wall or item is by the way it faces | Live: wall views, item views | 14.2 |
| view.xml | `faceTone referenceAzimuthDegrees` | 315 | degrees | 0 to 360 | The light the anchors are written for; they turn as `light azimuthDegrees` moves from it | Live: wall views, item views | 14.2 |
| view.xml | `light azimuthDegrees` (existing) | 315 | degrees | 0 to 360 | Where the light comes from: which faces are light, which edges take the highlight | Live: wall views, item views | existing |
| view.xml | `wallHighlight widthFraction` | 0.25 | fraction of the cap's width | above 0; `insetFraction + widthFraction / 2` at most 0.5 | The highlight line's width | Live: wall views | 14.4 |
| view.xml | `wallHighlight insetFraction` | 0.3 | fraction of the cap's width | above 0; as above | How far in from the lit edge the line runs | Live: wall views | 14.4 |
| view.xml | `wallHighlight lighten` | 0.18 | fraction toward white | 0 to 1 | How much lighter the highlight is than the cap | Live: wall views | 14.4 |
| view.xml | `partOutline color` (existing) | #33241A | colour | `#RRGGBB` | The silhouette stroke's colour, walls and items | Live: wall views, item views | existing |
| view.xml | `partOutline widthMeters` (existing) | 0.03 | m | above 0, at most 0.5 | The silhouette stroke's width | Restart (it moves strip edges, rotatable design 10) | existing |
| view.xml | `partOutline topColor` (existing) | #33241A | colour | `#RRGGBB` | The top stroke's colour | Live: wall views, item views | existing |
| view.xml | `partOutline topWidthMeters` (existing) | 0.025 | m | above 0, at most 0.5 | The top stroke's width | Restart | existing |
| view.xml | `partOutline topOpacity` (existing) | 0.8 | opacity | 0 to 1 | The top stroke's opacity | Live: wall views, item views | existing |
| view.xml | `walls faceMinimumPixels` | 1 | screen px | 1 to 16 | The narrowest a face draws: a narrower face is widened to it, and a straight face under it is not drawn (7.5). With `capMinimumPixels` it sets the width under which a wall is a line | Live: wall views, floor views | 14.4 |
| view.xml | `walls capMinimumPixels` | 1 | screen px | 1 to 16 | The narrowest cap kept beside held faces; a wall narrower than it and a held face each side is a line (7.5). At 1 every preset stands at the default zoom; at 2 a Light wall (3.6 px) is a line there | Live: wall views | 14.4 |
| view.xml | `walls strokeMinimumPixels` | 1 | screen px | 1 to 16 | The thinnest a line wall or a highlight draws, and the thinnest a stroke draws at a level of `strokeThinBelowPixelsPerMeter` or more | Live: wall views, floor views | 14.4 |
| view.xml | `walls lineOutlineMix` | 0.45 | fraction of the way to `partOutline color` | 0 to 1 | The colour of a line wall (7.5) and of a floor's edge at a level with no step face (17.8): the material's colour this far toward the outline's. 0 is the material's own colour, 1 the outline's | Live: wall views, floor views | 14.5 |
| view.xml | `walls strokeWallFraction` | 0.11 | fraction | above 0, at most 0.5 | At a level under `strokeThinBelowPixelsPerMeter`, the widest a standing wall's strokes draw, of the thinnest standing wall in its region (7.5), and the widest a floor's silhouette draws, of its step face's height (17.8) | Live: wall views, floor views | 14.5 |
| view.xml | `walls strokeThinBelowPixelsPerMeter` | 24 | px a metre | 0 to 1000 | The detail levels under this density draw the far look: strokes thinned with what they outline and not held at a pixel (7.5, 17.8). At 24 the default zoom's level and every closer one keep the pixel hold; 0 gives every level the hold | Live: wall views, floor views | 14.5 |
| view.xml | `walls detailLevels` | 2, 4, 8, 16, 24, 48, 96, 160 | px a metre | 1 to 8 values, each above 0, strictly ascending | The zooms at which faces, notches, and stroke widths step | Live: wall views | 14.5 |
| view.xml | `walls notchMinimumPixels` | 2 | screen px | 1 to 16 | How close the camera must be before an opening's notch draws | Live: wall views | 14.10 |
| view.xml | `walls heightStepMeters` | 0.05 | m | 0.01 to 1; once both files are loaded, `validateConstruction` also refuses a step count `wallHeightMeters / heightStepMeters` over 1000 (`heightStepMeters gives 1250 steps to a 2.5 m wall, at most 1000`) | How finely a rising wall's height steps (and how often its view is rebuilt) | Live: wall regions, wall views | 14.7 |
| view.xml | `depthStripWidthMeters`, `depthStripRiseMeters`, `depthStripMergeMeters` (existing) | 0.25, 0.1, 0.02 | m | rotatable design 18 | How finely walls and items are cut for sorting; nothing visible unless sorting errs | Restart | existing |
| materials.xml | `<Thickness name> thicknessMeters` | Thin 0.05, Regular 0.08, Thick 0.12 | m | 1 or more presets; unique names, none a wall preset's; each above 0 and at most the thickest wall preset; ascending | Door and window thickness choices in the tools | New game | 14.9 |
| materials.xml | `<Opening defaultThickness>` | Regular | preset name | names a preset | The tools' and the dev verb's starting thickness | New game | 14.9 |
| materials.xml | `<Type> sillMeters` | Door 0, Window 0.9 | m | 0 or more, under the head | Where the opening starts up the face | New game | 14.10 |
| materials.xml | `<Type> headMeters` | Door 2.0, Window 2.0 | m | above the sill, at most `wallHeightMeters` | Where the opening ends up the face | New game | 14.10 |
| materials.xml | `<Wall><Material><pattern><palette>` first `color` | Wood #C8915A | colour | `#RRGGBBAA`, 1 or more | The cap's colour and, toned, the faces'; the frames of doors and windows of the material. It is the wall's own block, apart from the floor's (section 17.2) | Live: wall views, flat drawings | 14.12 |
| rendering.xml | `<Wall> fallbackColor` (existing) | #80A6E6FF | colour | `#RRGGBBAA` | The cap's colour when a wall's material has no palette (`CommittedGeometryCache.cpp:27-33`) | Live from 14.4: wall views | existing |
| rendering.xml | `<Wall> outlineWidthBuilt` (existing) | 2.0 | logical px | above 0, at most 16 | The rejected-graph drawing's centrelines | Live from 14.4: flat drawings | existing |
| rendering.xml | `<Opening> outlineWidthBuilt` (existing) | 2.0 | logical px | above 0, at most 16 | The edge of the placement ghost's plan drawing | Live from 14.4: the ghost | existing |
| rendering.xml | `<Opening> outlineWidthBlueprint` (existing) | 1.0 | logical px | above 0, at most 16 | The edge of an opening on a flat blueprint wall; deleted in 14.7, where a blueprint opening is its wall's wireframe style | Live from 14.4: flat drawings | existing |
| rendering.xml | `<Opening> progressAlphaMin`, `progressAlphaMax` (existing) | 0.25, 0.85 | opacity | 0 to 1, min at most max | An opening on a flat blueprint wall, from placed to nearly built; deleted in 14.7 | Live from 14.4: flat drawings | existing |
| rendering.xml | `<Wall> blueprintFill` (existing) | #80A6E638 | colour | `#RRGGBBAA` | The faint base of a flat blueprint wall; deleted in 14.7, where a blueprint wall has no fill | Live from 14.4: flat drawings | existing |
| rendering.xml | `<Wall> progressAlphaMin` (existing) | 0.2 | opacity | 0 to 1 | A flat blueprint wall's material fill; deleted in 14.7 | Live from 14.4: flat drawings | existing |
| rendering.xml | `<Wall> outlineColor` (existing) | #99C7FFFF | colour | `#RRGGBBAA` | A flat blueprint wall's outline; from 14.7 every line of a blueprint wall's wireframe and its openings' (section 7.8) | Live from 14.4: flat drawings; from 14.7 wall views | existing |
| rendering.xml | `<Wall> outlineAlpha` (renamed from `outlineAlphaMin`) | 0.65 | opacity | 0 to 1 | The wireframe's opacity | Live: wall views | 14.7 |
| rendering.xml | `<Wall> outlineWidthBlueprint` (existing) | 1.5 | logical px | above 0, at most 16 | A flat blueprint wall's outline width; from 14.7 the wireframe's line width, held at `walls strokeMinimumPixels` | Live from 14.4: flat drawings; from 14.7 wall views | existing |
| rendering.xml | `<Opening> doorFallbackColor` (existing) | #8C6640FF | colour | `#RRGGBBAA` | A door or window whose material has no palette | Live from 14.4: wall views, flat drawings | existing |
| rendering.xml | `<Opening> glassColor` (existing) | #8FCCF2B8 | colour | `#RRGGBBAA` | Window glass | Live from 14.4: wall views, flat drawings | existing |
| rendering.xml | `<Opening> fillAlpha` (existing) | 0.92 | opacity | 0 to 1 | The leaf's and frame's fill | Live from 14.4: wall views, flat drawings | existing |
| rendering.xml | `<Opening> outlineAlpha` (existing) | 0.95 | opacity | 0 to 1 | The leaf's and frame's edge | Live from 14.4: wall views, flat drawings | existing |
| rendering.xml | `<Opening> outlineDarken` (existing) | 0.7 | multiplier | 0 to 1 | How much darker the leaf's edge is | Live from 14.4: wall views, flat drawings | existing |
| rendering.xml | `<Opening> jambWidth` (existing) | 0.11 | fraction of the clear width | above 0, below 0.5 | The drawn jambs on a door's plan and elevation | Live from 14.4: wall views, flat drawings | existing |
| rendering.xml | `<Opening> jambDarken` (existing) | 0.5 | multiplier | 0 to 1 | How much darker the drawn jambs are | Live from 14.4: wall views, flat drawings | existing |
| rendering.xml | `<Opening> jambAlpha` (existing) | 0.95 | opacity | 0 to 1 | The drawn jambs' opacity | Live from 14.4: wall views, flat drawings | existing |
| rendering.xml | `<Opening> glassInset` (existing) | 0.18 | fraction | above 0, below 0.5 | The frame round a window's glass | Live from 14.4: wall views, flat drawings | existing |
| rendering.xml | `<Opening> mullionSpacingMeters` (existing) | 0.7 | m | above 0, at most 5 | How many mullions a window has | Live from 14.4: wall views, flat drawings | existing |
| rendering.xml | `<Opening> mullionAlpha` (existing) | 0.9 | opacity | 0 to 1 | The mullions' opacity | Live from 14.4: wall views, flat drawings | existing |
| rendering.xml | `<Opening> ghostAlpha` (existing) | 0.5 | opacity | 0 to 1 | The placement ghost, and until 14.7 an unbuilt opening's ghost on a finished wall | Live from 14.4: wall views, the ghost | existing |
| constraints.xml | `foundationHeightMeters` | 0.15 | m | above 0, at most 0.3 | Every built foundation's step: how far its face hangs below its south edges (`foundationHeightMeters * heightRatio`) | New game | 14.12 |
| constraints.xml | `floorDirectionToleranceMeters` | 0.25 | m | 0 to 1 | Which way a newly placed foundation's boards run: straight runs within this of the longest count as tied (section 17.3) | New game; a placed foundation keeps its direction | 14.12 |
| constraints.xml | `floorDirectionMinimumRunMeters` | 1.8 | m | 0 to 10 | Under this, a newly placed foundation's longest straight run does not set its direction; the long side of its minimum-area bounding rectangle does, or east to west when that rectangle's sides are within `floorDirectionToleranceMeters` (section 17.3) | New game; a placed foundation keeps its direction | 14.12 |
| rendering.xml | `<Foundation> blueprintFill` (existing, unchanged) | #80A6E62E | colour | `#RRGGBBAA` | The faint base under a blueprint foundation, over its floor only, never its step (section 17.9) | Live from 14.4: flat drawings | existing |
| rendering.xml | `<Foundation> progressAlphaMin`, `progressAlphaMax` (existing, unchanged) | 0.4, 0.9 | opacity | 0 to 1, min at most max | A blueprint foundation's progress fill in the floor colour, from placed to nearly built; only unbuilt foundations read them. 14.7's deletions are the wall's and the opening's keys only | Live from 14.4: flat drawings | existing |
| rendering.xml | `<Foundation> outlineColor` (existing, unchanged) | #8CB8FFFF | colour | `#RRGGBBAA` | A blueprint foundation's outline and its step lines | Live from 14.4: flat drawings | existing |
| rendering.xml | `<Foundation> outlineAlphaMin`, `outlineAlphaMax` (existing, unchanged) | 0.6, 1.0 | opacity | 0 to 1, min at most max | The opacity of that outline and those lines, from placed to nearly built | Live from 14.4: flat drawings | existing |
| rendering.xml | `<Foundation> outlineWidthBlueprint` (existing, unchanged) | 1.5 | logical px | above 0, at most 16 | The width of that outline and those lines | Live from 14.4: flat drawings | existing |
| view.xml | `floors boardMinimumPixels` | 4 | screen px | at least twice `walls strokeMinimumPixels`, at most 32 | How close the camera must be before a floor's joints draw (rows at least this many pixels apart); farther out a floor is its flat colour | Live: floor views | 14.12 |
| materials.xml | `<Foundation><Material><pattern> emitter` | Wood: Floorboards | name | empty (a flat floor) or `Floorboards` | What the floor is laid in | Live: floor views | 14.12 |
| materials.xml | `<Foundation><Material><pattern><palette> color` | Wood: #A8764B | colour | exactly 1, `#RRGGBBAA` | The floor's colour: the floor, its faces before tone, a blueprint's progress fill | Live: floor views, flat drawings | 14.12 |
| materials.xml | `<Foundation><Material><pattern> seed` (existing) | Wood: 1001 | integer | 0 to 4294967295 | Where each row's end joints fall | Live: floor views | 14.12 |
| materials.xml | `<pattern> jointColor` | Wood: #7A5536FF | colour | `#RRGGBBAA` | The joint lines between boards | Live: floor views | 14.12 |
| materials.xml | `<pattern> boardWidthMeters` | Wood: 0.25 | m | 0.05 to 1 | How far apart the rows' joints are; with `floors boardMinimumPixels` it sets the zoom joints draw from | Live: floor views | 14.12 |
| materials.xml | `<pattern> boardLengthMeters` | Wood: 1.8 | m | at least twice `boardWidthMeters`, at most 10 | How far apart a row's end joints are | Live: floor views | 14.12 |
| materials.xml | `<pattern> jointWidthMeters` | Wood: 0.01 | m | above 0, at most a quarter of `boardWidthMeters` | The joint's width, where it is over `walls strokeMinimumPixels` | Live: floor views | 14.12 |
| materials.xml | `<pattern> rowStaggerFraction` | Wood: 0.4 | fraction of a board's length | 0.2 to 0.8 | How far each row's end joints move along from the row before | Live: floor views | 14.12 |
| materials.xml | `<pattern> rowJitterFraction` | Wood: 0.1 | fraction of a board's length | 0 to 0.2; `rowStaggerFraction - rowJitterFraction` at least 0.1 and `rowStaggerFraction + rowJitterFraction` at most 0.9 | How unevenly the rows' joints move, so the stagger does not repeat by eye | Live: floor views | 14.12 |

Not keys, and why: the 49,152-vertex chunk headroom, `kMaxViewVertices`, the 2 mm collinearity and 3 mm corner tolerances, and `kUploadVertexBudget` and `kEvictAfterFrames` are structure, not look. The shadow length, 0.66 m a metre of height, gets its key (`shadowLengthPerMeter`, beside `<light>` in `view.xml`) in the shadow work, its first reader; no key is added before then.

### 3.6 Live tuning

- `view.xml`: `/api/dev/view-config` runs `assets::reloadViewConfig` (`AssetBootstrap.h`) on the copy staged beside the executable. It refuses a file with a value out of range, a misspelt key, or a change to a key taken only at an asset load (the outline widths, the depth strip keys, and the drawing keys of rotatable design 10), naming each, and the running config stays. Otherwise it runs the new config under a new `GameViewConfig::revision()`. Outside that verb `view.xml` is read once, at program start (`initializeAssetSystem`, `AssetBootstrap.cpp:22-24`, from `GameBootstrap.cpp:29`): a new game does not re-read it, and the at-load keys change only with a restart, as the verb's own refusal advises (`DevCommandHandler.cpp:758`). The asset manager's Reload affects only the asset manager.
- `rendering.xml`: it loads with the game's config (`assets::loadWorkConfig`, called by `GameLoadingScene`'s `loadGameConfig`) and again on each `/api/dev/view-config`, after `view.xml`, from the copy staged beside the executable. Both go through `ConstructionRegistry::loadRendering`: `readRendering(path) -> RenderingRead` parses into a candidate `RenderingConfig` with its problems (a malformed colour is one), `ConfigValidator::validateRendering(const RenderingConfig&)` checks the candidate against section 3.5's ranges, and the registry swaps it in only if both pass, moving `renderingRevision()` when a value changed. At a game load a problem stops the load (`validateConstruction` reports `renderingProblems()`); on a reload the running values stay. The verb's answer lists each file's changed keys (`changed`, `renderingChanged`) and revisions, or is a 400 naming each problem and which file kept its running config.
- `materials.xml`'s `<pattern>` blocks are look only, and from 14.12 `/api/dev/view-config` reads them live, as section 17.2 gives.
- `materials.xml` and `constraints.xml`: a new game re-reads them. `control?action=reload` starts a new Quick Start game through the loading scene, whose `loadGameConfig` and `loadWorkConfig` read the construction, work, arbitration, and creature config again, and not `view.xml`; a restart reads everything. No live path is added: these values also drive placement, validation, costs, and nav, which do not follow a change mid-game.

The tuning loop for a `view.xml` or `rendering.xml` key, while the game runs:

1. Edit the source file under `assets/config` (`assets/config/rendering/view.xml` or `assets/config/construction/rendering.xml`), never the copy staged beside the executable.
2. Restage it: `cmake --build build --config RelWithDebInfo --target world-sim`, which copies changed assets beside the executable and, with no code changed, compiles and links nothing.
3. `curl "http://127.0.0.1:<PORT>/api/dev/view-config"`: it answers with each changed key per file and what it rebuilt, or with each problem and "the running config is kept".

That is the whole loop; no code is compiled.

Cache invalidation, so a changed value never leaves stale geometry on screen:

| Cache | Keyed on |
|---|---|
| Wall shapes (`wallGraphShapes`) | `ConstructionWorld::version()` and the view config revision (the taper fraction enters the shape) |
| Wall regions | The shape, the segments' progress, and `heightStepMeters` (through the revision) |
| Strip cut | The graph's `footprintHash` and the view config revision |
| Wall views (CPU and GPU) | Shape hash, region steps, `wallLift`, level, view config revision, and `renderingRevision()` |
| Flat drawings (`CommittedGeometryCache`) | `ConstructionWorld::version()`, `renderingRevision()`, and `floorPatternRevision()` (an unbuilt foundation draws in its floor colour) |
| Item views | Unchanged: template, turn, level, registry generation, view config revision |
| Floor groups and floor views (14.12) | Groups: `construction::builtFloorsHash` (every Built foundation's id, ring, material, and board direction), the view config revision, and `foundationHeightMeters`. Views: the group's `shapeHash`, level, view config revision, `floorPatternRevision()`, and `foundationHeightMeters` (section 17.10) |

A level's view whose key a revision alone moved draws until its replacement is uploaded, then is released, as item views are; a wall's reference level's replacement is built and uploaded in the frame of the change, and a floor's is built off the main thread as its other levels are (section 17.10). A view whose shape, steps, or lift changed is not drawn again (section 9).

## 4. The wall shape (sim)

`libs/sim/construction/WallShape.{h,cpp}`, plan geometry in millimetres with no renderer and no ECS read:

```cpp
namespace construction {
	struct WallNotchSpec {           // one opening that notches its wall when drawn
		OpeningId opening; SegmentId segment;
		geometry::Vec2i64 from, to;           // the clear width's ends on the centreline
		std::int64_t wallHalfMm, openingHalfMm, sillMm, headMm;
		bool door, built;
	};
	struct WallGraphShape {
		std::vector<SegmentId> segments;                  // ascending
		std::vector<WallSegment> geometrySegments;        // as resolveWallBands took them
		geometry::WallBands bands;
		std::vector<geometry::OutlineEdge> footprint;     // uncut outline loops
		std::vector<std::int64_t> taperMm;                // per segment, taperFraction * thickness
		std::vector<WallNotchSpec> notches;               // openings on built segments
		geometry::Vec2i64 origin;
		std::uint64_t footprintHash;                      // the strip cut's key
		std::uint64_t shapeHash;                          // footprint, tapers, notches, states
	};
	std::vector<WallGraphShape> wallGraphShapes(const ConstructionWorld& world, double taperFraction);

	struct WallRegion {               // segments of one graph at one drawn height
		std::vector<std::size_t> members;     // indices into the shape's segments
		std::uint16_t heightSteps;            // 0 to wallHeightMeters / heightStepMeters
	};
	std::vector<WallRegion> wallRegions(const WallGraphShape& shape, std::span<const std::uint16_t> heightSteps);
}
```

The footprint is `wallPiecesAndOutline(segments, {}, bands).outline`: calling it with no gaps is what closes the opening gaps. A graph `resolveWallBands` rejects gives no shape and keeps the rejected-graph drawing.

## 5. Prism geometry

New code in `libs/geometry/offset/WallPrism.{h,cpp}` and one function beside `wallPiecesAndOutline` in `WallOffset`, pure integer-millimetre geometry depending on nothing outside `libs/geometry`.

### 5.1 Regions and their outlines

`geometry::wallRegionOutlines(segments, gaps, bands, regionOf, junctionOwner) -> WallRegionOutlines` walks the same rings `wallPiecesAndOutline` walks and cancels an edge only between two rings of one region, so each region's outline is closed and the edges between regions remain as seams on both sides. It uses `wallPiecesAndOutline`'s corner rule (two rings' corners up to 3 mm apart are one point, the lower), so regions meet with no sliver; a boolean union of the rings would not. Each edge carries its segment and a kind: `Wall` (on the footprint) or `Seam`. A graph whose walls all stand as prisms at one height is one region and has no seams.

`junctionOwner` names, for each junction of the bands, the incident segment whose region the junction's polygon goes to. The caller chooses it:

- The flat pass gives `geometry::junctionOwnersByRank(bands, rank)`: the incident segment with the greatest progress, ties to the lowest segment index, so a built wall's cap reaches its corner; a flat blueprint beside it draws its own pieces under it.
- A wall view chooses among the tallest walls at the junction by their form at its level (7.5). Where two or more of them stand as prisms, or none is a line, a standing wall has it, so their cap runs through the junction and a line that meets them stops at their edge. Otherwise a line has it: a line runs on through a junction that one standing wall ends at, and that wall stands from the line's edge, so nothing of it shows past the line. Ties go to the lowest segment index.

A view's line walls are given a region of their own that nothing is drawn from (a line is drawn from its centreline, 7.5), so a standing region's outline ends on a seam where it meets a line.

### 5.2 Notches

`geometry::notchOutline(loops, notches)` inserts each notch into the `Wall` edges on both faces of the opening's segment, found by the edge's segment and its collinearity with the band face. The span's ends are interpolated along the edge's own endpoints and rounded, so they lie on it within a millimetre; the inner points are those moved inward along the band normal by `wallHalfMm - openingHalfMm`, rounded. The edge `A -> B` becomes `A -> s0`, `s0 -> i0` (`Jamb`), `i0 -> i1` (`Leaf`), `i1 -> s1` (`Jamb`), `s1 -> B`. A notch 0 deep inserts nothing. Openings sit at least `openingMarginMeters` (0.3 m) from a trimmed band end and never overlap (`validateOpening`), so a notch meets no junction and no other notch, though it can lie on a segment beside a seam; each result is checked simple, and a notch that fails is dropped with one `LOG_WARNING` while its wall draws.

Where the cap is notched (5.5), an opening at least as thick as the cap beside it, `openingHalfMm >= wallHalfMm - inset` (a Thick opening, 0.12 m, in a Light wall, whose cap is 0.09 m), leaves the cap no notch to step into: over the opening's span the cap is cut away at the jambs' inset lines, so the cap loop ends at the two jambs, and the leaf or glass is its own straight prism over `openingLeafFootprint`, its top standing a little proud of the cap on each side. The test uses the drawn inset, so a wall still rising can notch where the finished wall does not.

### 5.3 The cap: an inward offset

`geometry::insetOutline(loops, insetsMm) -> InsetOutline` gives, for each loop vertex, its cap point, and for each edge whether it dropped. `insetsMm` is per edge: 0 for `Leaf` and `Seam` edges (a leaf stands straight; a seam is inside the footprint), and for `Wall` and `Jamb` edges the drawn inset of the band whose face or end the edge lies on. A wall tapers across its thickness and not along its length, so a free end is 0 too: a band's end at a vertex no other segment of the graph reaches. Its cap runs to the end, square, and its face stands straight on the end's own line (5.4), at every thickness and in every range of 7.5. The graph's segments count whether built or not: an end that meets another wall is a join, and a built wall that a blueprint continues ends at a seam there. A jamb lies on no band's end, so it keeps its wall's inset. An edge of a junction polygon takes the inset of the band whose face it continues (collinear within 2 mm), not its owner's: where a Light wall meets a Heavy one at a corner and the Heavy wall owns the junction, the junction edge in line with the Light wall's outer face insets 0.03 m, so the Light cap runs straight into the corner. A junction edge on no band's face (a squared tip) takes the larger inset of the junction's bands. In a straight Light-to-Heavy run the step edge is the Heavy band's exposed end and takes its 0.06 m, so the cap steps 0.045 m (from 0.045 m to 0.09 m off the centreline) 0.06 m into the Heavy band.

A loop comes to the inset with its neighbouring edges that lie on one line joined. `geometry::joinCollinearEdges` makes one edge of two neighbours that share a kind and an inset, run the same way, and whose shared point is within 2 mm of the line between their far ends, and it goes on until no two neighbours of the loop join, the pair across the loop's start included, down to three edges and no further. A join lengthens an edge, which can bring it onto one line with a neighbour it was not on one line with before, so the pair each join makes is tried again. That takes one pass over the loop: each edge is put after the ones kept and the last two kept are joined while they are one line, so a loop of many joins costs its edges once and not once a join (`JoinCollinearEdges.JoinsUntilNoTwoNeighboursJoin`).

1. Each edge's line moves inward (to its left, toward the wall) by its inset.
2. Every vertex takes the intersection of its two moved lines, the mitre point, with no limit. Two parallel neighbours (a straight run, or a step between insets on one line) take the vertex moved along the shared normal by each side's inset, with a short edge between the two. A sharp inner (reflex) corner stays sharp, as the footprint's is: at a 20 degree corner between equal Standard walls the footprint's inner corner is `0.1 / sin 10 = 0.58 m` out along the bisector and the inner cap point, where the two inset faces meet, `0.06 / sin 10 = 0.35 m`, which is `0.04 / sin 10 = 0.23 m` from that corner toward the vertex. That corner's outer side is a wedge narrower than its insets, which step 4 clips. A convex tip recedes along its bisector, and where it recedes past an edge the next step drops that edge.
3. An edge whose moved segment runs against itself (dot product at or under 0) drops: its neighbours' moved lines are intersected for one shared point, and the check repeats. A receding tip between two convex corners (a short squared tip edge) is the usual case; its face becomes the triangle from its base edge to the shared cap point.
4. A wedge of the footprint narrower than the insets either side of it closes before the cap does, and the moved lines' meeting points land past it, outside the footprint: the cap ring crosses itself or turns inside out there. The validator holds a drawn chain's own corners to `minWallJunctionAngleDegrees` (30), but a wall started at an existing vertex, or T-joined into a run, meets the walls already there at any angle, so this is ordinary play: two Standard walls at 20 degrees make one. Such a cap is clipped, never refused, and the pieces still tile the footprint: each face of an edge with an inset, in loop order, is the part of its ring's positive fill inside the footprint that the cap rings' positive fill and the faces before it have not taken (an edge with no inset, a wall with no taper or a leaf, takes no ground: its face stands straight on its own line, 5.4), and the cap is the rest of the footprint, which splits it at the wedge (at 20 degrees, one cap a wall). A piece of that rest under a millimetre thick (twice its area over its perimeter) is dropped: it is the cut points' rounding, a cut point on a long edge rounded off it leaving a sliver as long as the edge, and drawn it would be a hairline of cap at cap height with a top stroke round it. Clipping so changes only what the cap's crossing reaches: every piece of a clipped cap is part of the cap rings' own positive fill (`InsetOutline.TwentyDegreeCornerAtAVertex`, `InsetOutline.EveryJoinTheToolMakesDraws`, `WallViewTest.ClippedJoinStrokesOnlyItsCaps`, `WallViewTest.CapKeepsItsTopStrokeAtAnyTuning`; the test of every case finds no gap, overlap, or spill past the footprint a millimetre thick, only the slivers rounding to the millimetre leaves). Elsewhere the inset cannot cross itself: an inset is at most 0.45 of its wall's thickness, two insets facing across one band sum to under its thickness, and a notch's leaf edges take none and lie inside the inset face lines (an opening too thick for that cuts the cap instead, 5.2). Two cases only have no view, and the wall views log either once with every region's problem: a loop that insets away to fewer than three edges, and a chunk past 65,535 vertices (7.7). The whole graph then draws its rejected-graph drawing in the committed pass (its centrelines, its openings flat), as a graph whose bands fail does, which is what walls meeting under about 3 to 6 degrees get (the band offsetter refuses them, sooner the thicker they are). The views sync before that pass, so the two agree in the same frame.

One sharp join must not cost every face of its region a boolean, so a clipped cap's faces are placed in two ways. A face is kept as its edge gives it, uncut, when three things hold: its ring is convex and wound as the footprint is; none of the ring edges near it passes through its inside, those being the footprint's, the clipped cap rings', and the other faces', found through a `BoxTree` over every ring edge's box; and its centre lies outside the clipped cap. It lies inside the footprint without a test, its base edge being the footprint's own with the wall on the face's side. Every doubt clips the face. A face that another face's edge passes through is clipped and so is that other face. A face that is not convex is clipped with every face that has an edge in its box, since what such a ring reaches is not tested for: a standing edge's face is a trapezoid and a dropped edge's a triangle, so these are a dropped edge's between two parallel standing ones, which can cross itself, and a ring a millimetre's rounding dents. A clipped face is, by one boolean, the part of its ring's positive fill inside the footprint, less the clipped cap and less the faces before it in loop order whose boxes meet its own. The cap is then the footprint less every face piece, by one boolean more.

So an outline's work grows with its edges where few faces are reached and with their square where most are, because each clipped face's boolean takes the whole footprint and the whole clipped cap. `WallBuildWork::booleanPoints` counts the ring points a build hands to polygon booleans, their input and not the crossings they find: the silhouette's union (7.2) and, through `InsetOutline::booleanPoints`, these. A staircase of 100 square corners has no clipped cap and hands the booleans 806 points, one of 400 hands them 3,206, and one 20 degree join at its end, or closing it into a ring with a hole, leaves the growth as it is. A zigzag whose every join is 20 degrees hands them 14,592 points at 25 walls and 216,633 at 100, fifteen times as many for four times the walls (`WallViewTest.BuildWorkGrowsWithTheWalls` holds both). The validator keeps a drawn chain's corners to 30 degrees, so a graph of sharp joins throughout is built one wall at a time from existing vertices; a few such joins among square ones cost their own faces only.

Points are integer millimetres, rounded from double intersections.

### 5.4 Faces

The base is the drawn outline, on the ground. For each drawn outline edge `P[a] -> P[b]` with outward unit normal `n` and its cap points `Q[a]`, `Q[b]` (5.3), the face is the quad `P[a], P[b], C[b], C[a]` with `C = (Q.x, Q.y - lift)`, or a triangle where the edge dropped. Every face lies over its own edge's inset strip, inside the footprint. Its width across the edge on the screen is `inset + lift * n.y`, so a south face shows `inset + lift`, an east or west face `inset`, and a side strip goes at `asin(inset / lift)`: 11.5 degrees for a Standard wall in the short-wall view and 2.6 degrees in the full-height view. A point at height `z` on a face is `P + (C - P) * z / height`, so a sill or head lands at that fraction.

A `Wall` edge with no inset (any wall's free end, 5.3, or an edge of a standing wall's junction that runs along a line wall, 7.5, which has no taper to meet) has the same quad with both cap points on the edge's own line: the face stands straight, takes no ground, and shows `lift * n.y` wide, so only where it looks south of east or west. `InsetOutline::upright` gives it, per edge, as rings of points each raised by a fraction of the lift. Where the outline is not clipped it is the quad itself; past a reflex end the cap point lies beyond the base edge, and the quad's side there runs up the neighbouring face's slope, which is the step between the straight wall's top and that face. Where the outline is clipped (5.3 step 4) a mitre point can lie outside the footprint, so the face is read from the pieces that tile it: a ring for each stretch of the edge's line that a cap ring or another edge's face piece borders from the wall's side (its own edge on the line, running the way the base edge does), from the ground up to that piece's height within the base edge, and for a cap ring's stretch past an end, from the neighbouring edge's slope up to the cap. A spike that a cut point's rounding leaves on a piece's ring (out along an edge and straight back) borders nothing and is taken off first. The pieces' edges are found through a tree over their boxes (`geometry::BoxTree`, `libs/geometry/core/BoxTree.h`), so an edge meets only the pieces near it.

Two faces of one wall cannot overlap on the ground: each lies between its edge and that edge's moved line, and those strips meet only along the mitre lines between neighbours. The leaf at the back of a notch is the exception the design asks for: it stands straight, so its face is the rectangle over the opening's own clear width at the ground and at the top, and the jamb faces, drawn after it, cover the rest of the notch's back, where the cap's leaf edge runs past the clear width under the leaning jambs; the leaf and the jambs are exempt from the shared-edge rule. Every other pair of neighbouring faces shares its `P -> C` edge exactly.

### 5.5 Slabs: where the notch runs in each view

Openings break `[0, height]` into slabs at their sills and heads. In each slab the drawn outline is the footprint with the notches active there:

| View | Door notch | Window notch |
|---|---|---|
| Short walls | `[0, height]` | `[sill, height]` |
| Full height | `[0, min(head, height)]` | `[sill, min(head, height)]` |

An edge's face is drawn over the slabs where the edge exists, as the band of its quad between fractions `z0 / height` and `z1 / height`, contiguous slabs merged. The cap is the top slab's outline: notched in the short-wall view, whole in the full-height view (unless a partly built wall stands under a head). Where a notch starts above uncut wall (a sill), the uncut slab's top inside the notch shows: the polygon between the two outlines' sections at that fraction, each loop's vertices at `P + (C - P) * f`. A head's underside faces the ground; a door's threshold is the ground.

### 5.6 Partial height

`WallViews` (section 9) reads each unfinished segment's drawn progress from its entity's `StructureBlueprint`: Blueprint, `workDone / workTotal`, 0 until work starts; Built and being torn down (`demolishing` and `teardownBegun`), `workDone / workTotal`, running down; Built otherwise, 1. It is quantised to steps of `walls heightStepMeters` of height (section 3.5), `wallHeightMeters / heightStepMeters` steps to a full wall, rounded.

Segments of one graph at one step, connected through shared vertices, form a region (`wallRegions`); junctions go as 5.1 says. A region at step 0 is flat (section 7.6). A region above 0 has its full footprint as its base from the first step and its cap at its own height, inset by `taper * height / wallHeight`. Where two regions meet, the lower region's seam edge draws nothing and the higher region's draws a step face: a vertical quad from the lower region's lift to its own along the seam, shown when its `n.y > 0`. Within a strip, regions draw in ascending lift, each complete with its faces, cap, and strokes, so a higher region's step face lies over a lower cap.

## 6. Tone

`libs/assets/assets/FaceTone.{h,cpp}`, replacing `assets::sideShade`:

```cpp
// The tone a side face's colours are multiplied by: the view config's anchors, written for the light at
// toneReferenceAzimuthDegrees and turned with the light; linear in bearing between neighbouring anchors,
// and a bearing before the first or after the last takes that anchor's tone.
[[nodiscard]] float faceTone(glm::vec2 outwardNormal, const ViewConfig& config) {
	const double bearing = std::fmod(degreesOf(std::atan2(outwardNormal.x, -outwardNormal.y)) + 360.0, 360.0);
	const double turned =
		std::fmod(bearing - (config.lightAzimuthDegrees - config.toneReferenceAzimuthDegrees) + 720.0, 360.0);
	const std::vector<ToneAnchor>& anchors = config.toneAnchors;   // ascending bearings, validated
	if (turned <= anchors.front().bearingDegrees) { return anchors.front().tone; }
	for (std::size_t index = 1; index < anchors.size(); ++index) {
		if (turned <= anchors[index].bearingDegrees) {
			const ToneAnchor& before = anchors[index - 1];
			const double along = (turned - before.bearingDegrees) / (anchors[index].bearingDegrees - before.bearingDegrees);
			return between(before.tone, anchors[index].tone, along);
		}
	}
	return anchors.back().tone;
}
```

Bearing is degrees clockwise from north, up the screen. With the default anchors, a bearing up to 90 (north of east, due north included) takes the first anchor's 0.44 and one past 270 (north of west) the last anchor's 0.88, as the design says. A face looking due north takes the east tone; no face looking more than 17.5 degrees north of east or west shows in any view (the widest, a Heavy wall in the short-wall view, `asin(0.06 / 0.20)`), and none looking due north. Every colour on a face (fills, strokes, opening elevations, a placed item's face art) is multiplied in RGB by the tone, clamped to 1, alpha untouched.

Placed items: `visibleFaces` sets `face.shade = faceTone(normal, config)`, so plain sides and drawn face art both change. A workbench front at turn 0 (bearing 180) goes from 0.66 to 0.56; at turn 325 its left end (bearing 235) from 0.740 to 0.756.

A line wall (7.5) has no face and takes no tone. Its colour, and the colour of a floor's edge at a level that draws no step face (17.8), is `worldview::mixed(color, outlineColor, lineOutlineMix)` (`ColorShades.h`): the material's colour `lineOutlineMix` of the way to `partOutline color`, each channel `c + (o - c) * mix`, alpha untouched. Wood's wall colour #C8915A at 0.45 is #85603D, between the cap and the dark stroke it stands for. At a level under `strokeThinBelowPixelsPerMeter` a floor's step face is no darker than that colour (17.6).

## 7. Building a wall view

`libs/world-view/world/rendering/WallView.{h,cpp}`: `worldview::buildWallView(const WallBuild&) -> WallView`, a pure function, safe on any thread. `WallBuild` owns everything the build reads, as a snapshot: the shape, its regions, the drawn notches, the view config, `wallLift`, the level's density, `wallHeightMeters`, each segment's material colour (its palette's front entry), each opening's type, state, colours, and `OpeningStyle`. It calls `WallPrism` for outlines, caps, and faces, tessellates each cap, and returns per chunk (7.7) a `cedar::TessellatedMesh` in metres from the graph's origin with per-vertex colours and its strips as `assets::ViewStrip` index ranges in ascending anchor (section 8).

### 7.1 Order within a strip

For each region in ascending lift:

1. Leaf and glass faces at the back of notches, with their elevations (7.4).
2. Sill tops (5.5).
3. Jamb faces.
4. Wall faces and step faces, toned, each followed by its ramps over the faces it shares an edge with (7.9).
5. The cap, tessellated with the salal tessellator's multi-contour `Tessellate` (outer and room loops together, nonzero), in the material's flat colour, unshaded; in the short-wall view, each notch's leaf or glass top (7.4).
6. The highlight (7.3).
7. The top stroke round every cap ring.
8. The silhouette stroke.

After every region, each region's line walls (7.5) in the same order: a line is a wall's top and lies over any face it crosses.

That is the design's faces, then cap, then outline, with the recess under the faces round it: a lintel's face is south of the leaf's head on the screen and covers it there.

### 7.2 Outline

Both strokes use the rotatable items design's `partOutline` keys and are closed bands built in screen-plane metres, never skewed, by the stroke helpers of `libs/assets/assets/StrokeBands.{h,cpp}`: `appendClosedStroke`, moved there from `ItemView.cpp`, draws a placed item's, and `appendFeatheredClosedStroke` a wall's, each of the band's two edges a ramp of alpha (7.9). A wall's stroke has one vertex a ring point for each line of its profile, shared by the two segments that meet there and mitred (no further out than four offsets, as salal's own feather ring), so nothing is drawn twice at a join and the top stroke's opacity is the same along its whole length. An edge shorter than its two mitres reach along it would turn a line of the stroke back on itself and its triangles over; 7.9 has what is drawn there. The top stroke is `outlineTopColor` at `topWidthMeters` round each cap ring, notch edges included; the outline loops have no seam between pieces and junctions, so none is stroked. The silhouette stroke is `outlineColor` at `widthMeters` round the union of the region's cap and its visible faces on the screen: `geometry::unionOfFills` over those polygons in screen-plane millimetres, each its own group, stroking every `RegionPolygon`'s outer ring and its holes, so a room's inner silhouette is stroked. Where a standing wall meets a line, its region's outline ends on a seam (5.1) with no taper, and both strokes run across that end as they do across a free end. At a level under `strokeThinBelowPixelsPerMeter` both strokes are narrower than their keys give (7.5).

### 7.3 Highlight

For each cap edge with `dot(n, toLight) > 0`, with `w` the cap's width there (its wall's thickness less twice its drawn inset; a free end has no inset of its own, 5.3, and takes its wall's, so its band lies as far in from the end as the bands on the wall's sides lie in from them), the band between the edge's lines inset by `(insetFraction - widthFraction / 2) * w` and `(insetFraction + widthFraction / 2) * w` (0.021 and 0.051 m on a Standard wall's 0.12 m cap), ended where those lines meet the neighbouring cap edges' inner lines, clipped to the cap, in the cap colour lightened (`c + (1 - c) * lighten` per channel). Each of the band's two long edges is a ramp a feather wide (7.9), but for a near edge that lies on the cap's own edge, which the top stroke draws: the band is the strips between its profile's lines, each ended and clipped as above and whole in alpha along each line, so no ramp spills past a narrow cap. A cap narrower than the band's least width, `strokeMinimumPixels / d`, has no band (7.5).

Clipped to the cap means cut against the cap's own triangles, the ones the cap draws, so a band drawn lies inside the cap drawn to the vertex, round a concave corner and a hole as on a straight wall. Each convex piece of a strip is clipped against each cap triangle whose box meets the piece's, found through a `BoxTree` over the cap triangles' boxes, so a band's work follows the cap beside it and not the whole cap of its region; `WallBuildWork::highlightClips` counts the pieces cut, and it grows with the walls in every graph (5.3). The cut leaves slivers along the edges the cap's triangles share. A piece under a tenth of a square millimetre (`kNoAreaSquareMeters`, 2e-7 of doubled area) is not drawn, by design: at the finest level a pixel is 39 square millimetres, so a dropped piece is under a three-hundredth of a pixel, and what is left of a band holds its area to the square centimetre (`WallViewTest.HighlightAreaOnAConcaveCapAHoleAndATee`).

Any lit edge on a narrow cap follows one rule, a join's as a free end's. A strip whose inner line the two ends' mitre lines cross before reaching (the lines of an edge shorter than twice that line's offset) stops at their meeting point, a triangle, with the coverage that point has on the ramp; a strip whose outer line they have already crossed is not drawn. A Light wall's free end at the reference level is the case: its cap is 0.066 m wide and its band, held at a pixel, is whole to 0.021 m in and ramps out to 0.0625 m, so the ramp's strip is a triangle with its apex at half the cap's width. At a corner where two such walls join, each band's lines meet the other's on the corner's diagonal at their own offsets and every strip runs whole to it. Being a fraction of the cap, the band fits every cap, a partly built wall's included.

### 7.4 Openings and the one opening drawer

`libs/world-view/world/rendering/OpeningDrawing.{h,cpp}` is the one opening drawer: `appendOpeningPlan(OpeningPlanArgs, mesh)` builds the plan drawing (a door's leaf, jambs, and seam; a window's frame, glass, and mullions) as triangles with per-vertex colours in metres. `OpeningPlanArgs` holds the footprint (its four corners in metres), the `OpeningLook`, the `OpeningStyle`, and `pixelsPerMeter`, the density that turns the look's line widths from screen pixels to metres. `OpeningLook` holds the kind (door or window), the colour, an alpha over the whole drawing, and the outline width in pixels. Every edge of the drawing that is not cut hard under its outline is a ramp of alpha one pixel wide at `pixelsPerMeter` (7.9), so it is smooth wherever it is drawn at that density, the tool's ghost included. `appendOpeningElevation(faceQuad, sill, head, OpeningLook, pixelsPerMeter, mesh)` builds the elevation on a face. Every opening drawing uses it:

- The tool's placement ghost: `renderOpeningGhost` builds the plan drawing over the snapped footprint in world metres at the camera's density, projects the vertices to the screen as foundations' are, and draws them with one `drawTriangles` with per-vertex colours, tinted green or red at `ghostAlpha`.
- Openings on flat blueprint walls (14.4 to 14.6): flat in the committed pass, the same way, at their progress alpha. From 14.7 every blueprint opening is its wireframe instead (section 7.8).
- A built opening on a built wall, in its wall's view. Short-wall view with the notch drawn: the plan drawing over `openingLeafFootprint` (the opening's own thickness) at the cap's lift; the leaf face down to the ground (a door) or the glass face down to the sill, the sill top, and the wall below (a window), from the slabs. Full-height view with the notch drawn: the elevation set back on the leaf face between sill and head, toned with the face, under the whole cap. With the notch not drawn: the plan drawing across the wall's whole thickness (`openingFootprint`) on the cap, and the elevation flush on each visible face between sill and head.
- An unbuilt opening on a built wall, in its wall's view, in 14.4 to 14.6: a ghost of the opening where it will be, at `OpeningStyle::ghostAlpha`, the plan drawing across the whole thickness on the cap. Its wall draws whole. From 14.7 it is the opening's wireframe (section 7.8).

### 7.5 Small sizes and detail levels

A wall view is built per level of `walls detailLevels`. The camera's density picks one with `detailLevelFor`; the reference level is the one 24 px a metre picks. At a level of density `d`:

- A built wall of thickness `t` takes one of two forms:
  - **A prism**, while `t * d >= 2 * faceMinimumPixels + capMinimumPixels` (3 px): the wall fits a held face each side and the least cap. A visible face narrower than `faceMinimumPixels / d` is held at that width: its edge's inset is raised until the face's width (5.4) reaches it, so the cap beside it narrows by the difference. The test is on the thickness, the worst case with both sides held, so a wall has one form along its whole length.
  - **A line**, under that: one band along the wall's centreline, raised by its region's lift, `max(t, strokeMinimumPixels / d)` wide (the least taken up to the whole millimetre), in the line colour of section 6, built with `assets::appendFeatheredLine`: its two long edges are ramps (7.9) and its ends are cut square. It has no face, cap, highlight, or stroke.

  A wall is a prism from 3 px wide: from 20 px a metre for a Light wall, 15 for a Standard, 10 for a Heavy. The limit is those two keys' sum and has no key of its own, so every wall that stands has room for what a prism draws. It is tested on whole millimetres, the thickness times `d` against the pixels times 1000, so a wall exactly at it stands whatever the density: a Light wall at 20 px a metre is a prism, with one-pixel strips and a one-pixel cap. `d` is a level's density and over zero; `buildWallView` asserts it. The width alone decides, in either view: in the full-height view a line is the wall's top, 0.875 m up the screen, with no face under it.

  In a graph each wall takes its own form, and 5.1 gives each junction to a standing wall or to a line. A line's two ends:
  - An end no other wall reaches is the wall's own end.
  - An end at a junction a standing wall has stops where the wall's own band does (`WallBands::trimAtA`, `trimAtB`), on the standing walls' edge.
  - At any other shared end the band runs on past the point by the greatest, over the other walls there, of `h * |sin a|`, with `h` that wall's half width as drawn and `a` the angle between the two walls: nothing for a wall straight on, the other wall's half width at a right angle. A corner of two lines closes square, and a line covers the junction a standing wall ends at.

  A built door or window on a line is a break in the band from one end of the opening to the other, filled by a band of the same width in the door's material colour or the opening style's `glassColor`. An opening not built draws nothing, and the line runs through it.

  A straight face (5.4) is drawn when its lift is at least `faceMinimumPixels`, `lift * d >= faceMinimumPixels` on the lift's whole millimetres. A full wall's lift is over that wherever a stock wall stands (2 px for a Heavy wall at 10 px a metre), so the test is for a wall still rising (5.6).
- The highlight is at least `strokeMinimumPixels / d` wide, and so are both strokes at a level of `strokeThinBelowPixelsPerMeter` or more. At a level under it a stroke `w` wide by its key is `min(max(w, strokeMinimumPixels / d), strokeWallFraction * t)`, with `t` the thinnest standing wall of the stroke's region: 0.022 m for a Standard wall and 0.033 m for a Heavy one, where the hold alone would give 0.0625 m at the 16 level. A stroke narrower than its feather keeps its reach at a lower peak (7.9), so it is fainter as well as thinner: at the 16 level a Standard wall's silhouette is 0.35 px wide at 0.35 of its coverage. One width runs round a region's whole ring, so a Heavy wall joined to a Standard one takes the Standard's 0.022 m. A line wall is no part of a region's outline and sets nothing: a Heavy wall joined to a Light one that is a line draws its own 0.033 m. With the shipped levels and presets the 16 level is the one level where a wall stands under the limit.
- A cap narrower than `strokeMinimumPixels / d` has no highlight: a band held at its least width would be the whole cap, lightened or not by which way the wall runs. The test is the line limit's own, the cap's width in whole millimetres times `d` against the pixels times 1000, so a cap exactly a pixel wide keeps its band. Every stock prism's cap is over a pixel (1.2 px at the least, a Standard wall at the 16 level), so each has its highlight.
- A notch is drawn when its depth at the base, `(wallHalfMm - openingHalfMm) / 1000` m (the wall's half width less the opening's; the larger of its base and cap depths, and the one seen), is at least `notchMinimumPixels / d`: the `data-lod` rule, a shape kept when its effective density (`notchMinimumPixels / depth`) is at or below the level's. A Regular opening in a Standard wall is 0.06 m deep, 33.3 px a metre, drawn from the 48 level (zoom 6); a Thin one in a Heavy wall, 0.125 m deep, from the 16 level.

Each check is made at the level's own density, the least it is drawn at, so nothing held falls under its minimum on the screen. The strokes of a level under `strokeThinBelowPixelsPerMeter` are not held, and are under a pixel there by that rule.

That holds for a level drawn at its own densities. While the camera's level is building, a graph draws the nearest level it has (section 9) at a density that level was not built for. A finer view is drawn smaller, its strokes and held strips under a pixel. The reference view is drawn larger, at the closest zoom 6.7 times (160 over 24), its one-pixel strokes and feathers that many pixels wide. Either way the wall is whole and in its place, once, for the frame or two until the camera's level is uploaded, and that is accepted: a wall is never missing and never drawn twice.

Crossing a level changes a wall where a rule starts or ends, and each change is a step the eye can catch, accepted as the cost of holding every part to its least size: line to prism, where the faces, the cap with its highlight, and the strokes appear (between the 8 and 16 levels for a Standard or Heavy wall, the 16 and 24 for a Light one); the strokes taking their held width at the 24 level; and a notch appearing at the level its depth reaches `notchMinimumPixels`.

A wall running north to south in the short-wall view, per level: the wall's width on the screen, then what is drawn: a line and its width where that is not the wall's own, or a prism's side strips and cap (strips held at one pixel where their own width is under it) and, under the 24 level, its silhouette's width. The last column is that view's lift on the screen, how far up from the wall's foot a line or a cap lies.

| Level (px a metre) | Light, 0.15 m | Standard, 0.20 m | Heavy, 0.30 m | Short lift, 0.2 m |
|---|---|---|---|---|
| 2 | 0.3 px: line, 1 px | 0.4 px: line, 1 px | 0.6 px: line, 1 px | 0.4 px |
| 4 | 0.6 px: line, 1 px | 0.8 px: line, 1 px | 1.2 px: line | 0.8 px |
| 8 | 1.2 px: line | 1.6 px: line | 2.4 px: line | 1.6 px |
| 16 | 2.4 px: line | 3.2 px: strips 1 px (0.64 held), cap 1.2 px, silhouette 0.35 px | 4.8 px: strips 1 px (0.96 held), cap 2.8 px, silhouette 0.53 px | 3.2 px |
| 24 | 3.6 px: strips 1 px (0.72 held), cap 1.6 px | 4.8 px: strips 1 px (0.96 held), cap 2.8 px | 7.2 px: strips 1.44 px, cap 4.32 px | 4.8 px |
| 48 | 7.2 px: strips 1.44 px, cap 4.32 px | 9.6 px: strips 1.92 px, cap 5.76 px | 14.4 px: strips 2.88 px, cap 8.64 px | 9.6 px |
| 96, 160 | strips 2.88 px and up | strips 3.84 px and up | strips 5.76 px and up | 19.2 px and up |

A prism's strips and cap are the same in the full-height view, and so is where a wall turns to a line. At the default zoom every wall is a prism in either view: a Light wall shows one-pixel side strips and a 1.6 px cap, a Standard wall one-pixel strips and a 2.8 px cap, and a Heavy wall its full taper.

### 7.6 Flat regions

In 14.4 to 14.6, every segment that is not built draws flat: `CommittedGeometryCache` keeps its rings and the openings on it, tessellated once per `version()` change into `fillVertices` and `fillIndices` as `FoundationGeom` is, and `DrawingSystem::renderCommittedWalls` draws them with `drawTriangles` in the committed pass, in `blueprintFill` with the material over it at the progress alpha ramp (`progressAlphaMin` to `progressAlphaMax`) and the outline in `outlineColor` (`outlineAlphaMin` to `outlineAlphaMax`). Slice 14.7 replaces this flat drawing with the blueprint wireframe of section 7.8 and deletes it. The rejected-graph drawing stays in the committed pass in every slice.

### 7.7 Chunks under the index limit

A view's mesh holds at most `kMaxViewVertices` (65,535, 16-bit indices); one graph of about 44 angled 10 m walls passes it. So a graph's view is built in chunks, each a run of the graph's x range cut at footprint vertex x values: the builder takes the spans between neighbouring vertex x values left to right and starts a new chunk before a span would take the chunk past 49,152 vertices (three quarters of the limit, as item rule 12 keeps). The short-walls slice (14.4) cuts chunks this way with no strips; footprint vertex x values remain band edges once the strip cutter arrives (14.6), so every strip lies in one chunk. Each chunk is its own mesh slot, its strips its own index ranges; an upright names (graph, chunk, strip), and ranged merging stays within a chunk. A band that alone passes the limit (a 10 m stretch of strip triangles is far under it) is refused with one line in the log naming the graph, as an item view past the limit is.

### 7.8 Blueprint wireframes

From 14.7 a blueprint wall is the wireframe of its built prism in the current view, as the design's Blueprints section gives it. Its lines are the edges of the same `WallPrism` output the built view draws, so the two cannot disagree:

- **Which regions.** `wallRegions` groups segments by drawn step and by whether they are blueprints, so a blueprint is its own region even at the step a wall under teardown shares. Each blueprint region draws its wireframe at the finished height: `height = wallHeightMeters`, `inset = taper`, `lift = wallHeightMeters * wallLift`, whatever its own step.
- **Which edges.** At the region's level, with the faces and cap decided by section 7.5 exactly as for a built region (held face widths, a line where the wall is too narrow for a prism, notches by `notchMinimumPixels`): every cap ring's edges, and for each visible face (5.4) the outline of its screen quad or triangle: its base edge, its two `P -> C` lines, and its cap edge. A line two faces share, or a face and the cap share, is one line. A wall that is a line when built is one line in the wireframe, along its centreline at the finished lift, its ends as the built line's (7.5). A free end is square in the wireframe as it is built (5.3): the cap ring runs to it, with the straight face's outline under it where that face shows. Seam edges between a blueprint region and another region are on its cap ring, so a blueprint region's wireframe is closed.
- **Openings.** A blueprint opening on any wall, built or blueprint, draws as lines in the same style: the outline of `openingFootprint` on the cap, at the cap's lift; from 14.10, where the notch draws, the notch's edges in place of it, and the outline of its elevation on each visible face between sill and head. The tool's placement ghost stays the filled plan drawing of 7.4.
- **The line.** Each line is a butt-ended band of `max(outlineWidthBlueprint / d, strokeMinimumPixels / d)` m at the level's density `d`, in `<Wall> outlineColor` at `outlineAlpha`, its two long edges feathered (7.9), built with `assets::appendOpenStroke` (`StrokeBands`, added by 14.12, which comes first). No fill, highlight, or tone. The height edges (the `P -> C` lines, the faces' base edges, a notch's edges) take the same line as the plan outline: one colour, opacity, and width for every line of a wireframe, with no key of their own. A thinner or dashed height edge was weighed and not taken: at the default zoom both are held at the one-pixel stroke minimum, so the difference would not show where it is most needed.
- **Order and strips.** Within a strip the wireframe draws after every solid region (7.1), so a wall under work shows its wireframe over its rising solid. Each line goes to the strip of the source edge it runs along, by 8.2's rule.
- **Rejected and undrawable graphs.** A graph `resolveWallBands` rejects, or whose view cannot be built (a cap ring not simple, a concave occupant ring), draws the rejected-graph centrelines in the committed pass, blueprint segments and built alike; there is no wireframe for it.

**The hand-over to the rising wall (14.7).** A blueprint segment at step 0 is its wireframe alone. Once work starts its region also draws the solid prism at its step's height, by 5.6, inside the wireframe: since the rising wall's inset is `taper * height / wallHeight`, its cap ring is the finished prism's section at that height, and its face edges lie on the wireframe's `P -> C` lines, so below the solid cap the wireframe's lines run along the solid's own edges. At completion the segment is built and the wireframe goes. A wall being torn down is not a blueprint and has no wireframe.

**Kept.** The wireframe is part of the wall view and keyed with it: the shape hash already holds each segment's state, and the region steps, `wallLift`, level, and revisions are the view key's. It is built with the view, never per frame.

### 7.9 Edges

A wall view is an instanced mesh, and the renderer draws an instanced mesh with no coverage of its own: its vertex is a position and a colour, its fragment's alpha is the vertex's, and nothing is multisampled. A hard triangle edge at an angle is therefore a staircase. So the view carries its edges' coverage itself: every edge the eye can pick out is a ramp of alpha baked into the mesh, `f = 1 / d` m wide, one pixel at the level's density `d`. Both ends of a ramp have the edge's own colour and only the alpha differs; the vertex alpha is interpolated straight and the colour premultiplied by it per fragment, so a ramp has no halo.

**The profile.** `assets::featherProfile(near, far, f)` gives a band's lines: clear at `near - f / 2`, at its peak from `min(near + f / 2, far - f / 2)` to `max(near + f / 2, far - f / 2)`, clear at `far + f / 2`, the peak `min(1, w / f)` for a band `w` wide. It is the band's coverage of a window `f` wide, so a transect across it sums to `w` whatever `f` is: a band wider than a feather is whole between two ramps centred on its edges, a band as wide as one (every stroke held at a pixel) is one line at its whole alpha with a ramp either side, and a narrower band keeps the same reach at a lower peak. With a hard near edge the profile starts on that edge, whole, and only the far edge ramps; a band under half a feather wide has no whole part and starts at `2w / (w + f / 2)`, which keeps the sum.

**A line turned back.** A stroke's line `o` from the ring is shorter than its edge by what the two mitres take, and an edge shorter than that leaves it running backwards, its triangles turned over across their neighbours: the inner lines across a Light cap's free end, or along any short edge between two corners that turn the same way. Such a line ends one of three ways, tried in this order.

1. The edge has gone from the line, and its two neighbours' own lines at `o` meet: both ends go to that point, at the line's coverage. A chamfer across a corner is the case. Neighbours that turn against each other by more than the mitre limit allows a corner (their normals' sum shorter than two over the limit) are not taken to meet: they are a narrow ring's two sides, and a hair off parallel, as a wall's sides are once its corners are rounded to the millimetre, their lines would meet far down the ring.
2. The neighbours' lines do not meet (the ring's two sides run against each other, a ring narrower than the stroke reaches) and the line is one of the stroke's whole ones: both ends go where the two mitres meet, at the coverage the profile has that far from the ring, and the ramp's line beyond goes with it. Two mitres at their whole length meet no further along either than `o`; one held at the mitre limit lies flatter than its bisector would and can meet the other a little past `o`, under twice as far along, which is still over the short edge and no further from it than `o`, and the line ends there as any other does. The stroke's whole part has met itself from two sides and is drawn once, to the ring's centre line, so a top stroke wider than its cap is not blended twice.
3. Otherwise the line is a ramp's alone, in a ring wider than the stroke and narrower than the stroke and a feather: the neighbours keep their lines, so the two sides' ramps cross along the ring and are blended one over the other, and the short edge's own ramp is a triangle to where the mitres meet, at the profile's coverage there. Two ramps of coverage `a` and `b` in a stroke of alpha `s` blended so give `s * (a + b - a * b * s)` where the two coverages' sum, `s * (a + b)`, was meant: short by `a * b * s * s`, at most a quarter of `s` squared on the line where each ramp is half (0.64 for 0.8 at an alpha of 0.8), over less than a feather's width.

Vertices moved to one point are one vertex to the triangles, and a triangle with two corners the same is not drawn. Two mitres that each have a bisector lean to the line's side of the edge and meet there; the mitre of a turn of 180 degrees is the incoming edge's normal and does not, so a ring doubled straight back on itself at an end of the short edge (a turn within a float's rounding of 180 degrees) leaves the line as its mitres put it, turned back, the edge's own triangles over their neighbours between line ends that are each within the mitre limit times `o` of an end of the edge. No wall outline, cap, or opening is such a ring.

The three ways are for a line its own edge turns back. Two long sides nearer each other than the stroke reaches, with no short edge where they close (a needle's two sides, a flat triangle's), are not that: each side's lines run past the other's as they fall, and the two bands are drawn one over the other, some of their triangles turned over.

In any ring, none of a stroke's vertices is further from the ring than the mitre limit times its line's `o`, which is what the cull box's reach in section 9 counts on. A mitred vertex is that by its mitre. A meeting point (the neighbours' lines' in way 1, the mitres' in ways 2 and 3) is used only when it is within that distance of the short edge or of the edge either side of it; one further off is dropped, and its line falls to the next way or stays as its mitres put it. The geometry puts every such point inside the distance already (way 1's within its corner's mitre, the mitres' within `o` of the short edge or within the far end's own mitre), so the test turns nothing away in a ring whose turns are under 180 degrees; it is there so that no input can send a vertex across the map.

**Every kind of edge in a wall view.**

| Edge | How it is drawn |
|---|---|
| A stroke's two edges (top stroke, silhouette) | Ramps: `appendFeatheredClosedStroke` (7.2) |
| The silhouette: a cap or a face against whatever is behind the wall | Under the silhouette stroke. The fill is cut hard on the stroke's centre line; the stroke, whole there and ramping out on both sides, is the edge. Drawn at the level's density this composites to the fill's, the stroke's, and the ground's box coverage of each pixel |
| A cap ring: the cap against its faces, and a notch's edges | Under the top stroke, the same way. At `topOpacity` 0.8 a fifth of the step between cap and face shows on the centre line |
| The highlight's two long edges | Ramps, clipped to the cap (7.3) |
| The highlight's ends | Hard, along the mitre: against the neighbouring edge's band where that is lit too, otherwise against the cap, a step of `lighten` at most a band wide |
| Two faces of different tone sharing an edge | A ramp `f` wide of the face painted later, out from the shared edge over the other, its two ends run along the other face's edges so it stays on that face. The edge is named by its two ends on the ground and how far up each is, which both faces hold alike. It is one-sided, so the seam reads half a feather toward the face painted first |
| Pieces of clipped faces (5.4) that meet along part of an edge only | Hard: the pieces share no whole edge |
| An opening's outline on the cap | A feathered closed stroke centred on the footprint's edge, appended after every part that ends on that edge: the leaf or frame, a door's jambs, and its seam are cut hard beneath its centre, and it is painted over their cut ends. A window's glass and mullions end inside the frame and are painted over the outline |
| An opening's glass | `appendFeatheredRectangle`: it lies inside the frame on every side, so all four edges are ramps over the frame, the corners' coverage the product of the two sides' |
| A door's jambs | `appendFeatheredSideBand`: cut hard on the footprint's edge on three sides, under the outline as the leaf is; the edge over the leaf is a ramp. No part of an opening is a ramp against another part's ramp |
| An opening's mullions and door seam | `appendFeatheredLine`: the two long edges ramps, the ends cut square. A seam's ends are on the footprint's edge, under the outline; a mullion's are on the glass's edge, the middle of that edge's ramp, a line's width long |
| A line wall's band (7.5) | `appendFeatheredLine`: the two long edges ramps, the ends cut square and hard. A free end is the wall's own; an end against a standing wall lies on that wall's cap edge, where its strokes run; an end at a point shared with other lines lies inside their bands. A door's or a window's band in a break has the line's two ramps and meets the line end to end, hard |
| A chunk cut (7.7) | No edge: a triangle cut in two keeps its colours along the cut, alpha included, so a ramp crosses it unbroken |

The lines of a blueprint wireframe (7.8), the floor's strokes (17.8), and its joints (17.5) are bands of the same profile, and a floor's face has the two-tone ramp over its floor (17.6).

**How soft, and where it steps.** A ramp is `f` in the view's metres, so on the screen it is `c / d` pixels wide at a camera density `c`: one pixel where the view is drawn at its own level's density, wider and softer zoomed in past it, and under a pixel zoomed out below it, where it smooths less the further out and an edge steps again as a hard one does. A level is drawn from its own density up to the next level's (7.5), at most twice its own, so with every level built (14.5) a ramp is from one to two pixels wide at every zoom. With only the reference level built, a ramp is one pixel at the default zoom, 24 px a metre; closer in it is 2.7 px at 64 px a metre and 6.7 at the closest zoom, 160, soft enough there that a one-pixel stroke reads as a blurred line 13 px across; further out it is half a pixel at 12 px a metre and a twelfth at the farthest zoom, 2, where edges are stepped.

**Where coverage is kept.** The build holds each vertex's coverage apart from its colour's alpha and multiplies the two only as the vertex is written (`FeatherLine::coverage`), and each ramp is its own strip of triangles reaching half a feather either side of the true edge. A renderer that took coverage as a vertex attribute could sharpen it about one half by its screen-space derivative, one device pixel wide at any zoom at or above the level's density, from this same mesh; that is cedar's to add, and nothing here depends on it.

## 8. Draw order: depth strips

### 8.1 Cutting

The cutter moves from `ItemView.cpp` to `libs/assets/assets/DepthStrips.{h,cpp}` and takes what it reads from items as an occupancy input:

```cpp
struct StripOccupant {
	std::vector<std::vector<glm::vec2>> rings;  // convex pieces of its plan shape, metres from the pivot
	float liftMeters = 0.0F;                    // how far it reaches up the screen
	std::uint32_t id = 0;
};
[[nodiscard]] StripCut cutDepthStrips(std::span<const std::vector<glm::vec2>> colliderRings,
                                      std::span<const StripOccupant> occupants, const ViewConfig& config);
```

The cutter finds an occupant's extent in a band with `ySpanAt` (`ItemView.cpp:482`), one top and one bottom, which is right only for convex rings, so an occupant's rings are convex pieces: a part's footprint for an item, and for a wall each band ring and each junction ring of the region separately, several occupants sharing the region's lift. `WallOffset.h` does not promise that a junction ring is convex, so the draw-order slice (14.6) pins it with `WallOffset.test.cpp`'s `JunctionRingsAreConvex`, over the junction cases its existing tests build (corners from 30 to 180 degrees, tees, four-way crosses, mixed thicknesses, near-straight steps). A concave occupant ring is a defect, as a loop that insets away is (5.3 step 4): the cutter reports it with one `LOG_WARNING` naming the graph, and that graph draws its rejected-graph drawing. An interval of a band holds a strip when an occupant overlaps it there, and the strip records which occupants have pieces in it, with x ranges, and its screen box from their shapes raised by their lifts. `assets::stripLayout` passes the turned collider rings and one occupant per placed part (its footprint and `topMeters * heightRatio`), and its layouts are unchanged by the move; a wall passes its footprint loops and its regions' convex rings as occupants, every interval of a wall holding one. The rules are the rotatable design's sections 6.7 and 8 unchanged: bands at every collider vertex x and wherever two intervals' gap reaches the outline's whole width, split to at most `depthStripWidthMeters` and a southern-edge rise of `depthStripRiseMeters`; a strip per occupied interval per band, joined across gaps narrower than the outline; anchored at the interval's southern edge's largest y in the band; merged within `depthStripMergeMeters`. The layout depends on the footprint and the config, keyed by `footprintHash` and the config revision, never on the view, level, notches, or heights; only the strips' boxes follow the lifts. A band across a room has two strips, the north wall and the south wall.

### 8.2 What goes in each strip

Nothing of a wall lies outside its footprint but the outer half of its strokes, so every triangle of a wall view goes to a strip. Each goes to the interval its unlifted source geometry lies in, never to the one nearest on the screen: a face by the plan strip between its edge and the edge's moved line, the cap by its plan shape, a highlight, a sill top, or an opening drawing by its plan position, each clipped to the band (screen x is plan x, and each face's map from plan to screen keeps x) and assigned to the interval holding it. A stroke edge goes to the interval of the source edge it runs along: a top stroke's cap edge, unlifted; a silhouette edge, the cap edge, face edge, or base edge of the source polygon it lies on (collinear within 2 mm). In the full-height view the lifted cap of the southern of two east to west walls 0.5 m apart reaches over the northern one on the screen, and this rule still puts each wall's drawing in its own strip.

Strips are stored in ascending anchor, ties left to right, each one contiguous index range. A strip's box is its bands' x range widened by the stroke half width, and in y from its highest drawn point (its interval's northern edge raised by the region's lift and the stroke half width) to its southern edge plus the stroke half width.

### 8.3 Into the stream

`assets::Upright` gains `std::uint32_t wallGraph = kNotAWall` and `std::uint16_t wallChunk`; with them set, `strip` names the strip in the chunk, `position` is the graph's origin, and `anchorY = origin.y + anchorLocalY`. `WallViews` keeps each graph's uprights in world coordinates, sorted by anchor (walls do not move). `WorldDepthGather::gather(ctx, std::span<const std::span<const Upright>> wallStretches, out)` takes one pre-sorted span per visible graph and merges them with `std::inplace_merge` as it merges chunks' statics; `stripUprightCount` counts wall strips with item strips, and both take planner mesh ids after the template slots.

`InstancedEntityRenderer::emitSorted` takes a `WallViews&` and handles an upright with `wallGraph` set before the template check, as it handles an item strip: it settles the graph's level at its first strip in the frame (the nearest ready level meanwhile), places the strip in `RunPlanner` with its box, and adds one `InstanceData` (origin, rotation 0, scale 1); at `close`, consecutive strips of one chunk in a layer are one ranged `drawInstanced`. Colonists and the selection outline close runs where they fall. A wall view is a GPU-resident mesh drawn by index ranges through `Primitives::drawInstanced` and the base shader, as an item view is: no new draw call, shader, or pass.

### 8.4 Against colonists, items, trees, and doorways

A wall strip is an upright like an item strip, and the rotatable design's section 8 holds for it: on any vertical line, of two things whose footprints are disjoint, the one further south draws later. A colonist north of a wall is covered by its cap and face; south of it, the colonist draws over the wall. Inside a room the colonist sorts after the north wall's strip and before the south wall's. Since a wall's drawing stays within its footprint and above it, an item or colonist flush against a wall's side or foot overlaps no part of it out of order. A placed item's strips and a tree sort against wall strips by anchor, so a storage container flush inside a south wall is partly covered by that wall's cap, and a shelf inside a north wall draws over it. In the stream walls draw after short flora and groundcover, which draw before every upright. The anchor errs one way, by at most the rise, as for items.

The footprint is uncut at openings, so a doorway is inside the wall's interval: a colonist walking through a door sorts behind the wall's strip until the colonist's feet pass its southern edge and in front after it, covered by the leaf and the lintel while in the opening.

### 8.5 Prior art

The mainstream engines sort each renderer by one point on one axis: Godot's `y_sort_enabled` draws nodes with a higher Y position in front ([CanvasItem](https://docs.godotengine.org/en/stable/classes/class_canvasitem.html)), Unity's custom transparency sort axis orders 2D renderers by their distance along it ([2D renderer sorting](https://docs.unity.com/en-us/engine/current/manual/unity2d/sprite/sort-sprites/2d-renderer-sorting)), and Unreal's `SortAlongAxis` translucent sort policy projects each primitive onto a fixed axis ([ETranslucentSortPolicy](https://docs.unrealengine.com/4.26/en-US/API/Runtime/Engine/Engine/ETranslucentSortPolicy__Type/index.html)). With one point per renderer, a long or angled object sorts right along its length only when it is split into several renderers, each with its own point; none of those pages does that split for the author. Depth strips are that split, made from the footprint by the rule placed items use, so walls keep the norm's one-key painter sort with no per-pixel depth.

## 9. Caching and cost

`worldview::WallViews` (`libs/world-view/world/rendering/WallViews.{h,cpp}`), owned by `EntityRenderer` beside its `InstancedEntityRenderer`, holds everything walls draw. `kUploadVertexBudget` and `kEvictAfterFrames` are in `libs/world-view/world/rendering/RenderBudgets.h` as `inline constexpr`, beside `UploadBudget`: one a frame, held by `EntityRenderer`, spent first by the walls' uploads and then by the uprights', each in its own queue's order. A frame that has spent the budget uploads nothing more; its first upload goes whatever its size, so a view larger than the budget still arrives.

| When | Work |
|---|---|
| Each `ConstructionWorld::version()` change | `wallGraphShapes` over the world (as the existing cache resolves every graph); each graph matched to its record by `shapeHash`. An unchanged graph keeps everything below |
| Each graph shape's `footprintHash` and config revision | The strip cut (8.1) and the graph's plan box |
| Per frame, per graph with an unfinished segment | Progress read and quantised; when a step changes, `wallRegions` for that graph alone and its views rebuilt. Graphs with every wall built read nothing |
| Per (graph, regions, `wallLift`, level, config revision), at its first want | `buildWallView`, then `uploadInstancedMesh` per chunk at one instance. The reference level builds on the main thread in the frame the graph's key moves and uploads outside the budget in that frame's draw, so a wall never pops in. Any other level is wanted by a frame that draws its graph with the camera at that level and does not have it, and goes to a `LevelBuilder<WallViewKey, WallView>`, whose key owns its `WallBuild` snapshot (shared, immutable, the one the reference view was built from) and is compared by graph, level, and the level's view key (the shape hash, region steps, lift, wall height, the level's density, and both revisions). A finished view is uploaded within the frame's `UploadBudget`, in the order the builds finished, if its key is still the graph's; one keyed since is dropped. Each visible graph draws one level a frame: the camera's when that is on the GPU, else the nearest level that is, the finer of two as near, and the reference level always is. A level whose build fails (a chunk past the vertex limit at that density) is remembered by its key and not asked for again while the key stands; the nearest level draws in its place, and a view the level kept from before a config change is released when the build fails, so no graph goes on drawing an older config's view. Whether a graph has a view at all is the reference level's answer: one whose reference view could not be built is left to the flat pass at every zoom |
| Release | A level other than the reference not drawn for `kEvictAfterFrames` is released, in the frame it falls due. The walk that finds them, every graph's levels, runs in the first frame one could be due and not before: an upload sets that frame `kEvictAfterFrames` on, a walk sets it from the levels it leaves, and a `sync` that moves keys asks for a walk at the next draw, since the level list and with it the reference level may have moved. A level still being drawn so costs one walk each `kEvictAfterFrames`, about 30 s. A graph's reference view at the current `wallLift` stays while the graph exists. When a revision alone moves a level's key (a config change that leaves the shape, steps, and lift as they were), the level's old view draws until its replacement is uploaded. When the shape, the region steps, the lift, or the level's density moves it, the old view's meshes are another wall's shape: every level but the reference is released at once, and the reference view, rebuilt that frame, draws until the camera's level arrives |
| Per frame at rest | Cull each graph's box; append each visible graph's uprights span; per visible strip a box test in the planner; one ranged draw per run; one comparison for the release walk's frame. No geometry, tessellation, upload, or walk of the graphs' levels |

A graph's cull box is its footprint's box grown by `wallStrokeReachMeters` at the coarsest level, where a stroke held at its least pixels is widest in metres (half the wider of the silhouette and top strokes as held there and half a feather, times the mitre limit of four, the furthest a stroke's corner reaches: 2 m at 2 px a metre), and up the screen by its greatest lift. The one box holds every level's view. The reference view of every graph, in view or not, is built on the main thread by the `sync` of the frame its key moves in. The flat pass draws before the views do and has to know which graphs have no view, and a graph the camera pans to draws at once, with no build in the pan. One graph's key moves when that graph changes. Every key moves together on a view switch (it changes `wallLift`), a wall height change, or a config reload, and that frame costs one `buildWallView` a graph: `sixtyBuildingBaseViews` in `WallView.bench.cpp` times exactly that frame for a base of 60 buildings.

Every other level is built off the main thread. The `LevelBuilder`'s worker thread takes the wanted keys oldest first, a batch the size of its task pool at a time, and builds each batch on the pool; a key wanted in one frame and not in the next is dropped if its build has not started, so a level the zoom passed through costs nothing. A zoom that crosses a level therefore does this much on the main thread: one `want` a visible graph without the level, each frame until it arrives, and then the uploads, at most `kUploadVertexBudget` vertices a frame over walls and uprights together (a frame's first upload goes whatever its size).

Rough counts, for one Standard wall alone in the short-wall view:

- A face per drawn outline edge, 2 triangles (one where an edge dropped); about half of a loop's faces show. A notch adds three edges on each side.
- Edges (7.9): a stroke is three or four vertices a ring point and four or six triangles a segment, fewer where a line turned back; a seam between two faces adds four vertices and two triangles; the highlight's strips, one to three a lit edge, are each cut against the cap's own triangles that their box touches. In `WallView.bench.cpp` the one wall at 45 degrees is 74 vertices and 67 triangles, and a view of the 60-building base averages 243 vertices and 195 triangles.
- Strips: a wall square to the screen east to west is one strip (its bands merge); north to south, one; at 45 degrees the rise rule makes bands at most 0.1 m wide, about 7 strips a metre of wall, none merging.
- A 10 m wall at 45 degrees: two faces show (the south-east long face, `0.04 + 0.2 * 0.707 = 0.181 m` wide, and the south-west end); clipped at the band edges the cap, faces, highlight, and two strokes come to about 1,000 triangles and 1,500 vertices, about 40 KB on the GPU at 26 bytes a vertex and the same on the CPU. Square to the screen the same wall is under 50 triangles.

At far zooms the strips per metre stay, so a base of angled walls seen at 2 px a metre is thousands of uprights a frame. The detail levels bound it: at the 2, 4, and 8 levels every stock wall is a line (7.5), one band a wall and one more for each built opening on it, so its triangles are few, and the cost left is the uprights, which the perf plan (9.1, step 3) measures at zoom 0.25.

Free at rest needs the shapes cached against `version()`, the strip cut per footprint hash, views per (graph, regions, lift, level, revision) resident on the GPU, and each graph's uprights kept sorted between frames.

### 9.1 Perf plan

Each slice's timing follows the machine-load rules in `CLAUDE.md`; nothing here is measured.

1. First, a scripted base, its own slice (14.1) and on `main` before any branch is compared: a `town` view in `scripts/perf.mjs` (`kViews`) that, after launch, calls a new `/api/dev/test-base?at=<x>,<y>&buildings=<n>`, which commits `n` built foundations and closed rooms of walls (half square to the screen, half at free angles, one door each) on open ground at the Quick Start landing and spawns colonists walking in and out. `perf.mjs capture` has no view with walls without it.
2. What can move: the committed pass (wall tessellation leaves it), the upright stream's length and draw count (wall strips join it), `RunPlanner`'s work, view builds and uploads on a construction change, a progress step, and a view switch, and memory.
3. Where it shows: the `town` view with 60 buildings at zooms 0.25, 1, 3, and 8 (`--zooms 0.25,1,3,8`), and a view switch over it.
4. How: `node scripts/machine-load.mjs` before and after, timing only on `idle` or `mostly-idle`; `node scripts/perf.mjs capture --view town --zooms ...` on the branch and on `main`, the verdict from `node scripts/perf.mjs compare`, and `uprightDrawCalls` from `what=uprights` and the wall counts from `what=walls`. Even with `main` or faster is recorded and done; worse with both checks `idle` is acted on; worse under any load is written "worse under load, unconfirmed" and left to the nightly batch. If the uprights at zoom 0.25 measure too high, a wall at a level under 16 px a metre can be cut with `depthStripRiseMeters` scaled by `16 / d`, which keeps the overdraw under a pixel.
5. View builds are timed in `libs/world-view/world/rendering/WallView.bench.cpp`, in a new `world-view-benchmarks` target (14.4), made as `assets-benchmarks` is: one 10 m wall at 45 degrees, a 60-building base's reference views (a view switch), and one region's rebuild on a progress step.
6. The PR body's `Perf:` line names what could move, the views and zooms, and what was measured under which verdict.

## 10. The views

### 10.1 State

`worldview::WallLook` has two values, `ShortWalls` and `FullHeight`; the roofs work adds the third when roofs draw. It is a member of the game scene, `ShortWalls` when a game starts, never saved, as the overlay toggles are. `wallLiftFor(look, config)` is `config.walls.shortLift` or `config.heightRatio`, the one place either is read for walls. It changes how walls are drawn and nothing else: shapes, strip layouts, anchors, collision, nav, sight, selection, and tools read nothing of it.

### 10.2 The button

A `wall_view_toggle` button in `GameplayBar` beside `rooms_toggle`, built as that one is (`sitka::Button`, Secondary variant), with `onWallViewStep` in its `Args` and `setWallLook(look)` naming the state on its label ("Short walls", "Full walls"). `GameUI` passes it through like `onRoomsToggle`; `GameScene` binds it to `stepWallLook()`, which moves to the next state that exists, tells `WallViews`, and updates the label. There is no key for it.

### 10.3 Dev and state

`/api/dev/wall-view?view=short|full` sets the state. `/api/state?what=walls` reports `{view, lift, level, levels:[{pixelsPerMeter, viewsResident}], pending, graphs:[{segments, chunks, strips, regions, level, viewsResident}], stripsDrawn, chunksDrawn, viewBuilds, levelBuilds, viewKeys}`. `level` is the density of the level the camera picks, and `pending` how many graphs the last frame drew at another level because theirs at `level` was not on the GPU. A graph's `level` is the one it last drew at, its `chunks` that view's, and its `viewsResident` how many of its levels are on the GPU, which `levels` totals for each level. `viewBuilds` counts reference views built on the main thread, `levelBuilds` the other levels' views as they finish, and `viewKeys` the keys computed; all three holding still is how a test sees that an unchanged base rebuilds nothing at any zoom.

## 11. Doors and windows

### 11.1 The thickness picker

`ConstructionConfigStrip` shows thickness cards in opening mode as it does in wall mode: `setOpeningThicknesses(std::vector<ThicknessPresetInfo>)` from `GameUI::showOpeningThicknesses(registry)`, an `onOpeningThicknessSelected` callback in its `Args`, and the picked card from `DrawingStatus::openingThickness`. `DrawingSystem` holds `activeOpeningThickness`, starting at the registry's `defaultOpeningThickness()` (section 3.3),, set by `setActiveOpeningThickness`, kept for the game whichever type the Build menu picks. A card for a preset thicker than the wall under the pointer (the snap's segment) is disabled while the pointer is on that wall.

### 11.2 Refusing a preset thicker than the wall

`ConstructionValidator::validateOpening` takes the thickness preset (every caller passes it, the revalidation at `ConstructionValidator.cpp:993,997` that of the opening it revalidates) and refuses one whose `thicknessMm` is over the segment's preset `thicknessMm` with `ValidationCode::OpeningThickerThanWall` ("thicker than the wall"). The tool's preview goes red with the reason, its click is refused with its invalid-opening toast, and `/api/dev/opening` refuses with the reason. The validator is the rule; the disabled cards spare the player the refusal.

### 11.3 What each view draws

As section 7.4: in the short-wall view the notch runs from the cap to the sill, the cap steps in to the leaf or glass drawn as its plan drawing, and the head is not drawn; in the full-height view the notch runs from sill to head and shows as a recess in the face with the elevation set back, under a whole cap. Below the notch's level the opening draws across the whole thickness.

## 12. The indoor height rule

An item's height is the greatest `top` of its parts, flat parts among them (`assets::partsHeightMeters(const PartsAsset&)`, `PartsAsset.h`): the tops its view lifts, so the rule and the drawing read one number. Nothing in its definition marks it, and no definition has a field for indoors or outdoors.

Indoors is inside a room enclosed by built walls, doors and windows included: the faces `construction::detectRooms` finds (`RoomFace`, a ring and its holes), the same rooms `ecs::RoomDetectionSystem` names and the rooms overlay fills. A foundation alone, planned walls, and built walls that leave a side open enclose nothing. `construction::indoorHeightRefusal(const ecs::ItemOutlines& held, float itemHeightMeters, std::span<const RoomFace> rooms, std::int64_t wallHeightMm)`, beside `bodyRefusal` in `ItemClearance.{h,cpp}`, returns `PlacementRefusal::TooTallIndoors` ("Too tall for indoors") when the item is over the wall height and a ring of its collider or a flat footprint of it, taken in by `kFlushToleranceMm`, shares area with a room (`geometry::regionOfFills({{the ring}, {the room's ring and holes}}, {})` not empty, in micrometres).

The rule is over, not at, and both heights are whole millimetres (`construction::isOverWallHeight`): the wall's is `wallHeightMm`, rounded to the nearest millimetre when its config is read, and the item's is rounded the same way. The two heights come from two files through two parsers, and rounded alike an item authored at the wall's height is never over it whatever the two floats hold. An item exactly `wallHeightMeters` tall stands indoors and one a millimetre taller does not; a top of 2.5004 m is 2.5 m, and 2.5006 m is over.

A doorway is wall to an item. A wall's band runs whole across its openings (`wallOutlines`), so the wall rule, which runs first, refuses an item standing in a door or a window gap whatever its height, and the indoor rule never decides one. Read alone, a room's face follows its walls' centrelines through an opening, so the half of a doorway inside the centreline is the room and the half outside it is not; that line falls where the room's ring is built, and no rule rests on it.

`PlacementSystem::refusalAt` runs it after the wall rule (in `refusedAt`, the check under it, which the ghost reads for the item a refusal names), so every way an item is set up holds to it: the build menu's ghost, which shows the reason beside it as it shows the others; moving an item or placing a crafted crate, whose install target the same ghost picks; and the dev verbs (`spawn` and `package`'s target under `PlacementRules::Dev`, `place` through the ghost). `PlacementSystem` finds the rooms with `detectRooms` at the construction world's `version()` and keeps them as it keeps the wall outlines, only when an item over the wall height asks, so a ghost reads the rooms of the walls it reads in the frame they change and an item under the wall height costs nothing. `RoomDetectionSystem`'s records follow the world a frame later and have no revision a still ghost could watch.

Nothing else sets an item up. A crafted item's crate is a crate wherever it lies, indoors too, and has no target until the player picks one; a colonist installs a crate at the target the check took; what a colonist hauls or drops loose has no parts and no height.

A wall built round an item already standing is not refused, and the item stays where it stands: the wall tool reads an item's footprint and never its height, and a pending install target counts as standing. The room changes the next placement there: that item moved, or a second one beside it, is held to the rule like any other.

## 13. What later work adds

Each is the data the later system reads and where it adds it; nothing here is built in these slices.

- Shadows (WOR-1135, one soft-edge system for placed-item shadows, wall shadows, and sight edges) reads each graph's uncut footprint and each region's height from `wallGraphShapes` and `wallRegions`, and adds, in `WallShape`, the window patches: per window, and per door when door state says it is open, the two segments where the opening meets the footprint's two faces, with sill and head. It owns the 0.66 m a metre of height.
- Roofs add the third `WallLook` value and its label, and read the rooms, each region's cap loops at a lift (from `WallPrism::insetOutline`), `wallHeightMeters`, `faceTone` for their slopes, and `wallLiftFor`.
- The hidden-colonist reveal adds a query on `WallViews` for the wall strips drawn after a colonist's anchor whose boxes meet the colonist's, with each strip's plan pieces as polygons, as `assets::stripRegions` gives an item's.
- Door state adds an open flag per door to `WallBuild` and to the graph's shape hash: an open door's notch runs clear from the ground to its head and its leaf is not drawn.
- Work-driven procedural construction visuals (WOR-507) draw the material's wall-top pattern and the work invested on the cap loops, faces, and progress that `WallBuild` holds, replacing the cap's flat colour. The wall-top pattern is the `<Wall><Material><pattern>` block (section 17.2), given an emitter name of its own; there is no second pattern system. For a foundation under construction it reads the Floorboards emitter's rows in their emitted order (section 17.5), puts the sill beams and joists before them, and draws a prefix of that order by the work done; the built floor of section 17 is that order's last state. Without it, a foundation draws flat until it is built.
- Shadows also read each floor group's union from `floorGroups` (section 17.4) and `foundationHeightMeters`: by the design's rule a built floor's shadow is 0.15 * 0.66 = 0.099 m long.
- The enclosed-room tint is not built; drawn in a pass after the upright stream, as the player visibility cover is, it tints caps and faces over a room as it tints the floor, and the colonists and items in the room too, which is the enclosed look's decision.

## 14. Build order

Each slice is one piece of work, in this order, with its tests and its doc changes (section 16). Each key and function arrives in the slice of its first reader, and each deletion in the slice that removes its last reader. A slice that adds keys adds them with their ranges from the tunables table (section 3.5) and adds one row per key to its file's table-driven rejection test: for `view.xml`, `ViewConfigTest.AMissingKeyAnOutOfRangeValueAndAMalformedColourAreEachReportedByName` (`ViewConfig.test.cpp`); for the construction files, the `expectLookRejected` and `expectSnappingRejected` style of `ConstructionRegistry.test.cpp`, one helper per file and one table of rows, each row a bad value and the key its error must name.

### 14.1 A scripted test base and its perf view

Delivers `/api/dev/test-base?at=<x>,<y>&buildings=<n>` (built foundations and closed rooms of walls, half square to the screen and half at free angles, one door each, with colonists walking in and out) and the `town` view in `scripts/perf.mjs` that calls it after launch (9.1). It lands on `main` first, so every later slice can be compared against `main` with the same base. Touches `DevCommandHandler`, `scripts/perf.mjs`, `docs/technical/observability/developer-server.md`. Tests: the verb's answer lists the walls it built and `what=construction` agrees. Depends on nothing.

### 14.2 Face tone, shared by placed-item sides and walls

Delivers placed-item sides toned by bearing: a workbench front 0.56. Keys: `faceTone referenceAzimuthDegrees` and its `anchor` list in `view.xml` (section 3.5), with the rejection-table rows (too few anchors, bearings out of order, a tone over 1). The existing test's out-of-range row uses `light elevationDegrees`, which this slice deletes; it moves to `light azimuthDegrees` at 361. Touches `FaceTone.{h,cpp}`, `ItemView.cpp`, `ViewConfig.{h,cpp}` (`onlyChildren`, `onlyAttributes`, `differences()`), `view.xml`, the test view XML in `AssetRegistry.test.h`. Deletes `sideShade`, `<sideShading>`, `light elevationDegrees`, and `ViewConfig::ambient`, `diffuse`, `wrap`, `lightElevationDegrees`. Tests: `FaceTone.*`; `ItemView.test.cpp`'s shading tests rewritten to the workbench values; `ViewConfig.test.cpp:106-138` and `InstancedEntityRenderer.test.cpp:351-353,389` follow the keys. Every placed item's sides change: scenario 25's face steps and the asset manager's thumbnails show the new tones. Depends on nothing.

### 14.3 One opening drawer

Delivers `OpeningDrawing` (7.4) with the tool's placement ghost and every committed opening drawn through it: projected to the screen and drawn with `drawTriangles` in the committed pass and the preview pass, where they draw already. Nothing changes on the screen; a door and a window placed and built look as before. Touches `OpeningDrawing.{h,cpp}`, `DrawingSystem.cpp`. Deletes `drawOpeningFill`. Tests: `OpeningDrawing.DoorAndWindowShapes` (the leaf, jambs, and seam; the frame, glass, and mullion count by width), `OpeningDrawing.LineWidthsFollowTheDensity`. Depends on nothing.

### 14.4 Short walls at the reference detail level

Delivers every built wall as a short-wall prism (cap inset, faces toned, mitres, receding tips and dropped edges, outline, highlight, every join case of the design), built and flat regions in one graph with their seams, built openings and unbuilt openings on built walls drawn across the whole thickness on the cap (the unbuilt ones as ghosts), all from GPU-resident views, one view a chunk (7.7), at one level built for 24 px a metre. This slice feeds `wallRegions` the full step count for a Built segment and 0 for any other, so a wall under construction still draws flat until 14.7, and flat regions keep the existing progress alpha ramp until 14.7 replaces it (7.6).

The views draw after the committed pass's flush: `GameScene::render` calls `EntityRenderer::syncWalls(world, look)`, which syncs `WallViews` (so the flat pass learns which graphs have no view), then `renderCommitted` with those graphs' segments, `Primitives::flush()`, then `EntityRenderer::drawWalls(camera, width, height)`, which draws each visible chunk with one `drawInstanced`. `drawInstanced` draws at once while the committed pass's primitives wait for the flush, so drawing the walls inside `renderCommitted` would put them under the foundations; after the flush, flat blueprints, their openings, and the foundations lie under built walls. In that position short flora and groundcover draw after walls, so a cap lifted over grass north of its foundation draws under the grass until 14.6, and strokes keep their metre widths, thinning to nothing at far zoom until 14.5. From 14.12 the floor views draw after the terrain and before the committed pass (17.10).

This slice builds its one level with the face, cap, and stroke rules of 7.5 at 24 px a metre (`faceMinimumPixels`, `capMinimumPixels`, `strokeMinimumPixels`, so the 0.03 m outline and the highlight draw a pixel wide there, not 0.7), so the owner judges here the look the game keeps at the default zoom, the same before and after 14.5: a Standard wall's side strips held at 1 px (0.96 px by their taper), its cap 2.8 px, its south face 5.8 px, no notch; a Heavy wall with its full taper; a Light wall's side strips held at 1 px (0.72 px by their taper), its cap 1.6 px; running east to west, its south face 5.5 px (0.72 px of taper under 4.8 px of lift, a face far over a pixel, so its inset is not held). Keys (section 3.5): `wallHeightMeters` in `constraints.xml`; `walls shortLift`, `taperFraction`, `faceMinimumPixels`, `capMinimumPixels`, `strokeMinimumPixels`, and `wallHighlight widthFraction`, `insetFraction`, `lighten` in `view.xml`; range checks for the `rendering.xml` keys walls read (section 3.5). `readRendering` records a malformed colour in `rendering.xml` as a problem, so the colour rows of the rejection table hold for every colour key in the file: a bad colour stops a game load and refuses a reload. It also adds the live reload of `rendering.xml` through `/api/dev/view-config` and `renderingRevision()` (section 3.6), so every look key the owner judges here can be changed while the game runs. An opening's line widths on the cap are built for 24 px a metre in this slice, so they draw thicker zoomed in and thinner zoomed out until 14.5's levels. Touches `ConstructionRegistry`, `ConfigValidator`, `ViewConfig`, `DevCommandHandler` (`devViewConfig`), `WallOffset` (`wallRegionOutlines`), `WallPrism`, `WallShape`, `WallView`, `WallViews`, `StrokeBands`, `CommittedGeometryCache`, `DrawingSystem.cpp`, `EntityRenderer`, `GameScene.cpp`, `/api/state?what=walls`, `libs/world-view/CMakeLists.txt` (`world-view-benchmarks`, with `WallView.bench.cpp`). Deletes the built-wall and built-opening drawing in `DrawingSystem` and `CommittedGeometryCache` (built `WallBandGeom` entries and `outline`), the per-frame tessellation of wall rings, `WallStyle::builtEdgeDarken` (and `ConstructionRegistry.test.cpp:150`), the first-unbuilt junction rule (`CommittedGeometryCache.cpp:253-259`), and the interim comments at `DrawingSystem.cpp:2169-2170`, `GameScene.cpp:1086-1091`, and in `CommittedGeometryCache.h`. Tests: `InsetOutline.*`, `WallRegions.SeamsWithoutSlivers`, `WallRegions.JunctionGoesToTheGreatestProgress`, `WallShape.*` (built and flat), `WallView.FaceWidths`, `StandardStripsHeldAtOnePixel`, `ThreeRangesByWidth`, `BoxBesideAPrismAndUnderADoor`, `BoxJoinsDrawWhole`, `HighlightOnLitEdgesOnly`, `InnerRingShowsItsSouthFace`, `UnbuiltOpeningOnBuiltWall`, `WallViews.Unchanged*`, `WallViews.ConfigReloadRebuildsWithoutStaleViews` (a taper and a glass colour change each reach the screen through one reload, every view replaced, none left at the old revision), `DevCommandHandler`'s `ViewConfigReloadsRendering`, the chunk test, and the rejection-table rows. Depends on 14.2 and 14.3.

### 14.5 Detail levels and small sizes

Delivers a view per wall detail level, chosen by the camera, with the face, cap, line, and stroke rules at each level: far out a wall is a line in its own colour, and none is missing. The default zoom looks as it did after 14.4. Keys: `walls detailLevels`, `lineOutlineMix`, `strokeWallFraction`, `strokeThinBelowPixelsPerMeter` (section 3.5). Touches `view.xml`, `ViewConfig`, `WallView`, `WallViews` (the `LevelBuilder`, `RenderBudgets.h`, the shared upload budget). Tests: `WallViewTest.SmallSizes`, `WallLevelsTest.FinerLevelBuildsOffThread`, `WallLevelsTest.LevelFollowsItsGraphsKeys`, and the rejection-table rows. Depends on 14.4.

### 14.6 Walls in the draw order

Delivers colonists, items, and trees sorted with walls by depth strips; walls draw after short flora and groundcover. Touches `DepthStrips`, `ItemView.cpp`, `WorldDepthSort.{h,cpp}`, `InstancedEntityRenderer`, `EntityRenderer`, `WallView`, `WallViews`, `GameScene.cpp`. Deletes `EntityRenderer::drawWalls` and its call after the committed pass (`syncWalls` stays), and `ItemView.cpp`'s copy of the cutter. Tests: `WallOffset.test.cpp`'s `JunctionRingsAreConvex`, `WallView.StripsFollowTheirSource`, the sorting tests, `CullBoxReachesUpByTheLift`; `ItemView.test.cpp`'s strip tests stay green. Depends on 14.5.

### 14.7 Walls rise and fall with work

Delivers walls rising from their full footprint as they are built and running down as they are torn down, with step faces where heights differ, and every blueprint wall and blueprint opening drawn as its wireframe (section 7.8) in the wall views, sorted with the uprights, the rising solid growing inside it. The wireframe belongs here because this slice owns the look from blueprint to built: it decides what a step-0 region and a wall under work draw, and both are the wireframe's hand-over. Keys: `walls heightStepMeters` in `view.xml`; `<Wall> outlineAlpha` in `rendering.xml`, renamed from `outlineAlphaMin`; `<Wall> outlineColor` and `outlineWidthBlueprint` take the wireframe (section 3.5). Touches `WallShape` (progress steps; regions split by blueprint state), `WallView` (the wireframe), `WallViews` (the per-graph progress read), `view.xml`, `ViewConfig`, `rendering.xml`, `ConstructionRegistry`, `ConfigValidator`, `CommittedGeometryCache`, `DrawingSystem.cpp`. Deletes the flat wall drawing of 7.6 and the flat openings on it (`CommittedGeometryCache`'s unbuilt `WallBandGeom` entries and their `OpeningGeom`s, `renderCommittedWalls` but for the rejected-graph centrelines, and the flat openings in `renderCommittedOpenings`), the ghost of an unbuilt opening on a built wall (7.4), `WallStyle::blueprintFill`, `progressAlphaMin`, `progressAlphaMax`, and `outlineAlphaMax` (and their reads in `ConstructionRegistry.test.cpp`'s `Rendering_RealFileValues` and `Rendering_MalformedColor_KeepsDefault`), `OpeningStyle::outlineWidthBlueprint`, `progressAlphaMin`, and `progressAlphaMax`, and `blueprintProgress`'s use for walls and openings. Tests: `WallRegions.WallUnderWorkIsItsOwnRegion`, `BlueprintIsItsOwnRegion`, `ProgressQuantisesToTheHeightStep`, `WallView.PartialHeight`, `BlueprintIsTheBuiltEdges` (at the 24 and 16 levels, in both views, a blueprint wall's lines are its built view's face outlines and cap rings, within 1 mm: a Standard wall at 24 its strips, cap, and south face; a Light wall at 16, a line, its centreline at the finished lift), `RisingWallInsideItsWireframe` (at half progress the solid cap ring is the wireframe prism's section at half height, within 1 mm), `BlueprintOpeningIsItsOutline` (on a blueprint wall and on a built one, four lines round `openingFootprint` at the cap's lift, no fill), `WallViews.ProgressStepRebuildsOneGraph`, `TeardownRunsDown` (no wireframe), `CommittedGeometryCache`'s `NoFlatWalls` (only rejected graphs), and the rejection-table rows. Scenario 31: a blueprint wall in each view is lines only, the short prism's and then the full prism's; once a colonist starts it, the solid rises inside the lines. Depends on 14.6, and is built after 14.12 (section 14.12 gives the reason). The `<Foundation>` blueprint keys stay; this slice deletes the wall's and the opening's only.

### 14.8 Full-height view and its button

Delivers the button stepping between short and full-height walls, and `/api/dev/wall-view`. Touches `GameplayBar`, `GameUI`, `GameScene`, `WallViews`, `DevCommandHandler`. Tests: `WallViews.ViewSwitchBuildsTheOtherLift`, the full-height face widths. Depends on 14.6.

### 14.9 Opening thickness

Delivers thickness presets, the picker in the door and window tools, the refusal, and the dev and state fields. Keys: `<Thickness>` presets and `<Opening defaultThickness>` in `materials.xml` (section 3.5). Touches `materials.xml`, `ConstructionRegistry`, `ConfigValidator`, `ConstructionWorld` (`addOpening` and its callers), `ConstructionValidator`, `DrawingSystem`, `ConstructionConfigStrip`, `GameUI`, `GameScene`, `DevCommandHandler`, the construction state JSON. Tests: `OpeningThickerThanWallIsRefused`, `SplitKeepsOpeningThickness`, `DefaultThicknessNamesAPreset`, and the rejection-table rows. It shares `ConstructionRegistry`, `DrawingSystem`, `GameScene`, `GameUI`, and `DevCommandHandler` with 14.7 and 14.8, so it runs after them.

### 14.10 Notches, slabs, and elevations

Delivers the notch with its detail threshold, slabs, sill tops, the short-wall view's leaf and glass at their own thickness, the full-height recess and elevations, and a blueprint opening's wireframe on the faces (its elevation's outline between sill and head) and on the notch where it draws (section 7.8). Keys: `<Type> sillMeters`, `headMeters` in `materials.xml`; `walls notchMinimumPixels` in `view.xml` (section 3.5). Touches `materials.xml`, `view.xml`, `OpeningGeometry` (`openingLeafFootprint`, `openingHalfThicknessMm`), `WallPrism` (`notchOutline`, slabs), `WallShape` (notch specs), `WallView`, `OpeningDrawing` (elevations). Deletes the whole-thickness opening drawing at the levels that draw the notch. Tests: `WallNotch.*`, `WallView.NotchByLevel`, `InsetOutline.DoorBesideACorner`, `NotchBesideASeam`, `LeafFootprintTakesItsOwnThickness`, `WallHeightUnderAHeadIsRefused`, `BlueprintOpeningIsItsOutline` extended to the elevation's outline on the faces and the notch's edges, and the rejection-table rows. Depends on 14.9.

### 14.11 The indoor height rule

Delivers "Too tall for indoors". Touches `PartsAsset.h`, `ItemClearance.{h,cpp}`, `PlacementSystem.{h,cpp}`, and a test definition `assets/world/misc/TestOverWallBox/TestOverWallBox.xml` (TestTallBox's shape, 3.0 m tall, plain colours, spawned only by the dev tools). Tests in `ItemClearance.test.cpp`, `PartsAsset.test.cpp`, and `PlacementSystem.test.cpp`; scenario 31's indoor steps. Depends on 14.4 (`wallHeightMeters`); the one slice that may run beside others, 14.5 to 14.10.

### 14.12 Foundation step, floor colour, and floorboards

Delivers every built foundation drawn as section 17 gives: its floor in its own colour with floorboard joints, running along the board direction each foundation stores, its step's faces below its south edges, the seam between built floors, and the silhouette, from GPU-resident floor views at every wall detail level; the wall's colour from the `<Wall>` block's own palette; the pattern blocks read live by `/api/dev/view-config`; and `/api/state?what=floors`. A blueprint foundation and one under construction keep their committed-pass drawing, in the floor colour, with their step as wireframe lines (section 17.9). Keys (section 3.5): `foundationHeightMeters`, `floorDirectionToleranceMeters`, and `floorDirectionMinimumRunMeters` in `constraints.xml`; `floors boardMinimumPixels` in `view.xml`; the `<pattern>` children `jointColor`, `boardWidthMeters`, `boardLengthMeters`, `jointWidthMeters`, `rowStaggerFraction`, `rowJitterFraction`, the floor palette, and the `<Wall>` pattern palette in `materials.xml`, each with its rejection-table row.

Touches `constraints.xml`, `view.xml`, `materials.xml` (the Wood floor palette, the `Floorboards` emitter and its keys, the `<Wall>` Wood `<pattern>`, and the header comment), `rendering.xml`, `ConstructionRegistry` (`MaterialDef::floorPattern`, `wallPattern`, `FloorboardsLook`, `readPatterns`, `loadPatterns`, `floorPatternRevision()`, `foundationHeightMeters`, and the two floor-direction constraints; a `<Wall>` material's own `<pattern>` and palette are read whether or not a `<Foundation>` material has its name), `ConstructionValidator` (its foundation touch test is `geometry::vertexTouchesRing`, which `geometry::ringsTouch` and the floor groups are built on), `ConfigValidator` (`validatePatterns`, the constraints), `ViewConfig` (`FloorLook floors`), `DevCommandHandler` (`devViewConfig`, `what=floors`, `floorBearingDegrees` in `what=construction`), `ConstructionWorld` (`Foundation::floorDirection`, set in `commitFoundation`, `reshapeFoundation` on a blueprint, `commitExtension`, and `removeFoundation` for an extension left without its target), `libs/sim/construction/FloorShape.{h,cpp}`, `libs/world-view/world/rendering/Floorboards.{h,cpp}`, `FloorView.{h,cpp}`, `FloorViews.{h,cpp}`, `StrokeBands` (`appendOpenStroke`), `EntityRenderer`, `WallViews.cpp` (the wall pattern), `CommittedGeometryCache`, `DrawingSystem.cpp`, `GameScene.cpp`, and the test XML in `AssetRegistry.test.h` and `ConstructionRegistry.test.cpp`.

The committed pass draws no built foundation: `DrawingSystem::renderCommitted` and `CommittedGeometryCache` hold unbuilt foundations only, `FoundationStyle` has no built edge, and a material has its two patterns and no shared one.

Tests (section 17.13), the rejection-table rows, and scenario 31's steps (section 17.13). Depends on 14.5 (`walls detailLevels`, `strokeMinimumPixels`, `LevelBuilder`, `RenderBudgets.h`, the shared upload budget) and, through it, on 14.4; nothing in it depends on 14.6 to 14.11. 14.7 comes after it: its wireframe uses `appendOpenStroke` and the two patterns, and both slices work in `CommittedGeometryCache::refresh`, `renderCommitted`, the `rendering.xml` and `materials.xml` loaders, `StrokeBands`, and `WallViews.cpp`. With 14.6 to 14.11 it shares `EntityRenderer`, `GameScene.cpp` (14.6, 14.8), `ConstructionRegistry`, `ConfigValidator` (14.7, 14.9, 14.10), `DrawingSystem.cpp`, `CommittedGeometryCache`, `rendering.xml` (14.7), `materials.xml` (14.9, 14.10), `view.xml`, `ViewConfig` (14.7, 14.10), and `DevCommandHandler` (14.8, 14.9), in separate functions and elements.

`Perf:` what can move is the committed pass (it draws no built foundation: no per-frame projection of their fills, no edge lines), the floor views' draws (one ranged `drawInstanced` per visible floor group, about one per building), their GPU memory (about 2.1 MB for the 60-building base at the reference level, section 17.11), and view builds when a foundation completes, merges, or a pattern is reloaded. Where it shows: the `town` view at zooms 0.25, 1, 3, and 8. Expected even with `main` or faster on the CPU; measured by section 9.1's procedure.

Shadows, roofs, the hidden-colonist reveal, door state, construction visuals, and the room tint are other work (section 13); no slice waits on them.

## 15. Testing

Unit tests, merged into the suites that cover the same paths. `WallOffset.test.cpp` (bands, junctions, outlines, gaps) stays as it is; `CommittedGeometryCache.test.cpp` keeps `RejectedGraphFallsBackAloneAndOthersKeepTheirBands` and loses its built-wall cases to `WallShape.test.cpp`; `ItemView.test.cpp`'s strip tests pin the shared cutter after it moves and are not repeated for walls.

`libs/geometry/offset/WallPrism.test.cpp`, each case square to the screen and turned 37 degrees, checking that every cap ring is simple with positive area and every face simple with positive area; unclipped, that every face is convex, neighbouring faces share their `P -> C` edge exactly (leaf and jamb excepted), and the faces at lift 0 and the cap tile the footprint; clipped, that the cap and every face lie inside the footprint; either way, measured in micrometres, that no gap, overlap, or spill past the footprint (holes included) is a millimetre thick; and the case's own value:

- `InsetOutline.LCorner`: the outer cap vertex 0.057 m in from its corner along the bisector, the inner one where the moved lines meet.
- `InsetOutline.TJunction`: the stem's faces meet the run's at the two inner corners.
- `InsetOutline.ThirtyDegreeCorner`: the outer cap vertex 0.155 m in (`0.04 / sin 15`).
- `InsetOutline.TwentyDegreeCornerAtAVertex`: two equal walls; the footprint's own squared join gives the outer side two corners, each inset as an ordinary mitre, and the inner (reflex) cap point lies at the unlimited intersection, 0.35 m from the vertex (0.23 m from the footprint's inner corner); the wedge between the squared tip and the inner corner is clipped, the cap split into one a wall. With the second wall 0.7 m long, its free end within the wedge's reach, the prism is still sound.
- `InsetOutline.TwentyDegreeStemOffARun`: a stem T-joined into a run at 20 degrees draws.
- `InsetOutline.EveryJoinTheToolMakesDraws`: a corner and a wall started at an existing corner's vertex from 10 to 175 degrees, and a stem on either side of a run from 10 to 170, every pair of presets, each drawable, and again with the Light wall's edges given no taper, straight faces beside sloped ones. Every `InsetOutline` case runs the tiling check: measured in micrometres, the cap and the faces with ground of their own leave no gap, overlap, or spill past the footprint a millimetre thick, and every piece of a clipped cap is part of the cap rings' own positive fill. Every case also checks its straight faces: only an edge with no inset has one, and each lies on its edge's line between the ground and the cap's height.
- `InsetOutline.UntaperedLightAtTwentyDegreesToHeavy`: a Light wall with no taper, started at a Heavy run's end at 20 degrees; its edges take no ground, the clipped cap leaves under 50 square mm of the footprint bare, and each of its two long sides stands straight along all but the join's last 0.3 m, no stretch of it twice.
- `BoxTree.FindsExactlyTheBoxesAQueryMeets`, `BoxTree.EmptyAndTouching`: a query finds exactly the boxes it meets among 300 long and small ones, touching boxes included; an empty tree finds none.
- `InsetOutline.RecedingTipDrops`: a Light wall started at a Heavy wall's vertex at 20 degrees; the short tip edge between two convex corners drops, and its face is a triangle to the shared cap point.
- `InsetOutline.ObtuseCorner`: 135 degrees.
- `InsetOutline.LightMeetsHeavy`: straight, the cap stepping 0.045 m 0.06 m into the Heavy band; at a corner with the Heavy wall owning the junction, the junction edge in line with the Light wall's outer face inset 0.03 m, the Light cap running straight.
- `InsetOutline.DoorBesideACorner` (14.10): a door 0.3 m from a corner's trimmed end, notched; the cap stays simple.
- `InsetOutline.FreeEndStandsSquare`: a Standard wall running east to west, north to south, and at 37 degrees; each free end has no taper and its two long sides keep 0.04 m, the cap runs to each end 0.12 m wide, and the end's face stands straight on its line along the wall's whole 0.2 m.
- `InsetOutline.ShortEdgeDrops`: an edge shorter than the two insets beside it between two convex corners drops; its face is a triangle.
- `InsetOutline.ChamferBesideAReflexCornerInARoom`: a 14 mm chamfer across one inside corner of a closed room, a short edge between two corners the wall wraps round; moved 0.04 m into the wall it grows and stands, its cap edge from (93, 60) to (60, 93) mm.
- 14.10: `WallNotch.StepsInOnBothFaces`; `WallNotch.LeafIsARectangle` (the leaf face's base and top span the opening's clear width; the jamb faces cover the rest of the notch's back); `WallNotch.FlushOpeningAddsNothing`; `WallNotch.NotchBesideASeam`; `WallNotch.OpeningWiderThanTheCapCutsIt` (a Thick opening in a Light wall: the cap ends at the jambs, the leaf's top 0.015 m proud on each side).
- `JoinCollinearEdges.JoinsUntilNoTwoNeighboursJoin` (5.3): a pair that is not one line joins once the join beside it lengthens one of its edges, the same with the run closing across the loop's start, and a triangle stays a triangle.
- `WallRegions.SeamsWithoutSlivers` (rings whose corners differ by 3 mm), `WallRegions.WallUnderWorkIsItsOwnRegion` (14.7; a step face on the taller side), `WallRegions.JunctionGoesToTheGreatestProgress`.

`libs/sim/construction/WallShape.test.cpp`: `FootprintIgnoresOpenings`, `OpeningsOnBlueprintWallsAreNotNotches` (a window on a blueprint wall gives no notch spec), `BuiltGraphIsOneRegion`, `BuiltAndBlueprintWallsAreTheirOwnRegions` (a built wall between two blueprints is three regions, and two once one blueprint is finished), `HashIgnoresUnrelatedGraphs`, `RejectedGraphHashFollowsItsWalls` (a rejected graph's shape hash moves with a wall's end, since its centrelines draw from it), `RejectedGraphHasNoFootprint` (a graph the band offsetter refuses is not accepted and has no footprint, and the graph beside it keeps its own), `ProgressQuantisesToTheHeightStep` (14.7). `OpeningGeometry.test.cpp`: `LeafFootprintTakesItsOwnThickness` (14.10). `ConstructionValidator.test.cpp`: `OpeningThickerThanWallIsRefused` (14.9; a 0.18 m preset in a 0.15 m wall refused, a 0.15 m one taken, from a test registry). `ConstructionWorld.test.cpp`: `SplitKeepsOpeningThickness` (14.9). `ConstructionRegistry.test.cpp`: each slice's new keys load; a duplicate thickness name and a thickness named like a wall preset are refused (14.9), and `WallHeightUnderAHeadIsRefused` (14.10).

`libs/assets`: `StrokeBands.AProfileSumsToItsBandsWidth` (a band three feathers wide, one wide, and a quarter wide each sum to their width across the profile, with the lines 7.9 gives; a hard near edge, at widths from a fiftieth of a feather to three; no feather), `StrokeBands.AClosedStrokeIsClearAtItsEdgesAndDrawnOnce` (round an L, at three widths: every edge of the mesh only one triangle has is clear at both ends, each ring point has one vertex a profile line at that line's coverage, the triangles' areas sum to the band between the outermost and innermost lines with none turned over, and a corner sharper than the mitre limit is cut short), `StrokeBands.AShortEdgeOrANarrowRingTurnsNothingOver` (7.9's three ways a turned-back line ends: a chamfer across a square's corner, whose neighbours' inner lines meet; a ring a quarter as wide as its stroke, drawn once to its centre line and whole inside; the same ring with its sides a hair off parallel, whose lines would meet 500 m away; a narrow ring with one end cut at a slant, 165 degrees from one side, where a mitre held at the limit meets the other past the line and the line still ends on the centre line; and a Light wall's cap under a one-pixel stroke, where each short end's ramp is a triangle to half the cap in; no triangle turned over in any, and in each no vertex further from the ring than the mitre limit times its line's offset), `StrokeBands.ASideBandRampsOnItsFarEdgeOnly`, `StrokeBands.AFeatheredRectangleRampsOnEveryEdge`; `FaceTone.Anchors` (270, 180, 135, 90), `FaceTone.AFifthAnchorBends` (an anchor added at bearing 225 with tone 0.6 is followed on both sides of it, with no code change), `FaceTone.LinearBetween` (157.5 gives 0.50, 225 gives 0.72), `FaceTone.NorthOfWestAndEast` (300 gives 0.88, 45 gives 0.44), `FaceTone.TurnsWithTheLight` (at azimuth 270 the west anchor is at bearing 225); the rewritten item shading test (workbench front 0.56 at turn 0, left end 0.756 at 325); `ViewConfig` tests for the new keys and ranges.

`libs/world-view/world/rendering/WallView.test.cpp`:

- `FaceWidths`: a Standard south face 0.24 m short and 0.915 m full. `EastFaceIsItsTaperWide`: an east face 0.04 m, with the face minimum under it, so nothing is held. `SideFaceShowsUpToItsAngle`: a side face whose outward normal points 11 degrees north of east shows and one at 12 does not (short), 2 and 3 degrees (full), the boundary where `inset + lift * normal.y` reaches 0.
- `InnerRingShowsItsSouthFace`, `HighlightOnLitEdgesOnly` (a wall's north band lies in its cap's north half; a north-to-south wall's band is on its west side only, and the band across its free north end lies as far in from the end as the west band does from the side), `UnbuiltOpeningOnBuiltWall` (a ghost on the cap, the wall whole (14.4); from 14.7 `BlueprintOpeningIsItsOutline` takes its place).
- `BlueprintIsTheBuiltEdges`, `RisingWallInsideItsWireframe`, `BlueprintOpeningIsItsOutline` (14.7, extended in 14.10).
- `StrokesAndFaceSeamsAreFeathered` (7.9): on an L of two Standard walls every stroke edge only one triangle has is clear at both ends, and the lit west face's ramp over the south face at the inner corner ends a feather out from their shared edge, on the south face's base and cap edges. `HighlightOnANarrowCap` (7.3): across a Light wall's lit free end the band's triangles are whole, none turned over, inside the cap, with the apex at half the cap's width and the ramp's alpha there; at a corner of two Light walls the bands' lines meet on the corner's diagonal at their own offsets. `DiagonalEdgesAreSmoothOnTheScreen` (GL, skipped where there is no context as the other GL tests are): walls at 27, 45, and 63 degrees drawn instanced to a render target at 24 px a metre and read back. Across the south silhouette on each line of pixels the ground gives way without stepping back, through one to three part-covered pixels, and the half-covered points lie within 0.2 px of half a pixel outside the base edge and within 0.15 px of one straight line (a hard edge's are on whole pixels, up to half a pixel off); across the north silhouette the same steps; and no pixel of the image is outside the range of the colours drawn. `StrokeReachHoldsEveryVertex` (9): no vertex of an angled Standard and Light pair's view lies further from the footprint's box than `wallStrokeReachMeters`, and the lift up the screen, with the shipped strokes and with a 0.4 m top stroke, which reaches past what the outline alone allows; and none of a room's with a Light wall run into its corner at 37 degrees, at densities from 2 to 160 px a metre.
- `ClippedJoinStrokesOnlyItsCaps`: two Heavy walls from one vertex at 20 and at 28 degrees each take exactly two top-stroke bands, one a cap. `CapKeepsItsTopStrokeAtAnyTuning`: a Standard wall at `taperFraction` 0.45 under a 0.2 m top stroke keeps it.
- `StandardStripsHeldAtOnePixel`: at the 24 level a Standard wall running north to south has side strips 1/24 m wide (0.96 px by its taper, held at one pixel) and a cap 0.1167 m (2.8 px); the cap runs the wall's whole length, and the south end's face stands straight, the wall's full width and the lift tall.
- `PrismOrLineByWidth`: a Light wall either side of 7.5's limit, exactly at it and just under. At 24 px a metre it is a prism with side strips held at a pixel and a 1.6 px cap; at 20 px a metre, 3 px wide, it is still one, its strips and cap a pixel each. At 19.5 it is a line and nothing else: every vertex in the line colour, whole over the wall's width less a feather and ramped half a feather past each side, its ends square on the wall's ends, raised 0.2 m. At 4 px a metre the line is held at a pixel, 0.25 m, whole on its centreline alone. At full height the same wall is a line at 19.5, raised 0.875 m, and a prism at 20.
- `LineBesideAPrismAndUnderADoor`: at 16 px a metre and the shipped config, a Light wall and a Heavy wall end to end: the Light wall is a line from its free end to the point they meet at, and the Heavy wall's cap starts there, square, narrower than its footprint by a taper each side. A built door on the line is a break 0.9 m long filled in the door's colour at the line's width; a window not built draws nothing and the line runs through it; nothing else is drawn along the line.
- `JunctionGoesToTheLineOrTheStandingWalls`: 5.1's owner at 16 px a metre. A corner of a Heavy wall and a Light line is the line's: the line runs to the Heavy wall's far edge, and the Heavy wall's cap starts at the line's near edge. A tee of two Heavy walls with a Light stem is theirs: their cap is one piece through it and the line stops at their near edge. A corner of two lines: each is whole to a square end half the other's width past the point.
- `StrokesThinWithTheWallUnderTheLimitLevel`: a Standard wall at 16 px a metre has a silhouette 0.022 m wide, reaching half that and half a feather past its south face's base edge and peaking at 0.022 / 0.0625 of its coverage, and its top stroke peaks at that share of its opacity; with the limit set to 16 the silhouette is held at a pixel and whole. A Heavy wall joined to a Standard one draws 0.022 m, and joined to a Light line 0.033 m.
- `SmallSizes` (14.5): at each shipped level, each preset as 7.5's table gives it. Where the table has a line, every vertex of the view is in the line colour, for a wall running either way, and the line is as wide as the table gives; elsewhere the side strip and the cap are the table's widths, the same wall running east to west shows its south face, the cap has its highlight, and nothing is in the line colour.
- `BuildWorkGrowsWithTheWalls` (5.3, 7.3), on `WallBuildWork`'s counts where a clock would follow the machine: a staircase of 400 walls hands the booleans and the highlight's cut under five times what one of 100 does, the same with one 20 degree join at its end and closed into a ring with a hole; a zigzag whose every join is 20 degrees hands the booleans between ten and seventeen times the points at 100 walls that it does at 25, and the highlight's cut under five times.
- `HighlightAreaOnAConcaveCapAHoleAndATee` (7.3): at 100 px a metre, with nothing held, the lit bands of an L, a 4 by 3 m room, and a T cover 0.04 m times their length along the band's centre line and their coverage sums to 0.03 m times it, each within a square centimetre: 6.976 m of band on the L, 14 m on the room, 8.916 m on the T, worked from the cap edges and the corners' diagonals.
- `NotchByLevel` (14.10): a 0.06 m notch absent at 24 and present at 48; a short-wall window notch from cap to sill with a sill top; a full-height door recess under a whole cap.
- `StripsFollowTheirSource` (14.6): two east to west walls 0.5 m apart in the full-height view, each wall's triangles in its own strips; an east to west wall is one strip.
- `PartialHeight` (14.7): a wall at half progress lifts half as far, its base the full footprint and its inset half.
- The chunk tests, on small staircases against a budget and a limit lowered through `WallBuild` (`chunkVertexBudget`, `chunkVertexLimit`, whose defaults are 49,152 and the 16-bit 65,535; `WallViews`' test constructor takes the same two and asserts the limit is at most 65,535, past which a chunk's indices would wrap). `ChunksHoldEveryTriangleOnce`: a staircase of 30 walls, with the budget a quarter of its vertices, is cut at footprint vertex x into four or more chunks holding every triangle once, the area in each colour and its alpha summed over that area unchanged (a cut keeps a ramp), every chunk within the limit and every index inside its own chunk. `GraphPastTheChunkLimitHasNoView`: a staircase of 20 walls cut nowhere builds with the limit at exactly its vertex count, and with the limit one under it has no view, the error naming the limit. `WallViews.GraphWithoutAViewListsItsSegments`: a staircase of 40 walls past a lowered limit is left to the flat pass with every segment listed, and the room and the lone wall beside it keep their views. From 14.6, the chunks' strips cover every triangle once too.
- Sorting (14.6), with the planner as the item tests use it: a colonist 0.3 m north of an angled wall is covered by no strip south of it; one inside a room sorts after the north wall's strip and before the south wall's; a storage container flush inside a south wall draws before that wall's strip.
- `libs/world-view/world/rendering/WallViews.test.cpp`: `UnchangedBaseRebuildsNothing` (at rest a frame builds no view and computes no key), `UnchangedGraphKeepsItsViewWhenAnotherChanges`, `ConfigReloadRebuildsWithoutStaleViews` (a taper and a glass colour change each reach the views through one reload, every view replaced, none left at the old revisions), `GraphWithoutAViewListsItsSegments`, `CullBoxReachesUpByTheLift` (14.6), `ProgressStepRebuildsOneGraph` and `TeardownRunsDown` (14.7), `ViewSwitchBuildsTheOtherLift` (14.8). The level tests (14.5) are the `WallLevelsTest` fixture there, over the null backend, with a room and a lone wall: `FinerLevelBuildsOffThread` (the reference view is built on the calling thread and draws in its own frame; the frame that first has the camera at the 48 level builds nothing and draws every graph once at 24; the finished views wait while the frame's budget is spent and go up when it is not; at rest nothing is built, keyed, or asked for; a level not drawn for `kEvictAfterFrames` is released and built again when wanted; every frame of it draws each graph exactly once, at the reference level or the camera's) and `LevelFollowsItsGraphsKeys` (after a config reload the 48 level's old view draws until its replacement is uploaded and no graph is missing meanwhile; a switch to the full-height view drops it and the reference view draws that frame), `CameraDensityPicksTheLevelAtOrBelowIt` (at 64 px a metre every graph draws its 48 view, at 1 its 2 view, at 400 its 160 view), `LevelListChangeRebuildsAtTheNewLevels` (a reload to `detailLevels` of 8, 32, and 64 builds each graph's view at 8, the list's reference level, in that frame and draws it, keeps no view of the old list, and brings the 32 view for a camera at 48), and `FailedLevelDrawsTheNearestAndKeepsNoOlderView` (a config change makes the room's 48 view a prism past a lowered chunk limit: the 48 view from before the change draws until that build fails and is released then, the room draws its reference view beside the lone wall's 48 view, and nothing is built or asked for again). `UploadBudgetTest.FirstGoesAndTheRestWithinTheBudget`: a frame's first upload goes at three times the budget and nothing after it; otherwise uploads go while the total stays within `kUploadVertexBudget`.

`libs/sim/construction/ItemClearance.test.cpp` (14.11): `TallItemRefusedIndoors` (3.0 m inside a built room, by its body or a flat footprint, flush in a corner, and with a wall stub standing free, a wall running in from a corner, and a room inside the room), `ItemAsTallAsTheWallStandsIndoors` (2.5 m stands, 2.501 m does not; at the rounding, 2.5004 m stands and 2.5006 m does not), `TallItemStandsOutdoors` (open ground, flush against a room's outer face, inside planned walls, inside three built walls), `RoomWithADoorIsIndoors`, `AnItemInADoorwayMeetsTheWall` (the wall rule refuses it at any height; read alone, inside the centreline is the room and outside it is not), `TurnedTallItemReachingIntoARoomIsRefused` (the footprint at the item's turn is what is read), `WallRoundATallItemIsNotRefused` (the walls are taken, the item stays, and the next placement there is refused). `PartsAsset.test.cpp`: `AnItemsHeightIsItsGreatestTopFlatPartsIncluded`. `PlacementSystem.test.cpp`: `AnItemTallerThanAWallIsRefusedInARoomEachWayItIsSetUp` (the ghost and its reason, the dev rules, a crate being moved; an item as tall as the wall goes in, and ground inside planned walls is outdoors).

`OpeningDrawing.test.cpp` finds each part by its colour as the triangles that share vertices, and reads its edges as the middle of their ramps: `DoorAndWindowShapes` (the leaf cut hard on the footprint under one outline centred on its edge, jambs whole to the footprint's edge and ramped only over the leaf, seam, glass whole from half a pixel inside its edge, mullions by count, the look's alpha on every vertex, a quarter turn) and `LineWidthsFollowTheDensity`.

No test compares images; whether a wall reads well is the scenario's, by eye.

The happy-path scenario is `docs/testing/scenarios/31-wall-look.md`, written in the scenarios' format; each slice adds its steps:

```
# Scenario 31: wall look

**Status:** draft

## Preconditions

Fresh launch (Quick Start): `world-sim --scene=game --background --no-settings --http-port <PORT>`, then
`reveal?on=1`. Bob teleported to the east bank and given an axe, as scenario 04's Preconditions and Setup:
`teleport?colonist=<BOB_ID>&to=12,8`, `give?material=AxePrimitive&n=1&where=colonist&slot=hands`.
`foundation?pts=14,0;22,0;22,6;14,6&material=Wood&built=1` (FOUND_ID from `what=construction`).
`control?action=camera&x=18&y=3&zoom=3`.

## Steps

1. `walls?pts=15,1;21,1;21,5;15,5&material=Wood&thickness=Standard&host=<FOUND_ID>&built=1&close=1`:
   four caps show, each with a sliver of south face; `what=walls` reads `view` "short" and one graph.
2. `walls?pts=15,5;17,3.5&material=Wood&thickness=Light&host=<FOUND_ID>&built=1&close=0` (a Light wall
   at 37 degrees from the room's south-west corner): one cap, one outline, no seam at the joins.
3. `teleport?colonist=<BOB_ID>&to=18,1.4`: Bob draws over the north wall.
4. Click the "Short walls" button in the gameplay bar (it then reads "Full walls") and
   `teleport?colonist=<BOB_ID>&to=18,4.6`: the south wall's cap and face cover Bob's feet (0.835 m of floor
   is hidden behind it). Click the "Full walls" button: it reads "Short walls".
5. `teleport?colonist=<BOB_ID>&to=18,5.4`: Bob draws over the south wall.
6. `spawn?def=StorageBox&at=19.5,4.63&n=1&scatter=0&turn=0` (its 0.54 m deep body flush with the south
   wall's inner face at 4.9): the lower front of the storage container is hidden behind the south wall's cap and face.
7. `opening?seg=<id of the wall from (15,5) to (21,5)>&type=Door&t=0.5&built=1`: the door draws across
   the wall's whole thickness at zoom 3.
8. `control?action=camera&x=18&y=5&zoom=8`: the door is notched in, its leaf between two jambs.
9. Click the "Short walls" button: it reads "Full walls", and the south wall's door is a recess under a
   whole cap. Click the "Full walls" button: it reads "Short walls".
10. `walls?pts=20,1;20,3&material=Wood&thickness=Standard&host=<FOUND_ID>&built=0&close=0` and
    `time?speed=3`: the new wall draws as the lines of its finished prism until Bob starts on it, then rises with the work inside them.
11. `spawn?def=TestOverWallBox&at=18,3&n=1&scatter=0&turn=0`: HTTP 400, "Too tall for indoors".
12. `spawn?def=TestOverWallBox&at=25,3&n=1&scatter=0&turn=0`: placed.
13. `control?action=camera&x=18&y=3&zoom=0.25`: the walls are lines in their own colour, none missing.
14. `control?action=exit`.
```

The floor's unit tests and its scenario steps are in section 17.13.

## 16. Docs that change when it is built

- [World depth sorting](./world-depth-sorting.md): the status line's walls cut, the layer model (built walls join the Y-sorted uprights; foundations, flat blueprints, and the rejected-graph drawing stay in the ground sub-layer), "Walls & foundations as ECS entities" with its Story B decision and city-scale note, and the walk-past-a-wall test (14.6).
- [Building and construction architecture](../building-construction-architecture.md): D8's draw-order requirement and wall bands paragraph (14.4, 14.6), D9's opening generator plan replaced by section 7.4 and the presets (14.3, 14.9), D10's `materials.xml` and `constraints.xml` lists (14.4, 14.9), D6's enclosed shade section, which describes code not in the repo, and D11's config strip (14.9).
- [Rotatable placed items, technical](./rotatable-placed-items.md): section 2's last paragraph (14.4), section 7 replaced by the tone (14.2), section 8's walls sentence (14.6), section 18's `sideShading` and `light` rows replaced by `faceTone`, `walls`, and `wallHighlight` (14.2, 14.4, 14.5), section 17's light reference (14.2).
- [Rotatable placed items, design](../../design/game-systems/world/rotatable-placed-items.md): the bullet saying a 0.8 m workbench never looks taller than a 2.4 m wall, and "How walls are drawn" in its out-of-scope list (14.4).
- [Building and construction, design](../../design/game-systems/world/building-construction.md): openings have a thickness picked from presets (14.9).
- [Developer server](../observability/developer-server.md): `test-base` (14.1), `wall-view` and `what=walls` (14.4, 14.8), `opening`'s `thickness` (14.9), `view-config` reading `construction/rendering.xml` too (14.4), and the tuning loop of section 3.6 in its three lines: edit the source under `assets/config`; `cmake --build build --config RelWithDebInfo --target world-sim` to restage it, compiling nothing; `curl "http://127.0.0.1:<PORT>/api/dev/view-config"`.
- Scenarios: `31-wall-look.md` new (14.4 on); `04-build-walls.md` and `26-colonists-build-openings.md` take `thickness=` on their `opening` calls (14.9); `25-rotatable-items.md`'s face expectations (14.2).

- For blueprint wireframes (14.7): [Building and construction architecture](../building-construction-architecture.md) D8's blueprint state (a wireframe in the wall views, not a flat dashed outline and fill) and D9's committed openings (a blueprint opening is its wireframe); [World depth sorting](./world-depth-sorting.md)'s layer model (blueprint walls leave the ground sub-layer and sort as wall strips); scenarios `04-build-walls.md` and `26-colonists-build-openings.md` where they describe a blueprint wall or opening as flat or faint.
- For the floor (14.12): [World depth sorting](./world-depth-sorting.md)'s layer model (built floors draw first in the ground sub-layer, before the committed pass); [Building and construction architecture](../building-construction-architecture.md) D8 (built foundations drawn by floor views from the `Floorboards` emitter, seeded by material and world position rather than per structure) and D10 (a `<pattern>` block per structure kind); [Developer server](../observability/developer-server.md) (`what=floors`, and `view-config` reading the `materials.xml` pattern blocks, answering `patternsChanged`); scenario `31-wall-look.md` (section 17.13's steps).

## 17. Foundations: the step and the floor

The design is [Wall look, Foundations](../../design/game-systems/world/wall-look.md#foundations). A built foundation draws as a floor in its own flat colour with floorboard joints, a step's face hanging below its south edges, and the part outline round both; a blueprint foundation draws the wireframe of that slab. Nothing standing on a floor is lifted.

### 17.1 What exists

| Area | What there is |
|---|---|
| Foundation records | `construction::Foundation` (`ConstructionWorld.h`): one `geometry::Ring` (no holes; the design refuses donut foundations), `material`, `state` Blueprint or Built, `entity`, and `mergeTarget` for a pending extension. `commitFoundation` (`ConstructionWorld.cpp:96-114`) and `commitExtension` (`:139-175`, the extension taking its target's material) create records; `reshapeFoundation` (`:125-137`) replaces a ring; `mergeExtension` (`:177-214`) replaces the target's ring with the union of the two and erases the extension's record; `completeRemoval` (`:280-292`) replaces the ring with what a cut leaves. Placed through the tools, two foundations either touch, within 2 mm (`kFoundationTouchToleranceMm`, `ConstructionValidator.cpp:112-114`: a snapped diagonal edge lands about 1 mm off after quantising), or stand at least `pathingClearanceMeters`, 0.7 m, apart (`:663`). `ConstructionWorld::validateStructure` (`ConstructionWorld.cpp:71-94`) and the dev `foundation` verb (`DevCommandHandler.cpp:1040-1052`) check overlap only, so a dev-placed pair can stand closer. `mergeExtension` and `commitExtension` union through `unionSharingStretch` (`ConstructionWorld.cpp:67-69`), which first puts each ring's points on the other's shared stretch (`geometry::withPointsOnOutline`) |
| Foundation drawing | A built foundation is drawn by `worldview::FloorViews` (17.10). `CommittedGeometryCache` keeps each unbuilt foundation's ring, its fill tessellated once per `version()`, its floor colour (the material's `floorPattern` palette), and its step lines (17.9); `DrawingSystem::renderCommitted` draws each in view every frame: `blueprintFill`, then the floor colour at its progress alpha, then `drawLine` per ring edge and step line, projecting every vertex each frame |
| Patterns | `materials.xml` gives each `<Foundation><Material>` and each `<Wall><Material>` its own `<pattern>` (17.2), read into `MaterialDef::floorPattern` and `wallPattern`; a Wood wall and a Wood floor are one `MaterialDef` with two patterns. The floor reads its palette colour, `seed`, and the `Floorboards` emitter's keys; a wall reads its palette colour |
| Pass order | `GameScene::render`: the terrain, `ChunkRenderer::render`, which flushes pending primitives before its own tile draw and queues none; `EntityRenderer::syncWalls` and `syncFloors`; `drawFloors`; the committed pass and its flush; then the walls (17.10) |

### 17.2 Config

**The height.** `constraints.xml` has `<foundationHeightMeters>0.15</foundationHeightMeters>` beside `wallHeightMeters`, read by `ConstructionRegistry::loadConstraints` into `ConstraintConfig::foundationHeightMeters` (metres only: its readers draw in metres). `validateConstruction` refuses a value at or under 0 or over 0.3 with an error naming the key, and the game does not start. A new game re-reads it (section 3.6).

**The lift** is computed, never stored: `floorLift = foundationHeightMeters * heightRatio`, 0.15 * 0.35 = 0.0525 m on the screen, in both wall views. It is held as a whole number of micrometres, `worldview::floorLiftMicrometers`: the height taken to the millimetre (150) times `heightRatio` taken to the thousandth (350), 52,500. Both are whole numbers before they are multiplied, so the lift is the product of the two decimals as the files give them, and never the nearest binary fraction to it. The short-wall view's `walls shortLift` compresses walls alone; at 0.08 the step would be 0.012 m, 0.29 px at the default zoom, and show nothing. Against the wall: a Standard wall's south face shows 0.24 m in the short-wall view, so the step is 0.22 of it, and 0.057 of the full-height view's 0.915 m. On the screen: 1.26 px at 24 px a metre, 8.4 px at 160 (zoom 20), 0.105 px at 2 (zoom 0.25).

**Patterns, one block per structure kind.** `<pattern>` is the one pattern block, and each kind reads its own: `MaterialDef::floorPattern`, from `<Foundation><Material><pattern>`, and `wallPattern`, from `<Wall><Material><pattern>`, each a `PatternDef`. `PatternDef` has `std::optional<FloorboardsLook> floorboards` (`jointColor`, `boardWidthMeters`, `boardLengthMeters`, `jointWidthMeters`, `rowStaggerFraction`, `rowJitterFraction`, with millimetre mirrors where the geometry reads them), set when `emitter` is `Floorboards`. `emitter` is empty (a flat floor) or `Floorboards`; any other name is refused, naming the material and the name. A floor palette has exactly one colour, the floor's; a wall palette has one or more, the cap reading the first. Readers: floors and unbuilt foundations read `floorPattern`; wall views and the frame colour of a door or window of the material read `wallPattern`. Wood:

```xml
<Foundation>
  <Material name="Wood">
    ...
    <pattern>
      <emitter>Floorboards</emitter>
      <seed>1001</seed>
      <palette><color>#A8764BFF</color></palette>   <!-- the floor's colour -->
      <jointColor>#7A5536FF</jointColor>
      <boardWidthMeters>0.25</boardWidthMeters>
      <boardLengthMeters>1.8</boardLengthMeters>
      <jointWidthMeters>0.01</jointWidthMeters>
      <rowStaggerFraction>0.4</rowStaggerFraction>
      <rowJitterFraction>0.1</rowJitterFraction>
    </pattern>
  </Material>
</Foundation>
<Wall>
  <Material name="Wood">
    <!-- The wall's own colour; no emitter, so the cap is flat (section 13, construction visuals). -->
    <pattern><palette><color>#C8915AFF</color></palette></pattern>
    ...
  </Material>
</Wall>
```

**The floor colour.** #A8764B, by relative luminance (sRGB, linearised), 0.218:

- Against the Wood wall cap #C8915A (0.333): 1.43:1, and the floor redder and more saturated, so floor, wall, floor reads.
- Against the outline #33241A (0.021): 3.8:1, so the edge reads on every side.
- Against the ground: the wet soils (`soilColor` #5E4C34 to #78633F, 0.078 to 0.133) 2.1:1 to 1.5:1; grass (#4A7040, 0.134) 1.5:1; the dry soils (#82704F to #93805A, 0.169 to 0.224) 1.2:1 to 1.0:1. Against dry ground the floor stands apart by hue (warm red-brown against olive) and by its outline, not by lightness.
- The joint #7A5536 (0.109) is 1.7:1 under the floor: the joints read as lines without striping it.
- A face is the floor colour times its tone: a south face (0.56) is #5E422A.

**The pattern key in `view.xml`.** `<floors boardMinimumPixels="4"/>`, into `ViewConfig::FloorLook floors`: a floor's joints draw at a level where its rows are at least this many pixels apart. Its range is at least twice `walls strokeMinimumPixels` (so a joint held at the stroke minimum takes at most half a board) and at most 32. Every other pixel rule is the walls': `walls detailLevels`, `faceMinimumPixels`, `strokeMinimumPixels`.

**Live tuning.** The pattern blocks are look only; nothing in the sim reads them. `/api/dev/view-config` reads them after `view.xml` and `rendering.xml`, from the staged `construction/materials.xml`, the way `rendering.xml` is read (section 3.6): `ConstructionRegistry::readPatterns(path) -> PatternsRead` parses each material's `floorPattern` and `wallPattern` with its problems, `ConfigValidator::validatePatterns` checks the ranges of section 3.5, and the registry swaps them in only if both pass. A changed value of a floor pattern moves `floorPatternRevision()` and one of a wall pattern moves `renderingRevision()`: a floor edit rebuilds the floor views and the flat drawings (an unbuilt foundation draws in its floor colour) and no wall view, and a wall edit rebuilds no floor view. The answer names each changed key (`patternsChanged`, e.g. `"Wood floor palette"`), or is a 400 naming each problem, and the running patterns stay. The game-load path reads the patterns the same way. A placed foundation keeps its board direction through a reload. Every other value in `materials.xml` still needs a new game.

### 17.3 The board direction: stored on the record

Boards run along the foundation's longest edge. The direction is stored on the foundation's record, not derived when drawn, because the outline it is taken from does not survive the edits that must leave the boards alone: `mergeExtension` replaces the target's ring with the union and erases the extension's record (`ConstructionWorld.cpp:196-214`), and `completeRemoval` replaces the ring with what the cut leaves (`:280-292`, through `reshapeFoundation`, `:125-137`). Derived from the ring, a merge or a cut that changed which edge is longest would turn the whole floor. A merge or a cut leaves no trace of the outline the direction came from, so the field is the only way to keep it.

`construction::Foundation` has `geometry::Vec2i64 floorDirection`: the chosen direction in millimetres, folded so that `x > 0`, or `x == 0` and `y > 0`. It is set:

- by `commitFoundation`, from the committed ring;
- by `reshapeFoundation` while the foundation is a Blueprint and not a pending extension (`state == Blueprint && mergeTarget == kInvalidFoundation`): Modify on a blueprint changes its shape before anything shows the boards;
- by `commitExtension`, copied from the target, so the extension's boards, built before the merge, already run the target's way;
- by `removeFoundation`, for a pending extension of the foundation it removes: with no target it is a blueprint of its own, and takes the direction of its own ring.

`reshapeFoundation` on a Built foundation or a pending extension, `completeRemoval`, and `mergeExtension` leave it as it is. The record is sound from the code:

- Only `commitFoundation` and `commitExtension` create a foundation, and `commitExtension` requires a Built target (`ConstructionWorld.cpp:145`), so every extension copies a direction its target has kept since it was placed.
- A pending extension cannot be edited (`ConstructionValidator.cpp:706`, `ExtensionNotEditable`), and `reshapeFoundation` holds the condition above itself, so the retake cannot reach an extension even through a caller that skips the validator.
- A cut that would split a foundation in two is refused (`RingBoolean.h:30-34`), so no cut makes a second record that would need a direction.
- The dev `foundation` verb and the test base both go through `commitFoundation`.
- There is no save format; when one is written, it carries the field with the rest of the record.

`construction::floorDirectionOf(const geometry::Ring&, const FloorDirectionRule&)` (`FloorShape.h`) is the rule. Its two numbers are construction constraints in `constraints.xml`, not look keys: `floorDirectionToleranceMeters` (0.25) and `floorDirectionMinimumRunMeters` (1.8), read into `ConstraintConfig` by `loadConstraints` (which also holds each in whole millimetres, `floorDirectionToleranceMm` and `floorDirectionMinimumRunMm`) and checked by `validateConstruction`. A pattern reload never changes which edge the next placement picks.

```cpp
struct FloorDirectionRule {
	std::int64_t toleranceMm;   // floorDirectionToleranceMeters: runs within this of the longest are tied, and a rectangle whose sides are within this of each other has no long side
	std::int64_t minimumRunMm;  // floorDirectionMinimumRunMeters: a longest run under this does not set the direction
};
FloorDirectionRule floorDirectionRule();   // the running constraints' two numbers
```

`ConstructionWorld` calls `floorDirectionOf(ring, floorDirectionRule())`; a test passes its own rule.

1. Join consecutive collinear edges into runs with `geometry::joinCollinearEdges`, the join walls and faces use: a corner within 2 mm of the line through its neighbours is no corner.
2. If the longest run is at least `floorDirectionMinimumRunMeters`, the candidates are every run within `floorDirectionToleranceMeters` of its length. If it is shorter, as on a curved or freeform outline of many short edges, the direction comes from the ring's minimum-area bounding rectangle: `construction::minimumAreaRectangle(const geometry::Ring&)` in `FloorShape`, which answers a `MinimumAreaRectangle { geometry::Vec2i64 direction; double alongMm; double acrossMm; }`: the hull edge one side lies along, as `geometry::convexHull` (`Polygon.h`) holds it, that side's length, and the length of the side across it. It tries the box along each hull edge in turn and keeps the one of least area, the earlier edge of two with one area; a ring with no area has zero sides. The rectangle has a side along a hull edge, so its direction is a hull edge's. When its two side lengths are within `floorDirectionToleranceMeters` of each other, the direction is exactly east to west, (1, 0), and step 3 is skipped; otherwise the single candidate is its long side.
3. Of the candidates, take the one whose bearing, folded into `[0, 180)` degrees, is closest to 90 (east to west); of two equally close, compared exactly on their integer vectors, the smaller folded bearing, a run from south-west to north-east.

A square or an L with two equal runs gets east to west; a 9 by 7 m rectangle turned 31 degrees runs along its 9 m sides; a freeform ellipse 8 by 5 m drawn as 64 short edges, its long axis at 20 degrees, runs within half a hull step (2.8 degrees) of 20 degrees; a near-round or square-ish freeform outline runs exactly east to west, so a small edit to it does not swing its boards. The rule is applied when the shape is committed and each time it is reshaped as a blueprint, so an unbuilt freeform outline's direction can change as the outline is edited; it is fixed once the foundation is built, and no later edit of a millimetre turns a built floor. `/api/state?what=construction` reports each foundation's `floorBearingDegrees`.

### 17.4 Floor groups (sim)

`libs/sim/construction/FloorShape.{h,cpp}`, plan geometry in millimetres, no renderer:

```cpp
namespace construction {
	struct FloorMember { FoundationId id; geometry::Ring ring; std::string material; geometry::Vec2i64 floorDirection; };
	struct FloorGroup {
		std::vector<FloorMember> members;                 // ascending id
		std::vector<geometry::RegionPolygon> floor;       // the members' union
		std::vector<std::array<geometry::Vec2i64, 2>> seams;  // shared spans between members
		std::vector<geometry::Ring> neighbours;           // other groups' built rings within the face reach of the floor
		geometry::Vec2i64 origin;                         // the floor's lexicographically smallest vertex
		std::uint64_t shapeHash;                          // members' ids, rings, materials, directions, and neighbours' rings
	};
	std::vector<FloorGroup> floorGroups(const ConstructionWorld& world, std::int64_t faceReachMm);
	geometry::Vec2i64 floorDirectionOf(const geometry::Ring& ring, const FloorDirectionRule& rule);
	MinimumAreaRectangle minimumAreaRectangle(const geometry::Ring& ring);
}
```

`floorGroups` takes every Built foundation and puts two in one group when they touch. The touch rule is the placement validator's, in one implementation: `geometry::vertexTouchesRing(p, ring, toleranceMm)` is the per-vertex test `foundationsTooClose` calls (a vertex within `kFoundationTouchToleranceMm`, 2 mm, of the other ring's outline), and `geometry::ringsTouch(a, b, toleranceMm)` is built on it: the rings touch when some edge of one, cut at the other's corners that lie on it, has a piece longer than twice the tolerance that runs along the other ring, its two ends and its middle all within the tolerance of the other's outline. That is a shared stretch of positive length. Two foundations that meet at one corner only answer false, and so does an edge that bridges a notch of the other ring with only its two ends on it: its middle is off the outline, so it shares no stretch. The answer is the same either way round.

The stretch has no minimum past twice the tolerance, 4 mm. Two foundations whose edges leave a shared corner a degree apart are within the tolerance of each other for about 115 mm (2 mm over the tangent of a degree), so they are one group with a seam that long, drawn where their outlines are under 2 mm apart. The tools place such a pair only with edges of 40 m or more, since a vertex nearer than `pathingClearanceMeters`, 0.7 m, to the other ring must touch it. A longer minimum would part them, and with them two snapped foundations that share a short stretch honestly, so there is none. The grouping is the drawing's alone: placement reads `vertexTouchesRing` and never `ringsTouch`.

A group's floor is `geometry::unionOfFills` over its members' rings, each with the points of every touching member inserted on its shared stretches. `unionRings` is not used: it refuses a result with a hole, a pinch, or a disjoint piece, and a group can have the first two. What each case gives:

- Snapped edge to edge, square or on a diagonal 1 to 2 mm off after quantising: one group, one polygon, the 2 mm closed by the inserted points and `unionOfFills`' simplification, as the merge closes it.
- Built foundations round a courtyard: one group, one polygon whose hole is the courtyard.
- Meeting at one corner only: two groups, since `ringsTouch` is false; each draws its own floor and silhouette, the silhouettes meeting at the corner point. Within one group a corner meeting between two members that also touch others along stretches is split by `unionOfFills` into rings that each stay simple; the floor draws the same.

A seam is a span of a member's edge within 2 mm of another member's edge, the part of the members' outlines not on the union's outline.

Foundations that do not touch are separate groups. Through the tools they stand at least 0.7 m apart, wider than any face or stroke. The dev verb can place a pair closer, at any gap over 2 mm: they draw as two floors with two silhouettes, which across a gap narrower than a stroke merge into one thicker line. A group's `neighbours` are the rings of other groups' built foundations within the face reach of its floor, `floorGroups`' `faceReachMm`: the deepest lift a face is drawn at over every level, from the view config and `foundationHeightMeters` (63 mm at the defaults: the 16 level's held 62.5 mm drawn at 63, over the 53 of every closer level, 17.7), which the caller takes from `worldview::floorFaceReachMm`, since the sim reads no view config. It does not depend on the level the camera picks, so `shapeHash` can hold it; `floorGroups` runs again when `builtFloorsHash` (17.10), the view config revision, or `foundationHeightMeters` changes. Each face is cut by them (17.6), so no face lies on the other floor.

### 17.5 Floorboards

`libs/world-view/world/rendering/Floorboards.{h,cpp}`: `appendFloorboards(const FloorMember&, const PatternDef&, color, double jointMeters, double featherMeters, origin, FloorMesh&)`, a pure function. The floor is its ring filled once in `color`, the palette's colour, and the joints are thin feathered lines over it in `jointColor`. No board has a fill or tone of its own. `floorboardJoints` gives the joints as stretches of their centre lines, which is what the tests read.

The lattice is fixed to the world origin, turned to the member's own direction, so the rows of every floor that runs one way are the same lines:

- With `along` the unit vector of `floorDirection` and `across` it turned 90 degrees clockwise on the screen (`(-along.y, along.x)`), a world point `p` (millimetres from the world origin) has `s = p . along` and `t = p . across`.
- Row `j` is `t` in `[j * W, (j + 1) * W)`, with `W = boardWidthMeters`. The joint between rows `j - 1` and `j` is the line `t = j W`, drawn `g` wide.
- Row `j`'s end joints are at `s = o(j) + k * L` for every integer `k`, with `L = boardLengthMeters` and `o(j) = L * frac(j * rowStaggerFraction + rowJitterFraction * h(seed, j))`, `h` a number in `[0, 1)` from SplitMix64 over the material's `seed` and `j`. Neighbouring rows' end joints are then `L * frac(stagger + jitter * (h(seed, j) - h(seed, j - 1)))` apart, between 0.3 and 0.5 of `L` at the defaults (0.54 to 0.9 m), so no two rows' joints line up. An end joint is the line `s = o(j) + k L`, drawn `g` wide, over `t` in `[j W + e, (j + 1) W - e]` with `e = max(0, (g - f) / 2)` and `f` the feather (7.9): it stops where each row joint is whole, which is the row joint's centre line while a joint is held at a pixel, so its square end is under the row joint and leaves no lighter notch where the two meet.
- `g` is the joint width drawn (section 17.7). Ring coordinates are int64 millimetres; the lattice maths (`along`, `across`, `s`, `t`, `o(j)`) and a joint's ends are in doubles.
- A joint is drawn for the stretches of its centre line inside the ring. The ring's corners are taken into the lattice's `(s, t)`, the line's crossings of the ring's edges are sorted along it, and the line is inside between each odd crossing and the next (an edge counts when its two ends are on different sides of the line, an end on the line being on the low side), so a concave ring cuts a joint into its stretches with no boolean. A stretch under a millimetre long is not drawn.
- A joint whose centre line runs along a ring edge (the edge's two ends within `g / 2` of the line, and within 2 mm of one line parallel to it, what corners rounded to the millimetre can be off by) is left out for as far as that edge runs: the outline draws there. Past the edge's ends the joint is drawn, as on the row line a notch's edge lies along. The 9 by 7 m floor with its corner at the world origin, square to the screen, has 29 row lines through it at y 0 to 7; the two on its north and south edges are left out, so it has 27 row joints. An end joint on an east or west edge is left out the same way.
- Each stretch is one `assets::appendFeatheredLine` `g` wide: its two long edges ramps, so a joint is smooth at any angle, and its two ends cut square. An end is under what is drawn after it: the silhouette where the ring's edge is the floor's, a seam's top stroke, a face (painted after every joint), or the row joint an end joint stops in. A square end on an edge it meets at an angle reaches at most `g / 2` past that edge, less than those cover.
- Joints are emitted row by row in ascending `j`, each row's joint and then its end joints in ascending `k`: the order the construction visuals reveal (section 13).
- A row's end joints are tried only between the least and the greatest `s` the ring reaches in that row, so the work follows the joints there are and not the box round the ring.
- A member has at most `kMaxFloorJoints`, 16,384, joints at a level. The largest foundation the tools place, 2,500 m², has about 5,800 in Wood's boards. A member past the bound, which takes a pattern of very small boards on a very large floor or a dev-placed floor past the tools' size, has no joints at that level: it is its flat colour with its faces and outline, as every floor is from the 8 level out.

What is seeded from what: the lattice from the world origin and the stored direction, the end joints from the material's `seed` and the row index. Nothing reads the foundation's id, vertices, or neighbours, so a floor never changes when a neighbour is built, and after a merge (the extension carrying the target's direction) every joint inside the old outline is vertex for vertex what it was; only the joints the old seam cut run on. Two snapped foundations with one direction have their joints in line across their seam; two with different directions meet at the seam with their joints at an angle, the seam's top stroke between them (17.8). A foundation of another material lies on its own material's lattice.

### 17.6 The step's faces

For each loop of the group's floor (each `RegionPolygon`'s outer ring and holes), with consecutive collinear edges joined (within 2 mm, as `geometry::joinCollinearEdges` joins wall edges), each edge `a -> b` whose outward unit normal `n` (away from the floor) has `n.y > 0` has a face:

```
quad = a, b, b + (0, lift), a + (0, lift)        // plan millimetres, y down the screen
face = regionOfFills({{quad}}, {floor rings, nearby built rings})
```

`lift` is section 17.7's, a whole number of plan millimetres since the quad is plan geometry (`worldview::floorFaceLiftMm`): 53 at the 24 level and every closer one, 63 at the 16 level. A face is at most half a millimetre off the lift the level names. An edge has a face when `lift * n.y` is at least half a millimetre. Subtracting the floor is what keeps a face off another member's floor (a seam is inside the union, so it has no face at all) and off the floor beside a concave corner. The nearby built rings are the group's `neighbours` (17.4), the same set at every level, which only a dev-placed pair closer than 63 mm can have; they are in the group's `shapeHash`, so its view is rebuilt when one appears. The face is the floor colour times `assets::faceTone(n)`, alpha 1; at a level under `strokeThinBelowPixelsPerMeter` it is no darker than the floor's line colour (section 6), the greater of the two channel by channel, so the 16 level's south face, 0.56 by its tone, is the line colour, and a south-west face keeps its lighter 0.72. Its width across the edge is `lift * n.y`, at the 24 level and closer: a south edge 53 mm, an edge turned 45 degrees 37.5 mm, and in general an edge whose outward normal points `t` south of due east or due west `53 mm * sin t` (`t` 90 degrees is a south edge, 0 an east or west one, the convention `WallView.FaceWidths` uses), so an edge facing due east or west has none, since the quad has no area. Neighbouring faces at a convex corner share the vertical line down from the corner; at default anchors a south face is 0.56, south-east 0.44, south-west 0.72.

A face takes the colour of the member its edge belongs to. Where members of one group have different floor colours, the floor's loops are also cut at each seam's two ends before the faces are taken (`floorFaces`' `cuts`), so an edge that runs from one member's floor on to another's is two faces, each one colour. With one colour in the group nothing is cut.

A face is painted after every member's floor and joints, and has a ramp over the floor along the edge they share, section 7.9's rule for two tones on one edge: the face's colour, whole on the edge and clear a feather in, so the step's top edge is smooth at any angle. The ramp's two ends are square in from the edge, or run along the floor's next edge where that makes a corner under 90 degrees with the face's, so the ramp stays on the floor.

This is the walls' face rule, `width = inset + lift * n.y`, with no inset and the top on the footprint rather than lifted. `WallPrism`'s faces do not carry over: they are strips inside a footprint from an inward offset, and with an inset of 0 `faceFootprint` is empty, so the floor has its own few lines here and shares `faceTone`, the booleans, the tessellator, and the strokes.

### 17.7 Detail levels and small sizes

A floor view is built per level of `walls detailLevels`, chosen as a wall's is. At a level of density `d`:

- The joints draw when `boardWidthMeters * d >= floors boardMinimumPixels`: Wood's rows 0.25 m apart from the 16 level (4 px). They are `g = max(jointWidthMeters, strokeMinimumPixels / d)` wide, feathered `1 / d` (17.5): held at a pixel a joint is its centre line at its whole alpha with a ramp either side, as every stroke held there is (7.9). Under that the floor is its flat fill alone.
- Faces draw when `floorLift * d` rounds to at least `faceMinimumPixels` (`floorLift * d >= faceMinimumPixels - 0.5`), at `lift = max(floorLift, faceMinimumPixels / d)`. Under that there are none. The quad takes that lift in whole millimetres by one rule: `faceMinimumPixels / d` is taken to the micrometre, the greater of it and the lift's micrometres (17.2) is rounded to the millimetre, and a half goes up. 52,500 is 53 mm and the 16 level's 62,500 is 63, whatever side of the half a binary fraction would fall.
- Strokes are at least `strokeMinimumPixels / d` wide at a level of `walls strokeThinBelowPixelsPerMeter` or more. Under it the floor gives up its dark edge, as a wall does (7.5): 17.8 has each stroke.

| Level (px a metre) | Faces (the `lift` drawn, on screen) | Joints (row spacing, joint width) | Edge |
|---|---|---|---|
| 2, 4 | none (the 52,500 um is 0.105, 0.21 px) | none | line, 1 px |
| 8 | none (0.42 px) | none (rows 2 px apart) | line, 1 px |
| 16 | 63 mm, held at 1 px (0.84 unheld), in the line colour on a south edge | 4 px, 1 px (0.0625 m) | silhouette, 0.11 px (6.9 mm) |
| 24 | 53 mm, 1.27 px | 6 px, 1 px (0.0417 m) | silhouette, 1 px (0.72 held) |
| 48 | 53 mm, 2.54 px | 12 px, 1 px (0.0208 m) | silhouette, 1.44 px |
| 96 | 53 mm, 5.09 px | 24 px, 1 px (0.0104 m) | silhouette, 2.88 px |
| 160 | 53 mm, 8.48 px | 40 px, 1.6 px (0.01 m) | silhouette, 4.8 px |

At the default zoom the silhouette's centre line runs along the face's bottom edge, so of the face's 1.27 px about 0.77 px of tone shows above the stroke, and its ramp over the floor (17.6) adds half a pixel's worth above that: a south edge reads as a darker band and a line, the other edges as the line. At the 16 level a south edge is a pixel of the line colour and the other edges a trace of the outline, a ninth of its coverage. From the 8 level out every edge is the one line, in the floor's own colour darkened part way.

### 17.8 Outline

The floor takes the placed-item part outline (`ViewConfig`'s outline fields), one look with walls and items. `FoundationStyle` has no built edge.

- At a level of `walls strokeThinBelowPixelsPerMeter` or more, the silhouette stroke, `outlineColor` at `max(widthMeters, strokeMinimumPixels / d)`, round `unionOfFills` of the group's floor rings and its face pieces, every outer ring and hole, with `assets::appendFeatheredClosedStroke` (7.9).
- At a level under it that draws faces (17.7), the same stroke at `min(max(widthMeters, strokeMinimumPixels / d), strokeWallFraction * lift)`, `lift` the face's height as drawn: 0.11 of 63 mm, 6.9 mm, at the 16 level. Narrower than its feather, it keeps its reach at a lower peak (7.9).
- At a level under it that draws no face, no silhouette: the floor's edge is one line round each loop of the group's floor, `max(widthMeters, strokeMinimumPixels / d)` wide (a pixel at these levels with the shipped width), in the line colour of section 6 taken from the member each edge belongs to. A loop in one colour is one closed stroke. Where members of one group have different floor colours the loop is cut at each seam's two ends, as the faces are (17.6), and each stretch of one colour is an open stroke (`assets::appendOpenStroke`), its ends square.
- The top stroke on each seam, `outlineTopColor` at `max(topWidthMeters, strokeMinimumPixels / d)` and `topOpacity`, an open stroke along the span: `assets::appendOpenStroke(points, color, width, feather, mesh)`, beside the closed strokes in `StrokeBands`, butt-ended, its two long edges feathered (7.9). It is the line between two floors whose joints run different ways as much as between two that run alike. At a level under `walls strokeThinBelowPixelsPerMeter` it is `topWidthMeters` wide with no hold, 0.4 px at the 16 level and fainter the further out, so a far floor of several foundations reads as one.
- No stroke between a floor and its own faces.

### 17.9 The blueprint foundation's wireframe

A blueprint foundation, and one under construction, is the wireframe of its slab, with one exception the design states: it keeps a fill. A wall shows its progress by the solid rising inside its wireframe; a slab is a step high, with nothing to rise, so the foundation keeps its committed-pass fill over its floor ring only, in two layers: a faint base in the blueprint tint (`blueprintFill`), and over it the floor colour at an opacity that rises with build progress, from `progressAlphaMin` to `progressAlphaMax`. Those keys are the foundation's own (section 3.5), apart from the wall's and the opening's. The outline stays in `<Foundation> outlineColor` at its ramp alpha and `outlineWidthBlueprint`, and the foundation adds the lines of the step it will have when built, in the same line: the step lines take the outline's colour, opacity, and width, with no key of their own.

- Its faces are found as 17.6 finds them, with its own ring as the floor and the built floors near it subtracted as well: `regionOfFills({{quad}}, {its ring, built rings})`, the built rings those of the built foundations whose boxes come within the lift of its own. An edge a built floor covers gets none, as it would get none once built.
- Each face piece's outline is drawn but for the part on the foundation's ring, which the outline already draws: the lower edge, its ring edge moved down the screen by `lift`, and the short lines at its ends. The fills cover the floor ring and never the face; there are no joints.
- `lift` and whether the lines draw follow 17.7 at the level the camera's density picks from `walls detailLevels`: held at `faceMinimumPixels` from the 16 level, none from the 8 level out.

`CommittedGeometryCache::refresh` takes, beside the world and the undrawable set 14.4 gives it, a `FoundationStepInputs`: the detail level the camera's density picks, the view config revision, and `foundationHeightMeters`. The rings and fills are keyed on `version()`, `renderingRevision()`, and `floorPatternRevision()`. The step lines, in world metres, are rebuilt when `version()` or any step input changes, so a zoom that crosses from one detail level to another rebuilds them once and a zoom within a level rebuilds nothing. `renderCommitted` projects them each frame as it projects the ring, and draws them with `drawLine` beside the outline. No boolean or tessellation runs per frame.

### 17.10 Building, keeping, and drawing floor views

`libs/world-view/world/rendering/FloorView.{h,cpp}`: `buildFloorView(const FloorBuild&) -> FloorView`, pure, safe on any thread. `FloorBuild` is a build's whole input: the group and the view config, each shared with `FloorViews` and never written, each member's `floorPattern` and floor colour, the lift in micrometres, and the level's density. In metres from the group's origin, in this order: each member's flat fill and then its joints, member by member; the faces, each with its ramp; the seam strokes; the silhouette. One mesh per group; a group past 49,152 vertices is cut into chunks of whole foundations in ascending x, its faces and strokes in the last chunk, and a foundation too large for one chunk's 16-bit indices is cut between its triangles. Each stretch of a joint inside the ring is at most 8 vertices, and a joint is one stretch unless a concave outline cuts its line into more, so the largest foundation, 2,500 m² with about 5,600 end joints and up to about 200 row joints, is about 46,000 vertices at most when its outline is convex.

`worldview::FloorViews` (`FloorViews.{h,cpp}`), owned by `EntityRenderer` beside `WallViews`, as section 9 keeps walls:

| When | Work |
|---|---|
| `construction::builtFloorsHash` changes (every Built foundation's id, ring, material, and board direction, read when `ConstructionWorld::version()` moves), or the view config revision, or `foundationHeightMeters` | `floorGroups`; each group matched to its record by `shapeHash`. An unchanged group keeps its views. Where the hash of the built foundations is as it was (the view config or the height moved), a group whose `shapeHash` moved has the members it had and other neighbours under the new face reach: it is matched by its members, keeps its record, and its reference view draws until the view of the new shape is uploaded, as below. A wall, an opening, or a blueprint moves the version and not the hash, and nothing is grouped again |
| A group with nothing on the GPU, the first frame the camera sees it | Its reference level's `buildFloorView` and an `uploadInstancedMesh` per chunk, on the main thread. A group a foundation's change made is built in the next frame drawn whatever that frame has built, so a foundation just built is never missing. Any other waits once the frame has built `kFloorBuildVertexBudget`, 16,384, vertices (about 36 floors of 6 by 4 m), so a loaded base, or one the camera comes to, appears over a few frames, the first of them in the first |
| A group with a view on the GPU, per (level, view config revision, `floorPatternRevision()`, `foundationHeightMeters`), at first want | A `LevelBuilder` builds the view off the main thread, the reference level's as any other's, and it is uploaded within the frame's `UploadBudget`. The group's nearest resident view draws meanwhile: after a pattern, a view config, or a foundation height reload the floor is as it was until the new view is up, a few frames later. A build that fails (it threw, and the builder logged it) is not asked for again under its key: the reference level keeps the view it draws, so a floor that draws never goes missing, and another level's older view is released for the nearest level to draw |
| Upload order | Floors draw before walls, and `UploadBudget::take` always admits a frame's first mesh. `EntityRenderer` has the floors spend the budget first one frame and after the walls the next, so neither waits on the other frame after frame |
| Release | A level not drawn for `kEvictAfterFrames` is released; a group's reference view stays while the group exists. A view is its meshes on the GPU and its counts; no copy of it is kept on the CPU, and a group's shape is held once, shared with the builds that read it |
| Per frame at rest | Cull each group's box (its floor's box grown by the stroke half width, and down the screen by the lift); one `drawInstanced` per visible chunk. No hash, geometry, tessellation, or upload |

The wall view setting is in no key: switching it rebuilds no floor. A merge, a cut, or a completion changes one group's hash and rebuilds that group alone, on the main thread in the next frame drawn: the group has another shape, so nothing of it is on the GPU, and a view kept from the shape before would be missing the foundation just built. That build is the whole group's: every member's fill and joints (a member's joints at most `kMaxFloorJoints`, 17.5), one `regionOfFills` for each edge with a face, and one union over the group's floor and faces for the silhouette, so it grows with the members of the group and the corners of its outline. Nothing bounds the members of a group, so nothing bounds this build: a foundation snapped onto a group of many rebuilds all of them in that one frame. One foundation of 9 by 7 m is about 1,400 vertices (17.11), and the largest the tools place about 46,000.

**Where it draws.** `GameScene::render`: the terrain; `EntityRenderer::syncWalls` and `syncFloors`; `drawFloors`; `DrawingSystem::renderCommitted` and its flush; then the walls: `drawWalls` until 14.6, and from 14.6 the depth-sorted pass, where walls draw in their strips among the uprights. Nothing is pending when the floors draw: the terrain draw flushes before its tiles and queues no primitives (17.1), and nothing between it and `drawFloors` queues any, so no extra flush is added. If a later change queues primitives before `drawFloors`, those would land over the floors at the next flush; the floor tests' pass-order check (`FloorViews.DrawsBeforeTheCommittedPass`) pins it. `drawInstanced` draws at once, so the floors, their faces, and their strokes lie under everything the committed pass draws (blueprint foundations and their wireframes, a pending extension, a pending removal's fill, the rejected-graph centrelines), under walls, and under short flora, groundcover, and every upright. A face lies over the terrain only. Within the floors nothing overlaps but the strokes, which draw last in each view.

`DrawingSystem::renderCommitted` and `CommittedGeometryCache` keep the unbuilt foundations only, in the floor colour, with their ramp, blueprint outline, and step lines (17.9).

A foundation's material is always one the registry holds: the foundation tools, the dev `foundation` verb, and the dev test base ask `foundationMaterialRefusal` before they commit, and refuse any other by name. Every material's floor palette is one colour, at load and at each reload (17.2). So a floor, built or not, always has its pattern and its colour, and `<Foundation>` in `rendering.xml` has no colour to fall back on.

`/api/state?what=floors` reports `{lift, groups:[{foundations, chunks, level, joints, faceEdges, seams, viewsResident}], viewBuilds, levelBuilds, groupings}`; `viewBuilds` is how a test sees that an unchanged base rebuilds nothing, and `groupings` that a wall or a blueprint groups nothing again.

### 17.11 Cost

Joints only, a floor is one flat fill and a feathered line per joint: a board and its end joint come one for one, and the row joints add one a row. A line is at most 6 triangles and 8 vertices (two ramps and the whole part between; held at a pixel it is the two ramps). A 9 by 7 m Wood floor, square to the screen, at the reference level: a fill of 2 triangles, 27 row joints and about 140 end joints (28 rows of 9 m, an end joint every 1.8 m), 167 lines, one face of 2 triangles and its ramp of 2, and a silhouette of about 20: at most about 1,030 triangles and 1,370 vertices, about 36 KB on the GPU at 26 bytes a vertex. Turned, the count is the same but for the joints the outline cuts in two. At the 2, 4, and 8 levels it is the fill, the face where it draws, and the silhouette, under 30 triangles. The 60-building `town` base, each floor about that size: at most about 62,000 triangles and 82,000 vertices, about 2.1 MB, drawn in about 60 ranged draws. A build runs no boolean for a joint, only its line's crossings with the ring's edges; it is one `regionOfFills` per face edge and one union for the silhouette, on a foundation's completion, a merge, a cut, or a reload, never per frame. A blueprint's step lines are a few `regionOfFills` per `version()` change and level.

### 17.12 What does not change

The sim, nav, sight, collision, placement, selection, hit-testing, the drawing tools, and the rooms overlay all read the plan footprint and nothing of this section; nothing in the sim reads `foundationHeightMeters` or a pattern, the two floor-direction constraints are read only when a foundation is placed or a blueprint reshaped, and `floorDirection` is a field the sim stores: `floorGroups` copies it into each `FloorMember` for the drawing, and nothing else reads it. A wall's height and an item's height are both measured from the floor they stand on, so the indoor height rule (section 12) compares them as it does. Walls, placed items, and colonists on a floor draw where they did. A selected foundation's outline is the construction overlay's, on the plan ring.

### 17.13 Tests

`libs/sim/construction/FloorShape.test.cpp`:

- `SnappedFoundationsAreOneGroup`: two built foundations sharing 3 m of a 6 m edge are one group with one 3 m seam; two snapped along a 37 degree diagonal edge, the second's vertices quantised 1 mm off the first's line, are one group whose floor is one polygon with no hole; two 1 m apart are two groups; a blueprint beside a built one is in no group.
- `RingsTouchNeedsASharedStretch`: an edge that bridges a notch of the other ring, only its two ends on it, is no touch, either way round; the same edge moved to lie along the notch's side is one.
- `FloorDirectionIsTheLongestRun`: a 9 by 7 m rectangle turned 31 degrees runs along its 9 m sides; a rectangle with an extra collinear vertex in a long side the same.
- `FloorDirectionFallsBackToTheBoundingRectangle`, fixtures by name: `Ellipse8x5At20` (an 8 by 5 m ellipse of 64 edges, long axis at 20 degrees) runs within 2.8 degrees of 20 degrees; `Ellipse8x5At0` runs within 2.8 degrees of east to west; `Circle4m64` (a 4 m circle of 64 edges) and `Octagon3m` (a regular 3 m octagon, each edge 1.24 m, under the 1.8 m run) run exactly (1, 0); `Ellipse8x5At20Nudged` (`Ellipse8x5At20` with one vertex moved 5 mm) runs within 2.8 degrees of 20 degrees as well.
- `CornerTouchIsTwoGroups`: two built 4 by 4 m foundations meeting only at one corner are two groups, `ringsTouch` false both ways, and `foundationsTooClose` still accepts the pair.
- `CourtyardIsOneGroupWithAHole`: four built foundations round a 4 by 4 m courtyard are one group whose floor is one polygon with one 4 by 4 m hole; the floor is `unionOfFills`', and `unionRings` on the same rings answers `ResultHasHole`.
- `DevPairCloseButApart`: two built foundations 0.02 m apart, placed by the dev verb, are two groups, and no face of the north one lies on the south one's floor.
- `FloorDirectionTies`: a 5 by 5 m square and a 5 by 5.2 m rectangle run east to west; a 5 by 5.3 m one along its 5.3 m sides; a square turned 45 degrees runs from south-west to north-east; an L of two 6 m runs east to west.

`libs/sim/construction/ConstructionWorld.test.cpp`: `FloorDirectionSetAtCommit`, `BlueprintReshapeRetakesIt`, `BuiltCutKeepsIt` (a cut that leaves the 7 m sides longest), `ExtensionReshapeKeepsItsDirection` (`reshapeFoundation` called directly on a pending extension, skipping the validator, leaves the target's direction), `ExtensionTakesItsTargetsDirection` (and its own once its target is removed), `MergeKeepsIt` (an extension that makes the north to south run longest).

`libs/world-view/world/rendering/Floorboards.test.cpp`:

- `JointsTileTheRows`: a 9 by 7 m ring with its corner at the world origin, square to the screen, at the 24 level has 27 row joints (the lines on its north and south edges left out), and the same ring moved 0.1 m south has 28; every joint is one stretch inside the ring, a row joint the floor's 9 m along its row line and an end joint from one row line to the next, a board's length from the next in its row.
- `WorldAnchored`: one foundation's joints built alone, beside a snapped neighbour, and after a merge have the same ends, to the millimetre, inside its ring.
- `StaggerKeepsJointsApart`: over 1,000 rows, neighbouring rows' end joints are never under 0.54 m apart along the row.
- `ConcaveRingClips`: an L-shaped ring square to the screen and turned 37 degrees: every stretch's ends and middle are inside the ring.
- `DirectionsMeetAtTheSeam`: two snapped foundations with directions 90 and 0 degrees: each one's joints stop at the seam.
- `JointLeftOutAlongAnEdgeOnly`: a notch whose edge runs a millimetre off a row line leaves that row's joint out for the notch's 2 m and drawn on either side of it.
- `TooManyJointsAreNone`: 0.02 by 0.05 m boards give a 3 by 2 m floor its joints and a 9 by 7 m floor none; a 50 by 50 m floor in Wood's boards has under half the bound.

`libs/world-view/world/rendering/FloorView.test.cpp`:

- `FaceOnSouthEdgesOnly`: the 9 by 7 m ring at the 24 level has one face, 9 m by the 53 mm the level draws the lift at (0.477 m², to 0.001), in #A8764B times 0.56, with its ramp a pixel wide over the floor; none on the north, east, or west edges.
- `FaceCutWhereTheColourChanges`: two snapped members on one line in two floor colours have two faces, each its member's colour, meeting below the seam's end.
- `AngledEdgesShowLess`: a square turned 45 degrees has two faces, each 37.5 mm across its edge, toned 0.44 (south-east) and 0.72 (south-west), meeting on the vertical line below the south corner; an edge whose outward normal points 10 degrees south of due east shows 9.2 mm.
- `FaceStopsAtANeighbour`: a foundation whose south edge is half covered by a snapped one below it has a face on the uncovered half only, and no face triangle lies inside any floor ring.
- `CourtyardNorthSideOnly`: the courtyard group has two faces: one 4 m long on the courtyard's north side, and the group's outer south edge. The courtyard's east, west, and south sides have none.
- `FaceByLevel`: the lift is 52,500 micrometres; at the 24 level the face is 53 mm; at 16, 63 mm; at 8, none; the reach is 63 mm. A 0.25 m height at 0.35, whose product in single precision is under 87.5 mm, is 87,500 micrometres and 88 mm.
- `JointsByLevel`: joints at 16 and 24, 0.0625 m and 0.0417 m wide, each a centre line and two ramps with no whole part; at 160, 0.01 m wide, whole between its ramps; at 8 the floor is its flat fill and nothing else but the line round it.
- `SeamIsTheTopStroke`: two snapped foundations have one open stroke along their 3 m seam, none between a floor and its face.
- `FarLevelsGiveUpTheDarkEdge`: a 9 by 7 m floor. At the 8 level its edge is 32 m of line a pixel wide in the line colour and nothing is in the outline's; at the 16 level its south face, 63 mm, is the line colour and the silhouette round floor and face is 0.11 of 63 mm wide; at the 24 level the face is toned and the silhouette held at a pixel. A 3 m seam's top stroke is 0.025 m wide at the 16 level and a pixel at the 24. Two members in two colours at the 8 level each have their own line colour along their own 17 m of the outline.
- `ChunksCutBetweenFoundations`: a group built with a small vertex budget is cut into chunks, each under the limit, that draw the same floor, joints, and faces as the group in one chunk.

`CommittedGeometryCache.test.cpp`: a built foundation is not in the flat drawing; `BlueprintStepLines` (a blueprint 9 by 7 m foundation at the 24 level has a lower edge the lift below its south edge and two end lines the lift long; at 8, none; one whose south edge a built floor covers, none; a zoom from the 24 level to the 16 rebuilds them once and a zoom within the 24 level not at all); `BlueprintFillIsTheFloorOnly` (every fill triangle of a blueprint foundation lies inside its ring, none in the step's face below it). `FloorViews.test.cpp`: `UnchangedBaseRebuildsNothing`, `OnlyTheChangedGroupRebuilds` (a wall commit and a blueprint's reshape group nothing again; a foundation completing beside another group rebuilds that group), `ALoadedBaseBuildsOverFrames` (96 floors appear over frames, and one built meanwhile is in the next frame), `WallViewSwitchRebuildsNoFloor`, `PatternReloadRebuildsEveryGroup` (off the main thread, the old views drawing meanwhile, and no wall view rebuilt), `DrawsBeforeTheCommittedPass`, `CameraLevelArrivesAndIsReleased` (a level the camera moves to is built off the main thread while the reference level draws, then drawn, and released once it has gone undrawn), `UploadsWaitTheirTurn` (a built view waits in a frame the walls spend first and is uploaded in one the floors do), `AFailedRebuildKeepsTheFloor` (a rebuild that fails off the main thread leaves each floor drawing the view it had, and is asked for once), `AReachChangeKeepsEveryFloorDrawn` (a view config reload that brings a floor 0.1 m away within the face reach builds nothing on the main thread, and both floors draw until the new views arrive). `DrawingSystem.test.cpp`: `AFoundationInAnUnknownMaterialIsRefused` (the refusal the dev `foundation` verb answers its 400 with, and the tool's close refused in the same words). `Polygon.test.cpp`: `VertexTouchesRing.WithinTheToleranceOfTheOutline`, `RingsTouch.AtTheToleranceAndTheShortestStretch` (2 mm apart touches and 3 does not; a shared 5 mm does and 4 does not). `WallPrism.test.cpp`: the collinear join on a ring. `StrokeBands.test.cpp`: `AnOpenStrokeIsCutSquareAndMitred`. `ConstructionRegistry.test.cpp`: `FloorAndWallPatternsAreSeparate` (Wood's floor colour #A8764B, its wall colour #C8915A), `PatternsReloadMovesTheRevisionOnlyWhenAValueChanges` (a floor value moves the floors' revision alone, a wall value the walls'), `UnknownEmitterIsRefused` (`Pattern1`), a floor palette of two colours refused, a wall material with no pattern palette refused, and the rejection-table rows: `foundationHeightMeters` 0 and 0.31, `floorDirectionToleranceMeters` 1.1, `floorDirectionMinimumRunMeters` -1, `seed` -1 and `abc`, `jointColor` `#7A55`, `rowStaggerFraction` 0.2 with `rowJitterFraction` 0.15 (0.05 under 0.1) and 0.8 with 0.15 (0.95 over 0.9), `boardWidthMeters` 0.04, `boardLengthMeters` 0.4 under a 0.25 board, `jointWidthMeters` 0.07 against a 0.25 board, `rowStaggerFraction` 0.9, `rowJitterFraction` 0.35. `ViewConfig.test.cpp`: `floors boardMinimumPixels` 1 (under twice the stroke minimum) and 33. `ViewConfigCommand.test.cpp`: `ViewConfigReloadsPatterns`.

Scenario 31 (`docs/testing/scenarios/31-wall-look.md`) has the floor's steps, from its step 22 to its exit, on its built foundation `14,0;22,0;22,6;14,6`. The wall view switch is `FloorViews.WallViewSwitchRebuildsNoFloor`'s until 14.8 adds the button, whose scenario step reads `what=floors` `viewBuilds` either side of a click.

## 18. Related documents

- [Wall look](../../design/game-systems/world/wall-look.md): the design spec
- [Rotatable placed items](./rotatable-placed-items.md): the projection, the outline, depth strips, and the item view path walls share
- [World depth sorting](./world-depth-sorting.md): the stream
- [Building and construction architecture](../building-construction-architecture.md): the topology, bands, junctions, and config
- [Sight softening](../sight-softening.md): vector feathers, which the shadow work uses
- [Monorepo structure](../monorepo-structure.md): the dependency order this follows (`geometry` under `world` under `assets` under `sim` under `world-view`)
