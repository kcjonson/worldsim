# Game start

Everything between New Game and the first morning in a colony: choosing a ship, making its crew, watching it go wrong, coming down, and learning to play. It's one story told in order, and the player makes choices inside it.

| Document | Covers |
|---|---|
| This page | The order of events, and the rules that hold the parts together |
| [Scenarios](./scenarios.md) | The three ships and Custom, what each one sets, the easing options |
| [Crew](./crew.md) | Making the people: looks, clothes, backstory, traits, skills, saved crews |
| [Story scenes](./story-scenes.md) | The departure, the awakening, and the crash: shots, narrator, lines, skipping |
| [Landing](./landing.md) | How much of the planet the player sees, picking a place, the crash site they start on |
| [Story moments](./story-moments.md) | The illustrated panel that opens play and returns for big events after it |
| [Tutorial](./tutorial.md) | The lessons, how they're recorded, and the help a new colony gets while learning |

The setting behind it all is [Backstory](../../backstory.md).

## The order of events

| # | Beat | The player | The story | Feels like |
|---|---|---|---|---|
| 1 | [Choose a ship](./scenarios.md) | picks a scenario and any easing options | a ship on its pad, somewhere bright | anticipation |
| 2 | [Departure](./story-scenes.md#departure) | watches | the same ship lifts off and leaves | wonder |
| 3 | [Make the crew](./crew.md) | makes the people | they're asleep in cryo, under way | affection |
| 4 | [Awakening](./story-scenes.md#awakening) | watches their own people | the ship goes dark, a few pods open, a planet fills the window | alarm |
| 5 | [Pick a landing](./landing.md) | lands where the marker is, or moves it | the planet, with a marker on it | a held breath |
| 6 | [Crash](./story-scenes.md#crash) | watches; the game loads | the ship breaks up on the way down | release |
| 7 | [Crash site](./landing.md#the-crash-site) | reads how they got here and what to do now, then has control | smoke, scattered goods, everyone alive | relief |
| 8 | [Tutorial](./tutorial.md) | meets one challenge at a time | the first days, up to the first night indoors | competence |

Scenario comes before crew because it says how many people there are and what they're good at. Crew comes before the awakening because the awakening is about them.

## How the parts work together

The setup screens, the scenes, and the tutorial are one thing seen by one player in one sitting. These rules keep them that way.

1. **Every screen is a place in the story.** The scenario screen is the launch site, the crew screen is the cryo bay, and the landing screen is the planet the ship is falling toward.
2. **A scene starts on the picture the player is already looking at.** Pressing Depart clears the controls off the launch site and the ship in it lifts off. The awakening opens in the cryo bay the crew screen was showing. There's no cut to a loading screen between any two beats.
3. **Every choice is seen again.** The ship picked is the ship that leaves, breaks up, and lies in the trees. The names on the pods are the names the player gave, and who they are decides what the awakening shows. A pilot in the crew takes the controls, and the player sees more of the planet for it.
4. **Difficulty is a circumstance.** No screen says easy or hard. The colony ship has five people and a full hold, the pleasurecraft has one trillionaire in evening wear, and the player can work out the rest.
5. **One voice tells it.** A narrator tells the scenes in short captions, and the story moments are written in the same voice. The only prose longer than a caption is the panel at the crash site, which ends on three goals: survive, learn what happened, escape. See [Story moments](./story-moments.md#words).
6. **Every default is good.** A scenario is already chosen, a crew is already made, and a landing is already picked. A player who changes nothing still gets a fair start.
7. **Nothing holds up a returning player.** Every scene can be skipped, and finished lessons never come back. New Game to the crash is five presses and two skips.
8. **The scenes set up the lessons.** The crew wakes knowing nothing about this world, and so does the player. The first lessons (look at a person, walk somewhere new) are what anyone would do after climbing out of a wreck.

## Moving back and forth

- Back works everywhere up to the descent: from the crew to the scenario, from the landing to the crew. Nothing chosen is lost by going back.
- The departure plays the first time the player goes forward from the scenario screen, and again only if they come back and change the ship. The awakening plays again when the crew has changed.
- Choosing a scenario with a different crew size keeps the people already made, as far as they fit. The rest wait in the roster until the crew is final ([Crew](./crew.md#size)).
- Beginning the descent is final.

## Other ways in

- **Quick Start** on the main menu skips beats 1 to 5: the default planet, its default landing, and a ready-made crew. It goes to the crash and the crash site.
- **Continue** and **Load Game** go straight to the colony.
- **Flying deeper**, one of the [endings](../../game-philosophy.md#endings), rejoins the story at the awakening with the crew that flew. They're the same people, on a different ship above a different planet.

## Related documents

- [Game philosophy](../../game-philosophy.md): the forbidden zone, the endings
- [Scenario select](../../ui/screens/scenario-select.md), [Party selection](../../ui/screens/party-selection.md), and [Landing site](../../ui/screens/landing-site.md): the screens
- [Landing sites](../../../technical/landing-sites.md): what makes a good place to start
- [Player visibility](../../../technical/player-visibility.md): explored ground

---

## Addendum: decisions

A record of how the design was settled, not part of it. Kevin, 2026-12-23, unless noted.

- The three concerns: "1) the create flow, UI wise. 2) the tutorial mode once landing 3) the theme, excitement and cinematic experience. I want to make sure I'm telling a progressive story here."
- The order of beats is his.
- Planet generation is optional: "we load the default planet, and the player can pick a landing site. they can optionally choose to customize it, and yes, it takes a while. thats why we have the pregen. we want to make sure the player understands that they can just land since a default site is picked."
- How much the player sees when landing comes from the scenario plus the crew.
- This folder replaces `game-start-experience.md` (2025-11-18), which had five scenarios with difficulty ratings, a read-only crew, and a required planet generation step.
