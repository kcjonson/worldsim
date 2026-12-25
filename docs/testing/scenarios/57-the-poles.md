# Scenario 57: The poles

**Status:** ready  
**Last verified:** 2026-12-25, every step on RelWithDebInfo with injected input

The Polar Rock stands at each exact pole, the pan stops there, and nothing is built within 50 km. Spec: [World coordinates, 7.3 and 8.2](../../technical/world-coordinates.md).

---

## Steps

Launch `world-sim --scene=game --background --no-settings` (RelWithDebInfo); the dev server is on 127.0.0.1:8081. North of Quick Start both poles are land. Screen places are `x`, `y` in input space.

1. `/api/dev/reveal?on=1`, then `/api/dev/colonist?at=2,1@latlon:90,0&name=Nora` and `/api/dev/colonist?at=2,1@latlon:-90,0&name=Sol`.
2. `/api/control?action=camera&anchor=latlon:90,0&zoom=3`: a grey layered rock near the top of the screen, whole and below the top bar, Nora beside it.
3. The same with `zoom=20`: the rock is whole. With `zoom=0.25` it is a speck near the top; the ground shows no seam or square.
4. `/api/control?action=camera&panx=0&pany=-1`: the view doesn't move past the rock. With `panx=1` the ground turns round it, the rock is in every frame, still and upright. `panx=0&pany=0` stops it.
5. `/api/control?action=camera&anchor=latlon:-90,0&zoom=3`: the rock is near the bottom of the screen, whole and above the bottom bar, Sol beside it. `pany=1` goes no further.
6. Click the rock: the panel reads "South Pole" and "Thank you, traveler! But Santa is in another castle.", with no button. At the north pole it reads "North Pole".
7. From the south pole click Nora's card, then Go To: the view is on her, or at the stop if she is past it.
8. `/api/dev/order?colonist=<Nora's id>&order=relieve_here&at=-2,-1@latlon:90,0`: she walks round the rock, never over it.
9. `/api/dev/colonist?at=0,0@latlon:90,0`: refused, "is water or a placed obstacle".
10. `/api/dev/colonist?at=0,0@latlon:89.5594,-90`, 49 km from the pole, and there: `/api/dev/foundation?pts=4,4@A;8,4@A;8,8@A;4,8@A&material=Wood&built=0` (`A` is that `latlon`) is refused, "the ground is unbuildable".
11. There, `/api/dev/package?def=StorageBox&at=4,4@A` puts a crate down; with `&target=7,7@A` it is refused, "The ground is unbuildable".
12. Click that crate on its drawn body, press Place, and move over the ground: the ghost is red and reads "The ground is unbuildable".
13. Steps 10 and 11 at `latlon:89.5413,-90`, 51 km from the pole: both are allowed.
14. The region panel has an arrow at its edge toward each colonist, up for Nora and down for Sol.
