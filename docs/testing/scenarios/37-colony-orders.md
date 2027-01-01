# Scenario 37: Colony orders

**Status:** ready  
**Last verified:** 2026-12-25 on the round planet: wild animals steps 3-12, single order 1-10, forest of marks 1-6, mining 1-13,
asset-drawn mark 1-7, order tools 1-16, badges at far zoom 1-14; wild animals 1-2 off, hunting and the asset manager step not run;
2026-12-19, wild animals steps 1-6 and 8-12 pass; step 7 not run (WOR-1474); hunting steps 1-11 pass;
2026-12-20, mining steps 1-13 pass (Debug); badges at far zoom steps 1-3, 5 and 7 pass with lint 0 (RelWithDebInfo, 16 px badges); 4, 6 and 8-14 passed on an earlier build of the branch; order tools steps 8, 9 and 11 (injected Ctrl) pass (RelWithDebInfo, salal v0.45.1);
2026-12-20, hunting steps 1-12 and 14-15 pass with the Hunt tool and panel (RelWithDebInfo); step 13 not run (numbered as before the split)

Colony orders (epic WOR-1469). Spec: [colony-orders.md](../../design/game-systems/world/colony-orders.md),
technical: [colony-orders.md](../../technical/colony-orders.md). Each section is its own pass; later work adds its
sections here.

---

## Wild animals

The Red Deer is switched off for now: its `<herd>` rows are commented out in `RedDeer.xml`, so no wild animal lives in the world. With them on, it lives in temperate biomes: herds are put down when a chunk is first placed, and each
animal grazes about on the colonists' ground and can be selected. It doesn't attack, flee, or join the colony.

Launch `world-sim --scene=game --background --no-settings` (RelWithDebInfo); the dev server is on 127.0.0.1:8081.
Poll `/api/state?what=animals` until it answers 200. Read the colonist's `x`,`y` from `/api/state?what=colonists`.

1. (Off for now: wild animals are switched off on purpose, the code is kept.) `/api/state?what=animals`: several herds of Red Deer (`def` "RedDeer") across the loaded chunks.
2. (Off for now.) Read the far deer's `task`: those away from the colony read "Waiting for the area to settle" and stand still.
3. `/api/dev/spawn?def=RedDeer&at=<colonist x + 5>,<colonist y>&n=3`: ok with three entity ids.
4. Look at the colonist: three brown deer stand a few metres off him, side-on or end-on to their walk.
5. Wait half a minute and read `what=animals`: the three read "Grazing".
6. Read them again a little later: some have `walking` true and their places have moved a few metres.
7. Watch one walk: its legs step.
8. Pause the clock and click one of the three: it gets the selection outline.
9. Read the info panel: "Red Deer", "Status: Wild", "Activity: Grazing", and one button, "Hunt".
10. Click empty ground: the selection clears.
11. `/api/dev/spawn?def=RedDeer&at=0,-400`: a 400 refusing the spot (no meshed ground there).
12. Read `what=colonists`: the colonist goes on with his own needs and work, and no deer is listed.

---

## Hunting

Deer in sight are marked to hunt with the Hunt tool or the panel; a marked deer is followed and killed by a colonist who
has seen it, and leaves a carcass that storage hauls. The badge follows the deer while it is in sight and stays where it
was last seen while it is not.

Launch as for Wild animals. Read the colonist's `x`,`y` from `/api/state?what=colonists`. Drive the drag with
`/api/input` as in Order tools.

1. `/api/dev/spawn?def=RedDeer&at=<colonist x + 6>,<colonist y>&n=3`: ok with three entity ids.
2. `/api/dev/time?speed=3` and wait a few seconds: the colonist's sight reaches the deer.
3. Pause (`speed=0`): the deer stop.
4. Centre the camera between the deer (`/api/control?action=camera&x=<their middle x>&y=<their middle y>&zoom=2`): all three are on screen.
5. Open Orders in the bottom bar and pick Hunt: the Hunt tool is on.
6. Press on one side of the three deer and drag past the far side, holding the button: each deer shows a dashed badge in the hunt colour with a bow.
7. Read the label beside the pointer: "Hunt 3 deer".
8. Release: the badges turn solid over the deer.
9. Read `/api/state?what=marks`: three `hunt` marks, `def` "RedDeer", each with its deer's `animal` key and `entity`.
10. Press Esc: the tool is off.
11. Resume (`speed=3`) and take two screenshots a few seconds apart: each badge stays over its deer as the deer walks.
12. Read `what=colonists` until one's task reads "Hunting Red Deer": he walks to a deer, following it while he can see it.
13. While his action reads "Hunt", read `what=animals` twice: that deer's place doesn't change and it isn't walking.
14. Wait for the hunt to end (about 20 game minutes): that deer is gone from `what=animals`, and its mark and badge are gone.
15. Look where it stood: a carcass lies on the ground there.
16. Place a storage container (`/api/dev/spawn?def=StorageBox&at=<colonist x>,<colonist y + 3>`): a colonist carries the carcass to it.
17. Pause and click a marked deer: its panel has one button, "Cancel hunt".
18. Press Cancel hunt: the button reads "Hunt" and the deer's badge goes.
19. Press Hunt: the badge is back.
20. While he hunts a deer, press "Cancel hunt" in its panel: he stops, and the deer grazes on.
21. Pause and mark a deer in sight with the Hunt tool: its badge stands over it.
22. Move it out of every colonist's sight (`/api/dev/teleport?colonist=<its entity>&to=<colonist x + 60>,<colonist y>`): its badge stays where it was last seen, and nothing is drawn where it went.
23. Resume (`speed=3`) and take two screenshots a few seconds apart while `what=animals` shows it walking: the held badge doesn't move.
24. Pause and click the held badge with no tool on: the deer's panel opens, its Activity reads "Out of sight", it has one button, "Cancel hunt", and no selection outline is drawn anywhere.
25. Pick Cancel from Orders and click the held badge: the badge goes, and `what=marks` no longer lists that deer.
26. Spawn a deer 60 m from every colonist: no colonist sees it.
27. Mark it with `/api/dev/mark?kind=hunt&at=<its x>,<its y>` (out of sight, no tool or panel can) and run a second (`speed=1`, then `speed=0`): `what=marks` reads it `unseen`.
28. Look where it was marked: no badge is drawn there, since no colonist has seen it.
29. Wait a minute at `speed=3`: no one sets out to hunt it.
30. `/api/ui/lint`: count 0.

---

## Single order from the selection panel

A selected tree, bush, or rock shows one order button, its kind's name while unmarked and "Cancel <kind>" while the
player's mark is on it. A marked thing shows a round badge above its top with its kind's icon (axe, hand, pick): a plate
in the kind's colour while the mark can be worked, a dark plate with a coloured rim while it waits; the pointer over a
waiting badge reads why. A thing whose own art draws the mark (an Oak's sign) has no badge while it is at least 24 px
tall on screen; the next section checks that, so for these steps pick a tree that isn't an Oak, or zoom fully out.

Launch `world-sim --scene=game --background --no-settings` (RelWithDebInfo); the dev server is on 127.0.0.1:8081.

1. Click a tree near the colonist: the info panel names it and shows one button, "Chop".
2. Press Chop: the button reads "Cancel chop", and a round badge with an axe sits above the tree's top, readable as an axe at this zoom.
3. Read `/api/state?what=marks`: one mark, kind "chop", on that tree.
4. Zoom out and back in: the badge keeps its size on the screen and stays above the tree.
5. With no axe anywhere, point at the badge: its plate is dark with a tan rim and axe, and it reads "Needs: Axe".
6. Press Cancel chop: the button reads "Chop" again and the badge goes.
7. Read `what=marks`: no marks.
8. Click a berry bush: its button reads "Harvest". Spawn a rock beside the colonist
   (`/api/dev/spawn?def=MossyBoulder&at=<colonist x + 4>,<colonist y>`) and click it: its button reads "Mine".
9. Keep a marked tree selected and give the colonist an axe (`/api/dev/give?material=AxePrimitive&n=1&where=colonist`): its badge turns to the tan plate, and once the tree falls its panel closes.
10. Take the axe back by relaunching, mark a tree again, and spawn a Shelf he can see with an axe on it (`/api/dev/spawn?def=Shelf&at=<colonist x + 4>,<colonist y>`, `/api/dev/give?material=AxePrimitive&n=1&where=storage&at=<the same>`): the badge turns to the tan plate with the axe still on it, and he takes it and chops the tree.

---

## A forest of marks

A colonist picks the marked tree nearest him however many trees are marked.

Launch `world-sim --scene=game --background --no-settings` (RelWithDebInfo); the dev server is on 127.0.0.1:8081.

1. Mark every tree within 150 m of the landing (`/api/dev/mark?kind=chop&box=-150,-150;150,150`): `/api/state?what=marks` lists about 5000 chop marks.
2. Pause (`/api/dev/time?speed=0`) and read `what=marks` twice, a few seconds apart: `reads.waits` and `reads.goneChecks` are the same both times.
3. Resume (`speed=1`) and give the colonist an axe (`/api/dev/give?material=AxePrimitive&n=1&where=colonist`): `what=marks` reads every mark he has seen `ready` at once.
4. Watch him: he walks to the marked tree nearest him and chops it.
5. The tree falls: its mark is gone from `what=marks`.
6. Watch him again: he goes on to the marked tree nearest him then.

---

## Mining

A rock marked to be mined is broken up by a colonist who has seen it, and the stone it gives is hauled to storage. The
Quick Start landing (temperate deciduous forest) places no rock a mark takes, so the rocks here are spawned; a spawned
harvestable takes marks, from the panel and the order tools, as a placed one does. Mining needs no tool.

Launch `world-sim --scene=game --background --no-settings` (RelWithDebInfo); the dev server is on 127.0.0.1:8081.
Read the colonist's `x`,`y` from `/api/state?what=colonists`.

1. `/api/dev/spawn?def=MossyBoulder&at=<colonist x + 4>,<colonist y>`: ok with one entity id.
2. Pause the clock (`/api/dev/time?speed=0`) and click the boulder: the info panel reads "Mossy Boulder" with one button, "Mine".
3. Press Mine: the button reads "Cancel mine", and a round badge with a pick sits above the boulder.
4. `/api/state?what=marks`: one `mine` mark, `def` "MossyBoulder", state `ready` once the colonist has seen it.
5. `/api/ui/lint`: count 0.
6. Place a storage container (`/api/dev/spawn?def=StorageBox&at=<colonist x>,<colonist y + 3>`) and resume (`/api/dev/time?speed=3`).
7. Read `what=colonists` until one's task reads "Mining Mossy Boulder": he walks to it and works it.
8. Once he is done: the boulder is gone, its badge with it, and `what=marks` is empty.
9. The stone goes to the container: a colonist carries Small Stone to it (`/api/state?what=storage`, or look).
10. Spawn three boulders a few metres off (`/api/dev/spawn?def=MossyBoulder&at=<colonist x + 8>,<colonist y>&n=3&scatter=2`).
11. Open Orders in the bottom bar, pick Mine, and drag over them: each shows a dashed pick badge and the label reads
    "Mine 3 boulders". Release: `what=marks` lists three `mine` marks.
12. Click one of them with Mine still picked: its badge goes and `what=marks` lists two.
13. `/api/dev/mark?kind=mine&box=<colonist x + 4>,<colonist y - 4>;<colonist x + 12>,<colonist y + 4>&clear=1`: count 2.

---

## The asset-drawn mark

An Oak marked to be chopped wears a small "cut" sign on its trunk, at every zoom. While the tree is at least 24 px tall
on screen the sign stands in for the badge; smaller than that, the badge is drawn over it too. Same launch as above.

1. `/api/dev/mark?kind=chop&box=<colonist x - 40>,<colonist y - 40>;<colonist x + 40>,<colonist y + 40>`: ok with a count.
2. `/api/state?what=marks`: Flora_TreeOak entries among them; note one's `x`,`y`.
3. `/api/control?action=camera&x=<that x>&y=<that y>&zoom=8`: every marked oak in view has a tilted wooden plank with a red slash on its trunk and no round badge above it; marked trees of other kinds have their badge; trees outside the box have none.
4. With no axe anywhere, point at a marked oak's trunk: "Needs: Axe" shows beside where the badge would be, above the tree. With a build, drawing, or order tool picked, the same point shows no reason.
5. `/api/control?action=camera&x=<that x>&y=<that y>&zoom=0.25`: the marked oaks are badged again, counted into merged badges with the trees beside them (the signs are too small to make out).
6. Back to `zoom=8`: the oaks' badges go again. `/api/ui/lint` reads count 0 at both zooms (it covers the HUD; the badges and the hover reason are drawn outside the ui tree, so check them by eye).
7. `/api/dev/mark?clear=1`: the signs are gone from every tree.
8. Asset manager, select Flora_TreeOak, pick Chop above the preview: each variant wears the sign; Unmarked: none do.

---

## Order tools

The Orders menu in the bottom bar holds a tool for each mark kind (Chop, Harvest, Mine, Hunt) and
Cancel. A tool marks what a dragged rectangle holds, or the thing clicked; Ctrl unmarks; Esc or a right-click leaves it.

Launch `world-sim --scene=game --background --no-settings` (RelWithDebInfo); the dev server is on 127.0.0.1:8081.
Drive the drags with `/api/input` (`ev=down,x,y&ev=move,x,y`, then a screenshot, then `ev=up,x,y`). Hold Ctrl with
`ev=keydown,ctrl` before the press and let it go with `ev=keyup,ctrl` after the release; it stays held between requests.

1. Open Orders in the bottom bar: Chop, Harvest, Mine, Hunt, and Cancel, with no Haul.
2. Pick Chop.
3. Press beside a few trees and drag across them, holding the button: a thin rectangle follows the pointer.
4. Look at the trees in it: each shows a pale tan badge with a dashed rim and a dark axe, plainly not yet placed, an Oak too however close the camera is (a preview is not a placed mark, so its sign does not stand in); bushes and rocks in it show none.
5. Look beside the pointer: a label counts them, "Chop 4 trees" (or however many).
6. Release: the dashed badges become solid, and `/api/state?what=marks` lists that many chop marks.
7. Drag again over the same trees with nothing new: no label shows.
8. Hold Ctrl and drag over half of them (`ev=keydown,ctrl&ev=down,x,y&ev=move,x,y`): their badges turn hollow with a
   dashed tan rim, and the label reads "Unmark 2 trees".
9. Release (`ev=up,x,y&ev=keyup,ctrl`): those badges go, and `what=marks` lists the rest.
10. Click an unmarked tree: it gets a badge. Click it again: the badge goes.
11. Hold Ctrl and click an unmarked tree (`ev=keydown,ctrl&ev=click,x,y&ev=keyup,ctrl`): it gets no badge, and
    `what=marks` is unchanged. Ctrl-click a marked tree the same way: its badge goes.
12. Press beside a tree and drag, then press Esc with the button still down: the rectangle and count go, but the tool stays on. Release: nothing is selected and no mark changes.
13. Press Esc again: the tool is off, and a click on a tree selects it.
14. Pick Cancel and drag over the marked trees and any marked rock: the label reads "Cancel 2 trees" and the release
    takes their marks off.
15. Right-click: the tool is off.
16. Pick Chop, press R: the rooms overlay comes on and the tool is off (a click on a tree marks and selects nothing:
    the overlay takes clicks for rooms). Press R again: a click on a tree selects it. Pick Chop, then Crafting Area in the Production menu: its ghost follows the pointer and the tool is off (a click on a
    tree marks nothing). Press Esc: placement ends.

---

## Badges at far zoom

Badges are small and keep about three badge widths apart; over a dense marked forest, those of one order and one look closer than that merge into one showing a count. Same
launch as above; pause the clock (`/api/dev/time?speed=0`). Read the colonist's `x`,`y` from `/api/state?what=colonists`.
Drive the drag with `/api/input` as in Order tools.

1. `/api/dev/mark?kind=chop&box=<colonist x - 60>,<colonist y - 60>;<colonist x + 60>,<colonist y + 60>`: ok with a count in the hundreds. Run a second (`time?speed=1`, then `speed=0`), which works out what each waits for.
2. `/api/control?action=camera&x=<colonist x>&y=<colonist y>&zoom=0.25`: about ten small round badges with a number in place of the axe (the biggest read "99+"), laid out in a loose grid with ground between them.
3. With no axe anywhere, point at one: "Needs: Axe" beside it.
4. Pan by 20 m (`x=<colonist x + 20>`): the same badges with the same numbers, moved with the ground.
5. Back to `x=<colonist x>`, `zoom=1`: a sparse scatter of small counted badges with plenty of forest visible between them, not a carpet.
6. Note the badge nearest the colonist and its number, then take the mark nearest the colonist off (`/api/state?what=marks`, then `/api/dev/mark?kind=chop&at=<its x>,<its y>&clear=1`): that badge's number drops by one (or the badge goes), and every other badge is unchanged.
7. `zoom=3`: mostly small single axe badges (an Oak shows its sign instead), with a small count where a few trees stand close.
8. Give the colonist an axe: `/api/dev/give?material=AxePrimitive&n=1&where=colonist`.
9. Resume a few seconds (`/api/dev/time?speed=1`), then pause: `what=marks` reads them `ready`.
10. Back at `zoom=0.25`: the badges are tan plates with dark numbers.
11. `/api/dev/mark?clear=1`: every badge goes.
12. Open Orders in the bottom bar and pick Chop.
13. Press on one side of the forest and drag across most of it, holding the button (`ev=down,x,y&ev=move,x,y&ev=move,x,y`): dashed badges with numbers, not a smear, and the label beside the pointer counts every tree.
14. Release (`ev=up,x,y`): the dashed badges become solid counted badges, and `/api/ui/lint` reads count 0.
