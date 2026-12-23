# 2026-12-22 - A storage minimum is refilled to, not held back

## Summary

A storage container's minimum used to keep goods away from crafts and construction sites, so a box holding exactly its minimum of Wood left a site beside it waiting. It is now the level the colony refills the container to. Crafts and sites take what they need down to nothing, and until the container is filled up again it ranks above every container that has its own minimum, both for the order of the work and for which containers it may pull from. This is WOR-1580.

## Details

- `ecs::leavesMinimum` (`ColonyStock.h`) is the one function that says whether a take leaves the minimum. It asks what the goods are for: only a pull into another storage container does, or two would empty each other for ever. The decision's queries, the walk's checks, the withdraw, a bumped colonist's claim, and the crafting dialog all go through it or through `collectColonyStock`.
- `ecs::destinationRank` (`StorageConfiguration.h`) is the one place a storage container goes above every level while it is short of its minimum: its level plus the number of levels. One level up, the first form of the rule, wasn't enough: a High box beside a Medium one short of 10 Wood got every log, and with the shortage never met the cutting for it never stopped. The score of hauling, carrying in, pulling, and cutting reads it, and so do the pull's `below_destination` fact, at the decision and as he walks, and the storage dialog's source line. A score raised on its own would leave a box short beside a full one of the same level, which is the ordinary setup, since Medium is the default. The score stays inside its rung, so it never beats a craft, a site, or a need.
- A pull from an equal container is an ordinary full load, not the shortage alone, or a bench drawing two at a time would cost a trip for every two. Goods don't go round: the pull ends the taker's shortage, and the source keeps its own minimum, so no pull starts one. In the first form, 200 random colonies (two to six storage containers with random levels, minimums, and maximums, up to three stations drawing on them, one to four colonists) all came to rest with nothing carried back. Capping every refill at the shortage took 380 pulls over the same 200, against 313. With the rule as it is now, 600 colonies whose rules stay put (150 seeds each walked or not, with levels evenly mixed, and with goods drawn out of the boxes) had nothing carried back, and no box took from a higher one without being short.
- A load out of a storage container of a higher level is the shortage alone, full as that one may be, since it has room for the rest again as soon as it gives.
- The other cap: while a storage container of a higher level would take the goods from where they lie, a refilling load is the shortage alone (`higherStorageTakes`). For loose goods and those in hand that is any that takes the item, for goods in storage one that names it. A default Storage Box takes by category and pulls nothing out of storage: counted there too, it turned one trip of 70 into twelve of 2, and left out for loose goods as well, a Low box with a minimum of 3 kept all 40 Stone of a pile. A Low box with a minimum of 3 used to take 40 Stone and have 37 hauled out again by a Medium one.
- A storage container is never its own source. The rank it gains while short stands above its own level, so a colonist walking to fill one that others had meanwhile filled turned round to take out of it.
- A colonist on a refill goes on weighing sources for what he promised, though another now brings all that was lacking. A full load can cover the whole shortage at once, and then the other's trip was weighed for all the container's room: two colonists swapped sources at every decision in one of 1,200 random layouts.
- Pulls serve only a rule that names the item, as before. A category rule's minimum is filled from loose goods.
- Goods others are bringing count toward the minimum, so a container about to reach it draws nobody else. A colonist's own goods don't, and work begun with the bump keeps it until it ends (`ChainGoal::refills`), so he doesn't turn back as the container reaches its minimum.
- A category rule's minimum counts for each item it governs, as it already did for a pull. Cuts still open only for a rule that names the item.

## Related Documentation

- [Storage system](../../design/features/storage-system.md)
- [Queries and chains, the haul](../../technical/queries-and-chains.md)
- [Priority config](../../design/game-systems/colonists/priority-config.md)
- [Scenario 24](../../testing/scenarios/24-pull-between-storage-containers.md), steps 9 to 14
