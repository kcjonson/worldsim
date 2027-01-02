# Far simulation

**Status:** approved by Kevin, 2026-12-26, except 3.2 (tracks), added after and waiting for his approval. Nothing here is built, and section 6 lists what is still open.
**Created:** 2026-12-26
**Epic:** "Spec: how the game manages theoretical millions of AI agents on the planet's surface" on Specboard
**Split off, each with its own spec:** [Low Resolution Mesh](./low-resolution-mesh.md), [Wild Animals](./wild-animals.md), [Hunting](../design/game-systems/world/hunting.md)
**Companions:** [World Coordinates](./world-coordinates.md) (what keeps ground active), [Pathfinding Architecture](./pathfinding-architecture.md) (Tier 0, routes across the planet), [Player Visibility](./player-visibility.md), [Main Loop Timing](./main-loop-timing.md)

How animals, travelling groups, and other settlements exist on a whole planet when only the ground near colonists is simulated. This document covers what each one is while nobody is near, what it becomes when a colonist arrives, and how it goes back.

It doesn't decide what lives on the planet. Other crashed ships, aliens, and sentient AI are a gameplay design of their own.

## 1. Requirements

Each is Kevin's, with the date it was given.

1. The design has room for wild animals, travelling groups, and other settlements. (2026-12-26)
2. Animals outside the visible area are not fully simulated. (2026-12-25)
3. The animals of a place nobody has been near are worked out from the land, and only changes are kept. (2026-12-26)
4. There is no fully simulated ecosystem. Other settlements may be simulated, with an obvious cap. (2026-12-26)
5. What lives on the planet is configurable and moddable. (2026-12-26)
6. Another colony can be found. Its first state is generated then, to the same detail as the player's own: buildings, supplies, storage containers, and exact resources. (2026-12-26)
7. While the player's colonists are there, that colony is simulated at the same fidelity as the player's own. Its members sleep, eat, and do jobs. (2026-12-26)
8. How long, and how far away, something a colonist has seen stays fully simulated is settled by tests. His first thought was that what is in the colonists' memory is simulated fully, for some band of time and distance. (2026-12-26)
9. Things on the planet can be put there at the first landing ("there is a colony 100km to the east") or at any time during play ("a ship has crashed 150km to the NE"). They can be triggered narrative events. (2026-12-26)
10. While the player's colonists are there, another colony keeps itself going: its people eat, sleep, haul, craft, and farm from standing orders generated with the place, and it plans nothing new. It grows only as a record. This is where to start; a colony that plans for itself would be a system of its own. (2026-12-26)
11. Whoever turns up came from somewhere. "an event like "you see a strange figure in the distance" needs to have an origin and story behind it. that human like figure in the distance needs to be from somewhere, live somewhere, and probably go back there at some point." (2026-12-26)
12. Other colonies can come to send trade caravans, which by design take days to get from one place to another. (2026-12-26)
13. Places 100 km off are that far because they won't be found by exploring. The player hears of them, or meets who comes from them. (2026-12-26)
14. Raiding parties, feral humans, and hungry packs of wolves can all work the same way as visitors and caravans. A raiding party has an origin, a hostile colony. Feral humans and wolf packs have no colony and no story behind them, so requirement 11 is not about them, but a home can be a patch of wild land, not only a settlement. (2026-12-26)
15. How others feel about the player's colony is a scale, not hostile or friendly, and probably belongs to each person, not to where they come from. A far group who hate the colony might send a party, or it might take a leader who does. If he is killed, the rest of his camp might be glad of it, "because that guy was a total jerk anyway". (2026-12-26; the scale is stated, the rest is how he leans)
16. "factions can contain settlements, settlements have a political structure and members, and there is a AI decision maker than can simulate or compute at any of the levels". (2026-12-26; offered as "maybe")
17. Something that isn't visible, for any reason, doesn't need an update every frame. (2026-12-26)
18. Movers could keep a trail of where they have been, which might be useful for other effects later, and it would need a limit. (2026-12-26)

The player's own people are outside this document. Sending a party of them a long way is a spec of its own, and should ideally be real travel: exploring, making ground, and loading and unloading as they go, not a record. (2026-12-26) A colony and an outpost on the far side of the planet both run in full, watched or not ([World Coordinates](./world-coordinates.md), rule 12).

## 2. Three states

| State | What it is | Used for | Cost |
|---|---|---|---|
| Real | Entities in the world, run by the same systems as colonists | Anything near a colonist | Every update near a colonist, twice a second out of sight (3.1) |
| Record | Who, where, what they are doing, and when that ends | Travelling groups and settlements | Only when its next moment comes |
| Implied | Nothing stored: the land and the seed give the answer | Animals nobody has met | None |

There is no state between Real and Record. One is added only if measurements show that what is near colonists can't all be real.

### 2.1 Records

A record holds the game time of its next event, and records wait in one queue ordered by that time. A record that isn't due costs nothing, so the cost follows how much happens, not how many there are. It all runs on the game clock, so game speed changes nothing but how often events come.

- A travelling group's record is its members, its route, and when it set out. Where it is now is worked out from those. It wakes at a stop, on arrival, and where its route meets active ground.
- A settlement wakes at a coarse interval, about once a day to start with, to bring its people, food, and stock up to date.
- Wild animals are not records. Where one is now is worked out when a colonist comes near ([Wild Animals](./wild-animals.md)).

A record keeps no ground active and adds nothing to the nav mesh.

The far result has to be believable. It doesn't have to match what full simulation would have given, but the same seed and the same play give the same result.

### 2.2 People in records

Each person from a colony is someone, with a name, skills, health, belongings, and a home, and no moment-to-moment life. Requirement 11 needs it: the figure in the distance is one of the people of a real place, and is the same person if they come again. The cap on settlements and groups bounds the memory.

### 2.3 Journeys

A journey has a home, a purpose, a destination, and a way back. The home is a colony or a patch of wild land. Who and what goes on it leaves the home's totals when it sets out, and what comes back is added when it returns.

There is one kind of travelling group, and the code knows nothing of traders or wolves. What a group is comes from its data: who can be in it, what sort of home it has, why it sets out, what its members do on arrival, and what makes them turn back. What they do on arrival is behaviors, the same data that drives colonists ([Queries and Chains](./queries-and-chains.md)).

| Example | Home | Sets out because | Turns back when |
|---|---|---|---|
| Trade caravan | a colony | it has goods to sell | it has traded |
| Raiding party | a hostile colony | it wants what the colony has | it has it, or has lost too many |
| Feral humans | a patch of wild land | they are hungry | they have eaten, or are driven off |
| Wolf pack | a patch of wild land | it is hungry | it has eaten, or is driven off |

The examples show what the data has to be able to say. None is a decision that the game has them.

- A group from wild land is taken out of the numbers the land implies there, and that place is a record from then on. Kill the pack, and there are fewer wolves where it came from. Its members are not named people with a history.
- Someone who dies away from home doesn't come back to it, and the home is short of them and of what they carried.
- A group has a pace in kilometres a game day, set in its data. A loaded caravan at 25 km a day takes four days over 100 km. That is a pace for crossing country, stops and nights included; once real, its people walk as anyone does.
- A group that turns back into a record out of sight carries on with its journey home. One from wild land is counted back into its land when it gets there, and its record ends.

### 2.4 Feelings and leaders

Colonists are already designed to have an opinion of each other, a score for each pair moved by what happens between them ([Mood](../design/game-systems/colonists/mood.md)). It isn't built. People in other colonies use the same score, for the people of their own colony and for the player's.

- **An opinion can be of a colony as a whole**, for people who have heard of the player's but met nobody from it. An opinion of a person they have met counts ahead of it.
- **Nothing is hostile by a flag.** A hostile colony, here and in 2.3, is one whose leader thinks badly enough of the player's to send raiders.
- **A colony has a leader**, one of its people, in the simplest political structure (2.5). The leader's opinion, with what the colony has and lacks, decides whether it sends a group and of what kind. When the leader dies another of its people takes over, whose opinions may be quite different, so a raid that costs a colony its leader can end the feud or make it worse.
- **News changes opinions, and has to get home.** Whoever returns tells what happened. When nobody does, the colony knows only that they are overdue.
- **Each person takes the news in their own way**, by what they thought of who it happened to. The death of a leader everyone disliked is good news. This is how the same event already gives different colonists different feelings ([Thoughts](../design/game-systems/colonists/thoughts.md)).

Opinions in a record change only when news arrives, so they cost nothing between events.

### 2.5 Factions, settlements, and who decides

| Level | Holds | Decides | When, to start with |
|---|---|---|---|
| Faction | its settlements | where its settlements stand with other factions, and what they do together | every few days |
| Settlement | its people, goods, buildings, and political structure | what is made, who is sent out and why | once a day |
| Person | needs, skills, opinions, belongings | what to do next | only while real, as colonists do now |

- **Each person belongs to one settlement at most, and each settlement to one faction.** A faction can have a single settlement. Wolves, feral humans, and a colonist who has left belong to none.
- **The player's colony is a settlement in the player's faction**, by the same rules. The one difference is that the player makes its decisions.
- **Every level decides the same way**: it weighs the options its data offers against what it knows, as a colonist's decision does now ([Queries and Chains](./queries-and-chains.md)). The levels differ in what they can choose from and how often they choose.
- **A higher level doesn't need the lower one to be running.** A settlement decides from its totals while it is a record, and from what is really there while it is real. So it makes the same sort of choice in both, and a faction can decide with every one of its settlements far away.
- **A political structure says whose opinion counts.** The simplest is one leader. Others, such as a council, are data. A decision reads the opinions of the people the structure names, so a faction or a settlement has no feelings of its own to keep in step with theirs.

### 2.6 How a record comes to exist

Two ways, making the same thing: when the planet is set up at the first landing, and when an event makes one during play. An event is data, as a [story moment](../design/features/game-start/story-moments.md) is, so a mod adds one with a file.

- **What is asked for** is a kind of thing, a distance, and a direction, each of which can be a range: a crashed ship, 100 to 200 km off, roughly north-east.
- **Where it goes** is the nearest fitting place to that. It has to be on ground its kind can stand on, off ground a colonist has seen, and outside active ground, since nothing appears in view. If no place fits, the event doesn't happen.
- **The words follow the place.** The text gives the distance and direction of the spot chosen, not of what was asked for.
- **Who comes from a colony has a home first.** An event that brings such a person picks a settlement that could have sent them, or puts one on the planet if none could. The person is one of its people, and the journey is made as if it had begun days earlier, so they are arriving now and their way home is already known.
- **What the player knows is kept apart from what exists.** A record can be there with nobody aware of it. An event can tell the player about one it makes, or about one that was there all along. Being told gives a direction and a distance, and reveals no ground.
- **The caps hold.** An event that would go past one doesn't happen.

## 3. Changing state

**Colonist ground** is the chunks that a colonist keeps active: taken when he comes within 128 m, given back when he is past 256 m. That gap keeps a chunk from switching back and forth as he moves. Chunks that only a building or the camera keeps active are not part of it.

**Record to Real** happens where colonist ground begins, before any colonist could see it. It reaches at least 128 m from a colonist and sight reaches 30 m, so there are about 100 m of walking in which to do it.

**Real to Record** happens out of every colonist's sight. Where, for people, is not settled (requirement 8).

- Nothing appears, vanishes, or jumps in view.
- What was true stays true both ways: the same people, wounds, goods, and buildings.
- Creatures that are real because a colonist is near don't keep ground active by themselves. Otherwise they would never go back to being records. Wild animals already hold none; every other mover does today, so people from elsewhere need a rule by owner.

### 3.1 How often a mover is updated

The ground a mover walks on, sparse or detailed, follows from where it is ([Low Resolution Mesh](./low-resolution-mesh.md)), and how often it is updated follows from whether a colonist could see it. The camera has no part in either: something a colonist sees and the player isn't looking at is simulated the same, and only its drawing is skipped.

- **Colonists**: every update, always.
- **A wild animal within a colonist's reach**: every update. His reach is his sight, all that he and the animal can walk in half a second, and 4 m.
- **A wild animal out of everybody's reach**: in turns, twice a second of play, each time by all the time since its last turn. `FarAnimalSystem` says who is far and whose turn it is, and every system that goes through movers one by one asks it. Turns go by the update number and the animal's key, so they are spread over the updates, and the same start plays the same way again.
- **Coming near**: whether anybody is near is looked at in the animal's own turn, before it moves. So one that comes near is brought up to date in that same update, still out of sight, and from then on is updated every time.
- **An animal somebody hunts or walks to**: every update, however far off it is.
- **A long step** goes along the route through every corner and ends on it, never across, and it stands for a turn when the ground, a wall it has just seen, or a door has changed its route, instead of walking on while it is asked again.
- **Bodies don't collide** out of reach, neither with each other nor with walls and placed things.

People from elsewhere (section 2) are not in it yet: they come with records.

**Dropped, and why.** This section first had a mover out of sight leave all that, its place worked out from its route and when it set out whenever something asked, with a time set for its next look at who is near. That is cheaper still for one that walks or stands for long. But every reader of a place would have had to ask for it, each thing that ends a route would have had to wake it, and its place would have had to be written back before anyone could see it. Turns keep one place, always written down and at most half a second old, and the cost is low enough for the 300 animals of [Wild Animals](./wild-animals.md). If a lot more are ever wanted, this is where to look again.

**Cost**, on 2027-01-01: the quickstart landing, one colonist, the deer spread round him at 8 m apart, so that 20 to 25 are within his reach. One run each on a machine that was mostly idle before and after, in milliseconds a frame of 1/60 s, over the same game without deer (`BM_WholeGame`).

| Deer | Speed | All updated every time | In turns |
|---|---|---|---|
| 100 | 1x | 0.28 | 0.13 |
| 100 | 10x | 2.82 | 1.23 |
| 300 | 1x | not measured | 0.29 |
| 300 | 10x | not measured | 2.65 |

A far deer costs about a quarter of a near one. Of the 2.65 ms, what they see takes 0.86, the nav system 0.59, and decisions 0.48.

### 3.2 Tracks

Proposed, for requirement 18, as an enhancement that nothing else waits for: "We will need the recent path that movers took for footprints. And tracks, so hunters could follow those" (2026-12-26).

- **Every mover keeps the path it has just walked**: the corners it passed, and when. Not a mark for each step. Footprints along the way are worked out from it when they are drawn.
- **It costs almost nothing out of sight**, since a mover there already is a route and a time it set out. When it takes a new route, the part it walked is kept.
- **The limit is age, and then number.** A track lasts one game day to start with, and each mover keeps at most 200 corners, the oldest going first. At about 24 bytes a corner, 300 movers come to about 1.5 MB.
- **Tracks belong to the ground.** They stay when the mover dies or goes off colonist ground, until they are too old, and go when their chunk is given back. They can be asked for by place, as in "what passed near here?", and by mover.
- **No tracks from time away.** An animal whose place was worked out as the colonists came back left none while they were gone.
- **They are part of the simulation**: counted in ticks, the same on every machine, and saved.

How long tracks last on mud, grass, or rock, and in rain, can come later as numbers for each kind of ground. What footprints look like is a matter of drawing, and goes with trampled grass.

## 4. Another colony

The extreme case, and the test of the rest.

### 4.1 Before it is found

A record: where it is, its people, how long it has been there, and totals of what it owns. No layout exists.

### 4.2 Found

Its first state is generated once, from the record and the seed: foundations, walls, doors, rooms, furniture, storage containers and exactly what is in each, beds and who owns them, and each person's needs and current task. The totals in the record are what is shared out, so nothing is invented or lost.

It is generated off the main thread and is finished before a colonist can see any of it. From then on the layout is fact and is never generated again.

### 4.3 While colonists are there

Its people run on the same systems as the player's: needs, decisions, hauling, crafting, sleep. There is no second, simpler version of a colonist.

### 4.4 After they leave

Proposed: the layout is kept exactly, and the colony becomes a record again with its people and totals. On return the days that passed are applied to it: food eaten, goods made, people come and gone. The new totals are put into the containers it already has.

### 4.5 What stands in the way

The simulation assumes one colony. Read on main, 2026-12-26:

- `ColonyMember` is an empty tag. It says that someone is in the colony, not which one.
- `GoalTaskRegistry` is one list of work for the whole world, so two colonies would haul to each other's storage containers and craft each other's orders.
- The colony's stock counts what every `ColonyMember` holds.
- The player's roster, work table, and seen area are all read from the same tag, so another colony's people would show in the player's lists and reveal ground.

Which settlement something belongs to (2.5) has to be known everywhere before a second one can exist. The empty tag becomes membership of a settlement, and work, stock, and lists are kept for each. That is work of its own, ahead of this section, and nothing else in this document needs it.

## 5. Cost

Measured on the round planet, on an idle machine ([simulation-threading.md](./simulation-threading.md), Cost): 10 to 13 microseconds a frame for each fully simulated deer, with 30 and 100 of them beside one colonist, and 153 to 185 for each of 30 or 50 colonists at work. At the deer's rate 2 ms a frame is about 150 to 200 deer. Animals that travel far over sparse ground are not in it.

To measure on the round planet, before the band and the caps are set:

1. One deer and one colonist, system by system, at growing counts.
2. A second colony's worth of people beside the player's.
3. Turning a record into a whole colony: total time, and the longest the main thread waits.
4. The record queue at 1x and 10x game speed.
5. Movers out of sight (3.1), at growing counts.

Whatever is built gets perf tests against main.

## 6. Open

- **Feelings and leaders** (2.4) are written out from how Kevin leans in requirement 15. How a new leader is chosen, and what moves an opinion and by how much, are gameplay to design. Opinions get a spec of their own (the epic "Spec: opinions, how people feel about each other and about other colonies").
- **How a place is chosen to send a group**, and how often, so that the player isn't swamped or left alone. That is the pacing of the story system, not of this one.
- **How a layout is generated**: from hand-made pieces, by rules, or both.
- **The caps** on settlements and travelling groups.
- **What happens to a colony after the player's colonists leave** (4.4) is a proposal.
