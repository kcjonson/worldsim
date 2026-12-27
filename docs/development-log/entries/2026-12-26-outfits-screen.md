# 2026-12-26 - The Outfits screen

## Summary

A screen for the colony's outfits: make, name, copy, and delete them, and tick what is in each, slot by slot. This is WOR-1605, the Outfits screen. Nothing in the game opens it yet, since where from isn't settled; the dev server's `outfits` verb does, and `GameUI::showOutfits` is what a button would call.

## Details

- `OutfitsModel` holds the rules with nothing drawn, and writes to the world's `ColonyOutfits`. `OutfitsDialog` shows it.
- The slots, the sidebar, and the tree are the Equipped tab's own (`scenes/game/ui/clothing`). Its figure moved there too, as `ClothingFigure`, which can also be a dummy: the figure def's own body in grey, with no hair and no face.
- The dummy wears the first garment ticked in each slot, by the tree's order. One that goes in several slots is passed over where another of them asks for something else.
- `OutfitNames` has what an outfit may be called and the order they are listed in, for this screen and the Conditions screen's menu.
- A name is taken on Enter, on leaving the field, and as the dialog closes. One another outfit has, or none, is refused, and the field goes back to the name it has.

## Related Documentation

- [Clothing screens](../../design/game-systems/colonists/clothing/screens.md)
- [Outfits](../../design/game-systems/colonists/clothing/outfits.md)
- [Scenario 59](../../testing/scenarios/59-outfits-screen.md)

## Next Steps

Kevin says where it opens from.
