# From the planet's tiles to the ground

**Status:** built, but for height.

A generated planet knows one thing for each of its hexagons, which are kilometres across. The ground needs an answer every metre. This document says how the one becomes the other. The ground itself is in [World Coordinates](./world-coordinates.md) section 2.

## Rules

- A place's answer comes from the planet, its seed, and the place alone. Neither the chunk that asks nor where the crew landed has a say.
- A place gives a direction from the planet's centre, and the planet is read by that. Latitude and longitude are for showing, and for picking a landing.
- The planet itself is only read.

## Biomes

`worldgen::globe::PlanetBiomes` gives the biomes at a place, each with its share.

1. The place is found on the planet's grid (`SphereGrid::locateRhombusUV`), with no search.
2. The hexagon whose middle is nearest has the largest share.
3. Each neighbour has a share too where the line between the two is within 500 m (`kBiomeBlendMeters`), down to nothing at that distance. On a planet with small tiles it is a quarter of the way between two middles, so that no tile past the neighbours counts.

The shares change smoothly everywhere, where three tiles meet too. Whether a tile is sea or lake comes from its flags and its height, whatever its biome.

Then each biome's share gets waves of its own, and the highest has the ground (`world::globe::biomeRegions`). So the border between two biomes wanders by tens of metres, with small islands of one in the other. What grows on the ground of each biome is a short list of patches (`GroundRules`).

## Rivers, streams, and ponds

`worldgen::globe::PlanetWater` makes them, for any area, from the planet's own flow and rain.

- A river runs from one of the planet's river tiles to the next. Its width goes by its flow, and the wider it is, the longer its bends. It has riffles, pools, uneven bends, and a wider mouth.
- Short streams join a river from its banks.
- Ponds lie where the rain and the ground suit them.
- None comes within 10 m of either exact pole, where a rock stands.
- Water is handed over as whole patches, so that chunks agree on every corner ([World Coordinates](./world-coordinates.md) section 2.4).

## Where a crew lands

[Landing Sites](./landing-sites.md).

## Height

Nothing in a chunk knows its height yet. A tile of the planet has one, and it decides where rivers run. [Chunk Height Map](./chunk-height-map.md) is the plan for the ground, with [Sub-Tile Relief](./sub-tile-relief.md).

## Related

- [World Data Model](../design/features/world-generation/data-model.md): what a tile holds
- [Biome Influence System](../design/features/game-view/biome-influence-system.md)
- [Chunk Management](./chunk-management-system.md)
