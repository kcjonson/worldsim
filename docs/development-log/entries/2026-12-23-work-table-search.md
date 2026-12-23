# 2026-12-23 - Hovers, search, and filters in the work table

## Summary

The last part of the work table (WOR-240). A cell's hover says when that colonist last did the work, the tool and the skill it takes, and why he isn't at it; his head's says why he is idle. A search and a filter narrow the table, a cell he has no tool for is dimmed, and the row under the pointer is marked.

## Details

- `WorkPrioritiesModel` holds the rules as before, and is tested without a window. `WorkFilterMenu` is the one new piece of screen: the kit's menu is of items that close it, and a filter is checked several at a time.
- `ecs::workRowNeeds` lists the tools and the skills the work of each row takes, from the work entries and the harvestables. The table reads it once, as the game scene is built after the config has loaded. An empty name in either stands for work that needs none, so "all of it takes an axe" and "some of it does" can be told apart.
- What a cell and its hover say of a tool is `ObtainableTools`' answer, as the row's status is: he has one of his own, he could get one off the ground or out of storage, or he has none. One that others are getting each there is of has none, since the reason beside it says "Has no Axe". It is read once a reading for each colonist and type of tool, and a cell only looks it up. A cell's or a head's hover reads the numbers as it opens, as a status' did, so its lines are of one moment.
- The skill in a cell and the skill work is scored with parted ways in the table: it took the entry's own name or the action's, and the decision had its own copy of the rule. Both now ask `ecs::scoredSkillOf`. What colonists choose is unchanged. Mine still has two answers in it, Farming for a rock cut toward a goal and Harvesting for a marked one, since the entries say so; the hover names both.
- `joinColony` settles Everyone's column before a newcomer copies it. The table did that only while it was open, so one who joined after a death got the setting from before it, though all those left agreed on another. The settling moved from the model to `ecs::settleWorkPriorities`.
- A search has folds of its own, all open as it starts, so the player's come back untouched. A filter of rows shares them.
- Rows that join by a reading of the numbers used to push the rest down, 96 px at once in one play-through, and a click landed on another row. `HeldPlace` measures a row before the change and scrolls by as much as it moved. A table with fewer rows than it has room for has nothing to scroll, so it gets a bottom margin for that, given up as the player scrolls back or as the pointer leaves the table. It goes by where the pointer is, and not by what is hovered: nothing is under the last row, nor as a row's levels close under the pointer. The filter menu's list uses the same.
- `WorkHistorySystem::stallsOf` gives what keeps one colonist from each row, from one count. A group's hover names its rows from it. An idle colonist's head asks `onlyToolsMissingFor` instead, which goes over every piece of open work: a row's reason is the first of its pieces', so Clear site with a tree and a rock out of reach read as a missing axe alone.
- A `Rectangle` with no background colour is white. The rows' lines became rectangles to be marked, passed every test and lint, and drew the table as white bars; the first screenshot showed it. The test now looks at the colour that would be drawn.
- An overlay takes its opener's opacity. Dimming the cell dimmed its hover, so what the cell holds is given darker colours of the kit instead, and its fill less of its own.
- The mark of the row under the pointer was the background of the cells' line, which a forbidden cell's black covers. It is now a rectangle over the cells that takes no pointer.

## Related Documentation

- [Work priorities](../../design/game-systems/colonists/work-priorities.md#hovering-a-cell)
- [In-game, Work table](../../design/ui/screens/in-game.md#work-table)
- [Scenario 44](../../testing/scenarios/44-work-priorities-table.md)

## Next Steps

One skill for a marked thing and the same thing cut toward a goal is a change to what colonists choose, and is left to its own decision.
