# Wild animals

**Status:** draft, waiting for Kevin's approval. Nothing here is built. The deer's drawing, its behavior, and the old herd placement are in the code, switched off.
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

Requirement 3's set distance has become the chunks colonists keep active, his own later suggestion ([Low Resolution Mesh](./low-resolution-mesh.md), requirement 2).

## Design

Proposed. Colonist ground is the chunks a colonist keeps active, and real, record, and implied are the three states of [Far Simulation](./far-simulation.md), 2 and 3.

- **Animals live in groups of one or more.** An animal that travels alone is a group of one, by the same rules. The land and the seed give each chunk its groups.
- **A group has a home and a few places it grazes round**, a fixed set worked out from the seed when the group is first needed: up to 400 m from home, 100 to 300 m from one to the next, and all joined to home by ground that is dry or can be waded. Every so often it moves to a neighbouring one. Which one it is on at a given time follows from the seed and the time alone, with no replaying of earlier moves. Each member has its own spot round the place. A group therefore doesn't drift off for good, and the ground round a settled colony doesn't empty.
- **Its places are real feeding ground, not random spots.** The seed offers a number of spots round the home and the group takes the best of them for its kind. Two things the land already has say how good a spot is: how open the wood is there (the grove field, whose glades and thickets are about 100 m across) and what the ground is (tall grass, meadow, bare rock). Both follow from the place alone, so they can be asked about ground that isn't active. What each kind of animal looks for is in its data: open grass for a grazer such as the deer, and something else for one that keeps to thick cover. Where nothing suits, it takes the best there is.
- **Water off colonist ground** is read from the planet's own water outlines, which can be worked out for any spot without keeping it active.
- **A place has to be open.** One that is built on, or walled off from the open ground outside, is passed over for the group's next, both when the group walks and when it becomes real.
- **Groups walk in as well as out.** When the place of a group near colonist ground comes to lie on it, the group becomes real at the edge and walks in. An animal becomes real only once its chunk's ground is in the mesh ([Low Resolution Mesh](./low-resolution-mesh.md)), out of every colonist's sight, and where it can stand and walk away.
- **Walking out.** When its next place is off colonist ground, an animal heads for the spot on the edge, among those it can reach, that makes the whole way shortest. If it can reach none, it keeps to the places it can reach.
- **Nothing jumps when it stops being real.** An animal's record starts from where it stood, and it walks from there to its group's place at its own pace. Only once it has arrived is its place the group's. One that had no way out when it stopped being real, because it is walled in or on an islet, stays where it is until it is real again. The mesh answers that: a pen's walls stay in it after the colonists have gone.
- **The edge doesn't flicker.** A real animal becomes a record only when where it is going is off colonist ground, or when its chunk is given back. One that grazes beside the edge keeps to the near side of it.
- **Every animal has an identity that lasts**: its chunk, its group, and which one it is. Marks, memories, and claims use that and not the entity, which goes when the animal stops being real. Only death ends a mark.
- **Each animal changes state by itself.** A group with some members on colonist ground is part real, and its record holds the rest.
- **When it is forgotten.** An animal stays a record while it is hurt, marked, or remembered by a living colonist. After that the land's answer stands again. An animal that has been killed is never given again.
- **Recovery.** Each chunk keeps, for each kind of animal, how many have been killed, and one timer while any are missing. The first kill starts it and later ones don't reset it. After 10 game days one animal comes back, and the timer starts again if more are missing. So ground hunted lightly recovers soon and ground hunted bare takes long. A timer takes half as long again when, as it starts, the chunks round it are missing half or more of what the land gives them. Running timers wait in the record queue. What returns is a new animal with an identity of its own, in a dead one's place in its group, and it walks in from out of sight. Animals that have only wandered off count as nothing missing.
- **How many**: 15 deer per square kilometre in deciduous forest to start with. The old herds came to about 55.

The camera places animals today, once a session for each chunk, and nothing takes them away. This replaces all of that.

## Cost

One rough figure exists: about 15 microseconds a frame for each deer simulated in full, worked out from PR 787 on the flat map with the machine busy. A colonist with four chunks round him has about 16 deer on them, a quarter of a millisecond at that rate. So deer can come back updated every frame, and the cheaper updates for movers out of sight ([Far Simulation](./far-simulation.md), 3.1) can follow when measurements call for them.

To measure on the round planet, early in the build: one deer and one colonist, system by system, at growing counts, and the whole against main.

## Open

- **Clearings the player makes** don't draw animals, since feeding ground is read from the natural land.
- **Bringing a deer to the player**, for hunting or an event. Kevin has put this off until it is known to be needed. A record that is given somewhere to go would do it.
