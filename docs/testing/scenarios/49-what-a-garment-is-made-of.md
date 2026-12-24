# Scenario 49: What a garment is made of

**Status:** ready  
**Last verified:** 2026-12-23, every step (RelWithDebInfo); steps 3, 4, and 6 again the same day with the Equipped and Inventory tabs, when the long name fitted its row, so nothing was cut; the same three on the Equipped tab's slots, where it is cut

A garment's material gives it its colour and part of its name, and settlers land in cloth they brought ([What it is made of](../../public/data/garments.md#what-it-is-made-of)).

---

## Steps

Launch `world-sim --scene=game --background --no-settings` (RelWithDebInfo); the dev server is on 127.0.0.1:8081 (in a worktree, your own `--http-port`). X,Y is dry open ground beside the first colonist, Bob.

1. `/api/dev/time?speed=0&set=10:00`, then eight times `/api/dev/colonist?at=<x>,Y&n=1&name=Crew<1 to 8>`, 1.3 m apart, and `/api/control?action=camera&x=<middle of the row>&y=Y&zoom=12`. Look there and at `zoom=4`. Pass: of the eight, no more than three have the same colour on their body, and nobody has anything magenta on, which is a garment that lost its material.
2. `/api/state?what=colonists`: every garment in `worn` has a `material`, and its first colour is the `<color>` in that item's file, `assets/world/materials/<material>/<material>.xml`. `/api/state?what=items`: each has its wearer as `owner`, and `faults` is empty.
3. Click one of them, the eye button in the panel that opens, and Equipped: each slot has the garment and what it is made of, such as `Trousers, Olive Twill`, on one line. Spawn a colonist with a long name (`name=Bartholomew-Maximilian`), put the one who is open in `garment=PaddedJacket&madeOf=CharcoalWool`, and give the jacket to the long name (`/api/dev/owner?thing=<jacket>&colonist=<id>`): Outerwear ends in "..." where the box does, and selecting it has the whole name in the sidebar, with whose it is. The figure is in those colours.
4. With it open, `/api/dev/wear?colonist=<id>&outfit=Settler`, so that nothing covers the shirt. Then `/api/dev/wear?colonist=<id>&garment=Shirt&madeOf=ReedCloth`, and the same with `madeOf=BlueDenim`: the shirt is straw, then blue, with a darker line down the front each time, and Tops says which. The ones that came off are rows under the pack on the Inventory tab, each still its own cloth.
5. `madeOf=Leather` is a 400: `Shirt is made of a material of the group cloth, and Leather is none`. `madeOf=Nope` is a 400 too. Nothing changes.
6. `/api/dev/wear?colonist=<id>&outfit=Guard`, then `garment=Backpack`: on Equipped the Helmet and the Breastplate are Steel and the Boots are Leather, and on Inventory Back reads `Backpack, Canvas`.
7. `/api/dev/spawn?def=StorageBox&at=<x>,<y>`, then `/api/dev/give?material=Shirt&n=2&where=storage&madeOf=ReedCloth` and the same with `n=1&madeOf=MossWool`: the Storage panel has `Shirt, Reed Cloth` 2 and `Shirt, Moss Wool` 1.
8. Exit. In the assets beside the exe make `assets/world/materials/TealSilk/TealSilk.xml`, the example under [What it is made of](../../public/data/garments.md#what-it-is-made-of) as it is printed, and launch again: the game starts, `madeOf=TealSilk` puts a teal shirt on, called `Shirt, Teal Silk`, and `/api/dev/give?material=TealSilk&n=1&where=loose&at=<x>,<y>` lays a teal bolt on the ground. Exit and delete the folder.
9. In the asset manager: no errors and no warnings. Each cloth is a bolt of its own colour, Leather is a brown hide, and Steel is a stack of grey plates.
