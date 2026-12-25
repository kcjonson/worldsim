# World Data Model

Created: 2025-10-26
Status: Design

## Overview

The world generation system produces a **spherical planet data model** that serves as the "source of truth" for all terrain, climate, and biome information. The 2D gameplay samples this model to provide infinite, consistent terrain as the player explores.

**Key Architectural Decision**: Spherical tiles store **single definitive biomes** (sharp boundaries). Blending happens during 2D sampling, not in the world data. This makes world generation simpler, data smaller, and sampling faster.

This document describes **what data is produced** (conceptually) and **how the 2D game uses it**, without specifying implementation details.

## Core Concept

**The Spherical World as Source of Truth**:
- World generation creates a complete 3D sphere subdivided into tiles
- Each tile has properties (elevation, biome, climate, etc.)
- Each tile stores ONE definitive biome (no transition data)
- The 2D game "samples" this sphere at specific coordinates
- Blending between biomes happens during 2D sampling at tile boundaries
- Walking in 2D = moving along the sphere's surface
- The world wraps (walk far enough east → return to starting point)

**Analogy**: The spherical world is like a globe with colored regions. The 2D game is like looking through a magnifying glass that smoothly blends colors where regions meet.

## Spherical World Structure

### Sphere Subdivision

**Conceptual Model**: The sphere is divided into many small regions (tiles)

**Properties**:
- Each tile has a position on the sphere (latitude/longitude)
- Tiles form a mesh covering the entire planet surface
- Tiles are roughly equal in area (not perfectly geometric)
- Higher resolution = more tiles = finer detail

**Example Resolutions** (tiles = 10n²+2 for subdivision n):
- n=224: ~501,762 tiles (~50km per tile on Earth-sized planet)
- n=1449: ~21,024,202 tiles (~5km per tile) — current design target
- n=2048: ~41,943,042 tiles (~2.5km per tile)

**Scale Perspective**:
- Medium resolution spherical tile (n=1449): ~5km across
- 2D gameplay tile: ~1m across
- **One spherical tile contains ~25 million 2D tiles!**

**Technical implementation**: The sphere is divided using a Goldberg polyhedron
grid — 20 icosahedron faces paired into 10 rhombi, each subdivided into an n×n
lattice of vertex-centered hex tiles. This yields exactly 10n²+2 tiles: 10n²
hexagons (from the rhombus interior vertices) plus exactly 12 pentagon tiles at
the 12 icosahedron vertices (including both poles). The hex lattice closes cleanly
across all rhombus edges with no seams. From the game design perspective: "the
sphere is divided into many near-equal hexagonal tiles, with 12 pentagons."

### Tile as Fundamental Unit

Each tile on the sphere represents a region of the planet and stores:

**Geographic Data**:
- Position (latitude, longitude)
- Elevation (height above/below sea level)
- Water depth (if underwater, depth of ocean)

**Climate Data**:
- Temperature (annual mean, seasonal variation)
- Precipitation (annual total, seasonal pattern)
- Wind patterns (prevailing wind direction and speed)
- Moisture/humidity levels

**Ecological Data**:
- **Biome type** (single, definitive - NO transition data)
- Vegetation density

**Geological Data**:
- Parent tectonic plate
- Proximity to plate boundaries
- Soil type (derived from geology)

**Hydrological Data**:
- River presence (is there a river here?)
- River flow direction
- Water accumulation (watershed size)
- Lake presence

**Snow/Ice Data**:
- Seasonal snow (months per year with snow)
- Permanent snow/ice
- Glacier presence and thickness

**Example Tile**:
```
Tile #52341 on sphere:
  Position: 35.2°N, 118.5°W
  Elevation: 420m above sea level
  Temperature: 18°C average (8°C winter, 28°C summer)
  Precipitation: 350mm/year (winter rain, summer dry)
  Biome: Xeric Shrubland  ← Single definitive biome
  Vegetation Density: 0.4
  Tectonic Plate: Plate #4 (Oceanic)
  Plate Boundary Distance: 50km
  River: No
  Snow: None (too warm)
```

**Note**: No "secondary biome" or "transition factor" - the tile IS shrubland. Adjacent tiles might be different biomes, and blending happens when sampling for 2D rendering.

## Global Data Structures

In addition to per-tile data, the world model stores global information:

### Tectonic Plates
- List of all plates
- Plate boundaries
- Plate types (continental vs. oceanic)
- Movement vectors
- Historical collision zones

**Use**: Understanding geological context, resource distribution

### Water Bodies
- List of oceans, seas, lakes
- Size, depth, connectivity
- Shoreline definition

**Use**: Navigation, fishing, strategic planning

### River Networks
- Major rivers and tributaries
- Flow paths (which tiles the river crosses)
- River size (flow rate)
- Source and mouth locations

**Use**: Water access, agriculture, trade routes

### Mountain Ranges
- Named/identified mountain chains
- Peak locations and elevations
- Range extents

**Use**: Strategic features, resources (mining), challenge areas

### Climate Zones
- Identified regions (tropical, temperate, polar)
- Climate zone boundaries

**Use**: High-level understanding of planet structure

## Data Resolution vs. Detail

**Conceptual Trade-off**:
- **Higher resolution** = More tiles = Finer detail = Longer generation + more storage
- **Lower resolution** = Fewer tiles = Coarser detail = Faster generation + less storage

**Implications for 2D Gameplay**:
- High resolution world: More frequent biome changes, finer terrain detail
- Low resolution world: Larger uniform regions, broader features

**Recommended Approach**:
- Generate high-level structure at moderate resolution (100k tiles)
- Use procedural detail generation for fine features in 2D view
  - Example: World tile says "forest", 2D game places individual trees procedurally
  - Example: World tile says "river", 2D game draws meandering river path

**Hybrid Model**:
- World model: Macro-scale (continents, mountains, biomes)
- 2D game: Micro-scale (individual trees, rocks, buildings)
- Both use same seed → consistent detail

## Sampling the Spherical World for 2D Gameplay

### The Sampling Problem

**Challenge**: The spherical world is 3D with sharp biome boundaries, but gameplay needs smooth 2D terrain with natural transitions

**Solution**: Sample the sphere at player's current location and apply blending at tile boundaries

### Asking at a Place

A place on the ground is a point on the planet ([World coordinates](../../../technical/world-coordinates.md)), so the planet can be asked about it directly:

1. The place gives the tile it is in
2. That gives elevation, climate, and biome
3. Near the line between two tiles, both have a say in the biome, and it blends
4. The rest is detail made from the seed and the place

Most places are far from any line, and get one tile's answer.

### Chunk Loading and Optimization

The ground is made in **chunks**, about 512 m by 512 m, near whoever needs them: every colonist and animal, everything the player has built, and the camera. A chunk nobody needs is dropped, and comes back the same from the planet, the seed, and the place.

- Only what play has changed needs keeping. A saved game stays small, and holds the whole planet
- Two chunks agree exactly where they meet, so nothing shows that there are any

**One planet**:
- Walk east or west and you come back to where you started, sooner the nearer you are to a pole
- Walk north and you reach the pole, go round the Polar Rock, and carry on down the other side
- The planet has only so much ground, but far more than a colony will see

**Technical Implementation**: [Chunk management](/docs/technical/chunk-management-system.md) and [From the planet's tiles to the ground](/docs/technical/3d-to-2d-sampling.md).

### Biome Blending at Boundaries

**Spherical Data** (sharp boundaries):
```
Tile A: Temperate Forest
Tile B: Temperate Grassland (neighbor to A)
```

**On the ground at the boundary**:
```
Position 400m from boundary (inside Tile A):
  → Distance 400m < blend threshold 500m
  → Blend: 90% Forest, 10% Grassland

Position 200m from boundary (inside Tile A):
  → Distance 200m < blend threshold 500m
  → Blend: 70% Forest, 30% Grassland

Position 0m (exactly at boundary):
  → Calculate blend: 50% Forest, 50% Grassland

Position 200m from boundary (inside Tile B):
  → Distance 200m < blend threshold 500m
  → Blend: 30% Forest, 70% Grassland

Position 600m from boundary (inside Tile B):
  → 100% Temperate Grassland
```

**Blend Width**: 500m to each side today
- Wider blend: More gradual ecotones, softer transitions
- Narrower blend: Sharper boundaries, more distinct regions

**Different Blends for Different Biome Pairs** (future):
- Forest → Grassland: Wide gradual transition (500m)
- Desert → Ocean: Sharp coastline (50m)
- Mountain → Alpine: Elevation-based (varies with slope)

**2D Rendering**:
- A biome's share, with slow waves over it, decides which one has the ground at each spot
- Gradual ecotone (transition zone) between biomes
- Matches real-world ecology (biomes don't have hard lines)

### Elevation and Terrain

**Spherical Data**: Tile elevation (e.g., 420m)

**2D Rendering**:
- If elevation-based gameplay: Slopes, cliffs, building restrictions
- If visual only: Shading/coloring to indicate height
- Rivers flow downhill (based on elevation data)

**Slope Calculation**: Compare elevation of neighboring tiles
- Flat if similar elevation
- Slope if gradual change
- Cliff if sharp change

**Elevation can also be interpolated at boundaries** (similar to biome blending):
- Smooth elevation transitions between spherical tiles
- Prevents abrupt elevation changes

### Climate and Weather

**Spherical Data**:
- Temperature: 18°C average
- Precipitation: 350mm/year
- Wind: Westerly 15km/h

**2D Gameplay Effects**:
- Temperature affects colonist comfort, crop growth
- Precipitation determines water availability
- Wind affects weather events, windmill efficiency

**Seasonal Variation**:
- Spherical data includes seasonal patterns
- 2D game shows current season (based on in-game date)
- Temperature/precipitation vary seasonally

### Rivers and Water

**Spherical Data**: River network (which tiles have rivers, flow directions)

**2D Rendering**:
- Render river as blue path through tiles
- River width based on flow rate (larger rivers wider)
- Meanders and details added procedurally (consistent with seed)

**Lakes and Oceans**:
- Tiles marked as water (ocean, lake)
- 2D game renders as blue regions
- Coastlines defined by land/water boundary

### Poles and Extreme Latitudes

**Handling** ([World coordinates](../../../technical/world-coordinates.md) has the design):
- Distances are true and things are their usual size at every latitude
- North is always up, and the camera stops a little short of each pole, with the Polar Rock near the top of the screen at any zoom (near the bottom at the south pole)
- Within 50 km of a pole the player can't land, and no floor, wall, furniture, or field can be placed: "the ground is unbuildable". Colonists can walk there and drop things
- Each exact pole is a thing of its own in data, North Pole or South Pole, and nothing else spawns on it. It currently looks like a plain grey rock, about 2 m across, and has a funny note in the inspector
- The ground at a pole is whatever the planet has there. If that is water, the rock stands out of it. In open sea it stays under unexplored ground, because no colonist can walk there

**Example**: The ground at 89°N (near North Pole)
- Tile data: Arctic tundra, -30°C, permanent ice
- The ground: an icy, barren landscape
- A colonist who walks a lap round the pole is back quickly (the circle is small)

## World Wrapping

**East-West Wrapping**:
- Walking east continuously → eventually wrap around planet
- Spherical longitude wraps: 179.9°E → 180° → -179.9°W → ... → 0° → back to start
- There is no line to cross and nothing to teleport: the ground goes on round the planet

**Over the Poles**:
- Walking north → reach the North Pole (90°N), go round the Polar Rock, and carry on south down the other side
- The South Pole is the same
- The camera doesn't cross: it stops short, and the player pans round or jumps to a colonist on the far side

**Implications**:
- Planet feels infinite when traveling along latitude
- Planet has a clear "top" and "bottom", and north is always up on screen
- Realistic for spherical world

## Data Persistence

**Save Game** (not built): Stores where things are as places, three whole numbers from the planet's centre, with the planet's radius and the game state ([World coordinates](../../../technical/world-coordinates.md) sections 3 and 10.3). Latitude and longitude are worked out from a place, never stored

**World Data**: Stored separately from save game
- A world is kept when the player lands on it, not on every Generate, as one file in `worlds/` in the game's user data folder (`%LOCALAPPDATA%\kcjonson\world-sim\worlds` on Windows)
- The file is named by its seed and a hash of the tile data and every planet parameter, since one seed with other settings is another planet. Landing on the same world again makes it the newest and adds no second file
- The 10 newest worlds are kept, and the oldest past that are deleted after each save
- There are no saved games yet. Once there are, a world that a saved game uses is kept whatever its age
- Can generate new colony on same world (different landing site)
- Can share worlds between players (send world file or seed+parameters)

**Regeneration**: Same seed + same parameters = identical world
- Useful for multiplayer (all players generate same world)
- Useful for sharing interesting worlds

## Performance Considerations

**Data Size**:
- 21,000,000 tiles × ~150 bytes per tile = ~3.15GB world data (simplified vs. transition data)
- Reasonable for modern systems
- Higher resolution = more data (linear growth)

**Asking and chunks**: the tile at a place is worked out, not searched for. [World coordinates](../../../technical/world-coordinates.md) section 13.1 has the budget for making a chunk.

## Procedural Detail Generation

**Key Insight**: Spherical world provides macro-scale data, 2D game adds micro-scale detail

**Macro (from spherical world)**:
- This region is "temperate deciduous forest"
- Elevation ~300m
- Moderate precipitation
- No rivers

**Micro (generated in 2D game)**:
- Place individual trees (oak, maple)
- Add rocks, bushes, flowers
- Create terrain noise (small bumps, hollows)
- All using same seed → consistent if revisited

**Benefits**:
- Spherical world stays manageable size
- 2D view has rich detail
- Detail is consistent (seed-based)

**Example**:
```
Spherical tile #52341: "Deciduous forest, 320m elevation"
2D game when player visits:
  - Reads noise at the place (using the seed)
  - Places 50 trees based on noise pattern
  - Adds 20 bushes, 100 flowers
  - Creates small elevation variations (±5m)
  - If player returns later: same trees, same rocks (seed-based)
```

## Example: Walking Across a Continent

**Player Journey**: Walk from coast → mountain → desert (200km)

**Spherical Tiles Crossed**: ~40 tiles (at 5km resolution)

**Tile Sequence** (sharp boundaries in world data):
1. Tile #1001: Coastal, temperate rainforest, 50m elevation, high precipitation
2. Tile #1002: Inland, temperate forest, 150m elevation, moderate precipitation
3. Tile #1003: Foothills, montane forest, 600m elevation, moderate precipitation
4. Tile #1004: Mountain, alpine tundra, 2400m elevation, low temp, snow
5. Tile #1005: Mountain descent, montane forest, 900m elevation (leeward side)
6. Tile #1006: Rain shadow, semi-desert, 400m elevation, low precipitation
7. Tile #1007: Desert, hot desert, 250m elevation, very low precipitation

**2D Gameplay Experience** (smooth transitions via sampling):
- **Km 0-29**: Pure temperate rainforest (Tile #1001, far from boundaries)
- **Km 29-30**: Rainforest → Temperate forest transition (boundary blending)
- **Km 30-59**: Pure temperate forest (Tile #1002)
- **Km 59-60**: Temperate → Montane forest transition
- **Km 60-89**: Pure montane forest (Tile #1003), elevation increasing
- **Km 89-90**: Montane forest → Alpine tundra transition, getting cold
- **Km 90-119**: Pure alpine tundra (Tile #1004), snowy peak
- **Km 119-120**: Alpine → Montane transition, descending
- **Km 120-149**: Pure montane forest (Tile #1005), leeward side
- **Km 149-150**: Montane → Semi-desert transition (rain shadow effect!)
- **Km 150-179**: Pure semi-desert (Tile #1006), getting dry
- **Km 179-180**: Semi-desert → Hot desert transition
- **Km 180-200**: Pure hot desert (Tile #1007)

**Data Driving Experience**:
- Sharp boundaries in spherical data (~1km transitions during sampling)
- 99% of journey is "pure" biome (fast rendering)
- Smooth, realistic transitions at boundaries (blending)
- All consistent with spherical world model
- Player experiences continuous, believable world

## Architectural Benefits Summary

**Compared to storing transitions in spherical data:**

✅ **Simpler World Generation**:
- No transition calculation during generation
- Each tile: "What biome IS here based on climate?" (simple)
- No neighbor checking, no percentage calculation
- Faster generation

✅ **Smaller Data Footprint**:
- ~3.15GB vs. ~4.2GB (no transition data stored)
- Simpler data structure
- Easier serialization

✅ **Faster Sampling**:
- 99%+ of queries: Fast path (single tile lookup)
- <1% of queries: Slow path (neighbor queries + blend)
- Average query time: Much faster

✅ **More Realistic**:
- Large pure regions (matches real ecology - forests are mostly forest)
- Narrow ecotones at boundaries (matches real transition zones)
- Scale-appropriate (transitions ~500m, not 30km)

✅ **More Flexible**:
- Adjust blend width without regenerating world
- Different blend distances for different biome pairs
- Different blending algorithms possible
- Can vary by zoom level

✅ **Clean Architecture**:
- World gen: "Define what IS at each location"
- 2D sampler: "How do I present this visually?"
- Clear separation of concerns

## Edge Cases

### Landing Near Pole

**Scenario**: Player lands at 85°N

**Implications**:
- Only just legal on the smallest planet (0.1 Earth radii). 85°N there is 56 km from the pole, and landing is refused within 50 km. On an Earth-size planet it is 556 km away
- Short way round the planet: 349 km on the smallest, 3,490 km on an Earth-size one
- Extreme cold (Arctic climate)
- Polar day/night (sun may not set in summer, not rise in winter - if modeled)

**2D Gameplay**: Works normally, but feels different (intentional)

### Landing on Small Island

**Scenario**: Player lands on 5km diameter island (archipelago world)

**Implications**:
- Limited land area from spherical data
- Ocean in all directions beyond island
- Expansion requires boats (if implemented) or island-hopping

**2D Gameplay**: Island boundaries clear (ocean tiles surround land tiles)

### Crossing the Date Line

**Scenario**: Player crosses 180° longitude (International Date Line equivalent)

**Implications**:
- Longitude wraps: 179.9°E → -179.9°W
- Should be seamless in 2D view

**2D Gameplay**: No visible discontinuity (chunk loading handles wrap)

## Future Enhancements

**Dynamic World Changes**:
- If seasons modeled: Snow coverage changes over time
- If terraforming: Player actions modify spherical data (drain lake, plant forest)
- If climate shifts: Temperature/precipitation change gradually

**Multi-Resolution Data**:
- Store world at multiple resolutions (Level-of-Detail)
- Coarse data for global view, fine data for local play
- Generate fine detail on-demand

**Streaming**:
- For very large worlds, don't load entire sphere into memory
- Stream tiles from disk as needed
- Similar to modern open-world games

**Adaptive Blending**:
- Biome pair-specific blend distances (forest-grass: 500m, desert-ocean: 50m)
- Elevation-influenced blending (steep mountains: sharper transitions)
- Seasonal variation in blend appearance

## Summary

**Key Takeaways**:

1. **Spherical tiles store single definitive biomes** - No transition data in world model
2. **Blending happens during 2D sampling** - At spherical tile boundaries only
3. **Most queries are trivial (99%+)** - Fast path returns pure biome instantly
4. **Boundary queries blend neighbors** - Slow path for <1% of queries
5. **Large pure regions** - Realistic (forests are mostly forest, not constantly transitioning)
6. **Scale-appropriate transitions** - ~500m ecotones at ~5km tile boundaries
7. **Simpler, faster, more flexible** - Than storing transitions in world data

**This architecture enables**:
- Smaller world data (no transition storage)
- Faster generation (no transition calculation)
- Faster sampling (99% fast path)
- More realistic ecology (large pure regions, narrow ecotones)
- Flexible presentation (adjust blending without regenerating)
- Clean separation (world defines truth, 2D renders visuals)

## Related Documentation

**Generation**:
- [generation-phases.md](./generation-phases.md) - How the spherical world is generated

**User Experience**:
- [user-experience.md](./user-experience.md) - How players interact with world generation

**Visual Appearance in 2D**:
- [Game View Overview](../game-view/README.md) - How 2D rendering works
- [biome-ground-covers.md](../game-view/biome-ground-covers.md) - How biomes appear in 2D
- [biome-influence-system.md](../game-view/biome-influence-system.md) - Blending biomes at boundaries

## Revision History

- 2025-10-26: Initial data model documentation created
- 2025-10-26: Updated to reflect single-biome architecture with boundary-based blending
- 2026-06-12: Updated sphere subdivision to reflect the implemented Goldberg hex grid (10n²+2 tiles, 12 pentagons); removed "may use other methods" hedge
