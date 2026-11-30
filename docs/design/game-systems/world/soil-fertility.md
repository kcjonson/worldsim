# Soil fertility

Soil fertility is how well a patch of ground grows plants. The player can read it at any spot, as a plain rating on inspection and as an overlay while drawing a field, so the choice of where to farm has information behind it. It has two consumers: farming and natural plant placement.

Farming uses it for crop yield, for which crops suit a field, and for the fertility overlay shown while a field is drawn. Natural plant placement and [Wild plant spread](./wild-plant-spread.md) use it to set how dense wild flora grows and which species grow where, alongside the biome rules in an asset's `<placement>` block. A rich river bank grows thick berry bushes; a stony slope in the same biome grows sparse scrub.

## Components

| Component | What it is | What reads it |
|-----------|------------|---------------|
| Fertility | The nutrient level, as a rating from 0 to 100% | Every plant's growth and yield |
| Texture | Sand, loam, or clay, or a blend of them | Crop preference (up to about 10% yield either way), how fast the ground drains ([Groundwater](./groundwater.md)) |
| Stoniness | How many stones the soil holds | Tilling work, root crop yield; picking stones lowers it for good |
| Organic matter | The rotted plant and animal matter in the soil | Fertility's recovery, how much water the ground holds |

## What sets it

The starting value at any point comes from the world:

- Biome and climate: temperature and precipitation from worldgen.
- Terrain: river floodplain silt and lake margins are richer and finer, bare rock and sand are poorer, steep slopes shed soil and keep their stones.
- Drainage and wetness: ground that holds water grows more, standing water drowns it. [Groundwater](./groundwater.md) owns the water side.
- The vegetation already growing there, which sets organic matter, so old forest floor is richer than fresh bare ground.

## What changes it

Play moves the soil away from its starting value, and the soil drifts back toward it each year, faster with more organic matter.

- Crops draw fertility down by type. A light draw is within the yearly drift back, so ground cropped with a light crop year after year settles a little below its starting value; a heavy draw keeps it falling.
- Nitrogen-fixing crops restore fertility, and fallow ground restores it slowly.
- Wood ash raises fertility. Manure and compost raise fertility and organic matter.
- A crop turned under as green manure, and grass turned in by tilling, add organic matter.
- Picking stones lowers stoniness.
- Planting a crop family again before its rest years are up builds that family's disease in the ground, which fades with each year the family is away.

Farming owns the crop side of this ([Farming](./farming.md)); this spec owns the soil's response.

## Requirements

- The starting values are generated into the tile data when a chunk is generated, alongside surface, biome, and elevation, from world data and the terrain polygons (floodplains, rock, slope, drainage). They are deterministic from the world seed, so a reloaded chunk regenerates the same ground.
- Fertility lives in the terrain tile data, with its components, the seed bank, and the ground's history: crops grown, fallow years, amendments, family disease, and stones picked. Play's changes are kept as a saved layer of changes over the generated values, written under the ground that was worked, and applied again when the chunk loads. History belongs to the ground and is independent of fields, so a field reshaped, split, merged, or removed leaves it where it lies.
- Where water is comes from the terrain polygons (waterline and river).
- Anything that reads fertility, farming and placement alike, asks for it at a world position or over a polygon, never by tile coordinate. One shared read helper answers both: at a point it blends the values at the surrounding tile centres, weighted by distance, so the value varies smoothly; over a polygon it averages the tiles the polygon covers, weighted by covered area.
- The fertility overlay is drawn as vector shapes with soft edges, built from the tile values. The player never sees tiles or pixels.

## Related documents

- [Farming](./farming.md): the crops, fields, and yields that draw fertility down and restore it.
- [Wild plant spread](./wild-plant-spread.md): wild plants that colonize the ground, and the seed bank it holds.
- [Groundwater](./groundwater.md): how wet the same ground is.
- [Wetness](./wetness.md): rain and drying on colonists, items, and ground.
- [Terrain polygons architecture](../../../technical/organic-terrain/terrain-polygons-architecture.md): the polygons that hold the truth about water and ground.
- [Tree variety](../../../technical/asset-system/tree-variety.md): species and placement for flora.
