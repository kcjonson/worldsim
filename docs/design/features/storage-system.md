# Storage System

**Status:** Design  
**Created:** 2024-12-04

## Overview

Items can be stored in containers. Each container has per-item priority settings that control what goes where and in what order.

## Container Configuration

Each container maintains a list of allowed items with individual settings:

**Example: Textile Bin**

| Item | Priority | Max Amount |
|------|----------|------------|
| Cloth | High | 45 |
| Wool | Medium | Unlimited |
| Leather | Low | 20 |

Produce in a container is measured by mass in kilograms, and an entry of Berries stands for however many berries make that mass. See [Plants and produce are stands](../game-philosophy.md#plants-and-produce-are-stands-not-individuals).

**Default Behavior:** When a container is placed, it allows everything it CAN hold but waste, at Medium priority, with unlimited amounts. Player then customizes. Every container can hold waste (Bio Piles), but starts with it unticked, so a pile stays where it lies until the player ticks it somewhere. Nothing else about hauling one is different. What else a container can hold is the item categories its definition lists (a Shelf holds tools, a Storage Box raw materials, food, and clothing); a definition that lists none holds every category. A crafted container still in its crate has the same rules as one set up.

**Rules:** An item has at most one rule in a container, and so does a category. A new rule for an item that already has one replaces it, priority, minimum, and maximum together; nothing adds up. A rule naming an item governs that item alone, and the category's rule governs the rest of the category, so giving Wood a rule changes nothing for Stick. A category's minimum and maximum are totals: they count everything under it together, in any mix, and hold beside whatever an item under it has of its own. Its priority is the priority of each item that has none of its own. An item can also be ruled out by name while its category is taken. The player sets all of this in the [container's dialog](../ui/screens/storage-container.md#configuration).

**Minimums:** A minimum is the level the colony refills a container to. It keeps nothing back from work: a craft or a construction site takes what it needs from a container down to its last item. Everything in the container counts toward it, whoever owns it: an axe of Ana's does. A container that falls short of a minimum is then filled up again with no order from the player, usually by someone other than the colonist who took the goods. A minimum is what the player must have there, and a level says where the rest goes, so filling a container that is short comes before stocking any that isn't, whatever their levels, and counts for a little more the more of its minimum is missing, whether the goods are hauled in loose, pulled from another container, or cut. How far off the goods are and how long others have waited count too, so work next door can come before a container a stick short whose goods are very far away ([Hauling priority](../game-systems/colonists/hauling-priority.md)). For what may be pulled a container short of its minimum ranks above all that aren't: it takes from one of any level, higher ones too. It never goes ahead of a craft, a placed item waiting to be installed, or an urgent need, and is weighed against building, tilling, and marked work by how much is missing and how far the trip is ([Against other work](../game-systems/colonists/hauling-priority.md#against-other-work)). Goods others are already bringing count as there, so a container about to reach its minimum draws nobody else, and a colonist already filling one goes on though it reaches its minimum on his way. A colonist stocking something else when a container he could fill falls short usually picks up no more: once filling it scores above adding to his load he delivers what he holds, to the short container itself when it takes that and scores best, then goes to fill it. With his arms too full to lift what is short he turns for it all the same, whether it lies loose, stands to be cut, or is in another container, but not for a thing somebody owns until his hands are free. He goes on with his trip when the goods are for a craft or a construction site, or when others are bringing what is short or, with goods of their own to deliver first, go for it next. Pulling is the one thing that leaves a container its minimum: another container takes only what stands above it, or two containers would empty each other for ever.

**How much a refill brings:** a full load, past the minimum and up to the maximum, so a bench drawing two at a time doesn't cost a trip for every two. Containers don't pass goods to and fro: a pull leaves the giver its minimum, one above its own takes nothing from its equals or from higher ones, and a higher one never takes back what lies within another's minimum. Goods taken out of a container of a higher level are the shortage alone, since that one would take the rest back. What a load holds past the shortage goes wherever it scores best from there, staying included ([Two requests](../game-systems/colonists/hauling-priority.md#two-requests)). Goods cut for a container's minimum and left lying remember it, and a hauler brings them there while it is short, past nearer containers of a higher level. Food a colonist cuts for a container all goes into it, past the minimum and up to its maximum and the room others' goods on their way leave, and none of that becomes the colonist's own, a drink on the way in or not.

A bench's own container set to Low and fed from a higher store is therefore refilled by the shortage alone, a trip for every draw. Give the bench's container the higher level, and each refill is a full load.

**Minimums and sources:** Colonists cut only for a minimum above 0, an item's or a category's, and only until the container holds it or has no room for more. For a category's they get whatever under it the container takes and is easiest to get, by the walk and the work together. A minimum above the rule's maximum counts as the maximum. Any other rule takes what turns up: loose items colonists know of, for a rule that names an item, stock in containers of lower priority; and, while an item or a category is short of its minimum, stock in containers of any priority. Where what a rule asks for can come from is one of these, except in a container somebody owns, which colonists don't stock with shared goods. The container's dialog shows only the ones where something is wrong, by [an icon that says what](../ui/screens/storage-container.md#configuration):

- Source known: there is some to haul in, or, short of the minimum, some to cut.
- None to haul yet: the rule has no minimum, or it is met, and there is none to haul in. Nothing is wrong, so there is no warning.
- "Needs an Axe": short of the minimum, and the only sources known have to be cut with a tool that none of the colonists who know them holds or could go and get.
- "The only Axe is Ana's": short of the minimum, and every one the colony knows of is somebody's and can't be brought: it is on its owner, in their own container, in this one already, or in a shared one that keeps it for its own minimum. Several of hers read "Every Axe is Ana's", and several people's "Every Axe is somebody's". It raises no toast.
- "No known source": short of the minimum, and nobody knows of any it can come from.
- "No room for more": short of the minimum, and the container is full, so nobody brings or cuts any. It comes before the ones above, in the warning colour, and raises no toast. A container that holds the rule's maximum, or is in its crate, takes no more either, with no warning.

"Needs an Axe" and "No known source" also raise a toast when the open dialog first shows them, and again each time the dialog is reopened or the rule comes back to that state. An item and its category short together raise one toast, the item's, since what fills the item fills the category too. A category that needs a tool raises one toast, though what is learned of meanwhile changes which tool is named.

## Priority Levels

Four priority levels for each item type:

| Level | Name | Behavior |
|-------|------|----------|
| 1 | Critical | Fill first, pull from lower |
| 2 | High | Fill before normal |
| 3 | Medium | Default |
| 4 | Low | Fill last |

What a container may not hold isn't a level: it is an item left unticked in the [container's dialog](../ui/screens/storage-container.md#configuration).

## Priority-Based Movement

Higher priority containers "pull" items from lower priority ones.

**Scenario:**
1. Crate A has 10 wood at Medium priority
2. Player sets Crate B to High priority for wood
3. System creates haul task: move wood from A to B
4. Result: All wood moves to Crate B

Goods leave Crate A only down to its own minimum for wood. Containers of equal priority leave each other alone, except that one short of its minimum pulls from any until it is filled ([Minimums](#container-configuration)).

**What a higher container can spare:**
1. Crate A has 12 wood at High priority, minimum 10
2. Crate B is at Medium priority, minimum 10, and has no wood
3. B takes 2 wood from A, all that A has over its minimum
4. A doesn't take them back, since they're within B's minimum

**With Max Amounts:**
1. Crate A has 10 wood at Medium
2. Crate B set to High priority, max 15 wood
3. Crate B already has 10 wood
4. Only 5 wood moves (hits max of 15)
5. Remaining 5 stays in Crate A

**Crafting and building take from storage:** a colonist provisioning a craft or a construction site fetches its materials from any container the colony knows, whatever the container's priority and whatever its minimum, down to nothing. The colonist picks between stored goods, loose ones, and a fresh cut as a person would, by how long the whole trip takes him: a bush beside him goes before a Stick across the map, and a full box a short walk off goes before four slow cuts. Goods already harvested win a close call ([What a source costs](../../technical/queries-and-chains.md#what-a-source-costs)).

## Ticked and unticked items

Containers only show items they CAN hold in their configuration UI.

**Textile Bin** shows: Cloth, Wool, Leather, Thread, etc.

**Food Storage** shows: Berries, Meat, Meals, etc.

Player cannot add "Wood" to a Textile Bin - it's not in the list.

An unticked item isn't stored here even if space exists.

## Hauling Task Generation

The storage system generates hauling tasks:

**New Item Created:**
- Item spawns on ground (harvested berries, crafted goods)
- System finds appropriate container (allows item, has space, best priority)
- Creates "haul to storage" task

**Priority Changed:**
- Player increases priority on a container
- System checks if items elsewhere should move
- Creates redistribution tasks

**Max Changed:**
- Player lowers max amount
- Container now over limit
- A colonist on his way to fetch some for it stops, unless he has them in hand already
- System finds alternate storage
- Creates "move excess" tasks

**Getting Rid of Something:**
A colonist who has to put down what it's holding (to free its hands, or because its pack is full) puts it in a container within arm's reach that allows the item and has room, without walking anywhere. If nothing nearby takes it, it goes onto a stack of the same item close by, and otherwise onto the ground as a new stack, set a little apart from other items so different things never lie on top of each other.

## No Forbidden State

Unlike some games, items are never "forbidden." All items on the ground are fair game for hauling, things that belong to somebody included ([Owned containers](#owned-containers)).

**Rationale:** Simplifies the system. If you don't want something hauled, don't have storage that accepts it.

## Owned Containers

A container can belong to one colonist: a personal storage box. Only its owner's things go in, by its own rules and maximums. A shared container takes shared things and anybody's owned ones. Any colonist may haul an owned thing, and it stays its owner's: a hauler can't use it or equip it. The owner's own container is strongly preferred for it, within the ordinary limits of distance and priority ([Hauling owned things](../game-systems/colonists/ownership.md#hauling-owned-things), and [what of it is built](../game-systems/colonists/ownership.md#build-notes)).

The colony brings no shared goods to an owned container and cuts nothing for it, and its minimums ask nobody for anything. Shared goods already in it when it's given away are hauled out to any shared container that takes them, by name or by category, whatever the levels of the two, and its minimum holds none back. With no shared container for them they stay. Goods somebody was bringing to it go to another container or are set down. Made shared again, it's stocked by its rules as before. See [Ownership](../game-systems/colonists/ownership.md).

## Storage Types

Different containers hold different item categories:

| Container | Holds | Notes |
|-----------|-------|-------|
| Stockpile Zone | Anything | Open-air, basic |
| Crate | General goods | Enclosed, protected |
| Food Storage | Edibles | May have preservation |
| Textile Bin | Cloth, leather | |
| Wardrobe | Clothing | A Storage Box takes clothing too |
| Material Rack | Wood, stone, metal | |

## MVP Scope

**Phase 1:** Stockpile zones only. Simple "allowed/not allowed" per item type. No priority levels.

**Phase 2 (implemented, PR #244):** Priority levels, max amounts, and higher-pulls-from-lower pull behavior. A storage container pulls an item from strictly-lower-priority storage (plus loose piles and harvestables), so items flow up the ladder, clamped by the source's own min and the destination's max. One short of its min ranks above every one that isn't, so it pulls from any level. Nothing cycles: such a pull ends a shortage and never starts one, since the source keeps its min. Storage priority orders stocking within the opportunistic work tier, never preempting a need or an active work order. Includes the colony-memory "known source" affordance + unknown-source toast (no magic discovery: a colonist only fetches from a source the colony has seen).

**Phase 3:** Multiple container types. Preservation effects.

## Addendum: decisions

Kevin, 2026-12-28, on Bio Piles: "Bio piles are an object just like any other and can go in the storage boxes, but should be unselected from the list by default."

Kevin, 2026-12-26, on what goes in which container: "owned things can go in shared containers, but un-owned things should not go in owned containers. its essentially a "owned only" filter".

On moving goods between containers: "it should pull from other containers at lower priority levels", and "if one container has 10 wood high priority calls (but no wood) and there was another container that happened to have 10 wood in it at medium or lower priority, there would be a haul [task] to move it between them. thats what the priority is for".

On what a higher container spares a lower one: "if there was a box with a high call for wood and it happened to have 12 wood in it, and another box with a medium call for wood in it and no wood, it would take two wood. since the box with 12 is 2 over its minimum."

On what minimums are for: "its a balancing mechanism. for instance if you have a crafting station for clothing, you want to ensure there is always 10 cloth right there so the crafters aren't taking long trips to the storage room. so as a crafter takes a cloth out, that box immediately calls for a hauler to [replenish it] from other supplies. its supply chain optimization".

On a colonist given a container: "it should prioritize storing their own things there."

On the owner's own container against a shared one: "it should generally always win. but the actual moving things to it needs to respect the distance and priority limits. at the edge boundary of a very high shared one and a low owned one that is far away, if some things stay in shared storage, thats totally ok."

On who carries owned things: "haulers can move owned things around, they just can't use or equip them."

On where an owner with no container and no bed keeps their spare axe, asked whether it goes in shared storage, stays theirs, and stays where it is if no shared container takes it: "yes, it goes in shared storage". And on when it leaves them: "he really shouldn't drop it, but if he needs the slot and no longer needs the axe, it has to go somewhere".

On an axe of Ana's in a shared container, proposed as not counting: "no, it should count towards the minimum".
