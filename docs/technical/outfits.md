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

Every garment has a worth in metres of walking, and they wear what is worth most together.

1. **Walking.** A garment 40 m away counts 40 against. Past 100 m it is out.
2. **Whose it is.** Somebody else's is out, always. A shared one counts 150 against, so of two that are alike their own comes first wherever it is.
3. **On already.** What they have on counts 75 for, so nobody swaps between two equal shirts.
4. **Asked for.** What has a say about a slot, in this order: the types ticked by hand, the assigned outfit where it names the slot, then each condition that holds and has an outfit naming the slot, from the top of the list. The first counts 1000 for the types it asks for, the next 450, the next 202, and so on. Types ticked by hand also count 1000 against everything else there, which is what makes them a limit.
5. **For another time.** A garment nothing asks for now, but a condition that isn't holding does, counts 150 against. That takes the nightshirt off in the morning and the gloves off after felling.
6. **Bare.** An empty slot counts 1300 against in Tops and Bottoms, 300 in Underwear and Footwear, and nothing elsewhere. So on Auto somebody covers themselves and doesn't pick up a hat.
7. **Enough.** Only when a condition carries an amount. Everything they'd have on is added up. Each degree short counts 90 against, and each degree past the amount and a tenth more counts 4.

An outfit says nothing about a slot where it has nothing ticked: that slot stays as it was, on Auto and open to other conditions.

The numbers are in `assets/config/outfits/weights.xml`, each with what it means and what it has to stay above or below.

## Choosing

`chooseClothes` starts from what they have on and makes the one change that helps most, again and again, until none helps. A change is one garment put on, with what it clashes with off, or one taken off. If that leaves a slot bare that was covered, the slot is filled again as well as it can be before the change is judged. That is how a dress makes way for a shirt and trousers, and why it doesn't make way for a shirt alone.

A garment in several slots is asked for in each of them. A nightshirt ticked in both Tops and Bottoms counts twice, as a shirt and trousers together would.

One change at a time finds a good answer and not always the best. Somebody with nothing warm on, needing 27 degrees, may take the parka where a coat and a sweater would have come closer.

**Cost.** It looks only at the garments it is given, never at the world. There is a round for each garment that changes and one more, and a round tries every garment in reach against the few that are on. A change that bares a slot looks through them once more. The caller keeps the list short: one garment of each kind and material, the nearest of theirs and the nearest shared, is as good as all of them.

## What the caller gives

- What the colonist has on, and what they know of nearby, each with its owner and how far it is to walk. A pack isn't clothing and is ignored.
- For the reasons, the nearest garment of each kind asked for even when it is too far or somebody else's. Left out, the reason is "no gloves in the colony" when there are some.
- A `Moment`. `readMoment` gives the one that is so. Somebody going to bed, or about to fell trees for a while, dresses for what they are about to do, so the caller sets that in the `Moment` first. A colonist changes for a real stretch of work and not for one tree, and which it is is for the caller to say.

## Conditions

A definition in `assets/config/outfits/conditions` says what sets it off with a `when`, in the [condition vocabulary](../design/game-systems/colonists/mood.md) that behaviors and thoughts use. It can also ask the player for a row of the work table or for two hours, and can carry an amount. The game ships four:

| Id | Holds |
|---|---|
| `always` | always |
| `activity` | while they are at the row picked, or any row under it |
| `sleep` | `asleep` |
| `time` | from one hour up to another, past midnight when the second is the smaller; the planet has one clock |

Radiation would be this, a term each for `irradiated` and `radiation_dose` from whatever senses it, and garments with an `<effect name="radiation">`:

```xml
<condition id="radiation" label="Exposed to radiation" group="Dangers" when="irradiated">
  <atLeast effect="radiation" amount="radiation_dose"/>
</condition>
```

- "I'm cold" is the same with warmth: `atLeast`, the degrees of clothing that would make them comfortable. "I'm hot" is `atMost`.
- An amount counts whenever its definition holds, whether or not the player has the condition in their list. Colonists dress for the cold in a colony with no outfits.
- What went on for a condition with an amount is never "for another time". It stays on when the moment is over.

## The player's setup

- A new condition goes at the bottom, above any that always hold.
- A condition only one colonist has counts before all the colony's.
- Setting a colonist's outfits for a condition to what the colony has is the same as having no difference. No outfits at all is a difference: they opt out.
- Assigning an outfit puts the slots it names back on Auto for the outfit to fill. A slot ticked by hand afterwards comes first.

Deleting an outfit:

| What referred to it | Becomes |
|---|---|
| a condition | stays, without that outfit, even if it now triggers nothing |
| a colonist assigned it | on Auto |
| a colonist's change to a condition | loses that outfit; if it was the only one, they do as the colony does |

Deleting a condition drops every colonist's changes to it. A condition whose definition is gone, with its mod, never holds.
