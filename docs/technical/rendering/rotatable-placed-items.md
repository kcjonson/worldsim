# Rotatable placed items: technical design

**Epic:** WOR-1131 (Freely rotatable placed assets: showing height at any angle)
**Design spec:** [Rotatable placed items](../../design/game-systems/world/rotatable-placed-items.md)

How a placed item (furniture, a workstation, storage, anything a colonist crafts and the player places) is defined, built into geometry at any turn, sorted against colonists and other items, drawn, placed, collided with, used, and previewed. The player-facing behaviour and the art contract are in the design spec.

## 1. What the design rests on

| Area | What it rests on |
|---|---|
| Asset definitions | `AssetDefinition` (`libs/assets/assets/AssetDefinition.h`), parsed in `AssetRegistry.cpp`; `assetType` dispatches in `parseAssetType`. `simple` is one SVG normalised by `worldHeight`, `procedural` a generator (`<generator><scriptPath>`), run only for procedural defs. Load problems go into the registry's validation report (`m_validationReport`) |
| Detail levels | A def's `<detailLevels>` (screen densities in pixels a metre, `assets/DetailLevels.h`): the renderer draws each template at the level the camera's density picks (`detailLevelFor`, `InstancedEntityRenderer::settleLevel`), and everything that isn't drawing reads the reference level (24 px/m). A shape is tagged by SVG `data-lod` or Lua `path:setLod`; the ground SVG reader resolves `data-lod` in one pugixml pass (`GroundSvg.cpp`, [Ground textures, LOD](../ground-textures.md#lod)) |
| Instance transform | `assets::InstanceTransform`: `world = R(rotation) * (local * scale) + position` |
| Placed render records | `assets::PlacedEntity` (`SpatialIndex.h`) and `assets::Upright` (`WorldDepthSort.h`): position, rotation, scale, tint, anchor, `templateId`, an optional `partTransforms` pointer |
| Dynamic entities | Placed stations and storage are ECS entities (`Position`, `Rotation`, `Appearance`) drawn by `DynamicEntityRenderSystem` |
| Depth sort | The Y-sorted upright stream, one `anchorY` each ([World depth sorting](./world-depth-sorting.md)). `InstancedEntityRenderer::emitSorted` walks it once: templates go into instanced draws planned by `RunPlanner`, which lets anything that overlaps nothing on screen share a draw however late it sorts; animated colonists go through the CPU triangle batch |
| Template builds | `LevelBuilder` (`libs/world-view`), owned by `InstancedEntityRenderer`: builds (template, level) meshes on a worker pool, drops a request not wanted again by `endFrame`; the renderer uploads results within `kUploadVertexBudget` |
| Culling | `WorldDepthGather` pads the view by `AssetRegistry::maxReachMeters()`, raised as templates are built, and culls by origin |
| Placement | `PlacementMode`, `PlacementSystem::spawnEntity` (creates the ECS entity), `footprintAt` and `isAreaBuildableNow`, `GhostRenderer` (CPU triangle batch), `ecs::Packaged` (`targetPosition`) |
| Placed obstacles | Nav carves, and `PlacedObstacleCollisionSystem` pushes against, the colliders of entities in the placement executor's chunk index (`placement->getChunkIndex`, `NavigationSystem::serveLimit`), keyed by chunk, position, and def. Every ring in the mesh enters the placed occluder index sight reads. A work target inside a placed obstacle routes to `standPointsBeside` (`routeEndOf` in `AIDecisionSystem.cpp`) |
| Snapping | `construction::SnapEngine` (`libs/sim/construction/`) and `assets/config/construction/snapping.xml`, read through `SnappingConfig` |
| Colliders | `CollisionShape` rect or polygon in the def's pivot frame; a polygon is one simple closed ring with area, concave allowed (`collisionPolygonProblem` in `AssetRegistry.cpp`), as nav's wall rings are concave; `nav::placedObstacleOutline` (`NavInputBuilder.h`) puts it in the world through `InstanceTransform` |
| Selection | Per-template silhouette rings and hit region (`AssetRegistry::getSilhouette`, `geometry::silhouetteOfTriangles`, a vector union of the mesh's triangles) ([Entity selection silhouette](./entity-selection-silhouette.md)); the outline is injected into the stream in pieces, each at its anchor (`SelectionOutline`, `OutlineCursor`), one piece for anything but a parts item |
| SVG to mesh (salal) | `renderer::loadSVG` gives `LoadedSVGShape`s with flattened paths, fill, `GradientFill` (with its `xform`), stroke colour and width; `appendShapeMesh(shape, mesh)` (`SVGLoader.h`) tessellates the fill, colours it, and builds stroke bands (`appendStrokeBand`), and tags one `MeshPart` per shape. Indices are 16-bit; geometry past 65535 vertices is dropped with a warning. The art check `renderer::svg::checkArt` is in the build-tool library `salal_svg_build` (linked as `salal::svg_build`). Foundation has no 2D affine matrix type |
| Instanced draws (salal) | `Primitives::uploadInstancedMesh` and `drawInstanced(handle, instances, count, camera[, indices])`, which by default draws every index of the mesh for each 32-byte `InstanceData` |

World units are metres: 1 tile is 1 m (`kTileSize`). Art has no pixel size. Every length in this document (part sizes, line widths, offsets, tolerances) is in metres, and the only pixels are screen densities (detail levels, `data-lod`) and screen-space input thresholds, each named where it is used.

## 2. The projection

Planometric oblique. The ground plan is drawn undistorted and turns freely; height moves a point straight up the screen. For a point at plan position `(x, y)` in metres, `y` down the screen, at height `z` metres:

```
screenX = x
screenY = y - z * heightRatio
```

Screen coordinates here are world metres in the camera's plan; the camera's scale and offset follow as for everything else. Consequences the rest of this document leans on:

- Screen x is plan x, so a thing's drawing spans its footprint's x range (and its outline's half width). Two things whose footprints don't overlap in x don't overlap on screen.
- A view ray (the points that land on one screen point) runs `(x, y + s * heightRatio, z + s)`: toward the viewer is south and up. Along one vertical screen line, of two solids whose plan footprints are disjoint, the one further south is nearer the viewer wherever both are crossed, whatever their heights; of two solids one above the other, the higher is nearer.
- A side face's outward plan normal `n`, after the item's turn, faces the viewer when `n.y > 0`.

`heightRatio` is one value in `assets/config/rendering/view.xml`, read with the definitions and changed while a game runs as section 10 says:

```xml
<WorldView>
  <!-- Screen metres a metre of height rises. Shared by every thing with height. -->
  <heightRatio>0.35</heightRatio>
  <!-- The one light: from where on the screen (degrees clockwise from the top of the screen)
       and how high above the ground. Shading reads it; so does WOR-1135. -->
  <light azimuthDegrees="315" elevationDegrees="40"/>
  <!-- Side shading (section 7). -->
  <sideShading ambient="0.66" diffuse="0.6" wrap="0"/>
  <!-- Part outlines, metres. -->
  <partOutline color="#33241A" widthMeters="0.03" topColor="#33241A" topWidthMeters="0.025" topOpacity="0.8"/>
  <!-- Item drawings (section 6). -->
  <drawings aspectTolerance="0.01" curveToleranceMeters="0.002" overflowMeters="0.01" faceDetailMinWidthMeters="0.04"/>
  <!-- Depth strips (section 6.7). -->
  <depthStripWidthMeters>0.25</depthStripWidthMeters>
  <depthStripRiseMeters>0.1</depthStripRiseMeters>
  <depthStripMergeMeters>0.02</depthStripMergeMeters>
</WorldView>
```

Everything with height uses this projection and this ratio. Walls are the other thing with height; their height, how they draw their faces, and the tuning of `heightRatio` against them belong to WOR-740 (Finish buildings: rotated-shape snapping, wall styling, enclosed state). This spec defines the rule they draw by and does not draw them.

Flora keeps its billboard art (the tilt is in the drawing, as [World depth sorting](./world-depth-sorting.md) says); it does not use the projection.

## 3. Rotation convention

`ecs::Rotation::radians` is the turn of the entity's local frame, the `rotation` that `InstanceTransform` applies: radians, positive from +X toward +Y, which is clockwise on the screen since +Y is down. A placed item's front is its local +Y side, so at turn 0 the front faces down the screen, and an item at turn `t` faces `(-sin t, cos t)`. Its right side (as a viewer in front sees it) is local +X: at a small clockwise turn the right side swings toward the viewer and shows. This is the meaning of `ecs::Rotation` for every entity; piles and packaged crates carry 0, `MovementSystem` writes a mover's heading there (the direction of its velocity), and movers draw by `FacingDirection`, not by it.

- A placed item's turn is a whole number of quanta, `kTurnQuantumDegrees` (0.01 degrees): `k` in `[0, 36000)`, stored as `k * quantum` in radians (computed in double, stored as float). Everything that sets a turn (placement, relocation, install, dev spawn, load) rounds it to the nearest quantum and then wraps the count into `[0, 36000)`, in that order, so 359.996 degrees is quantum 0, never 36000, and the turn the view is drawn at and the turn the collider stands at are the same number, and the view cache keys on `k` (section 10). Snap stops (multiples of 15 degrees, a wall's direction rounded to the quantum) are exact quanta. A wall direction rounded to 0.01 degrees is off by at most 0.005 degrees, 0.26 mm over a 3 m edge.
- `PlacementSystem::spawnEntity(defName, worldPos, turn)` stores the turn in `ecs::Rotation`.
- `DynamicEntityRenderSystem` reads `ecs::Rotation` into the record it builds.
- `footprintAt` and the ghost build `InstanceTransform(position, turn, 1)`.
- XML authors turns in degrees clockwise (`turnDegrees`), converted at load.

## 4. Asset schema

### 4.1 The definition

A parts def is `<assetType>parts</assetType>`, a third value for `parseAssetType`. It has no `svgPath`, `worldHeight`, `variantCount`, `placement`, `collision`, or `generator`; the registry refuses a parts def that has any of them. A parts item is placed at scale 1. Capabilities, category, `handsRequired`, `<detailLevels>`, and the rest of the def are as for any asset.

```xml
<parts>
  <part name="..." outline="none"?>
    <footprint> <rect .../> | <round .../> </footprint>
    <height bottom="m" top="m"/>
    <top color="#RRGGBB" drawing="file.svg"?/>
    <sides color="#RRGGBB" drawing="file.svg"?>
      <face side="front|back|left|right ..." drawing="file.svg"/>*
    </sides>
  </part>*
</parts>
<placements>
  <place part="name" x="m"? y="m"? turnDegrees="deg"?/>*
</placements>
<useAreas> area shapes </useAreas>?
<clearance marginMeters="m"?> area shapes </clearance>?
<partsScript>file.lua</partsScript>?
```

- `<rect minX minY maxX maxY/>`, metres in the part's own frame, the same attributes as the `<collision><rect>` override. Its edges are, in order, back (`minY`), right (`maxX`), front (`maxY`), and left (`minX`): named as a viewer standing in front of the item sees them.
- `<round x y radius sides/>`: a regular polygon of `sides` (3 to 32) about `(x, y)` (each 0 when left out), `radius` its circumradius, vertex `i` at angle `(i + 0.5) * 2 pi / sides` from +X toward +Y. It has a flat edge at the front and the back when `sides` is a multiple of 4, and flat ends left and right when `sides` is even and not a multiple of 4. Its faces have no names; they all take the `<sides>` drawing.
- `<height bottom top/>` in metres above the ground. `bottom` 0 stands on the ground; a worktop on a carcass has `bottom` equal to the carcass's `top`. `top` equal to `bottom` is a flat part: a top only, no sides, no collider (a crafting area, a rug).
- `<top>`: `drawing` if it has one, else a plain fill of `color`.
- `<sides>`: `color` is every side's plain colour. `drawing` on `<sides>` goes on every face not given one by a `<face>`; it is how a round's facet strip is given. `<face side="left right" drawing=.../>` puts one drawing on several faces, which must have the same proportions.
- `<place>`: the part at `(x, y)` metres in the item's frame, turned `turnDegrees` clockwise about its own origin. Defaults 0, 0, 0. A part placed nowhere is an error.
- `<useAreas>` and `<clearance>`: section 4.2.
- Colours are `#RRGGBB`. Part outlines take the config's colour (section 6.5); an item has no outline colour of its own. `outline="none"` on a `<part>` draws that part with no part outline, as CSS's `outline: none` does: a mark on the ground that should read as drawn on the earth, not as a solid thing with an edge. Left out, the part is outlined; any other value is an error.
- `<partsScript>`: section 4.5.

Every polygon in the item's frame is wound the same way, vertex angle increasing from +X toward +Y (clockwise on the screen): a rect's corners back-left, back-right, front-right, front-left, and a round's vertices by `i`. Turns preserve it.

The item's frame is its pivot: `(0, 0)` is the point the entity's position stands for, and an author puts it at the middle of the item's footprint, as every def has one pivot ([Collision shapes](../vector-graphics/collision-shapes.md#one-pivot-per-def)).

### 4.2 Use areas and clearance

A use area and a clearance are the same kind of thing: an **area**, a set of shapes in the item's frame, in metres, unioned. An area's shapes come from two sources, mixed freely in one element:

- `<around distanceMeters="m"/>`: the item's collider (section 11) grown outward by the distance, corners rounded to the drawing curve tolerance.
- `<circle x="m" y="m" radius="m"/>`: a disc, flattened to the drawing curve tolerance.
- `<rect minX minY maxX maxY/>`: a rectangle.
- `<drawing file="area.svg" minX minY maxX maxY/>`: an SVG in the item's folder whose viewBox maps onto that rectangle of the item's frame, at turn 0, left edge to `minX` and top edge to `minY`. Its filled shapes, each filled by the nonzero rule, unioned, are the area (a `fill-rule="evenodd"` is an error: a hole is wound against its outline); strokes are ignored, so an artist can keep an outline of the item's plan in the file as a stroke-only guide. The viewBox's proportions must match the rectangle's within `aspectTolerance`, as for any drawing.

At load every shape becomes polygons in the item's frame, and an area is their union, a set of simple polygons with holes (`geometry` boolean union, the one the construction code uses). After load there is one representation and one code path whatever the source; validation, the turn, the targeting, the placement checks, and the overlays read only the polygons.

`<useAreas>` holds one or more use areas, each `<area name="...">` with shapes, or shapes directly for a single unnamed one. With no `<useAreas>`, the item has one use area, `<around distanceMeters=pathingClearanceMeters/>` (0.7 m, read from `assets/config/construction/constraints.xml`). A flat-only item (a crafting area) has no collider, so its default use area is its footprint grown by that distance.

`<clearance>` is one area. `marginMeters="m"` is shorthand for `<around distanceMeters="m"/>`, and the two may be combined with shapes. With no `<clearance>`, or margin 0 and no shapes, the item has none. An item's **reserved region** is its collider unioned with its clearance; like the collider (section 11.1) it may be concave.

A use area has **room** when the largest colonist collider fits somewhere inside it, by one geometric test: the **standing region**, the use area less the ground no one may stand on (anything not walkable ground, water, wall bands, and every collider: installed items and other placed obstacles, pending install targets, and the item's own), eroded by `kLargestColonistRadiusMeters` (0.3 m, in `libs/assets`, the value `ecs::AgentRadius` takes its default from, which every colonist has), is not empty. One colonist fitting is enough: a use area is usable by one person at a time. A stand point (section 12) is a point of the standing region. The erosion is vector geometry (`assets::standingRegion`, `libs/assets/assets/UseAreaRoom.h`), one function for validation, the ghost, and the installed item: the standing region is the area, on the open ground where there is any, less every edge of the area and of the open ground swept by a disc and less every obstacle grown by it (an obstacle is near when its box is, so one holding the whole area takes it all), by the geometry library's boolean (`geometry::regionOfFills`, the region every `within` group fills and no `without` group fills), in micrometres. The disc is a 16-sided polygon round the colonist's circle, turned with the item, with flat sides facing the item's own axes and diagonals. The erosion is conservative, not exact: never more room than a true disc leaves, and up to 6 mm less (2% of the radius, at the polygon's corners), or 11 mm on chorded runs (below); a strip along the item a millimetre wider than the disc keeps a millimetre of room at every turn. A run of short edges (a drawn area's rounded corner) straying no more than 5 mm from the chord across it is swept as that chord by a disc grown 5 mm, and the open ground is not intersected but cut at every edge where it ends, each piece left kept only when a point inside it is on standable ground: the same region, at a fraction of the boolean's work. The item's own collider is always one of the obstacles, whether or not the mesh holds it yet, and so is any installed item whose rings have not reached the mesh. The inputs come from where the test is asked:

- At validation (rule 11) there is no world and no mesh: the def's own geometry only, the use area less the item's own collider, at turn 0.
- At placement (section 14.2): the nav mesh, which holds walkable ground, water, built walls, and installed obstacles; blueprint wall bands from the construction world; pending targets from `PlacedItemIndex`; and the ghost's own collider. The ground under an item being moved, where only its own rings stand, reads as open, so it may be slid over its own old spot.
- Afterwards (the blocked state, section 12, and the stand point): the nav mesh, the item's own collider, pending targets and installed items not yet in the mesh from `PlacedItemIndex`. A blueprint wall counts once it is built and in the mesh.

At placement and afterwards, ground not explored or not meshed is taken out of the area: the standing region is cut at the seen record's edge (`PlayerVisibilitySystem::appendSeenEdges`, the record being a vector shape) and at the mesh's edge, both swept by the disc like any other edge, so each piece of it lies wholly on seen, meshed ground or wholly off it, and the pieces off it (their inside point unseen) are dropped: no stand point is ever on unseen ground. If that leaves no room, the area is read again as if every unseen and unmeshed place were open, only the faces no one may stand on taken out; if that has room the answer is "Use area unexplored", and otherwise the item has no room. An area walled off and partly unseen has no room.

### 4.3 Folder layout

One SVG per drawing, in the item's folder. A drawing may be named by several faces or parts of the same item; a path outside the item's folder (including `@shared/`) is an error, since parts and their art belong to their item. The folder of the worked example below, the ui-sandbox's demo bench:

```
assets/sandbox/items/Workbench/
├── Workbench.xml
├── carcass-front.svg      face 2.84 m x 0.72 m
├── carcass-back.svg       face 2.84 m x 0.72 m
├── carcass-end.svg        face 0.84 m x 0.72 m   (left and right)
├── worktop-top.svg        top  3.0 m  x 1.0 m
├── worktop-end.svg        face 1.0 m  x 0.08 m   (left and right)
├── vise-top.svg           top  0.32 m x 0.3 m
├── vise-front.svg         face 0.32 m x 0.18 m   (front and back)
├── vise-end.svg           face 0.3 m  x 0.18 m   (left and right)
├── toolbox-top.svg        top  0.46 m x 0.28 m
├── toolbox-front.svg      face 0.46 m x 0.2 m
├── toolbox-back.svg       face 0.46 m x 0.2 m
└── toolbox-end.svg        face 0.28 m x 0.2 m    (left and right)
```

Each drawing's viewBox has the proportions of what it covers, at any scale.

### 4.4 Worked example: the workbench

The ui-sandbox's demo bench, which its item-turntable scene shows: a carcass under a worktop, with a vise and a toolbox standing on it as parts of their own. The game's Workbench (`assets/world/stations/Workbench`) is another shape of the same schema: a worktop 1.8 m by 0.7 m on four legs, one leg part placed four times, with a rail part placed front and back, the tools on it drawn on the worktop's top drawing rather than standing on it as parts, and its use area and clearance a strip along its front as here.

```xml
<?xml version="1.0" encoding="UTF-8"?>
<AssetDefinitions>
  <AssetDef>
    <defName>Workbench</defName>
    <label>Workbench</label>
    <assetType>parts</assetType>
    <category>Furniture</category>
    <handsRequired>2</handsRequired>
    <capabilities>
      <craftable/>
    </capabilities>
    <detailLevels>8, 24, 60</detailLevels>

    <parts>
      <part name="carcass">
        <footprint><rect minX="-1.42" minY="-0.42" maxX="1.42" maxY="0.42"/></footprint>
        <height bottom="0" top="0.72"/>
        <top color="#9A6A3F"/>
        <sides color="#9A6A3F">
          <face side="front" drawing="carcass-front.svg"/>
          <face side="back" drawing="carcass-back.svg"/>
          <face side="left right" drawing="carcass-end.svg"/>
        </sides>
      </part>
      <part name="worktop">
        <footprint><rect minX="-1.5" minY="-0.5" maxX="1.5" maxY="0.5"/></footprint>
        <height bottom="0.72" top="0.8"/>
        <top drawing="worktop-top.svg"/>
        <sides color="#B38654">
          <face side="left right" drawing="worktop-end.svg"/>
        </sides>
      </part>
      <part name="vise">
        <footprint><rect minX="-0.16" minY="-0.15" maxX="0.16" maxY="0.15"/></footprint>
        <height bottom="0.8" top="0.98"/>
        <top drawing="vise-top.svg"/>
        <sides color="#8D9193">
          <face side="front back" drawing="vise-front.svg"/>
          <face side="left right" drawing="vise-end.svg"/>
        </sides>
      </part>
      <part name="toolbox">
        <footprint><rect minX="-0.23" minY="-0.14" maxX="0.23" maxY="0.14"/></footprint>
        <height bottom="0.8" top="1.0"/>
        <top drawing="toolbox-top.svg"/>
        <sides color="#8B4A37">
          <face side="front" drawing="toolbox-front.svg"/>
          <face side="back" drawing="toolbox-back.svg"/>
          <face side="left right" drawing="toolbox-end.svg"/>
        </sides>
      </part>
    </parts>

    <placements>
      <place part="carcass"/>
      <place part="worktop"/>
      <place part="vise" x="1.18" y="0.39"/>
      <place part="toolbox" x="-1.09" y="-0.28"/>
    </placements>

    <useAreas>
      <rect minX="-1.2" minY="0.5" maxX="1.2" maxY="1.2"/>
    </useAreas>
    <clearance>
      <rect minX="-1.5" minY="0.5" maxX="1.5" maxY="1.2"/>
    </clearance>
  </AssetDef>
</AssetDefinitions>
```

Twelve drawings: three tops and nine sides. The worktop's long edges, 8 cm high, are plain. The vise overhangs the worktop's front edge by 4 cm (its front at y = 0.54), as a bench vise does. The crafter works from the strip in front of the bench, and the clearance keeps other items and walls out of the 0.7 m in front of it, as deep as the strip, so a wall drawn flush against the clearance still leaves room to stand; the bench's back and ends have none, so it backs flush onto a wall and can stand end to end with another.

Parts order (section 6.6): the worktop overlaps the carcass in plan and stands on it, so it draws later; the vise and the toolbox stand on the worktop and overlap it and the carcass in plan, so they draw after both; the vise and the toolbox share no vertical line, so their order between them is free.

A stool is two parts and five placements, one drawing, and the defaults for use and clearance (used from anywhere within 0.7 m, no clearance):

```xml
<parts>
  <part name="leg">
    <footprint><rect minX="-0.035" minY="-0.035" maxX="0.035" maxY="0.035"/></footprint>
    <height bottom="0" top="0.43"/>
    <top color="#9A6A3F"/>
    <sides color="#9A6A3F"/>
  </part>
  <part name="seat">
    <footprint><rect minX="-0.25" minY="-0.25" maxX="0.25" maxY="0.25"/></footprint>
    <height bottom="0.43" top="0.5"/>
    <top drawing="seat-top.svg"/>
    <sides color="#B38654"/>
  </part>
</parts>
<placements>
  <place part="leg" x="-0.19" y="-0.19"/>
  <place part="leg" x="0.19" y="-0.19"/>
  <place part="leg" x="0.19" y="0.19"/>
  <place part="leg" x="-0.19" y="0.19"/>
  <place part="seat"/>
</placements>
```

A smelter used only from in front of its mouth, with its use area and its clearance drawn:

```xml
<useAreas>
  <drawing file="smelter-use.svg" minX="-1.0" minY="0.6" maxX="1.0" maxY="1.6"/>
</useAreas>
<clearance marginMeters="0.2">
  <drawing file="smelter-clear.svg" minX="-1.2" minY="-1.2" maxX="1.2" maxY="1.8"/>
</clearance>
```

### 4.5 An optional script

`<partsScript>parts.lua</partsScript>` names a Lua script in the item's folder that runs once at load, after the XML is read and before validation. It may add parts, placements, and area shapes (`asset:addPart{...}`, `asset:place{...}`, `asset:addUseArea{...}`, `asset:addClearance{...}`, with the XML's fields as table keys) and change a part's size or heights, for an item whose layout is easier computed than written out (a shelf of many boards). It takes no parameters and never draws; drawings are files. The XML alone is a complete item. It is its own hook, not `<generator>`: the generator path builds meshes for procedural defs, and a parts script only edits the def.

## 5. Validation

At load, each failing rule is one error in the registry's validation report (`m_validationReport`) naming the def, the part, and the face, area, or file. The game stops at a validation error at startup, as for any def; the asset manager and `asset-cli validate` carry on and show them. Every load states which checks it runs (`AssetChecks`): the game loads with `Game`, every rule but 12; the asset manager (its load and Reload), `asset-cli`, and CI load with `Authoring`, which adds rule 12, whose view builds for each def are too costly for every game start.

1. `assetType` is `parts`, and none of `svgPath`, `worldHeight`, `variantCount`, `placement`, `collision`, or `generator` is present.
2. Part names are unique; every `<place>` names a part; every part is placed at least once; at least one placement.
3. A rect has `max > min` on both axes; a round has `radius > 0` and 3 to 32 sides. No footprint is thinner than `kOverlapToleranceMeters` (rule 9): a rect is at least 0.001 m on both axes and a round has an inradius of at least 0.0005 m, so shrunk by half the tolerance it still has area and rule 9 can see it.
4. `0 <= bottom <= top`. A flat part (`top == bottom`) has no `<sides>`, and one above the ground (`bottom > 0`) lies, at every placement, within the footprints of parts with height whose `top` is at or below its `bottom`: it rests on something.
5. Every face name is a face its footprint has (`front`, `back`, `left`, `right` on a rect only), named at most once in a part.
6. Every drawing exists, is inside the item's folder, and passes salal's art check (`renderer::svg::checkArt`: no filters, masks, clip paths, text, images, patterns, markers, `<use>`, style sheets, or dash arrays). `libs/assets` links `salal::svg_build` for it.
7. Proportions, within `aspectTolerance` (1%, relative): a top drawing's viewBox width over height equals its footprint's bounding box's; a side drawing's equals its face's length over `top - bottom`; an area drawing's equals its rectangle's. A drawing on faces of different proportions fails on the first that doesn't match. Every `data-lod` is a number of 0 or more.
8. A drawing's geometry stays within its viewBox, to `overflowMeters` (0.01 m on what it covers) beyond (a warning, not an error); a side's art is clipped to its face (section 6.3), so art past the edge is lost.
9. Parts order: any two placed parts whose footprints overlap in plan are separated in height (one's `bottom` at or above the other's `top`). Two footprints overlap in plan when, each shrunk inward by half of `kOverlapToleranceMeters` (0.001 m), they still share area, so parts placed to touch never overlap, and an edge reaching more than a millimetre into another footprint always does; a corner must reach a little further, since the inset moves it further than it moves an edge. The order of section 6.6 has no cycle at any turn. The order changes with the turn only where two disjoint parts start or stop sharing a vertical screen line (on a shared line, which of two disjoint convex footprints is further south cannot flip without their meeting), and that happens only at a turn where a vertex of one placed part and a vertex of another have the same screen x. Validation finds every such turn, solving for each pair of vertices of different placements, and checks the order once in each interval between neighbouring ones, at the interval's middle turn. A cycle is reported naming the parts in it and the interval's turns: "Workbench: parts order cycles between 31.2 and 38.7 degrees: board, box, slab".
10. The derived collider (section 11.1): each of its rings is a valid polygon by the existing rules (`collisionPolygonProblem`, through `AssetRegistry::admitCollisionShapes`).
11. Areas: every shape is valid (positive radius, `max > min`, a drawing with at least one filled shape), and every use area has room (section 4.2) at turn 0 on open ground beside nothing but the item itself: an area that could never fit one colonist is an error naming the area.
12. Size: the item's view at its finest level is under 49,152 vertices, three quarters of the 16-bit index space, at every multiple of 15 degrees and at one turn inside each interval between the turns where a face with a drawing starts or stops drawing it (its projected width reaching `faceDetailMinWidthMeters`, section 6.3) (`assets::rule12Turns`). Within such an interval the faces drawing art are fixed, so a view's count changes only by the vertices clipping adds where strip edges cut its triangles; the stops alone would miss a window where two art faces facing nearly opposite ways both draw, a few degrees between two stops. The checks cover every stop and every change of which faces draw art, and the quarter of headroom covers clipping for art whose triangles are small against a strip (a cut triangle gets fresh vertices, up to seven for one cut). Art made of long slivers lined up across a strip edge, whose cuts multiply as band edges slide with the turn, can still pass the limit at a turn between the checks; a game refuses such a view as it refuses any. The error names how many of the turns checked fail and how many of the 24 stops, and the most vertices at one of them, or how many pass the 65,535 a view holds and the first. Rule 12 runs where assets are authored: the asset manager shows it, `asset-cli validate` reports it, and an assets-tests case runs it over every parts def under `assets/`. A game does not build these views at load; a parts def's template, its turn-0 view at the reference level, is built when first asked for (a thumbnail, the build menu, a packaged crate), and refused and logged as below, filed with no mesh. A view built past 65,535 vertices at run time, on any path (the renderer's first frame, a later item's first want, its level builder, the placement ghost, the asset manager's previews), stops building as soon as it passes the limit and fails with one line in the log naming the def, the turn in degrees, the level by its density, and the limit, and what to do about it. The path holds the failure: the item view cache, which the renderer and the placement ghost share (section 10), keeps a refused view while it is wanted and releases it once it has gone unwanted a while, as any view, building and logging it again if it is wanted again, so a ghost dragged back through refused turns within that while logs none of them twice; the asset manager's preview holds its failure until its turn, level, or load changes. The item draws nothing at that turn and level while its other views draw; the asset manager's preview of it says so. A refused view changes only what is drawn: the item's footprints, collider, use areas, clearance, and placement are unchanged, it stays solid to colonists and can still be selected, and its selection outline, which comes from its footprints (section 15), draws as at any turn. So a mod that breaks rule 12, which its author sees in the asset manager, is reported by a game when the view is first built. A view tessellates each shape of a drawing into a mesh of its own, and rule 13 bounds a shape's vertices from what it can count before tessellating. salal still drops a shape it can't tessellate, or one whose outline crosses itself into more vertices than its mesh holds, with only a warning; a view that meets a shape with area whose fill came back empty, or a stroked shape whose stroke did, is refused with one line naming the shape and its drawing, as a view past the limit is, so no view draws with a shape missing. Rule 12 reports such a view at authoring.
13. Numbers and scale. Every length the def or its script writes (a footprint's corners, centre, and radius, `bottom` and `top`, a placement's `x` and `y`, every area shape's numbers, `marginMeters`) is finite and at most `kLargestPartsLengthMeters` (100 m) from zero, and `turnDegrees` is finite (any finite turn is taken modulo 360). A part with height is at least `kShortestPartMeters` (0.001 m, the collider's unit) tall. A script's value that is not a number, or is a finite number past a float's range, is a script error naming the key. A drawing's viewBox unit maps, on every use, to `kSmallestDrawingUnitMeters` (a micrometre) to `kLargestPartsLengthMeters` per axis, which also keeps the curve tolerance in viewBox units from going to nothing. Read as NanoSVG reads it (every transform, unit, and nesting applied), before any curve is flattened, every point lies no further than `kLargestPartsLengthMeters` past what the drawing covers, every stroke is at most that wide, its curves flatten into at most `kMostDrawingPoints` (65,535) points, a bound on the flattening work one drawing file can cause, and each of its shapes tessellates into at most `kMostShapeVertices` (65,535) vertices, the most one shape's mesh holds, counted from its flattened points, a centroid for a gradient fill of one subpath (which fans from it), and salal's bound on a stroke band, 4 vertices a segment and 3 a join. An outline that crosses itself adds a vertex at each crossing, which this does not count; rule 12 and the run-time build catch a shape that then tessellates to nothing. A drawing has no `<svg>` inside its root (NanoSVG takes one as a new viewport with its own viewBox and size, which the root's proportions and scale would not cover) and nests elements at most `kDeepestSvgNesting` (128) deep, NanoSVG's own attribute depth. A gradient, mapped, has a finite transform and gives no coordinate past `kLargestGradientCoordinate` (a million) anywhere within the drawing's reach. Each failure is an error naming the def, the value and its limit, and the drawing and what it maps onto (with how many more uses share the problem) or the part, placement, or area; what fails is left out of the item (a drawing from every face, top, or area that uses it; a part whose footprint or height fails; a placement; an area shape), so every number a view is built from is finite and bounded. The bound of 100 m is a chosen one: a placed item is furniture or a workstation, far smaller; lengths that size held in integer millimetres, as the geometry library holds them, leave the 64-bit products of its predicates wide headroom; coordinates reach about 300 m once a drawing is mapped, where a float resolves under a tenth of a millimetre; and it keeps the work a malformed def can cause small (a 100 m part turned diagonally is about 1,400 bands a turn, an `around` of 100 m a disc of about 500 sides).
14. Placed items. A definition the player places and the colony uses where it stands, a station (`<craftable/>`), storage (`<storage>`), or anything in the Furniture category (a crafted Furniture output comes out packaged and is installed where the player places it), is a parts def. Any other type is an error naming the def (the load reads `AssetDefinition::isPlacedItem`). Such a def is never placed: placement takes only a parts def (`PlacementSystem::isPartsDef`), so the build menu and a relocation refuse it, and the dev spawn refuses a placed item with no parts by name.

The no-baked-light rule is an art rule; it is not checked.

## 6. Building an item view

An **item view** is everything drawn for one def at one turn and one detail level: one mesh (triangles with per-vertex colours, in metres relative to the pivot, the turn already applied), cut by the item's strip layout at that turn (section 6.7) into one contiguous index range a depth strip; and its turn and level. `assets::buildItemMesh(def, turnQuanta, level, config)` in `libs/assets` builds one, with the view config (`assets::ViewConfig`, read from `view.xml`); it is a pure function of the def and the config, safe on any thread. The renderer's item view cache, which the placement ghost draws from too, and the registry's template are built with it, and validation rule 12, in the asset tools, counts vertices with it. The item's selection silhouette at a turn is not part of the view: it comes from the footprints alone (`assets::buildItemSilhouette`, section 15).

### 6.1 Load

At load the registry reads the def, runs the optional script, and loads each drawing once. Each drawing's text goes through the attribute pass the ground SVG reader uses (`readGroundSvg`'s pugixml walk, factored out so both readers share it): every element's effective `data-lod` (the largest on it and its ancestors, else 0) is resolved and carried through salal's `loadSVG` on the shape id. The shapes are then mapped from the viewBox onto what the drawing covers, in metres: `sx` = covered width over viewBox width, `sy` = covered height over viewBox height (equal to within the aspect tolerance). Vertices are scaled by `(sx, sy)`, stroke widths by `sqrt(sx * sy)`, and the gradient's `xform` is composed with the inverse scale, so after load every drawing is in metres. Curves are flattened at `curveToleranceMeters` (0.002 m), passed to `loadSVG` in the drawing's own units (divided by the scale). The shapes are cached in the def per drawing and the size it covers: a file named by two faces of different sizes is read once and mapped once for each. Each part's footprint polygon and each face's endpoints, normal, and length are computed in the part's frame.

### 6.2 Per placed part

For a view at turn `t`, each placement `p` (offset `o`, turn `tp`) of part `q` gives the part's footprint in the item frame, `R(tp) * point + o`, then turned by the item, `R(t) * that`. Call the turned footprint `F`, vertices `P[0..n)` in the winding of section 4.1, each face the edge `P[i] -> P[i+1]` with outward plan normal `n_i = (d.y, -d.x) / |d|`, `d = P[i+1] - P[i]`. The composed turn is `t + tp`.

### 6.3 Visible sides

Face `i` is drawn when `n_i.y > 1e-6`. Seen from outside the face, its left end is its edge's end vertex: `A = P[i+1]`, `B = P[i]`, `L = |B - A|`, `e = (B - A) / L`. For a visible face `A.x < B.x`, but the ends are named from the winding, never from comparing x, which flips near edge-on. With `Atop = (A.x, A.y - top * heightRatio)`:

```
faceMatrix = matrix(e.x, e.y, 0, heightRatio, Atop.x, Atop.y)
```

A drawing point `(u, v)` in metres (u along the face from its left end, v down from the part's top) lands at `(A.x + u * e.x, A.y + u * e.y - top * heightRatio + v * heightRatio)`. At `v = top - bottom`, the drawing's bottom edge, that is `A` raised to `bottom`. The map is exact for every angle, so one flat drawing covers all of them. A face with no drawing is a rectangle of the part's side colour, `L` by `top - bottom`, through the same matrix.

A face whose projected width `|B.x - A.x|` is under `faceDetailMinWidthMeters` (0.04 m) is drawn as its plain rectangle, never its drawing: near edge-on the detail is a smear, and the face matrix's determinant (`e.x * heightRatio`) is near zero. A face with a drawing draws that rectangle in the drawing's average colour (at load, every one of its shapes whatever its detail level, painted in order, each over the ones before by its alpha, onto a 32 by 32 lattice of points over the drawing, a point on an edge two triangles share painted once, and the painted points' colours averaged by their coverage, so a background under a panel counts only where it shows), so it doesn't jump to another colour as it narrows; a face with no drawing draws its side colour.

Each shape of the face's drawing is appended with the face matrix applied before stroking and its colours multiplied by the face's shade (section 7):

```cpp
renderer::appendShapeMesh(shape, faceMesh, {
    .transform = faceMatrix,                                  // CSS/SVG transform: matrix(a, b, c, d, e, f)
    .vectorEffect = renderer::VectorEffect::NonScalingStroke, // SVG vector-effect
    .brightness = shade,                                      // CSS filter: brightness()
});
```

Then everything the face's drawing produced is clipped to the face's parallelogram (its four projected corners): each triangle is clipped against the four edges, a clipped piece is convex and is fanned back into triangles with its colours interpolated linearly. A stroke on a face narrower than the stroke, or art drawn past the viewBox, so never spills onto a neighbouring face or past the outline. With every face's content inside its own parallelogram, and a convex prism's visible faces never overlapping on screen, the visible faces of one part need no order among themselves.

### 6.4 Constant line width

salal builds a stroke as a band of half the stroke width either side of the path (`appendStrokeBand`), in whatever space the path's vertices are in. Skewing a finished band would thin a line by up to `heightRatio` across the face's height (a horizontal seam on a face drawn at 0.35 is 0.35 of its width tall). So with `NonScalingStroke` the face matrix is applied to the flattened centreline first and the band is built afterwards at the shape's stroke width, in metres, in the output space: SVG's `vector-effect: non-scaling-stroke`, the stroke drawn in the space outside the transform.

A fill is tessellated and coloured in the drawing's own space (a gradient evaluated at each source vertex, as `appendShapeMesh` does without a transform) and its vertices are then mapped by the transform: an affine map commutes with triangulation and keeps colours linear across each triangle, so no inverse transform is ever taken. Joins stay bevelled, as salal builds them.

### 6.5 Top and outline

The top drawing is already in metres over the footprint's bounding box (section 6.1). Its matrix is the offset to the bounding box's minimum corner in the part's frame, then the placement's turn and offset, then the item's turn, then a lift of `-top * heightRatio` in y: a rotation and translation, so widths are kept with or without the vector effect, and it is passed the same way. What it draws is clipped to the lifted footprint polygon, as a side's art is clipped to its face (section 6.3), so art past the viewBox, or a round part's bounding box beyond its facets, never leaves the top. A plain top is the footprint polygon filled with `<top color>`. Tops are not shaded.

The part's outline is drawn after its top: a closed stroke round the convex hull of the footprint projected at `bottom` and at `top`, `widthMeters` (0.03 m) in `partOutline color`, and a closed stroke round the top polygon, `topWidthMeters` (0.025 m) at `topOpacity` (0.8). Both are built in screen space, never skewed. A part with `outline="none"` (section 4.1) has neither stroke; its footprint, collider, and selection silhouette are as for any part.

### 6.6 Order inside an item

Each placed part appends, in order, its visible sides, its top, and its outline. Parts are ordered pairwise, by the projection (section 2):

- Two parts whose footprints are disjoint in plan and share a vertical screen line: the one further south on that line draws later, whatever their heights. For disjoint convex footprints this is the same on every shared line, and the relation has no cycle (convex sets in the plane are never mutually blocking along one direction).
- Two parts whose footprints overlap in plan (more than a millimetre deep, as rule 9 of section 5 defines it): the higher (the one whose `bottom` is at or above the other's `top`, as validation requires) draws later.
- Two parts sharing no vertical line: either order.

The order is a topological sort of those pairs, ties broken by placement order, so it is deterministic. A low shelf behind two front posts draws before them, though it starts higher; a long thin part at 45 degrees and a small tall box beside it are ordered by which is south where they share a vertical, not by their centroids.

### 6.7 Depth strips

The finished triangles are cut into **depth strips** for the sort (section 8). Where the cuts fall is the item's **strip layout**, which depends on the def and the turn alone, never on the detail level: `assets::stripLayout(def, turnQuanta, config)`, a pure function of the footprints, the collider, and the config, cheap enough for the main thread (the collider's rings, unioned at load, turned, and their vertex x values; no tessellation).

The layout is drawn from the item's collider at that turn (section 11.1: the union of the footprints of its parts with height, which may be concave and may be several rings). Its bands are vertical bands of the screen. Their boundaries are every vertex x of every collider ring, so no collider vertex lies inside a band, and every x where the gap between two neighbouring intervals (below) reaches the outline's whole width across it; each span between neighbouring boundaries is split evenly into the fewest bands no wider than `depthStripWidthMeters` (0.25 m) across which no southern collider edge in the span rises by more than `depthStripRiseMeters` (0.1 m). The first and last band also take everything left and right of the collider (the outline's half width).

A band meets the collider in one or more y intervals: with no vertex inside the band, the collider's edges cross it from side to side without crossing each other, and each interval is the trapezoid between a northern edge and the next southern one. A plain rectangle gives one interval in every band; a band through the notch of a C-shaped counter open to the east gives two, the arm north of the notch and the arm south of it. Each interval is its own strip, except where two neighbouring intervals' facing edges are closer than the outline's whole width, measured across the gap: their vertical gap under `halfWidth * (1/|cos a1| + 1/|cos a2|)`, with `a1` and `a2` the angles of the north interval's southern edge and the south interval's northern edge to the screen's x axis (for parallel edges, a perpendicular distance under twice the half width). There the two are one strip with the south interval's anchor, its pieces drawn in parts order: their outlines could otherwise meet on the screen in the wrong order (a worktop's outline over the vise overhanging it, from the strip south of the overhang), and nothing can stand in a gap that narrow. A colonist beside the joined band, outside the gap, can still sort between the two intervals; the joined strip draws after him only in columns where the south interval's strip already would, and adds the north piece's drawing there, at most about the outline's half width of his edge column. The band is cut where the gap reaches that width, and beyond it they are separate strips. Each band between cuts is decided by the gap at its middle, which is on one side of the join gap all across it. The bound is conservative: the larger of the two reaches would do for outlines to meet visibly, and the sum is used. An edge so near vertical that its cosine is under 1e-6 reaches across any gap, so the band beside it is joined whole, which is right: such a band is far narrower than the outline. Every placed part's footprint meets a band in one convex piece, which lies in one interval, so each of the part's triangles in that band (its sides, top, and outline, clipped against the band's edges as in section 6.3, since screen x is plan x) goes to that interval's strip. No piece is widened in its own strip. A part's outline reaches half its width past its footprint's x ends, and what lies past an end is clipped into the neighbouring band (or bands, where they are narrower than that half width) by one rule: it goes to the strip of that band's interval nearest, in y, the middle of the footprint's y span at its end x (distance 0 when the interval holds that point), the northern of two equally near. Where that strip is the one the part's last piece is in (the neighbouring band is in the same run), the two are one contiguous piece; otherwise it is a separate piece of the same placement. Such a piece is outline only, within the outline's half width of a band edge in x; in y it is bounded only by the part's footprint, whichever interval it lands in (a C's spine, its east end running past both arms, puts its whole end outline in the north arm's strip at turn 0, the tie going north). So the outline is never cut where a footprint ends on or just inside a band edge, and it draws in the parts order with whatever covers its interval: a carcass's outline past its end lies under the worktop over it, never over it from a later strip. Against a colonist the piece sorts by the anchor of the strip it lands in, so at worst he covers, or is covered by, the outline's outer half beside that edge, never the part. The item's outermost edges need nothing, since the first and last band reach to infinity. A band with no collider in it (a gap between two bodies) holds no strip, so the outline reaching into it stays with the piece of the body on that side, widened into the gap alone; an outline that crossed a gap narrower than the half width is cut at the gap's far edge like any other, never widened back. Nothing else is drawn in a gap but the outlines reaching in from either side (flat parts are in the flat strip, drawn first), so nothing drawn earlier lies under them wrongly; where the gap is narrower than the outline's whole width the two bodies' strips overlap there by design, by the gap or by what the two outlines share of it, whichever is less. Each strip records:

- `anchorLocalY`: the largest plan y of its interval's southern edge within the band. The edge is straight across the band, so this is its y at one end.
- its screen box relative to the pivot: its bands' x range (the first and last band's outer edge out by the outline's half width, and into a gap with no collider as above), and the y range of each part with a piece in it, taken over the whole footprint of that part within the piece's x range widened by the outline's half width each side (for a piece past a footprint's end, the footprint where it ends), its north edge raised by the part's `top * heightRatio`, padded by the outline's half width (across a steep edge the outline reaches further than its half width in y, but never past the footprint so widened). A part's sides and top lie within its footprint raised to its top, and its outline within half its width of that (a side's art is clipped to its face, section 6.3), so the box holds the strip's triangles at every level.

Neighbouring strips are then merged left to right: a strip joins the run of the strip beside it in the band to its left when each is the only strip of its band that the other's interval touches, the southern edge of each rises by no more than `depthStripMergeMeters` across its band, and the run's least and greatest anchors with its own are no more than `depthStripMergeMeters` (0.02 m) apart, so the anchors in a merged strip spread by at most 0.02 m however long the run. A merged strip takes the largest anchor of its run. Merging so happens only where the southern edge is near flat (a rise of no more than 0.02 m in a 0.25 m band, 4.6 degrees or less), never across a peak of it, where two bands' anchors can be equal while their edges are steep.

Flat parts on the ground (`bottom` 0) are never cut into these strips. In an item with a body, every such part's triangles go into one **flat strip**, with the lowest anchor any upright can have, so a mat under a bench draws before every upright and never over the feet of a colonist standing on it behind the bench; a flat-only item is that one strip. A raised flat part (a cloth on a tabletop) lies within the collider (validation rule 4) and is cut like any part with height.

Strips are stored in ascending `anchorLocalY`, ties broken left to right, the flat strip first, and each level's view puts each strip's triangles in one index range, contiguous in that order. Strips in different bands never overlap on the screen, so their order is free. Two strips in one band may overlap (a tall south arm's drawing rises over a notch onto the north arm), and the northern one has the smaller anchor and comes first, which is the parts order of section 6.6 for disjoint footprints sharing a vertical line, and for parts stacked over a gap too: a part resting on another stands no lower on the screen than the part under it, so across a gap their fills never meet, and only outlines within their reach of a closing gap could, which is why the intervals join there. So the stored order draws the same picture as the whole mesh, and it is the order the planner needs (section 9.2). Triangle order is kept within a strip.

A plain 3 m by 1 m bench square to the screen is one strip. A stool is one strip square and eight at 45 degrees (two spans of 0.354 m at a slope of 1, each in four bands). A 3 m by 1 m bench at 45 degrees is 31 (spans of 0.707, 1.414, and 0.707 m, in 8, 15, and 8 bands). A 6 m counter at 4.5 degrees merges its 0.25 m bands in pairs, since each anchor differs from the next by 0.0197 m. A C-shaped counter square to the screen, open to the east, is three strips: the spine with both arms where they meet it, and north and south arms beside the notch.

### 6.8 Detail levels

A parts def's `<detailLevels>` lists the screen densities its views are built for, as for any def; with none it has one level. The view at level `l` keeps a drawing's shape when its effective `data-lod` is at or below the level's density (`levels[l]`), the rule `buildMeshes` applies to a Lua path's `setLod` and a ground SVG's `data-lod`. Plain faces, tops, and outlines are at every level. The renderer picks a view's level by the camera's density (`detailLevelFor`), as `settleLevel` does for templates; the silhouette, the cull reach, and the template read the reference level (24 px/m, `referenceDetailLevel`).

### 6.9 The template

`AssetRegistry::getTemplate` for a parts def returns its view at turn 0 and the reference level, its strips joined into one mesh. It carries no `MeshPart`s: a view's triangles are clipped and regrouped by strip, so the per-shape ranges `appendShapeMesh` tags don't survive, and a parts def is never animated, so nothing would read them. Every consumer of a template (the asset manager's thumbnails, the build menu, the item fitted inside a packaged crate) gets the item front-down with no change. Its size is checked by validation rule 12 where assets are authored, which includes turn 0.

The cull reach of a parts def covers every turn: when it files the def's template, the registry raises `maxReachMeters` with the def's largest `|p| + top * heightRatio` over every placed part's footprint vertex `p` and its `top`, plus the outline's half width. A turned item's top can reach further from its pivot than the turn-0 template does, so the template's reach alone would cull a turned item at the edge of the view.

## 7. Shading

With the light's azimuth `a` (degrees clockwise from the top of the screen) the plan vector toward the light is `toLight = (sin a, -cos a)`; at 315 degrees it is `(-0.7071, -0.7071)`, the upper left. A visible side face's shade is

```
shade = ambient + diffuse * max(0, (n . toLight + wrap) / (1 + wrap)) * cos(elevation)
```

with `ambient` 0.66, `diffuse` 0.6, `wrap` 0, and `elevation` 40 degrees from the config. Every colour on the face (fills, gradient stops, strokes) is multiplied in RGB by `shade`, clamped to 1, alpha untouched. Visible faces have `n.y > 0`, so `n . toLight` is at most about 0.707: a face looking left (just turned toward the viewer) is shaded 0.985, and a face looking straight down, down and left at 45 degrees, or anywhere down and right is shaded 0.66. At turn 325 degrees a workbench's left end is 0.740 and its front 0.66.

At wrap 0 the two visible sides of an item at turns 0, 90, 180, 270, or 35 degrees are both 0.66, and adjacent sides of one colour read as one surface; the part outline separates the part from its neighbours but draws no line between its own faces. `wrap` lets the light reach round onto faces that turn away from it, to tune that without code: at wrap 1, a face looking straight down is 0.66 + 0.6 * 0.146 * 0.766 = 0.727, and one looking down and right at 45 degrees stays 0.66. Tops and part outlines are not shaded.

The light is the one `<light>` element. Nothing in an asset depends on it. Shading is baked into a view's colours, so a change to it rebuilds the views in use (section 10). WOR-1135 (Shadows: one soft-edge system for placed-item shadows, wall shadows, and sight edges) reads the same element.

## 8. Sorting against colonists and other items

One `anchorY` an item is wrong for a long item at an angle. A bench 3 m long turned 45 degrees has a footprint whose lowest point is one end. A colonist standing just in front of the other, higher end has feet well north of that lowest point, so he sorts before the bench and its side face paints over him. Two items have the same fault: a stool set in front of the high end of a diagonal bench draws behind it.

By section 2, on any vertical screen line, of two things whose plan footprints are disjoint and convex, the one further south is nearer, and things whose x ranges don't meet don't overlap. So each item enters the stream as its depth strips, each strip an ordinary upright with its own `anchorY = position.y + anchorLocalY`. Each strip is one interval of the collider within one band (section 6.7), a convex trapezoid, so the rule applies to it as to any convex thing; or two neighbouring intervals joined across a gap narrower than the outline's whole width, which sorts as the south one does, since nothing can stand in that gap. A colonist beside the joined band can still sort between the two intervals, and is then overdrawn only in columns where the south strip already draws after him, the join adding the north piece's drawing there, at most about the outline's half width of his edge column. Its drawing and box reach past the trapezoid by a part's outline: across the trapezoid's own edges by at most the outline's half width (0.015 m), well under the anchor's own error bound below, and past a footprint's x end by the pieces section 6.7 clips into a neighbouring band. Those are outline only, within the outline's half width of a band edge in x, and in y bounded only by their part's footprint, since the nearest interval (the northern of two equally near) takes them whichever it is; they sort by that strip's anchor. What one can swap with a colonist, in front where it should be behind or the reverse, is at most that half width of his drawing's edge column.

The rule holds only between things whose footprints are disjoint, and nothing with a body stands under a part with height: the collider is the union of every such part's footprint (section 11.1), so a slab on legs keeps everything out from under the slab, and a vise overhanging the worktop keeps everything out from under the vise. `PlacedObstacleCollisionSystem` and the nav mesh keep colonists outside the collider (section 11), and placement refuses another item whose collider meets it (section 14). The collider may be concave, so a colonist may stand in the notch of an L- or C-shaped counter. There he is south of one interval and north of another in the same band, each its own strip with its own anchor, so he sorts between them: in front of the arm behind him, behind the arm in front of him. A use area may lie in a notch. A flat-only item has no collider and no body, so a table may stand on a rug; flat strips have the lowest anchor any upright can have, so they draw before every upright and are never between things that sort.

The anchor errs one way only. A strip's anchor is its interval's southern edge at the band's southern end, so across the band the edge lies at most `depthStripRiseMeters` (0.1 m) north of it, or 0.02 m more in a merged strip, where the edge is near flat. A strip may so sort after a thing truly in front of it, never before a thing behind it, but for the outline pieces past a footprint's end above. Routes and stand points (section 12) keep a colonist's disc at least his radius (0.3 m) outside the collider; `PlacedObstacleCollisionSystem` does not, since it pushes only his centre out, at clearance 0, so the nav boundary and the push never fight. A colonist so stands 0.3 m off wherever he walks or works, and his drawing is 0.6 m wide (the colonist art's viewBox, 60 by 100), as wide as his disc, so it covers only the columns his disc does. Where an edge meets the screen's x axis at angle `a`, the gap between his feet and the edge at the outer column of his drawing is `0.3 * (1 - sin a) / cos a`, and a strip draws over a column of him only where the rise across it exceeds that gap. At a rise of at most 0.1 m that never happens at 50 degrees or shallower (the gap is 0.124 m at 45 degrees), and at steeper edges the column overdrawn is at most `0.1 / tan a - 0.3 * (1 / sin a - 1)`, largest near 70 degrees at 0.017 m, under 3 pixels at the closest zoom (160 pixels a metre). The same holds for a colonist in a notch, against the interval north of him. A colonist shoved against an edge by other colonists, his centre held only on the collider by the push, has no gap, and a strip can overdraw his columns by up to the rise, 0.1 m (0.12 m in a merged strip), until he walks off.

The same error reaches two items. Two items placed flush against a sloped edge stand with no gap, and a strip of one sorts after the other wherever the other's anchor lies less than the rise north of the strip's own; when the other is less than 0.1 m deep in screen y (a narrow shelf seen end on) along that edge, its whole drawing can lie in that range, and the strip draws over part of it that is in front. Items placed with a gap of 0.1 m or more, or square to the screen, sort exactly.

`DynamicEntityRenderSystem` pushes one `PlacedEntity` a strip for a parts item, each with its strip's `anchorY`, the item's position and template id, `rotation` 0 (the turn is in the view), no def name, and beside `partTransforms` a `const ItemLayout* itemLayout` pointer to the registry's kept layout with the strip's index in it (`strip`): an `ItemStrip` alone names neither its def, its turn, nor its place, and the kept `ItemLayout` names the template and the turn; `assets::Upright` carries both through. It tells a parts item by its template's def, read with the template's mesh under the one lock that lookup always took (`AssetRegistry::templateRecord`), so the path takes no name lookup and no lock it didn't take before. The layout comes from `AssetRegistry::stripLayout(templateId, k)`, computed on the main thread the first time it is asked for and kept while an item stands at it (section 10), so every item has its strips, and is in the stream, from the first frame it is gathered, whether or not any of its views is built (section 10). The gather, merge, and stable sort are untouched. Walls stay in the ground sub-layer as [World depth sorting](./world-depth-sorting.md) has them; how walls with height sort is WOR-740's (Finish buildings: rotated-shape snapping, wall styling, enclosed state).

A packaged item keeps the crate layout: crate back, the item's template (turn 0) fitted inside, crate front, all at the crate's baseline anchor.

## 9. The draw path

### 9.1 Budget

The path must hold for a base of several hundred items in view, interleaved in the stream with flora and colonists, at every zoom. Per frame, item drawing does no per-vertex work on the CPU and uploads no vertices; vertices are uploaded once, when a view is built, and its CPU cost is one small record a strip in view.

Draw calls. This design does not change the colonist draw path: an animated entity closes every open run where it enters the stream (`flushRuns`, then its CPU batch), and `RunPlanner::close` raises `floorLayer`, so everything after it starts a new layer. C colonists in view so cut the stream into C + 1 segments by anchor. Within a segment the planner works as section 9.2 says, and a view draws once there with its strips merged into ranged draws (a strip a draw while two of its items' screen boxes meet, section 9.2), plus up to two for a tree that sorts between strips of an item it overlaps on screen. Across segments a view draws once in every segment its strips fall in. 200 items at 50 distinct (def, turn) pairs among 10 colonists come to at most the views times the segments, 50 x 11 = 550, plus about 10 colonist draws; items spread evenly over the segments are estimated at 176 to 226 item draws; and the absolute ceiling is one draw a strip in view (31 for a bench at 45 degrees). Flora pays the same on the existing path: each colonist splits every open flora run. The selection outline adds its own flushes (section 15).

The budget is the upright stream's draw count, which the flora path already runs at: about 600 draws a frame at zoom 0.5 on the river view, at no more than 5.1 microseconds a draw, from the 27.6 ms a frame that 5,410 runs cost there with everything else in that frame included ([World depth sorting](./world-depth-sorting.md), step 3). A strip draw is one `glDrawElementsInstanced` of one instance over a range of a resident buffer, no upload, so about 200 of them add about 1 ms at that rate, and the segment bound about 2.8 ms, beside flora's own.

Memory: a view costs, on the GPU, 24 bytes a vertex (position and colour, `InstancedMeshVertex`) and 2 bytes an index, about 30 bytes a vertex in all, and the same again retained on the CPU, the mesh a slot re-uploads when its instance buffer grows. Its instance buffer starts at `kInitialViewInstanceCapacity`, 16 instances (512 bytes), and doubles as a run outgrows it (`emitSorted`'s growth path), where a template's starts at 4,096 (128 KB). A view of 2,000 vertices is about 120 KB. Reference views stay resident while an installed or pending item has their (def, turn) (section 10), so 50 distinct pairs keep 50 reference views, about 6 MB at that size, and zoomed in up to 50 finer views beside them, which are released when out of use. The worst case is every installed item at a turn of its own: one reference view an item. While a view config change is followed, a view and its rebuild are both held until the rebuild takes its place, at most twice that for a few frames. The placement ghost's views take no room of their own: they are the cache's, on the CPU alone until an item wants one, and one no item wants goes as soon as the ghost stops drawing it.

### 9.2 GPU-resident views drawn by index range

Each built view (def, turn, level) is uploaded once with `Primitives::uploadInstancedMesh` into a mesh slot, as a template level is, at `kInitialViewInstanceCapacity`. A strip is drawn through the instanced path with one `InstanceData` (the item's position, rotation 0, scale 1, its tint) over the strip's index range:

```cpp
Renderer::Primitives::drawInstanced(handle, instances, count, camera, {.first = strip.firstIndex, .count = strip.indexCount});
```

salal's `drawInstanced` takes that index range, `Primitives::IndexRange{first, count}` (`glDrawElementsInstanced` at an offset), defaulted to every index.

In `emitSorted`, an upright with a strip pointer is handled before the `templateMesh == nullptr` check (a parts item is not drawn from a template mesh). Its (def, turn)'s level is settled at its first strip in the frame, as a template's is; the strip's screen box is its layout box plus the item's position; and it is placed in `RunPlanner` like any instanced entity, with the strip as its mesh. Every strip of a layout has its own planner mesh id, numbered after the template slots at the layout's first strip in the frame, and the planner's mesh bound counts the strips in the stream (`WorldDepthGather::stripUprightCount`), never the layouts kept, so it doesn't grow with play. So items, flora, and every other template share one layer timeline: an item strip that overlaps nothing goes in the first layer however late it sorts, and an item and a tree that overlap on screen draw in depth order.

Two rules keep the draw count at a view rather than a strip within a segment (section 9.1):

- When the first strip of a layout appears in a frame, the planner gives every strip of it consecutive orders in the layout's stored order, ascending anchor (section 6.7). The stream brings an item's strips in ascending anchor too, so each strip comes after, and has a higher order than, every strip of its item it shares grid cells with, and `RunPlanner::place` keeps it in their layer (it moves an entity to the next layer only when the latest place over its cells has a higher order). Orders given left to right would not: right of the collider's southernmost vertex the anchors fall, so each strip there would come after a neighbour of higher order and open a layer, about 10 draws for a lone bench at 315 degrees.
- At `close`, neighbouring draws in one layer that are consecutive strips of one layout at one level with the same instance list are drawn as one ranged draw covering them, since consecutive strips are contiguous index ranges. A ranged draw over several instances draws each item's strips together, so it reorders strips of different items against each other, and two items of one view placement allows can still overlap on screen (one's lifted top over a flush neighbour's face, staggered along a diagonal); so strips merge across several instances only when no two of the view's items in the frame have screen boxes that meet, and one instance's strips always merge, their stored order being its own depth order.

Colonists keep their path: an animated entity closes the open runs where it enters the stream (`flushRuns`, `InstancedEntityRenderer.cpp`) and draws through the CPU batch, as for flora. Each colonist so ends a segment (section 9.1), and depth order between him and every strip holds because everything before him has drawn.

A lone item that nothing overlaps on screen, with no colonist sorting between its strips, is one draw. Items of the same def at the same turn and level (a row of beds square to one wall) are one instanced draw together within a segment. A colonist whose anchor falls among a view's strips splits that view's draw in two, wherever he stands, as he splits every flora run.

### 9.3 Rejected

- The CPU triangle batch for items. salal's `BatchRenderer::addTriangles` pushes one batch instance a triangle and transforms every vertex on the CPU each frame. With a few thousand vertices an item, 200 items in view would transform 400,000 to 600,000 vertices every frame and upload tens of megabytes. It holds for one item (the ghost, section 14.4) and for colonists, and not for a base.
- One full 2x3 affine per instance over one mesh per def. The visible faces, their shading, and their order all change with the turn, so no single mesh drawn under one affine is right at two turns; it would need a mesh per turn anyway, which is what a view is.
- One draw per strip, unmerged. Correct, but a 3 m bench at 45 degrees is 31 draws, and a base of rotated furniture runs to thousands.
- Starting a view's instance buffer at the template's 4,096. 128 KB a view, 0.25 MB a distinct turn with its reference view, for items drawn a few times each.

The selection outline is drawn at the item's strips (section 15).

## 10. Where views are built and kept

A record's strips come from its strip layout (section 8), computed on the main thread from the def's footprints, so an item is in the stream from the frame it is first gathered whether or not any of its views is built.

The renderer's views are the game's one store of built item views, the **item view cache**: the placement ghost draws from it too (section 14.4). Views are built by `LevelBuilder`, generic over its key and its result, so the item renderer owns a second instance, keyed (template id, turn, level, registry generation, view config revision), whose build function is `assets::buildItemMesh` (the silhouette is selection's, section 15). At a (def, turn)'s first strip in the frame the renderer settles its level as `settleLevel` does a template's: it wants the level the camera's density picks and the reference level, and draws the nearest one that is ready. A finer level is built off the GL thread, collected, and uploaded within `kUploadVertexBudget`; a request not wanted again by `endFrame` is dropped. Template levels and item views share one upload queue and that one budget, oldest first, so a tree's finer level can wait a frame behind views queued before it, drawing its nearest ready level meanwhile. The reference level, if not already built, is built on the main thread at its first want (one item's parts, a few dozen shapes, as the ghost builds its view, section 14.4) and uploaded at once outside the budget, as a template's reference level is, so an item draws on the frame it first appears.

The cache key is `(templateId, k, level)`: the def's template id, the turn in quanta (section 3), and the level. Items at the same turn share one view. A finer level not drawn for `kEvictAfterFrames` is released, as template levels are, and a view never ready (requested, or failed) once nothing has wanted it for that long. A reference view is released only when it has also not been drawn for that long and no item stands at its (def, turn), so a base's reference views stay resident while it stands and scrolling back to it builds nothing on the main thread. A view no item in the stream has wanted, the placement ghost's alone, is built on the CPU and not uploaded: the ghost draws it on the CPU batch, and the first item in the stream that wants it uploads it then, with no build. It is released once neither the frame nor the one before wanted or drew it, unless an item stands at its (def, turn), so a drag through many turns keeps only the views it shows, and a ghost held still keeps the reference view it asks for while it draws its finer level; a refused one is kept the full while, as any view, and is the memory that the view is refused. Released slots are numbered again (`ItemViewIndex`).

Whether an item stands at a (def, turn) is the registry's kept strip layout. Every installed parts item asks for its layout every frame (`DynamicEntityRenderSystem`, culled or not), and the system first calls `AssetRegistry::releaseUnaskedLayouts`, which drops each layout, with its selection silhouette, that nothing asked for since the last call; a released layout's id is handed out again, so the renderer's per-layout records stay below the most layouts kept at once. An item turned, packaged, or removed so lets its old layout go at the second update after, and its reference view goes once it has also not been drawn for `kEvictAfterFrames`. A pending install keeps its layout the same way: `DynamicEntityRenderSystem` asks for the layout at its target's turn every frame from the frame the target is set, while the crate waits and while a colonist carries it, until the item is installed there or the target is cleared, so the reference view its ghost built stays resident throughout. Each stream record carries the registry generation its layout was asked for under (`PlacedEntity::layoutGeneration`), and the renderer reads a record's layout only while that is still the registry's generation (`ItemViewIndex::readable`), so a clear between the update and the render, which frees every layout, never leaves the walk reading one.

Nothing pops in:

- Load. Before the world is first shown, the renderer's first frame builds every view that frame draws (each item within the view and its cull margin, at its turn, its wanted level and the reference level), on a task pool while it waits, and uploads them (`InstancedEntityRenderer::prepareFirstViews`).
- An item coming into view. Its strips come from its layout and its reference view is resident or built that frame, so it draws the frame it is first gathered.
- A change of turn. A turn is set by placement, whose ghost asks the cache for its view, the reference level built on the main thread at its first want (section 14.4); a pending install keeps that view resident, so the item a colonist then installs there draws from it on its first frame, with no build.
- A change of view config, as below. A slot keeps drawing its old view until its replacement is uploaded, then swaps.
- An asset reload. Layouts and views are dropped (the renderer follows `AssetRegistry::generation`, which moves at every clear), and each reference view is rebuilt on the main thread at its first want, as at a first appearance.
- A level change on zoom, or a finer level released while its ground was out of view. The nearest ready level draws until the wanted one is ready (`nearestReadyLevel`), as for templates: the detail arrives a few frames late, and the item never goes missing.

A change of the view config while a game runs is made by `/api/dev/view-config`, which reads `view.xml` again (the copy the game loaded, staged beside the executable) through `assets::reloadViewConfig`. The keys a running game takes are the light, the side shading, the outline colours and `topOpacity`, `faceDetailMinWidthMeters`, and `heightRatio`. The outline widths and the depth strip keys decide where strips are cut, and `aspectTolerance`, `curveToleranceMeters`, and `overflowMeters` act as drawings load (section 6.1), so those change only at an asset load: a restart of the game, or the asset manager's Reload. A file that can't be read, holds a value outside section 18's ranges, holds an element or attribute `view.xml` doesn't have (a misspelt key), or changes a key taken only at an asset load is refused, each problem named with what to do, and the running config stays; a refused file runs none of its changes. A file the same as the running config changes nothing.

A change runs a new config, with a new revision (`GameViewConfig::revision`). Every config the game has run stays readable, so a build on another thread finishes on the config it started with, and its result, of a revision other than the running one, is dropped where it is collected. The registry follows at once, on the main thread (`AssetRegistry::followViewConfig`), after stopping the silhouette prewarm: each parts template, the turn-0 view at the reference level, is rebuilt and filed as a new mesh, or none where the build refuses it, and the mesh it replaces is held until the next asset load, so a template pointer handed out before stays readable, and each reload holds one more mesh for each parts template until then; the parts templates' share of `maxReachMeters` is worked out again from nothing, apart from every other template's, so a height ratio turned up and back down gives the cull margin back; and each kept strip layout is computed again in place, where `heightRatio` moves the strips' screen boxes and nothing else, so its strips, anchors, and pieces stay; the selection silhouettes kept with layouts and templates are dropped, and built again at their next ask. Colliders, footprints, use areas, and clearance read none of the keys a running game takes, so they stand as they are.

The renderer follows at its next frame. Every view in the cache is rebuilt by the view builder under the new revision while its slot draws its old view, each strip at the old view's own screen box; when a rebuild is uploaded, within `kUploadVertexBudget` and before the frame's walk, at the instance room the old view had grown to, it takes its slot's place; a view only the ghost has, never uploaded, takes its rebuild on the CPU as it comes back. An item draws one view a frame, so it is never half old and half new and never missing; different items swap on different frames. A rebuild the build refuses takes its slot's place as a refusal, logged once. A refused view of the old revision is forgotten, and built again under the new one at its next want. A parts template's reference level is uploaded again from the registry at once; its finer levels are built again, the reference drawing meanwhile. Template levels carry the config revision only for parts templates, so a change never discards a tree's level under way. The asset manager's Reload reads the config again with the definitions, every key included, and keeps the running config when the file is refused, its problems listed with the validation issues (section 16).

## 11. Collision, nav, and the obstacle source

### 11.1 The collider

A parts def's collider is its plan shape from above: the union of the placed footprints of every part with height, in the item's frame, by the `geometry` boolean union the construction code uses. The camera looks mostly down and sides are short, so what a colonist can't walk through is what has a top over it. A flat part (a rug, a crafting area's patch) has a top drawing and no collision, and a def with only flat parts has no collider: a crafting area does not block.

The union may be concave (an L- or C-shaped counter keeps its walkable notch) and may be several rings (two cabinets placed apart in one item). A hole, ground the union surrounds on every side, is filled: nothing can get into it, and nav takes simple rings only. Where two parts touch only at a corner, the union's boundary pinches, meeting itself at one point, and `collisionPolygonProblem` would refuse that ring (`isSimple`, and the 3 mm vertex spacing `kMinCollisionPolygonGapMm`) with an error about points the author never wrote. So the union is split at every pinch into separate rings, one each side of it, and each ring is checked on its own (validation rule 10). Each ring is stored as a `Polygon` `CollisionShape`, one simple closed ring with area, concave allowed, the form `collisionPolygonProblem` already admits and nav already carves (wall outlines are concave rings). The def holds the list (`partsColliders`); the executor's single `collisionFor` path is never asked for a parts def, which the executor never places. The union is authored geometry (footprints are written in the XML), so it is exact. A gap between two of an item's parts narrower than a colonist is left to nav's clearance, as a gap between two items is.

### 11.2 Placed items as obstacles

Nav carving and placed-obstacle collision read the placement executor's chunk index, which holds what the world places, and `PlacementSystem::spawnEntity` creates an ECS entity, so an installed item is not in that index. Obstacles that are ECS entities have their own source, and a target is never an item's pivot, which its collider covers; it is a stand point in a use area (section 12).

`ColliderEntityIndex` (`libs/sim/ecs`) is the one source of ECS obstacles for nav, collision, and sight: every entity with a position and an appearance whose def blocks at its age class, a parts def by its collider rings (section 11.1) and any other def by its collision shape (`nav::placedObstacleColliders`), movers and packaged things aside. Each is held as the placed entity the executor would hold for it (def, position, turn, scale, age class). It is derived from the ECS: each nav update reads the entities and diffs them against what it held, so it is never saved, a loaded world is indexed by its first update, and nothing that installs, moves, turns, or removes an entity tells it. It holds generic obstacles; nothing in it, in nav, or in vision names a kind of thing. A packaged item is not an obstacle, nor is a flat-only item (it has no collider), nor a pending install target, which is no entity's position.

`NavigationSystem` takes the index's additions and removals each update, beside the wall diffs from the construction world: an obstacle added over meshed ground or not goes into the mesh at once (an Add, as a wall built is), one ring a collider ring; one removed comes out (as a felled tree does). An obstacle is in nav, collision, and sight whole or not at all: its rings go in together and leave together, and should the mesh refuse one ring the rest are taken out with it.

Nav's lookups keyed by the executor's obstacle key (chunk, position bits, def) each have an entity-keyed counterpart:

- `obstacleInMesh` takes the key (entity id, ring index) beside the executor's.
- `placedObstacleInNavMesh` has an overload by entity id, true when every ring of the item is in the mesh; `PlacedObstacleCollisionSystem`'s gate (the call beside its `queryRect` walk) calls it for an item.
- `placedObstacleAt(meters)`, which finds the entity standing exactly at a point through the position key, finds an item there by its first ring before it falls back to the mesh's cover.

Items are found by position, so the reach collision looks out to (`nav::placedObstacleReachMeters`) also covers the largest parts collider reach the registry holds. `PlacedObstacleCollisionSystem` gathers its nearby obstacles from the index as well as the chunk index, and pushes against each ring.

Sight is blocked by height, never by naming a kind of thing. Every placed obstacle carries the height of its body's top, from its def: a parts item's is the highest `top` among its parts with height; a simple def's is its `worldHeight` (1.0 m when unwritten, the parser's default); a procedural def states none and counts as tall, so trees stay soft bodies. A body lower than `kEyeHeightMm` (1.6 m, a constant in `libs/sim/vision`, [Sight softening, 2.2](../sight-softening.md#22-kinds)) never enters vision's placed occluder index, so it casts no sight shadow and adds no forest depth: a colonist sees over a workbench, a bed, a table, a stool, or a BigRock (1.5 m). It is a constant, not a sight tunable, because it decides whether a ring is in the index at all, once, as the ring is added; a slider could not re-decide that. A body at or above it follows the size rule sight already has: opaque from `placedOpaqueLeastDiameterMm` (1.4 m) across, soft below, and opaque whatever its size when a ring is concave, since the soft shadow assumes the eye is outside the body's hull. An item's rings share one kind, decided from the item's diameter over all its rings' vertices and whether any ring is concave (`PlacedOccluderIndex::addBody`), so an item is never half opaque. A wardrobe 2 m tall and 1.2 m wide is a soft body, and a tall shelving unit 2 m wide, or a tall L-shaped one of any size, an opaque one. A ring enters the occluder index only in the collect callback of the patch that added it, beside `obstacleInMesh.at`, under the height test, and leaves in the callback of the patch that removed it, as `gatherRemovals`' callback does.

From there the existing paths apply: `nav::placedObstacleOutline` puts each ring in the world through `InstanceTransform(position, turn, 1)`, nav carves it, collision pushes against the same ring, and `isAreaBuildableNow` refuses ground under another item's collider, since a placed obstacle in the mesh refuses it.

### 11.3 The spatial query

`PlacedItemIndex` (`libs/sim/ecs`) is placement's index: the installed parts items and the pending install targets, each with its def, position, turn, collider rings, reserved region (section 4.2), and use areas in the world, bucketed by chunk, and a revision that moves on any change. It is derived, never saved: the installed items are the placed parts items `ColliderEntityIndex`'s one walk of the ECS reports beside its obstacles (`placedParts`, every entity with a position and an appearance whose def is a parts def, movers and packaged things aside, colliding or not), re-read when that list's revision (`partsRevision`) moves; the pending targets are the crates the ECS holds with a `Packaged.targetPosition`, at that spot and `targetRotation`, diffed in place each refresh. An item with no collider (flat-only, a crafting area) is in the index by its use areas, though it is no obstacle and so in no nav or sight index; the walk tells parts defs from others by the def, as it tells colliders, without naming a kind of item. `PlacedItemSystem` (`libs/sim/ecs/systems`) owns it and refreshes it each tick right after `NavigationSystem` and before the goal systems, so an item leaving its crate to be installed loses its pending target and is read as installed in the same refresh, never in neither. Each refresh also lists the boxes of the entries it added, moved, or removed (`changedBoxes`), which the use judgement of section 12 reads. Spawns and removals a tick defers to its end reach the index the tick after; a crafted crate's install target handed out in between is held in the index (`hold`) until that refresh sees the crate, so two crates finishing in one tick are never given overlapping spots. The world's input is read before the tick, so the ghost settles on the index as of the last one.

The snap engine (section 14.3), the placement check (section 14.2), the wall tool (section 13), the dev spawn, and a crate's set-down spot read `PlacedItemIndex::query(box)`, which returns the entries, installed and pending, whose box (every outline, the use areas among them, and the position) meets the box, each with its collider rings, reserved region, and use areas in the world and whether it is pending; the caller tests the rings it cares about. `PlacedItemIndex::installedAt(position)` is the installed item standing exactly at a point, the point a task aims at for it, which is how the decision loop finds the item a target names. Nav, collision, and sight never read it, so a pending target is never an obstacle.

## 12. Use areas and targeting

An item's use areas are turned and moved by `assets::placedArea`, the one turn of an area, which the overlays (14.4, 16) draw from too.

Whatever targets an item (the craft action and its successor in [Queries and chains](../queries-and-chains.md), hauling into and taking from storage, using furniture) asks for a stand point in its use areas instead of the item's position. Its standing region, every use area's with its afterwards inputs (section 4.2), is worked out by the use judgement below and kept on its `PlacedItemIndex` entry (`standing`), so asking for a stand point tests nothing again. `ecs::standPointIn(navigation, standing, from, label)` returns the point of the region nearest `from` (the colonist), by straight line, among its pieces on mesh faces carrying the component label `label` (each piece is one stretch of open ground, so it lies in one component, read at a point inside it with `NavigationSystem::componentAt`); a point on a piece's edge is taken `NavigationSystem::kStandMarginMeters` (2 cm) in, the margin nav keeps between a standing disc and what it stands beside, or left on the edge where the piece is narrower than that. A colonist sent there acts once his route ends at it, not on coming within reach of it (`Task::standsInUseArea`), so he works from inside the area, and the point is picked again at every route request, so a region that shrank since is read again. The decision loop finds the item a target names by `PlacedItemIndex::installedAt` (a task aims at the item's position) and asks for its stand point wherever it would ask nav for a spot beside a placed obstacle: `askRouteEnd`, for reach (behind `routeEndOf` and the per-decision cache the query evaluator shares), passes the colonist's own label (`hisLabel`, `componentAt` where he stands), and the route request passes the label where he stands, so the answer is connected to him by construction and none means no known way: a use area across water from him, nearer by straight line, never hides one he can reach. Labels are the mesh's components, which a wall does not split (it may have a door, and what a colonist believes of walls is his own), so a use area inside a closed room is picked by straight line like any on his component, and a route there that his beliefs refuse is his "no known way". The query evaluator's `routeEnd` does the same for a chain's target (`QueryWorld::placedItems`), and a chain's `go` step toward such an item ends on its stand point. Any other target (a tree, a rock, a wall) keeps `standPointsBeside`; every placed, player-built item is a parts item, so none of them is such a target. Two colonists using one item from the same side are given the same point. It is the same rule that snaps every work target to a reachable point beside its entity, with the use areas narrowing where that point may be: a box is worked from wherever is nearest, a smelter only from its mouth, and a counter's notch from inside it.

An item is **blocked** when no use area has room. The use judgement (`ecs::judgeUse`, `libs/sim/ecs/systems/UseRoom.h`) reads nav's ground near the use areas (`NavigationSystem::groundNear`: the meshed faces that meet the areas' box, flooded from the faces under them, split into those a mover may stand on and those he may not, with the edges where standable ground ends) and the obstacles of section 4.2, and runs the room test on each use area. `PlacedItemSystem` runs it for an item, installed or pending, not judged since it entered the index, or whose use areas' box, grown by a colonist's radius, meets a box something changed in that tick: an entry of the index added, moved, or removed (`changedBoxes`) or a mesh patch that landed (`NavigationSystem::takeLandedPatchBoxes`); and, for an item some of whose use area ground is unseen or unmeshed, any tick the seen record moves. An item nobody builds near is not tested at all. It clears the same way when room returns. An item whose room is only on unexplored ground (section 4.2) is not blocked but "Use area unexplored", which its info panel shows and a targeting option reports (a station's craft option reads "use area unexplored" and is not taken), without the marker or the toast. While an item is blocked:

- It shows a blocked marker in the world, a warning badge standing clear above its tallest part, its info panel carries the note "Blocked: nowhere to stand" with what to do about it (move what is in the way, or the item), and a toast says so once, when it becomes blocked ("Workbench blocked", "Nowhere to stand."); the toast comes from `PlacedItemSystem`'s blocked callback, called only on a change into blocked from a state judged before, so it repeats only after the item has cleared and been blocked anew, and the first judgement after a load or an asset reload, which knows nothing it could have changed from, tells nothing.
- `PlacedItemIndex` holds the state on the item's entry (`use`: usable, unexplored, or blocked), and nothing else decides it.
- `GoalTaskRegistry` gains a goal status, `NowhereToStand`, beside `Available`, `Blocked` (a craft waiting for its materials), and `NoSource`. Each goal system that owns goals for the item (`CraftingGoalSystem` for a station's craft, `StorageGoalSystem` for hauls into storage, and whatever owns a use of it) reads the flag for the goal's destination entity at each poll (`ecs::nowhereToStand`), and while it is set writes `NowhereToStand` on the root goal and every child under it, in place of the status it would otherwise write (`StorageGoalSystem`, which has no status of its own to write, writes `Available` otherwise); it takes precedence over the other three, so a poll never rewrites it to `Blocked` or `Available` while the flag holds. When the flag clears, the next poll writes what the goal's own state says again. The rule is the owning system's, stated on the goal: the queries-and-chains successors to these systems ([Queries and chains](../queries-and-chains.md)) keep the goal systems, so they write it the same way, and no behaviour is written for it.
- No option is offered for a goal that is, or whose root is, `NowhereToStand`: every option source, and every work entry the decision loop offers for a goal, skips it, as the fetch hauls skip a goal that is not `Available`. Chain options take a goal only while it is `Available`, so a work entry never offers one for such a goal; and the query evaluator does not take a goal destination whose goal says so (`QueryGoal::nowhereToStand`, which `queryGoalOf` sets for every query a chain option or the chain runner asks). A box with nowhere to stand is no source either: nobody is sent to it, for a pull into another box, for food, or as a chain query's candidate (the colony's box list marks it, `KnownBox::nowhereToStand`). What it holds is still the colony's stock, and `colony_stock` counts it: wood behind a table is still the colony's wood, and a chain gated on stock does not start gathering because a box is blocked. So nothing for the item is gathered, hauled, crafted, or used.
- The work orders stay where they are. A station's bills are its `WorkQueue`, and a colonist holds no queue of tasks, only his current one; the bills are not touched, so they go on when room returns. A command the player gives for the item (a new bill, a prioritise) is refused with the same toast, and the crafting dialog says so where the order is given: its Add to Queue is disabled, with "Blocked: nowhere to stand" by it.
- The task list shows the goal's row as "Blocked: nowhere to stand", with the row's blocked styling, in place of every other status ([Task registry](../../design/game-systems/colonists/task-registry.md#status-indicators)).
- A colonist whose current task serves such a goal (on his way to the item, or working at it), or whose chain has such a goal or targets such an item, drops it at once, whatever the priority gap to his next option. `shouldReEvaluate` answers yes for such a task, and the decision then switches as for any switch (its claims retired, its route dropped, `task-claims.md`), skipping the tier gate that keeps in-progress work against a lower-tier challenger, and a running chain no option names no longer holds against lower options. The one exception is the switch gate's: an action already running finishes first when it is non-interruptable (every craft and every deposit: a craft under way completes its one unit, and a deposit of its materials completes, but the next unit, or the craft after the deposit, never starts); an interruptable one stops at once, and its progress stays on the item as for any interruption ([Interruptable crafts](../interruptable-crafts.md)). A colonist who has arrived but whose action has not started yet drops the task.
- It clears when a later evaluation finds room: the flag drops, the toast does not repeat, the marker and the note go, and the goal systems' next poll restores each goal's status, so options are offered again and the bills go on.

An item that is not blocked but that a given colonist can't reach is that colonist's "no known way", as for any target. Discovery (a colonist uses only what he knows of) and reachability are otherwise unchanged.

## 13. Clearance

An item's clearance (section 4.2) is space other items' bodies and walls stay out of:

- Another item's collider, installed or pending, may not meet this item's reserved region, and this item's collider may not meet another's reserved region.
- Two clearances may overlap; a clearance excludes only bodies. Two benches facing each other share an aisle.
- A wall, built or blueprint, may not meet any item's reserved region or flat footprint, installed or pending. The wall is its outline as the offsetter makes it (`geometry::resolveWallBands` over each connected wall graph, the outline the wall is drawn and meshed from): its bands, each the centreline grown by half the wall's thickness each side and trimmed at its joints, and the junctions that fill the joints, so the outer corner square of an L joint and an acute joint's miter are wall; a graph the offsetter rejects is its raw bands. A band runs whole across its door and window openings, so no clearance sits in a doorway. The placement check tests the item's body and reserved region against every wall's outline (`construction::wallOutlines`). The wall tool tests each segment it draws against the reserved regions the spatial query returns (section 11.3), since `isLineBuildableNow`, which `DrawingSystem::placementRefusal` reads, tests only the centreline: the offsetter resolves the segment's wall graph with the segment and the chain's earlier segments added, and the segment's outline is its trimmed band and the junctions at its ends (`construction::drawnWallOutline`), the outline it will have once built, so a joint's miter at any angle is tested before the wall exists as after. The same pair of shapes is read in both directions, so a wall drawn after an item and an item placed after a wall are refused alike.
- Clearance is not a collider and is not in the mesh. Colonists walk through it.

Two shapes **meet** when they share ground deeper than `kFlushToleranceMm` (2 mm): a box flush against another, or an item backed onto a wall face, touches and does not meet. Each shape is taken in by half the tolerance (each edge moved inward, each corner where its moved edges cross, the miter held to four times the inset) and the two are tested exactly, in micrometres, so the answer is the same whichever was placed first. Along an edge the tolerance is the whole 2 mm, half from each shape. A corner of angle a pressed into an edge is taken in further, 1 mm / sin(a / 2) along its bisector, so it may reach 1 + 1 / sin(a / 2) mm into the edge before they meet: 2.41 mm for a right corner, at most 5 mm where the miter cap holds. A shape with a part too narrow to take in by half the tolerance is taken in by a quarter of it, and one too narrow for that is tested as it is, so it meets what touches it. The ground test (section 14.2) takes the footprint in by the whole tolerance, since the mesh it is tested against is not taken in. A ring that is degenerate in micrometres (under three distinct points, no area, or crossing itself) meets every shape whose box it meets. A hole in a reserved region is filled, as a hole in a collider is.
The flush slide (section 14.3) moves an item until its reserved region touches the face, so a side with no clearance sits flush and a side with clearance stops that far off.

## 14. Placement and the ghost

### 14.1 State

`PlacementMode` gains the ghost's turn and passes it to its place callback: `PlaceCallback(defName, worldPos, turn)`. `ecs::Packaged` gains `std::optional<float> targetRotation`, set with `targetPosition`; setting them enters the target into `PlacedItemIndex` as pending (section 11.3), the colonist installs the item at both, and `spawnEntity(defName, worldPos, turn)` writes `ecs::Rotation`. The last turn used for each def this game is kept by `PlacementSystem` and is the ghost's starting turn (0 the first time). Relocation starts from the entity's own turn. `/api/dev/spawn` takes `turn=<degrees>`, and the `what=stations` and `what=storage` views report `turnDegrees` and whether the item is blocked. `/api/dev/place?def=<asset>` starts placing a def as the build menu does, and the `what=placement` view reports the tool's state, the ghost's def, position, `turnDegrees`, and validity, and every placed parts item's position and `turnDegrees` (an item that is neither a station nor storage, such as `TestPartsBox`, is in no other view), and the reason a refused ghost shows. A crafted item comes out as a crate with no target, set down beside the station (`PlacementSystem::spawnCrate`) by the rule a colonist sets a crate down by (`PlacementSystem::crateSetDownSpot`): walkable ground off every unbuilt foundation, its drawn box clear of the piles and crates already down and of every placed item's body, clearance, flat footprint, and use areas, so a run of crafts sits side by side and none stands in a station's work spot. It stays a crate until the player places it. `/api/dev/package?def=&at=&target=&turn=` makes a crate waiting at `at` to be installed at the target. The dev verbs (`spawn` of a parts item or furniture, and `package`'s target) are held to the same rules but for the explored one (`PlacementRules::Dev`), since they put things on meshed ground no one has seen.

### 14.2 Validity

`PlacementSystem::refusalAt(defName, worldPos, turn, ignore)` returns the first reason the item can't go, or none; the ghost shows the reason (14.4). Other items, here, are installed and pending ones alike, read through the spatial query, the crate being moved aside. The body rules come first, so a ghost over an item or across a wall says so rather than naming the ground the item's collider or the wall's band also refuses in the mesh.

1. Overlaps an item. A flat footprint is held to the body rules, so nothing this item covers, its collider or a flat footprint, meets anything another item covers, installed or pending: no body over another's flat footprint, no flat footprint over another's body, and two flat items (two crafting areas) never stacked or half laid over each other. Shapes that only touch do not meet (section 13), as bodies flush together do not. A flat footprint may lie under another item's use area: colonists stand on it.
2. A wall is in the way. No wall, built or blueprint, meets this collider or a flat footprint of this item (section 13).
3. Ground. `isAreaBuildableNow` for every footprint the item covers, each ring of the collider and each flat part's footprint (`footprintAt(defName, worldPos, turn)`), taken in by `kFlushToleranceMm`, so an obstacle or a wall face that only touches its edge doesn't refuse it, outside an unbuilt site: clear, buildable ground.
4. Unexplored. Every footprint of rule 3, flat ones included, is covered by player visibility (`PlayerVisibilitySystem::covers`).
5. Clearance. No other item's collider meets this reserved region, this collider meets no other item's reserved region, and no wall, built or blueprint, meets this reserved region (section 13).
6. No room to use it. Some use area has room (section 4.2), with this item's collider counted as if placed. If none has and some use area ground is unexplored, the reason is "Use area unexplored" instead. Connection to a colonist is not required: an item may be placed ahead of the paths to it, and is shown unreachable by section 12.
7. Blocks another item. No other item that has room now is left with no use area that has room, by the same test with this collider counted as if placed. Refused, not warned: a use area isn't reserved, so placing over another item's only use area would block it silently, found only when its marker and toast come up later; at the ghost the player can still move it. An item already blocked is not counted.

### 14.3 Input and snapping

Keys and gestures, while `Placing`:

- Q and E turn to the previous or next stop, counter-clockwise and clockwise on the screen (E increases the turn). Stops are multiples of `angleIncrementDegrees` (15 degrees, `snapping.xml`) from turn 0, plus the four quarter turns of the alignment direction when one is in range. With Alt held, Q and E turn by 1 degree.
- Press, drag, release. Press fixes the position; once the pointer is more than `doubleClickDistancePx` (4 logical pixels, `snapping.xml`) from the press, the turn follows the pointer: the front points from the pivot toward the pointer, `t = atan2(-dx, dy)` for a pointer at `(dx, dy)` from the pivot. Release places. A release within that distance is a click.

Turn snapping, first that applies; Alt drops both:

1. Alignment. The nearest wall face or foundation edge, blueprint or built, within `itemAlignRangeMeters` (2.0 m, `snapping.xml`) of the item's pivot gives a direction. A raw turn within `SnappingConfig::effectiveGuideAngleWindowDegrees()` (7.5 degrees, half the angle step while `tieAngleWindowToStep` holds) of that direction or one of its quarter turns snaps to it. The edges are found as the snap engine finds them (`nearestFoundationEdge`, and the wall queries the wall tool's snap uses).
2. The angle step. Otherwise the turn rounds to the nearest stop.

The angle step applies here regardless of the player's Angle steps setting, which starts off: that setting is a helper for the freeform drawing tools, whose basic level has the rectangle tool's grid to square buildings; an item has no grid, and an unsnapped turn is the stray-angle mistake the grid exists to prevent. Under Alt the turn is the raw drag direction, rounded to the quantum.

Then the position, the flush slide, which stays under Alt, as the wall tools keep their snaps to existing corners, edges, and walls under Alt ([Building and construction](../../design/game-systems/world/building-construction.md)): each edge of the item's reserved region (collider unioned with clearance) parallel to a wall face, or to an edge of another item's reserved region from the spatial query, within `guideDirectionToleranceDegrees` (1 degree), facing it (the edge's outward normal against the face's), overlapping it along the face's run, and with its end furthest toward the face's inside within `edgeSnapRadiusMeters` (0.3 m) of the face, moves the item along the face's normal until that end lies on the face; the smallest such move wins. Taking the end furthest in, signed, rather than the nearer one keeps both ends of an edge a little off parallel on or outside the face, and pushes an edge already inside the face back out. With turns in quanta, a snapped edge is parallel to its face to within 0.005 degrees, so the far end sits off the face by under a millimetre over 3 m and never into it. A slide that would move the item from a spot where it can go (section 14.2) to one where it can't is not taken. No other position snap; the item otherwise sits at the pointer.

### 14.4 The ghost

`GhostRenderer` draws the ghost from the item view cache (section 10, `InstancedEntityRenderer::ghostView`), asking for the view at the ghost's turn as an item in the stream asks for its own: the reference level, built on the main thread at its first want (one item's parts, a few dozen shapes) and put in the cache, and the camera's level from the view builder once the ghost has stood at that turn for a frame, the camera's level drawn when it is built and the reference before. During a free drag one view is built a frame at most, the reference, since a turn passed through in a frame never asks for the camera's level. The ghost's views are drawn on the CPU and are not uploaded until an item in the stream wants them (section 10). A refused view is the cache's refusal, logged once, and the ghost draws only its overlays there. The ghost keeps no view of its own, so a pending install's ghost, the item a colonist installs at its target, and every other item at that (def, turn) draw from one view. One item is cheap on the CPU batch, so the ghost keeps it: the view's strips joined, through `worldview::drawItemView` (the one drawing the asset manager and the ui-sandbox's turntable use), at the ghost alpha, on top (key 1000).

Under the ghost, on the ground and before the item, it draws:

- each use area, filled in `useAreaColor` at `useAreaFillAlpha` with a solid edge, and labelled with its name on a dark plate;
- the clearance, hatched with diagonal lines `hatchSpacingMeters` apart in `clearanceColor` (thinned on the screen to none closer than `hatchMinGapPx`, every piece keeping at least one) and a dashed edge, so it reads as kept clear rather than as a place;
- the collider's rings in `colliderColor`, a solid line.

All three follow the ghost's turn. Where placement is refused, the ghost's colours are multiplied by `refusedTint` and its overlays drawn in it, and the reason (14.2) is drawn beside the ghost in a short label in `refusedTint`: "Overlaps an item", "A wall is in the way", "Not buildable ground", "Unexplored", "Too close", "No room to use it", "Use area unexplored", "Blocks another item". For "Blocks another item" the other item's use areas are drawn too, in `refusedTint`. Pending installs (`Packaged.targetPosition` set) draw their ghost and overlays at their target turn, under the ghost being placed: every pending install's overlays, then their bodies, then the placing ghost's overlays, its body, and its refusal label, on the same dark plate as an area's name. The overlays' colours, line widths, hatch spacing, the refused tint, and the refusal label's size and offset are keys under `<ItemOverlays>` in the construction rendering config (section 18).

The key guide panel ([Building and construction, Key guide](../../design/game-systems/world/building-construction.md#key-guide)) gets a row for placing: "Q / E: turn. Drag: turn to face the pointer. Alt: hold to turn freely. Esc / Right-click: leave."

## 15. Selection

An item's silhouette at a turn (`assets::ItemSilhouette`, built by `assets::buildItemSilhouette`) comes from its footprints alone, with no drawing read and nothing tessellated: each placement's footprint at the turn, lifted from the part's bottom to its top as the view lifts it, is one convex polygon (the projected prism); each is grown by the outline's half width (plus 2 mm: one for rounding the footprints to millimetres, one for the union's 1 mm simplification) by its Minkowski sum with an octagon (`geometry::dilateConvex`, the hull of each corner moved by each octagon corner, with no union), and all are unioned in one pass (`geometry::outlineOfUnionInOnePass`) into `rings`, in pivot millimetres, the turn already in them. That holds every triangle the view draws at any level, its outline strokes included. `hitRegion` is `rings` closed as any silhouette's is (L / 64 of the longer side of its box, [Entity selection silhouette, section 7](./entity-selection-silhouette.md#7-whole-clump-hit-area-po-decision)) and unioned with them again, so a click in a narrow gap between two parts selects the item and a click anywhere on the outline hits. Selection runs in the game scene and reads the registry, which cannot reach the renderer's views, so the registry keeps a (def, turn)'s silhouette beside its strip layout (`AssetRegistry::itemSilhouette`) and released with it (section 10), built on the asking thread the first time a click or the outline asks; it costs about a millisecond. A parts template's `AssetRegistry::getSilhouette` (what the item fitted inside a packaged crate is hit-tested and outlined by) is the same silhouette at turn 0. Selection for a parts item reads it at the entity's def and turn and translates by the position (no rotation: the view is turned already). The thick outline strokes `rings`; the hit-test tests `hitRegion`. A stool's legs and seat give one ring once closed. Click priority stays "Furniture and placed objects", which takes every placed parts item, storage or not (a table, a test box), and leaves stations their own.

A single outline injected at the silhouette's largest y would draw over a colonist standing in front of a diagonal bench's high end. So the selected item's outline is cut into pieces by strip, and `emitSorted` injects a piece before the first upright strictly nearer than its strip's anchor, as it injects the one outline of any other entity, joining pieces as below. The rings are cut at the layout's band edges; within a band holding more than one strip (a notch's two sides) each piece goes to the strip whose own triangles it bounds: the strip with the nearest region, equal distances going to the strip with the lesser anchor. A strip's region (`assets::stripRegions`) is each of its pieces' part footprints between the piece's x values, lifted from the part's bottom to its top as the view lifts it, as one convex polygon a piece; the silhouette's rings include the outline's stroke, so a cut lies about half a stroke outside every region and the nearest one is its own. It is all vector, from the layout; nothing is rasterised. A click on two placed items that overlap on the screen reads the same regions: each item draws at the click at the largest anchor among its strips whose region lies within the outline's half width of it (else its nearest strip's), and the larger of the two is in front and is picked. Every other candidate under the click has its depth too, the one the renderer sorts it by: a packaged entity its crate's anchor, anything else its own. The larger depth wins, then the nearer, then the lesser entity id, so a crate set down in front of a placed item is picked over it. A colonist standing in a notch so draws over the outline of the arm behind him and under the outline of the arm in front.

Each injection closes the open runs and the animated batch and then draws (`flushRuns`, `flushAnim`, `drawOutlinePieces`, `InstancedEntityRenderer.cpp`), splitting every open view and flora run, so pieces are injected as few times as order allows. Consecutive pieces, in anchor order, are joined into one injection at the largest anchor among them, unless an upright other than the item's own strips sorts between them and its screen box meets the outline. Nothing else between them overlaps the outline, so drawing those pieces later changes no pixel but the item's own, where the outline then lies over every strip, as a selection outline lies over any entity. A selected item with nothing sorting among its strips is one injection, one flush a frame; each upright that meets the outline and sorts among them adds one, up to one a strip (31 for a bench at 45 degrees). An animated colonist's box is not measured (his parts move), so one sorting among the pieces is taken to meet them; he closes every open run there anyway. `OutlineCursor` (`SelectionOutline.h`) decides where each piece draws.

## 16. Asset manager

The detail pane for a parts def shows:

- The item at a turn, set by 15 degree step buttons, a degrees entry, and Left and Right (1 degree with Alt) once the large view has focus, and a sheet of 24 small views every 15 degrees, so a face that reads wrong at some angle is seen at once; a click on a small view turns the large one to it. A level picker shows each detail level, the finest until another is picked, and the counts name the level shown.
- Over the large view and every small one, at the view's turn, the same overlays as the placement ghost (section 14.4), from the same geometry (`assets::itemOverlays`) and the same drawing (`worldview::drawItemOverlays`): use areas filled with a solid edge, the clearance hatched with a dashed edge, each placed part's footprint as a thin line, the derived collider as the cyan outline, and the depth strips with their anchors. The areas lie under the item and the outlines over it. Each named use area is labelled with its name. A toggle hides each kind, its swatch beside it, so the toggles are the legend.
- The parts list: each part's footprint, heights, and placements, and its tops and faces with the drawing each uses or "plain" and the colour, so an author sees which faces still need art; the use areas and clearance with each shape's source (XML or the drawing's file).
- The counts: unique parts, placements, drawings (tops, sides, areas), plain faces, the level shown, and vertices at that level with the front on (turn 0).
- Every use of a drawing (`PartsAsset::drawingChecks`): the file, the face, top, or area rectangle it maps onto, that size in metres, and rule 7's check, the viewBox's proportion against the covered one and how far apart they are, green within `aspectTolerance`, and red in four cases: outside it; a file that couldn't be read; an area drawing with no filled shape; and a drawing out of scale with what it covers (rule 13), shown with the value past its limit.
- Every validation issue of the def, under each part the loader ties it to (by the part, or by a drawing on it, a drawing shared by two parts under both), the rest under the item.

Thumbnails are the turn-0 template (section 6.9). Reload rebuilds views and overlays, since drawings and the def are files, and reads `view.xml` again with them, every key included; a file it refuses leaves the running config in place, its problems listed with the validation issues of no one asset, at the head of the asset list, each saying the running config is kept. The asset manager browses the game's assets or the ui-sandbox's demo items (`assets/sandbox/items`), one set at a time.

## 17. What a shadow system reads

A placed item's part footprints, placements, bottom and top heights, and turn are the data ground shadows are built from; they are on the def and the entity, nothing render-only. Ground shadows are designed in WOR-1135 (Shadows: one soft-edge system for placed-item shadows, wall shadows, and sight edges), which reads the same `<light>` element as side shading.

## 18. Config

| Key | File | Default | Meaning |
|---|---|---|---|
| `heightRatio` | `assets/config/rendering/view.xml` | 0.35 | Screen metres a metre of height rises; shared by everything with height. Above 0, at most 2 |
| `light azimuthDegrees`, `elevationDegrees` | same | 315, 40 | The one light: azimuth 0 to 360, elevation 0 to 90 |
| `sideShading ambient`, `diffuse`, `wrap` | same | 0.66, 0.6, 0 | Side shading (section 7): ambient and diffuse 0 to 2, wrap 0 to 1 |
| `partOutline color`, `widthMeters`, `topColor`, `topWidthMeters`, `topOpacity` | same | #33241A, 0.03, #33241A, 0.025, 0.8 | Part outlines: widths above 0, at most 0.5 m; opacity 0 to 1 |
| `drawings aspectTolerance`, `curveToleranceMeters`, `overflowMeters`, `faceDetailMinWidthMeters` | same | 0.01, 0.002, 0.01, 0.04 | Drawing proportions (relative), curve flattening, the overflow warning, the narrowest face that shows its drawing: aspect tolerance above 0, at most 0.5; curve tolerance above 0, at most 0.1 m; overflow and narrowest face 0 to 1 m |
| `depthStripWidthMeters`, `depthStripRiseMeters`, `depthStripMergeMeters` | same | 0.25, 0.1, 0.02 | Depth strips: the widest band, the most a band's southern collider edge rises across it, and the anchor spread a merged strip may have (section 6.7): width and rise above 0, at most 10 m; spread 0 to 1 m |
| `itemAlignRangeMeters` | `assets/config/construction/snapping.xml` | 2.0 | How far a wall or edge turns an item square to it |
| `angleIncrementDegrees`, `guideAngleWindowDegrees` (read through `effectiveGuideAngleWindowDegrees()`), `edgeSnapRadiusMeters`, `guideDirectionToleranceDegrees`, `doubleClickDistancePx` | same (existing) | 15 degrees, 7.5 degrees, 0.3 m, 1 degree, 4 logical pixels | Shared with the drawing tools; `doubleClickDistancePx` is a screen-space input threshold in logical pixels |
| `pathingClearanceMeters` | `assets/config/construction/constraints.xml` (existing) | 0.7 | The default use area's distance |
| `ItemOverlays useAreaColor`, `useAreaFillAlpha`, `clearanceColor`, `hatchAlpha`, `hatchSpacingMeters`, `hatchMinGapPx`, `footprintColor`, `footprintAlpha`, `colliderColor`, `stripColor`, `anchorColor`, `refusedTint`, `labelBacking` | `assets/config/construction/rendering.xml` (existing) | #3A87FF, 0.28, #DBD6C7, 0.6, 0.1 m, 4, #D98CF2, 0.85, #00E5FF, #F5E663, #F259BF, #FF4D4D, #0F1214 at 0.75 | The overlays' look (sections 14.4 and 16): colours, the hatch's spacing on the ground and its least gap on the screen, the refused tint, and the plate behind a use area's name and the refusal label |
| `ItemOverlays edgeWidth`, `hatchWidth`, `footprintWidth`, `colliderWidth`, `dashPx`, `gapPx`, `labelPx`, `refusalOffsetXPx`, `refusalOffsetYPx` | same | 1.5, 1, 1, 2, 6, 4, 12, 14, -22 | The overlays' line widths, the clearance edge's dash, the use area label's size, and the refusal label's offset from the pivot, in logical pixels times the interface size |
| `ItemOverlays refusalTextScale` | same | 0.8 | The refusal label's text scale, 1 being 16 logical pixels |

The turn quantum, 0.01 degrees, is part of the stored format, not tuning, and is a constant (`kTurnQuantumDegrees`). So are `kInitialViewInstanceCapacity` (16 instances, section 9.1), `kLargestColonistRadiusMeters` (0.3 m, section 4.2), which `ecs::AgentRadius` takes its default from, and `kEyeHeightMm` (1600 mm, `libs/sim/vision`, section 11.2), below which a placed body casts no sight shadow and adds no forest depth, and `kFlushToleranceMm` (2 mm, `libs/sim/construction`, section 13), how deep two shapes may share ground and still not meet.

## 19. salal and worldsim

**salal** owns the generic drawing capabilities:

- `renderer::appendShapeMesh(const LoadedSVGShape&, TessellatedMesh&, const ShapeMeshArgs&)` with `ShapeMeshArgs { AffineTransform2D transform; VectorEffect vectorEffect; float brightness; }`, names from CSS and SVG (`transform: matrix()`, `vector-effect`, `filter: brightness()`). The fill is tessellated and coloured in the shape's own space and its vertices are then mapped by `transform`. Strokes: with `VectorEffect::None` the band is built in the shape's space and then mapped (SVG's behaviour: the stroke's outline is transformed, so a skew thins it); with `NonScalingStroke` the centreline is mapped first and the band built at `strokeWidth` in the output space. `brightness` (finite, at least 0) multiplies the fill colour, the gradient as evaluated at each vertex, and the stroke colour in RGB. The two-argument call is this with the identity and 1.
- `AffineTransform2D` in foundation (six floats, `a b c d e f` in SVG order), since foundation has no 2D affine type.
- `drawInstanced` with a defaulted index range (`Primitives::IndexRange{first, count}`, every index by default).
- A `salal::svg_build` alias for `salal_svg_build`, so `checkArt` (`renderer::svg::checkArt`, declared in `vector/ArtBuild.h`, with `Problem` from `vector/SvgMarkup.h`) is linked by name.
- Tests: a horizontal stroke under `matrix(1, 0, 0, 0.35, 0, 0)` keeps its band width with `NonScalingStroke` and is 0.35 as tall with `None`; a gradient fill under a transform has, at each mapped vertex, the colour of its source vertex; an index range draws only its triangles.

**worldsim** owns everything specific to the game: the `parts` asset type, parser, validation, areas, and script hook (`libs/assets`); the derived collider rings; strip layouts, item views, detail levels, and their silhouettes (`assets::stripLayout`, `assets::buildItemMesh`, which the renderer and the ghost draw from, and `assets::buildItemSilhouette`, in `libs/assets`, which links the renderer for tessellation as assets already does); the view config; `ColliderEntityIndex` as the one source of ECS obstacles for nav, collision, and sight, `PlacedItemIndex` and its `PlacedItemSystem` with the pending targets, both derived from the ECS, the entity-keyed nav lookups, the height test for sight, `standPointIn`, the blocked flag, the `NowhereToStand` goal status and the goal systems' rule for it, the task drop in `AIDecisionSystem`, and the clearance and wall-band rules (`libs/sim`); the strip pointer through `PlacedEntity` and `Upright`, the item view cache and builder, the strip draws, the strips' planner orders and ranged merge, and the outline pieces in `InstancedEntityRenderer` and `RunPlanner` (`libs/world-view`); the blocked marker, panel note, and toast; `DynamicEntityRenderSystem`; the turn in `PlacementMode`, `PlacementSystem`, `GhostRenderer`, `Packaged`, and the install action; the turn and flush snaps; the overlays; selection; the asset manager.

## 20. Testing

Unit tests (`assets-tests`, `world-view-tests`, `sim-tests`), merged into the suites that cover the same paths:

- The face matrix maps a drawing's four corners onto a face's four projected corners at turns 0, 35, 90, 180, 271, and 325 degrees. The visible-face set of a rect is front only at 0; front and right at 35; right only at 90; back only at 180; front and left at 271 and 325.
- Narrow faces: the workbench carcass front at turn 271 (projected width 0.050 m) carries its drawing; at 270.5 (0.025 m) it is plain. A stroke wider than a face stays inside the face's parallelogram.
- A stroke on a skewed face keeps its width: the band's perpendicular thickness on screen equals the stroke width within 1%.
- Shading: the four rect faces at turns 0, 45, 325, against section 7 (325: left end 0.740, front 0.66), and a face looking straight down at wrap 1 is 0.727.
- Parts order: a shelf at bottom 0.15 m behind two posts at bottom 0 draws before the posts; a 1.2 m by 0.1 m board at 45 degrees and a 0.2 m box beside it, south of the board where they share verticals, draw board first; validation rejects two parts that overlap in plan and in height, and reports a slab, a raised board, and a box between them whose order cycles at some turns, naming the three parts and the turns.
- Depth strips: a plain 3 m by 1 m bench at 0 degrees is one strip; at 45 degrees it is 31 strips whose anchors fall along the front edge, stored in ascending anchor; a C-shaped counter open to the east is three strips, two of them in the bands through the notch; a 6 m counter at 4.5 degrees merges in pairs and no merged strip's anchors spread past 0.02 m, nor those of a shallow V's strips, where comparing each anchor with the run's first alone would spread them by twice that; a mat under a bench is in the flat strip, first; the layout at a turn is the same at every level. A table, a slab on a narrower base, a stool, and a bench at every degree, and two bodies side by side while the gap between them is open, have no two strips overlapping on screen but by what two outlines share of a gap; a slab on a narrower base every 3 degrees shows nothing of the base over the slab's top; an L, a C, a U open to the south, two bodies, and a stack with a box overhanging its slab every 3 degrees, each part its own hue, have no triangle of a part behind drawn over a triangle of a part in front where they overlap by more than a square millimetre, outlines read as every part they pass under, and on lines through the same items the strips across each line are its intervals less the gaps narrower than the outline's whole width across them; a V whose gap reaches that width 7 micrometres short of a collider vertex is still joined across the band before it. Every view the suite builds has finite vertices and no triangle that is three copies of one point.
- A drawing's average colour: a red panel over half a grey one averages to half each, and a half-transparent square painted over grey counts each lattice point once.
- Sorting: a colonist at a stand point 0.3 m off the 45-degree bench's front, at turns 0 to 90 in 5-degree steps, is overdrawn by no strip over more than 0.017 m of his drawing's width, and by none at all up to 50 degrees; a colonist in the notch of the C sorts after the north arm's strip and before the south arm's.
- Draws: with the planner, one item overlapping nothing is one draw at every turn, 315 degrees included; ten items of one def at one turn are one draw; a colonist whose anchor falls among a 45-degree bench's strips splits it into two item draws; a selected 45-degree bench with nothing sorting among its strips adds one outline flush, and one more for each upright whose box meets the outline and sorts among them.
- The view cache key rounds turns to the quantum and then wraps them (360.004 and 0.004 degrees share a view, and 359.996 degrees is quantum 0).
- One cache: the ghost's view at a turn, placed and installed there, is built once in all; a pending target keeps the reference view resident past the release window; a ghost's view at a turn nothing stands at goes once the ghost stops drawing it, and a refused one is remembered for the window.
- A view config change of shading and height ratio keeps every item drawing on every frame, from its old view until its replacement is uploaded and then from the new one, built under the new config; the kept layouts follow the height ratio with their strips and anchors unchanged. A malformed file, or one that changes a key a running game takes only at an asset load, is refused and the running config stays; an asset load's unreadable file leaves the running config too.
- The derived collider is the union of the footprints of the parts with height, turned with the entity: a slab on legs is the slab's rectangle, an L keeps its notch, a ring-shaped counter's hole is filled, two cabinets apart are two rings, and two boxes touching only at a corner are two rings that pass validation; it is the set of rings nav carves (extend `PlacedObstacle.ColliderCornerLandsOnTheDrawnCorner` to a parts def).
- `PlacedItemIndex`: an installed item is carved into meshed ground; packaged, it leaves the mesh and its new target enters as pending, which nav never carves; after a reload the same rings are in the mesh; `PlacedObstacleCollisionSystem` pushes a colonist out of it through the entity-keyed gate; `placedObstacleAt` at the item's position finds it.
- Sight: a workbench (1.0 m top), a bed, and a placed BigRock (`worldHeight` 1.5 m) enter no occluder index and add no forest depth; a 2 m tall body enters by the size rule; a 2 m tall L-shaped item 1.2 m across is opaque, and both rings of a two-ring item take one kind; a tree (procedural, no height) enters as before.
- Use areas: a box's default area gives the stand point nearest the colonist on every side; a smelter's front rectangle never yields a point behind it; with use areas on both sides of a river, a colonist gets the one on his side though the other is nearer by straight line; a use area in an L's notch has room; a use area 0.5 m across has no room and fails validation; an XML rectangle and a drawing of the same rectangle give the same polygons.
- Blocked: a box set down in a station's front (the unit tests' blocker; the in-game scenario uses a wall) makes it blocked, raises one toast, puts its craft goal and the goal's children `NowhereToStand` across later polls (never rewritten to `Blocked`), offers no option for them, leaves its bills on its `WorkQueue`, and ends the task of a colonist on his way, releasing his claims, even when his next option is of a lower tier; taking the box away clears it, the goals return to their own status, and the bills go on; a use area in unexplored ground reads "Use area unexplored" and is not blocked.
- Clearance and walls: two benches with front clearance facing each other 1.0 m apart are both placeable (clearances overlap); a box placed in a bench's clearance is refused with "Too close"; a wall whose centreline clears a bench's clearance but whose band meets it is refused, and so is the bench placed after the wall; a crate targeted over another crate's pending spot is refused with "Overlaps an item", and so is a ghost over an installed item; a box across a wall is refused with "A wall is in the way", and so is one in the outer corner square of an L joint; an L flush against a box, outside and in its notch, is placeable, and 3 mm into it refused; a ring degenerate in micrometres meets what its box meets; two crates crafted in one tick get targets clear of each other; a flush slide onto refused ground is not taken; a box placed over a stool's only use area is refused with "Blocks another item"; a bench with no back clearance slides flush onto a wall, one with 0.1 m stops 0.1 m off.
- Turn snapping: a raw 92 degrees beside nothing snaps to 90; beside a wall at 20 degrees, 108 snaps to 110; under Alt 92 stays 92 and the flush slide still puts a parallel edge on a wall; E from 0 beside that wall stops at 15, then 20, then 30, and Q from 0 at 345. The flush snap puts the bench's back edge on the wall face within 1 mm.
- Validation rejects a side drawing 2% off its face's proportions, a drawing outside the folder, an unplaced part, `worldHeight` on a parts def, a use area a colonist can't fit in, a raised flat part resting on nothing, and a view over the vertex limit; every parts def under `assets/` passes rule 12; rule 12 refuses two panels whose drawn fronts both show only between two stops; rule 13 refuses a drawing whose one stroked path would tessellate past a shape's mesh; and a def that breaks rule 12, loaded as the game loads, builds its other turns while its view past the index space fails, built and logged once however many frames follow, with no item drawn there, on the renderer's first frame, a later item's first want, its level builder, and the placement ghost. A table of malformed numbers each loads to its rule 13 error, never crashes or stalls the loader, and leaves only finite views: drawings out of scale (a viewBox unit of 1e37 m, of 1e-7 m, an area drawing's), drawings past the limit as NanoSVG reads them (five thousand segments to an infinite point, huge coordinates, a far viewBox origin, a transform scaling them up, a huge stroke, curves that flatten past the point budget), a nested `<svg>`, twenty thousand nested groups, a gradient too short and one with an infinite end, every length the XML writes past the limit (footprint, `top`, `bottom`, placement `x` and `y`, `around`, circle, area rect, area drawing rect, margin), a part 1e-30 m tall, and a script's infinite, NaN, out-of-range, and text values; a part whose height fails is left out with one error. A part as large as the limit takes a drawing that fills its top, written with a comma-separated viewBox.
- `InstanceTransform.BakedStaticsEmitIt` and the selection round trip stay green.

Happy-path scenario: `docs/testing/scenarios/25-rotatable-items.md`, with `TestPartsBox` spawned by `turn=`: the faces each of six turns shows, the item draw count, a colonist on both sides of a 45-degree box's high and low ends, a second box in front of and behind it, and a turned box across the screen's edges. Placement, selection, use areas, blocking, and sight add their steps to it, and so do a pending install drawing from its ghost's view and a view config reload. Scenario 01's crate steps cover installing a parts item. The player visibility scenario's opaque placed body is a spawned `TestTallBox`.

These tests cover what the code decides: geometry, order, snapping, and the rules. Whether a drawing reads well at every angle is the asset manager's 24-view sheet, checked by eye.

Performance: what can move is the upright stream's draw count, the planner's work, and view builds and uploads. A scoped capture (`node scripts/perf.mjs capture`, after a `machine-load` check reads `idle` or `mostly-idle`) at zooms 1 and 0.25 over a room of 30 items at free turns with colonists walking among them, against `main` with the same room as upright items, read through `node scripts/perf.mjs compare` and `uprightDrawCalls` from `what=uprights`. View builds are timed on the builder: a workbench view, and the load-time build for 500 placed items.

## 21. Prior art

| Source | What it does | Why it is not this |
|---|---|---|
| RimWorld ([modding: textures](https://rimworldwiki.com/wiki/Modding_Tutorials/Textures)) | Four facings as separate textures (`_north`, `_south`, `_east`, west mirrored), a raster tile size, a dark outline; the front sliver is drawn per object by eye, with no published tilt; an interaction cell per building | Quarter turns only, four drawings per object, raster |
| The Sims 1 ([object creation](https://cyndersanity.github.io/sims-legacy-mod-guide/object-creation.html)) | Each object pre-rendered at 4 rotations and 3 zooms, with depth sprites | Fixed angles, raster |
| Unity ([2D or 3D](https://docs.unity.com/en-us/engine/current/manual/get-started/first-time-user/2dor3d)); oblique camera by a custom projection matrix ([Game Developer](https://gamedeveloper.com/programming/adding-some-perspective-to-your-unity-2d-game-)) | The engines' answer to any angle with height: real 3D meshes under an orthographic or oblique camera | Needs modelled meshes and a 3D pipeline beside the vector one |
| Sprite stacking ([GameMaker guide](https://medium.com/@dev_dwarf/intermediate-guide-to-sprite-stacking-using-gamemaker-studio-2-26f1e9101371)) | Slices of an object drawn offset up the screen | Gaps at steep angles, poor fine detail, many layers an object |
| Rudimentary 3D on a 2D canvas ([Petzold](https://charlespetzold.com/blog/2024/09/Rudimentary-3D-on-the-2D-HTML-Canvas.html)) | Faces mapped by affine transforms on a 2D canvas, convex shapes only | The same face mapping, which is why parts are convex prisms |
| Oblique projection ([Wikipedia](https://en.wikipedia.org/wiki/Oblique_projection)) | One plane drawn undistorted, depth drawn along a fixed direction | The projection this uses, with the plan as the undistorted plane |

No shipped game was found that lays 2D side art onto a freely turning prism. The industry norms are 3D meshes or a fixed set of pre-rendered angles. The first needs a modelling pipeline the vector art doesn't have and draws a different style; the second gives a fixed set of turns and multiplies the drawings by the number of angles. A prism with affine-mapped faces keeps hand-drawn vector art, one drawing a face for every angle, and the existing tessellation and instanced draw paths.

## 22. Related documents

- [Rotatable placed items](../../design/game-systems/world/rotatable-placed-items.md): the design spec
- [World depth sorting](./world-depth-sorting.md): the stream the depth strips enter
- [Entity selection silhouette](./entity-selection-silhouette.md): silhouettes and hit regions
- [Collision shapes](../vector-graphics/collision-shapes.md): colliders, the pivot, the nav ring
- [Nav mesh at variable resolution](../nav-mesh-variable-resolution.md): limits, placed obstacles by entity, adds and removals
- [Ground textures, LOD](../ground-textures.md#lod): `data-lod` and its reader
- [Asset definitions](../asset-system/asset-definitions.md) and [Folder-based assets](../asset-system/folder-based-assets.md): the other asset types
- [Building and construction architecture](../building-construction-architecture.md): the snap engine and its config
- salal `docs/shader-hooks.md` and `docs/masks.md`: the engine's rendering contract
