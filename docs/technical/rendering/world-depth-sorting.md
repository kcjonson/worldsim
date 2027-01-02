# World-space depth sorting (2.5D layering)

**Status:** implemented. Upright entities sort by one ground-contact key. Walls sort among them as depth strips, a blueprint wall as the wireframe of the wall it will be ([Walls with height](./walls-with-height.md), section 8). Foundations draw in the ground sub-layer, below every upright.
**Type:** technical

## Context & Problem

The world camera is a slightly-off-axis 2.5D view, and the tilt is all in the art: an asset draws its canopy or top up at -Y and its ground contact (trunk base, feet) down at +Y. The camera itself is a scaled top-down orthographic projection with no tilt, rotation, or Z axis (`WorldCamera::worldToScreen`, `libs/world/world/camera/WorldCamera.h`), so screen-Y is a linear function of world-Y, and a larger world-Y draws lower on screen, toward the viewer.

There is no depth buffer: `GL_DEPTH_TEST` is off in every world pass, so whatever is drawn later covers what was drawn before it, and occlusion among things that stand up is right only when they are drawn in depth order. A fixed order of passes cannot give that: with trees in one pass and colonists in a later one, a colonist standing north of a tree's base, behind it, would paint over the canopy that should hide them.

So the upright renderables are drawn in the order of one key, each one's ground-contact Y. Of any two, the one whose ground contact is further south (larger world-Y, nearer the viewer) draws in front: a colonist walks behind a tree when their feet are north of the trunk base, and in front of it when south. The key is defined below, then the layers a frame draws in and where the sorted stream sits among them.

This is world-space 2.5D depth sorting. It is distinct from the UI panel z-index that floats popups over siblings; that machinery is not reused here.

## Goals & non-goals

**Goals**
- Correct north/south occlusion among upright world entities (trees, bushes, rocks/boulders, walls, colonists, dropped/packaged items), driven by a single ground-contact Y key.
- Foundations draw in a ground sub-layer below every upright, and walls among the uprights, neither in a construction overlay after the entities. No world primitive sorts above the UI.
- No framerate regression. Preserve GPU instancing and per-chunk baking for the geometry that does not need reordering.
- No shader, camera, or depth-buffer changes.

**Non-goals**
- Canopy fade / transparency when a colonist is behind a tree. Cut, not deferred. Correct ordering is enough; a pawn may be fully hidden behind a tree.
- Per-pixel occlusion, per-tuft groundcover ordering, multi-tile footprint occluders.

## Sort key definition

Each upright has an `anchorY`, the bottom-most (max) world-Y of the renderable's mesh, its ground-contact line. A placed static stores it as `anchorRise`, the key less its point's y, so the key is read in whatever frame the point is; a dynamic entity's `EntitySprite` carries it in the frame of its list. Invariant: larger `anchorY` draws later, so it appears in front.

One rule, since every renderable's position is its def's pivot:
- **Static occluders** (trees, bushes, rocks): `anchorY = position.y + anchorLocalY * scale`. `anchorLocalY` (`WorldDepthSort.h`) is the lower edge of the def's footprint for the instance's age class (`offsetMeters.y + halfExtentsMeters.y` of a rect; of a polygon the lower of its two side ends, where its front edge begins, so that what stands beside a round rock's front corner is in front of it) when the def has one, so a tree sorts by its trunk foot and the contact shadow, root flare, and grass it draws below the foot do not pull it forward. A def without a footprint uses the bottom of its own (def, age class, variant) template mesh. The footprint and the mesh are both in the def's pivot frame, the one the entity's position stands for, and the footprint is turned by the entity's rotation first, so a rotated rock sorts by its turned lower edge. Computed once at placement and stored on the `PlacedEntity`, not baked into the frozen mesh. A def without a footprint uses its unrotated mesh bottom.
- **Dynamic entities**: the same rule through `anchorLocalY`. Colonists have no footprint, so it is their feet, `anchorY = position.y + meshMaxY * scale`, reusing the mesh bbox min/max already scanned in `DynamicEntityRenderSystem`. A colonist's drawing is centred on its position, so that is about half a metre south of where the colonist stands, and it is the drawn feet, not the position, that sort against a wall or a tree ([Walls with height](./walls-with-height.md), section 8.4); a dev-spawned tree sorts by its trunk foot like a placed one.
- **Packaged furniture**: the item, at the size that fits, standing on the Packaging Crate (a pallet with corner posts), both parts items drawn as the depth strips of their layouts at turn 0 at the middle of the packaged entity's ground (`worldview::cratedRecords`, `PackagedLayout.h`). Each strip is keyed as any placed parts item's is, so the deck is under everything, and the item is drawn after the far posts and before the near ones. One a colonist carries is drawn by him (skeleton-figures.md 4.11).
- **Placed items** (`parts` defs): one upright per depth strip, each with its own anchor on the item's collider (one strip per band and per interval of the collider in it, so a notch's two sides sort apart), not one point anchor per item, drawn as index ranges of a GPU-resident view through `RunPlanner`; flat parts on the ground enter at the lowest anchor; see [Rotatable placed items, section 8](./rotatable-placed-items.md#8-sorting-against-colonists-and-other-items).
- **Loose ground piles** (`ResourceStack`): each of the pile's 1-5 sprites (`pileLayout`) is its own renderable with the colonist rule applied at that sprite's offset center, so the back rows sort behind the front rows and the heap interleaves correctly with anything standing in it.

The comparator is `anchorY` alone. Ties break by stable sort (prior order preserved), and chunks merge in a fixed (y, x) order, so a tie draws the same way frame to frame.

## Layer model

From back to front:

1. The ground (`GlobeGroundRenderer`), never sorted.
2. What lies flat on the ground, above terrain and below all uprights: worked ground first (`EntityRenderer::drawTilledGround`, [Ground state and strips](../ground-state-and-strips.md#the-look)), then foundations, built floors first (`EntityRenderer::drawFloors`, the floor views of [Walls with height](./walls-with-height.md), section 17, with their joints and step faces), then the committed pass (`DrawingSystem::renderCommitted`: unbuilt foundations with their step lines, and the centrelines and openings of a wall graph with no view).
3. Baked short flora (<1m), groundcover grass, then the crops standing in fields (`CropRenderer`, [Crops](../crops.md#the-look)), single passes on fast paths, not sorted among each other. A crop's stands of one shape run from north to south.
4. The Y-sorted upright stream: tall flora, rocks, walls (blueprint walls' wireframes among them) and placed items as depth strips, colonists, dropped/packaged items, merged and drawn in ascending `anchorY`.
5. In-progress construction preview, placement ghost, selection indicator.
6. UI.

Deliberate simplification: a colonist always covers sub-1m grass, short flora, and crops even when standing slightly south of it, because those stay on the fast background path. Acceptable, and consistent with the far-zoom impostor-cutoff rationale that already excludes dense cheap geometry from per-entity work.

## Approach

The upright occluders and actors are sorted by one global painter's Y-sort; nothing else is.

Each frame, in `EntityRenderer::renderFrame`, after drawing the background (terrain, foundations, groundcover, short flora):

1. **Gather.** `WorldDepthGather` keeps each chunk's tall statics in a list stable-sorted by `anchorY`, rebuilt only when that chunk's `SpatialIndex::tallVersion()` changes (a tall static comes, goes, or is drawn with another template; grass and short flora leave it still), and culls them by origin against the render frame's view (`RenderFrame::visible`) each frame; the dynamic ECS entities are culled the same way. Items are lightweight `{anchorY, const PlacedEntity*, isAnimated}`.
2. **Sort.** Each chunk's culled stretch is already in order, so the stretches (chunks in (y, x) order, then the dynamic entities, stable-sorted on their own) are merged pairwise with `std::inplace_merge`. The result is the sequence one `std::stable_sort` of all of them would give. Querying and sorting every visible static each frame cost 17.8 ms at zoom 0.25 on the river view (46,000 trees, each chunk's query walking the whole view's cells); this costs 0.8 ms.
3. **Submit in order.** Emit the entities so any two whose drawn areas can overlap are submitted in depth order; two that cannot touch may swap, since the result is the same. `RunPlanner` picks each non-animated entity's `drawInstanced` run. The frame's runs form a timeline of layers, and in each layer every template mesh has one place, in the order meshes first appeared that frame. An entity takes the earliest place of its mesh at or after the latest place taken by anything that shares a cell of a screen-space overlap grid with it (`OverlapGrid`: bounds from the drawn level's local extent, scale, and rotation, projected to the screen and shrunk by half a pixel a side; cells 4 px square): the same layer when that place's mesh comes earlier in the layer or is its own, the next layer otherwise. An entity that overlaps nothing goes to the first layer however late it sorts, and within a run instances keep the stream's order. Two entities whose screen bounds are both at most 8 px on the longer side (`kUnorderedFootprintPixels`) may draw in either order; order against anything larger is kept. A world grid sized to the view had 5 m cells at zoom 0.25, where a tree was 1 m, so nearly every tree split a run (7,616 draws); the screen grid alone left 6,505, and the small-pair rule 550. At the river view, zoom 0.25, letting small pairs swap changed 154 of 5.3 million pixels against exact order. After trees grew 2.25x and doubled in density (2026-11-10) the rule before this one, which let an entity join only its mesh's latest open run, drew 5,410 runs at zoom 0.5 (27.6 ms a frame); the layered timeline drew 2,018 with order exact (a footprint widened by 1 px), and the half-pixel shrink 603, changing 15 of 5.3 million pixels at zoom 0.5 (one- and two-pixel specks of one leaf tone for another), 119 at zoom 0.25, and none at zooms 1 and 3. `/api/state?what=uprights` reports `uprightOverlapSplits`, the runs opened for a mesh that already had an open one. An animated colonist or the selection outline draws every open run first, in timeline order, then flushes its CPU batch at its sorted position, keeping the existing 16-bit index-overflow flush; everything after it goes in later layers.

Overlapping pairs keep the painter's order, so the UI `BatchRenderer` DrawGroup z-sort is not reused for the world; it stays a clean UI-only primitive.

The tall bucket is not drawn from the baked mesh, so trees interleave; short flora keeps its bake and impostor fade. Tall occluders are gathered live from the spatial index into the sorted stream.

Rejected alternatives, for the record:
- **GL depth buffer.** Every world pass draws alpha-blended. An instanced mesh is drawn with no coverage of its own (nothing is multisampled, and its fragment's alpha is the vertex's), so its edges are hard triangle edges unless the mesh carries a ramp of alpha along them, as wall views do ([walls with height](./walls-with-height.md), section 7.9). `GL_DEPTH_TEST` hard-rejects fragments and tears translucent fills, those ramps, and overlapping canopies. The pure scaled-ortho camera makes a CPU painter sort exact anyway, so a depth buffer adds hazard with no benefit.
- **Reuse the UI DrawGroup z-sort for the world.** The baked and instanced paths bypass `BatchRenderer` entirely; forcing all entities through per-`add*` groups defeats GPU instancing and, once any explicit z is set, pays a full `stable_sort` plus a complete emit-index-buffer rebuild every frame (measured in `libs/renderer/primitives/ZSort.bench.cpp`).
- **Zoom-scaled depth bands.** More machinery for only approximate within-band ordering, plus band-boundary popping. Not built; kept in reserve as a perf fallback (see Not built).

## Templates, routing, and the gather margin

Added with tree variety (`docs/technical/asset-system/tree-variety.md`, R3). Every placed static and dynamic entity carries `PlacedEntity::templateId`, the registry's integer id for its (def, age class, variant) template, resolved once where the entity is made (placement, or `DynamicEntityRenderSystem` for actors). `InstancedEntityRenderer` keys its GPU meshes and its instanced runs by that id, so `emitSorted` does no string work per entity. A mesh handle starts with room for 4,096 instances and is re-uploaded at the next power of two when a run outgrows it. A template has a mesh per detail level (`<detailLevels>`); its reference level uploads the first frame the template is drawn, outside the upload budget, and only the other levels are built off the main thread and queue behind the budget, the nearest ready level drawing meanwhile.

Tall or short is decided per def, not per instance: `AssetRegistry::isTallDef` measures the def's mature variant 0, unscaled, against `kShortFloraMaxHeight` (`FloraRouting.h`). Placement stores the answer in `isTallOccluder` and the bake skips exactly the entities that have it set, so the two can't disagree.

The visible-rect gather is padded by `entityCullMarginMeters(AssetRegistry::maxReachMeters())` (`RenderContext.h`): the farthest any non-groundcover template draws from its origin times its def's largest placement scale, never under 2 m (a def with detail levels is measured at its reference level and widened by `kLevelReachMargin`). Statics and dynamic entities are culled by origin against it, so a wide crown whose trunk is outside the view is still gathered.

## Walls and foundations

`ConstructionWorld` is the topology store `ConstructionSystem`, `NavigationSystem`, and `WallCollisionSystem` read, and what the drawing reads too. Walls and foundations are not ECS entities.

- Foundations draw in the ground sub-layer (layer 2), above terrain and below every upright: built floors from the floor views, then `DrawingSystem::renderCommitted` (unbuilt foundations, and the wall graphs with no view), flushed at once.
- Walls are in the Y-sorted stream, built or not: a blueprint wall is a wireframe of the wall it will be, cut into the same strips, and a wall under work stands inside it. One `anchorY` a wall is wrong for a wall at an angle, as it is for a long placed item, so a wall graph's footprint is cut into depth strips by the cutter placed items use (`assets::cutDepthStrips`), each strip an upright anchored at its own southern edge. A colonist north of a wall is covered by its cap and face and one south of it draws over it; inside a room a colonist sorts after the north wall and before the south wall. [Walls with height](./walls-with-height.md), section 8, has the cut, what each strip draws, and how the strips enter the stream.

`DrawingSystem::renderPreview` draws the in-progress feedback after the entities, with the other ghosts. A `Primitives::flush()` before `gameUI->render()` separates the world and UI z-sort domains, so no world primitive sorts above UI whatever its zIndex.

The ground sub-layer's committed geometry (foundation rings, and the centrelines and opening footprints of wall graphs with no view) is cached in world space against `ConstructionWorld::version()` and culled per item to the viewport (`CommittedGeometryCache`, app construction folder), so its cost at rest scales with the construction in view, not with all that is built. `resolveWallBands` runs once per construction change. A foundation's build progress is a per-frame ECS read, and so is the work done on each wall, which the wall views turn into its height.

## Edge cases

- **Canopy vertical extent.** A single base-Y compare is an approximation. It resolves the target case correctly, but where two wide canopies overlap across a large base-Y gap there can be minor ordering artifacts. Accepted.
- **Overlapping/identical bases.** Stable sort keeps a deterministic order.
- **Animated colonists.** They are in the ordered stream, with per-part deformation and the 16-bit index-overflow flush kept.
- **Crate and item.** The deck, far posts, item, near posts order holds after the global sort: it is the ascending order of their strips' keys.
- **Multi-tile objects.** A static has one anchor, the lower edge of its footprint; multi-tile footprint occluders are not built.
- **Sort direction.** +Y is toward the viewer and lower on screen.

## Performance

Framerate is a hard gate: a change to the sort is measured against main on the same machine.

Two cost components:
1. The sort is cheap. The sortable set is the frustum-culled visible occluders and actors, each chunk's stretch already in order and merged pairwise (0.8 ms on the river view at zoom 0.25, as recorded above).
2. The other cost is the tall occluders being outside the baked fast path, the same per-entity work any entity in the stream costs. It is bounded by frustum culling and the far-zoom impostor cutoff.

Levers to hold the budget:
- Keep the un-reordered majority (groundcover ~486k tufts, short flora, terrain, foundations) on untouched fast paths.
- Preserve instanced runs in the sorted stream.
- Not built: if dense forests regress, pull only trees near an actor into the sorted stream while far trees stay baked (near-actor neighborhood via `queryBox` around each visible actor).

Method: frame time, draw calls, and entity and triangle counts at a representative scene and a zoomed-out dense forest, before and after a change. `WorldDepthSort.bench.cpp` times the gather, sort, and merge at 1,000, 10,000, and 34,000 entities.

## Testing & verification

- **Unit tests.** `anchorY` derivation for a static tree, a colonist, and a packaged item matches the canonical bottom-most-world-Y rule; given a set of `anchorY`s, the emitted order is ascending, stable, and deterministic.
- **Walk past a tree.** In world-sim, script a colonist walking a straight north->south line through a single tree; confirm it is occluded by the canopy while its feet are north of the trunk base, and renders in front once south. The check is a scripted walk read off the game, not a pixel comparison.
- **Walk past a wall.** The same check against a built wall: a colonist is covered by the wall while their feet are north of its southern edge and draws over it once south. Scenario 31 (`docs/testing/scenarios/31-wall-look.md`) has the steps.
- **Foundations behind.** A colonist standing on a foundation draws over it, not under it.
- **Dense-forest stress.** Zoom out over a dense forest with several colonists; confirm correct interleaving, no per-frame ordering flicker at rest, and no frame-time regression vs baseline.
- **Fast-path regression.** Terrain, groundcover, and short-flora impostor fade are unchanged by the sort; the regression pass looks at them at several zooms.
- **Nav/collision intact.** The navmesh and wall collision read `ConstructionWorld`, which the drawing reads and never writes: where walls and foundations draw changes neither.

## Not built

Trunk/canopy split sprites, multi-tile footprint occluders, and zoom-scaled depth-band bucketing as the instancing-preserving perf fallback. Each waits on a concrete need or a perf regression. Canopy fade is cut.

## Key files

- `apps/world-sim/scenes/game/GameScene.cpp`: the per-frame pass order.
- `libs/world-view/world/rendering/EntityRenderer.cpp`: where the sorted gather and emit happen.
- `libs/world-view/world/rendering/InstancedEntityRenderer.cpp`: emits one entity, and folds animated colonists in at their sorted position.
- `libs/assets/assets/placement/BakedEntityMesh.cpp` / `BakedChunkRenderer.cpp`: template maxY, and the baked draw that leaves tall occluders out.
- `libs/world-view/world/rendering/DynamicEntityRenderSystem.cpp`: dynamic `anchorY`.
- `libs/assets/assets/placement/SpatialIndex.h`: `PlacedEntity.point`, `anchorRise` (its depth key less its point), `templateId`, `queryBox`; `EntitySprite.h` is the float draw record of a dynamic entity.
- `libs/assets/assets/placement/WorldDepthSort.*`: the gather and merge, with its bench.
- `libs/assets/assets/placement/FloraRouting.h`: `kShortFloraMaxHeight` and the per-def tall rule.
- `scenes/game/world/construction/DrawingSystem.*`: the ground sub-layer's committed pass and the preview. `ConstructionWorld` is the topology `ecs/systems/ConstructionSystem`, `NavigationSystem`, and `WallCollisionSystem` read.
- `libs/world-view/world/rendering/WallViews.*`, `libs/assets/assets/DepthStrips.*`: walls as depth strips in the stream.
- `libs/renderer/primitives/ZSort.bench.cpp`: benchmark reference.
