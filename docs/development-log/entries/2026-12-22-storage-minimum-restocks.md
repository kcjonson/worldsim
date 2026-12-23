# 2026-12-22 - A storage minimum is refilled to, not held back

## Summary

A storage container's minimum used to keep goods away from crafts and construction sites, so a box holding exactly its minimum of Wood left a site beside it waiting. It is now the level the colony refills the container to. Crafts and sites take what they need down to nothing, and until the container is filled up again it ranks one priority level higher, both for the order of the work and for which containers it may pull from. This is WOR-1580.

## Details

- `ecs::leavesMinimum` (`ColonyStock.h`) is the one function that says whether a take leaves the minimum. It asks what the goods are for: only a pull into another storage container does, or two would empty each other for ever. The decision's queries, the walk's checks, the withdraw, a bumped colonist's claim, and the crafting dialog all go through it or through `collectColonyStock`.
- `ecs::destinationRank` (`StorageConfiguration.h`) is the one place a storage container's level goes up by one while it is short of its minimum. The score of hauling, carrying in, pulling, and cutting reads it, and so do the pull's `below_destination` fact, at the decision and as he walks, and the storage dialog's source line. A score raised on its own would leave a box short beside a full one of the same level, which is the ordinary setup, since Medium is the default. The score stays inside its rung, so it never beats a craft, a site, or a need.
- A pull from an equal container is an ordinary full load, not the shortage alone, or a bench drawing two at a time would cost a trip for every two. Goods don't go round: the pull ends the taker's shortage, and the source keeps its own minimum, so no pull starts one. 200 random colonies (two to six storage containers with random levels, minimums, and maximums, up to three stations drawing on them, one to four colonists) all came to rest with nothing carried back. Capping every refill at the shortage took 380 pulls over the same 200, against 313.
- The one cap: while a storage container of a higher level still has room for the item, a refilling load is the shortage alone (`higherStorageTakes`). A Low box with a minimum of 3 used to take 40 Stone and have 37 hauled out again by a Medium one.
- Pulls serve only a rule that names the item, as before. A category rule's minimum is filled from loose goods.
- Goods others are bringing count toward the minimum, so a container about to reach it draws nobody else. A colonist's own goods don't, and work begun with the bump keeps it until it ends (`ChainGoal::refills`), so he doesn't turn back as the container reaches its minimum.
- A category rule's minimum counts for each item it governs, as it already did for a pull. Cuts still open only for a rule that names the item.

## Related Documentation

- [Storage system](../../design/features/storage-system.md)
- [Queries and chains, the haul](../../technical/queries-and-chains.md)
- [Priority config](../../design/game-systems/colonists/priority-config.md)
- [Scenario 24](../../testing/scenarios/24-pull-between-storage-containers.md), steps 9 to 13
