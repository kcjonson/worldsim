# Landing site

The last screen of a new game, and the only one with a planet on it. The player lands where the marker already is, moves it first, or makes a planet of their own to land on. All of it happens on this one screen.

## Purpose & flow

Comes after [Party selection](./party-selection.md), through the [awakening](../../features/game-start/story-scenes.md#awakening), and leads to [In-game](./in-game.md) through the [crash](../../features/game-start/story-scenes.md#crash).

It opens on the default planet, already loaded, with a good landing site selected and Confirm Landing Site lit. A player who wants nothing else presses it. Generating is there for players who want it, in the same place as always, and takes a while.

How much the globe and the right-hand panels tell depends on the scenario and the crew ([How much the player sees](../../features/game-start/landing.md#how-much-the-player-sees)). This page describes the Full level, then [what the others leave out](#less-to-go-on).

## Layout & regions

A dim starfield behind three columns, with a header above and a footer below. The layout is the same in every state.

- **Header**: kicker and title left; "ESC: Back to crew" right.
- **Parameters** (left, 360px): a `Panel`, kicker "Survey Config." The planet's settings.
- **Stage** (centre, takes the rest): the globe.
- **Right column** (360px): the World Survey panel, with the Landing Zone panel under it once a site is picked.
- **Footer**: Back left, status text centre, Regenerate (ghost, icon `refresh`) and Confirm Landing Site (primary, icon `rocket`) right.

The prototype drew this as two screens, one for [making the planet](../mocks/world-generation.png) and one for [picking the site](../mocks/landing-site.png). Its panels are still the reference for look.

## States

| State | When | Stage | Buttons |
|---|---|---|---|
| Ready | on opening, and after a planet is generated | the globe, its marker, the map modes | Regenerate, Confirm Landing Site |
| Generating | after Regenerate | a progress strip: stage name left, percent right | Cancel, at the foot of Parameters |

Cancelling, or a generation that fails, goes back to the planet the player had, with the site they had picked. A failure also says so on the stage. There is never a moment without a planet to land on, apart from the generation itself.

The default planet's site is known beforehand, so it's selected from the first frame. On a planet just generated the good sites have to be found first: the footer reads "Surveying landing sites...", nothing is selected, and Confirm Landing Site is disabled until one is. The globe can be turned and clicked meanwhile. Then the best site is selected, unless the player has already picked one. A planet with no good sites says so in the footer and selects nothing.

## Parameters

One scrolling column, disabled while a planet generates. It opens showing the default planet's own settings, and changing one does nothing to the globe until Regenerate.

- **Preset**: a two-column grid of buttons, the active one selected. A preset sets every slider.
- **Planet properties**: sliders for water, tectonic plates, radius, rotation, axial tilt, planet age, and atmosphere. Under rotation and tilt, a line says what they come to once the star's tides have acted on the planet.
- **Seed**: a text field and a Random button. A blank seed picks a new one each time.
- **Advanced**, folded: the planet's resolution, the star's temperature, and the orbit's size and eccentricity.

What each does is in [Parameters](../../features/world-generation/planet-parameters.md).

## Stage

The globe turns slowly on its own until the player first touches it.

- **Marker**: a pulsing crosshair (`--accent`) on the picked site.
- **Hint** at the top: "Click the surface to set your descent vector."
- **Map modes** at the foot: a `SegmentedControl` with Terrain, Biomes, Temp, and Rain.
- **Orbital position slider** beside the globe ([Season system](../../features/season-system.md)).
- **Suggested site markers**: only when the Settings switch "Show suggested landing sites" is on (off by default). Up to ten good starting spots, each a small static outline in `--data` with a `--data-bright` centre dot: a diamond for a river site, a circle for a lake site. No pulse; the crosshair is the selection, drawn on top. Markers on the far side of the globe are hidden. There is no list of them anywhere else.

A click names a rough area to land in, not a coordinate. The game lands the crew beside that area's river or lake when it has one, and the marker stays where the player clicked. Nothing on screen shows the adjustment. See [Landing sites](../../../technical/landing-sites.md).

**No-landing ground**: the ground within 50 km of each pole is marked on the globe before the player clicks, because landing there is refused. On the smallest planet it reaches 4.5 degrees from the pole; on an Earth-size one, under half a degree. (Not built.)

## World Survey

The planet as a whole: land and water, mean temperature, how much of it has rivers, a habitability row, the climate distribution as labelled `Meter` bars, and badges for water and habitability.

## Landing Zone

The picked place. Its biome, stats, and difficulty describe where the crew will really land; the coordinates are the player's pick.

- **Coordinates**, mono, `--data-bright`.
- **Biome name**, display face.
- **Recommended** badge (ok), when the landing has fresh water beside it, food and wood, and a livable temperature through the year.
- **Temp range** and **Rainfall** as `Stat`s, then fresh water and provisions.
- **Difficulty**, a row of five.
- **Field report**, a short paragraph, and **Hazards** as warn `Badge`s.

A site too close to a pole says "Too close to the pole to land," and Confirm Landing Site is disabled.

## Less to go on

The screen is laid out the same at every level. What the ship can't tell the player is missing from its place: a line reads "No data," and a map mode that doesn't work is disabled. Parameters, Regenerate, and Confirm Landing Site always work.

| Level | Stage | World Survey | Landing Zone |
|---|---|---|---|
| Dark | an unlit globe; no map modes, no slider, no suggested sites | no data | coordinates |
| Rough | the lit globe; no map modes, no slider, no suggested sites | no data | also the biome's name |
| Clear | map modes and the slider; no suggested sites | everything | also temperature range, rainfall, and fresh water |
| Full | everything | everything | everything |

## Confirmation dialog

Confirm Landing Site opens a 440px dialog, "Commit to Descent," with the coordinates and biome, that there is no turning back, and Cancel and Begin Descent. Where the biome isn't known the dialog leaves it out. Cancel, Escape, or a click outside closes it.

## Interactions & transitions

- A click on land moves the marker. A click on water keeps the selection and shows "Select a land tile to start the colony." At Dark, a click on water is taken like any other.
- A click on a suggested site marker selects that site.
- Dragging turns the globe and picks nothing; only a press released where it went down picks. The wheel zooms.
- Regenerate makes a planet from the settings as they stand.
- Back and Escape go to Party selection. The planet and the site are kept for when the player returns.
- Begin Descent plays the crash, then the game begins.

## Copy

- Kicker: `// Final Approach`
- Title: `Select Landing Site`
- Footer, ready: "World ready - suitable for colonization," or "World ready - no recommended landing sites"; at Dark and Rough, "World ready"
- Footer, generating: "Generating world..."
- Dialog title: `Commit to Descent`, kicker `Confirm`
- Dialog body: "Your colony will begin at **{coords}** - {biome}. Once you commit, there is no turning back."
