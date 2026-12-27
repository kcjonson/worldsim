# Biome transitions

Created: 2025-10-26
Status: Design

## Overview

How the ground looks where biomes meet. There is no hard edge between two of them: ground covers, colors, and plants mix over a distance.

**Core Philosophy**: Transitions should be beautiful, natural, and tell the story of where ecosystems meet. Every coastline, forest edge, and biome boundary should be unique and hand-crafted feeling.

How wide a transition is, what is built, and what is still wanted (WOR-1801, "Biomes blend over realistic distances: kilometres, not 500 m") are in [Biome influence system](./biome-influence-system.md). The percentages below are a biome's share at a place, to say how far along a transition it is.

## What makes up a transition

### Ground covers

At meadow 70%, forest 30%:
- **Color**: greenish-brown, mostly the meadow's green
- **Texture**: predominantly grass, with patches of forest floor (pine needles, moss)
- **Pattern**: organic mixing, not uniform

Natural-looking mixed ground, not obviously algorithmic.

### Plants

At meadow 80%, forest 20%:
- Wildflowers: abundant
- Pine trees: scattered, sparse
- **Visual**: meadow with an occasional pine tree

The player sees tree density rise gradually on the way to the forest.

### Color palettes

- Meadow: Bright greens, yellow-greens, flower colors
- Boreal Forest: Dark greens, browns, gray-greens
- Desert: Yellows, oranges, tans
- Tundra: Gray-greens, browns, muted colors

One palette goes over into the next with no abrupt change. The player barely notices it from one spot to the next. Over a distance: "The world is getting darker/greener/browner."

## Specific transitions

### Meadow to forest

**Starting point** (meadow 100%):
- Pure grass ground, bright green
- Abundant wildflowers
- No trees
- Open, bright feeling

**Early transition** (meadow 85%, forest 15%):
- Mostly grass, slight brownish tint
- First pine trees appear (sparse)
- Occasional forest floor patch
- Still feels like meadow

**Mid transition** (meadow 60%, forest 40%):
- Mixed grass and forest floor
- Moderate tree density
- Color: Green-brown blend
- Ambiguous - "is this meadow or forest?"

**Late transition** (meadow 25%, forest 75%):
- Mostly forest floor, grass in clearings
- Dense tree coverage
- Dark brown-green color
- Feels like forest now

**Deep forest** (forest 100%):
- Pure forest floor, rich brown
- Very dense trees
- Mushrooms, ferns
- Dark, enclosed feeling

**Player experience**: Days of travel, gradual ecosystem change, memorable journey

### Desert to savanna

**Deep desert** (desert 100%):
- Pure sand ground, yellow-orange
- Dunes, ripples
- Sparse cacti
- Hot, barren

**Desert edge** (desert 70%, savanna 30%):
- Mostly sand, patches of dry grass appearing
- Sand color shifting toward tan
- Occasional acacia tree

**Savanna transition** (desert 40%, savanna 60%):
- Mixed sand and dry grass
- Color: Tan-brown
- Scattered trees increasing

**Deep savanna** (savanna 100%):
- Dry grass ground, brown-green
- Scattered acacia trees
- Warmer, life returning

**Player experience**: Desert giving way to grassland, hope of resources

### Ocean to beach to grassland

A narrow transition.

**Ocean**:
- Deep blue water
- Waves, foam
- Impassable

**Shallow water**:
- Light blue water
- Bottom visible (sand)
- Wading depth

**Beach**:
- Sand ground, white-tan
- Wet at water edge (darker)
- Shells, driftwood
- Narrow zone (50 to 100 m)

**Dune**:
- Mostly sand, grass tufts appearing
- Dune formations
- Beach grass (sparse)

**Grassland**:
- Green grass
- Away from coast

**Player experience**: Dramatic coastal transition, sharp but natural

## Visual goals

### Organic and irregular

**Not uniform**:
- Ground covers aren't mixed evenly
- Clusters, patches, organic patterns
- Procedural variation makes each place unique

**Natural patterns**:
- Forest floor patches cluster (not scattered uniformly)
- Trees cluster in groups (not perfect grid)
- Color varies within a cover (not flat average)

**Hand-crafted illusion**:
- Player thinks "someone carefully placed these trees"
- Not obviously procedural
- Artistic, intentional feeling

### Gradual and smooth

- From one spot to the next the change is subtle; over a distance it is obvious
- No banding: no visible "rings" of the same mix
- Smooth gradient, not stepped
- Natural variation breaks up patterns

### Recognizable and clear

**Despite blending, biomes identifiable**:
- 70% meadow still reads as "meadow"
- 80% forest is clearly "forest"
- Player not confused about environment

**Transition state obvious**:
- The middle of a transition feels transitional
- Not mistaken for a third biome type
- "Mixed forest-meadow" clear

### Beautiful and memorable

**Aesthetic priority**:
- Transitions should be beautiful
- Coastlines worth exploring
- Forest edges inviting
- Desert boundaries dramatic

**Landmark quality**:
- Ecotones are destinations, not just passages
- Players remember specific transition areas
- "That beautiful meadow-forest edge with the scattered pines"

## Variation within a transition

- Two places with the same shares look different: other trees, other patches
- Traveling through an ecotone, no "I've seen this exact transition before"
- Color varies (not flat single color), and so does texture (grass blades, forest floor detail)

## Where three biomes meet

- Rare, special locations
- A complex, rich ecosystem, with the ground, colors, and plants of all three

## Open questions

- Should biome palettes be designed to blend well? Some pairs might clash visually.
- Do transition colors change with the seasons: brown grass and orange leaves in autumn, or only overlays such as snow?

## Related documentation

- [Game view overview](./README.md)
- [Biome influence system](./biome-influence-system.md): where a place's biome shares come from
- [Biome ground covers](./biome-ground-covers.md): the covers that meet
- [Procedural variation](./procedural-variation.md): how one place differs from the next
- [Biome types](../world-generation/biomes.md)
- [Visual style](../../visual-style.md)
- [Ground textures](/docs/technical/ground-textures.md): how two lands meet on screen
