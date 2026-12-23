# Entity Capabilities

**Status:** Design  
**Created:** 2024-12-04  

---

## Overview

Entities advertise what they can do through **capabilities**. Colonists look for entities with specific capabilities to fulfill needs or complete work.

**Example:** A colonist is hungry. They search their memory for entities with the "Edible" capability, find a berry bush, and go eat.

---

## How Capabilities Work

### Entity Defines Capabilities

Each entity type declares its capabilities in its definition:

**Berry Bush:**
- Edible (nutrition: 0.2, spoils: no)
- Harvestable (yield: berries, skill: none)

**Pond:**
- Drinkable (quality: 50, Normal)
- Washable

**Sleeping Spot** (a patch of ground the player marks out, placed for nothing):
- Sleepable (quality: 55, Normal)

**Straw Bed** (crafted at the workbench from wood and plant fiber):
- Sleepable (quality: 70, Good)

**Toilet:**
- Toilet (hygiene bonus: yes)

### Colonist Queries by Capability

When a colonist needs something, they search for entities matching the required capability.

```
"I'm hungry" → Search memory for Edible entities → Find nearest → Go eat
"I need sleep" → Search for Sleepable entities → Find nearest → Go sleep
"I feel grubby" → Search for Washable entities → Find nearest → Go wash
```

Water is not an entity. The shore points a colonist sees beside water (the synthetic `Terrain_Shore` definition) are remembered as Drinkable and Washable, so the same shore serves thirst and hygiene. A bath or shower is one more Washable entity, found by the same search.

### Capability Properties

Capabilities can have properties that affect how well they fulfill needs:

**Edible:**
- `nutrition` — How much hunger restored
- `quality` — Affects mood (lavish meal vs raw food)
- `spoilable` — Does it go bad?

**Sleepable:**
- `quality` — Affects mood while sleeping
- `recovery` — Multiplier on energy restoration rate

**Drinkable:**
- `quality` — Clean water vs dirty water (health effects)

**Sittable:**
- `comfort` - How good a seat it is, 0 to 100 on the quality scale; a colonist choosing where to eat weighs it against the walk. The Wooden Chair is sittable, at 60

### Quality

Quality is a number from 0 to 100, the scale needs and mood use, written as the capability's
`quality` attribute (`<edible nutrition="0.3" quality="50"/>`). Left out, it is 50. A value that is
not a number, or is below 0 or above 100, is a load error naming the asset, and the capability is
dropped. The player sees quality as a tier, a named range of the number:

| Tier | Quality |
|---|---|
| Terrible | 0 to below 20 |
| Poor | 20 to below 40 |
| Normal | 40 to below 60 |
| Good | 60 to below 80 |
| Excellent | 80 to 100 |

Config that names a level of quality names a tier (`qualityAtLeast="good"` on a thought source), so
the thresholds live in this one table. Berries are 50, Normal; a Mushroom Stew is 75, Good. "Ate a
good meal" needs food of the Good tier or better ([mood](../colonists/mood.md)).

---

## Standard Capabilities

### Need Fulfillment

| Capability | Fulfills Need | Examples |
|------------|---------------|----------|
| Edible | Hunger | Berries, meals, raw meat |
| Drinkable | Thirst | Pond, well, water bottle |
| Sleepable | Energy | Ground, sleeping spot, straw bed |
| Toilet | Bladder | Latrine, toilet, ground (fallback) |
| Washable | Hygiene | Pond, bath, shower |
| Sittable | none yet (a seat to eat at) | Chair, stool, bench |
| Recreational | Recreation | Horseshoe pit, chess table |

### Work Targets

| Capability | Work Type | Examples |
|------------|-----------|----------|
| Harvestable | Farming/Harvest | Crops, berry bushes, trees |
| Constructable | Construction | Blueprints, unfinished buildings |
| Repairable | Construction/Repair | Damaged structures |
| Craftable | Crafting | Recipes at workbenches |

### Item Properties

| Capability | Meaning | Examples |
|------------|---------|----------|
| Carryable | Can be picked up and moved | Resources, items |
| Storable | Can go in storage containers | Most items |
| Stackable | Multiple can occupy same slot | Resources |
| Storage | Can hold other items | Shelves, bags, stockpiles |

#### Carryable Properties

The `Carryable` capability includes properties that affect hauling behavior:

```xml
<capabilities>
  <carryable handsRequired="1"/>  <!-- 0=pocket, 1=one-hand, 2=two-hand -->
</capabilities>
```

`handsRequired` doubles as the item's size/hand class (0 = pocket, 1 = one-hand,
2 = two-hand, which is also "bulky" — can't be stowed). It gates where an item can
be carried; see [Equipment & Inventory](../colonists/equipment.md). Also see
[Task Chains](../colonists/task-chains.md) for how it affects chain interruption.

---

## Capability Conflicts

Some capabilities interact:

**Edible + Spoilable:** Food quality degrades over time. Eventually becomes inedible or harmful.

**Drinkable + Dirty:** Drinking dirty water may cause illness.

---

## Ground as Fallback

Some capabilities have "ground" as a fallback option with penalties:

| Need | Preferred | Fallback | Penalty |
|------|-----------|----------|---------|
| Sleep | Bed | Ground | Slow recovery, mood penalty |
| Bladder | Toilet | Ground (outdoor) | Mood penalty, creates Bio Pile |

---

## Adding New Capabilities

Capabilities are defined in asset definitions (XML). Adding a new capability to an entity:

1. Add capability to entity's definition
2. Colonist AI automatically considers it when seeking that capability type

This supports modding — modders can create entities with new capability combinations.

---

## Technical Implementation

Capabilities are defined in asset XML files and loaded by the AssetRegistry. They are **not** ECS components themselves — instead, they're metadata attached to entity definitions that the task system queries.

### Asset Definition

```xml
<!-- assets/world/flora/BerryBush/BerryBush.xml -->
<AssetDef>
  <defName>Flora_BerryBush</defName>
  <capabilities>
    <edible nutrition="0.2"/>
    <harvestable yield="Berry" amount="3"/>
  </capabilities>
</AssetDef>
```

### Task Generation

The [Task Registry](../colonists/task-registry.md) uses capabilities to generate tasks:

1. Entity with `Harvestable` capability → generates harvest task
2. Entity with `Carryable` capability + loose on ground → generates haul task
3. A work entry's source query ([Work Types Config](../colonists/work-types-config.md)) finds the things with the capability its work needs

### Capability Queries

```cpp
// Check if entity type has capability
bool hasCapability = AssetRegistry::Get().hasCapability(defNameId, CapabilityType::Edible);

// Get capability properties
auto edibleProps = AssetRegistry::Get().getEdibleProperties(defNameId);
float nutrition = edibleProps.nutrition;
```

---

## Related Documents

- [Needs System](../colonists/needs.md) — What drives colonists to seek capabilities
- [AI Behavior](../colonists/ai-behavior.md) — How colonists select entities
- [Memory System](../colonists/memory.md) — What entities colonists know about
- [Task Registry](../colonists/task-registry.md) — How capabilities trigger task generation
- [Work Types Config](../colonists/work-types-config.md) — Work entries and the table's rows
- [Task Chains](../colonists/task-chains.md) — Multi-step tasks using Carryable entities

---

## Historical Addendum

This document was moved from `docs/design/systems/entity-capabilities.md` during the 2024-12-04 documentation reorganization. Content unchanged except for updated cross-references.

### Original MVP Scope Section (Removed)

The original file had:
```
## MVP Scope

**Phase 1:** Edible, Drinkable, Sleepable (ground only), Toilet (ground only)

**Phase 2:** Harvestable, Haulable, Storable. Actual furniture (beds, latrines).

**Phase 3:** Washable, Recreational, work-related capabilities.
```

