# 2026-12-11 - Game clock spec

## Summary

Wrote [Game clock](../../design/features/game-clock.md) for WOR-747 (Spec: game clock mapping and tuning), with the prior-art survey that WOR-745 asked for folded in. The day, the year and the seasons come from the planet; the game fixes only the clock rate, one real second to one game minute at 1x on every planet, so a long day takes longer to play. Docs only; nothing was built.

## Details

### Decisions, from Kevin's answers on 2026-12-11

| Question | Decision |
|---|---|
| Day length at 1x | Not a constant: derived from the planet's rotation and orbit |
| Non-Earth days | Fixed compression, one rate for every planet |
| Clock rate | 60x (a 24-hour day is 24 real minutes), today's rate |
| Body clock | 24 hours whatever the sun does; sleeping in light and working in the dark are gameplay the player manages |
| Clock face | Real hours, so a 40-hour day reads 00:00 to 39:59 |
| Action durations | Believable game time (sleep about 8 hours), re-authored from today's compressed seconds; walking alone stays compressed |
| Year and seasons | From the planet model; a planet may have no seasons |
| Night | Auto-speed to 10x while every colonist sleeps, on by default |
| Where | Time of day, season and weather are local to each thing's position (weather held per chunk and interpolated there, so each plant gets its own): "if the player had two settlements on opposite sides of the planet, they obviously shouldn't be the same season." One planet time; screen-wide light, drawn weather and the HUD sample the centre of the view. [Weather](../../design/game-systems/world/weather.md) changed from one state per map to per chunk |

The clock face counts from local midnight rather than dawn: the question offered "hours since dawn", but dawn moves through the year and is absent in a polar summer, and a midnight zero keeps noon at half the day. Kevin confirmed midnight.

### Prior art

| Game | Real minutes per day at 1x | Notes |
|---|---|---|
| RimWorld | 16.7 | Clock about 86x real; walking about 15 to 20x slower than real on the clock; speeds 1x, 3x, 6x |
| Oxygen Not Included | 10 | No hours, a 600 s cycle; night 12.5% |
| Timberborn | 7.7 | 16 h day, 8 h night; fast speeds cut on large colonies |
| Stardew Valley | about 14 (6am to 2am) | About 86x |
| Factorio | 7 | Space Age: one tick rate on every planet, each planet's day its own length (Vulcanus 1.5 min to Aquilo 20 min) |
| Going Medieval, Songs of Syx, Prison Architect | about 21, 19, 24 | Player measurements, unverified |

No shipped game found shows a local clock for a long day or handles polar day on purpose. Sources: rimworldwiki.com (Time, Movement speed, Night), oxygennotincluded.wiki.gg (Cycle), timberborn.wiki.gg (Hours), wiki.factorio.com (Game-day, Planets), stardewvalleywiki.com (Time).

### What it changes when built

Today one simulation second is one game minute, actions are authored in those compressed seconds (sleep lasts 8 game minutes), and the calendar is a fixed 24-hour day and four 15-day seasons that nothing reads from the planet. The build (WOR-749) makes simulation time honest game seconds, re-authors every action duration, work rate and regrowth time, keeps walking at its on-screen 2 m a real second, and reads day, year and season from the season model.

## Related Documentation

- [Game clock](../../design/features/game-clock.md)
- [Season system](../../design/features/season-system.md)
- [Main loop timing](../../technical/main-loop-timing.md)

## Next Steps

- WOR-746 (day length and season from orbit and latitude) and WOR-50 (season and day/night model) supply the planet values.
- WOR-748 picks the default planet's day; WOR-749 builds the clock.
