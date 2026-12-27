# Scenario 53: Equipped tab

**Status:** ready  
**Last verified:** 2026-12-26, every step (Debug); 2026-12-25 on the round planet (RelWithDebInfo), steps 1 to 8. By injected input, the look read from screenshots

A colonist's details show them in what they have on, with the twelve clothing slots on either side and the selected one in a sidebar ([Clothing screens](../../design/game-systems/colonists/clothing/screens.md#colonist-details-equipped-tab)).

---

## Steps

Launch `world-sim --scene=game --background --no-settings` (RelWithDebInfo); the dev server is on 127.0.0.1:8081 (in a worktree, your own `--http-port`). `/api/dev/time?speed=0`. X,Y is dry open ground beside the first colonist, Bob. A colonist's details are the eye button in the panel that opens when they're selected. `/api/ui/lint` counts 0 on the tab after every step, and nothing on it moves or changes size in any of them.

1. `/api/dev/colonist?at=<X+4>,Y&n=1&name=Ana`, `/api/dev/wear?colonist=<Ana>&outfit=Traveller`, and open Ana's details on Equipped: she stands in the middle in those clothes, all of her. On the left are Head, Eyes, Face, Neck, Hands, and Belt, on the right Tops, Midlayer, Outerwear, Bottoms, Footwear, and Underwear, each with the garment in it and its cloth, or Nothing, and Auto. Tops is selected. Outfit reads Auto and can't be opened. Her backpack is only on the Inventory tab.
2. Press Outerwear, then Only these: the tree opens under it with Nothing and All outerwear ticked, and the box reads "All outerwear, Nothing". Untick Coats: All outerwear has a dash, and the box reads "Jackets, Nothing". The caret beside Coats opens it on Long Coat, unticked. Tick Long Coat, the only one: Coats and All outerwear are ticked again, with no dash. Untick Coats.
3. Untick Nothing and Jackets: the box reads Auto, and the tree stays with nothing ticked. Tick Jackets: the box reads "Jackets". Press Tops and Outerwear again: Jackets is still ticked. Press Auto: the tree goes.
4. `/api/dev/outfit?name=Winter&slot=Outerwear&types=Coats` and `/api/dev/outfit?name=Winter&slot=Head&types=All`: Outfit can be opened. Choose Winter: Head and Outerwear read Winter and the rest Auto. The outfit's list is as tall as its two names; with forty more outfits it runs down to the window's bottom and scrolls. Outerwear offers "Winter: Coats" in place of Auto. Only these takes it off the outfit, and "Winter: Coats" puts it back. An outfit with a name of forty letters ends in "..." in the field, the list, and the sidebar, and the pointer resting on the field or the sidebar's choice shows it whole.
5. `/api/dev/wear?colonist=<Ana>&garment=PaddedJacket&madeOf=MaterialTwo`: the box and the sidebar say so at once, and the figure has it on. A name that doesn't fit its box ends in "...", and the sidebar has it whole.
6. Copy to...: Bob and the others are listed and Copy is off. Tick Bob, Copy. In Bob's details Outfit reads Winter. Press "Bob's conditions": the [Conditions screen](./54-conditions-screen.md) opens on Bob, and closing it leaves his details as they were.
7. Tab goes to the outfit, each column of slots, the sidebar's choices, the tree, and the two buttons at the bottom, and the arrows go along each. In the tree right opens a branch, left folds it, and Enter ticks. Every ring is whole.
8. Interface size 120% in Settings, the largest, then a 1280 by 720 window at 120% and at 100%: every slot, the sidebar, and the two buttons at the bottom can be reached, and nothing is cut off.
