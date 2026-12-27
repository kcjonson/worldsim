# Smooth edges on all game art: technical design

**Epic:** WOR-1382 (Smooth edges on all game art: trees, plants, items, and colonists drawn without stair-steps)
**Engine change it builds on:** draft kcjonson/cedar#1 (Edge coverage for instanced meshes) and its test scene, draft kcjonson/salal#104 (Sandbox: mesh edge scene). Neither is merged or tagged.
**Status:** stopped by Kevin on 2026-12-14 after the first test (11.1), and not built. Both methods were tried on game art: whole-screen multisampling read as blur and did nothing for buildings, and per-shape bands softened only the outlines of colonists and items, not worth the engine chain. What was built, what each looked like, and each decision are in the [development log entry](../../development-log/entries/2026-12-14-smooth-art-edges-stopped.md). The rest of this document is the design as it stood.

**Status before the test:** design. Nothing here is built. Read against `main` at `9c27bf3fc`, salal `v0.45.0` (`fdeab22`), cedar `v0.1.0` (`f366920`), and cedar's branch `feat/instanced-edge-coverage` at `2fc5462`, on 2026-12-13.

How every piece of game art gets an edge that is one screen pixel soft at any zoom: where art becomes triangles today, the three routes those triangles take to the screen, what the parked engine change does and what it asks of the code that builds a mesh, the two methods that could deliver the look and the test that picks one, the rules for the geometry, what the sim reads from a mesh and must keep reading unchanged, the cost, the releases and who approves them, and the order to build it in. Section 18 says where each number comes from and what was not read.

## 1. What the player sees

### 1.1 Today

Walls, floors, doors, and windows have smooth edges at any angle (WOR-1314, Wall edges are smooth at any angle). Everything else in the world does not: a colonist, a dropped log, a workbench, a bush, every leaf of an oak. Their edges are stepped in whole pixels, most visible on a slanted edge against the ground, and at the closest zoom the steps are plain squares.

### 1.2 After

Every edge of a drawn shape is one screen pixel soft, at every zoom the art is built for. Colours, shapes, sizes, and positions do not change. Shapes thinner than about a pixel (grass blades and thin stems at normal zoom, small dots) look as they do today; that is accepted.

### 1.3 Why no art file changes

An SVG file or a Lua generator describes outlines: closed paths and their colours. It says nothing about pixels. The stair-steps come from a later step, the one that fills each outline with triangles and hands them to the GPU, which colours a pixel wholly or leaves it alone. The fix lives in that step and in the renderer. The same outlines produce the same triangles as today plus a thin band of triangles along each outline, and the renderer fades across that band. No SVG and no Lua file is edited, and none is edited to make this work better.

A definition's XML is a different thing from its art. One open decision (section 15, the first) would add a `<detailLevels>` line to some XML files. That is a build instruction, and it is the only edit under `assets/` this design can lead to.

### 1.4 Decided

- Order: placed items, colonists, and dropped items first. All flora (trees, pine, palm, bushes, rocks that share the flora route, grass) last, grass at the very end.
- Speed: a change that costs in the forest goes ahead only if the landing forest still reaches the frame rate it reaches today, at the default zoom and zoomed all the way out, on an idle machine (section 12).
- Thin art staying as it is at normal zoom is acceptable.
- Art files (SVG, Lua) do not change.
- A cedar tag, a salal tag, and a move of worldsim's pin each need Kevin's word at the time. This document assumes none of them.

## 2. What exists

### 2.1 Where paths become triangles

There is no single step. Four builders turn outlines into triangles, and two of them call cedar code to do it.

| Builder | Art | Code |
|---|---|---|
| SVG | Every `simple` def: colonists, dropped items, bushes, rocks, reed | `cedar::loadSVG` then `cedar::appendShapeMesh` per shape, `libs/assets/assets/AssetRegistry.cpp:1782-1800`. A `cedar::LoadedSVGShape` holds flattened polygon paths, a fill colour, and a stroke. cedar builds the fill triangles and the stroke bands, and records one `MeshPart` vertex range per shape |
| Lua | Every procedural def: oak, maple, pine, palm, grass, ground tiles | `TessellatedPaths::tessellate`, `libs/assets/assets/TessellatedPaths.cpp:43-83`: one `cedar::Tessellator::Tessellate` per path, one flat colour per path. `packMeshes` (`:14-39`) packs the result. Called from `buildTemplate` (`AssetRegistry.cpp:1806-1832`) and from `buildPaths` and `buildMeshes` (`:2799-2850`) |
| Parts items | Every `parts` def: Workbench, Shelf, StorageBox, StrawBed, Chair, SleepingSpot, CraftingArea | `buildItemMesh` in `libs/assets/assets/ItemView.cpp`: box faces as convex fills that meet edge to edge, SVG side art through `appendShapeMesh` and then clipped to its face (`:292-326`), and two hard outline strokes by `appendClosedStroke` (`:404-408`) |
| Walls, floors, openings | Construction | `WallView.cpp`, `FloorView.cpp`, `Floorboards.cpp`, `OpeningDrawing.cpp` in `libs/world-view/world/rendering/`, on the feathered builders of `libs/assets/assets/StrokeBands.{h,cpp}` |

Walls already carry soft edges of their own: a ramp of alpha one pixel wide at the view's density, baked into the mesh ([Walls with height](./walls-with-height.md) section 7.9). `StrokeBands` keeps each vertex's coverage apart from its colour's alpha and multiplies the two only as the vertex is written.

### 2.2 The three routes to the screen

| Route | Call | What it draws | Vertex |
|---|---|---|---|
| Instanced | `cedar::Primitives::drawInstanced` on a mesh uploaded once by `uploadInstancedMesh` (`InstancedEntityRenderer.cpp:300`, `:755`, `:808`) | Tall flora, dropped items, a colonist standing still, placed items, walls, floors, grass | `cedar::InstancedMeshVertex`, 24 bytes |
| Baked | `cedar::Primitives::beginBakedPass`, then the game's own vertex arrays and `glDrawElements` (`BakedChunkRenderer.cpp:206-254`) | Short flora and rocks, copied per entity into buffers per sub-chunk (`placement/BakedEntityMesh.cpp:51-105`) | `assets::BakedVertex`, 24 bytes, attributes 0 and 2 only (`placement/BakedEntityMesh.h:36-40`, `BakedChunkRenderer.cpp:105-112`) |
| Batched | `cedar::Primitives::drawTriangles`, vertices sent every frame | A colonist in motion (`InstancedEntityRenderer.cpp:564-602`, `:824`), the placement ghost and item overlays (`ItemViewDrawing.cpp:93`, `:115`), asset thumbnails and previews (`AssetRenderer.cpp:52`, and `AssetThumbnail.cpp:151` and `PartsPreview.cpp:169` in `apps/asset-manager/`), the figure in the Equipped tab and on the Outfits screen (`ClothingFigure.cpp`) and openings and drawing-tool previews (`DrawingSystem.cpp`), both under `apps/world-sim/scenes/game/`, the ground tile bake (`GroundTileBaker.cpp:201`) | Positions and colours as arrays, `TrianglesArgs` |

Paths in this table with no folder are under `libs/world-view/world/rendering/` or `libs/assets/assets/`.

A frame draws ground tiles, floors, baked short flora, grass, then the Y-sorted stream of uprights, then the visibility cover, overlays, the ghost, and the UI (`apps/world-sim/scenes/game/GameScene.cpp:1208-1298`, `EntityRenderer.cpp`). Blending is premultiplied alpha everywhere, the depth test is off, and order alone decides what covers what ([World depth sorting](./world-depth-sorting.md)). The world is drawn straight into the window's framebuffer. Nothing is multisampled: salal creates the window with no sample count and cedar's `RenderTarget` takes none.

A colonist changes route as it moves: the instanced route at rest, the batched route above 0.05 m/s (`DynamicEntityRenderSystem.cpp:136-176`). One def can also reach the screen by more than one route (a stone lying in the world is short flora on the baked route, a stone a colonist dropped is an entity on the instanced route; inferred from the routing rule, not traced def by def).

### 2.3 Art kinds

| Art | Builder | Meshes | Route | Covered by cedar's branch as it stands |
|---|---|---|---|---|
| Colonist at rest | SVG, one mesh part per shape | One, every zoom | Instanced | Yes, once the mesh has bands |
| Colonist in motion | Same mesh, parts posed on the CPU each frame | None kept | Batched | No |
| Dropped items, piles, crates | SVG | One, every zoom | Instanced | Yes |
| Placed items | Parts items | One view per template, turn, and detail level (8, 24, 48, 60 where the def lists them) | Instanced | Only when `ItemView` builds bands itself |
| Placement ghost, item overlays, previews, thumbnails | The mesh of what they show | None kept | Batched | No |
| Walls, floors, openings | Their own | Per detail level | Instanced, and batched for a ghost or a blueprint opening | Soft already, by baked alpha |
| Oak, maple | Lua | One per template per level: 2, 4, 8, 24, 40, 80 px a metre (`OakTree.xml:48`, `MapleTree.xml:42`) | Instanced | Yes |
| Pine, palm | Lua | One, every zoom | Instanced | Yes |
| Tall SVG flora and rocks (mature height 1 m and over: reed, big rock; `placement/FloraRouting.h:12-18`) | SVG | One, every zoom | Instanced | Yes |
| Short flora and rocks (under 1 m: every bush, lichen, small stone) | SVG | One, copied into chunk buffers; fades out between 3 and 6 px tall | Baked | No |
| Grass | Lua through `buildMesh` | 10 variants, up to 100,000 instances each, drawn only at 12 px a metre and closer (`GroundcoverRenderer.cpp:37-42`) | Instanced, with the groundcover vertex hook | Yes, but its art defeats it (section 8) |
| Ground tiles | Lua, baked to textures | Textures | Textured | Out of scope |

### 2.4 Zoom and detail levels

The camera's zoom steps are 0.25 to 20 (`kZoomLevels`, `libs/world/world/camera/WorldCamera.h:17-19`) at 8 px a metre (`GameScene.cpp:146`), so the screen density runs from 2 to 160 px a metre. The default zoom is 3, which is 24 px a metre, the same number as `assets::kReferencePixelsPerMeter` (`DetailLevels.h:54`; `GameScene.cpp:150` asserts it).

A def with `<detailLevels>` has one mesh per level, built for that density and drawn from its own density up to the next level's. Only oak, maple, and a few parts items (Workbench, StrawBed) have levels. Everything else has one mesh for all thirteen zoom steps. Levels other than the reference one are built off the main thread, uploaded within `kUploadVertexBudget` (131,072 vertices a frame) and dropped after `kEvictAfterFrames` (`RenderBudgets.h`).

### 2.5 What reads a mesh besides the draw

The registry's template mesh is also data. These read its vertices today:

| Reader | Code | Used for |
|---|---|---|
| Crown radius | `crownRadius`, `placement/PlacementExecutor.cpp:23-34` | Spacing of trees as they are placed |
| Reach | `meshReach`, `AssetRegistry.cpp:1612`, stored by `insertTemplate` (`:1838-1871`) | Cull distances; the level check in validation (`:2529-2532`) |
| Height | `meshHeight`, `AssetRegistry.cpp:1620` | The tall or short routing at 1 m |
| Y extent and anchor | `meshYExtent` and `anchorLocalY`, `placement/WorldDepthSort.cpp:18`, `:31` | Order in the Y-sorted stream |
| Silhouette | `silhouetteOfMesh`, `MeshSilhouette.cpp`, through `AssetRegistry::buildSilhouette` (`AssetRegistry.cpp:2572-2579`) | The selection outline and hit-testing |

Section 7 is the rule that keeps them where they are.

## 3. Terms and units

- **Band**: a strip of triangles along a shape's outline, half inside it and half outside.
- **Edge side**: a number on each vertex, 0 in the shape and on a band's inner line, 1 on a band's outer line. The drawn edge is where it passes 0.5.
- **Solid**: the shape's fill, pulled in to the band's inner line.
- **Levelled art**: a def with `<detailLevels>`. **Single-drawing art**: a def with one mesh for every zoom.
- **Density**: screen pixels per metre. A level's density is the number in its `<detailLevels>` entry.
- Lengths are metres in the def's pivot frame, as meshes are today.

## 4. The engine mechanism

### 4.1 What it does

On cedar's branch `feat/instanced-edge-coverage` (five commits on `v0.1.0`), `cedar::TessellatedMesh` has `edgeSides`, one float per vertex beside `vertices` (`libs/renderer/cedar/vector/Types.h:128`). `uploadInstancedMesh` copies it into a new field of `InstancedMeshVertex`, which grows from 24 to 28 bytes (`backend/Backend.h:47-49`), attribute 13. In the instanced branch of `base.vert` the side goes to the fragment shader (`:16`, `:105`), which turns it into coverage from the side's screen-space slope (`base.frag:145`, `:174-176`): one device pixel of fade centred on side 0.5, whatever the zoom. A mesh with no sides draws as it does on `v0.1.0`. No function signature changed. Its contract is `docs/edge-coverage.md` on that branch.

### 4.2 What a caller builds

cedar draws the fade. The caller supplies the geometry:

- A band straddling the outline, half its width inside and half outside.
- The solid stops at the band's inner line. A solid that runs under its own band draws a denser line on a translucent fill.
- Band vertices carry the shape's own colour and alpha on both lines. Only the side differs.
- Corners are mitred: both lines sit on the corner's bisector. A sharp corner's outer line is cut short with one more vertex at side 1.
- The band is at least one device pixel wide at the farthest zoom the mesh is drawn at. Wider costs only fill.
- The band is narrower than the shape's narrowest part.
- Bands go on the outline of the whole shape. Two pieces that meet edge to edge, each with its own band, let what is under them show through along the join.
- `edgeSides` counts from the mesh's first vertex, so code that appends shapes resizes it to the vertex count first.

A band under a pixel wide on screen does no harm: the slope is capped, the edge reads as hard as it does today, and nothing inside the solid is thinned.

### 4.3 What it leaves out

- No function turns an outline into a solid and a band. The doc has a one-edge snippet and salal's test scene builds one rectangle by hand. That builder is the largest piece of unwritten work (section 11.2).
- The baked route and the batched route read no side. A mesh with bands drawn there shows its band triangles as solid colour: the shape half a band fatter, edges as hard as ever.
- Reflex corners and cut-short corners are unmeasured. A convex mitred corner over-covers its tip pixel, by up to 0.25 at 90 degrees and 0.43 at 30 degrees, and never under-covers.
- No perf capture. Built and run with MSVC Debug only. cedar has no CI. No GLES work. No tag.

`drawTriangles` has an `antiAlias` flag of its own (`Primitives.h:253`) that finds a mesh's boundary on every call and adds an alpha ring. Nothing in worldsim uses it, and it does not fit here: it softens only the outer boundary of the whole mesh and pays for the search each frame.

### 4.4 The groundcover hook

`libs/world-view/world/rendering/hooks/groundcover.vert.glsl` runs in the same instanced vertex branch. It moves positions only and declares only its own names, so it does not collide with the side. cedar measures the slope after hooks have run.

## 5. Two methods and the first test

### 5.1 Per-shape bands

The mechanism of section 4, with a band on every shape of every drawing. The edge is exact, one pixel soft at any zoom, and art that carries no band pays only the wider vertex. It costs triangles (section 9), it needs a band builder in the engine, it needs all three routes to read sides, each art kind is its own step, and it cannot help a shape too thin to hold a band.

### 5.2 Whole-screen multisampling

The window's framebuffer takes several samples a pixel (4, as a start) and the GPU resolves them. It is one change in salal where the window is created (`libs/app/platform/GlfwPlatform.cpp`, the window hints), it reaches every art kind and every route at once with no change to any mesh, it has no trouble with pieces that meet edge to edge, and it gives thin shapes some partial coverage. Its edge is coarser (four samples give five levels of coverage against a continuous fade), it multiplies the framebuffer's memory, and it costs on every frame in every view, the forest included, so the speed bar applies to it at once.

### 5.3 What the first test decides

The per-shape look has been judged once, on the sandbox's test bar, and liked. It has never been seen on game art, and neither method has a frame time. The first step (11.1) builds both against local checkouts with no release, shows them side by side on the first art in the order, and times the town and the forest. It ends in a decision by Kevin from a labelled sheet and a table of numbers: per-shape, whole-screen, or stop.

The whole-screen arm is the recommended scope and is Kevin's to cut. Without it the test still answers whether per-shape looks right on game art and what the wider vertex alone costs the forest.

### 5.4 If whole-screen is chosen

These fall away: the band builder and the route changes in cedar (11.2), the sim's separation from the draw mesh (11.5), sides on every route (11.6), every per-art step (11.7 to 11.14), the vertex-limit decision, and the validator warnings (11.15). cedar's draft stays parked or is closed, Kevin's call. What remains is a sample count on salal's window, a salal tag, worldsim's pin, the speed bar on the forest, a look pass by Kevin, and the docs. The walls' baked ramps stay as they are: multisampling smooths geometric edges, and a ramp's geometric edge is already at zero alpha.

### 5.5 Methods not taken

- **A full-screen smoothing pass (FXAA and its kin).** It needs the world drawn to a texture and a new pass in cedar, whose fill hooks cannot sample a texture. It blurs 6 px leaf marks and thin lines and shimmers under a pan. Worst look for flat vector art, and no cheaper to build than multisampling.
- **The walls' baked ramp on all art.** The same band geometry with alpha baked in. It works on today's engine and on all three routes, but its width is fixed in metres: right at one zoom, a blur closer, a hard edge farther. Acceptable for levelled art, poor for the single-drawing art that is most of the game. It is the fallback if no engine release is wanted.
- **Distance-field textures.** They would turn multi-colour vector art into textures, which this project does not do.

### 5.6 Prior art

General engines do not smooth flat polygon meshes themselves: Unity's vector graphics package and Godot's 2D polygons rely on multisampling, and ordinary sprites get soft edges from texture alpha. Renderers built for vector shapes (NanoVG, Dear ImGui, Godot's antialiased lines) add a fringe of geometry about a pixel wide and fade across it. cedar's mechanism is that fringe, with its width settled per pixel by the shader so one mesh serves every zoom. Read from those projects' public docs and sources; nothing was run.

## 6. Band rules

These hold for per-shape bands, whichever builder makes them.

### 6.1 Width

A band is `1 / d` m wide, one pixel at density `d`:

- Levelled art: `d` is the level's own density. Each level is drawn from its density up to the next, so its band is between 1 px and (next / own) px on screen, 3 px at most with today's levels (8 to 24). Zoomed out past a def's lowest level the band is under a pixel and the edge reads as it does today.
- Single-drawing art: `d` is `kReferencePixelsPerMeter`, 24, so the band is 41.7 mm. It is a pixel or more from the default zoom inward and the edge is soft there. Zoomed out past the default the band is under a pixel and the edge reads as it does today. Section 15 has the alternative.

Width is derived from data the def already has. No setting holds it.

### 6.2 The solid and the band

For each closed ring of a path: the inner line is the ring moved in by half the width, the outer line the ring moved out by half the width. The solid is the inner line's fill. The band is the quads between the two lines. A hole's ring gets the same, with in and out swapped. Both band lines carry the path's colour and alpha.

A path's band is appended directly after that path's solid and before the next path. Index order is paint order: a band appended at the end of the mesh would draw over shapes that should cover it.

### 6.3 Corners

Mitred, both lines on the bisector. The outer line of a corner sharper than the mitre limit is cut short with one more vertex at side 1. The limit is 4 half-widths, the number the walls' ramps (`kFeatherMitreLimit`, `StrokeBands.h`) and cedar's own feather ring use. A convex corner draws slightly fuller than true and never thinner (4.3). Reflex corners, such as the valleys of a pine's star, are measured in 11.2 before any art with them ships.

### 6.4 Thin shapes

A ring whose inner line turns over or crosses itself is too thin for its band. It is drawn whole with no band, exactly as today. No shape is ever thinned, dropped, or fattened to make a band fit. At 24 px a metre that leaves hard every shape narrower than about 42 mm: thin SVG strokes (7 to 30 mm), 16 mm highlight dots, a pine's spike tips, the upper part of a grass blade (28 to 44 mm at its base, tapering to nothing).

A path that crosses itself has an outline that is not its ring. It is drawn whole with no band unless the tessellator can hand back the filled region's boundary; whether cedar's can was not read. The builder counts such paths.

### 6.5 Pieces that share an edge

Two paths of one drawing share an edge when one's edge runs along the other's with the same end points, within a millimetre.

- Same colour: neither gets a band on that edge, and both solids run to it. The join stays invisible.
- Different colours: the piece painted later gets a one-sided band on that edge, from the shared edge out over the earlier piece, and the earlier piece runs whole to the edge. The seam reads half a band toward the earlier piece. This is the rule walls use for two faces of different tone ([Walls with height](./walls-with-height.md) section 7.9).
- An edge that runs along another for only part of its length is left hard on both pieces.

Stacked fills need none of this. A leaf over a leaf, a bush's layers, a pine's tiers, and a colonist's coloured fills over their dark rim overlap with room to spare, and what lies under each edge is the next fill down. That is most of the art. The known sharers are grass (each blade is a quad and a triangle joined across its middle, same colour), the faces of a placed item, and whatever SVG files have fills drawn edge to edge, which were not audited.

Finding shared edges needs every ring of the drawing at once, so it is a pass over the whole drawing before any band is built.

### 6.6 Strokes

An SVG stroke is already a band of its own colour. Its two long edges are edges like any other: a stroke at least as wide as the band width gets a band on each, and a thinner one is drawn as today (6.4).

### 6.7 Translucent fills

Because the solid stops at the band's inner line, a translucent fill has one layer everywhere and no dense rim. The contact shadow under a tree (alpha 0.18) and the 35 SVG files that use opacity need nothing special.

### 6.8 The vertex limit

A template level is one mesh with 16-bit indices, at most 65,535 vertices; more is a load error and the tree does not draw at that level (`AssetRegistry.cpp:1817-1824`, `TessellatedPaths.h:23`). Bands about double a mesh's vertices. The largest oak at level 80 would need about 94,900 and a typical mature oak about 62,900 (derived, section 8). No item or colonist is anywhere near the limit. What happens to the big oaks is a flora decision (section 15), taken with the flora test's count of levels over the limit.

### 6.9 Values

None of these is a config key. Each is a constant or comes from data that exists. If the first test shows Kevin wants to tune one by eye, it moves to `assets/config/rendering/view.xml` with live reload, as the walls' look values did.

| Value | Is | From | What it changes on screen |
|---|---|---|---|
| Band width, levelled art | `1 / d` m | The level's density | Nothing at the level's own density; how wide the band's fill is between levels |
| Band width, single-drawing art | 1 / 24 m (41.7 mm) | `kReferencePixelsPerMeter` | The zoom from which edges are soft, and how thin a shape can be and still get a band |
| Mitre limit | 4 half-widths | The walls' and cedar's limit | How far a sharp corner's fade reaches |
| Shared-edge tolerance | 1 mm | The geometry library's unit | Which joins count as shared |
| Edge position | Side 0.5 | cedar | Fixed |
| Fade width | One device pixel | cedar | Fixed |
| Mesh vertex limit | 65,535 | cedar's 16-bit indices | Which meshes can carry full bands |
| Samples a pixel (whole-screen method only) | 4 to start | The first test | How coarse the edge is, and the cost |

## 7. What must not move

Bands put vertices half a band outside the art's outline, and pull the solid half a band inside it: 21 mm at the reference level. Read from such a mesh, a tree's crown radius grows and trees are placed differently, the tall and short split at 1 m can flip for a def at the line, depth anchors shift, and a silhouette swells or shrinks. None of that may happen. Smoothing edges changes pixels on the edge and nothing else.

The rule: **everything the sim reads comes from the art's outline, never from the mesh that is drawn.**

- The step that builds a template returns the outline's bounds beside the mesh: x extent, y extent, and reach, taken from the rings before any band. `insertTemplate` stores what it computes from mesh vertices today (reach, height) from those bounds, and `crownRadius`, `meshYExtent`, and the tall routing read the stored bounds.
- A silhouette is built from the def tessellated with no bands. `buildSilhouette` already builds on first request and caches, so the extra tessellation happens once per asset that is ever hovered or selected.
- Cull distances are the one place the drawn mesh is right: a band reaches half its width past the outline, so the draw bound grows by that much. The level check in validation (`AssetRegistry.cpp:2529-2532`, a level may reach 1.1 times the reference level) compares outline to outline, so a 0.5 m band on a level-2 tree does not fail it.
- The placement goldens in `PlacementExecutor.test.cpp` are the tripwire. They do not change in any step of this work.

This lands on its own, before any def carries a band (11.5).

## 8. Art anatomy

Counts are triangles and vertices of the registry's meshes. Path counts are derived as (vertices - triangles) / 2, which holds for simple filled polygons and overcounts where a def has strokes. "With bands" is derived for a band on every path: vertices double, triangles grow by twice the old vertex count.

| Asset | Triangles | Vertices | With bands (derived) |
|---|---|---|---|
| Human, per facing | 247 to 264 | 295 to 316 | up to 896 triangles, 632 vertices |
| Wood (dropped) | 79 | 97 | 273 triangles, 194 vertices |
| Stick, Berry, Axe, SmallStone | 29 to 110 | 41 to 146 | under 410 triangles each |
| Workbench, level 8 / 24 / 60 | 200 / 324 / 526 | 456 / 732 / 1,156 | own builder, not derived |
| Shelf, StorageBox, StrawBed (level 24), PackagingCrate | 16 to 211 | 32 to 461 | own builder, not derived |
| Berry bush and other short flora and rocks | 29 to 236 | 41 to 270 | under 780 triangles each |
| Pine | 217 to 405 | 253 to 459 | up to about 1,320 triangles |
| Palm | 526 to 891 | 605 to 1,014 | up to about 2,920 triangles |
| Grass tuft | 24 to 36 | 56 to 84 | not derived: shared edges and thin blades |
| Oak, mature, level 2 | 32 | 46 | 124 triangles, 92 vertices |
| Oak, mature, level 24 (default zoom) | 4,332 | 7,122 | 18,576 triangles, 14,244 vertices |
| Oak, mature, level 80 | 18,932 | 31,433 | 62,866 vertices, under the limit by 2,669 |
| Oak, veteran, level 80 (largest seen) | 28,607 | 47,449 | 94,898 vertices, over the limit |
| Maple, level 80, largest four | 8,097 to 9,885 | 15,943 to 19,430 | under 39,000 vertices |

What the art is made of:

- **Colonist.** Six animated parts per facing. Each part is a dark rim fill with coloured fills stacked on it, so the visible outline is itself a fill. Stacked throughout.
- **Dropped items and SVG flora.** Stacked fills. No gradients in any of the 72 SVG files under `assets/world`; 35 use opacity; 47 use strokes, 7 to 30 mm wide in world units.
- **Placed items.** Box faces that meet edge to edge, side art clipped to its face, two outline strokes.
- **Oak and maple.** Thousands of 4 and 5 vertex leaf marks, each about 6 px long at its level's density and never under 0.09 m (`assets/shared/scripts/deciduous.lua:480-500`), heavily stacked, opaque. Wood is strips that start inside their parent, so they overlap. A mature oak at level 24 is about 1,400 paths (derived).
- **Pine.** Stacked stars of 14 to 22 points; the dark outline is a larger dark star behind each tier. Sharp tips and a reflex corner in every valley.
- **Grass.** Eight to twelve blades a tuft, each a quad and a triangle that share an edge, 28 to 44 mm wide at the base. Under a pixel wide at 12 to 24 px a metre, 4 to 7 px at the closest zoom.

## 9. Cost

### 9.1 Model

Nothing here is timed.

- **Every instanced vertex grows from 24 to 28 bytes**, bands or not: trees, walls, floors, and grass too. That is 17 percent more vertex memory and upload for meshes that gain nothing until their step. It reaches the forest at the pin move (11.4), so the speed bar applies there.
- **A band adds one vertex and two triangles per outline segment** when its inner line reuses the solid's vertices. A 5-vertex leaf goes from 3 triangles to 13.
- **Items and colonists are small.** A few hundred dropped items and a few dozen colonists with bands are tens of thousands of triangles more (derived from section 8), against a forest that draws more than a million. Their steps should not move a frame time; they are still measured.
- **The forest is where bands cost.** At the default zoom the landing view draws about 380 trees at about 3,700 triangles each, about 1.4 million, and with a band on every leaf about 6 million. Zoomed all the way out it draws about 73,000 uprights at about 30 triangles, about 2.2 million, becoming about 8.5 million (both derived from counts in [Tree variety](../asset-system/tree-variety.md) and the per-tree numbers above). That doc records each upright draw at about 5 microseconds and says triangles are not the limit, measured before any of this.
- **A default-zoom oak's buffers** go from 197 KB to 225 KB with the wider vertex alone and to 510 KB with bands (derived).
- **Fill.** A band adds a strip of fragments up to 3 px wide. Those past the fade on its outer half are discarded, after the shader has run for them. Forest overdraw rises by an amount nobody has measured.
- **Level streaming.** Uploads spend 131,072 vertices a frame, so levels with bands take about twice as many frames to arrive after a zoom.
- **Whole-screen multisampling** costs in every view: the framebuffer's colour, depth, and stencil times the sample count, and a blend per sample on edge pixels, of which a forest is mostly made. Unmeasured.

### 9.2 Perf plan

Each step's timing follows the machine-load rules in `CLAUDE.md`. A go or no-go number is taken only when `node scripts/machine-load.mjs` reads `idle` before and after.

1. What can move: instanced upload and draw (the wider vertex, the added triangles), fill in the upright stream, level streaming after a zoom, the baked route's buffers (11.6), and with multisampling every pass.
2. Where it shows: the `river` view (the landing forest at 0, 20) at zooms 3 and 0.25, which are the default zoom and all the way out, the two the speed bar names. The `town` view (60 buildings, `--view town`, zooms 0.25, 1, 3, 8) for items, colonists, and walls. Nothing existing isolates grass; its step adds what it needs.
3. How: `node scripts/perf.mjs capture --view river --zooms 3,0.25 --no-scroll` on the branch and on `main`, the verdict from `node scripts/perf.mjs compare`, and the upright counts from `/api/state?what=uprights`. Decide the launches before starting and stop when the question is answered.
4. Even with `main` or faster is recorded and done. Worse with both checks `idle` is real and stops the step. Worse under load is written "worse under load, unconfirmed" and left to the nightly batch, except at a go or no-go, which waits for an idle machine.
5. Every PR body has a `Perf:` line: what could move, the views and zooms, what was measured under which verdict.

## 10. Releases and approval points

As it stands: worldsim pins salal `v0.45.0` (`CMakeLists.txt:78`). salal `v0.45.0` pins cedar `v0.1.0` and sitka `v0.1.0` (salal's `CMakeLists.txt:100-101`). cedar `v0.1.0` is cedar's `main` and the base of the edge branch, so the branch applies as it is. salal's test scene (its draft #104) cannot build until salal's cedar pin moves.

A release takes three moves in this order, and each waits for Kevin's word when its time comes:

1. **cedar tag.** Merge the edge branch with what 11.2 adds, then tag.
2. **salal tag.** Move salal's cedar pin, merge the test scene, let salal's CI compile cedar with Clang on Linux and macOS for the first time, then tag.
3. **worldsim pin.** Move `GIT_TAG`, alone, in its own PR (11.4).

The first test and the flora test need none of them: worldsim's root `CMakeLists.txt` (`:73-74`) takes `-DFETCHCONTENT_SOURCE_DIR_CEDAR=<checkout>` and `-DFETCHCONTENT_SOURCE_DIR_SALAL=<checkout>`, cached in that build folder only. A worldsim PR is marked ready only when it builds against a tagged salal.

If the flora test (11.10) asks for an engine change, such as wider indices, the chain runs a second time with the same three approvals.

## 11. Build order

Each step is one deliverable and one pull request, in this order, except that 11.7 and 11.8 can be built in either order: both are in the first group, and placed items go first when only one is taken up. Steps 11.2 to 11.15 exist only if the first test ends in "per-shape"; 5.4 has what replaces them otherwise. Every step that launches a game passes `--background --no-settings` and its own `--http-port`, and closes the game when done.

### 11.1 First test: both methods on items and a colonist

Delivers a labelled sheet and a table of frame numbers, and nothing on `main`. Not merged.

- Per-shape arm: a worldsim worktree configured with `-DFETCHCONTENT_SOURCE_DIR_CEDAR` at a checkout of cedar's `feat/instanced-edge-coverage`. A throwaway band step in the SVG branch of `buildTemplate` (`AssetRegistry.cpp:1782-1800`): for each filled, single-ring shape of a short list of defs (the Human defs, Wood, Stick, Berry, AxePrimitive, SmallStone), replace the ring with its inner line before `appendShapeMesh` and append the band after it with its sides, 41.7 mm wide, thin rings left whole, the shape's `MeshPart` range widened to take the band. The banded mesh is a second mesh on the template that only the instanced upload reads (`InstancedEntityRenderer.cpp:300`), so the baked route, the batched route, and the sim keep today's mesh. Strokes, shared edges, and multi-ring shapes are left hard and listed.
- Whole-screen arm (Kevin's to cut): a local salal checkout with a sample count of 4 on the window, built by `-DFETCHCONTENT_SOURCE_DIR_SALAL`, worldsim otherwise as `main`. First check that the dev server's screenshot reads a multisampled framebuffer correctly; that was not verified.
- The scene is set up by dev verbs (`spawn`, `give`, `colonist`, `test-base`; [Developer server](../observability/developer-server.md)).
- The sheet: columns today, per-shape, whole-screen; rows dropped items on grass and a colonist standing, at zooms 1.5, 3, 8, and 20, cropped and enlarged so a pixel is visible. For whole-screen, also a workbench, a bush, and an oak crown, which it changes and the per-shape arm does not yet. Each cell labelled with its method and zoom.
- The numbers: `river` at zooms 3 and 0.25 and `town` at its four zooms, for `main` and each arm, under 9.2. The per-shape arm's forest number is the cost of the wider vertex alone, since no flora carries a band.
- Not shown: a colonist in motion (the batched route has no sides yet). The sheet says so.
- Depends on nothing. Done when Kevin has the sheet and the table and has chosen. Does not touch `main`, any pushed branch of cedar or salal, any art file, or the settings file.

### 11.2 cedar: bands from an outline, and sides on every route

Delivers, on cedar's edge branch:

- A ring-level builder: given a closed ring, a width, a colour, and a treatment per edge (band, none, one-sided), append the solid and the band with their sides to a `TessellatedMesh`, or the whole ring with no band when it is too thin (6.2 to 6.4). A companion pass over all the rings of a drawing that returns the treatments (6.5).
- That builder behind an option on `Tessellator::Tessellate` and `appendShapeMesh`, holes and strokes included (6.6). `appendShapeMesh` records each shape's `MeshPart` range (`SVGLoader.cpp:413`); the band falls inside it, so a posed part carries its band.
- Sides on the batched route: `TrianglesArgs` takes per-vertex sides and draws them as the instanced route does.
- Sides on the baked route: the baked branch of `base.vert` passes attribute 13 through as the instanced branch does (open decision 6).
- Coverage measured at reflex corners and cut-short corners, added to `docs/edge-coverage.md`, with the mitre rule changed if the numbers ask for it.
- Tests in cedar's suite beside `EdgeCoverage.test.cpp`. `docs/edge-coverage.md` covers all three routes and the builder.

Depends on 11.1 ending in "per-shape". Done when cedar's tests pass and salal's sandbox scene, built against the branch locally, shows a banded shape alike on all three routes. Approval point: the cedar tag. Does not touch worldsim. Names follow CSS and SVG where they have one.

### 11.3 salal: cedar pin, test scene, tag

Delivers salal on the new cedar tag with the `mesh_edge` scene merged (its draft #104), extended to show the batched and baked routes. Depends on the cedar tag. Done when salal's CI is green on every platform it builds, which is the first compile of the change off MSVC. Approval point: the salal tag. Does not touch worldsim.

### 11.4 worldsim: the pin alone

Delivers `GIT_TAG` moved to the new salal tag and nothing else. No mesh has sides, so nothing on screen changes; a regression pass over the scenarios that look at art (06, 11, 25, 31) confirms it. This is where the 28-byte vertex reaches the forest: `river` at 3 and 0.25 and `town`, under 9.2, against the speed bar. Depends on the salal tag. Approval point: the pin. Touches `CMakeLists.txt` only.

### 11.5 The sim reads the outline

Delivers section 7 with no change on screen: outline bounds returned by the template build and stored on the template, `crownRadius`, `meshYExtent`, reach, and height reading them, `buildSilhouette` building from a mesh with no bands, the validation level check comparing outlines. Touches `AssetRegistry.{h,cpp}`, `TessellatedPaths.{h,cpp}`, `placement/PlacementExecutor.cpp`, `placement/WorldDepthSort.cpp`, `MeshSilhouette.cpp`. Tests: the placement goldens unchanged; one new case giving the registry a mesh with a band and checking every stored value equals the bandless one's. Depends on 11.1's decision only. `Perf: none` expected. Does not touch any draw code.

### 11.6 Every route passes sides

Delivers a mesh with bands drawn alike wherever it goes, before any def has one. `BakedVertex` gains the side (24 to 28 bytes), `bakeInto` copies it, and the baked VAO enables attribute 13. Every `drawTriangles` call that draws a registry mesh or an item view passes the mesh's sides: `emitAnimated` (`InstancedEntityRenderer.cpp:564-602`, `:824`), `drawItemView` (`ItemViewDrawing.cpp:93`, `:115`), `AssetRenderer.cpp`, `AssetThumbnail.cpp`, `PartsPreview.cpp`, `ClothingFigure.cpp`, and the ui-sandbox scenes that draw assets. The list is from a grep; each call is checked for what it draws. Tests: the baked copy carries sides; the posed vertices keep their sides. The baked buffers grow for all short flora, so `river` is timed against the speed bar. Depends on 11.4. Does not turn bands on for any def.

### 11.7 Dropped items and colonists

Delivers soft edges on every dropped item and on colonists, standing and in motion alike. The SVG branch of `buildTemplate` asks `appendShapeMesh` for bands at 41.7 mm. Which defs ask is one predicate in `libs/assets`, written from the def's own data (an item def has a `category`, `AssetDefinition.h:591`; which field marks a creature was not read). Each later step widens the predicate and 11.14 deletes it; no def ever has two ways to be built. Verified by a labelled sheet for Kevin (a colonist standing and mid-stride at the same spot, items on grass and on a floor, zooms 1.5, 3, 8, 20), steps added to the scenarios that show colonists and items, and `town` timed. Depends on 11.5 and 11.6. Open decision 1 (section 15) is settled before this step. Does not touch flora defs, parts items, or walls.

### 11.8 Placed items, their ghost, and previews

Delivers soft edges on every placed item in every turn, on its placement ghost, and in the asset manager's preview. `buildItemMesh` builds bands by the rules of section 6: faces that meet follow 6.5, the two outline strokes follow 6.6 or go through the walls' stroke builders in `StrokeBands` writing sides, side art gets its bands after clipping. Band width is `1 / d` for a def with levels, 41.7 mm for one without. `ItemView.test.cpp` is a large exact-geometry suite; its cases are updated, not doubled. Verified by a labelled sheet (Workbench, Shelf, StorageBox, StrawBed at four turns, ghost beside the placed item, zooms 3, 8, 20), scenario 25's steps, and `town` timed. Depends on 11.5 and 11.6, and not on 11.7: an item view is built by `buildItemMesh` and needs no predicate. Does not touch walls or flora.

### 11.9 Walls, floors, and openings on the engine mechanism

Open decision 4. If yes: `StrokeBands` writes each vertex's coverage as a side (side is 1 minus coverage) where it multiplies it into alpha today, and the baked-alpha output is deleted in the same change. Walls, floors, and openings are then one pixel soft at every zoom, where today a ramp is one to two pixels wide between detail levels and wider while a level is still building ([Walls with height](./walls-with-height.md) section 7.9). It is a look change, approved by Kevin from a labelled sheet of today against after at zooms 3, 8, and 20. `WallView.test.cpp` and `StrokeBands.test.cpp` cases are updated. Scenario 31 re-run. `town` timed. Depends on 11.8. If no: this step is dropped and this document records two mechanisms and why.

### 11.10 Flora test: trees against the forest bar

Delivers numbers and a sheet, not merged. On a branch built against the tagged engine: bands on oak and maple (`TessellatedPaths::tessellate` passes `1 / d`), a level over the vertex limit built without bands and counted. `river` at 3 and 0.25 (then 1.5 and 8) against `main` on an idle machine. A labelled sheet of a forest edge and a single oak, today against bands on every leaf, at zooms 0.25, 3, 8, 20. It ends in Kevin's decisions 2 and 3 and a go or no-go for flora. If bands on every leaf miss the bar, the test also tries bands only on levels 24 and up before reporting. Depends on 11.7. Does not touch `main`.

### 11.11 Oak and maple

Delivers soft edges on levelled trees as decided in 11.10. Touches `TessellatedPaths.{h,cpp}`, `AssetRegistry.cpp` (the Lua branch, the level builds), and whatever the vertex-limit decision needs. [Tree variety](../asset-system/tree-variety.md) is updated where it gives counts and the limit. Verified by scenario 11's steps, a sheet, and the speed bar. Depends on 11.10's go, and on a second engine release if 11.10 asked for one.

### 11.12 Pine, palm, and tall flora and rocks

Delivers soft edges on single-drawing art in the upright stream: pine, palm, reed, big rock. Reflex corners (pine) rest on 11.2's measurement. Verified by a sheet and the speed bar. Depends on 11.11.

### 11.13 Short flora and rocks

Delivers soft edges on everything the baked route draws. The route already reads sides (11.6); this widens the predicate. Chunk buffers grow with the bands, so the speed bar and the baked upload budget are checked. Verified by a sheet at the zooms where short flora is drawn. Depends on 11.12.

### 11.14 Grass

Delivers grass with same-colour joins left whole (6.5) and bands on what is wide enough, which at normal zoom is nothing; the gain is at the closest zooms. Adds what `perf.mjs` needs to see grass. If the sheet shows no visible gain at any zoom Kevin cares about, grass is left as it is and this step only deletes the predicate. Depends on 11.13.

### 11.15 Validator warnings, docs, dev log

Delivers `asset-cli validate` warnings for a shape too thin for its band, for an edge shared along part of its length, and for a path that crosses itself, each naming the def and the path; the doc changes of section 17 not already made; and the development log entry for the epic. Depends on the last art step that ships.

## 12. Acceptance

- **Speed.** A step that can cost in the forest ships only if `river` at zooms 3 and 0.25 is even with `main` or faster by `perf.mjs compare`, with the machine `idle` before and after. That covers the whole-screen arm at any time, the pin move, the baked vertex, and every flora step.
- **Look.** Kevin judges each art kind from a labelled sheet: one image, options named, zooms named. A tester passing a scenario is not approval of the look.
- **Nothing else moves.** Placement goldens unchanged. No art file changed. A colonist looks the same standing and walking. A placed item looks the same as its ghost and its preview.
- **Releases.** Each of the three moves in section 10 happened on Kevin's word.

## 13. Testing

Unit tests are merged into the suites that cover the same paths, and updated where geometry changes on purpose.

- cedar: the ring builder (a square, a 30 degree corner, a reflex corner, a ring too thin, a hole, a shared edge of each kind), and the batched and baked routes drawing a banded square to the same pixels as the instanced route.
- `libs/assets`: stored bounds equal the outline's with and without bands (11.5); the SVG branch puts each band inside its shape's part range; a level over the vertex limit follows the decided rule.
- `libs/world-view`: the baked copy and the posed copy carry sides (11.6).
- About 20 assertions in `libs/assets` and `libs/world-view` tests mention vertex or triangle counts (found by grep, not read); each step updates the ones it moves.
- No golden images and no screenshot diffs, as everywhere in this project. Look is checked by a person from a sheet and by scenario steps: each art step adds lines to the scenario that already shows its art (11 for trees, 25 for placed items, 31 for walls, 06 for the asset manager, and the colonist scenarios).

## 14. Risks

- **Seams.** A shared edge the builder misses shows the ground through a join. Grass and placed items are known; SVG files were not audited. The validator warning (11.15) and the sheets are the net.
- **A colonist popping** between soft at rest and hard in motion, if a route is missed. 11.6 lands before any def has a band for this reason.
- **Thin art looks unchanged**, which may read as the work not having happened on bushes with thin stems. Accepted; worth saying on each sheet.
- **Corners.** Leaf tips draw slightly full. Reflex corners are unmeasured until 11.2.
- **The forest.** Four times the triangles and more overdraw may miss the bar. The order puts that risk last, behind its own test, so items and colonists ship either way.
- **The wider vertex** costs the forest at the pin move, before flora gains anything. The first test measures it.
- **The engine has only ever been compiled with MSVC Debug.** The first Clang build is in salal's CI (11.3).
- **Three approvals per release**, possibly twice. A stalled approval stalls every step behind it.
- **Big exact-geometry suites** (`ItemView.test.cpp`, `WallView.test.cpp`) make 11.8 and 11.9 slower than their size suggests.

## 15. Open decisions

Each has a recommendation and the step that needs it answered.

1. **Single-drawing art: soft from the default zoom inward, or at every zoom?** One band width gives soft edges from 24 px a metre inward and today's look zoomed out. Soft at every zoom means giving those defs `<detailLevels>` in their XML, with a mesh per level. Recommended: default zoom inward first, look at the sheet, and add levels def by def only where zoomed-out edges bother. Needed before 11.7.
2. **The largest oaks at the closest zoom.** With a band on every leaf they pass 65,535 vertices at level 80. Choices: hard edges on those levels, bands on fewer shapes there, or wider indices in cedar and a second release. Recommended: hard edges on the levels that do not fit for the first release, with the count from 11.10 deciding whether the engine change is worth a release. Needed at 11.10.
3. **Leaf against leaf, or the crown's outline only?** Every leaf costs about four times the triangles. Outline only is cheaper to draw but needs the union of thousands of leaves per template per level, each leaf clipped back from it, and leaves steps inside the crown. Recommended: every leaf if it holds the bar; if it does not, bands on levels 24 and up; outline only last. Needed at 11.10.
4. **Walls and floors moving to the engine mechanism.** One mechanism for every edge in the game, and walls one pixel soft at every zoom where their ramps are one to two pixels wide between detail levels today. A look change. Recommended: yes, from a sheet, after placed items. Needed at 11.9.
5. **Colonists held until standing and walking match.** Assumed yes: 11.6 makes the routes match before 11.7 turns bands on.
6. **The baked route's side in the first cedar release.** Flora is its main user, but 11.6 and 11.7 need it at once if any item def is also drawn as short flora, which was not traced. Carrying it also saves a second release chain. Recommended: carry it. Needed at 11.2.

## 16. Out of scope

- Ground tiles: baked to textures and filtered as textures.
- The UI: salal's own shapes and text have their own edges.
- The visibility cover and sight softening: already feathered ([Sight softening](../sight-softening.md)).
- Shadows, lighting, and any change to what art looks like inside its edges.
- A graphics setting for any of this. If whole-screen multisampling is chosen, whether its sample count is a setting is a question for that step.
- GLES and platforms other than the ones salal's CI builds.

## 17. Docs that change when it is built

- [Walls with height](./walls-with-height.md) section 7.9, if walls move (11.9): where coverage is kept.
- [World depth sorting](./world-depth-sorting.md): its line that nothing is multisampled, if whole-screen is chosen.
- [Rotatable placed items](./rotatable-placed-items.md): the outline and face sections (11.8).
- [Tree variety](../asset-system/tree-variety.md): vertex counts, the limit, and the perf record (11.11).
- [Developer server](../observability/developer-server.md): only if a step adds a state view or a verb.
- [Testing README](../../testing/README.md) and `scripts/perf.mjs`: a view that shows grass (11.14).
- Scenarios 06, 11, 25, 31, and the colonist scenarios: steps added by the step that changes what they show.
- cedar's `docs/edge-coverage.md` (11.2) and salal's sandbox notes (11.3), in their own repos.
- `CLAUDE.md`: nothing expected.

## 18. Where the numbers come from and what was not read

- **Mesh counts** (section 8) are the output of a prebuilt, headless `asset-cli inspect` from a worktree 12 commits behind `main` on 2026-12-13, whose differences from `main` did not touch art or tessellation. They are measured, on that day's art.
- **Path counts, "with bands" columns, buffer sizes, and forest totals** are arithmetic on those counts and on counts quoted from [Tree variety](../asset-system/tree-variety.md). They are marked derived where they appear. No band has been built on any game art.
- **Nothing is timed.** Every cost in section 9 is a model.
- **cedar and salal** facts come from reading the branch's diff, its `docs/edge-coverage.md`, both pull requests' bodies, the tags, and the pin lines, all on 2026-12-13. cedar's test bodies were not read. sitka was not read at all; whether it pins cedar itself is unknown.
- **Not read in worldsim:** most of `WallView.cpp`, `ItemView.cpp`, and `PartsAsset.cpp` (excerpts only); `palm.lua` and the ground tile generators; 70 of the 72 SVG files (surveyed by grep for gradients, opacity, and strokes; `berry_bush.svg` read whole, `human_down.svg` in part); the individual tests that assert counts; what each `drawTriangles` caller in 11.6's list draws; which defs reach the screen by more than one route; grass instance counts per view.
- **Whole-screen multisampling** was not tried. That salal's screenshot endpoint and cedar's stencil and depth masks behave under a multisampled window is unverified.
- **Prior art** (5.6) is from public documentation and source of the named projects.

## 19. Related documents

- [Walls with height](./walls-with-height.md): section 7.9, the baked ramps this may replace, and the shared-edge rule this borrows
- [World depth sorting](./world-depth-sorting.md): the stream and why order is all there is
- [Rotatable placed items](./rotatable-placed-items.md): item views, turns, and the outline
- [Entity selection silhouette](./entity-selection-silhouette.md): the silhouette that must not move
- [Tree variety](../asset-system/tree-variety.md): detail levels, the vertex limit, the forest's counts
- [Testing README](../../testing/README.md): the perf rules and the scenarios
