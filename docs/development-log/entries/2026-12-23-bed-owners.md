# 2026-12-23 - Beds have owners, or are set communal

## Summary

A colonist with no bed owns the shared one they fall asleep in, and goes back to it every night, past nearer ones. Nobody sleeps in somebody else's. The player gives a bed to a colonist, shares it, or sets it communal from its panel, and a communal bed never gets an owner.

## Details

### One path for owners

A bed uses the `Owner` component tools and garments have, and everything goes through `setOwner`. A colonist has one bed, so being given a second lets go of the first. `Communal` is a tag on the bed that only the player sets. Setting it takes the bed from its owner, and giving or sharing the bed ends it. A bed keeps its owner in its crate, and is shared when its owner dies or leaves, in their arms or not.

### Coming to own one

It happens as the sleep starts, not on the walk there. The use claim a sleeper already holds on the bed keeps two colonists from both getting it. No XML names it: it follows from an `asleep` action done on a bed.

### Whose bed to sleep in

`sleeping.xml` weighs the colonist's own bed as worth 200 m more walk than an equal shared one. If they can't get to their own, they use a shared or communal bed, or the ground, and still own the one they had. The evaluator passes over somebody else's bed for any step that names a `use` claim. Soiling somebody's bed (`mood.md`) names none, so that behavior will still find it. In a low mood a colonist sleeping in takes their own bed nearly every time when it's within that behavior's 50 m.

The owner is told where the bed is when they're given it and when it's set up somewhere new. Otherwise a bed given to somebody who had never walked past it would never be slept in.

A bed given away while somebody walks to it, or while they lay their gear by beside it, is left alone, and they look for another. One given away while somebody sleeps in it is the new owner's at once, but the sleeper isn't woken, and sleeping in, they have the lie-in too.

### The ground is never somebody's bed

A colonist turned away from the only Sleeping Spot is standing on it, and it's flat, so the fallback to the ground where they stand would put them in it after all, with its owner on top. The query settles it for every behavior that falls back to the ground to sleep: standing on a bed they may not use, theirs is the nearest free ground beside it, on their side of any wall. That holds for a shared or communal bed somebody else is asleep in as well.

### The player's side

A bed's panel has the Owner row, with Communal added to its choices, in its crate or out of it. The dev `owner` verb takes `communal=1`, and `what=placement` gives a bed's `owner` and `communal`.

## Related Documentation

- `docs/design/game-systems/colonists/ownership.md`
- `docs/technical/physical-stack-inventory.md` ("Beds")
- `docs/technical/queries-and-chains.md` ("The human behaviors")
- `docs/testing/scenarios/22-colonists-sleep.md`, from step 68

## Next Steps

- WOR-1588 "Personal storage: a container given to someone, and where their things go"
