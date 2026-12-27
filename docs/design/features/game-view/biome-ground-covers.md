# Biome Ground Covers

Created: 2025-10-26
Status: Design / Initial Catalog

## Overview

This document defines the **ground cover types**: what's underfoot in each biome, how it looks, and what it does to walking and building.

- **Ground covers** (this doc): the physical surface - grass, dirt, sand, rock, mud, snow
- **Biomes** (separate system): ecological zones that use ground covers - meadow, boreal forest, tundra, desert
- **Seasonal overlays** (separate, not built): snow, frost, wetness - temporary coverage on top of ground covers

## From biome to ground

1. The planet gives each of its tiles, kilometres across, a biome ([World generation](../world-generation/README.md)).
2. Near the line between two tiles both have a share, and at each spot one of them has the ground ([Biome influence system](./biome-influence-system.md)).
3. That biome's list of patches gives the ground there. Patches come from waves 10 to 22 m long, so they have smooth edges.
4. Beside water there is mud, in a band up the bank that swells to a few metres, shrinks, and is gone in places. Rock and snow take none.

So every spot has one ground cover. Two that meet are drawn over one another along the edge ([Ground textures](/docs/technical/ground-textures.md)).

The surfaces the game has are Grass, GrassTall, GrassShort, GrassMeadow, Dirt, Sand, Rock, Snow, and Mud, each a ground def in `assets/world/ground`. Water is not one of them: it is an outline laid over the ground. Nor is the forest floor: it is a tint on the grass covers under the trees of temperate, boreal, and montane forests. A wetland cover isn't built.

## Ground Cover Types

### Grass Cover

**Physical Description**:
- Living grass blades, herbaceous plants
- Soft, organic surface
- Green color range (varies by biome/climate)

**Visual Appearance** [OPEN QUESTION - palette needed]:
- Color: Green (yellow-green to blue-green range)
- Texture: Soft, living, organic
- Decorations: Grass tufts, small flowers
- Variation: Coverage density, health, color shifts

**Gameplay Properties**:
- Movement: 0.97x (GrassShort) to 0.88x (GrassTall); see [Movement speed modifiers](#movement-speed-modifiers)
- Traversability: Fully passable
- Building: Excellent foundation

**Used By Biomes**:
- Temperate meadow
- Temperate grassland (prairie)
- Savanna (dry grass variant)
- Tundra (short grass variant)
- Any biome clearings/edges

**Biome Variations**:
- Temperate: Lush green, tall
- Savanna: Dry yellow-brown, sparse
- Tundra: Short, brown-green, hardy
- Alpine meadow: Short, vibrant green

### Forest Floor Cover

**Physical Description**:
- Decomposing organic matter (leaf litter, pine needles)
- Moss, low plants, undergrowth
- Darker, richer soil visible

**Visual Appearance** [OPEN QUESTION - palette needed]:
- Color: Brown to dark brown, green moss patches
- Texture: Organic, layered, damp
- Decorations: Fallen leaves, twigs, mushrooms, ferns
- Variation: Leaf type (deciduous vs coniferous), moss coverage

**Gameplay Properties**:
- Movement: the surface under it decides; see [Movement speed modifiers](#movement-speed-modifiers)
- Traversability: Fully passable
- Building: Good (clear trees first)

**Used By Biomes**:
- Temperate deciduous forest
- Temperate coniferous forest
- Boreal forest (pine needle variant)
- Tropical rainforest (thick litter variant)

**Variants by Forest Type**:
- Deciduous: Colorful fallen leaves, rich brown
- Coniferous: Pine needles, reddish-brown, aromatic
- Tropical: Thick green undergrowth, wet appearance, vibrant

### Dirt/Bare Soil Cover

**Physical Description**:
- Exposed soil, minimal vegetation
- Clay, loam, or sandy soil
- Compacted or loose

**Visual Appearance** [OPEN QUESTION - palette needed]:
- Color: Brown range (tan to dark brown)
- Texture: Earthy, bare, mineral
- Decorations: Small rocks, rare hardy weeds
- Variation: Soil composition (clay/loam/sand), moisture, compaction

**Gameplay Properties**:
- Movement: Dirt 1.00x (normal), Mud 0.55x
- Traversability: Fully passable
- Building: Good

**Used By Biomes**:
- Sparse vegetation areas
- Eroded regions
- Badlands
- Transitional zones

**Context-Dependent Appearance**:
- Path dirt: Compacted, lighter color, worn
- Farmland dirt (tilled): Rich dark brown, furrows
- Barren dirt: Dusty, lifeless, cracked
- Player-created: Cleared land, construction sites

### Sand Cover

**Physical Description**:
- Fine granular material (silica, mineral grains)
- Shifting, soft surface
- Dry or wet

**Visual Appearance** [OPEN QUESTION - palette needed]:
- Color: White to tan (beach) or yellow to orange (desert)
- Texture: Fine grain, ripple patterns
- Decorations: Shells (beach), dunes (desert), sparse plants
- Variation: Grain size, wetness, ripple patterns

**Gameplay Properties**:
- Movement: 0.75x (soft shifting surface)
- Traversability: Passable but difficult
- Building: Poor (requires foundations)

**Used By Biomes**:
- Desert biome (hot)
- Coastal biome (beach)
- Dune biome
- Cold desert

**Variants**:
- Beach sand: White/tan, wet at water edge, shells, smooth
- Desert sand: Yellow/orange, dry, dune formations, ripples
- Volcanic sand: Black/dark gray, coarse

### Rock/Stone Cover

**Physical Description**:
- Exposed bedrock, boulders, rocky surface
- Hard, mineral, weathered
- Little to no soil

**Visual Appearance** [OPEN QUESTION - palette needed]:
- Color: Gray to brown (depends on geology)
- Texture: Hard, angular, cracked
- Decorations: Lichen, moss, loose stones
- Variation: Rock type, weathering, crack patterns

**Gameplay Properties**:
- Movement: 1.05x on flat rock, impassable on cliffs/boulders
- Traversability: Formation-dependent
- Building: Excellent if flat, impossible on cliffs

**Used By Biomes**:
- Mountain biome
- Rocky desert
- Badlands
- Cliff faces
- Alpine (above tree line)

**Variants**:
- Flat rock: Walkable, lichen-covered
- Boulder field: Scattered large rocks, gaps
- Cliff face: Vertical, impassable
- Scree: Loose stones, unstable

### Wetland/Swamp Cover

**Physical Description**:
- Waterlogged soil, standing water, organic muck
- Saturated, soft, unstable
- Rich vegetation (reeds, moss)

**Visual Appearance** [OPEN QUESTION - palette needed]:
- Color: Dark green-brown, murky
- Texture: Wet, organic, tangled
- Decorations: Reeds, lily pads, moss, insects
- Variation: Water visibility, vegetation density

**Gameplay Properties**:
- Movement: Mud 0.55x (trudging through muck)
- Traversability: Passable but difficult
- Building: Impossible (unstable ground)

**Used By Biomes**:
- Swamp biome
- Wetland biome
- River floodplains
- Marsh biome
- Bog biome

**Variants**:
- Swamp: Standing water, trees (via entities)
- Marsh: Grasses, reeds, seasonal flooding
- Bog: Peat, moss, acidic, spongy

### Water Surface

**Physical Description**:
- Liquid water, not ground per se
- Depth variable (shallow to deep)

**Visual Appearance** [OPEN QUESTION - palette needed]:
- Color: Light blue (shallow) to dark blue (deep)
- Texture: Ripples, waves, reflective
- Decorations: Foam, fish, water plants
- Variation: Clarity, depth, wave patterns

**Gameplay Properties**:
- Movement: 0.50x wading a fordable stream, impassable deeper
- Traversability: Depth-dependent
- Building: Impossible (except docks at edge)

**Used By Biomes**:
- Ocean biome
- Lake biome
- River biome
- Coastal biome

**Variants**:
- Shallow water: Light blue, bottom visible, wading
- Deep water: Dark blue, opaque, impassable
- Murky water: Green-brown (swamp), low visibility
- Clear water: Turquoise (tropical), high visibility

## Which biome has which ground

What is built (`world::globe::groundRulesOf`):

| Biome | Mostly | With patches of |
|---|---|---|
| Forests, tropical to boreal and montane | Grass | GrassTall, Dirt |
| Savanna, temperate and alpine grassland | Grass | GrassTall, GrassShort, GrassMeadow, Dirt |
| Deserts, hot and cold, semi-desert, and xeric shrubland | Sand | Rock |
| Arctic tundra and polar desert | Snow | Rock |
| Alpine tundra | Rock | Snow |
| Beach | Sand | Rock |
| Wetlands | Water over Sand | islands of GrassTall |
| Sea and lake | Water over Sand | |

What is wanted beyond it:
- **Boreal forest**: a floor of pine needles, with grass in clearings
- **Temperate deciduous forest**: a floor of leaf litter, with grass in clearings
- **Tropical rainforest**: thick litter, with some wetland where very humid
- **Tundra**: short brown grass and rock, with snow only while it lies
- **Savanna**: dry grass, with bare patches of dirt
- **Alpine**: rock, with alpine meadows, and snow at high elevation
- **Coast**: sand, with grass on the dunes and some rocky shores
- **Swamp and marsh**: wetland cover, with shallow water
- **Badlands**: exposed soil, with eroded rock

## Gameplay Properties by Ground Cover

### Movement Speed Modifiers

Every mover walks at his own speed times the modifier of the ground under him, which is what the player sees there: inside the waterline he wades, and elsewhere he walks at the pace of the surface drawn under him, the same wobbly edge the ground is painted with, with no blending between surfaces. A built floor wins over whatever is under it: a Wood floor laid over Sand walks at the floor's 1.15, and a floor whose modifier is 1 walks at 1.

| Surface | Modifier |
|---------|----------|
| Rock | 1.05 |
| Dirt | 1.00 |
| GrassShort | 0.97 |
| Grass | 0.95 |
| GrassMeadow | 0.92 |
| GrassTall | 0.88 |
| Sand | 0.75 |
| Snow | 0.65 |
| Mud | 0.55 |
| Water, wading a fordable stream | 0.50 |

Each land surface's modifier is its ground def's `<speedModifier>` (`assets/world/ground`). Water has no ground def; a mover only stands inside the waterline where a stream is shallow enough to wade, and that pace is `<wadingSpeedModifier>` in `assets/config/terrain/terrain.xml`. Deeper water is impassable. Route choice does not weigh the ground: a route is the shortest, not the quickest.

### Building Suitability

- **Grass**: Excellent
- **Forest Floor**: Good (clear trees first)
- **Dirt**: Good
- **Sand**: Poor (requires foundations)
- **Rock**: Excellent (if flat), impossible (if cliff)
- **Wetland**: Impossible (too soft)
- **Water**: Impossible (except docks at edge)

### Resource Availability

Determined by biome, not ground cover directly, but influenced:
- **Grass cover** → Foraging, grazing, farmable
- **Forest floor** → Mushrooms, wood nearby (from tree entities)
- **Sand** → Minimal resources, glass-making
- **Rock** → Mining (stone, ore, gems)
- **Wetland** → Unique plants, fishing, peat
- **Water** → Fishing

## Seasonal Overlay System

**Note**: This section is informational - detailed design in separate document.

### Snow Coverage

**Not a ground cover** - overlays existing covers:
```
Ground: Grass cover (permanent)
Snow overlay: 80% coverage (seasonal)
Visual: Mostly white with grass patches showing through
Thaw: snow melts once the place warms above freezing, grass visible again
```

**Coverage Percentage**:
- 0%: Bare ground visible
- 50%: Patchy snow, ground showing through
- 100%: Fully covered, white blanket

**Varies By**:
- Temperature and snowfall at the place, from the climate and weather (0% while it stays above freezing)
- Elevation (higher = more snow)
- Climate zone (arctic = permanent, temperate = seasonal)

### Other Seasonal Effects

**Frost** (nights below freezing):
- Grass cover appears frost-tipped (white edges)
- Ground slightly lighter color
- Temporary morning effect

**Wetness** (rain, snowmelt):
- Ground covers appear darker when wet
- Puddles on dirt/rock
- Temporary visual effect

## Open Questions

### Visual Palette Decisions

**Ground Cover Colors**:
- Specific color values for each cover type?
- How much variation within each type?
- Biome-specific color shifts (tropical grass vs temperate grass)?

**Blending Appearance**:
- Sharp transitions or smooth gradients between covers?

### Ground Cover Variants

**Sub-Types Needed?**:
- Forest floor: deciduous vs coniferous as distinct types or variants?

### Seasonal Dynamics

**Dynamic Appearance**:
- Does grass turn brown in summer drought?
- Wetland flooding/drying with seasons?
- Dirt moisture appearance changes?

## Related Documentation

**3D World Generation** (data source):
- [World Generation Overview](../world-generation/README.md) - Complete 3D system
- [Biome Types](../world-generation/biomes.md) - Biome catalog and which ground covers they use
- [Data Model](../world-generation/data-model.md) - What a planet tile holds, and how the ground reads it

**2D Game View** (this folder):
- [Game View Overview](./README.md) - How 2D rendering works
- [biome-influence-system.md](./biome-influence-system.md) - Where a place's biome shares come from
- [tile-transitions.md](./tile-transitions.md) - How ground covers transition visually
- [procedural-variation.md](./procedural-variation.md) - Ground cover variation

**Visual Style**:
- [visual-style.md](../../visual-style.md) - Overall visual aesthetic

**Future Documentation**:
- Snow and seasonal overlays (planned)

**Technical Implementation**:
- [Ground Textures](/docs/technical/ground-textures.md) - how the ground is drawn, and how two lands meet

## Revision History

- 2025-10-26: Moved to game-view folder, added 3D world context, fixed outdated references
- 2025-10-26: Removed snow as ground cover type, now treated as seasonal overlay
- 2025-10-26: Complete rewrite from tile-types to ground covers with biome percentage blend system
