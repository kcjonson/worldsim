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
- `body` lay on the trunk down to the crotch, where the trunk draws in and a skirt goes out. The front edge of an open coat had a step and a notch there. The foot of `body` is on the skirt's surface now.
- Lying down, the thighs lift the skirt off the seat, and the trunk, painted later, put its trousers over the coat. The skirt is painted again over the seat.
- A row's outline was one hull round all that showed of a shape. Square on, a sliver of an open coat's back shows at each side, so the outline ran across the opening and covered the legs. Breaking it at empty columns wasn't enough: it still filled in the bend of a knee skirt's hem on a sleeper, a slit in one shape, and a coat drawn as one path. Now only pieces that touch share a hull, and along a hang's edge only where that fills in next to nothing.
- "Longest" was compared in a drawing's units, which a measured hang has none of. A drawn knee skirt under the shipped Long Coat put a sitter's feet over the coat. Every hang's hem is in thigh lengths now.
- 2,000 corners a drawing was too many. Three layers that fine from neck to foot pass the 65,535 vertices of a mesh, which the first measurement missed: it had too few headings, only the base body, and drawings of spots with no outlined edges. An edge's point takes up to four times the vertices of a piece's corner, so it now counts as four, and the cap is 1,400. The worst kind of drawing, thin upright bars, comes to 63,381 in three layers with the costliest hair. A fourth layer that fine makes 73,170 and doesn't fit.
- A drawing that couldn't be read was also said to start at y 3.4e+38. It says nothing of the waist now, and a plain back isn't warned of by a file it doesn't have.
- A plain back mirrors the front, its opening too, so an open coat needs a back of its own.
- A measured hang has one place in the order, not two. Two would have changed the shipped Coat, and it has no far side to see.

### Triangles

The most over eight headings, four moments of the clip, and the base, lean, and heavy bodies:

| Pixels a metre | 4 | 8 | 24 | 48 | 96 |
|---|---|---|---|---|---|
| Drawn dress, walking | 196 | 258 | 1,529 | 5,955 | 7,515 |
| Drawn dress under an open coat, walking | 357 | 540 | 2,568 | 7,970 | 9,148 |
| The same, asleep | 337 | 522 | 2,585 | 8,322 | 9,701 |
| Drawn shirt, tailcoat, trousers, and boots, walking | 501 | 730 | 2,744 | 9,193 | 9,858 |

A test holds the dress under a coat to 2,600 at 24. Cloth with no opening leaves out its inside and the thighs under it, at every level.

### Known limits

Sitting, seen at eye level, a drawn skirt opens toward the viewer at the knees and its inside shows. Only the asset manager's front view of a sitting clip draws that; the game's view and the Gear tab, where he stands, are right.

## Related Documentation

- [Garments drawn on slots](../../technical/rendering/garment-slots.md), sections 2 and 4
- [Garment data](../../public/data/garments.md)

## Next Steps

The head slice, then the timing of fifty dressed colonists. Nothing here has been timed.
