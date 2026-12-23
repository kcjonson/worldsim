# Scenario 45: Owners

**Status:** ready  
**Last verified:** 2026-12-23 (RelWithDebInfo), over three launches: steps 1 to 4, 6 and 7 in one, 5 and 8 in the others. Piles were selected with the dev verb, not by a click on the ground; the menus and the Configure button were clicked with injected input

A thing that belongs to a colonist is left alone by everybody else, and a shared one is hauled and stored as ever ([Ownership](../../design/game-systems/colonists/ownership.md)).

---

## Steps

Launch `world-sim --scene=game --background --no-settings` (RelWithDebInfo); the dev server is on 127.0.0.1:8081. `/api/dev/time?speed=0`. X,Y is dry open ground beside the first colonist, Bob. Read owners and places from `/api/state?what=items`; `faults` is empty after every step. "Wait" is every need set to 95 (`/api/dev/need`), `time?speed=2` for about 40 s, then `time?speed=0`.

1. `/api/dev/colonist?at=<X+1>,Y&n=1&name=Ana`. `/api/dev/spawn?def=Shelf&at=<X-6>,Y`, and `/api/dev/storage?at=<X-6>,Y&item=AxePrimitive&category=Tool&priority=High&min=0&max=0`. `/api/dev/spawn?def=StorageBox&at=<X+6>,Y`, and `/api/dev/storage?at=<X+6>,Y&item=Stick&category=RawMaterial&priority=High&min=0&max=0`.
2. `/api/dev/give?material=AxePrimitive&n=1&where=loose&at=<X+3>,<Y+3>`, and again at `<X+5>,<Y+3>`. Select the first: its panel says "Owner:" beside a menu that shows "Shared".
3. Open the menu: "Shared", "Bob", and "Ana", all on the screen, and `/api/ui/lint` counts 0. Pick Ana: the menu shows her, and the axe's `owner` is her id.
4. `/api/dev/give?material=Stick&n=20&where=loose&at=<X+3>,<Y-3>`. Wait: the second axe is in the shelf, all 20 sticks are in the storage box, and Ana's axe lies where it was.
5. Select the shelf and press Configure: "Primitive Axe" reads 1. With the dialog open, `/api/dev/owner?thing=<the shelf's axe>&colonist=<Ana>`: it reads 0, the Storage panel at the top right no longer lists the axe, and the axe is still in the shelf. Escape closes the dialog.
6. Select Ana's axe on the ground and pick Shared. Wait: it is in the shelf.
7. A third loose axe at `<X+3>,<Y+3>`, given to Ana from its panel. Wait: it stays. `/api/dev/kill?colonist=<Ana>`: neither it nor the one in the shelf has an owner. Wait: Bob has put it in the shelf.
8. Select a pile of sticks, then the shelf: neither panel has an owner.
