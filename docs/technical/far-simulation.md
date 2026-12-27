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
24. Hunted-out ground recovers. Not every kind of animal lives in a herd; some travel alone. There has to be a balance against over-hunting, so new animals don't come just because none are there now: "maybe some sort of timer?" (2026-12-26)
25. About 15 deer per square kilometre is a good starting point. (2026-12-26)
26. A hunter searches for as long as no need calls him away: "eventually they'll get tired and need to poop/eat/sleep/drink etc". (2026-12-26)
27. Colonists who know of the same animal can hunt it together. With the whole colony set to hunting at high priority and one deer marked, "I would expect the whole colony goes at once to that one deer". With five deer marked, five colonists should take one each. (2026-12-26)
28. The hunter can bring his kill home, "but perhaps thats its own priority work item", and the player can set it either way. (2026-12-26)

The player's own people are outside this document. Sending a party of them a long way is a spec of its own, and should ideally be real travel: exploring, making ground, and loading and unloading as they go, not a record. (2026-12-26) A colony and an outpost on the far side of the planet both run in full, watched or not ([World Coordinates](./world-coordinates.md), rule 12).

## 2. Three states

| State | What it is | Used for | Cost |
|---|---|---|---|
| Real | Entities in the world, run by the same systems as colonists | Anything near a colonist | Every frame in sight, now and then out of it (3.3) |
| Record | Who, where, what they are doing, and when that ends | Travelling groups, settlements, animals that play has changed | Only when its next moment comes |
| Implied | Nothing stored: the land and the seed give the answer | Animals nobody has met | None |

There is no state between Real and Record. One is added only if measurements show that what is near colonists can't all be real.

### 2.1 Records

A record holds the game time of its next event, and records wait in one queue ordered by that time. A record that isn't due costs nothing, so the cost follows how much happens, not how many there are. It all runs on the game clock, so game speed changes nothing but how often events come.

- A travelling group's record is its members, its route, and when it set out. Where it is now is worked out from those. It wakes at a stop, on arrival, and where its route meets active ground.
- A settlement wakes at a coarse interval, about once a day to start with, to bring its people, food, and stock up to date.
- An animal's place at any time is worked out, not simulated (3.2). Its group has an entry in the queue only while it is close enough to walk onto colonist ground.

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

**Real to Record** happens out of every colonist's sight. For animals it is where colonist ground ends (3.1). For people it is not settled (requirement 8).

- Nothing appears, vanishes, or jumps in view.
- What was true stays true both ways: the same people, wounds, goods, and buildings.
- Creatures that are real because a colonist is near don't keep ground active by themselves. Otherwise they would never go back to being records. Wild animals already hold none; every other mover does today, so people from elsewhere need a rule by owner.

### 3.1 The low resolution mesh

Proposed, from requirements 18 and 19. **Colonist ground** is the chunks that a colonist keeps active: taken when he comes within 128 m, given back when he is past 256 m. That gap keeps a chunk from switching back and forth as he moves. A mover other than a colonist is real while it is on colonist ground. What it walks on depends on where it is:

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

This changes the earlier plan for Tier 1, a geography mesh made at load that always exists. That can wait until something needs a route across country while it is a record, as a caravan will.

### 3.2 Animals coming and going

Proposed, from requirements 3, 24, and 25.

- **Animals live in groups of one or more.** An animal that travels alone is a group of one, by the same rules. The land and the seed give each chunk its groups.
- **A group has a home and a few places it grazes round**, a fixed set worked out from the seed when the group is first needed: up to 400 m from home, 100 to 300 m from one to the next, and all joined to home by ground that is dry or can be waded. Every so often it moves to a neighbouring one. Which one it is on at a given time follows from the seed and the time alone, with no replaying of earlier moves. Each member has its own spot round the place. A group therefore doesn't drift off for good, and the ground round a settled colony doesn't empty.
- **Its places are real feeding ground, not random spots.** The seed offers a number of spots round the home and the group takes the best of them for its kind. Two things the land already has say how good a spot is: how open the wood is there (the grove field, whose glades and thickets are about 100 m across) and what the ground is (tall grass, meadow, bare rock). Both follow from the place alone, so they can be asked about ground that isn't active. What each kind of animal looks for is in its data: open grass for a grazer such as the deer, and something else for one that keeps to thick cover. Where nothing suits, it takes the best there is.
- **Water off colonist ground** is read from the planet's own water outlines, which can be worked out for any spot without keeping it active.
- **A place has to be open.** One that is built on, or walled off from the open ground outside, is passed over for the group's next, both when the group walks and when it becomes real.
- **Groups walk in as well as out.** When the place of a group near colonist ground comes to lie on it, the group becomes real at the edge and walks in.
- **Nothing jumps when it stops being real.** An animal's record starts from where it stood, and it walks from there to its group's place at its own pace. Only once it has arrived is its place the group's.
- **The edge doesn't flicker.** A real animal becomes a record only when where it is going is off colonist ground, or when its chunk is given back. One that only grazes over the line stays real, up to 50 m past it.
- **Every animal has an identity that lasts**: its chunk, its group, and which one it is. Marks, memories, and claims use that and not the entity, which goes when the animal stops being real. Only death ends a mark.
- **Each animal changes state by itself.** A group with some members on colonist ground is part real, and its record holds the rest.
- **When it is forgotten.** An animal stays a record while it is hurt, marked, or remembered by a living colonist. After that the land's answer stands again. An animal that has been killed is never given again.
- **Recovery.** Each chunk keeps, for each kind of animal, how many have been killed, and one timer while any are missing. The first kill starts it and later ones don't reset it. After 10 game days one animal comes back, and the timer starts again if more are missing. So ground hunted lightly recovers soon and ground hunted bare takes long. A timer takes half as long again when, as it starts, the chunks round it are missing half or more of what the land gives them. Running timers wait in the record queue. What returns is a new animal with an identity of its own, in a dead one's place in its group, and it walks in from out of sight. Animals that have only wandered off count as nothing missing.
- **How many**: 15 deer per square kilometre in deciduous forest to start with. The old herds came to about 55.

The camera places animals today, once a session for each chunk, and nothing takes them away. This replaces all of that.

### 3.3 How often a mover is updated

Proposed, from requirement 20. The mesh follows from where a mover is, and how often it is updated follows from whether a colonist can see it. The camera has no part in either: something a colonist sees and the player isn't looking at is simulated the same, and only its drawing is skipped.

- **In a colonist's sight**: every frame.
- **Out of sight**: its place at any moment is worked out from its route and when it set out. It leaves everything that goes through movers one by one (sight, collision, physics), since the place stored on it is out of date. One function answers where it is now, and anything that asks uses that.
- **What wakes it**: it arrives; it chooses what to do next; it comes to the nav mesh's edge; the nav mesh grows or changes over it or over the rest of its route; a chunk on its route is dropped. If the mesh has grown over it and it stands in a tree, it moves to the nearest place it can stand, still out of sight.
- **Coming into sight**: each one's next check is set by how long it and the nearest colonist would need to close the gap between it and his sight, so it depends on neither the game speed nor the frame rate. Its place is written back before sight is worked out.
- **Acting on something real**, as a raider attacking from out of sight: every frame, seen or not. A hunted animal that nobody sees isn't one of these, since its hunter goes by what he knows.
- **Bodies don't collide** out of sight.
- **Colonists**: every frame, always.

### 3.4 Hunting what is out of sight

What is built: a colonist takes a hunt if he saw the animal in the last 30 game minutes, walks to where he last saw it, and follows it while it is in sight. If he gets there and can't see it, he forgets that sighting and gives up. The mark stays, and any colonist who sees the animal can take the hunt. One animal has one hunter.

Proposed, from requirements 21 to 23 and 26, in place of giving up at once:

1. He goes to the last known spot first, and looks round from there. Only a hunter in about the top tenth of the skill's range skips this, and makes his first guess from where he stands when he takes the hunt.
2. He guesses where the animal is now. The guess is its real place, moved by an error in any direction.
3. He walks to the guess, looking as he goes. If he sees the animal, the hunt goes on as usual.
4. If he gets there and doesn't, he guesses again, for as long as no urgent need calls him away. From the last known spot on, the hunt counts as his own unfinished work, as a craft under way does, so ordinary jobs don't draw him off it.
5. When one does, the search is over: he forgets the sighting. The mark stays, and he goes again only once he has seen the animal again.

| Skill | Largest error of the first guess, as a share of how far off the animal is | What he does |
|---|---|---|
| Highest | none | walks straight to it |
| Middle | half | heads roughly the right way, and may need a few guesses |
| Lowest | twice | may set off the wrong way entirely |

The error slides between these with no steps; skipping the last known spot is the one thing that starts at a set skill. A sighting's age makes the error larger, by half again at most. An error's size is drawn evenly from none to the largest. Later guesses are never off by more than the distance left, or even the worst hunter would on average move away from the animal. The numbers are guesses to tune in play.

- **A guess sticks** until he has walked to it. It is kept with his sighting, so taking the mark off and putting it back doesn't give him another.
- **A guess he can't stand on** moves to the nearest ground he can. Ground nobody has walked has no nav mesh, so he goes as far toward it as he can and carries on as more is meshed. If water bars the way, the animal can't be reached for him, and he leaves the hunt until he sees it somewhere else.
- **Called away before he reaches the last known spot**, he keeps the sighting, since he hasn't looked yet.
- **How old a sighting may be** is hunting's own setting, three game days to start with. The 30 minute one also says who counts as company, and stays as it is. The mark's reason for waiting reads the same setting as the hunt.
- **The limit on how far he goes for work** is measured to where he last saw the animal, not to where it is.

### 3.5 Hunting together, and the kill

Proposed, from requirements 27 and 28.

- **Several colonists can hunt one animal**, each by his own sighting and his own guesses, so a party spreads out as it searches. Beside the animal, their work on the kill adds up.
- **An animal nobody else is hunting comes first.** A colonist joins a hunt under way only when there is no other marked animal that he could hunt now, one he has seen lately enough and can reach. His own hunt doesn't count against him, so he doesn't swap between two. So five colonists take five deer, and one deer gets them all.
- **Joining gets no push for a fresh sighting** ([Colony orders](../design/game-systems/world/colony-orders.md)), so colonists join when their own numbers put hunting first, and one deer doesn't empty a colony left at the defaults.
- **The kill is handled as a felled tree is.** The hunter carries the carcass to storage as part of the same trip, unless his work table has the row for storing carcasses off. After a shared kill it is the nearest of them who has that row on. If none has, it stays where it fell, for whoever does. The row is new, Carcasses, under Hauling > Stock.

Deer come back with 3.1 to 3.3. This section and 3.4 follow, and until then hunting works as it is built.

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
6. Movers out of sight (3.3), at growing counts.

Whatever is built gets perf tests against main.

## 6. Open

- **Feelings and leaders** (2.4) are written out from how Kevin leans in requirement 15. How a new leader is chosen, and what moves an opinion and by how much, are gameplay to design. Opinions get a spec of their own (the epic "Spec: opinions, how people feel about each other and about other colonies").
- **How a place is chosen to send a group**, and how often, so that the player isn't swamped or left alone. That is the pacing of the story system, not of this one.
- **How a layout is generated**: from hand-made pieces, by rules, or both.
- **Trails** (requirement 22). Nothing records where a mover has been, only the route ahead of it. Left until an effect needs one.
- **Whether hunters tell each other** when one of them sees the animal. As proposed they don't, as with everything else a colonist knows.
- **The caps** on settlements and travelling groups.
- **What happens to a colony after the player's colonists leave** (4.4) is a proposal.
- **Bringing a deer to the player**, for hunting or an event. Kevin has put this off until it is known to be needed. A record that is given somewhere to go would do it.
