# 2026-12-22 - The work table's rows

## Summary

The nine flat work categories are gone. In their place is one tree of rows, the ones the player's priorities table will show, and every piece of colony work falls under exactly one of them. Nothing reads a row in play yet: no score, no forbid, no table. This is WOR-1450, "Work tree as data", with WOR-1449 (`canDisable` deleted) in it.

## Details

- `assets/config/work/tree.xml` replaces `categories.xml`. A `<row>` nests to any depth and says what falls under it with `<match>` elements; a mod's file adds one under any other with `parent`.
- `libs/assets/assets/WorkRows.h` finds a task's row and `libs/sim/ecs/GoalWorkRow.h` reads the task from a goal. `EvaluatedOption::row` replaces `category`, and a task keeps the row it was picked under.
- Of two matches that fit, the one naming the narrower thing wins, in the order recipe, station, item, skill, root, item category, cut. The plan had root first. That way a mod's row for its own station that left the root out would have lost to the shipped row for all crafting, with no error to say why.
- A cut's row is by what is cut, whatever it is for. Cutting for a goal was under Hauling.
- A site's clear is matched by `root="build"`, so `<text root category>` and a mark's `row` are gone.
- The wooden furniture recipes name the Woodworking skill, as the axe did. Only the rows read a recipe's skill.

## Related Documentation

- [The work table's rows](../../technical/queries-and-chains.md#the-work-tables-rows)
- [Work priorities](../../design/game-systems/colonists/work-priorities.md)

## Next Steps

Each colonist's settings by row, then the forbid and the priority the decision reads.
