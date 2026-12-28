# Scenario 12: Colonists eat

**Status:** ready  
**Last verified:** 2026-12-14, regression pass over the finished behavior migration (WOR-1406); all steps (WOR-1086, food preference)

Two hungry colonists never cut one bush at once, a hungry colonist eats one meal to full (Hunger 95) from a
storage container or a loose pile, food it carries is eaten first, it eats where it stands while no dining table
or chair exists, only a Good meal gives "Ate a good meal", once a meal, and Good stew is worth about 10 m more walk than Normal berries ([Food preference](../../technical/queries-and-chains.md#food-preference)). Spec: [task-claims.md](../../technical/task-claims.md#need-chains-claims),
[mood.md](../../design/game-systems/colonists/mood.md).

---

## Preconditions

Fresh launch (Quick Start). Full launch and environment setup in [../README.md](../README.md). Every
colonist here is spawned for the step, so its pack holds no food; a colonist with food in its pack
eats that first and searches for nothing. If `what=colonists` shows `Berry` in a new colonist's
`inventory` before its step starts (it gathered while idle), spawn another. Other colonists (Bob, the
starting colonist, and any earlier spawns) keep gathering and wandering throughout and don't count.

A colonist with an empty pack starts gathering within about a second and finishes gather and eat
in about a minute (a cut is 30 game minutes, and a meal is a unit every 2 game minutes until Hunger reaches 95,
and at normal speed a game minute is a real second), so each step sets up with the game paused: pause (`/api/control?action=pause`), set up, then resume
(`/api/control?action=resume`). Dev verbs run while paused, and nothing moves until the resume.
Steps 3 and 4 are the exception on purpose: Eve is left to start her gathering walk before her
Hunger is set, because turning hungry on the way to a bush is the case they check. Step 4 sets her
Hunger straight after the resume, with no wait: a colonist with no task decides on the first frame
after the resume and again every 0.5 s, and her meal goes to the best food she knows (the nearest, while it is all berries), so a wait
lets her walk nearer a bush than the storage container, and eating at that bush is then correct, not a failure.
On a retry, spawn only a new colonist beside the existing storage container: don't spawn a second storage container or give more
berries. Identify her by id (the name stays `Eve`), note the storage container's current `Berry` count, and expect it
to drop by 2.

The Quick Start map has a berry bush within about 13 m of any spot, and no dev verb clears bushes, so
a colonist can always go to another bush: a second colonist waiting on a reserved or regrowing bush
(the "reserved by" and "source regrowing" task rows) is not checkable here.

---

## Setup

Pick a spot on open ground, one the `ground` state view (`/api/dev/ground?pts=<x>,<y>`) reads `valid` at, with room for the 20 m to the storage container. Note it as `FX, FY`. Keep time at
normal speed, and don't skip time (`ate_good_meal` is held for 6 game hours, which steps 8 and 9
rely on).

---

## Steps

1. Pause, spawn one bush (`/api/dev/spawn?def=Flora_BerryBush&at=<FX>,<FY>&n=1&scatter=0`) and two colonists 2 m from it (`/api/dev/colonist?at=<FX+2>,<FY>&n=2&name=Hungry`), read their ids from `what=colonists` (it also lists Bob and any earlier spawns: ignore them), set both Hunger to 40 (`/api/dev/need?colonist=<id>&need=Hunger&value=40`), then resume: each cuts a bush and eats where it stands, and at no time are both cutting the same bush (with other bushes around, one cuts the placed bush and the other walks to a different one).

2. Read `what=colonists` about a minute later: both Hungry colonists have eaten, each with `needs.hunger` at 95 or above (a cut yields at least the two berries a meal from 40 takes).

3. Pause, spawn a `StorageBox` 20 m from the bush (`/api/dev/spawn?def=StorageBox&at=<FX+20>,<FY>&n=1&scatter=0`), put 10 berries in it (`/api/dev/give?material=Berry&n=10&where=storage&at=<FX+20>,<FY>`), spawn Eve 1 m from it (`/api/dev/colonist?at=<FX+21>,<FY>&name=Eve`), and read her `id` from `what=colonists`. Note it. On a retry, spawn only a new Eve (see Preconditions).

4. Resume and set her Hunger straight after, as one command line with no wait: `curl.exe "http://127.0.0.1:<PORT>/api/control?action=resume" && curl.exe "http://127.0.0.1:<PORT>/api/dev/need?colonist=<Eve id>&need=Hunger&value=40"`. She is on her first walk (a wander or the gather walk) and about 1 m from the storage container when Hunger is set, and eats from the storage container, the nearer food: `what=storage` shows its `Berry` drop by 2 (10 to 8), the meal that takes her from 40 to 95, and she eats them where she stands beside it. Her Hunger passes 95 when the meal ends, about 4 s after she takes the berries at 1x (a berry every 2 game minutes): poll it and pause as soon as it does; she goes straight back to gathering, so a pause made by hand often lands after she has harvested.

5. Check Eve's `inventory` has no `Berry` (if it has, spawn only another Eve beside the storage container and repeat steps 3 and 4; steps 5 to 7 only mean something for an Eve who ate the step 4 storage container meal, so `thoughts.recent` has entries to take an id from). Berries are Normal food: no `ate_good_meal` is held. Read her position, then drop 10 berries 1 m from her on the side away from the storage container (`/api/dev/give?material=Berry&n=10&where=loose&at=<her x+1>,<her y>` if her x is above the storage container's `FX+20`, else `<her x-1>,<her y>`), note the highest `id` in her `thoughts.recent` (`what=colonists`), set her Hunger to 5, then resume: she takes 2 to 4 berries by how hungry she is (4 from 5) from the heap or the storage container, whichever is nearer, never more, eats them where she stands, and her Hunger rises past 95.

6. Read Eve in `what=colonists`, looking only at the `thoughts.recent` entries with an `id` above the one noted in step 5: among them is exactly one `starving`, and no `getting_peckish`, `very_hungry` or `ate_good_meal` (a berry meal is no good meal); `thoughts.held` holds no `ate_good_meal`. Thoughts about other needs may be there too (eating fills the gut, so a Digestion one can land) and don't count.

7. Read Eve again a few seconds later, with the same id cut-off: no new `starving`, `getting_peckish`, `very_hungry` or `ate_good_meal` has arrived. Her Hunger drifts down on its own and may be anywhere above 5 and below its post-meal value; only those thought kinds count.

8. Pause, note the highest `id` in Eve's `thoughts.recent` (`what=colonists`), give her two servings of Mushroom Stew, a Good meal no recipe makes (`/api/dev/give?material=MushroomStew&n=2&where=colonist&at=<her x>,<her y>`), set her Hunger to 20, then resume: she walks to no food, eats one stew from her pack where she stands (her `inventory` shows `MushroomStew` drop to 1), and her Hunger rises past 95 about 2 s later at 1x (one stew takes her from 20 to full). Among her `thoughts.recent` entries above the noted id is exactly one `ate_good_meal`, `thoughts.held` holds it, and the held entry has `mood` +5 (a fed colonist's `mood.target` is already capped at 100, so it is not checked).

9. Set her Hunger to 20 again: she eats the second stew, and no second `ate_good_meal` arrives in `thoughts.recent` (it is non-stacking and already held, so this meal folds into the held one).

10. Picky walks past berries to better food. Pick a valid spot `GX, GY` at least 60 m from every storage container so far, with `GX+2` and `GX-6` valid too.
    - Pause (`/api/control?action=pause`).
    - Spawn the berry box 2 m east: `/api/dev/spawn?def=StorageBox&at=<GX+2>,<GY>&n=1&scatter=0`, then `/api/dev/give?material=Berry&n=4&where=storage&at=<GX+2>,<GY>`.
    - Spawn the stew box 6 m west: `/api/dev/spawn?def=StorageBox&at=<GX-6>,<GY>&n=1&scatter=0`, then `/api/dev/give?material=MushroomStew&n=2&where=storage&at=<GX-6>,<GY>`.
    - Spawn Picky between them: `/api/dev/colonist?at=<GX>,<GY>&name=Picky`, and read her `id` from `what=colonists`.
    - Resume and wait about 1.5 s, so she has seen what is around her (a colonist made hungry the frame she spawns decides before she has seen anything).
    - Set her Hunger to 40 (`/api/dev/need?colonist=<id>&need=Hunger&value=40`): she walks past the berry box to the stew box (3 - 0.6 against 2 - 0.2).
    - Read `what=storage`: the stew box holds 1 and the berry box still 4. Read `what=colonists`: her Hunger is past 95 and `ate_good_meal` is held.

11. Plain eats nearer berries over stew too far off. Pick a valid spot `HX, HY` at least 60 m from every storage container so far, with `HX+2` and `HX-40` valid too.
    - Pause (`/api/control?action=pause`).
    - Spawn the berry box 2 m east: `/api/dev/spawn?def=StorageBox&at=<HX+2>,<HY>&n=1&scatter=0`, then `/api/dev/give?material=Berry&n=4&where=storage&at=<HX+2>,<HY>`.
    - Spawn the stew box 40 m west: `/api/dev/spawn?def=StorageBox&at=<HX-40>,<HY>&n=1&scatter=0`, then `/api/dev/give?material=MushroomStew&n=2&where=storage&at=<HX-40>,<HY>`.
    - Spawn Plain between them: `/api/dev/colonist?at=<HX>,<HY>&name=Plain`, and read his `id` from `what=colonists`.
    - Resume and wait about 1.5 s.
    - Set his Hunger to 40 (`/api/dev/need?colonist=<id>&need=Hunger&value=40`): the stew is 38 m further than the berries, past the 10 m its quality is worth and the 20 m it is worth to a gourmand (a new colonist's traits are random), so he eats berries, from the berry box or a nearer bush.
    - Read `what=storage` once his Hunger is past 95: the stew box still holds 2.

12. A grain plant feeds a colonist as a berry bush does. Pick a valid spot `KX, KY` at least 60 m from every storage container so far.
    - Pause, spawn a plant (`/api/dev/spawn?def=CropOne&at=<KX>,<KY>&n=1&scatter=0`) and a colonist 1 m from it (`/api/dev/colonist?at=<KX+1>,<KY>&name=Gleaner`), and read her `id` from `what=colonists`.
    - Resume, wait about 1.5 s, and set her Hunger to 40: she cuts the plant, the nearest food, and eats `CropOneGrain` where she stands, and her Hunger rises by about 10 a unit. The plant stays, looking the same.

---

## Expected state

```
GET /api/state?what=storage
  -> the storage container's inventory.Berry dropped by the meal size each time (2 at Hunger 40, 4 at Hunger 5)

GET /api/state?what=colonists
  -> each colonist that ate has needs.hunger >= 95 afterwards
  -> Eve's thoughts.recent entries newer than step 5's noted id: exactly one starving; no
     getting_peckish, very_hungry or ate_good_meal; other needs' thoughts may sit among them
  -> after the stew (step 8): exactly one ate_good_meal, held, and its `mood` +5 on the held entry
```

---

## Pass / fail

**Pass:** two colonists never cut one bush at once and each eats to 95; each meal from a storage container or heap
takes 2 to 4 berries, never a pack-full; food in the pack is eaten with no walk to other food; the stew gives `ate_good_meal` and berries never do; stew 6 m off beats berries 2 m off, and stew 40 m off does not.

**Fail:** both colonists cut the same bush in one go; a hungry colonist with food in reach stands
frozen; a meal ends below 95 with food still in the pack; a colonist empties the storage container or heap into its pack; a berry meal gives `ate_good_meal`; the
stew gives none; a repeat meal records a second `ate_good_meal`; Picky eats berries with the stew 6 m off, or Plain walks 40 m to the stew.
