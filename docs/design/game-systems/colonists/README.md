# Colonist Systems

**Status:** Design  

---

## Overview

This folder contains all design documents related to colonist behavior and mechanics. Colonists are the core agents of the game — autonomous characters that make decisions, have needs, learn skills, and perform work.

---

## Documents

### Core Behavior

| Document | Description |
|----------|-------------|
| [AI Behavior](./ai-behavior.md) | Decision hierarchy, task selection, autonomous behavior |
| [Needs System](./needs.md) | Physical needs, mood contributors, breakdown thresholds |
| [Memory System](./memory.md) | What colonists know, how they learn locations |

### Character Definition

| Document | Description |
|----------|-------------|
| [Attributes](./attributes.md) | Static personality traits, backstory |
| [Skills](./skills.md) | Skill progression, learning methods, knowledge transfer |
| [Heads](./heads.md) | Head shapes: jaws, chins, and face length, and how colonists get them |

### Work & Interaction

| Document | Description |
|----------|-------------|
| [Work Priorities](./work-priorities.md) | The player's per-colonist work table: priorities, forbid, colony demand |
| [Schedules](./schedules.md) | Named hour-by-hour schedules that work through the priorities |
| [Preferences](./preferences.md) | Colonists' own likes and dislikes of work, food, materials, animals, rooms |
| [Clothing](./clothing/README.md) | What colonists wear, how they choose and change it, how garments are made |
| [Ownership](./ownership.md) | Clothes, tools, beds, and storage that belong to one colonist |
| [Hauling priority](./hauling-priority.md) | Proposed: what a hauler does next, as one weighted score |
| [Equipment](./equipment.md) | Hands, belt, and pack |

---

## System Dependencies

```
AI Behavior
    ├── Needs System (triggers the critical_need and ordinary_need rungs)
    ├── Memory System (filters available tasks)
    ├── Work Priorities (opportunistic_work behavior)
    └── Entity Capabilities (need fulfillment)

Memory System
    └── AI Behavior (constrains task selection)

Skills
    └── Work Priorities (unlocks work types)
    └── Attributes (affects learning rate)
```

---

## MVP Summary

For the first playable prototype:

- **Included:** Hunger, Thirst, Energy, Bladder needs; the ordinary_need, opportunistic_work, and idle rungs; basic task queue
- **Deferred:** Panic/Breakdown, player control modes, skills


---

## Related Topics

- [Entity Capabilities](../world/entity-capabilities.md) — How entities fulfill needs
- [Player Control](../../features/player-control.md) — the player_order rung
- [Storage System](../../features/storage-system.md) — Hauling work type
