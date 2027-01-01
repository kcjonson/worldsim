# Scenario 60: Doors

**Status:** played  
**Last verified:** 2026-12-27

A door opens for a colonist and shuts behind them, can be kept open or locked, and hides what is behind it while shut. Nobody stays in the doorway of a locked one. Specs: [doors.md](../../design/game-systems/world/doors.md), [technical/doors.md](../../technical/doors.md).

---

## Preconditions

Fresh launch (Quick Start): `world-sim --scene=game --background --no-settings` (RelWithDebInfo), dev server on 127.0.0.1:8081 (in a worktree, your own `--http-port`; `<PORT>` below). Bob's `id` is in `/api/state?what=colonists`. Verbs are `/api/dev/`; views are `/api/state?what=`. A door's `id`, `setting`, and `state` are in `what=doors`. The door verb is `door?id=<id>&set=ordinary|always-open|locked-closed`. Reveal stays off (`reveal?on=0`), and Bob's needs at 100 (`need`).

To order Bob somewhere: `select?colonist=<BOB_ID>`, click Draft once (`entity_info_draft`), point the camera there, and right-click the window's centre. To click a door or a panel choice: [the camera view](../README.md#the-camera-view), and the choice's `screenBounds` in `/api/ui/tree` times `layoutScale` from `what=uiscale`. Clicking a door releases Bob, who then wanders: set a door with the verb unless a step says click, and read what a clicking step asks for at once.

---

## Setup

Scenario 26's ground. `ground?pts=-46,0;-30,0;-30,12;-46,12` reads `buildableNow` true at all four.

1. `foundation?pts=-46,0;-30,0;-30,12;-46,12&material=Wood&built=1`; note its `id` as `<FOUND>`.
2. A 5 m room: `walls?pts=-41,2;-36,2;-36,7;-41,7&material=Wood&thickness=Standard&host=<FOUND>&built=1&close=1`, then `opening?type=Door&pt=-38.5,7&built=1` in its south wall (`<DOOR>`).
3. A door in a wall running north to south: `walls?pts=-33,2;-33,7&material=Wood&thickness=Standard&host=<FOUND>&built=1&close=0`, then `opening?type=Door&pt=-33,4.5&built=1` (`<SIDE>`).
4. `teleport?colonist=<BOB_ID>&to=-31,4.5` so Bob sees `<SIDE>`, then `to=-38.5,9`.

---

## Steps

1. Click `<DOOR>` and read at once, since a released Bob soon walks off: `what=doors` reads `ordinary` and `closed`, the panel has `Open and close` (picked), `Keep open`, `Lock closed`, and `Door: Closed`, no `Pathable`, and `/api/ui/lint` is `"count":0`.
2. Teleport Bob to (-38.5, 4.5) and order him to (-38.5, 10.5): the door opens as he nears, the doorway clear, and reads `closed` about a second after he's clear; `visibility?x=-38.5&y=4.5` reads `seen` true, `visible` false.
3. Order him to (-43, 8), then (-34, 8), past the door: it stays `closed` and the room isn't `visible`.
4. `time?speed=3` and order him in and out again: he doesn't stop at the door, and it opens and closes. Set `time?speed=1`.
5. `colonist?at=-38.5,4.5&name=Eve`, Bob at (-38.5, 10). At `time?speed=0` draft Bob and order him to where Eve is, and send her to where he is with `order?colonist=<EVE_ID>&order=relieve_here&at=-38.5,10` (drafting her would release him), then `time?speed=1`: they pass, and the door stays `open` until both are clear. `kill?colonist=<EVE_ID>`.
6. Teleport Bob to (-38.5, 9.5) and click `Keep open`: the door opens with nobody near, (-38.5, 4.5) reads `visible` true, and there is no lock on it.
7. Click `Open and close`: it closes after about a second.
8. Click `Lock closed`: shut. `door` locks `<SIDE>` too. Click the ground to clear the selection, whose outline covers part of the lock, then screenshot both at zooms 1, 3, and 8: no lock on either. At zooms 10 and 20, short and full (`wall-view?view=short|full`), each has one very small padlock, on the leaf's top with short walls, on `<DOOR>`'s face at full height, and on the wall over `<SIDE>` at full height.
9. At one view and zoom 10, set `<DOOR>` `ordinary` then `locked-closed`: the lock goes and comes, and `viewBuilds` in `what=walls` doesn't move.
10. At zoom 10, set `always-open`, teleport Bob to (-38.5, 0.7), north of the room, and set `locked-closed`: `what=doors` reads `closed` after a second, but the panel still reads `Door: Open` and there's no lock. Teleport him to (-38.5, 9.5): `Door: Closed`, and the lock shows.
11. Set `ordinary`. Order him from (-38.5, 12) to (-38.5, 6) and set `locked-closed` at once, before he arrives: he stops against the door's outside, at about (-38.5, 7.4), the door stays `closed`, and no message shows, as a toast or on his card. Order him to (-40, 4.5): he walks round the room and stops against its west wall, at about (-41.4, 4.5), with no message. Set `ordinary`: he stays there.
12. Set `ordinary`, teleport him into the doorway (-38.5, 7) (`open`), and set `locked-closed`: he steps out at once, and it closes once he's clear, within about a second. The same with him released.
13. Set `ordinary`, teleport him to (-38.5, 4.5), and set `locked-closed`: he stays inside, and no toast or warning comes.
14. Set `ordinary` and wait for `closed`. At `time?speed=0` click `Keep open`: the panel's choice changes at once, `what=doors` reads `always-open` and still `closed`. At `time?speed=1` it opens.
15. `spawn?def=StorageBox&at=-32,10`, set it to take Wood alone, and `give?material=Wood&n=5&where=storage&at=-32,10`. With Bob drafted outside and `<DOOR>` kept open in his sight, `give?material=Wood&n=3&where=loose&at=-38.5,6.3`; set `ordinary`, wait for `closed`, and click Release: he takes the Wood to the container.
16. Draft him and lay 3 more the same way, set `locked-closed`, and click Release: the Wood stays where it is.
17. Set `ordinary`, and with him outside, click `<DOOR>` and press Demolish. Once he works in the doorway, set `locked-closed`: he steps out at once and goes on from beside the door, it leaves `what=doors`, and the wall there is whole.
18. Teleport him to (-38.5, 9.5), and at `time?speed=0`, `opening?type=Door&pt=-38.5,7&built=0`, click it, and click `Lock closed`: `what=doors` reads `locked-closed`, `state` null, with no lock and no `Door` row. `complete?id=<its entity>`, then run a second (`time?speed=1`, then `speed=0`): `closed`, `Door: Closed`, and the lock.
19. A door built over a pile, since a drop keeps off doorways: `give?material=Wood&n=5&where=loose&at=-33,9.5`, then `walls?pts=-35,9.5;-31,9.5&material=Wood&thickness=Standard&host=<FOUND>&built=1&close=0` and `opening?type=Door&pt=-33,9.5&built=1`. `what=doors` reads it `open`, and still with `set=locked-closed`, with no lock on it; Bob, drafted, walks through it. Release him: he carries the Wood out of the doorway and sets it down beside it, the door shuts, and a drafted Bob finds no way through.
20. `what=rooms` still lists the room. `/api/control?action=exit`.

---

## Pass / fail

**Pass:** steps 1 to 20 read as written.

**Fail:** a door shuts on somebody or something, stays open with nobody needing it, or lets the room be seen while shut; a colonist goes through a locked door; somebody stays in the doorway of a locked door.

---

## Notes

Judge the lock's size and place by eye from step 8's screenshots. Timing isn't part of this scenario.
