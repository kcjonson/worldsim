# 2026-12-23 - Work rows: open work, hours done, and why a row isn't moving

## Summary

For each row of the work table the sim now knows how much work is open, how many colonist-hours went into it over the last game day, how many colonists may do it, how many of those are idle, and why it isn't moving when nobody has touched it for two game hours. `/api/state?what=work-rows` returns all of it, and nothing on screen has changed. This is WOR-1452.

## Details

- `libs/sim/ecs/WorkRowStats.h` counts the open work from the goals, since a forbidden row makes no options. A mark's goal already says whether anyone has seen the thing, so the marks themselves aren't read.
- Goods are a pool. A pile two containers would both take is one task, not two, and a craft or a build takes from the pool before storage does. The plan had one task per container and kind of goods.
- `WorkHistorySystem` samples each colonist's row once a game minute, recounts the open work every half hour, and otherwise counts only when the table is asked for. One count of 3,000 marks and 40 containers reads 3,040 goals and the 40 containers, and asks 30 of those for room, since the test has 30 loose things to bring.
- Hours are kept per row for the colony, in 24 hourly buckets. When a colonist last did a row is kept on the colonist, so it goes when he does.
- Idle is `isIdle`, and the roster card reads "Idle" from it. A colonist who finds nothing to do almost always wanders, and his card says so, so the idle count is close to zero in a colony with nothing to do. `foundNoWork` covers the wanderer too, and it is what the view's `noWork` and the reach check go by.
- A fifth reason joined the four in the design, not ready yet: ground to clear first, a wall whose door has to come down before it, fruit to ripen. Without it such a row said everyone was busy.
- Whether anyone can reach a marked thing is read from the routes that failed. For other work it is read from each colonist's last decision, where "no way to it" and "no source known" are one status, so a row can say unreachable when the decision knew of no source.
- Everything here is keyed by row index, so `setEntries` forgets it all. A task under way was picked under the old rows, and it isn't counted until he picks another.

## Related Documentation

- [Work priorities](../../design/game-systems/colonists/work-priorities.md#row-headings-demand-and-supply)
- [Queries and chains](../../technical/queries-and-chains.md#the-work-tables-rows)
- [Scenario 43](../../testing/scenarios/43-work-priorities.md)

## Next Steps

The table's screen.
