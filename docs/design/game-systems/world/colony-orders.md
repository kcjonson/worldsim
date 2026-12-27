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
| Chop | Trees (harvestables whose order kind is chop) | Gathering > Fell trees (a region's: see below) | Fells the tree; its wood drops or is carried in |
| Harvest | Plants with produce (berries, wild crops) | Food > Foraging | Picks the produce; the plant stays and regrows |
| Mine | Rocks (harvestables whose order kind is mine) | Gathering > Mine | Breaks the rock out; its stone drops or is carried in |
| Hunt | Wild animals | Hunting | Kills the animal; its carcass drops or is carried in |

Which order a thing takes is data on its definition, the same data that puts its work under a row of the priorities table: every harvestable names its order kind, so the table and the tools never disagree. A thing takes one order. A berry bush is harvested, not chopped; removing bushes is area clearing's job ([Area clearing](./area-clearing.md)).

The Orders menu in the command bar ([In-game screen](../../ui/screens/in-game.md#command-bar)) lists Chop, Harvest, Mine, Hunt, and Cancel. Haul stays in the menu for its own spec.

## Who does a marked job, and when

A marked job is colony work on the `committed_work` rung, the same rung as builds and crafts, plus a mark bonus in its score worth about one step of priority (60 points, 12 m of walking by default; tuning in `assets/config/arbitration/`). So at similar distances a colonist takes the marked tree before the build, but a build right beside him still wins over a marked tree far away. It never outranks an urgent need, a player order, or work a colonist has started.

- **Demand goes to marked things first.** When a build site, a craft, or a storage container calls for wood and there are marked trees, the colonist cutting for it picks a marked tree before an unmarked one, even one well out of his way: the mark is the player saying which trees to take. Stone from marked rocks and food from marked plants work the same way. Cutting a marked tree for a goal completes its mark.
- **No demand, still done.** With nothing calling for the yield, marked jobs are still offered, and the colonist does them by the ordinary ranking. The yield goes to whatever wants it (a goal or a storage container with room, as one trip), and otherwise drops as a loose pile at the spot for storage to haul later.
- **Work priorities.** Each order kind's work row governs it like any work: a colonist with Fell trees forbidden never takes a chop mark, and when the table lands, his priority on the row is the score term it is for any work. Until the table is built every colonist takes every mark.
- **Discovery.** Only things the player can see can be marked, so some colonist knows each of them. A colonist who has never seen a marked thing isn't offered it ([Discovery gating](../colonists/memory.md)).
- **Tools.** A chop mark waits while no colonist has an axe or could go and get one: a colonist without one fetches it on the way to the tree. Until then the mark stays and its hover says why ("No one can fell trees: needs an axe").
- **Not ripe.** A harvest mark on a plant with no ripe produce waits until it ripens, drawn dimmed, its hover reading "Waiting to ripen".

One colonist works one marked thing at a time; two never fell the same tree.

## Life of a mark

- **Done:** the work completes, and the mark goes with it. A harvested plant that regrows is no longer marked; mark it again to harvest it again.
- **Gone:** the thing is removed some other way (cleared, burnt), and the mark goes with it. An animal that wanders off keeps its mark.
- **Taken back:** the player unmarks it (below). A colonist walking to it or working on it stops at once and picks other work; a part-chopped tree loses its progress.
- **Changed:** a new mark on a marked thing replaces the old one. Only Hunt can be on a moving thing, and its mark follows the animal.

## Single order: the selection panel

A selected tree, plant, rock, or animal shows its order button in the selection panel: `Chop`, `Harvest`, `Mine`, or `Hunt`. It's one button: an unmarked thing shows `Chop`, a marked one shows `Cancel chop` in its place, never both. A wild animal is selected like a colonist, while a colonist can see it; its `Hunt` button shows only while one still does, and `Cancel hunt` shows whenever the player's mark is on it. A hunted animal out of sight is selected by clicking its badge where it stays: the panel offers `Cancel hunt`, and reads "Out of sight" for what the animal is doing, since the player can't know.

## Bulk order: the order tools

Picking Chop, Harvest, Mine, or Hunt from the Orders menu makes it the active tool. Each works the same way:

1. **Drag a rectangle.** Press, drag, release. Every thing inside the rectangle that takes this order is marked. A thing counts when its body's anchor (where it stands) is inside. The rectangle is screen-aligned, never snaps, and leaves nothing behind.
2. **Click one thing.** A click on a thing that takes this order marks it. An animal stands in front of the plants it walks among, so a Hunt click on a deer in the brush takes the deer. A click on a thing already carrying this mark unmarks it.
3. **Hold Ctrl** to unmark instead: a Ctrl-drag removes this order's marks inside the rectangle, and a Ctrl-click removes one.
4. **Preview.** While dragging, every thing that would change shows the marker it's about to get (or lose), and a label beside the pointer counts them: `Chop 14 trees`, `Unmark 3 trees`, `Hunt 3 deer`. An animal walking into or out of the rectangle mid-drag joins or leaves the count. Things already marked, or that don't take this order, show nothing.
5. **Leave the tool** with Esc or a right-click. The tool stays active after a drag, so the player can mark several patches in a row.

**Cancel** in the Orders menu is the same tool for every kind: a drag removes every mark inside the rectangle, and a click removes the mark on one thing.

Unexplored areas are never marked: the rectangle only takes things the player can see. For animals that means seen now: Hunt takes an animal standing in the rectangle only while a colonist can see it, since an animal out of sight is not drawn and may be anywhere. A mark already on an animal out of sight can still come off: its badge, where the player last saw the animal, is his own handle on it, so Cancel (or Ctrl with Hunt) over that badge, by click or drag, removes the mark without telling where the animal went.

The tools use the [drawing system](./drawing-system.md)'s Rectangle gesture (press, drag past 4 px, release; a shorter release is a click) without its snapping, rounding, or shape rules, since nothing is placed.

## How a mark looks

Every marked thing shows its mark, in one of two ways.

**Generic marker.** A small badge over the thing with the order's icon (an axe, a hand, a pick, a bow) in the order's colour. It's a constant size on screen, readable at every zoom, sits above the thing's top, and follows a hunted animal. When the animal walks out of sight its badge stays where the player last saw it, since the player can't know where it went; it picks the animal up again once a colonist sees it. An animal marked before any colonist has seen it (from the dev tools) has no badge until one first does. One known reveal: an animal that dies out of sight takes its mark with it, so its held badge and its panel go though no one saw it die (nothing kills an animal out of sight yet but a hunt). Hunt badges cluster like the rest, by where each badge stands: over the animal while it's in sight, so a herd walking from one patch into the next can regroup, and where it was last seen while it's not. A waiting mark (no axe, not ripe, can't be reached) draws its badge dimmed, and hovering it says why. While an order tool is active, marks of that order draw a little brighter and the others a little fainter, so the player sees what the tool will touch.

**Badges thin out where they crowd.** A badge is small (about the size of a word's capital letter), and badges keep a clear gap of about three badge widths between them, so a marked forest shows a sparse scatter of small badges with plenty of ground between them, never a carpet. Badges of the same order and the same look (worked or waiting) that stand closer than that merge into one badge showing how many it holds ("99+" past 99), the way map markers cluster. The ground is split into square patches about three badges wide on screen (the patch size steps up and down with the zoom, by doubling); within a patch, badges closer than the gap become one badge at their middle, kept inside the patch so two merged badges side by side don't overlap. Different orders never merge, and a worked badge never merges with a waiting one. Up close the trees stand further apart than the gap, so nearly every badge draws alone, and a single mark is never shown as a count. Panning never regroups anything, and a mark coming or going changes only the badge of its own patch. Hovering a waiting cluster reads its marks' reason when they all share one ("Needs: Axe"), or how many wait when they differ ("12 waiting"). An order tool's drag preview merges the same way, so a far-out drag over a forest reads as a few counted badges.

**The asset's own mark.** A thing's definition may draw its marked state itself: a tree with a small "cut" sign nailed to its trunk, a ribbon tied round a bush, a chalk cross on a rock. Two ways to author it:

- **In the SVG**: a group in the asset's SVG with the id `mark-chop` (or `mark-harvest`, `mark-mine`, `mark-hunt`) is hidden normally and drawn only while the thing carries that mark.
- **In the Lua generator**: a generated asset is told which mark it's drawn for (a `mark` value, `nil` when unmarked) and may add or change anything: hang the sign, paint a band round the trunk.

Up close, a thing with its own mark shows only that; the generic badge isn't drawn. Zoomed out, where the thing is too small on screen for its mark to read, the generic badge comes back, so marked things stay findable from far off. The handover is by the thing's size on screen, not by a zoom level, so a large tree keeps its sign further out than a bush.

The asset manager shows each asset's marked states beside its normal one, so authors can check them.

## Hunting

Hunting is new, so this spec brings its basic form:

- **Animals.** A first wild animal species, placed in suitable biomes, that wanders, eats, and can be selected. It doesn't attack or flee in this first version. No animals live in the world for now, at the owner's word (2026-12-25); when they come back, those on the ground colonists keep active are simulated ([Far simulation](../../../technical/far-simulation.md), 3.1).
- **The hunt.** A colonist takes a Hunt mark like any marked job once he has seen the animal lately: he walks to where he saw it, following it while it's in sight, and once within reach he hunts it, which takes time scaled by his skill (about 20 game minutes untrained). If it's gone from sight when he gets to where he last saw it, he gives up until someone sees it again. While a hunter is working on it the animal stands still. When the work finishes the animal dies. An animal no one can find a way to shows its mark as can't be reached, as a place does.
- **A hunt runs to its end.** Like an eat or a harvest cut, the kill is short enough that it isn't broken off: a need that turns critical while he hunts waits until the kill is done. Longer work (crafts) stays interruptible; this is the exception for a short action.
- **The carcass.** It drops a carcass, an item counted by weight like any other, which storage hauls. Not built: the hunter carries it in himself, unless the row for storing carcasses (Hauling > Stock > Carcasses) is off for him, as with a felled tree (Kevin, 2026-12-26). Butchering it into meat is a later spec under Cooking > Butchering.
- **Hunting** is its own row at the top level of the work table, above Food and not under it, since there are reasons to hunt that aren't food, like culling predators, and what is hunted decides what food can be made (Kevin, 2026-12-26). As built it is still under Food. No weapon is needed yet.

### Last seen (not built)

A hunted animal's badge stays where the player last saw it, and changes to show that it marks a sighting and not the animal (Kevin, 2026-12-26). Proposed look: the badge's outline and icon with no filled plate, so it can't be taken for a waiting mark, which is dimmed. Hovering it reads "Last seen 2 hours ago". It turns back into the ordinary badge over the animal once a colonist sees it again. Last-seen badges cluster only with each other.

### Animals panel (not built)

A list of the animals being hunted and of those the colonists remember, put together from all their memories (Kevin, 2026-12-26). Proposed:

- Hunted animals come first, then every other animal a living colonist remembers. Each is listed once, by its latest sighting.
- A row shows the kind, "In sight" or how long ago it was seen, who saw it, and `Hunt` or `Cancel hunt`. A hunted animal's row also says who is hunting it, or why nobody is.
- Clicking a row moves the camera to where the animal was last seen, never to where it is.
- A hunted animal stays listed when every colonist has forgotten it, so its hunt can still be cancelled.
- The list is the player's. Colonists don't share what they know, and only one who saw the animal himself can take its hunt.

### When a hunt is taken (not built)

- **A sighting is good for a few game days** (Kevin, 2026-12-26), three to start with. It is 30 game minutes as built, which would leave `Hunt` doing nothing on most rows of the Animals panel. Older than that, the animal stays listed as "Not seen lately". This needs hunters who can search ([Far simulation](../../../technical/far-simulation.md), 3.4), or they would walk a long way to an empty spot and give up.
- **Hunting is pretty high priority, since it is time sensitive, but nobody drops everything for it** (Kevin, 2026-12-26). Proposed: a colonist finishes the job he is on, its walk and its carrying included. When he then picks the next, a hunt on a fresh sighting is scored as though the animal were right beside him, however far off it is, with nothing added for its mark or its age. So it goes ahead of other ordered work at the same work priority, or level with a job at his feet. As the sighting ages over the three days, the score slides to what any marked job at the real distance gets. The player's numbers count as they do for any job beside him: work set a step higher wins when it is close, and needs several steps when it is far. Urgent needs come before both.
- **Several can hunt one animal, and animals without a hunter go first** ([Far simulation](../../../technical/far-simulation.md), 3.5).

## Not in this design

- Haul orders (in the Orders menu, their own spec).
- Freeform or Paint for the order tools; Rectangle and clicks only.
- A mark that repeats (harvest whenever ripe); each mark is one job.
- Who does a particular mark: marks name no colonist. A direct order to one colonist is the player order.
- Hunting danger, fleeing, weapons, and butchering.

## Clearing a region places marks

Area clearing ([Area clearing](./area-clearing.md)) does its felling, mining, and harvesting through marks. When the player draws a foundation (or a field, dumping zone, or path), the region marks every thing that has to go: Chop on each tree, Mine on each rock, and Harvest on each wild plant. Colonists do these as ordinary marked jobs, with the same rows, the same ranking, and the same badges. Clearing has no separate kind of work.

A region's marks differ from the player's in four ways:

- **The region owns them.** The order tools, Ctrl-unmark, and Cancel skip them. Unmarking one tree would leave the build waiting forever. The player changes them by reshaping or removing the region. A region taken away drops its marks, and a cut drops the marks on ground it takes out.
- **A plant goes as well.** A region's Harvest mark picks whatever is ripe, then pulls the plant. A player's Harvest mark leaves it to regrow.
- **The work is the region's, not the thing's.** Which row of the [priorities table](../colonists/work-priorities.md) a job falls under comes from what it serves, the same rule that puts a haul for a build site under Supply and not Stock. A foundation's Chop mark is Construction > Build > Clear site, not Gathering > Fell trees. A builder with Build high and Fell trees low clears his own site first, and a colonist with Fell trees forbidden still clears a site if he builds. Clears for fields, dumping zones, and paths fall under Gathering > Clear areas; that row comes with the first of those regions, since foundations are the only region so far. A region's mark gets no mark bonus: it ranks as the build's own committed work, the way clearing ranks today. The skill used is still the work's own (felling for a tree), whichever row it falls under.
- **The hover names the region**: `Clearing for Foundation 2`.

A thing the player already marked keeps one badge. The work is done once, and it settles both marks. An asset that draws its own mark draws it here too, under the same zoom rule. Groundcover gets no mark; the region bares it when its work starts.

### A foundation is a keep-clear area until building starts

From the moment it's drawn until its building starts, a foundation blueprint keeps its footprint clear. That covers what's there when it's drawn and anything that turns up while it waits:

- **Something new arrives** (a plant spawns or spreads in, a rock is set there): the region marks it as soon as it's there. It doesn't wait for the last delivery to notice.
- **The build is held up**: material hauling and building wait while any of the region's marks are outstanding.
- **Loose items** set down on the footprint are moved off when building starts, as they are today. Hauling them off sooner belongs to the Haul order's spec.

When building starts, anything still on the footprint is bared, its marks go, and keep-clear ends. From then on the floor is the barrier: nothing grows on a built or half-built floor ([Wild plant spread](./wild-plant-spread.md)), so nothing can come back.

Fields, dumping zones, and paths keep their own keep-clear rules from [Area clearing](./area-clearing.md#keep-clear-areas). Where those rules clear a thing, they do it with a mark the same way.

## Related documents

- [Work priorities](../colonists/work-priorities.md): the rows that govern each order kind
- [AI behavior](../colonists/ai-behavior.md): the ladder of rungs
- [Area clearing](./area-clearing.md): the same felling, mining, and harvesting, for a whole region
- [Drawing system](./drawing-system.md): the Rectangle gesture
- [In-game screen](../../ui/screens/in-game.md#command-bar): the Orders menu
