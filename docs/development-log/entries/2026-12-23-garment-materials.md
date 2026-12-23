# 2026-12-23 - A garment's material decides its colour

## Summary

A garment is made of something now: a shirt is Rust Linen or Reed Cloth, boots are Leather, a helmet is Steel. The material gives the garment its colour and part of its name. A crew lands in the same colours it did, and each colonist owns what they have on.

## Details

### Materials

An item's `<color>` has a name as well as a value, and a garment names the item group it can be made of (`materialGroup`). Its `main` colour is always the material's; every other colour is a shade of main or fixed. A new cloth is one XML file, and every cloth garment can be made of it.

There are fifteen cloths a crew brings, taken from the colours the dye lists and the garment definitions had, and Leather, Steel, and Canvas for boots, armour, and packs. Nothing makes them, and no category or carryable is on them, so storage lists none.

### No colour is stored

`assets::garmentColors` works a garment's colours out from its definition and its material wherever a look is made. The `GarmentColors` component is deleted, and so are the wardrobe's `<dye>`, with its shade factor, and the colour overrides of an outfit's `<wear>`. An outfit names a material instead, and the wardrobe lists the materials each garment may be made of on somebody new. The roll draws in the same order as before, so the same seeds give the same outfits and the same colours.

Shades differ from the old fixed colours by a step or two in 255. Three are a visible change if looked for: shoes and boots are one leather brown where they were two, and the shirts of the Traveller and Guard have a slightly darker trim.

### Names

Everywhere a garment is listed it reads as a tool does, "Long Coat, Brown Wool (Ada's)". The Storage panel has a row for each cloth a garment is there in.

### Validation

A material group nothing is in, a material that is no item or has no colour, and an outfit or wardrobe that names the wrong kind of material are errors. Two materials of a group with one colour name are a warning.

### Dev verbs

`wear` takes `garment=` and `madeOf=`; `give` refuses a material of the wrong group and picks the usual one when none is named.

## Related Documentation

- `docs/public/data/garments.md` ("What it is made of")
- `docs/public/data/figures.md` ("wardrobe")
- `docs/technical/physical-stack-inventory.md` ("Worn")
- `docs/testing/scenarios/47-what-a-garment-is-made-of.md`

## Next Steps

Recipes that take any cloth, and pass it on to what they make (WOR-1617 "Recipes that take any item of a group, such as any cloth"). Until then a garment crafted in play has no material and is drawn undyed.
