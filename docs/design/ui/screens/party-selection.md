# Party selection

The crew editor. The player makes the people who will land. What can be changed, and the rules for skills and saved crews, are in [Crew](../../features/game-start/crew.md); this page is the screen.

## Purpose & flow

Comes after [Scenario select](./scenario-select.md), through the [departure](../../features/game-start/story-scenes.md#departure). Continue the voyage plays the [awakening](../../features/game-start/story-scenes.md#awakening), which ends on [Landing site](./landing-site.md).

The screen opens with a finished crew, the first person selected, so Continue the voyage can be pressed at once.

## Layout & regions

The ship's cryo bay fills the window: dim, cool light, stars moving past a window at the back. The controls sit over it.

```
[title]                                                  [saved crews]

[roster]        [the selected person,          [editor: tabs + controls]
                 standing, full height]

[Back]             [turn]  [reroll]              [Continue the voyage]
```

**Roster** (left, 240px): a card for each person: face, name, backstory title. A card for a locked minimum's holder carries a small lock and the skill's icon.

**Person** (centre): the figure, about two thirds of the window's height, lit from their open pod. Drag to turn them. Below: turn left and right, reroll, undo.

**Editor** (right, 440px): a raised `Panel` with tabs. It keeps the size its largest tab needs and scrolls past that, so switching tabs never resizes it.

**Footer**: Back at the left, Continue the voyage at the right.

## Components used

See [components.md](../design-system/components.md).

- `Avatar`: the roster faces, drawn from the same figure
- `Badge`: traits
- `Button`: Back (secondary, icon `chevronLeft`), Continue the voyage (primary, stencil, iconRight `arrowRight`), reroll (icon `dice`)
- `Meter`: skill bars, value = level / 20
- `Panel`, `Tabs`, `Slider`, `Icon`

## Editor tabs

| Tab | Holds |
|---|---|
| Looks | Body, head, face, hair, skin. A row of starting heads and hair styles as pictures, with sliders under each for going further |
| Clothes | The figure's worn slots, each opening the garments that fit there as pictures, with a colour row |
| Story | Name, age, and the backstory list with its few sentences, and likes and dislikes |
| Traits | The traits held, and the list to swap from. A trait that can't go with one already held is dimmed, and its hover says which |
| Skills | Points left for the crew, then a bar for each skill with minus and plus. The part from backstory is one tone, points spent another, and a locked minimum has a lock at its mark. Attributes are listed below, read-only |

Each tab's name has a lock beside it. A locked tab keeps its values when the person is rerolled.

## States & variants

- **One person** (the pleasurecraft): no roster. The person stands left of centre, and the bay around them has five dark pods.
- **Eight people**: the roster scrolls.
- **More people than the scenario takes** (after going back, or loading a saved crew): the roster splits into Aboard and Staying behind, and people are dragged between them. Continue the voyage waits until the number is right, and its hover says how many have to stay behind.

## Saved crews

A Dialog with two lists, people and crews, each as faces and names. Save this person, Save this crew, Bring aboard, Delete.

## Interactions & transitions

- Selecting a card: that person's pod lights, the last one's dims, and the new person steps out as the other steps back.
- Every change shows on the figure as it's made.
- Continue the voyage: the controls fade, the figure goes back to their pod, and the awakening starts from the same bay.
- Back: Scenario select. Nothing is lost.

## Copy

- Title: `Who's aboard`
- Points: `Skill points: 12`
- Footer: `Back`, `Continue the voyage`
