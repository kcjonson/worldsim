# Area clearing

Area clearing empties a drawn region of everything standing or lying on it, so the work the region was drawn for can start. It is one behaviour, shared by every system that designates ground: foundations, fields, dumping zones, and paths. Each sets a few parameters; none keeps its own copy of the behaviour, and a new system that designates ground uses it the same way.

## What it does

Everything in the region that isn't the ground itself is removed by colonists, through ordinary work picked by their [work priorities](../colonists/work-priorities.md): trees felled (Fell Trees), rocks broken out (Mine), wild plants harvested and pulled (Harvest Wild), and produce, items, and loose piles hauled away (Haul to Storage). Before the user commits a region, its config strip lists what will be cleared as counts (`Clears 3 trees, 12 berry bushes, 2 rocks`), and while clearing goes on, the user's object shows the clear work outstanding.

Whatever moves out of the region leaves it for good. Cleared ground stays cleared: the change is kept with the rest of play's changes to wild flora, and wild flora regenerated from the world seed is never placed inside a field or a foundation again ([Wild plant spread](./wild-plant-spread.md)).

Plants fall in two classes. Groundcover is every asset with role Groundcover (grasses and low cover), and the Groundcover parameter keeps or bares it. Every other wild plant, wild crop stands included, is harvested first if it has ripe yield, then removed.

When a region grows (Add), the new ground is cleared by the same parameters. When it shrinks, ground taken out of it drops out of the clear, and anything not yet removed there stays where it is.

## Parameters

| Parameter | What it sets |
|-----------|--------------|
| Region | The polygon to clear, with holes where the user allows them. Things in a hole are outside the region and are left alone |
| Release | When cleared ground is handed to the user's next work: the whole region at once, once every part is clear, or by position, any part of the region with nothing left standing on it as soon as it is clear, so the next work starts on cleared ground while clearing goes on elsewhere. Released ground is ground; the user's own work cuts its jobs over it |
| Groundcover | Bared: groundcover is removed with nothing to show for it when the user's work starts on that ground. Left: groundcover stays for the user's own work to deal with |
| Yield | What happens to what the clearing produces and finds (below) |
| Kept | What the clear spares. Every user keeps nothing |

### Yield

One policy, used by every user:

- A plant with ripe yield is harvested before it is removed: berries in fruit, and seed in its season where the colony knows how to gather it. A felled tree gives its wood, a broken rock its stone.
- Produce, wood, and stone are hauled by storage, the way any harvest is.
- Items and loose things that storage doesn't take are hauled out to the nearest walkable ground outside the region and outside any other zone, field, or foundation footprint. Nothing is ever dropped into one of the region's holes.

## Users

| User | Region | Release | Groundcover | Kept |
|------|--------|---------|-------------|------|
| Foundation | Its footprint | Whole region: material hauling and building wait until the footprint is clear | Bared, as construction starts | Nothing |
| Field | Its polygon, holes included | By position: tilling strips are cut over released ground, so tilling starts while clearing goes on | Left: tilling turns it under | Nothing, wild plants of the field's own crop included |
| Dumping zone | Its polygon | By position: dumping starts on cleared ground | Left | Nothing |
| Path | Its polygon | By position | Bared | Nothing |

[Building and construction](./building-construction.md#obstacles-auto-clear) and [Farming](./farming.md#clearing) give each user's reasons. A player who wants to keep a particular plant or thing subtracts it from the region.

## Requirements

The region is the user's polygon.

- A thing is in the region when its position is inside the polygon or on its edge, and outside every hole.
- "Nearest ground outside" is found against the region's polygon and the other zones', fields', and footprints' polygons, never by sampling the ground.
- Clearing work is ordinary work through the task system, claimed and worked like any other.

## Related documents

- [Building and construction](./building-construction.md): foundations, which clear their footprint.
- [Farming](./farming.md): fields, which release cleared ground by position and keep groundcover for tilling.
- [Area drawing](./area-drawing.md): the shared tools regions are drawn with.
- [Wild plant spread](./wild-plant-spread.md): persistence of cleared ground, and what grows back.
- [Storage system](../../features/storage-system.md): where cleared produce goes.
- [Task claims: build-site clear](../../../technical/task-claims.md#build-site-clear): how a foundation's footprint is emptied in code.
