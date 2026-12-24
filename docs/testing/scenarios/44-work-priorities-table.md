# Scenario 44: The work table

**Status:** ready  
**Last verified:** 2026-12-23 (RelWithDebInfo): 40 and 48 to 51 at the default size; before that 43 and 47; before that 44 to 46 with colonists fetching their tools; before that 42, and what changed in 30, 31, 33, and 36; steps 30 to 41 with the hovers, search, and filters in, with 3 and 12 colonists; before them steps 18 to 29, and 1, 4 to 10, 14, and 16 (sideways) again with the numbers in, with 3 and 12 colonists; the rest before the numbers, with 3, 12, and 24. By injected mouse and keys, `/api/ui/tree`, `/api/state`, and screenshots

The player sets who does what in one table: a row per kind of work, a column per colonist, Everyone first. See [Work priorities](../../design/game-systems/colonists/work-priorities.md).

---

## Steps

Launch `world-sim --scene=game --background --no-settings` (RelWithDebInfo) and resize its window to 1280 by 720, its smallest; the dev server is on 127.0.0.1:8081. Pause (`/api/dev/time?speed=0`). `/api/dev/colonist?n=1&name=Ann&at=<x,y>` and the same for Cid, on open ground by Bob. The crew lands east of the river and the places below are west of it, so in every fresh launch first teleport Bob across: `/api/dev/teleport?colonist=<bob>&to=-23,-29`. A cell is `cell_<row>_<colonist id>`, or `cell_<row>_everyone`. A step that opens the table expects `/api/ui/lint` to have nothing under `root/work_priorities`.

1. Press P: the table opens in Simple, a check in every cell, Everyone then the three colonists. Only the six top rows are listed. P again closes it. Open it, tick Show all work, and leave it ticked to step 17: every row is there, and the table keeps its size.
2. The bottom bar's Work opens it. Escape closes it.
3. Select Bob and press Priorities in his panel: it opens with his name marked. Close it, open his dossier, press Work Priorities: it opens over the dossier. Escape twice closes both. Deselect him. With the table open, press his head, then Work Priorities in his dossier: the dossier closes and no row goes.
4. Ann: click Hauling, Crafting, and Construction off. Each branch goes to crosses, and Everyone shows `~` in those rows.
5. Bob: Food, Gathering, Crafting, Construction, and Supply off. His Hauling shows `~`, and Stock stays on.
6. Cid: Food, Gathering, Construction, and Hauling off, then Workbenches under Supply on. His Supply and Hauling show `~`. That is 13 clicks for the three.
7. Click the arrow beside Construction: its rows go, the rows above don't move, and the table keeps its size. Click it again: they're back.
8. Detailed: the checks are 5s, the crosses stay. Click Bob's Stock: X and 1 to 9 open under it. Press 1: Stock and the rows under it read 1, in green.
9. Click Bob's Stock, then Ann's Mine: the first strip closes and Ann's opens. Escape closes the strip and not the table.
10. With a cell focused, 3 sets it, X forbids it, and the arrows move to the next cell.
11. Simple, then Detailed: Bob's Stock is still 1.
12. The arrow by Ann's name, Copy to Bob: his column is hers. Copy to Everyone: every column is.
13. Click Bob's head: his dossier opens over the table. Arrows, X, and P do nothing to the table under it. Escape goes back to the table, and P closes it.
14. P again. Simple: set Everyone's Mine to a cross, then Cid's on, so Everyone shows `~` there. With the table open, `/api/dev/kill?colonist=<Cid's id>`: his column goes, the table keeps its size, and Everyone's Mine is a cross.
15. With the table open, add colonists until there are 24: a column each at the right, as Everyone's cells show, Mine a cross in each, and the table keeps its size. The right edge fades where there are more. Lint has nothing under `root/work_priorities` (the colonist list on the left runs over at 24).
16. Roll the wheel over the cells, the names, and the row labels: the rows move, the names stay. With Shift held, over each of the three: the columns move sideways with their names, the row labels stay, and an edge with more past it fades. (Injected, send a `move` there before the `scroll`, and `keydown,shift` and `keyup,shift` round it.) Click a cell now: that cell changes and no other. Lint as in step 15.
17. Close it, leave 12 colonists, and set Interface size to 120% (Menu, Settings): open it, and the rows scroll, as do the columns sideways. Again at 1920 by 1080, then set it back to 100%.

## The row's numbers

A fresh launch, 1280 by 720, set up and run as steps 19 to 22 of [scenario 43](./43-work-priorities.md) with the table open, needs kept up. `numbers_<row>` in `/api/ui/tree` holds what a row shows. Compare it with `/api/state?what=work-rows` with time stopped: `open`, `allowed`, and `idle` the same, `done` within 0.1 h.

18. Before anybody has a setting: the six top rows, and Gathering and Fell trees with 1 open once the box is short. Forbid Ann Hauling: that row and the rows under it are listed.
19. While they work, Done/day grows on Fell trees, then on Materials as Bob hauls. The header's idle count is the colonists with no work, and its hover names them. A row's Idle does the same for that row.
20. Tick, then untick Show all work: every row, then the short list, and the table keeps its size.
21. A row whose work ends stays while the table is open. Turn everything back on, close it, and open it five days later: the row has gone.
22. Give the box `min=300&max=400` and forbid everyone `fell_trees`. Two game hours on, Fell trees says NOBODY ALLOWED on a red badge, and Gathering, its Allowed over 0, "Fell trees: not allowed" in red. The hover on either lists Bob, Ann, and Cid, each "Not allowed", and changes a line as you forbid or allow one with it open (`/api/dev/work-priority`). Pause and turn Everyone's Fell trees on: neither row says that nobody can reach it.
23. A fresh launch set up as above but with no axe: two hours on, Fell trees says "Missing Axe" in orange, and Ann's line in the hover "Has no Axe".
24. Pause: the numbers stand still, and `columnsDrawn` with them. At 1x it goes up only on the rows whose numbers changed.
25. Scroll the cells sideways with 12 colonists: the labels, the numbers, and their heads stay, and the left edge fades beside Status.
26. With 12 colonists, Tab along the heads and into the cells, and back with Shift: each focus ring is whole on all four sides and under no fade, and on the first colonist's head or Everyone's cell the columns are at the start with no fade at the left.
27. Rest on the status of a row missing three things, with a colonist called Bartholomew Blackwood: one line a colonist, his name and his reason side by side, all of it in the bubble.
28. A row left two hours with an idle colonist who can't do it and one who could at other work reads "Those who could are busy".
29. `/api/ui/lint` is `"count":0` with 3 and with 12 colonists, at 1280 by 720, 1920 by 1080, and the default size, each at 100% and 120% interface size. Nothing is cut off, and at 1280 by 720 eleven of the 12 columns are whole.

## Hovers, search, and filters

A fresh launch, 1280 by 720, time stopped: Ann at -20,-28 and Cid at -13,-27 beside Bob, a StorageBox at -16,-28 with `item=Wood&min=60&max=100`, and nobody with an axe. Needs kept up.

30. Forbid Bob all six top rows in the table, then let six game hours go by. Rest on Bob's head: "Idle: nothing allowed within reach"; on Ann's and Cid's: "Idle: has no Axe". Rest on the Fell trees cells: all three dimmed, "Last done Never", "Tool Axe, has none", "Skill Farming 3, Harvesting 0", and "Why not", "Not allowed" for Bob and "Has no Axe" for the other two. The hover over a dimmed cell is as solid as any.
31. Rest on Cid's Gathering: no tool and no skill in it, as its rows differ, and "Why not", "Fell trees: has no Axe"; on Bob's, "Not allowed". Everyone's cells say only what a newcomer starts with (steps 48 to 51).
32. Rest on Cid's Fell trees and give him an axe (`/api/dev/give` at his spot): as time runs his cell is no longer dimmed and the open hover says "has one", then "Last done Now". Ann's stays dimmed. His head says "Harvesting".
33. Move the pointer over a label, a number, and a cell: that whole row is faintly marked, a forbidden cell in it too, and no other is.
34. Click the search field and type `Supply1`: the table stays open, no setting changes, and it says "Nothing found". Escape clears it, with the rows and the folds as before.
35. Type `work`: Crafting, Woodworking, Hauling, Supply, Workbenches, Workbench, though nothing is going on in them. Escape twice clears it and closes the table. P opens it with no search.
36. Fold Gathering. Filter: check Rows with open work, then Ann. The menu stays open; the table has Gathering, Fell trees, and the columns Everyone and Ann. Check Rows changed from the default too: Nothing found. The button has a coloured border and is cut short, and resting on it once the menu is shut has all of it. Uncheck both kinds of rows: Gathering is folded again.
37. Escape closes the menu, and again the table. Open it: every column, no filter.
38. Filter to Ann and Cid, "2 colonists", then `/api/dev/kill` Ann: "Cid", and his column. A colonist who joins doesn't show until he is checked.
39. Detailed: click a cell and leave the pointer there. The strip opens and no hover over it.
40. With the table shut, forbid Bob `hauling` (`/api/dev/work-priority`), kill the others, and `/api/dev/colonist?at=-20,-28&name=Dee`: `what=work-priorities` has Dee's `hauling` on (5), as Everyone was never set, though Bob's is all there was.
41. With 3 and with 12 colonists, at 1280 by 720 and 1920 by 1080, each at 100% and 120%: the tool row is whole with its gaps even, the filter menu's list scrolls past nine, and lint has nothing under `root/work_priorities` with the menu open, with text in the search, and with a hover open.
42. With 13 colonists, open the filter menu and go down by the arrow keys to the twelfth. `/api/dev/colonist` one more, then `/api/dev/kill` one above him: the menu stays open with the one added and the dead one gone, and the twelfth keeps the focus ring and his place on the screen. Kill him: the next has the ring. The menu for copying a column closes as somebody joins.
43. On a fresh launch, open the table with its six rows and leave the pointer on Everyone's Recreation. Give the box goals for Wood, Stick, and Berry (`/api/dev/storage`) and let time run: rows join above, Recreation stays under the pointer, and a click turns it off and no other. Move the pointer below the last row, and onto the scrollbar: no row moves. In Detailed, click its cell and then the level it already has, and again by its digit: the levels close, and no row moves. Move the pointer out of the table, onto the heads or the tool row: it scrolls back to its top row, with nothing below the last but what its least height leaves.
44. As in step 30, with the time stopped after the six hours, only Ann allowed Fell trees, and one tree marked. Put an axe on a Shelf (`/api/dev/give?where=storage`): she goes for it, her Fell trees cell is no longer dimmed, and its hover says "Axe, could get one". The same with one lying where she sees it instead. Neither hover says where it is. Once she has it: "Axe, has one".
45. With Ann and Eve both allowed and idle for want of an axe, drop one beside them: one goes for it and "could get one"; the other's cell stays dimmed with "Axe, has none", and her head says "Idle: has no Axe". It stays so once the first holds it, or if it is given to somebody who may not fell.
46. Six hours without an axe again, then one dropped far from Ann beside a colonist who only hauls. While he carries it to the Shelf, "Axe, could get one" is his (never "has one"), Ann's is "Axe, has none" with "Why not", "Has no Axe", her head says "Idle: has no Axe", and the row "Missing Axe".
47. On a fresh launch with nobody holding an axe, allow Ann only Clear site and Bob nothing. Order a wood foundation over a spawned `Flora_TreeOak` (-16,-14) and let six hours go by: "Idle: has no Axe" on her head, and "Has no Axe" on her Clear site. Order one over a `Basalt` (15,-3) and an oak (16.2,-2) on the far bank: no change while nobody has seen them, as they aren't open work. `/api/dev/teleport` her to 22,-3 for a second and back to -14,-10: once she wanders again her Clear site says "Has no Axe" still, and her head "Idle: nothing allowed within reach".

## What a newcomer starts with

A fresh launch, time stopped, Ann and Cid beside Bob as above. The table is set by clicks.

48. In Simple, leave each one job: Ann Gathering, Bob Hauling, Cid Crafting, with Food and Construction and the other two jobs off. Everyone shows a cross in Food and Construction and `~` in the three jobs. Rest on Everyone's Construction: "Everyone: Construction", "A newcomer", "Starts with it on". On its Recreation: no hover.
49. `/api/dev/colonist?at=-16,-24&name=Dee`: all her cells are checks, and Everyone's Food and Construction go to `~`.
50. Click Everyone's Construction twice, on and then off: a cross in every column, and its hover is gone. Turn Ann's on: Everyone shows `~`, and its hover says "Starts with it off". `/api/dev/colonist?at=-14,-24&name=Eve`: her Construction is a cross and the rest checks.
51. Detailed: rest on Everyone's Food: "Starts with it at 5". Pick 5 in it: every column is 5, and the hover is gone. `/api/dev/kill` them all: Everyone's Construction is a cross and the rest 5, with no hover on any.
