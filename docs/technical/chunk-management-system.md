# Chunk management

**Status:** built. [World Coordinates](./world-coordinates.md) decides it: section 2.2 what a chunk is, section 9 what holds one. This document says which code does it.

The planet's ground is made in chunks of about 512 m by 512 m. A chunk is made while something holds it, and dropped when nothing does. It comes from the planet, its seed, and the place alone, so one that is made again is the same.

## The parts

All in `libs/world/world/globe/`, but for the last three rows.

| Part | Does |
|---|---|
| `ChunkName` | A band of rows and a number in it, from longitude 0 east |
| `GroundChunks` | Which chunk a place is in, a chunk's border and neighbours, and its flat frame |
| `ChunkGround` | One chunk's ground: amounts of each land at each mesh point, biomes, the edges between lands, and water |
| `ChunkLoader` | Keeps the holds, and has chunks made on worker threads, nearest first |
| `GroundKeeper` | What the game reads. It changes once a tick, and tells its readers which chunks came, changed, or went |
| `GroundAnswers` | What is at a place in a chunk: ground, biome, water, distance to water, where to drink |
| `PlanetGround` (`world/planet/`) | Makes a chunk's ground from a generated planet |
| `ecs::ChunkHolder` (`libs/sim/ecs/`) | An entity's own hold |
| `GroundPictures` (`libs/world-view/world/rendering/globe/`) | What is only drawn, for the chunks the camera shows |

## Rules for code

- **Ask by place.** Which chunks that takes is the loader's affair. Chunks near a pole have other widths and other numbers of neighbours, so nothing counts chunks north or east.
- **Say whose ground you mean.** The camera and the simulation share chunks but not answers. A chunk that only the camera holds isn't there for `GroundScope::Simulation`.
- **Follow the changes** (`GroundChanges`) rather than look at every chunk every frame.
- **Ready comes in two steps:** the ground, then the things placed on it. Name the one you need, and try again next frame if it isn't there.
- **Keep no pointer to a chunk** across a call that moves or destroys something. It can unload in the middle of a tick.
- **Rivers and ponds can change.** `GroundKeeper::remake` makes the ground they reach again, and neighbours change in one update.

## Changes made in play

The things on a chunk that play has changed (a felled tree, a picked bush) are kept when it unloads and put back when it loads. The ground itself can't be changed by play yet. [Chunk Height Map](./chunk-height-map.md) says how digging would.

## Related

- [World Coordinates](./world-coordinates.md)
- [3D to 2D Sampling](./3d-to-2d-sampling.md): from the planet's tiles to the ground
- [Terrain Polygons](./organic-terrain/terrain-polygons-architecture.md): water and edges
- [Game View](../design/features/game-view/README.md)
