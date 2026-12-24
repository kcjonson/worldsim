# 2026-12-23 - Clothing slots and the tree of garment types

## Summary

A garment says which of twelve clothing slots it is worn in, and two garments clash only when they share one. That replaces places crossed with layers. This is WOR-1643, "Twelve clothing slots and a tree of garment types, in place of places and layers". A garment also says its type, and each slot has a tree of types built from the garments loaded. The unused outfit rules are gone.

## Details

- `wornIn`, `onBack`, `armour`, and `type` replace `places`, `layer`, and `kind` on `<garment>`. The loader's messages name the file.
- `ClothingSlot` is written in the order clothes lie, from the body outward, so one enum is both the slots and the drawing order. A garment in several slots lies at the first it names.
- The Armour layer did two jobs. The order is now the slot's, and coming off to sleep is `armour="true"`.
- `assets::garmentTypes` builds a slot's tree. A garment's `type` is the path of its branches, and a branch is nothing but a name some garment gives, so a mod adds one by using it.
- The Breastplate is a midlayer, so a coat goes over it. Its pauldrons are balls sized over whatever the arm wears, which would have come through the sleeve; a cap covered at the joint by an outer garment is now left out. A shell is left out the same way, so a coat hides a belt's marks.
- `libs/sim/outfits`, `assets/config/outfits`, and their design doc are deleted. Nothing in the game read them, and WOR-1644, "Rework the outfit rules: plain outfits, conditions that trigger them, and choosing by weight", writes new ones.

## Related Documentation

- [Clothing slots](../../design/game-systems/colonists/clothing/slots.md)
- [Garments](../../public/data/garments.md)
- [Skeleton figures](../../technical/rendering/skeleton-figures.md), 4.7 and 4.8
