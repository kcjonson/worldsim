# Low resolution mesh

**Status:** draft, waiting for Kevin's approval. Nothing here is built.
**Created:** 2026-12-26
**Companions:** [Far Simulation](./far-simulation.md) (what is real and what is a record), [Pathfinding Architecture](./pathfinding-architecture.md) (the nav mesh and the tiers), [World Coordinates](./world-coordinates.md) (chunks and what holds them), [Wild Animals](./wild-animals.md) (its first user)

What a mover walks on where there is no nav mesh.

## Requirements

Each is Kevin's, with the date it was given.

1. Off the nav mesh, things walk without it. Once they reach its edge they must respect it. Off it they still respect geography, so nothing crosses a river it shouldn't; trees don't matter there. (2026-12-26)
2. The chunks round the colonists each carry a low resolution geography mesh, rivers now and maybe other features later, and movers are simulated on it at low resolution. No further radius is needed. (2026-12-26; this replaces the set distance of 1 km he first gave)

## Design

Proposed, from both requirements.

A mover other than a colonist is real while it is on colonist ground, the chunks a colonist keeps active ([Far Simulation](./far-simulation.md), 3). What it walks on depends on where it is:

| Where | Reaches | Walks on |
|---|---|---|
| Near colonists | 46 m, and wherever colonists have been | the nav mesh: trees, walls, and water |
| The rest of colonist ground | at least 128 m, often several hundred, since chunks load whole | the low resolution mesh: rivers and ponds, later cliffs and the like |
| Past those | the planet | nothing: it is a record or implied |

- The mesh is made and dropped with its chunk, from the exact water outlines the chunk already has. Water that can be waded is crossed as it is on the nav mesh. It holds no trees.
- **The nav mesh wins** wherever both exist. A mover that finds a wall in its way there goes round or gives up.
- **One route can use both.** It crosses wherever open ground on the nav mesh's edge meets ground that isn't meshed. That edge is ragged, has holes and separate islands, and moves as colonists walk, so the crossing is found when the route is asked for and asked for again when the mesh there changes. This is the hardest part to get right.
- **Animals may use all of the nav mesh.** Today they can step only on the part round a colonist, and would stand still on the rest.
- **At the last active chunk** a mover that keeps going becomes a record, and has really left.
- **Colonists don't use it.** It would take them round rivers they have never seen.
- **Only colonists' chunks count.** Buildings keep ground active too, but animals round an empty outpost are not simulated. The ground can say who holds a chunk, but tells its readers only of changes between the simulation and the view, so it needs a feed of its own for colonists.

This changes the earlier plan for Tier 1 ([Pathfinding Architecture](./pathfinding-architecture.md)), a geography mesh made at load that always exists. That can wait until something needs a route across country while it is a record, as a caravan will.

## To measure

- The time to make one chunk's mesh, and its size, dry and with a river.
- A route that uses both meshes, against one on the nav mesh alone.
