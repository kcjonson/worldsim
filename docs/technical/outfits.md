# Outfits: what someone should wear

**Status:** the rules are built (`libs/sim/outfits`). Nothing in the game asks them yet: walking to a garment, putting it on, and the outfits screen come after.

What the player asks for and why is [Clothing](../design/game-systems/colonists/clothing.md#outfits), and whose clothes may be used is [Ownership](../design/game-systems/colonists/ownership.md). This page is how the answer is worked out.

## The pieces

| File | Holds |
|---|---|
| `Outfit.h` | The data: spots, entries, conditions, sets, outfits |
| `ColonyOutfits.h` | The colony's outfits, who follows which, and what each colonist has changed. Every edit goes through it. |
| `OutfitLoader.h` | Reads `assets/config/outfits` |
| `OutfitResolver.h` | `resolve`: one question in, one answer out, nothing changed |

A **spot** is a place on a layer. The back and the belt have no layer. An **entry** says what goes in one spot:

- `WearNothing`: bare
- `WearAnyOf`: one or more choices, any of which will do. A choice can ask for a kind, a garment, a material, and a colour, and what it leaves out isn't asked. With nothing asked it's anything that covers the spot. "Any coat, in wool" is a kind and a material.
- `WearThisOne`: one exact garment, by entity id. Only a colonist's own change can hold one, and only one colonist can name it. `ColonyOutfits` refuses a second while the first follows that outfit; if they follow another, their change gives way and is dropped.

An entry is worn always, as needed, or only if it's to hand, which is how the Everyday set asks for underwear.

A colonist's own change is for one spot of one set. It replaces the entry there, or says to leave the spot as it is. Changes wait while the colonist follows another outfit, and go when their set is deleted. When a garment no longer exists, call `ColonyOutfits::garmentGone`: a change that named it is dropped, and the outfit's own entry applies again.

## Conditions

`Condition` is always, doing work of a row, or sleeping. `holds` answers it from `Circumstances`, which the caller fills in: the ids of the work table's row for the current activity and of every row above it, so a set for Gathering applies to Fell trees. Until the table's rows are in the game, that's the one work category.

A new condition is an alternative in `Condition`, what it reads in `Circumstances`, and its case in `holds` and in the loader. The build fails until `holds` has it. The resolver doesn't change. Air temperature's give at the edge belongs to whoever fills in `Circumstances`.

Whether a stretch of work is long enough to change for is also the caller's: it names the activity only once it is.

## Working it out

1. Asleep, the Armour layer and the back are bare, whatever any set says.
2. Take the sets whose conditions hold, top first. In each, entries that say nothing or this one go first, then the rest, each in the order of the spots (head, face, neck, body, hands, legs, feet, and inner layers before outer). An entry gets nothing where its spot is taken.
3. An entry takes the garment they have on if it'll do. Otherwise it takes the cheapest within reach that has room beside what's chosen, or passes the spot down to the next set that names it.
4. After an only set, the sets below it are asked only for spots already named.
5. What they have on and nobody chose stays, unless it clashes with what was chosen, covers a spot that's to be bare, isn't theirs to wear, is left out of an only set, or is done with. A garment is done with when the set that had them put it on has stopped applying and no set that applies would accept it.
6. What came off earlier to make way for something goes back on where there's room. It's fetched from no further than the entry for its spot allows, so underwear off for the night is still no trip.
7. A garment that's done with stays on, or goes back on, where a set that applies still wants something for a spot it covers and nothing else has it. An as-needed entry isn't wanting. So boots worn for the trees stay on until the shoes are in reach.

A garment that comes off because another takes its spot comes off in the same step, done with or not.

What clashes, and what comes off for what, is `assets::clashingPlace` and `assets::putOn`, the rules the figure is dressed by.

### Which garment

Cost is in metres: the distance, plus `ownWorth` if the garment is shared, plus `changeWorth` if it isn't the one this entry had last. The lowest wins, then the lowest id, so ties come out the same every time. Nothing further than `farthest` counts, whoever owns it. These numbers are in the config file.

What they have on always wins, so nobody swaps between equals. Quality and warmth will need a margin there.

A garment someone else owns or has on is never picked, nor a shared one another colonist's version asks for by name. Asking by name for a garment someone else owns gets nothing: it stays theirs. A distance that isn't a number counts as out of reach.

### Worn as needed

With no air temperature, an as-needed entry takes what's already on and sends nobody for anything. The reason is `NotNeeded` when there was something they could have worn. When temperature arrives, step 3 is where it decides.

### What a colonist's clothes have been through

`Dressing` is kept with each colonist, since what they have on can't show it:

- the garment each entry had last, which they'd sooner have again and which is let go when another takes its entry
- which set had them put a garment on, so it can come off when that set stops. Once the set isn't one of theirs, because it was deleted or they follow another outfit, that's forgotten and the garment is simply theirs
- what came off to make way, so it can go back on

Call `settle` with each new answer and `taken` with each step as it's done. Steps are single garments, so a colonist called away halfway goes as they are, and the next answer carries on from there.

A garment is let go (`Step::letsGo`) when another is put on for the entry it filled last. It isn't when some entry of theirs asks for it by name, or when it would still have done and only had no room, since then it's off just while another set applies.

## Asking again

Never ask each tick. An answer carries a `Stamp`: the revision of the outfits, a count of changes to garments, the sets that apply, whether they're asleep, and what they have on. `stampOf` makes a fresh one without looking at a garment, and `stillGood` compares the two.

Distance isn't in the stamp. Walking is no reason to change, but it can bring a missing garment within reach, so an answer also says how far they'd have to walk before that could happen (`outOfReachBy`), and `stillGood` takes the metres walked. With nothing missing it's infinite.

The caller's side of it: raise the count when a garment is made, moved, given, or gone, and give the resolver only garments the colony knows of.

## Reasons

Each spot and each entry of an applying set has a `Reason`: why, and the set, garment, colonist, distance, and count that go with it. The ui makes the sentence.

| Sentence | Reason |
|---|---|
| Wearing Work Gloves for Fell trees | `Fills`, the garment, the set |
| Covered by Nightshirt | `Covered`, the garment |
| No gloves within reach | `OutOfReach`, the nearest one and its distance |
| The only Work Gloves are Dex's | `SomeoneElses`, the garment, its owner, a count of 1 |

An entry that went unfilled keeps its own reason even when a lower set filled the spot. A set that doesn't apply has no reasons; to show them, ask again with its condition made to hold.

## The file

`assets/config/outfits/outfits.xml`, or any `.xml` in that folder or below it. A mod adds an outfit with a file of its own. Everyone starts on the first outfit.

```xml
<Outfits>
  <outfit name="Woodcutters">
    <set when="doing" row="fell_trees">
      <wear place="hands" layer="Over"><any garment="WorkGloves"/></wear>
    </set>
    <set when="sleeping" only="true">
      <wear place="body" layer="Clothes"><any kind="nightshirt"/></wear>
    </set>
    <set when="always">
      <wear place="body" layer="Over" worn="asNeeded">
        <any kind="coat" material="WoolCloth"/>
        <any kind="jacket"/>
      </wear>
      <wear place="legs" layer="Clothes"><nothing/></wear>
    </set>
  </outfit>
</Outfits>
```

- `when` is `always`, `doing` with a `row`, or `sleeping`. `only` is false when left out.
- `worn` is `always` when left out, `asNeeded`, or `ifToHand`.
- `<any>` takes `kind` or `garment`, `material`, and `color`, all optional. Several mean either will do.
- `<choosing>` is given once in the whole folder: `farthest`, `toHand`, `ownWorth`, and `changeWorth`, in metres.

A garment, material, or row that names nothing is an error. A kind has to be written as a garment writes one (`assets::isLowerCaseWords`), but not to match any: Everyday already asks for some no garment has yet. A colour isn't checked against anything, so a misspelt one matches no garment and says nothing. The check comes when materials have named colours.
