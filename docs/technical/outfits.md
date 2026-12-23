# Outfits

**Status:** Built, not used by the game yet. Nobody changes clothes by it, and it has no screens.

The code behind [Outfits](../design/game-systems/colonists/clothing/outfits.md), [Conditions](../design/game-systems/colonists/clothing/conditions.md), and [Dressing](../design/game-systems/colonists/clothing/dressing.md). It is in `libs/sim/outfits`. It answers one question: given what the player set up, what is so right now, and the garments a colonist could reach, what would they have on, and why not something that was asked for?

| File | Holds |
|---|---|
| `TypeTicks` | what is ticked in one slot's tree of types |
| `ColonyOutfits` | outfits, the colony's conditions, and each colonist's own setup, with everything the screens do to them |
| `ClothingConditions` | the condition definitions, and `readMoment`, which reads what is so for a colonist |
| `OutfitWeights` | the numbers |
| `ChooseClothes` | the choice |

## How a slot gets its answer

What was asked for is settled first, by its order. Then everything they'd have on is weighed together.

**What an ask is.** The boxes ticked in a slot are an "or": a garment of any ticked type meets the ask, and so does a bare slot when Nothing is ticked. It's the same on a colonist and in an outfit. No box ticked is no ask.

| Ticked for Outerwear | What they do |
|---|---|
| the heavy coat | fetch it, and keep it on however hot it gets |
| the heavy coat and a light jacket | wear either; too hot, they change into the jacket and don't go without |
| the heavy coat and Nothing | stay as they are; cold puts the coat on and heat takes it off |
| only Nothing | wear nothing there |

**Settling what was asked for.** The order is: a garment they were told to wear, the types ticked by hand, the assigned outfit, then each condition that holds, from the top of the list. Going down it, each ask for a slot is granted if it can be met with what is in reach, along with everything granted above it.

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
| Going without a granted ask | 11000 by hand or assigned, 4000 for a condition; the one garment they were told to wear always wins |
| Only for another time | 400 for each slot it goes in |
| An empty slot | 1000 in Underwear, Tops, Bottoms, and Footwear, unless Nothing was granted there |
| Too cold: each degree short of the amount and a tenth more | 90, and 1500 past 40 degrees short |
| Each degree past that | 4 |
| Too hot: each degree over the amount | 90 |

**Two asks for one slot.** What could go there is ranked by which asks it meets, the higher ask first, and each rank costs more than the one above it by the ask that tells them apart. Combat asks for a rain jacket or a heavy jacket, and a condition below it for the rain jacket. The rain jacket is best, the heavy jacket costs 4000, and a parka that is neither costs 8000. So a lower ask never costs a higher one.

**Heat.** Nothing that was asked for comes off for heat, and Underwear, Tops, Bottoms, and Footwear aren't bared by it, unless Nothing is ticked there. While it's too hot, going without an ask or baring one of those slots costs more by all the heat that could be spared, worked out from the garments in reach. Heat still decides between garments that meet an ask equally well.

**Never bare.** A shirt or trousers never comes off with nothing in its place. That is a rule, not a number. There are two exceptions: Nothing granted there, and a garment that is now somebody else's, or that somebody else was told to wear, which comes off whatever they have left.

They choose from what is theirs first, and go on from there with what nobody owns. So a coat and sweater of their own that are warm enough stay ahead of a parka on a shelf.

The numbers are in `assets/config/outfits/weights.xml`. The loader refuses a file where one of them breaks a rule above.

## An example

Ana has a shirt and trousers on, 4 degrees each, and a breastplate (0) and a sweater (8) in her pack. Both go in Midlayer. Combat asks for the breastplate and is above "I'm cold", which asks for the sweater. She's fighting, so Midlayer is granted to Combat.

| She needs | In the breastplate | In the sweater |
|---|---|---|
| 26, so aims for 28.6 | 20.6 short: 1854 | 12.6 short: 1134, and 4000 for going without the breastplate: 5134 |
| 48, so aims for 52.8 | 44.8 short: 4032, and 6768 for the 4.8 past 40: 10800 | 36.8 short: 3312, and 4000: 7312 |

She fights in the breastplate at 26 and in the sweater at 48.

**The crossover.** In cold the order holds until they'd be about 42 degrees short in what a condition asks for, and about 47 in what was ticked by hand or assigned. That is for a sweater. Two asks for the same thing hold no longer than one, and from the first rank to the third it takes a few degrees more. Something with little warmth in it, like gloves, never beats what was ticked by hand or assigned.

## Told to wear one garment

The player can tell a colonist to wear one actual garment. `tellToWear` takes its id and the slots it goes in, and in all of them it is the first ask there is, which only that garment meets. How far it is and whose it is don't count, and for everybody else it is out. Nothing outweighs it, neither heat nor any cold; only what ends it takes it off. Told to wear a shirt while they're in a dress, with no trousers in reach, they stay in the dress.

It ends, in all its slots at once, when

- one of them is set back to Auto or to ticked types,
- an outfit that names one of them is assigned: naming Tops ends a dress in Bottoms too,
- they are told to wear something else in one of them,
- somebody else is told to wear it, or
- the caller says it is gone (`garmentIsGone`) or somebody else's (`ownerChanged`).

Copying a colonist's setup leaves it out, since two can't wear one garment.

## When a condition ends

What is only for another time comes off, if there is something to put in its place or the slot can be bare. That is a garment nothing asks for now, and

- if it is on: it went on only for a condition, and that is over or deleted, like a nightshirt or a radiation suit,
- if it isn't: a condition that isn't so asks for it.

So the coat Ana landed in stays on when the player makes a logging outfit that names it. An ask that a bare slot meets too, a hat or nothing, isn't a reason to keep a garment on.

`staysOn` in a condition's definition is for one with an opposite, as cold and heat have. A coat that went on for the cold stays on when the cold ends, even if the logging outfit names it, until something else gives a reason.

For that a garment has to remember what it went on for. `chooseClothes` says so in `Worn::putOnFor` when it goes on: the first condition that asks for it, or for one no outfit asks for, the condition with an amount it helps with. It is empty for whatever they'd have picked with no conditions but cold and heat, which it finds by choosing again. So an ordinary shirt stays on after Logging, and nobody swaps it for another. The caller keeps it with the garment while it's on, whatever else comes along, and gives it back in `Candidate::putOnFor`.

## Choosing

`chooseClothes` starts from what they have on and makes the one change that helps most, again and again, until none helps. A change is one garment put on, with what it clashes with off, or one taken off. If that leaves a slot bare that was covered, the slot is filled again as well as it can be before the change is judged. That is how a dress makes way for a shirt and trousers, and why it doesn't make way for a shirt alone.

One change at a time finds a good answer and not always the best. A test checks random wardrobes against every combination of what is in them: the order holds, nothing is bared, and choosing again with the clothes on gives the same answer.

For each slot the result also says which ask it met, and, when one above that isn't met, which one that was and why.

**Cost.** It looks only at the garments it is given, never at the world. There is a round for each garment that changes and two more, and a round tries every garment in reach against the few that are on. A change that bares a slot looks through them once more. Before that, settling what was asked for searches them once for each slot that each ask names: a condition that holds and names three slots is three searches. All of that happens once, and once more when something new goes on. The caller keeps the list short: one garment of each kind and material, the nearest of theirs and the nearest shared, is as good as all of them.

## What the caller does

- It goes through with a choice once they set off, and asks again only for a new reason. The 100 m is from where they stand, so asking again halfway to a shirt can put the trousers out of reach and turn them back.
- It gives what the colonist has on, with what each went on for, and what they know of nearby, each with its owner and how far it is to walk. A pack isn't clothing and is ignored.
- It gives the garment they were told to wear, wherever it is, and says when that is gone or changes owner.
- For the reasons, it gives the nearest garment of each kind asked for even when it is too far or somebody else's. Left out, the reason is "no gloves in the colony" when there are some.
- It gives a `Moment`. `readMoment` reads the one that is so. Sleep already holds on the way to bed. Somebody about to fell trees for a while dresses for that, so the caller puts the work in the `Moment` first. A colonist changes for a real stretch of work and not for one tree, and which it is is for the caller to say.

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
- A condition only one colonist has counts before all the colony's, except one that always holds, which counts after them all.
- Setting a colonist's outfits for a condition to what the colony has is the same as having no difference. No outfits at all is always a difference, even while the colony has none there either: they opt out.
- Assigning an outfit puts the slots it names back on Auto for the outfit to fill. A slot ticked by hand afterwards comes first.
- A slot taken off Auto starts as `TypeTicks::startOf` says: everything ticked, and Nothing too, except in Underwear, Tops, Bottoms, and Footwear. Unticking every box puts it back on Auto.

Deleting an outfit:

| What referred to it | Becomes |
|---|---|
| a condition | stays, without that outfit, even if it now triggers nothing |
| a colonist assigned it | on Auto |
| a colonist's change that has it | loses that outfit; if it was the only one, or what is left is what the colony has, they do as the colony does |
| any other change, opting out included | stays, even when it was the condition's last outfit |

Deleting a condition drops every colonist's changes to it. A condition whose definition is gone, with its mod, never holds.

A colonist who is gone is forgotten: their setup goes, and every later write to them, or copy from them, does nothing.
