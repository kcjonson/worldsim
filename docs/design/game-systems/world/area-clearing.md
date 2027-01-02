# Area clearing

Area clearing empties a drawn region of everything standing or lying on it, so the work the region was drawn for can start. It is one behaviour, shared by every system that designates ground: foundations, fields, dumping zones, and paths. Each sets a few parameters; none keeps its own copy of the behaviour, and a new system that designates ground uses it the same way.

## What it does

Everything in the region that isn't the ground itself is removed by colonists, through ordinary work picked by their [work priorities](../colonists/work-priorities.md): trees felled (Fell Trees), rocks broken out (Mine), wild plants harvested and pulled (Harvest Wild), and produce, items, and loose piles hauled away (Haul to Storage). Before the user commits a region, its config strip lists what will be cleared as counts (`Clears 3 trees, 12 berry bushes, 2 rocks`), and while clearing goes on, the user's object shows the clear work outstanding. Felling, mining, and harvesting are done through marks the region owns ([Colony orders](./colony-orders.md#clearing-a-region-places-marks)), so each thing still to be cleared carries its order badge.

A clear order is a temporary work order. It is issued for a region, is done when nothing is left standing in it, and then it no longer exists as a task. Cleared ground can stop being clear afterwards: wild plants spread in ([Wild plant spread](./wild-plant-spread.md)), a colonist sets an item down, a mover (colonist or animal) wanders in. No system may assume ground it cleared, or ground released to it, is still clear. Two things keep it so, and they are separate concepts: a keep-clear area, which notices arrivals and orders the one thing cleared, and the work that needs the ground, which checks it at the moment it acts (below). A new order does what the first did: a plant is harvested if ripe and then removed, and items are hauled out under the yield policy.

Where a mover stands on ground the work needs, a colonist the player controls holds the work until they move, and any other mover is stepped out, the way colonists step out of a finishing wall. Movers are never arrivals to clear in a field, zone, or path; they walk through.

The changes clearing makes are kept with the rest of play's changes to wild flora. Wild flora regenerated from the world seed is not placed into saved cleared ground when a chunk loads. That is persistence, separate from spread.

Plants fall in two classes. Groundcover is every asset with role Groundcover (grasses and low cover), and the Groundcover parameter keeps or bares it. Every other wild plant, wild crop stands included, is harvested first if it has ripe yield, then removed.

When a region grows (Add, for a field see [Reshaping a placed field](./farming.md#reshaping-a-placed-field)), the new ground is cleared by the same parameters. When it shrinks, ground taken out of it drops out of the clear, and anything not yet removed there stays where it is.

## Parameters

| Parameter | What it sets |
|-----------|--------------|
| Region | The polygon to clear |
| Release | When cleared ground is handed to the user's next work: the whole region at once, once every part is clear, or by position, any part of the region with nothing left standing on it as soon as it is clear, so the next work starts on cleared ground while clearing goes on elsewhere. Released ground is ground; the user's own work cuts its jobs over it, and checks it again when that work starts |
| Groundcover | Bared: groundcover is removed with nothing to show for it when the user's work starts on that ground. Left: groundcover stays for the user's own work to deal with |
| Yield | What happens to what the clearing produces and finds (below) |
| Kept | What the clear spares. Every user keeps nothing |

### Yield

One policy, used by every user:

- A plant with ripe yield is harvested before it is removed: berries in fruit, and seed in its season where the colony knows how to gather it. A felled tree gives its wood, a broken rock its stone.
- Produce, wood, and stone are hauled by storage, the way any harvest is.
- Placed items (workbenches, stations, furniture, storage containers) are uninstalled into their packaged form, and what they hold is hauled by storage; the packaged item is then moved out like any other item.
- Items and loose things that storage doesn't take are hauled out to the nearest walkable ground outside the region and outside any other zone, field, or foundation footprint.

## Users

| User | Region | Release | Groundcover | Kept |
|------|--------|---------|-------------|------|
| Foundation | Its footprint | Whole region: material hauling and building wait until the footprint is clear | Bared, as construction starts | Nothing |
| Field | Its polygon | Whole region: no strip is begun, to till or to sow, until all of it is clear, and none while something that arrived later lies on it | Left: tilling turns it under | Nothing, wild plants of the field's own crop included |
| Dumping zone | Its polygon | By position: dumping starts on cleared ground | Left | Nothing |
| Path | Its polygon | By position | Bared | Nothing |

## Keep-clear areas

A keep-clear area is a persistent area, unlike a clear order, which is a temporary work order over a region. While it exists, anything that arrives in it (an item set down, a plant spreading in, per the area's own rules) gets a clear order for that one thing, not for the whole area. Zones inherit this behaviour: a field, a dumping zone, and a path are keep-clear areas, each with its own rules for what counts as an arrival. A player may also draw a standalone keep-clear area with the [shared drawing tools](./drawing-system.md), a zone type that keeps its ground free of items and plants.

| Keep-clear area | What counts as an arrival, and what happens |
|-----------------|---------------------------------------------|
| Foundation blueprint, until building starts | A plant or rock that turns up on the footprint is marked by the region at once, and the build waits on it; an item set down that the build has no use for is marked too, and a colonist carries it to the nearest ground off every site before building starts. A colonist the player controls in the footprint is waited on, any other mover is stepped out, the way colonists step out of a finishing wall. Once building starts, the floor (half-built or built) is the barrier and the keep-clear behavior ends |
| Field | By the field's state. Cleared ground: groundcover spreading in stays (it was left), while any other plant spreading in or an item set down gets a clear order for that one thing. Tilled ground before sowing: any wild plant on it, groundcover included, is a weed ([Farming](./farming.md#weeds)); sowing prepares the seedbed and turns those weeds under as part of the sowing pass, so no clear order is issued for them, and an item set down gets a clear order. Sown ground: a spreading plant is a weed handled by tending, and an item set down gets a clear order for that item. Work that needs the ground waits on a colonist the player controls and steps any other mover out; movers walk between rows on Sown ground |
| Dumping zone | Dumped items are its contents. A plant that blocks dumping gets a clear order for that plant. Groundcover is left. Movers walk through |
| Path | A plant or item on it gets a clear order for that thing. Movers walk through |
| Spot a crated item is to be set up on, until it is | A pile or another crate on it gets a clear order for that one thing, and the item is set up once it is gone. Wild plants stay. Movers walk through |
| Doorway of a built door, for as long as the door stands | A pile or a crate set down in it gets a clear order for that one thing, ahead of other clearing and building work ([Doors](./doors.md)). Movers walk through |
| Standalone keep-clear area | Any item or plant gets a clear order for that thing |

A field is one keep-clear area for its whole life; tilled and sown are states of its ground, and the rules follow the state.

[Building and construction](./building-construction.md#obstacles-auto-clear) and [Farming](./farming.md#clearing) give each user's reasons. A player who wants to keep a particular plant or thing cuts it out of the region's edge with [Modify](./drawing-system.md#modifying-a-shape).

## Requirements

The region is the user's polygon.

- A clear order ends when its region is clear. Anything arriving later gets a new order, from the keep-clear area it arrived in or from the work that needs the ground.
- A thing is in the region when its position is inside the polygon or on its edge.
- "Nearest ground outside" is found against the region's polygon and the other zones', fields', and footprints' polygons, never by sampling the ground.
- Clearing work is ordinary work through the task system, claimed and worked like any other.

## Related documents

- [Building and construction](./building-construction.md): foundations, which clear their footprint.
- [Farming](./farming.md): fields, which wait for all their ground to be clear and keep groundcover for tilling.
- [Drawing system](./drawing-system.md): the shared tools regions are drawn with.
- [Wild plant spread](./wild-plant-spread.md): what grows back into cleared ground, and persistence.
- [Storage system](../../features/storage-system.md): where cleared produce goes.
- [Task claims: build-site clear](../../../technical/task-claims.md#build-site-clear): how a foundation's footprint is emptied in code.
