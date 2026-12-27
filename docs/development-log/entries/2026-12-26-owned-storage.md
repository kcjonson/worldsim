# 2026-12-26 - Owned things are hauled to storage

## Summary

Anybody hauls what a colonist owns, to that colonist's own storage container or to a shared one, and it stays theirs. This is WOR-1588. Before, an owned thing stayed where it lay.

## Details

- `bestStorageFor` and `storageFor` (`WhereItGoes.cpp`) pick the container, by level, distance, and a new OwnContainer weight in `priority-tuning.xml`. Haulers and a colonist putting clothes away both use them. The weight is in no job's score, so moving a shirt doesn't outrank stocking food.
- `mayPull` (`ColonyStock.cpp`) lets an owned thing go up only: to a shared container, then to its owner's own. So nothing is hauled back and forth.
- `StorageGoalSystem` lists the things to haul, and they are carried by id through the ordinary haul chains.
- Owned things count toward a container's minimum and maximum, and in its dialog. The Storage panel still lists shared goods only.
- An owner waits for a hauler who has their thing, a garment only if they could get to it. A container a hauler finds no way to is tried once, then not until a route finds one. A hauler called away sets it down at once.
- A colonist short of a slot parts with a spare tool, a second of the same type (`toolToPartWith`), but not one the player gave them or the one in use.

Not verified:

- Scenario 47 was played in full on 2026-12-26, and steps 24 and 26 again on 2026-12-27 after fixes. The changed steps of scenarios 46, 48, and 51 have not been run in the game.
- The cost of a decision with many owned things has not been timed.
- A spare making room for a tool that work takes is covered by unit tests alone, since the axe is the only tool in the game.

## Related Documentation

- [Ownership](../../design/game-systems/colonists/ownership.md)
- [Hauling what somebody owns](../../technical/queries-and-chains.md#hauling-what-somebody-owns)
- [Scenario 47](../../testing/scenarios/47-owners.md)

## Next Steps

Run the scenarios above. Parting with the only tool of its type, when no work calls for it, is not built.
