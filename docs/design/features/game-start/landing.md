# Landing

One console comes back on. It shows the planet, a marker, and a button that says **Land here**.

The landing screen is where the player picks a place to come down, and the crash site is what they find there.

## Just land

When the screen opens, the player can land at once:

- The planet is the default one, which ships with the game and loads while the player is making the crew. Nothing is generated.
- A good landing site is already picked, with its marker on the globe and the globe turned to face it.
- Land here is lit and is the only prominent button.

Moving the marker is optional, and so is everything else on the screen. There's no countdown. The room shakes and the planet grows, but it waits.

## How much the player sees

How much works on that console depends on the ship, and on whether anyone aboard can fly.

| Level | The globe | What it says about a place |
|---|---|---|
| **Dark** | an unlit ball: cloud and coastlines, no colour | nothing |
| **Rough** | the planet in daylight, in its natural colours | the name of the biome |
| **Clear** | also the map views: terrain, biomes, temperature, rain | also its temperature range, rainfall, and fresh water |
| **Full** | everything | also how hard the place is, its hazards, a field report, and the Recommended badge |

| Ship | Nobody can fly | A captain or pilot in the crew |
|---|---|---|
| Colony ship | Clear | Full |
| Mining expedition | Rough | Clear |
| Private pleasurecraft | Dark | Rough |

What's missing is shown as broken: dead panels, static, a map button that sparks and does nothing. The player should see that a better ship or a pilot would have told them more. The Settings switch "Show suggested landing sites" marks good places on the globe at Full only.

## Where they come down

A pick is a rough area. The game chooses the exact spot, beside fresh water where the area has it, and never shows the adjustment ([Landing sites](../../../technical/landing-sites.md)).

How far it adjusts depends on what the player was told:

- At **Clear** and **Full** the player has the facts, and lands in the area they picked, harsh or not.
- At **Dark** and **Rough** they don't, so the game takes the nearest good starting place to the pick: fresh water, food, wood, and a livable temperature. A blind player is never stranded on an ice sheet.

The time of year can be set at Clear and Full, with the [orbital position slider](../season-system.md) beside the globe. Otherwise it's left at its default.

Water can't be picked at any level that shows it. At Dark, a pick on water goes to the nearest good place like any other.

## A different planet

**Change planet** is a quiet button beside the globe. It opens [World generation](../../ui/screens/world-generation.md), where the player sets up and generates a planet of their own. That takes a while, and the button says so before anything starts. When it's done the player is back at the console over the new planet, with a new default site picked. Cancelling goes back to the planet they had.

It's offered at every level. At Dark and Rough, the generation screen hides what the console would hide: the player gets the settings and the progress, and sees the result as the console shows it.

## The crash site

The game fades in, paused, with the camera on the wreck and a [story moment](./story-moments.md) open over it.

- **The wreck** is the ship the player chose, broken, at the end of a scar through the trees. It's a landmark. It can't be flown or lived in.
- **The trail** runs from the wreck back the way it came: hull pieces, burst crates, and torn ground, thinning out with distance.
- **Fires.** Trees along the trail are burning, with smoke over them. These fires burn out by themselves during the first day. They don't spread, and they never reach the crew or their goods.
- **The crew** are scattered around the wreck, within sight of each other, picking themselves up. Everyone the player made is alive and unhurt.
- **Goods.** What the scenario gives lies loose along the trail, more of it near the wreck. They're ordinary items, for colonists to haul like any others. Some scenarios have very little.
- **The others** aboard aren't here. There are no bodies and no pods to find.

Debris and goods land only on dry ground, whatever the trail crosses.

### What's already explored

The crew saw some ground from the window on the way in, so the explored area at the start is a teardrop: round and wide about the wreck, narrowing back along the trail to a point at its far end. It takes in all the debris, all the goods, all the crew, and the fresh water they came down beside. Every crew member knows what's inside it, as if they had looked it over ([Memory](../../game-systems/colonists/memory.md#starting-knowledge)). Beyond it is unexplored.

The round end reaches 150 m from the wreck, and the tail about 400 m.

---

## Addendum: decisions

A record of how the design was settled, not part of it. Kevin, 2026-12-23, unless noted.

- "depending on the backstory we can limit the info here. the pleasure ship scenario might have very little control of where they land. a ship with a skilled captain might have more control. [...] (we'll still need to make sure its livable)"
- The level comes from the scenario, and a captain or pilot raises it by one.
- The lowest level is a dark planet the player can still turn and pick on. No planet at all, and a choice of three glimpses, were offered and turned down.
- Default planet and default site first, customizing optional: quoted in the [overview](./README.md#addendum-decisions).
- The crash site, the debris line, the burning trees, and the teardrop are his: "the initial explored area is the teardrop shape covering the debris field leading up to the crashed ship (they saw a little terrain from the ship window while crashing)."
- 2026-11-20: a pick is a rough area, "the ship is crashing, you don't have control."
