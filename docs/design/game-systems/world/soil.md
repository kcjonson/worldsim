# Soil

Soil is how well a patch of ground grows plants, described by five physical values: Grain, Organics, Acidity, Fertility, and Stoniness. Fertility is the one that runs down fastest. The player can read them at any spot, as plain ratings on inspection and as overlays while drawing a field, so the choice of where to farm has information behind it. It has two consumers: farming and natural plant placement.

Farming uses them for crop yield, for which crops suit a field, and for the soil overlays shown while a field is drawn. Natural plant placement and [Wild plant spread](./wild-plant-spread.md) use it to set how dense wild flora grows and which species grow where, alongside the biome rules in an asset's `<placement>` block. A rich river bank grows thick berry bushes; a stony slope in the same biome grows sparse scrub.

## Components

The soil is five numbers, all physical properties of the ground. The game models the soil by what the ground is physically, never by named chemical elements, because the planet may be alien and a nutrient chemistry tied to Earth's would not hold there.

| Name | Unit and range | What it does | What changes it |
|------|----------------|--------------|-----------------|
| Grain | Median grain size in mm, log scale, 0.001 (heavy clay) to 2 (coarse sand). Shown by band: Clay (under 0.004), Silty (0.004 to 0.03), Loam (0.03 to 0.1), Sandy (0.1 to 1), Gravelly (over 1) | Sets drainage ([Groundwater](./groundwater.md)), spring warming, water holding, tilling effort, and each crop's preference | Nothing; the land fixes it |
| Organics | Organic matter, % by mass, 0 (bare sand or rock) to 20 and beyond (peat) | Holds water, feeds fertility back, loosens the ground | Slow: organic fertilizers (manure, Bio Pile, compost, plant waste), fallow, leaf litter, and green manure raise it over years; years of tilling burn it off |
| Acidity | pH, about 4 to 9 | Each crop has a preferred range, and ground outside it costs yield | Lime and ash raise it; conifer forest and peat ground start acidic |
| Fertility | Plant-available nutrients, a relative scale from 0 to 1, shown as a percentage | Every plant's growth and yield | Fast: each harvest draws it down by how heavily the crop feeds; crops that enrich the ground, organic fertilizers, ash, and fallow restore it; organics slowly replenish it |
| Stoniness | Stones, % by volume, 0 to 60 | Adds tilling labour and misshapes root crops | Picking stones lowers it slowly |

Wetness belongs to [Groundwater](./groundwater.md). Disease and pests belong to the ground's crop history, kept beside these values.

## What sets it

The starting value at any point comes from the world:

- Biome and climate: temperature and precipitation from worldgen.
- Terrain: river floodplain silt and lake margins are richer and finer in grain, bare rock and sand are poorer, steep slopes shed soil and keep their stones.
- Drainage and wetness: ground that holds water grows more, standing water drowns it. [Groundwater](./groundwater.md) owns the water side, and reads Grain for drainage.
- The vegetation already growing there, which sets Organics and Acidity: old forest floor is richer than fresh bare ground, and conifer litter makes ground acidic.

## What changes it

Play moves Organics, Acidity, Fertility, and Stoniness away from their starting values, and Fertility drifts back toward its own each year, faster with more Organics. Grain stays where the land put it.

- Crops draw Fertility down by type, each harvest. A light draw is within the yearly drift back, so ground cropped with a light crop year after year settles a little below its starting value; a heavy draw keeps it falling.
- Crops that enrich the ground restore Fertility, and fallow ground restores it slowly.
- Wood ash raises Fertility and Acidity. Organic fertilizers (manure, Bio Pile, compost, plant waste) raise Fertility and Organics. Lime raises Acidity.
- A crop turned under as green manure, and grass turned in by tilling, add Organics. Years of tilling burn Organics off slowly.
- Picking stones lowers Stoniness slowly.
- Planting a crop family again before its rest years are up builds that family's disease in the ground, which fades with each year the family is away.

Farming owns the crop side of this ([Farming](./farming.md)); this spec owns the soil's response.

## Requirements

- The starting values are generated into the ground data, held at each point of the ground mesh, when a chunk is generated, alongside surface, biome, and elevation, from world data and the terrain polygons (floodplains, rock, slope, drainage). They are deterministic from the world seed, so a reloaded chunk regenerates the same ground.
- The five soil values live in the ground data, with the seed bank, and the ground's history: crops grown, fallow years, amendments, family disease, and stones picked. Play's changes are kept as a saved layer of changes over the generated values, written under the ground that was worked, and applied again when the chunk loads. History belongs to the ground and is independent of fields, so a field reshaped ([Reshaping a placed field](./farming.md#reshaping-a-placed-field)), split, merged, or removed leaves it where it lies. Which ground is tilled or sown also belongs to the ground, and is kept as the exact shapes that were worked ([Ground state and strips](../../../technical/ground-state-and-strips.md)).
- Where water is comes from the terrain polygons (waterline and river).
- Anything that reads the soil values, farming and placement alike, asks for it at a world position or over a polygon, never by mesh point. One shared read helper answers both: at a point it blends the values at the surrounding mesh points, weighted by distance, so the value varies smoothly; over a polygon it averages the ground the polygon covers, weighted by covered area.
- The soil overlays are drawn as vector shapes with soft edges, built from the values in the ground data. The player never sees points or pixels.

## Related documents

- [Farming](./farming.md): the crops, fields, and yields that draw Fertility down and restore it.
- [Wild plant spread](./wild-plant-spread.md): wild plants that colonize the ground, and the seed bank it holds.
- [Groundwater](./groundwater.md): how wet the same ground is.
- [Wetness](./wetness.md): rain and drying on colonists, items, and ground.
- [Terrain polygons architecture](../../../technical/organic-terrain/terrain-polygons-architecture.md): the polygons that hold the truth about water and ground.
- [Tree variety](../../../technical/asset-system/tree-variety.md): species and placement for flora.
