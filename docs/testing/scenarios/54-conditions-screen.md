# Scenario 54: Conditions screen

**Status:** ready  
**Last verified:** 2026-12-25 on the round planet (RelWithDebInfo), steps 1 to 16, by injected input, the look read from screenshots  

The conditions that set off a change of clothes, for the whole colony and for one colonist ([Conditions](../../design/game-systems/colonists/clothing/screens.md#conditions)).

---

## Steps

Launch `world-sim --scene=game --background --no-settings`; the dev server is on 127.0.0.1:8081 (in a worktree, your own `--http-port`). `/api/dev/time?speed=0`. X,Y is dry open ground beside the first colonist, Bob: `/api/dev/colonist?at=<X+4>,Y&n=1&name=Ana`. `/api/ui/lint` counts 0 after every step. A row is `condition_<number>` in `/api/ui/tree`, with its `place`, `statement`, `outfits`, and `difference`. Injected drags need a `move` between the `down` and the `up`.

1. Press Conditions, beside Work in the bottom bar: a dialog named Conditions, Everyone in its corner, "No conditions", and Add condition under that.
2. Add condition: Body, Work, Time, and Always, with the kinds of work folded. Press "Colonist is asleep": the list closes and it is row 1, with "No outfit".
3. Add condition, type "fell": only "Colonist is felling trees" and what it is under. Type "work" instead: everything in Work, unfolded. Escape empties the search, and a second Escape closes the list. Add it again by the search. Then "Colonist is doing construction", "Between two hours", and "Always". Five rows, Always last, the hours "Between 22:00 and 06:00".
4. Add condition once more: what is in the list already is dimmed with a check, and pressing it does nothing. "Between two hours" isn't dimmed. Tab into the list, Down to the arrow beside "Colonist is doing construction", Right: the work under it, which Down reaches. Escape.
5. Press "No outfit" on row 1, New outfit, type "Nightclothes", Make: it is checked in the menu and on the row, and the menu is still open. New outfit, "nightclothes": Make can't be pressed. Name it "Bathrobe" and press Enter: the row has both, by name. One named with 28 of W is cut with "..." in the menu and on the row. Press outside the menu: it closes, and the dialog doesn't.
6. Row 2: make "Logging Gear". Row 3: check Logging Gear in the list. Uncheck it: "No outfit" again.
7. Press "Between 22:00 and 06:00": a slider each for From and To. Drag From to 06:00: To gives way by an hour, so the two are never the same. Escape closes only the menu.
8. Press "Colonist is doing construction": a list of the kinds of work alone. Unfold crafting with its arrow and pick one under it: the row says it.
9. Drag row 1 by its handle to under row 3: a line marks where it will go, and it does, with the numbers in order. Tab to a handle, Enter, Down twice, Enter: the same with the keys. Let a row go just under the last one: it is last. Just above the first: it is first. Well below the last: it goes back.
10. Take a row away with its x.
11. Pick Ana in the corner: the same rows, none with a handle or an x, and Copy to... and Same as everyone at the foot, the second dimmed. The dialog is the size it was.
12. Uncheck an outfit on one of her rows: a bright outline and Undo. Add condition, "Between two hours": a row of her own at the top, outlined, with a handle and an x. Pick Everyone: neither is there.
13. Pick Ana, Copy to..., Bob, Copy. Pick Bob: he has both. On his, Undo puts that row back, and Same as everyone takes the other away and is dimmed.
14. Make 14 more conditions of two hours for Everyone: the rows scroll, a new one is in view as it is added, and Add condition stays under them. Drag a row to the list's bottom edge and hold it: the list scrolls, and the row stays under the pointer.
15. At 1280 by 720, and at an interface size of 120%: the dialog is inside the window, nothing is cut off or on top of anything else, and lint is 0 with each menu open.
16. `/api/dev/colonist?at=<X+4>,Y&n=30&name=Wilhelmina Bartholomew-Maximilian Featherstonehaugh`: the list in the corner scrolls inside the window, and their names are cut with "...". Pick one: the pointer resting on the list shows the name whole.
