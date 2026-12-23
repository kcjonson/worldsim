# 2026-12-22 - Finish buildings: turned shapes, clean joins, and rooms that read as indoors

## Summary

The epic "WOR-740, Finish buildings" is closed. A rectangular building can be drawn at any angle, its walls join cleanly, a wall whose joins couldn't be drawn is refused, and a closed room is a step darker than the ground outside it. The drawing tools and the room shade have entries of their own; this one covers the joins and says where the rest is.

## Details

**Drawing at an angle (WOR-741).** The Rectangle and Freeform tools, the guides, common lengths, and the key guide: see the entry of 2026-11-17. The pointer resting on what was just placed no longer reads as a refusal (PR 501), and Drawing Settings has the Basic, Freeform, and Freeform with helpers presets (PR 553).

**Wall joins (WOR-742 and what it uncovered).**

- Bands and junctions meet under one outline per building, with no seams at the corners (PR 395). A wall chain closes on its own first point (PR 416).
- A door keeps its margin from the drawn corner, not from the vertex under it (PR 411).
- Two thicknesses meeting a few degrees off straight are drawn as a step (PR 395), short walls included (PR 417), where the miter used to get their whole connected group rejected. The retry behind that could run forever on one chain of short walls (PR 419), and is kept to joins within 20 degrees of straight (PR 420).
- Nav resolves each connected group of walls alone, so one that can't be drawn no longer takes the junctions off every other building (PR 418).
- A wall that would leave no room for its joins is refused as it is drawn, with a reason that names what ran out (PR 804). Before, it was taken, and the building turned to bare lines with its doors sealed: 504 of 3,000 random layouts drawn through the validator did that, and none of them do now. A partition nearly opposite another, closer than the joins take, is refused too, which is the price of the rule.

**Blueprints (WOR-1288).** Foundations, walls, doors, and windows read one shared blueprint style (PR 798). Unbuilt doors and windows were already blue wireframes by then.

**Closed rooms (WOR-743).** See the entry of the same date (PR 802).

Material texture left this epic early for WOR-507 (work-driven procedural construction visuals), since that will replace the wall drawing it would live in.

## Related Documentation

- [Building and construction](../../design/game-systems/world/building-construction.md)
- [Building and construction architecture](../../technical/building-construction-architecture.md)
- [2026-11-17 - Drawing tools redesign](./2026-11-17-drawing-tools-redesign.md)
- [2026-12-22 - Closed rooms are a step darker](./2026-12-22-enclosed-room-shade.md)

## Next Steps

WOR-1544: removing walls can still leave joins that can't be drawn, so the building shows as bare lines (5 of 14,982 removals in PR 804's sweep; its doors now stay open). And while a building is part built, a corner can reach into a door placed against the finished shape. A dark room with no light in it waits for the Lighting epic (WOR-760).
