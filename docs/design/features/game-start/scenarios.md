# Scenarios

A scenario is the ship the crew was on. It sets how many people there are, what they know, what comes down with them, and how much control they have over where. That's the difficulty, and it's told as a circumstance: no scenario carries a rating.

## The four choices

| | Colony ship | Mining expedition | Private pleasurecraft | Custom |
|---|---|---|---|---|
| Who | settlers and the crew flying them | a working crew | a trillionaire, on their own ship | the player's choice |
| Line on the card | "Four hundred settlers asleep, and a hold packed for a new world." | "Good tools, a rough crew, and a course straight into the forbidden zone." | "One trillionaire, a fine wardrobe, and no idea how anything works." | "Your ship, your crew, your rules." |
| Launch site | a colony field at the edge of a city: a vast ship, crowds, families saying goodbye | an industrial plant, a mining ship on a scorched pad, ore conveyors | a spaceport in a bright high-tech city, a small white ship among towers and gardens | the site of whichever ship is chosen |
| In play | the gentlest start | the middle | the hardest | whatever it's set to |

The colony ship is selected when the screen opens.

## What a scenario sets

| | Colony ship | Mining expedition | Private pleasurecraft |
|---|---|---|---|
| Crew | 5 | 3 | 1 |
| Aboard and asleep | about 400 | about 20 | about 6 |
| [Skill points](./crew.md#skills) to spend | 30 | 15 | 3 |
| Locked minimums | Farming 6, Construction 5 | Mining 8 | none |
| [Backstories](./crew.md#backstory) offered | settlers, trades, ship's crew | miners, trades, ship's crew | the very rich: heirs, playboys and playgirls, one who flies their own ship |
| Comes down with them | food for several days, axes and hand tools, cloth, packets of seed, building materials | food for a day or two, mining tools and an axe | a little food, fine clothes, things of no obvious use |
| [Sight of the planet](./landing.md#how-much-the-player-sees) | Clear | Rough | Dark |

The goods are ordinary items lying where they fell. Nothing marks them as coming from the ship, and nothing says which of them can't be replaced.

A scenario is a data definition: these values, its ship, its launch site and card art, its opening [story moment](./story-moments.md), and its backstories. A mod adds one with a file, and it appears on the screen beside the others.

## Ship names

Each of the three ships has a list of names, in `assets/config/scenarios/ship-names.xml`, and every new game picks one at random. A mod adds names to the lists, or a list for its own ship.

- The name is picked when the scenario screen opens, one for each ship, and holds for that game. Going back and forward between screens doesn't change it.
- Custom uses the name of whichever ship is chosen.
- Everything that names the ship uses that name: the hull on the pad, the opening [story moment](./story-moments.md#the-opening), and anything the colony says about it later.
- Names suit the ship. Colony ships are hopeful and homely, mining ships are named by people who know the odds, and pleasurecraft are named by people with more money than they can spend.
- Text always writes "the" before the name, so a name has to read well after it.

## Easing options

Four switches change how hard the game is without leaving a story scenario. They're on the scenario screen, all start off, and any of them can be combined with any scenario. They're set once: they can't be changed after the colony lands.

| Option | What it does |
|---|---|
| **Pacifist** | No guns, and nothing attacks the colony |
| **Simplified farming** | Draw a field, pick a crop, and it grows |
| **Basic needs** | Colonists never sink into a bad mood |
| **Free crafting** | Crafting, building, and cooking use no materials |

### Pacifist

- No person or animal attacks a colonist or anything the colony built. Visitors still come, and wild animals still live around the colony, once the game has them: none live in the world for now.
- Guns don't exist in that game: not as items, recipes, salvage, or trade.
- Hunting for food stays, as colony work like any other.
- Fist fights leave the list of [low-mood behaviors](../../game-systems/colonists/mood.md). Colonists still argue and snipe.
- Weather, hunger, cold, and fire are not attacks, and are unchanged.

### Simplified farming

[Farming](../../game-systems/world/farming.md) with everything but the field removed.

- Fields are drawn with the same tools. The player picks any crop that suits the climate, with no need to investigate the plant first.
- Sowing uses no seed. Seed isn't gathered, stored, or found.
- A crop ripens in a set number of days. Growth pauses while it's too cold or dry, and frost doesn't kill it.
- Better soil gives a bigger harvest. Soil doesn't wear out.
- There are no weeds, watering, fertilizer, crop disease, rotation, or schedule. A field is harvested when ripe and sown again with the same crop until the player picks another.

### Basic needs

- Every need still exists, and colonists still eat, drink, sleep, and wash to meet them.
- Mood never falls below 55, the bottom of the [Content band](../../game-systems/colonists/mood.md#mood-bands). That's the highest any personality can push the point where low-mood episodes begin, so nobody ever has one, refuses work, or refuses food.
- Thoughts still come and go, and a good day still lifts mood above the floor.
- Going hungry or thirsty still does its physical harm.

### Free crafting

- Recipes, buildings, and meals need no materials. Work starts as soon as somebody is free.
- Time, skill, and the right station are still needed, and so is a tool where the work takes one.
- Materials still exist, and can still be cut, hauled, and stored.

## Custom

Custom opens everything a scenario sets, starting from the values of the scenario that was selected before it:

- which of the three ships it is, which decides the launch site and the scenes
- crew size, 1 to 8
- skill points, up to no limit, and any locked minimums
- backstories: every one there is
- what comes down with them, by amount of food, tools, materials, and seed
- how much of the planet they see
- the four easing options

## The screen

Layout is in [Scenario select](../../ui/screens/scenario-select.md). What it has to do:

- The launch site fills the whole screen behind the controls. Selecting a scenario changes it: the light shifts, the site cross-fades, and that scenario's ship is on the pad. The sites are in the [scenes' own art](./story-scenes.md#rules-for-every-scene), and alive, with distant people walking, steam venting, and small craft crossing the sky.
- Each choice has its own small illustration beside it.
- The facts shown are ones a passenger list would have: how many crew, and what's in the hold.
- An easing option is a named switch. What it does shows on hover.
- **Depart** starts the [departure](./story-scenes.md#departure) from the picture on screen.

---

## Addendum: decisions

A record of how the design was settled, not part of it. Kevin, 2026-12-23.

- "I'd like to hide "difficulty" behind a thematic starting condition. colony ship: mutliple colonists and resources, mining exploration: medium, private pleasurecraft: hard, one survivor, low skill, not much useful. [...] and the fourth is totally custom."
- The four easing options are his: "pacifist" (no guns, no hostile attacks), "simplified farming" (no seeds, no schedules, "just plant and grow more like rimworld"), "basic needs", and "free crafting".
- Basic needs is a mood floor only; every need stays. Removing the comfort needs was offered and turned down.
- Easing options are fixed at the start. Changing them during play was offered and turned down.
- Crew sizes 5, 3, and 1, with 1 to 8 in Custom.
- Ship names: "make sure these ship names are in a config file somewhere, generate a few for each scenario then randomly pick one."
