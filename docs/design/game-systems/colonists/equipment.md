# Colonist Equipment & Inventory

Created: 2026-06-15
Status: Design

## Overview

How a colonist carries things. What they wear, belts included, is [Clothing](./clothing/README.md). Carrying has
two mechanisms besides the hands, and they are *not* the same: a belt has quick-draw slots,
one tool in each, and a pack has slots that each hold a stack. How many slots there are depends
on which belt and which pack they're wearing. An item's **hand class** (size) decides where
it is allowed to go.

What the engine has of this today is under [Relationship to current code](#relationship-to-current-code).

## Hand class (item size)

Every carryable item has a **hand class**, equal to the engine's `handsRequired`:

| Class | Value | Meaning |
|-------|-------|---------|
| Pocket | 0 | Tiny. Fits a pocket or the pack; never needs a hand. |
| One-hand | 1 | Held in one hand, slotted on a belt, or stowed in the pack. |
| Two-hand | 2 | Needs both hands. Cannot be stowed anywhere — it is "bulky." |

There is no separate "bulky" class: **two-hand already means bulky** (occupies
both hands, can't be stowed). The only thing beyond two-hand is *not carryable on
a person at all* — furniture, a boulder you can only drag/haul — which is a yes/no
property (the Carryable capability), not another size step.

## Worn clothing and gear

[Clothing](./clothing/README.md) has the slots and how colonists dress. Two things they wear give them room to carry:

| Worn | Gives |
|------|-------|
| Backpack, on the back | Pack slots, as many as that type of pack has. The back is a place of its own, not a clothing slot, and holds one thing. |
| A belt, in the [Belt slot](./clothing/slots.md) | Tool slots, as many as that type of belt has. A plain belt may have none. |

The two hands hold items (see below). Whose a tool or a pack is, and where it goes when it's put away, is
[Ownership](./ownership.md).

## Carry locations and their rules

### Hands (2)

- Two one-hand items (one per hand), **or** one two-hand item occupying **both** hands.
- A two-hand item leaves no free hand and cannot be stowed.

### Belt: one tool to a slot

The belt they're wearing sets the number of quick-draw slots, and it varies from belt to
belt. Kevin, 2026-12-23: "the number of slots on the belt can vary like the number of slots on
the backpack." No belt, no slots. Each slot holds **exactly one one-hand item** (a tool
or sidearm).

- Accepts **one-hand items only.** Not pocket items (those go in the pack), not
  two-hand items, and not goods like a stone or a stick, which would be counted nowhere there.
- Slots are for fast access and for parking a tool to free a hand (see [Swapping](#swapping-to-free-hands)).
- No stacking — one item per slot.

### Pack: one stack to a slot

The pack on their back sets the number of slots, and it varies from pack to pack. No pack, no
slots. What's in it also counts toward the weight they can carry
([Weight](#weight--encumbrance)).

- Holds pocket and one-hand items. **Never two-hand** items.
- Each slot holds one **stack**, up to that item's stack size
  ([Physical stack inventory](../../../technical/physical-stack-inventory.md)); a stack's weight is `qty × unit weight`.

Changing to a belt or pack with fewer slots never loses anything: what no longer fits goes where there's
room on them, or is put away like anything else that comes off.

### Placement matrix

| Item class | Hands | Belt slot | Pack |
|------------|:-----:|:---------:|:----:|
| Pocket (0) | ✓ | ✗ | ✓ |
| One-hand (1) | ✓ | ✓ (tools and garments) | ✓ |
| Two-hand (2) | ✓ (both) | ✗ | ✗ |

"A huge rock can't go on a belt" falls out of this directly: a rock is two-hand,
and neither the belt nor the pack accepts two-hand items, so it lives in both hands
until set down or hauled.

## Weight & encumbrance

Produce is carried by mass. A pack entry of Berries is a mass in kilograms, standing for however many berries make it; see [Plants and produce are stands](../../game-philosophy.md#plants-and-produce-are-stands-not-individuals).

Inventory is weight-first. Carrying capacity is strength-derived; the pack has its
own kilogram cap on top of that. Belt tools and held items still count toward total
carried weight even though the belt is slotted rather than weighed. Clothes and armour
being worn aren't carried weight; the same garment in the pack or in hand is. Over-encumbrance
slows movement (degree TBD — future tuning).

## Swapping to free hands

Hands are scarce. When a colonist needs to pick up a two-hand item but is already
holding a one-hand item, they first **stow the held item, then pick up.** Stow
preference order:

1. A free **belt slot** (if the held item is a one-hand tool or garment and a slot is open).
2. The **pack** (by weight, if it fits).
3. Otherwise the action is blocked, or the held item is dropped on the ground
   (player setting / context dependent).

Example: a colonist holding an axe is told to haul a two-hand slab. They holster the
axe on the belt, freeing both hands, then lift the slab. When they set the slab down,
the axe can be drawn back from the belt.

## Getting a tool for work

A colonist with no tool for a cut goes and gets one on the way to it: one he has seen lying loose, or one in a storage
container, whichever is nearest.

- The one he took is [his](./ownership.md#tools) from then on: nobody else takes it or counts on it, awake or asleep, and
  with one axe there is one feller. For a second to fell there has to be a second axe. One he sets down is still his,
  though somebody may haul it to storage, and he goes for it there when his work needs it.
- One on the ground or in storage is shared until somebody equips it, unless it has an owner already. Whoever's work needs
  one takes a shared one, and never somebody else's.
- One he only carries as goods, to a Shelf say, isn't his. It goes where it was going, or is put down on the way if
  something else comes up; if that is work that takes one, he keeps it and it's his.
- A crafted tool is shared too: it comes out beside the station, and a crafter who wants one for himself fetches it
  as anybody would.
- A colonist who has one never fetches a second.

## UI representation

Designed in the React prototype (`docs/ui-prototype`), in-game HUD:

- **Colonist details:** clothes and the belt are on the Equipped tab ([Clothing screens](./clothing/screens.md)). What's in their hands, the tools on the belt, the backpack, and everything else is on the Inventory tab, below.
- **Quick panel (selected colonist):** the armed item with its class ("Breaker Bar ·
  2H · both hands"), a row of belt tools, a carry-weight meter, and the pack contents
  as compact chips.

### Inventory tab

A tab of its own in the colonist's details, beside Equipped. Kevin, 2026-12-23: "we need an inventory tab for sure". And on the split: "maybe belt is on the gear list (since its front only) and backpack is on the inventory page?" Built 2026-12-23.

- **Hands:** left and right, or one box for something that takes both.
- **Belt:** the belt they're wearing, how many of its slots are used, and a row for each tool on it.
- **Backpack:** what's on their back, how many of its slots are used, and a row for each stack with its amount and weight. Clothes they carry to swap into are rows here too. With nothing on their back there's no pack to list.
- **Carrying:** the weight they carry against what they can.

What they [own](./ownership.md) but don't have on them is a section of its own, to the right of a vertical divider. Kevin, 2026-12-23: "owned should be its own section (vertical divider) and could get REALLY long." So it has a count, scrolls by itself, and never makes the dialog taller. Things are grouped by where they are, each place with its own count and closed or opened by a click: a storage container by its name, or the ground. Things in one place that read the same, by kind, material, and colour, share a row with a count, "Shirt, Material One x12". Kevin, 2026-12-23, asked about identical owned things: "One row". The counts beside a place and beside the title are of things, not rows. A belt or pack with many slots scrolls the left side the same way, with the weight always in view.

What they're wearing isn't listed here; that's Equipped. The player only looks here, there's nothing to set.

As built, until belts and packs set their own slots:

- There's no belt garment, so its box is headed "Belt". Everybody has pack room, so with nothing on their back the stacks are under a plain "Pack".
- A thing another colonist has is under "With" and their name. A bed or a storage container they own is itself on the list, under "On the ground".
- Their own storage containers come first, then the others, then what people have, then the ground.
- Their own things don't name an owner; somebody else's do.
- The weight counts everything in their hands, on the belt, and in the pack, tools too. Tools don't count toward what they'll haul, so it can read over the limit. The quick panel shows the same weight.

## Relationship to current code

Implemented today (`libs/sim`, `libs/assets`):
- `handsRequired` on item assets (1 or 2; the pocket = 0 tier is documented in
  [Entity Capabilities](../world/entity-capabilities.md) but not yet used).
- `Inventory` with left hand, right hand, a belt of two slots, and a backpack of ten slots; two-hand items can't
  be stowed. Every colonist has the same pack room, whether a Backpack is worn or not.
- Storage acceptance by `ItemCategory`, see [Storage System](../../features/storage-system.md).

New systems this spec introduces (not yet built):
- The number of belt slots coming from the belt worn, and of pack slots from the pack worn.
- Slowing down when over-loaded, and the worn pack's own kilogram cap. (The cargo a colonist can carry is already
  capped in kilograms; tools don't count toward it.)
- The pocket (0) hand class actually gating placement.
- Hand-freeing swap logic when picking up two-hand items.

## Related Documentation

- [Clothing](./clothing/README.md) — what colonists wear
- [Ownership](./ownership.md) — whose gear it is
- [Entity Capabilities](../world/entity-capabilities.md) — `handsRequired` / carryable
- [Storage System](../../features/storage-system.md) — container storage, hauling
- [Crafting](../world/crafting.md) — where gear comes from

## Historical Addendum

The worn slots as first designed (2026-06), one item per slot, replaced by [Clothing](./clothing/README.md) on 2026-12-22:

| Slot | Holds |
|------|-------|
| Head | Helmets, hats |
| Face | Masks, goggles, respirators |
| Body — Under | Base layer (shirt, thermal weave) |
| Body — Over | Outer layer (jacket, armor, duster) |
| Legs | Trousers, leg armor |
| Feet | Boots, shoes |
| Back | A **container** (backpack) — grants pack capacity |
| Belt | A **container** (tool belt) — grants belt slots |
| Hands ×2 | Held items (see below) |
