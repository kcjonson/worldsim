# Scenario 59: Outfits screen

**Status:** ready  
**Last verified:** 2026-12-26, every step (Debug), by injected input, the look read from screenshots; steps 1, 2, 8, and 10 again through the Outfits button (RelWithDebInfo), with nobody selected

The colony's outfits: made, named, ticked slot by slot, copied, and deleted ([Outfits](../../design/game-systems/colonists/clothing/screens.md#outfits)). It opens from Outfits in the bottom bar, next to Conditions.

---

## Steps

Launch `world-sim --scene=game --background --no-settings` (RelWithDebInfo); the dev server is on 127.0.0.1:8081 (in a worktree, your own `--http-port`). `/api/dev/time?speed=0`. `/api/ui/lint` counts 0 after every step. An outfit in the list is `outfit_<number>` in `/api/ui/tree`, a slot `slot_<name>` with its `value`, and a box of the tree `type_<name>_box`.

1. Press Outfits, beside Conditions in the bottom bar: a dialog named Outfits, with "No outfits", New outfit under that, and nothing else.
2. Press New outfit: "New outfit" is in the list and open, twelve slots with a dash in each, and a grey dummy with no face and nothing on. Type "Logging" and press Enter: the list says Logging.
3. Press Footwear: the sidebar has its tree, Nothing first. Check Boots: the slot says Boots, and the dummy has them on.
4. Press Outerwear and check Jackets: the dummy wears one. Check Nothing too: "Jackets, Nothing". Uncheck Jackets: "Nothing", and the dummy has no jacket. Uncheck Nothing: a dash. Check Jackets again.
5. Press Copy: "Logging copy" is open with the same slots. Type "logging": the field's edge is red. Press a slot: it is "Logging copy" again.
6. Press the name, Ctrl+A, type "Hauling", and press Logging in the list, sending the pointer `down` and `up` in separate requests: Logging opens on the first try, and both are there, by name. Press Hauling, and uncheck Boots in Footwear: Logging still has them.
7. Press Delete: Hauling is gone, and Logging is open.
8. Escape, then press Outfits again: Logging is as it was. Tab goes through the list, New outfit, the name, Copy, Delete, the two columns of slots, and the tree. Up and Down go along a column and the tree.
9. `/api/dev/outfit?name=Outfit <n>` for 1 to 40, and open the screen again: the dialog is inside the window, the list scrolls with New outfit under it, and a new outfit is in view as it is made.
10. At 1280 by 720, and at an interface size of 120%: nothing is cut off or on top of anything else.
11. Give a condition Logging (Conditions in the bottom bar) and assign it to Bob (his details, Equipped). Delete it: the condition says "No outfit", and Bob is on Auto.
12. Exit the game (`/api/control?action=exit`).
