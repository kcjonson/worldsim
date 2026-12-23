# Landing site

![Landing site selection](../mocks/landing-site.png)

The ship's last working console, and the final step before the crash. A good site is already picked on the default planet, so the player can land at once. They can also click anywhere on the planet's solid surface to move the marker, read what the console can still tell them about that spot, and commit. The copy makes it unambiguous that this choice is permanent.

## Purpose & flow

Comes after [Party selection](./party-selection.md), through the [awakening](../../features/game-start/story-scenes.md#awakening), and leads to [In-game](./in-game.md) through the [crash](../../features/game-start/story-scenes.md#crash). The header kicker reads `// Final Approach`. The planet is the default one, or the one the player made in [World generation](./world-generation.md), non-rotating and click-interactive.

How much of this screen works depends on the scenario and the crew. The page describes the Full level; at Dark, Rough, and Clear the parts named in [How much the player sees](../../features/game-start/landing.md#how-much-the-player-sees) are drawn dead: dark panels, static, and controls that spark and do nothing. The orbital position slider works at Clear and Full.

## Layout & regions

Full-bleed [Starfield](../../../ui-prototype/src/scene/Starfield.tsx) (seed 5, `dim`) behind a two-column CSS grid:

```
grid-template-columns: 1fr 360px
grid-template-rows: auto 1fr auto
grid-template-areas:
  "head  head"
  "stage info"
  "foot  foot"
padding: var(--space-6) var(--space-8)
gap: var(--space-4)
```

**Head** — kicker + h1 left, "Change planet" button (ghost, icon `globe`, opens World generation) right. Its hover says that generating a planet takes a while.

**Stage** (left, flexible) — the planet globe centered, with a crosshair hint at top and the viz switcher at bottom.

**Info panel** (right, 360px) — a `Panel` titled "Landing Zone," kicker "Site Analysis," accent `accent`. Shows coordinates, biome name, recommendation badge, stats, difficulty, field report, and hazards.

**Foot** — Back (to Party selection) and the footer note left, "Land here" button right, the one prominent control on the screen.

## Components used

See [components.md](../design-system/components.md).

- `Badge` — Recommended (ok, icon `check`); hazard badges (warn, icon `alert`).
- `Button` — "Change planet" (ghost, icon `globe`); Back (secondary, icon `chevronLeft`); "Land here" (primary, stencil, icon `rocket`); "Begin Descent" (primary, stencil, icon `rocket`) in the confirmation modal; Cancel (secondary) in the modal.
- `Divider` — labeled sections in the info panel ("Field Report," "Hazards").
- `Icon` — crosshair (14px) in the coordinate display and the crosshair hint label; skull icons for difficulty pips.
- `Panel` — landing zone info panel (accent `accent`); the confirmation modal panel (accent `accent`, glow, corners).
- `SegmentedControl` — four-option viz mode switcher (Biomes/leaf, Terrain/mountain, Temp/temp, Rain/rain; tone `data`, size `sm`), docked at the bottom of the stage.
- `Stat` — Temp Range, Rainfall (two stats in a flex row).

## Stage region

The [Planet](../../../ui-prototype/src/scene/Planet.tsx) component (460px, seed 2480) with `rotate={false}`, a `marker` prop, and an `onPick` handler.

**Crosshair hint** — fixed at top-center of the stage, dimmed mono text: a crosshair icon + "Click the surface to set your descent vector." This is always visible.

**Landing marker** — a translucent crosshair widget on the globe at the picked location: a pulsing outer ring (`--accent`), a small filled dot, and four tick lines (SVG paths). The marker starts at `{ x: 0.43, y: 0.47 }` (the default landing position, which maps to the temperate zone). The player's click anywhere inside the planet disk updates the marker and the coordinate readout.

The click names a rough area to land in, not a coordinate. The game lands the crew beside that area's river or lake when it has one, and at the Dark and Rough levels moves them to the nearest good starting place; the marker stays where the player clicked, and nothing on screen shows the adjustment. See [landing-sites.md](../../../technical/landing-sites.md).

**Suggested site markers**: shown only at the Full level, and only when the Settings switch "Show suggested landing sites" is on (off by default). Up to ten good starting spots, each a small static outline in `--data` with a `--data-bright` centre dot: a diamond for a river site, a circle for a lake site. No pulse; the pulsing crosshair is the selection, drawn on top. Markers on the far side of the globe are hidden. Clicking a marker selects that site exactly as a click on the globe there does. There is no list of them anywhere else.

**Viz switcher** — `SegmentedControl` docked at the bottom of the stage, centered. Switching modes updates the planet overlay (biome coloring, temperature gradient, precipitation gradient).

## Info panel

Scrollable internally. Content in order:

**Coordinates** — mono teal text (`--data-bright`), crosshair icon inline. Derived from the marker's `x, y` (0–1 within the disk box):
- Latitude = `(0.5 - y) × 180`; suffix N/S.
- Longitude = `(x - 0.5) × 360`; suffix E/W.
- Format: `14.7°N  79.2°W` (two spaces between lat and lon, one decimal place).

**Biome name** — Chakra Petch, `--fs-xl`, bold. Mock value: "Temperate Coastal Shelf."

**Recommendation badge** — `Badge` tone `ok`, icon `check`, label "Recommended." Shown when the landing has fresh water (a river or lake the crew land beside), food and wood, and a livable temperature through the year. The pane's biome, stats, and difficulty describe where the crew will really land; the coordinates are the player's pick.

**Stat row** — Temp Range and Rainfall as `Stat` components (sm). Mock: "9°C – 22°C" and "Moderate" (data tone).

**Difficulty row** — inset box with "DIFFICULTY" label and five skull icons. Skulls at or below the difficulty value are `--status-warn`; skulls above are `--text-faint`. Mock difficulty: 2.

**Field Report** — `Divider` labeled "Field Report," then a paragraph. Mock: "Flat alluvial ground beside a river mouth. Fresh water, soft soil, scattered hardwood analogues. A kind place to crash."

**Hazards** — `Divider` labeled "Hazards," then `Badge` components (warn, icon `alert`). Mock hazards: "Seasonal storms," "Tidal flats."

## Confirmation modal

Clicking "Land here" sets `confirming = true`, which mounts a full-screen scrim (backdrop-filter blur 2px, `--scrim` background, `--z-modal` z-index) with a centered Panel.

The panel (440px wide, `Panel` with title "Commit to Descent," kicker "Confirm," accent `accent`, glow, corners) contains:

- Body text: "Your colony will begin at **{coords}** — {biome}. Once you commit, there is no turning back." The coordinate text is amber-bright mono.
- Actions row (right-aligned): Cancel (secondary) and Begin Descent (primary, stencil, icon `rocket`).

Clicking the scrim outside the panel dismisses it (sets `confirming = false`). Cancel does the same. Begin Descent → `go("game")`.

The scrim fades in (opacity 0 → 1, `--dur`). The panel scales and rises into place (`scale(0.96) translateY(8px)` → `scale(1) translateY(0)`, `--dur`, `--ease-out`).

## States & variants

The screen itself has no phases (unlike WorldGen). The only state change is the marker position as the player clicks around. The confirmation modal is additive, not a phase.

On the default planet the site is known beforehand, so it is selected and Land here works from the first frame. On a planet the player has just generated, while the suggested sites are being found, the footer reads "Surveying landing sites...", no site is selected, and Land here is disabled until one is; the globe can be turned and clicked meanwhile. Then the best suggested site is selected unless the player has already picked one. A planet with no suggested sites says so in the footer and selects nothing.

## Interactions & transitions

- Click inside planet disk → update marker position and coordinate readout.
- Clicking a suggested site marker selects that site, as a click there would.
- Dragging the globe turns it and picks nothing; only a press released where it went down picks.
- `SegmentedControl` → update planet visualization mode.
- "Change planet" → `go("worldgen")`
- Back → `go("party")`
- "Land here" → show confirmation modal.
- Cancel / click scrim → hide confirmation modal.
- "Begin Descent" → the crash, then `go("game")`

## Copy

- Kicker: `// Final Approach`
- Title: `Select Landing Site`
- Stage hint: "Click the surface to set your descent vector"
- Footer note: "You can land anywhere on solid ground. Choose well — there is no second descent."
- "Land here" button
- Dialog title: `Commit to Descent`
- Dialog kicker: `Confirm`
- Dialog body: "Your colony will begin at **{coords}** — {biome}. Once you commit, there is no turning back."
- "Begin Descent" button
