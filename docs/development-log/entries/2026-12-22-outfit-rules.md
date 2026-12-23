# 2026-12-22 - Outfits: the rules that work out what someone should wear

## Summary

Given an outfit, one colonist's own changes, what they're doing, what they have on, and the garments the colony knows of, the game can now say what they should wear, what comes off, and why each spot is as it is. Nothing asks yet: fetching and changing clothes, and the outfits screen, come next.

## Details

- `libs/sim/outfits` holds the data, the colony's outfits and who follows them, the reader, and the resolver. All of it is plain data and pure functions, with no ECS.
- `assets/config/outfits/outfits.xml` holds the Everyday outfit and the four distances that weigh a garment.
- What a garment is to someone (theirs or a set's, on or off) is kept apart from what they wear, since "comes off when its set stops" and "goes back on" can't be read from the clothes alone. It started as two lists, one for each, and nothing said what they meant together; five bugs came of that before the states were written down as a table. There's one list now, and the random test holds it to the table.
- Every worked example in the clothing spec is a test. Another runs 1,500 random colonies through switched and deleted outfits, garments that change hands or vanish, and changes broken off halfway, and checks that every garment goes by the table and that doing what an answer says leaves nothing more to do.

## Related Documentation

- `docs/technical/outfits.md`
- `docs/design/game-systems/colonists/clothing/README.md` ("Outfits", "Choosing and changing")
- `docs/design/game-systems/colonists/ownership.md` ("Letting go")

## Next Steps

- Load the file with the rest of the config, and keep `ColonyOutfits` and each colonist's `Dressing` in the game.
- Fill in the garments and the activity, and act on the steps.
