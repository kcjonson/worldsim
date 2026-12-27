# Low resolution mesh: sparse ground in the nav mesh

**Status:** draft, waiting for Kevin's approval. Nothing here is built.
**Created:** 2026-12-26
**Companions:** [Far Simulation](./far-simulation.md) (what is real and what is a record), [The nav mesh's design rules](./nav-mesh-variable-resolution.md), [Pathfinding Architecture](./pathfinding-architecture.md) (the tiers), [World Coordinates](./world-coordinates.md) (chunks and what holds them), [Wild Animals](./wild-animals.md) (its first user)

What animals and other movers walk on past the ground colonists have been near.

## Requirements

Each is Kevin's, with the date it was given.

1. Off the nav mesh, things walk without it. Once they reach its edge they must respect it. Off it they still respect geography, so nothing crosses a river it shouldn't; trees don't matter there. (2026-12-26)
2. The chunks round the colonists each carry a low resolution geography mesh, rivers now and maybe other features later, and movers are simulated on it at low resolution. No further radius is needed. (2026-12-26; this replaces the set distance of 1 km he first gave)
3. The nav mesh is a detail view of this one, as game tiles are a detail view of world tiles. The two are aligned: one is derived from the other and then filled in. (rule 38 of [nav-mesh-variable-resolution.md](./nav-mesh-variable-resolution.md); restated 2026-12-26: "the full mesh is just a more detailed view of the low res mesh")
4. The two could be one data structure, "with some areas sparse or something like that perhaps". (2026-12-26; offered as "perhaps")
5. "we should build what we need optimally for the long term for the best performance and expandability." How much work it is, and the risk to what is built, don't count. (2026-12-26)

## The design

Proposed. There is one nav mesh, and its ground is of two kinds:

| Ground | Where | Holds | Lasts |
|---|---|---|---|
| Detailed | round each colonist as far as he sees and 16 m more, wherever he has been, and round the landing | water, walls, doors, and everything solid, such as trees | for good |
| Sparse | the rest of the chunks colonists keep active | water, and later cliffs and the like | as long as a colonist keeps the chunk active |
| None | the rest of the planet | | |

Sparse ground is a few large triangles where the land is open and more along a shore. It becomes detailed when a colonist comes near: its trees and walls go in, and its shores stay as they are.

### Who walks where

- **Each request says which ground it may use.** Detailed only is the default, so a request that forgets to say can't lead anyone over sparse ground.
- **Colonists use detailed ground only.** Sparse ground would take them round rivers they have never seen. To them the mesh ends where it does today, and a goal past it reads "no known way" as today.
- **Animals use both.** One search runs over both, so there is nothing to hand over at the edge between them. On detailed ground an animal goes round trees and walls like anyone. On sparse ground it goes through where trees stand, out of every colonist's sight.
- **A mover other than a colonist is real while it is on either.** Past the last active chunk it becomes a record ([Far Simulation](./far-simulation.md), 3).
- **Only colonists make detailed ground**, and only the chunks they keep active have sparse ground. Animals, buildings, and the camera add none. People from elsewhere are open (below).

### What the mesh has to tell apart

- **The edge between the two kinds is a real edge in the mesh**, so that no triangle lies on both sides of it. Between two pieces of ground of one kind there is no edge, so chunk borders leave nothing behind.
- **That edge stops colonists and not animals.** Room to pass is measured from it for a colonist, as from the mesh's edge today, and isn't for an animal. A triangle near it therefore has two widths.
- **"Is there any way" has two answers**, one over detailed ground and one over both. Each keeps its own labels.
- **A change to sparse ground alone is no change to colonists.** Their routes stand, and what they remember as unreachable stays so. Only a change to detailed ground touches either.
- **Something solid goes in whole** if any of it touches detailed ground.

### Coming and going

- **Sparse ground goes in when a colonist's chunk becomes active, and out when it is given back.** The ground can say who holds a chunk but tells its readers only of changes between the simulation and the view, so it needs a feed of its own for colonists.
- **Detailed ground stays when its chunk goes**, with the water on it. Only what is sparse is taken out. The same chunk made again gives the same ground.
- **When detailed ground grows over an animal**, one standing in a tree moves to the nearest place it can stand, as any mover does when something lands on it. If the growth touches its route, it asks for a new one. This happens past 30 m, so no colonist sees it.

### Not making colonists wait

The mesh can't be searched while it is being changed. On the old flat mesh a chunk's ground took 4.4 ms to put in on average and 9.7 ms at worst, measured before later improvements. Nobody has measured it on the round planet. Colonists' routes and their own new ground must not wait that long.

- **Sparse ground is never urgent.** A chunk becomes active when a colonist is still 128 m from it, so it can go in over many ticks, after anything colonists need.
- **It is prepared to one side and joined in quickly.** The slow part, cutting the outlines and making the triangles, only reads the mesh. Cutting a chunk into smaller squares was tried on the flat mesh and made it slower ([findings 37 and 38](./nav-mesh-variable-resolution.md)).
- **Long animal searches don't hold up colonists' ground.** Today any long search asks ground that can wait to do so.

## Why one mesh and not two

Two meshes, one sparse and one detailed, would keep animals' ground from ever getting in colonists' way. But a route from one to the other needs a handover at an edge that is ragged and moves as colonists walk, and could take a worse way or miss one. Raiders, caravans, and visitors will all come from sparse ground right up to a door. With one mesh they get the best route by the same search, each new feature of the land goes in once, and a shore is a single line.

The waiting above is the one lasting reason for two. The first task builds enough to measure it, and two meshes are the answer if it can't be made short.

## Rules this changes

In [nav-mesh-variable-resolution.md](./nav-mesh-variable-resolution.md):

- **31, one mesh at full detail with no resolution levels.** It is still one mesh, now with sparse ground in it. The rule came from colonists being sent through trees the mesh didn't hold. Colonists still never use ground that lacks its trees.
- **22 and 33, only movers make mesh, and it only grows.** Both hold for detailed ground. Sparse ground follows the chunks colonists keep active, and goes with them.
- **38, a geography mesh apart from the nav mesh, made at load, that always exists.** Sparse ground takes its place round colonists. What a caravan uses to cross a country while it is a record stays open.
- **40, where corners come from.** The outer edge of sparse ground adds a kind: the outline of the active chunks.

## To measure

The prototype comes first, on real chunks from the Quick Start world, on the round planet:

1. Putting a chunk's sparse ground in and taking it out, dry and with a river: the whole time, and the longest anything waits.
2. A colonist walking through sparse ground: the cost of each step's new detailed ground, against today.
3. Colonists' routes with sparse ground coming and going, against today: how long until each is answered.
4. Animals' routes over both kinds, at growing counts.

It passes if colonists' answers come no later than today by more than a tick, and no frame gets longer.

## Open

- **People from elsewhere.** A raider walking up unseen could use sparse ground as animals do. Another colony's people live among their own walls and trees, so their ground must be detailed, and colonists must not route over that until they have been there. The mark on ground may need to say whose it is.
- **Very long routes** over dense ground may want a coarse index worked out from the mesh. Left until measurements call for it.
