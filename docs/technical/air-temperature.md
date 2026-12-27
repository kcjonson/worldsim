# Air temperature at a place and time

**Status:** Draft, not built.
**Created:** 2026-12-27
**Tracks:** WOR-1884 (air temperature at a place and date), under WOR-1219 (weather)
**Related:** [Weather](../design/game-systems/world/weather.md) (what this is the first slice of), [Farming, The first build](../design/game-systems/world/farming.md#the-first-build) (its first reader), [Planet orbit and rotation](./planet-orbit-and-rotation.md) (the sun it reads), [Worldgen seasonal climate](./worldgen-seasonal-climate.md) (WOR-1003, which replaces its yearly term)

One pure function of a place and a planet time gives the air temperature in degrees C. A second samples it over a span of time and gives the mean, minimum, and maximum. The first farm's plant grows by that mean. Later weather adds its departures inside the first function, so the second and every reader get them without a change.

Not here: rain, spells, differences between years, soil temperature, frost events, anything saved, and anything the player sees.

## What exists

Each planet cell has `temperatureMean` and `temperatureRange` (0.1 C steps, the range a half-range) and `precipitation` (mm a year). `AtmosphereStage` has already cooled the mean for the cell's height, by 6.5 C a km. `GlacierStage` takes a year as `mean + halfRange * cos(...)` over 12 even steps to decide where land ice lasts, which depends on the spread of temperatures over the year and not on when they fall. `SnowStage` reads the mean alone.

The sun is known for any tilt, eccentricity, and spin (`orbit/`). `PlanetBiomes::at` blends biomes near the line between two cells, but nothing blends a number across a whole cell. `GameSimulation::Args` has the planet's orbit and not the planet, though both callers (`GameScene`, `HeadlessGame`) hold the whole planet.

## The model

```
temperature(place, time) = mean + halfRange * yearShape(latitude, time) + daySwing * dayShape(place, time)
```

`mean`, `halfRange`, and `daySwing` are the place's climate, blended between cells. `yearShape` runs from -1 to 1 and averages 0 over a year. `dayShape` averages 0 over a solar day, so a day's mean is the first two terms.

### The time of year

The yearly term is a cosine, because that is the year worldgen's ice was worked out from. What the cosine lacks is a date for its peak, and that comes from the sun:

1. For each whole degree of latitude, take the daily mean sunlight, averaged round the circle of latitude, at 360 even steps of the year. Keep its first harmonic, the one-cycle-a-year part, as a pair of numbers (cosine and sine). This is 65,160 closed-form evaluations, once, when the planet is loaded.
2. `swing` is that harmonic's peak to trough over the planet's annual mean sunlight. Divide the pair by its own amplitude, or by the amplitude that gives a swing of `kSeasonSwingThreshold` (0.2, `Season.h`) if that is larger.
3. `yearShape` is the pair, interpolated between degrees of latitude, read at the current orbit fraction less the lag.

What follows from it:

- Wherever the sun gives a real season, the year has worldgen's mean, half-range, and spread, so ground that worldgen left free of ice has the warm season worldgen gave it.
- Hemispheres are opposite because their sunlight is. Any tilt works, a backward spin included. With no tilt and an eccentric orbit the whole planet warms together after perihelion.
- With no swing in the sunlight there is no yearly term. **This differs from worldgen**, whose half-range is never zero: `AtmosphereStage` gives land at least 4 C at the equator and 34 C at a pole (at one Earth atmosphere) whatever the tilt. A planet without seasons should have none, and WOR-1003 corrects worldgen's side.
- Near the equator the pair shrinks through zero as one hemisphere's season gives way to the other's, so nothing flips. The equator's two small peaks a year are left out, and a very eccentric planet gets a rounded cosine in place of a short, hot spike, as in worldgen.

`seasonAt` isn't used for this. Its level is stretched to -1 and 1 at every place however small the swing, spends half the year at -1 where there is polar night, and so has neither a mean of 0 nor worldgen's spread.

**The lag.** Temperature trails sunlight by 29 days over land and 56 over ocean on Earth (Stine, Huybers, and Fung 2009, Nature 457, 435). The lag is that of a store of heat with a fixed response time, which carries it to other years:

```
lag = atan(2 pi * kYearResponseDays / yearDays) / (2 pi)        a fraction of the year; kYearResponseDays = 31.7
```

That gives 29 days on Earth's year, 16 on one of 88 days, and never more than a quarter of a year. Only land's figure is used, since nothing stands or grows on the open sea.

### The time of day

The sunlight that drives a day is `max(0, a + b cos h)`: `h` is the hour angle of the real sun, positive after noon, `a = sin(latitude) sin(declination)`, and `b = cos(latitude) cos(declination)`. The air follows it as a store of heat with a response time of `kDayResponseHours` = 4. Over a repeating day that has an exact answer:

```
k     = solarDay / (2 pi * response time)
H     = the geometric half-day, 0 in polar night and pi in polar day
D(h)  = a + b (k^2 cos h + k sin h) / (k^2 + 1)

by day    response(h) = D(h) + C exp(-k (h + H))
by night  response(h) = response(H) exp(-k (h - H))              h counted on from sunset
C         = (D(H) exp(-2k (pi - H)) - D(-H)) / (1 - exp(-2 pi k)),  the value that makes the day repeat; 0 where H is 0

dayShape = (response(h) - dailyMean) / (kReferenceResponse * sqrt(noon)),   0 where noon is 0
dailyMean = (H a + b sin H) / pi,   noon = max(0, a + b),   kReferenceResponse = 0.721
```

`kReferenceResponse` is the response's own range at the equator, on an equinox, in a 24 hour day, so `daySwing` is the day's range there. Dividing by the square root of the noon height keeps low-sun days from going too flat, and the whole term still fades to nothing as the sun stops rising.

Worked numerically for a 24 hour day at an equinox on the equator, the warmest moment is 2.8 hours after noon and the coldest 6 minutes after sunrise. Fits to measured air temperature put the warmest 1.9 to 2.6 hours after noon (Parton and Logan 1981 for Denver and Wann et al. 1985 for North Carolina, as listed in the R package TrenchR), and use the same curve: a sine by day and a decay by night.

- **Any day length.** The range is 0.56 of the reference on a 10 hour day, 1.24 on a 48 hour one, and levels off at 1.39.
- **A sun that stands still.** `k` would be infinite, so `solarDaysPerOrbit == 0` takes its own branch, as the orbit spec requires: the response is the sunlight itself. The day side is always warm and the night side always cold.
- **A backward sun.** `h` is multiplied by the sign of `solarDaysPerOrbit`, so it still runs from morning to evening. At a pole `b` is 0, and there is no daily swing.

On a locked planet this gives at most about 23 C between the two sides, and climate models give more: the night side of an Earth-like one settles near 240 K (Merlis and Schneider 2010, arXiv 1001.5117). Those places need a different yearly mean, not a larger day, and WOR-1003 supplies it by longitude.

### How much a day swings

Dry air swings more, and the planet stores rainfall, so:

```
daySwing = kWetDaySwing + kDryDaySwingExtra * kHalvingRain / (kHalvingRain + precipitation)      6, 10.5 C, 1000 mm a year
```

That is 16.5 C with no rain, 11.25 at 1000 mm, and 9 at 2500. Against measured normals for 1991 to 2020 (the climate tables on Wikipedia), with the model's figure averaged over 12 dates:

| Place | Rain, mm a year | Measured range, C | Model, C |
|---|---|---|---|
| Tamanrasset (Sahara) | 58 | 14.1 | 14.9 |
| Manaus (Amazon) | 2362 | 8.3 | 8.9 |
| Omaha (inland, 41 N) | 809 | 11.5 | 9.9 |

The low-sun part of the year is the weakest fit: 7.1 C at Omaha when the sun is lowest, against 10.2 measured in January. Coasts swing less than this gives, because distance to the sea isn't stored. The thinness of the air isn't counted either.

### Between cells

The cells' middles make a triangulation of the globe. A place takes `mean`, `halfRange`, and `daySwing` from the three middles round it, weighted by its barycentric coordinates in the grid's own flat lattice, the one `PlanetBiomes` measures in. On a line between two triangles only the two shared middles count, so the value is continuous across every cell edge, across the seams of the grid, and round the twelve pentagons. It works the same with 1.7 km cells (Quick Start) and with coarse ones, only over a longer distance.

**Water.** A cell below sea level counts for `kSeaCellWeight` = 0.01 of a land one, and the weights are scaled to add up to 1. A shore place halfway between a land and a sea middle takes 1% from the sea, and far from land the sea's own climate takes over without a step. Lake cells count as land, as `AtmosphereStage` treats them.

**Height.** The blended mean already belongs to the blended height of the cells. A place's own height is left out, because ground has none today. When it has, the term is `lapseRateCPerKm * (blended cell height - ground height) / 1000`, added to `mean`. [Weather](../design/game-systems/world/weather.md) asks for this, and [Chunk height map](./chunk-height-map.md) says no gameplay system reads height, so one of the two has to give way first.

## In the code

### worldgen: the function

New `libs/worldgen/worldgen/globe/AirTemperature.h/.cpp`, beside `PlanetBiomes`:

```cpp
namespace worldgen::globe {

	struct TemperatureSpan {
		double meanCelsius = 0.0;
		double minimumCelsius = 0.0;
		double maximumCelsius = 0.0;
	};

	// For any thread.
	class AirTemperature {
	  public:
		explicit AirTemperature(std::shared_ptr<const GeneratedWorld> world);

		double at(const geometry::globe::Place& place, PlanetTime time) const;

		// From 24 even moments, so for a span of up to one solar day.
		TemperatureSpan over(const geometry::globe::Place& place, PlanetTime start, double seconds) const;
	};

} // namespace worldgen::globe
```

`over` calls the code behind `at` at the middle of each of 24 equal parts, blending the climate once. In the cases tried the 24 moments caught at least 98% of a day's true range. The caller says which day it means: a solar day from midnight, or 24 hours on a planet whose sun stands still.

The three weights come from `cellsAround(grid, direction)`, a function of its own in `globe/CellBlend.h/.cpp`. The chunk height map's design needs the same three cells and weights, and should use it. The constants are named ones in `AirTemperature.cpp`, each with its source, as worldgen's other climate numbers are.

### sim: how a system asks

New `libs/sim/ecs/systems/WeatherSystem.h/.cpp`. It owns the `AirTemperature` and takes the time from `TimeSystem`:

```cpp
explicit WeatherSystem(std::shared_ptr<const worldgen::GeneratedWorld> planet);

double							 airTemperature(world::WorldPoint point) const;
worldgen::globe::TemperatureSpan airTemperatureOver(world::WorldPoint point, double startSimulationSeconds, double seconds) const;
```

It is a system only so others can find it through the world. Its `update` does nothing, and it holds no state. `GameSimulation::Args::orbit` becomes `planet`, a `std::shared_ptr<const worldgen::GeneratedWorld>`, and `TimeSystem` gets its orbit as a pointer into it, which removes the copy both callers make now. `sim` already includes worldgen's headers, so no library gains a dependency.

### The same answer everywhere

- Every sine, cosine, arctangent, and exponential is `foundation::det_math`'s, and the order of every sum is fixed. The simulation will act on the result.
- A place is three whole numbers of about a millimetre. They become a direction in doubles, so precision is the same at the landing, at the far side, and at a pole.
- Nothing is stored, so the simulation checksum and the save gain nothing. A planting's gathered warmth is the planting's own state.

### Cost

A field asks once a game day, which is 24 evaluations. Later 10,000 plants asking once a day make 240,000, and ground points will ask for many places at one moment.

An evaluation is one Kepler solve, one blend, and a handful of trigonometric calls. There is no cache until the benchmark shows a need. If one appears, the first saving is not a cache: the sun's geometry is the same for the whole planet at one moment, so many places can share one solve.

### Seeing it

`/api/state?what=time` gains, in its `view` block, `airTemperatureC` and `dayTemperatureC{mean, minimum, maximum}` for the clock's present day at the centre of the view. The `camera` control picks the place and the `time` verb's `skip` moves the date, so no new verb is needed. Nothing goes in the HUD.

## What replaces what

**WOR-1003 (worldgen seasonal climate).** The yearly harmonic and `kYearResponseDays` are deleted. The yearly term becomes that spec's: the place's sunlight anomaly, scaled by its damping and shifted by the stored `temperatureLagFraction`. `GlacierStage` leaves its cosine in the same change, so the two still agree. Where `dailyMeanIsLocal` is false, that spec's samples also differ by longitude, and so hold part of what `dayShape` holds here. The change must take it out of one of them.

**The rest of weather.** Spells and differences between years are departures added inside `at`. `over` samples `at`, so a day's minimum in a cold snap needs nothing more.

## Build order

### 1. The function

- **Files:** new `globe/CellBlend.h/.cpp`, `globe/AirTemperature.h/.cpp`, `globe/AirTemperature.test.cpp`, and `globe/AirTemperature.bench.cpp` in `libs/worldgen/worldgen/`; `libs/worldgen/CMakeLists.txt`.
- **Tests**, on small made-up planets:
  - 45 N on an Earth: the warmest and coldest daily means are `mean` plus and minus `halfRange`, 29 days (within 2) after the sunlight's peak and low, and the year averages `mean`. 45 S is the same half a year apart.
  - The equator's yearly swing is under half of `halfRange`, with no step on a walk from 10 S to 10 N. A pole has a yearly swing and no daily one.
  - No tilt and no eccentricity: every day the same. No tilt, eccentricity 0.1: the whole planet warmest together, after perihelion. A tilt of 156.56 has the year of 23.44.
  - The warmest moment is 2 to 4 hours after true noon and the coldest within an hour after sunrise, at the equator and 45 N, far from the clock's longitude. Drier cells swing more.
  - Days of 10 and 100 hours and a backward sun are finite and continuous. A locked, circular planet is constant at each place, and warmest under the sun.
  - Walks across cell edges, seams, corners, and round a pentagon, on a coarse and a fine grid with a different climate in every cell: a metre never changes the result by more than the slope between middles allows.
  - A place on the line between a land and a sea cell reads within 5% of the land's climate.
  - A hash of the results over fixed places and times is the same on every CI compiler.
- **Benchmark:** `at` over scattered places, `over` for one day, and the constructor.

### 2. The simulation and the dev view, after item 1

- **Files:** new `ecs/systems/WeatherSystem.h/.cpp` and its test in `libs/sim/`, and `libs/sim/CMakeLists.txt`; `GameSimulation.h/.cpp`, `GameScene.cpp`, and `dev/DevCommandHandler.cpp` in `apps/world-sim/scenes/game/`; `apps/world-sim/headless/HeadlessGame.cpp`; `docs/testing/README.md` and `docs/testing/scenarios/35-day-and-night.md`.
- **Tests:** the system gives the function's answer at the clock's time, before and after a skip. Two headless runs of one game still have equal checksums. Scenario 35 gains a line: at sunrise, in the afternoon, and at night, the view's temperature is lowest, highest, and between.
