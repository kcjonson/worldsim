# Storage container

What the player sees of a storage container: a compact summary in the [info panel](./in-game.md#info-panel-bottom-left) when it is selected, and the Configure dialog, where its rules are set. How storage behaves is in [Storage system](../../features/storage-system.md), and whose things are whose in [Ownership](../../game-systems/colonists/ownership.md).

## Panel

A summary of the [Configure dialog](#configure): everything here is there too. It has the info panel's place and width. From top to bottom:

1. The container's name, with its owner's when it has one: "Storage Box (Bo's)". Close button.
2. Owner, a menu.
3. A bar of how full it is, with the slots in use over it at the right: "13 / 50 slots". The bar is in the data colour, and the warning colour once every slot is in use. "Full" or "Empty" stands at the left when it is either.
4. **Current**: what is in it.
5. **Calling for**: what it is short of.
6. Configure and Move.

A container still in its crate says so in place of the bar and both lists, and has Place in place of Configure and Move.

### Current

A flat list in two columns, with no categories: each item's name and, right after it, how many are in the container, somebody's own included. The largest count comes first, and equal counts go by name. The list is left out when the container is empty. It is at most 240px tall and scrolls past that.

Counted goods are one entry however many stacks they fill: 30 Wood in three stacks reads "Wood 30". Things that are each their own, such as garments and tools, are counted by kind too: "Long Coat 2".

### Calling for

One line for each item short of its minimum: its name, how many count toward the minimum over the minimum ("Stick 14 / 20"), and what is on its way ("4 on the way"). Nothing else: a line never says why an item isn't coming. The heading is left out when nothing is short. An item with no minimum isn't called for, since the container takes it as it turns up.

An item somebody owns doesn't count toward a minimum, so "Calling for" can read 0 / 1 for an Axe while Current has Ana's.

### One garment or tool

Clicking a kind of garment or tool under Current opens that thing's own panel, the same one it has on the ground: its owner, and for a garment who is to wear it. With several of the kind, the panel lists them first, one row each, named by material and owner ("Long Coat, Material Two (Bob's)"), and clicking a row opens that one.

An arrow above the title goes back a step, to the list or to the container. Counted goods can't be clicked.

If the thing leaves the container while its panel is open, the panel stays on it wherever it goes, and the arrow is gone. A list that comes down to one thing stays a list until the player leaves it, and one that comes down to none goes back to the container.

## Configure

A [dialog](../design-system/components.md) titled with the container's name. Under the title are the panel's owner menu, its bar with the slots in use, and Move, which closes the dialog. The rest is one table: a row for each category the container can hold, and under it one for each item in the category. Every change is made in its row and takes effect at once. There is no form to fill in and nothing to add or apply.

| Column | What it holds |
|---|---|
| Takes | a tick and the name |
| Current | how many are in it, as in the panel; empty for a category; in the warning colour for an item short of its minimum, which is what the panel lists under Calling for |
| Priority | Critical, High, Medium, or Low |
| Minimum | a number |
| Maximum | a number, or "No limit" |
| On the way | how many are being brought; empty when none are |
| (no heading) | the problem icon |

**Ticks.** A ticked item is taken and an unticked one isn't. A category's tick sets every item under it, and shows a dash when only some are ticked. A tick in the Takes heading does the same for the whole table, so taking everything or nothing is one click. An unticked row is dim and has no priority, minimum, or maximum.

**Closing a category.** An arrow beside a category's name closes and opens its rows. Every category is open when the dialog opens.

**Single things.** A kind of garment or tool that is in the container has an arrow too, which unfolds a row for each one, named by material and owner. Clicking one closes the dialog and opens [its own panel](#one-garment-or-tool). They're folded when the dialog opens.

**Following the category.** Every ticked row has the same controls, at full strength, and any of them can be changed at any time. An item starts with its category's priority, minimum, and maximum, and changing the category's changes every item under it that still has the same three. Changing an item's own affects no other item: setting Wood to High leaves Stick and Small Stone as they were, and Wood then keeps its own when the category's change. An item whose three values are all the same as its category's follows the category again.

**The problem icon.** A warning icon in the critical colour ends the row of an item that is short of a minimum of its own while something keeps the colony from getting more. Resting the pointer on it says what:

- "Needs an Axe"
- "The only Axe is Ana's", "Every Axe is Ana's", or "Every Axe is somebody's"
- "No known source"

A row with nothing wrong has no icon and no text, which covers a source being known, nothing to haul yet, and the container having no room. When each of these holds is in [Storage system](../../features/storage-system.md#container-configuration).

**Size.** The dialog is as wide and as tall as its table with every category open, and keeps that size while it's open. Past the height of the screen the rows scroll under the headings.

## A container somebody owns

The same panel and dialog, with the owner's name in both titles. Nobody stocks it for them, so the panel has no Calling for, and the table no Minimum, On the way, or problem icon. Its other rules apply to the owner's things.

## Addendum: decisions

Kevin, 2026-12-26, on the panel, in place of a list by category: "the panel should show a summary, in a compact way, not a tree view. it should have a bar for how full it is, and a list and count for whats in it and what its actively calling for."

On a reason beside each item called for: "I don't think the \"no axe to cut it\" needs to be there."

On the same reason in the dialog: "how about even in the large pane its an icon, then when you hover over the icon it shows what the problem is."

On the heading "In here": "in here could be \"current\"".

On rows that followed their category being drawn dim: "why is \"small stone\" disabled?" So only an unticked row is dim.

On a dialog that left out some of what the panel had: "everything in the small pane needs to show in the full pane. its a summary".
