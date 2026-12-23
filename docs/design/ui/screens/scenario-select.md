# Scenario select

The first screen of a new game. The player picks the ship their crew was on, and any easing options. What the scenarios and options do is in [Scenarios](../../features/game-start/scenarios.md); this page is the screen.

## Purpose & flow

Comes after [Main Menu](./main-menu.md) ("New Game"). Depart plays the [departure](../../features/game-start/story-scenes.md#departure), which ends on [Party selection](./party-selection.md).

One scenario is always selected. The colony ship is selected when the screen opens.

## Layout & regions

The selected scenario's launch site fills the window, edge to edge, with its ship on the pad right of centre. The controls sit on the left over a scrim that fades out before the ship, so the ship is never covered.

```
[header]
[scenario list]            [launch site, full window behind everything]
[easing options]
[Back]                                                        [Depart]
```

**Header**: the title.

**Scenario list**: four rows, one under another, 480px wide. Each has its illustration on the left, then its name, its line, and its facts.

**Easing options**: four switches in two columns under the list.

**Footer**: Back at the left, Depart at the right.

## Components used

See [components.md](../design-system/components.md).

- `Button`: Back (secondary, icon `chevronLeft`), Depart (primary, stencil, icon `rocket`)
- A switch for each easing option
- The scenario rows are selectable panels, specific to this screen

## Scenario rows

- **Illustration**, 96 by 72px, in the same art as the launch site: the ship, small, in its own light.
- **Name**: Chakra Petch, uppercase, `--fs-md`.
- **Line**: Barlow, `--fs-sm`, `--text-dim`, one or two lines.
- **Facts**: mono, `--fs-2xs`: crew, then hold ("5 crew · full hold", "3 crew · tools and an axe", "1 survivor · luggage").

No row shows a difficulty rating, a tag, or a recommendation.

**Default**: `--bg-panel`, hairline border. **Hover**: `--bg-panel-raised`, `--line-strong` border. **Selected**: raised, amber border, amber glow, its illustration at full brightness; the others are dimmed.

## Easing options

Pacifist, Simplified farming, Basic needs, Free crafting. A switch and a name each. Hovering one shows what it does in a sentence. All are off when the screen opens. They keep their state while the player moves between scenarios.

## Custom

Selecting Custom opens a panel to the right of the list with everything a scenario sets ([Custom](../../features/game-start/scenarios.md#custom)). The launch site stays visible past it, and changes with the ship picked there.

## Interactions & transitions

- Selecting a row: the launch site cross-fades to that scenario's over about half a second, and its ambient sound with it.
- Depart: the controls slide off to the left and the departure starts from the picture on screen, with no cut.
- Back: Main Menu.
- Arrow keys move through the list, Enter departs, Esc goes back.

## Copy

- Title: `Choose your ship`
- Rows:

| Name | Line |
|---|---|
| Colony ship | "Four hundred settlers asleep, and a hold packed for a new world." |
| Mining expedition | "Good tools, a rough crew, and a course straight into the forbidden zone." |
| Private pleasurecraft | "One trillionaire, a fine wardrobe, and no idea how anything works." |
| Custom | "Your ship, your crew, your rules." |

- Hovers:

| Option | Hover |
|---|---|
| Pacifist | "No guns, and nothing attacks the colony." |
| Simplified farming | "Pick a crop and it grows. No seeds, weeds, or schedules." |
| Basic needs | "Colonists never sink into a bad mood." |
| Free crafting | "Crafting, building, and cooking use no materials." |

- Footer: `Back`, `Depart`
