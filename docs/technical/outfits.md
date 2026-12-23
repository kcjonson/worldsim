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

**Settling what was asked for.** The order is: the types ticked by hand, the assigned outfit, then each condition that holds, from the top of the list. Going down it, each ask for a slot is granted if something in reach meets it along with everything granted above it.

- An ask nobody can meet takes up no place. Two asks for one slot are both granted when one garment is both.
- A garment in several slots can't outbid anything. A nightshirt isn't granted for sleep while a shirt in reach is granted to the assigned outfit, because both go in Tops.
- Narrow ticks pull: they go and get one. So does an outfit's slot.
- The whole slot ticked with something unticked, "anything but the straw hat", pulls nothing. It only counts against what is unticked. This is about the slot's own checkbox; ticking every branch under it one by one pulls.
- Types ticked by hand are a limit too: with no mittens to be had, somebody limited to mittens goes without gloves. In Underwear, Tops, Bottoms, and Footwear, a limit nothing in reach meets is dropped, so nobody goes barefoot because the boots don't exist. With nothing at all ticked the slot is meant to be empty.
- The outfits of one condition are pooled, slot by slot, so pieces may mix: with a red shirt and trousers in one and blue in the other, a red shirt with blue trousers will do.

**Weighing.** Everything is in metres of walking, and they wear what costs least together.

| What | Costs |
|---|---|
| Walking | 1 a metre; past 100 m, or somebody else's, is out |
| Putting something on | 1 |
| Nobody owns it | 150 |
| They have it on | 75 the other way |
| Going without a granted ask, or against a limit | 11000 by hand or assigned, 4000 for a condition |
| Only for another time | 400 for each slot it goes in |
| An empty slot | 1000 in Underwear, Tops, Bottoms, and Footwear |
| Each degree short of the amount and a tenth more | 90, and 1500 past 40 degrees short |
| Each degree past that | 4 |

A shirt or trousers never comes off with nothing in its place. That is a rule, not a number.

They choose from what is theirs first, and go on from there with what nobody owns. So a coat and sweater of their own that are warm enough stay ahead of a parka on a shelf.

The numbers are in `assets/config/outfits/weights.xml`. The loader refuses a file where one of them breaks a rule above.

## An example

Ana has a shirt and trousers on, 4 degrees each, and a breastplate (0) and a sweater (8) in her pack. Both go in Midlayer. Combat asks for the breastplate and is above "I'm cold", which asks for the sweater. She's fighting, so Midlayer is granted to Combat.

| She needs | In the breastplate | In the sweater |
|---|---|---|
| 26, so aims for 28.6 | 20.6 short: 1854 | 12.6 short: 1134, and 4000 for going without the breastplate: 5134 |
| 48, so aims for 52.8 | 44.8 short: 4032, and 6768 for the 4.8 past 40: 10800 | 36.8 short: 3312, and 4000: 7312 |

She fights in the breastplate at 26 and in the sweater at 48.

**The crossover.** The order holds until they'd be about 42 degrees short in what a condition asks for, and about 47 in what was ticked by hand or assigned. That is for a sweater or a coat. Two asks for the same thing hold no longer than the stronger one: a slot costs only the highest ask that isn't met there. Something with little warmth in it, like gloves, never beats what was ticked by hand or assigned.

## When a condition ends

What is only for another time comes off, if there is something to put in its place or the slot can be bare. That is a garment nothing asks for now and that either

- a condition that isn't so asks for, like the nightshirt by day, or
- went on for a condition with an amount that is over, like a radiation suit.

`staysOn` in a condition's definition is the exception, for one with an opposite, as cold and heat have. A coat that went on for the cold stays on when the cold ends, even if a logging outfit names it, until something else gives a reason.

For that a garment has to remember what it went on for. `chooseClothes` works it out by choosing again as if the condition weren't so: what is only in the first answer is on for that condition. It says so in `Worn::putOnFor`, the caller keeps it with the garment while it's on, and gives it back in `Candidate::putOnFor`.

## Choosing

`chooseClothes` starts from what they have on and makes the one change that helps most, again and again, until none helps. A change is one garment put on, with what it clashes with off, or one taken off. If that leaves a slot bare that was covered, the slot is filled again as well as it can be before the change is judged. That is how a dress makes way for a shirt and trousers, and why it doesn't make way for a shirt alone.

One change at a time finds a good answer and not always the best. Against every combination of 40,000 random wardrobes it missed the best in 164, by about 500 m on average. In 27 of those an ask went unmet that the best answer met, each time with an amount to cover as well. Choosing again with the clothes on never changed the answer.

For each slot the result also says which ask what they'd wear is for, and, when the first ask isn't met, which one that was and why.

**Cost.** It looks only at the garments it is given, never at the world. There is a round for each garment that changes and two more, and a round tries every garment in reach against the few that are on. A change that bares a slot looks through them once more. All of that happens once, and once more for each condition with an amount that holds. The caller keeps the list short: one garment of each kind and material, the nearest of theirs and the nearest shared, is as good as all of them.

## What the caller does

- It goes through with a choice once they set off, and asks again only for a new reason. The 100 m is from where they stand, so asking again halfway to a shirt can put the trousers out of reach and turn them back.
- It gives what the colonist has on, with what each went on for, and what they know of nearby, each with its owner and how far it is to walk. A pack isn't clothing and is ignored.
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

## The player's setup

- A new condition goes at the bottom, above any that always hold.
- A condition only one colonist has counts before all the colony's, except one that always holds, which counts after them all.
- Setting a colonist's outfits for a condition to what the colony has is the same as having no difference. No outfits at all is a difference: they opt out.
- Assigning an outfit puts the slots it names back on Auto for the outfit to fill. A slot ticked by hand afterwards comes first.

Deleting an outfit:

| What referred to it | Becomes |
|---|---|
| a condition | stays, without that outfit, even if it now triggers nothing |
| a colonist assigned it | on Auto |
| a colonist's change to a condition | loses that outfit; if it was the only one, or what is left is what the colony has, they do as the colony does |
| a colonist who opted out of a condition | still opted out, even when it was the condition's last outfit |

Deleting a condition drops every colonist's changes to it. A condition whose definition is gone, with its mod, never holds.

A colonist who is gone is forgotten: their setup goes, and every later write to them, or copy from them, does nothing.
