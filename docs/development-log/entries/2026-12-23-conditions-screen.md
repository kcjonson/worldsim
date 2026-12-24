# 2026-12-23 - The Conditions screen

## Summary

A screen for what sets off a change of clothes, for the whole colony or one colonist. This is WOR-1645, "Build the Conditions screen, for the colony and for one colonist". It opens from the bottom bar, beside Work, and on one colonist from the Equipped tab of their details.

## Details

- A row is a condition: its place in the order, what it says ("Colonist is felling trees"), and the outfits it triggers. Rows are dragged by a handle, with the pointer or the keys.
- Pressing the outfits opens the colony's outfits as checked items, with New outfit under them. Pressing what a condition says sets its work or its hours.
- Add condition lists every condition by group, folded, with a search. The list comes from the definitions in `assets/config/outfits/conditions` and the work table's rows, so a new definition is in it with nothing to add in code. `{work}` and `{hours}` in a label are filled in, and a work row has the words for it in `doing`.
- A colonist's list is the colony's in the colony's order, with what differs outlined. Undo puts one row back, Same as everyone all of them, and Copy to... gives their slots and conditions to others.
- `ConditionsModel` holds the rules with nothing drawn, and writes to the world's `ColonyOutfits`. `ConditionsDialog` shows it, with its parts in `dialogs/conditions`.
- A dragged row held at the list's edge scrolls it. The row is still the list's child and would go with it, so the dialog moves it back under the pointer by what has scrolled.
- `CopyClothingMenu` is the one the Equipped tab uses too.
- It turned up two faults in Sitka, fixed in v0.3.1: a dialog opened from a row of a scrolling list couldn't be pressed, since the list's scrollbar was over it in the hit test, and moving through a menu opened there scrolled the list.
- `cutSelectLabel` cuts a name to the room a `Select` has for it, for the list in the corner and the outfit on the Equipped tab.

## Related Documentation

- [Clothing screens](../../design/game-systems/colonists/clothing/screens.md)
- [Conditions](../../design/game-systems/colonists/clothing/conditions.md)
- [Outfits](../../technical/outfits.md)
- [Scenario 54](../../testing/scenarios/54-conditions-screen.md)

## Next Steps

An outfit made here has only a name until the Outfits screen (WOR-1605) can say what is in it.
