# Wild animals

**Status:** approved by Kevin, 2026-12-26. Built: every animal's lasting identity, and marks, memories, and claims by it (WOR-1824). Nothing else here is built: nothing takes an animal out of the simulation or puts one back yet, and nothing is kept of one that isn't simulated beyond its mark and what colonists remember. The deer's drawing, its behavior, and the old herd placement are in the code, switched off.
**Created:** 2026-12-26
**Companions:** [Far Simulation](./far-simulation.md), [Low Resolution Mesh](./low-resolution-mesh.md) (what animals walk on away from colonists), [Hunting](../design/game-systems/world/hunting.md), [Colony Orders](./colony-orders.md) (Animals and hunting, as built)

Where animals live, how they come and go round the colonists, and how hunted ground recovers. Which animals there are, and what each is like, is content for another day: the Red Deer stands in for all of them.

## Requirements

Each is Kevin's, with the date it was given.

1. Animals outside the visible area are not fully simulated. (2026-12-25)
2. The animals of a place nobody has been near are worked out from the land, and only changes are kept. (2026-12-26)
3. Animals are simulated within a set distance of the colonists themselves, past what they can see, and not by what has been explored. He gave 1 km as an example. (2026-12-26; this replaces the memory idea in [Far Simulation](./far-simulation.md), requirement 8, for animals)
4. Hunted-out ground recovers. Not every kind of animal lives in a herd; some travel alone. There has to be a balance against over-hunting, so new animals don't come just because none are there now: "maybe some sort of timer?" (2026-12-26)
5. About 15 deer per square kilometre is a good starting point. (2026-12-26)
6. Coming back to a place, the player doesn't find its animals where he left them: "animals should not be in the same place when you come back." (2026-12-26)
7. Some species can have a leader with followers, tuned for each species. (2026-12-26)

Requirement 3's set distance has become the chunks colonists keep active, his own later suggestion ([Low Resolution Mesh](./low-resolution-mesh.md), requirement 2).

## Design

Proposed. Colonist ground is the chunks a colonist keeps active. An animal is simulated while it is on colonist ground, seen or not. While it isn't, nothing moves it and nothing runs for it. **Where it is now is worked out only when someone comes near**, with the ground and its mesh there to ask.

- **Animals live in groups of one or more.** An animal that travels alone is a group of one, by the same rules. The land and the seed give each chunk its groups.
- **A group has a home and a few places it grazes round**, a fixed set worked out from the seed when the group is first needed: up to 400 m from home, 100 to 300 m from one to the next, and all joined to home by ground that is dry or can be waded. Every so often it moves to a neighbouring one. Which one it is on at a given time follows from the seed and the time alone, with no replaying of earlier moves. Each member has its own spot round the place. A group therefore doesn't drift off for good, and the ground round a settled colony doesn't empty.
- **Its places are real feeding ground, not random spots.** The seed offers a number of spots round the home and the group takes the best of them for its kind. Two things the land already has say how good a spot is: how open the wood is there (the grove field, whose glades and thickets are about 100 m across) and what the ground is (tall grass, meadow, bare rock). Both follow from the place alone, so they can be asked about ground that isn't active. What each kind of animal looks for is in its data: open grass for a grazer such as the deer, and something else for one that keeps to thick cover. Where nothing suits, it takes the best there is.
- **A species can have leaders.** Its data says whether its groups have one, and how closely the others follow. Without one, each member goes to its own spot, as above.
  - The leader decides for the group: when to move on, and which way. The followers keep near it, each at a distance of its own, and still graze and look about for themselves.
  - Followers wake when the leader sets off, stops, or takes fright, so a group on the move costs about one decision and one long route. Each still finds its own way for the last few steps, so none is led through a wall or into deep water.
  - When a leader dies, another of the group takes over at once, unless the species' data says the group scatters first.
  - A follower cut off from its leader makes its own way to the group's place.
  - Out of sight, followers are updated twice a second like any other animal ([Far Simulation](./far-simulation.md), 3.1).
  - Which place the group is on still follows from the seed and the time, so a group nobody is near needs no leader worked out.
- **Water off colonist ground** is read from the planet's own water outlines, which can be worked out for any spot without keeping it active.
- **A place has to be open.** One that is built on, or walled off from the open ground outside, is passed over for the group's next, both when the group walks and when it is found again.
- **Coming near.** When a chunk becomes colonist ground and its mesh is in ([Low Resolution Mesh](./low-resolution-mesh.md)), the groups whose places are on it now are put there, before any colonist could see them, each animal where it can stand and walk away.
- **Coming and going while colonists stay.** When a group's next place is off colonist ground, its animals walk to the edge by the way that makes the whole trip shortest, and are gone from there. If they can reach none of the edge, they keep to the places they can reach. When a group's next place is on colonist ground, it walks in from the edge.
- **Coming back.** What is kept of an animal is where it was and when. When its ground is near a colonist again, it is somewhere it could have walked to since:
  - After a short time away it is near where it was, on the way to its group's place.
  - After longer it is with its group, wherever that is by now. That may be somewhere else entirely, and then it isn't here.
  - It never ends up across a river or a wall. As the colonists leave, the mesh says whether it could have walked off. One that couldn't, in a pen or on an island in a river, is found somewhere else inside the same pen or on the same island.
- **No animals where they couldn't live.** The land gives a group only to ground with enough grazing that it can walk to, so a tiny island has none.
- **The edge doesn't flicker.** An animal leaves only when it is going somewhere off colonist ground, or when its chunk is given back. One that grazes beside the edge keeps to the near side of it.
- **Every animal has an identity that lasts**: its chunk, its group, and which one it is. Marks, memories, and claims use that and not the entity, which goes when the animal is no longer simulated. Only death or the player ends a mark. As built:
  - The key is `ecs::AnimalKey`, held by the animal's `WildAnimal` component. `herdsInChunk` numbers a chunk's groups in order and each animal by its place in its group, one left out for its ground included, so the seed gives the same keys every time. An animal put down by hand (the dev verb, the headless game) is numbered on in a group of its own, `kLooseAnimals`.
  - `World::liveAnimals()` finds the entity of a key while the animal is simulated. An animal that is there already can't be spawned again.
  - An animal that isn't simulated is offered to no hunter. Its badge stays where the player last saw it. A mark that read unreachable goes back to no reason when its animal leaves, since the route verdict goes with the entity. Cancel over that badge, by a click or a drag, takes the mark off. With no tool on, a click on it selects nothing.
  - What belongs to one entity goes with it: a route verdict, a kill in progress, a running chain's target.
- **Animals of a group come and go one by one.** Some can be on colonist ground while the rest are off it.
- **What is kept, and for how long.** An animal's place, wounds, and marks are kept while it is hurt, marked, remembered by a living colonist, or shut in by something built. After that the land's answer stands again, as for animals nobody has met. An animal that has been killed is never given again.
- **Recovery.** Each chunk keeps, for each kind of animal, how many have been killed, and one timer while any are missing. The first kill starts it and later ones don't reset it. After 10 game days one animal comes back, and the timer starts again if more are missing. So ground hunted lightly recovers soon and ground hunted bare takes long. A timer takes half as long again when, as it starts, the chunks round it are missing half or more of what the land gives them. What returns is a new animal with an identity of its own, in a dead one's place in its group, and it walks in from out of sight. Animals that have only wandered off count as nothing missing.
- **How many**: 15 deer per square kilometre in deciduous forest to start with. The old herds came to about 55.

The camera places animals today, once a session for each chunk, and nothing takes them away. This replaces all of that.

## Cost

One rough figure exists: about 15 microseconds a frame for each deer simulated in full, worked out from PR 787 on the flat map with the machine busy. A colonist with four chunks round him has about 16 deer on them, a quarter of a millisecond at that rate. At that rate 300 animals would cost about 4.5 ms, so those out of sight are updated in turns. [Far Simulation](./far-simulation.md), 3.1 has what that costs on the round planet.

To measure on the round planet, early in the build: one deer and one colonist, system by system, at growing counts, and the whole against main.

## Open

- **Clearings the player makes** don't draw animals, since feeding ground is read from the natural land.
- **Bringing a deer to the player**, for hunting or an event. Kevin has put this off until it is known to be needed.
