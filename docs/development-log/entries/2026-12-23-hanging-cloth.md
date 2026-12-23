# 2026-12-23 - Hanging cloth: skirts, coat bottoms, and tails

## Summary

A drawing on the `legs` slot is now drawn on the figure, hanging from the hips round both legs. This is WOR-1593, "Draw hanging cloth on the legs slot: skirts, coat bottoms, and tails", the second slice of [Garments drawn on slots](../../technical/rendering/garment-slots.md). A dress goes under an open coat, and a tailcoat's tails hang behind the legs. No shipped garment uses it yet: the six shipped outfits build the same meshes as before.

## Details

### How it is drawn

The cloth is wrapped with the same `wrapCloth` as the rest, round the three rings the measured hang already had. Its far side, seen past an opening or up the mouth, is painted before the legs with the outermost garment first, and its near side after them with the innermost first.

- `figure/GarmentSlots`: `HangSurface`, where a place on the `legs` template is in the world.
- `figure/FigureCloth`: keeps the far side when asked, and says whether a cut goes all the way round.
- `figure/FigureGarments`: the rings of a drawn hang, and an outer one grown to hold what hangs under it. An outfit can have any number.
- `figure/FigureMesh`: the two places in the part order.

### What the design had wrong

The design's first check, a dress walking and a dress on a chair at eight headings, came out right, and sitting needed no order of its own. These did not:

- The top ring holds the balls of the thighs and so stands out from the trunk. A dress came through the coat over it at that ledge. The cloth now starts on the trunk's own ring and eases onto the hang's.
- A coat over a sitting dress flared very wide, since the dress's longer fall grew the coat's rings in proportion. They now grow as far on every side, and only for what can be seen.
- Each garment's outline painted just before its cloth ran a dark line across the dress in the coat's opening. All the outlines go first.
- Lying down, the feet were painted over the hem or under it by the spheres they are sorted by, and either could be wrong. The plane the hem is in decides now.
- A plain back mirrors the front, its opening too, so an open coat needs a back of its own.
- A measured hang has one place in the order, not two. Two would have changed the shipped Coat, and it has no far side to see.

### Triangles

The most over eight headings, four moments of the clip, and the base, lean, and heavy bodies:

| Pixels a metre | 4 | 8 | 24 | 48 | 96 |
|---|---|---|---|---|---|
| Drawn dress, walking | 187 | 246 | 1,409 | 5,713 | 7,273 |
| Drawn dress under an open coat, walking | 322 | 484 | 2,159 | 7,176 | 8,364 |
| The same, asleep | 324 | 497 | 2,395 | 7,919 | 9,176 |
| Drawn shirt, tailcoat, trousers, and boots, walking | 480 | 703 | 2,655 | 8,874 | 9,521 |

A test holds the dress under a coat to 2,600 at 24. Cloth with no opening leaves out its inside and the thighs under it, at every level.

### Known limits

Sitting, seen at eye level, a drawn skirt opens toward the viewer at the knees and its inside shows. Only the asset manager's front view of a sitting clip draws that; the game's view and the Gear tab, where he stands, are right.

## Related Documentation

- [Garments drawn on slots](../../technical/rendering/garment-slots.md), sections 2 and 4
- [Garment data](../../public/data/garments.md)

## Next Steps

The head slice, then the timing of fifty dressed colonists. Nothing here has been timed.
