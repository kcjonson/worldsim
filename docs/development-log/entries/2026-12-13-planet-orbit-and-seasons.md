# 2026-12-13 - Planet orbit and seasons: the sim and data model (WOR-50)

## Summary

WOR-50, "Season and day/night model (sim + data)", is complete. A planet now has an axial tilt, a seed-drawn orbital alignment and a derived orbit: the year, the spin after tidal braking, the true sun at any place and time, per-place seasons, and a planet clock. The climate stages read the actual sidereal day. Nothing shows in the game yet; that is WOR-744 and WOR-749.

## Details

### What was built

Five PRs, in order:

| PR | Ticket | What |
|---|---|---|
| #637 | WOR-746 | Spec, [Planet orbit and rotation](../../technical/planet-orbit-and-rotation.md); `game-clock.md`, `season-system.md` and `planet-parameters.md` updated to match |
| #650 | WOR-1344 | Planet data: axial tilt, orbital alignment, physical constants, file format bump |
| #655 | WOR-1345 | The orbit library |
| #661 | WOR-1349 | River channel fix, found when the Quick Start landing moved |
| #665 | WOR-1346 | Climate stages read the actual sidereal day |

Planet data (#650):
- `libs/worldgen/worldgen/data/PhysicalConstants.h` holds every physical constant, and `derive()` reads it. The AU is the IAU value 1.495978707e11 (was 1.496e11).
- `PlanetParams::axialTilt`, 0 to 180 degrees, default 23.4. `validate()` checks the range and that perihelion clears the star. The world creator has an Axial Tilt slider under Rotation.
- `GeneratedWorld::orbitalAlignment` (season angle and noon longitude at perihelion) is drawn from the seed at the start of generation and stored in the planet file.
- `PlanetIO` format goes up one version: `axialTilt` after `rotationRate`, the alignment after `seaLevelMeters`. Old files are rejected and regenerated.
- `LatLon` is one type in `worldgen/data/LatLon.h`; planet-view's float copy is gone. `DerivedPlanetValues::rotationPeriodSeconds` is removed.

Orbit library (#655), in `libs/worldgen/worldgen/orbit/`:
- `PlanetOrbit`: `derivePlanetOrbit` (Kepler year, tidal despinning, tilt settling, signed solar days per orbit, the eccentricity-aware fast-rotation rule, season profiles).
- `SunPosition`: `sunAt`, `meanInsolation`, `orbitFractionAtSeasonAngle`, `nextSunEvent` (every true noon and midnight, found by bisection).
- `Season`: `seasonAt` returns phase, swing and whether the place has a seasonal swing. The window average is closed form.
- `PlanetClock`: `startClock` (a silent snap to sunrise, a morning fallback, the zero-rate branch) and `readClock`.
- `GeneratedWorld::orbit` is derived after generation and on load, and is not stored.
- The creator shows the actual sidereal and solar day, the actual tilt and the year under the starting values. The default `rotationRate` is now 0.946165, so the default planet's day lands on 24.000 h after tides.
- 59 new orbit tests cover every row of the spec's worked checks within tolerance. The bit-identity hash is pinned from MSVC, so CI's Clang had to confirm it.

Climate (#665):
- `setPlanet(GeneratedWorld&, PlanetParams)` fills params, derived, alignment and orbit in one place; `PlanetGenerator` and the climate stage test fixtures use it.
- `AtmosphereStage` (equator-pole contrast, cell edges, wind factor) and `PrecipitationStage` (cell edges) read `circulationRotationDays(orbit)`, the actual sidereal day in Earth days. Nothing reads `rotationRate` for climate any more.
- A non-positive day means the orbit was never derived, and generation throws `GenerationError`.
- The `ClimateField` cell-edge comment had fast and slow swapped; fixed.

### Decisions

- Tidal despinning is constant-Q, and the spin settles to the half-integer resonance. There is no tidally locked state; the math handles a solar rate of exactly 0, and on an endless day Day N stays at 1 while the hours keep counting.
- Axial tilt past 90 degrees means the planet spins backwards. `rotationRate` stays positive and sidereal.
- The year comes from the semi-major axis and star mass, so it is not a free value.
- Everything uses det_math, with no std transcendentals, so results are bit-identical across platforms.
- Seasons are data. `seasonAt` returns a phase and a swing, with no names; the UI never gets a season name from the model. A place with a swing too small to matter has no seasons.
- Circulation clamps at a 100-day rotation (`kSlowestModelledRotationDays`, the creator's slowest starting spin), infinity included, before any division. The climate model is not valid past that.
- The orbit is derived, never stored, so a planet file can't disagree with its own physics.

### Golden hash and landing moves

- #650: the golden `worldHash` moved. Putting the AU back to 1.496e11 restores the old value, so the AU change accounts for all of it (`solarConstant` shifts about 0.003%).
- #655: the hash moved again. Putting `rotationRate` back to 1.0 restores it, so the default change accounts for all of it.
- #665: the hash moved a third time. The default planet's actual day is 0.99729 Earth days against 0.946165 at formation, so the Hadley edge moves from 29.86 to 29.99 degrees. Switching just the two stage reads back restores the old value. All 49 worldgen Heavy tests pass; no biome or climate gate was touched.
- The Quick Start landing moved about 3.8 km, to a neighbouring river tile (landing-sites.md has the numbers). It still lands on a TemperateDeciduousForest river. Landings after #655 and #665 held, with only the river distance shifting (27.14 m to 27.08 m at #665).
- The new landing sits on a river tile centre where two segments meet in an acute V, so the inner banks of the 20 m channel cross. `finishVectorRing` dropped any self-overlapping ring whole, so every chunk around the landing lost its water: a dry tan channel with trees in it, no nav block, no flora exclusion (#661).
- The fix: `simpleOutlines` in `TerrainChannelBuilder` passes a simple ring through and runs a non-simple one through `geometry::unionOfFills` (nonzero). The drop path is deleted, and pond rims use the same path. `unionOfFills` takes `OutlineDetail::Exact` so neighbouring chunks pin the same border crossings. Simple rings are untouched, so worldgen and planet output did not move.
- Quick Start before the fix dropped 4 channel rings; after it, 60 built and 0 dropped. Five sweeps at Quick Start and four generated sites built 312 rings, 0 dropped. A hole of 0.25 m2 or more inside a union is drawn as water with a warning (`terrain-polygons-architecture.md` D7); none appeared.
- The shared `planets/quickstart.wsplanet` was rebaked after #655 and again after #665 (worldHash 0x847c92a11bf1fd77). It was swapped in by rename, so worktrees that hardlinked the old file keep their copy until they restage.

## Related Documentation

- [Planet orbit and rotation](../../technical/planet-orbit-and-rotation.md)
- [Season system](../../design/features/season-system.md)
- [Game clock](../../design/features/game-clock.md), [Planet parameters](../../design/features/world-generation/planet-parameters.md)
- [Landing sites](../../technical/landing-sites.md), [Terrain polygons architecture](../../technical/organic-terrain/terrain-polygons-architecture.md)
- [Game clock spec entry](./2026-12-11-game-clock-spec.md)

## Next Steps

- WOR-744: day/night cycle and seasons in the game.
- WOR-749: time of day, season simulation and day/night visuals. It also replaces the HUD "SPRING" label, since seasons have no names.
- WOR-771: climate effects of seasons.
- Open bugs: WOR-1353, WOR-1364, WOR-1347.
