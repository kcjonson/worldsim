# Far simulation

**Status:** first draft, being worked out with Kevin. Nothing here is built.
**Created:** 2026-12-26
**Epic:** "Spec: how the game manages theoretical millions of AI agents on the planet's surface" on Specboard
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
17. Animals are simulated within a set distance of the colonists themselves, past what they can see, and not by what has been explored. He gave 1 km as an example. (2026-12-26; this replaces the memory idea in requirement 8 for animals)
18. Off the nav mesh, things walk without it. Once they reach its edge they must respect it. Off it they still respect geography, so nothing crosses a river it shouldn't; trees don't matter there. (2026-12-26)
19. The chunks round the colonists each carry a low resolution geography mesh, rivers now and maybe other features later, and movers are simulated on it at low resolution. No further radius is needed. (2026-12-26; this replaces the set distance in requirement 17)
20. Something that isn't visible, for any reason, doesn't need an update every frame. (2026-12-26)
21. Hunting skill decides how well a hunter finds an animal he can't see. "a really really good hunter would be able to follow it to its current location even if he can't see it and a really crappy hunter might set off in the wrong direction to search for it and everything in between." (2026-12-26)
22. Hunting needs no trail: a skilled hunter can just "know" the deer's exact current location. Movers could keep a trail of where they have been, which might be useful for other effects later, and it would need a limit. (2026-12-26)
23. A hunter guesses only after going to the last known location. "maybe at extremely high skill levels the hunter could skip that?" (2026-12-26; the second part is offered as "maybe")

The player's own people are outside this document. Sending a party of them a long way is a spec of its own, and should ideally be real travel: exploring, making ground, and loading and unloading as they go, not a record. (2026-12-26) A colony and an outpost on the far side of the planet both run in full, watched or not ([World Coordinates](./world-coordinates.md), rule 12).

## 2. Three states

| State | What it is | Used for | Cost |
|---|---|---|---|
| Real | Entities in the world, run by the same systems as colonists | Anything near a colonist | Every frame in sight, now and then out of it (3.2) |
| Record | Who, where, what they are doing, and when that ends | Travelling groups, settlements, animals that play has changed | Only when its next moment comes |
| Implied | Nothing stored: the land and the seed give the answer | Animals nobody has met | None |

There is no state between Real and Record. One is added only if measurements show that what is near colonists can't all be real.

### 2.1 Records

A record holds the game time of its next event, and records wait in one queue ordered by that time. A record that isn't due costs nothing, so the cost follows how much happens, not how many there are. It all runs on the game clock, so game speed changes nothing but how often events come.

- A travelling group's record is its members, its route, and when it set out. Where it is now is worked out from those. It wakes at a stop, on arrival, and where its route meets active ground.
- A settlement wakes at a coarse interval, about once a day to start with, to bring its people, food, and stock up to date.
- An animal record never wakes. It is brought up to date when a colonist comes near, from the time that has passed.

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

**Record to Real** happens where active ground begins, before any colonist could see it. Active ground reaches at least 128 m from a colonist and sight reaches 30 m, so there are about 100 m of walking in which to do it.

**Real to Record** happens out of every colonist's sight, past the band of requirement 8.

- Nothing appears, vanishes, or jumps in view.
- What was true stays true both ways: the same people, wounds, goods, and buildings.
- Creatures that are real because a colonist is near don't keep ground active by themselves. Otherwise they would never go back to being records. Today every mover and every building holds its ground, so this needs a rule by owner.

### 3.1 The low resolution mesh

Proposed, from requirements 18 and 19. A mover other than a colonist is real while it is on a chunk that a colonist keeps active. What it walks on depends on where it is:

| Where | Reaches | Walks on |
|---|---|---|
| Near colonists | 46 m, and wherever colonists have been | the nav mesh: trees, walls, and water |
| The rest of their active chunks | at least 128 m, often several hundred, since chunks load whole | the low resolution mesh: rivers and ponds, later cliffs and the like |
| Past those | the planet | nothing: it is a record or implied |

- The mesh is made and dropped with its chunk, from the exact water outlines the chunk already has. Water that can be waded is crossed as it is on the nav mesh. It holds no trees.
- **The nav mesh wins** wherever both exist. A mover that finds a wall in its way there goes round or gives up.
- **One route can use both**: over the low resolution mesh to the nav mesh's edge, then on over the nav mesh. They join at points that come from the terrain, not at chunk corners (Kevin, 2026-11-12). This is the hardest part to get right.
- **At the last active chunk** a mover that keeps going becomes a record, and has really left.
- **Colonists don't use it.** It would take them round rivers they have never seen.
- **Only colonists' chunks count.** Buildings keep ground active too, but animals round an empty outpost are not simulated.

This changes the earlier plan for Tier 1, a geography mesh made at load that always exists. That can wait until something needs a route across country while it is a record, as a caravan will.

### 3.2 How often a mover is updated

Proposed, from requirement 20. The mesh follows from where a mover is, and how often it is updated follows from whether a colonist can see it. The camera has no part in either: something a colonist sees and the player isn't looking at is simulated the same, and only its drawing is skipped.

- **In a colonist's sight**: every frame.
- **Out of sight**: its place at any moment is worked out from its route and when it set out. It is updated when it arrives, chooses what to do next, or comes to the nav mesh's edge.
- **Coming into sight**: movers near a colonist's sight are checked about once a second of real time, farther ones less often, and always early enough that they walk into view and don't appear in it. Faster game speeds have to check more often.
- **Acting on something real**, as a raider attacking from out of sight: every frame, seen or not. A hunted animal that nobody sees isn't one of these, since its hunter goes by where he last saw it.
- **Colonists**: every frame, always.

### 3.3 Hunting what is out of sight

What is built: a colonist takes a hunt if he saw the animal in the last 30 game minutes, walks to where he last saw it, and follows it while it is in sight. If he gets there and can't see it, he forgets that sighting and gives up. The mark stays, and any colonist who sees the animal can take the hunt.

Proposed, from requirements 21 to 23, in place of giving up at once:

1. He goes to the last known spot first, and looks round from there. Only a hunter in about the top tenth of the skill's range skips this, and makes his first guess from where he stands when he takes the hunt.
2. He guesses where the animal is now. The guess is its real place, moved by an error in any direction. Skill sets how large the error can be, and the longer since he saw it, the larger it gets.
3. He walks to the guess, looking as he goes. If he sees the animal, the hunt goes on as usual.
4. If he gets there and doesn't, he guesses again, until he reaches the limit.
5. At the limit he forgets the sighting and goes back to work. The mark stays, and nobody is sent to look again until someone sees the animal.

| Skill | Largest error, as a share of how far off the animal is | What he does |
|---|---|---|
| Highest | none | walks straight to it |
| Middle | half | heads roughly the right way, and may need a few guesses |
| Lowest | twice | may set off the wrong way entirely |

The error slides between these with no steps; skipping the last known spot is the one thing that starts at a set skill. The numbers are guesses to tune in play, as is the limit of 30 game minutes of searching.

- **A guess sticks** until he has walked to it. He can't stand and guess again for a better one.
- An urgent need ends the search, as it ends other work.
- An animal keeps its identity and its mark as a record, so it is the same one if it is found again.

With this, a hunt can start from a sighting up to a few game days old, three to start with, and ranks high while the sighting is fresh ([Colony orders](../design/game-systems/world/colony-orders.md)).

Deer can come back before any of this is built, with hunting as it is now.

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

One rough figure exists: about 15 microseconds a frame for each fully simulated deer, worked out from PR 787 on the flat map with the machine busy. At that rate 2 ms a frame is about 130 deer. Nobody has measured what a person costs in these terms, and it will be more.

To measure on the round planet, before the band and the caps are set:

1. One deer and one colonist, system by system, at growing counts.
2. A second colony's worth of people beside the player's.
3. Turning a record into a whole colony: total time, and the longest the main thread waits.
4. The record queue at 1x and 10x game speed.
5. The low resolution mesh: time to make one chunk's and its size, dry and with a river.
6. Movers out of sight (3.2), at growing counts.

Whatever is built gets perf tests against main.

## 6. Open

- **Feelings and leaders** (2.4) are written out from how Kevin leans in requirement 15. How a new leader is chosen, and what moves an opinion and by how much, are gameplay to design. Opinions get a spec of their own (the epic "Spec: opinions, how people feel about each other and about other colonies").
- **How a place is chosen to send a group**, and how often, so that the player isn't swamped or left alone. That is the pacing of the story system, not of this one.
- **How a layout is generated**: from hand-made pieces, by rules, or both.
- **How many animals there are.** The old herds came to about 55 deer per square kilometre in deciduous forest, which Kevin thought dense. About 5 is proposed, so that finding deer takes some exploring and isn't guaranteed.
- **Trails** (requirement 22). Nothing records where a mover has been, only the route ahead of it. Left until an effect needs one.
- **How herds move.** A deer walks 2 to 7 m, grazes, and does it again, so a herd hardly leaves where it was put. Proposed: a herd has a place it grazes round, which moves 100 to 300 m now and then. That is what brings animals into and out of sight.
- **The caps** on settlements and travelling groups.
- **What happens to a colony after the player's colonists leave** (4.4) is a proposal.
- **Bringing a deer to the player**, for hunting or an event. Kevin has put this off until it is known to be needed. A record that is given somewhere to go would do it.
