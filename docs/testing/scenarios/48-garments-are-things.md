# Scenario 48: Garments are things

**Status:** ready  
**Last verified:** 2026-12-23, steps 1 to 9 (RelWithDebInfo); all of those but 2 again the same day with owners and materials both in, step 8 over two days; steps 10 to 14 the same day, but the click on the grass beside a sleeve in 11, and 14 with a coat, a jacket, and a helmet among others at `speed=3`

A shirt is one thing with its own id, material, and owner, worn, in a pack, or in a Storage Box ([Worn](../../technical/physical-stack-inventory.md#worn)). On the ground it is drawn by itself, from the front, nobody in it.

---

## Steps

Launch `world-sim --scene=game --background --no-settings` (RelWithDebInfo); the dev server is on 127.0.0.1:8081 (in a worktree, your own `--http-port`). X,Y is dry open ground beside the first colonist, Bob. After every step read `/api/state?what=items`: every garment has exactly one place, and `faults` is empty.

1. `/api/dev/time?speed=0`, `/api/dev/colonist?at=X,Y&n=2&name=Crew`, then `/api/state?what=colonists`: each of the three has `worn`, and each garment there is in `items` with the same `id`, `material`, and `colors`, `place` `worn`, and its wearer as `owner`. Note one Crew as WHO, and call `/api/dev/wear?colonist=<id>&outfit=Settler` for WHO and for Bob, so that nothing covers their chests. Read the view again and note WHO's Shirt as SHIRT, with its material and colours.
2. Click WHO, then the eye button in the panel that opens, for the personnel file, and its Gear tab: the garments are listed under Worn, outermost first, the figure is drawn in them, and the pack, the cargo, and the total are as empty as they were.
3. `/api/dev/stow?item=<SHIRT>&in=<WHO>`: they stand bare-chested, in the world and on the Gear tab. Shirt is gone from Worn and is a row in the pack with the same name, `Shirt, Rust Linen (<their name>'s)`. SHIRT has the same material and owner, `place` `pack`.
4. `/api/dev/spawn?def=StorageBox&at=<X+3>,Y`, then `/api/dev/stow?item=<SHIRT>&in=<the Storage Box>`: the pack row goes, and `/api/state?what=storage` has SHIRT in the box's `inventory`. It is still WHO's, so the Storage panel lists no Shirt and the box's Configure dialog reads 0 for it. `/api/dev/owner?thing=<SHIRT>` shares it: the panel has one `Shirt, Rust Linen`, and Configure, which counts shirts of any cloth, reads 1.
5. `/api/dev/wear?colonist=<WHO>&item=<SHIRT>`: they have the same shirt in the same colours on, and the box, the Storage panel, and Configure have none.
6. `/api/dev/wear?colonist=<Bob>&item=<SHIRT>`: Bob has it on and is its `owner`, his own Shirt is in his pack, and WHO is bare-chested.
7. `/api/dev/stow?item=<SHIRT>&in=<a Shelf's id>` (spawn one): a 400 that says a Shelf doesn't hold it, and Bob still has it on.
8. `/api/dev/time?speed=3` for three days, with needs set to 95 now and then: `faults` stays empty and everyone has on what they had. Bob's own shirt is still in his pack and still his; nobody carries it to the Storage Box.
9. `/api/dev/kill?colonist=<WHO>`: what they wore is gone from `items`.
10. `/api/dev/time?speed=0`, then `/api/dev/give?material=Shirt&where=loose&at=X,<Y+4>&madeOf=RustLinen`, and the same 2 m apart for two more Shirts of RustLinen, one of BlueDenim, a LongCoat, Boots, and a Helmet: each lies there by itself from the front, in the dark outline colonists have, no two at one angle, the denim shirt blue, the helmet empty and dark inside.
11. Click the coat, then the boots, the helmet, and a shirt: each is selected, and its outline follows its edge at the angle it lies. Clicking the grass beside a sleeve picks nothing.
12. Zoom out and in: each keeps its shape. `/api/dev/teleport` Bob onto the coat: he stands on it, all of him over it.
13. `/api/control?action=reload`: the game loads again. Lay a shirt and a coat down as in step 10: both are drawn. The log has no error about a garment's template or picture.
14. Lay a shared Shirt down 3 m from a Storage Box and run `time?speed=1`: a colonist picks it up, the ground is bare where it lay, and it ends in the box, the same `id` and `material`.
