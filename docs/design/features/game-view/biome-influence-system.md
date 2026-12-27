# Biome influence system

Created: 2025-10-26
Status: Design. Blending is built, but narrower than wanted: WOR-1801, "Biomes blend over realistic distances: kilometres, not 500 m".

## Overview

A place on the ground can have a share of more than one biome. Near the line between two planet tiles both have a say, so one ecosystem goes over into the next through a transition zone (an ecotone), not at a hard edge.

The planet itself is sharp: each of its tiles, kilometres across, has one biome ([World generation](../world-generation/README.md)). The blend is made on the ground, from how near a place is to the line.

## What is built

- **The shares.** They blend for about 500 m on each side of the line between two planet tiles. On the line they are even, and at 500 m the other biome's share is gone. The width is the same for every pair of biomes. Where three tiles meet, three biomes can have a share.
- **Who has the ground.** Each biome's share gets waves of its own, and at each spot the highest has the ground. So the border wanders by tens of metres, with small islands and bays of one biome in the other.
- **What follows from it.** The ground is painted by the biome that has the spot, and plants and rocks grow by it too. Movement goes by the ground at a place ([Movement speed modifiers](./biome-ground-covers.md#movement-speed-modifiers)). None of them averages two biomes.

The code and its numbers are in [From the planet's tiles to the ground](/docs/technical/3d-to-2d-sampling.md).

## What is wanted

Realistic widths: kilometres, not 500 m, and different for each pair of biomes, taken from how wide such transitions are on Earth (WOR-1801).

**Gradual**:
- Forest to meadow: a wide ecotone
- Desert to savanna: very gradual moisture change
- Grassland to tundra: slow temperature and vegetation change

**Sharp**:
- Coastline (ocean to land): narrow transition zone
- Cliff face (elevation drop): dramatic change
- Mountain to lowland: narrow, by elevation
- Lava field edge: extreme hazard boundary

Wide enough for realistic ecotones, with distinct regions of pure biome left between them.

## Across an ecotone

As you travel from meadow toward forest:

| Where | Shares | What it is like |
|---|---|---|
| Deep meadow | meadow 100% | Pure meadow, no trees |
| Edge | meadow 95%, forest 5% | Meadow with an occasional pine tree |
| Ecotone | meadow 80%, forest 20% | Mostly meadow, scattered pine trees, some forest floor patches |
| Middle | meadow 60%, forest 40% | Mixed ecosystem, both biomes visible |
| Forest edge | meadow 20%, forest 80% | Mostly forest, an occasional meadow clearing |
| Deep forest | forest 100% | Pure forest |

Plants and resources of both biomes are found in it, each about as often as its biome's share.

## Player experience

### Exploration

- Crossing takes time: not an instant change of biome, but a journey. "We traveled through the ecotone for days before reaching the deep forest."
- First pine trees appear while it still feels like meadow. Then both ecosystems are visible. Then it feels like forest, with an occasional meadow clearing.
- Players remember the journey, not just the destination. Transitions become gameplay spaces.

### Finding the way

- Deep forest core: densest trees, darkest. Pure meadow: open grassland, bright.
- Players orient by it: "We're getting closer to pure forest" or "Forest is thinning"
- They see the ecosystem changing, and can turn back before committing to a new biome.

### Resource strategy

- An ecotone has the resources of several biomes: grass for grazing and wood from trees, mushrooms and wildflowers.
- Pure biomes are specialized. Deep forest: no grass, hard to raise livestock. Pure meadow: no trees, limited wood.
- Settle in an ecotone for mixed resources, moderate in everything, or in a pure biome and trade or travel for the rest.

## Which biomes meet

**Natural neighbours**:
- Ocean, beach, grassland, forest
- Desert, savanna, grassland
- Grassland, forest, mountain, alpine
- Lowland, hill, mountain (by elevation)

**To avoid**:
- Tropical rainforest directly bordering arctic tundra
- Desert immediately next to swamp
- Ocean in the middle of a desert

The planet's climate and height decide which biomes neighbour each other ([Biome types](../world-generation/biomes.md)).

## Seasons

A place's shares don't change with the seasons: a meadow-forest ecotone doesn't shift in winter. Seasonal changes are a separate system on top: snow, frost, the colour of vegetation, water freezing.

## Visual goals

**Gradual change**:
- Walking from meadow to forest feels like a journey
- Each spot slightly different from the last
- No obvious line where biomes meet

**Natural mixing**:
- Pine trees scattered in meadow grass (ecotone)
- Forest floor patches in grass
- Color gradients smooth, not banded

**Hand-crafted feel**:
- Ecotones feel intentionally designed
- Not obviously algorithmic
- Unique per location (procedural variation)

**Recognizable biomes**:
- Despite blending, the player can identify "this is mostly forest"
- Pure biomes clearly distinct
- Transitional state obvious but not confusing

## Open questions

- Is settling in an ecotone too advantageous (access to several biomes)? Should pure biomes have benefits to balance it?
- Can players easily understand where they are in a transition?

## Related documentation

- [Game view overview](./README.md)
- [Biome ground covers](./biome-ground-covers.md): the ground types biomes use
- [Biome transitions](./tile-transitions.md): how transitions look
- [Procedural variation](./procedural-variation.md): how one place differs from the next
- [World generation data model](../world-generation/data-model.md): what a planet tile holds
- [Biome types](../world-generation/biomes.md)
- [Visual style](../../visual-style.md)
