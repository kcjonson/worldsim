# 2026-12-23 - A garment's material decides its colour

## Summary

A garment is made of something now: a shirt is Rust Linen or Reed Cloth, boots are Leather, a helmet is Steel. The material gives the garment its colour and part of its name. Coats and jackets come in three cloths each, and each colonist owns what they have on.

## Details

### Materials

An item's `<color>` has a name as well as a value, and a garment names the item group it can be made of (`materialGroup`). Its `main` colour is always the material's; every other colour is a shade of main or fixed. A new cloth is one XML file, and every cloth garment can be made of it.

There are fifteen cloths a crew brings, taken from the colours the dye lists and the garment definitions had, and Leather, Steel, and Canvas for boots, armour, and packs. An item's colour is written once: the script that draws the item is given it as its `color` parameter. Nothing makes them, and no category or carryable is on them, so storage lists none.

### No colour is stored

`assets::garmentColors` works a garment's colours out from its definition and its material wherever a look is made. The `GarmentColors` component is deleted, and so are the wardrobe's `<dye>`, with its shade factor, and the colour overrides of an outfit's `<wear>`. An outfit names a material instead, and the wardrobe lists the materials each garment may be made of on somebody new. Every `<materials>` row is drawn from, whether or not it has a choice. The same seed still gives the same body, outfit, shirt, and trousers; hair is rolled after them, so it is somebody else's.

Shades differ from the old fixed colours by a step or two in 255. Three are a visible change if looked for: shoes and boots are one leather brown where they were two, and the shirts of the Traveller and Guard have a slightly darker trim.

### Names

Everywhere a garment is listed it reads as a tool does, "Long Coat, Brown Wool (Ada's)". The Storage panel has a row for each cloth a garment is there in.

### Validation

A material is an item in a garment's group with a `<color>`. A group with none, and an outfit or wardrobe that names something else, are errors. An item of the group with no colour, and two materials of a group with one colour name, are warnings. A garment with no material is drawn magenta and logged. An outfit's colour has to be the name of some item's.

### Dev verbs

`wear` takes `garment=` and `madeOf=`; `give` refuses a material of the wrong group and picks the usual one when none is named.

## Related Documentation

- `docs/public/data/garments.md` ("What it is made of")
- `docs/public/data/figures.md` ("wardrobe")
- `docs/technical/physical-stack-inventory.md` ("Worn")
- `docs/testing/scenarios/47-what-a-garment-is-made-of.md`

## Next Steps

Recipes that take any cloth, and pass it on to what they make (WOR-1617 "Recipes that take any item of a group, such as any cloth"). Until then a garment that a recipe makes has no material, and the recipe loads with a warning; none in the game makes one.
