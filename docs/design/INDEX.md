# Game Design Documents Index

## Overview

This directory contains game design documents describing **what** we're building from a player-facing perspective. For technical implementation details, see [Technical Design Documents](/docs/technical/INDEX.md).

**What belongs here:**
- Player experience and game mechanics
- UI/UX from the player's perspective  
- Game systems (colonists, building, world, etc.)
- Gameplay features and content
- Player-facing requirements

**What does NOT belong here** (goes in `technical/`):
- Architecture and system design
- Implementation details (algorithms, data structures)
- Tools and infrastructure
- Performance optimization

---

## Quick Links

- **[Game Overview](./game-overview.md)** — Core concept, world mechanics
- **[Backstory](./backstory.md)** — The forbidden zone, and how each ship got there
- **[Visual Style](./visual-style.md)** — Art direction, aesthetics
- **[Game Naming](./game-naming.md)** — Shipping-title search: direction, test list, availability
- **[Sound Design](./sound-design.md)** — Audio direction (stub, collecting thoughts)
- **[UI Design](./ui/INDEX.md)** — Interface design system, screen specs, mocks

---

## User Interface

Location: `ui/`

The interface design ("Salvage"), the design system that builds it, and the spec for every screen. Extracted from the prototype under `docs/ui-prototype/`.

| Document | Description |
|----------|-------------|
| [UI Design Index](./ui/INDEX.md) | Entry point for everything below |
| [Design Language](./ui/design-language.md) | Salvage: principles, palette, typography, texture, motion |
| [Tokens](./ui/design-system/tokens.md) | Every design value (readable); canonical in `tokens.json` |
| [Components](./ui/design-system/components.md) | The 14 primitives: variants, props, states, behavior |
| [Icons](./ui/design-system/icons.md) | The 51-glyph line-icon set |
| [Screens](./ui/screens/INDEX.md) | Pre-game flow and in-game HUD specs |
| [Mocks](./ui/mocks/README.md) | Rendered shots of every screen and state |

---

## Game Systems

Organized by topic area. Each folder contains related design documents.

### Colonists

Location: `game-systems/colonists/`

Everything about colonist behavior, needs, and mechanics.

| Document | Description |
|----------|-------------|
| [README](./game-systems/colonists/README.md) | Overview and navigation |
| [AI Behavior](./game-systems/colonists/ai-behavior.md) | Decision hierarchy, autonomous behavior |
| [Needs System](./game-systems/colonists/needs.md) | Physical needs, how mood is computed |
| [Mood](./game-systems/colonists/mood.md) | What low mood does: behaviors, triggers, weights, relief |
| [Thoughts](./game-systems/colonists/thoughts.md) | What colonists notice and feel, mood effects, thought bubbles |
| [Memory System](./game-systems/colonists/memory.md) | What colonists know |
| [Attributes](./game-systems/colonists/attributes.md) | Personality, backstory |
| [Skills](./game-systems/colonists/skills.md) | Learning, progression |
| [Work Priorities](./game-systems/colonists/work-priorities.md) | Work assignment |
| [Schedules](./game-systems/colonists/schedules.md) | Time-of-day blocks working through work priorities |
| [Preferences](./game-systems/colonists/preferences.md) | Likes and dislikes, how they form and change |
| [Heads](./game-systems/colonists/heads.md) | Head shapes: jaws, chins, and face length, and how colonists get them |
| [Clothing](./game-systems/colonists/clothing/README.md) | Slots, how colonists dress themselves, outfits, conditions, player scenarios, the screens, garments, drawing them, and the proofs |
| [Ownership](./game-systems/colonists/ownership.md) | Whose clothes, tools, beds, and storage a thing is, and what that changes |
| [Hauling priority](./game-systems/colonists/hauling-priority.md) | Proposed: what a hauler does next, as one weighted score |
| [Equipment & Inventory](./game-systems/colonists/equipment.md) | Hands, belt slots, weight-based pack, item size |

### World

Location: `game-systems/world/`

World mechanics, rooms, resources, and entity interactions.

| Document | Description |
|----------|-------------|
| [Entity Capabilities](./game-systems/world/entity-capabilities.md) | How entities advertise what they do |
| [Rooms](./game-systems/world/rooms.md) | Room types, detection, bonuses |
| [Crafting](./game-systems/world/crafting.md) | Resource chains, recipes |
| [Building & Construction](./game-systems/world/building-construction.md) | Freeform foundations, walls, doors/windows, rooms |
| [Doors](./game-systems/world/doors.md) | Approved, not built: when a door is open or closed, keep open and lock closed, and what each stops (sight, walking) |
| [Drawing System](./game-systems/world/drawing-system.md) | The shared drawing tools for everything drawn on the ground (foundations, walls, fields, zones, paths, and more): Rectangle, Freeform, Polyline, and Paint, snapping and guides, add and subtract, Drawing Settings, the key guide |
| [Fire](./game-systems/world/fire.md) | Lit entities, flammability, spread |
| [Smell](./game-systems/world/smell.md) | Smell emitters and colonist exposure |
| [Germs](./game-systems/world/germs.md) | Contamination, transfer, sickness |
| [Noise](./game-systems/world/noise.md) | Noise emitters, walls, sleep |
| [Crowding](./game-systems/world/crowding.md) | People nearby against personal tolerance |
| [Wetness](./game-systems/world/wetness.md) | Rain, wet clothes, drying |
| [Roofs](./game-systems/world/roofs.md) | Which spaces are indoors, open-air enclosures |
| [Rotatable Placed Items](./game-systems/world/rotatable-placed-items.md) | Furniture and stations that turn to any angle and show their height: parts, the art contract, use areas and clearance, placing with turn snapping |
| [Wall Look](./game-systems/world/wall-look.md) | How built walls show their height: the cap, base, and faces, the three views, light and shadows, draw order, joins, and doors and windows; blueprints as wireframes of the finished object; and foundations as a one-step slab with their own floor colour and floorboards |
| [Farming](./game-systems/world/farming.md) | Fields drawn by rectangle, freeform, or paint; crops as stands yielding by mass; environment-driven growth; seeds and the seed bootstrap; tending, weeds, water; per-field rotation scheduler |
| [Soil](./game-systems/world/soil.md) | How well ground grows plants, as five physical values (Grain, Organics, Acidity, Fertility, Stoniness): what sets them, what farming changes, how farming and wild plant placement read them |
| [Weather](./game-systems/world/weather.md) | Daily temperature, rain, frost, heat waves, and dry spells at a place and date, from climate normals plus variation; expected versus actual |
| [Groundwater](./game-systems/world/groundwater.md) | How wet the ground is at a spot: set by nearby water, elevation, soil, and rain; read by farming and wild plants |
| [Area Clearing](./game-systems/world/area-clearing.md) | The one shared behaviour that empties a drawn region (foundation, field, dumping zone, path), and the parameters each user sets |
| [Colony Orders](./game-systems/world/colony-orders.md) | Marking particular trees, plants, rocks, and animals to chop, harvest, mine, or hunt: the selection panel button, the Orders menu tools (rectangle and click), how marks rank as colony work, the generic badge and the asset-drawn mark, basic hunting |
| [Hunting](./game-systems/world/hunting.md) | Approved, not built: when a hunt is taken, finding an animal out of sight by Hunting skill, hunting together, carrying the kill home, the last-seen badge, the Animals panel |
| [Terrain Relief](./game-systems/world/terrain-relief.md) | Undecided: how the land's shape shows in play (rock masses, cliff lines, or levels), chosen from dev previews of the height map |
| [Wild Plant Spread](./game-systems/world/wild-plant-spread.md) | Wild plants spreading, regrowing, and colonizing open and tilled ground in play: weeds, density caps, and keeping play's changes to wild flora |

### Features

Location: `features/`

Discrete player-facing features.

| Document | Description |
|----------|-------------|
| [Game Start](./features/game-start/README.md) | New Game to the first night indoors: [scenarios](./features/game-start/scenarios.md) and easing options, [crew](./features/game-start/crew.md) editor, [story scenes](./features/game-start/story-scenes.md), [landing](./features/game-start/landing.md) and the crash site, [story moments](./features/game-start/story-moments.md), [tutorial](./features/game-start/tutorial.md) |
| [Player Control](./features/player-control.md) | Observation, command, direct control |
| [Asset Manager](./features/asset-manager/) | Designer/agent tool to browse, preview, validate assets (technical overlap) |
| [Storage System](./features/storage-system.md) | Item storage, priority hauling |
| [Storage container screen](./ui/screens/storage-container.md) | What a storage container shows, and setting its rules |
| [Game Clock](./features/game-clock.md) | Clock rate, one global time, planet-derived day and year, body clock, clock face, auto-speed |
| [Vector Graphics](./features/vector-graphics/) | Asset workflow, animations |
| [Multiplayer](../technical/multiplayer-architecture.md) | Co-op, multiplayer design (technical) |
| [Debug Server](../technical/observability/developer-server.md) | Developer tools (technical) |

---

## Research

| Document | Description |
|----------|-------------|
| [Competitive Analysis](../research/competitive-analysis.md) | Analysis of similar games |

---

## Document Standards

### Cross-References

Use relative paths for links within docs/:
```markdown
See [Needs System](./game-systems/colonists/needs.md)
```

### Historical Content

When consolidating or superseding documents, add a "Historical Addendum" section at the bottom preserving the original content.

---

## Related Documentation

- [Technical Design Documents](/docs/technical/INDEX.md) — How things are implemented
- [Development Log](/docs/development-log/README.md) — Implementation history
- Project status: Specboard (board: Worldsim)
