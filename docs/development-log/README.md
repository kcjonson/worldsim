# Development Log

This directory contains detailed records of implementation work, organized as individual entry files.

---

## How to Use This Log

### Reading Entries
Each entry is a separate file in `entries/` named by date and topic:
- `YYYY-MM-DD-topic-name.md`

Entries are listed below in reverse chronological order (newest first).

### Adding New Entries

When completing significant work:

1. **Create a new entry file** in `entries/`:
   ```
   entries/2025-01-15-feature-name.md
   ```

2. **Use this template:**
   ```markdown
   # [Date] - [Title]
   
   ## Summary
   Brief description of what was accomplished.
   
   ## Details
   - What was built/changed
   - Technical decisions made
   - Files created/modified
   
   ## Related Documentation
   - Links to specs created/updated
   - Links to relevant technical docs
   
   ## Next Steps
   What should happen next (if applicable)
   ```

3. **Add entry to this index** (below, newest first)

4. **Update the Specboard item** with the outcome

### What Goes Here vs. Other Docs

| Content Type | Location |
|--------------|----------|
| **What was built** (historical record) | Development log entries |
| **How something works** (current design) | Technical docs |
| **What to build** (requirements) | Design docs |
| **Current project state** | Specboard (board: Worldsim) |

Development log entries are **immutable history**. Don't update old entries — create new ones if things change.

---

## Entry Index

### 2027

#### January 2027

- [2027-01-01 - Colonists till a field](./entries/2027-01-01-colonists-till.md)
- [2027-01-01 - The look of a crop](./entries/2027-01-01-look-of-a-crop.md)
- [2027-01-01 - The look of tilled ground](./entries/2027-01-01-look-of-tilled-ground.md)
- [2027-01-01 - Strips a colonist can choose and claim](./entries/2027-01-01-field-strips.md)

### 2026

#### December 2026

- [2026-12-28 - Worked ground, and the strips a field is cut into](./entries/2026-12-28-worked-ground.md)
- [2026-12-27 - Loads of several kinds of goods](./entries/2026-12-27-mixed-loads.md)
- [2026-12-27 - The storage container panel and dialog, redesigned](./entries/2026-12-27-storage-container-redesign.md)
- [2026-12-26 - Owned things are hauled to storage](./entries/2026-12-26-owned-storage.md)
- [2026-12-26 - Storage container UI spec](./entries/2026-12-26-storage-container-ui-spec.md)
- [2026-12-26 - The Outfits screen](./entries/2026-12-26-outfits-screen.md)
- [2026-12-25 - The game plays on a round planet](./entries/2026-12-25-round-planet.md)
- [2026-12-23 - The measured way of making cloth, deleted](./entries/2026-12-23-measured-cloth-deleted.md)
- [2026-12-23 - Recipes that take any one cloth](./entries/2026-12-23-recipe-groups.md)
- [2026-12-23 - Colonists choose their clothes](./entries/2026-12-23-colonists-choose-clothes.md)
- [2026-12-23 - The Conditions screen](./entries/2026-12-23-conditions-screen.md)
- [2026-12-23 - Equipped tab: clothing slots and an assigned outfit](./entries/2026-12-23-equipped-tab.md)
- [2026-12-23 - The shipped garments, redrawn](./entries/2026-12-23-redrawn-garments.md)
- [2026-12-23 - Colonists change clothes](./entries/2026-12-23-colonists-change-clothes.md)
- [2026-12-23 - Outfits, conditions, and choosing clothes by weight](./entries/2026-12-23-outfit-rules.md)
- [2026-12-23 - Clothing slots and the tree of garment types](./entries/2026-12-23-clothing-slots.md)
- [2026-12-23 - Crowds of colonists at a close zoom](./entries/2026-12-23-figure-crowds.md)
- [2026-12-23 - Hovers, search, and filters in the work table](./entries/2026-12-23-work-table-search.md)
- [2026-12-23 - Colonists go and get the tool their work needs](./entries/2026-12-23-fetching-tools.md)
- [2026-12-23 - The work table's numbers](./entries/2026-12-23-work-table-numbers.md)
- [2026-12-23 - A garment by itself: on the ground and in the asset manager](./entries/2026-12-23-garment-alone.md)
- [2026-12-23 - The next craft on offer at once, and storage jobs that wait](./entries/2026-12-23-work-on-offer-and-waiting.md)
- [2026-12-23 - Work rows: open work, hours done, and why a row isn't moving](./entries/2026-12-23-work-row-stats.md)
- [2026-12-23 - Helmets, caps, and headbands drawn on the head](./entries/2026-12-23-head-slot.md)
- [2026-12-23 - A garment's material decides its colour](./entries/2026-12-23-garment-materials.md)
- [2026-12-23 - Hanging cloth: skirts, coat bottoms, and tails](./entries/2026-12-23-hanging-cloth.md)
- [2026-12-23 - Beds have owners, or are set communal](./entries/2026-12-23-bed-owners.md)
- [2026-12-23 - Owners: nobody uses or moves somebody else's things](./entries/2026-12-23-owners.md)
- [2026-12-23 - Garments are things](./entries/2026-12-23-garments-are-things.md)
- [2026-12-23 - Game start spec: scenarios, crew, story scenes, landing, and tutorial](./entries/2026-12-23-game-start-spec.md)
- [2026-12-22 - Cutting without hauling](./entries/2026-12-22-cut-and-leave.md)
- [2026-12-22 - Garments drawn on slots: body, arms, hands, legs, and feet](./entries/2026-12-22-garments-on-slots.md)
- [2026-12-22 - Items that are their own thing](./entries/2026-12-22-items-that-are-their-own-thing.md)
- [2026-12-22 - A loom that weaves cloth](./entries/2026-12-22-loom-and-cloth.md)
- [2026-12-22 - Outfits: the rules that work out what someone should wear](./entries/2026-12-22-outfit-rules.md)
- [2026-12-22 - Clothing: places and layers](./entries/2026-12-22-clothing-places-layers.md)
- [2026-12-22 - Skeleton colonists: six changes from the review](./entries/2026-12-22-colonist-review-changes.md)
- [2026-12-22 - Skeleton colonists seen from the front](./entries/2026-12-22-figure-front-view.md)
- [2026-12-22 - Finish buildings: turned shapes, clean joins, and rooms that read as indoors](./entries/2026-12-22-finish-buildings.md)
- [2026-12-22 - Skeleton colonists, stage 8: the figure preview, and the colonist in his Gear tab](./entries/2026-12-22-figure-preview.md)
- [2026-12-22 - Skeleton colonists, stage 7: carrying, and a crate that shows its item](./entries/2026-12-22-colonist-carrying.md)
- [2026-12-22 - Work priorities in the sim](./entries/2026-12-22-work-priorities.md)
- [2026-12-22 - A storage minimum is refilled to, not held back](./entries/2026-12-22-storage-minimum-restocks.md)
- [2026-12-22 - The work table's rows](./entries/2026-12-22-work-table-rows.md)
- [2026-12-22 - Colonists weigh a source by the whole trip](./entries/2026-12-22-weigh-sources.md)
- [2026-12-22 - Closed rooms are a step darker](./entries/2026-12-22-enclosed-room-shade.md)
- [2026-12-22 - Skeleton colonists, stage 6: moods as posture](./entries/2026-12-22-colonist-moods.md)
- [2026-12-22 - Skeleton colonists, stage 5: hair styles and beards](./entries/2026-12-22-colonist-hair.md)
- [2026-12-22 - Skeleton colonists, stage 4: sitting on chairs](./entries/2026-12-22-colonists-sit.md)
- [2026-12-21 - Skeleton colonists, stage 3: garments and outfits](./entries/2026-12-21-colonist-garments.md)
- [2026-12-21 - Skeleton colonists, stage 2: every colonist his own body](./entries/2026-12-21-colonist-bodies.md)
- [2026-12-21 - World coordinates migration, steps 1 to 18: world points, the planet's main sheet, and holds](./entries/2026-12-21-world-coordinates-migration.md)
- [2026-12-19 - Skeleton colonists, stage 1: a colonist drawn from a skeleton, and the old art removed](./entries/2026-12-19-skeleton-colonists.md)
- [2026-12-19 - Colony orders, the build: marks, badges, order tools, region clears, and hunting](./entries/2026-12-19-colony-orders-build.md)
- [2026-12-19 - Colony orders spec](./entries/2026-12-19-colony-orders-spec.md)
- [2026-12-13 - Behavior data migration: everything a colonist does on purpose is data](./entries/2026-12-13-behavior-data-migration.md)
- [2026-12-13 - Planet orbit and seasons: the sim and data model (WOR-50)](./entries/2026-12-13-planet-orbit-and-seasons.md)
- [2026-12-13 - Walls with height: the build](./entries/2026-12-13-walls-with-height-build.md)
- [2026-12-11 - Game clock spec](./entries/2026-12-11-game-clock-spec.md)

#### November 2026

- [2026-11-30 - Wall look: walls with height](./entries/2026-11-30-wall-height-look.md)
- [2026-11-30 - Farming spec: fields, crops as stands, seeds, the scheduler, and the soil, water, and weather stubs](./entries/2026-11-30-farming-spec.md)
- [2026-11-29 - Rotatable placed items: height at any angle, and the placed assets converted](./entries/2026-11-29-rotatable-placed-items.md)
- [2026-11-20 - Landing sites: suggested spots on the globe, and a landing beside its water](./entries/2026-11-20-landing-sites.md)
- [2026-11-19 - Sight softening: soft edges, faint trunk shadows, forest depth](./entries/2026-11-19-sight-softening.md)
- [2026-11-17 - Colonist thoughts and mood: the foundation, and strict config loading](./entries/2026-11-17-colonist-thoughts-and-mood-foundation.md)
- [2026-11-17 - Drawing tools redesign: Rectangle, Freeform, helpers, and the key guide (WOR-741)](./entries/2026-11-17-drawing-tools-redesign.md)
- [2026-11-16 - Interface scaling: the ui scales from the window, with an Interface size setting](./entries/2026-11-16-interface-scaling.md)
- [2026-11-13 - Player visibility: unseen ground black, seen ground tinted](./entries/2026-11-13-player-visibility.md)
- [2026-11-13 - Task claims close-out (WOR-820, WOR-811, WOR-634)](./entries/2026-11-13-task-claims-close-out.md)
- [2026-11-13 - UI spec alignment: closed against salal, with the last GL state reads removed](./entries/2026-11-13-ui-spec-alignment-closeout.md)
- [2026-11-13 - Nav mesh ends at the seen area](./entries/2026-11-13-nav-mesh-ends-at-seen-area.md)
- [2026-11-12 - Chunk borders dissolve: no more slivers along the shared side](./entries/2026-11-12-chunk-border-dissolve.md)
- [2026-11-12 - Nav correction: movers mesh, obstacles block, routes by ticket](./entries/2026-11-12-nav-correction.md)
- [2026-11-11 - Nav mesh: one mesh, variable resolution (steps 1 to 5 of WOR-702)](./entries/2026-11-11-nav-mesh-one-mesh.md)
- [2026-11-11 - Task claims and colonist survival](./entries/2026-11-11-task-claims-and-colonist-survival.md)
- [2026-11-02 - Coast rims, hexagonal shelves, and active margins](./entries/2026-11-02-coast-rims-and-hex-shelves.md)
- [2026-11-02 - Ground surface blending: height-contested edges and organic biome edges (WOR-556)](./entries/2026-11-02-ground-surface-blending.md)
- [2026-11-02 - Ground tile variants: baked, hex-mixed ground arrays (WOR-545)](./entries/2026-11-02-ground-tile-variants.md)

#### October 2026

- [2026-10-25 - Dev server out of foundation; the logger takes a sink (SAL-30)](./entries/2026-10-25-dev-server-out-of-foundation.md)

#### September 2026

- [2026-09-28 - Foundation Add / Subtract (construction G3)](./entries/2026-09-28-foundation-add-subtract.md)
- [2026-09-27 - Frozen colonist and unplaceable stations after the organic terrain merges](./entries/2026-09-27-frozen-colonist-unplaceable-stations.md)
- [2026-09-26 - Organic terrain geometry: water as terrain rings, every land boundary a warped field isoline](./entries/2026-09-26-organic-terrain-geometry.md)
- [2026-09-25 - OpenGL to Vulkan migration scoping (deferred indefinitely)](./entries/2026-09-25-vulkan-migration-scope.md)

#### July 2026

- [2026-07-03 - Game UI to Prototype Polish](./entries/2026-07-03-game-ui-prototype-polish.md)
- [2026-07-03 - Second-colonist spawn crash: Memory LRU dangled across ECS pool relocation](./entries/2026-07-03-second-colonist-spawn-crash.md)
- [2026-07-03 - Construction layering (Story B): ground sub-layer + world/UI flush split](./entries/2026-07-03-construction-layering-story-b.md)
- [2026-07-03 - Committed construction render: version-keyed geometry cache + viewport culling](./entries/2026-07-03-committed-construction-render-cache.md)
- [2026-07-03 - Build & Test Speed Improvements (PRs #252, #253)](./entries/2026-07-03-build-test-speed.md)

#### June 2026

- [2026-06-30 - Colonist follow-ups: furniture placement, drops, and storage priority](./entries/2026-06-30-colonist-placement-and-storage-priority-followups.md)
- [2026-06-29 - Belt stow-to-free-hands (combined craft→chop→carry blocker)](./entries/2026-06-29-belt-stow-to-free-hands.md)
- [2026-06-29 - Colonist task arbitration: (tier,score) key, 7-tier ladder, job lifecycle](./entries/2026-06-29-colonist-task-arbitration.md)
- [2026-06-29 - Colonist gameplay stabilization: craft, harvest, construction loop](./entries/2026-06-29-colonist-gameplay-stabilization.md)
- [2026-06-28 - Navmesh zero-walkable fix, multi-region nav, and reliable craft provisioning](./entries/2026-06-28-navmesh-crafting-reliability.md)
- [2026-06-27 - Groundcover: GPU-instanced grass from a procedural Lua asset](./entries/2026-06-27-groundcover-render-path.md)
- [2026-06-26 - Physical stack inventory: universal stacks + construction-direct materials](./entries/2026-06-26-physical-stack-inventory.md)
- [2026-06-22 - Hydrology ponds + oasis, proper forests, riparian plants](./entries/2026-06-22-hydrology-ponds-and-proper-forests.md)
- [2026-06-21 - River tributaries, springs, and trickle headwaters](./entries/2026-06-21-river-tributaries-springs.md)
- [2026-06-21 - 2D rivers from 3D drainage + water-biased landing](./entries/2026-06-21-2d-rivers-and-water-landing.md)
- [2026-06-20 - Cryosphere: sea ice, snow, and physical glaciers with ice-climate feedback](./entries/2026-06-20-cryosphere-ice-and-glaciers.md)
- [2026-06-19 - Navigation P4: belief-filtered navigation](./entries/2026-06-19-navigation-belief-filtering.md)
- [2026-06-18 - Dialogs de-hand-rolled with a ListRow primitive](./entries/2026-06-18-dialog-listrow-migration.md)
- [2026-06-18 - Salvage UI cutover complete](./entries/2026-06-18-salvage-ui-cutover.md)
- [2026-06-18 - Vision System: honest sight and belief](./entries/2026-06-18-vision-system.md)
- [2026-06-16 - Navigation v1: colonists path the world](./entries/2026-06-16-navigation-v1.md)
- [2026-06-15 - Fluvial erosion (stream-power valley carving)](./entries/2026-06-15-worldgen-fluvial-erosion.md)
- [2026-06-15 - Water availability + plate-boundary realism](./entries/2026-06-15-worldgen-water-and-plate-realism.md)
- [2026-06-14 - Construction Epic F1: openings (doors & windows)](./entries/2026-06-14-construction-epic-f1-openings.md)
- [2026-06-14 - Construction Epic E: rooms](./entries/2026-06-14-construction-epic-e-rooms.md)
- [2026-06-14 - Climate, biome, and shelf realism retune](./entries/2026-06-14-climate-biome-shelf-retune.md)
- [2026-06-13 - Construction Epic D: walls](./entries/2026-06-13-construction-epic-d-walls.md)
- [2026-06-13 - Tectonic history simulation](./entries/2026-06-13-tectonic-history-simulation.md)
- [2026-06-13 - Construction Epic C: foundations end-to-end](./entries/2026-06-13-construction-epic-c.md)
- [2026-06-12 - Geometry Foundations (libs/geometry)](./entries/2026-06-12-geometry-foundations.md)
- [2026-06-12 - Goal-Driven Task Generation (core)](./entries/2026-06-12-goal-driven-task-generation.md)
- [2026-06-12 - Building, Pathfinding, and Vision Specs](./entries/2026-06-12-building-pathfinding-vision-specs.md)
- [2026-06-12 - Goldberg hex grid + two-tier planet rendering](./entries/2026-06-12-worldgen-hex-goldberg.md)

### 2025

#### December 2025

- [2025-12-26 - Main Game UI: Primitives Foundation](./entries/2025-12-26-primitives-foundation.md)
- [2025-12-24 - FocusManager Simplification (CRTP Pattern)](./entries/2025-12-24-focusmanager-simplification.md)

#### October 2025

- [2025-10-29 - Vector Graphics Validation Plan, Grass Blade Phases](./entries/2025-10-29-vector-graphics-validation-plan-grass-blade-phases.md)
- [2025-10-26 - OpenGL RmlUI Implementation Guide](./entries/2025-10-26-opengl-rmlui-implementation-guide-production-ready.md)
- [2025-10-24 - Vector Graphics System Research](./entries/2025-10-24-vector-graphics-research.md)
- [2025-10-24 - Networking & Multiplayer Architecture](./entries/2025-10-24-multiplayer-architecture.md)

### 2024

#### December 2024

- [2024-12-04 - Documentation Reorganization](./entries/2024-12-04-docs-reorganization.md)

---

## Quick Stats

- **Total Entries:** 179 (entry files; the Major Milestones list below highlights notable ones)
- **Latest Entry:** 2026-12-23
- **Major Milestones:**
  - Colony orders: mark things to chop, harvest, mine, and hunt, with badges, asset-drawn marks, order tools, and region clears (2026-12-19)
  - Behavior data migration: everything a colonist does on purpose is chains, queries, and action entries in XML (2026-12-13)
  - Cryosphere: physical sea ice, snow, and glaciers (PDD + perfect-plastic) with a two-pass ice-climate feedback (2026-06-20)
  - Navigation P4: belief-filtered navigation, colonists path against what they've personally seen, not the live truth (2026-06-19)
  - Vision System: honest occluded sight + per-colonist memory of what's been seen, the write path belief filtering reads (2026-06-18)
  - Navigation v1: colonists path around walls/water/trees on a dynamic navmesh, through doors (2026-06-16)
  - Fluvial erosion: stream-power valley carving so rivers land in valleys (2026-06-15)
  - Water availability + plate-boundary realism: real drainage, landing water signal, curved rift cuts (2026-06-15)
  - Construction Epic F1: openings — doors & windows (2026-06-14)
  - Construction Epic E: rooms (2026-06-14)
  - Climate/biome/shelf retune: Earth-like biome fractions + rain shadows (2026-06-14)
  - Construction Epic D: walls (2026-06-13)
  - Tectonic history simulation: realistic continents and mountains (2026-06-13)
  - libs/geometry exact-geometry library (2026-06-12)
  - Goal-driven task generation core (2026-06-12)
  - Goldberg hex grid + two-tier planet rendering (2026-06-12)
  - UI Primitives Foundation (ProgressBar, ScrollContainer) (2025-12-26)
  - FocusManager CRTP simplification (2025-12-24)
  - Vector graphics research complete (2025-10-24)
  - Multiplayer architecture defined (2025-10-24)
  - Colonist systems designed (2024-12-04)
