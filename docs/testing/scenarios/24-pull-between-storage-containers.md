# Scenario 24: Pull between storage containers

**Status:** ready  
**Last verified:** 2026-12-25 on the round planet, steps 1 to 14 and the exit. 2026-12-23. 2026-12-27 (Debug), steps 1 to 7 and 15 to 17.

A colonist moves stored goods from a storage container to one that ranks the item at a strictly higher priority,
up to the higher storage container's limit, never below the lower storage container's own minimum, an item's or a category's
total, and never sideways or
down, except into a storage container short of its minimum, which ranks above every one that isn't.
A build site takes what it needs from a storage container of any priority, its minimum included, and the storage container
is then filled up again.
Spec: [storage-system.md](../../design/features/storage-system.md#priority-based-movement).

---

## Preconditions

Fresh launch (Quick Start): `world-sim --scene=game --background --no-settings` (RelWithDebInfo), dev
server on 127.0.0.1:8081, or the port given with `--http-port`; `<PORT>` below is that port. Keep time at normal speed. Bob starts with no axe, so nothing here makes
him cut trees, and the item, Wood, lies nowhere loose on a fresh map.

`/api/dev/storage` sets one rule on the storage container nearest `at`, replacing that storage container's rule for the same item.

---

## Setup

Pause (`/api/control?action=pause`), read Bob's `x, y` from `/api/state?what=colonists` (note as
`BX, BY`), and check `/api/dev/ground?pts=<BX+4>,<BY>;<BX+8>,<BY>` reads `buildableNow` true at both;
else pick another open spot near him. A `spawn` that refuses its spot answers HTTP 400 with the reason:
pick another spot. Then:

```
curl.exe "http://127.0.0.1:<PORT>/api/dev/spawn?def=StorageBox&at=<BX+4>,<BY>&n=1&scatter=0"
curl.exe "http://127.0.0.1:<PORT>/api/dev/spawn?def=StorageBox&at=<BX+8>,<BY>&n=1&scatter=0"
curl.exe "http://127.0.0.1:<PORT>/api/dev/storage?at=<BX+4>,<BY>&item=Wood&priority=Low&min=0&max=0"
curl.exe "http://127.0.0.1:<PORT>/api/dev/storage?at=<BX+8>,<BY>&item=Wood&priority=Low&min=0&max=10"
curl.exe "http://127.0.0.1:<PORT>/api/dev/give?material=Wood&n=20&where=storage&at=<BX+4>,<BY>"
```

Storage container A is the one at `BX+4`, storage container B the one at `BX+8`.

---

## Steps

1. Read `/api/state?what=storage`: A holds `Wood` 20 with a `Wood` rule at `Low`, B holds nothing with a `Wood` rule at `Low`, max 10.
2. Resume (`/api/control?action=resume`) and read `what=storage` after 10 s: A still 20, B still empty (same priority and no minimum, no pull).
3. Raise B (`/api/dev/storage?at=<BX+8>,<BY>&item=Wood&priority=High&min=0&max=10`): once Bob is done with any food gathering he was on, his card reads "Hauling" and the task in his selection panel "Pulling Wood from other storage", and `what=storage` then reads A 10 and B 10.
4. Read the log (`curl.exe -m 3 http://127.0.0.1:<PORT>/stream/logs`): an `[AI]` line for Bob reads "Pulling Wood from other storage", then "Started withdraw action" and "Deposited 10 of 10 x Wood into storage <B's id>" (B's `id` is in `what=storage`).
5. Read `what=storage` 10 s later: still A 10, B 10 (B is at its max).
6. Give A a minimum, and B, the higher, a greater one and more room (`/api/dev/storage?at=<BX+4>,<BY>&item=Wood&priority=Low&min=8&max=0`, then `/api/dev/storage?at=<BX+8>,<BY>&item=Wood&priority=High&min=12&max=20`): B is refilled from A, Bob carries 2, A reads 8 and B 12, and they stay so.
7. Take B's minimum off, then raise A above it (`/api/dev/storage?at=<BX+8>,<BY>&item=Wood&priority=High&min=0&max=20`, then `/api/dev/storage?at=<BX+4>,<BY>&item=Wood&priority=Critical&min=0&max=0`): Bob carries B's 12 into A in one or two trips, A reads 20 and B is empty, and nothing goes back to B over the next 10 s.
8. A build site takes from any priority. Find a clear 2.5 m square near him (`/api/dev/flora?rect=<X>,<Y>,<X+2.5>,<Y+2.5>` reads `"trees":0`, `ground` reads `buildableNow` true) and blueprint it: `/api/dev/foundation?pts=<X>,<Y>;<X+2.5>,<Y>;<X+2.5>,<Y+2.5>;<X>,<Y+2.5>&material=Wood&built=0`. Bob's task in `what=colonists` reads "Fetching Wood from storage for a build site", A drops from 20 to 7, the foundation in `what=construction` reads `delivered` `{"Wood":13}` and starts building, and A stays at 7. While he carries the Wood in, open Tasks: "Haul Wood (for building)" reads "Working - Bob; 13 on the way" and "Build structure" reads "Needs materials - Bob".
9. Give A a minimum of 7 (`/api/dev/storage?at=<BX+4>,<BY>&item=Wood&priority=Critical&min=7&max=0`) and blueprint a second clear square: Bob takes all 7, and A reads 0. Once he carries them, select the second foundation and click Cancel: he takes the Wood back, and A reads 7 again.
10. Blueprint the second square again and let him deliver the 7: A reads 0, and in Tasks a "Cut for Wood" row for A appears, "Blocked: needs a tool - Axe" with "needs 7" (there is no axe anywhere: one lying where Bob has seen it, or in a storage container, would clear it).
11. Cancel the second foundation, so its 7 Wood lies on the ground: with no click on A, Bob hauls it into A, which reads 7 again, and the "Cut for Wood" row is gone.
12. A storage container short of its minimum is filled from one of its level. With A at 7 and B empty, set both to Medium, B with a minimum of 3 (`/api/dev/storage?at=<BX+4>,<BY>&item=Wood&priority=Medium&min=2&max=0`, then `/api/dev/storage?at=<BX+8>,<BY>&item=Wood&priority=Medium&min=3&max=0`): Bob carries 5, a full load less A's own minimum, so A reads 2 and B 5, and they stay so for 10 s.
13. Filling up to a minimum goes first, before a nearer storage container of a higher priority. Raise B's minimum to 10, then A to High (`/api/dev/storage?at=<BX+8>,<BY>&item=Wood&priority=Medium&min=10&max=0`, then `/api/dev/storage?at=<BX+4>,<BY>&item=Wood&priority=High&min=2&max=0`) and drop 10 Wood on the far side of A (`/api/dev/give?material=Wood&n=10&where=loose&at=<BX+2.5>,<BY+1.5>`): Bob carries 5, all B is short, past A into B, which reads 10, and the other 5 into A, which reads 7. Drop 10 more there: B has its minimum, so they all go into A, which reads 17.
14. A storage container short of its minimum draws on a higher one. Raise B's minimum to 14 (`/api/dev/storage?at=<BX+8>,<BY>&item=Wood&priority=Medium&min=14&max=0`): Bob carries 4 out of A into B, so A reads 13 and B 14, and they stay so for 10 s.

A category's minimum is a total, in a fresh launch with the same two spots, paused, and Bob's `gathering` forbidden (`/api/dev/work-priority?colonist=<id>&row=gathering&set=forbid`). Spawn A and B as in the setup, and give each `/api/dev/storage?at=...&item=*&category=RawMaterial&takes=0`. A: `item=Wood&priority=Low`, `item=Stick&priority=Low`, and `item=*&category=RawMaterial&priority=Low&min=10`; then `/api/dev/give?where=storage&at=<BX+4>,<BY>` with 6 `Wood` and 6 `Stick`.

15. B: `item=Wood&priority=High` and `item=Stick&priority=High`. Resume: exactly 2 leave A, of either or one of each, and A stays at 10 in all for 10 s.
16. B: `item=Wood&priority=Low`, `item=Stick&priority=Low`, and `item=*&category=RawMaterial&priority=Low&min=5`: nothing moves for 10 s, and B's panel reads "Raw Materials 2 / 5" under Calling for.
17. Give A 3 more `Stick`: Bob carries 3 into B, which holds 5 in all, A holds 10, and they stay so for 10 s.
18. Exit the game (`/api/control?action=exit`).

---

## Pass / fail

**Pass:** wood moves only from the lower-priority storage container to the higher one, or into one of any priority that is short of its minimum, stops at the higher storage container's
max, leaves the lower storage container its minimum, and reverses direction only when the priorities do; a build site takes
what it needs from a storage container of any priority, down to nothing, and the storage container is filled up to its
minimum again.

**Fail:** wood moves between same-priority storage containers that both hold their minimum, or goes back to the one it came from; the higher storage container goes past its max; a pull takes the lower storage container
below its minimum, or a category there below its total; a site waits for goods a storage container holds at its minimum; wood goes from the higher storage container to a lower one that holds its minimum; Bob stands idle for 10 s with
a pull open.
