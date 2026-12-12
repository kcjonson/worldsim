# Scenario 33: A Storage Box takes every category it holds

**Status:** ready  
**Last verified:** 2026-12-11, every step, on a Quick Start game by dev verbs; step 6 read from a screenshot at 100%

A Storage Box starts with one rule for raw materials and one for food, and loose goods of both are hauled to it with
no rule added. Spec: [storage-system.md](../../design/features/storage-system.md) (Default Behavior).

---

## Preconditions

Fresh launch (Quick Start): `world-sim --scene=game --background --no-settings` (RelWithDebInfo), dev server on
127.0.0.1:8081 (in a worktree, your own `--http-port`; `<PORT>` below). Bob is the only colonist. Read his `x, y`
from `/api/state?what=colonists` (note as `BX, BY`) and check `/api/dev/ground?pts=<BX+4>,<BY>` reads `buildableNow`
true; else pick another open spot near him.

---

## Steps

1. `/api/dev/spawn?def=StorageBox&at=<BX+4>,<BY>&n=1&scatter=0`: the call answers ok and a Storage Box stands there.
2. `/api/state?what=storage`: its `rules` are two, `"*"` for `RawMaterial` and `"*"` for `Food`, its `inventory` empty.
3. `/api/dev/need?colonist=<BOB_ID>&need=Hunger&value=95`, and the same for Thirst and Energy: each answers ok.
4. `/api/dev/give?material=Wood&n=3&where=loose&at=<BX+2>,<BY+2>`: the call answers `"added":3` and logs lie there.
5. `/api/dev/give?material=SmallStone&n=5&where=loose&at=<BX+2>,<BY-2>`: the call answers `"added":5` and stones lie there.
6. Open the Tasks panel: within a few seconds the Storage Box's row reads "Haul Raw Materials, Food".
7. Read `what=storage` after about 30 s: the Storage Box holds `Wood` 3 and `SmallStone` 5 or more (Bob may know other loose stones near him), with no rule added.
8. Exit the game (`/api/control?action=exit`).

---

## Pass / fail

**Pass:** wood and stone both go into the Storage Box with no rule added.

**Fail:** Bob wanders with loose wood or stone in sight and the Storage Box empty; a row names a raw id or only one
item.
