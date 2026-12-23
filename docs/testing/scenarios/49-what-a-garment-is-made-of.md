# Scenario 49: What a garment is made of

**Status:** ready  
**Last verified:** 2026-12-23, every step (RelWithDebInfo)

A garment's material gives it its colour and part of its name, and settlers land in cloth they brought ([What it is made of](../../public/data/garments.md#what-it-is-made-of)).

---

## Steps

Launch `world-sim --scene=game --background --no-settings` (RelWithDebInfo); the dev server is on 127.0.0.1:8081 (in a worktree, your own `--http-port`). X,Y is dry open ground beside the first colonist, Bob.

1. `/api/dev/time?speed=0&set=10:00`, then eight times `/api/dev/colonist?at=<x>,Y&n=1&name=Crew<1 to 8>`, 1.3 m apart, and `/api/control?action=camera&x=<middle of the row>&y=Y&zoom=12`. Look there and at `zoom=4`. Pass: of the eight, no more than three have the same colour on their body, and nobody has anything magenta on, which is a garment that lost its material.
2. `/api/state?what=colonists`: every garment in `worn` has a `material`, and its first colour is the `<color>` in that item's file, `assets/world/materials/<material>/<material>.xml`. `/api/state?what=items`: each has its wearer as `owner`, and `faults` is empty.
3. Click one of them, the eye button in the panel that opens, and Equipped: each row under Worn is the garment, what it is made of, and whose it is, such as `Trousers, Olive Twill (Crew3's)`, on one line. Do the same for a colonist spawned with a long name (`name=Bartholomew-Maximilian`) and put in `garment=PaddedJacket&madeOf=CharcoalWool`: a row too long for the column loses the end of the cloth's name, never the owner's. The figure is in those colours.
4. With it open, `/api/dev/wear?colonist=<id>&outfit=Settler`, so that nothing covers the shirt. Then `/api/dev/wear?colonist=<id>&garment=Shirt&madeOf=ReedCloth`, and the same with `madeOf=BlueDenim`: the shirt is straw, then blue, with a darker line down the front each time, and the list says which. The ones that came off are in the pack, each still its own cloth.
5. `madeOf=Leather` is a 400: `Shirt is made of a material of the group cloth, and Leather is none`. `madeOf=Nope` is a 400 too. Nothing changes.
6. `/api/dev/wear?colonist=<id>&outfit=Guard`, then `garment=Backpack`: Helmet and Breastplate are Steel, Boots are Leather, and Back reads `Backpack, Canvas (<name>'s)`.
7. `/api/dev/spawn?def=StorageBox&at=<x>,<y>`, then `/api/dev/give?material=Shirt&n=2&where=storage&madeOf=ReedCloth` and the same with `n=1&madeOf=MossWool`: the Storage panel has `Shirt, Reed Cloth` 2 and `Shirt, Moss Wool` 1.
8. Exit. In the assets beside the exe make `assets/world/materials/TealSilk/TealSilk.xml`, the example under [What it is made of](../../public/data/garments.md#what-it-is-made-of) as it is printed, and launch again: the game starts, `madeOf=TealSilk` puts a teal shirt on, called `Shirt, Teal Silk`, and `/api/dev/give?material=TealSilk&n=1&where=loose&at=<x>,<y>` lays a teal bolt on the ground. Exit and delete the folder.
9. In the asset manager: no errors and no warnings. Each cloth is a bolt of its own colour, Leather is a brown hide, and Steel is a stack of grey plates.
