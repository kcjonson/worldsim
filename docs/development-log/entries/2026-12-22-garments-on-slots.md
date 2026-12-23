# 2026-12-22 - Garments drawn on slots: body, arms, hands, legs, and feet

## Summary

A garment can now be drawn flat, as an SVG a slot, and is wrapped round the posed body it is worn on. This is WOR-1592, "Draw garments on the body, arm, hand, leg, and foot slots", the first of the three slices in [Garments drawn on slots](../../technical/rendering/garment-slots.md). No shipped garment uses it yet: the six shipped outfits build the same meshes as before, vertex for vertex.

## Details

### Files

- `figure/GarmentSlots`: the slots, their templates, and which bones are under each.
- `figure/GarmentCut`: loads a garment's drawings and cuts each on its slot's grid, once for every detail level. What is wrong with a drawing is an asset problem at load, and so is SVG the loader would draw wrongly: style sheets, clip paths, text, dashes, `evenodd`, a colour it can't read.
- `figure/FigureCloth`: puts a cut drawing on a posed body and keeps what faces the viewer; also says which cells and which rows of skin other cloth hides.
- `figure/FigureLoft`: dresses a figure by part (a bone on a side), where it was by bone, so a garment can have one sleeve.
- `figure/FigureMesh`: paints the cloth with the rest of the figure and carries it across joints.

`wrapCloth` knows nothing of bones. It is given a function from a corner of the drawing to a point in space, so the skirts and the hats of the next two slices can use it as it is.

### What the design had wrong

The design was changed where a picture showed it wrong, each time by the smallest thing that put it right. The largest were at the bends:

- A corner's facing was taken across the line between two rows. At the inside of an elbow the next row is folded over, so the row above it was cut short and skin showed. It is now taken inside each row, and the straight line between a row's two corners decides which side is seen.
- The piece of cloth painted again at a joint has to reach as far as anything the part wears, or a jacket's hem leaves a line across the thighs.
- A rounded bone end under cloth that is open further along, such as a shin in a boot, stuck out of it. It goes when cloth runs all the way round at that end.
- Two columns to a side were too few at 4 and 8 pixels a metre. The chest was four-sided, and bare skin showed at the waist. Four are used there now.
- The points a drawing may have don't bound what it is cut into, and a mesh holds 65,535 vertices. A drawing's cut is held to 2,000 corners at a level. The most detailed test garment has 1,150.
- Below 24 a shape's row is painted as one patch where it is about convex. At true size the picture is the same but for a few faint pixels. It takes off 2% of the triangles walking and up to 11% asleep, no more, since most rows show only a few cells.
- Joining patches further, across rows or by dropping corners that barely stand out, was tried and left out: it saved about 4% more and opened slits at the elbows and shoulders.

### Triangles

The most walking, over the headings and the walk's phases, on the base body:

| Pixels a metre | 4 | 8 | 24 | 48 | 96 |
|---|---|---|---|---|---|
| Drawn shirt and tuxedo jacket, with the shipped Trousers and Shoes | 322 | 425 | 1,982 | 7,224 | 8,625 |
| The same shirt and jacket, with drawn trousers, gloves, and boots | 494 | 729 | 2,572 | 8,493 | 8,941 |
| Drawn striped shirt with one sleeve, with the shipped Trousers and Shoes | 407 | 458 | 2,022 | 7,391 | 9,029 |
| The shipped Jacket outfit | 147 | 157 | 1,773 | 9,633 | 12,783 |
| The shipped Guard outfit | 182 | 192 | 1,533 | 7,785 | 10,393 |

A stripe round the chest is a line from column to column, so it kinks a little at each. With 12 columns to a side at 48 and 96, where there are 8, the kinks are softer for about 12% more triangles; with 16 they hardly show, for about 21% more. It was left at 8.

### Known limits

A sleeve 0.15 m looser than the arm, or more, shows a short dark crease at a bent elbow. Up to 0.10 there is none. The ground never shows through a cuff.

## Related Documentation

- [Garments drawn on slots](../../technical/rendering/garment-slots.md)
- [Skeleton figures](../../technical/rendering/skeleton-figures.md), section 5.5

## Next Steps

The hanging slice (the `legs` slot: skirts, tails, and coats) and the head slice, then the shipped garments are drawn again. The cost of a drawn outfit has not been timed.
