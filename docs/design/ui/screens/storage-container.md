# Storage container

What the player sees of a storage container: a compact summary in the [info panel](./in-game.md#info-panel-bottom-left) when it is selected, and a dialog with everything about it, on two tabs: Configuration, where its rules are set, and Contents, the full list of what is in it. How storage behaves is in [Storage system](../../features/storage-system.md), and whose things are whose in [Ownership](../../game-systems/colonists/ownership.md).

## Panel

A summary of the [dialog](#dialog): everything it shows is there too, and only Move is the panel's alone. It has the info panel's place and width. From top to bottom:

1. The container's name, with its owner's when it has one: "Storage Box (Bo's)". Close button.
2. Owner, a menu.
3. A bar of how full it is, with the slots in use over it at the right: "13 / 50 slots". The bar is in the data colour, and the warning colour once every slot is in use. "Full" or "Empty" stands at the left when it is either.
4. **Current**: what is in it.
5. **Calling for**: what it is short of.
6. Configure, which opens the dialog on Configuration, and Move.

A container still in its crate says so in place of the bar and both lists, and has Place in place of Configure and Move.

### Current

A flat list in two columns, with no categories: each item's name and, right after it, how many are in the container, somebody's own included. The largest count comes first, and equal counts go by name. The list is left out when the container is empty. It is at most 240px tall and scrolls past that. Clicking an entry opens the dialog on Contents, scrolled to that item's first row.

Counted goods are one entry however many stacks they fill: 30 Wood in three stacks reads "Wood 30". Things that are each their own, such as garments and tools, are counted by kind too: "Long Coat 2".

### Calling for

One line for each item short of its minimum: its name, how many count toward the minimum over the minimum ("Stick 14 / 20"), and what is on its way ("4 on the way"). Nothing else: a line never says why an item isn't coming. The heading is left out when nothing is short. An item with no minimum isn't called for, since the container takes it as it turns up. A category short of its own minimum has a line the same way, under its own name: "Raw Materials 7 / 10". The list is at most 96px tall, about five lines, and scrolls past that.

An item somebody owns counts like any other: with Ana's Axe in it, a container with a minimum of one isn't short.

## Dialog

A [dialog](../design-system/components.md) titled with the container's name. Under the title are the panel's owner menu and its bar with the slots in use. Below them are two tabs, Configuration and Contents.

The dialog is as wide and as tall as the larger tab needs when it opens, Configuration with every category open, and keeps that size on both tabs for as long as it's open. Past the height of the screen the rows scroll under the headings.

On both tabs, a cell whose column has nothing to say about its row holds a small, very faint dash, so the columns still read as columns.

### Configuration

One table: a row for each category the container can hold, and under it one for each item in the category. Every change is made in its row and takes effect at once. There is no form to fill in and nothing to add or apply.

| Column | What it holds |
|---|---|
| Takes | a tick and the name |
| Current | how many are in it, as in the panel, and for a category how many of everything under it; in the warning colour for a row short of its minimum, which is what the panel lists under Calling for; with what is on its way right after it, "14 +4", the second number in the good colour; and last the problem icon, when there is a problem |
| Priority | Critical, High, Medium, or Low |
| Minimum | a number; a category's is a total for everything under it |
| Maximum | a number, a category's being a total too, or "No limit", which is slightly greyed so that the limits somebody set stand out |

**Ticks.** A ticked item is taken and an unticked one isn't. A category's tick sets every item under it, and shows a dash when only some are ticked. A tick in the Takes heading does the same for the whole table, so taking everything or nothing is one click. An unticked row is dim, with a dash for its priority, minimum, and maximum. Its own values are kept and do nothing until it is ticked again, by itself, with its category, or with the whole table: Wood set to High with a minimum of 50 comes back as High and 50. An item with nothing of its own comes back following its category.

**Closing a category.** An arrow beside a category's name closes and opens its rows. Every category is open when the dialog opens.

**Typing a number.** Getting into a minimum or maximum, by a click or Tab, selects the number, so typing replaces it, and a second click places the caret. Enter or leaving the field takes the number. Escape puts the old one back.

**Following the category.** Every ticked row has the same controls, at full strength, and any of them can be changed at any time. An item starts with its category's priority, and changing the category's changes every item under it that still has the same one. Changing an item's own affects no other item: setting Wood to High leaves Stick and Small Stone as they were, and Wood then keeps its own when the category's changes. An item set back to its category's priority follows it again.

**A category's numbers are totals.** A minimum of 10 on Raw Materials is met by any 10 things under it, 6 Wood and 4 Stick as well as 10 Wood, and a maximum of 50 is reached at 50 of everything together. No item copies them: an item's own minimum is 0 and its maximum "No limit" until somebody sets it, and its own then hold as well as the category's.

**The problem icon.** A warning icon in the critical colour stands right after the count, in Current, for an item or a category that is short of its minimum while something keeps the colony from getting more. Resting the pointer on it says what:

- "Needs an Axe"
- "The only Axe is Ana's", "Every Axe is Ana's", or "Every Axe is somebody's"
- "No known source"

When the container has no room for more, the icon is in the warning colour instead and says "No room for more". That comes before the others, since nothing else can help until there is room.

A row with nothing wrong has no icon and no text, which covers a source being known and nothing to haul yet. When each of these holds is in [Storage system](../../features/storage-system.md#container-configuration).

### Contents

Everything in the container, under its categories in the same order as Configuration: a row for each stack of things that are exactly the same, by name. A category with nothing in it is left out. An arrow beside a category's name closes and opens its rows, and every category is open when the dialog opens.

| Column | What it holds |
|---|---|
| Item | a garment's [picture](../../game-systems/colonists/clothing/garments.md#in-a-list), in that garment's own colours, and the thing's name |
| Count | how many are in the stack, and for a category how many of everything under it, the number Configuration has under Current |
| Material | what it was made of; a dash for a thing that isn't made of one material |
| Quality | Terrible, Poor, Normal, Good, or Excellent; a dash for a thing that has none |
| Durability | how much of it is left, as a percentage; a dash for a thing that doesn't wear |
| Owner | whose it is; a dash when it is shared |

**What stacks.** Two things share a row only when nothing about them differs: the same item, material, colour, quality, durability, and owner. Two new red Shirts are one row of 2, and a worn red one and a new blue one have a row each. Materials are all alike, so 30 Wood is one row however many slots it fills. Anything else that comes to tell one thing from another keeps them apart the same way.

A column with only dashes is left out. An empty container's tab says "Empty".

**One garment or tool.** Clicking the row of a garment or tool closes the dialog and opens that thing's own panel, the same one it has on the ground: its owner, and for a garment who is to wear it. From a row of several it opens one of them, since they are all the same. An arrow above the panel's title goes back to the container. If the thing leaves the container while its panel is open, the panel stays on it wherever it goes, and the arrow is gone. While the thing is in a container, that container is outlined in the world, in its crate too, as when it is selected itself. On the ground the thing has its own outline, and on a colonist none. Rows of materials can't be clicked.

## A container somebody owns

The same panel and dialog, with the owner's name in both titles. The owner's things are brought to it, and shared goods never are, so the panel has no Calling for, and the table no Minimum, nothing on its way, and no problem icon. Its other rules apply to the owner's things.

## Addendum: decisions

Kevin, 2026-12-26, on the panel, in place of a list by category: "the panel should show a summary, in a compact way, not a tree view. it should have a bar for how full it is, and a list and count for whats in it and what its actively calling for."

On a reason beside each item called for: "I don't think the \"no axe to cut it\" needs to be there."

On the same reason in the dialog: "how about even in the large pane its an icon, then when you hover over the icon it shows what the problem is."

On the heading "In here": "in here could be \"current\"".

On rows that followed their category being drawn dim: "why is \"small stone\" disabled?" So only an unticked row is dim.

On a dialog that left out some of what the panel had: "everything in the small pane needs to show in the full pane. its a summary".

On the dialog: "the full pane needs to have two tabs, configuration and contents. contents is the raw list. materials and things that are exactly the same stack, but a bunch of shirts with different colors or durability values would not stack."

On the columns of Contents: "material can be a column as well, as should quality".

On a column of its own for what is on its way: "on the way doesn't need to be its own column".

On Contents as one list by name: "contents can be a tree view by category as well".

On Move in the dialog: "I guess \"move\" doesn't need to be in the full pane".

On cells left empty: "columns that don't apply to a particular cell should have a small very light dash in their cells to hold the table structure better".

On "No limit" at full strength: "\"No Limit\" should be slightly greyed out, takes up too much visual weight now".

On the icon at the end of the row: "lets put the red ! in the current column".

On a square of the garment's colour beside its name: "what are the red boxes?", and then: "I suppose we can get a small icon of the garmet in there. might need to be created as part of the asset."

On a full container short of a minimum showing the icon with "No room for more": "yes, but maybe yellow". On greying a minimum of 0 the way "No limit" is: "nah, its fine".

On a minimum of 10 on a category: "it would be 10 of anything underneath that category, not 10 of each type of things underneath it, right?" Agreed with it: a category's maximum is a total the same way, and colonists go out and get what a category is short of.
