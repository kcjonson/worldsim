# Colonist Mood

Mood is how a colonist feels, 0 to 100. Mood and happiness are the same thing; the name is mood.

Managing mood is the player's job as the colony's overseer. Colonists can feed and look after themselves; what they cannot do is keep each other content. A colony whose mood is neglected fails: people stop working, turn on each other and on the place, and in the end stop eating.

---

## Principles

- There is one list of low-mood behaviors, shared by every colonist. No colonist has a fixed one. Each tends toward some of them as their personality develops.
- A behavior fits the situation. Starting a fight is likely with people around and close to impossible alone; nobody crosses the map to pick one.
- There is no hard line at a mood value. Onset is a fuzzy, non-linear zone, so the player sees mood fall and has time to act.
- Doing nothing is one of the behaviors.
- Every behavior can end, by its duration or its own conditions, and gives its own relief.
- Nothing is out of bounds for tone. Petty and funny behaviors belong beside the dangerous ones.
- The player can always see why. Every point of mood traces to a named cause, and every behavior is announced and logged.
- The list, the weights, and the curves are data, and a mod can add a behavior whole.

---

## How the system works

### Where mood comes from

A colonist's mood has two parts, added together and clamped to 0-100.

- **Needs.** A base score of 100 less what each unmet need costs. The costs add; a met need gives no credit against an unmet one. Defined in [Needs](./needs.md).
- **Mood effects.** Signed amounts carried by the [thoughts](./thoughts.md) the colonist is holding, from things that happened to them or that they are living with.

A mood effect always belongs to a thought. It is either timed ("slept on the ground", -10 for a day; "vented to Idris", +8 for 12 hours) or lasts while its cause does ("something reeks", "crowded", "soaked"). A repeat of a held thought about the same subject does not pile up unless the type says it stacks; a stacking thought shows its count ("bottled up x3"). Every other system that affects how a colonist feels does so by giving a thought. What a thought is, what creates one, and which ones the player sees as bubbles are defined in [Thoughts](./thoughts.md).

"Ate a good meal" comes from the meal's quality, not from eating: it is given only for food of the Good tier or better ([Quality](../world/entity-capabilities.md#quality)). Eating to full is not a good meal, and neither is a handful of berries, which are Normal.

The sum of the two parts is the colonist's **target mood**. Mood itself moves toward the target at up to 5 points per game hour, so one bad event is felt as a slide the player can watch, never a jump.

**Mood cause** is the single largest negative contributor, a need or a thought. It is shown to the player and steers which behavior a colonist reaches for.

### Mood bands

Bands name a range for the player. They gate nothing; the curves below do the work.

| Band | Mood | Reads as |
|---|---|---|
| Content | 55 and up | nothing to manage |
| Low | 30 to 54 | below his roll line (45 before personality) episodes begin, mostly held in |
| Very low | 12 to 29 | regular episodes, refusing work |
| Collapsing | under 12 | dangerous behaviors, refusing food |

A colonist keeps the band he is in until his mood is 2 points past its edge, either way: Content becomes Low under 53, and Low becomes Content at 57. A mood that sits at an edge would otherwise cross it back and forth. His panel, his toasts, and his stance all read that one band, so for those two points the panel can name the band he is leaving beside a number that is just past it ("54% Content"). The roll for episodes goes by the number, not the band.

With the [Basic needs](../../features/game-start/scenarios.md#basic-needs) option on, mood never falls below 55.

### The episode cycle

1. **Roll.** Each game hour a colonist below his roll line (mood 45 before personality moves it) may roll, with a chance that rises steeply as mood falls. A colonist the player is directly controlling rolls too, and an episode that makes him act takes him from the player: direct control ends and he does the behavior.
2. **Pick.** Every behavior the situation allows takes part, weighted. One is picked. Often it is Hold it together and nothing visible happens.
3. **Act.** The behavior becomes what the colonist is doing, on the `low_mood` rung of the ladder. It outranks work, ordinary and urgent needs, and the player's orders: a colonist in an episode cannot be drafted, directed, or taken under direct control while it lasts, and an order or an attempt to take control is refused with a toast under his name, "Needs a moment before taking orders". A critical need interrupts it. A behavior that only gives a thought (Hold it together) is given and over at once: he goes on with what he was doing, and one the player is directly controlling stays his. It may take the thing it is for from another colonist who is only on his way to it, and that colonist does something else; nothing else in the game takes a thing someone is heading for ([Task claims](../../../technical/task-claims.md#bumping)).
4. **End.** The behavior stops when its duration is up or on the first of its own end conditions, whichever comes first.
5. **Relief.** If the behavior ran its course and gives relief, the colonist gets a positive thought.
6. **Develop.** The behavior's affinity rises for that colonist, and the behavior's own cooldown begins before the next roll.

### When a colonist rolls

`chance per hour = ((45 - mood) / 40)^2 x 30%`, never more than 30%

| Mood | Chance per game hour |
|---|---|
| 45 and up | 0 |
| 35 | ~2% |
| 20 | ~12% |
| 5 and under | 30% |

Personality slides the curve along the mood axis by moving its line, the 45 in the formula. Sanity moves it by up to 10 points either way, scaled with the attribute and none at the middle of its range: low Sanity raises the line, so the colonist cracks sooner, and high Sanity lowers it. The Volatile trait raises it 5 more. The total shift is held within 10 points either way. Two colonists at mood 30 do not crack on the same day.

### What they roll

Every behavior whose `requires` is met takes part, with:

`weight = base x ramp(mood) x situation multipliers x cause multiplier x affinity`

- **ramp(mood)** is 0 above the behavior's `rampStart`, 1 at or below its `rampFull`, linear between. A colonist at 18 can still just dawdle; the worse behaviors are merely available.
- **requires** is a hard gate. Unmet, the behavior is not in the roll.
- **situation multipliers** come from what is in sight or a short walk away right now.
- **cause multiplier** is x2 when the behavior matches the mood cause: hungry leans to bingeing, exhausted to oversleeping, a recent argument to a fight with that colonist.
- **affinity** is the developing personality.

Colonists act on what they know. Conditions read the colonist's and the colony's memory, never the world directly.

### Affinity

Each colonist holds an affinity per behavior, and a baseline it returns to. The baseline is 1.0 plus a shift from his attributes and traits, worked out from the ones he has, so it lasts as long as an attribute or trait does and changes when they change. An attribute's shift scales with the attribute: none at the middle of its range, up to +0.5 at the extreme. Low Civility raises the confrontational behaviors (Snipe, Argue, Fist fight), high Social Need raises Vent, and low Work Ethic raises Dawdle. A trait adds a flat +0.5 to the behaviors it names, for as long as the colonist has it. Attribute and trait shifts add, and a baseline never goes above 1.5.

When a behavior fires its affinity rises by 0.15, capped at 3.0. The others drift slowly back toward the colonist's baseline; the behavior most recently picked does not drift. Over a few bad weeks a colonist becomes the one who picks fights, or the one who hides in bed.

An affinity at 2.0 or above is a **tendency**, and is shown to the player by name ("Snipes", "Hoards", "Bottles things up").

A behavior that gives relief is one the colonist comes back to, so a player who keeps healthy outlets within reach (a friend nearby, somewhere to walk) shapes who the colonist turns into.

### Hold it together

A behavior like any other. It is available at every mood level with a base of 30, so it wins most early rolls and nothing visible happens.

- More likely: high Sanity x2, observed x1.5, a liked colonist nearby x1.5.
- Less likely: x0.8 for each consecutive hold.
- No relief. Adds a stacking "bottled up" thought, -2 each, that clears when the colonist next gets relief.

It has affinity too. A colonist who keeps holding gets better at it, and the stack means that when they do break they are lower on the curve with the worse behaviors in play.

### Refusing work and refusing food

These are states, not rolled behaviors, and behaviors happen on top of them.

- **Refuses work:** a rising chance per hour below mood 20. Work is not offered to the colonist. Needs are: they still eat, drink, sleep, and wander.
- **Refuses food:** a rising chance per hour below mood 8. Hunger is not acted on at any level. Left alone, the colonist starves.

Each clears only once mood has climbed 5 points past where the state began, so a colonist doesn't flicker in and out.

### Ending and relief

Every behavior has its own duration, the longest it runs, counted from when the act begins, and its own end conditions, events that stop it sooner; whichever comes first stops it. A critical need interrupts any behavior. Refusing food is the exception: hunger does not end it.

A behavior runs its course when its chain finishes, its duration is up, or one of its own end conditions comes, and then it gives its relief. An episode interrupted gives none: a critical need taking him, a route that fails, leaving the colony. An interrupted episode is over and never resumed, and it still raises the behavior's affinity. A behavior picked that cannot start within one game hour, because he is in the middle of an action that cannot be interrupted, is over, with no relief.

A behavior that comes in bursts gives its relief by the bursts delivered, however it ended: all of them, the whole relief; half of them, half; none, nothing. A colonist who has argued five of his ten when hunger takes him has half his relief. An interrupted episode that does not come in bursts still gives none. The time of a behavior in bursts counts from the first burst.

Every behavior has its own cooldown: once an episode ends, however it ends, the colonist has no other episode until that behavior's cooldown is up. Durations and cooldowns are set from how long the real act takes and how long before a person would do it again.

Relief is a timed positive thought. Its size comes from the behavior that gave it, not from the colonist's feeling about it:

| Relief | Mood | Lasts |
|---|---|---|
| none | 0 | |
| small | +3 | 6 h |
| medium | +8 | 12 h |
| large | +15 | 1 day |

### How it spreads

A behavior aimed at someone, or seen or heard by someone, gives them a thought: insulted, argued with, saw a fight, found their bed soiled, watched the stockpile thrown about. Those thoughts lower the witnesses' mood, and they make their own rolls. One colonist breaking in a crowded room is how three do.

A behavior in bursts gives each colonist on the receiving end one thought an episode, which grows with each burst he hears or sees, from a small sting at the first to its full size at the last; his Log shows it once, with how many ("Sniped at by Bob x4"). Each receiver's thought is sized by the bursts he received.

---

## Effect on gameplay

### What low mood costs

| Cost | From |
|---|---|
| Work slows, then stops | dawdle, oversleep, wander off, abandon craft, refuses work |
| Supplies drain | binge eat, eat the last of something, hoard, scatter stockpile |
| Relationships sour | snipe, argue, fist fight, the spite behaviors |
| Property is damaged | smash item, vandalize structure, arson |
| Sanitation fails | go anywhere, relieve self on a station, dirty hands in the food, soil a bed |
| People are hurt | fist fight, arson, walk into the unknown |
| People are lost | refuses food, leave the colony, walk into the unknown |

### How a colony fails

Failure is a spiral, not an event. A shortage or a bad stretch lowers several colonists at once. The first episodes cost work and supplies, which deepens the shortage. Social behaviors spread the damage to colonists who were coping. Colonists who refuse work leave more for the rest, who become overworked. A colony that reaches the point where most of its people refuse work cannot feed itself, and the ones who refuse food die.

The spiral is slow at the top and fast at the bottom. Between Content and Very low the player has days; under 12 they have hours.

### Leaving the colony

A colonist is a human with colony membership. A colonist who leaves loses that membership, so they are still a human but no longer part of the colony, and then they are gone. Leaving is a low-mood behavior whose chain ends in the `<leave_colony/>` step.

- From the moment they leave, the player cannot select them for orders or draft them, they are off the roster, and they are offered no work. Anything they had claimed is released. They add nothing to what the colony can see: ground they pass is not revealed and stays as it was.
- They are driven with the same simple behavior as a cow or a deer, not a colonist's.
- They head in one direction, picked at random, walking or running, until they are past the explored edge, outside the area the player can see and the game is simulating. They are not exploring: they cause no new ground to be made walkable and no new terrain to load.
- Once outside that area they are unloaded and no longer exist. A colonist who left does not come back.

### What the player does about it

The player never controls mood directly. They change the conditions that make it.

- **Meet needs well, not barely.** A need that sits just above its threshold still costs mood.
- **Remove the cause.** The mood cause names it: a smell, a crowded room, a bed on the ground, a colonist they can't stand.
- **Don't overwork people.** Rest and recreation are part of the schedule.
- **Build for it.** Separate rooms, a latrine with walls, bedrooms away from the workshop, enough beds.
- **Mind who is near whom.** Friends nearby turn a bad day into venting; enemies nearby turn it into a fight.
- **Keep good outlets in reach.** A colonist who vents or walks it off gets relief and grows a tendency toward that. One with only bad options grows a bad tendency.
- **Deny bad outlets.** Behaviors need something in reach. Food stored away from where people brood is binged less; a fire with nothing flammable near it is only a fire.
- **Read the warnings.** A Low band, a "bottled up" stack, and a named tendency each say what is coming and from whom.

### What it means for building a colony

Mood is why a colony needs more than food and shelter. It is the reason to build rooms, furniture, sanitation, and places to rest, and the reason the makeup of the group matters. A colony that is efficient and miserable is a colony that is about to fail.

---

## Where it shows in the UI

Screen layout is in [In-game](../../ui/screens/in-game.md). This is what mood puts on each surface.

### World view

A colonist in an episode is seen doing it: walking off, arguing face to face, sitting idle beside their work. A colonist in a refusal state, or with an episode under way, carries a small marker clear of their head, coloured by severity: above it, or beyond it the way it points when they lie. In a behavior that comes in bursts (Vent, Snipe, Argue, Spread gloom), the marker flashes as each burst begins, so the bursts read even when the other colonist stands still.

### Colonist roster

- The avatar is tinted by mood and the card shows the mood percentage.
- A state badge on the card for refuses work, refuses food, and an episode under way.
- A card pulses once when its colonist drops a band.

### Info panel

- **Header.** The mood meter with its band name ("34% Low"), and under it, on its own line, the mood cause ("Mood cause: Crowded"). During an episode or a refusal state, the current-task line shows it ("Arguing with Rin", "Refusing work").
- **Needs tab.** A mood block above the needs: the meter, then the top three contributors with their amounts.
- **Log tab.** Episodes and state changes are log entries, with the picked behavior and what set it off.

### Colonist details dialog

- **Header.** Mood in the stat grid, with the band.
- **Needs tab.** The full mood breakdown: the meter with target mood marked on it, then every contributor as a row with its name, signed amount, and time left. Needs and thoughts share the list, largest first. "Bottled up" shows its stack count. Refusal states are listed with how far mood must climb to clear them.
- **Bio tab.** Tendencies, by name, each with how often he picked it in the last 15 days beside it ("Hoards", with "4 times in the last 15 days").
- **Social tab.** Each relationship row shows the opinion score and the last few events that moved it ("Argued · 2 days ago").
- **Log tab.** As in the info panel, with the full history.

### Toasts and alerts

| Event | Severity |
|---|---|
| A colonist drops to Very low or Collapsing | warn |
| A behavior hits another colonist or colony property | warn |
| Refuses work | warn |
| Refuses food | crit |
| Dangerous behavior under way (fight, arson, vandalism) | crit |
| A colonist has left, or walked into the unknown | crit |

A toast names the colonist and the behavior, and selecting it selects the colonist and moves the camera to them. Hold it together and the quiet withdrawal behaviors raise no toast; they show on the colonist only.

An order, or an attempt to take direct control, given to a colonist in an episode is refused with a toast under his name: "Needs a moment before taking orders".

The top bar alert count includes every colonist in a refusal state.

### Colony overview

Average mood, the number of colonists in each band, and the most common mood cause across the colony, so a shared problem (food, crowding, a smell) reads as one problem and not twelve.

---

## Behaviors

"Ramp" is `rampStart / rampFull`; "any" is full at every mood. "Duration" is the longest the behavior runs, counted from when the act begins (the walk to its target is not included), or from the event the cell names; "Ends" are the events that stop it sooner. "Cooldown" is how long after the behavior ends before the colonist can have another episode. Leave the colony is the one behavior with neither, because it does not end. Times are game time.

### Withdrawal

| Behavior | Ramp | Base | Requires | More likely when | Duration | Ends | Cooldown | Relief |
|---|---|---|---|---|---|---|---|---|
| Hold it together | any | 30 | none | high Sanity x2, observed x1.5, liked colonist near x1.5; x0.8 per consecutive hold | at once | | 1 h | none, adds "bottled up" |
| Dawdle | 40 / 30 | 10 | has a work task | overworked x2, no recreation x2 | 6 h | mood back up to his roll line | 12 h | none |
| Wander off alone | 40 / 30 | 8 | no urgent need | crowded x2, recent argument x2, low Social Need x2 | 3 h | an urgent need | 12 h | small |
| Oversleep | 40 / 30 | 8 | a sleep spot: a bed within 50 m, else where he stands | low energy x2, night x1.5 | 4 h past rested | | 1 day | small |
| Walk into the unknown | 12 / 3 | 5 | unexplored ground in sight range | alone x2, low Social Need x2 | 1 day | a critical need, or lost | 3 days | none |
| Leave the colony | 12 / 3 | 2 | mood under 12 for 2+ days | no liked colonists x3, no bed x2 | never ends | | n/a | n/a |

### Social

Vent and Argue are one-sided: the colonist walks to the other colonist and vents or argues at them. The target gets the thought and its mood effect and keeps doing what they were doing.

Vent, Snipe, Argue, and Spread gloom come in short bursts: a quick remark, a minute of venting or arguing, a spell of moping, with a short pause between and time to follow the other colonist when he moves on. A behavior's bursts are a count, and it ends when he has delivered them all, or when its time runs out because he could not keep up.

Before every burst he picks who it goes to, from the awake colonists within the behavior's range of where each stands; a nearer one is more likely. Vent, Snipe, and Argue lean toward the colonist his latest burst went to, and the lean fades as that colonist gets farther away, so he keeps after one colonist who stays close and turns on someone else nearby once the first wanders off. Spread gloom leans toward whoever has had the fewest of his spells, and that fades with distance too, so he drifts round the colonists near him. On his way he looks again each game minute: one who has walked out of range, or whom he is not catching up with, he gives up on and picks again. With nobody awake in range a behavior is out of his roll, and with nobody in range before a later burst or on his way to it the episode is over, with the relief for what he delivered. Each colonist's thought is sized by the bursts he received; the relief is sized by all the bursts delivered. The panel names whoever he is on at the moment ("Venting to Tom, 4 of 6"); the toast names the colonist his first burst went to.

| Behavior | Ramp | Base | Requires | More likely when | Duration | Ends | Cooldown | Relief |
|---|---|---|---|---|---|---|---|---|
| Vent to someone | 40 / 30 | 6 | an awake colonist within 30 m | likes target x3, high Social Need x2 | 6 bursts of 1 min, within 10 min | every burst delivered, the 10 min are up, or nobody in range | 6 h | medium, by bursts delivered; a small drain on the listener |
| Snipe / insult | 40 / 30 | 6 | an awake colonist within 20 m | dislikes target x3, crowded x1.5, low Civility x2 | 10 quick remarks, within 10 min | every remark made, the 10 min are up, or nobody in range | 3 h | none |
| Argue | 25 / 15 | 8 | an awake colonist within 30 m | dislikes target x3, target also low x2 | 10 bursts of 1 min, within 15 min | every burst delivered, the 15 min are up, or nobody in range | 12 h | small, by bursts delivered |
| Spread gloom | 25 / 15 | 4 | an awake colonist within 30 m | low colony mood x2 | 6 spells of 5 min moping, within 1 h | every spell done, the hour is up, or nobody in range | 6 h | none |
| Fist fight | 25 / 15 | 4 | colonist within 3 m | argued with target recently x4, dislikes x3 | 2 min | one side hurt or flees, or a third breaks it up | 2 days | medium for the winner |

### Consumption

Hoard's stash is the colonist's own pack: he takes food from colony storage and keeps it on him, and it counts as his.

| Behavior | Ramp | Base | Requires | More likely when | Duration | Ends | Cooldown | Relief |
|---|---|---|---|---|---|---|---|---|
| Binge eat | 40 / 30 | 5 | food within 15 m | hunger is the cause x2, Gourmand x2 | 1 h | full, or food runs out | 12 h | small |
| Eat the last of something | 40 / 30 | 3 | a food type with 1 or 2 left | scarcity x2 | 15 min | eaten | 12 h | small; a thought for whoever wanted it |
| Hoard | 25 / 15 | 5 | storage within 15 m | scarcity x3 | 1 h | his pack is full | 1 day | small |

### Property

| Behavior | Ramp | Base | Requires | More likely when | Duration | Ends | Cooldown | Relief |
|---|---|---|---|---|---|---|---|---|
| Abandon craft | 25 / 15 | 7 | mid-craft at a station | long craft x2, repeated interruption x2 | 5 min | walks off | 8 h | none |
| Smash item | 25 / 15 | 5 | loose item or tool within 5 m | just failed a task x2 | 5 min | one object | 1 day | medium |
| Vandalize structure | 12 / 3 | 6 | wall or station within 5 m | built it themselves x0.5, confined indoors x2 | 30 min | one structure | 2 days | medium |
| Scatter stockpile | 12 / 3 | 5 | storage within 10 m | scarcity x0.5, hoard affinity x2 | 30 min | one stockpile | 2 days | medium |
| Arson | 12 / 3 | 2 | lit fire within 5 m | flammable structure near x2 | 15 min | fire is lit | 7 days | large, then guilt if anyone is hurt |

### Spite

| Behavior | Ramp | Base | Requires | More likely when | Duration | Ends | Cooldown | Relief |
|---|---|---|---|---|---|---|---|---|
| Skip hygiene / go anywhere | 40 / 30 | 4 | something to relieve | no latrine x2 | 5 min | done | 6 h | none |
| Relieve self on a station or doorway | 40 / 30 | 3 | station or door within 5 m | just had a craft interrupted x2, unobserved x2 | 5 min | done | 1 day | small |
| Hide someone's tool | 40 / 30 | 3 | another colonist's tool within 5 m | dislikes owner x3, unobserved x2 | 10 min | done | 1 day | small |
| Soil someone's bed | 25 / 15 | 4 | someone else's bed within 15 m, owner not present | dislikes owner x4, unobserved x2 | 15 min | done | 3 days | medium; strong hit to the owner on discovery |
| Dirty hands in the food | 25 / 15 | 4 | prepared food or food storage within 5 m, low hygiene | unobserved x2 | 5 min | done | 1 day | small |

What a colonist leaves on the ground (a bio pile at a station, in the open) stays where it is until it is hauled to a storage container the player has ticked Waste on, or cleared off a site, a field, or a doorway as any loose thing is.

### Behaviors that need other systems

These behaviors are part of the design and each needs a system besides mood. A behavior is played only with its system; none is announced in its place.

| Behavior | Needs |
|---|---|
| Fist fight | combat and injury |
| Smash item | item condition |
| Vandalize structure | structure condition |
| Dirty hands in the food | germs |
| Walk into the unknown | exploring |
| Leave the colony | the walk past the explored edge |
| Arson | fire |
| Hide someone's tool | ownership of tools |
| Soil someone's bed | ownership of beds |

---

## Conditions

Every `requires` and multiplier is built from these.

| Group | Conditions |
|---|---|
| Nearby | `near(kind, radius)` for colonist, food, storage, station, structure, bed, lit fire, loose item |
| Nearby | `count_near(colonist, radius)`, `in_room`, `room_occupants`, `unexplored_in_sight` |
| Observation | `observed`: another colonist has line of sight to this one |
| Ownership | `owner(target)`, `owner_present(target)` |
| Relationships | `opinion(target)`, with `likes` and `dislikes` as thresholds; `recent_event(target, kind, within)` |
| Self | `mood`, `mood_cause`, `need(kind)`, `attribute(kind)`, `trait(kind)`, `current_task(kind)`, `mid_craft`, `asleep`, `wears_gear`, `bound_for_sleep`: from the choice to sleep until he wakes |
| Self | `hours_worked(window)`, `in_a_row(behavior)`: how many episodes in a row picked that behavior, `affinity(behavior)`, `time_below(value, hours)`: mood has been under `value` for at least `hours` game hours, `any_need_urgent` |
| Queries | `count_of(query)`: how many candidates survive the query's exclusions; a fact of the drawn target, such as `built_by_self(target)` |
| Colony | `scarcity(resource)`: plenty, tight, short; `colony_mood` |
| Time | `hour`, `is_night`: `hour` is the time the top bar shows, hours since midnight on the planet's one clock (past 24 on a day longer than 24 hours), the same for every colonist, and `is_night` is true while the sun where he is is more than 6 degrees under the horizon or doesn't rise today ([Game clock](../../features/game-clock.md)) |
| Targets | `self`, the colonist; `target`, the thing a behavior acts on |

Every argument is typed: a kind or a need is a name from its declared list, a behavior or a query is named by its full id (`in_a_row(human/hold_it_together)`, `count_of(human/liked_colonist_near)`), and an argument that takes a target takes `self`, `target`, or a condition that names one, such as `owner(target)`. A condition can be Unknown, when nothing answers one of its terms or the colonist lacks what it reads: a `requires` that is Unknown fails, a weight whose condition is Unknown is not applied, and a `while` that is Unknown keeps its last state.

The vocabulary is declared in data (`assets/config/conditions`): the conditions and their types, the names each takes, and the kinds `near` looks for and what memory holds them under: a capability for things, or the asset definition of a mover, such as `Human`. A mover is near when the colonist saw it within the recent-sighting window of [memory](./memory.md) and its last-seen position is within the radius. A mod adds conditions and kinds with a file of its own there.

The sets of kinds, traits, needs, attributes, tasks, behaviors, mood causes, and queries are owned and closed, and no conditions file declares, extends, or opens them: kinds come from the `<Kind>` declarations, traits from the trait data in `assets/world/creatures/Human/traits.xml`, needs from the behaviors the creature includes, attributes from the sim, tasks from chain ids and the declared task groups, which list chain ids, behaviors from the loaded behaviors that hold a `<lowMood>`, by full id, mood causes from every loaded need and thought type, and queries from the loaded queries, by full id. A condition naming a need, attribute, trait, task, kind, behavior, mood cause, or query its owner lacks is a load error naming the file and the thought, feeling, or line that holds it, with the names that set takes; a mod adds one by adding it to its owner. The other sets belong to the conditions files, and any file may add names to them: resources and scarcity levels are closed, and events are open until their own definitions fill them. An open set takes any name, and one nothing answers reads Unknown and is logged once per condition. A kind declared with no capability or mover, like a condition nothing provides, reads Unknown and is logged. The folder's own files load first and then its subfolders' files in path order; a later file may add names, conditions, and kinds, and replace a kind's mapping, each replacement logged with both files. Redeclaring a condition with the same types is accepted, and with different ones is an error naming both files.

## Data

The thoughts, the roll curve and personality's shift of it, relief sizes, the mood rate, and the affinity rates are config. A low-mood behavior is a behavior under `assets/config/behaviors/` that holds a `<lowMood>` entry, with its query and chain beside it, and its duration and cooldown are in that entry:

```xml
<behavior id="soil_bed" label="Soiling the {target}">
  <lowMood rampStart="25" rampFull="15" base="4" cooldownHours="72" announce="soiling_a_bed" toast="warn" tendency="Soils beds" card="Soiling a bed">
    <target query="bed_to_soil"/>
    <weight when="dislikes(owner(target))" multiply="4"/>
    <weight when="not observed" multiply="2"/>
    <effect chain="soil_bed"/>
    <ends after="task"/>
    <ends hours="0.25"/>
    <relief amount="medium" thought="got_even"/>
  </lowMood>

  <query id="bed_to_soil" pick="weighted">
    <from kind="bed"/>
    <exclude fact="distance" above="15"/>
    <exclude fact="has_owner" below="1"/>
    <exclude fact="owned_by_self"/>
    <exclude fact="owner_present"/>
    <weigh fact="distance" by="-0.2"/>
    <weigh fact="owner_opinion" by="-5"/>
  </query>

  <chain id="soil_bed">
    <go to="target"/>
    <do action="urinate"/>
    <think thought="soiled_a_bed" to="self"/>
  </chain>
</behavior>
```

A behavior that acts on something names it with `<target>`, a query that picks the target from what the colonist knows; the behavior takes part in the roll once, with the weights evaluated against that target. A behavior with no target uses `<requires>`. A behavior that leaves out both `rampStart` and `rampFull` is full at every mood, the tables' "any". Its `label` may name its target with `{target}` ("Arguing with {target}", the example's "Soiling the {target}"). Every `<lowMood>` names an `announce` thought type, the thought the colonist is given when the behavior is picked, which is its entry in the Log with the mood cause beside it (the example's is `soiling_a_bed`); its `toast`, the toast its act raises by the table above; its `tendency`, the name the player reads once it is a tendency ("Soils beds"); and its `card`, the short text the colonist's roster card reads during it ("Soiling a bed"), naming no target, since the card is narrow and the info panel, the toast, and the Log read the whole label.

`cooldownHours` is the behavior's own cooldown, the game hours after it ends before the colonist can have another episode, and an `<ends hours>` duration is counted from when the act begins. Each `<ends>` row is one way the run stops, and the first to come stops it: `after="task"`, the chain's last step; `hours`, the duration; `when`, a condition asked of the colonist, such as `any_need_urgent` for "an urgent need". A `<relief>` names the thought type that gives the relief its words; the relief table gives its size and how long it lasts.

Conditions are data and need no scripting. A behavior's effect, what the colonist physically does, is a chain of steps, and its target a query, both data ([Queries and chains](../../../technical/queries-and-chains.md#low-mood-behaviors)), so a mod adds a behavior by adding a file. A critical need interrupts an episode, so a mod's `do` steps use interruptable actions, or short ones that finish before the next decision, since an action that cannot be interrupted blocks every switch. A behavior that leaves the colony ends its chain with `<leave_colony/>`, and one that only announces itself gives a thought and does nothing else.

## Signals from other systems

| System | What mood reads |
|---|---|
| Relationships | an opinion score per pair of colonists, moved by shared events |
| Workload | hours worked against hours rested over the last day or two |
| Scarcity | days of food and water left, as the colony knows it |
| [Crowding](../world/crowding.md) | people nearby against the range the colonist's Social Need sets |
| [Fire](../world/fire.md) | a lit fire in reach, what is flammable |
| [Germs](../world/germs.md) | contamination on food and beds, sickness |
| [Smell](../world/smell.md), [Noise](../world/noise.md), [Wetness](../world/wetness.md) | thoughts that lower or raise mood |
| Time | hour of day, darkness |
| [Crafting](../world/crafting.md) | a craft in progress, and its interruption |
| Sleep | sleep spots, bed ownership |

---

## Related documents

- [Needs System](./needs.md): the needs and what each costs in mood
- [Thoughts](./thoughts.md): what carries a mood effect, and the bubbles
- [Attributes](./attributes.md): Sanity, Civility, Social Need, Work Ethic, and traits
- [AI Behavior](./ai-behavior.md)
- [Memory System](./memory.md)
- [In-game UI](../../ui/screens/in-game.md)

---

## Addendum: decisions

A supplement, not part of the spec. Where it and the spec disagree, the spec is right.

Kevin, 2026-11-16:

1. Mood is critical to the core loop, the player's job as overseer or manager of the colony.
2. The colony fails if mood isn't managed properly.
3. Colonists with critically low mood refuse to work, and eventually refuse to eat, causing death.
4. Low-mood behaviors are not fixed per colonist as in RimWorld or Oxygen Not Included. There is a list of destructive behaviors and colonists tend toward them dynamically as their personality develops.
5. A behavior is weighted by the current situation. A fight, argument, or insult is far more likely with other colonists around and very unlikely with nobody around. "It's odd in RimWorld that someone will storm across the map just to start a fight."
6. Config driven and moddable, possibly with Lua if it can be done in a performant way.
7. Not guaranteed to happen right at a threshold: a fuzzy, non-linear zone.
8. Holding it together is a behavior in itself, "a 'do nothing' outlet".
9. There must be a mechanism to stop behaviors even when serious: a timeout, and catharsis, specific to the behavior and not generic.
10. Nothing is out of bounds. Add funny ones like "shit in someone's bed" or "put their dirty hands in the food".

Kevin, 2026-11-17: needs do not average into mood. "If you're freezing to death, it doesn't matter if you're full and don't need to poop, you're going to be in a bad mood." Each need takes its own cost off, and the costs add.

Kevin, 2026-11-17: needs are data, and different kinds of creature have different needs (a cow needs to be milked). The list of needs is not fixed in code.

Kevin, 2026-11-17: hygiene, recreation, and the other needs that cannot kill may still interrupt work in extreme cases, because left alone they lead to a low-mood behavior, and "some work tasks can go on for days". Tuning aim: "going to play a game happens before just having a fit and trashing the room because they've been working for too long."

Kevin, 2026-11-17: everything besides needs reaches mood as a thought, for now. There may later be lasting increases that are not thoughts: "wearing a nice shirt doesn't need to continually trigger 'I like this nice shirt'. Humans don't walk around constantly thinking about their shirt, but it passively increases their happiness." He calls this a status effect: "wearing a nice shirt" is a state the colonist is in, and it adds to mood for as long as it is true without anything being thought. The moment it begins can still be a thought of its own, small and once: "put on a nice shirt" the first time. Status effects would be a third part of mood beside needs and thoughts, and are not designed. The mood effects that thoughts hold while a condition lasts (soaked, crowded) are the nearest thing built, and the more correct form for those is the pair: a thought once when the state begins, and a status effect while it lasts. A timed effect is different and stays with its thought: "had a good meal" is a moment whose lift fades.

Kevin, 2026-11-17: leaving defined. "They essentially become a non colony npc: no control, do not contribute to the colony sight or task system, basically become the same level of ai as a cow or deer, then walk/run off in a random direction until they're off the gameplay/visibility area (not exploring or making new mesh), then completely unload and disappear." It depends on several systems that do not exist, so it is recorded here and built later.

Kevin, 2026-11-17: the player cannot step in during an episode. A colonist in one cannot be drafted or directed until it ends; a critical need still interrupts it, and each behavior's own end conditions bound it.

2026-11-17: the need, attribute, and task names close like the kind and trait names. A conditions file may no longer add to them or open them, so a misspelled name in a mod's condition fails the load instead of reading Unknown.


Kevin, 2026-11-17: a behavior's target is a query and its effect a chain, XML always with optional Lua and no logic in the XML, specified in [Queries and chains](../../../technical/queries-and-chains.md).

Kevin, 2026-11-20: a colonist in an episode bumps another colonist's claim on its target when a lower rung holds it (the `low_mood` rung is a bumping rung; [Task claims](../../../technical/task-claims.md#bumping)).

Kevin, 2026-12-11:

1. Affinity at creation is a lasting baseline, not a start that fades. "its supposed to be a starting shift that lasts, its a default baseline for that colonist. this baseline will exist as long as the attribute or trait does on the colonist. in the future we'll have behavior for adding/removing attributes/traits." Affinities drift back toward the colonist's baseline, not toward 1.0. An attribute's shift is up to +0.5 at the extreme of its range and none at the middle.
2. Every behavior has its own duration and cooldown. Asked how long after an episode before another: "depends on the episode type. they should all have a duration." On the values: "pick numbers based on how long that behavior would last in the real world. doing different things in real life obviously takes differnt amounts of time". Asked whether that means both a duration and a cooldown for each: "Yes, both". The durations and cooldowns in the behavior tables are set on that rule.
3. Sanity moves the roll's line by up to 10 points either way, Volatile adds 5, and the total is held within 10.
4. A colonist the player is directly controlling can have an episode: "Yes, it takes him from you". An order or an attempt to take control during an episode is refused with the toast "Needs a moment before taking orders".
5. A target another colonist is using: the 2026-11-20 rule stands, the episode bumps a lower rung's claim, with no interim. "Build bumping first".
6. Fist fight, Smash item, Vandalize structure, Dirty hands in the food, Walk into the unknown, and Leave the colony wait for the systems they need, and are not announced without them.
7. Vent and Argue are one-sided: the target gets the thought and keeps doing what they were doing. Hoard's stash is his own pack.
8. A cooldown blocks the colonist's next episode: after any behavior he cannot roll into another episode until that behavior's cooldown is up.
9. A duration's clock starts when the act starts; the walk to the target does not count.
10. A trait adds a flat +0.5 to the behaviors it names; attribute and trait shifts add, and a baseline never goes above 1.5.
11. Arson, Hide someone's tool, and Soil someone's bed are held back like the other six, waiting on fire, ownership of tools, and ownership of beds.
12. The durations and cooldowns in the behavior tables stand as written: "Keep them".
13. A colonist in an episode takes the thing his episode is for even when another colonist is on his way to it, and that colonist does something else; nobody else ever does this. Asked whether a starving colonist or a player's order should: "AI decisions should not "bump". not even starving. nor should player orders. its an extremely rare case.", and a mood episode is the one exception. When the thing was one the player ordered a colonist to: "yes, your order is cancelled, not delayed". Whether the colonist who lost it is told: "no, "bumped" is not a game concept to the player", so nothing shows it. This replaces the wider rule the 2026-11-20 line pointed to, under which other rungs (critical needs, the player's orders) would also take a target. As a later possibility, not a rule: "as a follow up, we might make player orders bump. but we don't have player orders in yet, so it would be sequenced after that".

2026-12-11, the orchestrator's readings, which Kevin may change:

1. The behavior most recently picked does not drift.
2. An interrupted episode still raises the behavior's affinity.
3. A behavior picked that cannot start within one game hour is over, with no relief.
4. Refusing work and refusing food stay as written.

2026-12-11, the orchestrator's note on the condition forms: the consecutive-pick term is `in_a_row(behavior)` and takes any behavior; a relief names its thought, `<relief amount thought>`; behaviors, mood causes, and queries are owned sets filled from the loaded definitions, so a misspelled name is a load error; a ramp of "any" leaves out both ramp attributes; ends are `<ends after>`, `<ends hours>`, and `<ends when>`; a behavior or query is named by its full id; a label may name its target with `{target}`.

Kevin, 2026-12-12, on the stage 3 design:

1. Relieving on a station or doorway, with no cleaning in the game: "ship it, cleaning can come later".
2. How fast a learned affinity returns to the colonist's baseline: "pick a number we can tune it later".
3. What a hoarder takes: "hoard food for now is fine. in the future we should have other types of hoarding. this could include stealing things of value. or maybe thats a different behavior but similar".

2026-12-12, the orchestrator's rulings, which Kevin may change:

1. Affinities drift back toward the baseline by 0.002 a game hour, so a tendency earned in a bad week or two clears over about three weeks of not doing it. It is tuning data.
2. Dawdle's "mood recovers" is mood back up to the colonist's roll line.
3. Spread gloom's "nearby" is within 5 m. Replaced by ruling 32.
4. A listener walking out of earshot ends a burst, not the episode: the burst counts, and he follows for the next (amended with Kevin's bursts answers, 2026-12-12).
5. Poses and other animations for the behaviors are work of their own; a colonist in an episode is told apart by his task line, the badge on his card, and the marker over his head.
6. A walk to the target that finds no way ends the episode with no relief.
7. The mood cause shows on its own line under the mood meter ("Mood cause: Hunger") rather than beside the band, so a long cause ("Had an accident in public") fits at every interface size. A layout choice Kevin may revisit.
8. An episode that only gives a thought (Hold it together) does not take a colonist from the player's direct control; one that makes him act does, as Kevin's 2026-12-11 answer says.
9. Wander off alone requires that no need of his is urgent, so its own end, an urgent need, is not already true when it starts. A need the player forbids him to meet (Recreation, in the work table) isn't one: it would stay urgent, and keep him from ever wandering off or cut the walk short.
10. Skip hygiene / go anywhere requires something to relieve (bladder or digestion under 80), so he does not leave a pile from nothing; and it is twice as likely when his bladder or digestion is his mood cause, the cause multiplier.
11. Oversleep's sleep spot is a bed he knows within 50 m, else where he stands: a bed farther off is farther than he walks in a mood.
12. Dawdle's "no recreation" is recreation under 30, the need's own seek level; Wander off alone's "recent argument" is an argument within the last 24 game hours.
13. A behavior's toast comes as he starts it, once, not as he sets off toward it, so one that never gets started tells the player nothing.
14. Vent, Snipe, and Argue: he walks up to stand beside the other colonist, following him if he walks on; if the other is gone, or asleep, by the time he gets there, the episode is over with nothing said, no toast, and no relief. If the other dies, is gone, or falls asleep partway, it is over: nothing more is said, and his relief is for the bursts he got out. If the other walks out of earshot during a burst, that burst counts, since he heard some of it, and he follows for the next (amended with Kevin's bursts answers, 2026-12-12).
15. Out of earshot, for Vent and Argue, is farther than 5 m from him, the distance he picks someone within.
16. A sleeping colonist is nobody to vent to, snipe at, or argue with, as he picks and as he arrives, and does not see someone mope. Spread gloom needs two colonists within 5 m who are awake, so he never mopes at sleepers alone; its witnesses are whoever sees him as each spell of moping starts, by sight, however many. Amended by rulings 32 and 37: Spread gloom needs one awake colonist within its range, and the witnesses stay as they are.
17. What the others feel, each small and short beside an ordinary need's thought ("Slept on the ground" is -10 for a day): the listener's "Got an earful from Bob", -2 for 6 h; "Sniped at by Bob", -4 for 12 h; "Argued at by Bob", -4 for 12 h, -6 for 12 h for one of Civility 6 or less; and each colonist who sees Bob start moping, "Sat near a raincloud", -2 for 6 h. These are tuning numbers.
18. The roster card shows a short text for an episode ("Venting", "Sniping", "Arguing", "Moping", "Dawdling", "Wandering off", "Sleeping in", "Going wherever"), since a target's name may not fit it; the info panel, the toast, and the Log show the whole label ("Arguing with Rosalind").
19. Vent, Snipe, and Argue choose among the colonists near him by how near they are, how he feels about them (which applies once relationships exist), and how much of his mood they are behind: the nearest to hand, and someone he blames. The design names only "a colonist within 5 m"; how much each counts is the orchestrator's. Amended by rulings 32, 34, and 39: he chooses within the behavior's range, and how he feels about them is his opinion of them.
20. Binge eat and Eat the last of something require room to eat (hunger under 80), so his eating does not end as it begins. He takes what fills him and no more: Binge eat from food he knows within 15 m (a bush, a pile, or a storage container), Eat the last of something from a storage container within 30 m, and he eats it where he took it, to full, what he took before any food of his own. A colonist at 40 hunger takes two berries. What fills him is weighed again as he takes it, so hunger lost on the walk takes no more than he can eat. The hunger line is confirmed by Kevin's answer on the food and storage behaviors, 2026-12-12.
21. "A food type with 1 or 2 left" is a food of which the colony's storage containers hold one or two in all. He takes what fills him of those, so one who is hungry for one berry leaves the other.
22. Hoard and Scatter stockpile require room in his pack. Hoard fills his pack from every food in the storage container, the best first, and stops when his pack is full or the storage container has no food left; at the shipped berry's 0.15 kg, an empty pack holds over two hundred. His relief comes only if he took something. The food is his own from then on: he eats from it, and nothing carries it back to storage. Scatter stockpile takes a packful of one kind of goods from a storage container, walks 2 to 6 m, and drops it in a loose pile, which colonists then haul back to storage like any loose goods. A storage container's minimum holds back neither: an episode is no haul. Hoard's full pack from every food in one storage container is confirmed by Kevin's answer on the food and storage behaviors, 2026-12-12.
23. An episode takes stored food or goods even when another colonist was on his way to them: a hungry colonist goes for other food he knows, or goes without, and never comes back for what was taken. Goods delivered to a build site or a crafting station are never taken: only loose piles and storage containers.
24. The thought and the label for Eat the last of something name the food, "Eating the last Berry", "Ate the last Berry", in its own name.
25. Relieve self on a station or doorway ships its station half; a doorway joins once doors are something a colonist can pick out.
26. Eat the last of something's relief includes "a thought for whoever wanted it": each colonist on his way to that food for a meal when the episode took it is told who did, once the episode is over and if he ate any of it (cut short or not), "Bob ate the last of it", -2 for 6 h ("I was literally walking to it."). Its hunger weight was the builder's addition and is gone: the design gives it none.
27. Relieve self on a station requires something to relieve (bladder or digestion under 80), as Skip hygiene does, and lasts 5 minutes.
28. Binge eat, Eat the last of something, Hoard, Relieve self on a station, and Scatter stockpile raise a warning toast, since each costs the colony food, stores, or a clean station; this is a reading of [Toasts and alerts](#toasts-and-alerts), which names the behaviors that toast without naming these.
29. Scatter stockpile stings each colonist who sees the goods flung, "Watched Bob trash the stores", -4 for 12 h, given at the drop, so a scatter cut short before it stings nobody; its goods go down where he stands. The design names no witness thought; this one is confirmed by Kevin's answer on the food and storage behaviors, 2026-12-12.
30. A take that finds nothing left when he arrives ends the episode before its act: no toast and no relief, and its cooldown holds as any ended episode's does.
31. The lines are wry and aimed at himself: Scatter stockpile's "Oops. All of it." is amused, and Relieve self on a station's is "Not my finest hour. Top five, though." (the station line confirmed by Kevin's answer on the food and storage behaviors, 2026-12-12).
32. The ranges he picks within, starting values for Kevin to tune after play: Vent 30 m, Argue 30 m, Snipe 20 m (a remark is made in passing, so a shorter walk), Spread gloom 30 m, as far as he sees. Each is measured to where the colonist stands at the moment he picks, never to where he last saw her, so nobody he walks after is far off. He picks among the colonists he has seen in the last half hour. These replace the 5 m of rulings 3, 16, and 19 as the distance he picks someone within; out of earshot (ruling 15) stays farther than 5 m.
33. He picks only colonists who are awake, at the roll and again before every burst. With nobody awake in range at the roll the behavior is out of it; with nobody in range before a later burst, or on his way to it, the episode is over, with relief for the bursts he delivered.
34. Who is more likely, starting values. Vent, Snipe, and Argue: a colonist a metre nearer is more likely by one step, and the colonist his latest burst went to counts as 9 m nearer. Before his first burst lands no burst has gone to anyone, so the pick for it leans on distance and the cause of his mood alone. A colonist who is the whole of what he feels counts as up to 3 m nearer for Vent when she lifted him, and up to 6 m nearer for Snipe and Argue when she brought him down. Spread gloom: each metre counts half as much, and each spell a colonist has had counts as 24 m farther. The pick is a draw, so these are odds, not certainties. With neither colonist the cause of his mood:

    | Behavior | Who is about | What he does |
    |---|---|---|
    | Vent, Snipe, Argue | the colonist he is on and another, both 4 m off | stays 10 times in 11 |
    | Vent, Snipe, Argue | the colonist he is on 15 m off, another 2 m off | turns to the other 5 times in 6 |
    | Vent, Snipe, Argue | the colonist he is on past the range | never picks him |
    | Spread gloom | one who has had a spell 2 m off, one who has had none 12 m off | goes to the one who has had none 8 times in 9 |
    | Spread gloom | one who has had a spell 2 m off, one who has had none 28 m off | goes back to the first 2 times in 3 |

    With one of them the whole cause of his mood, the furthest the odds move:

    | Behavior | Who is about | What he does |
    |---|---|---|
    | Vent | both 4 m off, the other lifted him | stays 7 times in 8 |
    | Snipe, Argue | both 4 m off, the other brought him down | stays 4 times in 5 |
    | Vent | the colonist he is on lifted him, 15 m off, another 2 m off | turns to the other 2 times in 3 |
    | Snipe, Argue | the colonist he is on brought him down, 15 m off, another 2 m off | turns to the other 1 time in 4 (confirmed by Kevin, 2026-12-12) |

35. Giving up on a walker, a starting value for Kevin to confirm: on his way to a colonist he looks again each game minute. If she has walked out of range he picks again. If he has not got a metre closer to her in that minute he gives up on her and picks again. A colonist given up on counts as 20 m farther (40 m for Spread gloom) in every pick before a burst lands, and a landed burst clears it, so a talker turns to someone standing nearby rather than trail a walker.
36. A spell of moping nobody sees begin is not had: he gives up on the colonist he walked to and picks again at once, spending no time moping for nobody. When a few picks in a row find nobody who sees him, he stands where he is for a game minute and then picks afresh, the colonists he gave up on for not seeing him counted as any others. It ends when nobody is in range, or when his first spell cannot begin in time (an hour, as any behavior's start).
37. Spread gloom picks like the others, one awake colonist in range, in place of ruling 16's two within 5 m; whoever sees a spell begin still gets the gloom.
38. A colonist who leaves the colony is nobody to pick for the next burst. One who dies or is gone before his burst lands is picked again among who is left; one who dies after it leaves the pause to finish, and then he picks among who is left.
39. "Leans toward someone he blames or dislikes": he leans toward someone he blames as ruling 19 says, and toward someone he dislikes by his opinion of her; a colonist he holds no opinion of is leaned toward by blame and distance alone.
40. A burst's relief that names someone names the colonist who heard the most of them, the latest of them on a tie. The shipped reliefs, "Got it off my chest" and "Said my piece", name nobody.
41. The longest a thought's line may be is 73 characters, a colonist's name counted as 16, long enough to carry Kevin's approved lines word for word; the longest, "{subject} needed someone to tell about the latrine. I was someone.", is 73. For Kevin to confirm.
42. A tendency's line in the Bio tab is how often he picked it in the last 15 days, beside its name: "Hoards" with "4 times in the last 15 days", "once in the last 15 days" for one, and the name alone when he has not picked it in that time, since a tendency outlasts the picks that made it. The game's font has no middle dot, so the name and the count sit apart in one row rather than joined by one. The 15 days are 24-hour days counted back from now, whatever the planet's day, and every pick counts, his own rolls and a tester's starts alike, whether or not the episode ran its course (Kevin, 2026-12-13).
43. The Bio tab lists his tendencies strongest first under a Tendencies divider, below his traits, equal ones in the order of the behavior list; a colonist with none reads "None" there, as a colonist with no traits does. For Kevin to confirm.
44. Where a tendency begins, 2.0, is tuning data beside the drift, so it can be tuned with it. For Kevin to confirm.
45. The tendency names, one a behavior, for Kevin to read and confirm: Hold it together "Bottles things up" (the design's), Dawdle "Drags their feet", Wander off alone "Wanders off", Oversleep "Sleeps in", Skip hygiene / go anywhere "Goes wherever", Vent "Vents", Snipe "Snipes", Argue "Argues", Spread gloom "Mopes", Binge eat "Stress eats", Eat the last of something "Eats the last of everything", Hoard "Hoards", Scatter stockpile "Makes a mess", and Relieve self on a station or doorway "Leaves messes at work". The design's example "Picks fights" may suit Snipe or Argue better than its own name; his choice.

Kevin, 2026-12-12, on the social behaviors:

1. "I would imagine that vent or these are short bursts. so like 10 insults in row, which gives the colonist time to travel/chase in between them. not one long event." All four work this way: Vent, Snipe, Argue, and Spread gloom, which he picked as he mopes in bursts and follows people around.
2. A behavior is sized by a count of bursts and ends when he has delivered them all, or when its time runs out because he could not keep up; the tables' minutes are that time, Snipe's stretched to 10 minutes for ten quick remarks with a pause between each and time to follow.
3. The colonist on the receiving end gets one thought an episode that grows with the bursts that landed, one insult stinging a little and the last bringing it to its full size; his Log shows one entry, not one per burst.
4. Relief is by bursts delivered: all of them, the whole relief; half, half; none, nothing. It follows the bursts delivered however the episode ended: stopped by hunger after five of ten, he has half his relief. The colonist on the receiving end keeps the sting for what he heard.
5. Spread gloom walks to whoever is nearest each time, mopes there, then walks to whoever is nearest next. Replaced by Kevin's answer on who he goes to, 2026-12-12.
6. Vent, Snipe, and Argue keep to one colonist for the whole episode: he keeps after that one and leaves the others alone. Replaced by Kevin's answer on who he goes to, 2026-12-12.
7. The marker over his head flashes with each burst: "yes".
8. The numbers and the lines: "good". Vent is 6 bursts of a minute within 10 minutes, Snipe 10 remarks of a quarter minute within 10, Argue 10 bursts of a minute within 15, and Spread gloom 6 spells of 5 minutes within the hour, with a quarter-minute pause between bursts; the stings and reliefs grow evenly with the bursts, and the first burst always stings a little.

Kevin, 2026-12-12, on who he goes to:

1. "I don't want the colonists treking across the map to do a behavior. I'm ok with the person switching, but we need some sort of distance limit. this should really apply for all behaviors." No trekking: every behavior has a distance limit, and he may switch to someone else.
2. "essentially I wanted a function that would be whoToBurstTo or something of the sort that takes in whos around and how far they are." Who he goes to depends on who is around and how far off they are.
3. "for some types we could perfer the same person, but lessen if that colonist gets far away. for others we could perfer different people, and less that as they get far away." Some behaviors prefer the same colonist, others different colonists, and either preference fades as that colonist gets farther away.
4. On a colonist with nobody near: "the behavior might just be disabled or unavailable." With nobody near, the behavior is unavailable.
5. "15m is pretty close. but we can tune each behavior. pick defaults you find reasonable and we'll tune after some gameplay". 15 m is close; each behavior has its own range, and Kevin tunes them after play.

Kevin, 2026-12-12, on the food and storage behaviors:

Asked whether four of the orchestrator's rulings stand, "They stand".

1. Hoard takes a full pack, from every food in one storage container.
2. Every colonist who sees a scatter gets "Watched {subject} trash the stores", -4 for 12 h.
3. Relieve self on a station's line is "Not my finest hour. Top five, though."
4. A colonist stress eats (Binge eat, Eat the last of something) only when his hunger is under 80.

Kevin, 2026-12-12, on Snipe and Argue staying with whoever brought his mood down:

"Current behavior is fine." Asked whether Snipe and Argue should keep to the colonist who brought his mood down even when that colonist is 15 m off and another is 2 m away, where he turns to the other 1 time in 4: they stay as they are, and that row of ruling 34 is confirmed.

## Addendum: superseded content

From [Needs System](./needs.md), 2024-12-04. Fixed thresholds and generic catharsis are replaced by the roll curve and per-behavior relief.

**Thoughts (temporary modifiers), examples:** "Ate a good meal" (+5, 6 hours); "Slept on ground" (-10, 1 day); "Had accident in public" (-20, 1 day); "Talked with friend" (+5, 6 hours).

**Breakdown thresholds:**

| Mood Level | Risk |
|------------|------|
| Below 35% | Minor break (wandering, sadness) |
| Below 20% | Major break (binging, withdrawal) |
| Below 5% | Extreme break (destructive behavior) |

After a breakdown ends, colonist receives temporary mood boost (catharsis).
