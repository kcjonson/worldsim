# 2026-12-23 - Colonists choose their clothes

## Summary

Colonists look at what they have on when something changes, choose by the outfit rules, and go and change. Until now the rules answered nobody and only the dev verb `dress` made anyone change. There are no screens: three dev verbs set outfits and conditions up, and a state view says who chose what and why.

## Details

### When

`AIDecisionSystem::chooseClothes` (`libs/sim/ecs/systems/ClothesChoosing.cpp`) runs as a colonist is about to begin something, and puts them to the rule only for a new reason: a setup that changed, a condition that started or stopped, a stretch of work, bed, morning, or a garment gone. `ChosenClothes` keeps what was asked last, so the comparison is all a colonist costs in between. With nothing set up and everyday clothes on, the rule isn't asked at all.

### A stretch of work

The game adds up the work of that kind the colonist knows of near them, at an untrained pace. Four hours of it within 50 m is a stretch. A tree is three. It is then held until the last of it is done, or the last tree of a stand would send them to change back. The numbers are data, on `<changeClothes>`.

### Nobody turns back

A garment that proves out of reach is given up until something else gives a reason. One they are on their way to counts as in reach however far they have walked from the spot they chose at. A garment in somebody's list of steps is offered to nobody else.

Goods put down reach the ground a moment after they leave a colonist. Somebody told to wear a coat could look in that moment, find it nowhere, and never look again, so a told garment that is nowhere counts as one to look for again.

### Bed

A step can be marked `beforeBed`. It is offered on the rung of the sleep and ahead of it, only when that sleep is what they would do next, so it never jumps ahead of a meal. The first version chose for bed as soon as tiredness ranked first, in the middle of felling a tree, and by the end of the tree they were too tired to change. It now waits until they would really set off. In the morning the day's clothes are chosen after the pack is back on, which saves putting the work gloves away and fetching them again.

### Letting go

A garment that a new one makes useless is shared again. The check is strict, and `Owner::given` says what the player handed out, which is never let go. The dev verb `owner` and the owner menu on a selected thing set it, through `giveTo`.

### One type for a reason

`UniqueItem::putOnFor` was a string beside the rules' `PutOnFor`. They are one type now, in `libs/sim/outfits/PutOnFor.h`.

### Decisions

- A stretch is 4 hours of work within 50 m, over after 1 idle hour. Two trees are one and a single tree isn't.
- "About as warm", for letting a garment go, is within 15%.
- A garment taken off for somebody else is left on the ground where its wearer stands. Carrying it to them would be a job of its own.
- They change for bed only if sleep asks for something else than being up does, so with no such condition a night costs no changes.
- New shoes being made is no reason for somebody barefoot to look again. They look on waking, or when something else gives a reason.

## Related Documentation

- `docs/technical/outfits.md` ("When they choose")
- `docs/technical/queries-and-chains.md` ("Changing clothes")
- `docs/design/game-systems/colonists/clothing/dressing.md` ("Build notes")
- `docs/testing/scenarios/55-colonists-choose-clothes.md`

## Next Steps

Too cold and too hot wait for an air temperature. The screens for outfits and conditions are their own work.
