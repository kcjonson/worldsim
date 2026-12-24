# Outfits

Part of [Clothing](./README.md). What sets an outfit off is in [Conditions](./conditions.md).

An **outfit** is a named set of clothing, and that's all it is. The player makes it and names it: "Logging", "Winter", "Sunday best". It belongs to nobody, it has no conditions of its own, and nothing in it is ranked above anything else.

It's made slot by slot, always by type, from the [tree of types](./slots.md#the-tree-of-types), the same way a colonist's own slot is. A slot with no box ticked is one the outfit says nothing about, so Logging can be a pair of work gloves and no more. Ticking Nothing is different: with only that ticked in Footwear, Sleep means bare feet.

A new colony has no outfits.

## Decisions

Kevin, 2026-12-23, replacing the ordered sets, the Everyday outfit, "only" sets, and following an outfit: "the player may specify outfits. these are not unique to a colonist, they're just sets of clothing. that is all. the player can name these sets." And: "outfits don't have any sort of ranking within them".

Older, all replaced by the one above:

Kevin, 2026-12-22, on outfits: "it will default to one outfit for all climate conditions, but the user can open an advanced pane and specify what types of clothing should be worn for various things. certainly tempature, but perhaps even for activities. imagine that you had a set of clothes for logging to change into, or even for combat."

Kevin, 2026-12-22, on sets: "a set should only fill the places it names. so if you had a set with a hat, when that set activates it would not remove everything else. actually we can make this a property of the set 'only' or 'exclusive' sets would remove everything else". The list is ordered, and the order is the priority.

Kevin, 2026-12-22, on entries: they need to run from "a coat" to "only this exact coat". "this will be a UI challenge mostly, but the code will need to support it".
