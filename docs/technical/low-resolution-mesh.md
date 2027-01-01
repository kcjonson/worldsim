# Low resolution mesh: sparse ground in the nav mesh

**Status:** approved by Kevin, 2026-12-26. Kevin chose one mesh with versions on 2027-01-01, from the prototype's results (below). Nothing of it is in the game yet.
**Created:** 2026-12-26
**Companions:** [Far Simulation](./far-simulation.md) (who else will walk here), [The nav mesh's design rules](./nav-mesh-variable-resolution.md), [Pathfinding Architecture](./pathfinding-architecture.md) (the tiers), [World Coordinates](./world-coordinates.md) (chunks and what holds them), [Wild Animals](./wild-animals.md) (its first user)

What animals and other movers walk on past the ground colonists have been near.

## Requirements

Each is Kevin's, with the date it was given.

1. Off the nav mesh, things walk without it. Once they reach its edge they must respect it. Off it they still respect geography, so nothing crosses a river it shouldn't; trees don't matter there. (2026-12-26)
2. The chunks round the colonists each carry a low resolution geography mesh, rivers now and maybe other features later, and movers are simulated on it at low resolution. No further radius is needed. (2026-12-26; this replaces the set distance of 1 km he first gave)
3. The nav mesh is a detail view of this one, as game tiles are a detail view of world tiles. The two are aligned: one is derived from the other and then filled in. (rule 38 of [nav-mesh-variable-resolution.md](./nav-mesh-variable-resolution.md); restated 2026-12-26: "the full mesh is just a more detailed view of the low res mesh")
4. The two could be one data structure, "with some areas sparse or something like that perhaps". (2026-12-26; offered as "perhaps")
5. "we should build what we need optimally for the long term for the best performance and expandability." How much work it is, and the risk to what is built, don't count. (2026-12-26)

## The design

There is one nav mesh, and its ground is of two kinds:

| Ground | Where | Holds |
|---|---|---|
| Detailed | round each colonist as far as he sees and 16 m more, wherever he has been, and round the landing | water, walls, doors, and everything solid, such as trees |
| Sparse | the rest of the chunks colonists keep active | water, and later cliffs and the like |

There is none anywhere else. Sparse ground is a few large triangles where the land is open, and more along a shore. It becomes detailed when a colonist comes near: its trees and walls go in, and its shores stay as they are.

The mesh keeps two facts about each piece of ground, apart from each other: **whether its trees and other solid things are in**, and **whose people may use it**. For now they go together, since the ground colonists have been near is the ground that is detailed. They part once another colony lives on detailed ground that the player's colonists have never seen.

### Who walks where

- **Each request says which ground it may use.** Its own people's detailed ground is the default, so a request that forgets to say can't lead anyone over sparse ground.
- **Colonists use only the detailed ground they know.** Sparse ground would take them round rivers they have never seen. To them the mesh ends where it does today, and a goal past it reads "no known way" as today. Nothing a colonist decides, and no reason the player is shown, comes from sparse ground.
- **Animals use both kinds, on the chunks colonists keep active.** One search runs over both, so there is nothing to hand over at the edge between them. On detailed ground an animal goes round trees and walls like anyone. On sparse ground it goes through where trees stand, out of every colonist's sight.
- **The chunk decides whether an animal is real, not the ground under it.** Detailed ground stays behind on chunks nobody keeps active. Animals aren't real there, and their routes don't use it.
- **Animals, buildings, and the camera add no ground.** People from elsewhere make detailed ground of their own, as the rules have it, and it is marked as theirs.

### What the mesh has to tell apart

- **The edge between the kinds is a real edge in the mesh**, so that no triangle lies on both sides. It stops colonists, as the mesh's edge does today, and not animals. Room to pass is measured for whoever asks near that edge, and stored once everywhere else.
- **"Is there any way" is answered for each class of traveller**: the player's colonists and animals to begin with, others when they exist.
- **"Is this on the mesh" means detailed ground** unless the one asking says otherwise. Many things ask it: whether a colonist's new ground is needed, whether ground is still coming, whether a place is unexplored or blocked, where something can be built or dropped.
- **Sparse ground never cuts detailed ground.** A chunk's border is not drawn where the ground is detailed, so what colonists walk on doesn't depend on which chunks are active.
- **A change to sparse ground is no change to colonists.** Every record of what changed says which kind of ground it was. Colonists' routes and searches go on, and what they remember as unreachable stays so.
- **Something solid goes in whole** if any of it touches detailed ground.

### Coming and going

- **Sparse ground follows the chunks colonists keep active.** The ground can say who holds a chunk but tells its readers only of changes between the simulation and the view, so it needs a feed of its own for colonists.
- **A chunk's border is thinned to a few corners**, and is the same line from both sides. As stored it has a point about every metre, which would make some 2,000 triangles a chunk before any water. Between two sparse chunks there is no edge at all on land.
- **Detailed ground stays when its chunk goes**, and the chunk's water with it. The rest goes. The same chunk made again gives the same ground.
- **Detailed ground may one day go back to being sparse.** Dense forest costs about 40 MB for each kilometre walked, so a colony that walks far for years can't keep all of it. It would lose its trees and keep its walls and doors. That isn't built now, but nothing may take "it is detailed" to mean "colonists know it".
- **When detailed ground grows over an animal** that stands in a tree, it moves to the nearest place it can stand. If the growth touches its route, it asks for a new one. This happens past 30 m, so no colonist sees it.

### Nobody waits

Today the mesh can't be read while it is being changed. On the old flat mesh a chunk's ground took 4.4 ms on average and 9.7 ms at worst, before later improvements. Even with the triangles made beforehand, putting them in would cost about a millisecond per thousand while every search waits. Nobody has measured the round planet. So:

- **Searches read a finished version of the mesh while the next one is built.** The new version takes over at a set tick, counted in work and not in time, so that the game plays out the same on any machine. Only the parts that changed are copied, which needs each area of the mesh in storage of its own ([Simulation Threading](./simulation-threading.md)). Nothing waits for a change, and it suits a simulation on many threads later.
- **What is urgent goes first.** A wall, a felled tree, or a colonist's new ground never waits behind a sparse chunk. The chunk's work gives way and carries on after.
- **Sparse ground always gets some share**, so that it arrives. It has until a colonist walks from 128 m to where he could see an animal, 30 m: about 50 seconds at normal speed, and 5 at ten times.
- **Colonists' searches come before animals'**, which have a share of their own.
- **A search ends on the version it began on.** Its route is then checked against the newest, and asked for again only if something on it changed. As it is today, an animal's long search would start again each time a colonist's walk changed a triangle it had read, and might never end.

## Why one mesh and not two

Raiders, caravans, and visitors will all come from sparse ground right up to a door. In one mesh they get the best route by one search, each new feature of the land goes in once, and a shore is a single line. With two, one sparse and one detailed, a route needs a handover at an edge that is ragged and moves as colonists walk, and could take a worse way or miss one.

What two meshes have for them is that work on one never holds up the other, and that a colonist's walk never touches sparse ground. Versions take away most of that. The prototype timed both (below).

## Rules this changes

In [nav-mesh-variable-resolution.md](./nav-mesh-variable-resolution.md):

- **23 and 31, one mesh at full detail with no lesser tier.** It is still one mesh, now with sparse ground in it. The rule came from colonists being sent through trees the mesh didn't hold. Colonists still never use ground that lacks its trees.
- **22, 23, and 32, every mover makes detailed ground round it.** Wild animals don't.
- **24 and 33, the mesh never unloads and only grows.** That holds for detailed ground as things stand. Sparse ground goes with its chunk.
- **38, a geography mesh apart from the nav mesh, made at load, that always exists.** Sparse ground takes its place round colonists. What a caravan uses to cross a country while it is a record stays open.
- **39, outside the movers' limits there is no mesh.** For colonists it stays so.
- **40, where corners come from.** The thinned border of the active chunks is a new kind.

## The prototype

It came first, to settle whether this is built as one mesh or two. It was to run, on real chunks from the Quick Start world, on the round planet, the same recorded play three ways: one mesh changed in place, one mesh with versions, and a sparse mesh apart from the detailed one.

- 1, 10, and 30 colonists spread out, at normal speed and ten times, with 0, 100, and 300 animals.
- Dry, river, and shore chunks, several becoming active at once, and chunks already crossed by 1, 10, and 50 km of old paths.
- For each: the longest the main thread waits, how long colonists and animals wait for a route, what each step of a colonist's walk costs, animals' routes against the best possible, and memory.

One mesh with versions was to pass if:

1. The main thread never waits more than 1 ms longer than with no sparse ground, and colonists' routes come no later.
2. No animal waits without end for a route.
3. After thousands of chunks have come and gone, the mesh is the same as one made fresh, and every answer to a colonist is the same as with no sparse ground at all.

### What came of it

Timed on 2027-01-01 on an idle machine, at ten times speed, with animals, three runs of each and the median taken. Times are in ms: today's mesh / one mesh with versions / two meshes. Today's mesh answers few of the animals' requests, since it has no ground past where colonists have been, so it does less work than the other two.

| Place | Colonists, animals | Longest wait of the main thread | Slowest colonist's route |
|---|---|---|---|
| River | 30, 300 | 162 / 56 / 199 | 247 / 102 / 294 |
| Shore | 30, 300 | 7 / 7 / 20 | 10 / 10 / 26 |
| Forest | 30, 100 | 136 / 59 / 158 | 278 / 101 / 314 |
| River, while building | 10, 100 | 43.7 / 47.3 / 43.9 | 24 / 25 / 33 |
| River, much new ground at once | 10, 100 | 47.0 / 48.9 / 61.2 | 10 / 50 / 59 |
| Shore, much new ground at once | 10, 100 | 10 / **438** / 99 | 10 / 10 / 10 |
| River, ground coming and going | 10, 100 | 48 / 55 / 79 | 10 / 45 / 89 |

- One mesh misses the first condition in four of the seven places, two meshes in all seven. One mesh's longest wait is shorter than two meshes' in five of the seven.
- No animal waited without end with either. Where ground comes and goes, two meshes told animals 42 times out of 1,795 that there was no way when there was one; one mesh never did.
- **Kevin chose one mesh with versions**, knowing what it misses.
- The 438 ms came of putting in 12 new chunks of shore as one change. Six more runs there gave 363 and 445 ms at 12 chunks a change, 142 and 124 at 4, and 39 and 38 at 1. At 1, new ground was ready about as soon as at 12. One chunk of shore takes about 39 ms to put in, which is still over the condition.
- Without animals, timed on 2026-12-28 with 30 colonists at ten times speed, one mesh waited 5 to 23 ms longer than today's in five places out of six, and 5 ms less in the sixth.
- One mesh's memory was 165 to 183 MB at its peak in the largest case, against 126 MB today and 186 to 187 for two. Both take 1.5 to 11 times the worker time of today's.
- Not timed with animals: normal speed, and ground with 50 km of old paths.
- The third condition is still to be shown after thousands of chunks, by the game's own mesh.

**What the game's own mesh has to do.** New shore has to meet the first condition: the main thread may wait at most 1 ms longer there than with today's mesh. That is part of building this and not a later improvement. The other three places that missed (by 2, 4, and 6 ms, two of them with colonists' routes 35 and 40 ms later) are timed again with it. Animals aren't switched on before the whole of this is ready.

## Open

- **New shore.** How one chunk of shore goes in without a wait of 39 ms. Two ways weren't tried: putting a chunk in by parts, and letting a large change take over at a later tick than a small one.
- **One route is 7.2 cm shorter than it should be.** One animal's route came out at 194.056 m, and at 194.129 m on a form of the mesh without the two kinds of ground, where the check allows 5 cm. It may cut a corner too closely. The cause isn't known, and has to be before the two kinds of ground go in.
- **The single-chunk setting** was timed on the shore only, and not in the other six places.
- **What people from elsewhere use on the way in**: sparse ground as animals do, or detailed ground of their own from the start.
- **Very long routes** over dense ground may want a coarse index worked out from the mesh. Left until measurements call for it.
- **Boats** would need widths and answers of their own, since water blocks everyone here. Fliers need no mesh.
