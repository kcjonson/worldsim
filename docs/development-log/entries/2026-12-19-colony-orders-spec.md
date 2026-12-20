# 2026-12-19: Colony orders spec

## Summary

Specced marking particular trees, plants, rocks, and animals for the colony to chop, harvest, mine, or hunt, one at a time from the selection panel or many at once with an order tool. Design only; no code.

## Details

- New: `docs/design/game-systems/world/colony-orders.md`, `docs/technical/colony-orders.md`.
- Touched: design and technical INDEX rows, a pointer in `drawing-system.md` (the tools borrow Rectangle's gesture but aren't a drawing use), and the Orders menu list in `ui/screens/in-game.md`.
- Decisions from Kevin's answers:
  - A mark is colony work on `committed_work` with a bonus of about one priority step. It is not a `player_order` and names no colonist.
  - A goal that calls for wood takes marked trees first. With no demand, marks are still done by the ordinary ranking.
  - Bulk marking is a rectangle drag plus clicks, with Ctrl to unmark. No zone is left behind.
  - The generic marker is a screen-constant icon badge. An asset may draw its own mark: a `mark-<kind>` group in the SVG, or a `mark` global in Lua. Up close the asset's own mark replaces the badge, and far out the badge returns.
  - A harvest mark clears once the plant is picked.
  - Basic hunting is in scope: the first wild animal, a hunt action, and a carcass. Butchering is left out.
  - Area clearing works through marks owned by the region, and clear_site goes. A foundation is a keep-clear area until building starts, which marks whatever arrives. After that the floor is the barrier.
- Code check (2026-12-19): the footprint is scanned only while Clearing and once at materials-complete, so an arrival during AwaitingMaterials is caught late and one during UnderConstruction never. Nothing grows back today because spread is not built.
- Decisions made in writing the spec:
  - The mark bonus is a score term rather than a rung of its own, so the priorities table can still trade marks against builds.
  - The harvestable capability names its order kind, which is also how a harvest finds its priority row.

## Related Documentation

- [Colony orders](../../design/game-systems/world/colony-orders.md)
- [Colony orders, technical](../../technical/colony-orders.md)
- [Work priorities](../../design/game-systems/colonists/work-priorities.md)
