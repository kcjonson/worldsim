# 2026-12-23 - Work rows: open work, hours done, and why a row isn't moving

## Summary

For each row of the work table the sim now knows how much work is open, how many colonist-hours went into it over the last game day, how many colonists may do it, how many of those are idle, and why it isn't moving when nobody has touched it for two game hours. `/api/state?what=work-rows` returns all of it, and nothing on screen has changed. This is WOR-1452.

## Details

- `libs/sim/ecs/WorkRowStats.h` counts the open work from the goals, since a forbidden row makes no options. A mark's goal already says whether anyone has seen the thing, so the marks themselves aren't read.
- Goods are a pool. A pile two containers would both take is one task, not two, and a craft or a build takes from the pool before storage does. The plan had one task per container and kind of goods.
- Storage follows the rules of [the minimum it is refilled to](./2026-12-22-storage-minimum-restocks.md), through the functions a decision reads them by. A craft or a site counts all a container holds, its minimum included, so a bench beside a box holding exactly its minimum isn't missing anything. The containers are dealt stock by `destinationRank`: what each is short of its minimum first, from any other's surplus, then what else they take from the levels below them. Dealt in the order they were built, as at first, a pile could go to an old box while a tree was counted for the short one that would really get it.
- `WorkHistorySystem` samples each colonist's row once a game minute, recounts the open work every half hour, and otherwise counts only when the table is asked for. One count of 3,000 marks and 40 containers reads 3,040 goals and the 40 containers, and asks 30 of those for room, since the test has 30 loose things to bring.
- Hours are kept per row for the colony, in 24 hourly buckets. When a colonist last did a row is kept on the colonist, so it goes when he does.
- Goods in hand are the work of whoever holds them, under the row his task was picked by, so a feller carrying in his Wood doesn't open a haul nobody is on. `SuspendedWork` keeps that row while he sees to a need.
- Idle means out of work (`isIdle`). A colonist with nothing to do almost always wanders, so one whose card reads "Wandering" for want of work counts, and a drafted one, whose card reads "Idle", doesn't; nor does one picking his next meal, or one with a need he can't meet. The first cut counted the cards that read "Idle", which came to nobody in a colony with nothing to do. The card keeps its own test, `standsIdle`.
- Three reasons joined the four in the design: not ready yet (ground to clear first, a wall whose door has to come down before it, inputs still in storage, fruit to ripen), no room, and nobody allowed has seen it.
- Seen is read from the allowed colonists' memories, and reach from the routes that failed. A decision that finds no source and one that finds no way there record the same status, so it counts as no way only when it names a place. A colonist who was out of work and still wasn't offered a thing he has seen counts as having no way to it, which takes in what is past the distance he will walk for work.
- An input is missing only when stock and goods on the way leave some of it short. With forty Sticks in a box and hauling off, a craft is not ready and the hauling row says nobody is allowed.
- Each colonist's options are indexed once per table and his tools asked about once per definition, so 3,000 marks are 3,000 lookups for each colonist allowed them.
- Everything here is keyed by row index, so `setEntries` forgets it all. A task under way was picked under the old rows, and it isn't counted until he picks another.

## Related Documentation

- [Work priorities](../../design/game-systems/colonists/work-priorities.md#row-headings-demand-and-supply)
- [Queries and chains](../../technical/queries-and-chains.md#the-work-tables-rows)
- [Scenario 43](../../testing/scenarios/43-work-priorities.md)

## Next Steps

The table's screen.
