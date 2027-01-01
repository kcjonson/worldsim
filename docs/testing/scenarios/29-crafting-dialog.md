# Scenario 29: Crafting dialog

**Status:** ready  
**Last verified:** 2026-12-25, on the round planet, steps 1 to 25. 2026-12-23, steps 1 to 5, 7 to 9, and 12 to 15, with the game paused but for 8 and 9; 2026-12-22, 16 to 25; 6, 10, and 11 2026-12-03; 2026-12-27 (Debug), steps 12 to 15

The crafting dialog shows a recipe's work time in game time. A material known only through sources
whose tool none of the colonists who know them has or could get reads as blocked with the tool's name, here
and in the storage dialog: on the material's line, over the job in the dialog's queue, and on the
station's panel.
A tool a colonist could go and get unblocks the work as one he carries does: one lying where he has seen
it, or one in a storage container. One another colonist has is his. An open dialog shows the change without being
touched. A material in a storage container
the colony knows reads as available, and a colonist fetches it from there. Spec:
[crafting-provisioning-architecture.md](../../technical/crafting-provisioning-architecture.md#5-provisioning-model-goal-driven-availability-resolved).

---

## Preconditions

Fresh launch (Quick Start): `world-sim --scene=game --background --no-settings` (RelWithDebInfo), dev
server on 127.0.0.1:8081 (in a worktree, your own `--http-port`; `<PORT>` below). Then
`curl.exe "http://127.0.0.1:<PORT>/api/dev/reveal?on=1"`. Bob starts with no axe, and at the Quick
Start landing he has seen trees, woody bushes, and reeds.

Read Bob's `id`, `x` and `y` from `/api/state?what=colonists` (BID, BX, BY). Pick CX,CY on open
ground a few metres from him (`/api/dev/ground?pts=<CX>,<CY>` reads `valid` and `buildableNow`
true) and `spawn?def=CraftingArea&at=<CX>,<CY>&n=1&scatter=0`.

Clicks go in through `/api/input`, at positions read from `/api/ui/tree` times `layoutScale` from
`/api/state?what=uiscale`. `camera&x=<CX>&y=<CY>&zoom=20` puts the Crafting Area at the centre of
the window.

---

## Steps

1. Click the Crafting Area, then Open Crafting Menu: the dialog lists Primitive Axe, Primitive Shovel, Storage Box, and Workbench, and the work time of the axe and the shovel reads "6 hours". The shovel requires 1x Small Stone, 2x Stick, and 1x Plant Fiber.
2. Click Storage Box: its work time reads "30 min".
3. Click Workbench: the dialog is the size it opened at, with no scrollbar and room for one more line under Add to Queue (the blocked note's). Its work time reads "4 hours", its row in the list is dim, and under Requires "6x Wood [no Axe]" is red while "4x Stick [OK]" and "4x Plant Fiber [OK]" are green.
4. Click Add to Queue: the Queue column reads "Blocked: needs a tool" over "Workbench", with no progress bar under it.
5. Press Esc: the panel reads "Crafting: Workbench (0/1)" and "Blocked: needs a tool", with "Wood: Axe" listed under "Needs a tool:".
6. `time?speed=3` for a minute: Bob brings the Stick and Plant Fiber to the patch and fells nothing; the panel still reads "Blocked: needs a tool".
7. Pause, click Open Crafting Menu, then Workbench: the row is dim and Wood still reads "6x Wood [no Axe]".
8. With the dialog left open, set `time?speed=1`, then `give?material=AxePrimitive&n=1&where=loose&at=<CX-1.5>,<CY-1.5>`, where Bob sees it: with no click, the Workbench row is no longer dim, Wood reads "6x Wood [OK]" in green, and the Queue column reads "In Progress:" over "Workbench" with a progress bar.
9. Press Esc: the panel has no Blocked line.
10. Wait: Bob, "Cutting ... for Wood" from the first step, picks the axe up, cuts a tree, brings 6 Wood, and crafts; `what=stations` lists no job left at the patch, and he still has the axe.
11. `ui/lint` reads `"count":0`.
12. Relaunch, so Bob has no axe, `reveal?on=1`, `spawn?def=StorageBox&at=<CX+4>,<CY>&n=1&scatter=0`, and fill it: `give?material=SmallStone&n=2000&where=storage&at=<CX+4>,<CY>` adds 500. Click it, then Configure: Small Stone reads 500. Type 10 in Wood's Minimum and press Enter: Wood has an amber icon that says "No room for more", and no toast comes. Press Esc.
13. `spawn?def=StorageBox&at=<CX>,<CY>&n=1&scatter=0`. Click Tasks, then this box, then Configure. (Open Tasks first: a click on it while the dialog is open only closes the dialog. Its rows show, dimmed, beside the dialog.) Set Wood's Priority to High with its Minimum left at 0: Wood has no icon, and no toast comes. Set it back to Medium.
14. Type 10 in Wood's Minimum and press Enter: Wood's count is amber, with a red icon that says "Needs an Axe", a toast reads "Needs a tool" over "Wood: Axe", and in Tasks one "Cut for Wood" row reads "Blocked: needs a tool - Axe; needs 10".
15. With the dialog open, `spawn?def=Shelf&at=<CX>,<CY+4>&n=1&scatter=0` where Bob sees it, and `give?material=AxePrimitive&n=1&where=storage&at=<CX>,<CY+4>` (a Storage Box takes no tools): with no click, the icon goes, and within a second or two the row no longer reads "Blocked". Press Tab, then type 0 in Wood's Minimum, press Enter, and set its Priority to High: the count is no longer amber.
16. Relaunch, set up as in the preconditions, pause, and `spawn?def=StorageBox&at=<CX+5>,<CY>&n=1&scatter=0`. Put a Workbench's materials in it with `give?material=<item>&n=<count>&where=storage&at=<CX+5>,<CY>`: Wood 6, Stick 4, PlantFiber 4. `craft?recipe=Workbench&n=1&at=<CX>,<CY>`.
17. Resume at `time?speed=1`: once Bob is done with any food gathering he was on, his card reads "Hauling" and the task in his selection panel "Fetching Wood from storage for crafting"; he brings all three from the Storage Box and cuts nothing, `what=stations` shows Wood 6, Stick 4, PlantFiber 4 in the store, and nothing goes back into the box.
18. While he crafts, the dialog's Workbench reads "6x Wood [OK]". `time?speed=3` until the job is done; then, with no axe anywhere, Wood reads "6x Wood [no Axe]" again.
19. Pause, put Wood 3, Stick 4, PlantFiber 4 in the box and `give?material=Wood&n=3&where=loose&at=<CX-3>,<CY-3>`, queue another Workbench, and resume at speed 1: he takes both the loose and the stored Wood, 6 in all.
20. Queue a third with Wood 6 and Stick 4 in the box, and once he walks toward the box remove it (`kill?colonist=<box id>`, the id from `what=storage`): his task changes at once, he carries nothing from it, and he goes on to another source or other work.
21. Relaunch, set up as in the preconditions, pause, and spawn three Woody Bushes and four Reeds a few metres from Bob (`spawn?def=Flora_WoodyBush&at=<BX+2>,<BY+2>&n=3&scatter=1`, `spawn?def=Flora_Reed` the same way). `spawn?def=StorageBox` 60 m off with 1 Stick in it (`give?material=Stick&n=1&where=storage`), queue a Storage Box (`craft?recipe=StorageBox&n=1&at=<CX>,<CY>`), and resume: he cuts reeds, then the bushes, several cuts from each, and carries all 8 Sticks in at once; he never walks to the box, and `what=storage` still shows its 1 Stick when the job is done.
22. The same again with the box 20 m off holding 8 Sticks: he fetches all 8 in one trip and cuts no bush.
23. The same again with no bushes, 1 Stick in a box 8 m off, and 10 in a second box 40 m off the same way, teleporting Bob past both first so he has seen them: he takes the 1, goes straight on for 7 more, and carries all 8 in at once. Same at speed 3.
24. Relaunch, no Crafting Area. Drop 10 loose Sticks about 80 m from Bob (`give?material=Stick&n=10&where=loose`), spawn four Woody Bushes about 8 m from him, show him both, then spawn a box at his side and give it a Stick minimum of 8 and no maximum (`storage?at=<X>,<Y>&item=Stick&priority=High&min=8&max=0`): he cuts the bushes and carries in at least 8 before he goes near the loose Sticks.
25. Relaunch and pause. With `<X>`,`<Y>` where Bob stands, drop Wood in three places (`give?material=Wood&n=<count>&where=loose&at=...`): 5 at `<X-36>,<Y-24>`, 4 at `<X+49>,<Y+53>`, and 1 at `<X-28>,<Y+1>` (move a pile a few metres if `ground` reads it not `valid`). Add a second colonist (`colonist?at=...&n=1&name=Ann`), teleport both past each pile, running a second at each (`time?speed=1`, then `speed=0`) so they have seen it, then put Bob at `<X+1>,<Y-2>` and Ann at `<X+16>,<Y+24>`. Spawn a box at `<X>,<Y>` with `storage?at=<X>,<Y>&item=Wood&priority=High&min=5&max=16` and resume: once done with any food gathering, one goes for the 5 and the other for the 4, neither turns round on the way, and the lone Wood is added after a pickup or fetched later. Same at speed 3.
26. Exit the game (`curl.exe "http://127.0.0.1:<PORT>/api/control?action=exit"`).

---

## Pass / fail

**Pass:** each recipe's work time is its work amount over 100 in game minutes, a minute at least;
with no axe to be had the Workbench reads blocked on Wood for want of an Axe on its material line,
in the queue, and on the panel, and a Wood minimum on a storage container reads blocked for the
same reason in its dialog and in the Tasks panel; a full storage container asks for nothing; an axe Bob has seen lying, or one in a storage container, clears all
three in the open dialog and on the panel, and he gets it, fells, and crafts the Workbench; stored material reads as available
and is fetched, alone or beside loose material, when that costs him less time than cutting beside him.

**Fail:** a work time in seconds or under a minute; the Workbench shown as craftable while there is
no axe to be had; a blocked order under "In Progress:" or at 0/1 with no Blocked line on the
panel; a material read as "[OK]" that nobody fetches or cuts; a long walk for one stored Stick with a bush beside him; a colonist turning back and forth between two sources; fetched goods hauled back to storage; a line that stays red, or a row that stays dim, in the open dialog once there is an axe he could get; "[OK]" for Wood while he never goes for the axe.
