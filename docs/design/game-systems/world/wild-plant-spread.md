# Wild plant spread

Wild plants spread during play. Grasses, herbs, shrubs, and the wild forms of crops shed seed, and where it lands on open ground it sprouts, so cleared ground greens over, a tilled field fills with weeds, and a field the colony gives up goes back to meadow over a few seasons. The player sees it as the world healing over what the colony leaves alone, and fights it as weeds in what the colony works.

Weeds in fields are this, with no farming spawner of their own. Regrowth into a removed field, onto cleared ground nobody uses, and around a felled tree is this too. Trees don't spread or regrow during play ([Tree variety](../../../technical/asset-system/tree-variety.md), D23).

## What sets it

- Seed rain from nearby parents, by species: each wild plant sheds seed in its own season, over a dispersal distance its def gives, more from a large stand than a small one.
- The seed bank: seed that lands and doesn't sprout lies in the soil for as many years as its species' seed lasts. Seed left to ripen in a field raises the bank; tilling turns weeds under before they seed and sprouts part of the bank, so working ground year after year lowers it.
- Soil ([Soil](./soil.md)): ground high in Fertility takes seed more readily and grows it faster, and each species has its own range of Acidity and Grain.
- Groundwater ([Groundwater](./groundwater.md)): each species sprouts and grows within its own band of wetness.
- Season, from [Weather](./weather.md): seed sprouts when the soil at its depth is warm enough for its species and stops in cold or drought.
- Open ground: bare and freshly tilled ground takes seed most readily, short grass less, and ground already under a closed cover hardly at all.

Each wild plant def gives its spread: the season it sheds seed, its dispersal distance, the seed a stand sheds, how long its seed lasts in the soil, its sprouting temperature and wetness band, and its density cap.

## Density caps

A spread plant is a stand like any wild plant, one entity covering an area and standing for the plants on it. Each species has a cap on its entities per m2, and all spread species together have a total cap (default one entity per 4 m2), so open ground never grows unbounded entities however long it lies. Once a patch is at its cap, new seed adds to the seed bank and the existing stands grow larger.

A spread plant is a navigation obstacle only if its def gives it a collision shape. A weed species whose def gives none is walked through, and one that does is an obstacle like any flora; crop stands follow the same rule, with an aisle between rows where they block ([Farming](./farming.md#simulation-and-scale)).

## Persistence

Every change play makes to wild flora is kept: plants felled, cleared, gathered, and spread. A chunk that loads again shows the flora as play left it.

Saved cleared ground is not refilled by regeneration: when a chunk regenerates flora from the world seed, nothing is placed inside a field's, a foundation's, a path's, or a zone's polygon. That is persistence, separate from spread.

Spread enters cleared ground freely, including fields, paths, foundation blueprints, and zones. What stops it is physical: a built floor, or standing water beyond the species' tolerance. Cleared ground is not protected from it, and the work that needs the ground checks it when it acts. A plant spreading into a keep-clear area is handled by that area's rules ([Area clearing](./area-clearing.md#keep-clear-areas)): in a field it is a weed of [Farming](./farming.md#weeds), on a path it gets a clear order for that plant, and a dumping zone takes groundcover and clears only what blocks dumping.

## Requirements

- Spread places plants by position, sampled from the parents and the ground's polygons. Plants are placed by position, never snapped to tiles.
- The seed bank lives in the terrain tile data, with species and amounts, beside the ground's history ([Soil](./soil.md)). Play's changes are kept as a saved layer over the generated values, like the rest of the terrain properties.
- Spread over open ground runs on the slow plant tick. Inside a field it runs with the field's daily update, where weeds compete with crops ([Farming](./farming.md#simulation-and-scale)).

## Related documents

- [Farming](./farming.md): weeds, volunteers, and what grows back on a removed field.
- [Area clearing](./area-clearing.md): ground emptied for fields, foundations, dumping zones, and paths.
- [Soil](./soil.md): the ground seed lands in, and the history it keeps.
- [Groundwater](./groundwater.md): how wet that ground is.
- [Weather](./weather.md): the soil temperature and rain that wake seed.
- [Tree variety](../../../technical/asset-system/tree-variety.md): placement, plant age, the slow plant tick, and why trees don't regrow.
