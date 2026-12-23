# 2026-12-22 - A storage minimum is refilled to, not held back

## Summary

A storage container's minimum used to keep goods away from crafts and construction sites, so a box holding exactly its minimum of Wood left a site beside it waiting. It is now the level the colony refills the container to. Crafts and sites take what they need down to nothing, and filling the container up again ranks one priority level above ordinary stocking. This is WOR-1580.

## Details

- `ecs::leavesMinimum` (`ColonyStock.h`) is the one function that says whether a take leaves the minimum. It asks what the goods are for: only a pull into another storage container does, or two would empty each other for ever. The decision's queries, the walk's checks, the withdraw, a bumped colonist's claim, and the crafting dialog all go through it or through `collectColonyStock`.
- `<StoragePriority><belowMinimum>` in `priority-tuning.xml`, 300, is added to work toward a storage container that is short of its minimum of the item: hauling a pile, carrying in, pulling, and cutting. It is a score inside the rung, so it never beats a craft, a site, or a need.
- Goods others are bringing count toward the minimum, so a container about to reach it draws nobody else. A colonist's own goods don't, and work begun with the bump keeps it until it ends (`ChainGoal::refills`), so he doesn't turn back as the container reaches its minimum.
- A category rule's minimum counts for each item it governs, as it already did for a pull. Cuts still open only for a rule that names the item.
- The decision's list of storage containers "above the minimum" had the same stamp as the full list when it came out empty. One query can now read either list, so the empty one has a stamp of its own.

## Related Documentation

- [Storage system](../../design/features/storage-system.md)
- [Queries and chains, the haul](../../technical/queries-and-chains.md)
- [Priority config](../../design/game-systems/colonists/priority-config.md)
- [Scenario 24](../../testing/scenarios/24-pull-between-storage-containers.md), steps 9 to 12
