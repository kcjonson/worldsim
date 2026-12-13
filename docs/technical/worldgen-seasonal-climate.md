# Worldgen Seasonal Climate

**Status:** Draft (planned, not implemented)
**Created:** 2026-11-17
**Updated:** 2026-12-13, rebuilt on the orbit library that landed in WOR-50 (WOR-1344, WOR-1345)
**Epic:** WOR-1003, seasonal climate samples in worldgen
**Related:** [Planet orbit and rotation](./planet-orbit-and-rotation.md) (the sunlight this reads), [season-system.md](../design/features/season-system.md), [game-clock.md](../design/features/game-clock.md), [cryosphere-ice-and-glaciers.md](./cryosphere-ice-and-glaciers.md), [generation-phases.md](../design/features/world-generation/generation-phases.md) phases 4 and 5

## Problem

Worldgen stores climate as annual summaries: `temperatureMean`, `temperatureRange` (a cosine half-amplitude, `T(month) = T_mean + A cos(2 pi month / 12)`, where eccentricity widens `A` and tilt plays no part) and `precipitation` (mm/yr). Everything downstream that cares about *when* things happen has to guess from those three numbers:

- Rivers have one discharge (`flowAccum`), so there is no difference between a river that runs all year, one that floods every spring from snowmelt, and a wadi that is dry most of the year.
- Precipitation has no season, so a monsoon savanna and an evenly wet grassland with the same annual total look identical to the biome stage.
- Growing season length, the most important number a colony sim can show for a landing site, is not computed at all.
- The season slider and the game clock can read each place's sunlight now ([Planet orbit and rotation](./planet-orbit-and-rotation.md)), but the temperature they turn it into still comes from the cosine.

## Goal

Worldgen computes climate at **S samples across the planet's own year** from the orbit library's sunlight, and stores enough per tile for the biome stage, rivers, the landing-site rating, the season slider and the game to read real seasonality.

## What this builds on

The orbit library (`libs/worldgen/worldgen/orbit/`) is the one model of the sun ([Planet orbit and rotation](./planet-orbit-and-rotation.md), rule 1). This spec adds no second one. It uses:

- `PlanetOrbit` on `GeneratedWorld::orbit`, built at generation before any stage runs: the actual tilt and spin after tides, the year, `dailyMeanIsLocal`, `hasSeasons`.
- `meanInsolation(orbit, windowStart, durationSeconds, place)` (`SunPosition.h`, spec section 7): top-of-atmosphere sunlight averaged over a time window, exact for slow rotators and settled spins as well as fast ones.
- The orbital alignment (`GeneratedWorld::orbitalAlignment`), drawn from the seed and stored in the planet file, so the climate's seasons are fixed to the same orbit the slider and the clock read.
- `PlanetParams::axialTilt` and the actual sidereal day. WOR-1346 moves the climate stages onto the actual spin first; this epic builds on that change.

## Non-Earth requirement

Planets will be far from Earth-like, so nothing here may assume 12 months, a 365-day year, Earth's tilt or named seasons.

- Samples are evenly spaced in **orbit fraction** (the fraction of the year since perihelion, linear in time; the same coordinate as the season slider and the clock), never in calendar months. Each sample's window is `orbitalPeriod / S` centred on its orbit fraction. S is a generation constant, a count of windows, not "months".
- **Sunlight per sample is per latitude where `dailyMeanIsLocal`, and per place otherwise.** On a slow rotator or a settled spin, longitude matters (a permanent day side, Mercury-like hot longitudes), so the stage must take `meanInsolation` per tile, or per a latitude by longitude grid fine enough to interpolate, not per latitude. The fast path is the common case; the slow path is required, not an edge case.
- Zero tilt with a circular orbit gives no seasons (`hasSeasons` false) and every sample equal. High tilt gives polar day and night extremes and poles warmer than the equator over the year above about 54 deg (orbit spec, section 7). High eccentricity gives a planet-wide hot and cold season.
- Thermal inertia (how far temperature lags and damps sunlight) comes from ocean fraction, distance to ocean and atmosphere strength, the continentality inputs AtmosphereStage already uses.
- Seasonal shifts in the wind cells follow the subsolar latitude, which the orbit library gives per sample, not a fixed Earth monsoon band.
- Acceptance is across all presets plus the orbit library's test planets (`OrbitTestPlanets.test.h`: Earth at several eccentricities and tilts, Venus spinning backwards, Mercury in its 3:2 resonance, a synchronous planet) and a zero-tilt circular planet, by internal consistency and the globe view, never by matching Earth observations.

## Design

### Per-sample climate (AtmosphereStage, PrecipitationStage)

- AtmosphereStage computes temperature per tile per sample: the existing mean model plus a seasonal term from that sample's sunlight anomaly (`meanInsolation` for the window minus the place's annual mean), damped and lagged by thermal inertia. The lag is carried by running the samples in orbit order twice (one warm-up year) so the first sample starts from the year's own end, with no state kept after the stage. `temperatureMean` and `temperatureRange` become derived summaries of the samples, so current readers keep working.
- PrecipitationStage runs its moisture sweep per sample with that sample's wind-cell edges. Annual `precipitation` becomes the sum of the samples.
- Cost: the sweep is serial, so S sweeps cost S times the stage. On the slow path, `meanInsolation` integrates with up to `kMaxInsolationSteps` steps, so it is evaluated on a coarse latitude by longitude grid and interpolated, not per tile. WOR-1008 measures both at n=2048 and sets S and the grid.

### Stored fields

Storing S floats per tile per field at n=2048 is too large for the planet file. Store compact derived products, a few bytes per tile:

| Field | Meaning |
|---|---|
| `temperatureLagFraction` | orbit fraction by which the place's temperature peak trails its sunlight peak (from `seasonAt`'s profile); lets the slider and the game turn sunlight into temperature with the right lag |
| `precipSeasonality` | 0..1 concentration of rain in the wettest part of the year |
| `precipPeakFraction` | orbit fraction of the wettest sample |
| `growingSeasonFraction` | fraction of the year warm enough and wet enough to grow (thresholds below) |
| `riverRegime` | enum: Permanent, PermanentWithFloodSeason, Seasonal, Ephemeral |
| `floodFraction` | orbit fraction of peak discharge, for Permanent-with-flood and Seasonal rivers |

Phases are stored as orbit fractions, the slider's and the clock's coordinate, so no reader converts. Growing season is a fraction of the year, not a count of samples, so changing S doesn't change its meaning. PlanetIO's `kFormatVersion` bumps and the Quick Start planet re-bakes.

### Growing season

A window counts as growing when its mean temperature is above a growth threshold and its water supply (rain plus snowmelt plus a soil-water bucket carried between windows) exceeds about half of potential evaporation. The thresholds live in one constants header with their reasoning. They describe what Earth-like plants need; when flora for other biochemistries arrives, the thresholds move onto the flora and biome definitions, not into worldgen branches.

### River regimes

Discharge per window = upstream runoff for that window: rain minus evaporation, plus snowmelt (snow builds in windows below freezing and melts in the first warm ones), plus slow groundwater release (a per-tile reservoir with a fixed drain rate, so rivers do not drop to zero the moment rain stops). Classify each river tile by its least-to-mean and peak-to-mean discharge ratios. Discharge per window is computed in the drainage pass; only the regime and flood fraction are stored.

### Biomes

BiomeStage takes precipitation seasonality as an input: strong seasonality pushes forest toward seasonal forest and savanna; wet all year pushes toward rainforest. This replaces any latitude proxy for "monsoon" now in BiomeStage.

## Consumers

- **Season slider (season-system.md):** temperature at an orbital position is the place's annual mean plus its sunlight anomaly at that position, shifted by `temperatureLagFraction` and scaled by the same damping. Each place's season itself stays the orbit library's `seasonAt`, which is about sunlight; this spec supplies only the temperature.
- **Game clock and weather (game-clock.md, weather.md):** the same temperature rule for the clock's current orbit fraction, plus `precipSeasonality` and `precipPeakFraction` for how wet the season is.
- **Landing-site rating (WOR-369):** growing season and river regime are the headline numbers ("Growing season: 40% of the year", "The river floods once a year").
- **2D rivers and ponds:** `RiverNetwork2D` and `PondNetwork2D` read the regime to size channels and to decide whether an ephemeral bed draws as water or dry sand at the current orbit fraction.
- **Cryosphere:** the positive-degree-day model integrates over the samples instead of the cosine.

## Out of scope

- Weather events (storms, droughts); this is climate, not weather ([Weather](../design/game-systems/world/weather.md)).
- Year-to-year variability.
- Ocean currents; coastal temperature still comes from continentality only.

## Open questions

- S: 12 windows is enough to place a flood season; 8 may be enough and cost a third less. WOR-1008 decides.
- The slow-path grid resolution for `meanInsolation` on settled and slow planets (WOR-1008).
