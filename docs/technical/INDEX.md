# Technical Design Documents Index

## Overview

World-sim is a C++20 game project built as a monorepo of independent libraries. The architecture emphasizes modularity, testability, and clean dependency hierarchies.

**What belongs here:**
- Architecture and system design
- Implementation details (algorithms, data structures, protocols)
- Tools and infrastructure
- Performance optimization
- Technical patterns and conventions

**What belongs in design/:**
- Player-facing game features and mechanics
- UI/UX from the player's perspective
- Game systems from a design perspective

---

## Quick Links

- **[Library Decisions](./library-decisions.md)** — All library choices in one place
- **[Monorepo Structure](./monorepo-structure.md)** — Project organization
- **[C++ Coding Standards](./cpp-coding-standards.md)** — Style guide

---

## Architecture Overview

### Application Architecture

```
Applications:
  1. Game Server    - Backend game logic (headless, no rendering)
  2. Game Client    - Player-facing game (rendering, UI, audio)
  3. UI-Sandbox     - Library development sandbox
  4. Developer Client - Browser-based monitoring dashboard
```

### Port Assignments

| Port | Service | Protocol | Purpose |
|------|---------|----------|---------|
| 9000 | Game Server ↔ Client | WebSocket | Gameplay sync (60 Hz) |
| 8080 | Game Server Developer Server (planned) | HTTP/SSE | Observability |
| 8081 | world-sim Dev Server | HTTP/SSE | Observability |
| 8082 | Game Client Developer Server (planned) | HTTP/SSE | Observability |
| 8090 | ui-sandbox Dev Server | HTTP/SSE | Observability |
| 8070 | asset-manager Dev Server | HTTP/SSE | Observability |

---

## Technical Documents by Topic

### Core Systems

| Document | Description |
|----------|-------------|
| [Monorepo Structure](./monorepo-structure.md) | Library organization and dependencies |
| [Build & Test Performance](./build-performance.md) | Ninja + ccache/sccache, path-gated heavy tests, CI caching |
| [C++ Coding Standards](./cpp-coding-standards.md) | Style guide and best practices |
| [Main Loop Timing](./main-loop-timing.md) | One frame top to bottom, ECS order and priorities, periodic work and its clocks, decision triggers, cross-frame hand-offs, threads, hazards |
| [C++ to Rust Migration Scope](./rust-migration-scope.md) | Deferred indefinitely. Research: port difficulty by library, geometry spike results, tools, Rust code style |
| [Rust Rewrite Plan](./rust-rewrite-plan.md) | Deferred indefinitely; no work scheduled without an explicit go-ahead. Plan: layered FFI-free rewrite, oracles, phases, agent loop |
| [Technical Notes](./technical-notes.md) | Research notes, open questions |
| [Include Graph](./include-graph.md) | Per-library #include matrix, layering violations, and the `tools/resolve-includes.mjs` resolver |

### Engine Patterns

| Document | Description | Priority |
|----------|-------------|----------|
| [ECS Patterns](./ecs-patterns.md) | std::variant for polymorphic components | Active |
| [String Hashing](./string-hashing.md) | Fast string→int conversion | Implement Now |
| [Logging System](./logging-system.md) | Structured logging with categories | Implement Now |
| [Memory Arenas](./memory-arenas.md) | Fast temporary allocations | Implement Soon |
| [Resource Handles](./resource-handles.md) | Safe resource references | Implement Soon |
| [Diagnostic Drawing](./diagnostic-drawing.md) | Immediate mode debug draw | Implement Later |
| [Debugging Strategy](./debugging-strategy.md) | Multi-agent hypothesis exploration + disciplined investigation | Active |

### UI Framework

| Document | Description |
|----------|-------------|
| [salal's ui-design.md](https://github.com/kcjonson/salal/blob/main/docs/ui-design.md) and [ui-plan.md](https://github.com/kcjonson/salal/blob/main/docs/ui-plan.md) | The ui every app is built on: its design, decided rule by rule, and how it was built and moved into |

### Networking & Multiplayer

| Document | Description |
|----------|-------------|
| [Multiplayer Architecture](./multiplayer-architecture.md) | Client/server design for colony sim |
| [Process Management](./process-management.md) | Client spawns/monitors server process |

### Observability & Developer Tools

| Document | Description |
|----------|-------------|
| [Observability Overview](./observability/INDEX.md) | The dev server (salal's), its endpoints and streams, and when in the frame each is served |
| [Developer Server](./observability/developer-server.md) | What world-sim registers on salal's dev server: routes, controls, state views |
| [Developer Client](./observability/developer-client.md) | External TypeScript/Vite web app |
| [UI Inspection](./observability/ui-inspection.md) | UI tree, layout lint, screenshots, synthetic input |
| [sim-cli](./sim-cli.md) | Spec: headless colonist sim over a shared SimSession; command scripts, decision history, determinism, scenario ctests |

### Vector Graphics System

**Complete documentation:** [Vector Graphics Index](./vector-graphics/INDEX.md)

| Document | Description |
|----------|-------------|
| [Architecture](./vector-graphics/architecture.md) | Four-tier rendering system |
| [Creature Motion](./vector-graphics/creature-motion.md) | Cutout clips that move a hand-drawn creature's SVG parts. The red deer only; colonists are [skeleton figures](./rendering/skeleton-figures.md) |
| [Tessellation Options](./vector-graphics/tessellation-options.md) | Library comparison |
| [SVG Parsing Options](./vector-graphics/svg-parsing-options.md) | Parser comparison |
| [Rendering Backend Options](./vector-graphics/rendering-backend-options.md) | Renderer comparison |
| [Performance Targets](./vector-graphics/performance-targets.md) | Budgets and profiling |

### Asset System

**Complete documentation:** [Asset System Index](./asset-system/README.md)

| Document | Description |
|----------|-------------|
| [Overview](./asset-system/README.md) | Simple vs procedural assets |
| [Asset Definitions](./asset-system/asset-definitions.md) | XML format, inheritance |
| [Naming](./asset-system/naming.md) | Display names, defNames, and file names |
| [Entity Placement](./entity-placement-system.md) | Biome rules, distribution |
| [Lua Scripting API](./asset-system/lua-scripting-api.md) | Procedural generation |
| [Tree Variety and World Fit](./asset-system/tree-variety.md) | Spec, partly built: continuous plant age (trees first) as a fraction of a species lifespan, from world position plus game years, with plants growing on a slow tick; a skeleton-first deciduous generator driven by age; growth steps and individuals as shared meshes; collision and yield per growth step; oak/maple/birch by growth habit, open-woodland scale and density, see-through trees, a flora measurement view, ground contact; includes a survey of the existing code it builds on |
| [Asset Manager](./asset-manager/README.md) | Browse/inspect/validate/render tool: shared render path, load-time validation, GUI + headless CLI |

### World & Game

| Document | Description |
|----------|-------------|
| [World Generation Architecture](./world-generation-architecture.md) | Pluggable world generators |
| [World Generation Implementation](./world-generation-implementation.md) | SphereGrid (Goldberg hex), pipeline, frozen contracts |
| [Planet Orbit and Rotation](./planet-orbit-and-rotation.md) | Spec: year, day, tides, the sun at a place, sunlight, seasons, and the clock |
| [Planet-view Rendering](./planet-view-rendering.md) | Two-tier globe renderer: base mips + detail page cache |
| [Cryosphere: Sea Ice, Snow & Glaciers](./cryosphere-ice-and-glaciers.md) | Physical ice model: PDD mass balance, perfect-plastic ice sheets, ice→climate two-pass feedback, land/ocean contrast, rendering |
| [Continental Margins](./continental-margins.md) | Spec: shelves and inland seas from rift thinning, isostasy, flexure, sediment fill, and glacial lowstands (replaces the painted shelf ramp) |
| [Worldgen Seasonal Climate](./worldgen-seasonal-climate.md) | Spec: climate at seasonal samples across the planet's own year (tilt, eccentricity), giving precipitation seasonality, growing season and river regimes |
| [Air Temperature](./air-temperature.md) | The day's mean and the simulation's reading of it are built; the daily swing is not. The mean air temperature of a day at any place and time from the planet's climate and the sun, blended between cells, and how the simulation asks; the daily swing's design, which comes with the rest of weather |
| [Worldgen Lakes and Rivers](./worldgen-lakes-and-rivers.md) | Spec: lakes that must be filled by their inflow, real hollows, sill-to-strait opening, discharge-scaled channel width, river directness |
| [Worldgen Geology and Deposits](./worldgen-geology-deposits.md) | Spec: per-tile rock type and process-class deposit richness from the tectonic history; materials mapped in data |
| [Plate Driving Forces](./plate-driving-forces.md) | Spec: plate angular velocity from a torque balance (slab pull, ridge push, mantle drag, basal drag, collision lock) scaled by planet params; replaces sampled Earth speed bands |
| [Chunk Height Map](./chunk-height-map.md) | Spec: a real per-chunk height map built from point-function layers (planet surface interpolated between hex centres, a planet ridge network, rock, erosion texture, river valleys, shores), with every terrain feature decided by the world (per point, or planned on world cells built on demand) and only read by chunks |
| [Sub-Tile Relief](./sub-tile-relief.md) | Spec: detail below tile resolution that follows structure: strike-aligned ridges, massif masks, downhill erosion filter |
| [World Coordinates](./world-coordinates.md) | Flat ground on a round planet, built. The rules (true walking distances, north always up, no grid or joins, nothing built within 50 km of a pole); the ground as one mesh; a place as three whole numbers from the planet's centre; flat frames for measuring; nav, sight, buildings, the view, and the poles; what holds a chunk and what a hold costs; options weighed, order of work, tests, and open questions |
| [Chunk Management](./chunk-management-system.md) | What makes, keeps, and drops the ground's chunks, and the rules for code that reads them |
| [From the Planet's Tiles to the Ground](./3d-to-2d-sampling.md) | How the planet's hexagons give every place its biome, and its rivers and ponds |
| [Landing Sites](./landing-sites.md) | Spec: one bar for a good start (fresh water, food and wood from flora data, livable temperature); up to ten suggested sites as globe markers behind a setting; every globe pick resolved to a landing beside its river or lake, unseen by the player; Quick Start's landing held still |
| [Ground Textures](./ground-textures.md) | Built: Lua ground tile assets baked to texture arrays and hex-mixed in the shader, the height contest at surface edges, and the perf ledger |
| [Terrain Polygons](./organic-terrain/terrain-polygons-architecture.md) | Water and the edges between lands are outlines, one set for everything that asks; how a shore should look, and the rules from nature |
| [Building & Construction Architecture](./building-construction-architecture.md) | Freeform structures: geometry lib, room detection, structure rendering |
| [Crafting & Material Provisioning](./crafting-provisioning-architecture.md) | Craft-as-construction: station store, metered/no-leftover deposit, pickup-by-source, giveItemToColonist cascade |
| [Outfits](./outfits.md) | How a colonist's clothes are chosen: outfits, the conditions that trigger them, each colonist's own setup, the weights, and the reasons. Built, not yet used by the game |
| [Task Claims](./task-claims.md) | Partly built: claims as data on colonist tasks with a derived index, chain claims, availability, need tasks; bumping by rung, the low_mood rung marked; the craft binding moved to Interruptable Crafts |
| [Interruptable Crafts](./interruptable-crafts.md) | Spec, not built: craft progress saved on the station's job, craft and build work interruptable, needs in three levels (ordinary, urgent, critical) on a ladder of named rungs (including `low_mood`), the crafter's hold on a part-done unit, cancel returns materials, sleep restoring along a curve, paused-craft status and the bench's work-in-progress look |
| [Queries and Chains](./queries-and-chains.md) | Everything a creature does on purpose as data: needs per creature kind, actions as named uses of engine effects, colony work, idle chains, player orders, and low-mood behaviors, all as step chains whose targets are queries (weighted facts over what the creature remembers), run on the kept engine (arbitration, claims, supply read from the world, routing, hands); what is retired and what is kept; the runner and colony work requirements, each with its test |
| [Colony Orders](./colony-orders.md) | Marks as data: order kinds, the mark registry and its goals, marked work entries and their ranking, the order tool, the badge renderer, asset mark layers (SVG group, Lua global, template key), the first animal and the hunt action |
| [Fields](./fields-architecture.md) | Spec: a field in memory, one area tool for foundations and fields, one clearing driver that says when a field is clear, and the build order for drawing and clearing a field |
| [Ground State and Strips](./ground-state-and-strips.md) | Settled, not built: tilled ground kept as exact shapes that outlive fields and chunks, strips cut along the rows, the tilling work and its claims, the look of tilled soil, and the seam to the crop |
| [Crops](./crops.md) | Settled, its first four items (the wild plant and its grain, a field's crop and seed for it, plantings that grow, and the look of a crop) built: a crop as a cultivation block on a plant that also grows wild, plantings that grow by the day's warmth, stands worked out and never stored, seed on hand as the limit on tilling, sowing and harvesting along the strips, and how crops are drawn |
| [Nav Mesh: One Mesh, Variable Resolution](./nav-mesh-variable-resolution.md) | In progress: one persistent nav mesh patched in place (add, remove, move), structural layer for reachability, detail as a query filter, mover footprints, forward snap, chunk anchors; measured builder baseline and per-step perf gates |
| [Pathfinding Architecture](./pathfinding-architecture.md) | Four-tier navigation: planet hex graph, chunk components, CDT navmesh, physical agents; multi-region sim area, runtime-validity predicate, where dropped things land |
| [Far Simulation](./far-simulation.md) | Approved, not built: what animals, travelling groups, and other settlements are while no colonist is near, and how they become real and go back |
| [Low Resolution Mesh](./low-resolution-mesh.md) | Approved, being built: sparse ground in the one nav mesh, holding only water, on the chunks colonists keep active; animals walk on it and colonists don't. Holds the prototype's timings |
| [Wild Animals](./wild-animals.md) | Approved, not built: groups and their feeding grounds, coming and going round the colonists, lasting identities, recovery after hunting |
| [Simulation Threading](./simulation-threading.md) | Approved, not built: the simulation off the main thread in steady ticks, entities that sleep until woken, deciding side by side and committing in order, work split by place |
| [Vision Architecture](./vision-architecture.md) | Wall-occluded sight: visibility polygons, discovery and reconciliation (built), witnessing (planned), player visibility (built, in its own doc) |
| [Doors](./doors.md) | Where a door's state and setting are stored, what sight, nav, and drawing read of them, the cost of opening and closing, and how it is proved |
| [Player Visibility](./player-visibility.md) | Built: the player sees only what colonists have seen; unseen, seen, and visible areas; the seen record as an exact polygon union apart from the nav mesh; a hard-edged cover of two masked fills; nothing under the black drawn or loaded; input rules; measured costs |
| [Sight Softening](./sight-softening.md) | Soft sight: bodies from the collision map less movers, each with a kind fixed by its size; walls and tall placed bodies opaque with exact shadows and soft edges, trees and wall stubs casting a faint triangle drawn on the cover; forest depth shortening range as a smooth density down to a floor, in a convex sight shape; legs as hulls in the seen record; both cover edges feathered through alpha mask layers in salal, light the greatest any colonist gives |

### Graphics & Rendering

| Document | Description |
|----------|-------------|
| [OpenGL to Vulkan](./rendering/vulkan-migration.md) | Deferred indefinitely, research only: GL usage audit (2026-09 snapshot), options, renderer contract (Vulkan 1.4 via ash), spike plan |
| [World Depth Sorting](./rendering/world-depth-sorting.md) | 2.5D layering: world-Y painter sort of upright occluders + actors |
| [Entity Selection Silhouette](./rendering/entity-selection-silhouette.md) | Per-asset silhouette driving thick selection outline + precise hole-free hit-testing |
| [Rotatable Placed Items](./rendering/rotatable-placed-items.md) | Spec: the planometric projection and its shared height ratio, the `parts` asset type, item views built per turn with affine-mapped side art at constant stroke width, face tone by bearing, depth strips in the Y-sorted stream drawn as index ranges of GPU-resident views, detail levels, placed items as nav obstacles, use areas and clearance, turn snapping, the salal transform and range-draw calls |
| [Walls with Height](./rendering/walls-with-height.md) | Spec: walls drawn as prisms on their footprint (the cap an inward offset by a fraction of the wall's thickness, faces toned by bearing, notches at openings, slabs by sill and head, partial height while building), the face tone shared with placed items, wall views kept on the GPU per graph, lift, and detail level, the whole wall in depth strips in the Y-sorted stream, the short and full-height views on a HUD button, opening thickness presets, the indoor height rule, blueprints drawn as wireframes of the built prism, built foundations as a one-step slab with their own floor colour and floorboard joints (floor groups, the stored board direction, floor views), what shadows, roofs, the reveal, door state, and construction visuals add later, and the build order |
| [Skeleton Figures](./rendering/skeleton-figures.md) | Built, stages 1 to 8: colonists drawn from a skeleton of joints in metres through the view rule furniture uses, replacing the hand-drawn facing views and their clips. The `figure` and `garment` asset types and their XML (skeleton, body parameters and sections, hair, face, garments and outfits, clips and postures, furniture pins on `usePose`), the base human's numbers, pose evaluation, the reach rule and its pins, lofting, the face and head rules by turn, tone and rims, the part-order rule, depth against furniture (a seated figure cut into slices among an item's strips), hit-testing and the outline, detail levels, caching, the budget and how it is measured, a bed's cover spread by a Lua script, why animals are undecided and stay cutouts meanwhile, what the two open pose branches keep, the delivery stages, known defects, and open questions |
| [Garments Drawn on Slots](./rendering/garment-slots.md) | Built for every slot, and the shipped garments are drawn on them, but for the Backpack and the Breastplate's shoulder, arm, and shin plates: garments drawn flat as SVGs on standard slots and wrapped onto a skeleton figure. File names and XML, each slot's template and how it maps to the body, cutting at load and wrapping per build, what is drawn over what, outlines, head cover, cost and caching, a garment by itself, cloth from a Lua script, load errors, what is deleted, and the build slices |
| [Smooth Art Edges](./rendering/smooth-art-edges.md) | Stopped 2026-12-14 after its first test, not built (see the dev log entry linked in it). Spec: an edge one screen pixel soft at any zoom on all game art (placed items, colonists, and dropped items first, flora last), with no change to any SVG or Lua file. The four builders that turn outlines into triangles and the three routes to the screen (instanced, baked, batched), what cedar's edge coverage asks of a mesh (a band along each outline with an edge side per vertex), per-shape bands against whole-screen multisampling and the first test that picks one, the band rules (width from the detail level, thin shapes, pieces that share an edge, corners, the 65,535 vertex limit), what the sim reads from the outline and never from the drawn mesh, the cost model, the cedar, salal, and pin approvals, the build order, and the open decisions |

---

## Related Documentation

- [Game Design Documents](/docs/design/INDEX.md) — What we're building
- [Development Log](/docs/development-log/README.md) — Implementation history
- Project status: Specboard (board: Worldsim)
- [Workflows](/docs/workflows.md) — Common development tasks
