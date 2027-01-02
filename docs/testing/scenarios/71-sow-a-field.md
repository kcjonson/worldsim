# Scenario 71: Sow a field

**Status:** played, but for steps 5 to 7 as they now read  
**Last verified:** 2027-01-01

Two colonists bring seed from storage and sow a tilled field, strip by strip, one is called away, and there is too little seed for all of it. Spec: [crops.md](../../technical/crops.md#sowing).

---

## Preconditions

Fresh launch (Quick Start): `world-sim --scene=game --background --no-settings`, dev server on 127.0.0.1:8081 (in a worktree, your own `--http-port`). Verbs are `/api/dev/`; views are `/api/state?what=`.

---

## Setup

1. `time?speed=0`, `time?set=09:00`, then `reveal?on=1`. `what=time` gives `dailyMeanTemperatureC`: if it is under 5, `time?skip=1d` and `time?speed=1` for a few seconds until it isn't.
2. `ground?pts=-46,0;-36,0;-36,4;-46,4` reads `buildable` true at all four. If not, shift every x (or y) below by the same amount.
3. `/api/control?action=camera&x=-38&y=2&zoom=3`.
4. `colonist?at=-34,3&n=2&name=Hand`, and give each an axe (`give?material=AxePrimitive&n=1&where=colonist&slot=hands&at=<their place>`).
5. `field?pts=-46,0;-36,0;-36,4;-46,4&rows=0` answers the field's `id`. It is 40 m², and takes 20 grains. Give it no crop yet.
6. `spawn?def=StorageBox&at=-30,2`, and `storage?at=-30,2&item=CropOneGrain&priority=Medium&min=0&max=0`.
7. `work-priority?colonist=<Bob's id>&row=plant&set=forbid`, as the colonist who landed would sow too, and `work-priority?colonist=everyone&row=foraging&set=forbid`, as wild grain would come into the box.

The field, its `plantings`, and its `stripsToSow` are in `what=construction`; what a colonist holds is in `what=colonists`.

---

## Steps

1. Click the field and `time?speed=3` until its `State` reads `Clear`, then pause. `till?id=<field>&area=40` tills it all.
2. `give?material=CropOneGrain&n=12&where=storage&at=-30,2`, then `field-crop?id=<field>&crop=CropOne`. Run at speed 1: each Hand goes to the Storage Box first, takes the grain for one strip (up to 6), and walks to a strip of their own. Nobody else's strip is sown twice, and the two together never take more than is in the box.
3. Look at one who sows: they walk along the row at a slow walk, and their card reads `Sowing`. When they finish, that strip's furrows are nearly flat, and `plantings` has one planting, of `CropOne`, whose `area` grows strip by strip.
4. Best in a run of its own with 20 grains in step 2, as the first 12 are soon sown. Pause while one is in the middle of a strip, and `need?colonist=<id>&need=Hunger&value=5`. Resume: they leave to eat, and the soil is flat as far as they came. The grain they have left stays with them as food, and they may eat it. Somebody goes on from where they stopped.
5. Run until nobody sows and the box has no grain. The `area` sown is between 22 and 24 m², less 2 m² for each grain kept in step 4: what is left of the last grains is under 2 m²'s worth. Near the end a Hand may walk to a strip without going to the box first, and sow a few metres of it. The rest is still tilled, a strip begun last ends in a straight edge across the rows, and both Hands do other things. The panel still reads `Tilled: 100%` (99% is right too).
6. `give?material=CropOneGrain&n=20&where=storage&at=-30,2`: they fetch again, and sow the rest. `stripsToSow` comes to 0, all of the field is flat soil, and the `area` of its plantings together is about 40. Up to 1 m² under a trunk at the field's edge may stay unsown: the `till` verb tills it, and colonists don't.
7. Add up the grain in the log's `Withdrew` lines, and take off what was kept or eaten in step 4. It is half the `area` sown, rounded up, and at most one more: 20 or 21 for all 40 m².

---

## Pass / fail

**Pass:** steps 1 to 7 read as written, with no error in the log.

---

## Teardown

`/api/control?action=exit`.
