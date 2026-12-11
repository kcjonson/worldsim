# Game clock

How the planet's day and year become time in the game: the one clock rate, what runs on game time and what doesn't, what colonists' bodies follow, what the HUD shows, and when the game speeds itself up.

The planet decides how long a day and a year are. The game decides only how fast game time runs against real time, and that rate is the same on every planet.

## The planet sets the day and the year

Day length, year length, and whether there are seasons at all come from the planet's model, never from a constant in the game. The [Season system](./season-system.md) (epic WOR-50, its day-length task WOR-746) derives them from the generated planet's rotation, orbit, axial tilt and eccentricity:

| Value | From | Used here for |
|---|---|---|
| Solar day | rotation period and orbital period (the synodic day, sunrise to sunrise) | the length of a day on the clock and the day count |
| Year | orbital period, in solar days | the calendar |
| Time of day, by place | the planet's rotation and the place's longitude | the clock, night, the day/night visuals |
| Daylight and night, by date and place | tilt, orbital position, latitude | sunrise and sunset, how long night lasts |
| Season, by date and place | tilt, eccentricity, latitude | the HUD's season and everything seasonal |

A planet with no axial tilt and a near-circular orbit has no seasons, and the game shows none. A day can be 10 hours or 100; at a high latitude a night can last weeks. A tidally locked planet has no solar day at all: the sun stands still over each place.

The game takes those values as given and tunes nothing about them. The default planet's day is chosen in WOR-748 (the default world's day length) by picking planet parameters, not by overriding the clock.

### Time of day and season are local

The planet has one time: game seconds since the first landing, the same everywhere. Everything the sun decides is local to a place on the globe, worked out from that one time and the place's latitude and longitude. Two settlements on opposite sides of the planet see noon and midnight at once; one in each hemisphere sees summer and winter at once; one on the equator sees little season at all.

Sun and weather are both functions of position and time, and nothing about them is held per chunk:

- The sun's values (time of day, daylight, season) are a formula of the position's latitude and longitude and the planet time.
- [Weather](../game-systems/world/weather.md) is computed at the position from the planet's climate there (read from the same planet data chunk generation reads), the season and time of day, and deterministic noise in space and time. Two plants a few metres apart get slightly different weather, and nothing steps at a chunk edge, because chunks play no part in it.

A position's latitude and longitude come from the world's projection around the landing site, never from chunk indices. A chunk is a unit of storage and streaming, 512 m across, much finer than the planet's climate (a climate cell is several kilometres), so it has nothing to hold.

A settlement still reads as one place: across a few hundred metres the sun differs by seconds and the weather by little, and its variation by ground (cooler on high ground, wetter on a windward slope) is what shows. What weather leaves behind and builds up over days (snow on the ground, wet soil, groundwater) is not weather and is kept with the ground; [Weather](../game-systems/world/weather.md#what-it-leaves-behind) says where.

### Two places it is read

There is one function of place and time; what differs is the place it is asked about. Everything that reads the sun or the weather reads it in one of two ways.

At its own position in the world, whether or not it is on screen:

- Plants and crop stands: growth through the season, the daily crop tick, thermal time, frost and heat damage, dormancy, regrowth.
- Colonists: cold and heat on the body, sleeping in light, working in the dark, getting wet in rain.
- Items left outside: getting wet, snow on them.
- Tiles: every 1 m tile is affected by weather, read at the tile's centre: its wetness, lying snow, groundwater recharge and soil temperature.
- Fire and smell, which run over the tiles, their centres taken as a mesh: each tile's dryness, heat, wind and rain set how fire catches and spreads across it and how smell drifts over it.
- How each of these is drawn: a frost-bitten seedling, a wet patch of ground, snow on a roof, shown as that thing's own state.

At the point at the centre of the view, as one value for the whole screen:

- The light level: the darkness of night, the light of dawn and dusk.
- The weather drawn over the view: rain, falling snow, cloud shade, fog, wind on the drawn weather.
- The HUD: the day, the time, the day dial and the season ([The clock face](#the-clock-face)).

The second list is presentation only: nothing in the simulation reads the centre of the view, and a plant there reads exactly what the screen shows because it asks the same function at the same place.

## One clock rate

At 1x, one real second is one game minute: game time runs 60 times faster than real time (`kClockRate` 60). It is the same on every planet, so a colonist gets the same work done per real minute everywhere and a long day simply takes longer to play:

| Solar day | Real time per day at 1x | At 3x | At 10x |
|---|---|---|---|
| 10 h | 10 min | 3 min 20 s | 1 min |
| 24 h (Earth-like) | 24 min | 8 min | 2 min 24 s |
| 48 h | 48 min | 16 min | 4 min 48 s |
| 100 h | 1 h 40 min | 33 min | 10 min |

The rate is the one clock tuning number. Speeds stay pause, 1x, 3x and 10x.

Prior art: the genre's 1x day on an Earth-like day is 7 to 24 real minutes (Factorio 7, Timberborn 7.7, ONI 10, Stardew about 14 for the waking day, RimWorld 16.7, Going Medieval about 21, Prison Architect about 24). Factorio: Space Age is the one shipped game with several planets' day lengths; it keeps one tick rate and work speed and lets each planet's day run as long as it is (7 to 20 real minutes), which is the model here.

## What runs on game time

Everything a colonist does, needs, feels and grows runs on honest game time, authored in units that read right on the clock:

- Actions take believable time. Sleep is about 8 hours, a meal 20 to 30 minutes, a drink a few minutes, a wash 15 to 20, a recipe from tens of minutes to hours, picking a berry bush on the order of half an hour.
- Needs drain at rates that make a human's day: hungry two or three times a body day, thirsty more often, tired after about 16 waking hours.
- Thoughts, mood easing and memory are already in game hours and keep their values.
- Regrowth, crop development and other living timers run in game hours and days on the same clock.

Today action times are authored in compressed seconds (sleep lasts 8 game minutes, eating 2, a recipe 1 to 5), while needs are paced in hours. That goes: every action duration, work rate and regrowth time is re-authored in game time when this is built, and the need rates are checked against the targets above.

### Walking is the exception

Walking is the one thing that does not run on honest game time, as in every colony sim. At the clock rate a real walking pace would cross 80 m in a real second, so movement keeps its on-screen speed: 2 m a real second at 1x, which is 2 m a game minute. A 100 m walk takes about 50 real seconds and so about 50 game minutes on the clock.

The game hides the mismatch rather than fixing it: no walk is ever shown with a duration, and the task list shows what a colonist is doing, not when he'll arrive. RimWorld (about 15 to 20 times slower than a real walk on its clock) and Stardew run the same way, and players notice it only on large maps. Movement speed is authored as that on-screen speed, separate from the clock rate, so tuning one never changes the other.

## Colonists keep a 24-hour body

Colonists are human. Their needs, sleep and waking hours follow a body clock of about 24 hours whatever the planet does. Nothing in the needs or the AI reads the sun to decide when to sleep: on a 60-hour day colonists sleep through part of the daylight, and on a 12-hour day they work through a night.

The sun matters to them through the world, not through their bodies:

- Sleeping in light is worse sleep, and in time colonists resent it, so the player manages where and when they sleep (dark rooms, shutters, a shift through the night). Colonist sleep is WOR-750.
- Night is dark and colder, and working out in the dark is slower and riskier until there are lights. Light sources come with the Lighting epic.

That tension, a sun on its own schedule against people who need eight hours, is a gameplay element on purpose, and it scales with how far the planet's day is from 24 hours.

## What the player sees

### Sampled at the centre of the view

What covers the whole screen reads the exact point at the centre of the view, as listed in [Two places it is read](#two-places-it-is-read); things in the world show their own state. Panning to another settlement shows its time, light and weather, and panning across one eases between them with no step.

The light is one value for the whole screen, from that point. Even at the widest zoom a view covers far too little of the planet for the sun to differ across it.

### The clock face

The HUD shows the local solar day at the centre of the view:

- **Day N**: local midnights passed at that place since the first landing, Day 1 the landing day. A settlement east of the landing reaches Day 2 before one to its west, as dates do on Earth. "Sol" is not used; the top bar shows Day only.
- **The time**: real hours and minutes since local midnight, so a 40-hour day reads 00:00 to 39:59 and noon is at 20:00. An hour on the clock is an hour of sleep or work on every planet. Midnight, not dawn, is the zero: dawn moves through the year and doesn't happen at all in a polar summer, and a zero at midnight keeps noon at half the day.
- **A day dial** beside it, showing where the sun is: night, dawn, day, dusk. It reads the day at a glance on any planet, and on a long day it does what the hour number can't.
- **The season**, only on a planet that has them, as the [Season system](./season-system.md) names it.

On a tidally locked planet there is no local midnight: the day count and the time count body days of 24 hours from the landing, and the dial shows the fixed sun.

Durations shown to the player (a thought's time left, a craft's time left) are in game hours and minutes. Past two local days they show in local days. The thought log stamps an event as "Day N, HH:MM" in the local time where the colonist was when it happened.

## Automatic speed while everyone sleeps

When every colonist is asleep, the game runs at 10x until one of them wakes, something needs the player's attention (anything that raises an alert, a threat, a fire), or the player picks a speed. It then returns to the speed it ran at before. Eight hours of sleep is 48 real seconds at 10x instead of 8 minutes at 1x.

A setting turns it off; it is on by default. Pause always wins: a paused game stays paused.

## Starting time

The game starts at sunrise at the first landing site on the landing date. A later settlement takes the planet's time as it is: wherever it lands, its local time and season are whatever the sun says there. Where there is no sunrise on that date (a polar night or polar day, a tidally locked planet), it starts at 06:00 on the body clock's terms, which on a sunless or sunlit-all-day date is just a starting point.

## Tuning

| Parameter | Value | Where it applies |
|---|---|---|
| Clock rate (`kClockRate`) | 60 game seconds per real second at 1x | the game clock and everything on game time |
| Speeds | 0, 1x, 3x, 10x | the speed controls |
| Walking speed | 2 m per real second at 1x | movement only, independent of the clock rate |
| Auto-speed | 10x, on by default | while every colonist sleeps |
| Body day | about 24 hours | needs, sleep, the AI's daily rhythm |

Day length, daylight, year length and seasons are not tuning: they come from the planet.

## Effect on the code

For the build (WOR-749):

- The time system keeps one planet time and reads the solar day and the year from the planet model instead of a fixed 24 hours, 60 days and four 15-day seasons. Time of day, daylight and season become a query by position (sun values and weather computed there), not a global value. `daysPerSeason`, the hard-coded `Season` cycle and the unused `setBaseTimeScale` go.
- `simulationSeconds` becomes what it says, game seconds; today one simulation second is a game minute ([Main loop timing](../../technical/main-loop-timing.md#clocks-and-units)), which is the root of the compressed action times. Every value on the game clock (action `seconds=`, work rates, `regrowthTime`, need drains per game minute) is re-authored in honest game time in the same change, and movement's speed is converted from the clock so walking keeps its on-screen pace. One path: no compressed unit survives beside the new one.
- The top bar drops "Sol N", shows the local time, the dial and the season when there is one; the dev `time` verb's `set` and `skip` take local hours.
- [Main loop timing](../../technical/main-loop-timing.md)'s clocks and worked examples are updated with the change.

## Related

- [Season system](./season-system.md): the orbit, day length and season model this reads (WOR-50, WOR-746, WOR-138)
- [Farming](../game-systems/world/farming.md): crops tick once a local day and scale by the calendar ratio, 365 over the planet's year in game days, so they follow whatever year the planet has
- [Needs](../game-systems/colonists/needs.md): the need thresholds the drain targets above work with
- [Main loop timing](../../technical/main-loop-timing.md): which systems run on the game clock
- Specboard: epic WOR-744 (day/night and seasons in the game), WOR-748 (the default planet's day), WOR-749 (build), WOR-750 (colonist sleep)
