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
| Night | No automatic speed-up: first drafted as 10x while every colonist sleeps, then removed after review ("remove the auto speed up at night, we can add that back later if we need it") |
| Where | Time of day, season and weather are local to each thing's position, so each plant gets its own: "if the player had two settlements on opposite sides of the planet, they obviously shouldn't be the same season." One planet time; screen-wide light, drawn weather and the HUD sample the centre of the view |
| Weather's data | A function of position and time read from the planet's climate, nothing held per chunk (below) |

The clock face counts from local midnight rather than dawn: the question offered "hours since dawn", but dawn moves through the year and is absent in a polar summer, and a midnight zero keeps noon at half the day. Kevin confirmed midnight. Day N is days since landing, the same everywhere, a day being one rotation against the sun: "there is no local time/date/culture. they only know time passed since landing." The time beside it is in one planet-wide time zone, midnight and noon by the sun at the first landing site: "the planet will have a single time zone. gmt is essentially set by the first landing location." The dial shows the sun at the centre of the view.

### Weather from the planet, not per chunk

A first draft held weather per chunk and interpolated it between chunk centres. Kevin asked whether chunks were needed or the planet data should be sampled; a code survey and two independent reviews all said sample the planet:

- A chunk is 512 m (`ChunkCoordinate.h`); a planet climate cell is about 3.5 km at the Quick Start planet's n=2048 and 7 km at the default n=1024 (`SphereGrid`, `PlanetParams.h`), so chunk centres interpolate copies of one value.
- Chunks stream with movers and hold no climate; nothing reads temperature or precipitation at runtime today.
- A chunk has no natural latitude and longitude: the 2D world is a local equirectangular projection around the landing site (`SphericalProjection.h`), and positions map through `worldToLatLon`.
- Chunk generation reads the planet directly (`ChunkManager` calls `GeneratedWorldSampler::sampleChunk`, which holds the `GeneratedWorld`), so the planet stays resident for as long as new ground can be generated. Kevin pointed out that residency shouldn't be assumed in general; weather reads through a climate query, and the climate fields follow chunk generation's data if that moves to a smaller copy.

What builds up over time (snow on the ground, ground wetness, a planting's thermal time) is not weather and is saved with the ground or the planting. Spells are runs in the noise, not counters.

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

### Review round

Three reviews of the draft (consistency with the other docs, the claims against the code, design gaps) led to these, with Kevin's answers on 2026-12-11:

- Snow on the ground is per-tile ground state built up by the weather. season-system.md's slider, renamed the orbital position slider, belongs to world generation and landing only: "thats only for world data and would be an extremely high level visualization." It sets the view's place in the orbit, not a date, and is not used during play; on landing, its position is the origin of the game's orbit and the starting season is derived from it ("the starting season is derived from it, but its the origin.").
- There are no settlements: "a colonist could theoretically walk many km away and just sleep there for the night. the weather needs to be local to that." Latitude and longitude must stay true anywhere a colonist walks, which the landing-centred equirectangular projection (`SphericalProjection.h`) does not give far from the landing.
- Sleep is triggered by the Energy need; later factors (time awake, a preference for light or dark, time of day) may join as weighted effects.
- The build list grew: the time multiplier splits into the player's speed and the clock rate, with every `effectiveTimeScale()` reader assigned one (vision and player visibility included); the 24-hour constants (`kSimulationSecondsPerGameHour`, `ClockTime`'s last minute) and the fixed 20:00 to 06:00 night condition go; Energy's drain is retuned from 0.05 to about 0.073 % a game minute for 16 waking hours.
- The planet has no axial tilt parameter yet; WOR-746 adds it.

### What it changes when built

Today one simulation second is one game minute, actions are authored in those compressed seconds (sleep lasts 8 game minutes), and the calendar is a fixed 24-hour day and four 15-day seasons that nothing reads from the planet. The build (WOR-749) makes simulation time honest game seconds, re-authors every action duration, work rate and regrowth time, keeps walking at its on-screen 2 m a real second, and reads day, year and season from the season model.

## Related Documentation

- [Game clock](../../design/features/game-clock.md)
- [Season system](../../design/features/season-system.md)
- [Main loop timing](../../technical/main-loop-timing.md)

## Next Steps

- WOR-746 (day length and season from orbit and latitude) and WOR-50 (season and day/night model) supply the planet values.
- WOR-748 picks the default planet's day; WOR-749 builds the clock.
