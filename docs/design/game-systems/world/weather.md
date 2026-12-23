# Weather

Weather is what the sky and the air are doing at a place on a given day. The player feels it day to day: a warm spring, a heat wave, a late frost that kills the seedlings, a dry spell that stretches into its third week, a wet week that keeps everyone indoors. Weather is the reason one year differs from the last, so the same planet and the same colony play out differently each season.

Weather is a function of position and date. The climate normals say what a place is usually like; weather is the departure from them, so a desert still has hot days and a rainforest still has dry ones, but each stays recognizably itself.

## What sets it

- Climate normals at the position: mean temperature, seasonal range, and precipitation from worldgen's climate (`TemperatureMean`, `TemperatureRange`, and `Precipitation`), read from the planet at the position's latitude and longitude.
- The date: [Seasons](../../features/season-system.md) owns the calendar and the seasonal cycle, `T(month) = T_mean + A*cos(2*pi*month/12)`. Weather reads the date, and the season and the sun's position at the position's latitude and longitude, and keeps no calendar of its own.
- Variation: seeded noise in space and time, so spells of warm, cold, wet, and dry persist for days to weeks, and no two years match.
- The world seed. Weather is deterministic: the same seed, place, and date give the same weather on every load.

Weather is local, like the sun and the season ([Game clock](../../features/game-clock.md#the-sun-and-the-season-are-local)): every position has its own, worked out there. Two colonists on opposite sides of the planet have unrelated weather, and one in each hemisphere has opposite seasons. Each plant and crop stand reads the weather at its own position, and so does each point of the ground mesh, about a metre apart (fire and smell run over the same mesh), so a frost can take the seedlings in a hollow and spare those on the slope above.

### Read from the planet, not held by chunks

Weather is a function of position and time with no state of its own. Nothing about it is held per chunk: a chunk is 512 m, a unit of storage and streaming, while a planet climate cell is several kilometres across, so a chunk would only hold copies of its cell's values. Reading the planet at the position works the same anywhere, loaded or not, beside the others or where a colonist has walked many kilometres away, and needs nothing saved.

- The climate normals come from the resident planet data, the same planet chunk generation reads its terrain (elevation, biome, water) from, which stays resident because a colonist can walk anywhere and new ground is generated there. Weather reads it through a climate query at a latitude and longitude, so if chunk generation ever moves to a smaller copy of the planet, the three climate fields go in that copy with it.
- The normals are blended between the nearest planet cells, so nothing steps at a cell edge (the planet's cells are hexagons, with twelve pentagons).
- Within a cell, the ground at the position adjusts them: air cools with height above the cell's mean elevation, and a shore position reads the land's climate rather than the sea's.
- The noise is continuous in space and time, with fronts kilometres to hundreds of kilometres across and spells days to weeks long, so ground close together reads as one sky and a front crosses it rather than switching in place.
- Spells (heat waves, cold snaps, dry and wet runs) are runs in that noise, read off it over the days before; nothing counts them.
- The day's minimum, mean and maximum come from fixed sample times through each day, so a frost check gives the same answer on every load.
- A reader may cache the day's weather over a small area; that is a cache, never state.

### What it leaves behind

Some things weather causes build up over days and can't be worked out from a single moment: snow lying on the ground, wet soil, groundwater, the warmth a planting has gathered. They are not weather and are kept where they belong: snow depth, ground wetness and the rest of the ground's state at each point of the ground mesh, each point advanced from the weather there and kept in the saved layer of changes over the generated ground, as [Groundwater](./groundwater.md) keeps its own, stored only where a point differs from its generated value so dry, snowless ground costs nothing; a planting's thermal time on the planting. Each is advanced from the weather function. Ground that was unloaded catches up by stepping that function day by day over the time it missed; ground never generated has none and starts from the generated values.

## The year's clock

Weather runs on the planet's year. The year length is the planet's orbital period in game days, which the seasons model gives ([Seasons](../../features/season-system.md), [Planet parameters](../../features/world-generation/planet-parameters.md#derived-orbital-values)), and a year's real rainfall is spread over it. Spell lengths are on the same clock, scaled by the ratio farming's crops use ([Farming: the calendar ratio](./farming.md#the-calendar-ratio)): a heat wave, a dry spell, or a cold snap lasts the same share of the year it would on Earth, so a heat wave covers the same share of a crop's flowering as in reality.

## What it produces

- Air temperature through the day, with a daily swing around the day's mean. Consumers read the daily mean, maximum, and minimum: crop thermal time reads the mean, heat thresholds the maximum, and frost the minimum.
- Soil temperature at sowing depth, lagged behind the air and damped: it warms more slowly than the air in spring and holds warmth into autumn, faster under clear sky and on dry ground. Farming's sow triggers read it.
- Rain and snow: the amount per day in millimetres and the hours it falls, with snow when the air is below freezing.
- Frost events, a night falling below 0 C, including late and early ones outside the normal frost season.
- Heat waves and cold snaps, runs of days well above or below the normal for the date.
- Dry spells, runs of days without rain, and wet spells, runs with a lot of it.
- Cloud cover, which shades the ground: cloudy days warm the soil and dry the ground more slowly, and clear nights cool them faster.
- Wind, which dries the ground faster and carries smell, fire, and rain direction.

Temperatures are in degrees C.

## Expected and actual

The player can see the expected year for a place, the normals by month, beside what is happening now. Systems that plan, the farming scheduler most of all, show predictions drawn from the normals (the usual last frost, the usual rain) and act on the actual weather. A planting date picked from the normals can still meet a late frost.

## Consumers

- [Farming](./farming.md): crop phenology and stress, from thermal time, soil temperature, frost, heat, and dry spells.
- [Groundwater](./groundwater.md): rain recharges it; heat, wind, and dry spells draw it down.
- [Wetness](./wetness.md): rain wets colonists, items, and ground.
- Seasonal snow in [Seasons](../../features/season-system.md): snowfall and melt follow temperature and precipitation.
- Colonist temperature needs: clothing, shelter, and fires answer the day's air temperature.
- [Fire](./fire.md): dry spells, heat, and wind raise the chance and spread of fire, rain puts it out.
- [Smell](./smell.md): wind carries it.

## Requirements

- Weather is a continuous function of world position and time, computed from world data, the date, and the seed. It holds no state and nothing of it is kept per chunk.
- A position's latitude and longitude come from where it is on the planet, never from the landing site or chunk indices ([Game clock](../../features/game-clock.md)).
- What weather builds up over time (snow on the ground, ground wetness) is saved with the ground, and a planting's thermal time with the planting.
- Anything that reads weather asks for it at a point and a time, or over a polygon and a span of time.
- Where water is comes from the terrain polygons. Weather supplies the water that falls; [Groundwater](./groundwater.md) and the terrain polygons say where it sits.

## Related documents

- [Seasons](../../features/season-system.md): the calendar, the date, and the seasonal climate cycle weather reads.
- [Planet parameters](../../features/world-generation/planet-parameters.md): the orbital period that sets the year length.
- [Groundwater](./groundwater.md): the ground's water, recharged by rain.
- [Wetness](./wetness.md): rain and drying on colonists, items, and ground.
- [Farming](./farming.md): crops that live by the weather.
- [Soil](./soil.md): the ground crops grow in.
- [Terrain polygons architecture](../../../technical/organic-terrain/terrain-polygons-architecture.md): the polygons that hold the truth about water and ground.
