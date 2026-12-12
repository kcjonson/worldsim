# Planet orbit and rotation

**Created:** 2026-12-11
**Companions:** [Game clock](../design/features/game-clock.md) (how the planet's day and year become time in the game), [Season system](../design/features/season-system.md) (the orbital position slider and the globe's seasonal snow), [Planet parameters](../design/features/world-generation/planet-parameters.md) (the creator's inputs), [World generation implementation](./world-generation-implementation.md) (PlanetParams, derive(), det_math)

The math that turns a generated planet into its year, its day, and where its sun is: the orbit from Kepler, the spin after tides have worked on it, the sun's position and sunlight at any place and time, seasons named by each place's own sunlight, and the clock's day count. Worldgen calls it at generation time for seasonal climate samples and the globe's orbital position slider; the game calls it every time it asks about the sun. It is one set of pure functions of the stored planet data, a time, a latitude and a longitude, in `worldgen`, on `det_math`.

Terms: the **year** is the orbital period. A **solar day** is the time from one noon to the next at a place, as against the **sidereal day**, one turn of the planet against the stars. The **season angle** is the sun's longitude seen from the planet, measured round the orbit from the northern spring equinox (0 at the equinox, 90 deg at the northern summer solstice); astronomers call it L_s. **Perihelion** is the orbit's closest approach to the star. The **orbit fraction** is the fraction of the year since perihelion, linear in time. **North** is the pole the planet spins counterclockwise around seen from above it (the right-hand rule).

---

## 1. Rules

1. One function answers every question about the sun: worldgen's seasonal samples, the globe's slider, the game clock, the light level, plants, colonists, the HUD. Nothing keeps a second model of the sun.
2. Every function here is a pure function of stored planet data (PlanetParams and the planet's orbital alignment), a time, and a place. Nothing reads or keeps state.
3. All transcendental math is `foundation::det_math` (sin, cos, atan2, asin, sqrt). No `std::sin`, `cos`, `tan`, `exp` or `pow`. `std::sqrt`, `std::floor` and `std::fmod` are allowed: IEEE 754 makes sqrt correctly rounded and fmod and floor exact, so they are the same on every platform. acos is `atan2(sqrt((1 - x)(1 + x)), x)`. Worldgen output feeds WorldHash and the sim reads the sun, so both need bit-identical answers.
4. Angles reach sin and cos only after their cycle count is wrapped into one turn. `det_math::sin` and `cos` are valid for |x| <= 2^20 rad, and an Earth's spin passes that in about 450 years.
5. Nothing divides by a solar rate or a solar day. A solar rate of exactly zero (the sun standing still over each place) and any long solar day go through the same code as an Earth day.
6. The axial tilt runs 0 to 180 deg under the right-hand rule. Above 90 the planet spins backwards against its orbit. The sidereal rotation is always positive. There is no negative rotation period.
7. The year is derived from the orbit by Kepler's third law and is never an input.
8. The game clock runs on even mean solar time; the sun's position comes from the real geometry, so solar noon drifts round the clock through the year (the equation of time). There is no separate equation-of-time feature.
9. Seasons are named per place from that place's own sunlight cycle. The astronomical season angle is exposed beside it, never instead of it.
10. There is no tidally locked state or flag anywhere. A planet whose tides have settled its spin has a solar rate of zero, and that is all.

## 2. What is a parameter and what is derived

| Value | Kind | Where it lives | Notes |
|---|---|---|---|
| `starMass`, `starRadius`, `starTemperature`, `starAge` | creator input | PlanetParams | |
| `planetMass`, `planetRadius`, `planetAge` | creator input | PlanetParams | |
| `semiMajorAxis`, `eccentricity` | creator input | PlanetParams | eccentricity 0 to 0.95 |
| `rotationRate` | creator input | PlanetParams | the initial sidereal rotation period in Earth days, > 0 |
| `axialTilt` | creator input | PlanetParams | the initial tilt, degrees, 0 to 180, default 23.4 |
| `seasonAngleAtPerihelionDegrees` | generated from the seed | GeneratedWorld, stored in the planet file | uniform 0 to 360 |
| `noonLongitudeAtPerihelionDegrees` | generated from the seed | GeneratedWorld, stored in the planet file | uniform 0 to 360 |
| Year length | derived on load | `PlanetOrbit` | Kepler's third law, section 3 |
| Stellar luminosity, flux at the semi-major axis | derived on load | `DerivedPlanetValues::solarConstant` (existing) | Stefan-Boltzmann from starRadius and starTemperature |
| Actual sidereal spin, actual tilt | derived on load | `PlanetOrbit` | tidal despinning, section 4 |
| Solar days per year, solar day | derived on load | `PlanetOrbit` | section 5 |
| Season profile by latitude, whether the planet has seasons | derived on load | `PlanetOrbit` | section 9 |
| Orbit fraction and clock start of the first landing | chosen at the first landing | the game save | section 10 |

### Where the orbital alignment lives

Which season angle falls at perihelion, and which longitude has noon at perihelion, are not something the player sets: worldgen draws both from the planet seed, `foundation::deriveSeed(params.seed, kOrbitalAlignmentStream)` with a stream id distinct from every stage index, each uniform over 0 to 360 deg. They are generated data, so they persist in the planet file: a later change to how they are drawn must not move an existing planet's seasons or turn its hot side.

They live in `GeneratedWorld`, beside `seaLevelMeters`, not in PlanetParams. PlanetParams is what the creator sets and `validate()` checks, and a value the creator never shows or sets doesn't belong in it; sea level is the same kind of thing, an output of generation stored with the planet.

The noon longitude is drawn because a slowly turning planet needs it: on a planet whose spin tides have settled, it is the longitude that faces the star forever, and its climate depends on it. On a fast-turning planet it only sets the clock's starting hour, which the first landing moves anyway (section 10).

### Where the actual spin and tilt live

The actual spin and tilt are derived on load from PlanetParams, the same way `derive()` builds `DerivedPlanetValues`, and are not stored. The despinning model is a pure function of stored parameters on `det_math`, so deriving gives the same bits on every load and every machine, and nothing stored can disagree with the parameters it came from. A change to the despinning model, the resonance rule or their constants changes the spin of planets already saved, whose climate was baked with the old spin, so such a change bumps `kFormatVersion` like any change to the planet format.

## 3. The orbit

Constants: `kSunGravitationalParameter = 1.32712440018e20` m^3/s^2 (GM of the Sun, known to 11 digits where G alone is known to 5), `kAstronomicalUnitMeters = 1.495978707e11` (IAU 2012, exact), `kEarthMassInSolarMasses = 3.986004418e14 / 1.32712440018e20` (the ratio of the two GMs, 3.0035e-6). `derive()` takes the same AU constant, so there is one.

```
GM            = kSunGravitationalParameter * (starMass + planetMass * kEarthMassInSolarMasses)
a             = semiMajorAxis * kAstronomicalUnitMeters
orbitalPeriod = 2 pi sqrt(a^3 / GM)                     seconds
meanMotion n  = 2 pi / orbitalPeriod                    rad/s
```

The flux at the semi-major axis is the existing `DerivedPlanetValues::solarConstant` (L = 4 pi R^2 sigma T^4 from starRadius and starTemperature, over 4 pi a^2). At distance r it is `solarConstant * (a/r)^2`; averaged over an eccentric year it is `solarConstant / sqrt(1 - e^2)`.

### Position at a time

```
orbitFraction = frac(orbitCycles)                       0 at perihelion, linear in time
M  = wrap(2 pi orbitFraction)                           mean anomaly, (-pi, pi]
solve M = E - e sin E                                   eccentric anomaly E
nu = 2 atan2( sqrt(1+e) sin(E/2), sqrt(1-e) cos(E/2) )  true anomaly
r/a = 1 - e cos E
a/r = (1 + e cos nu) / (1 - e^2)
seasonAngle = wrap(nu + seasonAngleAtPerihelion)
```

Kepler's equation: start at `E0 = M + 0.85 e sign(M)` (Danby 1987, Celest. Mech. 40, 303, safe for every e below 1), then Newton steps `E -= (E - e sin E - M) / (1 - e cos E)`. The denominator is at least 1 - e = 0.05 at the largest eccentricity. Run exactly 8 steps, no early exit: for e <= 0.95 the residual is below 1e-12 rad well before that (quadratic convergence from Danby's start; Meeus, Astronomical Algorithms, 2nd ed., ch. 30), and a fixed count makes the cost and the bits the same for every input.

### Season angle to time

For a worldgen sample placed at a chosen season angle (the inverse, closed form, no iteration):

```
nu = seasonAngle - seasonAngleAtPerihelion
E  = 2 atan2( sqrt(1-e) sin(nu/2), sqrt(1+e) cos(nu/2) )
M  = E - e sin E
orbitFraction = frac(M / (2 pi))
```

Seasons are unequal in length on an eccentric orbit (Kepler's second law), so samples evenly spaced in season angle are not evenly spaced in time; averages over them weight each by its duration.

## 4. Tidal despinning

The star's tides brake the planet's spin toward an equilibrium. Worldgen models it so a planet close to a dim star arrives with its spin settled, and the creator shows the result.

### The model

Constant tidal quality factor (constant-Q), after Gladman et al. 1996 (Icarus 122, 166, "Synchronous locking of tidally evolving satellites"). Under constant Q the despinning torque does not depend on the spin rate, so the spin changes linearly in time at

```
spinChangeRate D = 3 k2 G starMassKg^2 R^5 / (Q I a^6)       rad/s per second
I = momentOfInertiaFactor * planetMassKg * R^2
```

with R the planet's radius in metres and a the semi-major axis in metres. Gladman's time to lock is the initial spin over D.

| Constant | Value | Source |
|---|---|---|
| `kTidalLoveNumber` (k2) | 0.30 | Earth's measured k2 (about 0.30; IERS Conventions 2010). Gladman's homogeneous-body formula with a rigidity of 3e10 Pa gives about 0.8 for an Earth; a fixed measured value replaces the rigidity term, so rigidity is not a separate constant |
| `kTidalQualityFactor` (Q) | 100 | Gladman et al. 1996, the usual rocky-planet value |
| `kMomentOfInertiaFactor` | 0.3308 | Earth's (Williams 1994, AJ 108, 711) |
| G | 6.67430e-11 m^3 kg^-1 s^-2 | CODATA 2018 |
| Solar mass | `kSunGravitationalParameter / G` kg | |
| Earth mass, radius | 5.9722e24 kg, 6.371e6 m | the radius `derive()` already uses |

Every planet takes the same constants, whatever its size; that is the first approximation.

### The equilibrium spin

A rocky planet with a permanent bulge is captured in a spin-orbit resonance, a whole or half-whole number of turns per orbit, rather than spinning at the smooth pseudo-synchronous rate a fluid body settles to (Mercury, in its 3:2 resonance, is the example; Correia and Laskar 2004, Nature 429, 848). The pseudo-synchronous rate (Hut 1981, A&A 99, 126) still says which resonance: the equilibrium is the half-integer nearest to it, never below 1.

```
x = e^2
pseudoSynchronous = (1 + 7.5 x + 5.625 x^2 + 0.3125 x^3) / ((1 + 3 x + 0.375 x^2) (1 - x) sqrt(1 - x))
equilibriumSpinPerOrbit = max(1, floor(2 pseudoSynchronous + 0.5) / 2)
```

This gives 1:1 (synchronous) for e below about 0.2, 3:2 from there to about 0.33 (Mercury's e = 0.2056 gives 3:2, as observed), and higher resonances above. Because the result is an exact half-integer, a settled planet's spin per orbit is exactly 1 or 1.5, and its solar rate comes out exactly zero or exactly half an orbit (section 5).

### Applying it

Spin is treated as one signed rate about the orbit's axis: positive when the planet turns the same way it orbits (tilt at most 90), negative when it turns backwards.

```
s0 = (axialTilt <= 90) ? +1 : -1
w0 = s0 * 2 pi / (rotationRate * 86400)                 initial signed spin, rad/s
wEq = equilibriumSpinPerOrbit * n
gap = |w0 - wEq|
settle = D * planetAge * secondsPerYear                 the spin change the planet's age allows
w  = (settle >= gap) ? wEq : w0 + sign(wEq - w0) * settle
tidalSettlingTimeYears = gap / D / secondsPerYear
```

The actual tilt:

- Settled (`settle >= gap`): 0. Tides drive a settled planet's tilt to its Cassini state, which is near zero for these planets, and Heller, Leconte and Barnes 2011 (A&A 528, A27) find the tilt erodes as fast as or faster than the spin settles near dim stars.
- Not settled: the initial tilt measured from the nearer end, `tiltLine = min(axialTilt, 180 - axialTilt)`, reported as `tiltLine` when `w >= 0` and `180 - tiltLine` when `w < 0`. The tilt line doesn't move; the right-hand pole flips when braking carries a backward spin through zero.

The actual sidereal spin is `|w|`, kept as `siderealRotationsPerOrbit = |w| / n`. A spin of exactly zero is allowed: the planet doesn't turn against the stars, and its solar day is the year (section 5).

What it leaves out, each a deliberate simplification:

- The orbit is fixed: no migration, no circularization (for planets circularization is slower than despinning).
- Atmospheric thermal tides, which can hold a thick-atmosphere planet away from synchronous spin (Venus; Leconte et al. 2015, Science 347, 632), are not modelled.
- No moons.
- The tilt doesn't change before the spin settles. For a fast rotator the tidal change in tilt is small and can go either way.

### Checks on the model

- Earth at 1 AU from the Sun, 4.5 Gyr, starting from a 23.934 h sidereal day: D = 2.77e-23 rad/s^2, the spin slows by 5.4%, and the day ends at 25.30 h sidereal, 25.37 h solar. Not settled; tilt unchanged.
- An Earth at 0.1 AU from a 0.3 solar-mass star (year 21.09 d), starting from a 24 h day: settles in 8.8e5 years, so synchronous, tilt 0, solar rate exactly 0.
- A Mercury-sized body (0.0553 Earth masses, 0.383 Earth radii) at 0.387 AU from the Sun, starting from 24 h: settles in 2.75e8 years.

## 5. Spin, the solar day, and the sun's longitude

```
s = (actualTilt <= 90) ? +1 : -1                        decided on degrees, never on cos(tilt)
solarDaysPerOrbit = siderealRotationsPerOrbit - s       signed; 0 means the sun stands still
solarDaySeconds   = orbitalPeriod / |solarDaysPerOrbit| (+infinity when solarDaysPerOrbit == 0)
```

This is `1/P_solar = 1/P_sidereal - 1/P_orbit` (Wikipedia "Synodic day", "Solar time") in rates per orbit, extended past 90 deg of tilt: over one orbit the sun's right ascension goes once round the spin axis, forwards when the tilt is under 90 and backwards over it. A negative `solarDaysPerOrbit` means the sun crosses the sky backwards, rising in the local west; with the right-hand rule that happens only to a planet turning slower than it orbits. At a tilt of exactly 90 the mean solar day is ill-defined (the sun passes over the poles), and s = +1 is a convention; the sun's position still comes out right, because it comes from geometry (below), never from a mean rate alone. `solarDaySeconds` is for display and for the clock's division into days; no formula divides by it.

### The sun over the planet at a time

```
orbitCycles    = startOrbitFraction + secondsSinceStart / orbitalPeriod     (section 10)
rotationCycles = siderealRotationsPerOrbit * orbitCycles
rightAscension(angle) = atan2(cos(tilt) sin(angle), cos(angle))
noonLongitude  = wrap( noonLongitudeAtPerihelion
                     + rightAscension(seasonAngle) - rightAscension(seasonAngleAtPerihelion)
                     - 2 pi frac(rotationCycles) )
hourAngle      = wrap(longitude - noonLongitude)          0 at true noon, > 0 afternoon
```

`noonLongitude` is the longitude where the true sun is on the meridian; the subsolar point is (declination, noonLongitude). Both cycle counts are counted from the perihelion of the landing year, the one the orbital alignment refers to (section 10). A settled synchronous planet has `rotationCycles == orbitCycles`, so its noon longitude stays put but for the equation of time: on an eccentric orbit it rocks east and west once a year by the equation of the centre, about +-2e rad (libration in longitude). Nothing special-cases it.

Precision: after 1000 years an Earth's `rotationCycles` is about 3.7e5, whose spacing in a double is 6e-11 of a turn (5 microseconds); its `orbitCycles` is about 1000, spaced 1e-13 of a year apart. Centuries of play cost nothing visible.

### Equation of time

```
meanRightAscension = s * (2 pi orbitFraction + seasonAngleAtPerihelion)
equationOfTime     = wrap(meanRightAscension - rightAscension(seasonAngle))   apparent minus mean, radians of hour angle
meanHourAngle      = wrap(hourAngle - equationOfTime)
localMeanTime      = frac(sign(solarDaysPerOrbit) * meanHourAngle / (2 pi) + 0.5)   0 at mean midnight; sign(0) = +1
```

Meeus ch. 28; Wikipedia "Equation of time"; the Mars24 algorithm (Allison and McEwen 2000, Planet. Space Sci. 48, 215). `meanHourAngle` advances at exactly the solar rate, so local mean time runs evenly. Its size, as a share of the day: the tilt term peaks at asin(tan^2(tilt/2)) (2.5 deg, 10 minutes of a 24 h day, at Earth's tilt; 9.9 deg at 45; 19.5 at 60; 44.8 at 80; 90 at 90), the eccentric term at about 2e - e^3/4 rad (11.4 deg, 46 minutes of a 24 h day, at e = 0.1). On an Earth-like planet nobody notices; on a tilted or eccentric one noon wanders by hours, which is real, and the HUD's dial shows the true sun.

## 6. The sun at a place

Latitude phi, longitude lambda, the declination from the season angle:

```
sin(declination) = sin(tilt) sin(seasonAngle)                  valid for any tilt, 0 to 180
sin(elevation)   = sin(phi) sin(declination) + cos(phi) cos(declination) cos(hourAngle)
azimuth          = atan2( -cos(declination) sin(hourAngle),
                          sin(declination) cos(phi) - cos(declination) sin(phi) cos(hourAngle) )   from north, clockwise
sunEast  = -cos(declination) sin(hourAngle)
sunNorth =  sin(declination) cos(phi) - cos(declination) sin(phi) cos(hourAngle)
sunUp    =  sin(elevation)
```

(Wikipedia "Solar zenith angle"; Meeus ch. 13.) A tilt above 90 has the same declinations as 180 minus it, so a backward-spinning planet has its mirror's seasons. The east-north-up vector is the direction the renderer lights and shadows with; azimuth is defined everywhere and meaningless only at a pole, where `atan2(0, 0)` returns 0 (`det_math::atan2` does).

### Sunrise and sunset

The half-angle of daylight for a threshold elevation h0:

```
numerator   = sin(h0) - sin(phi) sin(declination)
denominator = cos(phi) cos(declination)                      never negative
if numerator >= denominator   -> sunriseHourAngle = 0        never reaches h0: polar night
elif numerator <= -denominator -> sunriseHourAngle = pi      never drops below h0: polar day
else                           -> sunriseHourAngle = acos(numerator / denominator)
daylightFraction = sunriseHourAngle / pi
```

This is `cos H0 = -tan(phi) tan(declination)` (Wikipedia "Sunrise equation"; Meeus ch. 15) without the tan: comparing before dividing handles the poles and a declination of +-90 deg (a tilt of 90) without a special case. At a pole the denominator is 0 and the comparisons decide.

Two thresholds, never mixed:

- Insolation uses the geometric centre of the star, h0 = 0.
- Sunrise, sunset, day length and the day dial use the top of the star's disk: `h0 = -asin(starRadius * kSunRadiusMeters / r)`, the star's angular radius at its current distance. That is 0.27 deg for the Sun from Earth and several degrees for a planet close to a dim star (0.12 solar radii at 0.0115 AU is 2.8 deg), so it is not negligible on the planets where it matters.
- Atmospheric refraction (34 arcmin at Earth's horizon) is not added. The atmosphere data has a strength in Earth atmospheres and no density profile or refractive index to work it from, and a refraction borrowed from Earth would be wrong on most planets. If the atmosphere model ever gives surface density and scale height, refraction joins h0 there.

Twilight is the same routine at a lower threshold (civil -6, nautical -12, astronomical -18 deg). How bright twilight looks depends on the atmosphere, so the light level treats these as tunable, not physics.

When the declination barely moves over a day, local noon in local mean time is `0.5 - equationOfTime / (2 pi)` (as a fraction of the day) and sunrise and sunset are `noon -+ sunriseHourAngle / (2 pi)`. When it does move (section 7's slow rotators), sunrise is found by searching time, as section 10 does for the landing.

## 7. Sunlight at the top of the atmosphere

```
flux        = solarConstant * (a/r)^2
insolation  = flux * max(0, sin(elevation))                                  instantaneous, W/m^2
dailyMean   = (flux / pi) * (H0 sin(phi) sin(declination) + cos(phi) cos(declination) sin(H0))
```

with H0 the geometric `sunriseHourAngle` (h0 = 0). The daily mean is Berger's (1978, J. Atmos. Sci. 35, 2362; Wikipedia "Insolation"). Checks: the equator at an equinox gets flux / pi; a pole in polar day gets `flux sin(declination)`; polar night gets 0.

`dailyMean` is always exactly the average over all longitudes of the instantaneous insolation at that instant: averaging over the hour angle is averaging round a circle of latitude. So it is always a valid zonal mean. It is the mean over this place's day only when the planet turns fast against its year, so that declination and distance barely change in a day. The rule: `dailyMeanIsLocal = |solarDaysPerOrbit| >= kFastRotationSolarDaysPerYear` (30). At 30 solar days a year the declination moves at most `sin(tilt) * 2 pi / 30` rad in a day (4.8 deg at Earth's tilt, at an equinox); the constant is a rule of thumb checked by a test against the time integral below.

On a slower planet, sunlight depends on longitude: each longitude has its noons at different points of the orbit, and where the day and the year are commensurate some longitudes are hotter for good (Mercury's two hot longitudes). Its climate samples come from the time integral of the instantaneous insolation at the place:

```
meanInsolation(window, phi, lambda) = (1 / duration) * integral over the window of insolation(t, phi, lambda) dt
```

- Fast rotation: integrate `dailyMean` with a step of `orbitalPeriod / 360`, or fewer steps if the window is shorter, at least one.
- Otherwise: integrate `insolation` with a step of `min(solarDaySeconds, orbitalPeriod) / 96` (orbitalPeriod / 96 when the solar rate is 0).
- In both, the trapezoid rule, a step count of `clamp(ceil(duration / step), 1, kMaxInsolationSteps)` with `kMaxInsolationSteps` 100000, and the step shrunk to divide the window evenly. Fixed counts keep it deterministic.

Annual means: `solarConstant / (4 sqrt(1 - e^2))` over the whole planet; at a pole `solarConstant * sin(tilt) / (pi sqrt(1 - e^2))`. Above about 54 deg of tilt the poles get more sunlight over a year than the equator (Ward 1974, JGR 79, 3375; Williams and Kasting 1997, Icarus 129, 254; Dobrovolskis 2013, Icarus 226, 760 covers eccentric, tilted planets in general).

## 8. The C++ surface

All of it is in `worldgen`, folder `libs/worldgen/worldgen/orbit/`, namespace `worldgen`. `worldgen` depends only on `foundation`, `world` depends on `worldgen`, and `sim` reaches it through `world`, so worldgen's stages, the world creator, the clock, the sim and world-view all call the same functions without a new dependency edge ([Monorepo structure](./monorepo-structure.md)).

```cpp
// worldgen/data/PlanetParams.h (added field)
struct PlanetParams {
    // ... existing fields ...
    double rotationRate{1.0};   // initial sidereal rotation period, Earth days, > 0
    double axialTilt{23.4};     // initial tilt, degrees, [0, 180], right-hand rule; > 90 spins backwards
    // ...
};

// worldgen/data/GeneratedWorld.h (added, stored in the planet file)
struct OrbitalAlignment {
    double seasonAngleAtPerihelionDegrees{};   // [0, 360)
    double noonLongitudeAtPerihelionDegrees{}; // [0, 360), at the perihelion of the landing year
};
// GeneratedWorld gains: OrbitalAlignment orbitalAlignment; PlanetOrbit orbit; (orbit not serialized)

OrbitalAlignment drawOrbitalAlignment(uint64_t planetSeed);

// worldgen/orbit/PlanetOrbit.h
struct SeasonRange {
    double leastDailyMeanInsolation{};    // W/m^2, the lowest zonal daily mean over the year
    double greatestDailyMeanInsolation{}; // W/m^2, the highest
};

inline constexpr int kSeasonProfileLatitudeCount = 181; // whole degrees, -90 to 90

// Derived on load from stored data; never serialized.
struct PlanetOrbit {
    double orbitalPeriodSeconds{};
    double eccentricity{};
    double semiMajorAxisMeters{};
    double starRadiusMeters{};
    double solarConstant{};                     // W/m^2 at the semi-major axis
    double seasonAngleAtPerihelionRadians{};
    double noonLongitudeAtPerihelionRadians{};
    double axialTiltRadians{};                  // actual, after tides
    double axialTiltDegrees{};                  // actual; the spin-sense decision reads this
    double siderealRotationsPerOrbit{};         // actual, >= 0
    double solarDaysPerOrbit{};                 // signed; 0 means the sun stands still
    double siderealDaySeconds{};                // +infinity when siderealRotationsPerOrbit == 0
    double solarDaySeconds{};                   // +infinity when solarDaysPerOrbit == 0
    double tidalSettlingTimeYears{};            // how long the tides need; settled when <= planetAge
    bool fastRotation{};                        // |solarDaysPerOrbit| >= kFastRotationSolarDaysPerYear
    bool hasSeasons{};                          // any latitude's sunlight swing reaches kSeasonSwingThreshold
    std::array<SeasonRange, kSeasonProfileLatitudeCount> seasonProfile{};
};

PlanetOrbit derivePlanetOrbit(const PlanetParams& params, const DerivedPlanetValues& derived,
                              const OrbitalAlignment& alignment);

// worldgen/orbit/SunPosition.h
struct PlanetTime {
    double startOrbitFraction{};  // [0, 1), 0 = perihelion; the orbital position at planet time 0
    double secondsSinceStart{};   // planet time: game seconds since the first landing
};

struct SunState {
    double orbitFraction{};                 // [0, 1), 0 = perihelion
    double seasonAngleRadians{};            // astronomical; 0 = northern spring equinox
    double declinationRadians{};
    double distanceRatio{};                 // r / a
    double fluxWattsPerSquareMeter{};       // at the planet's current distance
    double hourAngleRadians{};              // true sun; 0 = local noon, > 0 = afternoon
    double equationOfTimeRadians{};         // apparent minus mean
    double localMeanTime{};                 // [0, 1), 0 = mean midnight
    double elevationRadians{};              // geometric centre of the star
    double azimuthRadians{};                // from north, clockwise
    double sunEast{}, sunNorth{}, sunUp{};  // unit vector toward the star, local east-north-up
    double insolationWattsPerSquareMeter{}; // instantaneous, top of the atmosphere
    double dailyMeanInsolationWattsPerSquareMeter{}; // zonal daily mean at this latitude
    bool dailyMeanIsLocal{};                // the zonal mean is also this place's day mean
    double sunriseHourAngleRadians{};       // to the top of the star's disk; 0 polar night, pi polar day
    double daylightFraction{};              // sunriseHourAngle / pi
};

SunState sunAt(const PlanetOrbit& orbit, PlanetTime time, double latitudeRadians, double longitudeRadians);

double meanInsolation(const PlanetOrbit& orbit, PlanetTime windowStart, double durationSeconds,
                      double latitudeRadians, double longitudeRadians);

double orbitFractionAtSeasonAngle(const PlanetOrbit& orbit, double seasonAngleRadians);

// worldgen/orbit/Season.h
enum class SeasonName { None, Spring, Summer, Autumn, Winter };

struct SeasonState {
    SeasonName name{SeasonName::None};   // None where this place's swing is under the threshold
    double phaseDegrees{};               // [0, 360): 90 = this place's sunlight peak, 270 its low
    double sunlightSwing{};              // (greatest - least) / planet annual mean, section 9
};

SeasonState seasonAt(const PlanetOrbit& orbit, PlanetTime time, double latitudeRadians);

// worldgen/orbit/PlanetClock.h
struct ClockStart {
    PlanetTime start;                   // the orbital position at planet time 0 (after the snap)
    double clockSecondsAtStart{};       // seconds since the time zone's mean midnight at planet time 0
    double timeZoneLongitudeRadians{};  // the first landing site's longitude
};

struct ClockReading {
    int64_t dayNumber{};                // 1 = the landing day
    double secondsSinceMidnight{};      // grows without bound when the solar rate is 0
};

ClockStart startClock(const PlanetOrbit& orbit, double sliderOrbitFraction,
                      double landingLatitudeRadians, double landingLongitudeRadians);
ClockReading readClock(const PlanetOrbit& orbit, const ClockStart& clockStart, double secondsSinceStart);
```

The world creator runs `derivePlanetOrbit` as the parameters change and shows the year, the solar day, and the actual spin and tilt next to the inputs. The worldgen stages that read `params.rotationRate` for circulation (AtmosphereStage, PrecipitationStage, ClimateField's cell edges) read the actual sidereal day instead, `orbit.siderealDaySeconds / 86400`, since the planet's air turns with its actual spin. A sidereal day of infinity (no spin at all) clamps to the stages' slowest modelled rotation, 100 days.

`PlanetTime` is double game seconds since the first landing, as [Game clock](../design/features/game-clock.md#time-of-day-and-season-are-local) defines planet time and as `simulationSeconds` already counts them. A double holds whole seconds exactly to 2^53 (285 million years) and has spacing of 4 microseconds at 1000 years; section 5's cycle counts are wrapped before any trig; and summing frame deltas is not an error to correct, because that sum is planet time by definition and every reader takes the same number. IEEE addition is correctly rounded, so the same sequence of deltas gives the same time on every platform. Integer ticks would buy nothing the sim can use while its step is a real frame's delta.

### The planet file

Format version 5. PlanetParams gains `axialTilt` (float64) after `rotationRate`; the scalars gain `seasonAngleAtPerihelionDegrees` and `noonLongitudeAtPerihelionDegrees` (float64 each) after `seaLevelMeters`. Version 4 files are rejected and regenerated, with no migration (the existing path), and the Quick Start planet rebakes. `validate()` checks the tilt is in [0, 180].

## 9. Seasons

### The astronomical season angle

The season angle is in `SunState`. North of the equator its quarters are spring (0 to 90 deg, from the equinox), summer (90 to 180), autumn and winter; south of it, add 180 deg. It is exact and cheap, and it is what a calendar or a lore text would name. It is not what the HUD names, because it is blind to eccentric seasons and to what high tilt does to the tropics.

### Seasons by a place's own sunlight

A place's season is where it is in its own cycle of daily sunlight: summer when its daily sunlight peaks, winter at its low. That one rule covers every planet:

- An Earth: the usual seasons, opposite in the two hemispheres.
- No tilt, an eccentric orbit: a planet-wide summer round perihelion and winter round aphelion.
- High tilt: the equator's sunlight peaks at both equinoxes, so it has two summers and two winters a year; past 54 deg the poles get the strongest summers.
- A backward-spinning planet: the same as its mirror below 90 deg.

The signal is the zonal daily mean (section 7), which is defined on every planet whatever its spin.

`derivePlanetOrbit` builds the season profile: for each whole degree of latitude from -90 to 90, the least and greatest zonal daily mean over the year, sampled at 360 even orbit fractions (one Kepler solve per sample, shared by the latitudes). `seasonAt` interpolates the two linearly between the whole-degree latitudes and reads where today's value sits:

```
q  = zonal daily mean now
x  = (q - least) / (greatest - least)
c  = 2x - 1, clamped to [-1, 1]
rising = q(now + orbitalPeriod / 720) > q(now)
phaseDegrees = rising ? wrap360(90 - acos(c)) : 90 + acos(c)      90 at the peak, 270 at the low
name: Summer [45, 135), Autumn [135, 225), Winter [225, 315), Spring [315, 45)
```

The phase lines up with the season angle on an Earth-like planet (the northern summer solstice is season angle 90 and phase about 90 at northern places), and each season is a quarter of the cycle centred on the peak or the low. A cycle with two peaks a year runs through the phases twice.

### When there are no seasons

```
sunlightSwing = (greatest - least) / (solarConstant / (4 sqrt(1 - e^2)))
```

The swing is measured against the planet's global annual mean rather than the place's own mean: at a pole any tilt at all gives polar night, so its swing against its own mean is always about pi, even where the summer sun is a sliver.

`kSeasonSwingThreshold` is 0.2. A place below it has `SeasonName::None` (its phase is still computed), and the planet has seasons when any latitude in the profile reaches it. Why 0.2:

- On Earth the swing is 0.16 at the equator and 0.15 at 5 deg, reaches 0.20 at 8 deg, and is 0.24 at 10 deg. The deep tropics, with wet and dry seasons but no warm and cold ones, fall under the bar, and everywhere past about 8 deg is over it.
- A planet with no tilt has seasons from an eccentricity of 0.04 (0.15 at e = 0.03, 0.20 at 0.04, 0.26 at 0.05). Earth's own e = 0.017 gives 0.07, far too little to feel.
- A circular orbit has seasons from a tilt of about 3 deg (the swing peaks at a pole: 0.14 at 2 deg, 0.21 at 3 deg).

Daily sunlight swing is a proxy: how much temperature swings also depends on ocean, air and thermal inertia, which belong to the climate (WOR-1003, worldgen seasonal climate) and to [Weather](../design/game-systems/world/weather.md).

## 10. The clock and the first landing

### Planet time 0

The orbital position slider (world generation and landing) is an orbit fraction: linear in time, 0 at perihelion. At the first landing its position becomes planet time 0. `startClock` turns it into the stored start:

1. Snap to sunrise. On a fast-rotating planet (`fastRotation`), the start moves to the sunrise at the landing site nearest the slider's position, searched within half a solar day either side. The sun's elevation to the top of the disk is sampled at 96 even steps across the window, the upward crossing nearest the slider is bracketed, and 50 bisection steps find it. A snap moves the orbit by at most half a solar day, no more than 1/60 of the year.
2. No sunrise in that window (polar day or night): the start moves to the nearest moment within half a solar day when the zone's local mean time reads 06:00. That moment is exact: the mean time advances at exactly the solar rate.
3. A slow-rotating planet doesn't snap. Half its solar day is more than 1/60 of its year, and a snap would move its season visibly. The start is the slider's position, and the clock reads the zone's local mean time there.
4. The time zone is the first landing site's longitude. `clockSecondsAtStart = localMeanTime(zone, start) * solarDaySeconds`, and 06:00 exactly when `solarDaysPerOrbit == 0`.

`ClockStart` is saved with the game, not the planet: the same planet can be landed on at any orbital position.

The orbital alignment refers to the perihelion of the landing year, the year planet time 0 falls in, and worldgen's samples and the globe's slider use that same year (orbit fractions 0 to 1 from that perihelion). On a fast-rotating or settled planet every year is the same, and on a slow one the landing year is the one worldgen sampled.

### Reading the clock

```
c = clockSecondsAtStart + secondsSinceStart
if solarDaysPerOrbit == 0:
    dayNumber = 1, secondsSinceMidnight = c
else:
    secondsSinceMidnight = fmod(c, solarDaySeconds)
    dayNumber = 1 + round((c - secondsSinceMidnight) / solarDaySeconds)
```

`fmod` is exact, so the day boundary is the same bits everywhere. Midnight is the mean sun's lowest point at the zone's longitude; the true sun drifts round it by the equation of time. When the solar rate is zero there is no midnight, the day stays Day 1 and the hours since midnight count up from 06:00 without end. When it is not zero but tiny, the hours run from the zone's true mean time at landing, which can already be very large: the last midnight may have been years ago.

## 11. Worked checks

Test expectations for the implementation. Inputs are PlanetParams unless noted; "spin given" tests set the actual spin and tilt on `PlanetOrbit` directly, bypassing section 4. The solar constant is 1361 W/m^2 where a value is quoted.

| Case | Inputs | Expect |
|---|---|---|
| Earth year | starMass 1, semiMajorAxis 1, planetMass 1 | 365.2563 d (+-0.001) |
| Earth day (spin given) | sidereal 86164.0905 s, tilt 23.44, e 0.0167 | solar day 86400.0 s (+-0.1) |
| Earth declination | season angle 90 | 23.44 deg |
| Earth day length | lat 40, season angle 90, e 0 | geometric 14.84 h; to the disk top (Sun's radius at 1 AU) 14.90 h (+-0.02) |
| Earth daily sunlight | e 0: equator at an equinox; north pole at season angle 90 | 433.2 W/m^2; 541.4 W/m^2 |
| Earth seasons | e 0.0167, tilt 23.44 | swing 0.16 at the equator (None), 0.24 at 10 deg (named); planet has seasons |
| Mars (spin given) | semiMajorAxis 1.523679, planetMass 0.107, sidereal 88642.66 s, tilt 25.19 | year 686.97 d; solar day 88775.2 s (+-0.5) |
| Venus (spin given) | semiMajorAxis 0.723332, planetMass 0.815, sidereal 243.0185 d, tilt 177.36 | year 224.70 d; solarDaysPerOrbit +1.9246 (the sun rises in local east under the right-hand rule); solar day 116.75 d; declinations identical to a tilt of 2.64 |
| Zero tilt, eccentric | tilt 0, e 0.1, semiMajorAxis 1 | declination always 0; equator daily mean 534.8 W/m^2 at perihelion, 358.0 at aphelion; summer at every latitude round perihelion, winter round aphelion; equation of time peaks at +-11.44 deg of hour angle |
| Slow rotator (spin given) | semiMajorAxis 0.387098, planetMass 0.0553, e 0.2056, tilt 0, 1.5 rotations per orbit | year 87.969 d; solarDaysPerOrbit 0.5; solar day 175.94 d, two years; fastRotation false; the noon longitude at each perihelion moves by exactly 180 deg from one year to the next |
| Synchronous by tides | starMass 0.3, starRadius 0.3, semiMajorAxis 0.1, rotationRate 1, axialTilt 23.4, e 0, planetAge 4.5e9 | year 21.09 d; settling 8.8e5 yr; rotations per orbit exactly 1; tilt 0; solarDaysPerOrbit exactly 0; the hour angle at every place constant over time; clock Day 1 forever, from 06:00 |
| Synchronous, eccentric | as above with e 0.1 | equilibrium still 1:1 (pseudo-synchronous 1.06); noon longitude rocks +-11.44 deg once a year |
| Resonance rule | e 0.2056; e 0.3; e 0.5 | 3:2; 3:2; 3:1 |
| Earth despinning | the default planet, 4.5e9 yr | sidereal 25.30 h, solar 25.37 h, tilt unchanged |
| Tilt crossover | e 0, tilts 54 and 55 | annual mean at the pole equals the equator's at about 54 deg (0.2575 against 0.2570 of the solar constant at 54) |
| Equation of time, tilt only | e 0, tilt 23.44 | peak 2.467 deg of hour angle |
| Kepler | e 0.95, M across (-pi, pi] | residual of M - (E - e sin E) under 1e-12 |

### Edge cases each with a test

- Zero tilt: declination 0, no polar day or night, the season angle still advances, seasons only from eccentricity.
- Tilt exactly 90: declination reaches +-90 at the solstices; the sunrise routine and azimuth at the pole stay finite; s = +1.
- Tilt above 90: the same declinations and seasons as 180 minus it; the solar rate per section 5.
- Polar day and polar night: `sunriseHourAngle` pi and 0; the daily mean formula gives `flux sin(phi) sin(declination)` and 0.
- Latitude exactly +-90: no division by cos(latitude); the elevation is the declination at the north pole and minus it at the south, whatever the hour angle.
- Solar rate exactly 0: no division anywhere; the hour angle is fixed by longitude apart from libration; the clock stays on Day 1.
- A solar day longer than the year: `fastRotation` false; sunlight by longitude through `meanInsolation`; no landing snap.
- Eccentricity up to 0.95: Kepler converges in 8 steps; the flux swings 1521x from perihelion to aphelion and nothing overflows.
- A spin braked through zero: `siderealRotationsPerOrbit` 0 gives `siderealDaySeconds` infinity and `solarDaysPerOrbit` -1; nothing divides by either.

## 12. Effect on the code

- PlanetParams gains `axialTilt`; `validate()`, the presets (all at the default) and the creator's parameter panel take it (a slider 0 to 180, default 23.4).
- `GeneratedWorld` gains `orbitalAlignment` (drawn at the start of generation, before any stage reads it) and `orbit` (built on load and at generation, beside `derived`).
- PlanetIO goes to format 5 (section 8). The Quick Start planet rebakes.
- The stages read the actual sidereal day for circulation (section 8).
- The world creator shows the derived year, solar day, actual spin and tilt, and how long the tides need, beside the inputs.
- The climate's seasonal cycle, `T(month) = T_mean + A cos(2 pi month / 12)` with `A` baked as `temperatureRange` in AtmosphereStage (eccentricity widens it, tilt plays no part), is replaced by WOR-1003 (worldgen seasonal climate) with samples of `meanInsolation` at orbital positions, per latitude on a fast rotator and per place on a slow one. Its spec is its own; this one gives it the function.
- The game clock (WOR-749) builds on `PlanetClock.h`: `TimeSystem`'s fixed 24-hour day, 60-day year and four 15-day seasons go, as [Game clock](../design/features/game-clock.md#effect-on-the-code) lists.

## Open questions

- The default planet's day. With these tidal constants the Sun alone slows the default planet from a 23.93 h sidereal day to a 25.37 h solar day over its 4.5 Gyr, and every planet's actual day is longer than its creator input says by however much its star has braked it. WOR-748 (the default world's day length) picks the default `rotationRate` knowing this, or the constants are revisited; Earth's real braking comes mostly from its Moon, which isn't modelled.
- Whether a season's name follows sunlight or temperature. Sunlight peaks about a month before the warmest weather on Earth's land, more over ocean. This spec names seasons by sunlight; WOR-1003 and Weather may want the names to follow their temperature lag instead, in which case `seasonAt` takes the lag from them.
- The landing snap on a planet just under `kFastRotationSolarDaysPerYear`. A planet with 30 solar days a year can move up to 1/60 of its year when snapped; whether the slider should show the snapped position is a call for the landing screen.
- The tiny-but-not-zero solar rate. A planet whose solar day is years long starts its clock at its true mean time, which can read hundreds of thousands of hours; one whose rate is exactly zero starts at 06:00. The jump between the two is real but odd on screen.

## References

- Berger, A. (1978), J. Atmos. Sci. 35, 2362: daily insolation.
- Meeus, J. (1998), Astronomical Algorithms, 2nd ed., ch. 13, 15, 25, 28, 30.
- Allison, M. and McEwen, M. (2000), Planet. Space Sci. 48, 215: the Mars24 algorithm (season angle, equation of time, local mean and true solar time).
- Danby, J. M. A. (1987), Celest. Mech. 40, 303: Kepler's equation starter.
- Gladman, B. et al. (1996), Icarus 122, 166: tidal despinning time.
- Hut, P. (1981), A&A 99, 126: pseudo-synchronous rotation.
- Correia, A. C. M. and Laskar, J. (2004), Nature 429, 848: Mercury's capture in 3:2 resonance.
- Heller, R., Leconte, J. and Barnes, R. (2011), A&A 528, A27: tidal tilt evolution.
- Leconte, J. et al. (2015), Science 347, 632: atmospheric tides and asynchronous rotation.
- Ward, W. R. (1974), JGR 79, 3375; Williams, D. M. and Kasting, J. F. (1997), Icarus 129, 254: insolation at high tilt.
- Dobrovolskis, A. R. (2013), Icarus 226, 760: insolation on eccentric, tilted planets.
- Williams, J. G. (1994), AJ 108, 711: Earth's moment of inertia.
- IERS Conventions (2010), Technical Note 36: Earth's Love number k2.
- Wikipedia: "Solar zenith angle", "Insolation", "Equation of time", "Kepler's equation", "Sunrise equation", "Synodic day", "Solar time".
