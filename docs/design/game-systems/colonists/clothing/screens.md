# Clothing screens

Part of [Clothing](./README.md). What the player can do on each. All are built.

## Colonist details, Equipped tab

- See the colonist with their [slots](./slots.md), each on Auto or on the types ticked for it.
- Assign them an outfit, or leave that on Auto. The slots it fills show its name.
- See the one garment they were told to wear, in the slots it fills.
- Take a slot off Auto, which shows the [tree of types](./slots.md#the-tree-of-types) for that slot, and tick what they may wear there. The colonist picks among the ticked ones.
- Set the slot back to Auto.
- Open this colonist's own conditions.
- Copy this colonist's slots and conditions to others.

The colonist stands in the middle with the slots on either side, and a sidebar shows the selected slot: what they're wearing there, the reason if something asked for isn't worn, and the choice between Auto and only the ticked types, with the tree under it. One slot is always selected, so the sidebar is never empty. With an outfit assigned, a slot it fills offers the outfit in place of Auto.

What's in their hands, the tools hanging on the belt, and the backpack aren't here. They're on the [Inventory tab](../equipment.md#inventory-tab).

The tree is types, with Nothing above them: it doesn't say which exist in the colony, how many, or where. The pane doesn't explain what Auto chooses. It does say why when an outfit asks for something in a slot and they aren't wearing it, in a few words: "no gloves in the colony".

## Outfits

It opens from the main menu bar, next to Conditions.

- See the list of [outfits](./outfits.md), each one an item in it.
- Make, name, copy, and delete them.
- Open one and tick types, slot by slot, from the same tree. A slot with no box ticked is one the outfit has no say in; Nothing is a box of its own.

Laid out like the Equipped tab, so the player learns it once: a dummy in the middle with the slots on either side, the selected slot's tree in the sidebar, and the list of outfits on the left. The dummy wears one example of what's ticked in each slot. It's nobody in the colony, and an example isn't a garment that exists. A slot shows its ticked types, or a dash when the outfit has no say in it.

No two outfits have the same name.

No people, conditions, or ranking here.

## Conditions

A different screen from Outfits. It opens from the main menu bar, beside the work priorities.

- See the [conditions](./conditions.md) the player has set up, not every one there is. Each says plainly what sets it off and which outfits it triggers.
- Add one from the full list, grouped and searchable, since that list can be huge.
- Set its details where it has any: between two hours, which work.
- Choose the outfits it triggers, one or several, or make a new one right there.
- Put them in order. The higher one counts for more when two want the same slot.
- Remove one.

A list of who it is for is in its corner, on Everyone as it opens. Pressing what a condition says sets its details. One asked for between two hours starts at 22:00 to 06:00. An outfit made here has only a name; what's in it is ticked on the Outfits screen.

## Conditions for one colonist

The Conditions screen for one person, picked in the list in its corner, or opened from their details.

- See the colony's conditions, with this colonist's differences marked.
- Change which outfits a condition triggers for them.
- Add a condition only they have.
- Put any of it back to what the colony uses.
- Copy this colonist's slots and conditions to others.

The colony's conditions keep the colony's order here; only the ones this colonist alone has can be moved.

## Which scenario needs which screen

From [Scenarios](./scenarios.md):

| Scenario | Colonist details | Outfits | Conditions | One colonist's conditions | Elsewhere |
|---|---|---|---|---|---|
| 1 ignores clothing, 2 gets cold | | | | | |
| 3 nothing warm to change into | | | | | a notice that someone is cold with nothing to wear, and the work order for coats |
| 4 checks on someone | yes | | | | |
| 5 settles whose it is | | | | | the selected garment |
| 6 limits a slot, 7 rules one out, 8 undoes it | yes | | | | |
| 23 hands someone one thing | | | | | the selected garment |
| 9 one person in an outfit | yes | yes | | | |
| 10 warmth first, 11 logging, 12 nightclothes, 14 two at once, 17 a uniform | | yes | yes | | |
| 13 offers a choice | | yes | yes | | |
| 15 changes an outfit | | yes | | | |
| 16 a new danger | | yes | yes | | the work order for suits |
| 18 finds out why not | yes | | | | |
| 19 one differs, 20 one opts out, 22 clears it | yes, to get there | | | yes | |
| 21 a group differs | yes | | | yes, for the first one | |

Nearly all the scenarios for the whole colony need Outfits and Conditions together: make the outfit, then say what triggers it. So a condition can make a new outfit on the spot, without leaving the screen.

## Elsewhere

Selecting a garment, on the ground or in a container, shows its owner, and the owner can be changed there ([Ownership](../ownership.md)). The player can also tell a colonist to [wear it](./dressing.md#told-to-wear-one-thing) from there.

## Open

- How the player selects one garment inside a storage container. Nothing does that yet, so its owner is set, and somebody told to wear it, only while it lies on the ground.

## Decisions

Kevin, 2026-12-26, on where Outfits opens from: "main nav for now, we'll need to adjust it later".

Kevin, 2026-12-23, went through wireframes of all of these. On a slot's choices in a sidebar: "which is better than the context menu". On the Outfits screen: "could have a dummy in the middle, and have the same layout as the colonist details". On both Conditions screens: "They're right".

Kevin, 2026-12-23: "the set management and the condition management are two unique interfaces. time, weather, etc and the triggers for the set must be clear". On the outfits screen: "its a list of presets. there are no people involved and each outfit is an item." On the colonist: "the clothing is on the colonist details pane."

Kevin, 2026-12-23, on taking a slot off Auto: "this has nothing to do with what available. its just a list of types".

Older, replaced by the ones above but for the slots starting on Auto:

Kevin, 2026-12-23, on the simple view: "simple mode means that you pick a thing that is on a ground or chest and assign it to a person and they wear it, or they pick their own (opaquely)". And: "simple mode is just an opaque view of advanced where you don't see whats going on", "they're not different functionality." And, with a picture of the figure and its slots: "the base/default mode still looks like this, slots showing. they're all just 'auto' by default, or hard assigned". On Advanced, which showed the sets as columns of a grid: "I have no idea what those columns are in advanced mode".
