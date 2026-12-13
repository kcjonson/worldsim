# Season System

**Status:** Draft (stub)
**Created:** 2026-06-21

## Overview

An orbital position slider on world generation and landing sets where in its orbit the globe shows the planet. The slider is a fraction of the year, linear in time, with 0 at perihelion (the orbit's closest approach to the star). It is a planet-scale view of world data only, and it sets no date and changes nothing but the view's orbital position, the one driver of seasons: from that position and the planet's orbit, tilt and spin follow the sun's angle at each place, then per-tile sunlight and temperature, then the seasonal snow the globe shows. Moving the slider must not trigger a planet regeneration.

The orbit, the sun and the seasons are worked out in [Planet orbit and rotation](../../technical/planet-orbit-and-rotation.md): the full eccentric orbit, any axial tilt from 0 to 180 degrees, the planet's spin after the star's tides have braked it, the true sun, and seasons read from each place's own sunlight (where it is between its yearly peak and low, and no seasonal swing where it barely changes). Seasons have no names. This spec reads that model; it doesn't repeat it.

The slider is not used during play. On landing, the position it was left at becomes the origin of the game's orbit, planet time 0 (moved to the landing site's nearest sunrise on a planet that turns fast against its year; the move is silent, as the landing pick is, and the slider stays where the player put it), and the starting season at every place is derived from it ([Game clock: starting time](./game-clock.md#starting-time)). From then on, time of year comes from the game clock and snow on the ground is per-tile ground state built up and melted by the weather ([Game clock](./game-clock.md), [Weather: what it leaves behind](../game-systems/world/weather.md#what-it-leaves-behind)).

## The hard constraint: dynamic, not baked

Worldgen owns the year-round baseline: glaciers (real thickness and flow) and the permanent-snow snowfield. Those are frozen into the planet at generation time. See `docs/technical/cryosphere-ice-and-glaciers.md`.

The season system owns the thin, see-through layer on top for the slider: how much seasonal snow the planet carries at the chosen orbital position. This is derived state. It reads the orbital position, the per-tile climate, and the worldgen baseline, and produces a coverage value. Moving the slider recomputes this layer; it does not touch the planet. A full regen for a season change is the failure case this spec exists to prevent.

## Player experience

- An orbital position slider on the world generation and landing screens, beside the globe.
- Dragging it moves the planet along its orbit; the globe updates to show the seasonal snow and, where surfaced, temperature at that position.
- The change is cheap and immediate. No loading, no regen.

## What already exists

The climate model carries a seasonal temperature cycle per tile: `T(month) = T_mean_annual + A*cos(2*pi*month/12)`, where `A` is the seasonal half-amplitude (`temperatureRange`). The cryosphere's positive-degree-day model integrates over this cycle to decide where perennial ice can exist. WOR-1003 ([Worldgen seasonal climate](../../technical/worldgen-seasonal-climate.md)) replaces the cosine with samples of the sunlight model in [Planet orbit and rotation](../../technical/planet-orbit-and-rotation.md) at orbital positions; the season system samples one orbital position of that cycle instead of integrating the whole year.

## Functional requirements

1. Orbital position to climate. The slider's position is the orbital position. The planet's orbit, tilt and spin give per-tile sunlight there (`sunAt` and `meanInsolation` in [Planet orbit and rotation](../../technical/planet-orbit-and-rotation.md#8-the-c-surface)), and the seasonal climate turns it into temperature. Each place's season, on the globe and in the game, comes from the same spec's `seasonAt`.
2. Dynamic seasonal snow. From the temperature at that orbital position, compute a per-tile seasonal snow coverage that accumulates and melts. It is separate from, and layered over, the worldgen permanent snow and glaciers. It is the globe's view for the slider; the snow on the ground in play is the weather's ([Weather](../game-systems/world/weather.md#what-it-leaves-behind)).
3. Regen-free consumption. The globe renderer reads the seasonal layer for the slider's orbital position without a planet regen. Define the read path and the invalidation when the slider moves.
4. Render. Draw seasonal snow as the thin, see-through layer the cryosphere doc explicitly defers, distinct from the opaque permanent snow and ice.

## Layering (who owns what)

| Layer | Owner | When computed |
|---|---|---|
| Glaciers (thickness, flow) | worldgen | generation |
| Permanent snow baseline | worldgen | generation |
| Seasonal snow on the globe (slider's orbital position) | season system | view time |
| Sunlight by place and orbital position | [Planet orbit and rotation](../../technical/planet-orbit-and-rotation.md) | on demand, a pure function |
| Temperature by orbital position | season system, from the seasonal climate | view time |
| Snow on the ground in play | weather, per tile | each game day |

## Open questions

These are the decisions the stub does not make yet.

- Snow layer home: pure function of (orbital position, tile, baseline), or cached? Weigh memory against recompute cost at globe scale.
- Consumption: how is the globe's seasonal layer invalidated and recomputed on a slider move without stalling a frame?
- Reach: in v1, does season affect anything beyond snow and display (plant growth, water, colonist behavior), or is that out of scope?

## Dependencies

- Cryosphere / ice (landed) — provides the permanent-snow and glacier baseline this layers over.
- [Planet orbit and rotation](../../technical/planet-orbit-and-rotation.md): the orbit, the sun, sunlight and each place's season.

## Out of scope (v1)

- Gameplay effects of season beyond visual snow and display, unless a question above promotes one.
- Player visibility, and any change to worldgen.

## References

- `docs/technical/cryosphere-ice-and-glaciers.md` — the "Season system (future)" section and the PDD/temperature model.
- [Planet orbit and rotation](../../technical/planet-orbit-and-rotation.md): the orbit and sun model.
- Epic "Season System (season slider + dynamic seasonal snow)" on the Specboard Worldsim board.
