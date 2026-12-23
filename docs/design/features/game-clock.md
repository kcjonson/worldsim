# Game clock

How the planet's day and year become time in the game: the one clock rate, what runs on game time and what doesn't, what colonists' bodies follow, and what the HUD shows.

The planet decides how long a day and a year are. The game decides only how fast game time runs against real time, and that rate is the same on every planet.

## The planet sets the day and the year

Day length, year length, and whether there are seasons at all come from the planet's model, never from a constant in the game. The model (epic WOR-50, season and day/night model; its task WOR-746, day length and season from orbit and latitude) derives them from the generated planet's rotation, axial tilt, orbit and eccentricity, all [planet parameters](./world-generation/planet-parameters.md#rotation-rate), after the star's tides have braked the spin; the year itself is derived from the orbit by Kepler's third law. [Planet orbit and rotation](../../technical/planet-orbit-and-rotation.md) is that model's spec, and the [Season system](./season-system.md) is the orbital position slider's.

| Value | From | Used here for |
|---|---|---|
| Solar day | rotation period and orbital period (the synodic day, sunrise to sunrise) | the length of a day on the clock and the day count |
| Year | orbital period, in solar days | the calendar |
| Sun position, by date and place | the planet's rotation and the place's longitude | night, the day/night visuals, the day dial |
| Daylight and night, by date and place | tilt, orbital position, latitude | sunrise and sunset, how long night lasts |
| Season, by date and place | the place's own cycle of daily sunlight (tilt, eccentricity, latitude, orbital position): where it is between its yearly peak and low, and whether it swings enough to count | everything seasonal; the HUD shows no season |

A planet with little axial tilt and a near-circular orbit has no seasons, and the game shows none; [Planet orbit and rotation](../../technical/planet-orbit-and-rotation.md#when-there-are-no-seasons) sets the bar on how much each place's sunlight swings, to which tilt and eccentricity both add. Its year still exists: year-based timers (the crop calendar ratio, anything counted in years) run on the orbital period as usual, and the seasonal temperature swing is zero. A day can be 10 hours or 100; at a high latitude a night can last weeks. A planet whose spin the star's tides have matched to its orbit has a solar day without end: the sun stands still over each place, high over some and never risen over others. Nothing treats it as a special kind of planet; its solar rate is simply zero.

The game takes those values as given and tunes nothing about them. The default planet's day is chosen in WOR-748 (the default world's day length) by picking planet parameters, not by overriding the clock.

### The sun and the season are local

The planet has one time: game seconds since the first landing, the same everywhere, counted from the orbital position chosen at landing ([Starting time](#starting-time)). Everything the sun decides is local to a place on the globe, worked out from that one time and the place's latitude and longitude. There are no settlements to hang it on: a colonist can walk many kilometres from the others and sleep there for the night, and the sun and weather where he lies are his. Two colonists on opposite sides of the planet read the same time on the clock while one has the sun overhead and the other has night; one in each hemisphere sees its yearly peak of sunlight while the other sees its low; one on the equator sees little season at all.

Sun and weather are both functions of position and time, and nothing about them is held per chunk:

- The sun's values (its position, daylight, season) are a formula of the position's latitude and longitude and the planet time.
- [Weather](../game-systems/world/weather.md) is computed at the position from the planet's climate there (read from the resident planet data, the same planet chunk generation reads its terrain from), the season and the sun's position there, and deterministic noise in space and time. Two plants a few metres apart get slightly different weather, and nothing steps at a chunk edge, because chunks play no part in it.

A position's latitude and longitude come from where it is on the planet, never from chunk indices, and must stay true however far colonists go. The build keeps latitude and longitude accurate anywhere a colonist can walk ([World coordinates](../../technical/world-coordinates.md)). A chunk is a unit of storage and streaming, 512 m across, much finer than the planet's climate (a climate cell is several kilometres), so it has nothing to hold.

Ground close together still reads as one place: across a few hundred metres the sun differs by seconds and the weather by little, and its variation by ground (cooler on high ground, wetter on a windward slope) is what shows. What weather leaves behind and builds up over days (snow on the ground, wet soil, groundwater) is not weather and is kept with the ground, point by point; [Weather](../game-systems/world/weather.md#what-it-leaves-behind) says where.

### Two places it is read

There is one function of place and time; what differs is the place it is asked about. Everything that reads the sun or the weather reads it in one of two ways.

At its own position in the world, whether or not it is on screen:

- Plants and crop stands: growth through the season, the daily crop tick, thermal time, frost and heat damage, dormancy, regrowth.
- Colonists: cold and heat on the body, sleeping in light, working in the dark, getting wet in rain.
- Items left outside: getting wet, snow on them.
- The ground: weather is read at each point of the ground mesh, about a metre apart ([World coordinates](../../technical/world-coordinates.md) section 2.1): its wetness, lying snow, groundwater recharge and soil temperature.
- Fire and smell, which run over the same mesh: the dryness, heat, wind and rain at each point set how fire catches and spreads there and how smell drifts over it.
- How each of these is drawn: a frost-bitten seedling, a wet patch of ground, snow on a roof, shown as that thing's own state. A thing's own lighting (a lamp's pool, a shadow) comes from its own position too.

At the point at the centre of the view, as one value for the whole screen:

- The light level: the darkness of night, the light of dawn and dusk.
- The weather drawn over the view: rain, falling snow, cloud shade, fog, wind on the drawn weather.
- Ambient sound: night, rain, wind.
- The HUD's day dial and the minimap ([The clock face](#the-clock-face)). The day number and the time are the planet's one clock and read no place.

The second list is presentation only: nothing in the simulation reads the centre of the view, and a plant there reads exactly what the screen shows because it asks the same function at the same place.

## One clock rate

At 1x, one real second is one game minute: game time runs 60 times faster than real time (`kClockRate` 60). It is the same on every planet, so a colonist gets the same work done per real minute everywhere and a long day simply takes longer to play:

| Solar day | Real time per day at 1x | At 3x | At 10x |
|---|---|---|---|
| 10 h | 10 min | 3 min 20 s | 1 min |
| 24 h (Earth-like) | 24 min | 8 min | 2 min 24 s |
| 48 h | 48 min | 16 min | 4 min 48 s |
| 100 h | 1 h 40 min | 33 min | 10 min |

The rate is the one clock tuning number. Speeds stay pause, 1x, 3x and 10x, and only the player changes them.

Prior art: the genre's 1x day on an Earth-like day is 7 to 24 real minutes (Factorio 7, Timberborn 7.7, ONI 10, Stardew about 14 for the waking day, RimWorld 16.7, Going Medieval about 21, Prison Architect about 24). Factorio: Space Age is the one shipped game with several planets' day lengths; it keeps one tick rate and work speed and lets each planet's day run as long as it is (7 to 20 real minutes), which is the model here.

## What runs on game time

Everything a colonist does, needs, feels and grows runs on honest game time, authored in units that read right on the clock:

- Actions take believable time. Sleep is about 8 hours, a meal 20 to 30 minutes, a drink a few minutes, a wash 15 to 20, a recipe from tens of minutes to hours, picking a berry bush on the order of half an hour.
- Needs drain at rates that make a human's day: hungry two or three times a body day, thirsty more often, tired after about 16 waking hours.
- Thoughts, mood easing and memory are in game hours.
- Regrowth, crop development and other living timers run in game hours and days on the same clock.

### Walking is the exception

Walking is the one thing that does not run on honest game time, as in every colony sim. At the clock rate a real walking pace would cross 80 m in a real second, so movement keeps its on-screen speed: 2 m a real second at 1x, which is 2 m a game minute. A 100 m walk takes about 50 real seconds and so about 50 game minutes on the clock.

The game hides the mismatch rather than fixing it: no walk is ever shown with a duration, and the task list shows what a colonist is doing, not when he'll arrive. RimWorld (about 15 to 20 times slower than a real walk on its clock) and Stardew run the same way, and players notice it only on large maps. Movement speed is authored as that on-screen speed, separate from the clock rate, so tuning one never changes the other. The 2 m is on ground of modifier 1 (Dirt); the ground under a mover scales it, from 0.50 wading a stream to 1.05 on Rock and 1.15 on a Wood floor ([Biome ground covers](./game-view/biome-ground-covers.md#movement-speed-modifiers)).

## Colonists keep a 24-hour body

Colonists are human. Their needs, sleep and waking hours follow a body clock of about 24 hours whatever the planet does. Sleep is triggered by the Energy need, which drains over about 16 waking hours and refills over about 8 of sleep; nothing in the needs or the AI reads the sun or the clock face to decide when to sleep. On a 60-hour day colonists sleep through part of the daylight, and on a 12-hour day they work through a night. Other factors may join Energy later as weighted effects (how long a colonist has been awake, whether he prefers sleeping in light or dark, the time of day), but Energy leads.

The sun matters to them through the world, not through their bodies:

- Sleeping in light is worse sleep, and in time colonists resent it, so the player manages where and when they sleep (dark rooms, shutters, a shift through the night; see [Schedules](../game-systems/colonists/schedules.md)). Light is the light level at the colonist's own position, after any roof, wall or shutter between him and the sun. Colonist sleep is WOR-750 (colonist sleep).
- Night is dark and colder, and working out in the dark is slower and riskier until there are lights. Light sources come with the Lighting epic.

That tension, a sun on its own schedule against people who need eight hours, is a gameplay element on purpose, and it scales with how far the planet's day is from 24 hours.

## What the player sees

### Sampled at the centre of the view

What covers the whole screen reads the exact point at the centre of the view, as listed in [Two places it is read](#two-places-it-is-read); things in the world show their own state. Panning shows each place's own light, weather and sun on the dial, easing as the view moves. The day number and the time are the planet's one clock and don't change with the view.

The light is one value for the whole screen, from that point. Even at the widest zoom a view covers far too little of the planet for the sun to differ across it.

### The clock face

The colonists have no calendar, no local dates and no culture of timekeeping to inherit: all they know is how long it has been since they landed, and where the sun is. The HUD shows time their way:

There is one global time for the whole planet, set by the first landing. There are no time zones and no local hours, for the player, for colonists, or for any rule in the game data; `hour` is always the time the top bar shows. What differs from place to place is the sun: anything that depends on darkness asks whether it is night there. Midnight is when the mean sun is lowest at the first landing site's longitude, and noon when it is highest. The clock runs on that even mean time; the real sun drifts round it through the year (the equation of time), by minutes on an Earth-like planet and by hours on a tilted or eccentric one, and the dial shows the real sun. A colonist far from the others reads the same day and time as they do, while the sun over him may be somewhere else entirely.

Kevin, 2026-12-22: "lets just have a single global time. timezones in the real world are awful. and buggy!"

- **Day N**: days since landing, Day 1 the landing day, Day 2 from the first midnight after it. A day is one full rotation of the planet against its sun, the solar day the planet model gives. "Sol" is not used; the top bar shows Day only.
- **The time**: real hours and minutes since midnight on the planet's one clock, so a 40-hour day reads 00:00 to 39:59 and noon at the first landing site is 20:00, and a 10-hour day reads 00:00 to 09:59. An hour on the clock is an hour of sleep or work on every planet. Midnight, not dawn, is the zero: dawn moves through the year and doesn't happen at all in a polar day, and a zero at midnight keeps noon at half the day.
- **A day dial** beside it, showing where the sun is at the centre of the view: night, dawn, day, dusk, and through a polar day or night the sun up or down all day. It reads the day at a glance on any planet, and on a long day it does what the hour number can't.

Day N always counts solar days, and there is no 24-hour fallback. On a planet with a very long solar day the day stays Day 1 for a long time and the hours since midnight count well past 24, into the hundreds or thousands. On a planet whose solar rate is zero there is no next midnight at all: it is Day 1 for good, and the hours count up from 06:00 at the landing without end ([Starting time](#starting-time)). The dial shows the sun where it stands, which differs by place.

Durations shown to the player (a thought's time left, a craft's time left) are in game hours and minutes up to 48 hours, and in 24-hour days beyond, so they read the same wherever the thing is. The thought log stamps an event as "Day N, HH:MM" in the global time, so stamps from colonists anywhere read and order on one clock.

## Starting time

The game's orbit starts where the player left the [orbital position slider](./season-system.md) on the landing screen, a fraction of the year from perihelion: that position is the origin of the planet's time, and the starting season at every place is derived from it, as every later season is from the orbit's progress since. On a planet that turns fast against its year, the start moves to the sunrise at the first landing site nearest the slider's position, at most half a solar day away. The move is silent: the slider stays where the player put it. Where there is no sunrise in that half day either side (a polar night or polar day), it moves instead to the nearest moment the clock reads 06:00. On a slower planet a move of half a day would shift the season visibly, so the game starts exactly at the slider's position, at whatever time the sun gives at the first landing site; where the solar rate is zero, and the sun gives no time, the clock starts at 06:00 on Day 1. Ground a colonist walks to later reads the same clock, under whatever sun and season that place has. [Planet orbit and rotation](../../technical/planet-orbit-and-rotation.md#10-the-clock-and-the-first-landing) has the arithmetic.

Where the clock is set from (the first landing's longitude) and when the game starts are two separate things. Starting at sunrise is today's choice and no part of the clock: a later, harder difficulty could land the colonists in the middle of the night, and the clock would read the right time for it (Kevin, 2026-12-22, a possible future mode, not planned work).

## Tuning

| Parameter | Value | Where it applies |
|---|---|---|
| Clock rate (`kClockRate`) | 60 game seconds per real second at 1x | the game clock and everything on game time |
| Speeds | 0, 1x, 3x, 10x | the speed controls |
| Walking speed | 2 m per real second at 1x on ground of modifier 1, times the ground's modifier elsewhere | movement only, independent of the clock rate |
| Body day | about 24 hours: 16 awake, 8 asleep | the Energy need's drain and refill |

Day length, daylight, year length and seasons are not tuning: they come from the planet.

## In the code

WOR-749 built this in three parts: game seconds, the planet clock, and night.

- `simulationSeconds` is game seconds. The player's speed (0, 1, 3, 10) and the clock rate (`kClockRate`, 60) are separate: movement and physics read the speed only, so walking keeps its on-screen pace, and everything on game time reads speed times clock rate ([Main loop timing](../../technical/main-loop-timing.md#clocks-and-units)). Action durations, work rates and `regrowthTime` are authored in game seconds; `kSimulationSecondsPerGameHour` is 3600.
- `TimeSystem` is built from the planet's orbit, the landing's `ClockStart` and a `PlanetLocator`. It reads the day number and the time through the orbit library's `readClock` ([Planet orbit and rotation](../../technical/planet-orbit-and-rotation.md#8-the-c-surface)), so a day is the planet's solar day and the hours run past 23 on a longer one, and it answers the sun at a place (`sunAt`). There is no session save yet, so `ClockStart` lives in `GameWorldState`, passed from the loading scene to the game scene.
- A landing starts a fifth of the year before the landing site's longest day (`worldgen::landingOrbitFraction`), or at the start of the orbit on a planet with no tilt, then snaps to the nearest sunrise there.
- The condition term `hour` is the clock's hours since midnight, the same number the top bar's time comes from. `is_night` reads the asking colonist's own place: night while the sun there is more than 6 degrees under the horizon (`DayPhase`).
- The top bar shows the day, the time and a day dial for the sun at the centre of the view, and no season.
- Night is one shade over the whole view (`worldview::NightShade`), drawn after the world and under the player visibility cover. What is in the world darkens with it, built floors and committed blueprints included. What is player feedback stays at full light: the HUD, the selection indicator, the move marker, the drawing preview and the placement ghost, all drawn after it. The selected thing's outline is the exception for now: it is drawn inside the entity pass, sorted by depth so nearer things cover it, so it dims with the world. Its opacity is a function of the sun's height at the centre of the view alone: none while the sun is up, rising on a smoothstep as it goes down, and at its darkest from `nightElevationDegrees` (-12, the end of nautical twilight) on down. Half the darkest falls at -6, the end of civil twilight, where `is_night` starts for a colonist; that limit stays one constant in the sim (`ecs::kCivilTwilightElevationRadians`), and the shade doesn't read it. The colour, the darkest opacity (0.5, at most 0.9, so colonists and ground stay readable) and the night elevation are view.xml's `<night>`, taken live by the `view-config` dev verb. The dev `time` view's `light.alpha` is the opacity last drawn. The dev `time` view, its `set` (forward only) and `skip` (minutes, hours or solar days) verbs, and the thought log's stamps take the planet clock.

## Related

- [Season system](./season-system.md): the orbit, day length and season model this reads (WOR-50, season and day/night model; WOR-746, day length and season from orbit and latitude; WOR-138, the orbit and axial-tilt spec)
- [Planet orbit and rotation](../../technical/planet-orbit-and-rotation.md): the year, the solar day, the sun at a place, each place's season, and the clock's arithmetic
- [Planet parameters](./world-generation/planet-parameters.md): rotation, axial tilt, orbit and eccentricity
- [Weather](../game-systems/world/weather.md): weather by position and what it leaves on the ground
- [Farming](../game-systems/world/farming.md): crops tick once a day and scale by the calendar ratio, 365 over the planet's year in game days, so they follow whatever year the planet has
- [Needs](../game-systems/colonists/needs.md): the need thresholds the drain targets above work with
- [Main loop timing](../../technical/main-loop-timing.md): which systems run on the game clock
- Specboard: epic WOR-744 (day/night cycle and seasons in the game), WOR-748 (the default world's day length), WOR-749 (time-of-day and season simulation and day/night visuals), WOR-750 (colonist sleep)
