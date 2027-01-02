# Ownership

**Status:** Design
**Created:** 2026-12-22

---

## What it is

Some things belong to somebody. Ana's coat is Ana's: nobody else wears it, and it goes in her own box, whoever carries it there. Ownership covers clothes, tools, beds, and the containers people keep their things in.

A thing has one owner or none. A thing with no owner is **shared**, and any colonist can use it. Everything starts shared unless a rule below says otherwise.

## How a thing gets an owner

| Thing | Becomes owned |
|---|---|
| Clothes | when a colonist puts them on; starting clothes are owned from landing |
| Tools | when a colonist equips one for their work, or when the player gives one to someone |
| Beds | when the player gives one to someone, or when a colonist with no bed sleeps in a shared one that isn't set communal |
| Storage containers | only when the player gives one to someone |

The player can set a bed **communal**. Anyone can sleep in it and it never gets an owner, however often the same person uses it: good for a bunkhouse, or for guests after a party. Setting it on an owned bed takes the bed from its owner.

Owning a bed doesn't make the [bedroom](../world/rooms.md#bedroom) theirs.

Tools work like clothes: once equipped, a tool is that colonist's. Hauling one to storage, or having just made one, isn't equipping it.

The player can give anything ownable to any colonist, and take it back, at any time.

## What it changes

- **Nobody else uses it.** Other colonists don't wear it, pick it up to work with, or sleep in it.
- **Anyone may haul it, and it stays its owner's.** A hauler can't use it, equip it, or keep it. It goes to its owner's container or to shared storage ([Hauling owned things](#hauling-owned-things)). If it's lying where something is being built, it's set aside and is still owned.
- **Its owner reaches for it first.** Owning a thing is a strong pull when choosing between things that would do.

This isn't the "forbidden" flag [Storage](../../features/storage-system.md#no-forbidden-state) rules out. The player never has to mark or unmark anything to keep hauling going, and an owned thing is still in use by its owner.

## Tools

A tool lying about or in storage is shared until somebody equips it. A colonist whose work needs an axe and who has none fetches a shared one, and from then on it's theirs. They don't fetch a second while they can get their own.

Colonists never take a tool from one another, whether its owner is working, idle, or asleep. With one axe in the colony, one colonist fells the trees until somebody makes another. Only the player can move it to someone else, by changing its owner.

Once the player has given it to someone, that colonist goes and takes it from whoever has it, out of their hands, off their belt, or out of their pack, worn or lying beside their bed. It makes no difference whether they are asleep or working: a sleeper sleeps on, and a cut being made with it ends there. It has to be as near, and as reachable, as any tool they would fetch for that work. Somebody on the move sets it down where they are instead, and it's fetched from there.

A tool its owner has set down is still theirs, and they go back for it when they need it. An interruption never costs them their tool: whatever they were hauling is dropped first.

They give up on their own tool when they can't get to it, when it isn't where they last knew it to be, or when it, or every piece of the work they could do now by way of it, is farther than they go for work (2 km). If it was moved while they weren't looking they find that out by going there. Then:

1. They go for a shared one they know of and can get to. It's theirs once they take it, and the old one is shared from that moment. If they never get there, the old one is still theirs.
2. With no shared one either, the work stays where it is and says it needs an axe, and they do other work meanwhile.

On the way to a shared one they don't turn back because their own is in reach again. Being given one by the player does turn them. A way that was shut is tried again after a while, so a tool behind a wall is fetched once there's a door.

## Owned storage

Any storage container can have an owner. A Storage Box given to Bo is Bo's personal storage box: only Bo's things go in, whoever carries them there, and only Bo takes them out to use. No special container is needed. A wardrobe is a piece of furniture that suits clothes, and follows the same rule.

What the container can hold is unchanged. The [storage rules](../../features/storage-system.md#container-configuration) set on it still apply, to Bo's things only.

When a container is given to someone, the shared things in it are hauled to shared storage, and anything belonging to somebody else is hauled to that person's container or to shared storage.

## Hauling owned things

An owned thing is hauled as a shared one is, by the storage rules of the containers that could take it and by the same limits of distance and priority. A shared container takes anybody's things. An owned one takes only its owner's.

- The owner's own container is strongly preferred. It nearly always wins, over a shared one of any level. A Low one can lose to a Critical shared one close by: beside the thing, to one 16 m nearer; 50 m from it, to one 23 m nearer. What stays in shared storage then is fine.
- Things in shared storage are moved to the owner's container by the same preference.
- Only containers within 50 m of the thing count, or within 2 km when they are short of a minimum ([How far goods come](./hauling-priority.md#how-far-goods-come)).
- An owned thing in a shared container counts toward its minimum and maximum, like any other.
- Nothing goes back and forth. Shared storage never pulls a thing out of its owner's container while that container accepts it, short of a minimum or not. Between two shared containers the ordinary rules hold, minimums included. Between two of the same owner's, only a higher level pulls.
- A minimum doesn't keep a thing from its owner's own container.
- Nobody hauls a thing that's on somebody or in their pack, a pack laid beside the bed included, or one its owner is using or on the way to fetch.
- The owner knows where a hauler put it, though they didn't see it moved. That's for now: it may come to look like a fault.

## Where a thing goes when it's put away

Clothes the owner will want to swap back into stay on them ([Clothing](./clothing/dressing.md#swapping)). So do their tools: one leaves them only when they need its slot for something else and no longer need the tool. Anything else they take off or put down goes to the first of these that's close by and has room, and so does a tool that has to leave them:

1. a container they own that accepts it
2. a shared container that accepts it
3. their pack
4. for clothes, the floor beside their bed
5. the floor where they are

Their own container nearly always comes first, but a Low one of theirs far off can lose to a Critical shared one close by, as in [Hauling owned things](#hauling-owned-things).

It's still theirs in every case. Things left on the floor don't stay there for good: anyone hauling takes them to storage ([Hauling owned things](#hauling-owned-things)). With no container of their own, that's shared storage, and a thing no container takes stays where it is.

## Letting go

A thing becomes shared again when:

- the player takes it back, or sets the bed communal
- its owner dies, or leaves the colony without it
- it's a tool its owner has given up on, once they've taken another of its kind ([Tools](#tools)), whether they picked it themselves or the player gave it to them. One they could still get stays theirs, and so does an old one when the tool they were given was already on them, since they took nothing in its place. Either way they have two
- it's a garment its owner has replaced: they've taken another for the same slot that suits the same [conditions](./clothing/conditions.md), meaning it's in the outfits those conditions trigger and about as warm

A garment that's being worn is never let go, nor is one that's only off because of the conditions right now. Weather, sleep, combat, and logging are all conditions, so someone can own a shirt for the cold, one for the heat, a nightshirt, and one for logging.

Letting go of what's been replaced matters. In Dwarf Fortress people never do, and the rags pile up in every bedroom.

A garment that becomes shared is hauled to shared storage like anything else.

## What the player sees

- Selecting an owned thing shows its owner, and the owner can be changed there. A bed can be set communal in the same place.
- A colonist's Inventory tab shows what they own, not only what they carry.
- A container's panel and its dialog name its owner ([Storage container](../../ui/screens/storage-container.md)).
- When someone can't do a job because the only tool is owned by someone else, the reason says so: "the only Axe is Ana's".

## Effects on mood

[Mood](./mood.md) already has behaviors that wait on this: hiding someone's tool, and soiling someone's bed. Its conditions read the owner through `owner(target)` and `owner_present(target)`.

## Out of scope

Rooms, land, money, trade, lending, theft, and inheritance.

## Build notes

Built: owners, containers that hold only their owner's things, hauling owned things, and counting them toward minimums and maximums. A tool's owner waits for a hauler who has it or is on the way to it, and doesn't give it up for another; a garment's owner waits too, if they could get to it where it is or where it's going.

Only a spare counts as a tool no longer needed: a colonist short of a slot parts with one when they have another tool of the same type on them. One the player gave them stays, and so does the one in use. Not built: parting with the only one of its type because no work calls for it.

## Related documents

- [Clothing](./clothing/README.md): choosing and changing clothes
- [Storage System](../../features/storage-system.md): containers and their rules
- [Equipment](./equipment.md): hands, belt, and pack
- [Mood](./mood.md): behaviors that read ownership

## Addendum: decisions

Kevin, 2026-12-11: "sleeping spots need owners (we need to design a system of item ownership)".

Kevin, 2026-12-22: "I want clothes (and other tools) to have a concept of an owner. so when things are automatically unequipped, they're not moved to public storage or equipped by other colonists".

Kevin, 2026-12-22: "we'll need the concept of owned storage. for instance a personal storage box."

Kevin, 2026-12-22, on taking the colony's only axe from whoever carries it: "if bob falls asleep with the axe, you can't take it. later we should have a system for unequipping things."

Kevin, 2026-12-22, agreed: clothes are owned once worn, and tools are shared until the player gives one to someone; a garment taken off goes to its owner's own storage, or until they have some, their pack or beside their bed; and a dead owner's things become shared.

Kevin, 2026-12-23, replacing the part of that about tools: "Axes can't be passed around. That's too buggy. Will cause bad behavior. Like clothes, once tools are equipped they are owned by the colonist."

Kevin, 2026-12-23, on clothes that come off: they stay on the colonist to swap back into, and what they don't want to carry "should go into storage containers before being dropped on the ground. a personal storage container before general storage".

Kevin, 2026-12-26, on a tool its owner can't get back to: "lost axe - yes, there needs to be a heuristic here for when to find another axe. we don't want indefinite waits".

Kevin, 2026-12-26, on whether Bob, given an axe in sleeping Ann's pack, should take a free one instead of waiting for her to wake: "yes, if you manually assign a tool from one person to another as long as the distance check it met, it can be taken." For a tool the player gives, this replaces what they said on 2026-12-22 about a sleeper's axe. One the player hasn't given is still never taken.

Kevin, 2026-12-26, on what goes in which container: "owned things can go in shared containers, but un-owned things should not go in owned containers. its essentially a "owned only" filter".

Kevin, 2026-12-26, on a colonist given a container: "it should prioritize storing their own things there."

Kevin, 2026-12-26, on the owner's own container against a shared one: "it should generally always win. but the actual moving things to it needs to respect the distance and priority limits. at the edge boundary of a very high shared one and a low owned one that is far away, if some things stay in shared storage, thats totally ok."

Kevin, 2026-12-26, on who carries owned things: "haulers can move owned things around, they just can't use or equip them." This replaces "not moved to public storage" in what they said on 2026-12-22.

Kevin, 2026-12-26, on where an owner with no container and no bed keeps their spare axe, asked whether it goes in shared storage, stays theirs, and stays where it is if no shared container takes it: "yes, it goes in shared storage". And on when it leaves them: "he really shouldn't drop it, but if he needs the slot and no longer needs the axe, it has to go somewhere".

Kevin, 2026-12-26, on the owner knowing where a hauler put their axe: "thats fine for now, but might seem like a bug later". And on an axe of Ana's in a shared container, proposed as not counting: "no, it should count towards the minimum".

Kevin, 2026-12-22, on the rules still marked draft: "Continue as you see fit". The rest were settled on that word as written, all but two, answered the same day. Claiming a bed by sleeping in it: "Yes, but you can hard set a bed to be communal. Great for parties." Letting go of clothes that have been replaced: "Fine".
