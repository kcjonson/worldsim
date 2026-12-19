# Wild plant spread

Wild plants spread during play, slowly. Weeds and groundcover seed back first, shrubs later, and trees rarest of all, as sprouts that take a large share of their species' lifespan to become full trees. Ground a colony clears stays mostly clear for a long time: the area around a colony is clear-cut and pretty much stays that way, a few tree sprouts come back, and full trees take far longer than a playthrough usually lasts. Spread is slower than in most colony games, on purpose.

The player sees it as the world slowly taking back what the colony leaves alone, and fights it as weeds in what the colony works. A tilled field fills with weeds within a season or two, a field the colony gives up goes back to weeds and groundcover over a few years, and shrubs and trees follow over a span that dwarfs both.

Weeds in fields are this, with no farming spawner of their own. Regrowth into a removed field, onto cleared ground nobody uses, and around a felled tree is this too. Trees that come back are sprouts from seed rain, rare and slow ([Tree variety](../../../technical/asset-system/tree-variety.md) for the plant age model).

## Speed comes from the asset def

There is no global spread rate. Every speed in this system comes from the spread and growth parameters of each plant's asset def, so one rule set produces very different paces:

- Weeds and groundcover seed heavily, sprout within a season of landing, and reach adult size in a season or a few years.
- Shrubs and bushes seed in smaller numbers over shorter distances, and take years to bear.
- Trees seed rarely. A seed that lands and meets its conditions is a sprout at age 0, and a sprout is a full tree only after a large share of its species' lifespan (an oak of 200 years is a sapling for decades and a full tree after many more). A sprout ages in game years, takes each growth step in turn on the slow plant tick, and is small, cheap to fell, and low in yield until it has aged.

Growth is real game time with real lifespans, as it is for every aging plant. Nothing speeds a sprout up, and no setting does.

## What sets it

- Seed rain from nearby parents, by species: each wild plant sheds seed when the weather has ripened it, with enough warmth built up since its last seed and enough water ([Weather](./weather.md), [Groundwater](./groundwater.md)), so where the weather stays good it seeds and grows all year. The time of year plays no part. Seed falls over a dispersal distance its def gives, more from a large stand than a small one.
- The seed bank: seed that lands and doesn't sprout lies in the soil for as many years as its species' seed lasts. Seed left to ripen in a field raises the bank; tilling turns weeds under before they seed and sprouts part of the bank, so working ground year after year lowers it.
- Placement rules, below: where a plant may appear by spread is where chunk generation would place it.
- Soil ([Soil](./soil.md)): ground high in Fertility takes seed more readily and grows it faster, and each species has its own range of Acidity and Grain.
- Groundwater ([Groundwater](./groundwater.md)): each species sprouts and grows within its own band of wetness.
- Season, from [Weather](./weather.md): seed sprouts when the soil at its depth is warm enough for its species and stops in cold or drought.
- Open ground: bare and freshly tilled ground takes seed most readily, short grass less, and ground already under a closed cover hardly at all.

## One rule set with chunk generation

A plant may appear by spread where its `<placement>` block would let chunk generation put it ([Entity placement](../../../technical/entity-placement-system.md)). Spread checks the block at the new position, in full: the biome there, `near` and `distance` to a tile type, the spacing and distribution rules, and the plant's relationships to what is around it (`affinity`, `avoids`, `requires`). Generation and spread read the same block through the same code, so a species never spreads somewhere it could not have been generated, and editing a def's placement changes both. A seed that lands where the rules refuse it joins the seed bank at most, and never sprouts.

On top of placement, spread checks the soil and groundwater values at the position against the species' ranges, and the season and temperature. Placement's spawn chance and clumping shape where generation scatters plants; for spread they set how strongly a landing spot is favored, so a clumped species spreads in clumps.

## Per-def spread parameters

The parameters spread reads come from the def, in a `<spread>` block. The names below are illustrative, and the block is schema this spec adds, beside the existing `<placement>` and `<age>` blocks:

```xml
<spread>
  <seedSet baseC="5" degreeDays="900">            <!-- warmth above baseC since its last seed, as crop stages count it -->
    <groundwater min="0.2"/>
  </seedSet>
  <seedRainDistance>2.0,12.0</seedRainDistance>   <!-- metres, typical to far -->
  <seedPerStand>0.5,4.0</seedPerStand>            <!-- seeds shed per stand per seed set -->
  <chancePerSeason>0.02</chancePerSeason>         <!-- a landed seed establishes -->
  <seedBankYears>3</seedBankYears>
  <establishment>
    <soilTemperatureMin>8</soilTemperatureMin>
    <groundwater min="0.2" max="0.8"/>
    <fertilityMin>0.3</fertilityMin>
    <openGround>Bare,ShortGrass</openGround>
  </establishment>
  <densityCap perM2="0.25"/>
</spread>
```

A weed gives a large `seedPerStand`, a high `chancePerSeason`, and a short `seedBankYears`. A tree gives a low `chancePerSeason` and a wide `seedRainDistance`, and its establishment needs open ground; its sprout then follows the def's `<age>` block (lifespan, growth steps) like any tree, from age 0. Speed differences between species are differences in these numbers and in the age block, never a rule in code.

## Density caps

A spread plant is a stand like any wild plant, one entity covering an area and standing for the plants on it. Each species has a cap on its entities per m2, and all spread species together have a total cap (default one entity per 4 m2), so open ground never grows unbounded entities however long it lies. Once a patch is at its cap, new seed adds to the seed bank and the existing stands grow larger.

A spread plant is a navigation obstacle only if its def gives it a collision shape. A weed species whose def gives none is walked through, and one that does is an obstacle like any flora; crop stands follow the same rule, with an aisle between rows where they block ([Farming](./farming.md#simulation-and-scale)).

## Persistence

Every change play makes to wild flora is kept: plants felled, cleared, gathered, and spread, sprouts and their ages included. A chunk that loads again shows the flora as play left it.

Saved cleared ground is not refilled by regeneration: when a chunk regenerates flora from the world seed, nothing is placed inside a field's, a foundation's, a path's, or a zone's polygon. That is persistence, separate from spread.

Spread enters cleared ground freely, including fields, paths, foundation blueprints, and zones, at the slow rates above. What stops it is physical: a foundation's floor once its building has started (half-built or built), or standing water beyond the species' tolerance. Cleared ground is not protected from it, and the work that needs the ground checks it when it acts. A plant spreading into a keep-clear area is handled by that area's rules ([Area clearing](./area-clearing.md#keep-clear-areas)): in a field it is a weed of [Farming](./farming.md#weeds), on a path it gets a clear order for that plant, and a dumping zone takes groundcover and clears only what blocks dumping.

## Requirements

- Spread places plants by position, sampled from the parents and the ground's polygons. Plants are placed by position, never snapped to tiles.
- The placement check at a spread position is the generation check, one implementation.
- A spread plant that ages is saved with the game time it sprouted, so its age follows from it; generated plants keep their base age from position and world seed.
- The seed bank lives in the terrain tile data, with species and amounts, beside the ground's history ([Soil](./soil.md)). Play's changes are kept as a saved layer over the generated values, like the rest of the terrain properties.
- Spread over open ground runs on the slow plant tick. Inside a field it runs with the field's daily update, where weeds compete with crops ([Farming](./farming.md#simulation-and-scale)).

## Related documents

- [Farming](./farming.md): weeds, volunteers, and what grows back on a removed field.
- [Area clearing](./area-clearing.md): ground emptied for fields, foundations, dumping zones, and paths.
- [Soil](./soil.md): the ground seed lands in, and the history it keeps.
- [Groundwater](./groundwater.md): how wet that ground is.
- [Weather](./weather.md): the soil temperature and rain that wake seed.
- [Entity placement](../../../technical/entity-placement-system.md): the `<placement>` rules chunk generation and spread share.
- [Tree variety](../../../technical/asset-system/tree-variety.md): plant age, growth steps, and the slow plant tick.

## Decisions

- 2026-11-30: "note. this will be really slow. more so than most games. Rimworld regenerates too fast. I expect the area around the colony to get clear-cut and pretty much stay that way, some tree sprouts may come back, it will take quite some time for full trees. This all needs to be based on the various asset defs. weeds will of course be the fastest. this all needs to respect the same placement rules that chunk generation does."
