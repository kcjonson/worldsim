# 2026-12-22 - Finish buildings: turned shapes, clean joins, and rooms that read as indoors

## Summary

The epic "WOR-740, Finish buildings" is closed. A rectangular building can be drawn at any angle, its walls join cleanly at every corner a player can draw, and a closed room is a step darker than the ground outside it. The drawing tools and the room shade have entries of their own; this one covers the joins and says where the rest is.

## Details

**Drawing at an angle (WOR-741).** The Rectangle and Freeform tools, the guides, common lengths, and the key guide: see the entry of 2026-11-17. The pointer resting on what was just placed no longer reads as a refusal (PR 501), and Drawing Settings has the Basic, Freeform, and Freeform with helpers presets (PR 553).

**Wall joins (WOR-742 and what it uncovered).**

- Bands, junctions, and one outline a building meet at every corner (PR 395). A wall chain closes on its own first point (PR 416).
- A door keeps its margin from the drawn corner, not from the vertex under it (PR 411).
- Two thicknesses meeting a few degrees off straight are drawn as a step, where the miter used to eat the wall (PRs 417, 419, and 420, the last two for a chain of short walls that never returned).
- Nav resolves each connected group of walls alone, so one that can't be drawn no longer takes the junctions off every other building (PR 418).
- A wall that would leave no room for its joins is refused as it is drawn, with a reason that names what ran out (PR 804). Before, it was taken, and the building turned to bare lines with its doors sealed: 504 of 3,000 random layouts did that, and none do now. A partition nearly opposite another, closer than the joins take, is refused too, which is the price of the rule.

**Blueprints (WOR-1288).** Doors and windows use the blueprint look walls and foundations have (PR 798).

**Closed rooms (WOR-743).** See the entry of the same date (PR 802).

Material texture left this epic early for WOR-507 (work-driven procedural construction visuals), since that replaces the wall drawing it would live in.

## Related Documentation

- [Building and construction](../../design/game-systems/world/building-construction.md)
- [Building and construction architecture](../../technical/building-construction-architecture.md)
- [2026-11-17 - Drawing tools redesign](./2026-11-17-drawing-tools-redesign.md)
- [2026-12-22 - Closed rooms are a step darker](./2026-12-22-enclosed-room-shade.md)

## Next Steps

WOR-1544: a door isn't judged again when the walls near it are removed or built in another order, which can leave its end partly in a corner. A dark room with no light in it waits for the Lighting epic (WOR-760).
