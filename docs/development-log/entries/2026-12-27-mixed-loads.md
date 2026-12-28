# 2026-12-27 - Loads of several kinds of goods

## Summary

A hauler with goods for a storage container now takes other kinds along for the same one, where that is the best thing to do next and lies near enough to his way in. All of it goes in at one visit. This is WOR-1862 part 2; part 1 was the hauling score. Before, he brought in one kind and came back for the next.

## Details

- A chain still works on one item. The one optional suspended record on a task is now a list, `Task::load`, one record an item, each with its own claims. Goods riding along and goods kept through a need are the same records.
- `ClaimExclusion` leaves out a colonist's claims by who he is, not by a list of task ids.
- Another kind joins under the limit more of the same has (WOR-1914), without the 150 for more of the same. He must be able to lift as much of a pile as he could with his load down, and what he fetches leaves the slots his other goods will fill.
- Choosing a carry-in chooses the delivery for the whole load. Each put ends its chain, and the next decision picks the next kind.
- Every load for storage is shared out at the put, one kind or several: what would score better in another container goes on there. Before, only a load for a minimum was.
- An armful stays in his arms while his other goods go in. Of his needs only a critical one stops it, between two puts too.
- What a trip could end for is weighed with the whole load down, not one kind of it.
- His task names the kinds he brings in: two by name, or the first and a count. The texts are `twoKinds` and `moreKinds` in `gathering.xml`, put together by `ecs::taskReason` when shown.
- Loads for a craft or a build site stay one kind, goods pulled out of storage are joined by nothing, and somebody's own things go one a trip.

`BM_LoadedHaulerDecision` has cases with one and two kinds more. Queries a decision: 820 with one kind (821.5 before), and 820 and 820.25 with one and two more.

Not verified:

- Steps 28 to 31 of scenario 50 have not been run in the game.
- The time a decision takes has not been measured.

## Related Documentation

- [Hauling priority](../../design/game-systems/colonists/hauling-priority.md)
- [A load of several kinds](../../technical/queries-and-chains.md#a-load-of-several-kinds)
- [Scenario 50](../../testing/scenarios/50-supply-chain.md)

## Next Steps

Rounds over several storage containers, and adding to goods pulled out of one, are not built.
