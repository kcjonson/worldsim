# Scenario 72: From wild seed to a second sowing

**Status:** passes, as worded here  
**Last verified:** 2027-01-02

Three colonists gather seed from wild plants, sow a small field, harvest it, and sow it again from its own grain, with no order from the player once the crop is chosen. Spec: [crops.md](../../technical/crops.md#harvest).

---

## Preconditions

Fresh launch (Quick Start): `world-sim --scene=game --background --no-settings`, dev server on 127.0.0.1:8081 (in a worktree, your own `--http-port`). Verbs are `/api/dev/`; views are `/api/state?what=`.

---

## Setup

1. `time?speed=0`, `time?set=09:00`, then `reveal?on=1`. `what=time` gives `dailyMeanTemperatureC`: if it is under 5, `time?skip=1d` and `time?speed=1` for a few seconds until it isn't.
2. `ground?pts=-42,0;-36,0;-36,2;-42,2` reads `buildable` true at all four. If not, shift every x (or y) below by the same amount.
3. `/api/control?action=camera&x=-38&y=2&zoom=3`.
4. `colonist?at=-34,3&n=2&name=Hand`, and give each of the two an axe (`give?material=AxePrimitive&n=1&where=colonist&slot=hands&at=<their place>`).
5. `spawn?def=StorageBox&at=-30,2`, and `storage?at=-30,2&item=CropOneGrain&priority=Medium&min=0&max=0`.
6. `spawn?def=CropOne&at=-34,-3`, and the same at `-36,-3` and `-38,-3`.
7. `field?pts=-42,0;-36,0;-36,2;-42,2&rows=0` answers the field's `id`. It is 12 m², and takes 6 grains.

The field, its `plantings`, and its `stripsToReap` are in `what=construction`. To skip days, pause, `time?skip=10d`, and run for a few seconds. Skip only while nobody is at work on the field. Keep needs up with `need?colonist=<id>&need=Hunger&value=100` and the like if somebody stops for long.

---

## Steps

1. `field-crop?id=<field>&crop=CropOne`, and run at speed 3. From here on give no order. Somebody cuts a wild Crop One and leaves the grain there, it is carried to the Storage Box, the field is tilled, and it is sown: `plantings` comes to 11 to 12 m² together (about 1 m² by a trunk at the edge may stay grass).
2. Skip days until a planting's `stage` is `Ripe`, and run at speed 1. `stripsToReap` is above 0. In the Work tab, Harvest Crops is a row under Farming (tick Show all work to see Plant beside it).
3. Look at one who harvests, at zoom 3 or closer: their card reads `Harvesting`, and they walk along the row at a slow walk. The plants ahead of them stand, those they have passed are gone, and short pale straws lie on nearly flat soil right behind them. When they come to the end of the strip nothing comes back, blinks, or shows grass.
4. One pile of grain lies where each strip ended, about 3 for each square metre of it. A strip that a trunk breaks in two leaves a pile for each part. The next strip is harvested though the pile lies there.
5. Pause while one is in the middle of a strip, and `need?colonist=<id>&need=Hunger&value=5`. Resume: they stop and eat, what they carry or from the pile, a pile lies where they stopped, and the plants past it still stand. Somebody goes on from there.
6. Run until no plant stands. All the piles together came to 3 grains for each square metre sown (32 for 11), or one less. They are picked up, all but what somebody ate, and only when none lies on the field is it tilled again, faster than the first time. The straws go as the tilling passes them.
7. It is sown again from that grain, if `dailyMeanTemperatureC` is 5 or more. If it is under 5, the panel reads `Too cold to sow`: skip days until it isn't. `plantings` comes to as much as the first time.

---

## Pass / fail

**Pass:** steps 1 to 7 read as written, with no error in the log.

---

## Teardown

`/api/control?action=exit`.
