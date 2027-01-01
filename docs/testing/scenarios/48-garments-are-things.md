# Scenario 48: Garments are things

**Status:** ready  
**Last verified:** 2026-12-25 on the round planet (RelWithDebInfo), steps 1 to 15. 2026-12-27 (Debug, at 6aeac7ef0, before owned things counted in shared storage), the Contents tab in step 4, and steps 16 to 18. 2026-12-27 (Debug), steps 1 to 5. 2027-01-01 (RelWithDebInfo), steps 16 to 18  

A shirt is one thing with its own id, material, and owner, worn, in a pack, or in a Storage Box ([Worn](../../technical/physical-stack-inventory.md#worn)). On the ground it is drawn by itself, from the front, nobody in it.

---

## Steps

Launch `world-sim --scene=game --background --no-settings` (RelWithDebInfo); the dev server is on 127.0.0.1:8081 (in a worktree, your own `--http-port`). X,Y is dry open ground beside the first colonist, Bob. Step 4's counts were changed on 2026-12-26 and not run since. After every step read `/api/state?what=items`: every garment has exactly one place, and `faults` is empty.

1. `/api/dev/time?speed=0`, `/api/dev/colonist?at=X,Y&n=2&name=Crew`, then `/api/state?what=colonists`: each of the three has `worn`, and each garment there is in `items` with the same `id`, `material`, and `colors`, `place` `worn`, and its wearer as `owner`. Note one Crew as WHO, and call `/api/dev/wear?colonist=<id>&outfit=Settler` for WHO and for Bob, so that nothing covers their chests. Read the view again and note WHO's Shirt as SHIRT, with its material and colours.
2. Click WHO, then the eye button in the panel that opens, for the personnel file, and its Equipped tab: each garment is in the slot it is worn in, and the figure is drawn in them. On the Inventory tab the hands, the belt, and the pack are empty and they carry 0.0 kg.
3. `/api/dev/stow?item=<SHIRT>&in=<WHO>`: they stand bare-chested, in the world and on the Equipped tab. Tops reads Nothing, and the shirt is a row under the pack on the Inventory tab with the same name, `Shirt, Material One`. SHIRT has the same material and owner, `place` `pack`.
4. `/api/dev/spawn?def=StorageBox&at=<X+3>,Y`, then `/api/dev/stow?item=<SHIRT>&in=<the Storage Box>`: the pack row goes, and `/api/state?what=storage` has SHIRT in the box's `inventory`. It is still WHO's, so the Storage list at the top right has no Shirt, but Shirt in the box's Configure dialog, which counts everybody's shirts of any cloth, reads 1. `/api/dev/owner?thing=<SHIRT>` shares it: the list has one `Shirt, Material One`, and Configure still reads 1. On its Contents tab the Shirt has its picture in its own colours before its name, and Material One under Material.
5. `/api/dev/wear?colonist=<WHO>&item=<SHIRT>`: they have the same shirt in the same colours on, and the box, the Storage list, and Configure have none.
6. `/api/dev/wear?colonist=<Bob>&item=<SHIRT>`: Bob has it on and is its `owner`, his own Shirt is in his pack, and WHO is bare-chested.
7. `/api/dev/stow?item=<SHIRT>&in=<a Shelf's id>` (spawn one): a 400 that says a Shelf doesn't hold it, and Bob still has it on.
8. `/api/dev/time?speed=3` for three days, with needs set to 95 now and then: `faults` stays empty and everyone has on what they had. Bob's own shirt is still in his pack and still his; nobody carries it to the Storage Box.
9. `/api/dev/kill?colonist=<WHO>`: what they wore is gone from `items`.
10. `/api/dev/wear?colonist=<Bob>&outfit=Guard`, then the same with `garment=LongCoat`: `worn` has both, the Breastplate just before the LongCoat. He is drawn in the coat and the helmet, with no plate through its shoulders.
11. `/api/dev/time?speed=0`, then `/api/dev/give?material=Shirt&where=loose&n=1&at=X,<Y+4>&madeOf=MaterialOne`, and the same 2 m apart for two more Shirts of MaterialOne, one of MaterialTwo, a LongCoat, Boots, and a Helmet: each lies there by itself from the front, in the dark outline colonists have, no two at one angle, the Material Two shirt navy, the helmet empty and dark inside.
12. Click the coat, then the boots, the helmet, and a shirt: each is selected, and its outline follows its edge at the angle it lies. Clicking the grass beside a sleeve picks nothing.
13. Zoom out and in: each keeps its shape. `/api/dev/teleport` Bob onto the coat: he stands on it, all of him over it.
14. `/api/control?action=reload`: the game loads again. Lay a shirt and a coat down as in step 11: both are drawn. The log has no error about a garment's template or picture.
15. Lay a shared Shirt down 3 m from a Storage Box and run `time?speed=1`: a colonist picks it up, the ground is bare where it lay, and it ends in the box, the same `id` and `material`.
16. At speed 0, select the Storage Box, open Contents, and click the Shirt's row: its panel is the one it had on the ground, with an arrow over the title, and the Storage Box is outlined in the world. Pick Bob under Worn by.
17. `time?speed=1`: Bob takes it out of the box and puts it on. The panel stays on it throughout, and the arrow and the box's outline go as he takes it.
18. Put another Shirt in the box, open its panel from Contents, and `/api/dev/kill?colonist=<the box's id>`: the shirt goes with the box, and its panel closes.
