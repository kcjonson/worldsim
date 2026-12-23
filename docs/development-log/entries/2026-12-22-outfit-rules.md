# 2026-12-22 - Outfits: the rules that work out what someone should wear

## Summary

Given an outfit, one colonist's own changes, what they're doing, what they have on, and the garments the colony knows of, the game can now say what they should wear, what comes off, and why each spot is as it is. Nothing asks yet: fetching and changing clothes, and the outfits screen, come next.

## Details

- `libs/sim/outfits` holds the data, the colony's outfits and who follows them, the reader, and the resolver. All of it is plain data and pure functions, with no ECS.
- `assets/config/outfits/outfits.xml` holds the Everyday outfit and the four distances that weigh a garment.
- What a colonist's clothes have been through (what a set had them put on, what made way for it, what each entry had last) is kept apart from what they wear, since "comes off when its set stops" and "goes back on" can't be read from the clothes alone.
- Every worked example in the clothing spec is a test. Another runs a thousand random colonies through switched and deleted outfits, garments that vanish, and changes broken off halfway, and checks that doing what an answer says leaves nothing more to do.
- The reviews found that a garment stayed tied to the set that put it on: people walked home barefoot when their shoes were far off, and clothes came off when an outfit was switched. A garment is now done with only when its set is over and nothing that applies would accept it, and even then it stays where the spot would be bare.

## Related Documentation

- `docs/technical/outfits.md`
- `docs/design/game-systems/colonists/clothing.md` ("Outfits", "Choosing and changing")
- `docs/design/game-systems/colonists/ownership.md` ("Letting go")

## Next Steps

- Load the file with the rest of the config, and keep `ColonyOutfits` and each colonist's `Dressing` in the game.
- Fill in the garments and the activity, and act on the steps.
