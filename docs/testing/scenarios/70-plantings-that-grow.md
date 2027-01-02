# Scenario 70: Plantings that grow

**Status:** played, but for the looks in steps 2, 5, 6, and 7  
**Last verified:** 2027-01-01

Part of a field is sown by a verb, and its plantings go through their stages as days pass, ripen, and die back. Spec: [crops.md](../../technical/crops.md#growing).

---

## Preconditions

Fresh launch (Quick Start): `world-sim --scene=game --background --no-settings`, dev server on 127.0.0.1:8081 (in a worktree, your own `--http-port`). Verbs are `/api/dev/`; views are `/api/state?what=`.

---

## Setup

1. `time?speed=0`, `time?set=09:00`, then `reveal?on=1`.
2. `ground?pts=-46,0;-36,0;-36,4;-46,4` reads `buildable` true at all four. If not, shift every x (or y) below by the same amount.
3. `field?pts=-46,0;-36,0;-36,4;-46,4&rows=0` answers the field's `id`. It is 40 m².

Nothing grows or ends while the game is paused. "Skip a day" is `time?skip=1d`, a few seconds of `time?speed=1`, and `time?speed=0`. A planting is read in `what=construction`, under the field's `plantings`. Keep the field in view at zoom 3 or closer, and look at it where a step says so.

---

## Steps

1. `sow?id=<field>&area=10` is refused: the field has no crop. `field-crop?id=<field>&crop=CropOne`, and the same `sow` is refused again: none of it is tilled.
2. `till?id=<field>&area=20`, then `sow?id=<field>&area=10`: it answers an `area` within a few hundredths of 10, and a `planting`. Look: the sown half is the same soil with its furrows nearly flat, and no plant of the crop stands on it. A few tall tufts of grass may still stand on either half: `till` takes none away, and a colonist's tilling does.
3. The field has one planting, with that `id`, `crop` `CropOne`, `degreeDays` 0, `stage` `Sown`, `shareLeft` 1, and the same `area`. Select the field: it still reads 50% tilled, or 49%. With a tree on the field there is no Tilled row until somebody has felled it, so give a colonist an axe and let it run.
4. Skip a day: `degreeDays` is still 0, as a planting sown today starts tomorrow. Skip another: it has risen, if the day's mean (`dailyMeanTemperatureC` in `what=time`) is above 0.
5. `sow?id=<field>&area=5&degreeDays=1400`: there are two plantings, the new one's `daySown` two later, and its `stage` is `Ripening`. Look: upright plants stand in rows on its 5 m² and nowhere else, and the first's ground is bare soil or has sprouts.
6. Skip days until the second reads `Ripe`, at about 1458 `degreeDays`. That takes one to three warm days. From then on `degreeDays` stays and `daysSinceRipe` rises by 1 a day, with `shareLeft` 1. Look: the plants have gone golden. Zoom out step by step: they fade, and their ground turns their colour instead of going back to bare soil.
7. `sow?id=<field>&area=5&degreeDays=1500&daysSinceRipe=200`: a third planting, `PastRipe`, with `shareLeft` 0. Run for a second: it is gone, and the panel's tilled percent has fallen by about 12. Look: its ground is as flat as sown soil, with short pale straws lying unevenly along the lines the plants would stand on, none past its edges, and nothing like the bands of tilled soil. They stay put, fade as you zoom out, and at no moment did the ground show grass.
8. `time?skip=200d`, and run for a few seconds: the second planting is gone too. The first has gone through its stages, and is Ripe or later, or gone.
9. `field-remove?id=<field>`, and skip a day: no error in the log.

---

## Pass / fail

**Pass:** steps 1 to 9 read as written, with no error in the log.

---

## Teardown

`/api/control?action=exit`.
