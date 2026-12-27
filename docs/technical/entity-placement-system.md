# Entity Placement System - Technical Specification

## Overview

A declarative system for placing plants, rocks, and other things on the ground. **All placement configuration lives in the asset itself** - biome rules, relationships, everything in one place. Groups provide a way to reference collections of entity types.

**Key Design Decisions:**
- **Asset-centric**: Each asset defines its own complete placement behavior
- **Groups**: Named collections of entity types (e.g., "flowers" = 8 flower types)
- **Dependency graph**: Auto-resolves spawn order from declared requirements
- **Probability-based**: Relationships modify spawn probability, not active clustering

---

## Architecture

```
Asset Definitions (XML)
  └─ biome rules
  └─ groups (self-declared)
  └─ relationships (all inline!)
              │
              ▼
     Dependency Graph Builder
       (topological sort)
              │
              ▼
  globe::PlantPlacement
   (which stand in a chunk)
              │
              ▼
     Placement Executor
  (keeps them, and what has
      become of them)
              │
              ▼
       Spatial Index
    (neighbor queries)
```

`assets::globe::PlantPlacement` (`libs/assets/assets/placement/globe/`) works out what a chunk starts with, on a worker thread (`AsyncChunkProcessor`). `PlacementExecutor` gives it the spawn order, and keeps the result with what has been removed, harvested, or marked since.

---

## Data Model

### 1. Asset Placement (UNIFIED - everything in one place)

```xml
<!-- In assets/world/flora/Mushroom/Mushroom.xml -->
<AssetDef>
  <defName>Flora_Mushroom</defName>
  <!-- ... generator stuff ... -->

  <placement>
    <!-- Biome rules (per-biome, each can have different settings) -->
    <biome name="Forest">
      <spawnChance>0.1</spawnChance>
      <distribution>uniform</distribution>
    </biome>
    <biome name="Wetland" near="Water" distance="2">
      <spawnChance>0.2</spawnChance>
      <distribution>clumped</distribution>
      <clumping>
        <clumpSize min="3" max="8"/>
        <clumpRadius min="0.5" max="1.5"/>
      </clumping>
    </biome>

    <!-- Groups I belong to -->
    <groups>
      <group>mushroom</group>
      <group>fungus</group>
      <group>small_flora</group>
    </groups>

    <!-- MY relationships to OTHER ENTITIES - not surfaces -->
    <relationships>
      <!-- I REQUIRE trees nearby to spawn -->
      <requires group="trees" distance="3.0" effect="required"/>

      <!-- I'm MORE LIKELY near fallen logs -->
      <affinity group="logs" distance="2.0" strength="1.5"/>

      <!-- I AVOID other mushrooms (variety) -->
      <avoids type="same" distance="2.0" penalty="0.3"/>
    </relationships>
  </placement>
</AssetDef>
```

### Two Types of Proximity

**Surface Proximity** (`near` attribute on `<biome>`):
- Controls proximity to a **surface** (`world::Surface`: Mud, Rock, Sand, Water, and the rest)
- Evaluated during biome eligibility check
- Example: Reeds only spawn in Wetland biome within 2 m of Water. A distance under 1 m counts as 1 m

**Entity Relationships** (`<relationships>` element):
- Controls proximity to **other spawned entities** (trees, grass, flowers)
- Evaluated during spawn probability calculation
- Example: Mushrooms more likely near trees

### Distribution Patterns

Each biome can specify a distribution pattern:

| Pattern  | Description | Use Case | Status |
|----------|-------------|----------|--------|
| `uniform` | Random placement | Grass, small debris | ✅ Implemented |
| `clumped` | Groups together in patches | Flower patches, mushroom rings | ✅ Implemented |
| `spaced`  | Maintains minimum distance | Trees, large bushes | ✅ Implemented |

> **Note:** `spaced` keeps its minimum distance across chunk borders too.

```
UNIFORM                    CLUMPED                    SPACED
(random placement)         (patches/groups)           (regular spacing)

  •    •   •               •••    ••                     •       •
    •       •              ••••  •••                  •       •
  •   •  •    •              ••     •••                  •       •
     •    •                     ••••                  •       •
```

### Clumping Parameters

When `distribution="clumped"`:

```xml
<clumping>
  <clumpSize min="3" max="12"/>      <!-- instances per clump -->
  <clumpRadius min="0.5" max="2.0"/> <!-- metres from its middle -->
  <clumpSpacing min="3" max="8"/>    <!-- metres between clump centers: read, but placement doesn't use it -->
</clumping>
```

### Spacing Parameters

When `distribution="spaced"`:

```xml
<spacing>
  <minDistance>2.0</minDistance>     <!-- minimum metres between instances -->
</spacing>
```

A spot holds its plant only when none of its kind that stands before it is within `minDistance`. In a thicket the distance is a little shorter.

### 2. Groups (self-declared membership)

Groups are simply self-declared by assets - no separate file needed. The system collects all assets that declare membership in a group.

```xml
<!-- short_grass.xml -->
<AssetDef>
  <defName>Flora_ShortGrass</defName>
  <placement>
    <biome name="Grassland"><spawnChance>0.5</spawnChance></biome>
    <groups>
      <group>grass</group>
      <group>ground_cover</group>
    </groups>
  </placement>
</AssetDef>

<!-- long_grass.xml -->
<AssetDef>
  <defName>Flora_LongGrass</defName>
  <placement>
    <biome name="Grassland"><spawnChance>0.3</spawnChance></biome>
    <groups>
      <group>grass</group>
      <group>ground_cover</group>
    </groups>
  </placement>
</AssetDef>
```

**Result**: The "grass" group automatically contains both ShortGrass and LongGrass.
Any asset can reference this group in relationships.

---

## Example Use Cases

### "Birch trees clump with other birch and pine trees"
```xml
<!-- In birch.xml -->
<placement>
  <biome name="Forest"><spawnChance>0.2</spawnChance></biome>
  <groups><group>tree</group><group>deciduous</group></groups>

  <relationships>
    <!-- More likely near other birch -->
    <affinity defName="Flora_TreeBirch" distance="5.0" strength="1.8"/>
    <!-- Also likes pine -->
    <affinity defName="Flora_TreePine" distance="5.0" strength="1.3"/>
  </relationships>
</placement>
```

### "Flowers don't clump with themselves but spawn near grass"
```xml
<!-- In daisy.xml (and similar for other flowers) -->
<placement>
  <biome name="Grassland"><spawnChance>0.15</spawnChance></biome>
  <groups><group>flower</group></groups>

  <relationships>
    <!-- Avoid same flower type (variety) -->
    <avoids type="same" distance="1.5" penalty="0.3"/>

    <!-- Boost near any grass -->
    <affinity group="grass" distance="2.0" strength="1.5"/>
  </relationships>
</placement>
```

### "8 flower types in the flowers group"
Each flower declares itself as part of the "flower" group:
```xml
<!-- daisy.xml -->
<groups><group>flower</group></groups>

<!-- rose.xml -->
<groups><group>flower</group></groups>

<!-- ... same for tulip, bluebell, sunflower, lavender, poppy, violet ... -->
```

The system automatically collects all assets declaring `<group>flower</group>`.
Any asset can then reference this group in relationships:
```xml
<relationships>
  <avoids group="flower" distance="1.0" penalty="0.5"/>
</relationships>
```

---

## Execution Flow

1. **Load Time**: Build dependency graph from relationships
   - Topological sort determines spawn order, walking defs and their dependencies by name so the order is the same whatever order assets load in and with every standard library
   - Detect circular dependencies (error)

2. **Per-Chunk Spawn**, kind by kind in the spawn order:
   - The spots a kind may start at are one in each cell of a lattice over the whole planet, cells about `samplePitch`
     metres each way (`world::globe::PlantCells`). A spot is somewhere in its cell, given by the cell and the seed
     alone, and belongs to the one chunk it is in.
   - A spot goes by the biome of the nearest point of the ground mesh. With no rule for that biome, or in water, or
     with the `near` surface too far, nothing starts there.
   - Its chance is the biome's `spawnChance`, scaled by the grove field for spaced flora, times what its
     relationships make of it: 0 for a requirement that isn't met, and the strength or penalty of each affinity or
     avoidance with something near. A plant starts where the spot's own draw comes under that.
   - What stands near a spot is what earlier kinds have there, and its own kind's spots that come before it in an
     order that is drawn too.

   Every number (a spot's place in its cell, its chance, clump size and radius, a clump member's offset, turn, scale,
   tint, and a harvestable's first resource pool) is a hash of the thing's own key on the planet and which draw it is,
   mapped to its range by explicit arithmetic. One spot that stays empty moves no other's numbers, and the numbers are
   the same with every compiler and standard library. A clump's relationships are read at its middle, so its own
   members never thin it; each member still needs any requirement met where it stands, and none within reach of
   something it avoids altogether (penalty 0).

3. **Spatial Index**: filed in cells of 4 m, for O(1) neighbor queries

---

## C++ Data Structures

```cpp
// libs/assets/assets/AssetDefinition.h (existing, with additions)

/// Distribution pattern for asset placement
enum class Distribution { Uniform, Clumped, Spaced };

/// Clumping parameters (existing)
struct ClumpingParams {
    int32_t clumpSizeMin = 3, clumpSizeMax = 12;
    float clumpRadiusMin = 0.5f, clumpRadiusMax = 2.0f;
    float clumpSpacingMin = 3.0f, clumpSpacingMax = 8.0f;
};

/// Spacing parameters (existing)
struct SpacingParams {
    float minDistance = 2.0f;
};

/// Per-biome placement configuration (existing, extended)
struct BiomePlacement {
    std::string biomeName;
    float spawnChance = 0.3f;
    Distribution distribution = Distribution::Uniform;
    ClumpingParams clumping;
    SpacingParams spacing;

    // Surface proximity
    std::string nearSurface;      // e.g., "Water" (empty = no restriction)
    float nearDistance = 0.0f;    // metres from nearSurface
};
```

```cpp
// libs/assets/assets/placement/PlacementTypes.h (NEW)

/// How to reference an entity in relationships
struct EntityRef {
    enum class Type { DefName, Group, Same };
    Type type;
    std::string value;  // defName or group name (empty if Same)
};

/// A single relationship rule (parsed from asset XML)
struct PlacementRelationship {
    enum class Kind { Requires, Affinity, Avoids };
    Kind kind;
    EntityRef target;           // What we relate to
    float distance = 5.0f;      // Radius for neighbor check
    float strength = 1.0f;      // Multiplier (for affinity)
    float penalty = 0.5f;       // Multiplier (for avoids), clamped to 0..1: an avoidance only lowers the chance
    bool required = false;      // For requires: must exist to spawn?
};
```

```cpp
// libs/assets/assets/AssetDefinition.h (extended PlacementParams)

struct PlacementParams {
    std::vector<BiomePlacement> biomes;              // Existing
    std::vector<std::string> groups;                 // NEW: groups I belong to
    std::vector<PlacementRelationship> relationships; // NEW: entity relationships
};

// In AssetRegistry - built at load time
// std::unordered_map<std::string, std::vector<std::string>> m_groupIndex;
// Maps group name → list of defNames that declared membership
```

---

## File Structure

```
libs/assets/assets/
├── placement/
│   ├── PlacementTypes.h          # Enums, structs (above)
│   ├── DependencyGraph.h/.cpp    # Topological sort
│   ├── AsyncChunkProcessor.h     # Has chunks placed on workers
│   ├── PlacementExecutor.h/.cpp  # Keeps what stands, and what became of it
│   ├── SpatialIndex.h/.cpp       # Neighbor queries
│   └── globe/
│       ├── PlantRules.h/.cpp     # The definitions, in placement's terms
│       ├── PlantPlacement.h/.cpp # Which plants and rocks a chunk starts with
│       └── GroundAround.h/.cpp   # The ground of a chunk, and past its border
├── AssetDefinition.h             # PlacementParams
└── AssetRegistry.cpp             # Parses <placement>, builds the group index

assets/world/**/*.xml             # <placement> in each definition
```

---

## Not built

Lua placement scripts, for truly custom cases, only if the XML proves insufficient.

---

## Performance Considerations

| Operation | Complexity |
|-----------|------------|
| Dependency graph build | O(E + V) one-time |
| Spatial index insert | O(1) |
| Spatial index query | O(k) entities in nearby cells |
| Per-spot spawn decision | O(R * k) for R relationships |

**Memory**: ~700 KB per active chunk placement (dominated by spatial index)

**Optimizations**:
- Pre-computed defName→relationships lookup tables
- Early exit if required dependency has no matches
- Chunks placed side by side on worker threads

---

## Design Decisions

1. **Unified configuration**: All placement config lives in the asset itself:
   - Biome rules (where can I spawn?)
   - Group memberships (what am I?)
   - Relationships (who do I spawn near/avoid?)

   No separate registry files - everything in one place.

2. **Self-declared groups**: Assets declare what groups they belong to. The system builds a group index at load time from all asset definitions.

3. **Borders don't show**: whether a plant stands is a question about its place alone, so what a chunk holds does not depend on which chunks were placed before it ([World coordinates](./world-coordinates.md) section 8). A chunk works out the spots past its border that have a say in its own just as their chunks do, with their ground, biome, water, spacing, and relationships, as far out as that goes. When the ground it asked for past the border was too little to be sure, it does the chunk again with twice as much.

4. **Conflicting affinities**: Multiplicative - all applicable modifiers multiply together. Simple, predictable, no priority system needed initially.
