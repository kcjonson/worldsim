# Scenario 35: Day and night

**Status:** ready  
**Last verified:** 2026-12-13, all 9 steps pass (WOR-749 night shade)

The day and the time come from the planet, and the sun is read where it is asked about: the top bar shows the day,
the one global time and a day dial for the sun at the centre of the view, each colonist's `hour` reads that same
time, and `is_night` reads the sun where he stands. Spec: [game-clock.md](../../design/features/game-clock.md) (WOR-749).

---

## Steps

Launch `world-sim --scene=game --background --no-settings` (RelWithDebInfo); the dev server is on 127.0.0.1:8081.
Poll `/api/state?what=colonists` until it answers 200. Pause (`/api/dev/time?speed=0`) so the clock holds still while
you read it.

1. `/api/state?what=time`: `day` is 1, `clock` is "HH:MM" within an hour of the landing's sunrise (the game starts at
   the landing site's sunrise), `solarDaySeconds` is about 86400 on the Quick Start planet, and `view.phase` is
   `dawn` or `day` with `view.sunElevationDeg` within a few degrees of 0.
2. The top bar reads "Day 1" and the same HH:MM as `clock`, with the day dial beside the time: a thin arc over a
   horizon line, the sun dot at the arc's left end near the line. No season and no "Sol" anywhere in the bar
   (`/api/ui/tree` has `top_bar_dial` and no `top_bar_season` or `top_bar_sol`).
3. `/api/dev/time?set=12:00`: answers ok; the top bar reads 12:00, the dial's sun stands high over the middle of the
   arc in amber, `view.phase` is `day`, and each colonist in `what=colonists` has `isNight` false.
4. `/api/dev/time?set=23:00`: the top bar reads 23:00, the dial's sun is under the horizon line and dim, `view.phase`
   is `night`, and each colonist has `isNight` true.
5. `/api/dev/time?set=25:00`: a 400 that says the time is past the end of the solar day; the clock is unchanged.
   `/api/dev/time?set=07:00`: ok, and the top bar reads "Day 2" and 07:00: the clock only goes forward.
6. `/api/dev/time?skip=1d`: "Day 3", 07:00. `/api/dev/time?skip=90m`: 08:30. `simulationSeconds` in `what=time` has
   grown by the time each call moved.
7. `what=time` has `light.alpha` 0 while the sun is up (`view.sunElevationDeg` above 0), and the world draws in full
   colour with no shade over it.
8. `/api/dev/time?set=18:45`: `view.phase` is `dusk`, `view.sunElevationDeg` is between -3 and -9, and `light.alpha`
   is between 0.05 and 0.45. A screenshot shows the world dimmer and bluer than at step 7, every tree, the ground and
   the colonists still plain to see.
9. `/api/dev/time?set=23:30`: `view.phase` is `night` and `light.alpha` is 0.5 (view.xml's `<night darkestOpacity>`).
   The screenshot is dark blue over the world, yet the colonists, the trees and the ground under them are told apart
   by eye, inside and outside their sight. The top bar, the colonist list and the other panels are not darkened.
10. `what=time` has a number of degrees C in `view.dailyMeanTemperatureC`. `/api/dev/time?skip=60d`: it is another
    number.
