# Landing

The landing screen is where the player picks a place to come down, and the crash site is what they find there. Picking a place and making a planet are the same screen: settings on the left, the globe in the middle, what's known about the planet and the place on the right ([Landing site](../../ui/screens/landing-site.md)).

## Just land

When the screen opens, the player can land at once:

- The planet is the default one, which ships with the game and loads while the player is making the crew. Nothing is generated.
- A good landing site is already picked, with its marker on the globe and the globe turned to face it.
- Confirm Landing Site is lit, and is the most prominent button on the screen.

Moving the marker is optional, and so is everything else on the screen. There's no countdown.

## How much the player sees

How much the screen can tell the player depends on the ship, and on whether anyone aboard can fly.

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

The survey of the whole planet, on the right, is there at Clear and Full. The screen keeps the same layout at every level, and what's missing reads "No data" in its place, so the player can see there was more to know. The Settings switch "Show suggested landing sites" marks good places on the globe at Full only.

## Where they come down

A pick is a rough area. The game chooses the exact spot, beside fresh water where the area has it, and never shows the adjustment ([Landing sites](../../../technical/landing-sites.md)).

How far it adjusts depends on what the player was told:

- At **Clear** and **Full** the player has the facts, and lands in the area they picked, harsh or not.
- At **Dark** and **Rough** they don't, so the game takes the nearest good starting place to the pick: fresh water, food, wood, and a livable temperature. A blind player is never stranded on an ice sheet.

The time of year can be set at Clear and Full, with the [orbital position slider](../season-system.md) beside the globe. Otherwise it's left at its default.

Water can't be picked at any level that shows it. At Dark, a pick on water goes to the nearest good place like any other.

## A different planet

The planet's settings are on the left of the same screen, showing the default planet's own. A player who wants a different one changes them and presses Regenerate, and the globe is replaced where it stands. It takes a while, which is why nobody has to. When it's done a good site is picked on the new planet. Cancelling goes back to the planet they had.

This works at every level of sight. At Dark and Rough the settings still work, and the new planet is shown as that level shows any planet.

## The crash site

The game fades in, paused, with the camera on the wreck and a [story moment](./story-moments.md) open over it.

- **The wreck** is the ship the player chose, broken, at the end of a scar through the trees. It's a landmark. It can't be flown or lived in.
- **The trail** runs from the wreck back the way it came: hull pieces, burst crates, and torn ground, thinning out with distance.
- **Fires.** Trees out along the trail are burning, with smoke over them. They're [real fires](../../game-systems/world/fire.md), and they can spread like any other. Where they're placed keeps the start safe ([below](#where-the-fires-are)).
- **The crew** are scattered around the wreck, within sight of each other, picking themselves up. Everyone the player made is alive and unhurt.
- **Goods.** What the scenario gives lies loose around the wreck and along the near part of the trail, short of the fires. They're ordinary items, for colonists to haul like any others. Some scenarios have very little.
- **The others** aboard aren't here. There are no bodies and no pods to find.

Debris and goods land only on dry ground, whatever the trail crosses.

### Where the fires are

The ground around a crash site is populated by its own rules, so that a fire nobody fights still can't reach the crew, their goods, or the wreck. The fires themselves get no special treatment.

- Burning trees stand only toward the far end of the trail and off to its sides, in view of the wreck by their smoke.
- Between them and the crew is a gap wider than fire can cross in any weather: torn-up ground, open ground, and water, with nothing on it that carries a fire. Distance alone isn't enough, since fire can travel any distance through unbroken forest.
- The gap goes all the way round the crew and goods, so fire can't come at them from behind.
- Trees for the first axe and food for the first days stand inside the gap's ring, near the wreck, and none of them are alight.
- How wide the gap is comes from the fire data, not from a number of its own.

Past the gap the fires do what fires do. A forest downwind may burn.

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
- "the screen does not change much from how it is today. world gen is not a unique screen." A separate world generation screen, reached from a button on this one, was drafted and turned down.
- The crash site, the debris line, the burning trees, and the teardrop are his: "the initial explored area is the teardrop shape covering the debris field leading up to the crashed ship (they saw a little terrain from the ship window while crashing)."
- The fires: "these are real fires, and they can spread. perhaps we have special rules for populating the area around the crash site so that the trees on fire are far enough away that the spread mechanics (when we get to them) wont cause a problem."
- 2026-11-20: a pick is a rough area, "the ship is crashing, you don't have control."
