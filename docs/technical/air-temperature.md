# Air temperature at a place and time

**Status:** The day's mean is built (item 1 of the build order). The simulation's reading of it (item 2, WOR-1885) and the daily swing are not.
**Created:** 2026-12-27
**Tracks:** WOR-1884 (air temperature at a place and date), under WOR-1219 (weather)
**Related:** [Weather](../design/game-systems/world/weather.md) (what this is the first slice of), [Farming, The first build](../design/game-systems/world/farming.md#the-first-build) (its first reader), [Planet orbit and rotation](./planet-orbit-and-rotation.md) (the sun it reads), [Worldgen seasonal climate](./worldgen-seasonal-climate.md) (WOR-1003, which replaces its yearly term)

One pure function of a place and a planet time gives the mean air temperature of the day round that moment, in degrees C. The first farm's plant, Crop One, grows by it and reads nothing else, so it is all that gets built now. The swing between day and night comes with the rest of weather, because frost needs a day's minimum. Its design is settled below, so that it goes on top of this function and not beside it.

Not here: rain, spells, differences between years, soil temperature, frost events, anything saved, and anything the player sees.

## What exists

Each planet cell has `temperatureMean` and `temperatureRange` (0.1 C steps, the range a half-range) and `precipitation` (mm a year). `AtmosphereStage` has already cooled the mean for the cell's height, by 6.5 C a km. `GlacierStage` takes a year as `mean + halfRange * cos(...)` over 12 even steps to decide where land ice lasts, which depends on the spread of temperatures over the year and not on when they fall. `SnowStage` reads the mean alone.

The sun is known for any tilt, eccentricity, and spin (`orbit/`). `PlanetBiomes::at` blends biomes near the line between two cells, but nothing blends a number across a whole cell. `GameSimulation::Args` has the planet's orbit and not the planet, though both callers (`GameScene`, `HeadlessGame`) hold the whole planet.

## The day's mean

```
dailyMean(place, time) = mean + halfRange * yearShape(latitude, time)
```

`mean` and `halfRange` are the place's climate, blended between cells. `yearShape` runs from -1 to 1 and averages 0 over a year. It is smooth in time and has no day in it, so it needs no midnight and no day length: a reader asks at whatever moment it has.

### The time of year

The yearly term is a cosine, because that is the year worldgen's ice was worked out from. What the cosine lacks is a date for its peak, and that comes from the sun:

1. For each whole degree of latitude, take the daily mean sunlight, averaged round the circle of latitude, at 360 even steps of the year. Keep its first harmonic, the one-cycle-a-year part, as a pair of numbers (cosine and sine). This is 65,160 closed-form evaluations, once, in the constructor.
2. `swing` is that harmonic's peak to trough over the planet's annual mean sunlight. Divide the pair by its own amplitude, or by the amplitude that gives a swing of `kSeasonSwingThreshold` (0.2, `Season.h`) if that is larger.
3. `yearShape` is the pair, interpolated between degrees of latitude, read at the current orbit fraction less the lag.

What follows from it:

- Where the harmonic's swing reaches 0.2, the year has worldgen's mean, half-range, and spread, so ground that worldgen left free of ice has the warm season worldgen gave it. Below 0.2 it fades evenly to no yearly term.
- Hemispheres are opposite because their sunlight is. Any tilt works, a backward spin included. With no tilt and an eccentric orbit the whole planet warms together after perihelion.
- With no swing in the sunlight there is no yearly term. **This differs from worldgen**, whose half-range is never zero: `AtmosphereStage` gives land at least 4 C at the equator and 34 C at a pole (at one Earth atmosphere) whatever the tilt. WOR-1003 corrects worldgen's side.
- On a near-circular orbit the harmonic is weakest near the equator, where one hemisphere's season gives way to the other's, and it shrinks through zero there, so nothing flips.

**The limit, until WOR-1003.** On an eccentric orbit the weak belt moves off the equator. Tilt and eccentricity pull the harmonic opposite ways in one hemisphere, and where they cancel the yearly term fades although the sunlight there still varies. With Earth's tilt and the alignment that cancels most, the belt is about 12 to 23 degrees of latitude at an eccentricity of 0.1, 27 to 39 at 0.2, and 41 to 51 at 0.3, in whichever hemisphere the alignment picks. The cosine also rounds off the short, hot spike a very eccentric planet should have, as worldgen's does.

`seasonAt` isn't used for this. Its level is stretched to -1 and 1 at every place however small the swing, and sits at -1 through a polar night, so it has neither a mean of 0 nor worldgen's spread.

**The lag.** Temperature trails sunlight by a mean of 29 days over land and 56 over ocean on Earth (Stine, Huybers, and Fung 2009, Nature 457, 435). The lag is that of a store of heat with a fixed response time, which carries it to other years:

```
lag = atan(2 pi * kYearResponseDays / yearDays) / (2 pi)        a fraction of the year; kYearResponseDays = 31.7
```

`yearDays` is in 24 hour days. That gives 29 days on Earth's year, 16 on one of 88 days, and never more than a quarter of a year. Treating land as one such store is our choice. Only land's figure is used, since nothing stands or grows on the open sea.

### Between cells

The cells' middles make a triangulation of the globe. A place takes its climate from the three middles round it, weighted by its barycentric coordinates in the grid's own flat lattice, the one `PlanetBiomes` measures in. On a line between two triangles only the two shared middles count, so the value is continuous across every cell edge, across the seams of the grid, and round the twelve pentagons. It works the same with 1.7 km cells (Quick Start) and with coarse ones, only over a longer distance.

**Water.** A cell below sea level counts for `kSeaCellWeight` = 0.01 of a land one (our choice), and the weights are scaled to add up to 1. A shore place halfway between a land and a sea middle takes 1% from the sea, and far from land the sea's own climate takes over without a step. That change is squeezed close to the sea cell's middle, where the slope can be 100 times the plain one. Lake cells count as land, as `AtmosphereStage` treats them.

**Height stays out** until a system may read it: rule 6 of [Chunk height map](./chunk-height-map.md) stands, and no gameplay system reads height. The blended mean already belongs to a height. If the rule changes, the term is `lapseRateCPerKm * (blended surface - ground height) / 1000`, added to `mean`. The blended surface must be the one each stored mean was cooled for: bedrock plus land ice, measured from sea level, and never below it. The ice it was cooled for is that of worldgen's first pass, which the planet file doesn't keep.

## In the code

### worldgen: the function

New `libs/worldgen/worldgen/globe/AirTemperature.h/.cpp`, beside `PlanetBiomes`:

```cpp
namespace worldgen::globe {

	// For any thread.
	class AirTemperature {
	  public:
		// Throws std::invalid_argument for a planet without its elevation, temperature mean, and temperature range.
		explicit AirTemperature(std::shared_ptr<const GeneratedWorld> world);

		// The mean of the day round `time`, in degrees C.
		double dailyMean(const geometry::globe::Place& place, PlanetTime time) const;
	};

} // namespace worldgen::globe
```

The three cells and their weights come from `cellsAround(grid, direction)`, a function of its own in `globe/CellBlend.h/.cpp`. The chunk height map blends between the same middles but specifies its weights differently (on the plane through the three middles), so it can't take these without a change to its design.

### sim: how a system asks

New `libs/sim/ecs/systems/WeatherSystem.h/.cpp`. It owns the `AirTemperature` and takes the time from `TimeSystem::planetTime()`:

```cpp
explicit WeatherSystem(std::shared_ptr<const worldgen::GeneratedWorld> planet);

double dailyMeanTemperature(world::WorldPoint point) const; // now
double dailyMeanTemperature(world::WorldPoint point, PlanetTime time) const; // with crops
```

It is a system only so others can find it through the world. Its `update` does nothing, and it holds no state. `GameSimulation::Args::orbit` becomes `planet`, a `std::shared_ptr<const worldgen::GeneratedWorld>`, and `TimeSystem` gets its orbit as a pointer into it, which removes the copy both callers make now. `sim` already includes worldgen's headers, so no library gains a dependency.

**When a crop ticks.** Once a game day. Where the sun stands still no day ever ends, so crops there tick every 24 hours of game time.

### The same answer everywhere

- Every sine, cosine, and arctangent is `foundation::det_math`'s, and the order of every sum is fixed. The simulation will act on the result.
- A place is three whole numbers of about a millimetre. They become a direction in doubles, so precision is the same at the landing, at the far side, and at a pole. At a seam of the grid the lookup may move a place by about 0.7 m, since `SphereGrid` clamps what falls 1e-7 outside a rhombus.
- Nothing is stored, so the simulation checksum and the save gain nothing. A planting's gathered warmth is the planting's own state.

### Cost

A field asks once a game day. Later, 10,000 plants would ask 10,000 times a day. Each is one blend and a few trigonometric calls, with no Kepler solve, since the yearly term reads the orbit fraction alone. There is no cache until the benchmark shows a need.

### Seeing it

`/api/state?what=time` gains `dailyMeanTemperatureC` in its `view` block, for the centre of the view. The `camera` control picks the place and the `time` verb's `skip` moves the date, so no new verb is needed. Nothing goes in the HUD.

## The daily swing, with the rest of weather

Not in the build order below. It adds two functions to `AirTemperature`:

```cpp
double		at(const geometry::globe::Place& place, PlanetTime time) const;
DayExtremes extremes(const geometry::globe::Place& place, PlanetTime start, double seconds) const; // lowest and highest
```

`at` is `dailyMean(place, time) + daySwing * dayShape(place, time)`, and `extremes` samples `at`. A day's mean is always `dailyMean`, never an average of samples. Spells and differences between years are departures added inside `dailyMean`, so all three functions carry them and there is one path. `WeatherSystem` then needs the planet time of a past moment, which `TimeSystem` doesn't give today: `planetTimeAt(simulationSeconds)` goes in with [Crops](./crops.md), which step through the days a skip in time crosses.

### The time of day

The sunlight that drives a day is `max(0, a + b cos h)`: `h` is the hour angle of the real sun, positive after noon, `a = sin(latitude) sin(declination)`, and `b = cos(latitude) cos(declination)`. The air follows it as a store of heat with a response time of `kDayResponseHours` = 4 (our choice). Over a repeating day that has an exact answer:

```
k     = solarDay / (2 pi * response time)
H     = the geometric half-day, 0 in polar night and pi in polar day
D(h)  = a + b (k^2 cos h + k sin h) / (k^2 + 1)

by day    response(h) = D(h) + C exp(-k (h + H))
by night  response(h) = response(H) exp(-k (h - H))              h counted on from sunset
C         = (D(H) exp(-2k (pi - H)) - D(-H)) / (1 - exp(-2 pi k)),  the value that makes the day repeat; 0 where H is 0

dayShape = (response(h) - dailySun) / (kReferenceResponse * sqrt(noon)),   0 where noon is 0
dailySun = (H a + b sin H) / pi,   noon = max(0, a + b),   kReferenceResponse = 0.721
```

`kReferenceResponse` is the response's own range at the equator, on an equinox, in a 24 hour day, so `daySwing` is the day's range there. Dividing by the square root of the noon height keeps low-sun days from going too flat (our choice), and the term still fades to nothing as the sun stops rising.

On that same day the warmest moment is 2.8 hours after noon and the coldest 6 minutes after sunrise. The R package TrenchR lists 1.9 hours after noon for Denver and 2.6 for North Carolina, crediting Parton and Logan (1981) and Wann et al. (1985); we haven't read either paper.

- **Any day length.** The range is 0.56 of the reference on a 10 hour day, 1.24 on a 48 hour one, and levels off at 1.39.
- **A sun that stands still.** `k` would be infinite, so `solarDaysPerOrbit == 0` takes its own branch, as the orbit spec requires: the response is the sunlight itself. The day side is always warm and the night side always cold, by at most about 23 C. That is probably too little: in the models of Merlis and Schneider (2010, arXiv 1001.5117) the night side of a locked Earth-like planet does not fall below about 240 K. The rest belongs in the yearly mean by longitude, from WOR-1003.
- **A backward sun.** `h` is multiplied by the sign of `solarDaysPerOrbit`, so it still runs from morning to evening. At a pole `b` is 0, and there is no daily swing.

**How exact it is.** The answer holds the sun's declination still through the day. Tried in a script on dry ground, on Earth's year, with 24 even samples for `extremes`: on a 24 hour day the swing averages 0 within 0.03 C and the samples miss at most 0.2 C of the range. On a solar day of 45 Earth days the swing averages up to 0.7 C off 0 at latitudes up to 60 and 1.3 C nearer the poles, and the samples miss up to 1.5 C, which near a pole can be the whole of a small range. So on long days `extremes` needs more samples, with the count settled when it is built, and `dailyMean` is not quite the average of `at`.

### How much a day swings

Dry air swings more, and the planet stores rainfall, so:

```
daySwing = kWetDaySwing + kDryDaySwingExtra * kHalvingRain / (kHalvingRain + precipitation)      6, 10.5 C, 1000 mm a year
```

That is 16.5 C with no rain, 11.25 at 1000 mm, and 9 at 2500. The form and its three numbers are our choice, fitted by hand to the three places here, so the table shows the fit and doesn't test it. The measured ranges are 1991 to 2020 normals from the places' Wikipedia articles, and the model's are averages over 12 dates.

| Place | Rain, mm a year | Measured range, C | Model, C |
|---|---|---|---|
| Tamanrasset (Sahara) | 58 | 14.1 | 14.9 |
| Manaus (Amazon) | 2362 | 8.3 | 8.9 |
| Omaha (inland, 41 N) | 809 | 11.5 | 9.9 |

The low-sun part of the year fits worst: 7.1 C at Omaha when the sun is lowest, against 10.2 measured in January. Coasts swing less than this gives, because distance to the sea isn't stored. The thinness of the air isn't counted either.

### Its tests

- The warmest moment is 2 to 4 hours after true noon and the coldest within an hour after sunrise, at the equator and 45 N, far from the clock's longitude. Drier cells swing more. A pole has no daily swing.
- Days of 10 and 100 hours and a backward sun are finite and continuous. A locked planet on a circular orbit is constant at each place, and warmest under the sun.
- On a 24 hour day the average of `at` over a solar day is `dailyMean` within 0.05 C.

## When WOR-1003 lands

The yearly harmonic and `kYearResponseDays` are deleted. The yearly term becomes that spec's: the place's sunlight anomaly, scaled by its damping and shifted by the stored `temperatureLagFraction`. `GlacierStage` leaves its cosine in the same change, so the two still agree. Where `dailyMeanIsLocal` is false, that spec's samples also differ by longitude, and so hold part of what `dayShape` holds. The change must take it out of one of them.

## Build order

### 1. The day's mean

- **Files:** new `globe/CellBlend.h/.cpp`, `globe/AirTemperature.h/.cpp`, `globe/AirTemperature.test.cpp`, and `globe/AirTemperature.bench.cpp` in `libs/worldgen/worldgen/`; `libs/worldgen/CMakeLists.txt`.
- **Tests**, on small made-up planets with Earth's year and a tilt of 23.44 unless given:
  - Eccentricity 0, 45 N: the warmest and coldest daily means are `mean` plus and minus `halfRange`, 29 days (within 1) after the sunlight's peak and low, and the year averages `mean`. 45 S is the same half a year apart. An eccentricity of 0.0167 moves the two lags apart (32.7 and 25.2 days with perihelion at the equinox), so the lag is tested on the circle.
  - Eccentricity 0.0167, perihelion at a season angle of 283 degrees: the equator's yearly amplitude is under half of `halfRange`, with no step on a walk from 10 S to 10 N. A pole has the full one.
  - No tilt and no eccentricity: every day the same. No tilt, eccentricity 0.1: the whole planet warmest together, after perihelion. A tilt of 156.56 has the year of 23.44.
  - Walks across cell edges, seams, corners, and round a pentagon, on a coarse and a fine grid. With land in every cell, a step changes the result by no more than 1.35 times the steepest slope between two middles, times the step and 0.7 m of place error. The 1.35 is there because straight up a triangle is steeper than along its sides: 1.155 times where its corners are 60 degrees, 1.236 at a pentagon, where they are 72, and a little more on coarse grids. With sea cells among them, by no more than 100 times that.
  - A place on the line between a land and a sea cell reads within 5% of the land's climate.
  - The constructor throws for a planet missing any of its three fields.
  - A hash of the results over fixed places and times is the same on every CI compiler.
- **Benchmark:** `dailyMean` over scattered places, and the constructor.

### 2. The simulation and the dev view, after item 1

- **Files:** new `ecs/systems/WeatherSystem.h/.cpp` and `WeatherSystem.test.cpp` in `libs/sim/`, and `libs/sim/CMakeLists.txt`; `world/GameSimulation.h/.cpp`, `GameScene.cpp`, and `dev/DevCommandHandler.cpp` in `apps/world-sim/scenes/game/`; `apps/world-sim/headless/HeadlessGame.cpp`; `docs/testing/README.md` and `docs/testing/scenarios/35-day-and-night.md`.
- **Tests:** the system gives the function's answer at the clock's time, before and after a skip. Two headless runs of one game still have equal checksums. Scenario 35 gains a line: the view's daily mean is there, and differs after a skip of 60 days.
