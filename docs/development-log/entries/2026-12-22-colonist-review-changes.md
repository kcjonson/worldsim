# 2026-12-22 - Skeleton colonists: six changes from the review

## Summary

Six choices from the review of the skeleton colonists. A colonist puts down what fills his arms before he sleeps, each mood walks its own way, a thought that delights him has him joyful for a moment, the mood band itself holds at its edges, bald heads and crests are rarer, and armor comes off to sleep.

## Details

### What he carries is put down as he falls asleep

Before, the sim kept a crate or a two-hand armful in a sleeper's hands and the drawing showed it beside him. Now `ActionSystem::setDownForSleep` runs as an asleep action starts, in a bed or on the ground, exhaustion included. A packaged thing goes down by the rule every set-down follows (`setDownPackage`, `SetDown.h`, which the decision system uses too), and an armful through `storeOrDrop`. The record of the armful's delivery goes with it; the furniture's placement is offered again. What one hand holds, the belt, and the pack stay.

A sleeper is something a drop keeps off, where he is drawn: on open ground, on a Sleeping Spot, or in a bed. That pushes a pile further from where it was dropped, so a pile now follows the rule a crate did. Both go through `PlacementSystem` (`dropPiles` and `crateSetDownSpot`), which survey the same ground, stay on the dropper's side of a built wall, and keep the whole footprint off walls, sites, and furniture while there is room. With no free floor in a room the thing lies on top of something in it, not beyond the wall. Topping up a pile keeps to that side too, and when no spot on the wide rings is clear, `resourcePileDrops` tries rings a quarter as far apart before its last resort: in a 3 m room with a sleeper in it, the wide rings step over the free ground and the load went through the wall. The drawing's branch for a thing beside a sleeper is gone. A seated carrier, a figure with no `carry` and `hold`, and a mesh not built yet still draw it on the ground before him.

### Moods have walks

A `<posture>` may name a `walk`, a clip played whole in place of `walk`: tired `trudge`, upset `stomp`, hurt `limp`, joyful `bounce`. The limp throws the trunk over the good leg (the `sway` channel, which leaves the legs alone), since its crossed arms are not seen from behind. Content keeps `walk`. The speed a colonist walks at is as before, so each clip's stride is the ground its planted foot covers, and the test that held `walk` and `carry` to that now holds every clip with a stride, both feet. A change of mood mid stride keeps its place in the cycle.

A lean laid over a clip used to swing the legs with the trunk, since a limb hangs from the spine's line, and so slid a planted foot. `layPosture` now gives the legs back what the lean changed. It matters for a carrier, who keeps `carry`.

### A moment of joy

A `<postures>` row can wait on a `feeling` a thought gave `withinGameMinutes` ago. One row of `Human.xml` makes a `delighted` thought thirty game minutes of `joyful`, under sleep, an episode, and a collapsing mood.

### The band holds in the sim

`mood.xml`'s `<Bands edgeHold>` is how far past a band's edge mood goes before `Mood::band` follows. The panel, toasts, dev views, and posture read that one band, and the posture's own copy of it is deleted. Low-mood episodes roll on the mood number and are untouched.

### Hair and armor

Bald is about 1 in 15 and the crest about 1 in 20; the other five styles share the rest evenly. A garment with `armor="true"` (the Helmet and the Breastplate) is not worn in a lying clip.

## Known defects

- A pose change is still instant: a mood that changes mid stride jumps to the other walk at the same point of the cycle.
- Over a load in the arms, work, and a seat a mood is still the lean, head, and face only.

## Related Documentation

- [Skeleton figures](../../technical/rendering/skeleton-figures.md), sections 4.5, 4.9 to 4.11, and 5.9
- [Mood](../../design/game-systems/colonists/mood.md), [Thoughts](../../design/game-systems/colonists/thoughts.md), and [Task chains](../../design/game-systems/colonists/task-chains.md)
- [Figure data](../../public/data/figures.md)
