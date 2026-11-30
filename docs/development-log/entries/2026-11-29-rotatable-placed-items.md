# 2026-11-29 - Rotatable placed items: height at any angle, and the placed assets converted

## Summary

Placed, player-built items (Storage Box, Shelf, Crafting Area, Workbench) used to be one SVG each, drawn upright and forced to a turn of zero. They are now parts assets: a set of footprints with heights in metres, one SVG per drawn face, drawn in a planometric oblique view (the ground plan stays undistorted and turns freely, height moves a point straight up the screen), so an item turns to any angle and still shows its top and its sides. Kevin's brief on 2026-11-20 was "we want the same view style as rimworld, but infinitely rotatable."

The epic covered the salal engine support, the parts asset type and its validation, the item views and depth strips, the draw path, turning while placing, placed items as obstacles with clearance, sight by height, use areas and blocked items, the asset manager's parts views, a hardened loader, vector selection silhouettes, and the conversion of the shipped placed items with the old upright-only code deleted. Epic WOR-1131 (Freely rotatable placed assets: showing height at any angle). Its last slice merged on 2026-11-29. Two follow-ups, WOR-1168 (One item view cache: the placement ghost and pending installs draw from the renderer's views) and WOR-1169 (Item views follow a light or shading config change: rebuild, then swap each slot when its replacement is uploaded), are being built as this entry is written.

## Details

PR numbers are worldsim's unless a repo is named. Test counts in the PR bodies and ticket notes are Debug or RelWithDebInfo counts from the author's machine and are not repeated here.

### Direction and spec (PR 521, merged 2026-11-21)

Several renderings were compared: flat, box, box with affine-mapped side art, multi-part, and stacked slices. Kevin picked the multi-part model: "Parts is perfect. This is better than I expected." The spec went through three independent reviews, three fix passes, and several rounds of his answers before it merged as the plan of record. Its decisions:

- A part is defined once inside its asset and placed many times there (offset and turn per placement). There is no cross-asset part library.
- One SVG file per drawing, so a drawing opens in a vector program without disturbing the asset's own structure or metadata.
- No pixels anywhere: a drawing's viewBox maps onto its face or footprint at any authored scale, the check is aspect ratio, widths and tolerances are in metres, and drawings carry the existing `data-lod` tags. Kevin: "these assets are fully vector. no raster anywhere".
- One height ratio in `assets/config/rendering/view.xml`, shared by everything with height, walls included, and heights are authored in real metres so relative heights stay true. Kevin wanted it lower than the first draft's 0.5 because "it can't look like the station is taller than the walls"; 0.35 is the starting value and is tuned together with wall styling under WOR-740 (Finish buildings: rotated-shape snapping, wall styling, enclosed state). How walls draw their faces stays with that ticket.
- One fixed light, upper left, as config so day and night can drive it later. Side shading comes from it; the art carries no baked directional light.
- Line weights stay constant on skewed faces.
- The collider is the plan shape of the item's tops, the union of the footprints of parts with height, and may be non-convex. Kevin: "the collision should largely just be the TOP". A rug has no height and no collision.
- Turning is Q and E plus press-and-drag, and snapping is on by default and free on request, "just like walls".
- Clearance is "Share and refuse": clearances may overlap, and placement is refused when a body or clearance is violated, when no use area has room, or when it would leave another item with nowhere to stand.
- A blocked station's bills are kept, paused.
- Shadows left the epic. Kevin wanted one soft-edge approach shared with sight cones and wall shadows, so they became WOR-1135 (Shadows: one soft-edge system for placed-item shadows, wall shadows, and sight edges), still in progress.
- Placed items only. Flora does not rotate.

### TestTallBox and collider entities (PRs 525 and 527)

WOR-1140 (Test tall box: a do-nothing tall asset for shadow work) added a 1 m by 1 m by 2 m box to place with the dev tools, replacing the BigRock that had been used for shadow and sight work. A dev-spawned entity was drawn but was no obstacle, because nav, collision, and sight read only the placement executor's chunk index. Kevin said "Yes, wire it now", and WOR-1141 (Spawned and placed entities with a collider block walking, collision, and sight) added `ColliderEntityIndex` in `libs/sim/ecs`, which diffs the ECS against what it holds and feeds nav, the placed-obstacle collision system, and the sight occluder index. No nav or vision code names a kind of thing. It is named for what it holds (colliders) because spawned trees and rocks land in it too.

### Sight by height (PR 531, WOR-1150, S7 Sight by height: eye height constant, heights on placed bodies)

A placed body lower than `kEyeHeightMm` (1600 mm) never casts a sight shadow or adds forest depth; a taller one follows the existing size rule, and a concave ring is opaque. Height comes from a parts item's tallest part, a simple def's `worldHeight`, and procedural defs count as tall so tree trunks stay soft bodies. A BigRock (1.5 m) stopped blocking sight, which Kevin accepted: "big rocks not blocking sight was fine. I just set it that way to test shadows." The rule lives in `libs/sim/vision/SightHeight` and applies at the one collect callback both obstacle sources pass through. Scenario 14's rock steps moved to a spawned TestTallBox. Decided in Kevin's absence, for him to confirm: height is the def's, and a placed entity's scale (0.8 to 1.2) does not count.

### Parts asset type (PR 532, WOR-1145, S2 Parts asset type: parser, validation, one SVG per drawing, union collider)

`assetType` parts in `libs/assets`: part definitions (a rect or n-sided round footprint, bottom, top, colours, a top drawing, side drawings) and placements, authored as XML with an optional script hook that edits the authored data. The collider is the union of placed footprints with height, built by the new `geometry::unionOfFills`, with holes filled and pinches split into separate rings. Validation rules 1 to 11 landed here, among them the proportion check of a drawing against its face, the part-order rule with its cycle check, and the overlap rule: two footprints overlap in plan only if, each shrunk 0.5 mm inward, they still share positive area. That rule was settled after two delta reviews found the first version unreliable in both directions; the reviewer ran 20,000 random flush placements against it with no false overlap. Detail levels come through the `data-lod` pass factored out of the ground SVG reader. Engine art checks link as `salal::svg_build`.

### salal support (salal PR 102, worldsim PR 534, WOR-1144, S1 salal: skewed shape meshes with constant strokes, and index-range instanced draws)

Built in the salal repo, tagged v0.44.0, and adopted here. `AffineTransform2D` (members `a` to `f` in CSS order; Kevin ruled that CSS names outrank the no-single-letter rule), `appendShapeMesh` taking a transform, a non-scaling-stroke vector effect, and a brightness multiplier, and an index range on `drawInstanced`. The transform applies to path vertices before the stroke band is built, which is what keeps line weights constant on a sheared face. PR 534 bumped the pin and put the CSS-names rule into the repo's project instructions and the coding standards. Kevin on merging engine work: "merge as you continue... make sure all code is reviewed before merging".

### Item views (PR 537, WOR-1146, S3 Item views: face mapping, shading, outlines, depth strips, turn cache)

`libs/assets/ItemView`: for each (def, turn quantised to 0.01 degrees) the visible faces by outward normal, the affine face matrix, face art clipped to its face, the fixed-light shading, part outlines in metres (never skewed), the exact pairwise part order, and depth strips. `view.xml` holds every view setting.

How parts are ordered: two parts with disjoint footprints that share a vertical screen line are ordered by which is further south on that line, whatever their heights; two parts that overlap in plan are ordered by height (the higher draws later); the order is a topological sort of those pairs with ties broken by placement order, so it is deterministic.

How depth strips work: the finished triangles are cut into vertical bands of the screen, with a boundary at every collider vertex and further splits so no band is wider than 0.25 m or has a southern edge rising more than 0.1 m, and each band's interval of the collider is its own strip with its own anchor for the Y-sort against colonists and other items. Strips are stored in ascending anchor order with contiguous index ranges. The strip merge rule gained a condition during the build because the literal rule gave 7 and 30 strips for the stool and bench against the 8 and 31 quoted in the spec.

Decided in Kevin's absence, for him to confirm: a face narrower than `faceDetailMinWidthMeters` shows its drawing's average colour as a shaded plain rectangle (one sentence in the spec, easy to revert). The merge shipped with a known defect, thin outline slivers in the sandbox turntable, fixed in PR 539.

### Sandbox turntable (PR 539, WOR-1164, S3b Sandbox turntable: a demo workbench as a parts asset, shown at any turn)

Added to the plan between S3 and S4 so the first in-engine picture of a rotatable item existed before the larger draw-path work. The demo Workbench (carcass, worktop, vise, toolbox; 12 drawings) lives in `assets/sandbox/items`, which the game never loads, and a ui-sandbox scene shows it at any turn with a 24-view sheet. The scene found the slivers: a part's outline widened by the outline pad reached into a neighbouring band an earlier strip had already drawn, so a lower part's outline painted over a higher part's top. The fix changed the strip rule: the outline's overflow past a footprint's end is clipped into the neighbouring band as its own piece, strips never overlap on screen, and two intervals of a band join into one strip wherever their facing edges are closer than the outline's whole width across the gap (found from a hairline at 260 degrees where the vise overhangs the worktop). A 360 degree on-screen sweep of 96 stops checked the final build. Trying to test rule 12's non-finite branch crashed the loader, which became WOR-1166.

### Draw path (PRs 541 and 543, WOR-1147, S4 Draw path: item strips as GPU index ranges through the run planner, with detail levels)

First half, PR 541: a parts entity's `ecs::Rotation` is a turn; one stream record per strip carries a pointer to the registry's kept strip layout and the strip index; views keyed (template, turn, level) are uploaded to the GPU once and drawn as index ranges through `RunPlanner`, with consecutive strips of one view merged into one ranged `drawInstanced`. The colonist draw path was left untouched because another piece of work owned it. Six boxes at six turns drew with 9 item draws. `TestPartsBox`, a `turn=` parameter on `/api/dev/spawn`, and scenario 25 came with it.

Second half, PR 543: one `LevelBuilder` for template levels and item views, detail levels for views, selection of turned items (a hit test on the view's hit region, the outline cut into pieces per strip by vector geometry and joined unless an upright sorts between them), picks ranked by the depth each candidate draws at, a first-frame view build on a task pool, and release of views and layouts when nothing asks for them. A late review found a pick regression (a crate drawn in front of a placed item was not picked), fixed and re-read. Perf was recorded as counts only because the machine read busy; the nightly batch times main. The ghost's separate view cache and config-driven rebuild were left for WOR-1168 and WOR-1169.

### Turning when placing (PR 542, WOR-1148, S5 Turning when placing: rotation convention, Q/E and drag, snapping, ghost)

`ecs::Rotation` is pinned as clockwise on screen with the front down at zero; the forced zero in `DynamicEntityRenderSystem` and `PlacementSystem::spawnEntity` is gone, and the turn travels through packaged install targets and relocation. Q and E step to the previous or next stop; press and drag turns the front toward the pointer; the drag starts past the double-click distance. Snapping, first that applies: the turn snaps to a wall face or foundation edge (or one of its quarter turns) within 2 m when it is within 7.5 degrees, otherwise to the nearest 15 degree step. Alt drops both and turns by 1 degree under Q and E. The 15 degree step applies regardless of the Angle steps setting, which starts off and is a helper for the freeform drawing tools; an item has no grid, so an unsnapped turn would be the stray-angle mistake the grid exists to prevent. The position then slides flush against a wall face or another item's reserved edge it is square to, and that slide stays under Alt, as the wall tools keep their snaps. The 15 degree step, 2 m range, 7.5 degree window, 1 degree Alt step, and the drag threshold are the spec writer's values as built and Kevin has not ruled on them. The Alt steps could not be run on screen because injected input has no modifier keys; unit tests cover them.

### Obstacles and clearance (PR 545, WOR-1149, S6 Placed item obstacles: rotation, pending targets, clearance, wall band test)

Parts colliders (several rings, concave) reach nav, collision, and sight through `ColliderEntityIndex` at the item's turn, whole or not at all. `PlacedItemIndex`, owned by `ecs::PlacedItemSystem` after nav, is the placement-only index: bodies, reserved regions (collider plus clearance), pending install and relocation targets, and a revision. Pending targets are never in nav. Clearance is "share and refuse": two clearances may overlap, two bodies may not, and a clearance may not cover another item's body. Placement is refused with the reason on the ghost, in order: "Overlaps an item", "A wall is in the way", "Not buildable ground", unexplored ground, "Too close". The wall tool tests its full band against items and their clearance, and a new item against a wall's band, both ways, against the offsetter's real outlines, acute joints included. Two shapes meet only when they share ground deeper than 2 mm, so a box flush against another or backed onto a wall touches without meeting; that test runs in micrometres because `geometry::ringsInteriorOverlap` misses slivers up to about 2 mm in millimetres. PR 542's interim entity walk and timer were deleted, and the new `/api/dev/package` verb lets the pending-target cases be exercised. The author's choice to derive `PlacedItemIndex` from the ECS each frame, where the spec has it fed by events, was judged in review and the spec was not updated.

### Asset manager parts views (PR 546, WOR-1152, S9 Asset manager: parts preview at any turn, with use area and clearance overlays)

The asset manager previews a parts item at any turn (step buttons, a degrees entry, Left and Right), shows a 24-view sheet and a detail level picker opening at the finest level, lists each drawing with its proportion check, lists validation issues by part, and lists areas with each shape's source (rect, circle, around, margin, drawing file). Overlays with toggles that double as the legend show use areas (blue, filled), clearance (hatched in vector lines), footprints, the collider, and depth strips, all following the turn. Overlay geometry is `assets::itemOverlays`, and the drawing is shared in `libs/world-view` (`ItemViewDrawing`) by the asset manager, the sandbox turntable, and the placement ghost, whose own drawing was deleted. The ghost shows the same overlays, pending installs included, with the refusal label on a plate. Kevin's requirement, "in our asset viewer app, we'll need to see them visually", is what this slice answers. A World and Sandbox source switch was added, and a parts def now reads PARTS, not PROCEDURAL. Decided in Kevin's absence, for him to confirm: use areas are blue because green is reserved for severity. The per-part list the spec describes was not built (WOR-1173).

### Vector selection silhouettes (PR 547, WOR-1170, Selection silhouettes without a pixel mask: compute them as vector unions)

`geometry::silhouetteOfTriangles` painted triangles into a temporary 256-cell mask and traced it back to rings. Kevin asked whether a transient mask breaks the no-raster rule and answered "It goes, tonight". Mesh uprights are now a union of their triangles (`geometry::unionOfFills`, with vector closing and simplification so outlines look as before) and parts items are a union of padded projected prisms, analytic and with no second mesh build. The mask code and its 256 constant are deleted, and the hit region now contains the outline.

The cost took three tries. A tree silhouette cost 3 to 5.6 times the mask (an oak at maturity 32 ms against 140 ms, RelWithDebInfo, machine busy), so first the decision, made in Kevin's absence, was to build tree silhouettes at load on the prewarm's task pool (about 450 ms more loading). CI then failed on both platforms with `assets-tests` hitting ctest's 300 s timeout, because every registry load, including the 49 call sites in the tests, built 59 silhouettes in a Debug build (15 prewarms at 18.4 to 53.5 s each). Making it a separate step only the game asks for fixed the tests but left the game's own Debug load about 200 s longer on a busy machine. The final design, decided in Kevin's absence and for him to confirm: silhouettes are built on one background thread started after the game scene's first frame (placed templates first), following the `LevelBuilder` pattern with generation-tagged results, joined before any clear or destruction, and a stop token between templates; `getSilhouette` builds on the calling thread when a template is not ready. Asset load is unchanged, and a Debug click on a tree not yet built can stall up to about 10 s. Not chosen: trees only, a Debug-only switch in the load path, a sweep-line union (a large new geometry component), accepting the Debug cost.

### Loader hardening (PR 548, WOR-1166, Asset loader crashes on a parts drawing whose mapped geometry passes the float limit)

The crash: a drawing with viewBox `0 0 1e-37 1e-37` around a 1e10 rect on a 1 m face scales by 1e37, vertices go to infinity, and salal's fill tessellator access-violates, reached from `loadDrawings` through the average-colour step. A bad or hostile asset has to fail validation with a message, because mods will load through this path. Validation rule 13 now covers:

- every XML and script length finite and within 100 m of zero
- a part with height at least 1 mm tall
- a viewBox unit mapping to between a micrometre and 100 m
- a drawing read as NanoSVG reads it, before salal flattens it, and refused for a non-finite point, a point more than 100 m past what it covers, an over-wide stroke, or curves flattening past 65,535 points
- a nested `svg` element refused
- SVG nesting capped at 128 for every SVG reader
- gradient transforms finite and bounded

Lua values are checked for type and range, there is one number grammar and one viewBox parser, and messages carry units, limits, and how many uses share the problem. A real bug turned up on the way: `mapped()` subtracted the viewBox origin twice, so a viewBox not at 0 0 drew offset (no shipped drawing had one). Rule 12's non-finite branch was deleted as unreachable. `LodSvg.cpp` compiles its own NanoSVG copy in an anonymous namespace because salal's is not exported. Decided in Kevin's absence, for him to confirm: the part length limit is 100 m, down from the first draft's 1000 m, because a placed item is furniture or a workstation and the smaller bound cuts worst-case layout work tenfold; the reason is written into the spec.

### Use areas and blocked items (PR 551, WOR-1151, S8 Use areas and blocked items: where an item is used from, and nowhere to stand)

Kevin's requirement: one or many defined areas an item is used from, "a storage box would essentially just have a circle around it, but the smelter could only be used right in front of it", usable while one colonist collider fits, then a marker, an info panel note, a toast, and all orders and use blocked from the task list. Use areas are shapes from the def XML (around within a distance, circle at a point, rectangle) or a drawn SVG, they turn with the item, and the default is all around within 0.7 m.

One room test, `assets::standingRegion`, runs at validation (rule 11), at placement, and afterwards: the area minus water, walls, and every collider, eroded by the largest colonist radius (0.3 m), in exact micrometre geometry through `geometry::regionOfFills`. It replaced an older square search. Stand points come from `NavigationSystem::standPointIn`, nearest by straight line within the colonist's own nav component. A new goal status, `GoalStatus::NowhereToStand`, is set by the crafting and storage goal systems.

How a blocked item behaves: an item with no room for one colonist is blocked. It shows a badge above it, an info panel note, one toast on the change into blocked, and a task row reading "Blocked: nowhere to stand"; the crafting dialog's Add is disabled; its bills are kept and paused, and resume when room returns. A colonist heading there drops the task, and a started non-interruptable craft finishes first. A blocked box is no source for hauling, but its contents still count as colony stock. The ghost refuses with "No room to use it" (the room test), "Use area unexplored", and "Blocks another item" (a new item that would leave another with nowhere to stand). Flat items are now in `PlacedItemIndex`, which reads straight from the ECS.

Decided in Kevin's absence, for him to confirm: a new order on a blocked station is refused with a toast and Add is disabled; "reachable" means walkable ground in the colonist's own nav component; the 0.7 m default; the standing disc is a 16-sided polygon, so room is conservative (up to 6 mm less than a true disc, 11 mm on chorded runs). Three independent reviews produced a 20-item fix pass. Among the must-fixes, an obstacle whose ring surrounded the whole use area was not subtracted, a stand point could land on unseen ground, and a hang of minutes after far camera jumps with a ghost active (156 jumps later it did not reproduce). The edits to the query evaluator and chain runner are listed in the PR for whoever migrates colonist behaviours to queries and chains, since four of the nowhere-to-stand skips sit in hand-written code that migration deletes.

### Rule 12 out of the game load (PR 554, WOR-1165, Parts validation at load is slow: rule 12 runs in the asset tools and CI, not at game load)

Rule 12 (every view of a def, at 24 turns and the finest level, stays under the view vertex limit) cost 85 ms a def in Debug, so 100 parts defs would add about 8.5 s to every load and every asset manager Reload. A first attempt, PR 552, is described below. What merged: `assets::AssetChecks {Game, Authoring}` is a required load parameter with no default and no global. The game and ui-sandbox load with `Game`, which runs every rule but 12; the asset manager (load and Reload) and `asset-cli validate` load with `Authoring`; and an `assets-tests` case runs rule 12 over every shipped parts def in CI. At run time `buildItemMesh` refuses a view past the limit and logs the def, turn, and level once, each caller draws nothing for that view, and the item's other turns still draw. A mod author sees rule 12 in the asset manager, and a game loading a mod that breaks it reports it when the view is first built. Decided in Kevin's absence, for him to confirm: the check is strong but not a proof, since sliver art lined up across strip edges can pass it and still be refused in a game. The same PR cut the 104 s parts-overlap test to a third (same 1,947,582 pairs checked) and raised the `assets-tests` timeout from 300 s to 900 s after it timed out on Windows.

### Placed assets converted, upright-only path deleted (PR 557, WOR-1153, S10 Convert the placed assets to parts and delete the upright-only code)

Kevin's direction: convert all four items, with simple art drawn for the purpose that he will restyle later, and delete the old code path. Then, on 2026-11-29: "Should just be "Storage Box" "Shelf" and "Crafting Area" let's move to using real names for things and getting their details right". Storage Box, Shelf, Crafting Area, and TestTallBox are parts assets; BasicBox, BasicShelf, and CraftingSpot are renamed all the way through (defNames `StorageBox`, `Shelf`, `CraftingArea`, with folders, recipes, tests, scenarios, and docs, and no aliases); recipes take the name of their product.

- Storage Box: 0.8 x 0.5 x 0.5 m (a 0.47 m body under a 3 cm lid), used from all round, blocks walking.
- Shelf: 1.0 x 0.4 x 1.5 m (the construction config has no wall height to match, so the height depends on WOR-740), used from the front.
- Crafting Area: Kevin, "Crafting area is mostly just a circle on the ground, drawn in dirt. Maybe with a small stone. Since it requires no materials to make", then "Stone won't block anything. Just a visual of a stone tool of sorts. Maybe a stick visual as well. You choose." It is one flat 1.5 m round with a scratched ring, a stone chopper, and a stick, no collider, no rim, used and cleared by its whole circle.
- TestTallBox: 1.2 m square, for margin over the opaque-diameter threshold.
- The Workbench demo stays in `assets/sandbox`.

Deleted: `uprightInstance`, `collisionOutlineAt`, the non-parts branch of `PlacementSystem::outlinesAt`, `PlacementSystem::isFurniture`, the ghost's template fallback, the old single SVGs, and the "placed item that doesn't turn" branches.

Validation rule 14: a def that is a placed, player-built item (a station, storage, or anything in the Furniture category) must be a parts def, and any other type is a load error naming the def. Placement takes only a parts def, so the build menu, relocation, and a crafted crate's install target refuse anything else, and the dev spawn refuses a placed item with no parts by name. Before this, such a def loaded and half-worked silently.

Flat footprints follow the same ground, explored, body, and wall rules as bodies, tested on the footprint and not the pivot, and two items' flat footprints may not overlap, so Crafting Areas cannot stack.

`outline="none"` on a `<part>` draws that part with no part outline, as CSS's `outline: none` does, for a mark that should read as drawn on the ground. Its footprint, collider, and selection silhouette are unchanged. The Crafting Area is its first user.

Player-facing names read the def's `<label>` through one lookup, `AssetRegistry::labelOf` (and `RecipeRegistry::labelOf` for recipes), which the info panel titles, the crafting dialog (title, inputs, the produces line, and the queue), the storage dialog, station panel job lines, colonist gear and task lines, the task list, toasts, and the activity text all use. The dialog titles used to be built by camel-splitting the defName. `docs/technical/asset-system/naming.md` is the naming guide: display name rules, the defName as the display name with spaces removed (letters and digits only), no type prefixes, files and folders, test assets, and units. Kevin: "You pick the naming strategy that will align with many thousands of items and other games in the space". The strategy follows Factorio's item names and Minecraft's ids, with RimWorld's defName and label split. The guide states only what the loader does today. Kevin also asked about folder names as namespaces one deep, as behaviours and chains already use ("human/eating"); the registry keys defs by bare defName today, so that rule enters the guide with WOR-1195 (Asset ids follow the naming guide: folder/Name ids in the registry, prefixes and placeholder names renamed).

Three independent reviews found no must-fix in the C++, and a fix batch followed. Scenario 14 steps 16 to 24 were rewritten for the centred box and re-run, and scenario 25 steps 88 to 105 cover the Storage Box, Shelf, and Crafting Area.

The on-screen pass found three things. Raw names showed in the info panel title and the crafting dialog's produces line, fixed in the same PR by the label lookup. Fill-tessellation warnings appeared whenever the items were ghosted or placed, caused by 20 `<line>` elements with no fill attribute in the new drawings, which NanoSVG gives the default fill; fixed with `fill="none"`, and the sandbox Workbench has the same pattern (WOR-1202, Sandbox Workbench drawings: 24 unfilled line elements warn at tessellation). A hauling loop on a failed deposit of an axe showed up in code this PR does not touch (WOR-1197, Hauling a loose axe to a Shelf loops on "Deposit failed: AxePrimitive not in inventory").

## Decisions made while the owner was away

These were decided in Kevin's absence, for him to confirm or reverse. Each is recorded on its ticket.

- WOR-1153 (S10 Convert the placed assets to parts and delete the upright-only code): a box blocks walking once it has a body (before the conversion a colonist walked straight through a box; after it, a colonist walks round one, and the on-screen pass saw him go round the west side of a box turned 45 degrees).
- WOR-1153: the naming strategy (Kevin said "You pick"): defName is the display name with spaces removed, no type prefixes, qualifier first and head noun last, a recipe takes its product's name. The defNames StorageBox, Shelf, and CraftingArea follow from it.
- WOR-1153: Crafting Area has no rim and no solid fill, with the scratched ring as the main mark and `outline="none"` on the part. Kevin was asked whether to drop the rim and had not answered; it was done on the recommendation, in its own commit. The stick beside the stone was his "You choose".
- WOR-1153: Storage Box is used from all round, per the design spec's quote of Kevin about a circle; the first brief said front, which was wrong. Shelf stays front-only.
- WOR-1153: a front clearance is as deep as its use area (Shelf, Workbench), so a wall at the edge cannot leave zero standing room. Flat footprints may not overlap. Flat footprints are held to the body rules against other items' bodies and against walls: a flat footprint over a box or across a wall band is refused, and a box onto a flat footprint. A placed player-built def with no parts is a load error. Storage Box and Shelf dimensions, TestTallBox at 1.2 m square.
- WOR-1151 (S8 Use areas and blocked items: where an item is used from, and nowhere to stand): a new order on a blocked station is refused with a toast and Add disabled; reachable means walkable ground in the colonist's own nav component; default use area 0.7 m; a 16-sided standing disc. The spec writer's defaults of bills kept and paused, and reachable meaning walkable ground in general, were also not confirmed by Kevin before the build.
- WOR-1170 (Selection silhouettes without a pixel mask: compute them as vector unions): silhouettes are built on one background thread after the first frame and never block load. It replaced two earlier choices made the same way (build trees at load, then a separate game-only step), for the reasons in the slice above.
- WOR-1165 (Parts validation at load is slow: rule 12 runs in the asset tools and CI, not at game load): the ticket was retargeted after PR 552's measurements, so rule 12 leaves the game load, with the runtime guard on view builds as the game's safety.
- WOR-1166 (Asset loader crashes on a parts drawing whose mapped geometry passes the float limit): the part length limit is 100 m, not 1000 m.
- WOR-1152 (S9 Asset manager: parts preview at any turn, with use area and clearance overlays): use areas are blue because green is reserved for severity.
- WOR-1150 (S7 Sight by height: eye height constant, heights on placed bodies): a body's height for sight is its def's, and placement scale does not count. Kept as built because one kind of rock behaving two ways would confuse. Changing it is a one-function edit in `SightHeight` plus deciding at gather time.
- WOR-1146 (S3 Item views: face mapping, shading, outlines, depth strips, turn cache): a narrow face shows its drawing's average colour.
- WOR-1164 (S3b Sandbox turntable: a demo workbench as a parts asset, shown at any turn): added to the plan between S3 and S4 so an in-engine picture existed early. Not Kevin's request in so many words.
- WOR-1148 (S5 Turning when placing: rotation convention, Q/E and drag, snapping, ghost): the 15 degree step, 2 m snap range, 7.5 degree catch window, Alt step of 1 degree, and drag threshold are the spec writer's values, built as written and not confirmed. The 0.7 m default use area and the shading wrap default of 0 are in the same position.

What Kevin himself decided before leaving, for the overnight build, on 2026-11-21: convert all four placed items, build the vector silhouettes ("It goes, tonight"), build all of use areas ("Build all of it", against the query and chain structure on main, merging main often), and then file the follow-ups WOR-1165, WOR-1166, WOR-1168, WOR-1169 and stop.

## Closed without merging

PR 552 (Parts items: tessellate each drawing once, WOR-1165) was closed unmerged on 2026-11-29, branch kept. It tessellated each drawing's fill once at load and replayed salal's `appendShapeMesh` fill step inside the game, and it let each strip piece visit only the triangles that could reach it. Its output was bit-identical to main, but the gain was 13 to 20 percent of a rule 12 pass, measured under load (tessellation was about an eighth of a pass, the band clip over half, and the rest is the size of the output: 1,125 source triangles become 5,058 at 45 degrees). A hundred parts defs would still take about 2.9 s optimised and about 21 s in Debug at every load, and the price was a second copy of an engine function guarded by an equality test with no gradient, vertex-limit, or failed-tessellation case. Its comment: "Not merging this. The gain is 13 to 20 percent of a rule 12 pass, measured under load, and it costs a second copy of the engine's fill step inside the game that the equality test only partly guards." Rule 12 moved to the asset tools and CI instead (PR 554). Not chosen: an engine API returning a reusable tessellated fill (right home for a cache, but two-repo work for about 12 percent), a vertex-counting clipper, caching the verdict by content hash. PR 554's author planned to re-measure the band-clip change on its own and drop it if not clearly above noise; the sources do not say what that measurement found.

## Follow-up tickets

In progress as this entry is written:

- WOR-1168 (One item view cache: the placement ghost and pending installs draw from the renderer's views): the ghost keeps its own (def, turn, level) map where the spec says one cache.
- WOR-1169 (Item views follow a light or shading config change: rebuild, then swap each slot when its replacement is uploaded): needed to tune the side shading look without a restart.
- WOR-1135 (Shadows: one soft-edge system for placed-item shadows, wall shadows, and sight edges): the shadows split out of this epic.

Filed and ready:

- WOR-1173 (Asset manager: the per-part list for a parts asset): spec section 16's list of footprints, heights, placements, and faces, not built in PR 546.
- WOR-1171 (Re-targeting a crate a colonist is already carrying installs it at the old spot): predates PR 542.
- WOR-1174 (Wall tool: cache the world's wall segments and graphs while drawing): they rebuild on every pointer move.
- WOR-1176 (Asset manager: a search that matches nothing leaves a zero-size layout): one ui lint violation.
- WOR-1177 (A selected colonist's outline and click area follow his rest pose, not his walk pose): for whoever owns colonist work.
- WOR-1159 (Asset Lua scripts have no instruction limit: an infinite loop hangs asset loading).
- WOR-1178 (Parts loader: no caps on counts or work): a mod file can hang it or exhaust memory.
- WOR-1179 (Lua asset scripts: the sandbox leaves load and string.dump and accepts precompiled bytecode).
- WOR-1180 (Asset loading: ordinary SVG assets reach the tessellator unchecked, and file names are only checked lexically).
- WOR-1183 (Moving a box: a click on the target right after the Move button does nothing, and the move is lost).
- WOR-1184 (Entity info panel: stays open on a removed entity, and station panels show raw def and recipe names).
- WOR-1194 (assets-tests: two runs at once collide on TempAssetFolder's temp folder name).
- WOR-1195 (Asset ids follow the naming guide: folder/Name ids in the registry, prefixes and placeholder names renamed).
- WOR-1196 (A placed storage container accepts every category, not the ones its definition lists).
- WOR-1197 (Hauling a loose axe to a Shelf loops on "Deposit failed: AxePrimitive not in inventory").
- WOR-1201 (Crafting dialog shows the Storage Box's work time as "~0 seconds" for a work amount of 90).
- WOR-1202 (Sandbox Workbench drawings: 24 unfilled line elements warn at tessellation).

Also filed against the engine: SAL-186 (appendShapeMesh access-violates on a non-finite vertex), from the adversarial review of PR 548, and SAL-187 (one NanoSVG definition, count-before-flatten, and a tessellator intersection cap), filed because salal does not export its NanoSVG, which is why `LodSvg.cpp` carries its own copy.

## Related documentation

- [Rotatable placed items: technical design](../../technical/rendering/rotatable-placed-items.md): the spec
- [Rotatable placed items: design](../../design/game-systems/world/rotatable-placed-items.md): the player-facing design and the art contract
- [Naming things](../../technical/asset-system/naming.md): display names, defNames, files and folders
- [Sight softening](../../technical/sight-softening.md): the height rule for sight
- [Scenario 25: rotatable items](../../testing/scenarios/25-rotatable-items.md)
- [Scenario 14: player visibility](../../testing/scenarios/14-player-visibility.md): rock steps moved to TestTallBox, steps 16 to 24 rewritten for the centred box
- [Scenario 06: asset manager browse](../../testing/scenarios/06-asset-manager-browse.md): the parts section
- [Scenario 02: stock box with wood](../../testing/scenarios/02-stock-box-with-wood.md)

## Next steps

- Kevin to confirm or reverse the decisions listed above, and to judge the side shading look (ambient, diffuse, elevation, height ratio), which WOR-1169 exists to tune without a restart.
- WOR-1131's height ratio of 0.35 is tuned with wall styling under WOR-740, and the Shelf's height waits on the same ticket.
- Not done in PR 551: distinct stand points for two colonists at one use area; choosing the side of a wall; re-judging runs on every sight change for items whose room reaches unseen ground (about 0.56 ms each, unmeasured in play); "Use area unexplored" can show at a blocked face on the mesh edge where exploring cannot help; float against double rounding about 4 km from the origin.
- Not covered on screen in PR 557: scenario 02 steps 3 to 10, scenario 14 step 21, and storing into a box boxed in on three sides.
- Not done in PR 546: overlay colours and widths as config keys (spec 14.4), "Blocks another item" drawing the other item's use areas, and the per-part list (WOR-1173).
- Perf was recorded as counts only in PRs 541 and 543 because the machine read busy; the nightly batch times main.
- A possible follow-up for whoever owns colonist rendering, recorded on the epic and not part of it: routing animated colonists through `RunPlanner`, which the spec writer said would also help flora.
