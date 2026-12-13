# Planet orbit and rotation

**Created:** 2026-12-11
**Companions:** [Game clock](../design/features/game-clock.md) (how the planet's day and year become time in the game), [Season system](../design/features/season-system.md) (the orbital position slider and the globe's seasonal snow), [Planet parameters](../design/features/world-generation/planet-parameters.md) (the creator's inputs), [World generation implementation](./world-generation-implementation.md) (PlanetParams, derive(), det_math)

The math that turns a generated planet into its year, its day, and where its sun is: the orbit from Kepler, the spin after tides have worked on it, the sun's position and sunlight at any place and time, seasons read from each place's own sunlight, and the clock's day count. Worldgen calls it at generation time for seasonal climate samples and for the globe's orbital position slider; the game calls it whenever it asks about the sun. It is one set of pure functions of the stored planet data, a time, and a place, in `worldgen`, on `det_math`.

Terms: the **year** is the orbital period. A **solar day** is the time from one noon to the next at a place, as against the **sidereal day**, one turn of the planet against the stars. The **season angle** is the sun's longitude seen from the planet, measured round the orbit from the equinox where the sun crosses the equator heading north (0 there, 90 deg where it stands furthest north); astronomers call it L_s. **Perihelion** is the orbit's closest approach to the star. The **orbit fraction** is the fraction of the year since perihelion, linear in time. **North** is the pole the planet spins counterclockwise around seen from above it (the right-hand rule).

---

## 1. Rules

1. One set of functions answers every question about the sun: worldgen's seasonal samples, the globe's slider, the game clock, the light level, plants, colonists, the HUD. Nothing keeps a second model of the sun.
2. Every function here is a pure function of stored planet data (PlanetParams and the planet's orbital alignment), a time, and a place. Nothing reads or keeps state.
3. All transcendental math is `foundation::det_math` (sin, cos, atan2, asin, sqrt). No `std::sin`, `cos`, `tan`, `exp` or `pow`. `std::sqrt`, `std::floor`, `std::ceil`, `std::fmod`, `std::fabs`, `std::min`, `std::max`, `std::clamp` and `std::llround` are allowed: IEEE 754 makes sqrt correctly rounded and the rest exact, so they give the same bits on every platform. acos is built as `atan2(sqrt((1 - x)(1 + x)), x)`. Worldgen output feeds WorldHash and the sim reads the sun, so both need bit-identical answers.
4. Angles reach sin and cos only after their cycle count is reduced to one turn. `det_math::sin` and `cos` are valid for |x| <= 2^20 rad, and an Earth's spin passes that in about 450 years.
5. Every division by the solar rate or the solar day sits behind the `solarDaysPerOrbit == 0` branch. A solar rate of exactly zero (the sun standing still over each place) and any long solar day go through the same code as an Earth day.
6. The axial tilt runs 0 to 180 deg under the right-hand rule. Above 90 the planet spins backwards against its orbit. The sidereal rotation is always positive; there is no negative rotation period.
7. The year is derived from the orbit by Kepler's third law and is never an input.
8. The game clock runs on even mean solar time; the sun's position comes from the real geometry, so solar noon drifts round the clock through the year (the equation of time). There is no separate equation-of-time feature.
9. Seasons are per place, by latitude and longitude, from that place's own sunlight cycle: a phase, a swing, and whether the swing is large enough to count. Seasons have no names. The astronomical season angle is exposed beside them, never instead of them.
10. There is no tidally locked state or flag anywhere. A planet whose tides have settled its spin has a solar rate of zero, or of half an orbit, and that is all.
11. Units: positions are `LatLon` in degrees, the one latitude and longitude type in worldgen, and so are the stored angles (`axialTilt`, the orbital alignment). Everything the functions compute and return is in radians, with names ending in `Radians`. A degree value is converted once, where a function reads it. There are no degree and radian overload pairs.

### Definitions

```
wrap(angle)          radians, moved by whole turns into (-pi, pi]
wrapPositive(angle)  radians, moved by whole turns into [0, 2 pi)
frac(value)          value - floor(value), in [0, 1) for any value, negative ones included
sign(value)          +1 when value >= 0, -1 otherwise; sign(0) is +1
arcCosine(value)     atan2(sqrt((1 - x)(1 + x)), x), x clamped to [-1, 1]
clamp(value, low, high)   std::clamp
```

### Constants

One header, `worldgen/data/PhysicalConstants.h`, holds every physical constant, and `derive()` and the orbit code both read it; there is no second copy.

| Constant | Value | Source |
|---|---|---|
| `kSunGravitationalParameter` | 1.32712440018e20 m^3/s^2 | IAU 2015 (GM of the Sun, known to 11 digits where G alone is known to 5) |
| `kEarthGravitationalParameter` | 3.986004418e14 m^3/s^2 | IERS Conventions 2010 |
| `kGravitationalConstant` | 6.67430e-11 m^3 kg^-1 s^-2 | CODATA 2018 |
| `kAstronomicalUnitMeters` | 1.495978707e11 m | IAU 2012, exact |
| `kSunRadiusMeters` | 6.957e8 m | IAU 2015 nominal; `starRadius` is in these units |
| `kSunLuminosityWatts` | 3.828e26 W | IAU 2015 nominal |
| `kEarthRadiusMeters` | 6.371e6 m | the mean radius `derive()` uses; `planetRadius` is in these units |
| `kSecondsPerEarthDay` | 86400 s | `rotationRate` is in these units |
| `kSecondsPerYear` | 31557600 s | the Julian year; `planetAge` and `starAge` are in these units |

Derived from them: the Sun's mass `kSunGravitationalParameter / kGravitationalConstant`, the Earth's mass `kEarthGravitationalParameter / kGravitationalConstant` (5.9722e24 kg), and the Earth's mass in solar masses, `kEarthGravitationalParameter / kSunGravitationalParameter` (3.0035e-6). `derive()`'s astronomical unit was 1.496e11 m; with the shared header it is 1.495978707e11, which raises `solarConstant` by about 0.003% and so changes the WorldHash of every planet.

## 2. What is a parameter and what is derived

| Value | Kind | Where it lives | Notes |
|---|---|---|---|
| `starMass`, `starRadius`, `starTemperature`, `starAge` | creator input | PlanetParams | |
| `planetMass`, `planetRadius`, `planetAge` | creator input | PlanetParams | |
| `semiMajorAxis`, `eccentricity` | creator input | PlanetParams | eccentricity 0 to 0.95 |
| `rotationRate` | creator input | PlanetParams | the sidereal rotation period at formation, Earth days, > 0 |
| `axialTilt` | creator input | PlanetParams | the tilt at formation, degrees, 0 to 180, default 23.4 |
| `seasonAngleAtPerihelionDegrees` | generated from the seed | `GeneratedWorld::orbitalAlignment`, stored in the planet file | uniform over [0, 360) |
| `noonLongitudeAtPerihelionDegrees` | generated from the seed | `GeneratedWorld::orbitalAlignment`, stored in the planet file | uniform over [0, 360) |
| Year length | derived on load | `PlanetOrbit` | Kepler's third law, section 3 |
| Stellar luminosity, flux at the semi-major axis | derived on load | `DerivedPlanetValues::solarConstant` | Stefan-Boltzmann from starRadius and starTemperature |
| Actual sidereal spin, actual tilt | derived on load | `PlanetOrbit` | tidal despinning, section 4 |
| Solar days per year, solar day | derived on load | `PlanetOrbit` | section 5 |
| Season profiles, whether the planet has seasons | derived on load | `PlanetOrbit` | section 9 |
| The first landing's orbit fraction and clock start | chosen at the first landing | the game save | section 10 |

### Where the orbital alignment lives

Which season angle falls at perihelion, and which longitude has noon at perihelion, are not set by the player: worldgen draws both from the planet seed at the start of generation, before any stage runs, and they are generated data, so the planet file stores them. A later change to how they are drawn must not move an existing planet's seasons or turn its hot side.

```
seasonAngleAtPerihelionDegrees   = (deriveSeed(seed, kOrbitalAlignmentStream)     >> 11) * 2^-53 * 360
noonLongitudeAtPerihelionDegrees = (deriveSeed(seed, kOrbitalAlignmentStream + 1) >> 11) * 2^-53 * 360
kOrbitalAlignmentStream = 0x4F52424954   ("ORBIT" in ASCII; far above every stage index)
```

`foundation::deriveSeed` is salal's SplitMix64 stream split (`<random/SplitMix64.h>`), pure integer math. The top 53 bits make the double exact, so the draw is the same bits everywhere; the season angle is drawn from the first stream and the noon longitude from the second, and neither draw depends on the other.

They live in `GeneratedWorld`, beside `seaLevelMeters`, not in PlanetParams. PlanetParams is what the creator sets and `validate()` checks, and a value the creator never shows or sets doesn't belong in it; sea level is the same kind of thing, an output of generation stored with the planet.

The noon longitude is drawn because a slowly turning planet needs it: on a planet whose spin tides have settled, it decides which longitude faces the star forever, and its climate depends on it. On a fast-turning planet it only sets the clock's starting hour, which the first landing moves anyway (section 10).

### Where the actual spin and tilt live

The actual spin and tilt are derived on load from PlanetParams, the same way `derive()` builds `DerivedPlanetValues`, and are not stored. The despinning model is a pure function of stored parameters on `det_math`, so deriving gives the same bits on every load and every machine, and nothing stored can disagree with the parameters it came from. A change to the despinning model, the resonance rule or their constants changes the spin of planets already saved, whose climate was baked with the old spin, so such a change bumps `kFormatVersion` like any change to the planet format.

## 3. The orbit

```
gravitationalParameter = kSunGravitationalParameter * (starMass + planetMass * kEarthGravitationalParameter / kSunGravitationalParameter)
semiMajorAxisMeters    = semiMajorAxis * kAstronomicalUnitMeters
orbitalPeriod          = 2 pi sqrt(semiMajorAxisMeters^3 / gravitationalParameter)        seconds
meanMotion             = 2 pi / orbitalPeriod                                              rad/s
```

The flux at the semi-major axis is `DerivedPlanetValues::solarConstant` (luminosity `4 pi (starRadius kSunRadiusMeters)^2 sigma starTemperature^4`, over `4 pi semiMajorAxisMeters^2`). At distance r it is `solarConstant * (semiMajorAxis / r)^2`; averaged over an eccentric year it is `solarConstant / sqrt(1 - eccentricity^2)`.

### Position at a time

```
orbitFraction    = frac(orbitCycles)                              0 at perihelion, linear in time
meanAnomaly      = wrap(2 pi orbitFraction)
solve meanAnomaly = eccentricAnomaly - eccentricity sin(eccentricAnomaly)
trueAnomaly      = 2 atan2( sqrt(1 + eccentricity) sin(eccentricAnomaly / 2),
                            sqrt(1 - eccentricity) cos(eccentricAnomaly / 2) )
distanceRatio    = 1 - eccentricity cos(eccentricAnomaly)          r / semi-major axis
inverseDistanceRatio = (1 + eccentricity cos(trueAnomaly)) / (1 - eccentricity^2)
seasonAngle      = wrap(trueAnomaly + seasonAngleAtPerihelion)
```

Kepler's equation: start at `eccentricAnomaly = meanAnomaly + 0.85 eccentricity sign(meanAnomaly)` (Danby 1987, Celest. Mech. 40, 303, safe for every eccentricity below 1), then Newton steps `eccentricAnomaly -= (eccentricAnomaly - eccentricity sin(eccentricAnomaly) - meanAnomaly) / (1 - eccentricity cos(eccentricAnomaly))`. The denominator is at least 0.05 at the largest eccentricity. Run exactly 8 steps, no early exit: for eccentricity up to 0.95 the residual is below 1e-12 rad well before that (quadratic convergence from Danby's start; Meeus, Astronomical Algorithms, 2nd ed., ch. 30), and a fixed count makes the cost and the bits the same for every input.

### Season angle to time

For a worldgen sample placed at a chosen season angle (the inverse, closed form, no iteration):

```
trueAnomaly      = seasonAngle - seasonAngleAtPerihelion
eccentricAnomaly = 2 atan2( sqrt(1 - eccentricity) sin(trueAnomaly / 2), sqrt(1 + eccentricity) cos(trueAnomaly / 2) )
meanAnomaly      = eccentricAnomaly - eccentricity sin(eccentricAnomaly)
orbitFraction    = frac(meanAnomaly / (2 pi))
```

The round trip from season angle to orbit fraction and back holds to about 5e-9 rad, the accuracy of `det_math`'s atan2 (section 11).

Seasons are unequal in length on an eccentric orbit (Kepler's second law), so samples evenly spaced in season angle are not evenly spaced in time; averages over them weight each by its duration.

## 4. Tidal despinning

The star's tides brake the planet's spin toward an equilibrium. Worldgen models it so a planet close to a dim star arrives with its spin settled, and the creator shows the result. It is a game model built from two standard pieces, not a simulation of tidal history.

### The rate

Constant tidal quality factor (constant-Q), after Gladman et al. 1996 (Icarus 122, 166, "Synchronous locking of tidally evolving satellites"). Under constant Q the braking torque does not depend on the spin rate, so the spin changes linearly in time at

```
starMassKilograms   = starMass * kSunGravitationalParameter / kGravitationalConstant
planetMassKilograms = planetMass * kEarthGravitationalParameter / kGravitationalConstant
planetRadiusMeters  = planetRadius * kEarthRadiusMeters
momentOfInertia     = kMomentOfInertiaFactor * planetMassKilograms * planetRadiusMeters^2
spinChangeRate      = 3 kTidalLoveNumber kGravitationalConstant starMassKilograms^2 planetRadiusMeters^5
                      / (kTidalQualityFactor * momentOfInertia * semiMajorAxisMeters^6)          rad/s per second
```

Gladman's time to lock is the initial spin over `spinChangeRate`.

| Constant | Value | Source |
|---|---|---|
| `kTidalLoveNumber` | 0.30 | Earth's measured k2 (about 0.30; IERS Conventions 2010). Gladman's homogeneous-body formula with a rigidity of 3e10 Pa gives about 0.8 for an Earth; a fixed measured value replaces the rigidity term, so rigidity is not a separate constant |
| `kTidalQualityFactor` | 100 | Gladman et al. 1996, the usual rocky-planet value |
| `kMomentOfInertiaFactor` | 0.3308 | Earth's (Williams 1994, AJ 108, 711) |

Every planet takes the same constants, whatever its size. The spin change over a planet's age scales as 1 / Q, and Q is the least certain of the three: Earth's present tidal dissipation, mostly in its oceans, is equivalent to a Q of about 12, which would end the default planet near a 44 h solar day rather than the 25.45 h these constants give it.

The constants stay as they are, and a planet's day is set through its starting spin: the default world's `rotationRate` is chosen so the actual day lands where the default world wants it. On the default planet (the Sun, 1 AU, an Earth's mass and size, 4.5e9 yr) a 24 h solar day takes a `rotationRate` of 0.946165 Earth days, a 22.708 h sidereal day at formation, which the Sun brakes to 23.934 h sidereal. Earth's real braking comes mostly from its Moon, which isn't modelled.

### The equilibrium spin

```
eccentricitySquared = eccentricity^2
pseudoSynchronousSpinPerOrbit =
    (1 + 7.5 eccentricitySquared + 5.625 eccentricitySquared^2 + 0.3125 eccentricitySquared^3)
  / ((1 + 3 eccentricitySquared + 0.375 eccentricitySquared^2) (1 - eccentricitySquared) sqrt(1 - eccentricitySquared))
equilibriumSpinPerOrbit = max(1, floor(2 pseudoSynchronousSpinPerOrbit + 0.5) / 2)
```

The rule is a game heuristic. A rocky planet with a permanent bulge can be captured in a spin-orbit resonance, a whole or half-whole number of turns per orbit; Mercury is in its 3:2 resonance, a capture that was probabilistic and not certain (Correia and Laskar 2004, Nature 429, 848). Hut's pseudo-synchronous rate (Hut 1981, A&A 99, 126) is the smooth rate a fluid body settles to under a constant time lag, which is a different tidal model from the constant-Q rate above, and the two are not consistent with each other. Hut's rate is used here only to choose which resonance: the half-integer nearest to it, never below 1.

The resonance changes at the half-way points of Hut's rate: 1.25 at eccentricity 0.2033, 1.75 at 0.3447, 2.25 at 0.4318, 2.75 at 0.4941. So a settled planet turns once per orbit below about 0.2, 3 times every 2 orbits from there to about 0.34, and faster above (Mercury's 0.2056 gives 3:2, as observed). The equilibrium is a half-integer, so a settled planet's solar rate comes out exact (section 5).

### Applying it

Spin is treated as one signed rate about the orbit's axis: positive when the planet turns the same way it orbits (tilt at most 90), negative when it turns backwards.

```
initialSpinSign = (axialTilt <= 90) ? +1 : -1
initialSpin     = initialSpinSign * 2 pi / (rotationRate * kSecondsPerEarthDay)        rad/s
equilibriumSpin = equilibriumSpinPerOrbit * meanMotion
spinGap         = |initialSpin - equilibriumSpin|
ageSpinChange   = spinChangeRate * planetAge * kSecondsPerYear
settled         = ageSpinChange >= spinGap
settledSpin     = settled ? equilibriumSpin : initialSpin + sign(equilibriumSpin - initialSpin) * ageSpinChange
tidalSettlingTimeYears = spinGap / spinChangeRate / kSecondsPerYear

siderealRotationsPerOrbit = settled ? equilibriumSpinPerOrbit : |settledSpin| / meanMotion
```

A settled planet takes `equilibriumSpinPerOrbit` itself, not `settledSpin / meanMotion`: 1.5 times the mean motion divided by the mean motion is not exactly 1.5 in doubles, and the zero solar rate of a 1:1 planet depends on the exact value.

The actual tilt:

- Settled: 0. Tides drive a settled planet's tilt to its Cassini state, which is near zero for these planets, and Heller, Leconte and Barnes 2011 (A&A 528, A27) find the tilt erodes as fast as or faster than the spin settles near dim stars.
- Not settled: the tilt line doesn't move. With `tiltLine = min(axialTilt, 180 - axialTilt)`, the tilt is `tiltLine` when `settledSpin >= 0` and `180 - tiltLine` when it is negative; the right-hand pole flips when braking carries a backward spin through zero.

A spin of exactly zero is allowed: the planet doesn't turn against the stars, and its solar day is the year (section 5).

What it leaves out, each a deliberate simplification:

- The orbit is fixed: no migration, no circularization (for planets circularization is slower than despinning).
- Atmospheric thermal tides, which can hold a thick-atmosphere planet away from synchronous spin (Venus; Leconte et al. 2015, Science 347, 632), are not modelled.
- No moons.
- The tilt doesn't change before the spin settles. For a fast rotator the tidal change in tilt is small and can go either way.

## 5. Spin, the solar day, and the sun's longitude

```
spinSign          = (actualTiltDegrees <= 90) ? +1 : -1                decided on degrees, never on cos(tilt)
solarDaysPerOrbit = siderealRotationsPerOrbit - spinSign               signed; 0 means the sun stands still
solarDaySeconds   = (solarDaysPerOrbit == 0) ? +infinity : orbitalPeriod / |solarDaysPerOrbit|
siderealDaySeconds = (siderealRotationsPerOrbit == 0) ? +infinity : orbitalPeriod / siderealRotationsPerOrbit
```

This is `1/P_solar = 1/P_sidereal - 1/P_orbit` (Wikipedia "Synodic day", "Solar time") in turns per orbit, extended past 90 deg of tilt: over one orbit the sun's right ascension goes once round the spin axis, forwards when the tilt is under 90 and backwards over it. A negative `solarDaysPerOrbit` means the sun crosses the sky backwards, rising in the local west; with the right-hand rule that happens only to a planet turning slower than it orbits. At a tilt of exactly 90 the mean solar day is ill-defined (the sun passes over the poles) and `spinSign = +1` is a convention; the sun's position still comes out right, because it comes from geometry (below), never from a mean rate alone. The two infinities are display values; no formula multiplies or divides by them.

A settled 1:1 planet has `solarDaysPerOrbit` exactly 0 and a settled 3:2 planet exactly 0.5, because `siderealRotationsPerOrbit` is the exact half-integer and the tilt is 0.

### The sun over the planet at a time

```
orbitCycles    = startOrbitFraction + secondsSinceStart / orbitalPeriod     section 10; not wrapped
rotationCycles = siderealRotationsPerOrbit * orbitCycles
rightAscension(angle) = atan2(cos(axialTilt) sin(angle), cos(angle))
noonLongitude  = wrap( noonLongitudeAtPerihelion
                     + rightAscension(seasonAngle) - rightAscension(seasonAngleAtPerihelion)
                     - 2 pi frac(rotationCycles) )
hourAngle      = wrap(longitude - noonLongitude)          0 at true noon, > 0 afternoon
```

`orbitCycles` is used as it is, never reduced first: both cycle counts are counted from the reference perihelion, the one the orbital alignment refers to and the slider's 0 marks (section 10), and `startOrbitFraction` can fall slightly below 0 or reach 1 or more after the landing's sunrise snap. Only `frac` of each count reaches trig. `noonLongitude` is the longitude where the true sun is on the meridian; the subsolar point is (declination, noonLongitude). A settled synchronous planet has `rotationCycles == orbitCycles`, so its noon longitude stays put but for the equation of time: on an eccentric orbit it rocks east and west once a year by the equation of the centre, about +-2 eccentricity rad (libration in longitude). Nothing special-cases it.

Precision: after 1000 years an Earth's `rotationCycles` is about 3.7e5, whose spacing in a double is 6e-11 of a turn (5 microseconds); its `orbitCycles` is about 1000, spaced 1e-13 of a year apart. Centuries of play cost nothing visible.

### Equation of time

```
meanRightAscension    = spinSign * (2 pi orbitFraction + seasonAngleAtPerihelion)
equationOfTime        = wrap(meanRightAscension - rightAscension(seasonAngle))   apparent minus mean, radians of hour angle
meanHourAngle         = wrap(hourAngle - equationOfTime)
localMeanTimeFraction = frac(sign(solarDaysPerOrbit) * meanHourAngle / (2 pi) + 0.5)   0 at mean midnight
```

Meeus ch. 28; Wikipedia "Equation of time"; the Mars24 algorithm (Allison and McEwen 2000, Planet. Space Sci. 48, 215). `meanHourAngle` advances at exactly the solar rate, so local mean time runs evenly. Its size, as a share of the day: the tilt term peaks at asin(tan^2(tilt/2)) (2.47 deg, 10 minutes of a 24 h day, at Earth's tilt; 9.9 deg at 45; 19.5 at 60; 44.8 at 80; 90 at 90), the eccentric term at roughly 2 eccentricity rad (11.47 deg, 46 minutes of a 24 h day, at eccentricity 0.1; the series `2e - e^3/4` is an approximation that gives 11.44). On an Earth-like planet nobody notices; on a tilted or eccentric one noon wanders by hours, which is real, and the HUD's dial shows the true sun.

## 6. The sun at a place

`latitude` and `longitude` are the place's, in radians once read from its `LatLon`.

```
sin(declination) = sin(axialTilt) sin(seasonAngle)                  any tilt, 0 to 180
sin(elevation)   = sin(latitude) sin(declination) + cos(latitude) cos(declination) cos(hourAngle)
sunEast  = -cos(declination) sin(hourAngle)
sunNorth =  sin(declination) cos(latitude) - cos(declination) sin(latitude) cos(hourAngle)
sunUp    =  sin(elevation)
azimuth  = atan2(sunEast, sunNorth)                                   from north, clockwise, wrapped to [0, 2 pi)
```

(Wikipedia "Solar zenith angle"; Meeus ch. 13.) A tilt above 90 has the same declinations as 180 minus it, so a backward-spinning planet has its mirror's seasons. The east-north-up vector is the unit vector the renderer lights and shadows with; azimuth follows the hour angle everywhere, at the poles too, and is undefined only when the declination is exactly +-90 deg, where the sun is at the zenith or nadir of a pole and `atan2(0, 0)` returns 0 (`det_math::atan2` does).

### Sunrise and sunset

The half-angle of daylight for a threshold elevation:

```
numerator   = sin(thresholdElevation) - sin(latitude) sin(declination)
denominator = cos(latitude) cos(declination)                     never negative
if numerator >= denominator    -> sunriseHourAngle = 0           never reaches the threshold: polar night
elif numerator <= -denominator -> sunriseHourAngle = pi          never drops below it: polar day
else                           -> sunriseHourAngle = acos(numerator / denominator)
daylightFraction = sunriseHourAngle / pi
```

This is `cos H0 = -tan(latitude) tan(declination)` (Wikipedia "Sunrise equation"; Meeus ch. 15) without the tan: comparing before dividing handles the poles and a declination of +-90 deg (a tilt of 90) without a special case.

Two thresholds, never mixed:

- Insolation uses the geometric centre of the star, a threshold of 0.
- Sunrise, sunset, day length, the day dial and the landing's snap use the top of the star's disk: `thresholdElevation = -asin(starRadius * kSunRadiusMeters / r)`, the star's angular radius at its current distance r. That is 0.27 deg for the Sun from Earth and several degrees for a planet close to a dim star (0.12 solar radii at 0.0115 AU is 2.8 deg), so it is not negligible on the planets where it matters. `validate()` keeps the planet's closest approach clear of the star, so the asin's argument stays below 1.
- Atmospheric refraction (34 arcmin at Earth's horizon) is not added. The atmosphere data has a strength in Earth atmospheres and no density profile or refractive index to work it from, and a refraction borrowed from Earth would be wrong on most planets. If the atmosphere model ever gives surface density and scale height, refraction joins the threshold there.

Twilight is the same routine at a lower threshold (civil -6, nautical -12, astronomical -18 deg). How bright twilight looks depends on the atmosphere, so the light level treats these as tunable, not physics.

### Sun events in time

`nextSunEvent` finds the next sunrise or sunset at a place, and `startClock` uses the same routine (section 10). Over a search window:

```
eventValue(time) = sin(elevation(time)) - sin(thresholdElevation(time))  the disk-top threshold
step = min(solarDaySeconds, orbitalPeriod) / 96                          orbitalPeriod / 96 when solarDaysPerOrbit == 0
solarRate = 2 pi solarDaysPerOrbit / orbitalPeriod                       only when solarDaysPerOrbit != 0
samples: every step across the window, plus every true noon and true midnight at the place inside it
true noon:     bisect on sign(solarRate) * wrap(hourAngle(time)) over
               meanNoon -+ bracketHalfWidth / |solarRate|, 50 steps
true midnight: the same round the mean midnight, on wrap(hourAngle(time) - pi)
bracketHalfWidth = min(maxEquationOfTime + 0.1, 0.9 pi)                 radians of hour angle
maxEquationOfTime = the largest |equationOfTime| over 360 even orbit fractions, from derivePlanetOrbit
```

The samples are taken in time order; a sunrise is a pair of neighbours where `eventValue` goes from below zero to zero or above, a sunset the reverse, and each bracketed crossing is refined by 50 bisection steps, which puts it within a microsecond on any planet in range. Counts are fixed by the window, so the answer is deterministic.

The noons and midnights are there because they are the day's elevation extremes: with the declination barely moving over a day, a day with any sunlight is above the threshold at its true noon and below it at the midnights either side, so every sunrise and sunset pair is bracketed, even a polar-edge day or night shorter than one step (a step is 15 minutes on Earth). There is no cap on the sample count; the cost is 96 samples per solar day or year in the window plus two per solar day, and 50 per event found, so a caller asking across a long window pays for it (`startClock` asks across one solar day). The mean noon and midnight are exact from the mean rate, and the true ones lie within the largest equation of time of them, so the bracket holds the root; the 0.1 rad margin covers the equation of time changing while the hour angle sweeps the bracket, and the cap below pi keeps the wrap's jump at +-pi out of it. Bisection's 50 steps are fixed, so the answer is deterministic. Where the two ends of the bracket have the same sign (a planet tilted near 90 deg, whose equation of time swings by most of a turn within a day), no noon or midnight sample is added for that day, and there the finest event the routine is sure to resolve is one step long.

## 7. Sunlight at the top of the atmosphere

```
flux               = solarConstant * inverseDistanceRatio^2
insolation         = flux * max(0, sin(elevation))                          instantaneous, W/m^2
dailyMeanInsolation = (flux / pi) * (geometricSunriseHourAngle sin(latitude) sin(declination)
                                     + cos(latitude) cos(declination) sin(geometricSunriseHourAngle))
```

with `geometricSunriseHourAngle` the sunrise half-angle at a threshold of 0. The daily mean is Berger's (1978, J. Atmos. Sci. 35, 2362; Wikipedia "Insolation"). Checks: the equator at an equinox gets flux / pi; a pole in polar day gets `flux sin(declination)` at the north pole; polar night gets 0.

`dailyMeanInsolation` is always exactly the average over all longitudes of the instantaneous insolation at that instant: averaging over the hour angle is averaging round a circle of latitude. So it is always a valid zonal mean. It is also the mean over this place's own day only when the planet turns fast against its orbit, so that declination and distance barely change in a day. Eccentricity matters here: near perihelion the sun moves round the sky faster than the mean, by `(1 + eccentricity)^2 / (1 - eccentricity^2)^1.5`. The rule counts days at that fastest pace:

```
perihelionSolarDaysPerYear = |solarDaysPerOrbit| * (1 - eccentricity^2)^1.5 / (1 + eccentricity)^2
dailyMeanIsLocal = perihelionSolarDaysPerYear >= kMinimumSolarDaysPerYearForDailyMean        30
```

Measured against the time integral (one solar day centred on the instant, at latitude 40, tilt 23.44, every 30 deg of longitude, eleven orbit fractions clustered round perihelion), a planet exactly at the bar differs from the zonal mean by at most 0.7% of the current flux at eccentricity 0, 1.1% at 0.3, 1.4% at 0.6 and 1.7% at 0.9. Counting plain solar days per year instead lets that grow to 84% at 0.9.

On a planet where `dailyMeanIsLocal` is false, sunlight depends on longitude: each longitude has its noons at different points of the orbit, and where the day and the year are commensurate some longitudes are hotter for good (Mercury's two hot longitudes). Its climate samples come from the time integral of the instantaneous insolation at the place:

```
meanInsolation(window, latitude, longitude) = (1 / durationSeconds) * integral over the window of insolation(time) d time
```

- `dailyMeanIsLocal`: integrate `dailyMeanInsolation` with a step of `orbitalPeriod / 360`, or one step if the window is shorter.
- Otherwise: integrate `insolation` with a step of `min(solarDaySeconds, orbitalPeriod) / 96` (`orbitalPeriod / 96` when the solar rate is 0).
- In both: the trapezoid rule, a step count of `clamp(ceil(durationSeconds / step), 1, kMaxInsolationSteps)` with `kMaxInsolationSteps` 100000, and the step shrunk to divide the window evenly. Fixed counts keep it deterministic.

Annual means: `solarConstant / (4 sqrt(1 - eccentricity^2))` over the whole planet; at a pole `solarConstant * sin(tilt) / (pi sqrt(1 - eccentricity^2))`. Averaged over the year, the poles get more sunlight than the equator above a tilt of about 54 deg (Ward 1974, JGR 79, 3375; Williams and Kasting 1997, Icarus 129, 254). The strongest single day at a pole already beats the equator's strongest day above about 18.6 deg. Dobrovolskis 2013 (Icarus 226, 760) covers eccentric, tilted planets in general.

## 8. The C++ surface

All of it is in `worldgen`, folder `libs/worldgen/worldgen/orbit/`, namespace `worldgen`. `worldgen` depends only on `foundation`, `world` depends on `worldgen`, and `sim` reaches it through `world`, so worldgen's stages, the world creator, the clock, the sim and world-view all call the same functions without a new dependency edge ([Monorepo structure](./monorepo-structure.md)).

```cpp
// worldgen/data/LatLon.h: the one latitude and longitude type, degrees
struct LatLon {
    double latDeg{};
    double lonDeg{};
};

// worldgen/data/PlanetParams.h
struct PlanetParams {
    // ...
    double rotationRate{0.946165}; // sidereal rotation period at formation, Earth days, > 0
    double axialTilt{23.4};     // tilt at formation, degrees, [0, 180], right-hand rule; > 90 spins backwards
    // ...
};

// worldgen/data/GeneratedWorld.h
struct OrbitalAlignment {
    double seasonAngleAtPerihelionDegrees{};   // [0, 360)
    double noonLongitudeAtPerihelionDegrees{}; // [0, 360), at the reference perihelion (orbitCycles 0)
};

struct GeneratedWorld {
    PlanetParams params;
    DerivedPlanetValues derived;
    OrbitalAlignment orbitalAlignment;  // stored in the planet file
    PlanetOrbit orbit;                  // built at generation and on load; not stored
    // ...
};

OrbitalAlignment drawOrbitalAlignment(uint64_t planetSeed);

// worldgen/orbit/PlanetOrbit.h
struct SeasonRange {
    double leastSunlight{};    // W/m^2, the lowest season signal over the profile's span
    double greatestSunlight{}; // W/m^2, the highest
};

inline constexpr int kLatitudeProfileCount = 181;     // whole degrees, -90 to 90
inline constexpr int kPlaceProfileLatitudeCount = 37; // every 5 degrees, -90 to 90
inline constexpr int kPlaceProfileLongitudeCount = 72;// every 5 degrees, 0 to 355

// Derived on load from stored data; never serialized.
struct PlanetOrbit {
    double orbitalPeriodSeconds{};
    double meanMotionRadiansPerSecond{};
    double eccentricity{};
    double semiMajorAxisMeters{};
    double starRadiusMeters{};
    double solarConstant{};                     // W/m^2 at the semi-major axis
    double seasonAngleAtPerihelionRadians{};
    double noonLongitudeAtPerihelionRadians{};
    double axialTiltRadians{};                  // actual, after tides
    double axialTiltDegrees{};                  // actual; the spin sign is decided on this
    double siderealRotationsPerOrbit{};         // actual, >= 0
    double solarDaysPerOrbit{};                 // signed; 0 means the sun stands still
    double siderealDaySeconds{};                // +infinity when siderealRotationsPerOrbit == 0; the climate clamps it
    double solarDaySeconds{};                   // +infinity when solarDaysPerOrbit == 0; display only
    double maxEquationOfTimeRadians{};          // largest |equation of time| over the year; brackets true noon
    double tidalSettlingTimeYears{};            // how long the tides need; settled when <= planetAge
    bool dailyMeanIsLocal{};                    // section 7
    bool hasSeasons{};                          // some place's swing reaches kSeasonSwingThreshold
    std::array<SeasonRange, kLatitudeProfileCount> latitudeSeasonProfile{}; // section 9: the full-day and slow cases
    std::vector<SeasonRange> placeSeasonProfile;  // latitude-major, 37 x 72; the resonant case only, else empty
};

// A planet whose sun goes round the sky at least this many times a year at perihelion's pace has a
// daily mean that stands for each place's own day (section 7).
inline constexpr double kMinimumSolarDaysPerYearForDailyMean = 30.0;

// The spin the tides leave and the days that follow from it (sections 3 to 5), without the sun's
// geometry or the season profiles: cheap enough for the world creator to call as a slider moves.
struct SettledSpin {
    bool settled{};
    double siderealRotationsPerOrbit{};
    double axialTiltDegrees{};
    double orbitalPeriodSeconds{};
    double siderealDaySeconds{};        // +infinity when siderealRotationsPerOrbit == 0
    double solarDaySeconds{};           // +infinity when solarDaysPerOrbit == 0
    double solarDaysPerOrbit{};
    double tidalSettlingTimeYears{};
};

SettledSpin settleSpin(const PlanetParams& params);

// Everything: the orbit, settleSpin's spin, applyActualSpin's values, and the season profiles.
PlanetOrbit derivePlanetOrbit(const PlanetParams& params, const DerivedPlanetValues& derived,
                              const OrbitalAlignment& alignment);

// Sets the actual spin and tilt and what follows from them (the solar rate and day, dailyMeanIsLocal,
// the largest equation of time); the season profiles are buildSeasonProfiles'.
void applyActualSpin(PlanetOrbit& orbit, double siderealRotationsPerOrbit, double axialTiltDegrees);

// +1 for a tilt of at most 90 degrees, -1 above; decided on degrees, never on cos(tilt).
double spinSignForTilt(double axialTiltDegrees);

// worldgen/orbit/SunPosition.h
struct PlanetTime {
    double startOrbitFraction{};  // orbit cycles from the reference perihelion at planet time 0; [0, 1)
                                  // from the slider, may fall just below 0 or reach 1 or more after the
                                  // sunrise snap; never wrapped
    double secondsSinceStart{};   // planet time, game seconds
};

struct SunState {
    double orbitFraction{};                 // [0, 1), 0 = perihelion
    double seasonAngleRadians{};            // astronomical; 0 = the sun crossing the equator heading north
    double declinationRadians{};
    double distanceRatio{};                 // r / semi-major axis
    double fluxWattsPerSquareMeter{};       // at the planet's current distance
    double hourAngleRadians{};              // true sun; 0 = local noon, > 0 = afternoon
    double equationOfTimeRadians{};         // apparent minus mean
    double localMeanTimeFraction{};         // [0, 1), 0 = mean midnight
    double elevationRadians{};              // geometric centre of the star
    double azimuthRadians{};                // [0, 2 pi), from north, clockwise
    double sunEast{}, sunNorth{}, sunUp{};  // unit vector toward the star, local east-north-up
    double insolationWattsPerSquareMeter{}; // instantaneous, top of the atmosphere
    double dailyMeanInsolationWattsPerSquareMeter{}; // zonal daily mean at this latitude
    double sunriseHourAngleRadians{};       // to the top of the star's disk; 0 polar night, pi polar day
    double daylightFraction{};              // sunriseHourAngleRadians / pi
};

SunState sunAt(const PlanetOrbit& orbit, PlanetTime time, LatLon place);

double meanInsolation(const PlanetOrbit& orbit, PlanetTime windowStart, double durationSeconds, LatLon place);

double orbitFractionAtSeasonAngle(const PlanetOrbit& orbit, double seasonAngleRadians);

enum class SunEventKind { Sunrise, Sunset };

// The first event of the kind after `from` within windowSeconds, as seconds after from.secondsSinceStart.
std::optional<double> nextSunEvent(const PlanetOrbit& orbit, PlanetTime from, double windowSeconds,
                                   LatLon place, SunEventKind kind);

// worldgen/orbit/Season.h
inline constexpr double kSeasonSwingThreshold = 0.2;

struct SeasonState {
    double phaseRadians{};               // [0, 2 pi): pi/2 = this place's sunlight peak, 3 pi/2 its low
    double swingFraction{};              // (greatest - least) / planet annual mean, section 9
    bool hasSeasonalSwing{};             // swingFraction reaches kSeasonSwingThreshold
};

SeasonState seasonAt(const PlanetOrbit& orbit, PlanetTime time, LatLon place);

// The season signal of section 9, W/m^2.
double seasonSignal(const PlanetOrbit& orbit, PlanetTime time, LatLon place);

// The planet's whole-year annual mean sunlight, the measure a swing is taken against.
double planetAnnualMeanInsolation(const PlanetOrbit& orbit);

// Fills the season profile and hasSeasons; returns the signal evaluations it took (section 9's costs).
int64_t buildSeasonProfiles(PlanetOrbit& orbit);

// worldgen/orbit/PlanetClock.h
inline constexpr double kMorningClockSeconds = 21600.0; // 06:00

struct ClockStart {
    PlanetTime planetTimeOrigin;        // the orbital position at planet time 0, after the snap
    double clockSecondsAtStart{};       // game seconds since the time zone's mean midnight at planet time 0
    double timeZoneLongitudeDegrees{};  // the first landing site's longitude
};

struct ClockReading {
    int64_t dayNumber{};                // 1 = the landing day
    double secondsSinceMidnight{};      // game seconds; grows without bound when the solar rate is 0
};

ClockStart startClock(const PlanetOrbit& orbit, double sliderOrbitFraction, LatLon landingSite);
ClockReading readClock(const PlanetOrbit& orbit, const ClockStart& clockStart, double secondsSinceStart);
```

The world creator runs `settleSpin` as the parameters change and shows the starting spin the player set beside the actual sidereal and solar day it ends at, with the year and the actual tilt. The worldgen stages' circulation (AtmosphereStage, PrecipitationStage, ClimateField's cell edges) reads the actual sidereal day, `orbit.siderealDaySeconds / kSecondsPerEarthDay`, never `params.rotationRate`, since the planet's air turns with its actual spin. `circulationRotationDays` in ClimateField.h gives it: a day at or past the slowest modelled rotation, `kSlowestModelledRotationDays` 100 days (the creator's slowest starting spin), is 100 days, which takes in a sidereal day of infinity (no spin) without dividing it; a day that isn't positive is an orbit that was never derived, and generation fails with a `GenerationError` rather than build a climate on it. So `GeneratedWorld::orbit` is derived before the first stage runs, and past the planet file, only the creator and the orbit derivation read `rotationRate`.

`PlanetTime::secondsSinceStart` is game seconds since the first landing, the planet time [Game clock](../design/features/game-clock.md#time-of-day-and-season-are-local) defines. A double holds whole seconds exactly to 2^53 (285 million years) and has a spacing of 4 microseconds at 1000 years; section 5's cycle counts are reduced before any trig; and summing frame deltas into it is not an error to correct, because that sum is planet time by definition and every reader takes the same number. IEEE addition is correctly rounded, so the same sequence of deltas gives the same time on every platform. Integer ticks would buy nothing the sim can use while its step is a real frame's delta.

### The planet file

The planet file stores `axialTilt` (float64) right after `rotationRate`, and the orbital alignment (`seasonAngleAtPerihelionDegrees`, then `noonLongitudeAtPerihelionDegrees`, float64 each) right after `seaLevelMeters`. The change that adds them bumps `kFormatVersion`; a file of another version is rejected and regenerated by the existing load path. `PlanetOrbit` is rebuilt on load, as `DerivedPlanetValues` is.

`validate()` checks that `axialTilt` is in [0, 180] and that the planet's closest approach clears the star: `semiMajorAxis * (1 - eccentricity) * kAstronomicalUnitMeters > starRadius * kSunRadiusMeters`.

## 9. Seasons

### The astronomical season angle

The season angle is in `SunState`. It is exact and cheap, and a calendar or a lore text can count by it. It is not a place's season, because it is blind to eccentric seasons, to the equator's two yearly peaks, and to slow rotators.

### Seasons by a place's own sunlight

A place's season is where it is in its own cycle of sunlight, from its peak to its low and back. That one rule covers every planet:

- An Earth: the usual seasons, opposite in the two hemispheres.
- No tilt, an eccentric orbit: one planet-wide cycle, peaking round perihelion and lowest round aphelion.
- Any tilt: the equator's sunlight peaks twice a year, at the equinoxes; whether that reads as two cycles a year depends on the swing (below).
- A backward-spinning planet: the same as its mirror below 90 deg.
- A slow rotator: each longitude has its own cycle, its long days and nights included.

The season signal is a direct function of time and place, the place's sunlight averaged over a window centred on the instant:

```
seasonWindow   = (solarDaysPerOrbit == 0) ? orbitalPeriod / 12 : min(solarDaySeconds, orbitalPeriod / 12)   descriptive: the code uses only arcHalfWidth
arcHalfWidth   = pi * min(1, |solarDaysPerOrbit| / 12)        the half-width of the hour angles the window sweeps
sunHeight      = sin(latitude) sin(declination)               declination and flux taken at the window's centre
sunSwing       = cos(latitude) cos(declination)
seasonSignal   = flux * arcAverage(sunHeight, sunSwing, hourAngle, arcHalfWidth)

arcAverage(sunHeight, sunSwing, centre, halfWidth):
    if halfWidth == 0: return max(0, sunHeight + sunSwing cos(centre))
    daylight = geometricSunriseHourAngle                       0 in polar night, pi in polar day
    total = 0
    for turn in -1, 0, 1:
        arcStart = max(centre - halfWidth, -daylight + 2 pi turn)
        arcEnd   = min(centre + halfWidth,  daylight + 2 pi turn)
        if arcEnd > arcStart: total += sunHeight (arcEnd - arcStart) + sunSwing (sin(arcEnd) - sin(arcStart))
    return total / (2 halfWidth)
```

The average over an arc of hour angles is exact in closed form, so there is no quadrature and no ripple from sampling; a full-turn arc gives exactly `dailyMeanInsolation`. The one approximation is holding the declination and the distance at the window's centre, the same one the zonal daily mean makes. A window of one solar day makes the signal the place's own daily mean; the cap of a twelfth of the year keeps an eccentric year's swing visible on a planet whose day is longer than that, and makes the arc a part of the day, so each longitude sees its own long day and night. The signal keeps no state, so it needs no warm-up.

`derivePlanetOrbit` builds the profile, the least and greatest of the signal, in one of three ways, each fixed in cost:

- Full-day arc (`|solarDaysPerOrbit| >= 12`, every planet where `dailyMeanIsLocal` among them): the signal is the same along a circle of latitude, so `latitudeSeasonProfile` holds each whole degree of latitude over 360 even orbit fractions of the year. 65,160 evaluations and 360 Kepler solves.
- Resonant (`2 solarDaysPerOrbit` an exact integer, which every settled planet is): day and year repeat together every year (integer) or every two years (half-integer), and each longitude has its own cycle. `placeSeasonProfile` holds every 5 deg of latitude and longitude (37 by 72) over that repeat, sampled at 720 even times. 1,918,080 evaluations and 720 Kepler solves.
- Any other slow rotator: day and year never repeat together, so over the planet's time every longitude meets every hour angle at every point of the orbit. `latitudeSeasonProfile` holds each whole degree of latitude over a 96 by 96 grid of orbit fraction and window-centre hour angle. 1,668,096 evaluations and 96 Kepler solves.

The worst case is under 2 million closed-form evaluations on load, whatever the eccentricity or the day. A slow rotator just off a resonance takes the third way and gets the range it reaches over a very long time, wider than one colony sees; the profile only normalizes the phase, so that is acceptable.

`seasonAt` interpolates the range at the place (linearly between whole degrees of latitude, or bilinearly on the 5 deg grid with longitude wrapping), computes the signal now and `orbitalPeriod / 720` later, and reads where it sits:

```
range           = greatestSunlight - leastSunlight
if range < kSeasonFlatFraction * planetAnnualMean:     kSeasonFlatFraction 1e-9
    phaseRadians = 0
level           = clamp(2 (sunlightNow - leastSunlight) / range - 1, -1, 1)       1 at the peak, -1 at the low
rising          = sunlightLater > sunlightNow
phaseRadians    = rising ? wrap to [0, 2 pi) of (pi/2 - acos(level)) : pi/2 + acos(level)
hasSeasonalSwing = swingFraction >= kSeasonSwingThreshold
```

The phase lines up with the season angle on an Earth-like planet (the sun furthest north is season angle pi/2, and phase about pi/2 at northern places). A cycle with two peaks a year runs through the phases twice.

### When there are no seasons

```
planetAnnualMean = solarConstant / (4 sqrt(1 - eccentricity^2))
swingFraction    = (greatestSunlight - leastSunlight) / planetAnnualMean
```

The swing is measured against the planet's global annual mean rather than the place's own mean: at a pole any tilt at all gives polar night, so its swing against its own mean is always about pi, even where the sun at its highest is a sliver.

`kSeasonSwingThreshold` is 0.2. A place below it has `hasSeasonalSwing` false (its phase is still computed), and the planet has seasons when any entry of its profile reaches it. Tilt and eccentricity both add to the swing, so the bar is on the swing, never on either alone. Why 0.2, with the other parameter at zero:

- On Earth (seasonAngleAtPerihelion 283 deg) the swing is 0.16 at the equator, reaches 0.20 at 8 deg and is 0.24 at 10 deg. The deep tropics, with wet and dry seasons but no warm and cold ones, fall under the bar. Where that edge sits depends on the alignment, between about 2 and 9 deg over all alignments, but the equator stays under the bar at every alignment (at most 0.17).
- A planet with no tilt has seasons from an eccentricity of about 0.04 (0.15 at 0.03, 0.20 at 0.04, 0.26 at 0.05). Earth's own 0.0167 gives 0.085, too little to feel.
- A circular orbit has seasons from a tilt of about 3 deg (the swing peaks at a pole: 0.14 at 2 deg, 0.21 at 3 deg).

Daily sunlight swing is a proxy: how much temperature swings also depends on ocean, air and thermal inertia, which belong to the seasonal climate and to [Weather](../design/game-systems/world/weather.md).

## 10. The clock and the first landing

### Planet time 0

The orbital position slider (world generation and landing) is an orbit fraction: linear in time, 0 at perihelion. At the first landing its position becomes planet time 0, and `startClock` turns it into the stored start:

1. Snap to sunrise. When `dailyMeanIsLocal`, the start moves to the sunrise at the landing site nearest the slider's position, searched over half a solar day either side with the sun event routine (section 6). A snap moves the orbit by at most half a solar day, no more than 1/60 of the year. The snapped `startOrbitFraction` is not wrapped: a sunrise just before the reference perihelion gives a value just below 0, and a slider near 1 whose sunrise falls after the next perihelion gives 1 or more.
2. No sunrise in that window (polar day or night): the start moves to the nearest moment within half a solar day when the zone's clock reads `morningClockSeconds = min(kMorningClockSeconds, solarDaySeconds / 4)`, with `kMorningClockSeconds` 21600 (06:00). On a day of 24 hours or more that is 06:00; on a shorter one it is a quarter of the day, so the start is always before noon (06:00 would come after noon on a day under 12 hours). That moment needs no search: the mean time advances at exactly the solar rate.
3. When `dailyMeanIsLocal` is false the start doesn't snap. Half a solar day is then more than 1/60 of the year, and a snap would move the season visibly. The start is the slider's position.
4. The time zone is the first landing site's longitude. When `solarDaysPerOrbit == 0`, `clockSecondsAtStart = kMorningClockSeconds` (21600, with no division by the infinite day). Otherwise `clockSecondsAtStart = sunAt(orbit, planetTimeOrigin, landingSite).localMeanTimeFraction * solarDaySeconds`; the landing site is on the zone's longitude, so its local mean time is the zone's.

The snap is silent, as the landing pick is: the slider stays where the player put it, and nothing on screen shows the start moved.

An hour on the clock is 3600 game seconds. `ClockStart` is saved with the game, not the planet: the same planet can be landed on at any orbital position.

The orbital alignment refers to the reference perihelion, `orbitCycles` 0, the one the slider's 0 marks. Worldgen's samples and the globe's slider use the year that starts there (orbit fractions 0 to 1), and planet time 0 lies in it or within half a solar day of it. On a fast-rotating or settled planet every year is the same, and on a slow one the year after the reference perihelion is the one worldgen sampled.

### Reading the clock

```
clockSeconds = clockSecondsAtStart + secondsSinceStart
if solarDaysPerOrbit == 0:
    dayNumber = 1, secondsSinceMidnight = clockSeconds
else:
    secondsSinceMidnight = fmod(clockSeconds, solarDaySeconds)
    dayNumber = 1 + round((clockSeconds - secondsSinceMidnight) / solarDaySeconds)
```

`fmod` is exact, so the day boundary is the same bits everywhere. A negative `solarDaysPerOrbit` (a sun crossing backwards) counts days the same way: `solarDaySeconds` is positive and `localMeanTimeFraction` still increases with time. Midnight is the mean sun's lowest point at the zone's longitude; the true sun drifts round it by the equation of time. When the solar rate is zero there is no midnight: the day stays Day 1 and the clock counts up from 06:00 without end. When it is not zero but tiny, the clock starts from the zone's true mean time at landing, however many hours that reads: the last midnight may have been years ago. The physics stands here. Tides settle most slow planets to an exact resonance, so a planet this close to a match that hasn't settled is rare.

## 11. Worked checks

Test expectations for the implementation. Angle tolerances are bounded by `det_math`'s accuracy: its atan2 and asin are good to about 1e-9 relative (`DeterministicMath.h`), and measured errors reach about 4.9e-10 rad, so a value that passes through them can't be held tighter than about 1e-9 rad (6e-8 deg). Inputs are PlanetParams unless noted; "spin given" tests set the actual spin and tilt on `PlanetOrbit` directly, bypassing section 4. The solar constant is 1361 W/m^2 where a value is quoted.

| Case | Inputs | Expect |
|---|---|---|
| Earth year | starMass 1, semiMajorAxis 1, planetMass 1 | 365.2563 d (+-0.001) |
| Earth day (spin given) | sidereal 86164.0905 s, tilt 23.44, eccentricity 0.0167 | solar day 86400.0 s (+-0.1) |
| Earth declination | season angle 90 deg | 23.44 deg (+-1e-7 deg) |
| Earth day length | latitude 40, season angle 90, eccentricity 0 | geometric 14.84 h; to the disk top (Sun's radius at 1 AU) 14.90 h (+-0.02) |
| Earth daily sunlight | eccentricity 0: equator at an equinox; north pole at season angle 90 | 433.2 W/m^2; 541.4 W/m^2 (+-0.1) |
| Earth seasons | eccentricity 0.0167, tilt 23.44, seasonAngleAtPerihelion 283 | swing 0.157 at the equator (hasSeasonalSwing false), 0.209 at 8.5 deg, 0.237 at 10 deg (both true) (+-0.003); planet has seasons |
| No tilt, no eccentricity | tilt 0, eccentricity 0 | every place: phase 0, swing 0, hasSeasonalSwing false; planet has no seasons |
| Azimuth and the sun vector | Earth, eccentricity 0, season angle 0 | equator at noon: sunUp 1, sunEast 0, sunNorth 0 (+-1e-12); latitude 40 at noon: elevation 50 deg (+-1e-7 deg), azimuth 180 deg (+-1e-9 deg, which holds only because sunEast is 0 at noon and `atan2(0, -x)` is exactly pi); latitude 40 at hour angle +90 deg: elevation 0, azimuth 270 deg (+-1e-7 deg) |
| Mars (spin given) | semiMajorAxis 1.523679, planetMass 0.107, sidereal 88642.66 s, tilt 25.19 | year 686.97 d; solar day 88775.2 s (+-0.5) |
| Venus (spin given) | semiMajorAxis 0.723332, planetMass 0.815, sidereal 243.0185 d, tilt 177.36 | year 224.70 d; solarDaysPerOrbit 1.9246 (+-1e-4), positive, so the sun rises in the local east under the right-hand rule; solar day 116.75 d; declinations identical to a tilt of 2.64 (+-1e-12) |
| No tilt, eccentric | tilt 0, eccentricity 0.1, semiMajorAxis 1 | declination always 0; equator daily mean 534.8 W/m^2 at perihelion, 358.0 at aphelion; every place's phase pi/2 round perihelion and 3 pi/2 round aphelion; equation of time peaks at +-11.47 deg of hour angle (+-0.01) |
| Slow rotator (spin given) | semiMajorAxis 0.387098, planetMass 0.0553, eccentricity 0.2056, tilt 0, 1.5 rotations per orbit | year 87.969 d; solarDaysPerOrbit 0.5 exactly; solar day 175.94 d, two years; dailyMeanIsLocal false; the noon longitude at each perihelion moves by 180 deg (+-1e-9) from one year to the next; seasons differ by longitude |
| Synchronous by tides | starMass 0.3, starRadius 0.3, semiMajorAxis 0.1, rotationRate 1, axialTilt 23.4, eccentricity 0, planetAge 4.5e9 | year 21.09 d; settling 8.79e5 yr (+-1%); siderealRotationsPerOrbit exactly 1; tilt 0; solarDaysPerOrbit exactly 0; the hour angle at every place constant over time; clock Day 1 forever, from 06:00 |
| Synchronous, eccentric | as above with eccentricity 0.1 | equilibrium 1.0 turns per orbit (pseudo-synchronous 1.060); noon longitude rocks +-11.47 deg once a year (+-0.01) |
| Resonance rule | eccentricity 0.19; 0.21; 0.2056; 0.3; 0.5 | 1.0; 1.5; 1.5; 1.5; 3.0 turns per orbit |
| Mercury-sized body settles | starMass 1, semiMajorAxis 0.387098, planetMass 0.0553, planetRadius 0.383, rotationRate 1, planetAge 4.5e9 | eccentricity 0: settles in 2.72e8 yr (+-1%) to 1.0 turns per orbit; eccentricity 0.2056: 2.70e8 yr (+-1%) to 1.5 turns per orbit, solarDaysPerOrbit exactly 0.5, tilt 0 |
| Earth despinning | the default planet with rotationRate 1.0 (a 24.000 h sidereal day), planetAge 4.5e9 | sidereal 25.374 h, solar 25.448 h (+-0.005); not settled; tilt unchanged |
| Default day | the default planet with rotationRate 0.946165 (a 22.708 h sidereal day), planetAge 4.5e9 | sidereal 23.934 h, solar 24.000 h (+-0.005) |
| Tilt crossover | eccentricity 0 | annual mean at the pole below the equator's at tilt 53.5, above at 54.5 |
| Equation of time, tilt only | eccentricity 0, tilt 23.44 | peak 2.467 deg of hour angle (+-0.001) |
| Kepler | eccentricity 0.95, mean anomaly across (-pi, pi] | residual of `meanAnomaly - (eccentricAnomaly - eccentricity sin(eccentricAnomaly))` under 1e-12 |
| Season angle round trip | eccentricity 0, 0.5, 0.95; 360 season angles each | the season angle at `orbitFractionAtSeasonAngle(angle)` equals the angle (+-5e-9 rad) |
| Daily mean against the integral | eccentricity 0, 0.3, 0.6, 0.9, each at perihelionSolarDaysPerYear exactly 30; tilt 23.44, latitude 40, longitudes every 30 deg, orbit fractions 0, 0.005, 0.01, 0.02, 0.05, 0.1, 0.25, 0.5, 0.9, 0.95, 0.98 | `dailyMeanIsLocal` true; mean of `insolation` over one solar day centred on the instant (2000 trapezoid steps) differs from `dailyMeanInsolation` by at most 0.025 times the current flux |
| Season signal, full arc | any planet, arcHalfWidth pi | `seasonSignal` equals `dailyMeanInsolation` (+-1e-9 relative) at every latitude, polar day and night included |
| Season profile cost | eccentricity 0.95 with 1308 solar days per orbit; a settled 3:2 planet; solarDaysPerOrbit 0.37 | profiles built by the full-day, resonant and third ways, with 65,160, 1,918,080 and 1,668,096 signal evaluations |
| Sun events | Earth-like planet, eccentricity 0; latitude 66.82 at season angle 270 deg (a day of about 11.4 min); latitude 66.29 at season angle 90 deg (a night of about 8 min) | both the short day's sunrise and sunset and the short night's sunset and sunrise are found, though each is shorter than one 15-minute step |
| Morning start | solar day 10 h, polar night at the landing | clockSecondsAtStart 9000 s (+-1e-3 s), a quarter of the day, before noon |
| Clock rollover | solar day 86400 s, clockSecondsAtStart 0 | at 86399.9 s: Day 1, 86399.9 s; at 86400 s: Day 2, 0 s |
| Backward sun | tilt 0, 0.5 rotations per orbit (solarDaysPerOrbit -0.5) | solar day two years; the day number rolls over every two years; localMeanTimeFraction increases with time |
| Landing snap | Earth-like planet, slider 0.25, landing at latitude 40 | the start is within half a solar day of the slider; the sun's elevation there equals the disk-top threshold within 1e-6 rad and is rising |
| Snap before perihelion | Earth-like planet, slider 0.0005, landing longitude chosen so the nearest sunrise comes before perihelion | `startOrbitFraction` below 0, not wrapped to near 1; `sunAt` continuous across planet time 0 |
| Snap past perihelion | Earth-like planet, slider 0.9995, landing longitude chosen so the nearest sunrise comes after the next perihelion | `startOrbitFraction` 1 or more, not wrapped to near 0; `sunAt` continuous across planet time 0 |
| Alignment stored | any planet | save and load give bit-equal `seasonAngleAtPerihelionDegrees` and `noonLongitudeAtPerihelionDegrees` |
| Bit identity | a fixed grid of times and places on the Earth, Venus, slow-rotator and synchronous planets above | an FNV-1a hash over the bits of every `SunState` and `SeasonState` field equals its golden value on every CI compiler |

### Edge cases each with a test

- Zero tilt: declination 0, no polar day or night, the season angle still advances, seasons only from eccentricity.
- Tilt exactly 90: declination reaches +-90 at the solstices; the sunrise routine and azimuth at the pole stay finite; spinSignForTilt +1.
- Tilt above 90: the same declinations and seasons as 180 minus it; the solar rate per section 5.
- Polar day and polar night: `sunriseHourAngleRadians` pi and 0; the daily mean gives `flux sin(latitude) sin(declination)` and 0.
- Latitude exactly +-90: no division by cos(latitude); the elevation is the declination at the north pole and minus it at the south, whatever the hour angle.
- Solar rate exactly 0: no division anywhere; the hour angle is fixed by longitude apart from libration; the clock stays on Day 1.
- A solar day longer than the year: `dailyMeanIsLocal` false; sunlight by longitude through `meanInsolation`; seasons by place when resonant, otherwise by latitude over all hour angles; no landing snap.
- Eccentricity up to 0.95: Kepler converges in 8 steps; the flux swings 1521 times from perihelion to aphelion and nothing overflows.
- A spin braked through zero: `siderealRotationsPerOrbit` 0 gives `siderealDaySeconds` infinity and `solarDaysPerOrbit` -1; nothing divides by either.
- `validate()` rejects an axialTilt of -1 and of 180.1, accepts 0 and 180, and rejects a semi-major axis whose closest approach is inside the star.

## 12. Effect on the code

- PlanetParams has `axialTilt`. `validate()` checks it and the closest approach (section 8); every preset takes the default; the creator's parameter panel has a tilt slider from 0 to 180, default 23.4.
- `worldgen/data/PhysicalConstants.h` holds the constants of section 1, and `derive()` reads them. Its astronomical unit changes from 1.496e11 to 1.495978707e11 m, which shifts `solarConstant` and with it the equilibrium temperature, every climate field and the WorldHash of every planet.
- `DerivedPlanetValues::rotationPeriodSeconds` is removed: the planet's spin has one source, `PlanetOrbit::siderealDaySeconds`. PlanetIO.test.cpp's comparison of it goes with it.
- `LatLon` moves to `worldgen/data/LatLon.h`, which LandingSite.h, SphericalProjection.h and the orbit headers include; planet-view's PlanetPicker uses it in place of its own copy.
- `GeneratedWorld` has `orbitalAlignment`, drawn at the start of generation, and `orbit`, built at generation and on load beside `derived`.
- PlanetIO writes and reads `axialTilt` and the alignment where section 8 puts them, `kFormatVersion` is bumped, and the layout comment in PlanetIO.h lists them.
- New sources `worldgen/orbit/PlanetOrbit.cpp`, `SunPosition.cpp`, `Season.cpp` and `PlanetClock.cpp` go in the explicit `add_library(worldgen ...)` list in `libs/worldgen/CMakeLists.txt`; their tests are `*.test.cpp` beside them, which the test glob picks up.
- AtmosphereStage, PrecipitationStage and ClimateField's cell edges read the actual sidereal day through `circulationRotationDays` (section 8). Even the default planet's spin changes by 5% (section 11), so all climate output moves with it: the WorldHash golden is re-pinned, the heavy acceptance gates hold as they are, and the Quick Start planet is regenerated (its landing origin and drop stand).
- The climate's seasonal cycle, `T(month) = T_mean + A cos(2 pi month / 12)` with `A` baked as `temperatureRange` in AtmosphereStage (eccentricity widens it, tilt plays no part), is replaced by the worldgen seasonal climate work with samples of `meanInsolation` at orbital positions, per latitude on a planet where `dailyMeanIsLocal` and per place otherwise. Its spec is its own; this one gives it the function.
- The game clock builds on `PlanetClock.h`, as [Game clock](../design/features/game-clock.md#effect-on-the-code) lists. `PlanetTime::secondsSinceStart` is `TimeSystem::simulationSeconds` once that spec redefines it as game seconds; the `simulationSeconds` of the code it replaces counts game minutes (`kSimulationSecondsPerGameHour` 60), and is not passed in.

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
- IERS Conventions (2010), Technical Note 36: Earth's Love number k2 and gravitational parameter.
- Wikipedia: "Solar zenith angle", "Insolation", "Equation of time", "Kepler's equation", "Sunrise equation", "Synodic day", "Solar time".
