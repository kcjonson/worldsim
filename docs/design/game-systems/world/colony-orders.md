# Colony orders: chop, harvest, mine, hunt

Status: Design (2026-12-19). Technical notes: [Colony orders, technical](../../../technical/colony-orders.md).

The player tells the colony which particular trees to fell, plants to harvest, rocks to break, and animals to hunt. A **mark** on a thing is that instruction. There are two ways to set one, and they set the same mark:

1. Select one thing and press its order button in the selection panel (Chop, Harvest, Mine, Hunt).
2. Pick an order tool from the Orders menu and drag a rectangle over many things, or click them one by one. The tool marks each matching thing it covers. It leaves no zone or area behind; the marks are all that's left.

A mark names no colonist. It's colony work, done by whoever the [work priorities](../colonists/work-priorities.md) allow, and it shows on the thing until the work is done or the player takes it back.

This is separate from a direct order to one colonist ([Idle and player orders](../../../technical/queries-and-chains.md), the `player_order` rung), which stays the way to say "you, do this now".

## Order kinds

| Order | Applies to | Work row | Does |
|-------|------------|----------|------|
| Chop | Trees (harvestables whose order kind is chop) | Gathering > Fell trees | Fells the tree; its wood drops or is carried in |
| Harvest | Plants with produce (berries, wild crops) | Food > Foraging | Picks the produce; the plant stays and regrows |
| Mine | Rocks (harvestables whose order kind is mine) | Gathering > Mine | Breaks the rock out; its stone drops or is carried in |
| Hunt | Wild animals | Food > Hunting | Kills the animal; its carcass drops or is carried in |

Which order a thing takes is data on its definition, the same data that puts its work under a row of the priorities table: every harvestable names its order kind, so the table and the tools never disagree. A thing takes one order. A berry bush is harvested, not chopped; removing bushes is area clearing's job ([Area clearing](./area-clearing.md)).

The Orders menu in the command bar ([In-game screen](../../ui/screens/in-game.md#command-bar)) lists Chop, Harvest, Mine, Hunt, and Cancel. Haul stays in the menu for its own spec.

## Who does a marked job, and when

A marked job is colony work on the `committed_work` rung, the same rung as builds and crafts, plus a mark bonus in its score worth about one step of priority (60 points, 12 m of walking by default; tuning in `assets/config/arbitration/`). So at similar distances a colonist takes the marked tree before the build, but a build right beside him still wins over a marked tree far away. It never outranks an urgent need, a player order, or work a colonist has started.

- **Demand goes to marked things first.** When a build site, a craft, or a storage container calls for wood and there are marked trees, the colonist cutting for it picks a marked tree before an unmarked one, even one well out of his way: the mark is the player saying which trees to take. Stone from marked rocks and food from marked plants work the same way. Cutting a marked tree for a goal completes its mark.
- **No demand, still done.** With nothing calling for the yield, marked jobs are still offered, and the colonist does them by the ordinary ranking. The yield goes to whatever wants it (a goal or a storage container with room, as one trip), and otherwise drops as a loose pile at the spot for storage to haul later.
- **Work priorities.** Each order kind's work row governs it like any work: a colonist with Fell trees forbidden never takes a chop mark, and when the table lands, his priority on the row is the score term it is for any work. Until the table is built every colonist takes every mark.
- **Discovery.** Only things the player can see can be marked, so some colonist knows each of them. A colonist who has never seen a marked thing isn't offered it ([Discovery gating](../colonists/memory.md)).
- **Tools.** A chop mark waits for a colonist who can fell trees (an axe, today). Until then the mark stays and its hover says why ("No one can fell trees: needs an axe").
- **Not ripe.** A harvest mark on a plant with no ripe produce waits until it ripens, drawn dimmed, its hover reading "Waiting to ripen".

One colonist works one marked thing at a time; two never fell the same tree.

## Life of a mark

- **Done:** the work completes, and the mark goes with it. A harvested plant that regrows is no longer marked; mark it again to harvest it again.
- **Gone:** the thing is removed some other way (cleared, burnt, wandered off the map), and the mark goes with it.
- **Taken back:** the player unmarks it (below). A colonist walking to it or working on it stops at once and picks other work; a part-chopped tree loses its progress.
- **Changed:** a new mark on a marked thing replaces the old one. Only Hunt can be on a moving thing, and its mark follows the animal.

## Single order: the selection panel

A selected tree, plant, rock, or animal shows its order button in the selection panel: `Chop`, `Harvest`, `Mine`, or `Hunt`. It's one button: an unmarked thing shows `Chop`, a marked one shows `Cancel chop` in its place, never both. Animals become selectable for this; today a click passes over them.

## Bulk order: the order tools

Picking Chop, Harvest, Mine, or Hunt from the Orders menu makes it the active tool. Each works the same way:

1. **Drag a rectangle.** Press, drag, release. Every thing inside the rectangle that takes this order is marked. A thing counts when its body's anchor (where it stands) is inside. The rectangle is screen-aligned, never snaps, and leaves nothing behind.
2. **Click one thing.** A click on a thing that takes this order marks it. A click on a thing already carrying this mark unmarks it.
3. **Hold Ctrl** to unmark instead: a Ctrl-drag removes this order's marks inside the rectangle, and a Ctrl-click removes one.
4. **Preview.** While dragging, every thing that would change shows the marker it's about to get (or lose), and a label beside the pointer counts them: `Chop 14 trees`, `Unmark 3 trees`. Things already marked, or that don't take this order, show nothing.
5. **Leave the tool** with Esc or a right-click. The tool stays active after a drag, so the player can mark several patches in a row.

**Cancel** in the Orders menu is the same tool for every kind: a drag removes every mark inside the rectangle, and a click removes the mark on one thing.

Unexplored areas are never marked: the rectangle only takes things the player can see.

The tools use the [drawing system](./drawing-system.md)'s Rectangle gesture (press, drag past 4 px, release; a shorter release is a click) without its snapping, rounding, or shape rules, since nothing is placed.

## How a mark looks

Every marked thing shows its mark, in one of two ways.

**Generic marker.** A small badge over the thing with the order's icon (an axe, a hand, a pick, a bow) in the order's colour. It's a constant size on screen, readable at every zoom, sits above the thing's top, and follows a hunted animal. A waiting mark (no axe, not ripe, can't be reached) draws its badge dimmed, and hovering it says why. While an order tool is active, marks of that order draw a little brighter and the others a little fainter, so the player sees what the tool will touch.

**The asset's own mark.** A thing's definition may draw its marked state itself: a tree with a small "cut" sign nailed to its trunk, a ribbon tied round a bush, a chalk cross on a rock. Two ways to author it:

- **In the SVG**: a group in the asset's SVG with the id `mark-chop` (or `mark-harvest`, `mark-mine`, `mark-hunt`) is hidden normally and drawn only while the thing carries that mark.
- **In the Lua generator**: a generated asset is told which mark it's drawn for (a `mark` value, `nil` when unmarked) and may add or change anything: hang the sign, paint a band round the trunk.

Up close, a thing with its own mark shows only that; the generic badge isn't drawn. Zoomed out, where the thing is too small on screen for its mark to read, the generic badge comes back, so marked things stay findable from far off. The handover is by the thing's size on screen, not by a zoom level, so a large tree keeps its sign further out than a bush.

The asset manager shows each asset's marked states beside its normal one, so authors can check them.

## Hunting

Hunting is new, so this spec brings its basic form:

- **Animals.** A first wild animal species, placed in suitable biomes, that wanders, eats, and can be selected. It doesn't attack or flee in this first version.
- **The hunt.** A colonist takes a Hunt mark like any marked job: he walks to the animal, following it if it moves, and once within reach he hunts it, which takes time scaled by his skill. While a hunter is working on it the animal stands still. When the work finishes the animal dies.
- **The carcass.** It drops a carcass, an item counted by weight like any other, which storage hauls. Butchering it into meat is a later spec under Cooking > Butchering.
- **Hunting** is its own row under Food; no weapon is needed yet.

## Not in this design

- Haul orders (in the Orders menu, their own spec).
- Freeform or Paint for the order tools; Rectangle and clicks only.
- A mark that repeats (harvest whenever ripe); each mark is one job.
- Who does a particular mark: marks name no colonist. A direct order to one colonist is the player order.
- Hunting danger, fleeing, weapons, and butchering.

## Area clearing shows the same badges

A region being cleared ([Area clearing](./area-clearing.md): a foundation's footprint, a field, a dumping zone, a path) shows the badge on every thing its clear is still waiting on: the axe on each tree, the pick on each rock, the hand on each plant to be harvested before it's pulled. It's the same work on the same rows, so it looks the same, and the player sees at a glance what the build is held up by.

These badges aren't marks. They belong to the region:

- Hovering one says what it's for: `Clearing for Foundation 2`.
- The order tools and Cancel don't touch them; the player changes the clear by changing or removing the region.
- An asset that draws its own mark draws it here too, under the same zoom rule.
- A thing that is both marked and inside a clear shows one badge; the work is done once, and both are satisfied.
- Groundcover that a clear bares (grass) gets no badge.

## Related documents

- [Work priorities](../colonists/work-priorities.md): the rows that govern each order kind
- [AI behavior](../colonists/ai-behavior.md): the ladder of rungs
- [Area clearing](./area-clearing.md): the same felling, mining, and harvesting, for a whole region
- [Drawing system](./drawing-system.md): the Rectangle gesture
- [In-game screen](../../ui/screens/in-game.md#command-bar): the Orders menu
