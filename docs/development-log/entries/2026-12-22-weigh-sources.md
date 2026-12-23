# 2026-12-22 - Colonists weigh a source by the whole trip

## Summary

A colonist who needs goods used to take any known pile or stored supply before cutting anything, so he would cross the map for one Stick with a bush beside him. He now picks the source whose whole trip costs him least: the walk there, the pickup or the cutting, and the walk to where the goods are wanted. Goods already harvested count a fifth less, so they win a close call. This is WOR-1570, "Weigh walk and work time across sources".

## Details

- `libs/sim/queries/SupplyTrip.h` is the one cost, in game seconds. The source queries read it as the fact `trip_seconds`, and the decision compares cuts, piles, and stored goods for the same goal with the same function, per unit.
- A source that holds too little is charged for the walks to the others he'd need. A scattered stone nobody has counted holds one, and he claims that one, so a second colonist goes for the next. A plant holds the mean of its pool, as the decision has no view of what is left in a given bush.
- The lean is `<HarvestedLean><share>` in `priority-tuning.xml`, 0.2.
- The old ranks (a known pile over a further cut, a fresh cut demoted while a pile was known) are gone. What is left is the chosen carry-in, the source that tops up his trip, everything else, then the sources another one beats.
- A player's mark is worth its 9,000 seconds against a pile too, not only against another tree.
- With goods in hand he adds more only if the detour costs no more per unit than coming back for it. A first pickup that leaves him short asks that at once. It used to wait for the next periodic decision, so whether he went on to a second box or walked in with one Stick hung on the timing.
- While a storage container's minimum is short, a pile is weighed for the shortfall as a cut is. It was weighed for all the room there was, so a pile 77 m off passed for cheaper than a bush 8 m off.
- That shortfall is never read as less than he has promised on the trip he is on. It is net of the others' claims, so two colonists filling one box kept repricing each other's trips and swapped sources at every decision. A cut he isn't on is the exception: weighed for a pile's promise it lured him off the pile, then went away once the minimum was covered. Over 160 random layouts the times he turned back to a source he had left fell from 102 to 55. About half of those left are walks to a stone somebody else has already taken, which he can't know until he sees it.
- More from the pile or box he stands at is the trip's next leg, as a second cut of a bush is. When another colonist's delivery fell through while he walked, he used to take only what he had claimed and walk in short.
- The source he is walking to counts as 10 m nearer, so he doesn't turn round for one hardly cheaper.
- Goods more than 2 km off are no source.
- The entry loader took distance alone as what ends a query's search. It now accepts `trip_seconds` too, but only in the source query of work that takes from its source, since nothing else has a trip to cost.
- A bush with several cuts in it is now cut until his trip is full. He used to carry in one Stick at a time from it, as a second cut of the same plant read as the task he already had.

## Related Documentation

- [What a source costs](../../technical/queries-and-chains.md#what-a-source-costs)
- [Task claims, Batching](../../technical/task-claims.md#batching)
- [Scenario 29: Crafting dialog](../../testing/scenarios/29-crafting-dialog.md), steps 21 to 25

## Next Steps

Tools come through the same path next, so an axe in a box can be weighed the same way.
