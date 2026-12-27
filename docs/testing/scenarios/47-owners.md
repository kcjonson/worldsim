# Scenario 47: Owners

**Status:** ready  
**Last verified:** 2026-12-25 on the round planet (RelWithDebInfo), steps 1 to 10. 2026-12-23 (RelWithDebInfo), steps 1 to 10 in this order in one launch; 2026-12-26, steps 11 and 12 on their own. 2026-12-26 (RelWithDebInfo), steps 13 to 18, and 18 again with Ana asleep on a Straw Bed in a walled room. The menus, Configure, and the rows were clicked with injected input; piles, step 10's sticks among them, were selected with the dev verb and not by a click on the ground. The Contents tab in step 6 and the dialog's menu in step 12, and steps 19 to 23, are unverified

A thing that belongs to a colonist is left alone by everybody else, and a shared one is hauled and stored as ever ([Ownership](../../design/game-systems/colonists/ownership.md)).

---

## Steps

Launch `world-sim --scene=game --background --no-settings` (RelWithDebInfo); the dev server is on 127.0.0.1:8081. `/api/dev/time?speed=0`. X,Y is dry open ground beside the first colonist, Bob. Read owners and places from `/api/state?what=items`; `faults` is empty after every step. "Wait" is every need set to 95 (`/api/dev/need`), `time?speed=2` for about 40 s, then `time?speed=0`.

1. `/api/dev/colonist?at=<X+1>,Y&n=1&name=Ana`. `/api/dev/spawn?def=Shelf&at=<X-6>,Y`, and `/api/dev/storage?at=<X-6>,Y&item=AxePrimitive&category=Tool&priority=High&min=1&max=0`. `/api/dev/spawn?def=StorageBox&at=<X+6>,Y`, and `/api/dev/storage?at=<X+6>,Y&item=Stick&category=RawMaterial&priority=High&min=0&max=0`.
2. `/api/dev/give?material=AxePrimitive&n=1&where=loose&at=<X+3>,<Y+3>`. Click it, or `/api/dev/select?entity=<its holder in what=items>`: its panel says "Owner:" beside a menu that shows "Shared".
3. Open the menu: "Shared", "Bob", and "Ana", all on the screen, and `/api/ui/lint` counts 0. Pick Ana: the menu shows her, and the axe's `owner` is her id.
4. Select the shelf, press Configure, and pick "Primitive Axe": under the rule, "The only Primitive Axe is Ana's", and no "No known source" toast. With the dialog open, a second loose axe at `<X+5>,<Y+3>` and `/api/dev/owner?thing=<it>&colonist=<Bob>`: "Every Primitive Axe is somebody's". `/api/dev/owner?thing=<it>`: "Source known [OK]". Escape closes the dialog.
5. `/api/dev/give?material=Stick&n=20&where=loose&at=<X+3>,<Y-3>`. Wait: the second axe is in the shelf, all 20 sticks are in the storage box, and Ana's axe lies where it was.
6. Select the shelf and press Configure: "Primitive Axe" reads "1/~". With the dialog open, `/api/dev/owner?thing=<the shelf's axe>&colonist=<Ana>`: it reads "0/~", the Storage panel at the top right lists no axe, and the axe is still in the shelf. On Contents its row has "Ana" under Owner. Escape.
7. Select Ana's axe on the ground (the first) and pick Shared. Wait: it is in the shelf too.
8. `/api/dev/give?material=AxePrimitive&n=1&where=colonist&slot=belt&at=X,Y` puts a third axe on the belt of whoever is nearest. Set that colonist's energy to 3, and at `time?speed=2` wait until they sleep. Give the axe to the other colonist with `/api/dev/owner`: its `owner` is the new one at once, and it stays on the sleeper's belt. `time?speed=3`: when they wake they set it down where they stand, and it lies there.
9. With the third axe Ana's, `/api/dev/kill?colonist=<Ana>`: neither it nor the one she had in the shelf has an owner. Wait: Bob has put it in the shelf.
10. `/api/dev/give?material=Stick&n=5&where=loose&at=<X+3>,<Y-3>`, still paused. Select the sticks: their panel has no owner.
11. Select the storage box: "Owner:" beside a menu with "Shared" and each colonist, and no "Communal". Pick Bob: the menu shows him, the panel is titled "Storage Box (Bob's)", and it has no Calling for (no state view has a container's owner). `/api/dev/spawn?def=StorageBox&at=<X+6>,<Y+4>`, and give it the first box's rule with `/api/dev/storage`. Wait: every stick is in the new box, the five loose ones included, and Bob's holds none.
12. Press Configure on Bob's box: the dialog is titled "Storage Box (Bob's)", with the same menu under it. Pick Shared there and press Escape: the panel says "Shared", its title is "Storage Box" again, and it can be given away again.

Steps 13 to 18 start from a fresh launch, with the first colonist, Bob, awake beside trees he has seen, and speed 0.

13. `/api/dev/give?material=AxePrimitive&n=1&where=loose&at=<X+20>,Y` and `/api/dev/owner?thing=<it>&colonist=<Bob>`. Shut it in with `/api/dev/walls?pts=<X+18>,<Y-2>;<X+22>,<Y-2>;<X+22>,<Y+2>;<X+18>,<Y+2>&close=1`. A second loose axe at `<X+3>,Y`, left shared. `/api/dev/mark?kind=chop&at=<a tree near Bob>`.
14. `time?speed=1`: Bob takes the near axe and chops the tree. The near axe's `owner` is Bob from the moment he has it, and the shut-in one's is nobody.
15. `time?speed=0`. `/api/dev/colonist?at=<X+1>,Y&n=1&name=Ana`, and `/api/dev/work-priority?colonist=<Ana>&row=fell_trees&set=forbid`, so she doesn't take it at once. A third loose axe at `<X-3>,Y`, left shared. Mark two more trees, and run until Bob is chopping again. Give his axe to Ana with `/api/dev/owner` and forbid Bob `fell_trees` (`/api/dev/work-priority?colonist=<Bob>&row=fell_trees&set=forbid`).
16. The same for Ana with `set=inherit`. `time?speed=1`: Ana leaves the third axe where it is and goes for the one she was given. If Bob is still chopping when she gets to him she takes it and his chop ends; if he finished first he set it down, and she picks it up there. Its `owner` is Ana throughout, and the third axe has none.
17. Set Ana's energy to 3, and at `time?speed=2` wait until she sleeps; `time?speed=0`. `/api/dev/colonist?at=X,Y&n=1&name=Cyd`, mark a tree near, put another shared axe at `<X-3>,Y` if Ana has taken the third, and give Ana's axe to Cyd with `/api/dev/owner`.
18. `time?speed=1`: Cyd leaves the third axe where it is, walks to Ana, or to her pack if the axe is in it, takes the axe, and chops the tree. Ana sleeps on. The axe is on Cyd alone, and `faults` is empty.

Steps 19 to 23 start from a fresh launch at speed 0, with Ana beside Bob as in step 1.

19. `/api/dev/spawn?def=StorageBox&at=<X+6>,Y`, then `/api/dev/give?where=storage&at=<X+6>,Y` with `material=Shirt&n=1` and again with `material=Stick&n=5`. Select the box, press Configure, then Contents, and click the Stick row: nothing happens, and it doesn't light up under the pointer.
20. Click the Shirt row: the dialog closes, and the shirt's panel opens with "Owner:", "Worn by:", and an arrow over its title.
21. Pick Ana under Owner: the menu shows her, and the shirt's `owner` is her id.
22. Click the arrow: the box's panel is back, with no arrow.
23. Open the shirt from Contents again and `/api/dev/stow?item=<the shirt>&in=<Ana>`: its panel stays open on it, and the arrow is gone.
