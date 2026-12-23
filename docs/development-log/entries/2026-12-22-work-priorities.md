# 2026-12-22 - Work priorities in the sim

## Summary

The player's work table now decides what colonists do. Each colonist has a setting for every row, forbidden or 1 to 9, and Everyone's column writes them all and is what a newcomer starts with. There is no screen: the dev verb `work-priority` sets it and `/api/state?what=work-priorities` reads it. This is WOR-1451.

## Details

- `libs/sim/ecs/WorkPriorities.h` is the table. A colonist keeps the rows set in his column and what every row comes to; one the player never touched has no component, and the decision then does no priority work.
- Setting a row erases what was set under it. Clearing one keeps what is set under it and falls back to the nearest set row above.
- Forbidden work is not offered. A cut's row is by the plant, so its source query passes over the plants that are off, and the cut is refused up front only when every row it could fall under is off. Otherwise Gathering off would stop foraging, which is under Food.
- Work under way stops at the next decision, a half-cut tree included, as it already did when a mark is taken off. Goods claimed for a root, those of an earlier cut of the same trip included, and a crate in his arms, are still delivered.
- The registry keeps marks in groups by kind, thing, and whether a build site asked for them, so a decision walks only the marks whose row is on for him. A forest marked while his Fell trees is off costs nothing.
- The rows are named by index in the loaded config, so wiring another config forgets the table.
- A priority is 60 points a step in the score. Between a cut, a pile, and stored goods for one need, the same points come off the finished cost per unit as walking time, spread over the units of the largest trip compared; what a mark is worth is spread the same way. On his way to a source, a better number turns him to no other source of the same goods, or two colonists who would sooner cut trade a cut and a pile for good. The same goes for a pull between storage containers, which is chosen by score, since a storage container short of its minimum is filled from any other. Inside the sum they would have counted once for each source the trip needs, and spread over each trip's own units two rows on one number would have changed what he picks.
- Whether one more source is worth a stop before walking in stays a question of time alone.

## Related Documentation

- [Work priorities](../../design/game-systems/colonists/work-priorities.md)
- [Priority config](../../design/game-systems/colonists/priority-config.md#work-priority)
- [Scenario 43](../../testing/scenarios/43-work-priorities.md)

## Next Steps

Cutting without hauling, so a chopper leaves his logs for a hauler, and then the table's screen.
