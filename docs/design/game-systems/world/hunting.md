# Hunting

**Status:** approved by Kevin, 2026-12-26, except the tracks (requirement 10 and "Following tracks"), added after and waiting for his approval. Nothing here is built. Hunting as it works today is in [Colony orders](./colony-orders.md#hunting), and deer can come back with that before any of this.
**Created:** 2026-12-26
**Companions:** [Colony orders](./colony-orders.md) (marks and the Hunt tool), [Memory](../colonists/memory.md) (sightings), [Work priorities](../colonists/work-priorities.md), [Wild Animals](../../../technical/wild-animals.md) (where animals are)

How colonists choose a hunt, find an animal they can't see, hunt together, and bring the kill home, and what the player sees of it.

## Requirements

Each is Kevin's, with the date it was given.

1. A colonist can hunt from a sighting a few game days old. Hunting is pretty high priority, since it is time sensitive, but nobody drops everything for it. (2026-12-26)
2. Hunting skill decides how well a hunter finds an animal he can't see. "a really really good hunter would be able to follow it to its current location even if he can't see it and a really crappy hunter might set off in the wrong direction to search for it and everything in between." (2026-12-26)
3. Hunting needs no trail: a skilled hunter can just "know" the deer's exact current location. Movers could keep a trail of where they have been, which might be useful for other effects later, and it would need a limit. (2026-12-26; still so, with requirement 10 as an enhancement)
4. A hunter guesses only after going to the last known location. "maybe at extremely high skill levels the hunter could skip that?" (2026-12-26; the second part is offered as "maybe")
5. A hunter searches for as long as no need calls him away: "eventually they'll get tired and need to poop/eat/sleep/drink etc". (2026-12-26)
6. Colonists who know of the same animal can hunt it together. With the whole colony set to hunting at high priority and one deer marked, "I would expect the whole colony goes at once to that one deer". With five deer marked, five colonists should take one each. (2026-12-26)
7. The hunter can bring his kill home, "but perhaps thats its own priority work item", and the player can set it either way. (2026-12-26)
8. A hunted animal's badge stays where it was last seen, and changes to show that. (2026-12-26)
9. An Animals panel lists the animals being hunted and those the colonists remember. (2026-12-26)
10. "We will need the recent path that movers took for footprints. And tracks, so hunters could follow those". "It's not necessary, but it's an enhancement". (2026-12-26)

Everything below is proposed, to meet them.

## When a hunt is taken

- **A sighting is good for a few game days** (Kevin, 2026-12-26), three to start with. It is 30 game minutes as built, which would leave `Hunt` doing nothing on most rows of the Animals panel. Older than that, the animal stays listed as "Not seen lately". This needs hunters who can search (below), or they would walk a long way to an empty spot and give up.
- **Hunting is pretty high priority, since it is time sensitive, but nobody drops everything for it** (Kevin, 2026-12-26). Proposed: a colonist finishes the job he is on, its walk and its carrying included. When he then picks the next, a hunt on a fresh sighting is scored as though the animal were right beside him, however far off it is, with nothing added for its mark or its age. So it goes ahead of other ordered work at the same work priority, or level with a job at his feet. As the sighting ages over the three days, the score slides to what any marked job at the real distance gets. The player's numbers count as they do for any job beside him: work set a step higher wins when it is close, and needs several steps when it is far. Urgent needs come before both.

## Finding what is out of sight

What is built: a colonist takes a hunt if he saw the animal in the last 30 game minutes, walks to where he last saw it, and follows it while it is in sight. If he gets there and can't see it, he forgets that sighting and gives up. The mark stays, and any colonist who sees the animal can take the hunt. One animal has one hunter.

Proposed, in place of giving up at once:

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
- **A guess he can't stand on** moves to the nearest ground he can. Where nobody has walked yet, he goes to the nearest place to it that he can reach and carries on as he comes to know more ground. If water that he has come to stops him from getting any nearer, he leaves the hunt until he sees the animal somewhere else. He never learns of a river from failing to find a way: what he goes by is only ground colonists have been near.
- **Called away before he reaches the last known spot**, he keeps the sighting, since he hasn't looked yet.
- **How old a sighting may be** is hunting's own setting, three game days to start with. The 30 minute one also says who counts as company, and stays as it is. The mark's reason for waiting reads the same setting as the hunt.
- **The limit on how far he goes for work** is measured to where he last saw the animal, not to where it is.

### Following tracks

An enhancement for later. Everything above works without it, and is built first. With it, a hunter who finds the animal's tracks at the last known spot follows them, and guesses only when there are none or he loses them.

Every mover leaves tracks: where it really walked, for a limited time ([Far Simulation](../../../technical/far-simulation.md), 3.2).

- **A hunter follows the animal's own path**, from where he picks it up toward where the animal went, looking as he goes. A grazing animal stops often, so he gains on it.
- **Hunting skill decides how well he reads them**: how old a track he can still make out, and how likely he is to lose it as he goes. The best hunter hardly ever loses a fresh one. The worst seldom gets far.
- **When he loses them** he guesses, by the table above, and picks the tracks up again if he comes across them.
- **The best hunters still go straight there** when they would, since following a winding path is slower.
- **He can start from tracks he comes across** for an animal that is marked, without having seen it himself.
- **The player sees tracks only where a colonist can see the ground**, so they never give away an animal nobody has found.

## Hunting together, and the kill

- **Several colonists can hunt one animal**, each by his own sighting and his own guesses, so a party spreads out as it searches. Beside the animal, their work on the kill adds up.
- **An animal nobody else is hunting comes first.** A colonist joins a hunt under way only when there is no other marked animal that he could hunt now, one he has seen lately enough and can reach. His own hunt doesn't count against him, so he doesn't swap between two. So five colonists take five deer, and one deer gets them all.
- **Joining gets no push for a fresh sighting**, so colonists join when their own numbers put hunting first, and one deer doesn't empty a colony left at the defaults.
- **The kill is handled as a felled tree is.** The hunter carries the carcass to storage as part of the same trip, unless his work table has the row for storing carcasses off. After a shared kill it is the nearest of them who has that row on. If none has, it stays where it fell, for whoever does. The row is new, Carcasses, under Hauling > Stock.

## What the player sees

### Last seen

A hunted animal's badge stays where the player last saw it, and changes to show that it marks a sighting and not the animal (Kevin, 2026-12-26). Proposed look: the badge's outline and icon with no filled plate, so it can't be taken for a waiting mark, which is dimmed. Hovering it reads "Last seen 2 hours ago". It turns back into the ordinary badge over the animal once a colonist sees it again. Last-seen badges cluster only with each other.

### Animals panel

A list of the animals being hunted and of those the colonists remember, put together from all their memories (Kevin, 2026-12-26). Proposed:

- Hunted animals come first, then every other animal a living colonist remembers. Each is listed once, by its latest sighting.
- A row shows the kind, "In sight" or how long ago it was seen, who saw it, and `Hunt` or `Cancel hunt`. A hunted animal's row also says who is hunting it, or why nobody is.
- Clicking a row moves the camera to where the animal was last seen, never to where it is.
- A hunted animal stays listed when every colonist has forgotten it, so its hunt can still be cancelled.
- The list is the player's. Colonists don't share what they know, and only one who saw the animal himself can take its hunt.

## Open

- **Whether hunters tell each other** when one of them sees the animal. As proposed they don't, as with everything else a colonist knows.
- **Butchering.** A carcass feeds nobody until it exists, and it has no design yet.
