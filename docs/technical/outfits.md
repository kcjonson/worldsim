# Outfits

**Status:** Built, and colonists dress by it ([When they choose](#when-they-choose)). The Equipped tab of a colonist's details sets their slots and assigned outfit, the Conditions screen (`ConditionsDialog` in `apps/world-sim/scenes/game/ui/dialogs`) the conditions, and the Outfits screen (`OutfitsDialog`, beside it) the outfits. The dev server's `outfit`, `condition`, and `clothing` verbs set all three up ([Testing](../testing/README.md)).

The code behind [Outfits](../design/game-systems/colonists/clothing/outfits.md), [Conditions](../design/game-systems/colonists/clothing/conditions.md), and [Dressing](../design/game-systems/colonists/clothing/dressing.md). It is in `libs/sim/outfits`. It answers one question: given what the player set up, what is so right now, and the garments a colonist could reach, what would they have on, and why not something that was asked for?

| File | Holds |
|---|---|
| `TypeTicks` | what is ticked in one slot's tree of types |
| `ColonyOutfits` | outfits, the colony's conditions, and each colonist's own setup, with everything the screens do to them |
| `ClothingConditions` | the condition definitions, and `readMoment`, which reads what is so for a colonist |
| `OutfitWeights` | the numbers |
| `ChooseClothes` | the choice |

## How a slot gets its answer

What they were told to wear is on, whatever else is so. What was asked for is settled next, by its order. Then everything they'd have on is weighed together.

**What an ask is.** The boxes ticked in a slot are an "or": a garment of any ticked type meets the ask, and so does a bare slot when Nothing is ticked. It's the same on a colonist and in an outfit. No box ticked is no ask.

| Ticked for Outerwear | What they do |
|---|---|
| the heavy coat | fetch it, and keep it on however hot it gets |
| the heavy coat and a light jacket | wear either; too hot, they change into the jacket and don't go without |
| the heavy coat and Nothing | stay as they are; cold puts the coat on and heat takes it off |
| only Nothing | wear nothing there |

**Settling what was asked for.** The order is: the types ticked by hand, the assigned outfit, then each condition that holds, from the top of the list. Going down it, each ask for a slot is granted if it can be met with what is in reach, along with everything granted above it.

Tops and Bottoms can be bare only if they are already, or if something asks for Nothing there. That is read off all the asks that hold before any is granted.

- An ask nobody can meet takes up no place. Two asks for one slot are both granted when one garment is both.
- A garment in several slots can't outbid anything. A nightshirt isn't granted for sleep while a shirt in reach is granted to the assigned outfit, because both go in Tops.
- Types ticked by hand are a limit too: with no mittens to be had, somebody limited to mittens goes without gloves. In Underwear, Tops, Bottoms, and Footwear, a limit nothing in reach meets is dropped, so nobody goes barefoot because the boots don't exist.
- The outfits of one condition are pooled, slot by slot, so pieces may mix: with a red shirt and trousers in one and blue in the other, a red shirt with blue trousers will do. Nothing ticked in one of them counts for all.

**Weighing.** Everything is in metres of walking, and they wear what costs least together.

| What | Costs |
|---|---|
| Walking | 1 a metre; past 100 m, or somebody else's, is out |
| Putting something on | 1 |
| Nobody owns it | 150 |
| They have it on | 75 the other way |
| It's on, what it went on for is over, and they're neither cold nor hot | 260 for each of Underwear, Tops, Bottoms, and Footwear that it goes in |
| It isn't everyday wear, and [nothing asks for it](#when-a-condition-ends) | 400 for each of those slots, on or off, but always less than one of them empty |
| Going without a granted ask | 29500 by hand or assigned, 10300 for a condition |
| An empty slot | 1500 in Underwear, Tops, Bottoms, and Footwear, unless Nothing was granted there |
| Too cold at all, short of the amount by however little | 350 |
| Each degree short of the amount and a tenth more | 90, and 4000 past 39.5 degrees short |
| Each degree past that | 4 |
| Too hot: each degree over the amount | 90 |

**A free coat nearby.** The 350 is more than the walk and the 150 together. Somebody one degree too cold, with nothing of their own that helps, fetches a coat nobody owns rather than stay cold.

**Two asks for one slot.** What could go there is ranked by which asks it meets, the higher ask first, and each rank costs more than the one above it by the ask that tells them apart. Combat asks for a rain jacket or a heavy jacket, and a condition below it for the rain jacket. The rain jacket is best, the heavy jacket costs 10300, and a parka that is neither costs 20600. So a lower ask never costs a higher one.

**Heat.** Nothing that was asked for comes off for heat, and Underwear, Tops, Bottoms, and Footwear aren't bared by it, unless Nothing is ticked there. While it's too hot, going without an ask or baring one of those slots costs more by all the heat that could be spared, worked out from the garments in reach. Heat still decides between garments that meet an ask equally well.

**Never bare.** A shirt or trousers never comes off with nothing in its place. That is a rule, not a number. There are three exceptions: a garment they were told to wear that clashes with it, Nothing ticked there, and a garment that is now somebody else's, or that somebody else was told to wear, which comes off whatever they have left.

They choose from what is theirs first, and go on from there with what nobody owns. So a coat and sweater of their own that are warm enough stay ahead of a parka on a shelf.

The numbers are in `assets/config/outfits/weights.xml`. The loader refuses a file where one of them breaks a rule above.

## An example

Ana has a shirt and trousers on, 4 degrees each, and a breastplate (0) and a sweater (8) in her pack. Both go in Midlayer. Combat asks for the breastplate and is above "I'm cold", which asks for the sweater. She's fighting, so Midlayer is granted to Combat.

| She needs | In the breastplate | In the sweater |
|---|---|---|
| 26, so aims for 28.6 | 20.6 short: 1854, and 350: 2204 | 12.6 short: 1134, 350, and 10300 for going without the breastplate: 11784 |
| 48, so aims for 52.8 | 44.8 short: 4032, 350, and 20723 for the 5.3 past 39.5: 25105 | 36.8 short: 3312, 350, and 10300: 13962 |

She fights in the breastplate at 26 and in the sweater at 48.

**The crossover.** In cold the order holds until they'd be about 42 degrees short in what a condition asks for, and about 47 in what was ticked by hand or assigned. That is for a sweater. Two asks for the same thing hold no longer than one, and from the first rank to the third it takes a few degrees more. Something with little warmth in it, like gloves, never beats what was ticked by hand or assigned.

## Told to wear one garment

The player can tell a colonist to wear one actual garment. `tellToWear` takes its id and the slots it goes in. It isn't weighed: it goes on first, however far it is and whoever's it was, what clashes with it comes off, and everything else is chosen around it. For everybody else it is out. Only what ends it takes it off.

Told to wear a shirt while they're in a dress, they take the dress off. With no trousers in reach they go without, until there are some.

It ends, in all its slots at once, when

- one of them is set back to Auto or to ticked types,
- an outfit that names one of them is assigned: naming Tops ends a dress in Bottoms too,
- they are told to wear something else in one of them,
- somebody else is told to wear it, or
- the caller says it is gone (`garmentIsGone`) or somebody else's (`ownerChanged`).

Copying a colonist's setup leaves it out, since two can't wear one garment.

## When a condition ends

Every garment remembers which condition asked for it when it went on. Once nothing asks for it any more, it makes way for other everyday clothes in reach that go in just its slots, or for a bare slot where there may be one. It doesn't matter why: the condition isn't so any more, it is deleted, its outfit is, the type is unticked in the outfit, or they opted out.

- With nothing else in reach for Underwear, Tops, Bottoms, or Footwear, it stays on. Nobody goes barefoot because their boots were for work. Gloves and hats just come off.
- With two shirts that would do as well, one put on for work is changed for the other after it. If Logging takes either, that happens once, since the second one didn't go on for Logging.
- What they had on before the condition started stays on. The coat Ana landed in does when the player makes a logging outfit that names it.
- While they're cold or hot, or any other amount holds, the garment counts as it would in their pack. Mittens that went on for logging stay on if they'd be cold without them. The condition is what counts here: somebody cold who has enough on is still cold.
- What went on for an ask that a bare slot meets too, a hat or nothing, remembers nothing, and such an ask is no reason to keep it on.

`staysOn` in a condition's definition is for one with an opposite, as cold and heat have. What went on for it remembers nothing. A coat that went on for the cold stays on when the cold ends, even if the logging outfit names it, until something else gives a reason.

An amount no outfit asks for, radiation for one, is remembered only by a garment in none of the four slots, such as a mask. In the four slots what they have on is just their clothes.

**Everyday clothes.** A garment is everyday wear unless its definition says `everyday="false"`, as a nightshirt or a hazmat suit would. Nobody puts on one that isn't, or keeps it on, unless something asks for it by type, they'd have nothing on in a slot otherwise, or they need enough of what it protects from. So a nightshirt comes off in the morning, cold or hot too, and a hazmat suit isn't worn to save fetching four garments.

- Ticks don't ask for it where everyday clothes in reach, that they may wear, meet the same ticks. With every type ticked for Tops, or all but T-shirts, the nightshirt still comes off in the morning. With nightshirts and shirts ticked there for Sleep, they may sleep in the shirt.
- Nothing isn't clothes, so a nightshirt ticked beside it and no more is asked for.
- A small amount of radiation isn't worth changing into a suit that isn't everyday. An outfit for that condition is how a player asks for it at any amount.

Overalls are everyday clothes. On Auto somebody may choose them by themselves, since they're one garment to put on where a shirt and trousers are two, and then they stay on after work. A player who doesn't want that sets the slot. A modder can mark them as not everyday.

`chooseClothes` gives what each garment is on for in `Worn::putOnFor`. The caller stores that for every garment in the answer, the ones that stay on included, and gives it back in `Candidate::putOnFor`.

## Choosing

`chooseClothes` starts from what they have on and makes the one change that helps most, again and again, until none helps. A change is one garment put on, with what it clashes with off, or one taken off. If that leaves a slot bare that was covered, the slot is filled again as well as it can be before the change is judged. That is how a dress makes way for a shirt and trousers, and why it doesn't make way for a shirt alone.

One change at a time finds a good answer and not always the best, and it can stop short of an ask that takes several changes at once. Settling the asks has already found garments that meet them all, so when the first answer leaves one out, it looks again from those and keeps the better of the two.

Then it chooses again as if they had changed, and answers with what that settles on. Something can cost less once the first choice is on. A shirt that was for work is only an ordinary shirt again once it's off, and an ask that leaves them with bare legs may not be granted any more once something covers their legs. Without this they would change, and change again. It looks four times at most, and if that doesn't settle it, the first choice stands. In a million random choices a few took a third look, and none a fourth.

A test takes random wardrobes through five moments each. Conditions start and stop, it gets cold and hot, outfits are edited and deleted, and garments change hands. It checks each choice, most of it against every combination of what is in reach:

- The order holds. In extreme cold, where not everything asked for can be kept, an ask may give way in place of lower ones: what each one given up costs is added to the cold that is left, and the least wins.
- What they were told to wear is on, and nobody has what is somebody else's or too far.
- Nothing is bared, shoes and underwear included.
- Somebody too cold takes a garment that would be enough, and somebody too hot takes off a coat or a sweater nobody asked for.
- What went on for something that is over comes off, and so does what isn't everyday wear, when they're neither cold nor hot and there is something for each slot.
- Choosing again with the clothes on gives the same answer.

For each slot the result also says which ask it met, and, when one above that isn't met, which one that was and why.

**Cost.** It looks only at the garments it is given, never at the world. There is a round for each garment that changes and two more, and a round tries every garment in reach against the few that are on. A change that bares a slot looks through them once more. Before that, settling what was asked for searches them once for each slot that each ask names: a condition that holds and names three slots is three searches. It starts over when the first answer leaves out an ask that can be met, and all of it is done again with the new clothes on when anything changes. The caller keeps the list short: one garment of each kind and material, the nearest of theirs and the nearest shared, is as good as all of them.

## What the caller does

- It goes through with a choice once they set off, and asks again only for a new reason. The 100 m is from where they stand, so asking again halfway to a shirt can put the trousers out of reach and turn them back.
- It gives what the colonist has on, with what each went on for, and what they know of nearby, each with its owner and how far it is to walk. A pack isn't clothing and is ignored.
- It gives the garment they were told to wear, wherever it is, and says when that is gone or changes owner.
- For the reasons, it gives the nearest garment of each kind asked for even when it is too far or somebody else's. Left out, the reason is "no gloves in the colony" when there are some.
- It gives a `Moment`. `readMoment` reads the one that is so. Sleep already holds on the way to bed. Somebody about to fell trees for a while dresses for that, so the caller puts the work in the `Moment` first. A colonist changes for a real stretch of work and not for one tree, and which it is is for the caller to say ([A stretch of work](#a-stretch-of-work)).

## In the game

The world holds one `ColonyOutfits`, given to it as it is made (`ecs::setUpColonyOutfits`), and `ecs::colonyOutfits(world)` is how the screens and the choosing both reach it (`libs/sim/ecs/ColonyClothing.h`). A screen reads and writes it directly. The slots, the sidebar, and the tree that screens share are in `apps/world-sim/scenes/game/ui/clothing` and take plain data, a colonist's or an outfit's.

- A colonist who dies or leaves the colony is forgotten. A garment that is destroyed, or that `setOwner` gives to somebody else, is one nobody is told to wear any more, unless it went to the one who was told.
- `revision()` moves on every write, so a screen is drawn again only then. `revisionOf(colonist)` moves when what they are asked to wear may have changed: their setup, a condition of the colony's, or the types in an outfit any of those has.
- `ecs::slotAnswersOf(world, colonist)` is how each slot came out when they last chose, for a screen to say why something asked for isn't worn. There is none before they have chosen, and none from the moment what they are asked to wear changes until they choose again, so a reason is never for an ask that is gone. Whether there is a garment for it is read as it is at that moment ([below](#something-turns-up)), which goes through every garment there is, so a screen reads it as it refreshes and not each frame.

## When they choose

`AIDecisionSystem::chooseClothes` (`libs/sim/ecs/systems/ClothesChoosing.cpp`) is the caller. It runs as a colonist is about to begin something else, never in the middle of a job, a need, an order, or a mood episode, and not with a crate in their arms or goods they are about to bring in. Between one tree and the next is between jobs, whatever wood they still have on them. So is the moment they put a need, an order, or an episode down for work: they stand still, change, and then go. It asks the rule only for one of these reasons:

| Reason | When |
|---|---|
| a first look | once, for each colonist |
| their setup changed | `revisionOf` them moved, or a garment they were told to wear can be had now: another colonist had it, or it was just being put down |
| a condition started or stopped | the conditions that hold, or the amounts, are others than when they last chose |
| a stretch of work | the same, because one began or ended ([below](#a-stretch-of-work)) |
| bound for bed, up | [below](#bed) |
| a garment is gone | something they chose is neither on nor on its way: destroyed, given to somebody else, or out of reach after all |
| a garment turned up | they go without something asked for, or are bare in a basic slot, and can now have what would fill it ([below](#something-turns-up)) |

With nothing set up and no amount that holds, somebody in their own everyday clothes, with nothing bare in Underwear, Tops, Bottoms, and Footwear, isn't put to the rule at all. That is most colonists in most games, and costs a look at what they have on.

The answer goes to `ecs::changeClothes` ([Changing clothes](queries-and-chains.md#changing-clothes)), which does it one garment at a time. They set off with it and see it through: the garments they are on their way to count as within reach until a new reason comes, and nobody else is offered them. A garment that couldn't be had after all isn't chosen again until something else gives a reason, so nobody goes for it over and over. A garment that was shared while they had it on, and that they keep on, is theirs again. What was chosen last, and why, is the colonist's `ChosenClothes`.

### Something turns up

Somebody who goes without looks again when a garment that would do becomes one they can have: they have come to see it, it was given to them, or whoever had it let it go. That the colony has it is nothing they know. Whoever lacks nothing is never asked.

As they choose, `ChosenClothes::lacking` takes down the garment definitions that would fill what they lack, and which of those they could have had and rather didn't. From then on a decision compares three counts: what they remember (`Memory::worldEntityChanges`), the clothes that changed hands or place (`garmentMoves`), and the player's setup. Only when one of them has moved are its latest entries read, and only when one of those is a garment that would do, or a storage container they hadn't seen, are the garments gone through, once. Whatever hands a garment over or puts it somewhere new calls `garmentMoved`.

Nothing tells of the rest: they have walked back within reach, a way has opened, or another colonist has given up on it. For those they go through the garments every `lookAgainHours`.

Something of a kind and material they could have had when they last chose is no news, so nobody looks at the same nightshirt every hour.

The reason a slot gives is as true as the last look and what there is now: a pair of gloves put into store ends "no gloves in the colony" at once. With one there that they could have, there is no reason until they have looked. Otherwise:

| There is | The reason |
|---|---|
| none | no gloves in the colony |
| only other colonists', or ones they are on their way to | no gloves but Ben's |
| too far | no gloves close enough |
| unseen | no gloves they have seen |
| no way there, somebody at it, in somebody's own storage container, or some of each of these | no gloves they can get to |

"No way there" and "somebody at it" are from their last look, so up to `lookAgainHours` old.

### A stretch of work

A condition that asks for a kind of work holds from when they are about to do a real stretch of it. That is work under that row of the table that they know of, can get to, may do, and nobody else has taken, within `stretchWithin` metres of the job they are about to begin, adding up to `stretchHours` at an untrained pace: the marks, the cutting a goal still needs, the crafts queued, the building left, and the walks of the hauling. One tree is 3 hours and the limit is 4, so one tree is no stretch and two are.

It is measured from the job and not from where they stand, so they dress before they walk 60 m to it and not after the first tree. What is cut counts where it stands, wherever the goods go, and each tree once, however many storage containers want its wood.

It goes on until the last of it is done, however little is left. It ends when they set off on other work and no more of it is near that work, the goods they are to haul for it, or themselves, when that other work is a real stretch itself, or after `idleHours` with nothing to do. Carrying one log between two trees doesn't end it. The numbers are on the `<changeClothes>` of `assets/config/behaviors/human/dressing.xml`.

### The garments

- What they have on and carry, and what is theirs anywhere, which they always know the place of.
- What nobody owns and nobody else was told to wear, lying about or in storage they may take from, that they have seen. Whether they can have one they have seen is asked of the same check any fetching goes through (`outlookOnFetching`), so a garment another colonist has claimed, or with no way to it, is out. One of their own that a hauler is moving is not out while they could fetch it from where it lies or is being taken: they choose it and wait.
- The nearest of each kind and material is enough. For the reasons, the nearest of each kind that is too far, unseen, or somebody else's is given too, and never chosen.
- What they were told to wear, wherever it is. It becomes theirs as they choose. If another colonist has it on, that one takes it off when they next look, and leaves it where they stand.

Distances are straight lines, and the order is by distance and then by id, so it is the same every run.

### Bed

On the way to bed, sleep's conditions hold. Only if that asks for something else than being up does, do they change for it, before they lie down and ahead of the sleep. Somebody about to drop goes as they are. Up again, they choose for the day.

Packs and armour are the sleep's own to take off and put back on (`lay_gear_by`). Choosing for bed leaves them alone, and choosing for the day counts what was laid by as on.

### Letting go

What came off for something they took from what nobody owns is shared, and put away, once the new one is on. That is only when the new one goes in the same slots, comes within `replacesWithin` of it, 15%, in warmth and everything else, is in every outfit and among the ticks that have the old one, and isn't on for something that will be over. All of that is asked again at the moment it goes. What the player gave them (`Owner::given`) or told them to wear is never let go; being told to wear one makes it given, if it was theirs already too.

## Conditions

A definition in `assets/config/outfits/conditions` says what sets it off with a `when`, in the [condition vocabulary](../design/game-systems/colonists/mood.md) that behaviors and thoughts use. It can also ask the player for a row of the work table or for two hours, and can carry an amount. The game ships four:

| Id | Holds |
|---|---|
| `always` | always |
| `activity` | while they are at the row picked, or any row under it |
| `sleep` | `bound_for_sleep`: from the choice to sleep until they wake, the walk to bed included |
| `time` | from one hour up to another, past midnight when the second is the smaller; the planet has one clock |

Radiation would be this, a term each for `irradiated` and `radiation_dose` from whatever senses it, and garments with an `<effect name="radiation">`:

```xml
<condition id="radiation" label="Exposed to radiation" group="Dangers" when="irradiated">
  <atLeast effect="radiation" amount="radiation_dose"/>
</condition>
```

- "I'm cold" is the same with warmth: `atLeast`, the degrees of clothing that would make them comfortable, and `staysOn="true"`. "I'm hot" is `atMost`, and stays on too.
- An amount counts whenever its definition holds, whether or not the player has the condition in their list. Colonists dress for the cold in a colony with no outfits.
- An amount of something no garment has an `<effect>` for loads with a warning.

## The player's setup

- A new condition goes at the bottom, but above the ones there that always hold.
- A condition only one colonist has starts above all the colony's, or below them all when it always holds, and can be moved anywhere among them. It keeps its place by the colony's condition it stands before: it moves with that one, and stays where it is when that one is deleted. The colony's own can't be put in another order for one colonist.
- Setting a colonist's outfits for a condition to what the colony has is the same as having no difference. No outfits at all is always a difference, even while the colony has none there either: they opt out.
- When the colony's outfits come to equal a colonist's change, the change is kept but is no difference while they're the same. If the colony's change again, the colonist keeps theirs.
- Assigning an outfit puts the slots it names back on Auto for the outfit to fill. A slot ticked by hand afterwards comes first.
- A slot taken off Auto starts as `TypeTicks::startOf` says: everything ticked, and Nothing too, except in Underwear, Tops, Bottoms, and Footwear. Unticking every box puts it back on Auto, one at a time or together: `TypeTicks::set` is given the slot's tree, and unticks a branch once nothing under it is ticked. It ticks one the same way, once everything under it is.

Deleting an outfit:

| What referred to it | Becomes |
|---|---|
| a condition | stays, without that outfit, even if it now triggers nothing |
| a colonist assigned it | on Auto |
| a colonist's change that has it | loses that outfit; if it was the only one, or what is left is what the colony has, they do as the colony does |
| any other change, opting out included | stays, even when it was the condition's last outfit |

Deleting a condition drops every colonist's changes to it. A condition whose definition is gone, with its mod, never holds.

A colonist who is gone is forgotten: their setup goes, and every later write to them, or copy from them, does nothing.
