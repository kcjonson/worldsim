# 2026-12-23 - The work table's numbers

## Summary

Each row of the work table now says how much of that work is open, how much was done over the last game day, how the backlog has gone, who may do it, how many of those are idle, and why it isn't moving. Rows with nothing going on are hidden unless Show all work is ticked. The numbers are the ones `WorkHistorySystem` already kept (WOR-1452); this is the screen for them, part of WOR-240.

## Details

- `WorkPrioritiesModel` holds the rules: which rows are listed, the words and the tone of a status, the trend, and when to read again. `WorkRowNumbers` and `WorkSparkline` draw.
- A reading is one `WorkHistorySystem::table()`, a full count. The model takes one a game minute, the pace the history itself is sampled at, and never more than one a real second: at 10x a game minute is a tenth of a second. A setting is read at once. Paused or shut, it reads nothing.
- Each row compares a reading with what it shows and touches only the columns that differ. `/api/ui/tree` counts them as `columnsDrawn`. In the game with three colonists at work, 20 seconds took 21 readings and 13 columns drawn at 1x, and 20 readings and 65 columns at 10x.
- A row with nothing open in five days has no trend rather than a flat line of zeros, which would have been drawn again every three hours on every row as it grew.
- The numbers are pinned beside the labels. Scrolled with the cells, they would have pushed a row's status off the screen just when a player reached for the cell that fixes it.
- The top rows are always listed. By the rule alone a first day showed an empty table.
- Rows are only added while the table is open. A tree felled would otherwise take its row from under the pointer.
- The hover on a status asks `WorkHistorySystem::stallsByColonist`, new here: the same reasons, judged as if the colony were only him (a tool lying loose or in storage counts for him, one somebody else holds does not). It counts afresh, so it runs when the hover opens, which reads the table again with it, and at each reading while it stays open.
- A decision records the rows that were off for the colonist (`DecisionTrace::rowsOff`). With no work he was offered all he could reach, so silence on a goal means no way there, but a decision never offers forbidden work: a row just allowed read "Nobody can reach it" until he decided again. Silence counts only while the rows off are still the same.
- The heads and the cells are clipped where they scroll, so the first and last of each stand in by the focus ring's reach, and moving by the keys brings the column and row beside the focused one into view, clear of the fades.

## Related Documentation

- [Work priorities](../../design/game-systems/colonists/work-priorities.md#row-headings-demand-and-supply)
- [In-game, Work table](../../design/ui/screens/in-game.md#work-table)
- [Scenario 44](../../testing/scenarios/44-work-priorities-table.md)

## Next Steps

Hovers on the cells, search and the other filters, and the reason on an idle colonist's own head.
