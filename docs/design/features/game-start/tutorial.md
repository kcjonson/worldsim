# Tutorial

The tutorial is a list of lessons. Each one is a small challenge that a new colony needs done anyway, shown one at a time, and gone for good once it's done. By the last one the player has a hut with their crew asleep in it, and has used every tool that built it.

It has no character. A lesson is a plain panel, and the story is told elsewhere.

## Lessons

A lesson has an id of its own, a place in the list, a challenge, and a test for when it's done.

- **One at a time.** The panel shows the first lesson in the list that isn't done.
- **Done is remembered for the player, not the colony.** A finished lesson is marked in the player's settings and never shown again, in any colony or scenario.
- **Lessons can be added.** When the game gains a feature, its lesson goes into the list with a new id. Someone who finished the tutorial long ago sees that one lesson the next time they play, and none of the old ones.
- **Settings has Reset tutorial**, which marks every lesson as not done.
- **Skip** marks the current lesson done. **Skip all** marks every lesson the game has now, so later additions still appear.
- **A lesson already met doesn't appear.** If the player has built a hut before the list gets there, the hut lessons are marked done.
- A lesson can wait for something to be true before it appears, as the last one waits for night. The panel stays closed until then.

Lessons run in every scenario and in Quick Start, since they belong to the player.

## The panel

- A title, one or two sentences, and the goal with its count ("Wood stored: 4 of 10").
- The thing to use is highlighted, whether it's a button, a menu, or a tree. Where a menu has to be opened first, the highlight starts at the menu and moves along.
- It never takes control away. Nothing is locked, the player can ignore it for as long as they like, and doing something else is fine.
- When the goal is met, the panel says so for a moment and the next lesson takes its place.
- It has its own place on the screen and covers no other panel ([In-game](../../ui/screens/in-game.md)).

This is the one place the game explains itself in sentences. Tools and panels carry no standing help text.

## The list

| # | Id | The challenge | What it teaches | Done when |
|---|---|---|---|---|
| 1 | `inspect-colonist` | Find one of your crew and look at who they are | moving the view, selecting, needs, skills, traits | a colonist's details have been opened |
| 2 | `take-control` | Take control of someone and walk past the edge of what you know | direct control, what a colonist can see, unexplored ground, and that colonists remember only what they've seen | new ground has been explored under direct control, and control released |
| 3 | `on-their-own` | Leave everyone alone and watch | that colonists look after themselves, and what the player is for | a colonist has eaten, drunk, or gathered food without being told |
| 4 | `crafting-area` | Set up a Crafting Area | the build menus, placing things | one is placed |
| 5 | `craft-axe` | Order an axe | orders at a station, and that colonists fetch what a recipe needs themselves | an axe is ordered |
| 6 | `game-speed` | Speed things up while they work | the faster speeds, pausing | the game has been sped up and paused |
| 7 | `chop-tree` | Mark one tree to be cut down | orders on a single thing, and equipment: whoever takes the axe owns it, and carries it from then on | a marked tree is felled |
| 8 | `chop-area` | Mark a whole stand of trees | the order tools, drawing over an area | five trees are marked at once |
| 9 | `storage-box` | Make a Storage Box and set it down | crafted furniture comes in a crate, and the player places it | one is set up |
| 10 | `store-wood` | Keep 10 Wood in it | minimums and maximums: below the minimum, colonists go and get more | the box holds its minimum of Wood |
| 11 | `store-food` | Keep some food there too | that colonists carry a little food for themselves, and a stocked box feeds everyone; how they find food and water by memory; marking plants to harvest | the box holds some food |
| 12 | `foundation` | Draw a floor for a hut | the drawing tools, materials, how building goes from blueprint to built | a foundation of at least 4 m by 4 m is built |
| 13 | `walls-and-door` | Close it in | walls, doors, rooms | the foundation has a closed room with a door |
| 14 | `sleeping-spots` | Give everyone somewhere to sleep | furnishing a room | the room has a sleeping spot for each colonist |
| 15 | `work-priorities` | Decide who does what | the work table: priorities, and forbidding a job | a priority has been changed |
| 16 | `first-night` | Get everyone to bed indoors | that a colony runs itself when it has what it needs | every colonist has slept a night in the room |

`on-their-own` comes straight after the player has walked somebody about by hand, before they conclude that's how the game is played. It says what the player's job is:

> **They can look after themselves**
>
> Your people find their own food and water, keep some for later, and sleep when they're tired. You're here to help them succeed: give them a roof, good tools, and plenty in store.

No lesson after it asks the player to feed anyone or send them to bed. The challenges are all things that make looking after themselves easier.

`game-speed` comes where the first long wait does. A game day is 24 minutes at normal speed, and the early game is paced for a player who uses the faster ones ([Game clock](../game-clock.md)).

`first-night` ends with a [story moment](./story-moments.md) at dawn, and the panel closes for the last time.

> **Morning**
>
> Everybody slept, and nothing ate anybody. There's wood in the box, a roof that mostly keeps the weather out, and a whole planet that nobody has looked at yet.

### Differences between scenarios

The list is the same for every ship. Counts follow the crew: one sleeping spot for a lone survivor, five for a colony ship. An axe that came down with the crew doesn't finish `craft-axe`, since a second person who fells trees needs a second axe. With Free crafting on, lessons about materials say that none are needed.

## Learning my surroundings

People who have just climbed out of a wreck are running on adrenaline. While a player is learning, their colonists carry an effect named **Learning my surroundings**, and their needs fall at a quarter of the usual speed.

- It starts with the first lesson, and each new lesson starts its time again.
- It lasts only so long. Each lesson names a length to suit what it asks: about 8 game hours for the short ones, and up to a day and a half for building the hut. When the time runs out, needs fall normally until the next lesson.
- Time never adds up. A new lesson restarts the clock, and finishing five quickly doesn't bank five.
- Each lesson gives it once per colony. Resetting the tutorial and running through it again in the same colony gives nothing.
- Skipping a lesson moves on to the next, which gives its own time as usual. Skip all ends the effect.
- It covers the needs that drain: hunger, thirst, energy, the toilet, hygiene, and recreation. It does nothing about cold or danger, and doesn't touch mood.
- It isn't hidden. Each colonist's details show it with the time left.

So staying in the tutorial earns nothing: a player who sits on one lesson is playing the ordinary game by the next day. Colonists can still go hungry, which is what makes `store-food` worth doing.

Lessons added later, for colonies long past their first days, can give no time at all.

## Definitions

Lessons are data, in list order: id, title, text, what to highlight, when it can appear, when it's done, and how long it renews the effect. The tests use the same conditions as [story moments](./story-moments.md). A mod can add lessons for what it adds.

---

## Addendum: decisions

A record of how the design was settled, not part of it. Kevin, 2026-12-23, unless noted.

- The lessons on inspecting, direct control, the axe, cutting, storage, the hut, and sleeping spots are his list. Game speed, food and water, work priorities, and the first night were offered for the open end of it, and he took all four.
- "each step in the tutorial is recorded as a unique prompt. the data structure lists them in order. we mark each as done then never show it again. in settings the player may reset the tutorial. this allows us to add new tutorial later as we add features to the game."
- "perhaps we have a temporary "learning my surroundings" effect that significantly dampens the effect. it should re-up the time each tutorial step. I don't want players staying in the tutorial forever for free bonuses, so it only lasts so long per step."
- "the tutorial should note that the colonists generally try and take care of themselves, they'll collect food and keep it. you're here to help them succeed"
- No character presents it. The ship's computer, and one of the crew, were offered and turned down.
- 2026-12-14: "when we do a tutorial (start a stub) we should instruct the player to speed the game clock."
