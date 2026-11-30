# 2026-11-30: Farming spec and its neighbours

## Summary

Design specs for farming (WOR-1216) and the systems it reads, docs only. Farming covers fields drawn with the shared area tools, crops as stands that yield real mass (the named crops are examples of what the definitions express), growth driven by weather against the planet's climate normals, seeds gathered from wild plants with a bootstrap that never waits on a full seed supply, tending with weeds as real wild plants, and a per-field multi-year rotation scheduler with defaults. Stubs were written for soil, weather, groundwater, and wild plant spread, plus one shared clear-area behavior for foundations, fields, and zones.

## Details

New design docs in `docs/design/game-systems/world/`: `farming.md`, `area-clearing.md`, `soil.md`, `weather.md`, `groundwater.md`, `wild-plant-spread.md`, all indexed in `docs/design/INDEX.md`.

A plant entity is a stand of several real plants and produce is counted by mass in kg. The principle went into `game-philosophy.md`, `naming.md`, `asset-definitions.md`, `equipment.md`, `storage-system.md`, `mvp-entities.md`, `tree-variety.md`, and `physical-stack-inventory.md`. Code and assets still count produce by unit (WOR-1223).

Other docs touched: `building-construction.md` (Auto-Clear uses the shared clear behavior), `work-priorities.md` (Plant, Tend, Harvest Crops, Harvest Wild, Fell Trees, Mine), `in-game.md` (Zones entry Growing becomes Field, plus a Fields list).

Decisions, all 2026-11-30:

- Crop development runs on a crop clock scaled to the planet's year; weather spells use the same clock.
- Seed demand is a standing per-crop colony goal: colonists gather seed when upcoming sowings need more than storage holds. Fields till only what seed covers, and sowing stops at a latest-sow date from the normals. Seed is an ordinary item, stored and hauled like any other, and keeping enough for sowing is stock management through storage; a seed item is edible with low nutrition and Poor quality, so the food choice leaves it for last.
- Default rotations for crops that wear out the soil.
- Fields clear everything in them.
- Terrain properties (soil, groundwater, wetness, seed bank, ground history) live in the tile data and are generated at chunk generation. Play's changes are a saved layer over them, read by world position through one blending helper, and shown to the player as vector shapes. In Kevin's words, the game is vector "to the player".
- Soil is five physical values, a known limit of the game on an alien planet: Grain, Organics, Acidity, Fertility, Stoniness. No named nutrients, no topsoil depth.
- Paint is for fields, dumping zones, and paths, not foundations, and a stroke commits on release with no accept step.

The spec had three independent reviews (fidelity to the request, house rules, design soundness) and a delta review, with two fix passes.

A visual proposal for the area tools, the crop picker, and the scheduler was made as a design canvas, outside the repo.

## Related documentation

- [Farming](../../design/game-systems/world/farming.md)
- [Area clearing](../../design/game-systems/world/area-clearing.md)
- [Soil](../../design/game-systems/world/soil.md), [Weather](../../design/game-systems/world/weather.md), [Groundwater](../../design/game-systems/world/groundwater.md), [Wild plant spread](../../design/game-systems/world/wild-plant-spread.md)

## Next steps

- Area drawing spec and Paint prototype (WOR-1217), after the open tool questions.
- Full specs for soil (WOR-1218), weather (WOR-1219), groundwater (WOR-1220), wild plant spread (WOR-1221), research basics (WOR-1222).
- Reshaping areas after placement (WOR-1225); produce by mass in code and assets (WOR-1223).
