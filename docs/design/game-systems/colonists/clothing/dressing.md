# How colonists dress themselves

Part of [Clothing](./README.md).

Every [slot](./slots.md) on a colonist starts on **Auto**: colonists wear what they like, out of what there is. The player never has to touch any of it.

Nothing here is an absolute. Everything below adds weight to a choice, and the colonist takes the best of what's around:

- **Theirs** weighs heavily. A garment that belongs to someone else is never picked.
- **Near** weighs heavily too. There's a limit on how far anyone goes for clothes, 100 m to start with.
- **Whether it's enough** for what set them off, and not much more ([below](#enough-and-not-much-more)).
- **What the player asked for**: the types ticked for a slot, and the outfits that [conditions](./conditions.md) trigger.
- Later, wear, quality, and the colonist's own taste as a small pull ([Preferences](../preferences.md)).

Putting something on makes it [theirs](../ownership.md).

## Told to wear one thing

The player can also select one garment, lying on the ground or in a container, and tell a colonist to wear it. This is the direct way, with no types and no outfit:

- They go and put it on when they're next free, however far it is, and it becomes [theirs](../ownership.md), even if it was somebody else's.
- Its slots are then set by hand to that one garment, and come before an assigned outfit and before conditions. The colonist's Equipped tab shows it there, and setting the slot back to Auto ends it.
- If the garment is gone, or is given to somebody else, its slots go back to Auto.

## Too cold, too hot

Temperature is a [need](../needs.md#temperature), and clothes are one way to meet it. Each colonist has their own comfort band, and a garment shifts it: a coat insulates, and light clothes don't, or cool.

- **Too cold:** they look for something warmer, among their own things first. If they own nothing that helps, they go for things nobody owns.
- **Too hot:** they take off outerwear and midlayers, unless the player's settings ask for them: what an assigned outfit, a condition's outfit, a slot set by hand, or a garment they were told to wear calls for stays on, however hot they get. With only the heavy coat ticked for Outerwear, the heavy coat stays on; with a light jacket ticked as well, they can change into that, and with [Nothing](./slots.md#the-tree-of-types) ticked as well, they take it off. The shirt and trousers never just come off, nor do shoes and underwear, but they can be swapped for lighter ones, a flannel shirt and long trousers for a t-shirt and shorts.

## A change of mind lasts

Leaving the comfort band sets off a moment, "I'm cold" or "I'm hot", with a timer on it. Until the timer runs out the colonist looks for clothes that help, and the opposite moment can't start. Someone who steps out of a heated house into the cold gets "I'm cold"; if they then walk somewhere really hot, "I'm hot" waits for the timer. So nobody bobs in and out of a coat at a doorway.

## Enough, and not much more

When a moment like "I'm cold" starts, it carries the amount: they were in -17 °C. That number is never shown. The colonist looks for clothes that cover it with some margin, and leans away from ones that go far past it. If a heavy jacket is enough, they reach for it and leave the polar parka.

- What counts is everything they'd have on together, so a sweater under the coat they own can be enough.
- If nothing around is enough, they take whatever gets closest.
- It's weight, like the rest. Somebody who owns a parka and would have to fetch a jacket can wear the parka.
- It works the same with an outfit's types or a slot's ticked types: they pick the one that's enough from among those.
- If it gets colder than they dressed for, they're cold again, and that carries the new amount.

Each garment has a number for what it holds off: warmth first, then radiation and others as those arrive. A condition with no amount, like sleep or logging, skips all this.

## Swapping

What comes off stays on them, in the pack, on the belt, or wherever else they have room, so they can swap back. What they can carry and the slots they have still hold ([Equipment](../equipment.md)).

They lean against carrying two things for the same slot. A coat or a pair of gloves goes on and off and comes along; a light shirt and a heavy shirt don't both.

What they don't want to carry goes into storage, and on the ground only if there's none: their own container first, then a shared one. It's still theirs in either ([Ownership](../ownership.md#where-a-thing-goes-when-its-put-away)).

Changing happens between jobs, never in the middle of one, and it has to be worth the trip: nobody swaps between two equal shirts, except once after work, out of a shirt that only went on for it. Each garment takes a moment to put on or take off, more for armour. If an urgent need cuts in, the colonist goes as they are and finishes dressing after.

**Bed.** Packs and armour come off to sleep and go back on in the morning. They wait beside the bed, a pack with its contents still in it. Its owner can take things from it there: hungry in the night, they walk to it, eat, and go back to bed. Nobody else takes from it. Up for the day, they dress before they start work.

## Build notes

Colonists choose and change by this, except for too cold and too hot, which need an air temperature. How it works is in [Outfits](../../../../technical/outfits.md#when-they-choose).

- A stretch of work is 4 hours of it within 50 m of the job they are about to begin, at an untrained pace. Felling a tree takes 3, so one tree is no reason to change and two are. They change back once there is no more of it, or after an hour with nothing to do.
- They change for bed only if a condition asks for something else there than by day, and not when they're about to drop.
- Somebody without something they were asked to wear, or barefoot, goes for it once they see one, are given one, or somebody lets one go. They don't know of one only because the colony has it.
- The player says it with "Worn by" on a selected garment, which so far has to be lying on the ground. Nobody there ends it, as Auto does.
- A garment they were told to wear that another colonist has on comes off that one first, and is left on the ground for them.
- The Equipped tab sets one colonist's slots and assigned outfit, the Conditions screen the conditions, and the Outfits screen what is in an outfit, though [nothing opens it yet](./screens.md#open).

## Open

- How long "I'm cold" and "I'm hot" last. Tuning.
- How far is too far to go for clothes, and how long a stretch is long enough. Tuning: 100 m and 4 hours to start with.

## Decisions

Kevin, 2026-12-23, on whether clothes the player asked for come off in the heat: "if the player has put in custom settings that are requiring a certain outfit, it stays on since thats what the outfit requires". And: "for a slot, if that heavy coat is the only option (everything else unchecked) it stays on."

Kevin, 2026-12-23, on the ways to put clothes on one person, besides assigning an outfit and setting a slot: "you forgot the 3rd option, you select the coat, then force someone to wear it".

Kevin, 2026-12-23: "all slots are set to auto, colonists can wear whatever they want". Too cold or too hot "is based on a need calculation for temperature". "they will prefer to wear things they own (weight towards ownership)." And "this desire to change lasts. we don't want bobbling."

Kevin, 2026-12-22, on the default: "I don't want colonists stripping down as the default scenario, even in hot weather. if we have the concept of layers, base clothes (pants and shirt) and over layers then the default could be that over layers are removable".

Kevin, 2026-12-22, on changing: agreed that a colonist changes only for a real stretch of work with the clothes close by, with "a strong weighted bias towards nearby (and a strong bias towards things they own)".

Kevin, 2026-12-22, already settled before this doc: packs and armour come off to sleep, starting clothes are chosen in the settler pane, and the Back slot shows the worn pack.
