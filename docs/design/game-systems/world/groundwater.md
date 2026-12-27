# Groundwater

Groundwater is how wet the ground is at a spot. The player reads it as a plain rating on inspection and as an overlay while drawing a field, and it decides whether a plant thrives, wilts, or drowns. It also decides whether the colony must water. Ground beside a river stays wet through a dry month and grows wet-soil crops and wild flora with no help, which matters early, when the colony has no way to water yet. Ground on a dry rise grows only what its rain allows until someone carries water to it.

Farming uses it for crop water supply and for which crops suit a field. Natural plant placement and [Wild plant spread](./wild-plant-spread.md) use it for where wet-loving species grow. [Soil](./soil.md) and mud read it too.

## The wetness scale

Wetness is a number from 0 to 1. 0 is ground dry enough that plants can draw no water from it, and 1 is saturated, every pore full. Between them sits field capacity, the wetness drained ground holds once free water has run off; it depends on Grain (lower for sandy ground, higher for clay, about 0.6 for loam). Ground wetter than field capacity is waterlogged, and roots in it start to drown. Standing water on the surface is past 1 and belongs to the terrain polygons.

Every reader uses this scale: a crop def's wetness band ([Farming](./farming.md#definitions)), a wild species' band, and the overlay.

## What sets it

The starting value at any point comes from the world:

- Distance to water: rivers, lakes, and ponds, read from the terrain polygons (waterline, river, and pond rings). Ground near water is wet and dries with distance.
- Height above the water: low ground beside a river is wetter than a bank metres above it.
- Grain and drainage: coarse grain drains fast, fine grain holds water. [Soil](./soil.md) owns Grain, and Organics adds to what the ground holds.
- Climate precipitation from worldgen's `Precipitation`, which sets the baseline wetness of ground far from any water.

## What changes it

- Rain from [Weather](./weather.md) recharges it, more on ground that soaks it in, less where water runs off.
- Evaporation draws it down, faster in heat, wind, and dry spells and slower under cloud, and plants draw it down by what they use.
- Watering by colonists raises it locally, for the field or the plant they water.
- Irrigation channels and wells carry water from open water to the ground they serve and raise its wetness as rain does ([Farming: technology extensions](./farming.md#technology-extensions)).

A plant has a band of wetness it thrives in. Too little wilts it and too much drowns it. Standing water on a polygon is flooding, which the terrain polygons own.

## Requirements

- Groundwater and wetness live in the ground data, at each point of the ground mesh. Their base values are generated when a chunk is generated, alongside surface, biome, and elevation, from the terrain polygons (distance to water, height above it) and world data, deterministic from the world seed.
- Play's changes, such as a watered field or an irrigated one, are kept as a saved layer of changes over the generated values, with their level and how it drains away over time, and applied again when the chunk loads.
- Rain, drying, and snow melt change each point day by day from the weather there, kept in the same saved layer; ground that was unloaded catches up over the days it missed ([Weather: what it leaves behind](./weather.md#what-it-leaves-behind)).
- Where water is comes from the terrain polygons alone.
- Anything that reads groundwater, farming and placement alike, asks for it at a world position or over a polygon, never by mesh point, through the same read helper soil uses ([Soil](./soil.md)): a position blends the surrounding mesh points by distance, a polygon averages the ground it covers by area.
- The wetness overlay is drawn as vector shapes with soft edges, built from the values in the ground data. The player never sees points or pixels.

## Consumers

- [Farming](./farming.md): water supply, wilting, drowning, and the choice to water.
- Natural plant placement and [Wild plant spread](./wild-plant-spread.md): wet-loving species along rivers and lakes.
- [Soil](./soil.md): ground that holds water grows more, standing water drowns it.
- [Wetness](./wetness.md): mud and wet ground underfoot.

## Related documents

- [Weather](./weather.md): the rain and heat that recharge and dry the ground.
- [Farming](./farming.md): the crops that need the water.
- [Soil](./soil.md): Grain, Organics, Acidity, Fertility, and Stoniness of the same ground.
- [Wetness](./wetness.md): rain and drying on colonists, items, and ground.
- [Seasons](../../features/season-system.md): the calendar and seasonal cycle behind the climate.
- [Terrain polygons architecture](../../../technical/organic-terrain/terrain-polygons-architecture.md): the polygons that hold the truth about water and ground.
