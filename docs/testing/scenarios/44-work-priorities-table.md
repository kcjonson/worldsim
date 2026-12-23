# Scenario 44: The work table

**Status:** ready  
**Last verified:** 2026-12-23 (RelWithDebInfo): steps 1 to 17, by injected mouse and keys, `/api/ui/tree`, `/api/state`, and screenshots, with 3, 12, and 24 colonists

The player sets who does what in one table: a row per kind of work, a column per colonist, Everyone first. See [Work priorities](../../design/game-systems/colonists/work-priorities.md).

---

## Steps

Launch `world-sim --scene=game --background --no-settings` (RelWithDebInfo) with a 1280 by 720 window; the dev server is on 127.0.0.1:8081. Pause (`/api/dev/time?speed=0`). `/api/dev/colonist?n=1&name=Ann&at=<x,y>` and the same for Cid, on open ground by Bob. A cell is `cell_<row>_<colonist id>`, or `cell_<row>_everyone`. A step that opens the table expects `/api/ui/lint` to be `"count":0`.

1. Press P: the table opens in Simple, a check in every cell, Everyone then the three colonists. P again closes it.
2. The bottom bar's Work opens it. Escape closes it.
3. Select Bob and press Priorities in his panel: it opens with his name marked. Close it, open his dossier, press Work Priorities: it opens over the dossier. Escape twice closes both. Deselect him.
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
14. P again. Simple: Everyone's Mine off, then Cid's on, so Everyone shows `~` there. With the table open, `/api/dev/kill?colonist=<Cid's id>`: his column goes, the table keeps its size, and Everyone's Mine is a cross.
15. With the table open, add colonists until there are 24: a column each at the right, as Everyone's cells show, Mine a cross in each, and the table keeps its size. The right edge fades where there are more.
16. Roll the wheel over the cells, the names, and the row labels: the rows move, the names stay. With Shift held, over each of the three: the columns move sideways with their names, the row labels stay, and an edge with more past it fades. (Injected, send a `move` there before the `scroll`, and `keydown,shift` and `keyup,shift` round it.) Click a cell now: that cell changes and no other.
17. Close it, leave 12 colonists, and set Interface size to 120% (Menu, Settings): open it, and every column shows and the rows scroll. Again at 1920 by 1080, then set it back to 100%.
