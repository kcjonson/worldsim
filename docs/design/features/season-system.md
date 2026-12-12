# Season System

**Status:** Draft (stub)
**Created:** 2026-06-21

## Overview

An orbital position slider on world generation and landing sets where in its orbit the globe shows the planet. It is a planet-scale view of world data only, and it sets no date and changes nothing but the view's orbital position, the one driver of seasons: from that position and the axial tilt follow the sun's angle on each hemisphere, then per-tile insolation and temperature, then the seasonal snow the globe shows. Moving the slider must not trigger a planet regeneration.

The slider is not used during play. On landing, the position it was left at becomes the origin of the game's orbit, and the starting season at every place is derived from it ([Game clock: starting time](./game-clock.md#starting-time)). From then on, time of year comes from the game clock and snow on the ground is per-tile ground state built up and melted by the weather ([Game clock](./game-clock.md), [Weather: what it leaves behind](../game-systems/world/weather.md#what-it-leaves-behind)).

## The hard constraint: dynamic, not baked

Worldgen owns the year-round baseline: glaciers (real thickness and flow) and the permanent-snow snowfield. Those are frozen into the planet at generation time. See `docs/technical/cryosphere-ice-and-glaciers.md`.

The season system owns the thin, see-through layer on top for the slider: how much seasonal snow the planet carries at the chosen orbital position. This is derived state. It reads the orbital position, the per-tile climate, and the worldgen baseline, and produces a coverage value. Moving the slider recomputes this layer; it does not touch the planet. A full regen for a season change is the failure case this spec exists to prevent.

## Player experience

- An orbital position slider on the world generation and landing screens, beside the globe.
- Dragging it moves the planet along its orbit; the globe updates to show the seasonal snow and, where surfaced, temperature at that position.
- The change is cheap and immediate. No loading, no regen.

## What already exists

The climate model already carries a seasonal temperature cycle per tile: `T(month) = T_mean_annual + A*cos(2*pi*month/12)`, where `A` is the seasonal half-amplitude (`temperatureRange`). The cryosphere's positive-degree-day model integrates over this cycle to decide where perennial ice can exist. The season system reuses this signal: instead of integrating the whole year, it samples one orbital position.

## Functional requirements

1. Orbital position to climate. The slider's position is the orbital position; it and the axial tilt give per-tile insolation and temperature. Reuse the existing seasonal cycle where possible.
2. Dynamic seasonal snow. From the temperature at that orbital position, compute a per-tile seasonal snow coverage that accumulates and melts. It is separate from, and layered over, the worldgen permanent snow and glaciers. It is the globe's view for the slider; the snow on the ground in play is the weather's ([Weather](../game-systems/world/weather.md#what-it-leaves-behind)).
3. Regen-free consumption. The globe renderer reads the seasonal layer for the slider's orbital position without a planet regen. Define the read path and the invalidation when the slider moves.
4. Render. Draw seasonal snow as the thin, see-through layer the cryosphere doc explicitly defers, distinct from the opaque permanent snow and ice.

## Layering (who owns what)

| Layer | Owner | When computed |
|---|---|---|
| Glaciers (thickness, flow) | worldgen | generation |
| Permanent snow baseline | worldgen | generation |
| Seasonal snow on the globe (slider's orbital position) | season system | view time |
| Insolation / temperature by orbital position | season system | view time |
| Snow on the ground in play | weather, per tile | each game day |

## Open questions

These are the decisions the stub does not make yet; they map to the epic's three "Spec:" tasks.

- Orbit fidelity: how much of axial tilt and orbital eccentricity do we simulate, and is the slider linear in time along the orbit or in solar declination?
- Snow layer home: pure function of (orbital position, tile, baseline), or cached? Weigh memory against recompute cost at globe scale.
- Consumption: how is the globe's seasonal layer invalidated and recomputed on a slider move without stalling a frame?
- Reach: in v1, does season affect anything beyond snow and display (plant growth, water, colonist behavior), or is that out of scope?

## Dependencies

- Cryosphere / ice (landed) — provides the permanent-snow and glacier baseline this layers over.

## Out of scope (v1)

- Gameplay effects of season beyond visual snow and display, unless a question above promotes one.
- Player visibility, and any change to worldgen.

## References

- `docs/technical/cryosphere-ice-and-glaciers.md` — the "Season system (future)" section and the PDD/temperature model.
- Epic "Season System (season slider + dynamic seasonal snow)" on the Specboard Worldsim board.
