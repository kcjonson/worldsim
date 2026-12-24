# 2026-12-23 - Equipped tab: clothing slots and an assigned outfit

## Summary

The Equipped tab of a colonist's details shows them in what they wear with the twelve clothing slots on either side, and the player sets each slot and assigns an outfit there. This is WOR-1606, "Equipped tab (was Gear): the clothing slots, belt included, and an assigned outfit". Colonists don't dress by it yet; that is WOR-1603, "Colonists choose their clothes".

## Details

- `scenes/game/ui/clothing` has the parts the Outfits screen will use too: `ClothingSlotBoxes` (the two columns, with room between them), `ClothingSlotSidebar`, and `ClothingTypeTree`. They take plain data and know nothing of colonists or outfits. `ClothingTypes` turns a slot's ticks into the tree's rows and into words.
- `EquippedModel` puts one colonist's setup from `outfits::ColonyOutfits` in those words, and does what the player does to it. It reads only while the tab is shown: at once when their clothes change or the player acts, and otherwise twice a second. The personnel file used to read their clothes every frame on every tab.
- A slot is said to be set by what counts most there: told to wear one garment, then ticked by hand, then the assigned outfit, then Auto.
- Unticking a slot's last box puts it on Auto, and the tree stays until another slot is selected, so a player can untick everything and then tick one.
- Ticking the last unticked type under a branch ticks the branch, as unticking the last ticked one unticks it. It then takes in types added later too.
- Nothing in the tab moves or changes size with what it shows. A name too long for its slot ends in "..." and is whole in the sidebar.
- "Copy to..." copies the slots, the outfit, and the conditions to the colonists ticked in its list. The list is `CopyClothingMenu`, with the parts above, for the Conditions screen to open too.
- A branch of the tree with only some of it ticked shows a dash, and a list of outfits longer than the room under it scrolls. Both came with sitka v0.3.0 (salal v0.48.0).
- `/api/dev/outfit` makes an outfit and assigns it, since there is no Outfits screen yet.
- The list of what they wear is gone, and with it "Nothing worn".
- There is no button to the colonist's own conditions. It comes with WOR-1645, "Conditions screen".

## Related Documentation

- [Clothing screens](../../design/game-systems/colonists/clothing/screens.md)
- [In-game screen, Equipped tab](../../design/ui/screens/in-game.md#equipped-tab)
- [Outfits](../../technical/outfits.md)
- [Scenario 53](../../testing/scenarios/53-equipped-tab.md)
