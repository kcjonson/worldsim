# 2026-12-23 - Recipes that take any one cloth

## Summary

A recipe input can name an item group, so one Shirt recipe takes four of any cloth. The craft settles on one cloth, brings the rest of the same, and the garment is made of it. An order can name the cloth. No shipped recipe uses it yet; the tailoring bench will.

## Details

### One path for things and groups

`RecipeRegistry` resolves `thing=` and `group=` to the same list of items (`RecipeInput::items`). A named item is a group of one, so the goals, the claims, the craft, and the UI ask what will do and never which kind of input it was. The groups are the ones a garment's `materialGroup` names, and only their materials that can be carried count. An unknown group, a group with nothing to carry, two groups in one recipe, and a garment made from no material of its group are load errors.

### Settling

The job holds the choice (`CraftingJob::settledMaterial`), so an interrupted craft comes back to its cloth. `CraftMaterials::enough` decides which cloths a job may settle on: what the colony has and somebody can get to has to cover this unit and everything already promised of it. The first cloth somebody sets out for settles it and is struck off the other stations' lists at once, which is what keeps two crafters from splitting cloth there is enough of once.

### Letting go

A settled cloth can run out: somebody takes it, or it is given an owner. The job lets it go, its work starts over, and it settles on another or waits. When the rest is there and only out of reach, it lets go for a cloth that will do and otherwise keeps what it has, or the same cloth would go in and out as the way comes and goes. The station then puts out what it holds. The architecture doc said a station never needs to give anything back, which was true while every input was one named item; it now says when one does. The same rule empties a station whose job is cancelled, which used to keep the goods.

### What the player sees

The crafting dialog has a Select for the cloth where there is more than one to choose. "Any Cloth" reads `[too few]` when there is some and not enough of any, and the order "Blocked: not enough of one cloth".

### Unlocking

A colonist who knows any cloth knows that input, and a second cloth unlocks nothing new.

## Related Documentation

- `docs/technical/crafting-provisioning-architecture.md` ("Recipes with a choice of material")
- `docs/public/data/garments.md` ("What it is made of")
- `docs/testing/scenarios/56-sew-from-any-cloth.md`

## Next Steps

The tailoring bench and its recipes (WOR-1609).
