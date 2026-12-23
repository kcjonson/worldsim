# Colonist Equipment & Inventory

Created: 2026-06-15
Status: Design

## Overview

How a colonist carries things. What they wear, belts included, is [Clothing](./clothing/README.md). Carrying has
two mechanisms besides the hands, and the key design decision is that they are *not* the
same: the belt holds a fixed number of quick-draw tool slots, and the pack is weight-based
bulk storage. An item's **hand class** (size) decides where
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
| Backpack, on the back | Pack capacity. The back is a place of its own, not a clothing slot, and holds one thing. |
| A belt, in the [Belt slot](./clothing/slots.md) | Tool slots, as many as that type of belt has. A plain belt may have none. |

The two hands hold items (see below). Whose a tool or a pack is, and where it goes when it's put away, is
[Ownership](./ownership.md).

## Carry locations and their rules

### Hands (2)

- Two one-hand items (one per hand), **or** one two-hand item occupying **both** hands.
- A two-hand item leaves no free hand and cannot be stowed.

### Belt — discrete slots (the exception)

The belt is **slot-based, not weight-based.** The equipped belt grants a fixed
number of quick-draw slots; each slot holds **exactly one one-hand item** (a tool
or sidearm).

- Accepts **one-hand items only.** Not pocket items (those go in the pack), not
  two-hand items.
- Slots are for fast access and for parking a tool to free a hand (see [Swapping](#swapping-to-free-hands)).
- No stacking — one item per slot.

### Pack — weight-based bulk (the default)

The pack (equipped in the Back slot) is **weight-based**, capped in kilograms, not
slot count.

- Holds pocket and one-hand items. **Never two-hand** items.
- Same-type items **stack** into one entry; a stack's weight is `qty × unit weight`.
- Capacity is kilograms; the number of distinct items is irrelevant.

### Placement matrix

| Item class | Hands | Belt slot | Pack |
|------------|:-----:|:---------:|:----:|
| Pocket (0) | ✓ | ✗ | ✓ |
| One-hand (1) | ✓ | ✓ | ✓ |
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

1. A free **belt slot** (if the held item is one-hand and a slot is open).
2. The **pack** (by weight, if it fits).
3. Otherwise the action is blocked, or the held item is dropped on the ground
   (player setting / context dependent).

Example: a colonist holding an axe is told to haul a two-hand slab. They holster the
axe on the belt, freeing both hands, then lift the slab. When they set the slab down,
the axe can be drawn back from the belt.

## UI representation

Designed in the React prototype (`docs/ui-prototype`), in-game HUD:

- **Colonist details:** clothes and the belt are on the Equipped tab ([Clothing screens](./clothing/screens.md)). What's in their hands, the tools on the belt, the backpack, and everything else is on the Inventory tab, below.
- **Quick panel (selected colonist):** the armed item with its class ("Breaker Bar ·
  2H · both hands"), a row of belt tools, a carry-weight meter, and the pack contents
  as compact chips.

### Inventory tab

A tab of its own in the colonist's details, beside Equipped. Kevin, 2026-12-23: "we need an inventory tab for sure". And on the split: "maybe belt is on the gear list (since its front only) and backpack is on the inventory page?" Not built: today what they carry is on the Gear tab, which becomes Equipped, and it moves here.

- **Hands:** left and right, or one box for something that takes both.
- **On the belt:** one box for each tool slot the belt they're wearing has.
- **Backpack:** what's on their back, how many of its slots are used, and a row for each stack with its amount and weight. Clothes they carry to swap into are rows here too. With nothing on their back there's no pack to list.
- **Owned, kept elsewhere:** what they [own](./ownership.md) but don't have on them, each with where it is: the storage container it's in, or the ground.
- **Carrying:** the weight they carry against what they can.

What they're wearing isn't listed here; that's Equipped. The player only looks here, there's nothing to set.

## Relationship to current code

Implemented today (`libs/sim`, `libs/assets`):
- `handsRequired` on item assets (1 or 2; the pocket = 0 tier is documented in
  [Entity Capabilities](../world/entity-capabilities.md) but not yet used).
- `Inventory` with left hand, right hand, a belt of two slots, and a backpack of ten slots; two-hand items can't
  be stowed. Every colonist has the same pack room, whether a Backpack is worn or not.
- Storage acceptance by `ItemCategory`, see [Storage System](../../features/storage-system.md).

New systems this spec introduces (not yet built):
- Belt slots granted by the tool belt worn, and pack capacity by the pack worn.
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
